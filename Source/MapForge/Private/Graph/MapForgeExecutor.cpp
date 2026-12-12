#include "Graph/MapForgeExecutor.h"

#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeInspect.h"
#include "Debug/MapForgeStats.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Graph/MapForgeNodeContext.h"
#include "Layout/MapForgeLayoutHash.h"
#include "Tasks/Task.h"

const TCHAR* UE::MapForge::GenerateStatusToString(EMapForgeGenerateStatus Status)
{
	switch (Status)
	{
	case EMapForgeGenerateStatus::Success: return TEXT("Success");
	case EMapForgeGenerateStatus::Failed: return TEXT("Failed");
	case EMapForgeGenerateStatus::Cancelled: return TEXT("Cancelled");
	default: return TEXT("Error");
	}
}

namespace UE::MapForge::Private
{
	enum class ENodeRunState : uint8
	{
		NotRun,
		Success,
		Fail,
		Error
	};

	struct FNodeRun
	{
		ENodeRunState State = ENodeRunState::NotRun;
		double Milliseconds = 0.0;
		FString ResultSummary;
		TArray<FMapForgeDiagnostic> Diagnostics;
		TArray<FMapForgeDebugShape> DebugShapes;
	};

	enum class EAttemptResult : uint8
	{
		Success,
		Fail,
		Error,
		Cancelled
	};

	class FAttempt
	{
	public:
		FAttempt(const FMapForgeCompiledGraph& InGraph, TConstArrayView<double> InParameters, int32 InSeed, int32 InAttempt, const std::atomic<bool>* InCancelFlag, bool bInCaptureInspectShapes)
			: Graph(InGraph), Parameters(InParameters), Seed(InSeed), Attempt(InAttempt), CancelFlag(InCancelFlag), bCaptureInspectShapes(bInCaptureInspectShapes)
		{
			Slots.SetNum(Graph.NumSlots);
			Runs.SetNum(Graph.Nodes.Num());
		}

		/** Subgraph runs: data of the Subgraph Input nodes, set before Run. */
		void SetSlot(int32 Slot, TSharedPtr<const FMapForgePinData> Data)
		{
			if (Slots.IsValidIndex(Slot))
			{
				Slots[Slot] = MoveTemp(Data);
			}
		}

		EAttemptResult Run(bool bParallel)
		{
			if (bParallel)
			{
				TArray<UE::Tasks::FTask> Tasks;
				Tasks.SetNum(Graph.Nodes.Num());
				for (int32 Index = 0; Index < Graph.Nodes.Num(); ++Index)
				{
					TArray<UE::Tasks::FTask, TInlineAllocator<4>> Prerequisites;
					for (const int32 Upstream : Graph.Nodes[Index].Upstream)
					{
						Prerequisites.Add(Tasks[Upstream]);
					}
					Tasks[Index] = UE::Tasks::Launch(TEXT("MapForgeNode"), [this, Index] { RunNode(Index); }, Prerequisites);
				}
				UE::Tasks::Wait(Tasks, FTimespan::MaxValue());
			}
			else
			{
				for (int32 Index = 0; Index < Graph.Nodes.Num(); ++Index)
				{
					RunNode(Index);
				}
			}

			// Decide from the run states in topological order, never from completion order.
			if (IsCancelled()) { return EAttemptResult::Cancelled; }
			bool bAnyNotRun = false;
			for (const FNodeRun& R : Runs)
			{
				if (R.State == ENodeRunState::Error) { return EAttemptResult::Error; }
			}
			for (const FNodeRun& R : Runs)
			{
				if (R.State == ENodeRunState::Fail) { return EAttemptResult::Fail; }
				bAnyNotRun |= R.State == ENodeRunState::NotRun;
			}
			return bAnyNotRun ? EAttemptResult::Error : EAttemptResult::Success;
		}

		TSharedPtr<const FMapForgePinData> GetSlot(int32 Slot) const { return Slots.IsValidIndex(Slot) ? Slots[Slot] : nullptr; }

		TArray<FNodeRun> Runs;

	private:
		bool IsCancelled() const { return CancelFlag && CancelFlag->load(std::memory_order_relaxed); }

		void RunNode(int32 Index)
		{
			if (bAbort.load(std::memory_order_acquire) || IsCancelled())
			{
				return;
			}

			const FMapForgeCompiledNode& Node = Graph.Nodes[Index];
			FNodeRun& RunData = Runs[Index];
			if (Node.bIsSubgraphInput)
			{
				// Filled by RunSubgraph before the run.
				RunData.State = ENodeRunState::Success;
				return;
			}

			FMapForgeNodeContext Ctx(Graph, Index, Slots, Parameters, Seed, Attempt, CancelFlag);

			const double Start = FPlatformTime::Seconds();
			EMapForgeNodeResult Result;
			{
				TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*Node.Title);
				Result = Node.Node->Execute(Ctx);
			}
			RunData.Milliseconds = (FPlatformTime::Seconds() - Start) * 1000.0;

			if (Result == EMapForgeNodeResult::Success)
			{
				if (Ctx.HasReportedErrors())
				{
					Result = EMapForgeNodeResult::Error;
				}
				for (const FMapForgeCompiledOutput& Output : Node.Outputs)
				{
					if (!Slots[Output.Slot].IsValid())
					{
						Ctx.Error(FString::Printf(TEXT("Node returned Success but did not set output '%s'."), *Output.Name.ToString()));
						Result = EMapForgeNodeResult::Error;
					}
				}
			}

			RunData.Diagnostics = Ctx.TakeDiagnostics();
			RunData.DebugShapes = Ctx.TakeDebugShapes();
			if (Result == EMapForgeNodeResult::Success)
			{
				TArray<FString> Summary;
				for (const FMapForgeCompiledOutput& Output : Node.Outputs)
				{
					const FMapForgePinData& Data = *Slots[Output.Slot];
					Summary.Add(UE::MapForge::Inspect::Describe(Data));
					if (bCaptureInspectShapes)
					{
						UE::MapForge::Inspect::MakeShapes(Data, Node.Guid, RunData.DebugShapes);
					}
				}
				RunData.ResultSummary = FString::Join(Summary, TEXT(", "));
			}
			switch (Result)
			{
			case EMapForgeNodeResult::Success:
				RunData.State = ENodeRunState::Success;
				break;
			case EMapForgeNodeResult::Fail:
				RunData.State = ENodeRunState::Fail;
				bAbort.store(true, std::memory_order_release);
				break;
			default:
				RunData.State = ENodeRunState::Error;
				bAbort.store(true, std::memory_order_release);
				break;
			}
		}

		const FMapForgeCompiledGraph& Graph;
		TConstArrayView<double> Parameters;
		int32 Seed;
		int32 Attempt;
		const std::atomic<bool>* CancelFlag;
		bool bCaptureInspectShapes = false;
		/** One slot per output pin. Each slot is written by exactly one node, before its consumers start. */
		TArray<TSharedPtr<const FMapForgePinData>> Slots;
		std::atomic<bool> bAbort = false;
	};
}

FMapForgeGenerateResult FMapForgeExecutor::Generate(const FMapForgeGenerateRequest& Request)
{
	using namespace UE::MapForge::Private;

	TRACE_CPUPROFILER_EVENT_SCOPE(MapForgeGenerate);
	SCOPE_CYCLE_COUNTER(STAT_MapForge_Generate);
	const double StartTime = FPlatformTime::Seconds();
	FMapForgeGenerateResult Result;
	auto Finish = [&Result, StartTime](EMapForgeGenerateStatus Status) -> FMapForgeGenerateResult
	{
		Result.Status = Status;
		Result.TotalMilliseconds = (FPlatformTime::Seconds() - StartTime) * 1000.0;
		return MoveTemp(Result);
	};

	if (!Request.Graph.IsValid() || Request.Graph->OutputSlot == INDEX_NONE)
	{
		FMapForgeDiagnostic& D = Result.Diagnostics.AddDefaulted_GetRef();
		D.Severity = EMapForgeSeverity::Error;
		D.Message = TEXT("Generate called without a valid compiled graph.");
		return Finish(EMapForgeGenerateStatus::Error);
	}

	const FMapForgeCompiledGraph& Graph = *Request.Graph;
	const TArray<double> Parameters = Graph.ResolveParameters(Request.ParameterOverrides, Result.Diagnostics);
	const std::atomic<bool>* CancelFlag = Request.CancelFlag.Get();
	const int32 MaxAttempts = FMath::Max(Request.MaxAttempts, 1);

	for (int32 Attempt = 0; Attempt < MaxAttempts; ++Attempt)
	{
		Result.Attempts = Attempt + 1;

		FAttempt Run(Graph, Parameters, Request.Seed, Attempt, CancelFlag, Request.bCaptureInspectShapes);
		const EAttemptResult AttemptResult = Run.Run(Request.bParallel);

		Result.NodeTimings.Reset();
		Result.DebugShapes.Reset();
		for (int32 Index = 0; Index < Graph.Nodes.Num(); ++Index)
		{
			FNodeRun& NodeRun = Run.Runs[Index];
			Result.Diagnostics.Append(MoveTemp(NodeRun.Diagnostics));
			Result.DebugShapes.Append(MoveTemp(NodeRun.DebugShapes));
			if (NodeRun.State != ENodeRunState::NotRun)
			{
				Result.NodeTimings.Add({ Graph.Nodes[Index].Guid, Graph.Nodes[Index].Title, NodeRun.Milliseconds, MoveTemp(NodeRun.ResultSummary) });
			}
		}

		switch (AttemptResult)
		{
		case EAttemptResult::Success:
		{
			if (Request.bRecordProducers)
			{
				// Graph.Nodes is in topological order: the first node outputting an id created it.
				for (const FMapForgeCompiledNode& Node : Graph.Nodes)
				{
					for (const FMapForgeCompiledOutput& Out : Node.Outputs)
					{
						if (const TSharedPtr<const FMapForgePinData> Data = Run.GetSlot(Out.Slot))
						{
							UE::MapForge::Inspect::ForEachElementId(*Data, [&](const FMapForgeId& Id)
							{
								if (Id.IsValid() && !Result.ElementProducers.Contains(Id))
								{
									Result.ElementProducers.Add(Id, Node.Title);
								}
							});
						}
					}
				}
			}
			const TSharedPtr<const FMapForgeLayoutData> Output = StaticCastSharedPtr<const FMapForgeLayoutData>(Run.GetSlot(Graph.OutputSlot));
			Result.Layout = Output->Layout;
			FMapLayoutHeader& Header = Result.Layout.Header;
			Header.Seed = Request.Seed;
			Header.MapTypeId = Request.MapTypeId;
			Header.GraphVersion = Graph.GraphVersion;
			Header.Attempt = Attempt;
			UE::MapForge::QuantizeLayout(Result.Layout);
			Header.LayoutHash = UE::MapForge::ComputeLayoutHash(Result.Layout);
			return Finish(EMapForgeGenerateStatus::Success);
		}
		case EAttemptResult::Fail:
			continue;
		case EAttemptResult::Cancelled:
			return Finish(EMapForgeGenerateStatus::Cancelled);
		default:
			return Finish(EMapForgeGenerateStatus::Error);
		}
	}

	FMapForgeDiagnostic& D = Result.Diagnostics.AddDefaulted_GetRef();
	D.Severity = EMapForgeSeverity::Error;
	D.Message = FString::Printf(TEXT("Generation failed validation on all %d attempts (seed %d)."), MaxAttempts, Request.Seed);
	return Finish(EMapForgeGenerateStatus::Failed);
}

FMapForgeSubgraphRun FMapForgeExecutor::RunSubgraph(const FMapForgeCompiledGraph& Graph, TConstArrayView<TSharedPtr<const FMapForgePinData>> Inputs,
	TConstArrayView<double> Parameters, int32 Seed, int32 Attempt, const std::atomic<bool>* CancelFlag)
{
	using namespace UE::MapForge::Private;

	FMapForgeSubgraphRun Out;
	if (!Graph.bIsSubgraph || Inputs.Num() != Graph.SubgraphInputs.Num() || Parameters.Num() != Graph.Parameters.Num())
	{
		FMapForgeDiagnostic& D = Out.Diagnostics.AddDefaulted_GetRef();
		D.Severity = EMapForgeSeverity::Error;
		D.Message = FString::Printf(TEXT("RunSubgraph: %s is not a subgraph or got mismatched inputs/parameters."), *Graph.GraphName);
		return Out;
	}

	// Nested runs stay on the calling (worker) thread: inner graphs are small, and the order is fixed anyway.
	FAttempt Run(Graph, Parameters, Seed, Attempt, CancelFlag, /*bCaptureInspectShapes*/ false);
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		Run.SetSlot(Graph.SubgraphInputs[Index].Slot, Inputs[Index]);
	}
	const EAttemptResult AttemptResult = Run.Run(/*bParallel*/ false);

	for (FNodeRun& NodeRun : Run.Runs)
	{
		Out.Diagnostics.Append(MoveTemp(NodeRun.Diagnostics));
		Out.DebugShapes.Append(MoveTemp(NodeRun.DebugShapes));
	}

	switch (AttemptResult)
	{
	case EAttemptResult::Success:
		Out.Result = EMapForgeNodeResult::Success;
		for (const FMapForgeCompiledInterfacePin& Pin : Graph.SubgraphOutputs)
		{
			Out.Outputs.Add(Run.GetSlot(Pin.Slot));
		}
		break;
	case EAttemptResult::Fail:
		Out.Result = EMapForgeNodeResult::Fail;
		break;
	default:
		// Cancelled runs are reported as errors here; the outer executor sees the cancel flag itself.
		Out.Result = EMapForgeNodeResult::Error;
		break;
	}
	return Out;
}
