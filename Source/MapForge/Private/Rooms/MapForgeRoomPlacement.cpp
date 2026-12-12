#include "Rooms/MapForgeRoomPlacement.h"

#include "Algo/Reverse.h"
#include "Rooms/MapForgeRoomKit.h"
#include "Util/MapForgeGeometry.h"

namespace UE::MapForge::Rooms
{
	double NormalizeYaw(double Yaw)
	{
		double Y = FMath::Fmod(Yaw, 360.0);
		if (Y < 0.0)
		{
			Y += 360.0;
		}
		Y = double(FMath::RoundToInt64(Y * 1e6)) / 1e6;
		return Y >= 360.0 ? Y - 360.0 : Y;
	}

	FPose::FPose(const FVector2D& InLocation, double InYaw)
		: Location(InLocation), Yaw(NormalizeYaw(InYaw))
	{
		// Exact for the right angles kits are usually built on, so chains of rooms stay on the grid.
		if (Yaw == 0.0) { Cos = 1.0; Sin = 0.0; }
		else if (Yaw == 90.0) { Cos = 0.0; Sin = 1.0; }
		else if (Yaw == 180.0) { Cos = -1.0; Sin = 0.0; }
		else if (Yaw == 270.0) { Cos = 0.0; Sin = -1.0; }
		else
		{
			const double R = FMath::DegreesToRadians(Yaw);
			Cos = FMath::Cos(R);
			Sin = FMath::Sin(R);
		}
	}

	FTransform FPose::ToTransform() const
	{
		return FTransform(FRotator(0.0, Yaw, 0.0), FVector(Location.X, Location.Y, 0.0));
	}

	FPose FPose::FromTransform(const FTransform& Transform)
	{
		const FVector L = Transform.GetLocation();
		return FPose(FVector2D(L.X, L.Y), Transform.Rotator().Yaw);
	}

	TArray<FVector2D> TransformPolygon(TConstArrayView<FVector2D> Polygon, const FPose& Pose)
	{
		TArray<FVector2D> Out;
		Out.Reserve(Polygon.Num());
		for (const FVector2D& P : Polygon)
		{
			Out.Add(Pose.TransformPoint(P));
		}
		return Out;
	}

	namespace Private
	{
		/** Signed distance of P from the line through A and B (left positive). */
		double LineDistance(const FVector2D& A, const FVector2D& B, const FVector2D& P)
		{
			const double Length = FVector2D::Distance(A, B);
			return Length > UE_SMALL_NUMBER ? FVector2D::CrossProduct(B - A, P - A) / Length : 0.0;
		}

		/** The segments cross with every end point more than Tolerance from the other segment's line. */
		bool CrossesClearly(const FVector2D& A, const FVector2D& B, const FVector2D& C, const FVector2D& D, double Tolerance)
		{
			const double D1 = LineDistance(A, B, C);
			const double D2 = LineDistance(A, B, D);
			const double D3 = LineDistance(C, D, A);
			const double D4 = LineDistance(C, D, B);
			return ((D1 > Tolerance && D2 < -Tolerance) || (D1 < -Tolerance && D2 > Tolerance))
				&& ((D3 > Tolerance && D4 < -Tolerance) || (D3 < -Tolerance && D4 > Tolerance));
		}

		/**
		 * Points just inside polygon P (counter-clockwise): every vertex moved along its inner bisector and points every ~100 cm along each edge moved along
		 * the inward normal, all by Inset.
		 */
		void InnerSamples(TConstArrayView<FVector2D> P, double Inset, TArray<FVector2D>& Out)
		{
			const int32 N = P.Num();
			for (int32 I = 0; I < N; ++I)
			{
				const FVector2D& Prev = P[(I + N - 1) % N];
				const FVector2D& Cur = P[I];
				const FVector2D& Next = P[(I + 1) % N];
				const FVector2D InPrev = FVector2D(-(Cur - Prev).Y, (Cur - Prev).X).GetSafeNormal();
				const FVector2D InNext = FVector2D(-(Next - Cur).Y, (Next - Cur).X).GetSafeNormal();
				const FVector2D Bisector = (InPrev + InNext).GetSafeNormal();
				if (!Bisector.IsZero())
				{
					Out.Add(Cur + Bisector * Inset);
				}
				const double Length = FVector2D::Distance(Cur, Next);
				const int32 Steps = FMath::Clamp(FMath::CeilToInt32(Length / 100.0), 1, 256);
				for (int32 S = 0; S < Steps; ++S)
				{
					Out.Add(FMath::Lerp(Cur, Next, (S + 0.5) / Steps) + InNext * Inset);
				}
			}
		}

		bool HasSampleInside(TConstArrayView<FVector2D> From, TConstArrayView<FVector2D> Into, const FBox2D& IntoBox, double Tolerance)
		{
			TArray<FVector2D> Samples;
			InnerSamples(From, Tolerance * 2.0, Samples);
			for (const FVector2D& S : Samples)
			{
				if (IntoBox.IsInside(S) && Geometry::IsPointInPolygon(Into, S) && Geometry::DistanceToPolyline(Into, S, /*bClosed*/ true) > Tolerance)
				{
					return true;
				}
			}
			return false;
		}

		void MakeCCW(TArray<FVector2D>& Polygon)
		{
			if (Geometry::SignedArea(Polygon) < 0.0)
			{
				Algo::Reverse(Polygon);
			}
		}

		/** The inside point farthest from the outline (coarse grid search), else the centroid. */
		FVector2D FindCenter(TConstArrayView<FVector2D> Polygon)
		{
			const FBox2D Box = Geometry::PolygonBounds(Polygon);
			const FVector2D Size = Box.GetSize();
			const double Step = FMath::Max(25.0, FMath::Min(Size.X, Size.Y) / 40.0);
			FVector2D Best = Geometry::Centroid(Polygon);
			double BestD = Geometry::IsPointInPolygon(Polygon, Best) ? Geometry::DistanceToPolyline(Polygon, Best, true) : -1.0;
			for (double Y = Box.Min.Y + Step * 0.5; Y < Box.Max.Y; Y += Step)
			{
				for (double X = Box.Min.X + Step * 0.5; X < Box.Max.X; X += Step)
				{
					const FVector2D P(X, Y);
					if (Geometry::IsPointInPolygon(Polygon, P))
					{
						const double D = Geometry::DistanceToPolyline(Polygon, P, true);
						if (D > BestD + 1e-6)
						{
							BestD = D;
							Best = P;
						}
					}
				}
			}
			return Best;
		}

		FString TagsToString(const FGameplayTagContainer& Tags)
		{
			TArray<FString> Names;
			for (const FGameplayTag& T : Tags) { Names.Add(T.ToString()); }
			Names.Sort();
			return FString::Join(Names, TEXT(","));
		}
	}

	bool PolygonsOverlap(TConstArrayView<FVector2D> A, TConstArrayView<FVector2D> B, double Tolerance)
	{
		using namespace Private;
		if (A.Num() < 3 || B.Num() < 3)
		{
			return false;
		}
		const FBox2D BoxA = Geometry::PolygonBounds(A);
		const FBox2D BoxB = Geometry::PolygonBounds(B);
		if (BoxA.Min.X > BoxB.Max.X - Tolerance || BoxB.Min.X > BoxA.Max.X - Tolerance
			|| BoxA.Min.Y > BoxB.Max.Y - Tolerance || BoxB.Min.Y > BoxA.Max.Y - Tolerance)
		{
			return false;
		}
		// Normalized copies (the sample points need counter-clockwise input).
		TArray<FVector2D> PA(A.GetData(), A.Num());
		TArray<FVector2D> PB(B.GetData(), B.Num());
		MakeCCW(PA);
		MakeCCW(PB);
		// 1. Edges crossing each other.
		for (int32 I = 0; I < PA.Num(); ++I)
		{
			const FVector2D& A0 = PA[I];
			const FVector2D& A1 = PA[(I + 1) % PA.Num()];
			for (int32 J = 0; J < PB.Num(); ++J)
			{
				if (CrossesClearly(A0, A1, PB[J], PB[(J + 1) % PB.Num()], Tolerance))
				{
					return true;
				}
			}
		}
		// 2. One polygon's interior reaching into the other without a clean crossing (containment, collinear edges).
		return HasSampleInside(PA, PB, BoxB, Tolerance) || HasSampleInside(PB, PA, BoxA, Tolerance);
	}

	FString FKitData::ToVersionString() const
	{
		FString Out = Path.ToString() + TEXT("{");
		for (const FModuleData& M : Modules)
		{
			Out += FString::Printf(TEXT("%s[%s;w=%.3f;max=%d;wall=%.1f;fp="), *M.Path.ToString(), *Private::TagsToString(M.Tags), M.Weight, M.MaxCount, M.WallThickness);
			for (const FVector2D& P : M.Footprint) { Out += FString::Printf(TEXT("%.1f,%.1f "), P.X, P.Y); }
			Out += TEXT(";s=");
			for (const FSocketData& S : M.Sockets) { Out += FString::Printf(TEXT("%.1f,%.1f,%.3f,%s,%.1f "), S.Location.X, S.Location.Y, S.Yaw, *S.SizeTag.ToString(), S.Width); }
			Out += TEXT(";m=");
			for (const FMapForgeRoomMarker& Marker : M.Markers)
			{
				Out += FString::Printf(TEXT("%s,%.1f,%.1f,%.3f,%.1f,%.4f "), *Marker.Tag.ToString(), Marker.Location.X, Marker.Location.Y, Marker.Yaw, Marker.Radius, Marker.Chance);
				if (const UScriptStruct* Struct = Marker.Params.GetScriptStruct())
				{
					FString Text;
					Struct->ExportText(Text, Marker.Params.GetMemory(), nullptr, nullptr, PPF_None, nullptr);
					Out += Struct->GetName() + Text + TEXT(" ");
				}
			}
			Out += TEXT("]");
		}
		Out += TEXT("caps=");
		for (const FGameplayTag& T : CappedSizes) { Out += T.ToString() + TEXT(","); }
		return Out + TEXT("}");
	}

	bool SnapshotKit(const UMapForgeRoomKit& Kit, FKitData& OutData, TArray<FString>& OutErrors, TArray<FString>& OutWarnings)
	{
		check(IsInGameThread());
		TArray<FText> Errors;
		TArray<FText> Warnings;
		Kit.ValidateKit(Errors, Warnings);
		for (const FText& E : Errors) { OutErrors.Add(E.ToString()); }
		for (const FText& W : Warnings) { OutWarnings.Add(W.ToString()); }

		OutData = FKitData();
		OutData.Path = FSoftObjectPath(&Kit);
		for (const UMapForgeRoomModule* Module : Kit.Modules)
		{
			if (!Module || Module->Footprint.Num() < 3)
			{
				continue;
			}
			FModuleData& M = OutData.Modules.AddDefaulted_GetRef();
			M.Path = FSoftObjectPath(Module);
			M.Name = Module->GetName();
			M.Tags = Module->Tags;
			M.Footprint = Module->Footprint;
			Private::MakeCCW(M.Footprint);
			M.Bounds = Geometry::PolygonBounds(M.Footprint);
			M.Center = Private::FindCenter(M.Footprint);
			for (const FMapForgeRoomSocket& S : Module->Sockets)
			{
				M.Sockets.Add({ S.Name, S.Location, NormalizeYaw(S.Yaw), S.SizeTag, FMath::Max<double>(S.Width, 1.0) });
			}
			M.Markers = Module->Markers;
			M.WallThickness = FMath::Max<double>(Module->WallThickness, 0.0);
			M.Weight = FMath::Max<double>(Module->Weight, 0.0);
			M.MaxCount = FMath::Max(Module->MaxCount, 0);
		}
		for (const FMapForgeRoomCap& Cap : Kit.Caps)
		{
			if (Cap.SizeTag.IsValid() && !Cap.WallCap.IsNull())
			{
				OutData.CappedSizes.AddUnique(Cap.SizeTag);
			}
		}
		return !OutData.Modules.IsEmpty();
	}

	const FModuleData* FindModule(const FKitData& Kit, const FSoftObjectPath& Path)
	{
		return Kit.Modules.FindByPredicate([&Path](const FModuleData& M) { return M.Path == Path; });
	}

	void GetSocketPose(const FModuleData& Module, const FTransform& RoomTransform, int32 Socket, FVector2D& OutLocation, FVector2D& OutDirection)
	{
		const FPose Pose = FPose::FromTransform(RoomTransform);
		const FSocketData& S = Module.Sockets[Socket];
		OutLocation = Pose.TransformPoint(S.Location);
		OutDirection = Pose.TransformVector(FPose(FVector2D::ZeroVector, S.Yaw).TransformVector(FVector2D(1.0, 0.0)));
	}

	int32 CountNeededSockets(const FMapRoomGraph& Graph, int32 Room)
	{
		const FMapRoomPlacement& R = Graph.Rooms[Room];
		int32 Need = (R.Parent != INDEX_NONE ? 1 : 0) + (R.PortalKey.IsNone() ? 0 : 1);
		for (const FMapRoomPlacement& Other : Graph.Rooms)
		{
			Need += Other.Parent == Room ? 1 : 0;
		}
		return Need;
	}

	EPlaceResult PlaceRooms(const FMapRoomGraph& Abstract, const FKitData& Kit, const FPlaceSettings& Settings, FRandomStream& Random,
		FMapRoomGraph& OutPlaced, FPlaceStats& OutStats, FString& OutMessage)
	{
		const int32 N = Abstract.Rooms.Num();
		OutStats = FPlaceStats();
		if (N == 0)
		{
			OutMessage = TEXT("The room graph is empty.");
			return EPlaceResult::Error;
		}
		for (int32 I = 0; I < N; ++I)
		{
			const int32 Parent = Abstract.Rooms[I].Parent;
			if ((I == 0) != (Parent == INDEX_NONE) || Parent >= I)
			{
				OutMessage = FString::Printf(TEXT("Room %d: the graph is not in tree order (parent %d)."), I, Parent);
				return EPlaceResult::Error;
			}
		}

		// Modules each room may use: its role with enough sockets, else the fallback tag.
		TArray<TArray<int32>> Allowed;
		Allowed.SetNum(N);
		for (int32 I = 0; I < N; ++I)
		{
			const FMapRoomPlacement& Room = Abstract.Rooms[I];
			const int32 Need = CountNeededSockets(Abstract, I);
			for (const FGameplayTag& Tag : { Room.Role, Settings.FallbackTag })
			{
				if (!Tag.IsValid() || !Allowed[I].IsEmpty())
				{
					continue;
				}
				for (int32 M = 0; M < Kit.Modules.Num(); ++M)
				{
					if (Kit.Modules[M].Tags.HasTag(Tag) && Kit.Modules[M].Sockets.Num() >= Need && Kit.Modules[M].Weight > 0.0)
					{
						Allowed[I].Add(M);
					}
				}
			}
			if (Allowed[I].IsEmpty())
			{
				OutMessage = FString::Printf(TEXT("Room %d (%s) needs a module tagged %s with at least %d sockets; the kit has none (fallback %s)."),
					I, *Room.Role.ToString(), *Room.Role.ToString(), Need, *Settings.FallbackTag.ToString());
				return EPlaceResult::Error;
			}
		}

		struct FPlaced
		{
			int32 Module = INDEX_NONE;
			FPose Pose;
			int32 ParentSocket = INDEX_NONE;
			int32 OwnSocket = INDEX_NONE;
			TArray<FVector2D> Polygon;
			FBox2D Box = FBox2D(ForceInit);
			TArray<bool> Used;
		};
		struct FCandidate
		{
			int32 Module = INDEX_NONE;
			int32 ParentSocket = INDEX_NONE;
			int32 OwnSocket = INDEX_NONE;
			FPose Pose;
			double Key = 0.0;
		};
		TArray<FPlaced> Placed;
		Placed.SetNum(N);
		TArray<TArray<FCandidate>> Candidates;
		Candidates.SetNum(N);
		TArray<int32> Next;
		Next.Init(0, N);
		TArray<int32> ModuleCount;
		ModuleCount.Init(0, Kit.Modules.Num());

		auto Generate = [&](int32 I)
		{
			TArray<FCandidate>& Out = Candidates[I];
			Out.Reset();
			Next[I] = 0;
			auto Add = [&](int32 M, int32 ParentSocket, int32 OwnSocket, const FPose& Pose)
			{
				// Weighted random order (A-Res keys: U^(1/w), largest first). One draw per candidate, in a fixed order.
				const double U = FMath::Max(double(Random.GetFraction()), 1e-12);
				Out.Add({ M, ParentSocket, OwnSocket, Pose, FMath::Pow(U, 1.0 / Kit.Modules[M].Weight) });
			};
			const int32 Parent = Abstract.Rooms[I].Parent;
			if (Parent == INDEX_NONE)
			{
				for (const int32 M : Allowed[I])
				{
					for (const double Yaw : { 0.0, 90.0, 180.0, 270.0 })
					{
						Add(M, INDEX_NONE, INDEX_NONE, FPose(FVector2D::ZeroVector, Yaw));
					}
				}
			}
			else
			{
				const FPlaced& P = Placed[Parent];
				const FModuleData& PM = Kit.Modules[P.Module];
				for (int32 PS = 0; PS < PM.Sockets.Num(); ++PS)
				{
					if (P.Used[PS])
					{
						continue;
					}
					const FSocketData& ParentSocket = PM.Sockets[PS];
					const FVector2D Door = P.Pose.TransformPoint(ParentSocket.Location);
					const double DoorYaw = NormalizeYaw(P.Pose.Yaw + ParentSocket.Yaw);
					for (const int32 M : Allowed[I])
					{
						const FModuleData& Module = Kit.Modules[M];
						for (int32 S = 0; S < Module.Sockets.Num(); ++S)
						{
							const FSocketData& Own = Module.Sockets[S];
							if (Own.SizeTag != ParentSocket.SizeTag)
							{
								continue;
							}
							// The new room's socket faces the parent's: yaw + 180, and sits on the same doorway point.
							const double Yaw = NormalizeYaw(DoorYaw + 180.0 - Own.Yaw);
							const FPose Rotation(FVector2D::ZeroVector, Yaw);
							Add(M, PS, S, FPose(Door - Rotation.TransformVector(Own.Location), Yaw));
						}
					}
				}
			}
			Out.StableSort([](const FCandidate& A, const FCandidate& B) { return A.Key > B.Key; });
		};

		auto TryAccept = [&](int32 I, const FCandidate& C)
		{
			const FModuleData& Module = Kit.Modules[C.Module];
			if (Module.MaxCount > 0 && ModuleCount[C.Module] >= Module.MaxCount)
			{
				return false;
			}
			TArray<FVector2D> Polygon = TransformPolygon(Module.Footprint, C.Pose);
			const FBox2D Box = Geometry::PolygonBounds(Polygon);
			if (Settings.MaxSize > 0.0)
			{
				FBox2D All = Box;
				for (int32 J = 0; J < I; ++J) { All += Placed[J].Box; }
				if (All.GetSize().X > Settings.MaxSize || All.GetSize().Y > Settings.MaxSize)
				{
					return false;
				}
			}
			for (int32 J = 0; J < I; ++J)
			{
				if (PolygonsOverlap(Polygon, Placed[J].Polygon))
				{
					return false;
				}
			}
			FPlaced& P = Placed[I];
			P.Module = C.Module;
			P.Pose = C.Pose;
			P.ParentSocket = C.ParentSocket;
			P.OwnSocket = C.OwnSocket;
			P.Polygon = MoveTemp(Polygon);
			P.Box = Box;
			P.Used.Init(false, Module.Sockets.Num());
			if (C.OwnSocket != INDEX_NONE)
			{
				P.Used[C.OwnSocket] = true;
				Placed[Abstract.Rooms[I].Parent].Used[C.ParentSocket] = true;
			}
			++ModuleCount[C.Module];
			return true;
		};

		auto Undo = [&](int32 I)
		{
			FPlaced& P = Placed[I];
			--ModuleCount[P.Module];
			if (P.ParentSocket != INDEX_NONE)
			{
				Placed[Abstract.Rooms[I].Parent].Used[P.ParentSocket] = false;
			}
			P = FPlaced();
		};

		const int32 MaxSteps = FMath::Max(Settings.MaxSteps, 1);
		int32 I = 0;
		Generate(0);
		while (I < N)
		{
			bool bPlaced = false;
			while (Next[I] < Candidates[I].Num())
			{
				const FCandidate C = Candidates[I][Next[I]++];
				if (++OutStats.Steps > MaxSteps)
				{
					OutMessage = FString::Printf(TEXT("No placement within %d steps (%d backtracks, reached room %d of %d)."), MaxSteps, OutStats.Backtracks, I, N);
					return EPlaceResult::Fail;
				}
				if (TryAccept(I, C))
				{
					bPlaced = true;
					break;
				}
			}
			if (bPlaced)
			{
				if (++I < N)
				{
					Generate(I);
				}
				continue;
			}
			if (I == 0)
			{
				OutMessage = FString::Printf(TEXT("No placement exists for this room graph (%d steps, %d backtracks)."), OutStats.Steps, OutStats.Backtracks);
				return EPlaceResult::Fail;
			}
			--I;
			++OutStats.Backtracks;
			Undo(I);
		}

		// Output: modules, transforms, sockets.
		OutPlaced = Abstract;
		OutPlaced.Kit = Kit.Path;
		OutPlaced.Connections.Reset();
		OutPlaced.PlacementSteps = OutStats.Steps;
		OutPlaced.PlacementBacktracks = OutStats.Backtracks;
		for (int32 R = 0; R < N; ++R)
		{
			const FPlaced& P = Placed[R];
			const FModuleData& Module = Kit.Modules[P.Module];
			FMapRoomPlacement& Room = OutPlaced.Rooms[R];
			Room.Module = Module.Path;
			Room.Transform = P.Pose.ToTransform();
			Room.UsedSockets.Reset();
			for (int32 S = 0; S < P.Used.Num(); ++S)
			{
				if (P.Used[S])
				{
					Room.UsedSockets.Add(S);
				}
			}
			Room.PortalSocket = INDEX_NONE;
			if (!Room.PortalKey.IsNone())
			{
				// The free socket farthest from the room's doors: the portal stands at the back of the room.
				FVector2D DoorCentre = FVector2D::ZeroVector;
				for (const int32 S : Room.UsedSockets) { DoorCentre += Module.Sockets[S].Location; }
				DoorCentre = Room.UsedSockets.IsEmpty() ? Module.Center : DoorCentre / Room.UsedSockets.Num();
				double Best = -1.0;
				for (int32 S = 0; S < P.Used.Num(); ++S)
				{
					const double D = FVector2D::DistSquared(Module.Sockets[S].Location, DoorCentre);
					if (!P.Used[S] && D > Best + 1e-3)
					{
						Best = D;
						Room.PortalSocket = S;
					}
				}
				check(Room.PortalSocket != INDEX_NONE); // CountNeededSockets reserved one.
			}
			if (Room.Parent != INDEX_NONE)
			{
				FMapRoomConnection& C = OutPlaced.Connections.AddDefaulted_GetRef();
				C.RoomA = Room.Parent;
				C.SocketA = P.ParentSocket;
				C.RoomB = R;
				C.SocketB = P.OwnSocket;
			}
		}
		return EPlaceResult::Success;
	}
}
