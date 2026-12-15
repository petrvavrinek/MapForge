---
title: Height
sidebar_position: 5
---

<!-- Generated from the node headers by the docs generator; edit the C++ comments, not this table. -->

# Height

The heightfield is a chunked vertex grid. Noise Height creates it; the other nodes shape it: terraces and cliffs, roads levelled into it, riverbeds carved, flat pads under POIs and portals, and a raised rim around the playable area.

Numeric settings can be bound to a graph parameter, so Map Types and world nodes can override them (see [Parameters and subgraphs](../parameters-and-subgraphs.md)). Distances are in centimetres unless stated.

## Noise Height

Heightfield over the domain bounds from fBm (or ridged) noise with optional domain warp.

**Inputs:** `Domain` (Domain)  
**Outputs:** `HeightField` (HeightField)

| Setting         | Type  | Default | Description                                                          |
| --------------- | ----- | ------- | -------------------------------------------------------------------- |
| Cell Size       | float | 100     | Grid spacing, cm.                                                    |
| Chunk Size      | float | 6400    | Chunk side, cm (rounded to whole cells). Matches realization chunks. |
| Base Height     | float | 0       | Height offset, cm.                                                   |
| Amplitude       | float | 1500    | Peak deviation from BaseHeight, cm.                                  |
| Wavelength      | float | 20000   | Size of the largest features, cm.                                    |
| Octaves         | int   | 5       |                                                                      |
| Lacunarity      | float | 2       |                                                                      |
| Gain            | float | 0.5     | Amplitude multiplier per octave.                                     |
| Ridged          | bool  | false   | Ridged octaves: sharp crests and valleys.                            |
| Warp Strength   | float | 3000    | Domain warp offset, cm. 0 = off.                                     |
| Warp Wavelength | float | 30000   |                                                                      |

## Plateaus / Cliffs

Terraces (Diablo-like plateaus) where a coverage noise allows them. Outputs a Cliff mask (1 = riser steeper than CliffSlope) that Route Paths and Require Reachable use as a blocker.

**Inputs:** `HeightField` (HeightField)  
**Outputs:** `HeightField` (HeightField), `CliffMask` (Mask)

| Setting             | Type  | Default | Description                                                                    |
| ------------------- | ----- | ------- | ------------------------------------------------------------------------------ |
| Step Height         | float | 500     | Height of one terrace step, cm.                                                |
| Riser Fraction      | float | 0.15    | Fraction of each step's height range used by its riser (small = sharp cliffs). |
| Strength            | float | 1       | 0 = no change, 1 = full terraces where covered.                                |
| Coverage Threshold  | float | 0.5     | Terraces only where coverage noise (0..1) exceeds this (0 = everywhere).       |
| Coverage Wavelength | float | 30000   |                                                                                |
| Coverage Blend      | float | 0.08    | Coverage noise range over which terraces fade in.                              |
| Cliff Slope         | float | 0.9     | Rise / run above which the Cliff mask is 1.                                    |
| Cliff Mask Name     | name  | Cliff   |                                                                                |

## Carve Paths

Flattens roads and carves riverbeds/lakes into the heightfield.

**Inputs:** `HeightField` (HeightField), `Paths` (Paths)  
**Outputs:** `HeightField` (HeightField)

| Setting  | Type                  | Default | Description                                     |
| -------- | --------------------- | ------- | ----------------------------------------------- |
| Profiles | array of CarveProfile |         | Paths whose type has no profile are not carved. |

### Carve Profile

How Carve Paths treats one path type.

| Setting           | Type      | Default | Description                                                                                                                                                                                       |
| ----------------- | --------- | ------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Type              | tag       |         |                                                                                                                                                                                                   |
| Mode              | CarveMode | Flatten | Values: **Flatten**: Level the ground across the path to its smoothed height profile (roads); **Channel**: Cut a channel with a bank profile; the water line never rises along the flow or above either bank (rivers, lakes). |
| Blend Distance    | float     | 800     | Flatten: blend from the path edge back to the terrain, cm. Channel: bank width, cm.                                                                                                               |
| Depth             | float     | 250     | Channel: bed depth below the water line, cm.                                                                                                                                                      |
| Profile Smoothing | float     | 2500    | Length of the moving average applied to the height profile along the path, cm.                                                                                                                    |
| Priority          | int       | 0       | Lower first. Rivers usually carve after roads so the river wins at crossings (bridges).                                                                                                           |

## Flatten Footprints

Flat pads under POI footprints and portals, blended into the terrain.

**Inputs:** `HeightField` (HeightField), `POIs` (POIs, optional), `Portals` (Portals, optional)  
**Outputs:** `HeightField` (HeightField)

| Setting       | Type  | Default | Description                        |
| ------------- | ----- | ------- | ---------------------------------- |
| Blend Radius  | float | 1500    | cm.                                |
| Portal Radius | float | 900     | Pad radius around each portal, cm. |

## Edge Rim

Raises (or lowers) the ground outside the organic boundary to frame the playable area.

**Inputs:** `HeightField` (HeightField), `Domain` (Domain)  
**Outputs:** `HeightField` (HeightField)

| Setting          | Type  | Default | Description                                                            |
| ---------------- | ----- | ------- | ---------------------------------------------------------------------- |
| Rim Height       | float | 2500    | Offset at full rim, cm. Negative lowers (cliff drop).                  |
| Rim Width        | float | 3000    | Distance outside the boundary at which the full offset is reached, cm. |
| Inner Falloff    | float | 300     | The rise starts this far inside the boundary, cm.                      |
| Noise Amount     | float | 0.35    | Relative noise on the offset (0..1).                                   |
| Noise Wavelength | float | 5000    |                                                                        |
