# MageCap Bellows API for ForgeScript

Everything MageCap Bellows gives ForgeScript scripts: its functions, English phrases, events and types, with ForgeScript's type names and counting. It holds the same API as the [Scripting API reference](../ScriptingAPI.md), without the Python examples, so it's the one to read (or to give an AI assistant, with [ForAI.md](ForAI.md)) when you write ForgeScript. The full reference has more explanation for some features.

This page is made by `Tools/MakeForgeScriptApiDoc.py` from `Resources/forgescript-api.json` and the ForgeScript parts of `docs/ScriptingAPI.md`; a test checks it's up to date. Don't edit it by hand.

Types read the way ForgeScript says them: `text`, `number`, `yes/no` (true or false), `vector`, `color` (`[r, g, b, a]`, 0 to 1), `list of ...`, `nothing`. `value` is any of them. In a signature, `name: type` says what a value should be, `= x` is the value used when a call leaves it out, and `-> type` is what the function gives back; a call writes only the values, in order or by name: `raycast(my position, vector(0, -1, 0), ignore: self)`. Numbered things count from 1. In a phrase's pattern, a word in brackets stands for a value, written without the brackets: the pattern `show (widget)` is written `show pause_menu`.

## Contents

- [Scripts and the engine](#scripts-and-the-engine)
- [Functions](#functions)
- [Phrases](#phrases)
- [Events](#events)
- [Types](#types)
- [More examples](#more-examples)

## Scripts and the engine

### Using the API from ForgeScript

Every function, type and property below is available to [ForgeScript](LanguageGuide.md), with the
same names as in the Scripting API reference:
`find_entity("Player").position`, `self.add_component("RigidBody")`, `body.add_force(vector(0, 5, 0))`,
`Material("Gold", [1, 0.8, 0])`, `Material.load("Materials/Gold.bmat")`.

**Numbered things count from 1 in ForgeScript** (ForgeScript 2.0.0 and later), as its own lists do,
where Python counts them from 0: a bus's effects, a MeshInstances' copies, a Terrain's layers, a
Path's points, a camera's screen effects, a SpriteAnimator's `frame` and `start_frame` (and the
frames its `events()` gives, from ForgeScript 2.0.1), a tileset's tiles (`set_cell`, `get_cell`,
`fill`, the TileSet methods, `solid_tiles`, `platform_tiles`), a Mesh's `triangles`, and a
dropdown's option (`selected`, its `value`, and the number its `changed` event gives). Where Python
writes `-1` for none (an empty cell, no option chosen, `add_point` at the end), ForgeScript writes
`0`, and `-1` works too. Hover help, the Script Editor and error messages count the same way
("the points are 1 to 3"). Coordinates are not counted this way: pixels, grid cells and a Terrain's
grid points start at 0 in both languages, as do a material's UV maps. The editor shows tiles, copies,
layers and frames from 1 as well; saved files are unchanged, so scenes and tilesets open as before.

#### ForgeScript entity scripts

A `.forge` file attached with a Script component is one script for that entity (there is no class
to choose). Each entity gets its own copy of the script, with `self` set to the entity; `my name`
is short for `self.name`. The script's top level runs when the entity's script starts, then the
engine sends these events, which the script handles with `when`:

| ForgeScript event | When |
|---|---|
| `when created` | Once, after every script in the scene has started. |
| `when update with delta` | Every frame; `delta` is in seconds. |
| `when physics update with delta` | Every physics step. |
| `when destroyed` | When the entity is destroyed or play stops. |
| `when collided with other` / `when collision ends with other` | Started/stopped touching `other`. |
| `when entered by other` / `when exited by other` | `other` entered/left this trigger, or this entity entered/left a trigger. |
| `when reloaded` | After the script's file was saved during play and its new code took over (`when created` does not run again). |

- **Inspector fields.** Top-level lines that set a name to a plain value appear in the Inspector:
  numbers, text, `true`/`false`/`yes`/`no`, `vector(x, y)`, `vector(x, y, z)` and colors
  (`[r, g, b]` or `[r, g, b, a]`). Names starting with `_` stay hidden. Values edited in the
  Inspector replace the script's own values after the top level has run and before `when created`.
- **Fields that tell when they change.** After `when created`, an Inspector field that gets a
  different value, from this script or another, sends `field changed` to every script:
  `when field changed with who, field, now, before`, or only one entity's with
  `when "Player" is field changed with who, field, now, before`.
  A list or map field counts as
  changed only when it's set to another list or map, not when what's in it changes.
- **Decimal or whole number?** How you write the starting value decides the Inspector field:
  `set speed to 4.0` makes a decimal field (you can type 4.5), while `set lives to 4` makes a
  whole-number field (4, 5, 6...). Write `.0` when a setting should take decimals, or give the line
  a type: `set speed as number to 4` makes a decimal field too.
- **Waiting.** `wait` and `start` work in every handler (`wait 2 seconds`, `wait until ready`);
  waiting tasks continue each frame.
- **Talking to other scripts.** `trigger door opened with self` reaches the matching `when` handlers
  of every running script, including the sender's, right away. It also goes to the engine's script
  event hub (`EmitScriptEvent` in `Scripting/ScriptApi.h`), so Python scripts receive it in
  `on_event(self, name, *values)`, and `bellows.emit(name, *values)` from Python reaches ForgeScript's
  `when` handlers. Values cross
  languages as nothing, true/false, numbers, text, vectors, entities, lists and maps with text keys;
  anything else (a function, a kind's object) arrives as nothing in the other language, with one
  Console warning per event name. Events that keep answering each other stop with an error after
  64 levels, or after 10,000 events caused by one event.
- **Other files.** `use "Scripts/Helpers"` loads `Assets/Scripts/Helpers.forge`.
- **Errors** appear in the Console as `Scripts/Player.forge line 12: <message>`; a script with a
  mistake is not started, and one that fails 10 times is switched off, as in Python. A frame that
  runs a loop without any `wait` for too long is stopped with an error instead of freezing the game.
- **Hot reload.** Saving any `.forge` file during play reloads every ForgeScript script (helpers
  loaded with `use` are shared). Each script's top level runs again in the new version, so a line
  there that spawns entities spawns them again. Script variables keep their current values, except
  constants and variables whose kind of value changed (`2` became `"fast"`). Inspector values fill
  only settings the new version adds. Waiting tasks of the old version stop, so restart them in
  `when reloaded`. A version with mistakes is not used: the mistakes go to the Console and the old
  code keeps running. Scripts are also read again every time play starts.
- **Engine phrases.** Some engine calls also read as English, in ForgeScript only:

  | Phrase | Same as |
  |--------|---------|
  | `save screenshot` | `save_screenshot()` |
  | `save screenshot to (path)` | `save_screenshot(path)` |
  | `user folder` | `user_folder()` |
  | `show (widget)` | `set widget.visible to true` |
  | `hide (widget)` | `set widget.visible to false` |
  | `enable (widget)` | `set widget.interactable to true` |
  | `disable (widget)` | `set widget.interactable to false` |
  | `focus (widget)` | `widget.focus()`, giving back true or false |
  | `pause the game` | `set_paused(true)` |
  | `resume the game` | `set_paused(false)` |
  | `the game is paused` | `is_paused()` |
  | `the render scale` | `get_render_scale()` |
  | `change the render scale to (scale)` | `set_render_scale(scale)` |
  | `the sharpness` | `get_sharpness()` |
  | `change the sharpness to (amount)` | `set_sharpness(amount)` |
  | `the screen can show HDR` | `is_hdr_supported()` |
  | `HDR is on` | `is_hdr()` |
  | `turn HDR on` | `set_hdr(true)`, giving back true or false |
  | `turn HDR off` | `set_hdr(false)`, giving back true or false |
  | `the HDR peak brightness` | `get_hdr_peak_brightness()` |
  | `change the HDR peak brightness to (nits)` | `set_hdr_peak_brightness(nits)`, giving back true or false |
  | `the HDR UI brightness` | `get_hdr_ui_brightness()` |
  | `change the HDR UI brightness to (nits)` | `set_hdr_ui_brightness(nits)`, giving back true or false |
  | `keep (entity) across scenes` | `set entity.keep_across_scenes to true` |
  | `move (entity) to (position) over (seconds) seconds` | `tween(entity, "position", position, seconds)` |
  | `move (entity) by (offset) over (seconds) seconds` | `tween_by(entity, "position", offset, seconds)` |
  | `turn (entity) to (angles) over (seconds) seconds` | `tween(entity, "rotation", angles, seconds)`, in degrees |
  | `turn (entity) by (angles) over (seconds) seconds` | `tween_by(entity, "rotation", angles, seconds)` |
  | `scale (entity) to (size) over (seconds) seconds` | `tween(entity, "scale", size, seconds)`; a number scales all three axes |
  | `fade (entity) to (opacity) over (seconds) seconds` | `tween` of `"UIImage.color"` (or `"Text.color"`) to the same color with that alpha, 0 to 1 |
  | `push (entity) by (impulse)` | `entity.rigid_body.add_impulse(impulse)` |
  | `tag (entity) as (tag)` | `entity.add_tag(tag)` |
  | `untag (entity) as (tag)` | `entity.remove_tag(tag)` |
  | `everything tagged (tag)` | `find_tagged(tag)`, so `for each enemy in everything tagged "enemy"` works |
  | `everything in group (name)` | `group(name).entities()`, so `for each bay in everything in group "Docking"` works |
  | `everything under group (name)` | `group(name).all_entities()`: the members and everything under them |
  | `group (name) has (entity)` | `group(name).has_entity(entity)`, so `if group "Docking" has bay then` works |
  | `put (entity) in group (name)` | `group(name).add_entity(entity)` |
  | `remove (entity) from group (name)` | `group(name).remove_entity(entity)` |
  | `the data in (path)` | `load_json(path)`, so `set items to the data in "Data/items.json"` works |
  | `shake the camera by (strength) over (seconds) seconds` | `shake_camera(strength, seconds)`; `second` works too |
  | `play animation (clip) on (entity)` | `entity.get_component("Animator").play(clip)`; on a 2D entity with a `SpriteAnimator` and no `Animator` (ForgeScript 1.9.0), `entity.get_component("SpriteAnimator").play(clip)` |
  | `pause animation on (entity)` | `entity.get_component("Animator").pause()`, or the `SpriteAnimator`'s `pause()` on a 2D entity with no `Animator` |
  | `resume animation on (entity)` | `entity.get_component("Animator").resume()`, or the `SpriteAnimator`'s `resume()` on a 2D entity with no `Animator` |
  | `drop (entity) through platforms` | `entity.get_component("RigidBody2D").drop_through()`: through one-way platforms for 0.25 seconds (ForgeScript 1.9.0); for another time, call `drop_through(seconds)` |
  | `play particles on (entity)` | `entity.get_component("ParticleEmitter").play()`: a new cycle, with its burst |
  | `pause particles on (entity)` | `entity.get_component("ParticleEmitter").stop()`: no new particles; the ones in the air finish |
  | `clear particles on (entity)` | `entity.get_component("ParticleEmitter").stop(true)`: the live ones go too |
  | `emit (count) particles from (entity)` | `entity.get_component("ParticleEmitter").emit(count)`, a whole number from 1 to 10000 |
  | `the particles on (entity) are playing` | `entity.get_component("ParticleEmitter").is_playing`, so `wait until not (the particles on smoke are playing)` works |
  | `paint (image) at (place)` | a new entity, named after the image, with a `Decal` of it, given back; the place is a position, or a `raycast` hit, where the decal sits on the surface and faces it |
  | `paint (image) at (place) sized (size)` | the same, with the decal's size: a number of meters across (half as deep), or a vector |
  | `walk (entity) to (position)` | `entity.get_component("NavAgent").set_destination(position)`, giving back true or false |
  | `halt (entity)` | `entity.get_component("NavAgent").stop()` |
  | `the path from (start) to (end)` | `find_path(start, end)`, so `for each corner in the path from a to b` works |

  Every tween phrase also takes `second` (`over 1 second`) and ends with an optional
  `with (style)` for the easing, which is `"in out"` otherwise: `move door to p over 2 seconds with
  "bounce out"`. They give back the `Tween`, so a script can wait for it (example below). A
  script's own `move` function or `fade` variable still works beside them: with a local `move`, `move box
  to p over 1 second` at the start of a line is still the phrase, while `move(1)` and `say move` use the
  variable.

  Phrases give back the same values, so `set shot to save screenshot to "bug.png"` works. The widget
  phrases are written without brackets (`show pause_menu`): `show (pause_menu)` with brackets is still
  ForgeScript's `show` function, which prints the value. A non-entity gets "'hide' needs a UI entity,
  like: hide find_entity("Pause Menu")". The animation phrases need an entity with an Animator, and
say so when it has none; the particle phrases need a ParticleEmitter in the same way. `emit`
particles are born at the emitter's next update, so `particle_count` counts them a frame later.
`paint` checks that the image is in the Assets folder (`""` paints a plain rectangle), and a missed
`raycast` (nothing) is an error that says so; remove a mark with `destroy(mark)`. `stop` is a
ForgeScript word, so the particle phrase that stops new ones is `pause particles on`.

```forge
when clicked
	set slide to move self to vector(0, 2, 0) over 0.5 seconds with "back out"
	wait until slide.finished
	fade self to 0 over 1 second
end
```

How values look in ForgeScript:

| Python | ForgeScript |
|--------|-------------|
| `Vec3` | `vector(x, y, z)` (a list of 3 numbers is accepted too) |
| `Vec2` | a vector with `z = 0` (a list of 2 numbers is accepted too) |
| colors (`Vec4`) | a list `[r, g, b, a]`; `[r, g, b]` or a vector means opaque |
| `Quat` | a list `[w, x, y, z]` |
| `bellows.Key.W`, `MouseButton.Left` | names: `"W"`, `"space"`, `"left"` |
| entity ids (`Entity.id`) | text, because a number cannot hold every 64-bit id exactly |
| `None` | `nothing` |
| `RigidBody`, `"RigidBody"` (component arguments) | `"RigidBody"` |

Python-only: `Vec2`/`Vec3`/`Vec4`/`Quat` classes and their operators (ForgeScript has its own
`vector`), the `Key` and `MouseButton` enums, `lerp`, `clamp` and `log*` (ForgeScript has built-in
`lerp`, `clamp`, `say` and `print`), `Entity.script`, and `ScriptComponent.fields`, `set_field` and
`instance`. Engine errors become ForgeScript errors with the same message, so `try ... catch` works.

## Functions

Called by name from any script: `set hero to find_entity("Hero")`.

- `action_binding(action: text, side: text = "keyboard") -> text`: The input bound to the action on that side, as "Key:Space", "Mouse:Left" or "Gamepad:A"; "" when it has none.
- `action_names() -> list of text`: The project's input actions, sorted by name.
- `add_bus_effect(bus: text, effect: text) -> number`: Adds an effect (low_pass, high_pass, reverb, delay, compressor or limiter) at the end of a bus's chain, with its default settings; returns its number in the chain (the first is 1).
- `bake_navigation(area_min: vector or nothing = nothing, area_max: vector or nothing = nothing)`: Bakes the scene's navmesh again from its static colliders, terrains and NavLinks, for worlds built while the game runs. With no area it bakes the whole scene now (a big world takes a moment) and raises an error saying why when there's nothing to walk on. With an area (two opposite corners; only the sides count, not the heights) it bakes just the navmesh's 32 m squares the area touches, in the background while the game goes on: the new navmesh takes over a frame or more later and agents walk on, finding new paths. Areas asked for while one bakes are baked together after it. Ground beyond what the navmesh covers needs a whole bake.
- `binding_label(binding: text) -> text`: A name to show players for an input: "Key:LeftShift" is "Left Shift", "Gamepad:A" is "Gamepad A".
- `box_cast(origin: vector, half_extents: vector, direction: vector, max_distance: number = 1000, rotation: vector = vector(0, 0, 0), ignore: Entity or nothing = nothing, triggers: yes/no = false) -> RaycastHit or nothing`: Sweeps a box (half its size each way, turned by 'rotation' in degrees) from 'origin' along 'direction' and finds the first physics collider it meets; returns RaycastHit (its point where the shape touched, its distance how far the shape went: 0 when it starts touching) or nothing. Play mode only. 'ignore' is an entity it passes through, usually the caster; triggers are passed through unless 'triggers' is true.
- `bus_effects(bus: text) -> list of text`: The effects a bus's sound runs through, in order: low_pass, high_pass, reverb, delay, compressor, limiter.
- `bus_names() -> list of text`: The audio buses: Master, Music, Effects and the ones the project adds in Project Settings.
- `capsule_cast(origin: vector, radius: number, height: number, direction: vector, max_distance: number = 1000, ignore: Entity or nothing = nothing, triggers: yes/no = false) -> RaycastHit or nothing`: Sweeps an upright capsule ('height' tall, its middle at 'origin', like a character's) along 'direction' and finds the first physics collider it meets; returns RaycastHit (its point where the shape touched, its distance how far the shape went: 0 when it starts touching) or nothing. Play mode only. 'ignore' is an entity it passes through, usually the caster; triggers are passed through unless 'triggers' is true.
- `clear_subtitles()`: Takes every subtitle line off the screen.
- `color_blind_mode() -> text`: The color-blind filter the screen is drawn with: "none", "protanopia" (red-weak), "deuteranopia" (green-weak) or "tritanopia" (blue-weak).
- `color_blind_strength() -> number`: How strongly the color-blind filter corrects colors, 0 to 1.
- `create_entity(name: text = "Entity", parent: Entity or nothing = nothing) -> Entity`: Creates an entity in the active scene.
- `create_group(name: text, icon: text = "folder") -> Group`: Adds a Hierarchy group at the end of the list. The name is trimmed, 1 to 64 characters, and not used by another group in any letter case; a scene has at most 256 groups.
- `delete_data(name: text) -> yes/no`: Deletes the value saved under the name; false when there was none.
- `delta_time() -> number`: Seconds since the previous frame.
- `destroy(entity: Entity)`
- `find_entity(name: text) -> Entity or nothing`
- `find_path(start: vector, end: vector) -> list of vector`: The corners of the shortest walkable path from start to end on the scene's navmesh, both ends included; an empty list when either end is off the navmesh or nothing connects them. When the end can't be reached, the path goes as close as it can.
- `find_tagged(tag: text) -> list of Entity`: Every entity of the scene with the tag, parents before their children; an empty list when there are none.
- `frame() -> number`: Frames since play started.
- `free_unused_assets()`: Frees the models, materials, textures and skies nothing uses any more, at the end of the next frame (by when a model just replaced has been let go); load_scene does this itself. For a game that changes models within a scene. What's still shown, or kept in a variable, stays.
- `gamepad_connected() -> yes/no`: `true` while a gamepad is connected.
- `get_bus_effect(bus: text, index: number, setting: text) -> number`: One setting of a bus's effect.
- `get_bus_volume(bus: text) -> number`
- `get_entities(component: text or nothing = nothing) -> list of Entity`: All entities (optionally only those with a component), in hierarchy order.
- `get_entity(id: number) -> Entity or nothing`
- `get_gravity() -> vector`
- `get_hdr_peak_brightness() -> number`: With HDR on, how bright the brightest highlights get, in nits.
- `get_hdr_ui_brightness() -> number`: With HDR on, how bright white is in the UI, sprites and text, in nits.
- `get_master_volume() -> number`
- `get_render_scale() -> number`: How much of the view's width and height the scene is drawn at (0.5 to 1).
- `get_sharpness() -> number`: How much the picture is sharpened (0 to 1).
- `group(name: text) -> Group or nothing`: The Hierarchy group with this name (any letter case), or nothing.
- `groups() -> list of Group`: Every Hierarchy group of the scene, in the order the Hierarchy shows them.
- `has_data(name: text) -> yes/no`: `true` when a value is saved under the name.
- `high_contrast() -> yes/no`: Whether UI that uses the game's theme is drawn with the High Contrast theme.
- `instantiate(prefab: text, position: vector or nothing = nothing, parent: Entity or nothing = nothing) -> Entity`: Spawns a .bprefab and returns its root entity.
- `is_action_down(action: text) -> yes/no`: `true` while any input bound to the action is held.
- `is_action_pressed(action: text) -> yes/no`: `true` on the frame the action started.
- `is_action_released(action: text) -> yes/no`: `true` on the frame the action ended.
- `is_bus_effect_enabled(bus: text, index: number) -> yes/no`
- `is_bus_muted(bus: text) -> yes/no`
- `is_fullscreen() -> yes/no`: Whether the game fills the screen. Alt+Enter and F11 switch it too. Always false while playing in the editor's viewport.
- `is_gamepad_down(button: text) -> yes/no`: `true` while the gamepad button ("A", "Start", "DPadLeft", ...) is held.
- `is_gamepad_pressed(button: text) -> yes/no`: `true` on the frame the gamepad button went down.
- `is_gamepad_released(button: text) -> yes/no`: `true` on the frame the gamepad button went up.
- `is_hdr() -> yes/no`: Whether the game is being shown in HDR now.
- `is_hdr_supported() -> yes/no`: Whether this screen can show HDR right now: an HDR monitor or TV, with HDR turned on in Windows (Settings > System > Display).
- `is_key_down(key: text) -> yes/no`: `true` while the key is held.
- `is_key_pressed(key: text) -> yes/no`: `true` on the frame the key went down.
- `is_key_released(key: text) -> yes/no`: `true` on the frame the key went up.
- `is_mouse_down(button: text = "Left") -> yes/no`
- `is_mouse_pressed(button: text = "Left") -> yes/no`
- `is_mouse_released(button: text = "Left") -> yes/no`
- `is_navigable(point: vector) -> yes/no`: `true` when an agent can stand at the point: over the navmesh, within a step of its surface.
- `is_navigation_baking() -> yes/no`: `true` while an area bake_navigation is baking or waiting to.
- `is_paused() -> yes/no`: `true` while the game is paused (set_paused).
- `is_playing() -> yes/no`
- `load_data(name: text, default: value = nothing) -> value`: The value saved under the name, or default when there is none (a damaged save is kept as <name>.damaged.json).
- `load_json(path: text) -> value`: Reads a JSON data file from the Assets folder ("Data/items.json"): objects become maps (dicts in Python), arrays lists. Read-only game data that ships with the game, unlike save_data; read again only when the file changes.
- `load_scene(path: text) -> yes/no`: Switches to another scene at the end of the frame.
- `load_text(path: text) -> text`: Reads a text file from the Assets folder ("Data/intro.txt"), read again only when it changes.
- `log_folder() -> text`: user_folder()/Logs, where a game playing in its own window writes Game.log, and Game.previous.log from its last run (playing inside the editor logs to the editor's Console instead).
- `mouse_delta() -> vector`: Mouse movement this frame in pixels.
- `mouse_position() -> vector`: Mouse position in viewport pixels (top-left origin).
- `nearest_navigable_point(point: vector, search: number = 2) -> vector or nothing`: The nearest point agents can stand on, within 'search' meters to the side, or nothing.
- `overlap_box(center: vector, half_extents: vector, rotation: vector = vector(0, 0, 0), ignore: Entity or nothing = nothing, triggers: yes/no = false) -> list of Entity`: Every entity whose physics collider is inside or touching a box (half its size each way, turned by 'rotation' in degrees) at 'center'; a list, nearest first, empty when there are none. Play mode only. 'ignore' is an entity left out, usually the caller; triggers count only when 'triggers' is true.
- `overlap_capsule(center: vector, radius: number, height: number, ignore: Entity or nothing = nothing, triggers: yes/no = false) -> list of Entity`: Every entity whose physics collider is inside or touching an upright capsule ('height' tall, its middle at 'center'); a list, nearest first, empty when there are none. Play mode only. 'ignore' is an entity left out, usually the caller; triggers count only when 'triggers' is true.
- `overlap_sphere(center: vector, radius: number, ignore: Entity or nothing = nothing, triggers: yes/no = false) -> list of Entity`: Every entity whose physics collider is inside or touching a ball of 'radius' at 'center'; a list, nearest first, empty when there are none. Play mode only. 'ignore' is an entity left out, usually the caller; triggers count only when 'triggers' is true.
- `play_effect(path: text, position: vector) -> Entity`: Plays a .beffect once at a place, on an entity of its own that removes itself when the effect finishes; returns that entity.
- `play_effect_on(entity: Entity, path: text) -> Entity`: Plays a .beffect once on an entity, following it (a torch's fire, a spell on a hand), on an entity of its own under it that removes itself when the effect finishes; returns that entity.
- `play_sound(path: text, volume: number = 1, bus: text = "Effects") -> yes/no`: Plays a one-shot 2D sound.
- `pressed_binding() -> text`: The key, mouse button or gamepad button pressed this frame, as "Key:W" (even while the UI takes input); "" when none was.
- `primary_camera() -> Entity or nothing`
- `quit(exit_code: number = 0)`: Quits the game (stops play mode in the editor).
- `raycast(origin: vector, direction: vector, max_distance: number = 1000, ignore: Entity or nothing = nothing) -> RaycastHit or nothing`: Casts a ray against physics colliders (play mode); returns RaycastHit or nothing. 'ignore' is an entity the ray passes through, usually the caster itself: a ray that starts inside a collider hits it at distance 0.
- `raycast_2d(origin: vector, direction: vector, max_distance: number = 1000, ignore: Entity or nothing = nothing) -> RaycastHit or nothing`: Casts a ray on the X-Y plane against 2D colliders (play mode); returns RaycastHit or nothing. 'ignore' is an entity the ray passes through, usually the caster itself.
- `real_time() -> number`: Real-world seconds since January 1, 1970 (UTC); keeps counting while the game is closed, unlike time().
- `rebind_action(action: text, binding: text) -> text`: Binds the input to the action in place of the one on its side (keyboard or gamepad), and saves it for the player. An action that had the same input loses it; its name is returned ("" when none). Only while the game plays.
- `reduce_motion() -> yes/no`: Whether the player asked for less motion: the engine then skips UI and theme fades, stills rich text's moving letters and calms camera shake; read it to calm your own effects too.
- `remove_bus_effect(bus: text, index: number)`: Removes the effect at that number in a bus's chain (the first is 1); the ones after it move up.
- `reset_accessibility()`: Puts every accessibility setting back to the project's defaults (Project Settings > Accessibility), and saves that for the player.
- `reset_controls()`: Puts every input action back to the project's (Project Settings > Input), and saves that for the player. Only while the game plays.
- `save_data(name: text, value: value) -> yes/no`: Saves a value (nothing, true/false, numbers, text, vectors, lists and maps) as user_folder()/Saves/<name>.json; false when it can't be written.
- `save_screenshot(path: text = "", max_width: number = 1920) -> text`: Saves what the player sees as a PNG (or JPEG for .jpg) and returns its full path; "" names it Screenshots/<scene>-<date>-<time>.png and relative paths are inside user_folder().
- `scene_name() -> text`
- `screen_to_world_ray(screen_position: vector) -> list or nothing`: Returns (origin, direction) of a ray through a viewport pixel, or nothing without a camera.
- `scroll_delta() -> vector`: Scroll wheel movement this frame.
- `set_bus_effect(bus: text, index: number, setting: text, value: number)`: Changes one setting of a bus's effect (kept in its range), as the sound plays: a low_pass's cutoff and resonance; a reverb's room_size, damping, width, wet and dry; a delay's time, feedback, wet and dry; a compressor's threshold, ratio, attack, release and makeup; a limiter's ceiling and release.
- `set_bus_effect_enabled(bus: text, index: number, enabled: yes/no = true)`: Turns a bus's effect on or off, keeping it and its settings in the chain.
- `set_bus_muted(bus: text, muted: yes/no = true)`: Mutes or unmutes a bus; its volume is kept.
- `set_bus_volume(bus: text, volume: number)`: Sets a bus's volume (1 = normal, 0 = silent).
- `set_color_blind_mode(mode: text, strength: number = 1)`: Draws the screen with a filter that shifts colors so a player with that kind of color blindness can tell them apart, 'strength' 0 to 1, and saves it for the player; "none" turns it off.
- `set_fullscreen(fullscreen: yes/no) -> yes/no`: Fills the screen (on the monitor the window is on) or goes back to a window. Returns false where that can't happen: playing in the editor's viewport, or with no window.
- `set_gravity(gravity: vector)`
- `set_hdr(on: yes/no) -> yes/no`: Turns HDR on or off, from the next frame. Returns false where that can't happen: a screen without HDR (for on), playing in the editor (which follows Project Settings), or with no window.
- `set_hdr_peak_brightness(nits: number) -> yes/no`: Sets how bright the brightest highlights get with HDR on, in nits, to match the screen (kept from 400 to 10000; the UI brightness comes down with it if it was higher). Returns false while playing in the editor.
- `set_hdr_ui_brightness(nits: number) -> yes/no`: Sets how bright white is in the UI, sprites and text with HDR on, in nits (kept from 80 to 500, and never above the peak brightness); the scene's midtones follow it. Returns false while playing in the editor.
- `set_high_contrast(on: yes/no)`: Turns the High Contrast theme on or off for UI that uses the game's theme, and saves it for the player.
- `set_master_volume(volume: number)`
- `set_paused(paused: yes/no = true)`: Pauses or resumes the game: physics, time() and scripts stop, except scripts marked Run While Paused; the UI still answers. A new scene starts unpaused.
- `set_reduce_motion(on: yes/no)`: Turns reduce motion on or off, and saves it for the player.
- `set_render_scale(scale: number)`: Draws the scene smaller and brings it up to full size, for speed: 1 is full size, 0.5 half the width and height; kept from 0.5 to 1.
- `set_sharpness(sharpness: number)`: Sharpens the picture when TAA is on or the render scale is below 1; kept from 0 to 1.
- `set_subtitle_background(opacity: number)`: Sets how solid the box behind subtitles is, 0 (none) to 1, and saves it for the player.
- `set_subtitle_scale(scale: number)`: Sets how big subtitles are, 0.5 to 3 (1 is normal size), and saves it for the player.
- `set_subtitles_on(on: yes/no)`: Shows or hides subtitles, and saves it for the player.
- `set_text_scale(scale: number)`: Sets how big game UI text is, 0.5 to 3 (1 is normal size), and saves it for the player.
- `set_time_scale(scale: number)`: Sets the game's speed: 2 runs twice as fast, 0.5 at half speed. Physics, animation, navigation, effects, tweens, delta_time() and time() follow it; the UI, sound and real_time() don't. 1 when play starts.
- `set_ui_theme(theme: text, fade: number = 0)`: Switches the game's UI theme, which every canvas without a theme of its own is drawn with, over 'fade' seconds of real time (0 switches at once). It lasts across scenes until play stops; play starts with the project's (Project Settings > Game UI).
- `shake_camera(strength: number = 0.3, seconds: number = 0.4)`: Shakes the game camera's view, fading out over 'seconds' (at most 10): strength 1 moves it up to 0.15 m and turns it up to 1.5 degrees (at most 10). Only the picture moves, not the camera's Transform; a stronger shake replaces a weaker one, and a paused game holds it.
- `show_subtitle(text: text, seconds: number = 3, speaker: text = "")`: Shows a subtitle line at the bottom of the game's view for 'seconds' of game time, with 'speaker' in bold before it when given. Up to 3 show at once, the newest at the bottom. Players choose whether they show and how big (subtitles_on, subtitle_scale, subtitle_background); brackets show as written.
- `sphere_cast(origin: vector, radius: number, direction: vector, max_distance: number = 1000, ignore: Entity or nothing = nothing, triggers: yes/no = false) -> RaycastHit or nothing`: Sweeps a ball of 'radius' from 'origin' along 'direction' and finds the first physics collider it meets; returns RaycastHit (its point where the shape touched, its distance how far the shape went: 0 when it starts touching) or nothing. Play mode only. 'ignore' is an entity it passes through, usually the caster; triggers are passed through unless 'triggers' is true.
- `started_from_editor() -> yes/no`: `true` while the game plays in the editor (its viewport, or a game window it started); false in an exported game.
- `step_paused(frames: number = 1)`: While the game is paused, runs that many frames of one physics step each, starting next frame: physics, animation, scripts and time() move, then it stays paused.
- `stop_tweens(entity: Entity, property: text = "") -> number`: Stops an entity's tweens, or only those of one property, sending no 'tween finished'; returns how many it stopped.
- `subtitle_background() -> number`: How solid the box behind subtitles is, 0 (none) to 1.
- `subtitle_scale() -> number`: How big subtitles are, 0.5 to 3 (1 is normal size).
- `subtitles_on() -> yes/no`: Whether subtitles show.
- `text_scale() -> number`: How big the player wants game UI text, 0.5 to 3 (1 is normal size); layouts grow with it.
- `time() -> number`: Seconds since play started.
- `time_scale() -> number`: The game's speed (set_time_scale); 1 is normal.
- `tween(entity: Entity, property: text, to: value, seconds: number, ease: text = "in out", delay: number = 0) -> Tween`: Moves a property smoothly from where it is to 'to' over 'seconds': an entity's position, local_position, rotation or scale, or a component's number or vector property as "Component.property" ("UIImage.color", "AudioSource.volume"). A new tween of the same property replaces the running one.
- `tween_by(entity: Entity, property: text, amount: value, seconds: number, ease: text = "in out", delay: number = 0) -> Tween`: Like tween, but adds 'amount' to the property; a rotation turns by the full amount, more than one turn too.
- `ui_clear_focus()`: Takes focus away from the UI.
- `ui_focused() -> Entity or nothing`: The UI entity with keyboard and gamepad focus, or nothing.
- `ui_hovered() -> Entity or nothing`: The UI entity under the pointer that the pointer can use, or nothing.
- `ui_theme() -> text`: The game's UI theme: what set_ui_theme last set, or the project's; "" is the built-in MageCap theme.
- `ui_wants_keyboard() -> yes/no`: `true` while the game UI is using the keyboard and gamepad (a modal canvas is shown); keys and buttons then read as up.
- `ui_wants_pointer() -> yes/no`: `true` while the game UI is using the pointer (over a panel or button, or a modal canvas is shown); the mouse buttons then read as up.
- `user_folder() -> text`: The game's own writable folder for saves, screenshots and reports.
- `viewport_size() -> vector`: Size of the game viewport in pixels.
- `world_to_screen(world_position: vector) -> vector or nothing`

## Phrases

English lines that call the engine. A word in brackets is a value; write it without the brackets: `play animation "Run" on hero`.

- `save screenshot`: Saves what the player sees and gives back the file's full path; same as save_screenshot().
- `save screenshot to (path)`: Saves what the player sees to path (inside the user folder when relative) and gives back the full path; same as save_screenshot(path).
- `user folder`: The game's own folder for saves, reports and screenshots; same as user_folder().
- `pause the game`: Pauses the game: physics, time() and scripts stop, except scripts marked Run While Paused; same as set_paused(true).
- `resume the game`: Lets a paused game go on, and every script picks up where it was; same as set_paused(false).
- `the game is paused`: `true` while the game is paused; same as is_paused().
- `the render scale`: How much of the view's width and height the scene is drawn at (0.5 to 1); same as get_render_scale().
- `change the render scale to (scale)`: Draws the scene smaller and brings it up to full size, for speed, kept from 0.5 to 1; same as set_render_scale(scale).
- `the sharpness`: How much the picture is sharpened (0 to 1); same as get_sharpness().
- `change the sharpness to (amount)`: Sharpens the picture when TAA is on or the render scale is below 1, kept from 0 to 1; same as set_sharpness(amount).
- `the screen can show HDR`: `true` when this screen can show HDR right now; same as is_hdr_supported().
- `HDR is on`: `true` while the game is shown in HDR; same as is_hdr().
- `turn HDR on`: Turns HDR on from the next frame, giving back false where it can't (a screen without HDR, the editor, no window); same as set_hdr(true).
- `turn HDR off`: Turns HDR off from the next frame, giving back false where it can't (the editor, no window); same as set_hdr(false).
- `the HDR peak brightness`: With HDR on, how bright the brightest highlights get, in nits; same as get_hdr_peak_brightness().
- `change the HDR peak brightness to (nits)`: Sets how bright the brightest highlights get with HDR on, kept from 400 to 10000 nits, giving back false while playing in the editor; same as set_hdr_peak_brightness(nits).
- `the HDR UI brightness`: With HDR on, how bright white is in the UI, sprites and text, in nits; same as get_hdr_ui_brightness().
- `change the HDR UI brightness to (nits)`: Sets how bright white is in the UI, sprites and text with HDR on, kept from 80 to 500 nits and never above the peak, giving back false while playing in the editor; same as set_hdr_ui_brightness(nits).
- `keep (entity) across scenes`: Keeps the entity and its children when load_scene changes the scene, with their scripts, physics and sounds; same as set entity.keep_across_scenes to true.
- `show (widget)`: Shows a UI entity and everything under it; same as set widget.visible to true.
- `hide (widget)`: Hides a UI entity and everything under it; same as set widget.visible to false.
- `enable (widget)`: Lets the pointer and focus reach a UI entity again; same as set widget.interactable to true.
- `disable (widget)`: Stops the pointer and focus reaching a UI entity (it shows as disabled); same as set widget.interactable to false.
- `focus (widget)`: Gives a UI entity keyboard and gamepad focus, and gives back whether it could take it; same as widget.focus().
- `tag (entity) as (tag)`: Adds a tag to an entity (nothing happens when it has it already); same as entity.add_tag(tag).
- `untag (entity) as (tag)`: Takes a tag off an entity (nothing happens when it doesn't have it); same as entity.remove_tag(tag).
- `everything tagged (tag)`: A list of every entity with the tag, parents before their children; same as find_tagged(tag).
- `everything in group (name)`: A list of the top-level entities in the Hierarchy group, in Hierarchy order; same as group(name).entities().
- `everything under group (name)`: A list of the entities in the Hierarchy group and everything under them, parents before their children; same as group(name).all_entities().
- `group (name) has (entity)`: Yes when the entity, or its top-level ancestor, is in the Hierarchy group; same as group(name).has_entity(entity).
- `put (entity) in group (name)`: Moves a top-level entity into the Hierarchy group, from any other; same as group(name).add_entity(entity).
- `remove (entity) from group (name)`: Takes a top-level entity out of the Hierarchy group, into none (nothing happens when it isn't in it); same as group(name).remove_entity(entity).
- `the data in (path)`: The contents of a JSON data file in the Assets folder ("Data/items.json"), as maps and lists; same as load_json(path).
- `shake the camera by (strength) over (seconds) seconds`: Shakes the game camera's view, fading out over the seconds; same as shake_camera(strength, seconds).
- `shake the camera by (strength) over (seconds) second`: Shakes the game camera's view, fading out over the second; same as shake_camera(strength, seconds).
- `play animation (clip) on (entity)`: Plays one of an entity's animation clips, fading in over 0.2 seconds; same as entity.get_component("Animator").play(clip). On a 2D entity with a SpriteAnimator and no Animator, plays its sprite clip: same as entity.get_component("SpriteAnimator").play(clip).
- `pause animation on (entity)`: Holds an entity's animation where it is; same as entity.get_component("Animator").pause(), or its SpriteAnimator's pause() on a 2D entity with no Animator.
- `resume animation on (entity)`: Lets a paused animation go on; same as entity.get_component("Animator").resume(), or its SpriteAnimator's resume() on a 2D entity with no Animator.
- `drop (entity) through platforms`: Lets an entity's RigidBody2D fall through one-way platforms for 0.25 seconds, to drop down from one; same as entity.get_component("RigidBody2D").drop_through().
- `play particles on (entity)`: Starts a new cycle of an entity's ParticleEmitter, with its burst; same as entity.get_component("ParticleEmitter").play().
- `pause particles on (entity)`: Stops an entity's ParticleEmitter sending new particles; the ones in the air live out their lives; same as entity.get_component("ParticleEmitter").stop().
- `clear particles on (entity)`: Stops an entity's ParticleEmitter and removes its live particles now; same as entity.get_component("ParticleEmitter").stop(true).
- `emit (count) particles from (entity)`: Sends a number of particles (1 to 10000) at once from an entity's ParticleEmitter, playing or not; same as entity.get_component("ParticleEmitter").emit(count).
- `the particles on (entity) are playing`: Whether an entity's ParticleEmitter is sending particles; same as entity.get_component("ParticleEmitter").is_playing.
- `paint (image) at (place)`: Makes a new entity with a Decal of an image (an asset path; "" for a plain rectangle) at a position, or on a raycast hit facing its surface, and gives it back.
- `paint (image) at (place) sized (size)`: Like paint (image) at (place), with the decal's size: a number of meters across (half as deep), or a vector.
- `walk (entity) to (position)`: Sends an entity's NavAgent walking to a position, and gives back whether there's navmesh to walk to near it; same as entity.get_component("NavAgent").set_destination(position).
- `halt (entity)`: Stops an entity's NavAgent where it is; same as entity.get_component("NavAgent").stop().
- `the path from (start) to (end)`: The corners of the shortest walkable path between two positions, both ends included (an empty list when nothing connects them); same as find_path(start, end).
- `push (entity) by (impulse)`: Gives an entity's RigidBody a sudden push, a vector of mass times speed; same as entity.rigid_body.add_impulse(impulse).
- `move (entity) to (position) over (seconds) seconds`: Moves an entity smoothly to a position over a number of seconds, eased "in out", and gives back the Tween; same as tween(entity, "position", position, seconds).
- `move (entity) to (position) over (seconds) seconds with (style)`: Moves an entity smoothly to a position over a number of seconds, eased with an easing style ("bounce out"; ease() lists them), and gives back the Tween; same as tween(entity, "position", position, seconds, style).
- `move (entity) to (position) over (seconds) second`: Moves an entity smoothly to a position over a number of seconds, eased "in out", and gives back the Tween; same as tween(entity, "position", position, seconds).
- `move (entity) to (position) over (seconds) second with (style)`: Moves an entity smoothly to a position over a number of seconds, eased with an easing style ("bounce out"; ease() lists them), and gives back the Tween; same as tween(entity, "position", position, seconds, style).
- `move (entity) by (offset) over (seconds) seconds`: Moves an entity smoothly by an offset over a number of seconds, eased "in out", and gives back the Tween; same as tween_by(entity, "position", offset, seconds).
- `move (entity) by (offset) over (seconds) seconds with (style)`: Moves an entity smoothly by an offset over a number of seconds, eased with an easing style ("bounce out"; ease() lists them), and gives back the Tween; same as tween_by(entity, "position", offset, seconds, style).
- `move (entity) by (offset) over (seconds) second`: Moves an entity smoothly by an offset over a number of seconds, eased "in out", and gives back the Tween; same as tween_by(entity, "position", offset, seconds).
- `move (entity) by (offset) over (seconds) second with (style)`: Moves an entity smoothly by an offset over a number of seconds, eased with an easing style ("bounce out"; ease() lists them), and gives back the Tween; same as tween_by(entity, "position", offset, seconds, style).
- `turn (entity) to (angles) over (seconds) seconds`: Turns an entity smoothly to rotation angles in degrees over a number of seconds, eased "in out", and gives back the Tween; same as tween(entity, "rotation", angles, seconds).
- `turn (entity) to (angles) over (seconds) seconds with (style)`: Turns an entity smoothly to rotation angles in degrees over a number of seconds, eased with an easing style ("bounce out"; ease() lists them), and gives back the Tween; same as tween(entity, "rotation", angles, seconds, style).
- `turn (entity) to (angles) over (seconds) second`: Turns an entity smoothly to rotation angles in degrees over a number of seconds, eased "in out", and gives back the Tween; same as tween(entity, "rotation", angles, seconds).
- `turn (entity) to (angles) over (seconds) second with (style)`: Turns an entity smoothly to rotation angles in degrees over a number of seconds, eased with an easing style ("bounce out"; ease() lists them), and gives back the Tween; same as tween(entity, "rotation", angles, seconds, style).
- `turn (entity) by (angles) over (seconds) seconds`: Turns an entity smoothly by angles in degrees, more than one turn too over a number of seconds, eased "in out", and gives back the Tween; same as tween_by(entity, "rotation", angles, seconds).
- `turn (entity) by (angles) over (seconds) seconds with (style)`: Turns an entity smoothly by angles in degrees, more than one turn too over a number of seconds, eased with an easing style ("bounce out"; ease() lists them), and gives back the Tween; same as tween_by(entity, "rotation", angles, seconds, style).
- `turn (entity) by (angles) over (seconds) second`: Turns an entity smoothly by angles in degrees, more than one turn too over a number of seconds, eased "in out", and gives back the Tween; same as tween_by(entity, "rotation", angles, seconds).
- `turn (entity) by (angles) over (seconds) second with (style)`: Turns an entity smoothly by angles in degrees, more than one turn too over a number of seconds, eased with an easing style ("bounce out"; ease() lists them), and gives back the Tween; same as tween_by(entity, "rotation", angles, seconds, style).
- `scale (entity) to (size) over (seconds) seconds`: Scales an entity smoothly to a size: a number for all three axes, or a vector over a number of seconds, eased "in out", and gives back the Tween; same as tween(entity, "scale", size, seconds).
- `scale (entity) to (size) over (seconds) seconds with (style)`: Scales an entity smoothly to a size: a number for all three axes, or a vector over a number of seconds, eased with an easing style ("bounce out"; ease() lists them), and gives back the Tween; same as tween(entity, "scale", size, seconds, style).
- `scale (entity) to (size) over (seconds) second`: Scales an entity smoothly to a size: a number for all three axes, or a vector over a number of seconds, eased "in out", and gives back the Tween; same as tween(entity, "scale", size, seconds).
- `scale (entity) to (size) over (seconds) second with (style)`: Scales an entity smoothly to a size: a number for all three axes, or a vector over a number of seconds, eased with an easing style ("bounce out"; ease() lists them), and gives back the Tween; same as tween(entity, "scale", size, seconds, style).
- `fade (entity) to (opacity) over (seconds) seconds`: Fades a UI image (or, without one, a text) smoothly to an opacity from 0 to 1, keeping its color over a number of seconds, eased "in out", and gives back the Tween; same as tween(entity, "UIImage.color", color, seconds).
- `fade (entity) to (opacity) over (seconds) seconds with (style)`: Fades a UI image (or, without one, a text) smoothly to an opacity from 0 to 1, keeping its color over a number of seconds, eased with an easing style ("bounce out"; ease() lists them), and gives back the Tween; same as tween(entity, "UIImage.color", color, seconds, style).
- `fade (entity) to (opacity) over (seconds) second`: Fades a UI image (or, without one, a text) smoothly to an opacity from 0 to 1, keeping its color over a number of seconds, eased "in out", and gives back the Tween; same as tween(entity, "UIImage.color", color, seconds).
- `fade (entity) to (opacity) over (seconds) second with (style)`: Fades a UI image (or, without one, a text) smoothly to an opacity from 0 to 1, keeping its color over a number of seconds, eased with an easing style ("bounce out"; ease() lists them), and gives back the Tween; same as tween(entity, "UIImage.color", color, seconds, style).

## Events

The engine sends these; a script hears one with `when`, and the names after `with` receive its values in order: `when collided with other`.

- `when animation finished` with entity (Entity), clip (text): Sent to every script when a clip that doesn't loop reaches its end, a model's or a sprite's.
- `when animation state changed` with entity (Entity), state (text), previous (text): Sent to every script when an Animator's state machine takes a transition: the state it entered, and the one it left.
- `when cancelled` with widget (Entity): Sent up from a focused widget (or a modal canvas) when the player presses Esc or the gamepad's B.
- `when changed` with value (yes/no or number or text), widget (Entity): Sent up from a toggle (yes/no), a slider (a number), a dropdown (the option's number, the first is 1) or a text box (its text) when its value changes.
- `when clicked` with widget (Entity): Sent to the scripts of a button and the entities above it when the button is clicked.
- `when collided` with other (Entity): Sent to an entity's script when its entity starts touching another body.
- `when collision ends` with other (Entity): Sent to an entity's script when its entity stops touching another body.
- `when created`: Sent to an entity's script once, after every script in the scene has been created.
- `when debris landed` with entity (Entity), position (vector), speed (number): Sent to every script when a mesh chunk of a ParticleEmitter with a collision first hits something at least min_impact_speed hard: the emitter, where it hit, and how fast it came in (m/s).
- `when destination reached` with entity (Entity), reached (yes/no): Sent to every script when a NavAgent stops at the end of its path: reached is false when it couldn't get there.
- `when destroyed`: Sent to an entity's script when its entity is destroyed or play stops.
- `when effect finished` with entity (Entity): Sent to every script when an Effect that doesn't loop reaches its end and its last particle has died; one made by play_effect removes itself right after.
- `when entered` with other (Entity): Sent to an entity's script when something enters its trigger, or its entity enters a trigger.
- `when exited` with other (Entity): Sent to an entity's script when something leaves its trigger, or its entity leaves a trigger.
- `when field changed` with entity (Entity), field (text), now (value), before (value): Sent to every script when an entity script's Inspector field gets a different value during play.
- `when focused` with widget (Entity): Sent up from a widget when keyboard or gamepad focus moves to it.
- `when game quitting`: Sent to every script once, just before a normal quit, so it can still save.
- `when link clicked` with target (text), text (Entity): Sent up from a Text with rich on when the player clicks one of its [url] links: the link's target, and the text.
- `when link crossed` with entity (Entity), link (Entity): Sent to every script when a NavAgent has crossed a NavLink and walks on: the agent, and the link's entity.
- `when link reached` with entity (Entity), link (Entity): Sent to every script when a NavAgent sets off over a NavLink on its path (to play a jump or climb animation): the agent, and the link's entity.
- `when path ended` with entity (Entity), path (Entity): Sent to every script when a PathFollower reaches an end of its path: the follower, and the path's entity. With end_mode "loop" it comes each lap, with "ping_pong" at each turn, and with "stop" once.
- `when physics update` with delta (number): Sent to an entity's script every physics step (60 a second by default), with the step's seconds: use it for forces.
- `when reloaded`: Sent to an entity's script after its file was saved during play and its new code took over.
- `when scene loaded` with name (text), path (text): Sent to every script after load_scene has loaded a scene: the new scene's name and asset path.
- `when script error` with message (text), file (text), line (number), stack (list of text), language (text), name (text): Sent to every script when a script raises an error: the message, the script's file and line, the calls that led there, "python" or "forgescript", and a Python error's class.
- `when submitted` with text (text), widget (Entity): Sent up from a text box when the player presses Enter.
- `when timeline finished` with entity (Entity), timeline (text): Sent to every script when a timeline that doesn't loop reaches its end: the entity playing it, and the timeline's asset path.
- `when tween finished` with entity (Entity), property (text), id (number): Sent to every script when a tween reaches its end.
- `when typed` with text (Entity): Sent up from a Text when its typing_speed has shown its last character.
- `when unfocused` with widget (Entity): Sent up from a widget when keyboard or gamepad focus moves away from it.
- `when update` with delta (number): Sent to an entity's script every frame, with the seconds since the last frame.

Events a project names in its files reach scripts too:

- An event on a model's clip, in its import settings (`.bimport` files), with entity, clip.
- An event on a frame of a sprite's clip (`.bspriteframes` files), with entity, clip.
- A key on a timeline's event track (`.btimeline` files), with entity, timeline.

## Types

### `Animator`

Plays the animation clips of the entity's skinned model, or a model whose clips move its parts (its MeshRenderer's mesh), one at a time, crossfading between them.

- `start_clip`: text. The clip played when the game starts; empty plays the mesh's first.
- `play_on_start`: yes/no.
- `loop`: yes/no. When off, a clip stops at its end, holds its last pose and sends 'animation finished'. A clip whose file says whether it loops (a glTF animation's extras.magecapFoundry.loop, or a name ending in -loop) plays as its file says.
- `speed`: number. Times as fast, from -10 to 10; negative plays backward.
- `root_motion`: yes/no. When on, the root bone's movement in the clips moves and turns the entity (feet don't slide) and the model plays in place. A dynamic RigidBody is moved by its velocity, so it still collides and falls.
- `root_bone`: text. The bone root motion follows; "" takes the skeleton's first root bone.
- `vertical_root_motion`: yes/no. Root motion moves the entity up and down too (a jump that rises); otherwise only along the ground.
- `time`: number. Seconds into the clip (held to its length); set it to 0 to start the clip over.
- `clip`: text, read-only. The clip or blend space playing or held, or "" for none (the model stands in its rest pose).
- `playing`: yes/no, read-only. `true` while the clip moves: not stopped, paused or at the end of a clip that doesn't loop.
- `length`: number, read-only. The current clip's length in seconds (0 for none); a blend space's, one round at its parameters' values now.
- `blend_spaces`: list of text, read-only. The blend spaces' names: play one by name, like a clip.
- `parameters`: list of text, read-only. The animation parameters' names, which blend spaces read.
- `parameter(name: text) -> number`. An animation parameter's value now.
- `set_parameter(name: text, value: number)`. Sets a number (or flag) parameter, like speed: blend spaces and transitions read it from this frame on.
- `set_flag(name: text, value: yes/no)`. Turns a flag parameter on or off, like grounded.
- `trigger(name: text)`. Sets a trigger parameter, like jump: it stays set until a transition that tests it is taken, which uses it up.
- `reset_trigger(name: text)`. Clears a trigger that no transition has used yet.
- `state`: text, read-only. The state machine's state now, or "" for none (no states, or a script played a clip by name).
- `states`: list of text, read-only. The state machine's states' names: play one by name to go there.
- `clips`: list of text, read-only. The model's clip names, in file order.
- `bones`: list of text, read-only. The model's bone (joint) names, parents first.
- `play(clip: text, fade: number = 0.2, layer: text = "")`. Plays a clip, fading from the current pose over 'fade' seconds (0 cuts). Asking for the clip that's already playing changes nothing (and resumes it if paused), so it's safe every frame for a looping clip; set time to 0 to restart it. A clip that doesn't loop and has ended starts over, sending 'animation finished' again at its end. With a layer's name, the clip plays on that layer, over the Animator's own clip (a layer showing nothing fades in over 'fade' seconds).
- `layers`: list of text, read-only. The layers' names, in the order they apply (each over the ones before it).
- `stop_layer(layer: text, fade: number = 0.2)`. Fades a layer out over 'fade' seconds, then stops its clip, so the pose under it shows again.
- `layer_clip(layer: text) -> text`. The clip a layer plays, or "" when it shows nothing (or is fading out).
- `layer_weight(layer: text) -> number`. How much of a layer's clip shows, from 0 to 1.
- `set_layer_weight(layer: text, weight: number)`. Sets how much of a layer's clip shows, from 0 to 1: 0.5 is halfway between the pose under it and the clip.
- `clip_sources`: list of text. Other models whose clips also play on this one's skeleton (retargeted), like ["Models/Animations.glb"]: bones match by name, or by the Animator's bone map; the mesh's own clips keep their names.
- `ik_chains`: list of text, read-only. The IK chains' names, in the order they apply.
- `set_ik_target(chain: text, target: value)`. Points an IK chain at an entity (it follows it) or a Vec3 point in the world; nothing lets go of the entity and keeps the last point.
- `ik_target(chain: text) -> value`. An IK chain's target: its entity, or the point in the world it reaches for.
- `ik_weight(chain: text) -> number`. How much of an IK chain's solved pose shows, from 0 to 1.
- `set_ik_weight(chain: text, weight: number)`. Sets how much of an IK chain's solved pose shows: 0 is the clip's pose, 1 the target reached; change it over time to ease in.
- `ik_bend(chain: text) -> text`. Which way a two-bone chain's knee or elbow bends without a pole: "AsAnimated", "Forward" or "Backward".
- `set_ik_bend(chain: text, bend: text)`. Sets which way a two-bone chain's knee or elbow bends without a pole: "AsAnimated" (the way the clip bends it), "Forward" (pushed toward the character's front, for knees) or "Backward" (for elbows); a clear bend in the clip still shows.
- `ik_grounded(chain: text) -> yes/no`. Whether a foot placement chain found ground under its foot this frame.
- `events(clip: text = "") -> value`. A clip's events as [time, name] pairs in time order ("" for the clip playing). Each is sent to scripts as an event of its name, with the entity and the clip, when the clip plays past its time; they are set in the Animator's Inspector.
- `stop()`. Stops the clip and holds the current pose.
- `pause()`.
- `resume()`.
- `bone_position(bone: text) -> vector`. Where a bone is in the world this frame, to put something in a hand.
- `bone_rotation(bone: text) -> vector`. A bone's rotation in the world this frame, in degrees like rotation.

### `AreaLight`

Light from a shape with a size: soft light and shaped highlights. Rectangles and disks shine along the entity's forward (-Z).

- `shape`: text. "Rectangle", "Disk", "Sphere" or "Tube".
- `color`: vector.
- `intensity`: number. From far away, as bright straight in front as a point light of this intensity.
- `range`: number. Meters.
- `width`: number. Meters along the entity's X (rectangles).
- `height`: number. Meters along the entity's Y (rectangles).
- `radius`: number. Meters (disks, spheres, tubes).
- `length`: number. Meters of a tube's straight part, along the entity's X.
- `two_sided`: yes/no. Rectangles and disks shine from both faces.
- `cast_shadows`: yes/no.

### `AudioListener`

- `active`: yes/no.

### `AudioSource`

- `clip`: text.
- `volume`: number.
- `pitch`: number.
- `loop`: yes/no.
- `play_on_start`: yes/no.
- `spatial`: yes/no.
- `min_distance`: number.
- `max_distance`: number.
- `bus`: text. The bus the source plays on: 'Master', 'Music' or 'Effects'.
- `play() -> yes/no`.
- `stop()`.
- `pause()`.
- `is_playing`: yes/no, read-only.

### `Beam`

A glowing strip from the entity to a point, another entity, or whatever it hits along its forward: lasers, lightning, tethers, healing rays. It faces the camera along its length, and can scroll its texture and wobble.

- `active`: yes/no. Off, it isn't drawn and doesn't cast.
- `end_mode`: text. 'point' ends at end_point; 'entity' at target; 'raycast' along the entity's forward (-Z) until it hits something, at most length.
- `end_point`: vector. For 'point': where it ends, in the entity's own space (it turns and moves with the entity).
- `length`: number. For 'raycast': the farthest it reaches, in meters.
- `start_width`: number. Meters across at the entity.
- `end_width`: number. Meters across at its end.
- `start_color`: color or list of number. Color and alpha at the entity.
- `end_color`: color or list of number. Color and alpha at its end.
- `intensity`: number. Brightness, from 0 to 1000; above 1 it glows.
- `blend`: text. 'additive' adds light; 'alpha' covers what's behind.
- `texture`: text. An image repeated along it (an asset path); empty is soft toward its edges.
- `shader`: text. The particle_draw shader (.bshader) the beam draws with, or "" for the built-in look; see docs/Shaders.md.
- `shader_parameters`: list of text, read-only. The names of the shader's settings (its uniforms), in the file's order.
- `shader_errors`: list of text, read-only. Why the shader isn't used, as 'file:line: message' (empty when it compiled).
- `set_shader_parameter(name: text, value: value)`. Sets one of the shader's settings: a number, true or false, a vector, Vec4 or Color, or a texture's path.
- `get_shader_parameter(name: text) -> value`. One of the shader's settings, or the shader's default.
- `tile_length`: number. Meters one copy of the texture covers.
- `scroll_speed`: number. Texture copies per second it scrolls outward from the entity (below 0, inward).
- `segments`: number. Pieces it's drawn in, from 1 to 256: more is smoother when it wobbles.
- `noise_amplitude`: number. Meters it wobbles sideways at its middle (its ends stay put): lightning, crackling energy; 0 is straight.
- `noise_frequency`: number. Wobbles per meter along it.
- `noise_speed`: number. How fast the wobble changes.
- `end_position`: vector, read-only. Where it ended this frame, in world space (for 'raycast', where it hit or its full length).
- `is_hitting`: yes/no, read-only. For 'raycast': whether it stopped on something this frame.
- `hit_normal`: vector, read-only. For 'raycast': which way the surface it stopped on faces (for sparks and scorch marks).
- `target`: Entity or nothing. For 'entity': the entity it reaches, or nothing.
- `hit_entity`: Entity or nothing, read-only. For 'raycast': the entity it stopped on this frame, or nothing.

```forge
set turret to find_entity("Turret")
set laser to turret.add_component("Beam")
set laser.end_mode to "raycast"
set laser.length to 50.0
set laser.start_width to 0.05
set laser.start_color to [1.0, 0.2, 0.1, 1.0]
set laser.end_color to [1.0, 0.2, 0.1, 1.0]
if laser.is_hitting and laser.hit_entity is not nothing then
	say laser.hit_entity.name  # what the laser is burning
end
```

### `BoneAttachment`

Puts the entity on a bone of its parent's skinned model, so it moves with that bone through every clip: a sword in a hand, a hat on a head. The entity's own local_position, rotation and scale are its place on the bone.

- `bone`: text. The bone's name in the parent's model ("RightHand"); empty puts it back under the parent as usual.
- `bone_names`: list of text, read-only. The bones of the parent's skinned model (empty when the parent draws none).
- `attached`: yes/no, read-only. Whether it's on its bone now: its parent draws a skinned model with that bone.

```forge
# Made under the character, its own place starts at zero: right on the bone.
set sword to create_entity("Sword", parent: self)
set sword.add_component("MeshRenderer").mesh to "Models/Sword.glb"
set sword.add_component("BoneAttachment").bone to "RightHand"
```

### `BoxCollider`

- `half_extents`: vector.
- `offset`: vector.

### `BoxCollider2D`

A 2D box collider; changes take effect when its body is made.

- `half_extents`: vector. Half its width and height, in the entity's own units.
- `offset`: vector. From the entity's position, in its own units (x and y).

### `Camera`

- `projection`: text. "Perspective" or "Orthographic".
- `fov`: number. Vertical field of view in degrees.
- `orthographic_size`: number.
- `near_clip`: number.
- `far_clip`: number.
- `primary`: yes/no.
- `target_texture`: text. A Texture's name or path: the camera draws its view into it every frame from the next one (a minimap, a screen, a mirror) instead of into the game's view. Empty for an ordinary camera.

```forge
set minimap to Texture("Minimap", 256, 256)
set overhead to find_entity("Minimap Camera").get_component("Camera")
set overhead.target_texture to minimap.path
set find_entity("Minimap").get_component("UIImage").texture to minimap.path
```

### `Camera2D`

Makes the entity's Camera a 2D camera: orthographic, looking down -Z, with zoom, pixel-perfect sizing, following an entity and limits. The Camera's orthographic_size is its view's height at zoom 1.

- `zoom`: number. Above 1 is closer: the view is orthographic_size / zoom high.
- `pixel_perfect`: yes/no. Each sprite pixel covers a whole number of screen pixels and the camera moves in whole pixels, so pixel art stays sharp.
- `pixels_per_unit`: number. For pixel_perfect: the same value as the pixel-art sprites.
- `follow_offset`: vector. Added to the followed entity's position (x and y).
- `follow_smoothing`: number. Seconds to close about two thirds of the gap to the followed entity; 0 sticks to it.
- `use_limits`: yes/no. Keeps the view inside limit_min to limit_max.
- `limit_min`: vector. The limits' bottom-left corner (world x and y).
- `limit_max`: vector. The limits' top-right corner (world x and y).
- `follow`: Entity or nothing. The entity it moves to during play (x and y, plus follow_offset), or nothing.

### `CapsuleCollider`

- `radius`: number.
- `half_height`: number.
- `offset`: vector.

### `CapsuleCollider2D`

A 2D capsule collider, upright: 2 * (half_height + radius) tall; changes take effect when its body is made.

- `radius`: number.
- `half_height`: number. Half the distance between its two round ends' middles.
- `offset`: vector. From the entity's position, in its own units (x and y).

### `CharacterController`

A capsule that walks through the world without tipping over: set velocity to walk (and up to jump); physics adds gravity, slides it along walls, steps it up stairs up to step_height and slopes up to max_slope, and carries it on what it stands on. It pushes dynamic bodies, triggers notice it and raycasts hit it. It never turns: the entity's rotation is the script's.

- `radius`: number. Meters; height grows to twice the radius if it's less.
- `height`: number. Meters, of the whole capsule; at least twice the radius.
- `offset`: vector. The capsule's middle from the entity's origin; (0, 0.9, 0) puts a 1.8 m capsule's feet at the origin.
- `max_slope`: number. Degrees: steeper ground can't be walked up, and it slides down.
- `step_height`: number. Meters it steps up onto (stairs, curbs) and down from without leaving the ground.
- `gravity_scale`: number. How strongly the scene's gravity pulls it.
- `mass`: number. Kilograms: how hard it presses on what it stands on.
- `push_strength`: number. Newtons it pushes dynamic bodies with; 0 pushes nothing.
- `velocity`: vector. Meters a second it walks (x and z) and rises (y), not counting what it stands on. Gravity adds to y in the air; on the ground and against a ceiling, y goes back to 0.
- `jump(speed: number) -> yes/no`. Sets velocity's y to 'speed' when it's on the ground, and says whether it did.
- `actual_velocity`: vector, read-only. How fast it really moved in the last physics step, walls, steps and what it stands on included.
- `grounded`: yes/no, read-only. On ground it can walk on (play mode).
- `on_steep_slope`: yes/no, read-only. On ground steeper than max_slope, sliding down (play mode).
- `ground_normal`: vector, read-only. The way the ground under it faces; straight up in the air.
- `ground_entity`: Entity or nothing, read-only. The entity it stands on, or nothing.

### `CircleCollider2D`

A 2D circle collider; changes take effect when its body is made.

- `radius`: number.
- `offset`: vector. From the entity's position, in its own units (x and y).

### `Decal`

Projects an image (or a plain color) onto the opaque surfaces inside its box, down the entity's -Y with the image's top toward its -Z, lit and shadowed like the surface: footprints, cracks, posters, puddles.

- `texture`: text. The image (an asset path); empty for a plain rectangle of color.
- `color`: color or list of number. Tint (each 0 to 1); its alpha is the decal's opacity.
- `size`: vector. Meters: x the image's width, y how deep it reaches, z the image's height.
- `max_angle`: number. Degrees a surface may turn from the decal's up before the decal fades out on it, from 1 to 89.
- `sort_order`: number. Higher ones are drawn on top of lower ones (and win when too many are in view).

```forge
set hit_point to vector(2, 0, 3)
set scorch to create_entity("Scorch")
set scorch.position to hit_point
set decal to scorch.add_component("Decal")
set decal.texture to "Textures/Scorch.png"
set decal.size to vector(1.2, 0.5, 1.2)
```

In ForgeScript the `paint` phrase makes the entity and its decal in one line, on a position or on a `raycast` hit, facing the surface it hit:

```forge
set hit to raycast(muzzle.position, aim, 50)
if hit then
	set scorch to paint "Textures/Scorch.png" at hit sized 1.2
end
```

### `DirectionalLight`

Sun-like light shining along the entity's forward (-Z).

- `color`: vector.
- `intensity`: number.
- `cast_shadows`: yes/no.

### `Effect`

Plays a visual effect (.beffect, made in the editor's effect tab) at its entity: its layers (particles, trails, beams, effect shapes, lights, sounds and camera shakes) start and end at their times. It plays in the editor too. When an effect that doesn't loop has ended and its last particle has died, scripts get 'effect finished' with the entity.

- `effect`: text. The effect it plays (a .beffect asset path); changing it makes the new one's layers, ready to play.
- `play_on_start`: yes/no. Off: it waits until a script plays it.
- `looping`: yes/no. Plays again from the start each time it reaches its end.
- `playing`: yes/no, read-only. Whether it's playing now (false once it reached its end, while its last particles live on).
- `time`: number, read-only. Seconds into the effect.
- `length`: number, read-only. Its effect's length in seconds (0 before it's read).
- `play()`. Plays from the start: if it was playing, its layers start over and particles already sent are cleared.
- `stop(clear: yes/no = false)`. Every layer ends now (emitters stop sending; their particles live out their lives), or with clear=true everything goes at once.

### `EffectLayer`

One layer of an effect, on the entity that is the layer: when it starts and how long it lasts, how a light on it fades, and a camera shake at its start.

- `start`: number. Seconds into the effect it starts, from 0 to 600.
- `duration`: number. Seconds it lasts, from 0 to 600; 0 lasts to the effect's end.
- `fade`: value. A light's brightness over the layer as up to 8 [time, brightness] keys (time 0 at its start, 1 at its end; brightness multiplies the light's intensity), like [[0, 1], [1, 0]] to fade out. [] keeps it steady.
- `shake_strength`: number. A camera shake at its start, as strong as shake_camera's (0 to 10; 0 for none).
- `shake_length`: number. Seconds the shake lasts, from 0 to 10.
- `shake_radius`: number. Meters from the layer where the shake fades to nothing, for the camera that draws the game; 0 is felt everywhere.

```forge
# An explosion where the rocket hit, and a burning effect that follows the player
set rocket to find_entity("Rocket")
set player to find_entity("Player")
play_effect("Effects/Explosion.beffect", rocket.position)
play_effect_on(player, "Effects/OnFire.beffect")
```

```forge
when effect finished with who
	say "{who.name} is done"
end
```

### `EffectShape`

A glowing or textured surface for effects: shockwave rings, magic circles, shields, light pillars, portals. It plays a cycle that changes its size, color and dissolve, and can spin, scroll its texture, fade at its edges and rim, and dissolve away.

- `shape`: text. 'ring' (flat; an inner_radius of 0 makes a disc), 'cylinder', 'cone', 'sphere' or 'dome', around the entity's up.
- `radius`: number. Meters (a cylinder's and a cone's at the bottom).
- `inner_radius`: number. For 'ring': the hole's radius; 0 is a disc.
- `top_radius`: number. For 'cylinder': the radius at its top.
- `height`: number. For 'cylinder' and 'cone': meters tall, up from the entity.
- `arc`: number. Degrees drawn around its axis, centered on the entity's forward; below 360 it's a slice (a slash arc, a fan).
- `segments`: number. Pieces around a full turn: more is rounder.
- `playing`: yes/no. Its cycle, spin and scroll run; off, it holds where it is.
- `loop`: yes/no. Repeats its cycle; off, it plays once and hides at the end.
- `duration`: number. Seconds per cycle.
- `size_curve`: value. Size over a cycle as up to 8 [time, size] keys (0 at its start, 1 at its end; size multiplies the shape). [] is size 1.
- `color_gradient`: value. Color over a cycle as up to 8 [time, red, green, blue, alpha] keys, multiplying color. [] is white.
- `dissolve_curve`: value. Dissolve over a cycle as up to 8 [time, dissolve] keys (0 whole to 1 gone). [] keeps dissolve throughout.
- `spin_speed`: number. Degrees per second it turns around its axis.
- `color`: color or list of number. Color and alpha.
- `intensity`: number. Brightness, from 0 to 1000; above 1 it glows.
- `blend`: text. 'additive' adds light (energy, magic); 'alpha' covers what's behind (smoke, dark magic).
- `texture`: text. An image over the surface (an asset path); empty is plain color.
- `tiling`: vector. Copies of the texture around (x) and across (y).
- `scroll`: vector. Texture copies per second it scrolls around (x) and across (y).
- `edge_fade`: number. How much of each edge across the surface fades out softly (a ring's inside and outside, a pillar's bottom and top).
- `rim`: number. Fades the faces turned toward the camera, so a shield glows at its outline; higher is a thinner rim. 0 is off.
- `dissolve`: number. 0 whole to 1 gone, eaten away in a noisy pattern.
- `dissolve_edge_width`: number. How wide the glowing edge of the dissolve is.
- `dissolve_edge_color`: color or list of number. The dissolve edge's color (brightened by intensity).
- `dissolve_scale`: number. Dissolve blobs per meter.
- `distortion`: number. How much it bends what's behind it, like heat haze or a shockwave's ripple: 0 is off, 1 the strongest. With intensity 0 it's only the distortion.
- `distortion_scale`: number. Distortion waves per meter.
- `distortion_speed`: number. How fast the distortion's waves drift, in cycles per second.
- `play()`. Starts its cycle over, shown and playing.
- `stop()`. Hides it until play() is called.
- `time`: number, read-only. Seconds into its cycle.
- `finished`: yes/no, read-only. `true` once it has played through without looping, or was stopped: hidden until play().

```forge
set blast to create_entity("Shockwave")
set wave to blast.add_component("EffectShape")
set wave.radius to 4.0
set wave.inner_radius to 3.5
set wave.duration to 0.6
set wave.loop to false
set wave.size_curve to [[0.0, 0.05], [0.4, 0.8], [1.0, 1.0]]
set wave.color_gradient to [[0.0, 1.0, 1.0, 1.0, 1.0], [1.0, 1.0, 1.0, 1.0, 0.0]]
```

### `Entity`

A handle to an entity in a scene.

- `id`: number, read-only.
- `valid`: yes/no, read-only. `false` once the entity has been destroyed.
- `name`: text.
- `keep_across_scenes`: yes/no. The entity and its children stay when load_scene changes the scene, keeping their scripts, physics and sounds.
- `active`: yes/no. Off: the entity and everything under it are left out of the game: nothing of theirs draws, collides, sounds or updates, and their scripts hold until it's turned on again (a script that hasn't started yet starts then).
- `active_in_hierarchy`: yes/no, read-only. `false` when the entity or any parent is turned off (active is only the entity's own switch).
- `tags`: list of text, read-only. The labels the entity has ("enemy"), in the order they were added; find them with find_tagged.
- `add_tag(tag: text) -> yes/no`. Adds a tag, and returns false when the entity already had it. A tag is trimmed, 1 to 64 characters, and an entity has at most 32.
- `remove_tag(tag: text) -> yes/no`. Removes a tag, and returns false when the entity didn't have it.
- `has_tag(tag: text) -> yes/no`. `true` when the entity has the tag (letter case counts).
- `group`: Group or nothing. The Hierarchy group the entity is in, or nothing. A child is in its top-level ancestor's group; only a top-level entity can be moved to another.
- `is_in_group(name: text) -> yes/no`. `true` when the entity, or its top-level ancestor, is in the group with this name (any letter case).
- `transform`: Transform, read-only.
- `position`: vector. World-space position.
- `local_position`: vector.
- `rotation`: vector. Local rotation as Euler angles in degrees.
- `scale`: vector.
- `text`: text. Its Text component's text (a label, a button's caption, world text).
- `visible`: yes/no. Whether a UI entity (its UIRect, or its UICanvas) is shown; hiding it hides everything under it.
- `interactable`: yes/no. Whether the pointer and focus can reach a UI entity and everything under it.
- `value`: value. A toggle's on/off (true or false), a slider's value, a dropdown's selected option (from 1; 0 for none), or a text input's text; setting it raises no 'changed'.
- `focus() -> yes/no`. Gives a UI entity keyboard and gamepad focus; false when it can't take focus (not focusable, hidden, not interactable, or behind a modal canvas).
- `forward`: vector, read-only.
- `right`: vector, read-only.
- `up`: vector, read-only.
- `parent`: Entity or nothing.
- `children`: list of Entity, read-only.
- `find_child(name: text) -> Entity or nothing`. Finds a descendant by name.
- `has_component(component: text) -> yes/no`.
- `get_component(component: text) -> Component or nothing`. Returns the component or nothing, e.g. entity.get_component('RigidBody').
- `add_component(component: text) -> Component`. Adds the component (if missing) and returns it.
- `remove_component(component: text)`.
- `components`: list of text, read-only. Names of the components on this entity.
- `destroy()`. Destroys the entity (at the end of the frame during play).
- `look_at(target: vector, up: vector = vector(0, 1, 0))`. Rotates the entity so -Z faces the target.
- `translate(delta: vector)`.
- `rotate(degrees: vector)`. Rotates by Euler angles (degrees) in local space.

### `GIVolume`

Baked global illumination: a box of light probes that lights everything inside it with light bounced off the surfaces around. Bake it in the editor (Inspector > Bake GI); changes here take effect at the next bake.

- `size`: vector. Meters along the entity's axes, times its scale.
- `probe_spacing`: number. Meters between probes (kept from 0.1 to 100; at most 64 probes along each side).
- `bounces`: number. Times light bounces off surfaces (1 to 4).
- `intensity`: number. How strong its bounced light is (1 as baked); takes effect right away.
- `fade`: number. Meters outside the box over which its light blends into the sky's; takes effect right away.
- `is_baked`: yes/no, read-only. Whether the scene has baked probes for this volume.

### `Group`

A Hierarchy group: a named folder the scene's top-level entities are filed under (their children follow them). It never moves anything; find one with group(name).

- `id`: number, read-only.
- `valid`: yes/no, read-only. `false` once the group has been deleted.
- `name`: text. Trimmed, 1 to 64 characters, and not used by another group of the scene in any letter case.
- `note`: text. What the group is for, shown under its name in the Hierarchy (at most 200 characters).
- `icon`: text. The icon it shows: folder, mountain, anchor, rocket, lightbulb, layout, music, camera, box, user, users, flag, star, swords, trees or house.
- `color`: vector. Its icon's color, red, green and blue from 0 to 1.
- `hidden_in_editor`: yes/no. The editor's eye: its viewport doesn't draw the group's entities. The game always shows them.
- `locked_in_editor`: yes/no. The editor's lock: clicking in its viewport doesn't select the group's entities. The game is unaffected.
- `entities() -> list of Entity`. The top-level entities in the group, in Hierarchy order.
- `all_entities() -> list of Entity`. The top-level entities in the group and everything under them, parents before their children.
- `has_entity(entity: Entity) -> yes/no`. `true` when the entity, or its top-level ancestor, is in the group.
- `add_entity(entity: Entity) -> yes/no`. Moves a top-level entity into the group from any other, and returns false when it was already in it.
- `remove_entity(entity: Entity) -> yes/no`. Takes a top-level entity out of the group, into none; false when it wasn't in it.
- `delete()`. Removes the group; its entities stay where they are, in no group.

### `Joint`

Joins this entity's RigidBody to another entity's (connected_entity), or to the world. Made when play starts, from where the bodies are then: angles and slider positions count from there. Changes during play remake it from where they are now; a motor's target and the limits change in place.

- `type`: text. "Fixed", "Hinge" (turns about axis), "Ball" (turns any way), "Slider" (slides along axis), "Distance" (a rod), "Spring" or "Rope" (at most length apart).
- `anchor`: vector. The point it holds, turns or slides about, in this entity's local space.
- `axis`: vector. In local space: a Hinge's turning axis, a Slider's direction, a Ball's twist axis.
- `connected_anchor`: vector. Distance, Spring and Rope: the other end, in the connected entity's local space (the world's, with none).
- `collide_connected`: yes/no. Whether the two joined bodies still collide with each other.
- `use_limits`: yes/no. Hinge, Slider and Ball: keep it between min and max (or within swing and twist limits).
- `min_angle`: number. Hinge: degrees it may turn back from where it started.
- `max_angle`: number. Hinge: degrees it may turn forward from where it started.
- `min_position`: number. Slider: meters it may slide back from where it started.
- `max_position`: number. Slider: meters it may slide forward along axis.
- `swing_limit`: number. Ball: degrees the twist axis may lean from where it started.
- `twist_limit`: number. Ball: degrees it may turn about the twist axis, either way.
- `auto_length`: yes/no. Distance, Spring and Rope: length is the anchors' distance when it's made.
- `length`: number. Distance, Spring and Rope: meters apart (Rope: at most).
- `spring_frequency`: number. Spring: how fast it springs back, in hertz.
- `spring_damping`: number. Spring: 0 bounces on, 1 settles without bouncing.
- `motor`: text. Hinge and Slider: "Off", "Velocity" (drives at motor_target degrees or meters a second) or "Position" (drives to motor_target).
- `motor_target`: number. Degrees or meters (a second, for Velocity), as motor says.
- `motor_max_force`: number. Newton-meters (Hinge) or newtons (Slider) the motor may use.
- `break_force`: number. Newtons that break the joint; 0: never.
- `break_torque`: number. Newton-meters that break the joint; 0: never.
- `broken`: yes/no, read-only. Whether it broke during this play.
- `angle`: number, read-only. Hinge: degrees it has turned from where it started (play mode).
- `position`: number, read-only. Slider: meters it has slid from where it started (play mode).
- `connected_entity`: Entity or nothing. The entity whose RigidBody it joins, or nothing for the world.

### `Material`

PBR material that can be assigned to a MeshRenderer.

Made with `Material(name: text = "Material", color: color or list of number or nothing = nothing, metallic: number = 0, roughness: number = 0.5)`.

- `Material.load(path: text) -> Material`. Loads a .bmat material from the project.
- `path`: text, read-only.
- `name`: text.
- `color`: color or list of number.
- `metallic`: number.
- `roughness`: number.
- `emissive`: vector.
- `emissive_intensity`: number.
- `alpha_mode`: text. "Opaque", "Mask" (see-through where alpha is under alpha_cutoff) or "Blend" (see-through by alpha).
- `double_sided`: yes/no.
- `unlit`: yes/no. Shown as its albedo (and emissive) with no lights, shade or shadows on it, for flat-shaded art and sprites. It still casts shadows.
- `cull_margin`: number. How far, in meters, its custom shader's vertex() may move the mesh's points: culling gives the mesh that much more room.
- `texture_filter`: text. How its textures are read between pixels: "Linear" (smooth) or "Nearest" (pixelated, for pixel art and palettes).
- `wrap_u`: text. What its textures do past their left and right edges: "Repeat", "Clamp" or "Mirror".
- `wrap_v`: text. What its textures do past their top and bottom edges: "Repeat", "Clamp" or "Mirror".
- `normal_strength`: number.
- `alpha_cutoff`: number.
- `uv_tiling`: vector.
- `uv_offset`: vector.
- `albedo_map`: text. Albedo (base color) texture path, or nothing.
- `normal_map`: text. Tangent-space normal map path, or nothing.
- `roughness_map`: text. Grayscale roughness texture path (as downloaded texture sets have it), or nothing.
- `metallic_map`: text. Grayscale metallic texture path, or nothing.
- `metallic_roughness_map`: text. glTF metallic (B) / roughness (G) texture path, or nothing.
- `occlusion_map`: text. Ambient occlusion (R) texture path, or nothing.
- `emissive_map`: text. Emissive texture path, or nothing.
- `albedo_uv_map`: number. The UV map (0 to 7) the albedo texture reads; a map the mesh doesn't have reads map 0.
- `normal_uv_map`: number. The UV map (0 to 7) the normal map reads.
- `roughness_uv_map`: number. The UV map (0 to 7) the roughness texture reads.
- `metallic_uv_map`: number. The UV map (0 to 7) the metallic texture reads.
- `metallic_roughness_uv_map`: number. The UV map (0 to 7) the metallic/roughness texture reads.
- `occlusion_uv_map`: number. The UV map (0 to 7) the occlusion texture reads.
- `emissive_uv_map`: number. The UV map (0 to 7) the emissive texture reads.
- `shader`: text. The custom surface shader (.bshader) the material draws with, or "" for none; see docs/Shaders.md.
- `shader_parameters`: list of text, read-only. The names of the shader's settings (its uniforms), in the file's order.
- `shader_errors`: list of text, read-only. Why the shader isn't used, as 'file:line: message' (empty when it compiled).
- `set_shader_parameter(name: text, value: value)`. Sets one of the shader's settings for this material: a number, true or false, a vector, Vec4 or Color, or a texture's path.
- `get_shader_parameter(name: text) -> value`. One of the shader's settings as this material has it, or the shader's default.
- `save(path: text)`. Writes the material to a .bmat file in the project.

### `Mesh`

A mesh a script builds from points and triangles, and may change every frame. Give its path to a Mesh Renderer's mesh_path (with a Mesh Collider on a static body, it collides as it is each frame), Mesh Instances or a Path Spawner. Points are in the entity's own space; changes show from the next frame.

Made with `Mesh(name: text)`.

- `Mesh.find(name: text) -> Mesh or nothing`. The mesh a script made with this name (or path), or nothing.
- `name`: text, read-only.
- `path`: text, read-only. "Runtime/Meshes/<name>.glb": give it wherever a mesh path goes.
- `point_count`: number, read-only.
- `triangle_count`: number, read-only.
- `build(points: list of vector, triangles: list of number, normals: list of vector = [], uvs: list of vector = [], colors: list of color or list of number = [])`. Builds it anew. triangles lists three point numbers (from 1) per triangle, counter-clockwise seen from its front. With no normals they're worked out from the triangles, smooth where triangles share a point, and again whenever the points move; uvs are each point's texture position (x and y; z is ignored), 0 when left out; colors, one per point, multiply the material's color (none when left out).
- `points`: list of vector. Where its points are. Setting it moves them (as many as before; the triangles stay), as often as every frame.
- `normals`: list of vector. The way each point's surface faces. Setting them stops working them out until the next build().
- `uvs`: list of vector. Each point's texture position (x and y; z is ignored).
- `colors`: list of color or list of number. Each point's color, which multiplies the material's color; an empty list for none (white).
- `triangles`: list of number, read-only. Three point numbers per triangle, as build() was given them.
- `save(path: text)`. Writes it to a .glb model in the project ("Models/Rock.glb"), which can be used like any model from then on.
- `remove()`. Forgets it, so its name can be used again. What already shows it keeps its last shape.

### `MeshCollider`

Static triangle-mesh collider built from the MeshRenderer.

- `use_mesh_renderer`: yes/no.

### `MeshInstances`

Draws many copies of one mesh from one entity (props, trees, a city's buildings), each placed relative to the entity. Copies share the mesh and material and draw in instanced batches; they have no colliders and are picked as the entity.

- `mesh`: text.
- `material`: text. Material path (.bmat or runtime material) for every copy; nothing uses the mesh's own materials.
- `cast_shadows`: yes/no.
- `visible`: yes/no.
- `instance_count`: number, read-only. How many copies it draws.
- `add_instance(position: vector, rotation: vector = vector(0, 0, 0), scale: vector = vector(1, 1, 1)) -> number`. Adds a copy at a position relative to the entity, turned by 'rotation' (degrees) and scaled; returns its number (the first is 1).
- `set_instance(index: number, position: vector, rotation: vector = vector(0, 0, 0), scale: vector = vector(1, 1, 1))`. Places copy 'index' again: position, rotation (degrees) and scale.
- `instance_position(index: number) -> vector`. Copy 'index''s position, relative to the entity.
- `instance_rotation(index: number) -> vector`. Copy 'index''s rotation in degrees.
- `instance_scale(index: number) -> vector`. Copy 'index''s scale.
- `remove_instance(index: number)`. Removes copy 'index'; the copies after it move down one.
- `clear_instances()`. Removes every copy.

```forge
set trees to my get_component("MeshInstances")
for x from 0 to 99 do
	for z from 0 to 99 do
		trees.add_instance(vector(x * 4.0, 0.0, z * 4.0), vector(0.0, (x * 37 + z * 11) % 360, 0.0))
	end
end
```

### `MeshRenderer`

Draws a mesh (glTF file or Builtin/Cube, Sphere, Plane, Capsule, Cylinder, Cone, Quad).

- `mesh`: text.
- `material`: text. Material path (.bmat or runtime material); nothing uses the mesh's own materials.
- `color`: color or list of number. This entity's color (still multiplied by textures); other entities with the same mesh or material keep theirs. Saved with the scene. With a material set, it colors that material; without one, every material of the mesh (set_material_color colors one).
- `material_names`: list of text, read-only. The names of the mesh's own materials, for set_material_color.
- `set_material_color(material: text, color: color or list of number or nothing)`. Colors one of the mesh's own materials (by name, see material_names) for this entity only: the mesh's other materials, and other entities with the mesh, keep theirs. Saved with the scene. nothing gives it back the mesh's color. Unused while material is set.
- `material_color(material: text) -> color or list of number`. The color one of the mesh's own materials has on this entity: its set_material_color color, or the mesh's.
- `part_names`: list of text, read-only. The names of the mesh's pieces (its glTF nodes: "Sword", "Helmet"), for hide_part.
- `hide_part(part: text)`. Stops drawing one piece of the mesh (by name, see part_names) on this entity only; other entities with the mesh still draw it. Saved with the scene.
- `show_part(part: text)`. Draws a piece hide_part hid again.
- `is_part_visible(part: text) -> yes/no`. Whether one piece of the mesh is drawn on this entity (visible can still hide the whole mesh).
- `cast_shadows`: yes/no.
- `visible`: yes/no.

```forge
set skin to [0.45, 0.7, 0.35, 1.0]
my get_component("MeshRenderer").set_material_color("Skin", skin)
```

```forge
set sheath to my get_component("MeshRenderer")
sheath.hide_part("Sword")
```

### `NavAgent`

Walks the entity over the scene's navmesh, steering around walls and other agents. It moves the transform, so the entity has no rigid body or a kinematic one.

- `speed`: number. Top speed in meters per second, from 0 to 100.
- `acceleration`: number. How fast it speeds up and slows down, in meters per second per second, from 0.1 to 1000.
- `radius`: number. Meters it keeps from other agents, from 0.05 to 5.
- `height`: number. Meters, from 0.1 to 20.
- `base_offset`: number. How far the entity's origin is above the ground, in meters (half a capsule's height, say), from -20 to 20.
- `stopping_distance`: number. It arrives this close to its destination, in meters, from 0.01 to 100.
- `turn_speed`: number. Degrees per second it turns to face where it walks, from 0 (it doesn't turn) to 10000.
- `avoid_others`: yes/no. Steers around other agents.
- `velocity`: vector, read-only. How fast and which way it's walking, in meters per second; zero while it stands or the game isn't running.
- `destination`: vector or nothing, read-only. Where it's walking (the navmesh spot set_destination found), or nothing while it stands.
- `moving`: yes/no, read-only. `true` from set_destination until it arrives or is stopped.
- `set_destination(point: vector) -> yes/no`. Walks to the point (the nearest spot on the navmesh within 2 meters of it). It sends 'destination reached' when it gets there, or when it can't and stops as close as it could. false, and nothing changes, when no agent can stand near the point.
- `stop()`. Stops walking: it slows to a stop where it is, and sends no 'destination reached'.

```forge
set agent to nothing
set posts to []

when created
	set agent to my get_component("NavAgent")
	set posts to [find_entity("Gate").position, find_entity("Tower").position]
	agent.set_destination(posts[1])
end

when destination reached with who, reached
	if who is self then
		reverse posts
		agent.set_destination(posts[1])
	end
end
```

Or with the phrases:

```forge
when created
	walk self to find_entity("Gate").position
end

when destination reached with who, reached
	if who is self then walk self to find_entity("Tower").position end
end
```

### `NavLink`

A jump, drop or ladder NavAgents may take between two places on the navmesh that aren't walkably connected. It starts at the entity's position and ends at 'end'; both ends go on the ground, within half a meter (past the agents' radius) of the navmesh. It's baked into the navmesh, so a change shows after the next bake_navigation.

- `end`: vector. Where it ends, in the entity's own space (moving and turning with it), at most 32 meters away.
- `two_way`: yes/no. Agents also cross from its end back to its start.
- `kind`: text. "Jump": agents cross in an arc through the air. "Climb": straight up or down at the lower end (a ladder), then across.

### `ParticleEmitter`

Sends out particles (fire, sparks, smoke, dust) in a cone around the entity's local +Y: camera-facing pictures, or 3D models that tumble, collide and land (look 'mesh': rock chunks, splinters; scripts hear 'debris landed'). It plays in the editor too, so the effect shows while you edit.

- `play_on_start`: yes/no. Starts playing by itself when the game starts.
- `looping`: yes/no. Starts a new cycle when one ends; otherwise it stops after one.
- `duration`: number. Seconds one cycle lasts, from 0.05 to 3600.
- `rate`: number. Particles per second while playing, from 0 to 10000 (1000000 on the GPU).
- `burst`: number. Particles sent at once when each cycle starts, from 0 to 10000 (1000000 on the GPU).
- `max_particles`: number. The most alive at once, from 0 to 10000 (1000000 on the GPU); past it no more are born.
- `simulate_on_gpu`: yes/no. The GPU moves and draws the particles: up to 1000000 alive. particle_count is then a few frames late.
- `lifetime`: number. Seconds each particle lives, from 0.01 to 600.
- `lifetime_variation`: number. How much lifetimes vary, from 0 (all the same) to 1 (anywhere from none to double).
- `speed`: number. Meters per second particles leave at, from 0 to 1000.
- `speed_variation`: number. How much speeds vary, from 0 to 1, like lifetime_variation.
- `spread_angle`: number. Degrees from the entity's +Y they may leave at: 0 a straight line, 180 every way.
- `shape`: text. Where particles are born: 'point' (the entity), 'sphere', 'box', 'ring' (a circle around +Y) or 'line' (along X).
- `shape_size`: vector. A sphere's or ring's radius (x), a line's length (x) or a box's half size, in meters.
- `outward`: yes/no. Particles leave away from the center (bursts, rings that expand) instead of up +Y; spread_angle tilts them.
- `gravity_scale`: number. How much the scene's gravity pulls them: 0 none, 1 full, below 0 they rise.
- `drag`: number. Air resistance, from 0 to 100: how quickly they slow down.
- `noise_strength`: number. A swirling push, in m/s² (wisps, embers, curling smoke); 0 is none.
- `noise_frequency`: number. How tight the swirls are: swirls per meter, from 0 to 100.
- `noise_speed`: number. How fast the swirls change, from 0 (still) to 100.
- `start_size`: number. Meters across when born.
- `end_size`: number. Meters across when it dies.
- `size_curve`: value. Size over life as up to 8 [time, size] keys (time 0 born to 1 dies; size multiplies start_size), straight between keys, like [[0, 0], [0.2, 1], [1, 0]] to grow then shrink. [] goes from start_size to end_size.
- `start_color`: color or list of number. Color and alpha when born (each 0 to 1).
- `end_color`: color or list of number. Color and alpha when it dies; set alpha to 0 to fade out.
- `color_gradient`: value. Color over life as up to 8 [time, red, green, blue, alpha] keys (each 0 to 1), like [[0, 1, 1, 1, 1], [0.3, 0.3, 0.6, 1, 1], [1, 0, 0, 1, 0]] for a white flash fading to blue. [] goes from start_color to end_color.
- `intensity`: number. Brightness, from 0 to 1000; above 1 they glow.
- `blend`: text. 'additive' adds light (fire, sparks); 'alpha' covers what's behind (smoke, dust).
- `texture`: text. The image each particle shows (an asset path); empty for a soft round dot.
- `draw_shader`: text. The particle_draw shader (.bshader) each particle draws with, or "" for the built-in look; see docs/Shaders.md.
- `draw_shader_parameters`: list of text, read-only. The names of the shader's settings (its uniforms), in the file's order.
- `draw_shader_errors`: list of text, read-only. Why the shader isn't used, as 'file:line: message' (empty when it compiled).
- `set_draw_shader_parameter(name: text, value: value)`. Sets one of the shader's settings: a number, true or false, a vector, Vec4 or Color, or a texture's path.
- `get_draw_shader_parameter(name: text) -> value`. One of the shader's settings, or the shader's default.
- `motion_shader`: text. The particles shader (.bshader) whose start() and process() move the particles, or "" for none; GPU particles only (simulate_on_gpu); see docs/Shaders.md.
- `motion_shader_parameters`: list of text, read-only. The names of the motion shader's settings (its uniforms), in the file's order.
- `motion_shader_errors`: list of text, read-only. Why the motion shader isn't used, as 'file:line: message' (empty when it compiled).
- `set_motion_shader_parameter(name: text, value: value)`. Sets one of the motion shader's settings: a number, true or false, a vector, Vec4 or Color, or a texture's path.
- `get_motion_shader_parameter(name: text) -> value`. One of the motion shader's settings, or the shader's default.
- `flipbook_columns`: number. A flipbook texture's columns of frames, from 1 to 16 (frames go left to right, then top to bottom).
- `flipbook_rows`: number. A flipbook texture's rows of frames, from 1 to 16.
- `flipbook_fps`: number. Flipbook frames per second, from 0 to 240; 0 plays the whole sheet once over each particle's life.
- `flipbook_random_start`: yes/no. Each particle starts on a random frame.
- `facing`: text. 'camera' faces the camera; 'stretched' stretches along the way each moves (streaks, rain); 'flat' lies across the entity's +Y (ground rings, shockwaves).
- `stretch_amount`: number. For 'stretched': seconds of motion its length shows (length = speed × this + size), from 0 to 10.
- `start_rotation`: number. Degrees each particle is turned when born.
- `rotation_variation`: number. Degrees the start rotation varies either way, from 0 to 180 (180: any angle).
- `spin_speed`: number. Degrees per second each particle turns (below 0 the other way).
- `spin_variation`: number. Degrees per second the spin varies either way.
- `world_space`: yes/no. Born particles stay where they are when the entity moves; off, they move with it.
- `look`: text. 'sprite' draws flat pictures (fire, smoke, sparks); 'mesh' draws 3D models that tumble (rock chunks, splinters, shell casings), on the CPU, with size scaling each model (1 is its own size).
- `meshes`: list of text. For look 'mesh': the models (asset paths) each particle is one of, picked at random.
- `mesh_parts`: yes/no. For look 'mesh': the first model's parts fly apart instead, one particle each, starting where each part is in the model (break a crate into its boards: burst = its number of parts).
- `mesh_material`: text. A material (.bmat) for every model; empty for the models' own.
- `collision`: text. For look 'mesh', while the game plays: 'none' passes through everything; 'light' bounces chunks off colliders and lets them come to rest, pushing nothing (hundreds at once); 'full' makes each a rigid body that piles up and pushes things (up to 200). Colliding chunks stay in world space.
- `bounce`: number. How much speed a chunk keeps bouncing off something, from 0 to 1.
- `friction`: number. How much a chunk slows sliding along something, from 0 to 1.
- `min_impact_speed`: number. Meters per second: a chunk's first hit at least this hard is its landing, with dust, a sound and the 'debris landed' event.
- `dust`: yes/no. A puff of dust where each chunk lands.
- `dust_color`: color or list of number. The dust's color and alpha (each 0 to 1).
- `dust_size`: number. Meters across a puff of dust grows to.
- `landing_sound`: text. A sound (asset path) played where each chunk lands, on the Effects bus; empty for none.
- `landing_volume`: number. The landing sound's volume, from 0 to 4 (1 as recorded).
- `landing_pitch_variation`: number. How much each landing's pitch varies either way, from 0 to 1 (0.15: up to 15 percent higher or lower).
- `play()`. Starts a cycle (sending its burst), whether or not it was playing.
- `stop(clear: yes/no = false)`. Stops sending particles. The live ones live out their lives, unless 'clear' removes them now.
- `emit(count: number)`. Sends 'count' particles at once (up to 10000, or 1000000 on the GPU), playing or not.
- `is_playing`: yes/no, read-only. Whether it's sending particles.
- `particle_count`: number, read-only. How many are alive now (on the GPU, as it reported a few frames ago).

```forge
set sparks to self.add_component("ParticleEmitter")
set sparks.play_on_start to false
set sparks.rate to 0.0
set sparks.burst to 40
set sparks.speed to 6.0
set sparks.spread_angle to 180.0
set sparks.start_color to [1.0, 0.7, 0.2, 1.0]
set sparks.end_color to [1.0, 0.2, 0.0, 0.0]
set sparks.intensity to 4.0
set sparks.gravity_scale to 1.0
sparks.play()   # A burst of sparks every time it's called

# A shockwave: a flat ring that bursts outward, flashing white then fading to blue
set ring to create_entity("Shockwave", parent: self)
set wave to ring.add_component("ParticleEmitter")
set wave.shape to "ring"
set wave.outward to true
set wave.spread_angle to 90.0
set wave.facing to "flat"
set wave.burst to 24
set wave.rate to 0.0
set wave.speed to 4.0
set wave.start_size to 0.6
set wave.size_curve to [[0.0, 0.3], [0.2, 1.0], [1.0, 1.6]]
set wave.color_gradient to [[0.0, 1.0, 1.0, 1.0, 1.0], [0.3, 0.4, 0.6, 1.0, 0.8], [1.0, 0.2, 0.3, 1.0, 0.0]]
```

```forge
# A boulder shatters into rock chunks that bounce, settle and puff dust
set boulder to find_entity("Boulder")
set rocks to boulder.add_component("ParticleEmitter")
set rocks.play_on_start to false
set rocks.looping to false
set rocks.rate to 0.0
set rocks.burst to 30
set rocks.look to "mesh"
set rocks.meshes to ["Models/RockChunkA.glb", "Models/RockChunkB.glb"]
set rocks.speed to 5.0
set rocks.spread_angle to 70.0
set rocks.spin_speed to 360.0
set rocks.lifetime to 8.0
set rocks.gravity_scale to 1.0   # Emitters start with none (fire and smoke rise)
set rocks.collision to "light"
set rocks.dust to true
set rocks.landing_sound to "Audio/RockHit.wav"
rocks.play()
```

```forge
when debris landed with emitter, where, speed
	if speed > 8 then shake the camera by 0.2 over 0.3 seconds end
end
```

### `Path`

A curve through points that entities follow and meshes are laid along: patrol routes, rails, roads, camera tracks. Positions given and returned here are in world space; the points stay with the entity when it moves.

- `point_count`: number, read-only. How many points it has.
- `closed`: yes/no. `true` when the last point joins back to the first, making a loop.
- `length`: number, read-only. Meters along the whole curve, in the world.
- `point(index: number) -> vector`. Where point 'index' is (1 is the first).
- `set_point(index: number, position: vector)`. Moves point 'index' to a position.
- `add_point(position: vector, index: number = 0) -> number`. Adds a point at a position, at the end or before point 'index', and returns its number (the first is 1).
- `remove_point(index: number)`. Removes point 'index'.
- `point_at(distance: number) -> vector`. The position 'distance' meters along it from the first point (a closed path wraps round; an open one stops at its ends).
- `direction_at(distance: number) -> vector`. The way it runs 'distance' meters along it, a direction of length 1.
- `nearest_distance(position: vector) -> number`. How far along it the point of the path nearest a position is, in meters.

### `PathFollower`

Moves its entity along a Path during play: moving platforms, patrols, rails, camera tracks. Scripts hear 'path ended' when it reaches an end.

- `speed`: number. Meters a second along the path; below 0 it goes backward.
- `end_mode`: text. At an end: 'loop' starts again from the other end, 'ping_pong' turns back, 'stop' stays there and stops playing.
- `facing`: text. 'forward_3d' points its forward (-Z) along the path; 'forward_2d' turns it around Z so its right (+X) does; 'none' leaves it turned as it is.
- `start_distance`: number. Meters along the path where it starts.
- `playing`: yes/no. `false` while it stays where it is.
- `distance`: number. Meters along the path it is now; setting it moves the entity there at once.
- `play()`. Starts it moving (again, after it stopped at an end).
- `stop()`. Stops it where it is.
- `path`: Entity or nothing. The entity with the Path it follows, or nothing.

```forge
set cart to find_entity("Cart")
set rider to cart.get_component("PathFollower")
set rider.path to find_entity("Mine Track")
set rider.speed to 6
set rider.end_mode to "ping_pong"

when path ended with who, track
	if who is cart then play_sound("Sounds/Bump.wav") end
end
```

### `PathMesh`

A mesh made from the Path on the same entity: a cross-section swept along it (roads, rivers, pipes, curbs) or a model bent along it (road pieces, rails, fences). It's built again whenever the path or these settings change, and with collider on it collides as a static body.

- `mode`: text. 'extrude' sweeps shape along the path; 'bend' repeats mesh along it.
- `shape`: text. For 'extrude': 'strip' (flat, width across), 'tube' (radius, sides), 'channel' (width, sides depth high) or 'custom' (custom_shape).
- `width`: number. Strip and channel: meters across.
- `depth`: number. Channel: meters its sides rise.
- `radius`: number. Tube: meters from its middle to its surface.
- `sides`: number. Tube: how many flat sides go round it, from 3 to 128.
- `custom_shape`: list of vector. For 'custom': points across (x, + to the right of the path) and up (y), joined in order; z is ignored. Going left to right, each piece faces up.
- `offset`: vector. The cross-section moved across (x) and up (y) from the path, in meters; z is ignored.
- `spacing`: number. For 'extrude': the most meters between cross-sections; smaller is smoother.
- `mesh`: text. For 'bend': the model (an asset path), its forward (-Z) along the path.
- `material`: text. A material (an asset path); empty uses the default, or the model's own.
- `tile_length`: number. For 'extrude': meters along the path one copy of the texture covers.
- `cast_shadows`: yes/no.
- `visible`: yes/no.
- `collider`: yes/no. `true`: it collides as a static body, without a RigidBody.
- `vertex_count`: number, read-only. How many vertices its mesh has now (0 when there's nothing to build); a change shows after the next frame.

### `PathSpawner`

Places copies of a model or prefab along the Path on the same entity, every spacing meters, kept in step with the path: fence posts, trees, lamps, crates. The copies are made again whenever the path or these settings change; they aren't saved.

- `item`: text. 'model' draws mesh at every place (fast, nothing else); 'prefab' places a copy of prefab there, with its colliders, lights and scripts.
- `mesh`: text. For 'model': the model (an asset path or a built-in shape).
- `material`: text. For 'model': a material; empty uses the model's own.
- `prefab`: text. For 'prefab': the prefab (an asset path).
- `spacing`: number. Meters along the path between copies.
- `start_offset`: number. Meters along the path to the first copy.
- `side`: text. 'center' on the path, 'left' or 'right' side_distance off it, 'both' a copy on each side.
- `side_distance`: number. Meters across the path for 'left', 'right' and 'both'.
- `face_path`: yes/no. `true`: each copy's forward (-Z) points along the path; false: they keep the path entity's turn.
- `rotation_jitter`: number. Degrees each copy may turn either way about its up, at random.
- `scale_jitter`: number. How much bigger or smaller each copy may be at random, as a fraction (0.2: from 0.8 to 1.2 times).
- `position_jitter`: number. Meters each copy may move either way across the path, at random.
- `seed`: number. The jitter's seed: the same seed always places the same way.
- `cast_shadows`: yes/no. For 'model'.
- `visible`: yes/no. For 'model'.
- `count`: number, read-only. How many copies it has placed now; a change shows after the next frame.
- `copies`: list of Entity, read-only. For 'prefab': the entities it placed, in order along the path (they're replaced when the path or settings change).

### `PointLight`

- `color`: vector.
- `intensity`: number.
- `range`: number.

### `Ragdoll`

Physics moves a rigged model's skeleton: each part is a body joined to the one above it, other bones following. Needs a skinned MeshRenderer and an Animator. Turned on (active, in the game) it starts from the pose shown, moving as it was; turned off it blends back to the animation over blend_time. The entity itself stays where it is.

- `active`: yes/no. Physics moves the skeleton (in the game); off blends back to the animation.
- `is_ragdoll`: yes/no, read-only. Whether its bodies are in the physics world now.
- `mass`: number. Kilograms, shared by the parts (when it's next made).
- `blend_time`: number. Seconds back to the animation when it's turned off.
- `friction`: number. The parts' friction (when it's next made).
- `linear_damping`: number. How fast the parts' movement dies down (when it's next made).
- `angular_damping`: number. How fast the parts' turning dies down (when it's next made).
- `bodies_collide`: yes/no. Whether the parts collide with the entity's own RigidBody (when it's next made).
- `parts`: value, read-only. The bones that have a body, in order.
- `create_from_skeleton() -> number`. Sets the parts up for the model's skeleton (a humanoid by its bones' names, or its longest bones) and returns how many there are.
- `add_impulse(impulse: vector, bone: text = "")`. Pushes it (newton-seconds): the part on 'bone', or with none the whole body.

### `RaycastHit`

- `entity`: Entity or nothing, read-only.
- `point`: vector, read-only.
- `normal`: vector, read-only.
- `distance`: number, read-only.

### `ReflectionProbe`

A box whose surfaces reflect what was seen from its middle when baked, in place of the sky: a room's shiny floor shows the room. Baked in the editor with the GI Volumes (Inspector > Bake GI); size and box projection take effect at the next bake.

- `size`: vector. Meters along the entity's axes, times its scale.
- `box_projection`: yes/no. Reflections line up with the box's walls, as in a room (true), or are drawn as if far away (false); takes effect right away.
- `intensity`: number. How bright its reflections are (1 as baked); takes effect right away.
- `fade`: number. Meters outside the box over which its reflections blend into the ones around; takes effect right away.
- `is_baked`: yes/no, read-only. Whether the scene has a baked view for this probe.

### `RigidBody`

Physics body. Needs a collider component on the same entity.

- `type`: text. "Static" (never moves), "Dynamic" (moved by physics) or "Kinematic" (moved by scripts, pushes dynamic bodies); set before play.
- `mass`: number.
- `friction`: number.
- `restitution`: number.
- `linear_damping`: number.
- `angular_damping`: number.
- `gravity_scale`: number.
- `is_trigger`: yes/no.
- `lock_rotation_x`: yes/no.
- `lock_rotation_y`: yes/no.
- `lock_rotation_z`: yes/no.
- `continuous`: yes/no. Continuous collision detection for fast bodies (set before play).
- `velocity`: vector. Linear velocity (play mode).
- `angular_velocity`: vector.
- `add_force(force: vector)`.
- `add_impulse(impulse: vector)`.
- `add_torque(torque: vector)`.
- `teleport(position: vector)`.

### `RigidBody2D`

2D physics body (Box2D): moves its entity on X and Y and turns it around Z. Needs a 2D collider on the same entity; 2D and 3D bodies don't touch. Gravity is the scene's gravity on X and Y.

- `type`: text. "Static" (never moves), "Dynamic" (moved by physics) or "Kinematic" (moved by scripts, pushes dynamic bodies); set before play.
- `mass`: number. Kilograms (set before play).
- `friction`: number. 0 slides like ice; about 0.6 grips.
- `restitution`: number. Bounciness: 0 stops dead, 1 bounces back as fast.
- `linear_damping`: number. Slows its movement, like air.
- `angular_damping`: number. Slows its turning.
- `gravity_scale`: number. 1 falls normally, 0 floats, below 0 falls up.
- `is_trigger`: yes/no. Detects overlaps (trigger enter and exit) without colliding (set before play).
- `fixed_rotation`: yes/no. Never turns, like a platformer's character (set before play).
- `continuous`: yes/no. For fast, small bodies that could pass through thin ones (set before play).
- `one_way`: yes/no. Its colliders (or tiles) are one-way platforms: bodies land on top (its up, +y) and pass through from below and the sides.
- `velocity`: vector. Units per second on x and y (play mode).
- `angular_velocity`: number. Degrees per second around Z, counterclockwise (play mode).
- `add_force(force: vector)`. Pushes it (x and y) for this step: call it every fixed update for a steady push.
- `add_impulse(impulse: vector)`. A sudden push (x and y), like a jump.
- `drop_through(seconds: number = 0.25)`. Passes through one-way platforms (both ways) for 'seconds', to drop down from one; 0 ends it (play mode).
- `dropping_through`: yes/no, read-only. Whether drop_through is still letting it pass through one-way platforms.
- `add_torque(torque: number)`. Turns it (counterclockwise above 0) for this step.
- `teleport(position: vector)`. Puts it at 'position' at once.

### `ScreenEffects`

On a camera: full-screen effects that run in order over what it draws, each a screen shader (.bshader with shader_type screen) and its settings; see docs/Shaders.md. The first effect is 1.

- `effect_count`: number, read-only. How many effects it has, on or off.
- `add_effect(shader: text = "") -> number`. Adds an effect at the end, running after the others, with a screen shader's path (or "" to set it later); gives back its number.
- `remove_effect(index: number)`. Removes the effect with that number; the ones after it move up.
- `move_effect(index: number, to: number)`. Moves an effect to another number in the order, the others making room.
- `get_effect_shader(index: number) -> text`. The screen shader's path of that effect, or "" for none.
- `set_effect_shader(index: number, shader: text)`. Sets that effect's screen shader by its path ("" for none).
- `is_effect_enabled(index: number) -> yes/no`. Whether that effect runs.
- `set_effect_enabled(index: number, enabled: yes/no)`. Turns that effect on or off, keeping its shader and settings.
- `set_effect_parameter(index: number, name: text, value: value)`. Sets one of that effect's shader settings: a number, true or false, a vector, Vec4 or Color, or a texture's path.
- `get_effect_parameter(index: number, name: text) -> value`. One of that effect's shader settings, or the shader's default.
- `effect_errors(index: number) -> list of text`. Why that effect's shader isn't used, as 'file:line: message' (empty when it is).

```forge
set camera to find_entity("Camera").add_component("ScreenEffects")
set hurt to camera.add_effect("Shaders/Vignette.bshader")
camera.set_effect_parameter(hurt, "tint", vector(0.6, 0.0, 0.0))
camera.set_effect_parameter(hurt, "strength", 0.8)
```

### `ScriptComponent`

Attaches a script to the entity.

- `path`: text.
- `class_name`: text.
- `run_while_paused`: yes/no. Keeps updating while the game is paused (pause menus); its delta time is the real frame time then.

### `SkyLight`

Environment lighting: an HDRI (.hdr) or the procedural sky.

- `environment`: text.
- `intensity`: number.
- `rotation`: number. Degrees.
- `skybox_blur`: number.

### `SphereCollider`

- `radius`: number.
- `offset`: vector.

### `SpotLight`

Cone light shining along the entity's forward (-Z).

- `color`: vector.
- `intensity`: number.
- `range`: number.
- `inner_angle`: number. Degrees.
- `outer_angle`: number. Degrees.

### `SpriteAnimator`

Plays the clips of a sprite frames set (.bspriteframes) on the entity's SpriteRenderer, which then draws the clip's frame instead of its own texture and region. Clips that don't loop send 'animation finished' at their end.

- `frames`: text. The sprite frames set its clips come from (a .bspriteframes asset path); changing it starts its start clip again.
- `start_clip`: text. The clip played (or shown) when the game starts; empty plays the set's first.
- `start_frame`: number. The frame the start clip starts on (the first is 1), and the one the editor shows.
- `play_on_start`: yes/no. Off: it shows the start frame, still, until a script plays a clip.
- `speed`: number. Times as fast, from -10 to 10; negative plays backward.
- `clip`: text, read-only. The clip shown, or "" for none (the sprite shows its own texture).
- `frame`: number. The frame of the clip shown, from 1; set it to jump to a frame (only while the game is playing).
- `frame_count`: number, read-only. The frames in the clip shown (0 for none).
- `playing`: yes/no, read-only. `true` while the clip moves: not stopped, paused or at the end of a clip that doesn't loop.
- `looping`: yes/no, read-only. Whether the clip shown loops (each clip's own setting, in its sprite frames).
- `length`: number, read-only. The clip's length in seconds at speed 1 (0 for none).
- `clips`: list of text, read-only. The set's clip names, in its order.
- `events(clip: text = "") -> value`. A clip's frame events as [frame, name] pairs, frames counted from 1 ("" for the clip on show). Each is sent to scripts as an event of its name, with the entity and the clip, when its frame starts to show; they are set in the Sprite Frames editor.
- `play(clip: text)`. Plays a clip from its first frame (its last when speed is negative). Asking for the clip that's already playing changes nothing (and resumes it if paused), so it's safe every frame; one that ended or was stopped starts over. Only while the game is playing.
- `stop()`. Stops the clip on the frame it shows; playing it again starts it over.
- `pause()`. Holds the frame; resume (or play the same clip) goes on.
- `resume()`. Lets a paused clip go on (a stopped or ended one stays).

```forge
when update with delta
	set animator to my get_component("SpriteAnimator")
	set body to my get_component("RigidBody2D")
	if abs(body.velocity.x) > 0.1 then
		animator.play("Run")
	else
		animator.play("Idle")
	end
	set my get_component("SpriteRenderer").flip_x to body.velocity.x < 0
end
```

### `SpriteRenderer`

A 2D image in the entity's X-Y plane, in its own colors (pixel art stays exact), sorted by sorting_layer, then order_in_layer, then distance. Its size is its pixels / pixels_per_unit, scaled with the entity.

- `texture`: text. The image (an asset path); empty draws a one-unit square of color.
- `color`: color or list of number. Multiplies the image; alpha is its opacity.
- `region`: list of number. The part of the image shown [x, y, width, height] in pixels from its top-left; a width of 0 shows it all (sprite sheets).
- `pivot`: vector. The point at the entity's position: (0, 0) bottom-left, (0.5, 0.5) the middle, (1, 1) top-right.
- `pixels_per_unit`: number. Image pixels in one world unit.
- `flip_x`: yes/no. Mirrors it left to right (a character turning around).
- `flip_y`: yes/no. Mirrors it top to bottom.
- `filter`: text. "Linear" (smooth) or "Nearest" (sharp pixel art).
- `sorting_layer`: number. Higher layers are drawn over lower ones (background, world, foreground).
- `order_in_layer`: number. In one layer, higher orders are drawn over lower ones.
- `draw_mode`: text. "Simple", or "Sliced": the border keeps its size and the middle stretches to size (panels, frames).
- `size`: vector. For "Sliced": width and height in world units.
- `border`: list of number. For "Sliced": the image's edges [left, top, right, bottom] in pixels that keep their size.
- `visible`: yes/no.
- `shader`: text. The custom sprite shader (.bshader) the sprite draws with, or "" for none; see docs/Shaders.md.
- `shader_parameters`: list of text, read-only. The names of the shader's settings (its uniforms), in the file's order.
- `shader_errors`: list of text, read-only. Why the shader isn't used, as 'file:line: message' (empty when it compiled).
- `set_shader_parameter(name: text, value: value)`. Sets one of the shader's settings for this sprite: a number, true or false, a vector, Vec4 or Color, or a texture's path.
- `get_shader_parameter(name: text) -> value`. One of the shader's settings as this sprite has it, or the shader's default.

```forge
set hero to create_entity("Hero")
set sprite to hero.add_component("SpriteRenderer")
set sprite.texture to "Sprites/Hero.png"
set sprite.region to [0, 0, 16, 16]          # The first 16 x 16 cell of the sheet
set sprite.pixels_per_unit to 16
set sprite.filter to "Nearest"

set view to create_entity("Camera 2D")
view.add_component("Camera2D")
set view.get_component("Camera2D").follow to hero
set view.get_component("Camera").primary to true
```

### `Terrain`

Heightmap ground, 'size' meters across and centered on the entity: its shape, painted layers and holes come from a .bterrain file. It draws in chunks, casts and takes shadows, and collides as static ground without a RigidBody. Positions are in the world; changes made while the game runs stay in the running game.

- `terrain`: text. The .bterrain file it shows; empty for a flat terrain that lasts while the game runs.
- `size`: number. Meters along each side.
- `cast_shadows`: yes/no.
- `visible`: yes/no.
- `collision`: yes/no. Whether bodies and characters stand on it.
- `resolution`: number, read-only. Cells along each side; its grid has one more height than that along each side.
- `height_at(position: vector) -> number`. The ground's height (world y) under a world position (its y is ignored); past an edge, the edge's.
- `normal_at(position: vector) -> vector`. The ground's up direction (world space) at the height nearest a world position.
- `sculpt(position: vector, radius: number, amount: number)`. Raises the ground by 'amount' meters at a world position, less towards 'radius' meters out (a negative amount lowers it).
- `smooth(position: vector, radius: number, strength: number = 0.5)`. Evens out bumps within 'radius' meters, 'strength' (0 to 1) of the way at the center.
- `flatten(position: vector, radius: number, height: number, strength: number = 1)`. Moves the ground within 'radius' meters towards a world height, 'strength' (0 to 1) of the way at the center.
- `paint(layer: number, position: vector, radius: number, strength: number = 1)`. Paints a layer (its number, the first is 1) within 'radius' meters of a world position, 'strength' (0 to 1) of the way at the center.
- `set_hole(position: vector, radius: number, hole: yes/no = true)`. Cuts a hole (or fills one, hole=false) in every cell within 'radius' meters: nothing is drawn there and nothing stands on it.
- `grid_height(column: number, row: number) -> number`. The height (meters, on the terrain's own scale) of one grid point; column and row are from 0 to 'resolution'.
- `set_grid_height(column: number, row: number, height: number)`. Sets one grid point's height, for making ground from code (column and row from 0 to 'resolution').
- `layer_count`: number, read-only. How many texture layers it has (up to 8).
- `add_layer(albedo: text = "", tint: color or list of number = [1, 1, 1, 1], tile_size: number = 4, normal: text = "") -> number`. Adds a texture layer (an image, or just a tint) whose textures repeat every 'tile_size' meters; returns its number for paint() (the first is 1).
- `set_layer(index: number, albedo: text = "", tint: color or list of number = [1, 1, 1, 1], tile_size: number = 4, normal: text = "")`. Changes layer 'index''s image, tint, tile size and normal map.
- `layer_albedo(index: number) -> text`. Layer 'index''s image.
- `layer_tint(index: number) -> color or list of number`. Layer 'index''s tint.
- `layer_tile_size(index: number) -> number`. Meters one repeat of layer 'index''s textures covers.
- `remove_layer(index: number)`. Removes layer 'index'; the layers after it move down one, and what was painted with them shows the next one's paint.
- `save()`. Saves its shape, paint and holes to its .bterrain file (in the editor, not while the game runs).
- `create_file(path: text, resolution: number = 256)`. Makes a new flat .bterrain file (cells along a side: 16 to 4096) and shows it (in the editor, not while the game runs).

```forge
set house to find_entity("House")
set ground to my get_component("Terrain")
set rock to ground.add_layer("Textures/Rock.png", [1, 1, 1], 6)
ground.sculpt(vector(40, 0, 25), 30, 12)
ground.paint(rock, vector(40, 0, 25), 12)
set house.position to vector(10, ground.height_at(vector(10, 0, 5)), 5)
```

### `Text`

Text drawn crisp at any size: in the world (centered on its entity) or, under a UI canvas, on screen.

- `text`: text.
- `font`: text. A .ttf or .otf in the assets; empty for the built-in font (Inter).
- `size`: number. The height of one em: meters for world text, reference pixels for screen text under a UI canvas.
- `color`: color or list of number.
- `alignment`: text. 'left', 'center' or 'right'.
- `vertical_alignment`: text. 'top', 'middle' or 'bottom'.
- `box_size`: vector. The box the text sits in (x width, y height; z unused); 0 sizes it to the text.
- `wrap`: yes/no. Wrap lines at the box's width.
- `overflow`: text. What text past the box does: 'visible', 'clip' or 'ellipsis'.
- `line_spacing`: number. A multiple of the font's line height.
- `outline_width`: number. In ems, 0 to 0.1.
- `outline_color`: color or list of number.
- `face_camera`: yes/no. World text always turned toward the camera.
- `theme_color`: yes/no. Screen text takes its color from its canvas's theme (for its widget's state) instead of color.
- `style`: text. A text style of its canvas's theme: "title", "heading", "body" or "caption". On screen text it sets the size and font (and the color, with theme_color on); "" uses the text's own size and font.
- `visible`: yes/no.
- `measured_size`: vector, read-only. The size the text takes up (x width, y height; meters, or reference pixels on a UI), for fitting boxes and backgrounds to it.
- `rich`: yes/no. Godot-style tags shape the text: [b], [i], [u], [s], [color=red], [size=24], [font=...], [outline_size=2], [shadow], [url=...] (clicks say 'link clicked'), [img]...[/img], [wave], [shake], [rainbow], [pulse], [fade], [tornado]; off, brackets show as typed.
- `bold_font`: text. Rich text's bold face of font's family: a .ttf or .otf; empty finds one beside font named like it (Lato-Bold.ttf beside Lato-Regular.ttf), or Inter's for the built-in font.
- `italic_font`: text. Rich text's italic face of font's family, found like bold_font when empty.
- `bold_italic_font`: text. Rich text's bold italic face of font's family, found like bold_font when empty.
- `visible_characters`: number. How many characters show from the start, for text that types itself out (with typing_speed) or is revealed by a script; -1 shows them all.
- `typing_speed`: number. Characters a second visible_characters grows by while the game runs, from where it is, until all show; then it's -1 and the text says 'typed'. Set visible_characters to 0 to type again; 0 for no typing.
- `character_count`: number, read-only. How many characters visible_characters counts when all show (rich text's tags left out, an image one character).
- `plain_text`: text, read-only. The words without rich text's tags (and images).

```forge
# On a Text: types a line out, then opens the shop when its link is clicked.
when created
	set line to my get_component("Text")
	set line.rich to true
	set line.text to "[b]Old Dan:[/b] The [color=gold]seeds[/color] are [wave]ready[/wave]. [url=shop]Open the shop[/url]"
	set line.visible_characters to 0
	set line.typing_speed to 40
end

when link clicked with target, text
	if target is "shop" then
		set find_entity("Shop").get_component("UICanvas").visible to true
	end
end

when typed with text
	set find_entity("Continue").get_component("Text").visible to true
end
```

```forge
set label to self.add_component("Text")
set label.text to "Score: 0"
set label.size to 0.4
set label.outline_width to 0.04
```

### `Texture`

A picture a script makes and draws on, pixel by pixel. Anything that takes an image takes its path: a material's albedo_texture, a Sprite's or UI Image's texture, a particle emitter's. Changes show from the next frame. x counts from the left and y from the top, from 0.

Made with `Texture(name: text, width: number, height: number, color: color or list of number or nothing = nothing)`.

- `Texture.find(name: text) -> Texture or nothing`. The texture a script made with this name (or path), or nothing.
- `name`: text, read-only.
- `path`: text, read-only. "Runtime/Textures/<name>.png": give it wherever an image path goes.
- `width`: number, read-only.
- `height`: number, read-only.
- `set_pixel(x: number, y: number, color: color or list of number)`. Sets one pixel. Each channel is kept to 8 bits (256 steps), as in an image file.
- `get_pixel(x: number, y: number) -> color or list of number`. One pixel's color.
- `fill(color: color or list of number)`. Sets every pixel.
- `fill_rect(x: number, y: number, width: number, height: number, color: color or list of number)`. Sets a rectangle of pixels, from (x, y) at its top left; the part outside the texture is left out.
- `save(path: text)`. Writes it to a .png file in the project ("Textures/Painting.png"), which can be used like any image from then on.
- `remove()`. Forgets it, so its name can be used again. What already shows it keeps its last pixels.

### `TileMap`

A grid of tiles from a tileset (.btileset) in the entity's X-Y plane: cell (0, 0)'s bottom-left corner is at the entity, x to the right and y up. Drawn like sprites; its tileset's solid tiles collide with 2D bodies.

- `tileset`: text. The tileset its tiles come from (a .btileset asset path).
- `cell_size`: vector. Width and height of a cell in world units, before the entity's scale.
- `color`: color or list of number. Multiplies every tile; alpha is their opacity.
- `sorting_layer`: number. Like a sprite's: higher layers are drawn over lower ones.
- `order_in_layer`: number. In one layer, higher orders are drawn over lower ones.
- `visible`: yes/no.
- `collision`: yes/no. Its solid tiles collide with 2D bodies (as a static body, or as the entity's RigidBody2D).
- `cell_count`: number, read-only. How many cells have a tile.
- `set_cell(x: number, y: number, tile: number)`. Puts a tile (its number in the tileset, from 1) in the cell; 0 empties it.
- `get_cell(x: number, y: number) -> number`. The cell's tile, or 0 when it's empty.
- `erase_cell(x: number, y: number)`. Empties the cell.
- `fill(x1: number, y1: number, x2: number, y2: number, tile: number) -> number`. Puts a tile in every cell of the rectangle between two corner cells (both included; 0 empties them). Returns how many cells changed.
- `clear()`. Empties every cell.
- `paint_terrain(x: number, y: number, terrain: text) -> number`. Paints a terrain of the map's tileset in the cell ("" empties it), and picks the tiles of it and its terrain neighbors so they join up. Returns how many cells changed.
- `fill_terrain(x1: number, y1: number, x2: number, y2: number, terrain: text) -> number`. paint_terrain for every cell of the rectangle between two corner cells (both included).
- `get_terrain(x: number, y: number) -> text`. The terrain of the cell's tile, or "" for none.
- `used_cells`: list of vector, read-only. Every cell with a tile, as vectors (x, y, 0), row by row from the bottom.
- `is_solid(x: number, y: number) -> yes/no`. Whether the cell has a tile its tileset marks solid.
- `get_collision(x: number, y: number) -> text`. The cell's collision: "nothing" (empty or passable), "Solid" or "Platform" (one-way).
- `world_to_cell(position: vector) -> vector`. The cell a world position is in, as a vector (x, y, 0).
- `cell_to_world(x: number, y: number) -> vector`. The world position of a cell's center.

```forge
set player to find_entity("Player")
set level to create_entity("Level")
set tiles to level.add_component("TileMap")
set tiles.tileset to "Tiles/Forest.btileset"
tiles.fill(0, 0, 19, 0, 2)           # A floor of the tileset's second tile (tiles count from 1)
tiles.set_cell(5, 1, 4)
set cell to tiles.world_to_cell(player.position)
if tiles.is_solid(truncate(cell.x), truncate(cell.y) - 1) then
	say "standing on something"
end
```

Painting with a terrain picks the tiles so each cell joins up with its neighbors:

```forge
set tiles to find_entity("Level").get_component("TileMap")
tiles.fill_terrain(0, 2, 9, 4, "Ground")	# A hill whose edges join up
```

### `TileSet`

An image cut into a grid of numbered tiles (from 1, left to right, then top to bottom) and which of them are solid. TileMaps name it by its path: save it, then set a TileMap's tileset to that path.

Made with `TileSet(texture: text = "", tile_size: vector = vector(16, 16, 0))`.

- `TileSet.load(path: text) -> TileSet`. Loads a .btileset from the project (the same one its TileMaps use).
- `path`: text, read-only. Where it was loaded from or saved to; empty before that.
- `texture`: text. The image its tiles are cut from (an asset path).
- `tile_size`: vector. A tile's width and height in the image, in whole pixels (1 to 4096).
- `margin`: vector. Pixels left empty around the image's edge (x: left and right, y: top and bottom).
- `spacing`: vector. Pixels left empty between neighboring tiles.
- `filter`: text. "Nearest" (sharp pixel art, the default) or "Linear" (smooth: give tiles spacing in the image).
- `get_collision(tile: number) -> text`. What the tile does to 2D bodies: "Solid", "Platform" (one-way: they land on it but pass up through it) or "nothing".
- `set_collision(tile: number, collision: text)`. Makes the tile "Solid" (it blocks 2D bodies), "Platform" (one-way: bodies land on its top but pass through it from below and the sides) or "nothing".
- `solid_tiles`: list of number, read-only. The tiles marked solid, in order.
- `platform_tiles`: list of number, read-only. The tiles marked as one-way platforms, in order.
- `terrains`: list of text, read-only. The terrains' names, in order.
- `add_terrain(name: text, mode: text = "CornersAndSides")`. Adds a terrain: "CornersAndSides" (a 47-tile blob set) or "Sides" (16 tiles).
- `remove_terrain(name: text)`. Removes a terrain; its tiles belong to none.
- `get_tile_terrain(tile: number) -> text`. The tile's terrain, or "" for none.
- `get_tile_joins(tile: number) -> list of text`. The neighbors the tile joins up with: "N", "NE", "E", "SE", "S", "SW", "W", "NW".
- `set_tile_terrain(tile: number, terrain: text, joins: list of text = [])`. Puts the tile in a terrain ("" for none), joining up with the neighbors listed ("N", "NE"...).
- `set_animation(tile: number, frames: list of number, fps: number = 6)`. Makes cells painted with the tile show these tiles in turn, fps a second (usually starting with the tile itself); no frames stops it animating.
- `get_animation(tile: number) -> list of number`. The tiles an animated tile shows in turn, or [] for one that doesn't animate.
- `get_animation_fps(tile: number) -> number`. An animated tile's frames a second, or 0.
- `save(path: text)`. Writes it to a .btileset file in the project; TileMaps naming that path use it from then on.

### `Timeline`

Plays a keyframed animation (.btimeline) on its entity and the entities under it: properties moving between keys, events sent to scripts and clips played on Animators, each track naming its entity by child names from this one. Each event key is sent under its own name with the entity and the timeline; a timeline that doesn't loop sends 'timeline finished' at its end.

- `timeline`: text. The timeline it plays (a .btimeline asset path); changing it stops the one playing and goes to the new one's start.
- `play_on_start`: yes/no. Off: it waits at its start until a script plays it.
- `speed`: number. Times as fast, from 0 to 10.
- `time`: number. Seconds into the timeline. Setting it jumps there: its values show from the next frame, and keys at that very time are passed when it plays on.
- `length`: number, read-only. Its timeline's length in seconds (0 for none).
- `loop`: yes/no, read-only. Whether its timeline starts over at its end (set in the timeline itself).
- `playing`: yes/no, read-only. Whether it's moving now.
- `play()`. Plays from where it is: from the start when it was stopped or has reached its end. Only while the game is playing.
- `pause()`. Holds it where it is; play goes on from there.
- `stop()`. Stops it and goes back to its start for the next play; what it set stays as it is.

```forge
when lift arrived with who, timeline
	play_sound("Audio/Ding.wav")
end
```

```forge
function pull()
	my parent.get_component("Timeline").play()
end
```

### `Trail`

A ribbon that follows the entity, left behind where it has been and fading out: sword slashes, comet tails, spell streaks, tire tracks. It faces the camera, spreads along the entity's up, or lies flat (facing), and shows in the editor too when you move the entity.

- `emitting`: yes/no. Leaves new points while the entity moves; off, the trail lets go of the entity and shrinks away.
- `lifetime`: number. Seconds each point lasts: how long the trail is, in time.
- `facing`: text. 'camera' turns it to the camera; 'entity' spreads it along the entity's up (Y) as it was at each point, for a sword's swipe; 'ground' lays it flat, facing up, for tire tracks.
- `min_distance`: number. Meters the entity moves before the trail leaves another point (smaller is smoother).
- `max_points`: number. The most points it keeps; the oldest go first.
- `start_width`: number. Meters across at the entity.
- `end_width`: number. Meters across at its tail.
- `width_curve`: value. Width along the trail as up to 8 [time, width] keys (0 at the entity, 1 at the tail; width multiplies start_width). [] goes from start_width to end_width.
- `start_color`: color or list of number. Color and alpha at the entity.
- `end_color`: color or list of number. Color and alpha at the tail.
- `color_gradient`: value. Color along the trail as up to 8 [time, red, green, blue, alpha] keys (0 at the entity, 1 at the tail). [] goes from start_color to end_color.
- `intensity`: number. Brightness, from 0 to 1000; above 1 it glows.
- `blend`: text. 'additive' adds light (glows, magic); 'alpha' covers what's behind (smoke, tire marks).
- `texture`: text. An image along the trail (an asset path); empty is soft toward its edges.
- `shader`: text. The particle_draw shader (.bshader) the trail draws with, or "" for the built-in look; see docs/Shaders.md.
- `shader_parameters`: list of text, read-only. The names of the shader's settings (its uniforms), in the file's order.
- `shader_errors`: list of text, read-only. Why the shader isn't used, as 'file:line: message' (empty when it compiled).
- `set_shader_parameter(name: text, value: value)`. Sets one of the shader's settings: a number, true or false, a vector, Vec4 or Color, or a texture's path.
- `get_shader_parameter(name: text) -> value`. One of the shader's settings, or the shader's default.
- `texture_mode`: text. 'stretch' lays the texture once along the whole trail; 'tile' repeats it every tile_length meters.
- `tile_length`: number. For 'tile': meters one copy of the texture covers.
- `clear()`. Forgets every point at once (after a teleport, say).
- `point_count`: number, read-only. How many points it has now.

```forge
set sword_tip to find_entity("Sword Tip")
set slash to sword_tip.add_component("Trail")
set slash.lifetime to 0.25
set slash.start_width to 0.6
set slash.intensity to 3.0
set slash.width_curve to [[0.0, 0.2], [0.15, 1.0], [1.0, 0.0]]
set slash.color_gradient to [[0.0, 1.0, 1.0, 1.0, 1.0], [0.3, 0.5, 0.8, 1.0, 0.8], [1.0, 0.3, 0.4, 1.0, 0.0]]
```

### `Transform`

Position, rotation and scale relative to the parent.

- `translation`: vector.
- `position`: vector. Local position (same as translation).
- `rotation`: vector. Euler angles in radians.
- `rotation_degrees`: vector.
- `quaternion`: list.
- `scale`: vector.
- `world_position`: vector.
- `forward`: vector, read-only.
- `right`: vector, read-only.
- `up`: vector, read-only.

### `Tween`

A property moving smoothly over time (what tween and tween_by return); 'tween finished' is sent when it reaches its end.

- `id`: number, read-only. The ID sent with 'tween finished'.
- `entity`: Entity, read-only.
- `property`: text, read-only.
- `running`: yes/no, read-only. `true` until it ends (paused or waiting for its delay counts as running).
- `finished`: yes/no, read-only. `true` once it reached its end; false when it was stopped or replaced.
- `progress`: number, read-only. From 0 to 1 over every repeat (the current one when repeating forever).
- `repeat`: number. How many more times it runs after the first: 0, a count, or -1 for forever.
- `yoyo`: yes/no. Every other run goes back the way it came (needs repeat).
- `while_paused`: yes/no. Keeps moving while the game is paused (set_paused), for pause menus.
- `stop() -> yes/no`. Stops it where it is, sending no 'tween finished'; false when it had already ended.
- `pause() -> yes/no`.
- `resume() -> yes/no`.
- `complete() -> yes/no`. Jumps to the end, repeats included (the current run when repeating forever); 'tween finished' follows next frame.

### `UIBinding`

A button that rebinds an input action for the player, as in a controls screen: its Text shows the action's key or gamepad button, and clicked it waits for the next one pressed (Esc or a gamepad's Back gives up, raising 'cancelled'). Raises 'rebound' (input, widget) with the new input ("Key:W"), and, for a reset button, 'controls reset' (widget).

- `action`: text. The input action it rebinds (Project Settings > Input).
- `kind`: text. 'keyboard' (keys and mouse buttons), 'gamepad', or 'reset' (clicked, it puts every action back to the project's).
- `listening`: yes/no, read-only. Whether it's waiting for an input to bind.
- `listen() -> yes/no`. Starts waiting for an input to bind, as a click does; false when it can't (a reset button, an unknown action, or the game isn't playing).

### `UIButton`

Clickable: colors its UIImage by state, from its canvas's theme unless it sets its own; a click (or ui_accept while focused) raises 'clicked'.

- `normal_color`: color or list of number. Its own once set; otherwise its theme's.
- `hover_color`: color or list of number. Under the pointer.
- `pressed_color`: color or list of number. Held down.
- `disabled_color`: color or list of number. When not interactable.
- `clear_colors()`. Goes back to its theme's colors for every state.

### `UICanvas`

The root of a screen UI: everything under it with a UIRect is laid out on screen, over the game.

- `reference_size`: vector. The screen size the UI is designed for, in reference pixels (x width, y height; z unused).
- `scale_mode`: text. 'fit_height', 'fit_width', 'expand' (the whole reference area fits) or 'constant_pixels'.
- `sort_order`: number. Canvases with a higher sort order draw on top.
- `visible`: yes/no.
- `modal`: yes/no. While shown, it takes every key, button and click: the game and other UI get nothing (pause menus, dialogs).
- `theme`: text. The .btheme asset its UI is drawn with; "" uses the game's theme (ui_theme(), set_ui_theme).
- `scale`: number, read-only. Screen pixels per reference pixel at the current screen size.

### `UIDropdown`

A button that opens a list of options; picking one raises 'changed' (the option's number, from 1, and the widget), and its Text shows the selection.

- `options`: list of text. The choices, in order.
- `selected`: number. The selected option's number (the first is 1), or 0 for none.
- `selected_text`: text, read-only. The selected option, or empty.

### `UIImage`

A filled rectangle with optional rounded corners, border and texture, sized by the entity's UIRect.

- `texture`: text. An image in the assets stretched over the rect; empty draws a plain color.
- `color`: color or list of number. Multiplies the texture. Not drawn while theme_style is on: the theme gives the color then.
- `corner_radius`: number. In reference pixels.
- `border_width`: number. In reference pixels, drawn inside the rect.
- `border_color`: color or list of number.
- `slice_border`: list of number. 9-slice: the texture's edges [left, top, right, bottom] in texture pixels keep their size and only the middle stretches; 0 stretches all.
- `theme_style`: yes/no. Draws in its canvas theme's style instead of color, corner_radius and the border: its widget's (button, dropdown, text input) for its state, or the theme's panel style.
- `visible`: yes/no.

### `UILayout`

Places the entity's children that have a UIRect: one under another, side by side, or in a grid.

- `direction`: text. 'vertical', 'horizontal' or 'grid'.
- `spacing`: number. Reference pixels between children.
- `padding`: list of number. Space inside the edges: [left, top, right, bottom] in reference pixels.
- `main_alignment`: text. Where the children sit along the direction when none fills: 'start', 'center' or 'end'.
- `cross_alignment`: text. Where a child that doesn't fill sits across the direction: 'start', 'center' or 'end'.
- `columns`: number. Columns of a grid.

### `UIRect`

Where a UI entity sits inside its parent: anchors are fractions of the parent ((0, 0) top-left, (1, 1) bottom-right), offsets are reference pixels from the anchored corners.

- `anchor_min`: vector. The parent's point the top-left corner follows (z unused).
- `anchor_max`: vector. The parent's point the bottom-right corner follows; different anchors stretch with the parent (z unused).
- `pivot`: vector. The point of the rect that stays put when its size changes ((0, 0) top-left, (1, 1) bottom-right; z unused).
- `offset_min`: vector. The top-left corner's distance from anchor_min (z unused).
- `offset_max`: vector. The bottom-right corner's distance from anchor_max (z unused).
- `position`: vector. Where the pivot sits relative to the anchors, in reference pixels (moves both offsets; z unused).
- `size`: vector. The size in reference pixels, keeping the pivot in place (with stretching anchors, the size beyond the stretched part; z unused).
- `visible`: yes/no. Hidden rects hide everything under them too.
- `interactable`: yes/no. Whether the pointer and focus can reach it and everything under it.
- `width_sizing`: text. Inside a UILayout: 'fixed' keeps its own width, 'fill' shares the space left over.
- `height_sizing`: text. Inside a UILayout: 'fixed' keeps its own height, 'fill' shares the space left over.
- `focusable`: yes/no. Can take keyboard and gamepad focus (Tab, arrows, d-pad); it also stops the pointer.
- `style_class`: text. A named style of its canvas's theme ("primary", "danger"); "" for the theme's plain style.
- `tooltip`: text. Text shown in a small box by the pointer once it rests here (for its theme's tooltip delay); "" for none.
- `accessible_name`: text. What screen readers call it; "" uses its text (or its first child's, for a button). Name sliders and image buttons here.
- `tooltip_shown`: yes/no, read-only. `true` while its tooltip is showing.
- `hovered`: yes/no, read-only. `true` while the pointer is over it (and it is what the pointer would use).
- `pressed`: yes/no, read-only. `true` from a press on it until the button is let go.
- `focused`: yes/no, read-only. `true` while it has keyboard and gamepad focus.
- `focus() -> yes/no`. Gives it focus; false when it cannot take focus (not focusable, hidden, not interactable, or behind a modal canvas).
- `screen_position`: vector, read-only. The top-left corner on screen, in pixels from the screen's top-left, as of the last frame drawn (z unused).
- `screen_size`: vector, read-only. The size on screen in pixels, as of the last frame drawn (z unused).

### `UIScroll`

Scrolls and clips the entity's children; the mouse wheel scrolls it, and focus scrolls hidden UI into view.

- `horizontal`: yes/no.
- `vertical`: yes/no.
- `scroll_position`: vector. How far the content is scrolled, in reference pixels (kept in range when the UI is laid out; z unused).
- `wheel_speed`: number. Reference pixels per wheel notch.
- `show_scrollbars`: yes/no.
- `content_size`: vector, read-only. The size of what it holds, in reference pixels, as of the last frame drawn (z unused).
- `viewport_size`: vector, read-only. The size of the part in view, in reference pixels, as of the last frame drawn (z unused).

### `UISlider`

A track with a knob; dragging, clicking or ui_left/ui_right while focused raise 'changed' (value, widget).

- `min`: number.
- `max`: number.
- `step`: number. Values snap to steps from min; 0 for any value.
- `value`: number. Kept between min and max and snapped to step.

### `UITextInput`

A field the player types into; its text is the entity's Text. Raises 'changed' (text, widget) as it is edited and 'submitted' (text, widget) on Enter (Ctrl+Enter when multi-line).

- `placeholder`: text. Shown, dimmed, while the text is empty.
- `multi_line`: yes/no. Enter starts a new line; Ctrl+Enter submits.
- `password`: yes/no. Shows a bullet per character, on one line, and can't be copied.
- `max_length`: number. The most characters it takes; 0 for no limit.

### `UIToggle`

A check box; clicking flips it and raises 'changed' (on, widget).

- `on`: yes/no.

### `VoxelTerrain`

Ground made of voxels, centered on the entity across x and z with its bottom at the entity: each voxel is a material (numbered from 1 in the materials list) or air (0), drawn as blocks or as a smooth surface. Scripts dig, fill and damage it; it collides as static ground without a RigidBody. Positions are in the world; changes made while the game runs stay in the running game.

- `voxels`: text. The .bvoxel file it shows; empty for a grid of its own (a floor a quarter of its height deep) that lasts while the game runs.
- `grid_size`: vector. Voxels along x, y (up) and z; set it (in the editor) only for a terrain without a .bvoxel file.
- `voxel_size`: number. Meters along each side of a voxel.
- `style`: text. How it's drawn: "blocky" (every voxel a cube) or "smooth" (a rounded surface through the voxels).
- `cast_shadows`: yes/no.
- `visible`: yes/no.
- `collision`: yes/no. Whether bodies and characters stand on it.
- `nav_rebuild`: yes/no. While the game runs, whether the navmesh under the voxels it changes bakes again once digging pauses (in a scene with a navmesh).
- `debris_amount`: number. Debris chunks for each voxel scripts dig out while the game runs: 0 for none.
- `debris_size`: number. How big each debris chunk is, meters across.
- `debris_lifetime`: number. Seconds a debris chunk lasts.
- `debris_mesh(material: number) -> text`. The model material 'material's debris chunks are; empty: small cubes of its look.
- `set_debris_mesh(material: number, mesh: text)`. Makes material 'material's debris chunks this model (a .glb or .gltf); empty for small cubes of its look.
- `rebuild_navmesh(corner: vector or nothing = nothing, other: vector or nothing = nothing)`. Bakes the navmesh again under the box between two world corners, or under the whole terrain without them, now (on the job system's workers: the new navmesh takes over a few frames later).
- `material_count`: number, read-only. How many materials it has; their numbers are 1 to this.
- `add_material(name: text, color: color or list of number = [1, 1, 1, 1], top: text = "", side: text = "", bottom: text = "", hits: number = 1) -> number`. Adds a material and returns its number. Its color tints the textures; 'top' shows on surfaces facing up, 'side' on the sides (empty: the top's) and 'bottom' underneath (empty: the side's); 'hits' is how much damage breaks one of its voxels.
- `material_number(name: text) -> number`. The number of the material with this name, or 0 when there's none.
- `material_name(material: number) -> text`. The name of material 'material'.
- `get_voxel(position: vector) -> number`. The material of the voxel at a world position: 0 for air, and outside the grid.
- `set_voxel(position: vector, material: number) -> yes/no`. Makes the voxel at a world position a material (0 for air), whole; false outside the grid.
- `fill_sphere(position: vector, radius: number, material: number) -> yes/no`. Fills a ball of 'radius' meters with a material (a smooth terrain gets a round surface); true when any voxel changed.
- `dig_sphere(position: vector, radius: number, debris: number or nothing = nothing) -> yes/no`. Empties a ball of 'radius' meters; true when any voxel changed. While the game runs the voxels dug out make debris: 'debris' chunks for each (0 to 16), or the terrain's debris_amount when left out.
- `fill_box(corner: vector, other: vector, material: number) -> yes/no`. Fills the box between two world corners with a material; true when any voxel changed.
- `dig_box(corner: vector, other: vector, debris: number or nothing = nothing) -> yes/no`. Empties the box between two world corners; true when any voxel changed. Debris as for dig_sphere.
- `damage(position: vector, amount: number = 1, debris: number or nothing = nothing) -> yes/no`. Hits the voxel at a world position 'amount' times; it breaks (becomes air) once its material's hits are used up. true when it broke; a voxel that breaks while the game runs makes debris, as for dig_sphere.
- `hits_left(position: vector) -> number`. How many more hits break the voxel at a world position (0 for air).
- `voxel_center(position: vector) -> vector`. The world position of the middle of the voxel at a world position.
- `generate(seed: number, hill_height: number = 8, bumpiness: number = 0.5, caves: number = 0.3, top_depth: number = 1, middle_depth: number = 3)`. Fills the whole grid with hills from a seed (the same seed gives the same land): 'hill_height' voxels from valley to top, 'bumpiness' 0 (long, gentle hills) to 1 (small, rough ones), 'caves' 0 (none) to 1 (much of the stone hollow), and layers of materials 1 (top_depth voxels deep), 2 (middle_depth deep) and 3 below; every voxel's damage is cleared.
- `solid_count`: number, read-only. How many voxels aren't air.
- `save()`. Saves its voxels to its .bvoxel file (in the editor, not while the game runs).
- `create_file(path: text)`. Saves the voxels it shows now to a new .bvoxel file and shows that file from then on (in the editor, not while the game runs).
- `raycast(origin: vector, direction: vector, max_distance: number = 100) -> RaycastHit or nothing`. The first solid voxel along a ray from a world position: where it was hit and the face's outward direction, or nothing within 'max_distance' meters. Step back along the normal to build on it, or in to dig it.

```forge
set ground to my get_component("VoxelTerrain")
set gold to ground.add_material("Gold", [1, 0.8, 0.2], top: "Textures/GoldOre.png", hits: 4)
set hit to ground.raycast(my position, my forward, 6)
if hit is not nothing then
	if ground.damage(hit.point - hit.normal * 0.5) then
		say "Broke it"
	end
	# Build on the face that was hit.
	ground.set_voxel(hit.point + hit.normal * 0.5, gold)
end
```

## More examples

The Scripting API reference's other ForgeScript examples, under the section each comes from.

### Scripting API reference

```forge
set speed to 5.0                             # Shown and editable in the Inspector

when update with delta
	set direction to vector()
	if is_key_down("W") then set direction to direction + my forward end
	if is_key_down("S") then set direction to direction - my forward end
	self.translate(direction * speed * delta)
end
```

### Script lifecycle

```forge
when script error with message, file, line, stack, language, error_name
	say "{error_name or "Error"} at {file}:{line}: {message}"
end
```

### Time, input and logging

```forge
function on_ground()
	return raycast(my position, vector(0, -1, 0), 1.1, ignore: self) is not nothing
end

when update with delta
	if is_action_pressed("jump") and on_ground() then
		my get_component("RigidBody").add_impulse(vector(0, 5, 0))
	end
end
```

### Groups

```forge
for each bay in group("Docking").entities() do
	bay.add_tag("open")
end
```

In ForgeScript the same loop can also be written with the group phrases (Engine phrases, under [Using the API from ForgeScript](../ScriptingAPI.md#using-the-api-from-forgescript)). In a phrase, a name with no group is an error that names the closest one, and `put` never makes a group; `group(name)` still gives `nothing`:

```forge
for each bay in everything in group "Docking" do
	tag bay as "open"
end
```

### Animation state machine

```forge
set _animator to nothing

when created
	set _animator to my get_component("Animator")
end

when update with delta
	_animator.set_parameter("speed", my get_component("RigidBody").velocity.length())
	if is_key_pressed("Space") then _animator.trigger("jump") end
end
```

### Inverse kinematics (IK)

```forge
when update with delta
	set animator to my get_component("Animator")
	set door to find_entity("Door Handle")
	animator.set_ik_target("Right Hand", door)
	set near to (door.position - my position).length() < 1.5
	set weight to animator.ik_weight("Right Hand")
	animator.set_ik_weight("Right Hand", min(1.0, weight + delta * 4) if near otherwise max(0.0, weight - delta * 4))
end
```

### Blend spaces

```forge
when update with delta
	set body to my get_component("RigidBody")
	set animator to my get_component("Animator")
	animator.set_parameter("speed", body.velocity.length())
	animator.play("Locomotion")
end
```

### Animation layers

```forge
when update with delta
	if is_key_pressed("F") then
		my get_component("Animator").play("Shoot", fade: 0.1, layer: "Upper Body")
	end
end

when animation finished with who, clip
	if who is self and clip is "Shoot" then
		my get_component("Animator").stop_layer("Upper Body")
	end
end
```

### Animation events

```forge
when footstep with who, clip
	if who is self then play_sound("Audio/Step.wav") end
end
```

```forge
when update with delta
	set animator to my get_component("Animator")
	animator.play("Run" if is_action_down("move") otherwise "Idle")
end
```

### Screen UI (`UICanvas`, `UIRect`, `UIImage`)

```forge
when clicked with widget
	if widget.name is "Play" then
		load_scene("Scenes/Level1.bscene")
	end
end
```

```forge
set hud to create_entity("HUD")
hud.add_component("UICanvas")
set score to create_entity("Score", hud)
set rect to score.add_component("UIRect")
set rect.anchor_min to vector(1.0, 0.0, 0.0)   # the top-right corner
set rect.anchor_max to vector(1.0, 0.0, 0.0)
set rect.pivot to vector(1.0, 0.0, 0.0)
set rect.position to vector(-24.0, 24.0, 0.0)
set rect.size to vector(300.0, 60.0, 0.0)
set label to score.add_component("Text")
set label.text to "Score: 0"
set label.size to 32.0
set label.alignment to "right"
```

### Accessibility

```forge
when changed with value, widget
	if widget.name is "Big Text" then
		set_text_scale(1.5 if value otherwise 1.0)
	else if widget.name is "Color Filter" then
		# A dropdown's first option is 1 in ForgeScript, like the list's first item.
		set_color_blind_mode(["none", "protanopia", "deuteranopia", "tritanopia"][value])
	end
end
```

### Physics

```forge
set hinge to nothing

when created
	set hinge to my get_component("Joint")
end

function open()
	set hinge.motor to "Position"
	set hinge.motor_target to 90.0
end
```

```forge
function hit(push)
	set ragdoll to my get_component("Ragdoll")
	set ragdoll.active to true
	ragdoll.add_impulse(push, "Spine")
end
```

```forge
set speed to 4.0
set controller to nothing

when created
	set controller to my get_component("CharacterController")
end

when update with delta
	set across to (1 if is_action_down("move_right") otherwise 0) - (1 if is_action_down("move_left") otherwise 0)
	set ahead to (1 if is_action_down("move_back") otherwise 0) - (1 if is_action_down("move_forward") otherwise 0)
	set falling to controller.velocity.y
	set controller.velocity to vector(across * speed, falling, ahead * speed)
	if is_action_pressed("jump") then
		controller.jump(5.0)
	end
end
```

### 2D physics

```forge
set ball to create_entity("Ball")
set ball.add_component("SpriteRenderer").texture to "Sprites/Ball.png"
set body to ball.add_component("RigidBody2D")
set ball.add_component("CircleCollider2D").radius to 0.25
body.add_impulse(vector(3.0, 5.0, 0.0))
```

### Audio

```forge
# Muffled while the player is underwater.
set muffle to add_bus_effect("Effects", "low_pass")
set_bus_effect("Effects", muffle, "cutoff", 600)
```

### Tweens

```forge
set door to find_entity("Door")
set menu to find_entity("Menu")
set music to find_entity("Music")
set door_tween to tween_by(door, "rotation", vector(0, 90, 0), 1.0, "out")
tween(menu, "UIRect.position", vector(0, 0, 0), 0.4, "back out")
tween(music, "AudioSource.volume", 0.0, 2.0, "linear", delay: 3.0)
```

In ForgeScript, wait for a tween with `wait until`:

```forge
when clicked
	set slide to tween(self, "UIRect.position", vector(0, 0, 0), 0.4, "back out")
	wait until slide.finished
	say "The menu is in"
end
```

### Navigation

```forge
set route to []

when created
	set route to find_path(my position, find_entity("Gate").position)
end
```

### Materials

```forge
set gold to Material("Gold", color: [1.0, 0.77, 0.34, 1.0], metallic: 1.0, roughness: 0.2)
set my get_component("MeshRenderer").material to gold
gold.save("Materials/Gold.bmat")          # Optional: write it into the project
```

```forge
set glass to Material.load("Materials/Glass.bmat")
set glass.shader to "Shaders/Dissolve.bshader"            # "" for none
glass.set_shader_parameter("amount", 0.4)
glass.set_shader_parameter("edge_color", [1.0, 0.5, 0.0, 1.0])
say glass.shader_parameters                             # ["amount", "pattern_scale", "edge_width", ...]
```

### Textures scripts draw on

```forge
set screen to find_entity("Screen")
set minimap to Texture("Minimap", 128, 128, [0.1, 0.1, 0.1, 1.0])
minimap.fill_rect(60, 60, 8, 8, [1.0, 0.8, 0.0, 1.0])     # The player
set screen.get_component("SpriteRenderer").texture to minimap.path
minimap.save("Textures/Minimap.png")      # Optional: write it into the project
```

### Meshes scripts build

```forge
set pool to find_entity("Pool")
set wave to Mesh("Wave")
set size to 20
set points to []
set uvs to []
for z from 0 to size do
	for x from 0 to size do
		add vector(x - size / 2, 0.0, z - size / 2) to points
		add vector(x / size, z / size, 0.0) to uvs
	end
end
set triangles to []
for z from 0 to size - 1 do
	for x from 0 to size - 1 do
		set a to z * (size + 1) + x + 1      # This square's corner at the back left (points count from 1)
		set b to a + 1
		set c to a + size + 2
		set d to a + size + 1
		for each corner in [a, d, c, a, c, b] do    # Counter-clockwise seen from above
			add corner to triangles
		end
	end
end
wave.build(points, triangles, uvs: uvs)
set pool.get_component("MeshRenderer").mesh to wave.path

# Every frame: move the points, the triangles stay.
when update with delta
	set moved to []
	for each p in wave.points do
		add vector(p.x, 0.3 * sin(p.x + time() * 2.0), p.z) to moved
	end
	set wave.points to moved
end
```

### Tilesets

```forge
set tiles to TileSet("Textures/Forest.png", tile_size: vector(16, 16, 0))
for each solid in [1, 2, 3] do
	tiles.set_collision(solid, "Solid")
end
tiles.set_collision(4, "Platform")         # A wooden ledge to jump up through
tiles.save("Tiles/Forest.btileset")
```

```forge
set tiles to TileSet.load("Tiles/Forest.btileset")
tiles.add_terrain("Ground", "Sides")
for joins from 0 to 15 do    # Tiles 9 to 24: 9 + the sides each joins (N 1, E 2, S 4, W 8)
	set sides to []
	if has_bit(joins, 0) then add "N" to sides end
	if has_bit(joins, 1) then add "E" to sides end
	if has_bit(joins, 2) then add "S" to sides end
	if has_bit(joins, 3) then add "W" to sides end
	tiles.set_tile_terrain(9 + joins, "Ground", sides)
end
tiles.set_animation(31, [31, 32, 33, 34], fps: 5)   # Water
tiles.save("Tiles/Forest.btileset")
```
