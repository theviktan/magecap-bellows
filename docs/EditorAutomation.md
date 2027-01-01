# Editor automation

Everything you can do in the MageCap Bellows editor can also be done from Python. This is how AI
agents (and build scripts) create projects, build scenes, play-test and export games.

There are three ways in:

| Way | Use it for |
|-----|-----------|
| **Console** panel (`>>>` prompt) | Trying things interactively. |
| `BellowsEditor --run-script file.py [--exit]` | Repeatable automation, e.g. `Tools/BuildFeatureTest.py`. Add `--headless` to run without a window. |
| **Agent server** + `Tools/bellows_cli.py` | Controlling an editor that is already open (this is what AI agents use). |

All three run the code on the editor's main thread between frames, with `bellows` (the game
API, see [ScriptingAPI.md](ScriptingAPI.md)) and `bellows.editor` available. In the Console and
through the agent server, a trailing expression prints its value, like the Python prompt.
Console and agent-server code that runs 10 seconds without returning is stopped with
`KeyboardInterrupt` (see "Time limit" in [ScriptingAPI.md](ScriptingAPI.md)); each `run_frames` frame
restarts that clock, and `--run-script` has no limit. A loop that catches everything (`except:`) is
stopped again on every line it runs.

On Windows the editor (like a game) is a GUI program, so it never opens a console window of its own.
Its output still goes where it's sent: a pipe or a file (`> log.txt`), or the command prompt it was
started from. `--console` opens a console window for the log when there is nowhere else to show it.

## For other tools: checking scripts and finding the editor

**Checking a script** without opening the editor, exactly as the Script Editor does (ForgeScript
with the engine's functions and phrases known, Python with the bundled interpreter):

```
BellowsEditor --check-script Scripts/Player.forge          # on stderr: file:line:column: message (or: warning: message)
BellowsEditor --check-script Scripts/Player.forge --json   # {"file", "diagnostics": [{line, column, endColumn, severity, message, fix?}]}
BellowsEditor --check-script Scripts/Player.forge --stdin  # reads the (unsaved) text from standard input
```

A ForgeScript mistake or warning whose message names exactly what to write has a `"fix"`, the same
as `forgescript --check --json`'s: `{"title", "line", "column", "endLine", "endColumn", "newText"}`,
which replaces `line:column` up to `endLine:endColumn` (1-based bytes, the end not included; equal
ends insert) with `newText`. Python's diagnostics have none.

`use "Scripts/Helpers"` lines are read from the project's `Assets` folder, as in the game: the
project is the nearest folder above the script that contains a `.bproject` file (outside a project,
the script's own folder is used).

A ForgeScript script with no mistakes gets its **warnings** instead (things allowed but probably
not meant, like a value named `max` in a script that calls `max(...)`): `warning: ` before the
message, `"severity": "warning"` in JSON. They never fail the check.

Exit codes: `0` no mistakes (warnings or none), `65` mistakes found, `66` the file could not be
read, `64` bad usage, `70` Python could not start. The text format, warnings and exit codes match
`forgescript --check` with `forgescript-api.json` beside it.

**Finding the editor.** Every time the editor starts it writes `Install.json` to its
configuration folder (Windows: `%APPDATA%\MageCapBellows`, Linux: `~/.config/MageCapBellows`):
`Engine`, `EngineVersion`, `ForgeScriptVersion`, `EditorPath`, `RuntimePath`, `ForgeScriptPath`
(empty if the `forgescript` tool is missing) and `DocsDirectory` (the folder with
`ScriptingAPI.md` and `ForgeScript/`).

## The agent server

When the editor starts it listens on `127.0.0.1:7420` (Settings → Editor → Agent automation, or
`--agent-port N`; `--no-agent-server` turns it off). It only accepts local connections and every
request must carry the session token the editor writes to `AgentSession.json` in its config folder:

* Windows: `%APPDATA%\MageCapBellows\AgentSession.json`
* Linux: `~/.config/MageCapBellows/AgentSession.json`

(`BELLOWS_CONFIG_DIR` overrides the config folder, which the tests use to stay isolated.)

The token is 64 hex digits from the system's secure random source, new every time the editor
starts; on Linux the session file is readable only by you (mode 0600). A connection whose first line
is an HTTP request line (`POST / HTTP/1.1`, ...) is closed without an answer, so a web page in a
browser can't send the editor commands. Up to 8 clients can be connected at once, each served on
its own; a request line has 30 seconds to arrive whole.

### Command-line client

```bash
python Tools/bellows_cli.py ping                              # editor state
python Tools/bellows_cli.py exec "bellows.create_entity('Player')"
python Tools/bellows_cli.py exec-file Tools/BuildFeatureTest.py
python Tools/bellows_cli.py screenshot shot.png --width 1280 --height 720
python Tools/bellows_cli.py window-screenshot editor.png      # the whole editor UI
python Tools/bellows_cli.py logs --since 0
python Tools/bellows_cli.py wait 60                           # wait for 60 frames
```

`exec` exits with code 1 if the Python code raised; the traceback is printed.

### Protocol

One JSON object per line over TCP, one response line per request:

```json
{"id": 1, "token": "<token>", "method": "exec", "params": {"code": "bellows.editor.state()"}}
{"id": 1, "ok": true, "result": {"success": true, "output": "'edit'\n"}}
```

| Method | Params | Result |
|--------|--------|--------|
| `ping` | – | `{engine, version, commit, project, scene, state}` |
| `exec` | `code` | `{success, output}` (stdout, stderr and the value of a trailing expression) |
| `logs` | `since` (sequence number) | `[{sequence, level, source, text}]` |
| `wait_frames` | `frames` | `true` after that many frames |

Errors in the request itself (bad token, unknown method) return `{"ok": false, "error": "..."}`.

## `bellows.editor` reference

Paths are asset paths, from the project's Assets folder (`"Scenes/Level2.bscene"`). The functions that write
into the project, and those that open a scene or prefab a later save writes back (`open_scene`, `save_scene`,
`open_prefab`, `save_prefab`, `create_prefab_variant`, `create_effect`, `create_ui_theme`, `import_asset`'s
folder, `rename_asset`, `move_asset`, `set_texture_compression`, `set_model_front`, `set_clip_events`), raise
`ValueError` for a path outside the assets: a drive letter or leading slash that isn't inside the Assets
folder, or a relative path with a `..` part. A full path inside the Assets folder is taken as its asset
path (the Assets folder itself, as a folder, is its top).
Functions that take a place on the computer on purpose (`new_project`, `open_project`, `screenshot`,
`capture_window`, `export_game`, `import_asset`'s source file) take full paths.

### Projects and scenes
| Function | Description |
|----------|-------------|
| `new_project(directory, name, dimension="3D", empty=False, template="Starter")` | Creates a project folder (Assets/Scenes, Scripts, Materials, …, a start scene) from a template and opens it. `dimension` is `"3D"` or `"2D"` (the project opens in the 2D view). `template` is `"Starter"` (3D: a camera, sun, sky, ground and cube; 2D: a 2D camera, a ground strip and a pixel-art player), `"Empty"` (an empty scene; `empty=True` means the same) or one of the 2D game templates, finished little games to play and change, scripted in ForgeScript (`Scripts/Player.forge` and the rest) with a HUD: `"Platformer"` (a level with coins, slimes, spikes, one-way planks and a goal flag) `"TopDown"` (a map seen from above with gems, slimes, a key, a locked gate and a treasure chest) and `"Puzzle"` (falling blocks, Tetris-style, drawn into a TileMap by one script). Letter case, spaces, hyphens and underscores don't count (`"top-down"`). `ValueError` for another dimension or template, a game template in a 3D project, or `empty=True` with a game template. |
| `open_project(path)` | Opens a `.bproject` file or a folder containing one. |
| `project_name()`, `project_directory()`, `asset_directory()`, `project_dimension()` | Information about the open project; `project_dimension()` is `"3D"` or `"2D"`. |
| `new_scene(name="Untitled")` | Replaces the open scene with a new one (camera, sun, sky; in a 2D project, a 2D camera). |
| `open_scene(path)` | Opens a scene by asset path. |
| `save_scene(path=None)` | Saves (to `path` if given, e.g. `"Scenes/Level2.bscene"`). Returns success. |
| `bake_navigation()` | Bakes the edited scene's navmesh from its static colliders, terrains and Nav Links (Scene Settings → Navigation) and saves it beside the scene as `<scene>.bnav`. Returns `{"tiles": n, "polygons": n, "links": n}`; raises `RuntimeError` with the reason when the scene isn't saved yet or has nothing to walk on. |
| `bake_gi()` | Bakes the edited scene's GI Volumes and Reflection Probes now (the editor's own **Bake GI** does a few probes a frame with a progress window) and saves them beside the scene as `<scene>.bgi`. Returns `{"volumes": n, "probes": n, "valid_probes": n, "reflection_probes": n}` (probes inside walls aren't valid and are left out); raises `RuntimeError` with the reason when the scene isn't saved, has no GI Volume or Reflection Probe, or the game is playing. |
| `scene_path()`, `is_dirty()` | Path of the open scene; unsaved changes? |

### Play mode
| Function | Description |
|----------|-------------|
| `play()` / `stop()` | Enter play mode in the editor viewport with a copy of the scene / return to the unchanged edited scene. |
| `play_in_window(scene="open", headless=False, frames=0)` | Play in a game window: runs the game as `BellowsRuntime` in its own window and process, like an exported game. `scene` is `"open"` (the open scene, unsaved changes included) or `"project"` (the project's start scene). `headless` runs without a window at a fixed time step; `frames` ends the game after that many frames. Returns whether it started. The game's log lines arrive in the Console (`logs`) marked `[Game]`; the editor stays in edit mode meanwhile. |
| `is_game_running()`, `stop_game()`, `game_exit_code()` | Whether the game window still runs; end it; its exit code once it has ended (`None` before). |
| `pause(paused=True)`, `step(frames=1)` | Pause the game; advance a paused game. |
| `state()` | `"edit"`, `"play"` or `"pause"`. |
| `run_frames(frames=1)` | Runs whole editor frames (rendering, game updates, UI). This is how automation lets time pass. |
| `wait_seconds(seconds)` | Runs frames until that much game time has passed (or ~60 frames per second in edit mode). |

While playing, `bellows.*` functions act on the running copy of the scene.

### ForgeScript debugger
| Function | Description |
|----------|-------------|
| `set_breakpoints(script, lines)`, `breakpoints(script)`, `clear_breakpoints()` | Breakpoint lines (1-based) of a ForgeScript asset such as `"Scripts/Player.forge"`; `[]` removes them. They last for the editor session. |
| `set_breakpoint(script, line, condition="", log_message="")` | Adds a breakpoint, or changes the one at that line. With a `condition` it stops only when that is true there (`"hp < 10"`); with a `log_message` it prints that to the Console instead of stopping (`"hp is {hp}"`, `{...}` worked out as in ForgeScript text); with both it prints when the condition is true. Empty ones make it a plain breakpoint. `ValueError` for a line below 1. `set_breakpoints` keeps the details of lines that stay. |
| `breakpoint_details(script)` | `[{"line", "condition", "log_message"}]`, sorted by line (`""` when not set). |
| `debug_state()` | `{"stopped", "file", "line", "reason", "message", "stack", "variables", "script_variables"}`: where a stopped script is (`reason` is `"breakpoint"`, `"step"` or `"pause"`), its calls innermost first (`function`, `file`, `line`), and the variables (`name`, `type`, `value`) of the innermost call and of its script. `message` says why a breakpoint's condition or log message couldn't be worked out; such a breakpoint stops, so a typo is never skipped silently (`""` otherwise). |
| `debug_evaluate(expression, frame=0)` | Works out one line of ForgeScript in a call of the stopped script (`0` is the innermost): `{"type", "value"}`. It reads variables and engine values (`my position`) but never calls a function, so it can't change the game. `ValueError`, with the reason, when nothing is stopped or the line can't be worked out. |
| `debug_continue()`, `debug_step_over()`, `debug_step_in()`, `debug_step_out()` | Let the stopped script go on; the game runs again unless the script stops again. `False` when nothing is stopped. |
| `debug_pause()` | Stops at the next ForgeScript line that runs (play mode). |

A stop pauses the game (`state()` is `"pause"`) until the script goes on; `pause(False)` continues it,
and `stop()` ends play even while a script is held. Run frames after `play()` for a script to reach a
breakpoint:

```python
editor.set_breakpoints("Scripts/Player.forge", [12])
editor.play()
editor.run_frames(2)
state = editor.debug_state()
if state["stopped"]:
    print(state["line"], state["variables"])
    print(editor.debug_evaluate("health * 2"))
    editor.debug_step_over()

# Stop only when health is low, and log every hit without stopping:
editor.set_breakpoint("Scripts/Player.forge", 12, condition="health < 10")
editor.set_breakpoint("Scripts/Player.forge", 20, log_message="hit for {amount}")
```

### Editing helpers
| Function | Description |
|----------|-------------|
| `select(entity, additive=False)`, `selection()`, `clear_selection()`, `focus(entity=None)` | Selection and framing in the viewport. |
| `commit(description="Script")` | Records an undo step. Each Console/agent/script command already records one automatically. |
| `undo()`, `redo()`, `can_undo()`, `can_redo()` | Undo history (edit mode). |
| `create_terrain_file(entity, resolution=256)` | Makes a flat `.bterrain` under `Assets/Terrains` (named after the entity) for its Terrain and shows it, as the Inspector's **Create Terrain File** does. `resolution` is cells along a side, 16 to 4096. |
| `terrain_stroke(entity, tool, points, radius=6, strength=0.5, layer=0)` | One stroke of a terrain tool through world points, a frame of brushing at each, as one undo step, the way a drag in the viewport makes one. `tool` is `"raise"`, `"lower"`, `"smooth"`, `"flatten"` (to the height under the first point), `"paint"` (`layer`), `"holes"` or `"fill_holes"`. True when it changed the ground; the Terrain needs a file. |
| `unsaved_terrains()` | Terrain files changed since they were saved. Saving the scene saves them; opening another scene without saving lets the changes go. |
| `generate_voxel_terrain(entity, seed, hill_height=8, bumpiness=0.5, caves=0.3, top_depth=1, middle_depth=3)` | Fills a Voxel Terrain with generated land as one undo step, as the Inspector's **Generate** button does: the same settings as the script call `VoxelTerrain.generate`. A Voxel Terrain without a file first gets one under `Assets/Voxels`, named after the entity. True when made. |
| `voxel_stroke(entity, tool, points, direction=(0, -1, 0), radius=2, strength=0.5, material=1, fill=True, height=1)` | One stroke of a Voxel Terrain tool, as one undo step, the way a drag in the viewport makes one: from each point a ray along `direction` finds the voxel the mouse would be on, a frame of brushing each. `tool` is `"place"` (a block of `material` on the face hit; once a stroke), `"remove"` (the block hit; once a stroke), `"add"` and `"dig"` (a ball of `radius` meters), `"paint"`, `"smooth"` (`strength` 0 to 1), `"flatten"` (to the height where the stroke starts) or `"box"` (from the first point's voxel to the last's: `fill` builds `height` voxels up from the faces hit, otherwise it empties `height` voxels down into them). A Voxel Terrain without a file first gets one. True when it changed voxels. |
| `set_voxel_tool(tool)`, `voxel_tool()` | The Voxel Terrain tool the viewport's mouse uses while a Voxel Terrain is selected, as the Inspector's tool row chooses it: `"select"` (clicks pick and the gizmo moves) or one of `voxel_stroke`'s tools. |
| `unsaved_voxels()` | Voxel terrain files the editor changed (Generate, or undoing it) since they were saved. Saving the scene saves them; opening another scene without saving lets the changes go. Script calls in the editor change the loaded voxels without listing them here: they save with `save()`. |
| `save_prefab(entity, path)` | Saves an entity and its children as a `.bprefab`, and links the entity to it (it's a linked copy from then on). |
| `prefab_copy(entity)` | The prefab copy an entity is in: `{"prefab": path, "linked": bool, "copy": its root, "readable": bool}` (`readable` is False when the prefab file can't be read); `None` when it's in none. |
| `prefab_overrides(entity)` | What the copy an entity is in changes from its prefab, as the Inspector lists it: dicts with `"kind"` (`"changed"`, `"added"`, `"removed"`, or `"kept"` for a change to something the prefab no longer has), `"entity"` (a name), `"what"` (`"PointLight > Intensity"`, `"added BoxCollider"`...) and `"target"` (the entity, when it's in the scene). A copy's name, position, rotation and group are its own and never listed. |
| `revert_prefab_override(entity, index)` | Reverts one of `prefab_overrides(entity)`, by its place in that list, as one undo step; returns the copy's root. Raises `ValueError` for a number past the list. |
| `apply_prefab(entity)`, `revert_prefab(entity)` | Writes the copy an entity is in into its prefab file (every copy of it is updated; undo writes the file back), or makes it the same as its prefab again. A copy of a variant applies to the variant. Each is one undo step and returns the copy's root. |
| `unlink_prefab(entity)`, `link_prefab(entity)` | Turns a linked copy into plain entities that no longer follow the prefab; links a plain copy (from a scene made before 0.10, or one unlinked) to its prefab, matching its entities by name and keeping what differs as overrides. |
| `create_prefab_variant(base, path="")` | Makes a variant of a prefab, by default `<base> Variant.bprefab` beside it (then `Variant 2`...); returns its asset path. |
| `open_prefab(path)`, `editing_prefab()`, `save_open_prefab()`, `close_prefab(save=True)` | Prefab mode: opens a prefab in place of the scene (lit by a sun and sky in a group that isn't saved), says which is open (or `None`), saves it, and goes back to the scene as it was, saving first unless `save=False`. Play is refused in prefab mode. |
| `create_effect(path, starter="")`, `starter_effects()` | Writes a new effect (`.beffect`) at an asset path, as the Content panel's **+ → Effect** does: blank (`starter=""`), or a copy of a starter effect by name (`"Explosion"`, `"Campfire"`...), with the models it uses copied into `Effects/Models` when the project doesn't have them yet. `starter_effects()` lists the starters by group: `{'Combat': ['Explosion', 'Hit Sparks', ...], 'Magic': [...], 'Environment': [...], 'Destruction': [...]}`. `RuntimeError` when the file or a model can't be written, or for a starter name that isn't one of them. |
| `create_ui_theme(path, start_from="MageCap")` | Writes a new UI theme (`.btheme`) at an asset path, as the Content panel's **+ → UI Theme** does: a copy of a built-in look, `"MageCap"` (the default), `"Light"`, `"Dark"` or `"High Contrast"` (their `Builtin/...btheme` paths work too). `RuntimeError` when the path doesn't end in `.btheme`, a file is already there, the look is unknown or it can't be written. |
| `select_asset(path)`, `selected_asset()` | Selects an asset in the Content panel, as a click does, so the Inspector shows it (a theme's editor, a material's, a tileset's), and clears the entity selection; `""` selects none. `ValueError` for a path with no asset. `selected_asset()` returns the selected asset's path, or `""`. |
| `effect_length()`, `set_effect_length(seconds)` | The effect tab: `open_prefab` on a `.beffect` opens the effect the same way (its root and layers, on a ground in a group that isn't saved), and `save_open_prefab` writes it. These read the open effect's length in seconds (`None` when no effect is open) and set it (held to 0.05 to 600), as an undo step. |
| `add_effect_layer(kind, start=0.0)` | Adds a layer under the open effect's root, `start` seconds in, set up as a starting point for its kind: `"particles"`, `"mesh_debris"`, `"trail"`, `"beam"`, `"effect_shape"`, `"light"` (a flash that fades), `"sound"` or `"camera_shake"`. Returns its entity; a second of a kind is named "Particles 2" and so on. An unknown kind raises `ValueError`. |
| `play_effect_preview()`, `stop_effect_preview()`, `effect_preview_time()` | The effect tab's looping preview: plays it from the start (it starts by itself when an effect opens), stops it (every layer shows as it's edited) and says how far in it is (`None` when stopped). The preview turns layers on and off as it plays; the effect is saved with every layer on. |
| `refresh_prefab_copies()` | Makes every linked copy in the edited scene again from its prefab file as it is now. The editor does this by itself within a second of a prefab file changing. Updating copies loads the scene again, as undo does: find entities again afterwards. |
| `import_asset(source, folder="")` | Copies an external file into the project; returns its asset path. |
| `reload_asset(path)` | Reloads an asset you changed on disk. |
| `rename_asset(path, new_name)` | Renames an asset (a file or a folder) as the Content panel does: its file type stays, its `.bimport` goes with it (a scene's `.bnav` and `.bgi` too), and every scene, prefab, material and other Bellows file that names it, the open scene and its undo steps included, is changed to the new name. Returns the new asset path; raises `ValueError` for a name that can't be used. Scripts that name it are listed in the Console, not changed. |
| `move_asset(path, folder)` | Moves an asset into another folder of the assets (`""` for the top), the same way. Returns the new asset path. |
| `find_uses(path)` | What names an asset, or anything in a folder: `{"files": [...], "scripts": [...]}` (Bellows' data files, and scripts whose text names it in quotes). |
| `texture_compression(path)` | Whether a texture is compressed for the GPU where a material or an effect (particles, trails, beams, effect shapes, decals) uses it (BC7, or BC5 for normal maps). It is unless turned off. |
| `set_texture_compression(path, compressed)` | Turns that on or off, in the texture's `.bimport` (`"Texture": {"Compression": "None"}` when off); materials, models and effects in the open scenes that use it load it again. Raises `RuntimeError` for a path that isn't a texture in the project. |
| `asset_id(path)` | The asset's ID, as text, from its `.bimport`: it never changes, wherever the asset goes. `None` when it has none yet (an asset gets one when a saved scene, prefab or other Bellows file first names it). |
| `model_front(path)`, `set_model_front(path, front)` | Which way a model's front faces in its file: `"-Z"` (as made, Bellows' forward) or `"+Z"` (Blender's and glTF's convention; the model is turned half a turn about its up axis, around its own origin, at import). Saved in `<model>.bimport` beside the model, and placed copies reload at once. Models without the file use the project's **Model Front Faces** (Project Settings): `+Z` in new projects, `-Z` in projects made before 0.5.0. Raises `ValueError` for a path that isn't a model, or a front that isn't `"-Z"` or `"+Z"`. |
| `clip_events(path, clip)`, `set_clip_events(path, clip, events)` | A model clip's [animation events](ScriptingAPI.md#animation-events), saved in `<model>.bimport` beside the model: a list of `(time, name)` pairs. `set_clip_events` tidies them as the Inspector does (names trimmed, times past the clip's end held to it, time order), gives them to the loaded clip at once (a clip playing goes on; the model isn't reloaded), and an empty list clears the clip's events. `ValueError` for a path that isn't one of the project's models, a time that isn't a number of seconds from 0, an empty name or one over 64 characters, more than 256 events, an entry that isn't a pair, or a name that's one of the engine's own events (`animation finished`, `collided`, ...). |
| `download_polyhaven_hdri(asset_id, resolution="2k", folder="Environments")` | Downloads a CC0 HDRI from [Poly Haven](https://polyhaven.com/hdris) and returns its asset path (assign it to `SkyLight.environment`). |

### Viewing and verifying
| Function | Description |
|----------|-------------|
| `set_camera(position, target)`, `camera_position()`, `camera_target()` | The editor (scene view) camera. In the 2D view, `target`'s x and y are the view's center. |
| `set_view_2d(enabled=True)`, `view_2d()` | The 2D view: the editor camera looks flat at the X-Y plane (orthographic; right or middle mouse pans, the wheel zooms around the mouse), the grid lies on X-Y, and an image dropped on the viewport becomes a sprite. A 2D project opens in it. |
| `set_grid_step_2d(step)`, `grid_step_2d()` | The 2D view's grid step in world units (1/1024 to 1000): the grid's spacing, which moving snaps to in the 2D view when snapping is on. 1/16 is one pixel at 16 pixels per unit. An editor setting, not part of the scene. |
| `set_guides(vertical=[], horizontal=[])`, `guides()` | The edited scene's 2D guides: vertical ones at X positions, horizontal ones at Y (at most 256 each way), as `{'vertical': [...], 'horizontal': [...]}`. Saved with the scene; setting them is one undo step. Edit mode only. |
| `screenshot(path, width=0, height=0)` | Renders the viewport to a PNG: the editor camera in edit mode, the game camera in play mode. |
| `capture_window(path)` | PNG of the whole editor window including the UI (runs one frame). |
| `create_ui(kind, parent=None)` | Makes what **Create → UI** makes, selects it and returns its top entity. Widgets (`canvas`, `panel`, `text`, `button`, `toggle`, `slider`, `dropdown`, `text_input`, `vertical_layout`, `scroll_list`) go into the canvas `parent` is in, or a new canvas; screens (`main_menu`: title, Play/Settings/Quit buttons in a layout, version line; `hud`: health bar whose `Fill` anchor max x is the amount left, score, message line; `controls_screen`: a modal canvas with a row of `UIBinding` buttons for each of the project's actions but the `ui_` ones, and Reset to Defaults and Back buttons) get their own canvas. Edit mode only. |
| `ui_templates()` | The names `create_ui` takes. |
| `set_ui_anchors(entity, preset, move=False)` | The Inspector's anchor presets (`top_left` ... `bottom_right`, `top_wide`, `middle_wide`, `bottom_wide`, `left_tall`, `center_tall`, `right_tall`, `full_rect`): the rect keeps its place on screen (as of the last frame), or with `move=True` goes to the preset. |
| `set_ui_view(enabled=True, width=0, height=0)` | The UI view: in edit mode the viewport, and `screenshot()` without a size, show the game's screen at `width` x `height` (64 to 8192; 0 keeps the size) through the game camera, for laying out UI. Saved with the editor settings. |
| `ui_view()` | `{"enabled", "width", "height"}`. |
| `hierarchy_rows()` | The Hierarchy panel's rows as it last drew them, top to bottom: `[{"kind", "name", "depth", "group"}]`. `kind` is `"group"` (a group's header; `name` is the group's), `"note"` (its note, under an open group; `name` is the note), `"entity"`, `"ungrouped"` (the line above the top-level entities in no group, shown when the scene has groups), `"section"` (`"PINNED"` and `"SCENE"`, when something is pinned), `"heading"` (a kind or a tag in the By type and By tag views, with `count`) or `"stack"` (three or more siblings in a row with one numbered name, like `Crate 1` to `Crate 4`, folded into one row; `name` is the shared name, with `count`). `group` is the group a row is under, or `None`; a group's entities are one level deeper than its header. Closed groups, headings, stacks and nodes hide their rows, and a search shows only matches. Run a frame after a change. |
| `set_hierarchy_view(view)`, `hierarchy_view()` | The Hierarchy's view: `"groups"` (groups and the hierarchy), `"type"` (every entity under its kind: Scripted, Lights, Cameras, UI, Audio, Physics, Meshes, Other) or `"tag"` (under each of its tags, then No tags). |
| `set_hierarchy_search(text)` | Types into the Hierarchy's search: words match names; `tag:enemy`, `group:docking` and `has:` (`script`, `light`, `camera`, `physics`, `audio`, `mesh`, `ui`, `animation` (3D or sprite), `nav`, `path` (a Path, Path Follower, Path Mesh or Path Spawner), `particles`, `trail`, `beam`, `effectshape`, `effect` (an Effect or an effect's layer), `decal`, `sprite`, `tilemap`, or `tag` for any tag) narrow it. |
| `organize_scene(apply=False)` | The moves the Hierarchy's **Organize** suggests for top-level entities in no group: lights and skies to Lighting, cameras to Cameras, UI canvases to UI, sound sources that draw nothing to Audio (scripted entities stay put): `[{"entity", "group", "new_group"}]`. With `apply=True` it makes them, and the groups they need, as one undo step. |
| `set_pinned(entity, pinned=True)`, `pinned(entity)` | Pins an entity to the top of the Hierarchy (saved with the scene). |
| `search(query="", limit=20)` | What the title bar's search (Ctrl+K) lists for `query`, best first: `[{"kind", "name", "detail", "enabled"}]`. `kind` is `"command"`, `"entity"`, `"scene"` or `"script"`; `detail` is a shortcut, a parent or group, or a folder. An empty query lists the commands. Letters may be scattered (`"sv sc"` finds Save Scene). |
| `run_command(name)` | Runs a search command by its exact name (`"Save Scene"`, `"Undo"`, `"Show Grid"`), as picking it would; `ValueError` for an unknown name or one that can't run now. |
| `open_search(query="")`, `close_search()`, `is_search_open()` | Opens the title bar's search with `query` typed in it (for screenshots), closes it, or says whether it's open. |
| `check_for_updates(url="")`, `update_status()`, `close_update_dialog()` | Looks for a new version as **Help → Check for Updates** does (in the background; `url` replaces the update server with an `https://` or `file://` `update.json`), then reports `{state, version, notes, offered, error, dialog_open}`: `state` is `"idle"`, `"checking"`, `"up_to_date"`, `"available"`, `"failed"`, `"downloading"` or `"downloaded"`. Headless and scripted runs never check on their own. |
| `logs(since=0)`, `latest_log_sequence()`, `error_count()`, `script_error_count()` | Console messages and error counters. |
| `export_game(output_directory)` | Builds a standalone game, its assets packed into `Assets.bpak` with their compiled shaders and imported textures and models; returns `{success, executable, messages, bytes}`. |
| `frame()`, `quit(exit_code=0)` | Frame counter; close the editor. |

### Profiler
The CPU profiler behind **View → Profiler**. It keeps the last 300 frames the editor ran (play in
the viewport included; a game window is a separate program and isn't timed). Times are
milliseconds; a scope's `start_ms` counts from the start of its frame, and `depth` is 0 for a scope
directly inside the frame.

| Function | Description |
|----------|-------------|
| `profiler_frames(count=1)` | The newest frames, at most `count`, newest last: `[{"index", "cpu_ms", "scopes": [{"name", "depth", "start_ms", "ms"}], "gpu_timed", "gpu_ms", "gpu_scopes": [{"name", "depth", "ms"}]}]`, scopes in the order they began. GPU times arrive a few frames after their frame (`gpu_timed` turns true); `gpu_ms` adds up the depth-0 GPU scopes. |
| `profiler_summary(frames=120, gpu=False)` | Each scope name over the newest `frames` frames, averaged per frame: `[{"name", "depth", "total_ms", "self_ms", "max_ms", "calls"}]`. `total_ms` includes the scopes inside it, `self_ms` leaves them out, and `max_ms` is the slowest single frame. With `gpu=True`, the GPU scopes, over the frames whose GPU times have arrived. |
| `gpu_timing_supported()` | Whether the graphics driver can time GPU work; without it no frame gets GPU times. |
| `set_profiler_paused(paused)`, `profiler_paused()` | While paused, frames still run but aren't added to the history. |
| `clear_profiler()` | Forgets every recorded frame. |

Scope names include `Events`, the layer names (`EditorLayer`), `Scene Update` with `Game UI`,
`Animation`, `Tweens`, `Scripts` (and each Python script's path inside it, such as
`Scripts/Mover.py`, then `ForgeScript`), `Navigation`, `Physics` (`Fixed Update Scripts`,
`Physics Step`, `Contact Scripts`) and `Audio`, then `Scene Render`, `Render Passes`, `Editor UI`,
`Acquire Frame` and `Present`. A scope runs only when its part does: `Animation` is missing while
the game is paused, and `Physics` can run several times in one frame or not at all.

GPU scope names: `Viewport` (the editor viewport's renderer; `Scene` in a game) with its passes
`Uploads`, `Shadows`, `Area Light Shadows`, `Depth Prepass`, `Ambient Occlusion`, `Contact Shadows`, `Opaque`, `Sky`,
`Reflections`, `Transparent`, `Particles`, `TAA`, `Upscale`, `Bloom`, `Tone Mapping`, `Sprites`, `Text`, `Screen Effects`, `Overlays`, `Game UI`, `Color Filter` and `Selection Outline` inside it, then
`Editor UI`.

## Recipe: an agent builds and verifies a game

```python
import bellows
from bellows import Vec3, editor

editor.new_project("C:/Games/Blocks", "Blocks")

ground = bellows.create_entity("Ground")
ground.add_component(bellows.MeshRenderer).mesh = "Builtin/Plane"
ground.scale = Vec3(20.0, 1.0, 20.0)
ground.add_component(bellows.RigidBody).type = "Static"
ground.add_component(bellows.BoxCollider).half_extents = Vec3(0.5, 0.01, 0.5)

block = bellows.create_entity("Block")
block.add_component(bellows.MeshRenderer).mesh = "Builtin/Cube"
block.position = Vec3(0.0, 5.0, 0.0)
block.add_component(bellows.RigidBody)        # Dynamic by default
block.add_component(bellows.BoxCollider)

editor.save_scene("Scenes/Main.bscene")

editor.play()
editor.run_frames(120)                         # two seconds of game time at 60 FPS
assert bellows.find_entity("Block").position.y < 1.0, "the block should have landed"
editor.screenshot("C:/Games/Blocks/check.png") # look at the result
editor.stop()
assert editor.script_error_count() == 0
```

Game logic goes into `.py` files in the project's `Scripts` folder (write them with normal file
I/O, then attach them with `entity.add_component(bellows.ScriptComponent).path = "Scripts/X.py"`).
The script reloads the next time play starts.

Tips for agents:
* Verify visually: take a `screenshot` after building and look at it.
* Verify behavior: `play()`, `run_frames(n)`, then inspect entity state, `logs()` and
  `script_error_count()`, then `stop()`.
* Keep scenes reproducible by building them from a script you keep in the project (see
  `Tools/BuildFeatureTest.py`).
