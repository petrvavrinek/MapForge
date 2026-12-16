"""Creates (or refreshes) the MapForge travel example: small maps for trying out portals and travel.

Everything lives in /MapForge/Examples/Travel (the other examples are not touched):

    MFG_Travel          tiny graph (built in C++ by UMapForgeExampleLibrary::BuildTravelExampleGraph): a 50-60 m
                        rounded square, gentle bumps, a low rim, flat portal pads, arrival points, 1-3 camp markers
    MI_Travel_Ground    flat-colour ground (instance of M_MapForge_Simple)
    MFT_Travel          theme using it
    MFH_Travel          anchor handlers: debug markers (camp markers set the flag "CampVisited")
    MFMT_Travel         map type: Terrain, Portals and Anchors realizers only; a map is ready in a few milliseconds
    MFW_Travel          world (built in C++ by UMapForgeExampleLibrary::BuildTravelExampleWorld):
                            Hub --MainExit--> Meadow   Solo
                                --Side0-----> Grove    PullParty (Grove's MainExit is sealed)
                                --Side1-----> Arena    ReadyCheck, locked until a Hub camp marker is visited
                            Arena --MainExit--> Hub.Entry; Meadow has one side area, "Meadow.Hollow0"
    MapForge_TravelDemo level with a World Starter for MFW_Travel: press Play

Needs the master materials in /MapForge/Materials (create_example_content.py makes them; they ship with the plugin).

Run in the editor (Output Log, "Cmd" dropdown):
    py "<project>/Plugins/MapForge/Scripts/create_travel_example.py"
or headless:
    UnrealEditor-Cmd.exe "<project>/EOTD.uproject" -run=pythonscript -script="<this file>" -unattended -nullrhi

Safe to rerun: existing assets are reset and rebuilt in place, so references to them stay valid.
"""

import unreal

PACKAGE = "/MapForge/Examples/Travel"
MATERIALS = "/MapForge/Materials"
CLIFF_MESH = "/Engine/BasicShapes/Cube"
LEVEL_PATH = PACKAGE + "/MapForge_TravelDemo"

# The tiny graph makes terrain, portals and anchors only.
KEPT_REALIZERS = {"MapForgeRealizer_Terrain", "MapForgeRealizer_Portals", "MapForgeRealizer_Anchors"}
GROUND_COLOR = unreal.LinearColor(0.55, 0.5, 0.42, 1.0)

asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary

# Headless (-run=pythonscript) starts before the asset registry has scanned the plugin content.
unreal.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous([PACKAGE, MATERIALS], True)


def load_or_create(name, asset_class, factory):
    path = "{}/{}".format(PACKAGE, name)
    if eal.does_asset_exist(path):
        unreal.log("MapForge travel example: refreshing {}".format(path))
        return eal.load_asset(path)
    unreal.log("MapForge travel example: creating {}".format(path))
    return asset_tools.create_asset(name, PACKAGE, asset_class, factory)


def require(path):
    asset = unreal.load_asset(path)
    if asset is None:
        raise RuntimeError("Missing {}: run create_example_content.py first.".format(path))
    return asset


def save(asset):
    eal.save_loaded_asset(asset, only_if_is_dirty=False)
    return asset


def build_theme():
    ground = load_or_create("MI_Travel_Ground", unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    mel.set_material_instance_parent(ground, require(MATERIALS + "/M_MapForge_Simple"))
    mel.set_material_instance_vector_parameter_value(ground, "Color", GROUND_COLOR)
    save(ground)
    theme = load_or_create("MFT_Travel", unreal.MapForgeTheme, unreal.MapForgeThemeFactory())
    if not unreal.MapForgeExampleLibrary.build_forest_example_theme(
            theme, ground, require(MATERIALS + "/M_MapForge_Water"), unreal.load_asset(CLIFF_MESH), require(MATERIALS + "/M_MapForge_Rock")):
        raise RuntimeError("BuildForestExampleTheme failed")
    return save(theme)


def build_graph():
    graph = load_or_create("MFG_Travel", unreal.MapForgeGraph, unreal.MapForgeGraphFactory())
    if not unreal.MapForgeExampleLibrary.build_travel_example_graph(graph, True):
        raise RuntimeError("BuildTravelExampleGraph failed")
    return save(graph)


def build_handlers():
    handlers = load_or_create("MFH_Travel", unreal.MapForgeAnchorHandlerSet, unreal.MapForgeAnchorHandlerSetFactory())
    if not unreal.MapForgeExampleLibrary.build_example_debug_handler_set(handlers):
        raise RuntimeError("BuildExampleDebugHandlerSet failed")
    return save(handlers)



def build_map_type(graph, theme, handlers):
    map_type = load_or_create("MFMT_Travel", unreal.MapForgeMapType, unreal.MapForgeMapTypeFactory())
    map_type.set_editor_property("graph", graph)
    map_type.set_editor_property("theme", theme)
    map_type.set_editor_property("anchor_handlers", handlers)
    map_type.set_editor_property("max_attempts", 8)
    # The graph's defaults are the travel example's; world nodes override per map.
    map_type.set_editor_property("variable_overrides", unreal.MapForgeVariableOverrides())
    map_type.reset_to_default_realizers()
    kept = [r for r in map_type.get_editor_property("realizers") if r.get_class().get_name() in KEPT_REALIZERS]
    map_type.set_editor_property("realizers", kept)
    return save(map_type)


def build_world(map_type):
    world = load_or_create("MFW_Travel", unreal.MapForgeWorldAsset, unreal.MapForgeWorldAssetFactory())
    if not unreal.MapForgeExampleLibrary.build_travel_example_world(world, map_type):
        raise RuntimeError("BuildTravelExampleWorld failed; see the log.")
    return save(world)


def use_example_game_mode():
    """Demo levels play with the example controller: MapForge binds no input, the example game shows how a game routes its own."""
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    world.get_world_settings().set_editor_property("default_game_mode", unreal.MapForgeExampleGameMode)


def build_level(world):
    les = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if eal.does_asset_exist(LEVEL_PATH):
        les.load_level(LEVEL_PATH)
    elif not les.new_level(LEVEL_PATH):
        raise RuntimeError("Could not create level " + LEVEL_PATH)

    eas = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    actors = eas.get_all_level_actors()
    starters = [a for a in actors if isinstance(a, unreal.MapForgeWorldStarter)]
    starter = starters[0] if starters else eas.spawn_actor_from_class(unreal.MapForgeWorldStarter, unreal.Vector(0.0, 0.0, 0.0))
    starter.set_actor_label("MapForgeWorldStarter")
    starter.set_editor_property("world_asset", world)
    starter.set_editor_property("world_seed", 1)

    if not any(isinstance(a, unreal.DirectionalLight) for a in actors):
        sun = eas.spawn_actor_from_class(unreal.DirectionalLight, unreal.Vector(0.0, 0.0, 10000.0), unreal.Rotator(0.0, -50.0, -30.0))
        sun.set_actor_label("Sun")
        sun.light_component.set_editor_property("atmosphere_sun_light", True)
    if not any(isinstance(a, unreal.SkyLight) for a in actors):
        sky = eas.spawn_actor_from_class(unreal.SkyLight, unreal.Vector(0.0, 0.0, 10000.0))
        sky.light_component.set_editor_property("real_time_capture", True)
    if not any(isinstance(a, unreal.SkyAtmosphere) for a in actors):
        eas.spawn_actor_from_class(unreal.SkyAtmosphere, unreal.Vector(0.0, 0.0, 0.0))
    # Players spawn here and wait (frozen, behind the loading screen) until the Hub is realized in its slot.
    if not any(isinstance(a, unreal.PlayerStart) for a in actors):
        eas.spawn_actor_from_class(unreal.PlayerStart, unreal.Vector(0.0, 0.0, 200.0))
    if not any(a.get_actor_label() == "WaitingFloor" for a in actors):
        floor = eas.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector(0.0, 0.0, 0.0))
        floor.set_actor_label("WaitingFloor")
        floor.static_mesh_component.set_static_mesh(unreal.load_asset("/Engine/BasicShapes/Plane"))
        floor.set_actor_scale3d(unreal.Vector(20.0, 20.0, 1.0))

    use_example_game_mode()
    if not les.save_current_level():
        raise RuntimeError("Could not save " + LEVEL_PATH)


def main():
    map_type = build_map_type(build_graph(), build_theme(), build_handlers())
    build_level(build_world(map_type))
    unreal.log("MapForge travel example: done. Play {}.".format(LEVEL_PATH))


main()
