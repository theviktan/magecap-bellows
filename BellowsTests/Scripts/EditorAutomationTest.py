"""End-to-end test of the editor automation API (bellows.editor).

Run by ctest as:  BellowsEditor --headless --no-agent-server --run-script <this file> --exit
Any failed assertion raises, which makes the editor exit with code 1.
"""

import hashlib
import json
import os
import pathlib
import runpy
import shutil
import tempfile
import time

import bellows
from bellows import editor

root = pathlib.Path(tempfile.gettempdir()) / "BellowsEditorAutomationTest"
shutil.rmtree(root, ignore_errors=True)
output = root / "Output"
output.mkdir(parents=True)


def raises(action, error):
    """True when action() raises the given exception type."""
    try:
        action()
    except error:
        return True
    return False


def check(condition, message):
    if not condition:
        raise AssertionError(message)


# Project ------------------------------------------------------------------------------
check(editor.new_project(str(root / "Game"), "Automation Game"), "new_project failed")
check(editor.project_name() == "Automation Game", "project name")
check(pathlib.Path(editor.asset_directory()).is_dir(), "asset directory exists")
check(editor.scene_path() == "Scenes/Main.bscene", "the default scene is opened")
check(editor.state() == "edit", "starts in edit mode")
check(not editor.is_dirty(), "a freshly opened scene is clean")

# Editing and undo ---------------------------------------------------------------------
base_count = len(bellows.get_entities())
player = bellows.create_entity("Player")
player.add_component(bellows.MeshRenderer).mesh = "Builtin/Capsule"
player.transform.position = bellows.Vec3(1.0, 1.0, 0.0)
editor.commit("Create player")
check(editor.is_dirty(), "scene is dirty after an edit")
check(len(bellows.get_entities()) == base_count + 1, "entity created")
check(editor.can_undo(), "the edit is undoable")

editor.undo()
check(bellows.find_entity("Player") is None, "undo removes the player")
editor.redo()
player = bellows.find_entity("Player")
check(player is not None, "redo restores the player")
check(abs(player.transform.position.x - 1.0) < 1e-5, "redo restores component data")

# Selection ----------------------------------------------------------------------------
editor.select(player)
check([e.name for e in editor.selection()] == ["Player"], "selection")
editor.clear_selection()
check(editor.selection() == [], "clear selection")

# The Inspector draws an entity field (a 2D camera's follow, a beam's target) and goes on
follower = bellows.create_entity("Follower")
follower.add_component("Camera2D").follow = player
beam_entity = bellows.create_entity("Tether")
tether = beam_entity.add_component("Beam")
tether.end_mode, tether.target = "entity", player
for shown in (follower, beam_entity):
    editor.select(shown)
    editor.run_frames(2)
check(follower.get_component("Camera2D").follow == player, "the Inspector shows entity fields")
editor.clear_selection()
follower.destroy()
beam_entity.destroy()
editor.run_frames(1)

# Hierarchy groups ---------------------------------------------------------------------
heroes = bellows.create_group("Heroes", "users")
heroes.note = "The player and friends"
heroes.add_entity(player)
editor.commit("Group the player")
editor.run_frames(2)
rows = editor.hierarchy_rows()
kinds = [(r["kind"], r["name"]) for r in rows[:3]]
check(kinds == [("group", "Heroes"), ("note", "The player and friends"), ("entity", "Player")], f"the Hierarchy shows the group, its note and its entity first ({kinds})")
check(rows[2]["depth"] == 1 and rows[2]["group"] == "Heroes", "a group's entities are indented under it")
check(any(r["kind"] == "ungrouped" for r in rows) and rows[-1]["group"] is None, "entities in no group come after the divider")
editor.undo()
check(bellows.group("Heroes") is None and bellows.find_entity("Player").group is None, "undo takes the group away")
editor.redo()
player = bellows.find_entity("Player")
check(bellows.group("Heroes") is not None and player.group == bellows.group("Heroes"), "redo brings the group back with its entity")
editor.run_frames(1)
check(editor.hierarchy_rows()[0]["name"] == "Heroes", "the Hierarchy follows undo and redo")

# The Hierarchy's views, search, pins, stacks and Organize
crates = [bellows.create_entity(f"Crate {i}") for i in range(1, 5)]
lamp = bellows.create_entity("Lamp")
lamp.add_component(bellows.PointLight)
lamp.add_tag("light source")
editor.set_pinned(player)
editor.commit("Crates, a lamp and a pin")
editor.run_frames(1)
rows = editor.hierarchy_rows()
check([(r["kind"], r["name"]) for r in rows[:3]] == [("section", "PINNED"), ("entity", "Player"), ("section", "SCENE")],
      "a pinned entity is listed at the top")
stacks = [r for r in rows if r["kind"] == "stack"]
check([(r["name"], r["count"]) for r in stacks] == [("Crate", 4)], f"numbered siblings fold into one stack row ({stacks})")
editor.set_hierarchy_search("has:light")
editor.run_frames(1)
names = [r["name"] for r in editor.hierarchy_rows() if r["kind"] == "entity"]
check("Lamp" in names and "Player" not in names, f"the search's has: finds lights ({names})")
editor.set_hierarchy_search("")
editor.set_hierarchy_view("tag")
editor.run_frames(1)
check(editor.hierarchy_view() == "tag", "set_hierarchy_view")
headings = [(r["name"], r["count"]) for r in editor.hierarchy_rows() if r["kind"] == "heading"]
check(headings[0] == ("light source", 1) and headings[-1][0] == "No tags", f"the By tag view lists each tag, then those with none ({headings})")
editor.set_hierarchy_view("type")
editor.run_frames(1)
lights = [r for r in editor.hierarchy_rows() if r["kind"] == "heading" and r["name"] == "Lights"]
check(lights and lights[0]["count"] >= 1, "the By type view has a Lights heading")
editor.set_hierarchy_view("groups")
moves = editor.organize_scene()
check(any(m["entity"] == bellows.find_entity("Lamp") and m["group"] == "Lighting" and m["new_group"] for m in moves),
      f"Organize suggests a Lighting group for the lamp ({moves})")
editor.organize_scene(apply=True)
check(bellows.find_entity("Lamp").is_in_group("Lighting"), "Organize applies its moves")
editor.undo()
check(bellows.group("Lighting") is None, "Organize is one undo step")
for name in ("Lamp", "Crate 1", "Crate 2", "Crate 3", "Crate 4"):
    bellows.find_entity(name).destroy()
editor.set_pinned(bellows.find_entity("Player"), False)
check(not editor.pinned(bellows.find_entity("Player")), "set_pinned(entity, False) unpins")
editor.commit("Clean up the Hierarchy checks")

# Terrain tools: a file for a Terrain, strokes as undo steps, saved with the scene --------
hill = bellows.create_entity("Hill")
hill.transform.position = bellows.Vec3(200.0, 0.0, 0.0)
ground = hill.add_component(bellows.Terrain)
ground.size = 64.0
editor.commit("Add a terrain")
check(editor.create_terrain_file(hill, 64), "create_terrain_file makes a .bterrain for a Terrain")
check(ground.terrain == "Terrains/Hill.bterrain" and ground.resolution == 64, f"the Terrain shows its new file ({ground.terrain})")
peak = bellows.Vec3(200.0, 0.0, 0.0)
check(ground.height_at(peak) == 0.0, "a new terrain file is flat")
check(editor.terrain_stroke(hill, "raise", [peak] * 30, radius=8.0, strength=1.0), "a raise stroke changes the ground")
raised = ground.height_at(peak)
check(raised > 1.0, f"raising lifts the ground under the brush ({raised})")
check(editor.unsaved_terrains() == ["Terrains/Hill.bterrain"] and editor.is_dirty(), "a stroke leaves the terrain file unsaved")
editor.undo()
check(ground.height_at(peak) == 0.0, "undo puts the ground back as it was")
editor.redo()
check(abs(ground.height_at(peak) - raised) < 1e-5, "redo raises it again")
check(editor.terrain_stroke(hill, "flatten", [(200.0, 0.0, 20.0), (200.0, 0.0, 0.0)], radius=4.0, strength=1.0),
      "flatten takes the height where the stroke starts")
check(ground.height_at(peak) < raised, "flattening from flat ground pulls the peak down")
editor.undo()
check(not editor.terrain_stroke(hill, "smooth", [(900.0, 0.0, 900.0)]), "a stroke off the terrain changes nothing")
try:
    editor.terrain_stroke(hill, "dig", [peak])
    check(False, "an unknown terrain tool is refused")
except ValueError as error:
    check("raise, lower, smooth" in str(error), f"an unknown terrain tool is refused with the choices ({error})")

# Voxel terrain Generate: a file made for it, one undo step, saved with the scene ---------
cliffs = bellows.create_entity("Cliffs")
cliffs.transform.position = bellows.Vec3(-300.0, 0.0, 0.0)
blocks = cliffs.add_component(bellows.VoxelTerrain)
editor.commit("Add a voxel terrain")
floor_count = blocks.solid_count
check(editor.generate_voxel_terrain(cliffs, 11, hill_height=12.0, caves=0.5), "generate_voxel_terrain fills a Voxel Terrain")
check(blocks.voxels == "Voxels/Cliffs.bvoxel", f"Generate gives a Voxel Terrain without a file one ({blocks.voxels})")
first_land = blocks.solid_count
check(first_land != floor_count and editor.unsaved_voxels() == ["Voxels/Cliffs.bvoxel"] and editor.is_dirty(),
      f"generated land is new and its file unsaved ({first_land} voxels)")
check(editor.generate_voxel_terrain(cliffs, 12, hill_height=20.0, caves=0.0), "generating again with other settings")
second_land = blocks.solid_count
check(second_land != first_land, "another seed and settings make other land")
# Undo may load the scene anew, so the component is found again after each step.
editor.undo()
blocks = bellows.find_entity("Cliffs").get_component(bellows.VoxelTerrain)
check(blocks.voxels == "Voxels/Cliffs.bvoxel" and blocks.solid_count == first_land, "undo puts the first generated land back")
editor.undo()
blocks = bellows.find_entity("Cliffs").get_component(bellows.VoxelTerrain)
check(blocks.voxels == "" and blocks.solid_count == floor_count, "undoing the first Generate gives back the grid of its own")
editor.redo()
editor.redo()
blocks = bellows.find_entity("Cliffs").get_component(bellows.VoxelTerrain)
check(blocks.voxels == "Voxels/Cliffs.bvoxel" and blocks.solid_count == second_land, "redo generates it again")
cliffs = bellows.find_entity("Cliffs")
check(raises(lambda: editor.generate_voxel_terrain(cliffs, 1, caves=3.0), ValueError), "generate_voxel_terrain refuses settings out of range")
check(raises(lambda: editor.generate_voxel_terrain(bellows.find_entity("Hill"), 1), ValueError), "generate_voxel_terrain needs a Voxel Terrain")

# Voxel terrain tools: strokes as undo steps, a file made on the first one ----------------
pit = bellows.create_entity("Pit")
pit.transform.position = bellows.Vec3(-300.0, 0.0, 200.0)
pit_terrain = pit.add_component(bellows.VoxelTerrain)
editor.commit("Add a voxel terrain for the tools")
top = bellows.Vec3(-300.5, 40.0, 200.5)
check(pit_terrain.get_voxel(bellows.Vec3(-300.5, 8.5, 200.5)) == 0, "the new Voxel Terrain's floor is 8 voxels deep")
check(editor.voxel_stroke(pit, "place", [top], material=3), "voxel_stroke places a block")
pit_terrain = bellows.find_entity("Pit").get_component(bellows.VoxelTerrain)
check(pit_terrain.voxels == "Voxels/Pit.bvoxel" and pit_terrain.get_voxel(bellows.Vec3(-300.5, 8.5, 200.5)) == 3,
      f"the first stroke makes the terrain a file, and the block is on the face clicked ({pit_terrain.voxels})")
check("Voxels/Pit.bvoxel" in editor.unsaved_voxels(), "a voxel stroke leaves its file unsaved")
check(editor.voxel_stroke(pit, "dig", [bellows.Vec3(-296.5, 40.0, 200.5 + z) for z in range(-3, 4)], radius=2.0),
      "voxel_stroke digs along a drag")
check(pit_terrain.get_voxel(bellows.Vec3(-296.5, 7.5, 200.5)) == 0 and pit_terrain.get_voxel(bellows.Vec3(-296.5, 7.5, 197.5)) == 0,
      "the dig empties voxels all along the stroke")
editor.undo()
pit_terrain = bellows.find_entity("Pit").get_component(bellows.VoxelTerrain)
check(pit_terrain.get_voxel(bellows.Vec3(-296.5, 7.5, 200.5)) == 1 and pit_terrain.get_voxel(bellows.Vec3(-300.5, 8.5, 200.5)) == 3,
      "undo puts the dug voxels back and keeps the block placed before")
editor.redo()
pit_terrain = bellows.find_entity("Pit").get_component(bellows.VoxelTerrain)
check(pit_terrain.get_voxel(bellows.Vec3(-296.5, 7.5, 200.5)) == 0, "redo digs again")
check(editor.voxel_stroke(pit, "box", [bellows.Vec3(-310.5, 40.0, 190.5), bellows.Vec3(-308.5, 40.0, 192.5)], material=2, height=3),
      "voxel_stroke fills a box")
pit_terrain = bellows.find_entity("Pit").get_component(bellows.VoxelTerrain)
check(pit_terrain.get_voxel(bellows.Vec3(-309.5, 10.5, 191.5)) == 2 and pit_terrain.get_voxel(bellows.Vec3(-309.5, 11.5, 191.5)) == 0,
      "the box is three voxels tall on the faces clicked")
check(editor.voxel_stroke(pit, "paint", [bellows.Vec3(-290.5, 40.0, 210.5)], material=2, radius=1.5)
      and pit_terrain.get_voxel(bellows.Vec3(-290.5, 7.5, 210.5)) == 2, "voxel_stroke paints")
check(not editor.voxel_stroke(pit, "remove", [bellows.Vec3(-1000.0, 40.0, 0.0)]), "a stroke that misses the terrain changes nothing")
check(raises(lambda: editor.voxel_stroke(pit, "sculpt", [top]), ValueError), "an unknown voxel tool is refused")
editor.set_voxel_tool("dig")
check(editor.voxel_tool() == "dig", "set_voxel_tool chooses the viewport's voxel tool")
editor.set_voxel_tool("select")
check(raises(lambda: editor.set_voxel_tool("sculpt"), ValueError), "set_voxel_tool refuses an unknown tool")
check(raises(lambda: editor.voxel_stroke(pit, "place", [top], material=9), ValueError), "a material the terrain hasn't got is refused")

# Saving and reopening -----------------------------------------------------------------
check(editor.save_scene(), "save scene")
check(editor.unsaved_terrains() == [], "saving the scene saves its terrain files")
check(editor.unsaved_voxels() == [], "saving the scene saves its voxel terrain files")
check(not editor.is_dirty(), "saved scene is clean")
check(editor.save_scene("Scenes/Copy.bscene"), "save scene as")
check(editor.scene_path() == "Scenes/Copy.bscene", "save as switches the open scene")
check(editor.open_scene("Scenes/Main.bscene"), "reopen scene")
check(bellows.find_entity("Player") is not None, "saved entity loads back")
reopened = bellows.find_entity("Hill").get_component(bellows.Terrain)
check(abs(reopened.height_at(peak) - raised) < 1e-5, "a sculpted terrain loads back from its file")
check(bellows.find_entity("Cliffs").get_component(bellows.VoxelTerrain).solid_count == second_land,
      "generated voxel land loads back from its file")
check(bellows.find_entity("Pit").get_component(bellows.VoxelTerrain).get_voxel(bellows.Vec3(-309.5, 10.5, 191.5)) == 2,
      "voxel tool strokes load back from their file")
# The voxel terrains are done with: drawing them would slow every frame of the checks below, some of which wait on
# the clock (the prefab watcher's).
for name in ("Cliffs", "Pit"):
    bellows.find_entity(name).destroy()
editor.commit("Remove the voxel terrains")
check(editor.save_scene(), "save the scene without the voxel terrains")

# The title bar's search (Ctrl+K) --------------------------------------------------------
listed = editor.search()
check(listed and all(r["kind"] == "command" for r in listed) and listed[0]["name"] == "Save Scene",
      f"an empty search lists the commands ({[r['name'] for r in listed]})")
found = editor.search("player", 5)
check(found and found[0]["kind"] == "entity" and found[0]["name"] == "Player", f"search finds an entity by name ({found})")
check(any(r["kind"] == "scene" and r["name"] == "Main.bscene" and r["detail"] == "Scenes" for r in editor.search("main")),
      "search finds a scene in its folder")
check(any(r["name"] == "Save Scene" for r in editor.search("sv sc")), "search matches scattered letters")
check(not next(r for r in editor.search("stop") if r["name"] == "Stop")["enabled"], "a command that can't run now is listed disabled")
bellows.create_entity("Searchable")
editor.commit("Searchable")
editor.run_command("Undo")
check(bellows.find_entity("Searchable") is None, "run_command runs a command (Undo)")
check(raises(lambda: editor.run_command("Stop"), ValueError), "run_command refuses a command that can't run now")
check(raises(lambda: editor.run_command("Fly to the Moon"), ValueError), "run_command refuses an unknown command")
glow_on = any(r["name"] == "Hide Selection Glow" for r in editor.search("glow"))
editor.run_command("Hide Selection Glow" if glow_on else "Show Selection Glow")
check(any(r["name"] == ("Show Selection Glow" if glow_on else "Hide Selection Glow") for r in editor.search("glow")),
      "the selection glow's switch names what it will do")
editor.run_command("Show Selection Glow" if glow_on else "Hide Selection Glow")
editor.open_search("sav")
editor.run_frames(2)
check(editor.is_search_open(), "open_search")
editor.close_search()
editor.run_frames(1)
check(not editor.is_search_open(), "close_search")

# Updates, from a folder standing in for the update server: a newer version is offered with its notes.
updates = root / "Updates"
updates.mkdir(parents=True, exist_ok=True)
setup = b"setup program"
(updates / "Setup.exe").write_bytes(setup)
(updates / "update.json").write_text(json.dumps({
    "version": "99.0.0", "notes": "## New\n- Everything",
    "installer": {"url": "Setup.exe", "size": len(setup), "sha256": hashlib.sha256(setup).hexdigest()},
}), encoding="utf-8")


def wait_for_update_check():
    """Lets frames pass until the check ends, then one more for the editor to act on it."""
    for _ in range(200):
        editor.run_frames(1)
        if editor.update_status()["state"] != "checking":
            break
    editor.run_frames(1)


check(editor.update_status()["state"] == "idle", "headless runs don't check for updates on their own")
check(editor.check_for_updates(updates.resolve().as_uri() + "/update.json"), "check_for_updates starts")
wait_for_update_check()
status = editor.update_status()
check(status["state"] == "available" and status["version"] == "99.0.0" and status["offered"], f"an update is found: {status}")
check(status["dialog_open"] and "Everything" in status["notes"], "the Updates dialog shows what's new")
check(any(r["name"] == "Check for Updates" for r in editor.search("updates")), "the search finds Check for Updates")
editor.close_update_dialog()
editor.run_frames(1)
check(not editor.update_status()["dialog_open"], "close_update_dialog")
(updates / "update.json").write_text("{ broken", encoding="utf-8")
check(editor.check_for_updates(updates.resolve().as_uri() + "/update.json"), "check_for_updates starts again")
wait_for_update_check()
check(editor.update_status()["state"] == "failed" and editor.update_status()["error"], "a broken manifest fails with a reason")
editor.close_update_dialog()
check(bellows.find_entity("Player").is_in_group("Heroes") and bellows.group("Heroes").note == "The player and friends",
      "groups are saved with the scene")

# Navigation ---------------------------------------------------------------------------
# The new project's ground is a static collider, so there's something to walk on.
baked = editor.bake_navigation()
check(baked["tiles"] >= 1 and baked["polygons"] > 0 and baked["links"] == 0, f"bake_navigation ({baked})")
check((pathlib.Path(editor.asset_directory()) / "Scenes" / "Main.bnav").is_file(), "the navmesh is saved beside the scene")

# Global illumination ----------------------------------------------------------------------
check(raises(lambda: editor.bake_gi(), RuntimeError), "bake_gi without a GI Volume or Reflection Probe says to add one")
gi_entity = bellows.create_entity("GI Volume")
gi_entity.position = bellows.Vec3(0.0, 1.0, 0.0)
gi_volume = gi_entity.add_component(bellows.GIVolume)
gi_volume.size, gi_volume.probe_spacing, gi_volume.bounces = bellows.Vec3(2.0, 2.0, 2.0), 2.0, 1
probe_entity = bellows.create_entity("Reflection Probe")
probe_entity.position = bellows.Vec3(0.0, 1.0, 0.0)
reflection_probe = probe_entity.add_component(bellows.ReflectionProbe)
editor.save_scene()
gi = editor.bake_gi()
check(gi["volumes"] == 1 and gi["probes"] == 8 and gi["valid_probes"] <= 8 and gi["reflection_probes"] == 1, f"bake_gi ({gi})")
check(gi_volume.is_baked and reflection_probe.is_baked, "the GI Volume and Reflection Probe are baked")
baked_file = pathlib.Path(editor.asset_directory()) / "Scenes" / "Main.bgi"
check(baked_file.is_file() and baked_file.stat().st_size > 128 * 128 * 6 * 8, "the baked GI and reflections are saved beside the scene")
check(editor.open_scene("Scenes/Main.bscene"), "reopen the baked scene")
reflection_probe = bellows.find_entity("Reflection Probe").get_component(bellows.ReflectionProbe)
check(reflection_probe.is_baked, "the Reflection Probe's view loads with the scene")
bellows.find_entity("GI Volume").destroy()
bellows.find_entity("Reflection Probe").destroy()
editor.save_scene()

# Mesh colors set by a script are saved with the scene and load again -------------------------
painted = bellows.create_entity("Painted Box")
painted_mesh = painted.add_component(bellows.MeshRenderer)
painted_mesh.mesh = "Builtin/Cube"
painted_mesh.color = bellows.Vec4(1.0, 0.0, 0.0, 1.0)
check(editor.save_scene("Scenes/Painted.bscene"), "save the painted scene")
painted_text = (pathlib.Path(editor.asset_directory()) / "Scenes" / "Painted.bscene").read_text()
check("Runtime/" not in painted_text, "a script's mesh color saves no in-memory material")
check(editor.open_scene("Scenes/Main.bscene") and editor.open_scene("Scenes/Painted.bscene"), "reopen the painted scene")
painted_mesh = bellows.find_entity("Painted Box").get_component(bellows.MeshRenderer)
check(tuple(round(c, 3) for c in painted_mesh.color) == (1.0, 0.0, 0.0, 1.0), f"a script's mesh color loads again ({painted_mesh.color})")
check(editor.open_scene("Scenes/Main.bscene"), "back to the main scene")

# Asset IDs: renames and moves keep what names an asset pointing at it -------------------------
assets_root = pathlib.Path(editor.asset_directory())
moss_material = bellows.Material("Moss", color=bellows.Vec4(0.3, 0.6, 0.2, 1.0))
moss_material.save("Materials/Moss.bmat")
mossy = bellows.create_entity("Mossy Box")
mossy_mesh = mossy.add_component(bellows.MeshRenderer)
mossy_mesh.mesh = "Builtin/Cube"
mossy_mesh.material = "Materials/Moss.bmat"
check(editor.save_scene("Scenes/Mossy.bscene"), "save the scene that names a material")
moss_id = editor.asset_id("Materials/Moss.bmat")
check(moss_id is not None and moss_id.isdigit(), f"an asset has an ID in its .bimport ({moss_id})")
mossy_ids = json.loads((assets_root / "Scenes" / "Mossy.bscene").read_text())["AssetIDs"]
check(mossy_ids.get("Materials/Moss.bmat") == moss_id and all(not path.startswith("Builtin/") for path in mossy_ids),
      f"a saved scene keeps the ID of each asset it names ({mossy_ids})")
check(editor.find_uses("Materials/Moss.bmat")["files"] == ["Scenes/Mossy.bscene"], "find_uses lists the scene")
(assets_root / "Scripts").mkdir(parents=True, exist_ok=True)
(assets_root / "Scripts" / "MossTalk.py").write_text("PATH = 'Materials/Moss.bmat'\n")
check(editor.find_uses("Materials/Moss.bmat")["scripts"] == ["Scripts/MossTalk.py"], "find_uses lists a script that names it")

# Renamed in the editor: the open scene, its saved file and its undo steps all name the new name.
renamed_moss = editor.rename_asset("Materials/Moss.bmat", "Lichen")
check(renamed_moss == "Materials/Lichen.bmat", f"rename_asset keeps the file type ({renamed_moss})")
check(editor.asset_id("Materials/Lichen.bmat") == moss_id, "a renamed asset keeps its ID")
check(bellows.find_entity("Mossy Box").get_component(bellows.MeshRenderer).material == "Materials/Lichen.bmat",
      "the open scene names the renamed material")
check("Materials/Lichen.bmat" in (assets_root / "Scenes" / "Mossy.bscene").read_text()
      and "Moss.bmat" not in (assets_root / "Scenes" / "Mossy.bscene").read_text(), "the saved scene names the renamed material")
check(raises(lambda: editor.rename_asset("Materials/Lichen.bmat", "a/b"), ValueError), "a name with a folder in it is refused")

# Moved in the editor, into a new folder.
(assets_root / "Surfaces").mkdir(parents=True, exist_ok=True)
moved_moss = editor.move_asset("Materials/Lichen.bmat", "Surfaces")
check(moved_moss == "Surfaces/Lichen.bmat" and editor.asset_id(moved_moss) == moss_id, f"move_asset keeps the ID ({moved_moss})")
check(bellows.find_entity("Mossy Box").get_component(bellows.MeshRenderer).material == "Surfaces/Lichen.bmat",
      "the open scene names the moved material")

# Commands that write into the project keep to its assets: nothing lands beside or above the project.
outside_paths = ["../Outside.bscene", "/tmp/Outside.bscene", "Scenes/../../Outside.bscene", "C:/Outside.bscene", "Scenes/.../Outside.bscene"]
check(all(raises(lambda p=p: editor.save_scene(p), ValueError) for p in outside_paths), "save_scene refuses paths outside the assets")
check(raises(lambda: editor.move_asset(moved_moss, "../Outside"), ValueError)
      and raises(lambda: editor.move_asset("../Lichen.bmat", "Surfaces"), ValueError), "move_asset keeps to the assets")
check(raises(lambda: editor.rename_asset("../Lichen.bmat", "Moss"), ValueError), "rename_asset keeps to the assets")
check(raises(lambda: editor.create_effect("../Outside.beffect"), ValueError)
      and raises(lambda: editor.create_ui_theme("/tmp/Outside.btheme"), ValueError), "new effects and themes keep to the assets")
check(raises(lambda: editor.import_asset(str(assets_root / moved_moss), "../Outside"), ValueError), "import_asset keeps to the assets")
check(raises(lambda: editor.set_model_front("../Model.glb", "+Z"), ValueError)
      and raises(lambda: editor.set_texture_compression("/tmp/Texture.png", False), ValueError), "import settings keep to the assets")
check(raises(lambda: editor.open_scene("/tmp/Outside.bscene"), ValueError)
      and raises(lambda: editor.open_prefab("../Outside.bprefab"), ValueError), "scenes and prefabs a save writes back open only from the assets")
check(not (assets_root.parent / "Outside.bscene").exists() and not (assets_root.parent / "Outside").exists(), "nothing was written outside")
# A full path inside the Assets folder is its asset path.
open_scene_path = editor.scene_path()
check(editor.save_scene(str(assets_root / open_scene_path)) and editor.scene_path() == open_scene_path,
      f"save_scene takes a full path inside the assets as its asset path ({editor.scene_path()})")

# Moved outside the editor (a file manager or Git), with its .bimport: found by its ID when the scene opens.
check(editor.save_scene(), "save the scene naming the moved material")
shutil.move(str(assets_root / "Surfaces" / "Lichen.bmat"), str(assets_root / "Materials" / "Lichen.bmat"))
shutil.move(str(assets_root / "Surfaces" / "Lichen.bmat.bimport"), str(assets_root / "Materials" / "Lichen.bmat.bimport"))
check(editor.open_scene("Scenes/Mossy.bscene"), "reopen the scene after the material moved outside Bellows")
check(bellows.find_entity("Mossy Box").get_component(bellows.MeshRenderer).material == "Materials/Lichen.bmat",
      "the scene finds the material moved outside Bellows by its ID")
check(editor.open_scene("Scenes/Main.bscene"), "back to the main scene")

# Imported textures: material maps are compressed once into the project's import cache ----------
def write_png(path: pathlib.Path, width: int, height: int) -> None:
    """A small RGB gradient, written with the standard library."""
    import struct
    import zlib
    rows = b"".join(b"\x00" + bytes(v for x in range(width) for v in (x * 8 % 256, y * 8 % 256, 128)) for y in range(height))
    def chunk(kind: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))

import_cache = root / "Game" / ".bellows" / "Imported"
write_png(assets_root / "Textures" / "Slate.png", 32, 32)
check(editor.texture_compression("Textures/Slate.png"), "a texture is compressed where materials use it unless turned off")
slate_material = bellows.Material("Slate")
slate_material.albedo_map = "Textures/Slate.png"
slate_material.save("Materials/Slate.bmat")
slate = bellows.create_entity("Slate Box")
slate_mesh = slate.add_component(bellows.MeshRenderer)
slate_mesh.mesh = "Builtin/Cube"
slate_mesh.material = "Materials/Slate.bmat"
editor.run_frames(2)
imported = sorted(import_cache.rglob("*.btex")) if import_cache.exists() else []
check(len(imported) == 1, f"the material's texture was imported into the project's cache ({imported})")
editor.set_texture_compression("Textures/Slate.png", False)
check(not editor.texture_compression("Textures/Slate.png"), "compression can be turned off")
check(json.loads((assets_root / "Textures" / "Slate.png.bimport").read_text())["Texture"]["Compression"] == "None",
      "the setting is kept in the texture's .bimport")
editor.run_frames(2)
check(slate_mesh.material == "Materials/Slate.bmat", "the box keeps its material while it loads again")
editor.set_texture_compression("Textures/Slate.png", True)
check(raises(lambda: editor.set_texture_compression("Materials/Slate.bmat", False), RuntimeError),
      "only a texture's compression can be changed")
slate.destroy()
editor.run_frames(1)

# Prefabs ------------------------------------------------------------------------------
player = bellows.find_entity("Player")
child = bellows.create_entity("Hat")
child.parent = player
check(editor.save_prefab(player, "Prefabs/Player.bprefab"), "save prefab")
copy = bellows.instantiate("Prefabs/Player.bprefab", bellows.Vec3(5.0, 0.0, 0.0))
check(copy is not None and copy.find_child("Hat") is not None, "prefab instantiates with children")
copy.name = "Player Copy"
editor.commit("Instantiate")

# Linked prefabs: Save as Prefab linked the player; copies follow their file and keep their own changes --
info = editor.prefab_copy(player)
check(info is not None and info["linked"] and info["prefab"] == "Prefabs/Player.bprefab", f"save_prefab links the entity to its new prefab ({info})")
check(editor.prefab_overrides(player) == [], "a freshly linked copy has no overrides")
check(editor.prefab_copy(copy.find_child("Hat"))["copy"] == copy, "a part knows the copy it's in")
copy.find_child("Hat").transform.position = bellows.Vec3(0.0, 2.0, 0.0)
editor.commit("Raise the hat")
overrides = editor.prefab_overrides(copy)
check(len(overrides) == 1 and overrides[0]["entity"] == "Hat" and overrides[0]["what"] == "Transform > Translation"
      and overrides[0]["kind"] == "changed", f"the copy lists its override ({overrides})")
prefab_file = assets_root / "Prefabs" / "Player.bprefab"
before_apply = prefab_file.read_text(encoding="utf-8")
hat_height = bellows.find_entity("Player").find_child("Hat").transform.position.y
copy = editor.apply_prefab(copy)
check(editor.prefab_overrides(copy) == [], "an applied copy has nothing left to list")
player = bellows.find_entity("Player")
check(abs(player.find_child("Hat").transform.position.y - 2.0) < 1e-5, "every copy shows what was applied")
check(abs(copy.transform.position.x - 5.0) < 1e-5, "the applied copy stays where it was placed")
editor.undo()
check(prefab_file.read_text(encoding="utf-8") == before_apply, "undo writes the prefab file back")
check(abs(bellows.find_entity("Player").find_child("Hat").transform.position.y - hat_height) < 1e-5, "undo puts the other copies back")
check(len(editor.prefab_overrides(bellows.find_entity("Player Copy"))) == 1, "undo gives the copy its override back")
editor.redo()
check(abs(bellows.find_entity("Player").find_child("Hat").transform.position.y - 2.0) < 1e-5, "redo applies again")
copy = bellows.find_entity("Player Copy")
copy.find_child("Hat").name = "Cap"
editor.commit("Rename the hat")
copy = editor.revert_prefab_override(copy, 0)
check(copy.find_child("Hat") is not None and copy.find_child("Cap") is None, "one override can be reverted")
check(raises(lambda: editor.revert_prefab_override(copy, 5), ValueError), "an override number past the list is refused")

# A prefab changed on disk updates its copies within a second or so of the editor's time. On a slow machine (the
# software renderer, a debug build) frames take long and each counts for at most a tenth of a second, so the wait
# is generous.
data = json.loads(prefab_file.read_text(encoding="utf-8"))
next(entity for entity in data["Entities"] if entity["Name"] == "Hat")["Name"] = "Crown"
prefab_file.write_text(json.dumps(data, indent=1), encoding="utf-8")
deadline = time.time() + 30.0
while time.time() < deadline and bellows.find_entity("Player Copy").find_child("Crown") is None:
    editor.run_frames(5)
check(bellows.find_entity("Player Copy").find_child("Crown") is not None, "a prefab saved outside the editor updates its copies")

# Variants and prefab mode.
variant = editor.create_prefab_variant("Prefabs/Player.bprefab")
check(variant == "Prefabs/Player Variant.bprefab", f"create_prefab_variant names it after its base ({variant})")
check(editor.create_prefab_variant("Prefabs/Player.bprefab") == "Prefabs/Player Variant 2.bprefab", "a second variant gets the next name")
scene_dirty = editor.is_dirty()
editor.open_prefab(variant)
check(editor.editing_prefab() == variant, "open_prefab opens prefab mode")
editor.play()
check(editor.state() == "edit", "a prefab isn't played on its own")
variant_root = bellows.find_entity("Player")
check(variant_root is not None and bellows.find_entity("Player Copy") is None, "prefab mode shows the prefab in place of the scene")
variant_root.transform.scale = bellows.Vec3(2.0, 2.0, 2.0)
editor.commit("Bigger")
check(editor.is_dirty(), "a change in prefab mode is unsaved until saved")
editor.close_prefab(save=True)
check(editor.editing_prefab() is None and bellows.find_entity("Player Copy") is not None, "back to the scene as it was")
check(editor.is_dirty() == scene_dirty, "going back keeps whether the scene had unsaved changes")
check(json.loads((assets_root / "Prefabs" / "Player Variant.bprefab").read_text(encoding="utf-8"))["Base"] == "Prefabs/Player.bprefab",
      "the variant is saved as a variant")
big = bellows.instantiate(variant, bellows.Vec3(-5.0, 0.0, 0.0))
check(abs(big.transform.scale.x - 2.0) < 1e-5 and big.find_child("Crown") is not None, "a copy of the variant has its change and its base's parts")
big.name = "Big Player"
editor.commit("Place the variant")
variant_text = (assets_root / "Prefabs" / "Player Variant.bprefab").read_text(encoding="utf-8")
editor.open_prefab(variant)
bellows.find_entity("Player").transform.scale = bellows.Vec3(3.0, 3.0, 3.0)
editor.commit("Even bigger")
editor.close_prefab(save=False)
check((assets_root / "Prefabs" / "Player Variant.bprefab").read_text(encoding="utf-8") == variant_text, "close_prefab(save=False) leaves the file as it was")

# The effect tab: a .beffect opens like a prefab, with its length and a looping preview of its layers.
effects = assets_root / "Effects"
effects.mkdir(parents=True, exist_ok=True)
(effects / "Pop.beffect").write_text('{"Effect": 1, "Length": 1.0, "Entities": []}', encoding="utf-8")
editor.open_prefab("Effects/Pop.beffect")
check(editor.editing_prefab() == "Effects/Pop.beffect" and editor.effect_length() == 1.0, "open_prefab opens an effect in the effect tab")
pop_root = bellows.find_entity("Pop")
check(pop_root is not None and editor.effect_preview_time() is not None, "a new effect gets a root, and its preview plays")
sparks_layer = editor.add_effect_layer("particles")
flash_layer = editor.add_effect_layer("light", 0.2)
shake_layer = editor.add_effect_layer("camera_shake", 0.5)
check(sparks_layer.parent == pop_root and sparks_layer.name == "Particles" and sparks_layer.has_component(bellows.ParticleEmitter)
      and flash_layer.has_component(bellows.PointLight) and abs(flash_layer.get_component(bellows.EffectLayer).start - 0.2) < 1e-5
      and shake_layer.get_component(bellows.EffectLayer).shake_strength > 0.0,
      "add_effect_layer adds each kind of layer under the root")
check(editor.add_effect_layer("particles").name == "Particles 2", "a second layer of a kind gets the next name")
try:
    editor.add_effect_layer("smoke")
    check(False, "an unknown layer kind raises ValueError")
except ValueError:
    check(True, "an unknown layer kind raises ValueError")
editor.set_effect_length(0.8)
check(abs(editor.effect_length() - 0.8) < 1e-5 and editor.is_dirty(), "set_effect_length changes the length as an unsaved change")
editor.play_effect_preview()
editor.run_frames(6)
check(not bellows.find_entity("Light").active and bellows.find_entity("Particles").active,
      "the preview keeps a layer off until its start")
editor.run_frames(12)
check(bellows.find_entity("Light").active, "the preview turns a layer on at its start")
editor.undo()
check(abs(editor.effect_length() - 1.0) < 1e-5, "undo puts the effect's length back")
editor.redo()
editor.save_open_prefab()
saved_effect = json.loads((effects / "Pop.beffect").read_text(encoding="utf-8"))
check(abs(saved_effect["Length"] - 0.8) < 1e-5 and len(saved_effect["Entities"]) == 5
      and all(entity.get("Active", True) for entity in saved_effect["Entities"]),
      "the effect is saved with its length and every layer on, whatever the preview showed")
editor.stop_effect_preview()
check(editor.effect_preview_time() is None and bellows.find_entity("Light").active, "stop_effect_preview turns every layer back on")
editor.close_prefab(save=False)
check(editor.editing_prefab() is None and editor.effect_length() is None, "back to the scene from the effect tab")
pop_player = bellows.create_entity("Pop Player")
pop_player.add_component(bellows.Effect).effect = "Effects/Pop.beffect"
editor.run_frames(3)
check(pop_player.get_component(bellows.Effect).playing and abs(pop_player.get_component(bellows.Effect).length - 0.8) < 1e-5,
      "an Effect in the scene plays the saved effect in the editor")
bellows.destroy(pop_player)
editor.commit("Effect player gone")

# Unlink and link again.
big = bellows.find_entity("Big Player")
check(abs(big.transform.scale.x - 2.0) < 1e-5, "the copy of the variant kept the saved variant, not the change let go")
editor.unlink_prefab(big)
check(not editor.prefab_copy(big)["linked"], "unlink_prefab turns a copy into plain entities")
big = editor.link_prefab(big)
check(editor.prefab_copy(big)["linked"] and editor.prefab_overrides(big) == [], "link_prefab links it again, matching its entities")
# Updating copies loads the scene again (as undo does): entities are found again by name.
player = bellows.find_entity("Player")

# Model front: a +Z-front model is turned at import, by a setting kept beside it ------------
import struct
models = pathlib.Path(editor.asset_directory()) / "Models"
models.mkdir(parents=True, exist_ok=True)
(models / "Front.bin").write_bytes(struct.pack("<9f", -0.5, 0, 1, 0.5, 0, 1, 0, 1, 2))
(models / "Front.gltf").write_text(
    '{"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],'
    ' "meshes": [{"primitives": [{"attributes": {"POSITION": 0}}]}],'
    ' "buffers": [{"uri": "Front.bin", "byteLength": 36}], "bufferViews": [{"buffer": 0, "byteLength": 36}],'
    ' "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3",'
    ' "min": [-0.5, 0, 1], "max": [0.5, 1, 2]}]}',
    encoding="utf-8")
check(editor.model_front("Models/Front.gltf") == "+Z", "a new project turns +Z-front models by default")
editor.set_model_front("Models/Front.gltf", "-Z")
check(editor.model_front("Models/Front.gltf") == "-Z", "set_model_front")
check((models / "Front.gltf.bimport").is_file(), "the setting is saved beside the model")
for bad_call in (lambda: editor.set_model_front("Models/Front.gltf", "up"),
                 lambda: editor.set_model_front("Scenes/Main.bscene", "+Z"),
                 lambda: editor.model_front("Builtin/Cube")):
    try:
        bad_call()
        check(False, "bad model front calls raise ValueError")
    except ValueError:
        check(True, "bad model front calls raise ValueError")
editor.set_model_front("Models/Front.gltf", "+Z")

# Clip events: saved with the model, given to the loaded clip at once ---------------------------
column_path = editor.import_asset(str(pathlib.Path(__file__).resolve().parents[1] / "Data" / "SkinnedColumn.glb"), "Models")
check(editor.clip_events(column_path, "Bend") == [], "a clip starts with no events")
editor.set_clip_events(column_path, "Bend", [(1.5, "late"), [0.5, "  footstep "], (9.0, "end")])
check(editor.clip_events(column_path, "Bend") == [(0.5, "footstep"), (1.5, "late"), (2.0, "end")],
      "clip events are tidied (trimmed, held to the clip, in time order) and saved")
column = bellows.create_entity("Column")
column.add_component(bellows.MeshRenderer).mesh = column_path
animator = column.add_component(bellows.Animator)
animator.start_clip = "Bend"
editor.run_frames(2)
check([name for _, name in animator.events("Bend")] == ["footstep", "late", "end"], "the loaded clip has the events")
editor.set_clip_events(column_path, "Bend", [(0.25, "step")])
check(animator.events("Bend") == [[0.25, "step"]], "a change reaches the loaded clip without reloading the model")
for bad_events in ([(-1.0, "early")], [(0.5, "   ")], [(0.5, "x" * 65)], [("soon", "step")], ["step"], [(0.1, "a", "b")]):
    try:
        editor.set_clip_events(column_path, "Bend", bad_events)
        check(False, "unusable clip events raise ValueError")
    except ValueError:
        check(True, "unusable clip events raise ValueError")
check(editor.clip_events(column_path, "Bend") == [(0.25, "step")], "a refused change keeps the saved events")
editor.set_clip_events(column_path, "Bend", [])
check(editor.clip_events(column_path, "Bend") == [], "an empty list clears a clip's events")
column.destroy()
editor.commit("Clip events")

# Play mode ----------------------------------------------------------------------------
scripts = pathlib.Path(editor.asset_directory()) / "Scripts"
(scripts / "Mover.py").write_text(
    "import bellows\n\n"
    "class Mover(bellows.Script):\n"
    "    speed: float = 2.0\n\n"
    "    def on_update(self, dt):\n"
    "        self.entity.translate(bellows.Vec3(self.speed * dt, 0.0, 0.0))\n",
    encoding="utf-8")
script = player.add_component(bellows.ScriptComponent)
script.path = "Scripts/Mover.py"
editor.commit("Add script")
edit_count = len(bellows.get_entities())

editor.play()
check(editor.state() == "play", "play mode")
editor.run_frames(30)
moved = bellows.find_entity("Player")
check(moved.transform.position.x > 1.5, f"script moved the player during play ({moved.transform.position.x})")
bellows.create_entity("Spawned during play")
editor.pause(True)
check(editor.state() == "pause", "pause")
paused_x = bellows.find_entity("Player").transform.position.x
editor.run_frames(5)
check(bellows.find_entity("Player").transform.position.x == paused_x, "paused games do not update")
editor.step(1)
editor.run_frames(1)
check(bellows.find_entity("Player").transform.position.x > paused_x, "step advances a paused game")

# Hot reload: saving a script during play swaps in its new code (polled twice a second).
editor.pause(False)
mover = scripts / "Mover.py"
mover.write_text(
    "import bellows\n\n"
    "class Mover(bellows.Script):\n"
    "    speed: float = 2.0\n\n"
    "    def on_update(self, dt):\n"
    "        self.entity.name = 'Reloaded Player'\n",
    encoding="utf-8")
# The new file must look newer even when written within the same clock tick.
stat = mover.stat()
os.utime(mover, ns=(stat.st_atime_ns, stat.st_mtime_ns + 2_000_000_000))
editor.run_frames(45)
check(bellows.find_entity("Reloaded Player") is not None, "a script saved during play is reloaded")

# load_scene during play loads into the play copy: a kept entity stays, the rest is replaced.
(pathlib.Path(editor.asset_directory()) / "Scenes" / "Next.bscene").write_text(
    '{"Version": 1, "Scene": "Next", "Entities": [{"ID": 424242, "Name": "Next Level Thing", "Parent": 0}]}',
    encoding="utf-8")
bellows.find_entity("Reloaded Player").keep_across_scenes = True
check(bellows.load_scene("Scenes/Next.bscene"), "load_scene during play")
editor.run_frames(2)
check(bellows.find_entity("Next Level Thing") is not None, "the next scene is loaded during play")
check(bellows.find_entity("Reloaded Player") is not None, "a kept entity stays through load_scene")
check(bellows.find_entity("Spawned during play") is None, "entities that aren't kept go with the old scene")
editor.stop()
check(bellows.find_entity("Next Level Thing") is None, "load_scene in play never changes the edited scene")
check(not bellows.find_entity("Player").keep_across_scenes, "keep_across_scenes set in play stays in play")
check(editor.state() == "edit", "stop")
check(abs(bellows.find_entity("Player").transform.position.x - 1.0) < 1e-5, "stopping restores the edited scene")
check(len(bellows.get_entities()) == edit_count, "entities spawned in play mode are discarded")
check(editor.script_error_count() == 0, "no script errors")

# Profiler: every frame is timed, part by part --------------------------------------------
editor.clear_profiler()
check(editor.profiler_frames(5) == [], "clear_profiler forgets the frames")
editor.play()
editor.run_frames(10)
frames = editor.profiler_frames(5)
check(len(frames) == 5, f"profiler_frames returns the newest frames ({len(frames)})")
check(all(b["index"] == a["index"] + 1 for a, b in zip(frames, frames[1:])), "profiler frames are consecutive, newest last")
newest = frames[-1]
names = [scope["name"] for scope in newest["scopes"]]
for part in ("Events", "EditorLayer", "Scene Update", "Scripts", "Scripts/Mover.py", "Scene Render", "Render Passes", "Editor UI"):
    check(part in names, f"the profiler times '{part}' ({names})")
check(all(0.0 <= scope["ms"] and scope["start_ms"] + scope["ms"] <= newest["cpu_ms"] + 1e-6 for scope in newest["scopes"]),
      "every scope lies inside its frame")
by_name = {scope["name"]: scope for scope in newest["scopes"]}
check(by_name["Scripts/Mover.py"]["depth"] == by_name["Scripts"]["depth"] + 1, "a script's time is inside Scripts")
summary = {row["name"]: row for row in editor.profiler_summary(5)}
check(summary["Scene Update"]["calls"] == 1.0, "Scene Update runs once a frame")
check(summary["Scene Update"]["total_ms"] >= summary["Scene Update"]["self_ms"] >= 0.0, "self time is part of total time")
# GPU times arrive a few frames after their frame: the newest frames don't have them yet.
check(editor.gpu_timing_supported(), "the GPU can be timed here")
recent = editor.profiler_frames(10)
timed = [frame for frame in recent if frame["gpu_timed"]]
check(len(timed) >= 4 and not recent[-1]["gpu_timed"], f"older frames have GPU times, the newest not yet ({len(timed)} of 10)")
gpu_names = [scope["name"] for scope in timed[-1]["gpu_scopes"]]
for part in ("Viewport", "Shadows", "Opaque", "Tone Mapping", "Editor UI"):
    check(part in gpu_names, f"the profiler times '{part}' on the GPU ({gpu_names})")
check(timed[-1]["gpu_ms"] > 0.0, "a frame's GPU time adds up its renderers")
gpu_summary = {row["name"]: row for row in editor.profiler_summary(10, gpu=True)}
check(gpu_summary["Viewport"]["depth"] == 0 and gpu_summary["Shadows"]["depth"] == 1, "passes are inside their renderer")
editor.set_profiler_paused(True)
check(editor.profiler_paused(), "set_profiler_paused")
last = editor.profiler_frames(1)[0]["index"]
editor.run_frames(3)
check(editor.profiler_frames(1)[0]["index"] == last, "a paused profiler keeps the frames it has")
editor.set_profiler_paused(False)
editor.run_frames(2)
check(editor.profiler_frames(1)[0]["index"] > last, "recording resumes")
editor.stop()

# ForgeScript debugger: a breakpoint pauses the game, then step, look and go on ----------
(scripts / "Counter.forge").write_text(
    "set ticks to 0\n"
    "when update with delta\n"
    "\tadd 1 to ticks\n"
    "\tset my name to \"Counter {ticks}\"\n"
    "end\n",
    encoding="utf-8")
counter = bellows.create_entity("Counter")
counter.add_component(bellows.ScriptComponent).path = "Scripts/Counter.forge"
editor.commit("Add counter")
editor.set_breakpoints("Scripts/Counter.forge", [3, 0, 3])
check(editor.breakpoints("Scripts/Counter.forge") == [3], "breakpoint lines are cleaned up")
editor.play()
editor.run_frames(2)
debug = editor.debug_state()
check(debug["stopped"] and debug["file"] == "Scripts/Counter.forge" and debug["line"] == 3, f"stops at the breakpoint ({debug})")
check(debug["reason"] == "breakpoint", "the stop says why")
check(editor.state() == "pause", "a stop pauses the game")
check(debug["stack"][0]["function"] == "when update", "the call stack names the handler")
check(any(v["name"] == "delta" for v in debug["variables"]), "the handler's variables are shown")
check(any(v["name"] == "ticks" and v["value"] == "0" for v in debug["script_variables"]), "the script's variables are shown")
editor.run_frames(3)
check(editor.debug_state()["line"] == 3, "the game stays still while a script is stopped")
check(editor.debug_step_over(), "step over")
check(editor.debug_state()["line"] == 4, "step over goes to the next line")
editor.set_breakpoints("Scripts/Counter.forge", [])
check(editor.debug_continue(), "continue")
check(editor.state() == "play" and not editor.debug_state()["stopped"], "continuing lets the game run again")
editor.run_frames(3)
check(bellows.find_entity("Counter") is None, "the script runs freely after the breakpoint is removed")
check(editor.debug_pause(), "pause at the next line")
editor.run_frames(1)
debug = editor.debug_state()
check(debug["stopped"] and debug["reason"] == "pause", f"pause stops the next line ({debug})")
editor.stop()
check(editor.state() == "edit" and not editor.debug_state()["stopped"], "play stops even while a script is held")
check(not editor.debug_continue(), "nothing to continue after play stops")

# Conditions, log points and Evaluate
editor.set_breakpoint("Scripts/Counter.forge", 4, condition="ticks >= 3")
editor.set_breakpoint("Scripts/Counter.forge", 3, log_message="tick {ticks}")
details = editor.breakpoint_details("Scripts/Counter.forge")
check(details == [{"line": 3, "condition": "", "log_message": "tick {ticks}"},
                  {"line": 4, "condition": "ticks >= 3", "log_message": ""}], f"breakpoint details ({details})")
editor.set_breakpoints("Scripts/Counter.forge", [3, 4])
check(editor.breakpoint_details("Scripts/Counter.forge") == details, "setting the same lines keeps their details")
try:
    editor.set_breakpoint("Scripts/Counter.forge", 0)
    check(False, "a breakpoint at line 0 is refused")
except ValueError:
    pass
try:
    editor.debug_evaluate("ticks")
    check(False, "nothing to evaluate while nothing is stopped")
except ValueError:
    pass
editor.play()
editor.run_frames(6)
debug = editor.debug_state()
check(debug["stopped"] and debug["line"] == 4 and debug["message"] == "", f"a condition stops only when it is true ({debug})")
check(editor.debug_evaluate("ticks") == {"type": "number", "value": "3"}, "Evaluate reads a script variable")
check(editor.debug_evaluate("ticks * 2 + delta * 0")["value"] == "6", "Evaluate reads the handler's variables")
try:
    editor.debug_evaluate("ticks +")
    check(False, "a line with a mistake can't be worked out")
except ValueError as error:
    check(str(error) != "", "Evaluate says why it can't work a line out")
check(editor.debug_evaluate("ticks")["value"] == "3", "working things out never changes the game")
editor.set_breakpoint("Scripts/Counter.forge", 4, condition="nothing.size > 1")
check(editor.debug_continue(), "continue past the condition")
editor.run_frames(1)
debug = editor.debug_state()
check(debug["stopped"] and debug["line"] == 4 and "nothing.size > 1" in debug["message"],
      f"a condition that can't be worked out stops, with the reason ({debug})")
editor.stop()
editor.clear_breakpoints()
check(editor.script_error_count() == 0, "no script errors while debugging")

# Play in a game window: the runtime plays the open scene in its own process ------------
def wait_for_game(seconds):
    deadline = time.monotonic() + seconds
    while editor.is_game_running() and time.monotonic() < deadline:
        editor.run_frames(5)
    editor.run_frames(1)


try:
    editor.play_in_window("somewhere")
    check(False, "an unknown scene choice is refused")
except ValueError:
    pass
first_log = editor.latest_log_sequence()
check(editor.play_in_window(headless=True, frames=30), "the game window starts")
check(editor.state() == "edit", "the editor keeps editing while the game window runs")
wait_for_game(180)
check(not editor.is_game_running(), "the game window ends after its frames")
check(editor.game_exit_code() == 0, f"the game window ends cleanly ({editor.game_exit_code()})")
game_lines = [entry["text"] for entry in editor.logs(first_log)]
check(any("[Game]" in line and "PlayScene.bscene" in line for line in game_lines),
      "the game's log reaches the Console, and it played the open scene")
check(any("Game window closed" in line for line in game_lines), "the Console says the game window closed")

check(editor.play_in_window(headless=True), "a game window without a frame limit starts")
editor.run_frames(2)
check(editor.is_game_running(), "it keeps running")
editor.stop_game()
check(not editor.is_game_running() and editor.game_exit_code() != 0, "stop_game ends it")
check(any("Game window stopped" in entry["text"] for entry in editor.logs(first_log)), "the Console says it was stopped")

# Screenshots --------------------------------------------------------------------------
editor.set_camera((4.0, 3.0, 6.0), (0.0, 0.5, 0.0))
shot = output / "viewport.png"
editor.screenshot(str(shot), 640, 360)
check(shot.is_file() and shot.stat().st_size > 1000, "viewport screenshot")
window = output / "window.png"
editor.capture_window(str(window))
check(window.is_file() and window.stat().st_size > 1000, "window screenshot")

# The UI view: the game's screen at a set size, with handles on the selected UI rect ----
def png_size(path):
    header = pathlib.Path(path).read_bytes()[16:24]
    return int.from_bytes(header[:4], "big"), int.from_bytes(header[4:], "big")


saved_view = editor.ui_view()
check(saved_view["width"] >= 64 and saved_view["height"] >= 64, "the UI view has a size")
menu = bellows.create_entity("Menu")
menu.add_component(bellows.UICanvas)
button = bellows.create_entity("Button", parent=menu)
button_rect = button.add_component(bellows.UIRect)
button_rect.offset_min = bellows.Vec3(40.0, 30.0, 0.0)
button_rect.offset_max = bellows.Vec3(240.0, 90.0, 0.0)
editor.select(button)
editor.set_ui_view(True, 320, 180)
check(editor.ui_view() == {"enabled": True, "width": 320, "height": 180}, "set_ui_view sets the state and size")
ui_shot = output / "ui_view.png"
editor.screenshot(str(ui_shot))
check(png_size(ui_shot) == (320, 180), f"a UI view screenshot is the UI view's size ({png_size(ui_shot)})")
editor.capture_window(str(output / "ui_view_window.png"))	# Draws the rect tool over the fitted image
editor.set_ui_view(False)
check(editor.ui_view() == {"enabled": False, "width": 320, "height": 180}, "turning the UI view off keeps its size")
for bad in ((100, 0), (32, 32), (9000, 100)):
    try:
        editor.set_ui_view(True, *bad)
        check(False, f"set_ui_view refuses {bad}")
    except ValueError:
        pass
check(not editor.ui_view()["enabled"], "a refused size changes nothing")
editor.set_ui_view(saved_view["enabled"], saved_view["width"], saved_view["height"])
editor.clear_selection()
menu.destroy()

# UI templates and anchor presets ----
templates = editor.ui_templates()
check("main_menu" in templates and "hud" in templates and "text_input" in templates, f"ui_templates lists the templates ({templates})")
main_menu = editor.create_ui("Main Menu")
check(main_menu.has_component(bellows.UICanvas) and main_menu.name == "Main Menu", "create_ui makes a Main Menu with its own canvas")
check(editor.selection() == [main_menu], "create_ui selects what it made")
buttons = bellows.find_entity("Buttons")
check(buttons is not None and [child.name for child in buttons.children] == ["Play", "Settings", "Quit"], "the Main Menu's three buttons")
slider = editor.create_ui("slider", parent=buttons)
check(slider.parent == buttons and slider.has_component(bellows.UISlider), "a widget goes inside the canvas its parent is in")
hud = editor.create_ui("hud")
fill = bellows.find_entity("Fill")
check(fill is not None and abs(fill.get_component(bellows.UIRect).anchor_max.x - 0.75) < 1e-6, "the HUD's health bar fill")
editor.run_frames(1)
panel = editor.create_ui("panel")
editor.run_frames(1)
check(panel.get_component(bellows.UIImage).theme_style, "a new panel is drawn in its theme's style")
editor.create_ui_theme("Themes/AutomationNight.btheme", "Dark")
check(pathlib.Path(editor.asset_directory(), "Themes", "AutomationNight.btheme").exists(), "create_ui_theme writes the theme")
editor.create_ui_theme("Themes/AutomationContrast.btheme", "High Contrast")
check(pathlib.Path(editor.asset_directory(), "Themes", "AutomationContrast.btheme").exists(), "create_ui_theme starts from the High Contrast look")
controls = editor.create_ui("controls_screen")
check(controls.name == "Controls Screen" and controls.get_component(bellows.UICanvas).modal, "create_ui makes a modal Controls Screen")
reset_button = bellows.find_entity("Reset Controls")
check(reset_button is not None and reset_button.get_component(bellows.UIBinding).kind == "reset", "the Controls Screen's reset button")
check(bellows.find_entity("Jump") is not None, "the Controls Screen has a row for the project's jump action")
controls.get_component(bellows.UICanvas).visible = False
editor.commit("Add the controls screen")
try:
    bellows.rebind_action("jump", "Key:E")
    check(False, "rebind_action refuses to change the editor's actions outside play")
except ValueError:
    pass

# A rebind made in one play is the player's, and the next play starts with it; the game's quitting
# handlers still see it when play stops, as an exported game's do
probe_scripts = pathlib.Path(editor.asset_directory()) / "Scripts"
probe_scripts.mkdir(parents=True, exist_ok=True)
(probe_scripts / "QuitProbe.py").write_text(
    "import pathlib\n"
    "import bellows\n\n\n"
    "class QuitProbe(bellows.Script):\n"
    "    def on_event(self, name, *values):\n"
    "        if name == \"game quitting\":\n"
    "            pathlib.Path(bellows.user_folder(), \"QuitProbe.txt\").write_text(bellows.action_binding(\"jump\"))\n",
    encoding="utf-8")
quit_probe = pathlib.Path(bellows.user_folder(), "QuitProbe.txt")
if quit_probe.exists():
    quit_probe.unlink()
probe = bellows.create_entity("Quit Probe")
probe.add_component(bellows.ScriptComponent).path = "Scripts/QuitProbe.py"
editor.commit("Add quit probe")
editor.play()
editor.run_frames(1)
bellows.reset_controls()
bellows.rebind_action("jump", "Key:E")
editor.stop()
check(bellows.action_binding("jump") == "Key:Space", "outside play the actions are the project's again")
check(quit_probe.exists() and quit_probe.read_text() == "Key:E", "the game's quitting handlers still see the player's controls")
editor.play()
editor.run_frames(1)
check(bellows.action_binding("jump") == "Key:E", f"the next play starts with the player's rebind ({bellows.action_binding('jump')!r})")
bellows.reset_controls()
editor.stop()
bellows.find_entity("Quit Probe").destroy()
editor.commit("Remove quit probe")
quit_probe.unlink()
for bad_theme in (lambda: editor.create_ui_theme("Themes/AutomationNight.btheme", "Light"),
                  lambda: editor.create_ui_theme("Themes/Neon.btheme", "Neon"),
                  lambda: editor.create_ui_theme("Themes/Night.json")):
    try:
        bad_theme()
        check(False, "create_ui_theme refuses a taken path, an unknown look or a path that isn't a theme's")
    except RuntimeError:
        pass
editor.select_asset("Themes/AutomationNight.btheme")
check(editor.selected_asset() == "Themes/AutomationNight.btheme" and editor.selection() == [], "select_asset selects a theme for the Inspector")
editor.run_frames(3)    # The Inspector draws the theme editor and its preview
editor.select_asset("")
check(editor.selected_asset() == "", "select_asset(\"\") selects none")
try:
    editor.select_asset("Themes/Missing.btheme")
    check(False, "select_asset refuses a missing asset")
except ValueError:
    pass
rect = panel.get_component(bellows.UIRect)
size_before, offset_before = rect.size, rect.offset_min
editor.set_ui_anchors(panel, "bottom_right")
check(abs(rect.anchor_min.x - 1.0) < 1e-6 and abs(rect.anchor_max.y - 1.0) < 1e-6, "set_ui_anchors sets a preset's anchors")
# The rect stays put (the C++ tests check its place on screen): same size, offsets now from the corner.
check(abs(rect.size.x - size_before.x) < 0.01 and abs(rect.size.y - size_before.y) < 0.01, "set_ui_anchors keeps the size")
check(rect.offset_min.x < offset_before.x and rect.offset_min.y < offset_before.y, "set_ui_anchors keeps the place")
editor.set_ui_anchors(panel, "full_rect", move=True)
check(abs(rect.offset_min.x) < 0.01 and abs(rect.offset_max.y) < 0.01, "move=True fills the parent for Full Rect")
plain = bellows.create_entity("Plain")
for bad_call in (lambda: editor.create_ui("pause_menu"), lambda: editor.set_ui_anchors(panel, "middle"),
                 lambda: editor.set_ui_anchors(plain, "center")):
    try:
        bad_call()
        check(False, "a bad template, preset or entity raises ValueError")
    except ValueError:
        pass
editor.clear_selection()
for entity in (main_menu, hud, panel.parent, plain):
    entity.destroy()

# 2D projects and the 2D view ----------------------------------------------------------
check(editor.project_dimension() == "3D" and not editor.view_2d(), "a 3D project opens in the 3D view")
editor.set_view_2d(True)
check(editor.view_2d(), "set_view_2d switches to the 2D view")
editor.set_camera(bellows.Vec3(0.0, 0.0, 10.0), bellows.Vec3(4.0, -3.0, 0.0))
target = editor.camera_target()
check(abs(target.x - 4.0) < 1e-5 and abs(target.y + 3.0) < 1e-5 and abs(target.z) < 1e-5, "in the 2D view the camera centers on the target's x and y")
editor.run_frames(2)
editor.set_view_2d(False)
check(not editor.view_2d(), "set_view_2d(False) goes back to 3D")
try:
    editor.new_project(str(root / "Flat"), "Flat Game", "4D")
    check(False, "new_project rejects a dimension that isn't 2D or 3D")
except ValueError:
    pass
check(editor.new_project(str(root / "Flat"), "Flat Game", "2D"), "new_project makes a 2D project")
check(editor.project_dimension() == "2D" and editor.view_2d(), "a 2D project opens in the 2D view")
flat_player = bellows.find_entity("Player")
check(flat_player is not None and flat_player.get_component("SpriteRenderer").texture == "Textures/Player.png", "the 2D starter has its player")
check(bellows.find_entity("Main Camera").get_component("Camera2D") is not None, "the 2D starter's camera is a 2D camera")
editor.run_frames(2)
flat_shot = root / "flat.png"
editor.screenshot(str(flat_shot), 320, 180)
check(flat_shot.exists(), "the 2D view renders")

# The 2D view's grid step and the scene's guides
saved_step = editor.grid_step_2d()
editor.set_grid_step_2d(0.0625)
check(editor.grid_step_2d() == 0.0625, "set_grid_step_2d sets the 2D grid's step")
for bad_step in (0.0, -1.0, float("nan"), 5000.0):
    try:
        editor.set_grid_step_2d(bad_step)
        check(False, f"set_grid_step_2d rejects {bad_step}")
    except ValueError:
        pass
editor.set_grid_step_2d(saved_step)
check(editor.guides() == {"vertical": [], "horizontal": []}, "the 2D starter has no guides")
editor.set_guides(vertical=[-2.5, 4.0], horizontal=[1.25])
check(editor.guides() == {"vertical": [-2.5, 4.0], "horizontal": [1.25]}, "set_guides sets the scene's guides")
editor.undo()
check(editor.guides()["vertical"] == [], "set_guides is one undo step")
editor.redo()
editor.save_scene("Scenes/Guided.bscene")
editor.new_scene("Unguided")
check(editor.guides() == {"vertical": [], "horizontal": []}, "a new scene has no guides")
editor.open_scene("Scenes/Guided.bscene")
check(editor.guides() == {"vertical": [-2.5, 4.0], "horizontal": [1.25]}, "guides are saved with the scene")
for bad_guides in ({"vertical": [float("inf")]}, {"horizontal": [0.0] * 300}):
    try:
        editor.set_guides(**bad_guides)
        check(False, f"set_guides rejects {list(bad_guides)}")
    except ValueError:
        pass
editor.new_scene("Second")
check(bellows.find_entity("Main Camera").get_component("Camera2D") is not None and bellows.find_entity("Sun") is None,
      "a new scene in a 2D project has a 2D camera and no sun")
check(editor.new_project(str(root / "Blank"), "Blank Game", "2D", empty=True), "new_project makes an empty 2D project")
check(editor.view_2d() and bellows.find_entity("Player") is None, "an empty 2D project opens in the 2D view with nothing in it")
for bad_template in ({"dimension": "3D", "template": "Platformer"}, {"dimension": "2D", "template": "Shooter"},
                     {"dimension": "2D", "template": "Platformer", "empty": True}):
    try:
        editor.new_project(str(root / "Wrong"), "Wrong", **bad_template)
        check(False, f"new_project rejects {bad_template}")
    except ValueError:
        pass
check(not (root / "Wrong").exists(), "a refused template writes nothing")
check(editor.new_project(str(root / "Hop"), "Hop", "2D", template="platformer"), "new_project makes a Platformer project")
check(editor.view_2d() and bellows.find_entity("Player").get_component("Script").path == "Scripts/Player.forge"
      and len(bellows.find_tagged("coin")) == 20, "the Platformer opens in the 2D view with its scripted player and coins")
editor.play()
editor.wait_seconds(1.0)
check(bellows.find_entity("Coins").text == "Coins: 0 / 20", "the Platformer's HUD counts its coins when it plays")
editor.stop()
check(editor.new_project(str(root / "Quest"), "Quest", "2D", template="Top-Down"), "new_project makes a Top-Down project")
check(editor.view_2d() and len(bellows.find_tagged("gem")) == 10 and bellows.find_entity("Gate") is not None,
      "the Top-Down game opens in the 2D view with its gems and gate")
editor.play()
editor.wait_seconds(1.0)
check(bellows.find_entity("Gems").text == "Gems: 0 / 10", "the Top-Down game's HUD counts its gems when it plays")
editor.stop()
check(editor.new_project(str(root / "Blox"), "Blox", "2D", template="Puzzle"), "new_project makes a Puzzle project")
check(editor.view_2d() and bellows.find_entity("Well").get_component("Script").path == "Scripts/Blocks.forge",
      "the Puzzle opens in the 2D view with its scripted well")
editor.play()
editor.wait_seconds(1.0)
check(bellows.find_entity("Score").text == "0" and bellows.find_entity("Level").text == "1", "the Puzzle shows its score and level when it plays")
editor.stop()

# Console-style evaluation and errors ---------------------------------------------------
check(editor.error_count() == 0, f"no errors were logged ({editor.error_count()})")

# The Python type stub matches the running API ------------------------------------------
repository = pathlib.Path(__file__).resolve().parents[2]
stubs = runpy.run_path(str(repository / "Tools" / "GeneratePythonStubs.py"))
committed = (repository / "Python" / "_bellows.pyi").read_text(encoding="utf-8")
check(stubs["generate"]() == committed, "Python/_bellows.pyi is out of date: run Tools/GeneratePythonStubs.py (see its docstring)")

shutil.rmtree(root, ignore_errors=True)
print("Editor automation test passed")
