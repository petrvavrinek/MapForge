---
title: Minimap data
sidebar_position: 5
---

# Minimap data

`UMapForgeMinimapSubsystem` (a world subsystem) makes textures of the map the local player is in (a picture of the layout, its **ground colours** and its **fog of war**) and lists the **markers** on it. It has no look and no widget: your game draws the textures with its own material.

Turn it on in **Project Settings > Plugins > MapForge > Enable Minimap**. It works with every Map Type and needs no change of the generation graph.

## Textures

All cover the bounds of the layout. They are linear, except **GroundTexture**, which is sRGB.

| Texture           | Channel | Meaning                                                                                                             |
| ----------------- | ------- | ------------------------------------------------------------------------------------------------------------------- |
| **MapTexture**    | R       | Floor: inside the [boundary](../graph/nodes/domain-and-sampling.md) and not in a wall (`WallSDF` mask). 0.5 = edge. |
|                   | G       | 1 = road, 0.63 = trail                                                                                              |
|                   | B       | Rivers and lakes                                                                                                    |
|                   | A       | Cliffs (`Cliff` mask)                                                                                               |
| **GroundTexture** | RGB     | Colour of the region, see [Ground colours](#ground-colours)                                                         |
|                   | A       | 1 = the theme has a colour here. RGB is black where it has none (premultiplied)                                     |
| **FogTexture**    | R       | Explored: seen at least once                                                                                        |
|                   | G       | Visible now; fades out towards the view radius                                                                      |

Walls block the view, so a room stays hidden until the player looks into it. Cliffs, trees and prefabs do not block it.

## Ground colours

**Minimap Ground Colors** of the [Theme](../realization/themes.md) gives regions a colour by tag, for example green for `MapForge.Region.Clearing`. The first entry whose tag a region has wins; put a parent tag such as `MapForge.Region` last as the default. Ground without an entry has alpha 0, so your material can draw its own floor colour there: `GroundTexture.rgb + FloorColor * (1 - GroundTexture.a)`.

## Drawing it

`SetMaterialParameters(Material)` sets these parameters of a dynamic material:

| Parameter                                         | Type    | Value                                                                             |
| ------------------------------------------------- | ------- | --------------------------------------------------------------------------------- |
| `MapTexture`, `GroundTexture`, `FogTexture`       | Texture | The textures above                                                                |
| `MapTransform`, `GroundTransform`, `FogTransform` | Vector  | Map position to texture coordinate: `UV = Position * Transform.zw + Transform.xy` |

A **map position** is a location in the layout in cm; `WorldToMap` converts world locations. Call `SetMaterialParameters` again when `OnMapChanged` fires: the textures are new for every map.

```cpp
UMapForgeMinimapSubsystem* Minimap = GetWorld()->GetSubsystem<UMapForgeMinimapSubsystem>();
Minimap->OnMapChanged.AddUObject(this, &UMyMinimapWidget::HandleMapChanged);

void UMyMinimapWidget::HandleMapChanged()
{
    if (Minimap->HasMap())
    {
        Minimap->SetMaterialParameters(MapImage->GetDynamicMaterial());
    }
}
```

## Markers

`GetMarkers()` returns what the player may see now, each with a **tag** and a map position:

| Source                         | Tag                             | Shown                         |
| ------------------------------ | ------------------------------- | ----------------------------- |
| Portals                        | Kind (`MapForge.Portal.*`)      | Once explored                 |
| POIs                           | Type (`MapForge.POI.*`)         | Once explored                 |
| Anchors, also those in prefabs | Tag (`MapForge.Anchor.*`)       | Once explored                 |
| Actors with a marker component | **Marker Tag** of the component | Depends on its **Visibility** |

Most anchors mean nothing to a player. Keep a table from tag to symbol in your widget and draw only the tags it has.

To show any other actor, add a **MapForge Minimap Marker** component to it and choose a tag. **Visibility** is *Explored* (its place was seen once), *In Sight* (only while the player sees its place) or *Always*. Set **Show Marker** to false to hide it while playing.

### Done places

When nothing is left to do at a place, for example after a camp was cleared, call `AMapForgeInstance::SetElementDone(Id)` on the server. Its marker then has **Done** set for every player in the map. It is not saved: an anchor handler that finds the place done in its [session state](sessions.md) sets it again when it spawns.

### Other players

`GetOtherPlayers()` returns the map position of the other players in the same map. It also covers players too far away for their pawns to be replicated; those are refreshed about once a second. `IsExplored(WorldLocation)` answers for any other place.

## Pausing the exploration

`SetExplorationPaused(true)` stops the player on this machine from uncovering the map, for example while a dead player watches the others. What was explored stays shown, but nothing is in sight. The pause is not saved.

## Saving

The fog of every visited map is kept for the whole session and is part of the [session save](sessions.md#saving-and-loading) (`FMapForgeSessionSave::Exploration`). If the layout of a map changed since the save, its fog starts again.

The fog belongs to the **first local player of each machine**. A save contains the fog of the machine that saves, so remote clients start with a hidden map when they join again.

## Settings

| Setting                  | Default | Description                                                                |
| ------------------------ | ------- | -------------------------------------------------------------------------- |
| Enable Minimap           | false   | Makes the textures.                                                        |
| Minimap Cell Size        | 50 cm   | Size of one pixel of the map picture.                                      |
| Minimap Max Size         | 1024    | Most pixels on one side of the map picture. Larger maps get larger pixels. |
| Minimap Fog Cell Size    | 100 cm  | Size of one fog cell.                                                      |
| Minimap View Radius      | 2000 cm | How far the player uncovers the map.                                       |
| Minimap Fog Fade Seconds | 0.5     | Seconds in which the fog opens and closes.                                 |
