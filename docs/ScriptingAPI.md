# Scripting API reference

Game logic in MageCap Bellows is written in **ForgeScript** (Bellows' own English-like language,
`.forge` files) or **Python 3** (CPython 3.13 embedded in the engine, `.py` files). Both use the
same engine API with the same names, and a game can mix them freely. Every example with a Python
version shows the ForgeScript version first. The descriptions name things the Python way
(`bellows.find_entity`, `Vec3`, `None`); [Using the API from ForgeScript](#using-the-api-from-forgescript),
just below, shows how those look in ForgeScript, and that numbered things count from 1 there. In
Python everything lives in the `bellows` package; exported games bundle their own Python runtime, so
players do not need Python installed.

ForgeScript:

```forge
set speed to 5.0                             # Shown and editable in the Inspector

when update with delta
	set direction to vector()
	if is_key_down("W") then set direction to direction + my forward end
	if is_key_down("S") then set direction to direction - my forward end
	self.translate(direction * speed * delta)
end
```

Python:

```python
import bellows
from bellows import Vec3, Key


class Player(bellows.Script):
    speed: float = 5.0                       # Shown and editable in the Inspector

    def on_update(self, dt):
        direction = Vec3(0.0)
        if bellows.is_key_down(Key.W): direction += self.entity.forward
        if bellows.is_key_down(Key.S): direction -= self.entity.forward
        self.entity.translate(direction * (self.speed * dt))
```

Attach a script to an entity with a **Script** component (Inspector → **Add component** at the bottom → Script, or
drag a `.py` or `.forge` file onto the component's Script field). The project's `Assets` folder is on
`sys.path`, so scripts can import each other (`from Scripts.Helpers import clamp01`). It comes after
Python's standard library and the engine's modules, so a game file named like one of them (`json.py`,
`bellows.py`) is never imported in its place; give your modules other names. Scripts saved during
play are reloaded right away (see Hot reload below).

The API is described once (`Bellows/Source/Bellows/Scripting/ScriptApiDefinition.h`), so both
languages always offer the same functions.

For code editors and type checkers, `Python/_bellows.pyi` (next to the `bellows` package, and in
every exported game's `Python` folder) describes every function and class with its types and
documentation. It is generated from the running engine by `Tools/GeneratePythonStubs.py`.
`forgescript-api.json` (next to the programs) describes the same API for ForgeScript tools such as
`forgescript --lsp`, along with the engine's events and the values each sends, and where a project names its
own animation events; `BellowsEditor --write-forgescript-api <file>` writes it.

The complete API is exercised by `Projects/FeatureTest/Assets/Scripts/FeatureTest.py`, and from
ForgeScript by `FeatureTest.forge` next to it; when in doubt, those files show working usage of
every function below.

## Using the API from ForgeScript

Every function, class and property on this page that is not marked Python-only is also available
to [ForgeScript](ForgeScript/LanguageGuide.md), with the same names:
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

### ForgeScript entity scripts

A `.forge` file attached with a Script component is one script for that entity (there is no class
to choose). Each entity gets its own copy of the script, with `self` set to the entity; `my name`
is short for `self.name`. The script's top level runs when the entity's script starts, then the
engine sends these events, which the script handles with `when`:

| Python callback | ForgeScript event | When |
|-----------------|-------------------|------|
| `on_create(self)` | `when created` | Once, after every script in the scene has started. |
| `on_update(self, dt)` | `when update with delta` | Every frame; `delta` is in seconds. |
| `on_fixed_update(self, dt)` | `when physics update with delta` | Every physics step. |
| `on_destroy(self)` | `when destroyed` | When the entity is destroyed or play stops. |
| `on_collision_enter(self, other)` / `on_collision_exit` | `when collided with other` / `when collision ends with other` | Started/stopped touching `other`. |
| `on_trigger_enter(self, other)` / `on_trigger_exit` | `when entered by other` / `when exited by other` | `other` entered/left this trigger, or this entity entered/left a trigger. |
| `on_reload(self)` | `when reloaded` | After the script's file was saved during play and its new code took over (`when created` does not run again). |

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
  | `show (widget)` | `widget.visible = True` |
  | `hide (widget)` | `widget.visible = False` |
  | `enable (widget)` | `widget.interactable = True` |
  | `disable (widget)` | `widget.interactable = False` |
  | `focus (widget)` | `widget.focus()`, giving back true or false |
  | `pause the game` | `set_paused(True)` |
  | `resume the game` | `set_paused(False)` |
  | `the game is paused` | `is_paused()` |
  | `the render scale` | `get_render_scale()` |
  | `change the render scale to (scale)` | `set_render_scale(scale)` |
  | `the sharpness` | `get_sharpness()` |
  | `change the sharpness to (amount)` | `set_sharpness(amount)` |
  | `the screen can show HDR` | `is_hdr_supported()` |
  | `HDR is on` | `is_hdr()` |
  | `turn HDR on` | `set_hdr(True)`, giving back true or false |
  | `turn HDR off` | `set_hdr(False)`, giving back true or false |
  | `the HDR peak brightness` | `get_hdr_peak_brightness()` |
  | `change the HDR peak brightness to (nits)` | `set_hdr_peak_brightness(nits)`, giving back true or false |
  | `the HDR UI brightness` | `get_hdr_ui_brightness()` |
  | `change the HDR UI brightness to (nits)` | `set_hdr_ui_brightness(nits)`, giving back true or false |
  | `keep (entity) across scenes` | `entity.keep_across_scenes = True` |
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
  | `clear particles on (entity)` | `entity.get_component("ParticleEmitter").stop(True)`: the live ones go too |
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

## Conventions

| Topic | Convention |
|-------|------------|
| Units | Meters, seconds, kilograms. |
| Axes | Right-handed, **Y up**. An entity's *forward* is **-Z**. |
| Angles | `Entity.rotation`, `Transform.rotation_degrees`, light angles, camera FOV and `SkyLight.rotation` are **degrees**. `Transform.rotation` and `Quat.from_euler` use **radians**. |
| Colors | Linear RGB(A) floats, usually 0-1 (values above 1 are allowed for HDR emission). |
| Vectors | Anywhere a `Vec2/Vec3/Vec4` is expected you may pass a tuple or list, e.g. `entity.position = (0, 1, 0)`. A vector or color holding NaN or infinity raises `ValueError` naming what it was for (in ForgeScript, a mistake), so it never reaches physics or a saved scene. |
| Asset paths | Relative to the project's `Assets` folder with forward slashes, e.g. `"Models/Ship.glb"`. Built-in meshes: `Builtin/Cube`, `Builtin/Sphere`, `Builtin/Plane`, `Builtin/Capsule`, `Builtin/Cylinder`, `Builtin/Cone`, `Builtin/Quad`. |
| Errors | Invalid arguments raise `ValueError`/`TypeError`; using a destroyed entity raises `RuntimeError`. A script that raises 10 times is disabled; errors are shown in the Console. |

## Script lifecycle

Derive from `bellows.Script`. The engine sets `self.entity` before any callback runs.

| Callback | When |
|----------|------|
| `on_create(self)` | Once, after every script in the scene has been created (safe to look up other entities' scripts). |
| `on_update(self, dt)` | Every frame. `dt` is in seconds. |
| `on_fixed_update(self, dt)` | Every physics step (fixed timestep, default 60 Hz). Use it for forces. Here a moving body's `position` is where physics has it; in `on_update` it's where it's shown, between its last two steps when the scene's physics interpolation is on (Scene Settings → Physics → Interpolation, on by default). |
| `on_destroy(self)` | When the entity is destroyed or play stops. |
| `on_collision_enter(self, other)` / `on_collision_exit(self, other)` | Started/stopped touching `other` (an `Entity`). Both bodies need colliders; at least one must be dynamic. |
| `on_trigger_enter(self, other)` / `on_trigger_exit(self, other)` | `other` entered/left this trigger, or this entity entered/left a trigger. |
| `on_event(self, name, *values)` | An event sent by any script with `bellows.emit` (Python) or `trigger` (ForgeScript), this one included. |
| `on_reload(self)` | After the script's file was saved during play and its new code took over (hot reload, below). |

**Engine events.** Besides the events scripts send each other, the engine sends these to every script,
in both languages (Python's `on_event`, ForgeScript's `when <name> with ...`):

| Event | Values | When |
|-------|--------|------|
| `script error` | `message`, `file`, `line`, `stack`, `language`, `name` | A script raised an error (it is also logged as before). `file` is the script's asset path with forward slashes (`Scripts/player.py`), or just a file name for code outside the assets; `line` is 0 when unknown. `stack` is a list of the calls, innermost first, each `"file:line in function"` or `"file:line"` for code at the top of a file. `language` is `"python"` or `"forgescript"`; `name` is the Python exception's class (`"AttributeError"`), or `""`. An error raised while a `script error` handler runs is only logged, never sent again. |
| `scene loaded` | `name`, `path` | After `load_scene` has loaded a scene, to every script, kept ones included: the new scene's name and its asset path. New scripts have had `on_create` by then, so a kept player can find the new level's things. |
| `tween finished` | `entity`, `property`, `id` | A tween reached its end (see [Tweens](#tweens)). |
| `animation state changed` | `entity`, `state`, `previous` | An Animator's [state machine](#animation-state-machine) took a transition: the state it entered, and the one it left. |
| `timeline finished` | `entity`, `timeline` | A timeline that doesn't loop reached its end (see [`Timeline`](#timeline)). |
| *a timeline event's name* | `entity`, `timeline` | A timeline played past one of its event keys (see [Timelines](#timelines)). |
| `animation finished` | `entity`, `clip` | A clip that doesn't loop reached its end: a 3D model's (see [`Animator`](#animator)) or a sprite's (see [`SpriteAnimator`](#spriteanimator)). |
| *an animation event's name* | `entity`, `clip` | A clip played past one of its events: a moment of a 3D model's clip (see [Animation events](#animation-events)) or a frame of a sprite's. The event is sent under the name it was given, like `footstep` or `hit`. |
| `field changed` | `entity`, `field`, `now`, `before` | An entity script's Inspector field got a different value, after `on_create` (or `when created`), from any script or the Inspector during play: a HUD can show a player's health without checking it every frame. Sent after the script's line has finished, in the same frame. Setting the same value sends nothing. |
| `destination reached` | `entity`, `reached` | A [`NavAgent`](#navagent) stopped at the end of its path: `reached` is true at its destination, false when it can't get there and stopped as close as it could. |
| `link reached` | `entity`, `link` | A [`NavAgent`](#navagent) sets off over a [`NavLink`](#navlink) on its path: the agent and the link's entity (to play a jump or climb animation). |
| `link crossed` | `entity`, `link` | A [`NavAgent`](#navagent) has crossed a [`NavLink`](#navlink) and walks on. |
| `path ended` | `entity`, `path` | A [`PathFollower`](#pathfollower) reached an end of its path: the follower and the path's entity. With `end_mode` `"loop"` it comes each lap, with `"ping_pong"` at each turn, and with `"stop"` once, as it stops. |
| `debris landed` | `entity`, `position`, `speed` | A chunk of a [`ParticleEmitter`](#particleemitter) with `look` `"mesh"` and a collision hit something at least `min_impact_speed` hard for the first time: the emitter, where it hit (`Vec3`) and how fast it came in (m/s). Each chunk sends it once. |
| `effect finished` | `entity` | An [`Effect`](#effect) that doesn't loop reached its end and its last particle died. One made by `play_effect` removes itself right after. |
| `game quitting` | none | Once, just before a normal quit: the window closing, `quit()`, the end of a `--frames` run, and the editor's Stop. Never when `load_scene` changes the scene (`on_destroy` runs then too for what isn't kept, so it can't tell the two apart; `scene loaded` follows the change). Everything waits for the handlers to finish, so they can still save or use the network. A crash, or stopping a game window from the editor (which ends its program at once), sends nothing. |

ForgeScript:

```forge
when script error with message, file, line, stack, language, error_name
	say "{error_name or "Error"} at {file}:{line}: {message}"
end
```

Python:

```python
class CrashReporter(bellows.Script):
    def on_event(self, name, *values):
        if name == "script error":
            message, file, line, stack, language, error_name = values
            bellows.log(f"{error_name or 'Error'} at {file}:{line}: {message}")
```

**Exposed fields.** Class attributes with a type annotation of `bool`, `int`, `float`, `str`,
`Vec2`, `Vec3`, `Vec4` or `Entity` appear in the Inspector. Values edited there are saved with the scene and
assigned to the instance before `on_create`. An `Entity` field (`target: bellows.Entity = None`) holds
another entity of the same scene, picked in the Inspector from a list or dropped there from the
Hierarchy. The instance reads it as that `Entity`, or `None` when it's empty or the entity was deleted
(the Inspector then shows "Missing entity"). Duplicating, pasting or placing a prefab points a field
at the copy when the entity it holds was copied with it; one outside the copy stays as it was. After `on_create`, a field that gets a different value
(from any script, or the Inspector during play) sends [`field changed`](#script-lifecycle) to every
script.

`Script` also offers the shortcuts `self.transform` and `self.get_component(component)`.

**Time limit.** In the editor, a callback, a script's top-level code, or code typed in the Console that
runs for more than 10 seconds without returning is stopped with `KeyboardInterrupt` (which
`except Exception` doesn't catch), and the Console says why. This keeps a loop with no end from
freezing the editor, like ForgeScript's "ran too long" guard. Code that catches everything (a bare
`except:`) and keeps going is stopped again on every line it runs, a moment later. A script whose
callback was stopped still gets its next callbacks (a script whose top-level code was stopped doesn't
start). A single long call into C, such as `sum(range(10**10))`, is only stopped once it returns.
Automation that lets time pass with `bellows.editor.run_frames` is never stopped, and scripts run with
`--run-script` have no limit.

A shipped game has no limit, so a long load such as generating a world is never cut off; a game
played from the editor has the editor's. A game can set its own for the rest of its play:

| Function | Description |
|----------|-------------|
| `set_python_time_limit(seconds)` | Seconds Python may run without returning; `0` or `None` turns the limit off. The editor puts its 10 seconds back when play stops. |
| `python_time_limit()` | The current limit in seconds; `0.0` when there is none. |

**Hot reload.** Saving a `.py` or `.forge` script while the editor is playing swaps in its new code
within half a second, and the Console shows `Reloaded <file>`. A Python script's module runs again and
each running object switches to the new class: its attribute values (including Inspector fields) stay,
only the methods change, then `on_reload` runs. Attributes the new version first sets in `on_create`
don't exist on objects that were already running, so set defaults as class attributes. Saving a helper
module that scripts import reloads it and every script. A script with a mistake (a syntax error, an
exception while its module runs, a renamed class) keeps running its old version and the mistake goes
to the Console. ForgeScript scripts reload the same way and receive `when reloaded`
(see the ForgeScript guide).

## Math

### `Vec2`, `Vec3`, `Vec4`
Constructors: `Vec3()`, `Vec3(scalar)`, `Vec3(x, y, z)`, `Vec3((x, y, z))`.

| Member | Vec2 | Vec3 | Vec4 |
|--------|:----:|:----:|:----:|
| `x y` / `z` / `w` (read/write) | ✓ | ✓ | ✓ |
| `r g b a` (read/write) | | | ✓ |
| `+ - * /` (vector or scalar), unary `-` | ✓ | ✓ | ✓ (no unary `-`) |
| `+= -= *=` | | ✓ | |
| `length()`, `normalized()`, `dot(other)` | ✓ | ✓ | |
| `length_squared()`, `cross(other)`, `distance(other)`, `lerp(other, t)` | | ✓ | |
| `copy()`, indexing, `len()`, iteration, `==` | ✓ | ✓ | ✓ |

### `Quat`
`Quat()` (identity), `Quat(w, x, y, z)`, `Quat.from_euler(radians: Vec3)`,
`Quat.from_euler_degrees(degrees: Vec3)`, `Quat.from_axis_angle(axis: Vec3, radians)`.
Members: `w x y z`, `q1 * q2`, `q * vec3` (rotates the vector), `to_euler()`,
`to_euler_degrees()`, `normalized()`, `inverse()`, `slerp(other, t)`.

### Functions
`lerp(a, b, t)`, `clamp(value, low, high)`. `bellows.VERSION` is the engine version string.

## Time, input and logging

| Function | Description |
|----------|-------------|
| `delta_time()` | Seconds since the previous frame. |
| `time()` | Seconds of game time since play started; it stops while the game is paused. |
| `frame()` | Frames since play started. |
| `set_paused(paused=True)` / `is_paused()` | Pauses or resumes the game. While it is paused, physics, `time()` and scripts stop, except scripts marked **Run While Paused** (`ScriptComponent.run_while_paused`), whose `delta_time()` is the real frame time. The UI still answers and every script still gets UI events like `clicked`, so a pause menu works; turn on Run While Paused on its script if it waits or animates (the Inspector warns about a ForgeScript script whose UI handlers wait). ForgeScript waits hold the same way and carry on with the time they had left; a marked script's waits count down in real time. Audio keeps playing. A new scene (`load_scene`) starts unpaused. This is the game's own pause, separate from the editor's Pause button. |
| `set_time_scale(scale)` / `time_scale()` | The game's speed: `2` runs twice as fast, `0.5` at half speed, from `0.05` to `32` (`1` is normal; others raise `ValueError`, and `set_paused` stops the game). Physics, animation, navigation, particles and other effects, tweens, `delta_time()`, `time()` and ForgeScript waits all follow it, so a sped-up game plays out as it would at normal speed, in fewer frames. The UI, sound and `real_time()` keep real time. Each frame takes at most 5 physics steps for each 1x of speed (50 at 10x), so a PC that can't keep up falls behind instead of slowing to a crawl. It's `1` when play starts, and stays as it is across `load_scene`. |
| `step_paused(frames=1)` | While the game is paused (`set_paused`), runs that many frames of one physics step each (1/60 s of game time by default), starting next frame: physics, animation, scripts and `time()` move, then it stays paused. For stepping through what happens, a frame at a time. Raises `ValueError` when the game isn't paused, or for fewer than 1 or more than 10,000 frames. |
| `is_key_down(key)` / `is_key_pressed(key)` / `is_key_released(key)` | Held / went down this frame / went up this frame. `key` is a `Key` value (`Key.W`, `Key.Space`, `Key.LeftShift`, `Key.F1`, `Key.D0`…`Key.D9`, `Key.Up`, …) or its name as a string (`"W"`). |
| `is_mouse_down(button=MouseButton.Left)` / `is_mouse_pressed(...)` / `is_mouse_released(...)` | Mouse buttons: `MouseButton.Left`, `Right`, `Middle`, `Button3`, `Button4`. |
| `mouse_position()` | `Vec2` in viewport pixels, top-left origin. |
| `mouse_delta()` / `scroll_delta()` | Movement this frame (`Vec2`). |
| `viewport_size()` | Size of the game view in pixels (`Vec2`). |
| `is_action_down(action)` / `is_action_pressed(action)` / `is_action_released(action)` | Input actions by name (`"jump"`): down while any input bound to the action is held; pressed / released on the frame the action starts / ends. Unknown actions raise `ValueError`. |
| `action_names()` | The project's input actions, sorted by name. |
| `action_binding(action, side="keyboard")` | The input bound to the action on that side (`"keyboard"`: keys and mouse buttons, or `"gamepad"`), as `"Key:Space"`, `"Mouse:Left"` or `"Gamepad:A"`; `""` when it has none. |
| `binding_label(binding)` | A name to show players: `"Key:LeftShift"` is `"Left Shift"`, `"Mouse:Right"` `"Right Mouse"`, `"Gamepad:A"` `"Gamepad A"`. |
| `rebind_action(action, binding)` | Binds the input to the action in place of the one on its side, and saves it for the player (below). Another action that had the same input loses it, and its name is returned (`""` when none); the UI's own `ui_` actions keep theirs, so menus always work. Only while the game plays (outside play it raises an error). |
| `reset_controls()` | Puts every action back to the project's, and saves that for the player. Only while the game plays (outside play it raises an error). |
| `pressed_binding()` | The key, mouse button or gamepad button pressed this frame, as `"Key:W"`, even while the UI takes input; `""` when none was. For a controls screen of your own. |
| `is_gamepad_down(button)` / `is_gamepad_pressed(button)` / `is_gamepad_released(button)` | Buttons of the first gamepad by name: `"A"`, `"B"`, `"X"`, `"Y"`, `"LeftBumper"`, `"RightBumper"`, `"Back"`, `"Start"`, `"Guide"`, `"LeftThumb"`, `"RightThumb"`, `"DPadUp"`, `"DPadRight"`, `"DPadDown"`, `"DPadLeft"` (Xbox names; any capitalization). Unknown names raise `ValueError`. |
| `gamepad_connected()` | True while a gamepad is connected. |
| `ui_wants_pointer()` / `ui_wants_keyboard()` | True while the game UI is using the pointer (it is over a panel or button, a press started on one, or a modal canvas is shown) / the keyboard and gamepad (a modal canvas is shown). Input the UI uses reads as not held, pressed or released, so most games never need to ask. |
| `ui_focused()` / `ui_hovered()` / `ui_clear_focus()` | The UI entity with keyboard and gamepad focus / under the pointer (or `None`); takes focus away from the UI. |
| `save_screenshot(path="", max_width=1920)` | Saves what the player sees (the game camera's image, never editor overlays) and returns the file's full path. With HDR on, it's the picture an SDR screen would show. PNG, or JPEG (quality 85) for `.jpg`/`.jpeg`. `""` names it `Screenshots/<scene>-<date>-<time>.png`; relative paths are inside `user_folder()`; missing folders are created. A wider image is scaled down to `max_width` (0 keeps the full size). Raises `ValueError` before anything is drawn, for other formats, or when the file can't be written. |
| `user_folder()` | The game's own writable folder for saves, screenshots and reports: `%APPDATA%\MageCapBellows\Games\<project name>` on Windows, `~/.local/share/MageCapBellows/Games/<project name>` on Linux (`$XDG_DATA_HOME` if set; `BELLOWS_USER_DATA_DIR` overrides the base folder). |
| `log_folder()` | `user_folder()` plus `Logs`. A game playing in its own window (exported, or started with the editor's Play in a game window) writes its log there as `Game.log`, and keeps the last run's as `Game.previous.log`; lines logged before the project loaded are written to it too. If the old log can't be renamed (another copy of the game has it open), the new lines are added to the end of `Game.log`. Playing inside the editor logs to the Console and the editor's own `Editor.log` instead. |
| `save_data(name, value)` | Saves `value` as `user_folder()/Saves/<name>.json`, to read back in a later session; returns `False` (with a Console warning) when the file can't be written. `value`: `None`, bools, numbers, `str`, `Vec3`, and lists and dicts with text keys of these; an `Entity` (it only exists while the game plays), infinite numbers and other types raise `ValueError`. The file is written next to the old save and then renamed over it, so a crash never leaves half a save. `name`: 1 to 64 letters, digits, spaces, `-` and `_`, not starting or ending with a space and not a Windows device name (`CON`, `COM1`, ...); others raise `ValueError`. |
| `load_data(name, default=None)` | The value saved under `name`, or `default` when there is none. A save that can't be read is renamed to `<name>.damaged.json` with a Console warning, and `default` is returned, so a broken save never stops a game. Vectors come back as `Vec3`, numbers as floats. |
| `has_data(name)` / `delete_data(name)` | Whether a value is saved under `name` / deletes it (`False` when there was none). |
| `load_json(path)` | Reads a JSON data file from the Assets folder (`"Data/items.json"`, with `/` or `\`): objects become dicts (in file order), arrays lists, `null` `None`. For game data that ships with the game (item lists, dialogue, level tables): Export Game packs the whole Assets folder into the game (`Assets.bpak`), where it reads them the same way. Unlike `save_data`, it only reads. A file is read again only when it changes. Full paths, `..` and links that lead outside Assets raise `ValueError`, as do a missing file, one over 16 MB, JSON nested more than 256 deep, and JSON with a mistake (the message gives its line and column). In ForgeScript also `the data in (path)`. |
| `load_text(path)` | The same for a text file, as one `str` (a UTF-8 byte order mark is left out). |
| `real_time()` | Real-world seconds since January 1, 1970 (UTC). Unlike `time()`, it keeps counting while the game is closed, for things that happen while the player is away. |
| `emit(name, *values)` | Sends an event to every running script, right away and in the order the scripts were created: Python's `on_event(self, name, *values)` and ForgeScript's `when <name> with ...`. Values: `None`, bools, numbers (they arrive as floats), `str`, `Vec3`, `Entity`, lists and dicts with text keys; anything else raises `ValueError`. (A ForgeScript value Python can't read, such as a function, arrives as `None` with a Console warning.) Events that keep answering each other stop with a `ValueError` after 64 levels. Python only (ForgeScript uses `trigger`). |
| `log(*values)` / `log_warning(*values)` / `log_error(*values)` | Write to the Console (values are joined with spaces). `print()` also goes to the Console. |

In the editor, game input is only delivered while the Viewport has focus during play.

**Input actions** let a game ask for "jump" instead of naming keys, so the same script works with a
keyboard, a mouse and a gamepad, and players' controls can change without touching code. Set them
up in **Settings → Project → Input actions**: each action has a list of inputs (`Key:Space`,
`Mouse:Left`, `Gamepad:A`). New projects start with `move_left`, `move_right`, `move_forward`,
`move_back`, `jump`, `interact` and `pause` (WASD, the arrow keys, the D-pad, Space, E, Escape and
the matching gamepad buttons); **Add default actions** adds any that are missing. Every project also
has the actions the game UI navigates with, added when it is opened if they are missing: `ui_accept`
(Enter, gamepad A), `ui_cancel` (Escape, B), `ui_up`, `ui_down`, `ui_left`, `ui_right` (arrow keys,
D-pad), `ui_next` (Tab, right bumper; Shift+Tab goes back) and `ui_previous` (left bumper). The project file
stores them under `"Input": { "Actions": { "jump": ["Key:Space", "Gamepad:A"] } }`.

ForgeScript:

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

Python:

```python
if bellows.is_action_pressed("jump") and self.on_ground:
    self.body.add_impulse(Vec3(0, 5, 0))
```

## Scene and entities

| Function | Description |
|----------|-------------|
| `create_entity(name="Entity", parent=None)` | Creates an entity (with a Transform) and returns it. |
| `destroy(entity)` / `entity.destroy()` | Destroys the entity and its children (at the end of the frame during play). |
| `find_entity(name)` | First entity with that name, or `None`. |
| `find_tagged(tag)` | Every entity with the tag, parents before their children; an empty list when there are none. |
| `get_entity(id)` | Entity by its persistent ID (`entity.id`), or `None`. |
| `group(name)` | The Hierarchy group with that name (any letter case), or `None`. See Groups below. |
| `groups()` | Every Hierarchy group of the scene, in the order the Hierarchy shows them. |
| `create_group(name, icon="folder")` | Adds a group at the end of the list and returns it. The name is trimmed, 1 to 64 characters on one line, and not used by another group in any letter case; a scene has at most 256 groups. A bad name, a name in use or an unknown icon raises `ValueError`. |
| `get_entities(component=None)` | All entities, optionally only those with a component (`get_entities(bellows.RigidBody)` or `get_entities("RigidBody")`). |
| `instantiate(prefab, position=None, parent=None)` | Spawns a `.bprefab` and returns its root entity. |
| `primary_camera()` | The entity whose Camera is primary, or `None`. |
| `shake_camera(strength=0.3, seconds=0.4)` | Shakes the game camera's view, fading out over `seconds` (at most 10). Strength 1 moves it up to 0.15 m and turns it up to 1.5 degrees (at most 10). Only the picture moves: the camera's Transform, physics, `screen_to_world_ray` and saved scenes don't see it. A stronger shake replaces a weaker one (or what's left of it); a paused game holds it, and it ends with play. Out-of-range values raise `ValueError`; play mode only. |
| `play_effect(path, position)` | Plays a [`.beffect`](#effect) once at a world position, on an entity of its own (named after the file) that removes itself when the effect finishes; returns that entity. A missing or unreadable effect raises `ValueError`. |
| `play_effect_on(entity, path)` | The same, on an entity of its own under `entity`, so it follows it (a torch's flame, a spell on a hand). |
| `screen_to_world_ray(screen_position)` | `(origin, direction)` through a viewport pixel, or `None` without a camera. |
| `world_to_screen(world_position)` | `Vec2` pixel position, or `None` if behind the camera. |
| `scene_name()`, `is_playing()` | Current scene name; whether the game is running. |
| `load_scene(path)` | Switches to another scene at the end of the frame. Returns `False` if it does not exist. Entities marked `keep_across_scenes` stay, with their children, scripts (no second `on_create`), physics and playing sounds; everything else is destroyed (`on_destroy` runs). If the new scene has an entity with a kept entity's ID (the player placed in every level), the kept one stays and the scene's copy is left out. `time()` keeps counting (a kept ForgeScript script's `wait` finishes on time; a wait in a script that goes is cancelled), the game starts unpaused, and every script then gets `scene loaded`. A kept script still holding an entity from the old scene gets the usual "no longer exists" error when it uses it. At the end of the next frame, the old scene's models, materials, textures and skies that nothing uses any more are freed. |
| `free_unused_assets()` | Frees the models, materials, textures and skies that nothing uses any more. Without it, a model stays loaded until the game closes or `load_scene` changes the scene. Call it after changing models within a scene (setting `MeshRenderer.mesh` to one pet after another), so the ones no longer shown don't fill the graphics card's memory. It frees them at the end of the next frame, by when the model you just replaced has been let go, and the log says how many. Anything still shown, named by an entity of a live scene (a hidden UI image's picture, a sprite animation's frames), held in a variable, or asked for in the last two frames stays, and so do a script's own materials (`Material(...)`). One freed and used again is loaded from its file again. |
| `quit(exit_code=0)` | Quits the game (in the editor: stops play mode). |
| `is_fullscreen()`, `set_fullscreen(on)` | Whether the game fills the screen, and switching it: fullscreen goes to the monitor the window is mostly on, at its desktop resolution, and back to a window puts it where it was. Players can switch it with **Alt+Enter** or **F11** unless the project turns that off (**Settings → Project → Exported game window → Alt+Enter / F11**, for a game with its own fullscreen option); `set_fullscreen` works either way. `set_fullscreen` returns `False` where nothing can go fullscreen: playing in the editor's viewport (a game window started from the editor can), or a headless run. A project's **Fullscreen** setting still decides how the game starts. |
| `is_hdr_supported()` | Whether this screen can show HDR right now: an HDR monitor or TV with **Use HDR** on in Windows (**Settings → System → Display**). |
| `is_hdr()`, `set_hdr(on)` | Whether the game is shown in HDR, and switching it from the next frame, for a game's graphics menu. With HDR on, highlights go brighter than white while the rest of the picture looks as it does in SDR. `set_hdr` returns `False` where it can't change: `set_hdr(True)` on a screen without HDR, and anything while playing in the editor's viewport (the editor follows **Settings → Project → HDR display**; a game window started from the editor can). A project's **HDR** setting decides how the game starts. |
| `get_hdr_peak_brightness()` / `set_hdr_peak_brightness(nits)` | With HDR on, how bright the brightest highlights get, in nits (default 1000, kept from 400 to 10000), to match the player's screen. Returns `False` while playing in the editor's viewport. |
| `get_hdr_ui_brightness()` / `set_hdr_ui_brightness(nits)` | With HDR on, how bright white is in the UI, sprites and text, in nits (default 200, kept from 80 to 500 and never above the peak); the scene's shadows and midtones follow it. Returns `False` while playing in the editor's viewport. |
| `started_from_editor()` | `True` while the game plays in the editor: in its viewport, or in a game window the editor started. `False` in an exported game or a runtime started by hand. For tools that should behave differently while you develop (a crash reporter that ignores editor runs). |
| `get_gravity()` / `set_gravity(Vec3)` | Scene gravity (default `(0, -9.81, 0)`). |
| `get_render_scale()` / `set_render_scale(scale)` | How much of the view's width and height the scene is drawn at, then brought up to full size, for speed (1 = full size, 0.5 = half; kept from 0.5 to 1). For a game's graphics menu: Quality is about 0.67, Balanced 0.58, Performance 0.5. With TAA on, the detail is rebuilt over the frames. Sprites, text and game UI are drawn at full size. |
| `get_sharpness()` / `set_sharpness(amount)` | How much the picture is sharpened (0 to 1, default 0.25), when TAA is on or the render scale is below 1. |
| `raycast(origin, direction, max_distance=1000, ignore=None)` | First physics collider hit, as a `RaycastHit` (`entity`, `point`, `normal`, `distance`) or `None`. Play mode only. `ignore` is an entity the ray passes through, usually the caster: a ray that starts inside a collider hits it at distance 0, so a ground check from a player's middle passes its own entity: `ignore=self.entity` in a Python script (where `self` is the script), `raycast(my position, vector(0, -1, 0), 1.1, ignore: self)` in ForgeScript (1.9.0 and later; in order, `self` is the fourth value). From ForgeScript, every function, method and constructor here takes its values by these names too, including names that are ForgeScript words, like `parent:`, `to:`, `start:` and `end:` (2.0.2 and later). |
| `sphere_cast(origin, radius, direction, max_distance=1000, ignore=None, triggers=False)` | Sweeps a ball along `direction` and returns the first physics collider it meets, as a `RaycastHit` or `None`: a ray with a thickness, for a thrown ball's path, a wide bullet or "is there room to move here". Its `point` is where the ball touched, its `normal` faces back toward the sweep, and its `distance` is how far the ball went (0 when it starts touching something). Play mode only. `ignore` is an entity it passes through, usually the caster. Triggers don't stop it unless `triggers=True`. |
| `box_cast(origin, half_extents, direction, max_distance=1000, rotation=(0, 0, 0), ignore=None, triggers=False)` | The same, sweeping a box (half its size each way, turned by `rotation` in degrees, like an entity's). |
| `capsule_cast(origin, radius, height, direction, max_distance=1000, ignore=None, triggers=False)` | The same, sweeping an upright capsule: `height` is the whole capsule's (at least twice `radius`) and `origin` its middle, so it can ask where a character would stop before it moves. |
| `overlap_sphere(center, radius, ignore=None, triggers=False)` | Every entity whose physics collider is inside or touching a ball, as a list, nearest first and once each (an entity with several colliders or a ragdoll's parts counts once); empty when there are none. For explosions, "who's near me" and melee hits. Play mode only. `ignore` is left out of the list; triggers count only with `triggers=True`. Character controllers count. |
| `overlap_box(center, half_extents, rotation=(0, 0, 0), ignore=None, triggers=False)` | The same, for a box turned by `rotation` (degrees). |
| `overlap_capsule(center, radius, height, ignore=None, triggers=False)` | The same, for an upright capsule. |

### `Entity`

| Member | Description |
|--------|-------------|
| `id` | Persistent 64-bit ID (stable across saves). |
| `valid` / `bool(entity)` | `False` once destroyed. |
| `name` | Read/write. |
| `active` | Read/write, `True` to start (the Inspector's switch beside the name, saved in the scene). `False` leaves the entity and everything under it out of the game and the editor's view: nothing of theirs draws, collides (its rigid body leaves the simulation, and comes back at rest), sounds (a playing sound stops) or updates (animators, particles, nav agents, UI). Their scripts hold: no updates, and a `wait` under way picks up where it was when the entity is turned on again. A script that hasn't started yet starts, and gets `created`, the first time its entity is active. |
| `active_in_hierarchy` | Read-only. `False` when the entity or any parent is turned off; `active` is only the entity's own switch. |
| `keep_across_scenes` | Read/write. When true, the entity and its children stay when `load_scene` changes the scene (the Inspector's **Keep Across Scenes**, saved in the scene). A kept child of an entity that goes moves to the top level and stays where it is in the world. |
| `tags` | The labels the entity has (`["enemy", "boss"]`), in the order they were added; the Inspector's **Tags**, saved in the scene. Read-only: change it with the methods below. Tags label entities; groups (below) are how the Hierarchy is laid out. |
| `add_tag(tag)`, `remove_tag(tag)`, `has_tag(tag)` | `add_tag` returns `False` when the entity has the tag already, and `remove_tag` when it didn't. A tag is trimmed, 1 to 64 characters on one line, and matches exactly (letter case counts); an entity has at most 32. A tag that breaks these rules raises `ValueError`. |
| `group` | The Hierarchy group the entity is in, or `None`. A child is in its top-level ancestor's group. Read/write: setting a `Group` (or `None`) moves a top-level entity; setting it on a child raises `ValueError`. |
| `is_in_group(name)` | `True` when the entity, or its top-level ancestor, is in the group with that name (any letter case). |
| `position` | **World** position (read/write). |
| `local_position` | Position relative to the parent. |
| `rotation` | Local rotation as Euler angles in **degrees**. |
| `scale` | Local scale. |
| `forward`, `right`, `up` | World-space unit axes (forward is -Z). |
| `parent` | Read/write (`None` = root). Setting keeps the world transform; cycles raise `ValueError`. |
| `children`, `find_child(name)` | Direct children; recursive search by name. |
| `translate(delta)`, `rotate(degrees)`, `look_at(target, up=Vec3(0,1,0))` | Movement helpers (`rotate` is in local space). |
| `transform` | The `Transform` component. |
| `add_component(c)`, `get_component(c)`, `has_component(c)`, `remove_component(c)`, `components` | `c` is a component class (`bellows.RigidBody`) or name (`"RigidBody"`). `add_component` returns the component (existing or new); `get_component` returns `None` when missing. |
| `value` | A widget's value: a `UIToggle`'s `on`, a `UISlider`'s `value`, a `UIDropdown`'s `selected` or a `UITextInput`'s text (see Widgets). |
| `text`, `visible`, `interactable`, `focus()` | Everyday UI shortcuts: `text` is its `Text` component's text; `visible` is its `UIRect`'s (or `UICanvas`'s) visibility; `interactable` is its `UIRect`'s; `focus()` gives it keyboard and gamepad focus and returns `False` when it can't take it. An entity without the component they need raises `RuntimeError` naming the entity. |
| `script` | The running script instance (play mode), or `None`. |

### Groups

A group is a named folder in the Hierarchy that a scene's top-level entities are filed under; each
entity's children follow it. Groups never move, parent or hide anything: they are how a scene is laid
out, and scripts can use them to reach everything in one ("Docking", "Enemies"). They are saved in the
scene, kept in play mode, and on `load_scene` the groups of kept entities stay (a group of the same name
in the new scene is the same group).

| Member | Description |
|--------|-------------|
| `id`, `valid` | Its persistent ID; `valid` is `False` once it has been deleted. Using a deleted group raises `RuntimeError`. |
| `name` | Read/write, with the rules of `create_group`. |
| `note` | What the group is for, shown under its name in the Hierarchy (at most 200 characters). |
| `icon` | `folder`, `mountain`, `anchor`, `rocket`, `lightbulb`, `layout`, `music`, `camera`, `box`, `user`, `users`, `flag`, `star`, `swords`, `trees` or `house`. |
| `color` | Its icon's color, a `Vec3` of red, green and blue from 0 to 1. |
| `hidden_in_editor`, `locked_in_editor` | The Hierarchy's eye and lock: the editor's viewport doesn't draw the group's entities (meshes, lights, world text), or doesn't let a click there select them. Editor only: the game always shows them and they work as usual. Saved with the scene. |
| `entities()` | The top-level entities in the group, in Hierarchy order. |
| `all_entities()` | The same with everything under them, parents before their children. |
| `has_entity(entity)` | `True` when the entity, or its top-level ancestor, is in the group. |
| `add_entity(entity)`, `remove_entity(entity)` | Move a top-level entity into the group (from any other) or out of it, into none. `add_entity` returns `False` when it was already in it, `remove_entity` when it wasn't; a child raises `ValueError`. |
| `delete()` | Removes the group; its entities stay where they are, in no group. |

ForgeScript:

```forge
for each bay in group("Docking").entities() do
	bay.add_tag("open")
end
```

Python:

```python
for bay in bellows.group("Docking").entities():
    bay.add_tag("open")
```

In ForgeScript the same loop can also be written with the group phrases (Engine phrases, under
[Using the API from ForgeScript](#using-the-api-from-forgescript)). In a phrase, a name with no group
is an error that names the closest one, and `put` never makes a group; `group(name)` still gives
`nothing`:

```forge
for each bay in everything in group "Docking" do
	tag bay as "open"
end
```

## Components

Component objects are lightweight views: keep the entity and call `get_component` again rather
than storing components for a long time.

### `Transform`
`position` / `translation` (local, `Vec3`), `rotation` (local Euler, **radians**),
`rotation_degrees`, `quaternion` (`Quat`), `scale`, read-only `world_position`, `forward`, `right`, `up`.

### `MeshRenderer`
`mesh` (asset path: `.gltf`/`.glb` or `Builtin/...`), `material` (asset path, `Material` object or
`None` for the mesh's own materials), `color` (`Vec4`: this entity's color, saved with the scene; other
entities with the same mesh or material keep theirs. Without a `material`, it colors every material of the
mesh, as `set_material_color` does for one; with a `material`, it colors that material on this entity, the
Inspector's **Color** row under it, and the material itself is left alone. Reading it gives the color the
mesh's first material, or the `material`, is drawn in), `cast_shadows`, `visible`.

To color one part of a model for one entity (a goblin's skin, while its clothes and eyes keep theirs),
name the material: `material_names` lists the mesh's own materials, `set_material_color(material, color)`
sets that material's color on this entity (`None` gives back the mesh's color) and
`material_color(material)` reads it. Other entities with the same mesh keep their colors, the color is
saved with the scene, and the Inspector edits the same colors: a mesh with one material (a built-in shape,
a one-material model) has a **Color** row under **Visible**, and a model with several has a **Material
Colors** list (right-click a color for **Use the mesh's color**). The color replaces the material's base color and is
still multiplied by its texture, so a white or gray base texture takes it best. It applies to the mesh's
own materials, so it isn't used while `material` is set. A name the mesh doesn't have raises `ValueError`
listing the ones it has.

ForgeScript:

```forge
set skin to [0.45, 0.7, 0.35, 1.0]
my get_component("MeshRenderer").set_material_color("Skin", skin)
```

Python:

```python
skin = bellows.Vec4(0.45, 0.7, 0.35, 1.0)
self.entity.get_component(bellows.MeshRenderer).set_material_color("Skin", skin)
```

To hide one piece of a model on one entity (a sword the character has put away, a helmet it took off),
name the piece: `part_names` lists the mesh's pieces (its glTF nodes, by name: `"Body"`, `"Sword"`;
a node with no name is `"Part 3"`, counting from 1), `hide_part(part)` stops drawing it, `show_part(part)`
draws it again and `is_part_visible(part)` says which. Other entities with the same mesh still draw it,
the hidden pieces are saved with the scene, and the Inspector edits the same list: a model of several
pieces has a **Pieces** list with a switch for each. A hidden piece isn't drawn, casts no shadow and
can't be picked; its colliders, if any, stay. A name the mesh doesn't have raises `ValueError` listing
the ones it has.

ForgeScript:

```forge
set sheath to my get_component("MeshRenderer")
sheath.hide_part("Sword")
```

Python:

```python
sheath = self.entity.get_component(bellows.MeshRenderer)
sheath.hide_part("Sword")
```

Mesh Renderers that show the same mesh with the same material are drawn together, in one instanced draw
call per part, so a thousand identical crates cost about as much to draw as a few. An entity with its own
material (from `color`, `set_material_color` or its own `material`) is drawn in a batch of its own.

### `MeshInstances`
Draws many copies of one mesh from one entity: props, trees, a city's buildings. Each copy is placed
relative to the entity, all copies share `mesh` and `material`, every copy is culled on its own, and the
ones in view are drawn in instanced batches. Copies are only drawn: they have no colliders, and clicking
one picks the entity.

`mesh`, `material` (as for `MeshRenderer`; one material for every copy), `cast_shadows`, `visible`, and
read-only `instance_count`. `add_instance(position, rotation=Vec3(0, 0, 0), scale=Vec3(1, 1, 1))` adds a
copy (rotation in degrees) and returns its index; `set_instance(index, position, rotation, scale)` places it
again; `instance_position(index)`, `instance_rotation(index)` (degrees) and `instance_scale(index)` read it;
`remove_instance(index)` removes it (the copies after it move down one) and `clear_instances()` removes them
all. An index past the end raises `ValueError` saying how many copies there are. One entity holds up to a
million copies; they're saved with the scene. The Inspector lists the first 50 to place by hand, with
**Add Copy** and right-click **Remove Copy**.

ForgeScript:

```forge
set trees to my get_component("MeshInstances")
for x from 0 to 99 do
	for z from 0 to 99 do
		trees.add_instance(vector(x * 4.0, 0.0, z * 4.0), vector(0.0, (x * 37 + z * 11) % 360, 0.0))
	end
end
```

Python:

```python
trees = self.entity.get_component(bellows.MeshInstances)
for x in range(100):
    for z in range(100):
        trees.add_instance(bellows.Vec3(x * 4.0, 0.0, z * 4.0), bellows.Vec3(0.0, (x * 37 + z * 11) % 360, 0.0))
```

### `Terrain`
Heightmap ground: a square `size` meters across, centered on the entity, whose shape, painted layers and
holes are kept in a `.bterrain` file. It draws in chunks of 64 cells (each culled on its own), casts and
takes shadows, and is static ground for physics without a `RigidBody`: bodies and characters stand on it,
fall through its holes, and rays hit it. Positions given to its methods are world positions; sizes are in
meters.

`terrain` (the `.bterrain` path; empty for a flat terrain that lasts while the game runs), `size`
(1 to 100000 meters), `cast_shadows`, `visible`, `collision`, and read-only `resolution` (cells along a
side; the grid has one more height than that each way) and `layer_count`.

| Method | Description |
|--------|-------------|
| `height_at(position)` | The ground's world height under a position (its y is ignored); past an edge, the edge's. |
| `normal_at(position)` | The ground's up direction at the grid point nearest a position. |
| `sculpt(position, radius, amount)` | Raises the ground `amount` meters at the center, less towards `radius`; a negative amount digs. |
| `smooth(position, radius, strength=0.5)` | Evens out bumps, `strength` (0 to 1) of the way at the center. |
| `flatten(position, radius, height, strength=1)` | Moves the ground towards a world height. |
| `paint(layer, position, radius, strength=1)` | Paints a layer; the others fade where it goes on. |
| `set_hole(position, radius, hole=True)` | Cuts holes in the cells within the radius (`hole=False` fills them). |
| `grid_height(column, row)`, `set_grid_height(column, row, height)` | One grid point's height, for making ground from code; column and row are from 0 to `resolution`. |
| `add_layer(albedo="", tint=(1, 1, 1), tile_size=4, normal="")` | Adds a texture layer (an image, a tint, or both) that repeats every `tile_size` meters, up to 8; returns its index. |
| `set_layer(index, albedo, tint, tile_size, normal)`, `layer_albedo(index)`, `layer_tint(index)`, `layer_tile_size(index)`, `remove_layer(index)` | Change, read and remove layers. |
| `save()`, `create_file(path, resolution=256)` | Save the terrain to its file, or make a new flat one (16 to 4096 cells a side) and show it. Editor only: they raise `ValueError` while the game runs. The file, and `terrain`, must be inside the project's assets. |

Changes a script makes while the game runs go to the running game's own copy, never the file, so the
edited scene comes back as it was. Bad values (a layer or grid point that isn't there, a size out of range,
a path that isn't a `.bterrain`) raise `ValueError` saying what's allowed.

ForgeScript:

```forge
set house to find_entity("House")
set ground to my get_component("Terrain")
set rock to ground.add_layer("Textures/Rock.png", [1, 1, 1], 6)
ground.sculpt(vector(40, 0, 25), 30, 12)
ground.paint(rock, vector(40, 0, 25), 12)
set house.position to vector(10, ground.height_at(vector(10, 0, 5)), 5)
```

Python:

```python
ground = self.entity.get_component(bellows.Terrain)
rock = ground.add_layer("Textures/Rock.png", (1, 1, 1), 6)
ground.sculpt(bellows.Vec3(40, 0, 25), 30, 12)
ground.paint(rock, bellows.Vec3(40, 0, 25), 12)
house.position = bellows.Vec3(10, ground.height_at(bellows.Vec3(10, 0, 5)), 5)
```

### `VoxelTerrain`
Ground made of voxels: a box `grid_size` voxels across, `voxel_size` meters each, centered on the entity
across x and z with its bottom at the entity. Each voxel is air (0) or a material, numbered from 1 in the
terrain's materials list; the voxels are kept in a `.bvoxel` file. Without a file the terrain is a grid of
its own, a floor a quarter of its height deep of material 1, that lasts while the game runs. It draws as
cubes (`style` `"blocky"`) or as a rounded surface through the voxels (`"smooth"`), in chunks of 32 voxels
a side that are rebuilt only where voxels change, casts and takes shadows, and is static ground for
physics without a `RigidBody`: bodies stand on it, fall into what's dug, and rays hit it, naming its entity.
Positions given to its methods are world positions; sizes are in meters.

Each material has a color, which tints its images, an image for surfaces facing up (`top`), one for the
sides (empty: the top's) and one underneath (empty: the side's), so grass can be green on top and dirt at
the sides, and a number of `hits` that break one of its voxels. A texture repeats once a voxel. On a
smooth terrain, `fill_sphere` and `dig_sphere` give round surfaces and `fill_box` and `dig_box` flat ones.

`voxels` (the `.bvoxel` path), `grid_size` (a `Vec3` of voxels along x, y and z: 1 to 512, 256 and 512;
set it only in the editor and only without a file), `voxel_size` (0.05 to 100 meters), `style`,
`cast_shadows`, `visible`, `collision`, `nav_rebuild`, `debris_amount` (0 to 16), `debris_size` (0.01 to 10
meters across) and `debris_lifetime` (0.1 to 60 seconds), and read-only `material_count` and `solid_count`
(voxels that aren't air).

While the game runs, in a scene with a navmesh, the navmesh under voxels that change bakes again on its own:
once digging pauses for about a third of a second, the 32-meter tiles under the changed chunks bake one at a
time on the job system's workers, so steady digging doesn't stutter. `nav_rebuild = False` turns that off for
a terrain agents don't walk on; `rebuild_navmesh` bakes an area now. Voxels that `dig_sphere`, `dig_box` and
`damage` empty while the game runs make debris: `debris_amount` chunks for each voxel (0, the default, for
none), from an emitter per material made under the terrain (named `Debris: <material>`), as mesh debris
that tumbles, bounces off the ground and settles. A material's chunks are small cubes that look like it,
or the model `set_debris_mesh` gives it (scaled so its longest side is `debris_size`).

| Method | Description |
|--------|-------------|
| `get_voxel(position)` | The material number of the voxel at a position: 0 for air, and outside the grid. |
| `set_voxel(position, material)` | Makes that voxel a material (0 for air), whole; `False` outside the grid. |
| `fill_sphere(position, radius, material)`, `dig_sphere(position, radius, debris=None)` | Fill or empty a ball; `True` when any voxel changed. `debris` (0 to 16 chunks a voxel) overrides the terrain's `debris_amount` for this dig. |
| `fill_box(corner, other, material)`, `dig_box(corner, other, debris=None)` | Fill or empty the box between two corners. |
| `damage(position, amount=1, debris=None)` | Hits that voxel; once its material's `hits` are used up it breaks into air, and this returns `True`. |
| `debris_mesh(material)`, `set_debris_mesh(material, mesh)` | The model a material's debris chunks are (a `.glb` or `.gltf`); empty for small cubes that look like the material. |
| `rebuild_navmesh(corner=None, other=None)` | Bakes the navmesh again under the box between two corners, or under the whole terrain, now (on the workers: the new navmesh takes over a few frames later). Raises `ValueError` when it can't start. |
| `hits_left(position)` | How many more hits break that voxel (0 for air). |
| `raycast(origin, direction, max_distance=100)` | The first solid voxel along a ray, as a `RaycastHit` (where the ray met it and the face's outward `normal`), or `None`. It needs no physics, so it works in the editor too. |
| `voxel_center(position)` | The middle of the voxel at a position. |
| `generate(seed, hill_height=8, bumpiness=0.5, caves=0.3, top_depth=1, middle_depth=3)` | Fills the whole grid with land, the same every time for the same seed: hills about 40 percent of the way up the grid, rising and falling up to `hill_height` voxels from valley to top (0 to 256), long and gentle at `bumpiness` 0 and small and rough at 1; `top_depth` voxels of material 1 (grass) at the surface, `middle_depth` of material 2 (dirt) under it, and material 3 (stone) below (0 to 64 each, measured across the slope, so on a hillside the layers reach further down; with fewer materials the last one stands in); and tunnels through the stone from `caves` 0 (none) to 1 (much of it hollow), never through the bottom layer. A smooth terrain gets a smooth surface. It clears all damage. The Inspector's **Generate** does the same in the editor. |
| `add_material(name, color=(1, 1, 1), top="", side="", bottom="", hits=1)` | Adds a material (up to 255) and returns its number. |
| `material_number(name)`, `material_name(material)` | A material's number by name (0 when there's none), and its name. |
| `save()`, `create_file(path)` | Save the voxels to the terrain's file, or save the voxels it shows now to a new `.bvoxel` file and show that. Editor only: they raise `ValueError` while the game runs. The file, and `voxels`, must be inside the project's assets. |

Changes a script makes while the game runs go to the running game's own copy, never the file. Bad values (a
material number that isn't there, a radius of 0, a style other than the two) raise `ValueError` saying
what's allowed.

ForgeScript:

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

Python:

```python
ground = self.entity.get_component(bellows.VoxelTerrain)
gold = ground.add_material("Gold", (1, 0.8, 0.2), top="Textures/GoldOre.png", hits=4)
hit = ground.raycast(self.entity.position, self.entity.forward, 6)
if hit is not None:
    if ground.damage(hit.point - hit.normal * 0.5):
        print("Broke it")
    # Build on the face that was hit.
    ground.set_voxel(hit.point + hit.normal * 0.5, gold)
```

### `Animator`
Plays the animation clips of the entity's skinned model (its `MeshRenderer`'s `.gltf`/`.glb` mesh,
with a skeleton), one at a time. Clips run in game time, so `set_paused(True)` holds them.

A model with no skin whose clips move its parts (MageCap Forge's Foundry doors, sails and wheels, or
any glTF that animates its nodes) plays the same way: each part a clip moves acts as a bone named
after its node, and the parts under it move with it. Parts nothing moves stay where they are. A
skinned character's file can mix the two: clips that move nodes outside its skeleton (a block built
beside it, or the character as a whole) add those nodes as bones too, so one Animator plays both.

| Member | Description |
|--------|-------------|
| `start_clip`, `play_on_start` | The clip or [blend space](#blend-spaces) played when the game starts (empty plays the model's first clip). |
| `loop` | When off, a clip stops at its end, holds its last pose and sends `animation finished`. A clip whose file says whether it loops plays as its file says, whatever `loop`, a layer's or a state's Loop are: a glTF animation's `extras.magecapFoundry.loop` (`true` or `false`, as Foundry writes it), or a name ending in `-loop` (Godot's convention; the `-loop` is dropped, so `"Spin-loop"` is played as `"Spin"`). |
| `speed` | Times as fast, from -10 to 10; negative plays backward. Other values raise `ValueError`. |
| `time` | Seconds into the clip, held to its length. Set it to 0 to start the clip over. |
| `root_motion`, `root_bone`, `vertical_root_motion` | [Root motion](#root-motion): the root bone's movement moves and turns the entity, and the model plays in place. `root_bone` is the bone it follows (`""`: the skeleton's first root bone); `vertical_root_motion` takes up and down too. |
| `clip`, `playing`, `length` | Read-only: the clip or blend space playing or held (`""` for none, the rest pose), whether it moves, its length in seconds (a blend space's: one round at its parameters' values now). |
| `clips`, `bones` | Read-only: the model's clip names in file order, and its bone names, parents first. |
| `play(clip, fade=0.2)` | Plays a clip, fading from the current pose over `fade` seconds (0 cuts, at most 10). Asking for the clip that's already playing changes nothing (a paused one resumes), so it's safe every frame for a looping clip. A clip that doesn't loop and has ended starts over, and sends `animation finished` again at its end. An unknown clip raises `ValueError` listing the clips. Only while the game is playing. |
| `parameters`, `blend_spaces` | Read-only: the animation parameters' names, and the blend spaces' names. See [Blend spaces](#blend-spaces). |
| `parameter(name)`, `set_parameter(name, value)` | A parameter's value now (a flag or trigger: 1 or 0), and setting a number or flag parameter (blend spaces and transitions read it from this frame on). An unknown name, a trigger, or a value that isn't an ordinary number raises `ValueError`. |
| `set_flag(name, value)`, `trigger(name)`, `reset_trigger(name)` | Turn a flag parameter on or off; set a trigger (it stays set until a transition that tests it is taken, which uses it up), or clear one no transition has used. Another type of parameter raises `ValueError`. |
| `state`, `states` | Read-only: the [state machine](#animation-state-machine)'s state now (`""` for none), and its states' names. `play(state)` goes to a state, crossfading over `fade`. |
| `layers` | Read-only: the layers' names, in the order they apply. See [Animation layers](#animation-layers). |
| `play(clip, fade=0.2, layer="")` on a layer | With a layer's name, the clip plays on that layer, over the Animator's own clip. A layer showing nothing fades in over `fade` seconds; one already playing crossfades. An unknown layer raises `ValueError` listing the layers. |
| `stop_layer(layer, fade=0.2)` | Fades the layer out over `fade` seconds, then stops its clip, so the pose under it shows again. |
| `layer_clip(layer)` | The clip a layer plays, or `""` when it shows nothing (or is fading out). |
| `layer_weight(layer)`, `set_layer_weight(layer, weight)` | How much of a layer's clip shows, 0 to 1 (0.5 is halfway between the pose under it and the clip). Other values raise `ValueError`. |
| `events(clip="")` | A clip's events as `[time, name]` pairs in time order (`""` for the clip playing). See [Animation events](#animation-events). An unknown clip raises `ValueError`. |
| `stop()`, `pause()`, `resume()` | `stop` holds the current pose; `pause` and `resume` hold it and let it go on. |
| `bone_position(bone)`, `bone_rotation(bone)` | A bone's world position and rotation (degrees, like `rotation`) where it's drawn this frame (layers, root motion and IK included), to put something in a hand. |
| `clip_sources` | Other models whose clips also play on this skeleton, like `["Models/Animations.glb"]` ([retargeting](#retargeting)). At most 16; an empty path raises `ValueError`. |
| `ik_chains` | Read-only: the [IK chains](#inverse-kinematics-ik)' names, in the order they apply. |
| `set_ik_target(chain, target)`, `ik_target(chain)` | Points a chain at an entity (it follows it) or a `Vec3` point in the world; `None` lets go of the entity and keeps the last point. `ik_target` gives the entity, or the point. An entity in another scene, or any other value, raises `ValueError`. |
| `ik_weight(chain)`, `set_ik_weight(chain, weight)` | How much of the solved pose shows, 0 to 1: 0 is the clip's pose, 1 the target reached. Change it over time to ease a reach in and out. Other values raise `ValueError`. |
| `ik_bend(chain)`, `set_ik_bend(chain, bend)` | Which way a Two Bone chain's knee or elbow bends without a pole: `"AsAnimated"`, `"Forward"` (knees) or `"Backward"` (elbows), as the Inspector's **Bend**. Other values raise `ValueError`. |
| `ik_grounded(chain)` | Whether a foot placement chain found ground under its foot this frame. |

An unknown chain's name raises `ValueError` listing the Animator's chains.

When a clip that doesn't loop reaches its end (or its start, played backward), every script gets
**`animation finished`** with the entity and the clip's name: `on_event(self, name, entity, clip)`,
or ForgeScript's `when animation finished with who, clip` (and `wait for animation finished`).

#### Preparing a rigged model
A model animates when its meshes are skinned to one skeleton (a glTF skin) with up to 256 bones and 4
bone influences per vertex. The import log tells you what it couldn't use, one line each:

* **Shape keys (morph targets)** aren't played: drive faces and shapes with bones.
* **More than 4 bone influences** on a vertex (a second set of joints and weights): only the first 4
  count. Limit influences to 4 when exporting, so the engine matches your modeling app.
* **A mesh bound to another armature** doesn't move: bind every deforming mesh to one armature.
* **Keys on objects that aren't bones** (an animated armature object or mesh object) are left out:
  animate bones only.

A mesh with no skin of its own that sits under a bone (a hat on the head, a sword in the hand) follows
that bone, and the log says so. A clip that loops but doesn't end on the pose it starts with pops once
per loop: the Animator's card names the bone and how far off it is (for example `Loop seam: "Hips"
ends 3 degrees away from where it starts`), so make the clip's last frame match its first.

#### Animation state machine
With **states**, an Animator plays its start state when the game starts and moves between states by
**transitions**, so scripts set parameters (`set_parameter("speed", 3)`, `set_flag("grounded", True)`,
`trigger("jump")`) instead of choosing clips. Edit it in the **State Machine** panel (**View → State
Machine**, or **Open State Machine** in the Animator's card), which shows the selected entity's states
as boxes and transitions as arrows; while the game or the Preview runs, the state it's in is lit, with
how far its clip has played.

* Right-click the graph to add a state; right-click a state for **Make Transition** (then click the state
  it goes to), **Set as Start State** and **Delete State**. **Any State** makes a transition from every
  state. Drag states to arrange them; drag with the right or middle button to move around; Delete removes
  the selected state or transition. Everything is undoable.
* A **state** has a name, a **Motion** (a clip or blend space, or nothing), a **Speed** (the Animator's
  Speed scales it too) and **Loop**. Up to 64 states.
* A **transition** has a **Fade** (seconds of crossfade), an optional **Exit Time** (it waits until the
  state's clip has played that far: 0.5 halfway, 1 its end, 2 twice round) and **conditions** on
  parameters, which must all hold: a number *is above*, *is below*, *is* or *is not* a value; a flag *is
  on* or *is off*; a trigger *is set*. With no conditions and no exit time it's taken at once.
* **Parameters** have a type, set in the Animator's card: **Number**, **Flag** (on or off) or **Trigger**
  (set by a script and used up by the transition that tests it). In the Preview, a trigger's button sets
  it, to try the transitions that use it.
* Each frame, at most one transition is taken: the state's own first, then those from any state, each in
  the order they were made. Then every script gets **`animation state changed`** with the entity, the
  state entered and the state left.
* `play(state)` from a script goes to a state; playing a clip or blend space by name leaves the machine
  (`state` is then `""`) until a script plays a state again.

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

#### Root motion
Clips made to walk, run or turn move the character's root bone (often the hips) across the floor. Played
as they are, the model walks away from its entity and snaps back when the clip loops. With **Root
Motion** on (the Animator's card, or `root_motion = True`), that movement moves and turns the
**entity** instead, and the model plays in place, so feet don't slide and the entity's position is
where the character really is.

* **Root Bone** is the bone it follows; the default is the skeleton's first root bone. Pick the hips
  for a model whose root bone stays still and whose hips carry the movement.
* Only movement along the ground and the turn about up are taken; the model keeps its own bob and
  lean. **Vertical Motion** takes up and down too (a jump or climb that moves the entity up).
* An entity with a **dynamic Rigid Body** is moved by its velocity (along the ground, and up and down
  with Vertical Motion; otherwise gravity keeps its own), so it still collides and falls. Any other
  entity is placed, together with its kinematic body if it has one.
* It follows the Animator's own clip, blend space or state (layers on top don't move the entity), and
  works with speed, playing backward and looping. The editor's Preview plays in place without moving
  the entity.

#### Retargeting
An animation pack made for another character can play on yours. In the Animator's card, **Clips From
Other Models → Add Model** picks a model; its clips join the Animator's own (`clips` lists them after
the mesh's own, and a name the mesh already has keeps the mesh's clip). They play everywhere a clip
does: the Clip, blend spaces, states, layers and `play`.

* **Bones match by name**, ignoring a rig's prefix (whatever comes before the last `:` or `|`, as in
  `mixamorig:Hips`), capitals, spaces and underscores. The card shows how many of your skeleton's
  bones matched. **Map Bone** pairs a bone whose name differs ("their `Pelvis`" to your `Hips`).
* Each matched bone takes the other bone's turn away from its rest pose, in the model's space, so rigs
  whose bones point their axes different ways still move alike. Unmatched bones keep their rest pose.
* The hips (the topmost matched bone the clip moves) also take its movement, scaled to how tall your
  skeleton stands against the other; every bone keeps its own length.
* Both skeletons should be made in the same rest pose (both in a T-pose, or both in an A-pose).
* A retargeted clip's events come from the other model, and are edited there.

#### Inverse kinematics (IK)
IK bends the pose the clips and layers made so a bone reaches something in the world. An Animator's
**IK** chains (in its Inspector card, **Add IK Chain**) apply in order, each on the pose the ones before
it left:

* **Two Bone:** a limb reaches. Pick its **End Bone** (a hand or a foot): it goes to the target, its
  parent (the elbow or knee) bends, and its grandparent (the shoulder or hip) swings. The bones keep
  their lengths; out of reach, the limb straightens toward the target. The hand or foot keeps the turn
  the clip gives it. A **Pole** entity picks the way the elbow or knee points. Without one, **Bend**
  decides: **As Animated** bends it the way the clip does (a straight limb bends toward the way the
  model faces, as knees do); **Forward** pushes it toward the character's front, for knees, and
  **Backward** toward its back, for elbows. The push is a fifth of the upper bone's length, so a clear
  bend in the clip still shows, but a leg the clip holds nearly straight, or bowed out to the side,
  bends forward onto a step instead of out or back. Foot chains usually want Forward.
* **Look At:** one bone (a head, an eye, a turret) turns so its **Forward Axis** points at the target,
  at most **Max Angle** degrees from where the clip points it.
* **Foot Placement** (Two Bone): in the game, the target is the ground under the foot, found by a
  raycast down from the clip's foot, at most **Ground Range** above or below it. The foot keeps the
  height the clip lifts it to, so steps still lift, and **Align To Ground** tilts it to the slope.
  No ground in range, the foot stays where the clip has it; ground above the range lifts the foot
  only as far as the range. **Auto Range** (on for new chains) makes Ground Range a quarter of the
  leg's length (thigh and shin, times the entity's scale): 5 cm for a 21 cm goblin leg, 22 cm for
  a 90 cm human one. Further than that, the leg bends past what most rigs' skin weights were made
  for and the mesh deforms; taller steps are the character controller's to climb, moving the whole
  body. With **Lower Hips** on, the hips (the skeleton's first root bone) come down as far as the
  lowest foot needs to reach a step down, at most the Ground Range.
* A chain's **Target** is an entity, or, with none, **Target Position** in the world. **Weight**
  blends between the clip's pose (0) and the target reached (1).
* The Preview shows IK with its targets in the editor; foot placement needs the physics of a running
  game.

ForgeScript:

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

Python:

```python
class Reach(bellows.Script):
    def on_update(self, dt: float) -> None:
        animator = self.entity.get_component(bellows.Animator)
        door = bellows.find_entity("Door Handle")
        animator.set_ik_target("Right Hand", door)
        near = (door.position - self.entity.position).length() < 1.5
        weight = animator.ik_weight("Right Hand")
        animator.set_ik_weight("Right Hand", min(1.0, weight + dt * 4) if near else max(0.0, weight - dt * 4))
```

#### Blend spaces
A blend space blends clips by one or two **parameters**: walk to run by `speed`, or forward, backward and
sideways steps by `speed` and `direction`. Play it by name, like a clip (`play("Locomotion")`), on the
Animator or on a layer, and set its parameters as the game runs (`set_parameter("speed", 3.2)`).

In the Animator's Inspector card:
* **Parameters**: each has a name and the value it starts the game with (the Preview uses it too, so
  dragging it shows the blend). Up to 32. Renaming one renames it in the blend spaces that read it.
* **Blend Spaces**: each has a name, **Dimensions** (1D or 2D), the parameter for x (and y), and
  **points**: a clip and where it sits (up to 32). The graph shows the points, the parameters' values
  now as a ring, and each point's dot grows with how much its clip shows. Up to 16 spaces.

A 1D space blends the two points either side of the parameter's value (past either end, the end
point shows alone). A 2D space places any number of points anywhere and blends them by gradient bands:
each point shows alone at its own place, and in between the clips share. The clips keep in step: one
round of the space takes each clip once round, so a walk's and a run's footfalls line up, and the
round's length goes from the walk's to the run's as the blend moves. A space sends the
[events](#animation-events) of the clip that shows most, under that clip's name; `animation finished`
names the space.

ForgeScript:

```forge
when update with delta
	set body to my get_component("RigidBody")
	set animator to my get_component("Animator")
	animator.set_parameter("speed", body.velocity.length())
	animator.play("Locomotion")
end
```

Python:

```python
class Hero(bellows.Script):
    def on_update(self, dt):
        body = self.entity.get_component("RigidBody")
        animator = self.entity.get_component("Animator")
        animator.set_parameter("speed", body.velocity.length())
        animator.play("Locomotion")
```

#### Animation layers
Layers play clips over the Animator's own, on part of the skeleton or all of it: an upper body that
shoots while the legs run, a head that turns, a flinch over whatever plays. Add them in the Animator's
Inspector card, under **Layers** (up to 8). Each layer has:

* **Name**: what scripts call it, unique on the Animator.
* **Clip**: played on the layer when the game starts; **None** waits for a script.
* **Blend**: **Override** (its bones take the clip's pose) or **Additive** (the clip's movement from its
  first frame is added to the pose under it: a breath, a flinch, recoil).
* **Weight** (0 to 1), **Loop** and **Speed**, like the Animator's own.
* **Mask**: the bones it moves, each with every bone under it (**Add Bone**; up to 64). With none, it
  moves the whole skeleton.

Layers apply in order, each over the pose the ones before it made; the arrows move a layer earlier or
later. Each layer's clip sends its own [events](#animation-events) and `animation finished`. The editor's
Preview plays the layers' start clips too, and `bone_position` and `bone_rotation` include them.

ForgeScript:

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

Python:

```python
class Soldier(bellows.Script):
    def on_update(self, dt):
        animator = self.entity.get_component("Animator")
        if bellows.is_key_pressed("F"):
            animator.play("Shoot", fade=0.1, layer="Upper Body")

    def on_event(self, name, *values):
        if name == "animation finished" and values == (self.entity, "Shoot"):
            self.entity.get_component("Animator").stop_layer("Upper Body")
```

#### Animation events
An animation event is a moment of a clip that scripts hear about as the clip plays past it: a
`footstep` as a foot lands, `hit` on the frame a sword connects. Each is sent to every script under its
own name, with the entity and the clip's name: ForgeScript's `when footstep with who, clip`, or Python's
`on_event(self, name, entity, clip)`. Events are part of the clip, so every Animator playing it sends
them; they're saved with the model in its `<model>.bimport` file beside it.

Add them in the Animator's Inspector card, under **Events**, for the clip shown (the Preview's clip, or
the start clip): the strip shows the clip with a tick for each event, and with **Preview** on, the time
playing; click or drag on it to look at any moment. **Add Event** adds one at the moment the preview
shows; type its name, drag its time, or remove it with its **X**. A name is 1 to 64 characters; a clip
holds up to 256 events. Times past the clip's end are held to it. The engine's own event names
(`animation finished`, `collided`, `update`, `clicked` and the rest) can't name an animation event:
scripts listening for them would get an animation's values instead.

* Forward, an event is sent when the clip's time reaches it; backward (negative `speed`), when the time
  comes down to it. An event at the very start is sent as the clip starts.
* A looping clip sends its events again each time round, the last ones before the first; a clip that
  doesn't loop sends its last events before `animation finished`.
* However long a frame is, each event is sent at most once in it, in the order the clip meets them.
* The editor's Preview sends nothing; neither does a paused or stopped clip, or `speed` 0.

```forge
when footstep with who, clip
	if who is self then play_sound("Audio/Step.wav") end
end
```

ForgeScript:

```forge
when update with delta
	set animator to my get_component("Animator")
	animator.play("Run" if is_action_down("move") otherwise "Idle")
end
```

Python:

```python
class Hero(bellows.Script):
    def on_update(self, dt):
        animator = self.entity.get_component("Animator")
        animator.play("Run" if bellows.is_action_down("move") else "Idle")
```

### `Timeline`
Plays a keyframed animation (a `.btimeline`, see [Timelines](#timelines)) on its entity and the
entities under it: a cutscene, a door opening, a camera move, a light show. It plays while the game
runs; a paused game, or an inactive entity, holds it.
* `timeline` (a `.btimeline` asset path; anything else raises `ValueError`; changing it stops the one
  playing and goes to the new one's start), `play_on_start` (off: it waits at its start until a script
  plays it), `speed` (0 to 10, times as fast).
* `time` (seconds into the timeline; setting it jumps there, playing or not: its values show from the
  next frame, and keys at that very time are passed when it plays on; a time past `length` raises
  `ValueError`), `length` and `loop` (the timeline's own), `playing`.
* `play()` plays from where it is, or from the start when it was stopped or has reached its end. It
  raises `ValueError` when there's no timeline to play. Only while the game is playing.
* `pause()` holds it where it is; `stop()` stops it and goes back to the start for the next `play()`.
  Neither changes what it set: the door stays open.
* Each event key is sent to every script under its own name, with the entity playing the timeline and
  the timeline's path: `when lift arrived with who, timeline`, or Python's `on_event(self, name, who,
  timeline)`. A timeline that doesn't loop sends `timeline finished` (same values) at its end.

```forge
when lift arrived with who, timeline
	play_sound("Audio/Ding.wav")
end
```

ForgeScript:

```forge
function pull()
	my parent.get_component("Timeline").play()
end
```

Python:

```python
class Lever(bellows.Script):
    def pull(self):
        self.entity.parent.get_component(bellows.Timeline).play()
```

### Timelines
A timeline (`.btimeline`) is a length in seconds, whether it loops, and tracks. They're made and
keyed in the editor's **Animation workspace** (the Timeline panel, for the selected entity's Timeline). Each track names its
entity by **child names** from the entity that plays it: `""` is that entity itself, `"Door"` its
child Door, `"Door/Panel"` Door's child Panel. So one timeline plays on every copy of the thing it was
made for, and a prefab carries its timelines with it. A track is one of:
* **Property:** keys of a number or vector property, by the name [tweens](#tweens) use
  (`local_position`, `rotation`, `scale`, `PointLight.intensity`, `UIImage.color`...). `position` is
  the world position: for an entity under another, `local_position` moves it with its parent. Between two keys the value moves
  by the first key's ease: straight, any of `ease()`'s styles (`"in out"`, `"back out"`...), or
  `"hold"`, which keeps the first key's value until the second. Before the first key the track holds
  its first value; after the last, its last. Angles move as numbers, so keys at 0 and 720 degrees turn
  twice around. While the timeline plays, it sets the property every frame.
* **Event:** keys with an event's name, sent to scripts as the timeline passes them. The engine's own
  event names (`timeline finished`, `collided`, `update` and the rest) can't name one.
* **Clip:** keys with a clip's name (or a blend space's, or a state's) and a fade, played on the
  entity's `Animator` as the timeline passes them, as `Animator.play` would.

A looping timeline passes its keys again each time round. However long a frame is, each key is passed
at most a few times in it. A track whose entity, property or clip isn't there is passed over (with one
warning in the log), and the rest play on.

### `NavAgent`
Walks the entity over the scene's [navmesh](#navigation): it follows its path, slows down to arrive,
turns to face the way it walks, and steers around walls and other agents. It moves the entity's
transform, so the entity has no rigid body or a **kinematic** one (which follows it); on a dynamic
body physics would fight it, so that agent stands still and the log says why. It stands on the
static colliders the navmesh was baked from. Agents walk in game time, so `set_paused(True)` holds
them, and an entity a script moves walks on from where it was put.

| Member | Description |
|--------|-------------|
| `speed` | Top speed in meters per second, from 0 to 100 (default 3.5). |
| `acceleration` | How fast it speeds up and slows down, in m/s², from 0.1 to 1000 (default 8). |
| `radius`, `height` | Its size in meters: the radius it keeps from other agents (0.05 to 5, default 0.4) and its height (0.1 to 20, default 1.8). |
| `base_offset` | How far the entity's origin is above the ground, from -20 to 20 meters: half the height of a capsule whose origin is its middle, say. |
| `stopping_distance` | It arrives this close to its destination, from 0.01 to 100 meters (default 0.1). |
| `turn_speed` | Degrees per second it turns to face where it walks, from 0 (it doesn't turn) to 10000 (default 720). |
| `avoid_others` | Steers around other agents (default on). |
| `velocity` | Read-only: how fast and which way it walks (`Vec3`, m/s); zero while it stands or the game isn't running. |
| `set_destination(point)` | Walks to the point: the nearest spot on the navmesh within 2 meters of it. Gives back `False`, and changes nothing, when no agent can stand near the point. Without a navmesh it raises `ValueError` saying how to bake one. |
| `stop()` | Stops walking: it slows to a stop where it is, and sends no `destination reached`. |
| `destination`, `moving` | Read-only: where it's walking (the spot `set_destination` found) or `None`, and whether it is. |

Values outside a range raise `ValueError`, and a scene file's are held to them when it loads.

When it stops at the end of its path, every script gets **`destination reached`** with the entity
and whether it got there: `reached` is false when the destination can't be reached (on a floor no
path leads to, say) and it stopped as close as it could. Python: `on_event(self, name, entity,
reached)`; ForgeScript: `when destination reached with who, reached` (and `wait for destination
reached`). ForgeScript also has `walk hero to target` and `halt hero` (see [ForgeScript entity scripts](#forgescript-entity-scripts)).

ForgeScript:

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

Python:

```python
class Guard(bellows.Script):
    def on_create(self):
        self.agent = self.entity.get_component("NavAgent")
        self.posts = [bellows.find_entity(name).position for name in ("Gate", "Tower")]
        self.agent.set_destination(self.posts[0])

    def on_event(self, name, *values):
        if name == "destination reached" and values[0] == self.entity:
            self.posts.reverse()
            self.agent.set_destination(self.posts[0])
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

An agent whose path takes a [`NavLink`](#navlink) leaves the crowd at the link, crosses it (an arc
through the air for a jump; straight up or down at the ladder's foot, then across, for a climb) and
walks on from the far end. Every script gets **`link reached`** as it sets off and **`link crossed`**
as it lands, each with the agent and the link's entity, so a game can play a jump or climb animation
(Python: `on_event(self, name, entity, link)`; ForgeScript: `when link reached with who, link`).
During a crossing `velocity` is how fast it moves along the arc or ladder.

### `NavLink`
A jump, drop or ladder agents may take between two places on the navmesh that aren't walkably
connected: across a gap, down from a ledge, up a wall. It starts at the entity's position and ends at
`end`; both ends go on the ground, each within half a meter (past the agents' radius) of the navmesh's
edge, where Detour joins them to it. It's baked into the navmesh, so a change shows after the next bake
(Scene Settings → Navigation, or `bake_navigation`). The editor draws it as agents will take it.

| Member | Description |
|--------|-------------|
| `end` | Where it ends, in the entity's own space (it moves and turns with the entity), at most 32 meters from the start (default 2 m ahead). |
| `kind` | `"Jump"`: agents cross in an arc, higher for a longer jump. `"Climb"`: straight up or down at the lower end (a ladder), at half their speed, and across at the upper end's height. |
| `two_way` | Agents also cross from `end` back to the start (default on). |

### `BoneAttachment`
Puts the entity on one of its parent's bones, so it moves with that bone through every clip: a sword
in a hand, a hat on a head, a lantern on a belt. Make the entity a child of the character (whose
Mesh Renderer draws a skinned model), add a Bone Attachment and pick the bone; the entity's own
Transform (`local_position`, `rotation` and `scale` in scripts) is then its place on the bone, set once in
the editor. It follows
the pose drawn: the parent's Animator with its layers, root motion, IK and ragdoll, or the rest pose
without an Animator. Everything that asks where the entity is (drawing, physics, scripts' `position` and
`forward`, its own children) sees it on the bone. Without a skinned parent, or with a bone the parent's model
doesn't have, the entity sits under its parent as usual.

| Member | Description |
|--------|-------------|
| `bone` | The bone's name in the parent's model (`"RightHand"`); empty takes it off. A name the parent's model doesn't have raises `ValueError` listing its bones (when the parent has no skinned model yet, any name is kept). |
| `bone_names` | The bones of the parent's skinned model (empty when the parent draws none). |
| `attached` | Whether it's on its bone now: the parent draws a skinned model with that bone. |

ForgeScript:

```forge
# Made under the character, its own place starts at zero: right on the bone.
set sword to create_entity("Sword", parent: self)
set sword.add_component("MeshRenderer").mesh to "Models/Sword.glb"
set sword.add_component("BoneAttachment").bone to "RightHand"
```

Python:

```python
# Made under the character, its own place starts at zero: right on the bone.
sword = bellows.create_entity("Sword", parent=self.entity)
sword.add_component(bellows.MeshRenderer).mesh = "Models/Sword.glb"
sword.add_component(bellows.BoneAttachment).bone = "RightHand"
```

### `Camera`
`projection` (`"Perspective"`/`"Orthographic"`), `fov` (vertical, degrees), `orthographic_size`
(visible height in meters), `near_clip`, `far_clip`, `primary`, `target_texture`.

`target_texture` is a [Texture](#textures-scripts-draw-on)'s name or path: during play the camera draws its
view into that texture every frame (a minimap, a security screen, a mirror) instead of into the game's view,
so it's never the primary camera. What it draws has the scene's look (sky, lights, fog, post effects) but
not the game's UI. A texture a camera draws into is read back from the GPU only when a script asks for
its pixels (`get_pixel`, `save`), so reading it every frame slows the game. In the Inspector it's
**Draws Into**.

ForgeScript:

```forge
set minimap to Texture("Minimap", 256, 256)
set overhead to find_entity("Minimap Camera").get_component("Camera")
set overhead.target_texture to minimap.path
set find_entity("Minimap").get_component("UIImage").texture to minimap.path
```

Python:

```python
minimap = bellows.Texture("Minimap", 256, 256)
overhead = bellows.find_entity("Minimap Camera").get_component(bellows.Camera)
overhead.target_texture = minimap.path
bellows.find_entity("Minimap").get_component(bellows.UIImage).texture = minimap.path
```

### `Camera2D`
Makes the entity's `Camera` a 2D camera (adding a `Camera2D` adds a `Camera` too, and removing the
`Camera` removes it). A 2D camera is always orthographic and looks straight down -Z; its rotation is
left out. The `Camera`'s `orthographic_size` is the view's height at zoom 1, and its `far_clip` is how
deep it sees: half in front of its Z and half behind, so sprites at the camera's own Z show too.
* `zoom` (0.01 to 100): above 1 is closer; the view is `orthographic_size / zoom` high.
* `pixel_perfect`, `pixels_per_unit` (1 to 10000): each sprite pixel (at `pixels_per_unit`) covers
  the same whole number of screen pixels, the largest that still shows the height asked for, and the
  view moves in whole screen pixels, so pixel art stays sharp and doesn't shimmer. Use it with
  `"Nearest"` sprites of the same `pixels_per_unit`.
* `follow` (an `Entity` or `None`), `follow_offset` (`Vec3`, x and y used), `follow_smoothing`
  (0 to 10 seconds): during play the camera moves to the entity's position plus the offset. With
  smoothing, about two thirds of the gap closes in that many seconds, the same at any frame rate;
  0 sticks to the entity. A camera can't follow its own entity.
* `use_limits`, `limit_min`, `limit_max` (`Vec3`, x and y used): the view stays inside this
  rectangle of the world, and is centered on it when the view is wider than it.

`shake_camera` shakes a 2D camera too.

### `ScreenEffects`
On a camera: full-screen effects, each a screen shader (a `.bshader` with `shader_type screen`, see
`docs/Shaders.md`) and its settings, that run in order over what the camera draws, before the game's
UI. Only the primary camera's effects reach the game's view; a camera with a `target_texture` runs its
own into its texture. A camera holds up to 16. Effects are numbered from the first (0 in Python, 1 in
ForgeScript).
* `effect_count` (read only): how many it has, on or off.
* `add_effect(shader="")`: adds an effect at the end, running after the others, with a screen shader's
  path (or `""` to set it later); returns its number.
* `remove_effect(index)`: the ones after it move up. `move_effect(index, to)`: moves one to another
  number in the order.
* `get_effect_shader(index)`, `set_effect_shader(index, shader)`: the effect's shader by its path, `""`
  for none. A file that isn't a screen shader in the project raises `ValueError`.
* `is_effect_enabled(index)`, `set_effect_enabled(index, enabled)`: turns an effect off and on, keeping
  its shader and settings.
* `set_effect_parameter(index, name, value)`, `get_effect_parameter(index, name)`: one of the shader's
  settings, as for a material's `set_shader_parameter` (a number, `True` or `False`, a vector, `Vec4` or
  `Color`, or a texture's path); reading one never set gives the shader's default.
* `effect_errors(index)`: why the effect's shader isn't used, as `'file:line: message'` (empty when it is).

ForgeScript:

```forge
set camera to find_entity("Camera").add_component("ScreenEffects")
set hurt to camera.add_effect("Shaders/Vignette.bshader")
camera.set_effect_parameter(hurt, "tint", vector(0.6, 0.0, 0.0))
camera.set_effect_parameter(hurt, "strength", 0.8)
```

Python:

```python
camera = bellows.find_entity("Camera").add_component(bellows.ScreenEffects)
hurt = camera.add_effect("Shaders/Vignette.bshader")
camera.set_effect_parameter(hurt, "tint", bellows.Vec3(0.6, 0.0, 0.0))
camera.set_effect_parameter(hurt, "strength", 0.8)
```

### `SpriteRenderer`
A 2D image in the entity's X-Y plane, facing +Z. Sprites are drawn after the 3D scene is lit and
tone mapped, so they show their image's own colors exactly (pixel art stays exact), and they're
hidden by 3D geometry in front of them. They're sorted by `sorting_layer`, then `order_in_layer`,
then depth (far to near), then the order they were made in. A sprite's size is its pixels /
`pixels_per_unit`, scaled with the entity; it can be clicked in the editor and picked like a mesh.
* `texture` (an image asset; empty draws a one-unit square of `color`), `color` (`Vec4`, multiplies
  the image; alpha is its opacity).
* `region` (a list `[x, y, width, height]` in pixels from the image's top-left): the part shown, such
  as a sprite sheet's cell; a width or height of 0 shows the whole image.
* `pivot` (`Vec3`, x and y used): the point at the entity's position, `(0, 0)` bottom-left,
  `(0.5, 0.5)` the middle (the default), `(1, 1)` top-right.
* `pixels_per_unit` (0.01 to 10000, default 100), `flip_x`, `flip_y`.
* `filter`: `"Linear"` (smooth) or `"Nearest"` (sharp pixel art).
* `sorting_layer` (-1000 to 1000), `order_in_layer` (-32768 to 32767): higher ones are drawn over
  lower ones.
* `draw_mode`: `"Simple"`, or `"Sliced"`: nine-slice, where `border` (a list `[left, top, right,
  bottom]` in pixels) keeps its size and the middle stretches to `size` (`Vec3`, x and y used, in
  world units). Panels and frames that grow without stretching their corners.
* `visible`.
* `shader`: a sprite shader (`.bshader` with `shader_type sprite`, see `docs/Shaders.md`), or `""` for
  none; a file that isn't a shader, or a shader of another kind, raises `ValueError`.
  `shader_parameters` (read only) lists its settings' names, and `shader_errors` (read only) why it
  isn't used. `set_shader_parameter(name, value)` and `get_shader_parameter(name)` work as on a
  `Material`.

Values out of range, unknown names or NaN raise `ValueError`.

ForgeScript:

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

Python:

```python
hero = bellows.create_entity("Hero")
sprite = hero.add_component("SpriteRenderer")
sprite.texture = "Sprites/Hero.png"
sprite.region = [0, 0, 16, 16]        # The first 16 x 16 cell of the sheet
sprite.pixels_per_unit = 16
sprite.filter = "Nearest"

view = bellows.create_entity("Camera 2D")
view.add_component("Camera2D")
view.get_component("Camera2D").follow = hero
view.get_component("Camera").primary = True
```

### `SpriteAnimator`
Plays the clips of a sprite frames set (a `.bspriteframes`, see [Sprite frames](#sprite-frames)) on
the entity's `SpriteRenderer`: while it shows a frame, the sprite draws that frame's image (a cell of
its clip's sheet, or an image of its own) instead of its own `texture` and `region`; its `color`,
`pivot`, `pixels_per_unit`, flips, filter and sorting still apply. It plays while the game runs (and,
with **Preview** on, in the editor); a paused game, or an inactive entity, holds it. Adding one adds a
`SpriteRenderer` when the entity has none.
* `frames` (a `.bspriteframes` asset path; changing it starts its start clip again), `start_clip` (the
  clip played or shown when the game starts; empty plays the set's first), `start_frame` (the frame it
  starts on, from 0 in Python and from 1 in ForgeScript; also the one the editor shows),
  `play_on_start` (off: it shows the start frame, still, until a script plays a clip), `speed` (-10 to
  10, times as fast; negative plays backward).
* `clip` (the clip shown, or `""` for none: the sprite then shows its own `texture`), `frame` (the frame
  shown, from 0 in Python and from 1 in ForgeScript; set it to jump to one while the game is playing),
  `frame_count`, `playing`, `looping` (the clip's own setting), `length` (seconds at speed 1), `clips`
  (the set's clip names).
* `play(clip)` plays a clip from its first frame (its last when `speed` is negative). Asking for the
  clip that's already playing changes nothing, and resumes it if paused, so it's safe every frame; one
  that ended or was stopped starts over. An unknown clip raises `ValueError` listing the clips. Only
  while the game is playing.
* `stop()` holds the frame (playing the clip again starts it over), `pause()` holds it (`resume()` or
  `play` with the same clip goes on).
* `events(clip="")` lists a clip's frame events as `[frame, name]` pairs, frames from 0 in Python and
  from 1 in ForgeScript (`""` for the clip shown); an unknown clip raises `ValueError`.

A clip that doesn't loop holds its last frame at its end and sends **`animation finished`** with the
entity and the clip's name, like a 3D `Animator`. A frame with an **Event** (set in the Sprite Frames
editor: select the frame, type the name) sends that event, with the entity and the clip's name, each
time it starts to show, the first frame too as a clip starts (see
[Animation events](#animation-events)); a frame's events come before `animation finished`.

ForgeScript:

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

Python:

```python
class Hero(bellows.Script):
    def on_update(self, dt):
        animator = self.entity.get_component("SpriteAnimator")
        body = self.entity.get_component("RigidBody2D")
        if abs(body.velocity.x) > 0.1:
            animator.play("Run")
        else:
            animator.play("Idle")
        self.entity.get_component("SpriteRenderer").flip_x = body.velocity.x < 0
```

### `TileMap`
A grid of tiles from a tileset (a `.btileset`, see [Tilesets](#tilesets)) in the entity's X-Y plane:
cell (0, 0)'s bottom-left corner is at the entity's position, with x to the right and y up. Each cell
holds a tile number, or nothing. A TileMap is drawn like sprites (one batch per map, sorted the same
way), and its tileset's solid tiles collide with 2D bodies (its platform tiles are one-way: bodies land
on them and pass up through them): as a static body, or as the entity's
`RigidBody2D` when it has one (for friction, bounce, a trigger, or a moving platform). Each layer of a
level (background, ground, decoration) is its own TileMap; they can share a tileset.
* `tileset` (a `.btileset` asset path), `cell_size` (`Vec3`, x and y used, 0.001 to 10000; world units
  before the entity's scale), `color` (`Vec4`, multiplies every tile), `sorting_layer`,
  `order_in_layer`, `visible`, `collision`.
* `set_cell(x, y, tile)` (a tile from 0 in Python or from 1 in ForgeScript; -1 in Python, 0 in
  ForgeScript, empties the cell), `get_cell(x, y)` (-1 in Python and 0 in ForgeScript when empty),
  `erase_cell(x, y)`, `fill(x1, y1, x2, y2, tile)` (every cell of the rectangle between two corner
  cells; at most 1,000,000 cells; returns how many changed), `clear()`.
* `cell_count`, `used_cells` (vectors `(x, y, 0)`, row by row from the bottom), `is_solid(x, y)`,
  `get_collision(x, y)` (`"None"`, `"Solid"` or `"Platform"`).
* `world_to_cell(position)` (the cell a world position is in, as `(x, y, 0)`) and
  `cell_to_world(x, y)` (a cell's center in the world).
* Terrains (see [Tilesets](#tilesets)): `paint_terrain(x, y, terrain)` puts the cell in a terrain of the
  map's tileset and picks the tiles of it and its terrain neighbors so they join up (`""` empties the
  cell, and its neighbors join up again); `fill_terrain(x1, y1, x2, y2, terrain)` does a rectangle (at
  most 1,000,000 cells). Both return how many cells changed. `get_terrain(x, y)` is the terrain of the
  cell's tile, or `""`. A terrain the tileset doesn't have, or one with no tiles yet, raises
  `ValueError`.

Cells run from -1,000,000 to 1,000,000 on each axis. Animated tiles (see [Tilesets](#tilesets)) play
on their own, on a clock that runs in the editor too and stops while the game is paused. Painting a map during play changes its collision
at the next physics step; bodies resting on tiles that go away wake up and fall.

ForgeScript:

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

Python:

```python
level = bellows.create_entity("Level")
tiles = level.add_component("TileMap")
tiles.tileset = "Tiles/Forest.btileset"
tiles.fill(0, 0, 19, 0, 1)          # A floor of tile 1
tiles.set_cell(5, 1, 3)
cell = tiles.world_to_cell(player.position)
if tiles.is_solid(int(cell.x), int(cell.y) - 1):
    print("standing on something")
```

Painting with a terrain picks the tiles so each cell joins up with its neighbors:

```forge
set tiles to find_entity("Level").get_component("TileMap")
tiles.fill_terrain(0, 2, 9, 4, "Ground")	# A hill whose edges join up
```

### Lights
* `DirectionalLight`: `color`, `intensity`, `cast_shadows` — shines along the entity's forward (-Z).
* `PointLight`: `color`, `intensity`, `range`.
* `SpotLight`: `color`, `intensity`, `range`, `inner_angle`, `outer_angle` (degrees) — forward (-Z).
* `AreaLight`: `shape` (`"Rectangle"`, `"Disk"`, `"Sphere"` or `"Tube"`), `color`, `intensity` (from far
  away, as bright straight in front as a point light of this intensity), `range`, `width` and `height`
  (rectangles, along the entity's X and Y), `radius` (disks, spheres, tubes), `length` (a tube's straight
  part, along X), `two_sided` (rectangles and disks; otherwise they shine forward, -Z), `cast_shadows`.
  Soft light and highlights in the light's shape; the four area lights with `cast_shadows` nearest the
  camera cast soft shadows.
* `GIVolume`: baked global illumination, a box of light probes that lights everything inside it with the
  light bounced off the surfaces around, and the sky only where it's seen (indoors is darker than out).
  `size` (`Vec3`, meters along the entity's axes, times its scale), `probe_spacing` (meters, 0.1 to 100;
  at most 64 probes along a side), `bounces` (1 to 4), `intensity` (1 as baked), `fade` (meters outside the
  box over which its light blends into the sky's), `is_baked` (read only). Bake it in the editor (the
  Inspector's **Bake GI**, or `bellows.editor.bake_gi()`): the probes are saved beside the scene as
  `<scene>.bgi`. Changing `size` or `probe_spacing` takes effect at the next bake; `intensity` and `fade`
  right away.
* `ReflectionProbe`: a box whose surfaces reflect what was seen from its middle (the entity's position)
  when baked, in place of the sky: a room's shiny floor shows the room. `size` (`Vec3`, meters along the
  entity's axes, times its scale), `box_projection` (True: reflections line up with the box's walls, for a
  room; False: drawn as if far away, for open spaces), `intensity` (1 as baked), `fade` (meters outside the
  box over which its reflections blend into the ones around), `is_baked` (read only). Baked with the GI
  Volumes (the Inspector's **Bake GI**, or `bellows.editor.bake_gi()`), after their light, into the same
  `<scene>.bgi`. Moving it or changing `size` takes effect at the next bake; the rest right away.
* `SkyLight`: `environment` (`.hdr` equirectangular image; empty = procedural sky), `intensity`,
  `rotation` (degrees), `skybox_blur` (0 = sharp background).

### `Text`
Text drawn in the world, crisp at any distance (multi-channel signed distance field fonts).
* `text` (UTF-8; `"\n"` starts a new line), `font` (`.ttf` or `.otf`; empty = the built-in Inter),
  `size` (height of one em in meters, or reference pixels under a UI canvas; a line is about 1.2 em), `color` (`Vec4`, alpha included).
* `alignment` (`"left"`, `"center"`, `"right"`), `vertical_alignment` (`"top"`, `"middle"`,
  `"bottom"`), `line_spacing` (1 = normal).
* `box_size` (`Vec3`; x is the width and y the height in meters, z is unused; 0 sizes the box to
  the text), `wrap` (wrap at the box's width), `overflow` (`"visible"`, `"clip"` cuts the text at
  the box, `"ellipsis"` ends the last line that fits with "...").
* `outline_width` (in ems, 0 to 0.1; 0 = no outline), `outline_color` (its alpha is multiplied by `color`'s, so text faded out takes its outline with it).
* `face_camera` (always turned toward the camera, like a name over a character), `visible`,
  `theme_color` (screen text: the color comes from its canvas's theme; see Themes), `style`
  (screen text: `"title"`, `"heading"`, `"body"` or `"caption"` takes the size and font of that
  text style of its canvas's theme, and its color too with `theme_color` on; `""` uses the text's own
  `size` and `font`; anything else raises `ValueError`).
* `measured_size` (read-only `Vec3`): the laid-out text's width and height in meters.
* `rich`: read tags in `text` (see Rich text below); off, brackets show as typed. `bold_font`,
  `italic_font`, `bold_italic_font`: the faces rich text uses (empty finds a file beside `font`
  named like it, such as `Lato-Bold.ttf` beside `Lato-Regular.ttf`, or Inter's own faces).
* `visible_characters`: how many characters show, counted from the start (an image counts as one);
  -1 shows them all, and anything below -1 raises `ValueError`. `typing_speed` (characters a second,
  0 to 10000): while the game runs, `visible_characters` grows by this much until every character
  shows, then becomes -1 and the text sends `typed (entity)`. Set `visible_characters` to 0 to type
  from the start; 0 means no typing.
* `character_count` (read-only): the characters the text shows when all are visible, tags left out.
  `plain_text` (read-only): the text without its tags.

**Rich text.** With `rich` on, Godot-style tags shape the text. A tag ends at its closing tag (which
also ends every tag opened inside it), or at the end of the text. A tag that isn't one of these, has
a value that can't be read, is longer than 1,024 characters between its brackets, or would be the
513th open at once, shows as written. A picture is loaded when the text changes; one that's missing
then stays out until the text changes again.

| Tag | Does |
| --- | --- |
| `[b]` `[i]` `[u]` `[s]` | Bold, italic, underline, strikethrough. |
| `[color=red]`, `[color=#RRGGBB]` | Color: a name or `#RGB`, `#RGBA`, `#RRGGBB`, `#RRGGBBAA`. It takes the place of `color`, but `color`'s alpha still fades it. |
| `[size=24]`, `[size=150%]` | Size in the text's own units, like `size` (reference pixels on screen, meters in the world), or a percentage of `size`. |
| `[font=Fonts/Lato.ttf]` | Another font (its bold and italic faces are found beside it). |
| `[outline_size=1]`, `[outline_color=black]` | An outline 1/16 em wide (at most 1.28, which is 0.08 em), and its color. |
| `[shadow]`, `[shadow color=#00000080 x=2 y=2]` | A drop shadow, offset in sixteenths of an em. |
| `[url=shop]Buy[/url]`, `[url]https://...[/url]` | A link, underlined; clicking it sends `link clicked (target, entity)`. |
| `[img]Icons/Coin.png[/img]`, `[img=24x24]...`, `[img width=24 height=24 color=red]...` | A picture in the line, as tall as the text and as wide as its shape, or the given size in the text's own units (pixels on screen, meters in the world; 0 keeps the shape). |
| `[wave amp=50 freq=5]` | Letters bob up and down. |
| `[shake rate=20 level=5]` | Letters jitter. |
| `[rainbow freq=1 sat=0.8 val=0.8 speed=1]` | Colors cycle through the rainbow: `freq` sets how close together the colors are, `speed` how fast they move (negative: backward, 0: still). |
| `[pulse color=#ffffff40 freq=1 ease=-2]` | The color pulses toward `color`. |
| `[fade start=4 length=14]` | Letters fade out from `start` characters into the tag over `length` characters. |
| `[tornado radius=10 freq=1]` | Letters circle in place. |
| `[lb]` `[rb]` | The brackets `[` and `]` themselves. |

Effect values are Godot 4's, scaled to the text: an amplitude of 50 at a size of 16 moves a letter as
far as it does in Godot. Every effect value is optional and any order works, and each is kept between
-10000 and 10000. Godot's `connected=1` or `connected=0` on wave, shake and tornado is accepted and
changes nothing, since Bellows moves every letter on its own.

Links work on screen text and world text alike. On screen, text with a link under the pointer stops
the pointer like a button. `link clicked` goes to the text's scripts and its parents', like
`clicked`. A link inside a button's label sends both: the button's `clicked`, then `link clicked`. A
link that `visible_characters` hasn't reached yet, or that text cut off at its box hides, can't be
clicked.

ForgeScript:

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

Python:

```python
class Dialog(bellows.Script):
    """On a Text: types a line out, then opens the shop when its link is clicked."""

    def on_create(self):
        line = self.entity.get_component(bellows.Text)
        line.rich = True
        line.text = "[b]Old Dan:[/b] The [color=gold]seeds[/color] are [wave]ready[/wave]. [url=shop]Open the shop[/url]"
        line.visible_characters = 0
        line.typing_speed = 40

    def on_event(self, name, *values):
        if name == "link clicked" and values[0] == "shop":
            bellows.find_entity("Shop").get_component(bellows.UICanvas).visible = True
        elif name == "typed":
            bellows.find_entity("Continue").get_component(bellows.Text).visible = True
```

The text is centered on the entity and faces its forward axis (-Z) unless `face_camera` is set; the
entity's scale and rotation apply. Unknown alignment or overflow names raise `ValueError`. A font
that can't be loaded logs an error and falls back to the built-in font.

ForgeScript:

```forge
set label to self.add_component("Text")
set label.text to "Score: 0"
set label.size to 0.4
set label.outline_width to 0.04
```

Python:

```python
label = entity.add_component("Text")
label.text = "Score: 0"
label.size = 0.4
label.outline_width = 0.04
```

### `ParticleEmitter`
Particles (fire, sparks, smoke, dust, magic, streaks, shockwaves) sent from the entity in a cone
around its local +Y, or away from its center. Emitters run in the editor too, so an effect shows
while you edit; play starts each one afresh.
* Emission: `play_on_start`, `looping`, `duration` (seconds one cycle lasts, 0.05 to 3600),
  `rate` (particles per second, 0 to 10000), `burst` (sent at once when each cycle starts, 0 to
  10000), `max_particles` (alive at once, 0 to 10000).
* Each particle: `lifetime` (seconds, 0.01 to 600) and `lifetime_variation` (0 to 1: 1 means
  anywhere from none to double), `speed` (m/s) and `speed_variation`, `spread_angle` (degrees from
  +Y: 0 is a straight line, 180 every way).
* Where they're born: `shape` (`"point"`, `"sphere"`, `"box"`, `"ring"`: a circle around +Y, or
  `"line"`: along X) and `shape_size` (`Vec3`: a sphere's or ring's radius in x, a line's length in
  x, or a box's half size). `outward` sends them away from the center instead of up +Y (bursts,
  rings that expand); `spread_angle` then tilts them.
* Forces: `gravity_scale` (how much the scene's gravity pulls; below 0 they rise), `drag` (air
  resistance), and a swirling push: `noise_strength` (m/s², 0 for none), `noise_frequency` (swirls
  per meter) and `noise_speed` (how fast they change), for wisps, embers and curling smoke.
* Facing and turning: `facing` (`"camera"`; `"stretched"` along the way each moves, `stretch_amount`
  seconds of motion long, for streaks and rain; `"flat"` lying across the entity's +Y, for ground
  rings and shockwaves), `start_rotation` and `rotation_variation` (degrees; 180 is any angle),
  `spin_speed` and `spin_variation` (degrees per second).
* Look: `start_size` and `end_size` (meters across), `start_color` and `end_color` (`Vec4`; give
  `end_color` an alpha of 0 to fade them out), `intensity` (brightness; above 1 they glow and
  bloom), `blend` (`"additive"` adds light, for fire and sparks; `"alpha"` covers what's behind, for
  smoke and dust), `texture` (an image asset; empty draws a soft round dot), `world_space` (born
  particles stay put when the entity moves; off, they move with it).
* Over a particle's life: `size_curve`, up to 8 `[time, size]` keys (time 0 when born to 1 when it
  dies; size multiplies `start_size`), and `color_gradient`, up to 8 `[time, red, green, blue,
  alpha]` keys (each 0 to 1; alpha may be left out). Values go in a straight line between keys and
  stay level past the ends; keys are put in time order. An empty list (`[]`) goes back to start and
  end.
* Custom shaders (`docs/Shaders.md`): `draw_shader`, a `particle_draw` shader that changes how the
  particles look, and `motion_shader`, a `particles` shader that moves them (GPU particles only), each
  a `.bshader` asset path or `""` for none. `set_draw_shader_parameter(name, value)` and
  `get_draw_shader_parameter(name)` set and read one of its settings (a number, `True` or `False`, a
  vector, `Vec4` or `Color`, or a texture's path), and read-only `draw_shader_parameters` and
  `draw_shader_errors` list its settings' names and why it isn't used; the `motion_shader` ones are
  alike. A file that isn't a shader of that kind raises `ValueError`.
* Flipbooks (an animated texture sheet): `flipbook_columns` and `flipbook_rows` (1 to 16; frames
  go left to right, then top to bottom), `flipbook_fps` (0 plays the sheet once over each
  particle's life) and `flipbook_random_start`.
* GPU particles: `simulate_on_gpu` has the GPU move and draw them, so one emitter can keep up to
  1000000 alive; `rate`, `burst`, `max_particles` and `emit` then go up to 1000000. Everything above
  works the same, but scripts can't see the particles themselves, and `particle_count` is what the
  GPU reported a few frames ago. Turning it off brings counts above the CPU's limits down to them.
* Debris: `look` (`"sprite"`, flat pictures, or `"mesh"`, 3D models that tumble: rock chunks,
  splinters, shell casings) and `meshes` (a list of up to 16 model paths; each particle is one of
  them, picked at random). Mesh particles start turned any way and tumble `spin_speed` (±
  `spin_variation`) degrees per second about a random axis; `start_size` and `end_size` scale the
  model (1 is its own size); `mesh_material` (a `.bmat`) replaces every model's materials. With
  `mesh_parts`, the first model's parts fly apart instead, one particle each, starting where each
  part is in the model (set `burst` to its number of parts to break it all at once). A mesh emitter
  runs on the CPU (`simulate_on_gpu` can't be set). Colors, `blend`, `texture` and the flipbook are
  for sprites.
* Debris collisions, while the game plays: `collision` (`"none"` passes through everything;
  `"light"` bounces chunks off colliders and lets them come to rest, pushing nothing, for hundreds
  at once; `"full"` makes each chunk a rigid body that piles up and pushes things, and holds
  `max_particles` to 200). `bounce` and `friction` (0 to 1). Colliding chunks stay in world space
  (`world_space` can't be turned off). A chunk's first hit at least `min_impact_speed` m/s hard is
  its landing: a puff of `dust` (`dust_color`, `dust_size` meters across), the `landing_sound`
  played where it hit (`landing_volume`, and `landing_pitch_variation` so many don't sound alike),
  and the event `debris landed` with the emitter, where it hit (`Vec3`) and how hard (m/s).
* `play()` starts a cycle and its burst, `stop(clear=False)` stops new ones (`clear=True` also
  removes the live ones), `emit(count)` sends `count` at once; read-only `is_playing` and
  `particle_count`.

Values out of range, NaN, an unknown shape, blend, facing, look or collision, or a malformed curve
key raise `ValueError`.

ForgeScript:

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

Python:

```python
sparks = entity.add_component("ParticleEmitter")
sparks.play_on_start, sparks.rate = False, 0.0
sparks.burst, sparks.speed, sparks.spread_angle = 40, 6.0, 180.0
sparks.start_color, sparks.end_color = Vec4(1.0, 0.7, 0.2, 1.0), Vec4(1.0, 0.2, 0.0, 0.0)
sparks.intensity, sparks.gravity_scale = 4.0, 1.0
sparks.play()   # A burst of sparks every time it's called

# A shockwave: a flat ring that bursts outward, flashing white then fading to blue
ring = bellows.create_entity("Shockwave", parent=entity)
wave = ring.add_component("ParticleEmitter")
wave.shape, wave.outward, wave.spread_angle, wave.facing = "ring", True, 90.0, "flat"
wave.burst, wave.rate, wave.speed, wave.start_size = 24, 0.0, 4.0, 0.6
wave.size_curve = [[0.0, 0.3], [0.2, 1.0], [1.0, 1.6]]
wave.color_gradient = [[0.0, 1.0, 1.0, 1.0, 1.0], [0.3, 0.4, 0.6, 1.0, 0.8], [1.0, 0.2, 0.3, 1.0, 0.0]]
```

ForgeScript:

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

Python:

```python
# A boulder shatters into rock chunks that bounce, settle and puff dust
rocks = boulder.add_component("ParticleEmitter")
rocks.play_on_start, rocks.looping, rocks.rate, rocks.burst = False, False, 0.0, 30
rocks.look, rocks.meshes = "mesh", ["Models/RockChunkA.glb", "Models/RockChunkB.glb"]
rocks.speed, rocks.spread_angle, rocks.spin_speed, rocks.lifetime = 5.0, 70.0, 360.0, 8.0
rocks.gravity_scale = 1.0   # Emitters start with none (fire and smoke rise)
rocks.collision, rocks.dust, rocks.landing_sound = "light", True, "Audio/RockHit.wav"
rocks.play()
```

```forge
when debris landed with emitter, where, speed
	if speed > 8 then shake the camera by 0.2 over 0.3 seconds end
end
```

In ForgeScript the same can be written with the particle phrases ([engine
phrases](#using-the-api-from-forgescript)): `play particles on sparks`, `pause particles on sparks`,
`clear particles on sparks`, `emit 40 particles from sparks` and `the particles on sparks are
playing`.

### `Trail`
A ribbon that follows the entity, left behind where it has been and fading out: sword slashes,
comet tails, spell streaks, tire marks. It is drawn with the particles. It records in the editor too, so moving the entity shows it; play starts each trail empty.
* `emitting` (leaves new points while the entity moves; off, the trail lets go and shrinks away),
  `lifetime` (seconds each point lasts, 0.01 to 60: how long the trail is in time), `min_distance`
  (meters moved before another point, 0.001 to 100; smaller is smoother), `max_points` (2 to 4096).
* `facing`: `"camera"` (the default) turns it to the camera all along; `"entity"` spreads it along the
  entity's up (its Y) as it was at each point, for a sword's swipe (put the entity at the middle of the
  blade, pointing along it, with `start_width` the blade's length); `"ground"` lays it flat, facing up,
  for tire tracks and footprints (it stays level, so on a slope keep the entity just above the ground).
* `start_width` and `end_width` (meters across at the entity and at the tail), or `width_curve`:
  up to 8 `[time, width]` keys, 0 at the entity to 1 at the tail, the width multiplying
  `start_width`.
* `start_color` and `end_color` (`Vec4`), or `color_gradient`: up to 8 `[time, red, green, blue,
  alpha]` keys along it. `intensity` (above 1 it glows), `blend` (`"additive"` or `"alpha"`).
* `texture` (an image asset; empty is soft toward its edges) and `texture_mode`: `"stretch"` lays it
  once along the whole trail, `"tile"` repeats it every `tile_length` meters.
* `shader`, a `particle_draw` shader (`docs/Shaders.md`) that changes how it looks, or `""` for none,
  with `set_shader_parameter(name, value)`, `get_shader_parameter(name)` and read-only
  `shader_parameters` and `shader_errors`, as a ParticleEmitter's `draw_shader` has them.
* `clear()` forgets every point (after a teleport); read-only `point_count`.

Values out of range, NaN, an unknown blend, texture mode or facing, or a malformed curve key raise `ValueError`.

ForgeScript:

```forge
set sword_tip to find_entity("Sword Tip")
set slash to sword_tip.add_component("Trail")
set slash.lifetime to 0.25
set slash.start_width to 0.6
set slash.intensity to 3.0
set slash.width_curve to [[0.0, 0.2], [0.15, 1.0], [1.0, 0.0]]
set slash.color_gradient to [[0.0, 1.0, 1.0, 1.0, 1.0], [0.3, 0.5, 0.8, 1.0, 0.8], [1.0, 0.3, 0.4, 1.0, 0.0]]
```

Python:

```python
slash = sword_tip.add_component("Trail")
slash.lifetime, slash.start_width, slash.intensity = 0.25, 0.6, 3.0
slash.width_curve = [[0.0, 0.2], [0.15, 1.0], [1.0, 0.0]]
slash.color_gradient = [[0.0, 1.0, 1.0, 1.0, 1.0], [0.3, 0.5, 0.8, 1.0, 0.8], [1.0, 0.3, 0.4, 1.0, 0.0]]
```

### `Beam`
A glowing line from the entity to an end point: lasers, tractor beams, lightning arcs, tethers,
healing links. It faces the camera along its length, is drawn with the particles, and updates in the
editor too.
* `active`, `end_mode`: `"point"` ends at `end_point` (a `Vec3` in the entity's own space, so it
  turns and moves with it), `"entity"` ends at `target` (an entity in the same scene, or `None`;
  with no target, or the entity itself, nothing is drawn), `"raycast"` shoots `length` meters (0 to
  10000) down the entity's -Z and stops at the first collider, ignoring the entity's own.
* `start_width` and `end_width` (meters, 0 to 1000), `start_color` and `end_color` (`Vec4`),
  `intensity` (above 1 it glows), `blend` (`"additive"` or `"alpha"`).
* `texture` (an image asset, repeated every `tile_length` meters, 0.01 to 1000; empty is soft
  toward its edges) and `scroll_speed` (tiles per second, -1000 to 1000) to make it flow.
* `shader`, a `particle_draw` shader that changes how it looks, with `set_shader_parameter`,
  `get_shader_parameter`, `shader_parameters` and `shader_errors`, as a Trail has them.
* Wobble for lightning and energy: `segments` (1 to 256), `noise_amplitude` (meters, 0 to 100; 0
  is a straight beam), `noise_frequency` (waves along it, 0 to 100) and `noise_speed` (how fast it
  writhes, 0 to 1000). The two ends stay put.
* Read-only: `end_position` (where it ends this frame, in world space), `is_hitting`,
  `hit_entity` and `hit_normal` (what a raycast beam struck).

Values out of range, NaN, an unknown end mode or blend, or a target from another scene raise
`ValueError`.

ForgeScript:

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

Python:

```python
laser = turret.add_component("Beam")
laser.end_mode, laser.length, laser.start_width = "raycast", 50.0, 0.05
laser.start_color = laser.end_color = Vec4(1.0, 0.2, 0.1, 1.0)
if laser.is_hitting and laser.hit_entity is not None:
    laser.hit_entity.name  # what the laser is burning
```

### `Path`
A curve through points that entities follow and meshes are laid along: patrol routes, rails, roads,
camera tracks. The curve runs smoothly through each point (points can also be set to Bezier handles
in the editor). Points are kept in the entity's own space, so moving, turning or scaling the entity
moves the whole path; every position and distance here is in **world space** and world meters.
* `point_count` (read-only) and `closed` (`True` joins the last point back to the first).
* `point(index)` and `set_point(index, position)`; `add_point(position, index=-1)` adds a point at
  the end, or before `index`, and returns its index; `remove_point(index)`. A path has at most 4096
  points.
* `length` (read-only): meters along the whole curve.
* `point_at(distance)` and `direction_at(distance)`: the position, and the way it runs (length 1),
  `distance` meters from the first point. A closed path wraps round; an open one stops at its ends.
* `nearest_distance(position)`: how far along it the point of the path nearest `position` is, to
  find where something stands on a track or to start a follower there.

A point index out of range, a non-finite position or distance, or more than 4096 points raise
`ValueError`.

### `PathMesh`
A mesh made from the [`Path`](#path) on the same entity, built again whenever the path or these
settings change, in the editor and while the game plays. With `collider` on it also collides as a
static body, without a `RigidBody`.
* `mode`: `"extrude"` sweeps a cross-section along the path (roads, rivers, pipes, curbs); `"bend"`
  repeats `mesh` end to end along it, a whole number of times, stretched a little to fit (road
  pieces, rails, fences). The model's forward (-Z) runs along the path, X across and Y up.
* `shape` (extrude): `"strip"` is flat and faces up, `width` meters across; `"tube"` is a pipe of
  `radius` with `sides` (3 to 128) flat sides; `"channel"` is a floor `width` across with sides
  `depth` high, facing in; `"custom"` joins `custom_shape`'s points in order (a list of `Vec3`: x
  across, + to the path's right, and y up; z is ignored). Going left to right, each piece faces up.
* `offset`: the shape moved across (x) and up (y) from the path, in meters (a little up keeps a
  road off the ground it was snapped to).
* `spacing` (extrude): the most meters between cross-sections; smaller follows curves more smoothly.
  `tile_length`: meters along the path one copy of the texture covers.
* `mesh` (bend), `material` (empty: the default material, or the model's own), `cast_shadows`,
  `visible`, `collider`.
* `vertex_count` (read-only): how many vertices it has now, 0 when there's nothing to build (no
  length, no model, a shape with no pieces, or more than 4,000,000 vertices; the log says which).
  A change shows after the next frame.

Values out of range, NaN and unknown modes or shapes raise `ValueError`.

### `PathSpawner`
Places copies of a model or a prefab along the [`Path`](#path) on the same entity, every `spacing`
meters, kept in step with the path: fence posts, trees, lamps, crates. The copies are made again
whenever the path or these settings change, in the editor and while the game plays; they're never
saved, and the editor's Hierarchy doesn't list them (clicking one selects the spawner).
* `item`: `"model"` draws `mesh` (with `material`, or its own) at every place in instanced batches,
  with nothing else; `"prefab"` places a copy of `prefab` there as a child entity, with its
  colliders, lights and scripts.
* `spacing` (meters, 0.05 to 10000) and `start_offset` (meters to the first copy). A closed path
  stops before coming back round to its first copy.
* `side`: `"center"`, `"left"`, `"right"` (`side_distance` meters across the path) or `"both"` (a
  copy on each side).
* `face_path`: each copy's forward (-Z) along the path; off, they keep the path entity's turn.
* Random: `rotation_jitter` (degrees either way about the copy's up, 0 to 180), `scale_jitter`
  (0 to 0.9: 0.2 makes copies 0.8 to 1.2 times as big), `position_jitter` (meters either way across
  the path) and `seed`. The same seed always places the same way, and a copy keeps its jitter when
  the path gets longer.
* `cast_shadows`, `visible` (models).
* Read-only: `count`, how many copies there are now, and `copies`, a prefab's copies as entities in
  order along the path. They're replaced when the path or settings change, and a change shows after
  the next frame. A spawner inside a copy another spawner placed doesn't place prefabs, so a prefab
  that places itself can't multiply. At most 10,000 copies are placed.

Values out of range, NaN, unknown items or sides, and a negative seed raise `ValueError`.

### `PathFollower`
Moves its entity along a [`Path`](#path) during play: moving platforms, patrols, carts, camera
tracks. Each frame it sets the entity's world position (and turn) after scripts and agents, before
physics, so a kinematic body goes with it; it keeps the entity's scale.
* `path`: the entity with the Path it follows (in the same scene, not its own), or `None`. With no
  path, or a path that's gone, it stays where it is.
* `speed`: meters a second along the path (in the world, so scaling the path doesn't change it);
  below 0 it goes backward.
* `end_mode`: `"loop"` starts again from the other end (round and round a closed path),
  `"ping_pong"` turns back, `"stop"` stays at the end and stops playing.
* `facing`: `"forward_3d"` turns its forward (-Z) along the path with its up toward the world's up,
  `"forward_2d"` turns it around Z only so its right (+X) points along the path (sprites in a 2D
  scene), `"none"` leaves its turn alone.
* `start_distance`: meters along the path where it starts.
* `playing`, `play()` and `stop()`; `distance`: meters along the path now (setting it moves the
  entity there at once).

An unknown end mode or facing, NaN, a path from another scene, an entity without a Path or the
follower's own entity raise `ValueError`. It sends `path ended` (see [Script lifecycle](#script-lifecycle)) at the path's ends.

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

### `EffectShape`
A glowing or textured surface for effects: shockwave rings, magic circles, shields, light pillars,
portals, auras. It's centered on the entity, around its up (Y) axis, unlit, and drawn with the
particles. It plays a cycle that changes its size, color and dissolve, in the editor too.
* `shape`: `"ring"` (flat on the entity's XZ plane, from `inner_radius` to `radius`; an inner radius
  of 0 makes a disc), `"cylinder"` (`radius` at the bottom, `top_radius` at the top, `height` tall),
  `"cone"` (`radius` to a point `height` above), `"sphere"` or `"dome"` (its top half). Sizes are
  meters, 0 to 1000.
* `arc` (1 to 360 degrees, centered on the entity's forward: a slice for slash arcs and fans) and
  `segments` (3 to 256 pieces around a full turn).
* The cycle: `playing` (off, it holds), `loop` (off, it plays once and hides), `duration` (seconds,
  0.01 to 3600), and over each cycle `size_curve` (`[time, size]` keys, size multiplying the shape),
  `color_gradient` (`[time, red, green, blue, alpha]` keys multiplying `color`) and `dissolve_curve`
  (`[time, dissolve]` keys, 0 to 1). Each takes up to 8 keys; `[]` turns it off. `spin_speed` turns it
  (degrees per second).
* The look: `color` (`Vec4`), `intensity` (above 1 it glows), `blend` (`"additive"` or `"alpha"`),
  `texture` with `tiling` and `scroll` (`Vec2`s: copies around and across, and copies per second),
  `edge_fade` (0 to 0.5: how much of each edge across the surface fades softly), `rim` (0 to 16; fades
  the faces turned toward the camera so a shield glows at its outline; 0 is off).
* Dissolve: `dissolve` (0 whole to 1 gone, in a noisy pattern), `dissolve_edge_width` (0 to 0.5),
  `dissolve_edge_color` (`Vec4`, brightened by `intensity`) and `dissolve_scale` (blobs per meter).
* Distortion: `distortion` (0 to 1) bends what's behind it, like heat haze or a shockwave's ripple;
  `distortion_scale` (waves per meter, 0.01 to 100) and `distortion_speed` (cycles per second, -100 to
  100). With `intensity` 0 it's only the distortion.
* `play()` starts the cycle over and shows it; `stop()` hides it until `play()`. Read-only `time`
  (seconds into the cycle) and `finished` (played through without looping, or stopped).

Values out of range, NaN, an unknown shape or blend, or a malformed key raise `ValueError`.

ForgeScript:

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

Python:

```python
blast = bellows.create_entity("Shockwave")
wave = blast.add_component("EffectShape")
wave.radius, wave.inner_radius, wave.duration, wave.loop = 4.0, 3.5, 0.6, False
wave.size_curve = [[0.0, 0.05], [0.4, 0.8], [1.0, 1.0]]
wave.color_gradient = [[0.0, 1.0, 1.0, 1.0, 1.0], [1.0, 1.0, 1.0, 1.0, 0.0]]
```

### `Effect`
Plays a visual effect (`.beffect`, made in the editor: double-click one in the Content panel) at its
entity. An effect is an entity tree saved like a prefab, a root and one entity per **layer**, plus its
length in seconds. Each layer has an [`EffectLayer`](#effectlayer) and what it shows: a particle
emitter (mesh debris too), trail, beam, effect shape, light or sound, or only a camera shake. The
Effect makes the layers as entities under its own; they aren't saved with the scene, and the
Hierarchy doesn't list them. It plays in the editor too.

Before its start a layer is off. At its start it comes on: its emitters play, its trails start
afresh, its sounds play and its camera shake starts. At its end (its `duration`, or the effect's
end) its emitters stop sending, and it goes off once its last particle has died. An effect that
doesn't loop sends `effect finished` once its last particle has died.

| Member | Description |
|--------|-------------|
| `effect` | The `.beffect` asset path it plays (another extension raises `ValueError`). |
| `play_on_start` | Plays when the game starts (default on). |
| `looping` | Plays again from the start each time it reaches its end (particles already sent live on). |
| `playing`, `time`, `length` | Read-only: whether it's playing (false once it reached its end), seconds into it, and its effect's length (0 before it's read). |
| `play()` | Plays from the start: if it was playing, its layers start over and particles already sent are cleared. |
| `stop(clear=False)` | Every layer ends now; with `clear=True` its particles go at once too. |

An Effect among another effect's layers doesn't play (an effect can't hold itself).

### `EffectLayer`
One layer of an effect, on the entity that is the layer.

| Member | Description |
|--------|-------------|
| `start` | Seconds into the effect it comes on, from 0 to 600. |
| `duration` | Seconds it lasts, from 0 to 600; 0 lasts to the effect's end. |
| `fade` | A light's brightness over the layer as up to 8 `[time, brightness]` keys (time 0 at its start, 1 at its end; brightness multiplies the light's intensity, 0 to 100), like `[[0, 1], [1, 0]]` to fade out. `[]` keeps it steady. A light under the layer fades with it. |
| `shake_strength` | A camera shake when it starts, as strong as `shake_camera`'s (0 to 10; 0 for none). |
| `shake_length` | Seconds the shake lasts, 0 to 10 (default 0.4). |
| `shake_radius` | Meters from the layer where the shake fades to nothing, for the camera that draws the game; 0 (default) is felt everywhere. |

Out-of-range values and NaN raise `ValueError`.

ForgeScript:

```forge
# An explosion where the rocket hit, and a burning effect that follows the player
set rocket to find_entity("Rocket")
set player to find_entity("Player")
play_effect("Effects/Explosion.beffect", rocket.position)
play_effect_on(player, "Effects/OnFire.beffect")
```

Python:

```python
# An explosion where the rocket hit, and a burning effect that follows the player
bellows.play_effect("Effects/Explosion.beffect", rocket.position)
bellows.play_effect_on(player, "Effects/OnFire.beffect")
```

```forge
when effect finished with who
	say "{who.name} is done"
end
```

### `Decal`
Projects an image, or a plain color, onto the opaque surfaces inside a box: footprints, cracks,
scorch marks, posters, puddles, road paint. It changes the surfaces' color before lighting, so a
decal is lit and shadowed with the surface under it. The box is centered on the entity and projects
down its -Y, with the image's top toward its -Z; the entity's rotation and scale apply.
* `texture` (an image asset; empty projects a plain rectangle of `color`), `color` (`Vec4` tint;
  its alpha is the decal's opacity, and an image's own alpha cuts its shape).
* `size` (`Vec3`, meters: x the image's width, y how deep the box reaches, z the image's height;
  0.001 to 1000).
* `max_angle` (1 to 89 degrees): surfaces turned further than this from the decal's up fade out,
  so a floor decal doesn't smear down a wall.
* `sort_order` (-1000 to 1000): higher decals are drawn on top of lower ones.

Up to 64 decals are drawn at once (the highest sort orders when there are more), with up to 16
different images. Transparent surfaces don't take decals. Values out of range or NaN raise
`ValueError`.

ForgeScript:

```forge
set hit_point to vector(2, 0, 3)
set scorch to create_entity("Scorch")
set scorch.position to hit_point
set decal to scorch.add_component("Decal")
set decal.texture to "Textures/Scorch.png"
set decal.size to vector(1.2, 0.5, 1.2)
```

Python:

```python
scorch = bellows.create_entity("Scorch")
scorch.position = hit_point
decal = scorch.add_component("Decal")
decal.texture = "Textures/Scorch.png"
decal.size = Vec3(1.2, 0.5, 1.2)
```

In ForgeScript the `paint` phrase makes the entity and its decal in one line, on a position or on a
`raycast` hit, facing the surface it hit:

```forge
set hit to raycast(muzzle.position, aim, 50)
if hit then
	set scorch to paint "Textures/Scorch.png" at hit sized 1.2
end
```

### Screen UI (`UICanvas`, `UIRect`, `UIImage`)
A screen UI is a `UICanvas` entity with UI entities under it. It is drawn over the game at the
screen's resolution, after tonemapping and anti-aliasing, so it is never blurred or bloomed, and
screenshots include it. A canvas covers the whole screen whatever its own parent is. A `Text` under a
canvas is screen text: its `size` is in reference pixels and its box is the entity's `UIRect`.

* `UICanvas`: `reference_size` (the screen size the UI is designed for, default 1920 × 1080; x and y
  of a `Vec3`), `scale_mode` (`"fit_height"`, `"fit_width"`, `"expand"` (default: the whole
  reference area fits), `"constant_pixels"`), `sort_order` (higher draws on top), `visible`, and
  `scale` (read-only: screen pixels per reference pixel right now).
* `UIRect`: where the entity sits inside its parent's rectangle, like Godot's anchors and offsets.
  `anchor_min` and `anchor_max` are fractions of the parent ((0, 0) top-left, (1, 1) bottom-right);
  equal anchors pin a fixed-size rect to that point, different anchors stretch it with the parent.
  `offset_min` and `offset_max` move the anchored corners, in reference pixels (y points down).
  `pivot` is the point that stays put when the size changes; `position` (the pivot relative to the
  anchors) and `size` move and resize the rect through the offsets. `visible` (hidden rects hide
  everything under them), `interactable`, and read-only `screen_position` and `screen_size` (pixels,
  as of the last frame drawn). An entity without a `UIRect` fills its parent's rect.
  In the editor, the viewport toolbar's **UI view** button (or **View → UI View**) shows the game's
  screen at a set size (**View → UI View Size**, or the size label under the viewport). There, drag
  the selected rect to move it, its edges and corners to resize it, and the green anchor markers to
  move its anchors while it stays put; hold **Ctrl** to snap to 8 reference pixels (anchors to 0.05).
  The Inspector's **Anchors** button picks a preset; **Shift**+click also moves the rect there. Rects
  a `UILayout` places only show their outline.
* `UIImage`: a filled rectangle: `texture` (empty = plain color), `color` (multiplies the
  texture), `corner_radius` and `border_width` (reference pixels; the border is inside the rect),
  `border_color`, `visible`, and `slice_border` (9-slice: `[left, top, right, bottom]` in texture
  pixels; those edges keep their size, one texture pixel per reference pixel, and only the middle
  stretches, so a framed panel texture fits any size; all 0 stretches the whole texture).
* `UILayout`: arranges the entity's children that have a `UIRect` (hidden ones leave the layout):
  `direction` (`"vertical"`, `"horizontal"` or `"grid"`, which fills rows left to right),
  `spacing` and `padding` (`[left, top, right, bottom]`, reference pixels), `main_alignment` (where
  the children sit along the direction when none fills) and `cross_alignment` (where a child that
  doesn't fill sits across it): `"start"`, `"center"` or `"end"`; `columns` for a grid. Each child's
  `UIRect.width_sizing` and `height_sizing` (`"fixed"`: its own `size`; `"fill"`: a share of the
  space left over) say how big it is; the layout ignores its anchors and offsets otherwise. A grid
  gives every column the same width and each row the height of its tallest child.
* `UIScroll`: scrolls and clips the entity's children (laid out in its rect, or by its `UILayout`):
  `vertical` (default) and `horizontal`, `scroll_position` (reference pixels, kept in range),
  `wheel_speed` (reference pixels per wheel notch), `show_scrollbars`, and read-only `content_size`
  and `viewport_size`. Nothing under it draws or can be pointed at outside its rect. The mouse wheel
  scrolls the scroll area under the pointer, and keyboard or gamepad focus moving to something out of
  view scrolls it in.

**Widgets.** Add one to an entity with a `UIRect`; each takes the pointer and keyboard and gamepad
focus, draws its own parts in the MageCap colors (navy, slate, off-white, orange), and uses the
entity's `Text` as its label. The editor's **Create > UI** menu makes each one ready to use.
* `UIButton`: colors the entity's `UIImage` by state: `normal_color`, `hover_color`,
  `pressed_color`, `disabled_color` (when its rect isn't interactable). Each comes from the canvas's
  theme (and the rect's style class) until it is set; reading one gives the color the button uses.
  `clear_colors()` goes back to the theme's. Clicks raise `clicked` like any UI.
* `UIToggle`: a check box at the left, its label beside it. `on`. A click or `ui_accept` flips it
  and raises `changed (on, entity)`.
* `UISlider`: a track with a knob. `min`, `max`, `step` (values snap to steps from `min`; 0 for any
  value) and `value` (kept between `min` and `max`, and snapped). Pressing on it, or dragging (even
  past its ends), moves the knob; while focused, `ui_left`/`ui_right` move it a step (a twentieth of
  the range when `step` is 0) instead of moving focus. Each change raises `changed (value, entity)`.
* `UIDropdown`: `options` (a list of text), `selected` (an option's number, from 0 in Python and from 1
  in ForgeScript; -1 in Python and 0 in ForgeScript for none; out of range raises `ValueError`) and
  read-only `selected_text`. A click or `ui_accept` opens a list of the options, one
  row each, under it (or above it when there is no room below). The open list takes every input:
  pointing highlights, a click or `ui_accept` picks, `ui_up`/`ui_down` move, and `ui_cancel` or a click
  outside closes it. Picking another option raises `changed (index, entity)`, with the option's
  number counted as `selected` is. The entity's `Text` always shows the selected option.
* `UITextInput`: a field the player types into. Its text is the entity's `Text` (whose font, size and
  color it uses), so `entity.text` reads it. `placeholder` (shown dimmed while it's empty),
  `multi_line` (Enter starts a new line, Ctrl+Enter submits, and long lines wrap at the field's
  width), `password` (a bullet per character, on one line, never copied) and `max_length`
  (characters; 0 for no limit; negative raises `ValueError`). A one-line field scrolls sideways
  instead.
  - A click focuses it and places the caret; dragging selects. While it has focus it takes the whole
    keyboard (the game sees no keys), and the caret blinks.
  - Keys: typing, Backspace and Delete (Ctrl: a word), Left/Right (Ctrl: by words; Shift: select),
    Home/End, Ctrl+A, Ctrl+C/X/V (the system clipboard), Up/Down between lines when multi-line, Tab
    to the next focusable UI, Escape to leave the field (`cancelled`, then `unfocused`).
  - Each edit raises `changed (text, entity)`. Enter raises `submitted (text, entity)` and keeps
    focus; in a multi-line field Enter starts a new line and Ctrl+Enter submits.

**Themes.** Widgets draw their own parts (check boxes, slider tracks and knobs, dropdown backgrounds,
arrows and lists, the focus ring, text selections) and button colors in their canvas's theme. A label
(`Text`) with `theme_color` on takes its color from the theme too, for its widget's state; without it,
the label keeps its own `color`, at half strength while its widget isn't interactable. The editor's
**Create > UI** widgets start with `theme_color` on and the theme's look.
* `UICanvas.theme`: the `.btheme` asset to use; `""` uses the game's theme (below). Four themes are
  built in, with no file: `"Builtin/MageCap.btheme"`, the MageCap look (navy, slate, off-white, an
  orange accent, and the default); `"Builtin/Light.btheme"` (white panels, dark text, a blue accent);
  `"Builtin/Dark.btheme"` (charcoal panels, light text, a blue accent); and
  `"Builtin/HighContrast.btheme"` (black panels, white text and edges, a yellow accent). Light and Dark
  keep text at 4.5:1 contrast or more against what it sits on, and the edges of fields, check boxes and
  dropdowns, and the accent, at 3:1 or more against the panel; High Contrast keeps text at 7:1. All four
  stay readable, with their primary and danger buttons distinct, for players with each kind of color
  blindness. Name a theme to keep a UI looking the same whatever theme the game uses.
* The game's theme draws every canvas without a theme of its own. It starts as the project's
  (**Project Settings > Game UI > UI Theme**; empty for the built-in MageCap look).
  `bellows.set_ui_theme(theme, fade=0)` switches it: `fade` is 0 to 60 seconds of real time (it goes on
  while the game is paused), over which every color, size and corner blends into the new theme; fonts
  and sounds switch halfway. Setting it again during a fade starts from what is showing. A theme that
  doesn't exist raises `ValueError`. It lasts across scenes, and each play starts with the project's
  again. `bellows.ui_theme()` returns the current one. While the player has High Contrast on
  (Accessibility, below), canvases that use the game's theme draw with `"Builtin/HighContrast.btheme"`
  instead; canvases that name a theme keep it.
* `UIImage.theme_style`: the image draws in its canvas theme's style instead of its own `color`,
  `corner_radius` and border: its widget's (a button, dropdown or text input on the same entity) for
  its state, or the theme's `Panel` style. **Create > UI** panels, scroll lists and widgets start with
  it on, so switching the theme restyles them; images without it keep their own look. While it's on,
  `color` isn't drawn. A panel looks the same in every state (only the `Panel` style's `Normal` is used).
* `UIRect.tooltip`: text shown in a small box by the pointer once it has rested on the rect for the
  theme's `TooltipDelay`; `""` for none. It shows on disabled UI too (to say why it's disabled), not
  on UI behind something that stops the pointer, and a click hides it until the pointer moves to
  other UI. The box uses the theme's `Tooltip` style and the `Caption` text style's size and font,
  wraps long text, and stays on the screen. `UIRect.tooltip_shown` (read-only) says whether it's
  showing.
* `UIRect.accessible_name`: what screen readers call the rect; `""` uses its text (or its first child's,
  for a button). See [Screen readers](#accessibility).
* `UIRect.style_class`: one of the theme's named styles; `""` or a name the theme doesn't have uses its
  plain style. The built-in theme has `"primary"` (an orange button with navy text) and `"danger"` (a
  red button) for buttons. Classes can't change the focus ring, so focus always shows the same way.
* A `.btheme` file is JSON and lists only what it changes from the built-in theme. Colors are
  `"#RRGGBB"`, `"#RRGGBBAA"` or `[r, g, b, a]` from 0 to 1. Keys:
  - `Font`, `TextSize`, `TextColor`, `Accent` (focus ring, toggle check, slider fill, selection),
    `AccentLight` (a dragged knob, the selected dropdown option), `FocusRingWidth`, `FocusRingGap`.
  - `Panel`, `Button`, `Toggle`, `Slider`, `Dropdown`, `DropdownList` and `TextInput`, each with
    `CornerRadius` and states `Normal`, `Hover`, `Pressed`, `Focused` and `Disabled`, each with
    `Background`, `Border`, `BorderWidth` and `Text`. `Normal` sets every state first, so list only the
    states that differ after it. A slider's track is its `Background` and its knob its `Text` with its
    `Border`; a dropdown list's highlighted row is its `Hover` background.
  - `Scrollbar` and `Tooltip`, styled the same way. A scroll bar's track is its `Background` and its
    thumb its `Text` (`Hover` while the pointer is over the scroll area); `ScrollbarWidth` sets its
    thickness (default 6). A tooltip is a `Background` box with `Text` in it; `TooltipDelay` is how
    many seconds the pointer rests first (default 0.5).
  - `TextStyles`: `Title`, `Heading`, `Body` and `Caption` (48, 36, 28 and 20 by default), each with
    `Font`, `Size` and `Color`. A style with no `Font` uses the theme's. Bellows has no bold setting,
    so a heavier style gets its own font file (a bold `.ttf`).
  - `Classes`: `{ "danger": { "Toggle": { ... } } }`, each starting from the theme's own styles.
  - `ColorBlind`: the same keys again, used while the player has a color-blind filter on, over the
    theme as the rest of the file makes it: `{ "ColorBlind": { "Classes": { "danger": { "Button": {
    "Normal": { "Background": "#D55E00" } } } } } }`. The Inspector's theme editor keeps the section
    when it saves; edit it in the file.
  - `Sounds`: audio files (project paths) played on the Effects bus when the player uses the UI:
    `Click` (a button pressed, a dropdown option chosen), `Toggle` (a toggle switched), `Hover` (the
    pointer moving onto a widget that can be used), `Focus` (keys or a gamepad moving the focus), and
    `Volume` from 0 to 1 (1 if not given). Leave one out for silence. Each plays at most once a frame,
    and a script setting a value plays nothing. The built-in theme has no sounds.
  The editor's Inspector edits a `.btheme` (select it in the Content panel; **+ → UI Theme** makes one
  from a built-in look), with a preview of every widget in every state. It reads the file again when
  it changes somewhere else, and asks before writing over such a change. A theme named in **Project
  Settings** isn't renamed with the file (like the Start Scene): pick it again after renaming.
  Wrong values are reported in the Console and keep the built-in value. A theme that can't be read
  draws with the built-in one. Edited themes are picked up when reloaded (Content panel, or
  `bellows.editor.reload_asset`).

```json
{
	"Accent": "#00C8FF",
	"TextStyles": { "Title": { "Font": "Fonts/Display-Bold.ttf", "Size": 56 } },
	"Toggle": { "CornerRadius": 2, "Normal": { "Background": "#101820", "Border": "#00C8FF" } },
	"Classes": { "danger": { "Dropdown": { "Normal": { "Background": "#B03030" } } } },
	"Sounds": { "Click": "Audio/UI/Click.wav", "Hover": "Audio/UI/Tick.wav", "Volume": 0.6 }
}
```

`Entity.value` is the shortcut: a toggle's `on` (`True`/`False`), a slider's `value`, a dropdown's
`selected`, or a text input's text (kept to what typing could enter: one line unless multi-line, at
most `max_length` characters), read or set, checked and snapped the same way. An entity with none of them raises
`RuntimeError` naming the entity. Setting a value from a script raises no `changed` event (only the
player's input does).

Unknown scale modes, layout directions, alignments and sizings raise `ValueError`, and so do edge lists
that aren't 4 numbers. Python vectors for UI use x and y; z is ignored.

**UI input.** Each frame, before scripts run, the UI looks at the pointer, the keyboard and the
gamepad, and the game only sees what the UI leaves it:
* The pointer uses the frontmost interactable UI under it that stops it: one with a visible
  `UIImage`, a focusable `UIRect` or a `UIScroll`. Text and bare rects let it through. While it is over such UI,
  or a press started on it, the mouse buttons and wheel read as up for the game. A press that started
  in the game stays the game's until the button is let go.
* Pressing and letting go on the same UI entity raises `clicked`; pressing on something focusable
  gives it focus, and pressing anywhere else takes focus away.
* `UIRect.focusable` lets an entity take keyboard and gamepad focus (and stops the pointer). While
  something has focus (or a modal canvas is shown), `ui_up`/`ui_down`/`ui_left`/`ui_right` move to
  the nearest focusable UI that way, `ui_next`/`ui_previous` go through it in hierarchy order,
  `ui_accept` raises `clicked` and `ui_cancel` raises `cancelled` on the focused entity. Without
  focus, the arrow keys stay the game's.
* `UICanvas.modal`: while a modal canvas is shown, every key, gamepad button and pointer press is the
  UI's, only its own UI can be pointed at or focused, and `ui_cancel` with nothing focused raises
  `cancelled` from the canvas itself (a pause menu's "back").
* `UIRect` read-only `hovered`, `pressed` and `focused`; `focus()` gives it focus (`False` when it
  cannot: not focusable, hidden, not interactable, or behind a modal canvas). A widget made this
  frame can't take focus until the UI has laid it out (the next frame), so `focus()` returns
  `False` until then; call it again from `on_update`. Interactable `False`
  on a rect turns off the pointer and focus for everything under it too.

UI events are sent to the scripts on the UI entity, then on each of its parents up to the root (through
entities that are not UI too), with the entity as the last value: `clicked (entity)`, `focused
(entity)`, `unfocused (entity)`, `cancelled (entity)`, and from widgets `changed (value, entity)` and
`submitted (text, entity)`.
Scripts receive them as events (ForgeScript's `when clicked with widget`, Python's `on_event`):

ForgeScript:

```forge
when clicked with widget
	if widget.name is "Play" then
		load_scene("Scenes/Level1.bscene")
	end
end
```

Python:

```python
class Menu(bellows.Script):
    def on_event(self, name, *values):
        if name == "clicked" and values[-1].name == "Play":
            bellows.load_scene("Scenes/Level1.bscene")
```

ForgeScript:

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

Python:

```python
hud = bellows.create_entity("HUD")
hud.add_component("UICanvas")
score = bellows.create_entity("Score", parent=hud)
rect = score.add_component("UIRect")
rect.anchor_min = rect.anchor_max = Vec3(1.0, 0.0, 0.0)   # the top-right corner
rect.pivot = Vec3(1.0, 0.0, 0.0)
rect.position, rect.size = Vec3(-24.0, 24.0, 0.0), Vec3(300.0, 60.0, 0.0)
label = score.add_component("Text")
label.text, label.size, label.alignment = "Score: 0", 32.0, "right"
```

### Accessibility

Players choose how the game looks and moves for them. **Project Settings > Accessibility** sets what a
new player starts with; a player's own choices are saved as they change, in
`user_folder()/Settings/Accessibility.json`, and every later play starts with them. (In the editor,
each play starts from that file too; outside play the editor shows the project's defaults.)

| Function | |
| --- | --- |
| `text_scale()` / `set_text_scale(scale)` | How big screen text is, 0.5 to 3 (1 is normal size). Every UI text grows with it, and so does what holds it: a layout's items, a panel around its content, a button around its word (a one-word label makes its button wider rather than breaking the word). Something whose width stretches with its parent grows only down. Layouts grow but the screen doesn't, so put long screens in a scroll list. |
| `color_blind_mode()` / `color_blind_strength()` / `set_color_blind_mode(mode, strength=1)` | A filter over the game's view, UI included, that shifts colors so a player with that kind of color blindness can tell them apart: `"protanopia"` (red-weak), `"deuteranopia"` (green-weak), `"tritanopia"` (blue-weak) or `"none"`; `strength` 0 to 1. Screenshots show it too. Themes with a `ColorBlind` section use those colors while it's on. |
| `reduce_motion()` / `set_reduce_motion(on)` | Less motion: theme switches happen at once (a fade under way finishes), rich text's wave, shake and tornado letters stay in place and its rainbow and pulse colors hold, and camera shake moves the view a quarter as far. Read it to calm your own effects. |
| `high_contrast()` / `set_high_contrast(on)` | Draws canvases that use the game's theme with the High Contrast theme. |
| `subtitles_on()` / `set_subtitles_on(on)`, `subtitle_scale()` / `set_subtitle_scale(scale)`, `subtitle_background()` / `set_subtitle_background(opacity)` | Whether subtitles show, how big (0.5 to 3), and how solid the box behind them is (0 for none; without a box the words get a dark outline). |
| `reset_accessibility()` | Every setting back to the project's defaults, saved for the player. |
| `show_subtitle(text, seconds=3, speaker="")` | Shows a line at the bottom of the game's view for `seconds` (more than 0, at most 600) of game time, so a paused game holds it, with `speaker` in bold before it. Up to three show at once, the newest at the bottom; brackets show as written. Play stopping clears them. |
| `clear_subtitles()` | Takes every subtitle off the screen. |

Values out of range, unknown modes and empty subtitles raise `ValueError`.

ForgeScript:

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

Python:

```python
class Settings(bellows.Script):
    def on_event(self, name, *values):
        if name == "changed" and values[-1].name == "Big Text":
            bellows.set_text_scale(1.5 if values[0] else 1.0)
        elif name == "changed" and values[-1].name == "Color Filter":
            bellows.set_color_blind_mode(["none", "protanopia", "deuteranopia", "tritanopia"][int(values[0])])
```

**Controls players can change.** A `UIBinding` on a button rebinds an input action for the player:
* `action`: the input action; `kind`: `"keyboard"` (keys and mouse buttons), `"gamepad"`, or `"reset"`.
* A keyboard or gamepad binding button shows its action's input of that kind as its text (or "Not set").
  Clicked, it shows "Press a key…" (or "Press a button…") and binds the next one pressed, then sends
  `rebound (input, entity)` with the new input (`"Key:E"`). Esc or a gamepad's Back gives up and sends
  `cancelled (entity)`. While it waits it takes every key, button and click. An input of the other kind
  is passed over.
* A `"reset"` button, clicked, puts every action back to the project's and sends `controls reset (entity)`.
* `listening` (read-only): whether it's waiting; `listen()` starts it waiting as a click does (`False`
  when it can't: a reset button, an unknown action, or the game isn't playing).
* The player's controls are saved in `user_folder()/Settings/Controls.json`, as only the actions they
  changed, and every later play starts with them. A rebind takes the input from any other action that
  had it, except the UI's own `ui_` actions.

**Create > UI > Controls Screen** makes a ready-made screen: a modal canvas with a row for each of the
project's actions (but the `ui_` ones) with a keyboard and a gamepad binding button, a **Reset to
Defaults** button and a **Back** button for your script to answer. It lists the actions the project has
when it's made; add a row for a later one by duplicating a row and changing its buttons' `action`.

**Screen readers.** A game's UI can be read aloud and used by screen readers (Narrator and NVDA on
Windows, Orca on Linux), through AccessKit, with no script: the game player tells the system what's on
screen once a screen reader asks (so a game without one running pays nothing). The editor's own play
mode isn't read; test with **Play in a game window**, or an exported game.

* Every shown canvas is read, with its buttons, toggles (check boxes), sliders, dropdowns (whose
  options are read as a list), text fields and text. While a modal canvas shows, only it is read, as
  only it can be used. Focus follows the UI's focus both ways.
* A widget is named by its words: its own Text, or for a button the first Text inside it. A slider, an
  image button or anything else without words needs `UIRect.accessible_name` (**Accessible Name** in
  the Inspector), which also replaces a widget's words when set; without either, the entity's name is
  read. A tooltip is read after the name. A password field's characters are never read out.
* A binding button is read with its action, side and input ("Jump, keyboard: Space").
* Subtitles are read aloud as they change, while the player has subtitles on.
* What a screen reader does happens as the player's own input would, with the same events: a click
  raises `clicked` (and flips a toggle, or starts a binding button waiting), choosing a dropdown's
  option raises `changed`, a slider steps as the arrow keys move it, and setting a text field's words
  raises `changed` once, within its `max_length`.

### Physics
* `RigidBody`: `type` (`"Static"`, `"Dynamic"`, `"Kinematic"`), `mass`, `friction`, `restitution`,
  `linear_damping`, `angular_damping`, `gravity_scale`, `is_trigger`, `lock_rotation_x/y/z`,
  `continuous`; during play: `velocity`, `angular_velocity`, `add_force(Vec3)`,
  `add_impulse(Vec3)`, `add_torque(Vec3)`, `teleport(Vec3)`.
  Type, mass, locks and colliders apply when the body is created (start of play or when the entity
  is created); friction, restitution, damping and gravity scale apply immediately.
  Moving an entity (its position or rotation, a tween) puts its body there at once, except a kinematic
  body's: that one follows its entity at the next physics step, at the speed it takes, so a moving
  platform carries what rests on it. `teleport(position)` jumps any body, kinematic too.
* `BoxCollider`: `half_extents`, `offset`. `SphereCollider`: `radius`, `offset`.
  `CapsuleCollider`: `radius`, `half_height` (cylinder part), `offset` (Y-up capsule).
  `MeshCollider`: `use_mesh_renderer` (triangle mesh from the MeshRenderer; static bodies only; built again
  when the MeshRenderer's mesh changes, as a script's `Mesh` does).
  Collider sizes are multiplied by the entity's scale. Several colliders on one entity form a
  compound shape.
* `Joint` joins its entity's RigidBody to another entity's (`connected_entity`) or, with none, to
  the world. It's made when play starts (or when the joint or its bodies appear), from where the
  bodies are then, so angles and slider positions count from that pose.
  * `type`: `"Fixed"` (holds them as they started), `"Hinge"` (turns about `axis`: a door, a wheel,
    a lever), `"Ball"` (turns any way about `anchor`: a shoulder, a chain link), `"Slider"` (slides
    along `axis`: a drawer, a piston), `"Distance"` (a rod), `"Spring"` (springs back toward
    `length`) or `"Rope"` (at most `length` apart, slack when closer).
  * `anchor` and `axis` are in the entity's own space; Distance, Spring and Rope join `anchor` to
    `connected_anchor`, in the connected entity's space (the world's, with none). `auto_length`
    (on) takes `length` from how far apart they start. `spring_frequency` (hertz) and
    `spring_damping` (0 bounces on, 1 settles) shape a Spring.
  * `use_limits` with `min_angle` and `max_angle` (Hinge, degrees, -180 to 0 and 0 to 180),
    `min_position` and `max_position` (Slider, meters), or `swing_limit` and `twist_limit` (Ball,
    degrees: how far its axis leans, how far it turns about it). A fast body can pass a stop by
    about one physics step's travel before it's pushed back.
  * `motor` (Hinge and Slider): `"Off"`, `"Velocity"` (drives at `motor_target` degrees or meters a
    second) or `"Position"` (drives to `motor_target` and holds it there, settling in about half a
    second), pushing with at most `motor_max_force` (newton-meters or newtons).
  * `break_force` and `break_torque`: the pull (newtons) or twist (newton-meters) that breaks it; 0
    never breaks. `broken` says it broke this play.
  * `collide_connected` (off): whether the two joined bodies still collide.
  * During play: `angle` (Hinge) and `position` (Slider) say how far it has turned or slid from
    where it started, this entity's own turn about its axis (counterclockwise looking down it).
  * Changes during play make the joint again from where the bodies are now, except a motor's target
    and the limits, which change in place: a door's motor sent to a new angle keeps counting from
    where the door started.

ForgeScript:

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

Python:

```python
class Door(bellows.Script):
    def on_create(self):
        self.hinge = self.entity.get_component(bellows.Joint)

    def open(self):
        self.hinge.motor, self.hinge.motor_target = "Position", 90.0
```

* `Ragdoll` lets physics move a rigged model's skeleton: each part is a body joined to the part
  above it, and bones without a part move with theirs. It needs a skinned MeshRenderer and an
  Animator; the entity itself stays where it is.
  * `create_from_skeleton()` sets the parts up and returns how many there are: 11 for a humanoid
    found by its bones' names (Godot, Mixamo and Unreal names), or the longest bones of any
    other skeleton (at most 12). Each part is sized to the skin it moves. A model with no skeleton
    raises `ValueError`. `parts` lists the bones that have a body. The Inspector edits each part:
    its end bone (or its length along the bone), radius, share of the mass, and a ball joint's swing
    and twist limits or a knee or elbow hinge's angles.
  * `active` (in the game): on, the parts start from the pose shown, moving as the model was; off,
    the bodies leave the world and the model blends back to its animation over `blend_time` seconds.
    `is_ragdoll` says whether its bodies are in the world now.
  * `add_impulse(impulse, bone="")` pushes it (newton-seconds): the part on `bone`, or with none the
    whole body, shared by mass. It needs `active` on; a push given as it's turned on waits for the
    bodies. An unknown bone raises `ValueError`, listing the parts.
  * `mass` (kilograms, shared by the parts' mass shares), `friction`, `linear_damping`,
    `angular_damping` and `bodies_collide` (whether the parts hit the entity's own RigidBody) apply
    when it's next turned on.
  * Its parts send no collision events, and a raycast that hits one reports the entity.
  * `Animator.bone_position` and `bone_rotation` follow the ragdoll while it's on.

ForgeScript:

```forge
function hit(push)
	set ragdoll to my get_component("Ragdoll")
	set ragdoll.active to true
	ragdoll.add_impulse(push, "Spine")
end
```

Python:

```python
class Enemy(bellows.Script):
    def hit(self, push):
        ragdoll = self.entity.get_component(bellows.Ragdoll)
        ragdoll.active = True
        ragdoll.add_impulse(push, "Spine")
```

* `CharacterController` is a capsule that walks through the world without tipping over: a player or
  an NPC. Scripts set where it goes; physics does the rest each step: gravity pulls it down, walls
  stop it and it slides along them, it steps up stairs and curbs and walks up slopes, keeps to the
  ground walking down them, and rides what it stands on (a moving platform, a lift). It pushes
  dynamic bodies, triggers notice it (`on_trigger_enter`, `when entered by`), and raycasts hit it.
  The capsule stands upright whatever the entity's rotation, which stays the script's to turn.
  A RigidBody on the same entity is ignored.
  * `velocity` (meters a second, during play): how fast and which way it walks (x and z) and rises
    (y), not counting what it stands on. In the air gravity adds to y; on the ground and against a
    ceiling, y goes back to 0. A script sets x and z each frame from its input and keeps y.
  * `jump(speed)` sets y to `speed` when it's on the ground and returns `True`; in the air it
    returns `False` and changes nothing.
  * During play: `grounded` (on ground it can walk on), `on_steep_slope` (on ground steeper than
    `max_slope`, sliding down), `ground_normal`, `ground_entity` (what it stands on, or `None`) and
    `actual_velocity` (how it really moved in the last physics step: 0 against a wall).
  * `radius` and `height` (meters; the height is the whole capsule's, at least twice the radius),
    `offset` (the capsule's middle from the entity's origin; `(0, 0.9, 0)` puts a 1.8 m capsule's
    feet at the origin, as most character models are made), `max_slope` (degrees, 0 to 89),
    `step_height` (meters), `gravity_scale`, `mass` (kilograms: how hard it presses on what it stands
    on) and `push_strength` (newtons it pushes dynamic bodies with; 0 pushes nothing). They're sized
    by the entity's scale, and a change during play takes effect at the next physics step.
  * It sends `on_collision_enter` and `on_collision_exit` (`when collided with other`, `when collision ends with other`) once when it
    starts and stops touching something: a wall, the ground it lands on, a crate.
  * Setting the entity's position puts it there at once. With root motion on its Animator, the
    clip's movement sets `velocity`, so walls and steps still stop it.

ForgeScript:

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

Python:

```python
class Player(bellows.Script):
    speed: float = 4.0

    def on_create(self):
        self.controller = self.entity.get_component(bellows.CharacterController)

    def on_update(self, dt):
        across = float(bellows.is_action_down("move_right")) - float(bellows.is_action_down("move_left"))
        ahead = float(bellows.is_action_down("move_back")) - float(bellows.is_action_down("move_forward"))
        falling = self.controller.velocity.y
        self.controller.velocity = Vec3(across * self.speed, falling, ahead * self.speed)
        if bellows.is_action_pressed("jump"):
            self.controller.jump(5.0)
```

### 2D physics
2D bodies (Box2D) live in their own world, in the X-Y plane: they move along X and Y and turn
around Z, and they only touch other 2D bodies. A 2D body keeps its Z, its tilt and its scale, so a
sprite stays at its depth. Collisions and triggers between 2D bodies send the same events as 3D
ones (`on_collision_enter`, `on_trigger_enter` and the rest; `when collided with other` in
ForgeScript), once per pair of entities however many shapes touch.
* `RigidBody2D`: `type` (`"Static"`, `"Dynamic"`, `"Kinematic"`), `mass` (0.001 to 1000000),
  `friction` (0 to 10), `restitution` (bounce, 0 to 10), `linear_damping`, `angular_damping`
  (0 to 1000), `gravity_scale` (-100 to 100), `is_trigger`, `fixed_rotation` (it never turns),
  `continuous` (fast bodies don't pass through thin ones), `one_way` (see below); during play:
  `velocity` (`Vec3`, x and y used), `angular_velocity` (degrees per second, counterclockwise),
  `add_force(Vec3)`, `add_impulse(Vec3)`, `add_torque(float)`, `teleport(Vec3)`,
  `drop_through(seconds=0.25)`, `dropping_through`. Friction, restitution, damping, gravity scale and
  `one_way` apply immediately; the rest apply when the body is created. A kinematic body follows its
  entity: move the entity (set its position, or tween it) and the body goes there at the speed that
  takes, carrying what rests on it; setting its `velocity` doesn't move it, and `teleport(position)`
  jumps it there instead.
* `BoxCollider2D`: `half_extents` (`Vec3`, x and y used, both above 0), `offset`.
  `CircleCollider2D`: `radius`, `offset`. `CapsuleCollider2D`: `radius`, `half_height` (the
  straight part, upright), `offset`. Sizes are multiplied by the entity's X and Y scale, and several
  2D colliders on one entity form one body.
* Gravity is the scene's gravity (Scene Settings), using its X and Y.
* **One-way platforms**: a body with `one_way` on (the Inspector's **One Way**), and a TileMap's
  `"Platform"` tiles, hold other bodies up from above only: bodies jump up through them, walk or fly
  through their sides, and land on their top. "Up" is the platform entity's up (+Y), so a platform
  turned upside down holds bodies from below. `drop_through(seconds)` lets a body pass through every
  one-way platform for a moment (a platformer's "press down to drop"); 0 ends it. Rays still hit
  one-way platforms, so a ground check finds them.

| Function | Description |
|----------|-------------|
| `raycast_2d(origin, direction, max_distance=1000, ignore=None)` | First 2D collider hit along X and Y, as a `RaycastHit` (its `point` keeps the origin's Z) or `None`. Play mode only. `ignore` is an entity the ray passes through, usually the caster; triggers never stop a ray. |

ForgeScript:

```forge
set ball to create_entity("Ball")
set ball.add_component("SpriteRenderer").texture to "Sprites/Ball.png"
set body to ball.add_component("RigidBody2D")
set ball.add_component("CircleCollider2D").radius to 0.25
body.add_impulse(vector(3.0, 5.0, 0.0))
```

Python:

```python
ball = bellows.create_entity("Ball")
ball.add_component("SpriteRenderer").texture = "Sprites/Ball.png"
body = ball.add_component("RigidBody2D")
ball.add_component("CircleCollider2D").radius = 0.25
body.add_impulse(Vec3(3.0, 5.0, 0.0))
```

### `ScriptComponent`
`path`, `class_name` (empty = first `bellows.Script` subclass in the file), `run_while_paused`
(keeps updating while the game is paused), `fields` (dict of overridden values; an entity field gives
the `Entity`, or `None`), `set_field(name, value)` (an `Entity` of the same scene, or `None` to empty an
entity field), `instance` (the running object or `None`).
(The Python class is named `ScriptComponent` because `bellows.Script` is the script base class;
`"Script"` also works as a component name.)

### Audio
* `AudioSource`: `clip` (`.wav`, `.mp3`, `.flac`, `.ogg`), `volume`, `pitch`, `loop`,
  `play_on_start`, `spatial` (3D), `min_distance`, `max_distance`, `play()`, `stop()`, `pause()`,
  `is_playing`.
* `AudioListener`: `active`. Without an active listener the primary camera hears the scene.
* `AudioSource.bus`: the bus the source plays on (default `"Effects"`).

Audio buses group sounds like a mixer: `"Master"` (everything), `"Music"` and `"Effects"`, and the buses
the project adds in Project Settings → Audio, each feeding Master or another bus. A bus's sound runs
through its chain of effects on the way. Each play starts from the project's mixer (volumes and
effects). Unknown bus names raise `ValueError`.

| Function | Description |
|----------|-------------|
| `play_sound(path, volume=1.0, bus="Effects")` | Plays a one-shot 2D sound; `False` if the clip can't be loaded. |
| `set_master_volume(volume)` / `get_master_volume()` | The Master bus volume (1 = normal, 0 = silent). |
| `bus_names()` | The audio buses: `["Master", "Music", "Effects"]` and the project's own. |
| `set_bus_volume(bus, volume)` / `get_bus_volume(bus)` | A bus's volume (1 = normal, 0 = silent, up to 4). |
| `set_bus_muted(bus, muted=True)` / `is_bus_muted(bus)` | Mutes or unmutes a bus; its volume is kept for unmuting. |
| `bus_effects(bus)` | The effects a bus's sound runs through, in order (`["low_pass", "reverb"]`). |
| `add_bus_effect(bus, effect)` | Adds an effect at the end of the chain, with its default settings; returns its number (the first is 0 in Python and 1 in ForgeScript). A bus holds up to 8. |
| `remove_bus_effect(bus, index)` | Removes one; the ones after it move up. |
| `set_bus_effect(bus, index, setting, value)` / `get_bus_effect(bus, index, setting)` | One setting of an effect, kept in its range. A reverb or delay keeps ringing through the change. |
| `set_bus_effect_enabled(bus, index, enabled=True)` / `is_bus_effect_enabled(bus, index)` | Turns an effect off and on, keeping it and its settings. |

The effects and their settings:

| Effect | Settings |
|--------|----------|
| `low_pass` | `cutoff` (20 to 20000 Hz, 1000): sounds above it are turned down, as through a wall or underwater; `resonance` (0.1 to 10, 0.707 is flat). |
| `high_pass` | `cutoff` (20 to 20000 Hz, 200): sounds below it are turned down, as on a radio or phone; `resonance`. |
| `reverb` | `room_size` (0 to 1, 0.5), `damping` (0 to 1, 0.5), `width` (0 to 1, 1), `wet` (0 to 1, 0.3), `dry` (0 to 1, 1). |
| `delay` | `time` (0.01 to 2 s, 0.35), `feedback` (0 to 0.95, 0.35), `wet` (0 to 1, 0.4), `dry` (0 to 1, 1). |
| `compressor` | `threshold` (-60 to 0 dB, -18), `ratio` (1 to 20, 4), `attack` (0.1 to 200 ms, 10), `release` (5 to 2000 ms, 120), `makeup` (0 to 24 dB, 0). |
| `limiter` | `ceiling` (-24 to 0 dB, -1): nothing gets louder than it; `release` (1 to 1000 ms, 50). |

```forge
# Muffled while the player is underwater.
set muffle to add_bus_effect("Effects", "low_pass")
set_bus_effect("Effects", muffle, "cutoff", 600)
```

## Tweens

A tween moves a property smoothly over time: a door swinging open, a menu sliding in, a sound
fading out. Tweens run while the game plays.

ForgeScript:

```forge
set door to find_entity("Door")
set menu to find_entity("Menu")
set music to find_entity("Music")
set door_tween to tween_by(door, "rotation", vector(0, 90, 0), 1.0, "out")
tween(menu, "UIRect.position", vector(0, 0, 0), 0.4, "back out")
tween(music, "AudioSource.volume", 0.0, 2.0, "linear", delay: 3.0)
```

Python:

```python
door_tween = bellows.tween_by(door, "rotation", (0, 90, 0), 1.0, "out")
bellows.tween(menu, "UIRect.position", (0, 0, 0), 0.4, "back out")
bellows.tween(music, "AudioSource.volume", 0.0, 2.0, "linear", delay=3.0)
```

| Function | Description |
|----------|-------------|
| `tween(entity, property, to, seconds, ease="in out", delay=0.0)` | Moves `property` from where it is to `to` over `seconds`, and returns a `Tween`. |
| `tween_by(entity, property, amount, seconds, ease="in out", delay=0.0)` | The same, adding `amount` to the property. A rotation turns by the whole amount, so `(0, 720, 0)` spins twice. |
| `stop_tweens(entity, property="")` | Stops the entity's tweens (only those of `property` when it is given); returns how many it stopped. |

- **Properties** are named as scripts name them. On the entity: `position`, `local_position`,
  `rotation` and `scale`. On a component: `"Component.property"` for any of its number or vector
  properties, such as `"UIImage.color"`, `"Text.color"`, `"UIRect.position"`, `"UIRect.size"`,
  `"AudioSource.volume"`, `"PointLight.intensity"` or `"Camera.fov"`. A name that can't be tweened
  raises `ValueError` listing the ones that can.
- **Values** fit the property: a number, a `Vec3` (or a list of 3 numbers), a `Vec2` (or 2 numbers),
  and 4 numbers for a color, such as `Vec4(1, 1, 1, 0)` or `[1, 1, 1, 0]`.
- **Easing styles** are ForgeScript's `ease()` styles: `"linear"`, `"in"`, `"out"`, `"in out"`,
  `"sine in"`, `"sine out"`, `"sine in out"`, `"back in"`, `"back out"`, `"bounce out"` and
  `"elastic out"`.
- `seconds` and `delay` are from 0 to 1,000,000; `seconds=0` sets the value at once. A tween reads
  its starting value when its delay ends, so tweens with growing delays follow on from each other.
- **One at a time:** a new tween of the same entity and property replaces the running one, which
  stops where it is. Euler-angle properties (`rotation`, `Transform.rotation`,
  `Transform.rotation_degrees`) turn the shortest way.
- Tweens run in game time before scripts' `on_update`, so `set_paused` holds them, except those with
  `while_paused` set (for pause menus). They keep going through `load_scene` for kept entities; a
  destroyed entity or a removed component ends its tween quietly. A scene can have 10,000 running.
- Tweening a dynamic `RigidBody`'s position fights the physics; make the body kinematic.
- When a tween reaches its end, every script gets the event **`tween finished`** with the entity,
  the property and the tween's `id` (`on_event`, or ForgeScript's `when tween finished with ...`).
  Stopped tweens and those repeating forever send none.

`Tween` (what `tween` and `tween_by` return):

| Member | Description |
|--------|-------------|
| `id`, `entity`, `property` | What it was made for (still readable once it has ended). |
| `running` | True until it ends; paused, or waiting out its delay, counts as running. |
| `finished` | True once it reached its end; false when it was stopped or replaced. |
| `progress` | 0 to 1 over every repeat (the current run when repeating forever). |
| `repeat` | How many more runs after the first: 0, a count, or -1 for forever. |
| `yoyo` | Every other run goes back the way it came. |
| `while_paused` | Keeps moving while the game is paused. |
| `stop()`, `pause()`, `resume()` | `stop` sends no `tween finished`. Each returns `False` once the tween has ended. |
| `complete()` | Jumps to the end, repeats included; `tween finished` follows with the next frame. |

In ForgeScript, wait for a tween with `wait until`:

```forge
when clicked
	set slide to tween(self, "UIRect.position", vector(0, 0, 0), 0.4, "back out")
	wait until slide.finished
	say "The menu is in"
end
```

## Navigation

Agents walk on a scene's **navmesh**, baked from its static colliders (box, sphere, capsule and mesh
colliders on static bodies; not triggers or moving bodies), its terrains (those with Collision on;
holes left out) and its [`NavLink`](#navlink)s in **Scene Settings → Navigation**, where
the agent's radius, height, step height and steepest slope are set. **Bake Navigation** saves it beside
the scene (`Scenes/Level.bnav`, shipped with the game), and it loads with the scene, `load_scene`
included. The settings panel says when the navmesh is out of date. Without a navmesh these functions
raise `ValueError` saying how to bake one.

| Function | Description |
|----------|-------------|
| `find_path(start, end)` | The corners of the shortest walkable path, both ends included, as a list of `Vec3`; an empty list when either end is off the navmesh or nothing connects them. When the end can't be reached, the path goes as close as it can. |
| `nearest_navigable_point(point, search=2.0)` | The nearest point an agent can stand on, within `search` meters to the side (0 to 1000), or `None`. |
| `is_navigable(point)` | True when an agent can stand there: over the navmesh, within a step of its surface. |
| `bake_navigation(area_min=None, area_max=None)` | Bakes the navmesh again, for worlds built while the game runs. With no area it bakes the whole scene now (a big world takes a moment) and raises `ValueError` with the reason when there's nothing to walk on. With an area (two opposite corners; only the sides count) it bakes just the navmesh's 32 m squares the area touches, on the job system's worker threads while the game goes on; the new navmesh takes over a frame or more later, and agents walk on, finding new paths. Areas asked for while one bakes are baked together after it. Ground beyond what the navmesh covers needs a whole bake. |
| `is_navigation_baking()` | True while an area `bake_navigation` is baking or waiting to. |

ForgeScript:

```forge
set route to []

when created
	set route to find_path(my position, find_entity("Gate").position)
end
```

Python:

```python
class Guard(bellows.Script):
    def on_create(self):
        self.route = bellows.find_path(self.entity.position, bellows.find_entity("Gate").position)
```

## Materials

ForgeScript:

```forge
set gold to Material("Gold", color: [1.0, 0.77, 0.34, 1.0], metallic: 1.0, roughness: 0.2)
set my get_component("MeshRenderer").material to gold
gold.save("Materials/Gold.bmat")          # Optional: write it into the project
```

Python:

```python
gold = bellows.Material("Gold", color=(1.0, 0.77, 0.34, 1.0), metallic=1.0, roughness=0.2)
entity.get_component(bellows.MeshRenderer).material = gold
gold.save("Materials/Gold.bmat")          # Optional: write it into the project
```

Every `save(path)` and `create_file(path)` writes inside the project's assets, and so does a Terrain's or
Voxel Terrain's `save()`, back to its `terrain` or `voxels` file. The path is relative to the Assets folder,
like `"Materials/Gold.bmat"`. An absolute path, a drive letter or a `..` part raises `ValueError`.

`Material(name="Material", color=None, metallic=0.0, roughness=0.5)` creates a runtime material;
`Material.load(path)` opens a `.bmat`. Properties: `name`, `path`, `color`, `metallic`,
`roughness`, `emissive` (`Vec3`), `emissive_intensity`, `alpha_mode` (`"Opaque"`, `"Mask"`,
`"Blend"`), `alpha_cutoff`, `double_sided`, `unlit` (shown as its color and emissive with no
lights, shade or shadows on it, for flat-shaded art and sprites; it still casts shadows), `texture_filter` (`"Linear"`, smooth, or `"Nearest"`,
pixelated for pixel art and palettes), `wrap_u` and `wrap_v` (`"Repeat"`, `"Clamp"`, `"Mirror"`),
`normal_strength`, `uv_tiling`, `uv_offset`, and the
texture slots `albedo_map`, `normal_map`, `metallic_roughness_map` (glTF layout: roughness in G,
metallic in B), `roughness_map` and `metallic_map` (grayscale, as downloaded texture sets have them),
`occlusion_map`, `emissive_map` (asset paths; `None` clears). Each texture slot has a UV map beside it:
`albedo_uv_map`, `normal_uv_map`, `metallic_roughness_uv_map`, `roughness_uv_map`, `metallic_uv_map`,
`occlusion_uv_map` and `emissive_uv_map`, the mesh UV map (0 to 7) that texture reads. An imported model's
materials take them from the file; a map the mesh doesn't have reads map 0, and a number outside 0 to 7
raises `ValueError`. Texture files can be PNG, JPG, TGA,
BMP or OpenEXR (`.exr`); a `.hdr` image works too. As material maps, EXR and HDR images are stored
at 8 bits per channel (values above 1 are clipped). Sky Light environments take `.hdr` or `.exr`. `save(path)` writes
a `.bmat`.

A material can draw with a custom shader (a `.bshader`, see [Shaders.md](Shaders.md)):

ForgeScript:

```forge
set glass to Material.load("Materials/Glass.bmat")
set glass.shader to "Shaders/Dissolve.bshader"            # "" for none
glass.set_shader_parameter("amount", 0.4)
glass.set_shader_parameter("edge_color", [1.0, 0.5, 0.0, 1.0])
say glass.shader_parameters                             # ["amount", "pattern_scale", "edge_width", ...]
```

Python:

```python
glass = bellows.Material.load("Materials/Glass.bmat")
glass.shader = "Shaders/Dissolve.bshader"            # "" for none
glass.set_shader_parameter("amount", 0.4)
glass.set_shader_parameter("edge_color", Vec4(1.0, 0.5, 0.0, 1.0))
print(glass.shader_parameters)                       # ['amount', 'pattern_scale', 'edge_width', ...]
```

`shader` is the shader's asset path; a path that isn't a `.bshader` in the project raises `ValueError`.
`shader_parameters` lists its settings (its `uniform`s) in the file's order. `set_shader_parameter(name,
value)` sets one for this material: `True`/`False` for a `bool`, a number for a `float` or an `int` (a whole
one), a `Vec2`, `Vec3`, `Vec4` or `Color` (or a list of 2 to 4 numbers) for a vector, and a texture's path for a
`sampler2D` (`""` for none). A name the shader hasn't got, or a value of the wrong kind, raises `ValueError`.
`cull_margin` (meters, 0 to 1000, 1 to start) is how far its shader's `vertex()` may move the mesh's points;
culling gives the mesh that much more room. `get_shader_parameter(name)` gives the material's value, or the shader's default: a number, `True`/`False`, a
`Vec3` for a `vec3`, a list of numbers for a `vec2` or `vec4`, a path for a texture. `shader_errors` lists why
the shader isn't drawn (`"Dissolve.bshader:12: ..."`), empty when it compiled. In the editor a shader saved
during Play compiles again at once, and `shader_errors` and `shader_parameters` read the new file from then on,
for every material that uses it.

## Textures scripts draw on

ForgeScript:

```forge
set screen to find_entity("Screen")
set minimap to Texture("Minimap", 128, 128, [0.1, 0.1, 0.1, 1.0])
minimap.fill_rect(60, 60, 8, 8, [1.0, 0.8, 0.0, 1.0])     # The player
set screen.get_component("SpriteRenderer").texture to minimap.path
minimap.save("Textures/Minimap.png")      # Optional: write it into the project
```

Python:

```python
minimap = bellows.Texture("Minimap", 128, 128, (0.1, 0.1, 0.1, 1.0))
minimap.fill_rect(60, 60, 8, 8, (1.0, 0.8, 0.0, 1.0))     # The player
screen.get_component(bellows.SpriteRenderer).texture = minimap.path
minimap.save("Textures/Minimap.png")      # Optional: write it into the project
```

`Texture(name, width, height, color=None)` makes a picture a script draws on, or a camera draws its view into (`Camera.target_texture`), 1 to 4096 pixels wide
and high, filled with `color` (clear when it's `None`). Its `path`, `"Runtime/Textures/<name>.png"`,
goes wherever an image path goes: a material's `albedo_map` and other texture slots, a SpriteRenderer's
or UI Image's `texture`, a particle emitter's, trail's, beam's, effect shape's or decal's. What's drawn
shows from the next frame, however many pixels changed. Pixels count from (0, 0) at the top left; `x`
goes right and `y` down, as in an image file. Each channel is kept to 8 bits, as in an image file, so
`get_pixel` gives back the color set, to the nearest of 256 steps.

Making a texture with a name already in use gives that texture, filled again, when it's the same size
(so a game that makes its textures when it starts can be played again in the editor); another size
raises `ValueError`. Textures last until the project closes, from one scene to the next, as script-made
materials do. Like those, they aren't saved in scenes: to keep one, `save` it and use the file.

| Member | |
|--------|---|
| `name`, `path`, `width`, `height` | Read-only |
| `set_pixel(x, y, color)`, `get_pixel(x, y)` | One pixel; one outside the texture raises `ValueError` |
| `fill(color)` | Every pixel |
| `fill_rect(x, y, width, height, color)` | A rectangle from (x, y) at its top left; the part outside the texture is left out |
| `save(path)` | Writes a `.png` file in the project, which can then be used like any image |
| `remove()` | Forgets it, so its name can be used again; what already shows it keeps its last pixels |
| `Texture.find(name)` | The texture with that name or path, or `None` |

## Meshes scripts build

ForgeScript:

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

Python:

```python
wave = bellows.Mesh("Wave")
size = 20
points = [(x - size / 2, 0.0, z - size / 2) for z in range(size + 1) for x in range(size + 1)]
triangles = []
for z in range(size):
    for x in range(size):
        a = z * (size + 1) + x          # This square's corner at the back left
        b, c, d = a + 1, a + size + 2, a + size + 1
        triangles += [a, d, c, a, c, b]  # Counter-clockwise seen from above
wave.build(points, triangles, uvs=[(p[0] / size + 0.5, p[2] / size + 0.5, 0.0) for p in points])
pool.get_component(bellows.MeshRenderer).mesh = wave.path

# Every frame: move the points, the triangles stay.
wave.points = [(p.x, 0.3 * math.sin(p.x + bellows.time() * 2.0), p.z) for p in wave.points]
```

`Mesh(name)` makes a mesh a script builds from points and triangles, empty until `build` builds it. Its
`path`, `"Runtime/Meshes/<name>.glb"`, goes wherever a mesh path goes: a MeshRenderer's `mesh`, Mesh
Instances, a Path Spawner. Points are in the entity's own space, like a model's. `build(points, triangles,
normals=[], uvs=[], colors=[])` builds it anew: `triangles` lists three point numbers (counted from 0
in Python and from 1 in ForgeScript) per triangle, counter-clockwise seen from its front. Without
`normals` they're worked out from the triangles, smooth where triangles share a point (give a corner
its own points to keep it sharp), and worked out again whenever the points move. Without `uvs`, every point's is 0. UVs are `Vec3`s whose `z` is ignored.
`colors`, one per point, multiply the material's color (and its alpha), as a glTF model's point colors do;
left out, the mesh has none and shows the material's color.

Setting `points` moves the points, as many as before, and can be done every frame: the mesh is sent to
the GPU once a frame, however many times it changed. With a `MeshCollider` on a static body whose
MeshRenderer shows the mesh, the body collides with the mesh as it is at each physics step: bodies
resting on it ride it as it moves, and wake when it moves away from under them. Building the collider
costs more than drawing, so a mesh that changes every frame and collides is best kept to a few thousand
triangles.

Making a mesh with a name already in use gives that mesh, emptied (so a game that builds its meshes when
it starts can be played again in the editor). Meshes last until the project closes, from one scene to
the next, as script-made textures do. They aren't saved in scenes: to keep one, `save` it and use the
model.

| Member | |
|--------|---|
| `name`, `path`, `point_count`, `triangle_count` | Read-only |
| `build(points, triangles, normals=[], uvs=[], colors=[])` | Builds it anew; mistakes (a triangle using a point that isn't there, a list of the wrong length) raise `ValueError` and change nothing |
| `points` | Where its points are; setting it keeps how many there are |
| `normals` | The way each point's surface faces; setting them stops working them out until the next `build` |
| `uvs` | Each point's texture position |
| `colors` | Each point's color; `[]` for none |
| `triangles` | Read-only: three point numbers per triangle |
| `save(path)` | Writes a `.glb` model in the project (`"Models/Rock.glb"`), with its point colors and a plain white material, which can then be used like any model |
| `remove()` | Forgets it, so its name can be used again; what already shows it keeps its last shape |
| `Mesh.find(name)` | The mesh with that name or path, or `None` |

## Tilesets

A tileset (`.btileset`) is one image cut into a grid of tiles, numbered left to right, then top to
bottom (from 0 in Python, from 1 in ForgeScript), and which of them are solid or one-way platforms.
TileMaps name it by its path, so every map using it changes when it does. The editor makes them (Content panel: **+ > TileSet**, or right-click an image >
**Create TileSet**); scripts can too:

ForgeScript:

```forge
set tiles to TileSet("Textures/Forest.png", tile_size: vector(16, 16, 0))
for each solid in [1, 2, 3] do
	tiles.set_collision(solid, "Solid")
end
tiles.set_collision(4, "Platform")         # A wooden ledge to jump up through
tiles.save("Tiles/Forest.btileset")
```

Python:

```python
tiles = bellows.TileSet("Textures/Forest.png", tile_size=Vec3(16, 16, 0))
for solid in (0, 1, 2):
    tiles.set_collision(solid, "Solid")
tiles.set_collision(3, "Platform")         # A wooden ledge to jump up through
tiles.save("Tiles/Forest.btileset")
```

`TileSet(texture="", tile_size=Vec3(16, 16, 0))` makes one; `TileSet.load(path)` opens a `.btileset` (the
same one its TileMaps use). Properties: `path` (where it was loaded from or saved to), `texture`,
`tile_size`, `margin` (pixels left empty around the image's edge) and `spacing` (pixels between
tiles), all whole pixels as `Vec3` (x and y used), and `filter` (`"Nearest"`, sharp, the default, or
`"Linear"`, smooth: give the tiles spacing in the image then, or their neighbors' edges blend in).
`get_collision(tile)` and `set_collision(tile, collision)` read and set `"Solid"`, `"Platform"` (one-way:
bodies land on its top and pass through it from below and the sides) or `"None"`; `solid_tiles` and
`platform_tiles` list them. `save(path)` writes a `.btileset`; TileMaps naming that path use it
from then on.

**Terrains** (auto-tiling): a terrain is a kind of ground, wall or water whose tiles a TileMap picks for
each cell from its neighbors. Each tile of a terrain says which of its eight neighbors it joins up with
(`"N"`, `"NE"`, `"E"`, `"SE"`, `"S"`, `"SW"`, `"W"`, `"NW"`). A terrain's mode says which count: `"Sides"`
(the four sides only: 16 tiles cover every case) or `"CornersAndSides"` (a corner too, where both sides
beside it join: the 47 tiles of a "blob" set). Painting a terrain picks, for each cell and its terrain
neighbors, the tile that joins exactly the neighbors of the same terrain, or else the closest (a side
that doesn't match counts more than a corner); where several tiles fit as well (variants), each cell
picks one of them, the same one every time. In the editor: the tileset's **Tileset Settings >
Terrains** (click a tile's middle to put it in a terrain, its edges and corners for the neighbors it
joins), then choose the terrain in the Tile Palette and paint. A map stores the tiles picked, so terrains
cost nothing while the game runs. Scripts: `terrains` (names), `add_terrain(name, mode="CornersAndSides")`,
`remove_terrain(name)` (its tiles belong to none), `set_tile_terrain(tile, terrain, joins=[])` (`""` for
none), `get_tile_terrain(tile)` and `get_tile_joins(tile)`.

**Animated tiles**: a tile can show other tiles in turn (water, torches, swaying plants), usually
starting with itself. `set_animation(tile, frames, fps=6)` (frames are tile numbers; `[]` stops it),
`get_animation(tile)` and `get_animation_fps(tile)`. In the editor: **Tileset Settings > Animation**.

ForgeScript:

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

Python:

```python
tiles = bellows.TileSet.load("Tiles/Forest.btileset")
tiles.add_terrain("Ground", "Sides")
for joins in range(16):    # Tiles 8 to 23: 8 + the sides each joins (N 1, E 2, S 4, W 8)
    tiles.set_tile_terrain(8 + joins, "Ground", [name for bit, name in ((1, "N"), (2, "E"), (4, "S"), (8, "W")) if joins & bit])
tiles.set_animation(30, [30, 31, 32, 33], fps=5)   # Water
tiles.save("Tiles/Forest.btileset")
```

The file is JSON. Each tile with anything set has one entry (old files with only `Collision` still read):

```json
{
	"Texture": "Textures/Forest.png", "TileSize": [16, 16], "Margin": [0, 0], "Spacing": [0, 0], "Filter": "Nearest",
	"Terrains": [ { "Name": "Ground", "Mode": "Sides", "Color": [0.45, 0.72, 0.33] } ],
	"Tiles": [
		{ "Tile": 8, "Collision": "Solid", "Terrain": "Ground", "Joins": ["E", "S"] },
		{ "Tile": 30, "Animation": { "Frames": [30, 31, 32, 33], "Fps": 5 } }
	]
}
```

## Sprite frames

A sprite frames set (`.bspriteframes`) holds a character's or object's animation clips: each clip has a
name, a rate (`Fps`, 0.1 to 1000), whether it loops, and its frames in order. A frame is a cell of the
clip's sheet (an image cut into a grid of equal cells, numbered from 0 left to right, then top to
bottom, past its margin and spacing, as the file's `Cell` gives them) or an image of its own, shown whole; each
frame can show longer than the others (`Duration` 2 holds it twice as long), and can send an animation
event as it starts to show (`Event`, up to 64 characters; see [Animation events](#animation-events)).
Clip names are unique in a set. SpriteAnimators name a set by its path, so editing it in the editor changes every sprite playing it.

The editor makes them: the Content panel's **+ > Sprite Frames**, or right-click an image > **Create
Sprite Frames** (one clip of every cell, its cell size guessed from the image's shape: a row of square
frames, a column of them, or the whole image). Selecting the file shows its clips, a playing preview,
the frames (drag them to reorder, or drop images on them) and the sheet (click a cell to add it;
Shift+click adds every cell from the last one added). The file is JSON:

```json
{
	"Clips": [
		{
			"Name": "Run", "Texture": "Sprites/Hero.png",
			"CellSize": [16, 16], "Margin": [0, 0], "Spacing": [0, 0],
			"Fps": 12, "Loop": true,
			"Frames": [ { "Cell": 4, "Duration": 1 }, { "Cell": 5, "Duration": 1, "Event": "footstep" }, { "Texture": "Sprites/Hero Kick.png", "Duration": 2 } ]
		}
	]
}
```

## Editor automation (`bellows.editor`)

Inside the editor (Console, `--run-script` automation and the agent server) the additional module
`bellows.editor` controls the editor itself: projects, scenes, play mode, undo, selection,
screenshots and exporting. See [EditorAutomation.md](EditorAutomation.md).
