"""Creates (or refreshes) the MapForge example content.

    /MapForge/Materials                     master materials (the realizers load their defaults from here)
        M_MapForge_Terrain                  master terrain material (blends layers by mesh weights)
        M_MapForge_Water                    basic translucent water
        M_MapForge_Rock                     placeholder rock for cliff pieces
        M_MapForge_Simple                   flat colour material for placeholder props and scatter
        M_MapForge_CaveWall                 rock wall material with the player cut-away (UMapForgeCutawayComponent)

    /MapForge/Examples/Shared               content used by several examples
        MFH_Example_Debug                   anchor handler set: debug markers
        Materials/MI_MapForge_Tree, _Grass, _Wood, _Cloth   flat colour instances of M_MapForge_Simple
        Prefabs/BP_MapForge_Camp, BP_MapForge_Shrine        Blueprint POI prefabs with anchor markers
        Prefabs/LV_MapForge_Ruins           Level Instance POI prefab (anchor marker actor inside)

    /MapForge/Examples/Basic                MFG_Example_Basic (bounds, regions, height) and MFMT_Example_Basic

    /MapForge/Examples/Forest               outdoor forest
        MFG_Example_Forest                  graph (built in C++ by UMapForgeExampleLibrary::BuildForestExampleGraph)
        MFT_Example_Forest                  theme: terrain/water materials, placeholder cliffs, prefabs, scatter
        MFMT_Example_Forest                 map type
        MI_MapForge_Terrain_Forest          forest instance of the master terrain material
        PCG/PCG_MapForge_ForestScatter, _MeadowScatter, _ClearingScatter   example PCG graphs
        MapForge_ForestSandbox              level with a MapForge preview actor (Stage = Full)

    /MapForge/Examples/Cave                 cave (Cave Walls + Anchor Lights, no water/roads/cliffs)
        MFG_Example_Cave                    graph (built in C++ by UMapForgeExampleLibrary::BuildCaveExampleGraph)
        MFT_Example_Cave, MFMT_Example_Cave theme (dark floor, cave walls, camp prefab, cave scatter) and map type
        MI_MapForge_Terrain_Cave            dark cave floor instance of the master terrain material
        PCG_MapForge_CaveScatter            stalagmites along the walls, debris on the floor
        MapForge_CaveSandbox                level with a preview actor for the cave

    /MapForge/Examples/Crypt                room-kit crypt (no terrain / water / roads / cliffs / scatter)
        MFG_Example_Crypt                   graph (Room Grammar -> Place Room Modules -> validation)
        MFT_Example_Crypt, MFMT_Example_Crypt   theme (lights only: the modules carry their own visuals) and map type
        MFRK_Example_Crypt                  room kit (the modules + caps)
        MI_MapForge_CryptWall, _CryptFloor  crypt stone (the wall keeps the cut-away)
        Modules/MFRM_Crypt_*                room modules (UMapForgeExampleLibrary::BuildCryptExampleModule)
        Blueprints/BP_Crypt_*               room prefabs (walls + floor built from the module data) and the
                                            BP_Crypt_WallCap / BP_Crypt_DoorFrame socket pieces
        MapForge_CryptSandbox               level with a preview actor for the crypt

    /MapForge/Examples/World                MFW_Example_World: Forest -> Crypt -> DeepForest -> Boss, with Cave/Ruin
                                            side areas (built in C++ by UMapForgeExampleLibrary::BuildExampleWorld);
                                            MapForge_WorldDemo: a World Starter for it, press Play

Run in the editor (Output Log, "Cmd" dropdown):
    py "<project>/Plugins/MapForge/Scripts/create_example_content.py"
or headless:
    UnrealEditor-Cmd.exe "<project>/EOTD.uproject" -run=pythonscript -script="<this file>" -unattended -nullrhi

Safe to rerun: existing assets are reset and rebuilt in place, so references to them stay valid.
"""

import unreal

EXAMPLES = "/MapForge/Examples"
SHARED = EXAMPLES + "/Shared"
SHARED_MATERIALS = SHARED + "/Materials"
PREFABS = SHARED + "/Prefabs"
BASIC = EXAMPLES + "/Basic"
FOREST = EXAMPLES + "/Forest"
FOREST_PCG = FOREST + "/PCG"
CAVE = EXAMPLES + "/Cave"
CRYPT = EXAMPLES + "/Crypt"
CRYPT_MODULES = CRYPT + "/Modules"
CRYPT_BLUEPRINTS = CRYPT + "/Blueprints"
WORLD = EXAMPLES + "/World"
GRAPH_NAME = "MFG_Example_Basic"
MAP_TYPE_NAME = "MFMT_Example_Basic"
FOREST_GRAPH_NAME = "MFG_Example_Forest"
FOREST_MAP_TYPE_NAME = "MFMT_Example_Forest"
FOREST_THEME_NAME = "MFT_Example_Forest"
FOREST_TERRAIN_MI_NAME = "MI_MapForge_Terrain_Forest"
CAVE_GRAPH_NAME = "MFG_Example_Cave"
CAVE_THEME_NAME = "MFT_Example_Cave"
CAVE_MAP_TYPE_NAME = "MFMT_Example_Cave"
CAVE_TERRAIN_MI_NAME = "MI_MapForge_Terrain_Cave"
CAVE_LEVEL_PATH = CAVE + "/MapForge_CaveSandbox"
CRYPT_GRAPH_NAME = "MFG_Example_Crypt"
CRYPT_THEME_NAME = "MFT_Example_Crypt"
CRYPT_MAP_TYPE_NAME = "MFMT_Example_Crypt"
CRYPT_KIT_NAME = "MFRK_Example_Crypt"
CRYPT_LEVEL_PATH = CRYPT + "/MapForge_CryptSandbox"
CRYPT_ROOMS = (
    ("EntryHall", "ENTRY_HALL"), ("Chamber", "CHAMBER"), ("PillaredHall", "PILLARED_HALL"),
    ("CorridorStraight", "CORRIDOR_STRAIGHT"), ("CorridorCorner", "CORRIDOR_CORNER"), ("CorridorT", "CORRIDOR_T"),
    ("BossHall", "BOSS_HALL"), ("TreasureRoom", "TREASURE_ROOM"), ("DeadEnd", "DEAD_END"), ("ExitStairs", "EXIT_STAIRS"),
)
MATERIALS = "/MapForge/Materials"
CLIFF_MESH = "/Engine/BasicShapes/Cube"
LEVEL_PATH = FOREST + "/MapForge_ForestSandbox"
WORLD_LEVEL_PATH = WORLD + "/MapForge_WorldDemo"
HANDLER_SET_NAME = "MFH_Example_Debug"
WORLD_NAME = "MFW_Example_World"
RUINS_LEVEL_PATH = PREFABS + "/LV_MapForge_Ruins"

asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary

# Headless (-run=pythonscript) starts before the asset registry has scanned the plugin content;
# without this, existing assets look missing and create_asset refuses to overwrite them.
unreal.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous([EXAMPLES, MATERIALS], True)


def load_or_create(name, asset_class, factory, package):
    path = "{}/{}".format(package, name)
    if eal.does_asset_exist(path):
        asset = eal.load_asset(path)
        unreal.log("MapForge examples: refreshing {}".format(path))
        return asset
    unreal.log("MapForge examples: creating {}".format(path))
    return asset_tools.create_asset(name, package, asset_class, factory)


# --- Materials -------------------------------------------------------------------------------------------------------

def new_material(name):
    """Material asset with an empty graph (existing assets are cleared and rebuilt in place)."""
    material = load_or_create(name, unreal.Material, unreal.MaterialFactoryNew(), MATERIALS)
    mel.delete_all_material_expressions(material)
    return material


def expr(material, cls, x, y, **props):
    e = mel.create_material_expression(material, cls, x, y)
    for key, value in props.items():
        e.set_editor_property(key, value)
    return e


def scalar(material, name, value, x, y, group="MapForge"):
    return expr(material, unreal.MaterialExpressionScalarParameter, x, y, parameter_name=name, default_value=value, group=group)


def vector(material, name, color, x, y, group="MapForge"):
    return expr(material, unreal.MaterialExpressionVectorParameter, x, y, parameter_name=name,
                default_value=unreal.LinearColor(color[0], color[1], color[2], 1.0), group=group)


def link(a, a_out, b, b_in):
    if not mel.connect_material_expressions(a, a_out, b, b_in):
        raise RuntimeError("connect failed: {} -> {}".format(a_out, b_in))


def to_output(e, out, prop):
    if not mel.connect_material_property(e, out, prop):
        raise RuntimeError("connect to material output failed: {}".format(prop))


def finish_material(material):
    mel.layout_material_expressions(material)
    mel.recompile_material(material)
    eal.save_loaded_asset(material, only_if_is_dirty=False)


# Layer name, default colour (linear). Order = blend order in the Custom node below.
TERRAIN_LAYERS = [
    ("Base", (0.10, 0.17, 0.05)),       # forest floor
    ("Region1", (0.17, 0.24, 0.07)),    # theme region layer 1 (forest: Clearing, grassy)
    ("Region2", (0.06, 0.10, 0.04)),    # theme region layer 2 (forest: DenseForest, moss)
    ("Region3", (0.08, 0.09, 0.05)),    # theme region layer 3 (forest: Swamp, murky)
    ("Region4", (0.12, 0.12, 0.10)),    # theme region layer 4 (forest: Rim, stony)
    ("Bank", (0.13, 0.10, 0.07)),       # riverbank / water bed (vertex colour B)
    ("Rock", (0.17, 0.16, 0.15)),       # steep slopes (vertex colour A)
    ("Trail", (0.22, 0.17, 0.10)),      # trails (vertex colour G)
    ("Road", (0.27, 0.22, 0.15)),       # roads (vertex colour R)
]

TERRAIN_BLEND_HLSL = """// MapForge terrain blend. Weights come from the Terrain realizer's mesh data:
//   vertex colour R road, G trail, B riverbank, A rock; UV1 = region layers 1/2, UV2 = region layers 3/4.
// Region layers blend softly (the realizer already blurred them). Path / bank / rock weights are
// sharpened around 0.5 with a noise offset so their edges look ragged instead of smeared.
float3 c = Base;
c = lerp(c, Region1, saturate(Regions12.x));
c = lerp(c, Region2, saturate(Regions12.y));
c = lerp(c, Region3, saturate(Regions34.x));
c = lerp(c, Region4, saturate(Regions34.y));
float n = (Noise - 0.5) * BlendNoise;
c = lerp(c, Bank,  saturate((BankW  + n - 0.5) * BlendSharpness + 0.5));
c = lerp(c, Rock,  saturate((RockW  + n - 0.5) * BlendSharpness + 0.5));
c = lerp(c, Trail, saturate((TrailW + n - 0.5) * BlendSharpness + 0.5));
c = lerp(c, Road,  saturate((RoadW  + n - 0.5) * BlendSharpness + 0.5));
return c * lerp(1.0 - MacroVariation, 1.0 + MacroVariation, Noise);
"""


def build_terrain_material():
    """Master terrain material. Artists replace it by pointing the theme's MapForge.Theme.Terrain at another material
    (or an instance of this one with textures) that reads the same vertex colour / UV channels."""
    m = new_material("M_MapForge_Terrain")
    # Layer textures tile in metres (UV0 = world-plane position in metres).
    uv0 = expr(m, unreal.MaterialExpressionTextureCoordinate, -1400, 0, coordinate_index=0)
    tiling = scalar(m, "TilingMeters", 4.0, -1400, 100)
    uv = expr(m, unreal.MaterialExpressionDivide, -1200, 0)
    link(uv0, "", uv, "A")
    link(tiling, "", uv, "B")

    custom = expr(m, unreal.MaterialExpressionCustom, 0, 0,
                  code=TERRAIN_BLEND_HLSL, output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                  description="MapForge terrain blend")
    input_names = [name for name, _ in TERRAIN_LAYERS] + ["RoadW", "TrailW", "BankW", "RockW", "Regions12", "Regions34",
                                                         "Noise", "BlendNoise", "BlendSharpness", "MacroVariation"]
    inputs = []
    for name in input_names:
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", name)
        inputs.append(ci)
    custom.set_editor_property("inputs", inputs)

    white = unreal.load_asset("/Engine/EngineResources/WhiteSquareTexture")
    for i, (name, color) in enumerate(TERRAIN_LAYERS):
        y = i * 220 - 900
        tex = expr(m, unreal.MaterialExpressionTextureSampleParameter2D, -900, y, parameter_name=name + "Texture",
                   texture=white, group="Layers", sampler_source=unreal.SamplerSourceMode.SSM_WRAP_WORLD_GROUP_SETTINGS)
        link(uv, "", tex, "UVs")
        tint = vector(m, name + "Color", color, -900, y + 120, group="Layers")
        mul = expr(m, unreal.MaterialExpressionMultiply, -600, y)
        link(tex, "RGB", mul, "A")
        link(tint, "", mul, "B")
        link(mul, "", custom, name)

    vc = expr(m, unreal.MaterialExpressionVertexColor, -600, 1100)
    for out, name in (("R", "RoadW"), ("G", "TrailW"), ("B", "BankW"), ("A", "RockW")):
        link(vc, out, custom, name)
    uv1 = expr(m, unreal.MaterialExpressionTextureCoordinate, -600, 1300, coordinate_index=1)
    uv2 = expr(m, unreal.MaterialExpressionTextureCoordinate, -600, 1400, coordinate_index=2)
    link(uv1, "", custom, "Regions12")
    link(uv2, "", custom, "Regions34")
    # Procedural noise in world space (no texture needed): ragged blend edges and macro brightness variation.
    noise = expr(m, unreal.MaterialExpressionNoise, -600, 1500, scale=0.0025, levels=4, output_min=0.0, output_max=1.0,
                 noise_function=unreal.NoiseFunction.NOISEFUNCTION_GRADIENT_ALU)
    link(noise, "", custom, "Noise")
    link(scalar(m, "BlendNoise", 0.35, -600, 1650), "", custom, "BlendNoise")
    link(scalar(m, "BlendSharpness", 4.0, -600, 1750), "", custom, "BlendSharpness")
    link(scalar(m, "MacroVariation", 0.15, -600, 1850), "", custom, "MacroVariation")

    to_output(custom, "", unreal.MaterialProperty.MP_BASE_COLOR)
    to_output(scalar(m, "Roughness", 0.9, -300, 400), "", unreal.MaterialProperty.MP_ROUGHNESS)
    to_output(scalar(m, "Specular", 0.3, -300, 500), "", unreal.MaterialProperty.MP_SPECULAR)
    finish_material(m)
    return m


CAVE_CUTAWAY_HLSL = """// MapForge cave wall cut-away (UMapForgeCutawayComponent feeds the parameters every frame).
// Inside CutawayRadius of CutawayCenter (with a CutawaySoftness wide fade), everything above the world height
// CutawayHeight is cut, so walls and rock never hide the player from the steep camera. Radius 0 = no cut.
float d = length(WorldPos.xy - Center.xy);
float radial = saturate((Radius - d) / max(Softness, 1.0));
float vertical = saturate((WorldPos.z - Height) / 40.0);
// Dithered fade (interleaved gradient noise per pixel; temporal AA smooths it): opacity mask clip at 0.5.
float2 px = floor(Parameters.SvPosition.xy);
float dither = frac(52.9829189 * frac(dot(px, float2(0.06711056, 0.00583715))));
return (1.0 - radial * vertical) - dither + 0.5;
"""


def build_cave_wall_material():
    """Rock for the Cave Walls realizer: world-space noise colour (no UVs needed) and the dithered player cut-away.
    A replacement wall material only needs the same four parameters and an opacity mask to keep the cut-away."""
    m = new_material("M_MapForge_CaveWall")
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
    m.set_editor_property("opacity_mask_clip_value", 0.5)
    noise = expr(m, unreal.MaterialExpressionNoise, -900, 0, scale=0.006, levels=5, output_min=0.55, output_max=1.2,
                 noise_function=unreal.NoiseFunction.NOISEFUNCTION_GRADIENT_ALU)
    mul = expr(m, unreal.MaterialExpressionMultiply, -500, 0)
    link(vector(m, "RockColor", (0.075, 0.068, 0.062), -900, 200), "", mul, "A")
    link(noise, "", mul, "B")
    to_output(mul, "", unreal.MaterialProperty.MP_BASE_COLOR)
    to_output(scalar(m, "Roughness", 0.92, -500, 200), "", unreal.MaterialProperty.MP_ROUGHNESS)

    custom = expr(m, unreal.MaterialExpressionCustom, -500, 500, code=CAVE_CUTAWAY_HLSL,
                  output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT1, description="MapForge cave cut-away")
    inputs = []
    for name in ("WorldPos", "Center", "Radius", "Height", "Softness"):
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", name)
        inputs.append(ci)
    custom.set_editor_property("inputs", inputs)
    link(expr(m, unreal.MaterialExpressionWorldPosition, -900, 400), "", custom, "WorldPos")
    link(vector(m, "CutawayCenter", (0.0, 0.0, 0.0), -900, 500, group="Cutaway"), "", custom, "Center")
    link(scalar(m, "CutawayRadius", 0.0, -900, 650, group="Cutaway"), "", custom, "Radius")
    link(scalar(m, "CutawayHeight", 0.0, -900, 750, group="Cutaway"), "", custom, "Height")
    link(scalar(m, "CutawaySoftness", 250.0, -900, 850, group="Cutaway"), "", custom, "Softness")
    to_output(custom, "", unreal.MaterialProperty.MP_OPACITY_MASK)
    finish_material(m)
    return m


def build_water_material():
    m = new_material("M_MapForge_Water")
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property("translucency_lighting_mode", unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
    to_output(vector(m, "WaterColor", (0.015, 0.05, 0.06), -600, 0), "", unreal.MaterialProperty.MP_BASE_COLOR)
    to_output(scalar(m, "Roughness", 0.05, -600, 150), "", unreal.MaterialProperty.MP_ROUGHNESS)
    to_output(scalar(m, "Specular", 0.6, -600, 250), "", unreal.MaterialProperty.MP_SPECULAR)
    # Soft shoreline: opacity fades where the surface meets the ground.
    fade = expr(m, unreal.MaterialExpressionDepthFade, -300, 350)
    link(scalar(m, "Opacity", 0.85, -600, 350), "", fade, "Opacity")
    link(scalar(m, "ShoreFadeDistance", 120.0, -600, 450), "", fade, "FadeDistance")
    to_output(fade, "", unreal.MaterialProperty.MP_OPACITY)
    finish_material(m)
    return m


def build_rock_material():
    """Placeholder rock for the cliff kit (the example uses engine cubes as cliff pieces)."""
    m = new_material("M_MapForge_Rock")
    noise = expr(m, unreal.MaterialExpressionNoise, -900, 0, scale=0.01, levels=4, output_min=0.6, output_max=1.15,
                 noise_function=unreal.NoiseFunction.NOISEFUNCTION_GRADIENT_ALU)
    mul = expr(m, unreal.MaterialExpressionMultiply, -500, 0)
    link(vector(m, "RockColor", (0.16, 0.15, 0.14), -900, 200), "", mul, "A")
    link(noise, "", mul, "B")
    to_output(mul, "", unreal.MaterialProperty.MP_BASE_COLOR)
    to_output(scalar(m, "Roughness", 0.85, -500, 200), "", unreal.MaterialProperty.MP_ROUGHNESS)
    finish_material(m)
    return m


def build_simple_material():
    """Flat colour material for the placeholder props and scatter (tinted per instance)."""
    m = new_material("M_MapForge_Simple")
    to_output(vector(m, "Color", (0.5, 0.5, 0.5), -600, 0), "", unreal.MaterialProperty.MP_BASE_COLOR)
    to_output(scalar(m, "Roughness", 0.85, -600, 150), "", unreal.MaterialProperty.MP_ROUGHNESS)
    finish_material(m)
    return m


def build_color_instance(parent, name, color, package=SHARED_MATERIALS):
    mi = load_or_create(name, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew(), package)
    mel.set_material_instance_parent(mi, parent)
    mel.set_material_instance_vector_parameter_value(mi, "Color", unreal.LinearColor(color[0], color[1], color[2], 1.0))
    eal.save_loaded_asset(mi, only_if_is_dirty=False)
    return mi


def build_prefab_blueprint(name, kind, materials):
    factory = unreal.BlueprintFactory()
    factory.set_editor_property("parent_class", unreal.Actor)
    bp = load_or_create(name, unreal.Blueprint, factory, PREFABS)
    if not unreal.MapForgeEditorExampleLibrary.build_example_prefab_blueprint(bp, kind, materials):
        raise RuntimeError("BuildExamplePrefabBlueprint failed: " + name)
    eal.save_loaded_asset(bp, only_if_is_dirty=False)
    return bp


def build_ruins_level(materials):
    """The Ruins POI prefab: a level streamed in as a Level Instance (static content + an anchor marker actor)."""
    les = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if eal.does_asset_exist(RUINS_LEVEL_PATH):
        les.load_level(RUINS_LEVEL_PATH)
    elif not les.new_level(RUINS_LEVEL_PATH):
        raise RuntimeError("Could not create level " + RUINS_LEVEL_PATH)
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    if not unreal.MapForgeEditorExampleLibrary.build_example_prefab_level(world, unreal.MapForgeExamplePrefab.RUINS, materials):
        raise RuntimeError("BuildExamplePrefabLevel failed")
    if not les.save_current_level():
        raise RuntimeError("Could not save " + RUINS_LEVEL_PATH)
    return unreal.load_asset(RUINS_LEVEL_PATH)


def build_scatter_graph(name, kind, meshes, package):
    graph = load_or_create(name, unreal.PCGGraph, unreal.PCGGraphFactory(), package)
    if not unreal.MapForgePCGExampleLibrary.build_example_scatter_graph(graph, kind, meshes):
        raise RuntimeError("BuildExampleScatterGraph failed: " + name)
    eal.save_loaded_asset(graph, only_if_is_dirty=False)
    return graph


def build_m3b_content(theme, rock):
    """Prefabs, PCG graphs and their theme entries (prefab sets by POI type, scatter graphs by region tag)."""
    simple = build_simple_material()
    tree = build_color_instance(simple, "MI_MapForge_Tree", (0.02, 0.07, 0.02))
    grass = build_color_instance(simple, "MI_MapForge_Grass", (0.08, 0.16, 0.03))
    wood = build_color_instance(simple, "MI_MapForge_Wood", (0.12, 0.06, 0.025))
    cloth = build_color_instance(simple, "MI_MapForge_Cloth", (0.45, 0.38, 0.25))

    materials = unreal.MapForgeExamplePrefabMaterials()
    materials.set_editor_property("stone", rock)
    materials.set_editor_property("wood", wood)
    materials.set_editor_property("cloth", cloth)
    camp = build_prefab_blueprint("BP_MapForge_Camp", unreal.MapForgeExamplePrefab.CAMP, materials)
    shrine = build_prefab_blueprint("BP_MapForge_Shrine", unreal.MapForgeExamplePrefab.SHRINE, materials)
    ruins = build_ruins_level(materials)

    meshes = unreal.MapForgePCGExampleMeshes()
    meshes.set_editor_property("tree", unreal.load_asset("/Engine/BasicShapes/Cone"))
    meshes.set_editor_property("tree_material", tree)
    meshes.set_editor_property("rock", unreal.load_asset("/Engine/BasicShapes/Sphere"))
    meshes.set_editor_property("rock_material", rock)
    meshes.set_editor_property("grass", unreal.load_asset("/Engine/BasicShapes/Cone"))
    meshes.set_editor_property("grass_material", grass)
    forest = build_scatter_graph("PCG_MapForge_ForestScatter", unreal.MapForgePCGExampleGraph.FOREST, meshes, FOREST_PCG)
    meadow = build_scatter_graph("PCG_MapForge_MeadowScatter", unreal.MapForgePCGExampleGraph.MEADOW, meshes, FOREST_PCG)
    clearing = build_scatter_graph("PCG_MapForge_ClearingScatter", unreal.MapForgePCGExampleGraph.CLEARING, meshes, FOREST_PCG)

    if not unreal.MapForgeExampleLibrary.build_forest_example_theme_content(
            theme, camp.generated_class(), shrine.generated_class(), ruins, forest, meadow, clearing):
        raise RuntimeError("BuildForestExampleThemeContent failed")
    eal.save_loaded_asset(theme, only_if_is_dirty=False)
    return camp, meshes


def build_terrain_instance(parent):
    mi = load_or_create(FOREST_TERRAIN_MI_NAME, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew(), FOREST)
    mel.set_material_instance_parent(mi, parent)
    eal.save_loaded_asset(mi, only_if_is_dirty=False)
    return mi


def build_theme(terrain, water, rock):
    theme = load_or_create(FOREST_THEME_NAME, unreal.MapForgeTheme, unreal.MapForgeThemeFactory(), FOREST)
    cube = unreal.load_asset(CLIFF_MESH)
    if not unreal.MapForgeExampleLibrary.build_forest_example_theme(theme, terrain, water, cube, rock):
        raise RuntimeError("BuildForestExampleTheme failed")
    eal.save_loaded_asset(theme, only_if_is_dirty=False)
    return theme


def build_cave_content(terrain, camp, meshes, handlers):
    """Cave graph, theme (dark floor, rock walls, camp prefab, cave scatter) and map type."""
    wall = build_cave_wall_material()
    floor = load_or_create(CAVE_TERRAIN_MI_NAME, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew(), CAVE)
    mel.set_material_instance_parent(floor, terrain)
    for name, color in (("BaseColor", (0.035, 0.032, 0.03)), ("RockColor", (0.06, 0.055, 0.05)),
                        ("Region1Color", (0.035, 0.032, 0.03)), ("Region2Color", (0.035, 0.032, 0.03)),
                        ("Region3Color", (0.035, 0.032, 0.03)), ("Region4Color", (0.035, 0.032, 0.03))):
        mel.set_material_instance_vector_parameter_value(floor, name, unreal.LinearColor(color[0], color[1], color[2], 1.0))
    eal.save_loaded_asset(floor, only_if_is_dirty=False)

    scatter = build_scatter_graph("PCG_MapForge_CaveScatter", unreal.MapForgePCGExampleGraph.CAVE, meshes, CAVE)
    theme = load_or_create(CAVE_THEME_NAME, unreal.MapForgeTheme, unreal.MapForgeThemeFactory(), CAVE)
    if not unreal.MapForgeExampleLibrary.build_cave_example_theme(theme, floor, wall, None, camp.generated_class(), scatter):
        raise RuntimeError("BuildCaveExampleTheme failed")
    eal.save_loaded_asset(theme, only_if_is_dirty=False)

    graph = load_or_create(CAVE_GRAPH_NAME, unreal.MapForgeGraph, unreal.MapForgeGraphFactory(), CAVE)
    if not unreal.MapForgeExampleLibrary.build_cave_example_graph(graph):
        raise RuntimeError("BuildCaveExampleGraph failed; see the log.")
    if not graph.validate():
        raise RuntimeError("MFG_Example_Cave does not compile; see the log.")
    eal.save_loaded_asset(graph, only_if_is_dirty=False)

    map_type = load_or_create(CAVE_MAP_TYPE_NAME, unreal.MapForgeMapType, unreal.MapForgeMapTypeFactory(), CAVE)
    map_type.set_editor_property("variable_overrides", unreal.MapForgeVariableOverrides())
    map_type.set_editor_property("max_attempts", 8)
    map_type.set_editor_property("anchor_handlers", handlers)
    # Default stack minus Water / Path Surface / Cliffs, plus Cave Walls (shadow-only ceiling) and Anchor Lights.
    if not unreal.MapForgeExampleLibrary.configure_cave_map_type(map_type, graph, theme):
        raise RuntimeError("ConfigureCaveMapType failed")
    eal.save_loaded_asset(map_type, only_if_is_dirty=False)
    return map_type


def new_actor_blueprint(name, package):
    factory = unreal.BlueprintFactory()
    factory.set_editor_property("parent_class", unreal.Actor)
    return load_or_create(name, unreal.Blueprint, factory, package)


def build_crypt_content(handlers):
    """Crypt materials, room modules + prefabs, kit, graph, theme and map type."""
    cave_wall = unreal.load_asset(MATERIALS + "/M_MapForge_CaveWall")
    wall = load_or_create("MI_MapForge_CryptWall", unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew(), CRYPT)
    mel.set_material_instance_parent(wall, cave_wall)
    mel.set_material_instance_vector_parameter_value(wall, "RockColor", unreal.LinearColor(0.11, 0.105, 0.115, 1.0))
    eal.save_loaded_asset(wall, only_if_is_dirty=False)
    floor = build_color_instance(build_simple_material(), "MI_MapForge_CryptFloor", (0.05, 0.045, 0.04), CRYPT)

    modules = []
    for name, enum_name in CRYPT_ROOMS:
        bp = new_actor_blueprint("BP_Crypt_" + name, CRYPT_BLUEPRINTS)
        module = load_or_create("MFRM_Crypt_" + name, unreal.MapForgeRoomModule, unreal.MapForgeRoomModuleFactory(), CRYPT_MODULES)
        if not unreal.MapForgeExampleLibrary.build_crypt_example_module(module, getattr(unreal.MapForgeExampleRoom, enum_name), bp.generated_class()):
            raise RuntimeError("BuildCryptExampleModule failed: " + name)
        if not unreal.MapForgeEditorExampleLibrary.build_example_room_prefab(bp, module, floor, wall):
            raise RuntimeError("BuildExampleRoomPrefab failed: " + name)
        eal.save_loaded_asset(bp, only_if_is_dirty=False)
        eal.save_loaded_asset(module, only_if_is_dirty=False)
        modules.append(module)

    cap = new_actor_blueprint("BP_Crypt_WallCap", CRYPT_BLUEPRINTS)
    door = new_actor_blueprint("BP_Crypt_DoorFrame", CRYPT_BLUEPRINTS)
    if not unreal.MapForgeEditorExampleLibrary.build_example_room_cap(cap, False, 300.0, 50.0, wall):
        raise RuntimeError("BuildExampleRoomCap failed (cap)")
    if not unreal.MapForgeEditorExampleLibrary.build_example_room_cap(door, True, 300.0, 50.0, wall):
        raise RuntimeError("BuildExampleRoomCap failed (door)")
    eal.save_loaded_asset(cap, only_if_is_dirty=False)
    eal.save_loaded_asset(door, only_if_is_dirty=False)

    kit = load_or_create(CRYPT_KIT_NAME, unreal.MapForgeRoomKit, unreal.MapForgeRoomKitFactory(), CRYPT)
    if not unreal.MapForgeExampleLibrary.build_crypt_example_kit(kit, modules, cap.generated_class(), door.generated_class()):
        raise RuntimeError("BuildCryptExampleKit failed")
    eal.save_loaded_asset(kit, only_if_is_dirty=False)

    theme = load_or_create(CRYPT_THEME_NAME, unreal.MapForgeTheme, unreal.MapForgeThemeFactory(), CRYPT)
    if not unreal.MapForgeExampleLibrary.build_crypt_example_theme(theme, None):
        raise RuntimeError("BuildCryptExampleTheme failed")
    eal.save_loaded_asset(theme, only_if_is_dirty=False)

    graph = load_or_create(CRYPT_GRAPH_NAME, unreal.MapForgeGraph, unreal.MapForgeGraphFactory(), CRYPT)
    if not unreal.MapForgeExampleLibrary.build_crypt_example_graph(graph, kit):
        raise RuntimeError("BuildCryptExampleGraph failed; see the log.")
    if not graph.validate():
        raise RuntimeError("MFG_Example_Crypt does not compile; see the log.")
    eal.save_loaded_asset(graph, only_if_is_dirty=False)

    map_type = load_or_create(CRYPT_MAP_TYPE_NAME, unreal.MapForgeMapType, unreal.MapForgeMapTypeFactory(), CRYPT)
    map_type.set_editor_property("variable_overrides", unreal.MapForgeVariableOverrides())
    map_type.set_editor_property("max_attempts", 8)
    map_type.set_editor_property("anchor_handlers", handlers)
    # Default stack minus Terrain / Water / Path Surface / Cliffs / Prefabs / scatter, Room Kit first, plus Anchor Lights.
    if not unreal.MapForgeExampleLibrary.configure_room_kit_map_type(map_type, graph, theme):
        raise RuntimeError("ConfigureRoomKitMapType failed")
    eal.save_loaded_asset(map_type, only_if_is_dirty=False)
    return map_type


def node_class(name):
    # Node classes are not Blueprint types, so they are not exposed as unreal.<Name>; load them by path.
    cls = unreal.load_class(None, "/Script/MapForge." + name)
    if cls is None:
        raise RuntimeError("Node class not found: " + name)
    return cls


def add_node(graph, cls, name):
    if graph.add_node(cls, name) is None:
        raise RuntimeError("add_node failed: " + name)


def build_graph():
    graph = load_or_create(GRAPH_NAME, unreal.MapForgeGraph, unreal.MapForgeGraphFactory(), BASIC)
    graph.set_editor_property("nodes", [])
    graph.set_editor_property("links", [])
    graph.reset_variables()

    add_node(graph, node_class("MapForgeNode_Bounds"), "Bounds")
    add_node(graph, node_class("MapForgeNode_PoissonPoints"), "Poisson")
    add_node(graph, node_class("MapForgeNode_VoronoiRegions"), "Voronoi")
    add_node(graph, node_class("MapForgeNode_NoiseHeight"), "Height")
    add_node(graph, node_class("MapForgeNode_LayoutOutput"), "Output")

    links = [
        ("Bounds", "Domain", "Poisson", "Domain"),
        ("Bounds", "Domain", "Voronoi", "Domain"),
        ("Poisson", "Points", "Voronoi", "Points"),
        ("Bounds", "Domain", "Height", "Domain"),
        ("Bounds", "Domain", "Output", "Domain"),
        ("Voronoi", "Regions", "Output", "Regions"),
        ("Height", "HeightField", "Output", "HeightField"),
    ]
    for from_node, from_pin, to_node, to_pin in links:
        if not graph.add_link(from_node, from_pin, to_node, to_pin):
            raise RuntimeError("add_link failed: {}.{} -> {}.{}".format(from_node, from_pin, to_node, to_pin))

    # Exposed variables (Map Types and the preview can override them).
    graph.bind_number("Bounds", "SizeX", "MapSizeX", 50000.0)
    graph.bind_number("Bounds", "SizeY", "MapSizeY", 50000.0)
    graph.bind_number("Poisson", "MinDistance", "RegionSpacing", 4000.0)
    graph.bind_number("Height", "Amplitude", "HeightAmplitude", 1500.0)

    if not graph.validate():
        raise RuntimeError("MFG_Example_Basic does not compile; see the log.")
    eal.save_loaded_asset(graph, only_if_is_dirty=False)
    return graph


def build_forest_graph():
    graph = load_or_create(FOREST_GRAPH_NAME, unreal.MapForgeGraph, unreal.MapForgeGraphFactory(), FOREST)
    if not unreal.MapForgeExampleLibrary.build_forest_example_graph(graph):
        raise RuntimeError("BuildForestExampleGraph failed; see the log.")
    if not graph.validate():
        raise RuntimeError("MFG_Example_Forest does not compile; see the log.")
    eal.save_loaded_asset(graph, only_if_is_dirty=False)
    return graph


def build_map_type(graph, theme, name=MAP_TYPE_NAME, package=BASIC, scatter=True, handlers=None):
    map_type = load_or_create(name, unreal.MapForgeMapType, unreal.MapForgeMapTypeFactory(), package)
    map_type.set_editor_property("graph", graph)
    map_type.set_editor_property("variable_overrides", unreal.MapForgeVariableOverrides())
    map_type.set_editor_property("max_attempts", 8)
    map_type.set_editor_property("theme", theme)
    map_type.set_editor_property("anchor_handlers", handlers)
    # Terrain, Water, Path Surface, Cliffs, Prefabs, Portals, Anchors, PCG Scatter (MapForgePCG).
    map_type.reset_to_default_realizers()
    if not scatter:
        # The basic graph has no POIs or masks for the scatter graphs to read.
        kept = [r for r in map_type.get_editor_property("realizers") if r.get_class().get_name() != "MapForgeRealizer_PCGScatter"]
        map_type.set_editor_property("realizers", kept)
    eal.save_loaded_asset(map_type, only_if_is_dirty=False)
    return map_type


def build_handler_set():
    handlers = load_or_create(HANDLER_SET_NAME, unreal.MapForgeAnchorHandlerSet, unreal.MapForgeAnchorHandlerSetFactory(), SHARED)
    if not unreal.MapForgeExampleLibrary.build_example_debug_handler_set(handlers):
        raise RuntimeError("BuildExampleDebugHandlerSet failed")
    eal.save_loaded_asset(handlers, only_if_is_dirty=False)
    return handlers


def build_world(map_type, cave_map_type, crypt_map_type):
    world = load_or_create(WORLD_NAME, unreal.MapForgeWorldAsset, unreal.MapForgeWorldAssetFactory(), WORLD)
    if not unreal.MapForgeExampleLibrary.build_example_world(world, map_type, cave_map_type, crypt_map_type):
        raise RuntimeError("BuildExampleWorld failed; see the log.")
    eal.save_loaded_asset(world, only_if_is_dirty=False)
    return world


def add_lights(eas):
    actors = eas.get_all_level_actors()
    if not any(isinstance(a, unreal.DirectionalLight) for a in actors):
        sun = eas.spawn_actor_from_class(unreal.DirectionalLight, unreal.Vector(0.0, 0.0, 10000.0), unreal.Rotator(0.0, -50.0, -30.0))
        sun.set_actor_label("Sun")
        sun.light_component.set_editor_property("atmosphere_sun_light", True)
    if not any(isinstance(a, unreal.SkyLight) for a in actors):
        sky = eas.spawn_actor_from_class(unreal.SkyLight, unreal.Vector(0.0, 0.0, 10000.0))
        sky.light_component.set_editor_property("real_time_capture", True)
    if not any(isinstance(a, unreal.SkyAtmosphere) for a in actors):
        eas.spawn_actor_from_class(unreal.SkyAtmosphere, unreal.Vector(0.0, 0.0, 0.0))


def use_example_game_mode():
    """Demo levels play with the example controller: MapForge binds no input, the example game shows how a game routes its own."""
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    world.get_world_settings().set_editor_property("default_game_mode", unreal.MapForgeExampleGameMode)


def build_world_level(world):
    les = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if eal.does_asset_exist(WORLD_LEVEL_PATH):
        les.load_level(WORLD_LEVEL_PATH)
    elif not les.new_level(WORLD_LEVEL_PATH):
        raise RuntimeError("Could not create level " + WORLD_LEVEL_PATH)

    eas = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    starters = [a for a in eas.get_all_level_actors() if isinstance(a, unreal.MapForgeWorldStarter)]
    if starters:
        starter = starters[0]
    else:
        starter = eas.spawn_actor_from_class(unreal.MapForgeWorldStarter, unreal.Vector(0.0, 0.0, 0.0))
        starter.set_actor_label("MapForgeWorldStarter")
    starter.set_editor_property("world_asset", world)
    starter.set_editor_property("world_seed", 1)

    add_lights(eas)
    actors = eas.get_all_level_actors()
    # The pawn spawns here and waits (frozen, behind the loading screen) until the start map is realized in its slot.
    if not any(isinstance(a, unreal.PlayerStart) for a in actors):
        eas.spawn_actor_from_class(unreal.PlayerStart, unreal.Vector(0.0, 0.0, 200.0))
    if not any(a.get_actor_label() == "WaitingFloor" for a in actors):
        floor = eas.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector(0.0, 0.0, 0.0))
        floor.set_actor_label("WaitingFloor")
        floor.static_mesh_component.set_static_mesh(unreal.load_asset("/Engine/BasicShapes/Plane"))
        floor.set_actor_scale3d(unreal.Vector(20.0, 20.0, 1.0))

    use_example_game_mode()
    if not les.save_current_level():
        raise RuntimeError("Could not save " + WORLD_LEVEL_PATH)


def build_level(map_type, level_path=LEVEL_PATH):
    les = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if eal.does_asset_exist(level_path):
        les.load_level(level_path)
    elif not les.new_level(level_path):
        raise RuntimeError("Could not create level " + level_path)

    eas = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    previews = [a for a in eas.get_all_level_actors() if isinstance(a, unreal.MapForgePreviewActor)]
    if previews:
        preview = previews[0]
    else:
        preview = eas.spawn_actor_from_class(unreal.MapForgePreviewActor, unreal.Vector(0.0, 0.0, 0.0))
        preview.set_actor_label("MapForgePreview")
    preview.set_editor_property("map_type", map_type)
    preview.set_editor_property("stage", unreal.MapForgePreviewStage.FULL)

    # Light the sandbox, and give PIE a player start high above the map: the pawn falls while the map is
    # realized, then the preview actor moves it to the layout's PlayerStart anchor.
    add_lights(eas)
    actors = eas.get_all_level_actors()
    if not any(isinstance(a, unreal.PlayerStart) for a in actors):
        eas.spawn_actor_from_class(unreal.PlayerStart, unreal.Vector(0.0, 0.0, 15000.0))

    if not les.save_current_level():
        raise RuntimeError("Could not save " + level_path)


def main():
    terrain = build_terrain_material()
    water = build_water_material()
    rock = build_rock_material()
    theme = build_theme(build_terrain_instance(terrain), water, rock)
    camp, meshes = build_m3b_content(theme, rock)
    graph = build_graph()
    build_map_type(graph, theme, scatter=False)
    forest_graph = build_forest_graph()
    handlers = build_handler_set()
    forest_map_type = build_map_type(forest_graph, theme, FOREST_MAP_TYPE_NAME, FOREST, handlers=handlers)
    cave_map_type = build_cave_content(terrain, camp, meshes, handlers)
    build_level(forest_map_type)
    crypt_map_type = build_crypt_content(handlers)
    build_level(cave_map_type, CAVE_LEVEL_PATH)
    build_level(crypt_map_type, CRYPT_LEVEL_PATH)
    build_world_level(build_world(forest_map_type, cave_map_type, crypt_map_type))
    unreal.log("MapForge examples: done. Open {} and press Generate on MapForgePreview, or play {}.".format(LEVEL_PATH, WORLD_LEVEL_PATH))


main()
