---
title: Testing and profiling
sidebar_position: 3
---

# Testing and profiling

## Automation tests

MapForge ships automation tests under the `MapForge` prefix: layout nodes, determinism, realizers, room kits, PCG, worlds, sessions, networking and the editor graph. Run them from **Tools > Session Frontend > Automation**, or headless:

```bash
UnrealEditor-Cmd.exe "<project>/<Project>.uproject" -ExecCmds="Automation RunTests MapForge;Quit" -unattended -nullrhi -nosplash -nopause
```

Several tests load the example content (for example `MFMT_Example_Forest`). If they report a missing asset, run the [example scripts](../getting-started/installation.md#create-the-example-content) first.

## Profiling

`MapForge.Profile.Examples` (an automation test) prints the generate-to-realized time of the example map types for **listen server, client and dedicated server** stacks. Add your own Map Type to it to measure it the same way.

For a full CPU capture, add Unreal Insights tracing to the run:

```bash
UnrealEditor-Cmd.exe "<project>/<Project>.uproject" -ExecCmds="Automation RunTests MapForge.Profile.Examples;Quit" -unattended -nosplash -nopause -trace=cpu,frame,bookmark
```

Generation nodes, realizer Prepare and Apply slices, and asset loads appear as named CPU timers.

## Budgets

| Budget                            | Default   | Where                                                                                        |
| --------------------------------- | --------- | -------------------------------------------------------------------------------------------- |
| Generate to realized              | under 3 s | Target; shown by the preview actor                                                           |
| Game-thread realization per frame | 12 ms     | *Realize Budget Milliseconds* in [Settings](settings.md); preview *Play Budget Milliseconds* |
| Navmesh build timeout             | 20 s      | NavMesh realizer *Build Time Out Seconds*                                                    |

The navmesh build is tied to the frame rate, because Recast starts new tile tasks only when the navigation system ticks. The NavMesh realizer's *Feed Tile Generator* (on by default) ticks the tile generator itself during realization to speed this up.

## Determinism checks

The same Map Type, variable values and seed must always give the same layout hash. The tests check this for the examples. Check your own map types by generating a seed twice in the preview actor and comparing the *Layout Hash*. See [Seeds and determinism](../concepts/determinism.md).
