# MageCap ForgeScript for AI assistants

AI assistants (Claude, ChatGPT, Gemini and the rest) were not trained on ForgeScript: everything one
knows about it comes from the files you give it. This page is the one file to give it for small jobs.
It has a prompt to paste, the places where ForgeScript differs from Python and GDScript, the engine
basics, and how the assistant can check its own scripts. For bigger jobs, attach the files in
[Which files to attach](#which-files-to-attach) too.

Every ForgeScript example on this page is checked by ForgeScript's tests (`ForgeScriptDocExamples`).

## The prompt

Paste this at the start of a new chat, then attach this file (and, for bigger jobs, the files below):

```text
You are writing MageCap ForgeScript, the scripting language of the MageCap Bellows game engine.
You were not trained on it, so use only the attached files and never guess from Python or GDScript.

Rules that are easy to get wrong:
- Lists, grids and the engine's numbered things count from 1. items[1] is the first item.
- Blocks end with "end". Indentation is only for reading. No ":" at the end of a line.
- Only false and nothing count as false. 0, "" and [] count as true; test with "is empty".
- "set x to 1" makes a variable and changes it. Inside a function it makes a new local unless the
  script already has a variable with that name, so check the spelling of every name you set.
- Change numbers with "add 10 to score", "take 1 from lives", "multiply x by 2".
- Compare with "is" ("a is b"). Logic is "and", "or", "not".
- "show pause_menu" without brackets is the phrase that shows a widget; "show(x)" and "show (x)"
  both call the built-in show function, which prints x and leaves the widget hidden.
- In a call, named values come after the others: attack(goblin, crit: 5).

When you write a script:
1. Start from the closest Cookbook recipe if one fits.
2. Use only functions, events and phrases that the attached files describe.
3. If you can run commands, check every script with:
   forgescript --check --json <file>
   (add --api <path to forgescript-api.json> only if that file isn't next to forgescript)
   and fix every "error", and fix or explain every "warning", before you answer. A clean check
   doesn't prove every function you call exists: a misspelled or made-up function name is only
   found when the line runs, so call only functions the attached files list.
   If you can't run it, say so, so the script gets checked before it is used.
```

## Where ForgeScript differs

| You may be used to | ForgeScript | Notes |
|---|---|---|
| `items[0]` | `items[1]` | `items[-1]` is the last item. |
| `if x:` and indentation | `if x then` ... `end` | `end` closes every block. `then` and `do` can be left out. |
| `elif` | `else if` | |
| `x = 1`, `var x = 1` | `set x to 1` | The same line makes and changes a variable. |
| `score += 10` | `add 10 to score` | Also `take ... from`, `multiply ... by`, `divide ... by`. |
| `a == b`, `a != b` | `a is b`, `a is not b` | `==` works too. Lists and maps compare by what they hold. |
| `&&`, `\|\|`, `!` | `and`, `or`, `not` | |
| `None`, `null` | `nothing` | `yes` and `no` mean `true` and `false`. |
| `if items:` | `if items is not empty then` | `0`, `""` and `[]` count as true. |
| `f"Hi {name}"` | `"Hi {name}"` | Every text fills in `{...}`. `\{` is a plain brace. |
| `self.health` | `my health` | `self.health` works too. |
| `def f(a, b=10):` | `function f(a, b is 10)` ... `end` | |
| `for i in range(10):` | `for i from 1 to 10 do` | Both ends are included. `by 2` steps. |
| `for x in items:` | `for each x in items do` | `for each x, position in items` gives the position too. |
| `while True:` | `repeat forever` | Needs a `wait` inside; the checker warns without one. |
| `a if c else b` | `a if c otherwise b` | |
| `class Enemy:` | `kind Enemy` ... `end` | `new Enemy(...)`; `function setup(...)` runs on `new`. |
| `try` / `except` | `try` ... `catch problem` ... `end` | `fail value` raises an error. |
| `7 // 2` | `floor(7 / 2)` | Every number is a decimal number. Power is `^`. |
| `time.sleep(2)` | `wait 2 seconds` | Also `wait 3 frames`, `wait until ready`. Only the current task waits. |

Three traps that don't look like traps:

- **A misspelled `set` makes a new variable.** Inside a function, `set scor to score + 1` makes a local
  named `scor` and leaves `score` alone. The checker warns about it (ForgeScript 2.1.0 and later):
  "'scor' is set here but never used. Did you mean 'score'?" Treat every warning as something to fix.
- **Numbers and coordinates.** Positions count from 1: list items, `grid()` spots, and, since
  ForgeScript 2.0.0 (2.0.1 for sprite frames' events), the engine's numbered things (a path's points, tiles, sprite frames and their
  events, a camera's screen effects, a bus's effects, MeshInstances' copies, a Terrain's layers, a
  Mesh's triangle points, a dropdown's option). Where Python writes `-1` for none, ForgeScript writes
  `0`: `get_cell(x, y)` gives `0` for an empty cell, so `if get_cell(x, y) is -1` is never true.
  Coordinates are not positions: tile-map cells, terrain grid points and pixels start at 0. Where the
  Scripting API says a number counts from 0 in Python and from 1 in ForgeScript, use 1.
- **The full Scripting API shows Python too.** Use [EngineAPI.md](EngineAPI.md), which is ForgeScript
  only; from the [Scripting API reference](../ScriptingAPI.md), copy only the blocks labelled ForgeScript.

## A script for an entity

A `.forge` file attached with a Script component runs once for each entity that has it. `self` is the
entity, and `my position` means `self.position`. Top-level lines that set a plain value become
Inspector settings: `set speed to 4.0` is a decimal setting, `set lives to 3` a whole-number one.

```forge
set speed to 4.0

when created
	say "{my name} is ready"
end

when update with delta
	if is_key_down("D") then
		set my position to my position + vector(speed * delta, 0, 0)
	end
	if is_key_down("A") then
		set my position to my position - vector(speed * delta, 0, 0)
	end
end

when collided with other
	if other.name is "Coin" then
		destroy(other)
	end
end
```

The events every entity script gets: `when created`, `when update with delta`,
`when physics update with delta`, `when destroyed`, `when collided with other`,
`when collision ends with other`, `when entered by other`, `when exited by other`, and
`when reloaded`. UI widgets send `when clicked with widget`, and `when "Resume" is clicked` runs only
when the click came from the entity named Resume (in the widget's script or a parent's). The engine sends more (a tween finishing, a scene loaded, a field
changed, the game quitting): [EngineAPI.md](EngineAPI.md)'s Events section lists them all.
`trigger door opened with self` sends an event of your own to every running script.

Engine calls take named values after the others, with the names in the Scripting API, including
names that are ForgeScript words (2.0.2):

```forge
set sword to create_entity("Sword", parent: self)
set hit to raycast(my position, vector(0, -1, 0), 1.1, ignore: self)
```

## How an assistant checks its scripts

The `forgescript` tool is built from the repository's `ForgeScript` folder (see its
[README](../../ForgeScript/README.md)). An assistant that can run commands should check every script
before it answers:

```text
forgescript --check --json Scripts/Player.forge
```

- The engine's functions, events and phrases come from `forgescript-api.json`, which MageCap Bellows
  installs next to `forgescript`. When it isn't there (a copy of the tool built on its own), add
  `--api <path>`; in the repository that's `--api Resources/forgescript-api.json`.
- The exit code is `0` with no mistakes (warnings don't change it), `65` with mistakes, `66` when a
  file can't be read, and `64` for a wrong command. `--strict` makes a warning exit with `1`.
- `--stdin --name Player.forge` checks text piped in instead of a file.

The output is one line of JSON. A script with a misspelled name gives a warning with a fix:

```json
{"file":"Player.forge","diagnostics":[{"line":4,"column":6,"endColumn":11,"severity":"warning","message":"'helth' isn't set anywhere, so this line will stop with a mistake when it runs. Did you mean 'health'?","fix":{"title":"Change to 'health'","line":4,"column":6,"endLine":4,"endColumn":11,"newText":"health"}}]}
```

and a Python habit gives a mistake, also with a fix:

```json
{"file":"Score.forge","diagnostics":[{"line":2,"column":8,"endColumn":12,"severity":"error","message":"Expected a value here, but found '='. To add to a value, write: add 10 to score","fix":{"title":"Write: add 10 to score","line":2,"column":1,"endLine":2,"endColumn":12,"newText":"add 10 to score"}}]}
```

`severity` is `"error"` for a mistake (the script won't run) or `"warning"` (it runs, but probably not
as meant). A `fix` replaces the text from `line`:`column` up to `endLine`:`endColumn` (1-based bytes,
the end not included) with `newText`. `forgescript --test file.forge` runs a script's `test` blocks.

## Which files to attach

Give an assistant the smallest set that covers the job. Sizes are about what the files weigh now.

| For | Attach |
|---|---|
| A small script | this file |
| Most game scripts | this file, [Reference.md](Reference.md) (19 KB), [ComingFromPythonAndGDScript.md](ComingFromPythonAndGDScript.md) (14 KB) and [Cookbook.md](Cookbook.md) (38 KB, 32 checked recipes) |
| Engine features | [EngineAPI.md](EngineAPI.md) (166 KB: every engine function, phrase, event and type, in ForgeScript's words), or only its sections the script needs |
| Questions the others don't answer | [LanguageGuide.md](LanguageGuide.md) (104 KB, or the chapters needed) and [Specification.md](Specification.md) (67 KB, the exact rules) |

Not needed for game scripts: [Embedding.md](Embedding.md) (putting ForgeScript in a C++ program),
`ForgeScript/AGENTS.md` (for people changing the language) and `ForgeScript/CHANGELOG.md`.
