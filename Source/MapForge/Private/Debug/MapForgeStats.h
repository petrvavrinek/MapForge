#pragma once

#include "CoreMinimal.h"
#include "Stats/Stats.h"

// `stat MapForge`. Counters are summed over every world of the process (PIE server + clients).
DECLARE_STATS_GROUP(TEXT("MapForge"), STATGROUP_MapForge, STATCAT_Advanced);

DECLARE_CYCLE_STAT_EXTERN(TEXT("Subsystem tick"), STAT_MapForge_SubsystemTick, STATGROUP_MapForge, );
DECLARE_CYCLE_STAT_EXTERN(TEXT("Realization step"), STAT_MapForge_RealizationStep, STATGROUP_MapForge, );
DECLARE_CYCLE_STAT_EXTERN(TEXT("Generate (worker)"), STAT_MapForge_Generate, STATGROUP_MapForge, );
DECLARE_CYCLE_STAT_EXTERN(TEXT("Debug overlay"), STAT_MapForge_DebugOverlay, STATGROUP_MapForge, );

DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Server instances live"), STAT_MapForge_LiveInstances, STATGROUP_MapForge, );
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Server instances generating"), STAT_MapForge_GeneratingInstances, STATGROUP_MapForge, );
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Client copies"), STAT_MapForge_ClientInstances, STATGROUP_MapForge, );
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Instances realizing"), STAT_MapForge_RealizingInstances, STATGROUP_MapForge, );
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Players travelling"), STAT_MapForge_Travellers, STATGROUP_MapForge, );
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Map Types pre-warming"), STAT_MapForge_Prewarms, STATGROUP_MapForge, );

DECLARE_FLOAT_COUNTER_STAT_EXTERN(TEXT("Realization apply ms (frame)"), STAT_MapForge_RealizationApplyMs, STATGROUP_MapForge, );
DECLARE_FLOAT_COUNTER_STAT_EXTERN(TEXT("Realization budget ms"), STAT_MapForge_RealizationBudgetMs, STATGROUP_MapForge, );
