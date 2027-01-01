# ForgeScript changes

Each version of the language and its `forgescript` tool, newest first. The version is set in
`Source/ForgeScript/ForgeScript.h` and shown by `forgescript --version`, the language server's
`serverInfo` and MageCap Bellows' `Install.json` (`ForgeScriptVersion`). The minor number goes up
with new language or tool features, the patch number with fixes.

Built by MageCap Games. AI tools assist with development; every change is directed, reviewed and tested by a human developer before release.

## 2.1.0 (not released yet)

- **A warning for a variable set but never used** (Ron, Jan 1, after the AI starter bundle showed it): in
  a function, `set scor to score + 1` made a new variable `scor`, left `score` alone, and passed
  `--check --strict`. Now a variable a function, handler, timer or test sets and never reads warns
  "'scor' is set here but never used. Did you mean 'score'?", with the fix. When another function reads
  a script variable of that name, it explains the two variables and how to make the script's one.
  Script variables, parameters, loop names, `catch` names, event values and `_` are left out. For an
  unused name among several taken apart, the warning suggests `_` instead.
- **`_` can take several values apart:** `set r, _, _ to color` was "'_' is named twice". `_` takes any
  number of values nobody needs; other names still appear once.
- **Misspelled fields:** `set my scor to ...` in a kind's function, where the kind and its parents make
  no such field, nothing in the script reads one, and exactly one field is close (`score`), warns "The
  field 'scor' is set here but never read in this script. Did you mean 'score'?", with the fix. Only
  with a close name (Ron, Jan 1), since a field can also be read in ways no checker sees: by a name
  worked out while the game runs, by `for each name, value in` an object, or from another script. Two
  fields the same function sets (`name` and `game`) are two fields, however close. A kind whose parent
  is in another script, and a script that calls `to_data`, are left out.
- **Fixed: Cookbook recipe 24** (a HUD that shows the score) stopped with an error when it ran: its
  `when created` set a `_label` of its own, so `show_score` read a script variable nothing had set. The
  new warning found it. The recipe now makes `_label` at the top, and a test runs it.
- Run over every script in the repository (98 files and 217 doc examples), the warnings gave 18, all
  right: 16 in ForgeScript's own test scripts, which set values on purpose, one in a guide example
  (which now uses its variable) and the recipe.
- **New docs for writing ForgeScript** (Ron, Jan 1, from his AI starter bundle):
  `docs/ForgeScript/EngineAPI.md` has every MageCap Bellows function, phrase, event and type in
  ForgeScript's words and counting, without the Python examples. `Tools/MakeForgeScriptApiDoc.py` makes it from
  `forgescript-api.json` and the Scripting API's ForgeScript parts, and the `ForgeScriptEngineApiDoc`
  test fails when it's out of date. `docs/ForgeScript/ForAI.md` is the one page to give an AI assistant:
  a prompt to paste, the traps, and how it checks its scripts with `forgescript --check --json`. The
  README's options table now lists `--strict`.
- **The Bellows Script Editor colors a value's name as a name,** even a ForgeScript word (`parent:` in
  `create_entity("Sword", parent: self)`): a word right after `(`, `{` or `,` and before `:`. (VS Code,
  since 2.0.2, colors any word before `:` as a name, since its grammar can't see brackets.)

## 2.0.2 (not released yet)

- **A value's name in a call can be a keyword** (Ron, Jan 1): `create_entity("Sword", parent: self)`,
  `instantiate(path, parent: holder)`, `tween(e, "position", to: v)`, ScreenEffects' `move_effect(1, to: 2)`
  and `find_path(start: a, end: b)` stopped with a mistake at the keyword, so these engine values could
  only be given in order. Inside `( )` and `{ }`, the lexer now makes a keyword right before `:` a plain
  name, so the compiler, the formatter, the language server's outline and the settings reader all read
  it as a name. The checkers warn about one the function doesn't have, as for other names.
- **Fixed: `end` as a map key inside a function** (found while checking this fix): `set m to {end: 1}` in a
  function, a handler or a kind's function was a mistake, since the `end` closed the block, and the
  formatter refused `{end: 1}` anywhere. It's a key now, like `{if: 1}`.
- **VS Code:** a word right before `:` is colored as a name, not a keyword.
- **Docs:** the Specification describes 2.0.2. It said 1.6.0 and had no rules for 1.10.0's loops spread
  over frames, worker scripts and types after `as` (`set`, `queue`, `priority queue`, `grid`): sections
  5.5, 7 and a new 10.3. The Scripting API's prose says where a number counts from 0 in Python and from
  1 in ForgeScript (SpriteAnimator frames, tiles, bus effects, a Mesh's triangle points, a dropdown's
  option), so a section read on its own isn't misleading.

## 2.0.1 (2026-12-30)

- **SpriteAnimator `events()` gives frames from 1** (Ron, Dec 28), like `frame`, `start_frame` and the
  Sprite Frames editor. 2.0.0 missed it and gave them from 0. A script that added 1 to those frame
  numbers itself needs that taken out. Python keeps counting from 0.

## 2.0.0 (2026-12-25)

- **The engine's numbered things count from 1** (Ron, Dec 21 and 22): bus effects, MeshInstances'
  copies, Terrain layers, Path points, SpriteAnimator `frame` and `start_frame`, tileset tiles, a
  Mesh's triangles and a UIDropdown's option, as ForgeScript's own lists always did. None is 0, and -1
  still works. The major number goes up because scripts that used them need a change; MageCap Bellows
  0.11.0's notes list every name and what to change. Python keeps counting from 0.
- **For hosts:** the engine's binder converts (`ScriptPosition` in Bellows' `ScriptApi.h`); the language
  itself is unchanged.

## 1.11.0 (2026-12-17)

- **Render scale, sharpness and HDR in plain English** (Ron, 11:28 PM CT Dec 13; MCBellows added the
  functions for 0.10): `the render scale`, `change the render scale to 0.67`, `the sharpness`, `change
  the sharpness to 0.5`, `the screen can show HDR`, `HDR is on`, `turn HDR on`, `turn HDR off`, `the HDR
  peak brightness`, `change the HDR peak brightness to 1500`, `the HDR UI brightness` and `change the HDR
  UI brightness to 250`, for a game's graphics menu. Each phrase calls its function (`set_render_scale`,
  `set_hdr(true)` and so on), so it keeps the same range, gives back the same true or false, and refuses
  the same values; a value that isn't a number names the phrase. Names stay names: a script's own
  `change(x)` function, or a variable called `HDR`, works as before.
- **A phrase whose second word is an operator leaves names alone** (Ron, Dec 14): with a phrase like
  `HDR is on` (`is`, `and`, `or`, `of`, `contains` and `if` are such words), a line where the phrase's
  words don't carry on, like `HDR is 2` for a script's own variable `HDR`, is that name compared, as
  before the phrase existed, instead of "This phrase is not complete". As the phrase, such a line could
  only have been a mistake, so nothing that worked changes. For hosts: the same goes for phrases they
  register.
- **Fixed: a block word in an event's name closes or opens nothing** (MCBellows' find, seq 3889): in
  `when path end with who`, `wait for round end` or `trigger game end`, the `end` is part of the name, as
  the compiler always read it. Before, other tools counted it as a block's end: `forgescript --format`
  refused the script ("This 'end' has no block to close"), the outline ended the handler early, the
  Script Editor's Enter key counted it too, an Inspector setting could be read from inside the handler, and a counting loop with `trigger game end` in it could stop after its first round when the
  loop's name was set in it. The lexer now marks such words as names.

## 1.10.0 (2026-12-11)

- **Spread a long loop over frames** (Ron, 12:47 PM CT Dec 9, the first of the two thread steps
  planned for Bellows 0.9): `for each citizen in citizens over 15 frames do ... end` shares the items
  out, the same number each frame (rounded up), so a city of thousands never lands on one frame.
  - The first share runs right away. The loop waits for the next frame between shares and after the
    last one, also when the list is empty or after `stop`, so `repeat forever` around it gives one
    share a frame and never spins without waiting.
  - It waits like `wait`, so it works where `wait` does; in code that must finish right away (a
    property, a `sort_by` function) it's an error, checked when the loop starts. The number of frames
    must be 1 or more.
  - `over` isn't a reserved word: a script's own `over` and `frames` keep working. Hover help on
    `each`, the guide, the reference and the VS Code grammar describe it.
- **Worker scripts: heavy work on other cores** (Ron, 12:47 PM CT Dec 9, the second thread step;
  its details 2:27 PM CT): `set planner to start worker "Scripts/Planner.forge"` runs a script on a
  VM of its own, `tell planner new day with hour` sends it a message, `reply plans ready with plans`
  in the worker answers, and `when planner says plans ready with plans` hears the answer on the main
  thread, on a later frame. `planner.stop()` ends a worker.
  - Messages carry copies of data: numbers, text, true and false, `nothing`, vectors, lists, maps,
    grids, queues, priority queues, sets, and objects made from kinds (matched by the kind's name).
    Functions, tasks, workers and engine values can't go, and the line that tries says so.
  - A worker handles each message straight through, one at a time, in order: `wait`, `wait for`,
    `over ... frames` and timers are mistakes in a worker's script, as are the engine's functions and
    `self` in MageCap Bellows. A worker can't start another worker.
  - A mistake in a worker's script is an error on its `start worker` line, at run time and for the
    checkers (`forgescript --check`, the language server, the Bellows editor). Its run-time errors
    and `say` lines reach the host like the main script's.
  - Hosts give workers threads with `VM::SetWorkerHost`; without one (the `forgescript` tool,
    tests), workers run on the calling thread during `Update`. `VM::HasWorkerWork` tells a host
    that runs until scripts are done to keep calling `Update`. MageCap Bellows runs them on a thread
    pool of their own, beside its job system. A worker has no limit on running without a wait, since that limit guards the frame.
  - `tell`, `reply`, `says` and `worker` aren't reserved words: a script's own names keep working,
    and `when bob says hi` stays an event called "bob says hi" unless the script starts a worker
    into `bob`. Event warnings, hover help, the guide and the reference know them. The VS Code
    grammar colors `tell`, `reply`, `start worker` and the `says` in `when bob says hi`, and MageCap
    Bellows' Script Editor colors all four words wherever they appear (Ron, 7:49 PM CT Dec 9). An
    editor can't tell whether `bob` is a worker, so `says` is colored in an event named that way too.
- **Grids, queues, priority queues and sets after `as`** (Ron, 9:47 PM CT Dec 9, the design he put
  after 0.8.0 on Dec 2; found by MFC): `set visited as set to set_of([])` and
  `function search(open as priority queue)` were mistakes in 1.9.0, since `set` is the statement word
  and the type is two words; both work now, and `priority_queue` means the same as `priority queue`.
  - Sets and queues can say what their items are, like lists: `set of text`, `queue of Enemy`,
    `priority queue of Spot`. The checker compares a set's items when they're written out in
    `set_of([...])`, and leaves a script that makes its own `set_of` alone. Items added later with
    `.add(...)` aren't checked.
  - A word near one of the four (`as qeue`) is a warning with the fix ("Did you mean 'queue'?"), not a
    mistake, because it passed in 1.9.0. A word near an older type (`as nmber`) is still a mistake.
  - Like every type, they never change what runs. Signatures in the outline and hover show a type of
    several words whole: for `function f(b as list of text)` the outline showed `b as list`, and
    hover `b as list, text`. The guide, the reference, hover help on `set` and the VS Code grammar
    know them.

## 1.9.0 (2026-12-05)

- **Grids, queues, priority queues and sets** (Roadmap 3.0, item 8; Ron, 9:26 PM Nov 28), four new
  kinds of value, each made by a built-in, with no new words or symbols:
  - `grid(width, height, fill)`: spots from (1, 1) at the top left, given as `x, y` or an `[x, y]`
    list; `at`, `put`, `width`, `height`, `inside`, `neighbors` (4, or 8 with `true`), `find`,
    `count`, `fill`, `positions`, `rows` and `copy`. Up to 10,000 spots a side and 1,000,000 in all.
  - `queue()`: first in, first out, with `add`, `next`, `peek`, `count`, `is_empty`, `clear`,
    `copy` and `for each`.
  - `priority_queue()`: `add(item, priority)`, and `next()` gives the lowest priority first, equal
    ones in the order added.
  - `set_of(list)` and `set_of()`: each value once, matched as `is` matches, with `add`, `remove`,
    `contains`, `x is in s`, `to_list`, `union`, `intersection`, `difference` and `for each`.
    Lists and maps go in, and come out, as copies, so a member never changes.
  - `type(x)` gives `"grid"`, `"queue"`, `"priority queue"` and `"set"`; `x is a grid` (and the
    others) tests for them; `say`, `is`, `is empty`, `length(x)` and `copy(x)` work with them; Help,
    completion and hover know their methods. Mistakes, like a spot off the grid or `next()` on an
    empty queue, say what to write.
  - A script's own `grid`, `queue`, `priority_queue` or `set_of` keeps its meaning: `x is a grid`
    is the type test only when no name `grid` is in reach.

- **Rotation math on vectors** (Roadmap 3.0, item 9; Ron, 11:33 PM Nov 28): `angle_to`,
  `signed_angle_to`, `rotated`, `turned_toward`, `heading`, `project_onto`, `bounce_off` and
  `slide_along`, in degrees, with a positive angle turning left (counterclockwise seen from above),
  as a positive y in an entity's rotation does. Quarter turns are exact, and results that miss a
  whole number only by rounding are that whole number. A direction with no length, among others, is an error
  that says what to write. These are names on vectors only, so nothing that works today changes.

- **Saving and loading objects** (Roadmap 3.0, item 10; Ron, 12:36 AM Nov 29): `to_data(value)`
  turns objects made from kinds, and grids, queues, priority queues and sets, into plain data that
  `save_data` takes, each marked with a `"kind of"` entry; `from_data(data)` turns it back, finding
  kinds by name in the script and the scripts it uses. Fields get their starting values, then the
  saved ones; `setup` and field handlers don't run. Functions, tasks, entities and data that holds
  itself are errors that say where they are.

- **A warning for reaching another script's `_` names** (Roadmap 3.0, item 11; Ron, 7:30 PM Nov
  29): `h._cache`, a bare `_cache` a plain `use` brought in, or an object's `thing._secret`, when this
  script never makes the name, gets "'_cache' starts with _, so it belongs to "helpers". ...", once
  per name. A script's own `_` names, its kinds' included, never warn. Suggestions after `h.` and the
  names a plain `use` brings in leave out the other script's `_` names. Scripts run as before.
- **Text patterns** (Roadmap 3.0, item 12; Ron, 8:32 PM Nov 29): six new text methods,
  `matches`, `parts`, `find_pattern`, `find_all`, `replace_pattern` and `split_pattern`, read a
  pattern: plain text that matches itself, with pieces in `< >` (`<number>`, `<whole number>`,
  `<digits>`, `<word>`, `<letters>`, `<space>`, `<any>`, `<one of a, b or c>`, `<maybe s>`, and `<<`
  for a plain `<`). `<number as amount>` names a piece; `parts` gives the named pieces as a map,
  numbers as numbers. The matcher (`Core/Pattern.cpp`) uses no recursion and a budget of 10,000,000
  steps a call, so a long text can't overflow the stack and a slow pattern stops with an error. The
  other text methods keep reading plain text, and nothing new is a reserved word.
- **Named values in engine calls** (Ron asked for it at 1:48 AM Nov 29 and approved the design in the FSC chat that night):
  host functions, methods and constructors registered with their values' names take named values,
  by the script functions' rules and messages, and a value skipped in the middle is left out:
  `raycast(my position, vector(0, -1, 0), ignore: self)`. MageCap Bellows gives every engine
  function, method and constructor its Scripting API names. Checkers warn about a name an engine
  function or constructor doesn't have ("'raycast' has no value called 'ignor'. Did you mean 'ignore'?"), from the
  API description or the registered native. For hosts: `RegisterFunction` and `MakeFunction` take a
  names list, `NativeType::MethodInfo` has `ParamNames`, and `CallContext::IsGiven(i)` says whether
  value i was given. ForgeScript's own built-ins still take values in order, with the same message.
- **2D phrases** (Ron, 11:33 AM Nov 30; MCBellows asked, board seq 2844 and 2855): `play animation`,
  `pause animation` and `resume animation` work on a 2D entity's SpriteAnimator when it has no
  Animator (an entity with an Animator is unchanged), and with neither the message names both:
  "'play animation' needs an entity with an Animator or a SpriteAnimator, and 'Hero' has none." New
  phrase: `drop (entity) through platforms`, RigidBody2D's `drop_through()` (0.25 seconds). There's no
  form with seconds, since `for` can't go inside a phrase; `drop_through(seconds)` gives another time.
- **A warning for a function a phrase hides** (MCBellows found it in a game template, board seq 2940):
  a phrase comes before a script function named like its first word, so with `function say(words)`,
  `say("hi")` runs the `say` phrase and the function never runs, with no word from the checker. Now:
  "Your function 'say' is never called: say(...) is the phrase 'say (message)', which comes before a
  function of the same name. Rename yours, like 'my_say'." Only a warning: scripts run as before.
- **Messages name types as people say them:** "an Entity" and "an Orc" (they said "a Entity"), and
  text with no article: "This is text." and "Text has no property called 'speed'." (they said "a
  text"). This waited for MageCap Forge 2.73.0, whose Whetstone cards read both wordings.
- **Faster counting loops and `add`** (speed stage 1; Ron, 7:59 AM CT Dec 1): no change to the
  language, only to the VM's instructions. A `for ... from ... to` loop steps, checks and jumps back
  in one instruction, `add` and `take` into a function's own variable are one instruction, and `set`
  on a script variable writes to the place reading it already found (constants, built-ins and
  variables a host watches still go the long way). A loop adding 10 million numbers in a function
  takes 0.15 s instead of 0.31 s; the new `Benchmarks/loops.forge` runs 53% fewer instructions, and
  the others up to 11% fewer. A loop that never waits runs more rounds before the instruction limit
  stops it, since each round counts fewer instructions.
- **The editor knows the engine's events** (Waiting on Ron row 89; Ron, 4:02 AM Arizona Dec 2): the
  engine's Scripting API file (`forgescript-api.json`) now lists its 24 events with the values each
  sends, and where a project's own animation events are named (a model's clip events in `.bimport`
  files, a sprite's frame events in `.bspriteframes` files, a timeline's event keys in `.btimeline`
  files). With it, in a project:
  - Typing after `when` or `wait for` suggests the engine's events, the project's animation events
    and the events its scripts `trigger`, each with the values it sends.
  - Hovering an event's name says what sends it: "An engine event. ..." with `when X with a, b`,
    "An animation event: sent for ...", or "An event the game's scripts send with 'trigger X'."
  - A `when` or `wait for` that nothing sends warns: "Nothing sends 'animation finsihed', so this
    'when' never runs: ... Did you mean 'animation finished'?", with a quick fix. It warns only when
    there's exactly one close name, so a new event a script will send later is left alone.
  - Naming more values than an event sends warns: "'animation finished' sends 2 values (entity and
    clip), so 'extra' is always nothing."
  Only warnings and suggestions: scripts run as before. Without the API file, or outside a project,
  the language server stays as it was. The engine's check for event names now reads the same list, so
  the two can't disagree.
- **Clearer messages for grids, queues and sets** (found by MFC, board seq 3257; Ron picked "Fix now,
  MFC updates 2.75.0" at 4:52 PM CT Dec 2): a spot off the grid and `next()` on an empty queue or
  priority queue gave their checks with "write:" and a made-up name, as if it were the script's own
  line. They now say "To check first, use inside(), like: if board.inside(9, 1) then" and "use
  is_empty(), like: ...". And `length` names everything it takes: "length needs text, a list, a map,
  a queue, a priority queue or a set, but got a grid." (before: "... text, a list or a map, but got
  grid.").
- **Fixed: each property in a kind doubled the time to load or check its script** (found by fuzzing
  ForgeScript's tools; in ForgeScript since 1.8.0). Finding where a block ends asked, for each
  `property` line, whether every `property` line above it was a block too, and each of those asked the
  same again, so the time doubled with every property. A kind with 20 properties took 2.7 seconds to
  load and 5.5 seconds to check in a debug build, and each one more doubled that. One walk back now
  answers them all: the same 20 take 0.006 and 0.019 seconds, and 200 check in 0.1 seconds. The
  answers are the same as before for every token of every script in the repository and of 4,000
  damaged ones. Loading a script, `forgescript --check`, the language server and the formatter all go
  through it.
- **Fixed: formatting a script with many brackets or blocks left open was very slow** (found by
  fuzzing ForgeScript's tools). Each line's indent was found by walking every bracket and block still
  open, so the time grew with the square of the script: a line opening 100,000 brackets with 20,000
  lines inside them took 5.0 seconds in a debug build, and a damaged 23 MB script ran for over 20
  minutes without finishing. Each open bracket or block now carries its level, so the 100,000-bracket
  script takes 0.3 seconds, with the same result byte for byte. `forgescript --format` and the
  language server's formatting (the Script Editor's Format Document) use this formatter.
- **A fuzz test for the compiler, the checker, the formatter and the language server** (Ready to
  sell, section 6; Ron, 3:37 PM CT Dec 2: "After you're done go ahead and do the fuzz test"): a new
  case in MageCap Bellows' fuzz tests damages ForgeScript's own test scripts, its examples and the
  sample projects' scripts (lines lost, repeated or swapped, words and brackets out of place, nesting
  past the limits, very long scripts, bad bytes) and puts each through every check an editor or a game
  makes, then a language server session that asks about places in and past the script. None may crash
  or throw; the formatter must format a script the same way twice and never give one without mistakes a
  mistake. It found the two slowdowns above and the two bugs below. Nothing changes for scripts.
- **Fixed: a deeply nested script with 100 or more mistakes listed the same one again and again, and
  crashed on Windows** (found by the fuzz test). Once the list of mistakes was full, every block the
  last one was inside added it again and passed it on from inside its error handler. So 300 nested
  functions gave 257 mistakes, past the limit of 100, 158 of them the same one. On Windows an error
  handler runs on top of the stack it came from, so the stacked handlers overflowed it. Now the list
  stops at 100 with no repeats, and each block passes the stop on after its handler has ended.
  `forgescript --check`, the language server and the Script Editor's checks all use this list.
- **Fixed: a `use` name with bytes that aren't readable text crashed the tools on Windows** (found by
  the fuzz test). Windows can't make a file path from bytes that aren't UTF-8, and threw. Now such a
  name is a mistake on the `use` line, before any loader or tool looks for the file: "This name has a
  byte that isn't readable text, so no script is called that. Type the name again, like: use
  "helpers"". And a path made from text with such bytes (a damaged URI or name) gets U+FFFD in their
  place, on every system, instead of throwing.
- **`forgescript --settings <script>`** (part of "Proposal: proof and focus", approved by Ron at
  12:32 AM CT Dec 3): lists the top-level settings an engine reads from a script for its Inspector,
  one line each: `game.forge:2: speed = 2.5 (number)`, with the line's type after `as` when it has
  one. It prints what `FindScriptVariables` returns, so anyone can check it in one command. It neither
  runs nor checks the script. Exit codes: 0, 66 when the file can't be read, 64 with another option.
- **`FindScriptVariables` reads settings that hold an entity** (MageCap Bellows' "Entity fields for
  scripts", step 1; Ron, 12:32 AM CT Dec 3): `set target as Entity to nothing` is listed as
  `ValueKind::Entity`, with no value, unless the script has its own kind named `Entity` (then the line
  means that kind, as the checker already warns). MageCap Bellows 0.8.0 shows such a setting in the
  Inspector as an entity picker (row 92, step 2), and the script reads it as the picked entity of its
  own scene, or `nothing` when none is picked or it was deleted.
- **Faster loops, to meet the speed target** (Ready to sell, section 6; Ron, 2:15 PM CT Dec 3: "no
  slower than typed GDScript on all three test"; design approved at 2:43 PM CT): `add` and `take` into
  a script variable are one instruction, as they already were for a function's own variables, and a
  counting loop whose body only reads its name reads the counter itself instead of a copy made each
  pass. A loop adding numbers into a script variable ran 10 instructions a pass and now runs 3; the
  same loop inside a function ran 5 and now runs 3. A body that changes the name (`set`, `add ... to`,
  `take ... from`, `multiply`, `divide`, `sort`, `shuffle`, `reverse`, several names set at once, `wait
  for ... with`, a loop or `catch` by that name) or makes something that could keep it (a function, a
  `when` block, a started task, a phrase, a kind) still gets its own copy each pass. Scripts mean
  exactly what they did, every message is word for word the same, and the debugger still shows the
  name and stops on the loop's line each pass; `--profile` now counts the loop's step on that line.
  Measured on Dec 3 against Godot 4.7.2's typed GDScript (medians of 15 runs): 10 million additions
  at the top of a script, 0.084 s against 0.106 s (0.217 s before); in a function, 0.083 s against
  0.104 s (0.109 s before); fib(30), 0.072 s against 0.234 s.
- **Fixed: a script ending in a `#[` comment left open needed two formats to settle** (found by the
  fuzz test's hour under AddressSanitizer, Dec 3; in the formatter since its first release, 1.6.0 in
  Bellows 0.5.0). Such a comment runs to the end of the script, blank lines and all, and the formatter
  keeps a comment as written, but the end-of-script tidying dropped those blank lines anyway. The
  comment was then one line, so a second format dropped the spaces at the end of its first line. Now
  the blank lines stay, and one format is enough. Closed comments, and the rest of the end-of-script
  tidying, are unchanged.
- **Fixed: "nested too deeply" claimed 256 levels when the stack budget stopped a script sooner.**
  Nesting stops at 256 levels, or sooner once reading it has used 512 KB of the program's stack, which
  a build with big stack frames can reach first (the Linux AddressSanitizer build stops 1,000 `(` at
  228). That stop now says "This is nested too deeply (too many brackets or blocks inside each
  other). Split it into smaller pieces, like a function for the inner part." (MFC's look, Dec 4). The
  256 stop's message is unchanged.

## 1.8.0 (2026-11-28)

- **Whole-number and bit tools** (Roadmap 3.0, item 7; Ron, 5:33 AM Nov 28), as built-in functions,
  with no new symbols: `truncate(x)`, `quotient(a, b)` (agrees with `%`), `to_base(n, base)` and
  `number(text, base)` for bases 2 to 36, and for flags `bit_and`, `bit_or`, `bit_xor`,
  `shift_left`, `shift_right`, `has_bit`, `with_bit`, `without_bit`, `flip_bit` and `count_bits`, on
  whole numbers from 0 to 9,007,199,254,740,991. Bits count from 0. Values outside the ranges are
  errors that say what to write. A script's own function with one of these names keeps its own,
  with 1.7.0's "takes the name of the built-in" warning.
- **`follows` with no contract's name** (`kind Crate follows 5`, a bare `follows`) now says "After
  'follows', write a contract's name, like: kind Crate follows Damageable", instead of the message
  about what goes inside a kind (MFC's report). Those lines were mistakes before too.
- **A warning for events nothing listens for** (Roadmap 3.0, item 6; Ron, 11:21 PM Nov 27): `trigger
  door opend` warns "Nothing listens for 'door opend'. No script in this project has 'when door opend'
  or 'wait for door opend'. Did you mean 'door opened'?", with a quick fix. Event names must match
  exactly, letter case included, so this also catches `trigger Door Opened`. In a MageCap Bellows
  project the listeners are every script in its asset folder, and a Python script with the name in
  quotes; outside one, the script and the scripts it uses. No warning when a script isn't a file or
  the project is too big to read. It comes from the language server's `FindWarningsIn`, so
  `--check`, `--lsp` and the Bellows editor all show it, and an open script that triggers events is
  checked again when another script in its project changes. The Cookbook's recipes may have this one
  warning (the doc examples test allows it), since the scripts that hear them are the reader's.
- **Types on variables, fields and lists** (Roadmap 3.0, item 5; Ron, 8:32 PM Nov 27), for the checker
  only: `set score as number to 0`, `set names as list of text to []`, `set loot as map of number to
  {}`, and on a kind's field lines, `set health as number to 100` and `shared count as number is 0`.
  The editor and `--check` warn when a `set` or `add` gives one a plain value of another type, or a
  typed list a plain item of another type ("'names' is a list of text (names as list of text), but this
  item is a number."). `nothing` is always fine, worked-out values are never warned about, and nothing
  that runs changes: an untyped script reads exactly as before, and `as` is still not a reserved word.
  `list of` and `map of` work for values and what a function gives back too. A typed function
  variable counts as certain for 1.7.0's call check. The outline and hover show the type, the
  Inspector reads a typed top-level line as the same setting (`ScriptVariable::Type` has the type),
  and the VS Code grammar colors the type.
- **Properties on kinds** (Roadmap 3.0, item 3, design approved by Ron on Nov 25), three new forms
  inside a kind. Each was a mistake in 1.7.0, and `property` and `keep` stay ordinary names
  everywhere else:
  - `property health_percent [as number] ... end`: read like a field, worked out by its block at each
    read. Setting it is an error that says why; `parent.health_percent` reads the one a kind replaced.
  - `keep my health between 0 and my max_health`: every write to the field is clamped into the range,
    with the ends worked out at that write.
  - `when my is_open is set to wanted ... end`: runs instead of each write; inside it, the field's own
    write stores the value.
  - The checker explains a name that's both a field and a property, two of one form on a name, and a
    keep with a set handler. The language server lists properties in the outline and as members of
    their kind, and the formatter indents their blocks. Cookbook recipe 32 shows all three.
  - Found by MFC while testing Forge 2.68.0: the outline sends a property as an LSP Property (7), not a
    Field (8); and properties that use each other forever now name the place the error happened once,
    not 64 times. The same fix leaves only the innermost place on an error from a callback inside a
    callback (`[1].map(outer)` where `outer` calls `map` again), which used to list every level.
- **Contracts between kinds** (Roadmap 3.0, item 4; Ron, 3:59 PM Nov 27), like interfaces:
  `contract Damageable` with `needs health` and `needs take_hit(amount)` lines, `kind Crate follows
  Damageable`, and `x is a Damageable`. A missing need is a mistake at the `kind` line that says what
  to add; with the contract in the same script, `--check` and the editor show it before the game runs.
  No new reserved words: `contract`, `follows` and `needs` count only in their places. The outline lists
  contracts (LSP symbol kind Interface, 11) with their needs, and the formatter indents them.
- **Control over started tasks** (Roadmap 3.0, item 2; Ron, 3:55 AM Nov 27): `start` gives back the
  task, `set scan to start scan_bays()`, with `scan.running`, `scan.done`, `scan.failed`,
  `scan.cancelled`, `scan.result`, `scan.problem` and `scan.cancel()`. `done` is true once the task has
  ended in any way, so `wait until scan.done` never waits forever. No new reserved words; a `start` line
  works as before, and `start` as a value was a compile error until now. A task prints as `<task name>`.
  For hosts: a `start` line runs one more instruction (it drops the task), so `tasks.forge` counts
  62,727 instructions, not 62,227, and `VM::CancelTask` stops one task the way `CancelTasks` stops a
  module's.
- **The public name is MageCap ForgeScript** (Ron, 11:29 PM Nov 26), to keep it apart from another
  project called ForgeScript. The README, the docs' titles and the VS Code extension's display name use
  it; the extension now also says it's Apache-2.0. Nothing else changes: the language is still
  ForgeScript in the docs after the first mention, files are still `.forge`, and the command is still
  `forgescript`, with the same output.
- **Faster function calls and math** (Roadmap 3.0, item 1): `fib(30)` now runs in about 0.10 s
  against Python 3.13's 0.12 s, and a plain counting loop in about 0.37 s against Python's 0.65 s
  (Linux, Release build, the whole program run). Nothing a script writes changes meaning. Inside, a
  call to a plain function goes straight to it; reading a script variable remembers where it was found;
  `if`, `while` and `until` drop their condition as they jump; and `n - 1` or `n < 2` (a number written
  on the right) is one step instead of two. For hosts: `forgescript --benchmark` and
  `GetInstructionsRun()` count fewer instructions for the same script (`calls.forge` 1,800,594 →
  1,350,448), so an `InstructionLimit` now lets a script do a little more work before it stops.
- **Script time in MageCap Bellows' profiler** (Roadmap 1.8.0 a): the editor's View →
  Profiler shows each ForgeScript script under Scripts → ForgeScript, and inside it each handler or
  function a task began with (`Scripts/Guard.forge: when update`, `... : patrol` after its `wait`,
  `... : top level`). For hosts, `VM::SetTaskRunHandler` is called just before and after every run of
  a task, with the task's module and the function it began with; with no handler, nothing changes.

## 1.7.0 (2026-11-23)

- **S-16** (MCAudit, Audit 11): a Watch line, condition or log message that fails no longer ends
  with "(game.forge line 2)", the place of the debugger's hidden wrapper; the message is about the
  line itself.
- **Debugger: conditions, log points and Evaluate** (expert features item 5, with MCBellows' rules):
  `VM::SetDetailedBreakpoints` takes breakpoints with a condition (stop only when `hp < 10`) or a log
  message (print `"hp is {hp}"` and go on), and `VM::Evaluate(frame, code, ...)` works out one line in
  a frame of the stopped task. All three read the frame's variables, the script's and the engine's,
  engine properties included, but never call a function or method, so they can't change the game. A
  condition or log message that can't be worked out stops there, with the reason in
  `DebugStop::Message`. `SetBreakpoints(file, lines)` and the stop reasons are unchanged, so hosts
  keep working as they are.
- **Types that follow values** (expert features item 2): the call check now also looks at a
  function's own variable given as a value, when its type is certain. That's a variable that every
  line sets to the same type of plain value, or a parameter with `as` that the function never sets.
  `set name to "Ana"` then `heal(name)` warns: "'heal' takes a number for 'amount' (amount as number),
  but 'name' is text (it is only ever set to text)." Mixed types, worked-out values, loop and
  handler variables, `set a, b to`, script variables and kinds' types stay quiet, so a warning is
  never a guess. No script in the repository gets a new warning.
- **The profiler by line and by time** (expert features item 4): `forgescript --profile --lines`
  adds the 20 busiest lines, with about how many milliseconds each took (the real clock, sampled
  every 256 instructions, so engine calls count). `--profile --json` writes the whole profile with
  `"format": 1` (MFC's ask), every function and every line. `VM::TakeProfile()` gives each
  `ProfileEntry` its `Seconds` and its `Lines`. The default table is unchanged.
- **`VM::EmitAll(event, values, source)`** takes the name of the entity a broadcast is about, so
  `when "Hero" is destination reached` works for events every script hears. MageCap Bellows passes it
  for broadcasts that name their entity (asked for by MCBellows for navigation and `field changed`).
- **`forgescript --check --strict`** (expert features item 3), for teams that want no warnings: the
  same output as `--check`, but the exit code is 1 when there is a warning (65 for mistakes, as before),
  and the text ends "no mistakes found, but 1 warning, and --strict counts warnings." The language
  server's `initializationOptions: {"strict": true}` sends warnings as errors. There's no switch inside
  a script, so it never changes how a game runs.
- **Hosts can watch script variables** (for MageCap Bellows 0.6.0's `field changed` event):
  `VM::WatchScriptVariables(module, names)` and `VM::SetScriptVariableChangedHandler(...)` report each
  write that changes a watched variable, after the new value is in, with the value before. Writes in
  the script, from another script and from the host all report; the same value, hot reload and `use`
  don't. Scripts that aren't watched pay one test per variable write (+0.4% CPU instructions on a loop
  of 300,000 writes). See Embedding, Step 6.
- **Return types** (expert features item 1, design on the Sync Board): `function health_left() as
  number` says what a function gives back, for script functions and kinds' functions. Like parameter
  types, it is for checkers only and never changes what runs; before, it was a mistake, so no script
  that ran changes. `--check` and the language server warn:
  - for a `return` with a plain value of another type: "'status' says it gives back text (as text),
    but this gives back a number.";
  - for a function with no `return` with a value (and no `fail`): "'status' says it gives back text
    (as text), but it never returns a value, so it always gives back nothing. Add 'return' with the
    text it should give back." It has no quick fix, since `return nothing` would hide the mistake.
  - `return nothing` and a bare `return` are never warned about ("none found").
  Hover, completion and the outline show it in the function's signature (`function health_left() as
  number`).
- **Building text is more than twice as fast.** On the release build, adding a million `"w{i}"` texts
  to a list went from 1.43 to 0.62 seconds, and the `text` and `numbers_to_text` benchmarks run 27% and
  20% fewer CPU instructions. What changed:
  - The table that keeps one copy of each text is now an open-addressing table: one hash per lookup
    and no extra memory for each new text.
  - Text and numbers filled into `{...}` are added directly.
  - A call like `words.add(x)` no longer makes a list of the type's property names on every call.
  Equal texts are still one value, unused texts are still freed, and every script prints the same.
- **A warning for text that isn't UTF-8** (asked for by Ron; MFC agreed). Text in quotes saved in
  another encoding, like `say "café"` from a Windows-1252 file, ran without a word and showed up
  garbled in the game. `--check` and the language server now warn at the first bad byte of each piece
  of text: "This text has a byte that isn't readable text, so it will show up garbled in the game.
  Save the script as UTF-8 (in most editors: Save As, then Encoding: UTF-8)." Long text and the parts
  around `{...}` are checked too, and so are overlong forms and surrogates. The script still runs
  exactly as before.
- **Faster scripts, same results** (step 2 of the plan on the Sync Board). Measured in CPU instructions
  against 1.7.0 before this change: calls 30% fewer, math 30%, text 40%, numbers in text 30%, methods
  20%, lists 14%, closures 10%, events 5%, tasks 3%. On the release build, `fib(32)` went from 0.50 to
  0.33 seconds, a 20-million-step loop from 0.83 to 0.61, and building and checking a million short
  texts from 1.78 to 1.53. What changed: numbers are added, subtracted, multiplied and compared right
  in the VM's main loop; a task's values live in a small stack type of its own, so adding one is no
  longer a function call; one test per instruction replaces three for the instruction limit,
  counting and the profiler; and whole numbers become text without `snprintf`. Every script prints
  and fails exactly as before, and two new benchmarks (`math.forge`, `numbers_to_text.forge`) keep
  this from slipping back.
- **Dates and the real clock** (the last of Roadmap 2.0 Tier 4 #3's built-ins): `real_time()` is
  seconds since 1970 by the computer's clock, which keeps counting while the game is paused or
  closed; `date([moment])` and `utc_date([moment])` give a map of year, month, day, hour, minute,
  second, weekday, weekday_number, month_name and day_of_year; `format_date(moment [, pattern])`
  writes a moment as text; `days_between(from, to)` counts calendar days in local time, for daily
  rewards. Calendar math is the same on every platform; moments outside 1970 to 9999, infinity and
  not-a-number are refused with a clear mistake. No new words: a script's own name still wins.
- **Fixed: a letter like `é` outside text gave one mistake per byte** (audit S-12, older). `set café
  to 5` reported "Unexpected character" twice, each with half of the letter, so `--check --json` and
  the language server sent text that wasn't valid UTF-8. It's now one mistake: "'é' can only be used
  inside text, like "café". Names use the letters a to z, the digits 0 to 9 and _, like: set cafe to
  5". A byte that isn't UTF-8 at all says "This byte isn't readable text. Save the script as UTF-8."
- **Fixed: the missing-`end` quick fix kept Windows line ends** (audit S-13). In a file saved with
  CRLF line ends it inserted a bare LF; it now inserts CRLF there.
- **A warning when your function takes a built-in's name** (audit S-15). `function tween(a, b)` or
  `kind Material` in a script used to replace the built-in or engine one with no word, while a value
  of that name already warned. Now: "Your function 'tween' takes the name of the built-in 'tween', so
  'tween' in this script now means yours. To keep using the built-in too, rename yours, like
  'my_tween'." Your own name still wins, as always, so nothing changes in what a script does. Each
  Bellows release adds engine names (0.6.0 adds `tween`, `find_path` and more), and this is how a
  game hears that one of them now matches its own helper.
- **A guard for the repository against new engine names:** a new test, `ForgeScriptEngineNames`,
  checks every script in the repository (sample projects, tests, benchmarks) against the current
  `forgescript-api.json`, and the docs test now does the same for every example. Either fails when a
  script or example uses a built-in or engine name for its own, so a Bellows change that adds a name
  hears about a clash in that same change. A test that does it on purpose says
  `# Takes built-in names on purpose.`
- **A warning for names that are never set** (asked for by MFC and MCBellows). `say helth`, in a
  script that sets `health`, passed `--check` and failed only when the line ran. It now warns:
  "'helth' isn't set anywhere, so this line will stop with a mistake when it runs. Did you mean
  'health'?", with a quick fix. It warns only when nothing sets the name: not this script (anywhere
  in it, even later or only inside an `if`), not a script it uses (directly or not), not the language,
  and not the engine (its functions and types, when the checker knows them, as Bellows' does and
  `--api` does). A name is suggested only when it is the one close name, calls are left alone, and a
  `use`d script that can't be found keeps it quiet. No script in the repository gets it, except
  `12_errors.forge`, which reads an unset name on purpose.
- **Fixed in the docs, found by that warning:** Cookbook recipes 3, 5, 8, 17 and 26 and the
  Language Guide's "Saving progress" example set a value only inside `when created` and read it in
  another `when` block or function, where it was never set ("'_target' has not been given a value
  yet"). Each now sets it at the top of the script (`set _target to nothing`), so the blocks share
  it, and recipe 3 explains why. Recipe 29's helper is now `eased_between(..., curve)`, so it no
  longer hides the built-in `ease` (its parameter) or Bellows' new `tween` (audit S-14).
- **A phrase works as a statement beside a variable with its first word** (reported by MCBellows).
  In a function with `set move to tween(...)`, the statement `move box to p over 2 seconds` failed
  with "Expected the end of the line, but found 'box'", because a local hid the phrase everywhere.
  At the start of a statement, when the next word can't go on from a value, it is now the phrase.
  Every other use of the local (`move(1)`, `move.x`, `say move`, `repeat move times`) is unchanged,
  and the line it fixes was always a mistake before.
- **Quick fixes in the editor** (`textDocument/codeAction`). A mistake whose message says exactly
  what to write instead comes with a one-click fix: `=` to `to` in `set`, `=` to `is` in a comparison
  or a parameter's default, `x += 5` / `x++` / `x--` to `add 5 to x` / `add 1 to x` / `take 1 from x`,
  `repeat while` to `while`, a misspelled type or choice to the suggested one, and a missing `end`
  after the block's last indented line. `forgescript --check --json` gives the same change as a
  `"fix"` field, for editors that read the JSON. Messages and what scripts do are unchanged.
- **Hover explains the phrase the line uses** (for Bellows 0.6.0's tween phrases). Hover on a word
  of an engine phrase used to list every phrase with that word, so `move door to p over 2 seconds`
  showed every `move` phrase, and `set move to 4` showed them too. It now matches the phrase's
  words in order, with a value between them, and shows only the phrases that use the most of the
  line's words. On such a line, a variable that shares the phrase's first word no longer hides it.
- **Fixed: `format_date` could make more text than the 100 MB limit** (audit S-10). A long pattern of
  `Month` or `Weekday` grows into longer names (up to 171 MB in the audit). It now stops with
  "format_date would make more than 100000000 bytes of text from this pattern", which `try` can
  catch.
- **Fixed: on Windows, Rename could miss a script that names this one in other capitals** (audit
  S-11). `use "helpers"` opens Helpers.forge on Windows and macOS, so Rename now matches script
  paths in any letter case, and refuses when such a script says the name. A big script is no
  longer skipped: past 64 MB of scripts in all, Rename refuses and says why.
- **Fixed: Rename could break a script that wasn't open** (reported by MFC). Renaming a function or
  variable checked only the scripts open in the editor, so with `Main.forge` closed, renaming
  `double` in the `Helpers.forge` it uses went through and left Main calling a name that was gone.
  The language server now looks at every script in the game's folder (open or not, and scripts that
  reach this one through other scripts' `use`), and refuses only when one of them actually says the
  name: "'Main.forge' uses this script and says 'double' on line 2, and rename only changes this
  script. Rename 'double' in both by hand." The old advice to close that script first is gone,
  since closing it didn't help.
- **A warning for `repeat forever` with no `wait`** (audit B-18): the editor, the language server
  and `forgescript --check` now warn "This 'repeat forever' loop never waits, so nothing else in
  the game can run while it does" when the loop has no `wait`, `stop`, `return` or `fail` and calls
  nothing that might wait (the script's own functions, phrases and methods might; built-in and
  engine functions never do). `while true` and `until false` loops (or `while yes`, `until no`)
  get the same warning. A warning never stops a script.
- **Hosts share `ease()`'s curves** (for Bellows' tweens): `ForgeScript/Core/Easing.h` has
  `TryEase(style, t, outValue)` and `EaseStyleNames()`, and `ease()` now uses them, so an engine's
  tweens and a script's `ease()` give exactly the same numbers. Nothing a script sees changes.
- **A list that holds itself no longer freezes or crashes** (audit S-9, older than 1.6.0). A list,
  map or object that holds itself is now shown as `[...]`, `{...}` or `Name {...}` where it comes
  back: `[1, [...], [...]]`. Before, a list added to itself four times took 27 seconds to `say`, and
  `"{l}"` closed the game. A value that would make more than 100 million bytes of text, such as a
  list holding the same big list many times, now stops with "Turning this into text would make more
  than 100000000 bytes of text", which `try` can catch. Running out of memory while filling in
  `"{...}"` is a script error too. The editor's Variables pane writes out only what it shows, so a
  huge value no longer hangs the debugger.
- **Text and lists that outgrow memory are a script error, not a crash** (audit S-8, older than 1.6.0).
  A loop doing `set s to s + s` or `set s to "{s}{s}"` now stops at 100 million bytes with "Joining
  this text would make more than 100000000 bytes of text", the same limit as repeating text. A
  list (or anything else `+` builds) that can't get the memory it needs fails with "There isn't
  enough memory for this", which `try` can catch, instead of closing the game or the editor.
- **`forgescript --profile`** (Roadmap 2.0 Tier 4 #5, step 3): runs a script, then lists the functions
  that executed the most instructions, with each one's share, its calls and where it is; `--output`
  writes the table to a file. Hosts use `VM::StartProfile` and `VM::TakeProfile`. Counts are exact
  and machine-independent; work inside built-in functions isn't counted. Profiling costs nothing
  while it's off.
- **Fixed: `forgescript --help`** listed `--benchmark` between `--format` and `--format`'s own
  `--check` and `--stdin`.
- **Callbacks are about ten times faster** (Tier 4 #5, step 2). `map`, `filter`, `sort_by`, `any`,
  `all`, `max_by` and every other built-in that calls a script function used to make a new task, with
  its own stack, for every item, which also kept the garbage collector busy. A task that finished
  cleanly is now used again for the next call. `Benchmarks/closures.forge` went from 147 ms to 15 ms
  (release build); nothing a script sees changes.

## 1.6.0 (2026-11-22)

- **Repeating text has a limit** (audit S-6, older than 1.6.0): `"ab" * 1e9` built 2 GB of text in
  one step, and `"ab" * infinity` looped until memory ran out, where the instruction limit can't stop
  it. Both `text * count` and `text.repeat(count)` now refuse to make more than 100 million bytes,
  and `*` refuses infinity. `color`, `random_chance` and `hsv`'s alpha refuse infinity and
  not-a-number too, like the other new built-ins (S-7).
- **`forgescript --benchmark`** (Roadmap 2.0 Tier 4 #5, step 1): runs scripts five times and prints the
  instructions each executed (exact, the same on every machine) and the median time. Seven benchmarks
  in `Benchmarks/` cover calls, methods, closures, lists, text, events and tasks, and the
  `ForgeScriptBenchmarks` test fails when one's instruction count grows by more than 5%. Hosts can
  count too: `VMConfig::CountInstructions` and `VM::GetInstructionsRun` (off by default, since
  counting costs a little time).
- **Fixed: `is a function` inside a function hid the rest of the script.** The compiler's look-ahead
  read the `function` of the type test `x is a function` as the start of a function block, so the
  `end` that closed the real function was taken as that block's, and every line after the function
  silently never ran (with no mistake reported). `is a function` and `is an function` now open
  nothing, as `is a kind` already didn't, in the compiler, the lexer and the editor tools. Scripts
  that never wrote `is a function` inside a function or kind are unchanged.
- **`forgescript --format`** (Roadmap 2.0 Tier 4 #4) lays a script out the standard way: a tab per
  open block or bracket, `else`/`otherwise`/a match's `is`/`catch`/`finally` one level out, carried-on
  lines one further, no spaces at line ends, at most two blank lines, one line break at the end. It
  changes only whitespace around lines, never text, long text, comments or spacing inside a line,
  and checks that the result reads as the same tokens. `--format --check` exits with 1 when a file
  isn't laid out (for CI), and `--format --stdin` prints the result. The language server answers
  `textDocument/formatting`. `ForgeScriptDocExamples` now also checks that every doc example is laid
  out this way.
- **New built-ins** (Roadmap 2.0 Tier 4 #3): `ease(t, style)` with eleven easing curves; `noise(x [, y
  [, z]])`, smooth Perlin noise from -1 to 1 that is the same every run; `color(r, g, b [, a])`,
  `color("#ff8800")` and `hsv(h, s, v [, a])`, each the `[r, g, b, a]` list engine colors take;
  `random_chance(p)`, `random_direction()` and `random_point_in_circle(radius)`, which follow
  `random_seed`. Text gets `capitalize()`, `title()` and `count(part)`; lists get `unique()`,
  `flatten()`, `chunk(size)`, `max_by(f)` and `min_by(f)`. No new words: a script's own function
  or variable with one of these names still wins, as with every built-in.
- **Infinity where a whole number goes is a mistake** (from MCAudit's review of the new built-ins).
  `random(infinity)`, `[1].chunk(infinity)` and any other built-in that takes a whole number used to
  convert infinity (or a number past 9.2e18) to an integer, which is undefined behavior in C++; now
  each says what it needs. `noise`, `ease`, `hsv` and `random_point_in_circle` refuse infinity and
  not-a-number the same way.
- **The Cookbook** (`docs/ForgeScript/Cookbook.md`, Roadmap 2.0 Tier 4 #2): thirty recipes for
  common game tasks (moving, combat, items, saving, state machines, quests, menus, easing), each with
  how it works and how to go further. All are checked against the engine API, and the seventeen
  that don't need the engine carry `test` blocks. `ForgeScriptDocExamples` now also runs the tests
  of any doc example that has them, so a recipe whose results change fails the build.
- **Find all uses, and rename** in the language server (Roadmap 2.0, Tier 4 #1):
  `textDocument/references` and `textDocument/rename` (with `prepareRename`). They work from what
  the compiler resolved, not from spelling, so two parameters both named `amount` are two different
  names, and a function inside a function changes with the outer variable it uses. Rename covers a
  script's variables, parameters, loop and `catch` names, functions and kinds, in that script. It
  refuses, saying why, instead of guessing: fields and methods (`my health`, `goblin.health`; the
  kind isn't known), names a script doesn't make, a script with mistakes, a keyword, built-in
  function or name over 255 characters as the new name, a new name that already means something where the old one is used, a
  name also written in a phrase's words, and a script-level name of a script another open script
  `use`s. Each rename is checked by compiling the renamed script: every name must mean what it
  meant, with no new mistake or warning. Hosts get the compiler's answer from `VM::FindNameUses`.
- **Waiting for an event** (Roadmap 2.0, Tier 1 #2). `wait for door opened` pauses the task until its
  script gets the event; `wait for hit with damage, source` puts the event's values in the names, and
  `wait for "Start" is clicked` waits for that entity's event. The script's `when` blocks run first,
  then the waiting tasks; a wait begun during the event waits for the next one. It ends when the event
  comes, even while the game is paused. `VM::HasHandler` now also reports a module that waits for the
  event, so hosts send it events it has no `when` block for.
- **Timers** (Tier 1 #3). `every 3 seconds ... end` runs its block again and again, and
  `after 2 seconds ... end` runs it once, each as a task of its own; the line after runs right away.
  They take `wait`'s units, work anywhere (also in functions and kinds), hold while the game is
  paused unless the script is Run While Paused, and end with their script. `stop` inside `every` ends
  it.
- **List verbs as sentences** (Tier 1 #4): `sort scores`, `sort enemies by health` (each item's field
  or a map's key), `sort words by function(w) ... end`, `shuffle deck` and `reverse items`, the same
  as `.sort()`, `.sort_by(...)`, `.shuffle()` and `.reverse()`. On text, `reverse name` changes the
  variable. The words aren't reserved: names, calls like `sort(x)` and a script's own phrases keep
  their meaning.
- **Reacting to a change** (Tier 2 #9): `when my health changes with now, before ... end` inside a
  kind runs right after a write that changes the field (by `is`), as a task like `trigger`'s, so it
  may `wait`. A field's first value isn't a change, a write inside the field's own handler doesn't
  run it again, and a parent kind's handlers run first. Kinds without handlers, and fields without
  them, write as fast as before. At the top level, `when my health changes` is still the event of
  that name; inside a kind the line was an error before.
- **Fixed before release (Audit 4):** the list words (`the`, `first of`, `item 2 of`) and
  `every`/`any` count toward the 256-level nesting limit, so a very long chain is a mistake
  instead of a crash (S-4). A function with many different values, like a long `choices` list, no
  longer takes quadratic time to compile: 20,000 choices check in a fraction of a second instead
  of half a minute (S-5). A timer with a negative time (`every -1 seconds`) gets a warning.
- **Optional types** (Tier 2 #11): `function heal(amount as number, who as text is "you")`. Types
  never change what runs: `--check`, the language server and the editor warn when a call to one of
  the script's functions gives a plain value of another type ("'heal' takes a number for 'amount'
  (amount as number), but this is text."). The types are the words of `is a`, `kind`, or a kind's
  name; a misspelled type word is a mistake. Signatures in the language server show them.
  `function` and `kind` after `as` open no block. `as` after a parameter was an error before.
- **Tests in scripts** (Tier 2 #13): `test "armor lowers damage" ... end` at the top level of a
  script, with `expect damage_after_armor(10, 3) is 7` lines. Tests never run when the script runs;
  `forgescript --test game.forge` runs the script, then each test (as a task, so it may `wait`),
  prints PASS or FAIL with the reason, and exits with 1 when one failed. `expect` works anywhere:
  "Expected total(2, 3) is 6, but total(2, 3) is 5." Hosts run tests with `VM::GetTestNames` and
  `VM::RunTest`. The language server, outline and VS Code indent rule know `test` blocks. `test`
  and `expect` aren't reserved: both lines were errors before, and `expect(x)` is still a call.
- **Shared values** (Tier 2 #10): `shared count is 0` inside a kind makes one value for the kind
  and every object made from it, read and changed as `Enemy.count` (also in the kind's own
  functions, and as `Boss.count` for a kind that extends it). It is worked out once, when the kind
  is made. `goblin.count` says to write `Enemy.count`, and `set Enemy.x to ...` for a name that
  isn't shared says how to share it. `shared` isn't reserved: the line was an error inside a kind
  before, and `set shared to 2` still works.
- **Any number of values** (Tier 2 #14): `function total(numbers...)`. The last parameter, written
  with `...`, gets the values left over as a list (`[]` when there are none); the ones before it can
  have defaults and be named. It works in kinds' functions and function values, and the language
  server shows it in signatures. `...` after a parameter was an error before.
- **Going through an object's fields** (Tier 2 #12): `for each field, value in goblin do` goes
  through an object made from a kind, field names as text, in the order they were first set (a
  parent kind's first); `for each field in goblin` gives the names. It was an error before ("'for
  each' needs a list, a map or text"); that message now also names objects.
- **Choices (enums)** (Roadmap 2.0 Tier 2 #8): `choices State are idle, running and jumping` at the
  top level makes the constant `State`, where `State.idle` is the text `"idle"`. `State.idel` is a
  compile error that lists the choices, and a `match` whose cases are all one set's choices, with no
  `otherwise`, warns about each missing one. The language server lists the set like a constant.
  `choices` and `are` aren't reserved; the line was an error before, and a script phrase starting
  with `choices` still wins.
- **Every and any** (Tier 1 #7): `every score in scores is at least 70`, `any word in words
  contains "a"` and `every enemy in enemies is defeated` (the field is true), the same as
  `scores.all(...)` and `words.any(...)`. One comparison follows the list; `and`/`or` after it belong
  to the whole condition. Each was an error before; `every 3 seconds` is still a timer, and a
  script's own `every` or `any` keeps its meaning.
- **List words** (Tier 1 #5): `the length of items`, `first of items`, `the last item of items`,
  `item 2 of items` and `item (i + 1) of items`, the same as `length(items)`, `items.first`,
  `items.last` and `items[2]`. `the` before a name in a value changes nothing (`say the score`).
  Each was an error before; a script's own `the`, `first`, `last` or `item` (or a built-in of that
  name) keeps its meaning.
- **Number words** (Tier 1 #6): `x is even`, `x is odd` and `x is a whole number`, with `is not`
  forms. `even` and `odd` are whole numbers only (`2.5 is odd` is false), and need a number;
  `is a whole number` is false for anything that isn't one. The words aren't reserved: where a
  variable, parameter or script name `even` or `odd` is in reach, `x is even` compares with it as
  before.
- **Mistakes from other languages teach the ForgeScript** (Roadmap 2.0, Tier 1 #1). Errors keep
  their message and add the form that works for common habits: `x += 1` and `x++` (`add 1 to x`),
  `increase x by 2`, `def` / `func`, `var` / `let` / `const`, `elif`, a line ending in `:`, `&&` and
  `||`, `//`, `"{price:.2}"`, and at run time `True` / `None` / `null`, `len`, `str`, `int`, `console`,
  and methods such as `list.append`, `text.toUpperCase` and `number.toString`. Each one keeps its old
  first sentence, so tools that match it keep working.
- Nothing changes meaning: `wait for` was an error, and `every`/`after` start a timer only on a line
  that ends in a time word (they stay usable as names; a script phrase starting with them still wins).
- **Keeping things across scenes** (MageCap Bellows 0.5.0). New engine phrase `keep (entity) across
  scenes` (`keep self across scenes`), the same as `set entity.keep_across_scenes to true`. The
  guide's "Moving between scenes" covers kept entities, their carried-over waits and timers, and
  `when scene loaded with name, path`.
- The language server, outline, `FindScriptVariables` and `FindHandlersThatWait` know both forms; a UI
  handler that starts a timer counts as one that waits. Help has entries for `every` and `after`.

## 1.5.0 (2026-11-20)

New checker and tool features (warnings, `--check` with the engine API) and new docs, so the minor
number goes up; it was called 1.4.1 while only fixes were in.

- A `match` with no `is` choice before `otherwise` or `end` now says so: "A 'match' needs at least
  one 'is' choice before 'otherwise' or 'end', like: match weapon / is "sword" then ... /
  otherwise ... / end". Before, it said "Expected the end of the line" on the `match` line and then
  "This 'otherwise' needs an 'if' before it." A script's own phrase named `match` is untouched.
- 1.4.0's date is the day it first shipped, in MageCap Bellows 0.3.2.
- After that message, the checker skips the rest of that `match` through its `end`, so it no longer
  also reports "This 'otherwise' needs an 'if' before it." and "This 'end' does not close anything."
  (inside functions too).
- `forgescript --check` reads the engine API the way `--lsp` does: `--api <file>`, or else the
  `forgescript-api.json` installed next to `forgescript`. It uses the language server's own checks,
  so engine phrases aren't mistakes and engine functions count for the warnings: `--check` and the
  editor report the same things. The text and JSON formats and exit codes are unchanged; a file given
  with `--api` that can't be read exits with `66`. `--api` without `--lsp` or `--check` is still
  wrong usage (`64`).
- **Every example in the docs is checked.** The new `ForgeScriptDocExamples` test runs
  `forgescript --check` with the engine API on each ```` ```forge ```` block in the ForgeScript docs,
  the Scripting API page and the README (83 today). It found one: the guide's "Naming the values in a
  call" example had `...` for a body, which isn't ForgeScript; it now has a real one.
- **Pausing the game** (MageCap Bellows 0.4, step 2.11). New phrases `pause the game`, `resume the
  game` and `the game is paused` (the same as `set_paused(true)`, `set_paused(false)` and
  `is_paused()`). While paused, only scripts marked Run While Paused get `when update`, and only
  their waits count down, in real time; every other wait holds and carries on with the time it had
  left, and `time()` stands still. Hosts call the new `VM::UpdatePaused(delta, keepsRunning)`.
  `FindHandlersThatWait(source, events)` lists the `when` blocks for given events that wait,
  directly or through the script's own functions; the Bellows Inspector uses it to warn about a
  pause menu's buttons that wait. Nothing changes for a game that never pauses.
- **`use` stays inside the script's place** (audit S-3). The path must be relative, without `..`, and end in
  `.forge` or have no extension; anything else is a mistake ("'use' only reaches scripts inside this
  script's place: the project's Assets folder, or the folder this script is in and the folders below
  it. ..." or "'use' only loads ForgeScript scripts: ..."). The VM refuses such paths before a host's
  loader sees them, and the loaders of the checker, the language server, `forgescript` and MageCap
  Bellows also refuse a link that leads outside the folder. This is the one deliberate exception to
  "nothing that works changes meaning": a script that reached outside its project could read any file
  on the computer. No script in the repository did.
- **Deep nesting is a mistake, not a crash** (audit S-1 and S-2). Code nested more than 256 levels
  deep (brackets, lists, maps, calls, blocks, or chains of `-`, `not` and `^`) gets "This is nested
  too deeply (more than 256 levels of brackets or blocks). Split it into smaller pieces, like a
  function for the inner part." The compiler also stops there if reading has used 512 KB of stack,
  well inside the 1 MB a Windows program's main thread gets. Before, 10,000 nested brackets (a 20 KB file) overflowed the stack
  and crashed every checker, the editor's Script Editor included. Checking deeply nested blocks is
  also fast now: 100,000 nested `if`s check in under half a second instead of 20 seconds, because
  where to go on after a mistake is only worked out when there is one. No real script comes near
  256 levels; every script in the repository runs as before.
- **Coming from Python or GDScript** (`docs/ForgeScript/ComingFromPythonAndGDScript.md`, ForgeScript
  Roadmap item 13): the same code side by side in all three languages, starting with the
  differences that catch people out. Its ForgeScript examples run as a test
  (`Tests/Scripts/33_coming_from_python_and_gdscript.forge`).
- **The Specification** (`docs/ForgeScript/Specification.md`, ForgeScript Roadmap item 12): the exact rules
  of the language, for precise answers and for tools, checked against the compiler.
- **Warnings** (ForgeScript Roadmap item 12): things that are allowed but probably not meant. They
  never stop a script or change what it does; `VM::FindWarnings` lists them, beside `FindMistakes`.
  - A value named like a built-in function the script also calls: "Naming a value 'max' hides the
    built-in function 'max', so max(...) on line 2 won't call it. Pick another name, like
    'max_value'." A script variable counts everywhere; a parameter or a function's own value only
    where the call finds it. A name the script never calls as a function (a game's
    `set round to 1`) gets none.
  - `show (pause_menu)` with a space, for an engine phrase that gives way to calls: "With brackets,
    'show (...)' is a call to a function named 'show', not the 'show' phrase. To use the phrase, leave the
    brackets out, like: show pause_menu". Not for a script that makes its own function of that name.
  - `forgescript --check` prints them after the place as `warning: ...` (JSON `"severity":"warning"`),
    with the same exit codes. The language server sends them with severity 2, marking the word, and
    counts the engine's functions as built-ins. Both show warnings only once a script has no mistakes.

## 1.4.0 (2026-11-19)

Events raised by one entity (Phase 2's UI events):
- `when "Start" is clicked ... end` runs only when the entity named Start raised the event, with
  names compared ignoring letter case. With it, one script on a menu handles each of its buttons
  without an `if` per button. The names after `with` get the event's values as usual. A text after
  `when` that isn't followed by `is` is still an event name, so `when "door opened"` keeps its
  meaning.
- `VM::Emit` takes the name of the entity that raised the event; events without one (a script's
  `trigger`, `EmitAll`) never run these handlers.
- In MageCap Bellows, events raised by an entity reach its own script first, then each parent's,
  whatever language each script is written in.

Text for players to read, and list helpers:
- `format_number(x [, decimals])` groups thousands and fixes the decimals, for scores and money:
  `format_number(1250.5, 2)` is "1,250.50". It never depends on the computer's language settings.
- `format_time(seconds)` makes a clock for timers: "1:05", and "1:02:03" from an hour on.
- Text: `pad_start(width [, fill])` and `pad_end(width [, fill])`, counting letters, not bytes:
  `"7".pad_start(3, "0")` is "007".
- Lists: `count(function or value)`, `any(function)`, `all(function)`, `min()`, `max()` and
  `average()` (the last three give nothing for an empty list).

Choosing by one value (ForgeScript Roadmap item 11):
- `match weapon`, then lines `is "sword" then ...`, `is "bow", "crossbow" then ...` (any one of them),
  `is above 100 then ...`, and `otherwise ...`, closed by `end`. The value is worked out once and the
  first choice that fits runs. Each `is` takes everything an `if`'s `is` does (above, at least,
  between, in, empty, not).
- `match` is not reserved: it only starts a match at the start of a statement when the next line
  starts with `is`, which was always a mistake before. So `set match to 3`, a function or phrase
  called `match`, and `match` as a property keep their meaning.
- New messages: "This 'match' is missing its 'end'.", "Put 'otherwise' last in a 'match', after every
  'is'.", and a line starting with `is` elsewhere now says "A line can't start with 'is' here. Each
  'is' choice goes inside a 'match', like: match weapon".
- The language server pairs a match with its `end` (outline, variables), `help match` explains it,
  and the VS Code extension (1.2.0) colors `match` and indents its choices.

Menus and HUDs (Phase 2 step 2.6, ForgeScript side):
- In MageCap Bellows: `show (widget)`, `hide (widget)`, `enable (widget)`, `disable (widget)` and
  `focus (widget)`, over Entity's `visible`, `interactable` and `focus()`. A new guide chapter,
  "Menus and HUDs", covers buttons (`when "Start" is clicked`), these phrases and UI input.
- `VM::RegisterPhrase(..., yieldToCalls)`: a host phrase whose first word may already be a name
  (`show` is a ForgeScript function) only applies where that word can't be a value: `show menu` is
  the phrase, while `show(value)`, `show (value)`, `show of x` and `show + 1` keep their old meaning.
  Yielding goes by the first word, so every phrase starting with that word yields too. The API
  description marks such phrases (`"yields_to_calls": true`), and the language server reads it.

Taking a list apart (ForgeScript Roadmap item 10):
- `set name, score to entry`: one name per item, exactly; a vector gives x, y (and z). The value
  is worked out first, so `set a, b to [b, a]` swaps. The names follow the usual rules of `set`.
  The language server lists each name. Before, a comma after the name was always a mistake.

Naming the values in a call (ForgeScript Roadmap item 9):
- `attack(goblin, crit: 5)`: values can be named after the ones given in order. A skipped value
  gets its default even when a later one is named. Works for script functions, kinds (and `new`),
  function values and `start`; built-in functions refuse names with a clear message.
- Mistakes name the value: "'attack' has no value called 'dmg'.", "'attack' needs a value for
  'target'.", "'attack' was given 'target' twice."
- Signature help highlights the parameter a named value is for. Before, `name:` in a call was always
  a mistake, so no script changes meaning.
For hosts:
- `ScriptError::Frames`: an uncaught error's call stack as data (file, line, function, repeats),
  innermost first, beside the text `Trace`. Errors that go on after `finally` code keep theirs.

Default values (ForgeScript Roadmap item 8):
- `function attack(target, damage is 10)`: calls may leave out values that have a default. Each
  default is worked out at the call (so `bag is []` is a new list each time), can use the values
  before it, and comes after the values without one. Works in kinds, `setup` and function values.
- A call with the wrong number of values says the range: "'attack' needs 1 to 2 values".
- The language server shows defaults in outlines and signature help. Before, `is` in a parameter
  list was always a mistake, so no script changes meaning.

Cleanup that always runs (ForgeScript Roadmap item 7):
- `try ... catch problem ... finally ... end`. The finally code runs however the `try` is left: at
  the end, after `catch`, on an error, or on `return`, `stop` or `skip`. Without `catch`, the error
  goes on after the finally code, still reported at the line where it happened.
- `finally` is not a reserved word; where a script uses it as a name, it keeps its old meaning.
  A `try` without `finally` compiles exactly as before.
- The VS Code extension (1.2.0) colors `finally` and indents after it.

Long text (ForgeScript Roadmap item 6):
- `"""` ... `"""` for text over several lines, with `"` inside and no escapes. The indentation all
  its lines share is removed, as are the line break after the opening quotes and a last line holding
  only the closing ones. `{ }` and escapes work as in other text. Before, `"""` was always a mistake,
  so no script changes meaning.
- The VS Code extension (1.2.0) colors long text.

Checking a range (ForgeScript Roadmap item 5):
- `if x is between 1 and 10`, and `is not between`. Both ends count, in either order, for numbers or
  text, and the value is worked out once. `between` is not a reserved word: where a script has its
  own `between`, `x is between low and high` keeps its old meaning.
- `1 < x < 10` still fails, but its message now says to write `x is between 1 and 10`.

Picking one of two values (ForgeScript Roadmap item 4):
- `set size to "big" if x > 3 otherwise "small"`. Only the picked value runs, so
  `target.name if target otherwise "no one"` is safe. It binds looser than `or` and chains in
  order. Before, a value followed by `if` was always a mistake, so no script changes meaning.

Game math and data, like GDScript's and Python's:
- `move_toward(from, to, step)` (numbers or vectors), `inverse_lerp`, `remap`, `smoothstep`,
  `wrap`, `snapped`, and `random_seed(n)` for repeatable random numbers.
- `range(from, to [, step])` (both ends included, like `for i from 1 to 5`), `zip(first, second)`,
  `map.merge(other)`, `list.remove_where(function)`, `text.reverse()`.
- `to_json(value)` and `from_json(text)`, with errors that say what JSON can't hold.

## 1.3.0 (2026-11-17)

Error messages:
- A misspelled name gets a hint naming the one it most likely meant: "'helth' has not been given a
  value yet. Did you mean 'health'?" (before, the hint was "Use: set helth to ..."). This covers the
  script's variables and functions, a function's own variables, built-in functions, the functions
  and values of lists, text, maps and vectors, a kind's fields and functions (also through
  `parent`), the engine's objects, and the names in a script used with `use`. The match ignores
  letter case and counts two swapped letters as one mistake; with nothing close, the message is
  unchanged.
- Calling a value with brackets, like `items.length()`, says it is a value and to write it without
  them.
- `ClosestName` and `DidYouMean` (`Core/Suggest.h`) give hosts the same matching.

## 1.2.0 (2026-11-17)

Tools for editors:
- The language server gives an outline (`textDocument/documentSymbol`): functions, phrases, kinds
  with their fields, functions and handlers, `when` handlers, script variables and constants, with
  the lines each covers, also for a script with mistakes.
- Signature help (`textDocument/signatureHelp`, shown after `(` and `,`): the function being called
  with the parameter you are typing marked, for the script's functions and kinds' functions, the
  engine's functions and methods (narrowed to what the value is when the script shows it) and the
  built-in functions and methods.
- `FindOutline` gives the outline to hosts without the language server.

The ForgeScript icon:
- A smith's hammer and a speech bubble, in the MageCap family's style (`Icons/ForgeScript.svg`, with
  the PNG and ICO made from it by `Icons/GenerateForgeScriptIcon.py`).
- `forgescript.exe` shows it on Windows, and the VS Code extension (1.1.0) uses it for itself and
  for `.forge` files.

## 1.1.0 (2026-11-17)

Tools for editors:
- `forgescript --lsp [--api <file>]`, a language server (LSP 3.17 over standard input and output):
  mistakes as you type, also on the `use` line of a script whose used script has mistakes;
  completion, narrowed after a `.` to what the value is when the script shows it; hover with
  signatures, help and ForgeScript type names; go to definition, also on a `use` path. The engine
  API comes from `forgescript-api.json` next to the program.
- `forgescript --check` reports every mistake, with `--json`, `--stdin` and `--name <path>`, and a
  `use` whose script cannot be found. `VM::FindMistakes` does the same for hosts.
- `use` finds scripts from the nearest project's asset folder (`"AssetDirectory"` in its
  `.bproject`), like the MageCap Bellows engine and editor.
- A debugger API for hosts: breakpoints, pause, continue, step over, into and out, the call stack
  and variables (`VM::SetBreakpoints` and the rest, see `docs/ForgeScript/Embedding.md`).

Language:
- `is` compares the contents of lists and maps: `[1, 2] is [1, 2]` is true.
- Hot reload for hosts: `VM::CarryOverVariables`, `VM::GetGlobalNames`, `VM::ClearModuleCache`; in
  MageCap Bellows, entity scripts reload during play and get `when reloaded`.
- `trigger` events reach other languages through the host (MageCap Bellows' script event hub). An
  event triggered from inside 64 other events stops with an error the script can catch.

In MageCap Bellows 0.3.0 (the engine binding):
- Engine floats reach scripts as the number their shortest text means: a position of 0.1 is 0.1.
- A script stopped by the debugger holds the rest of the frame.

Fixes:
- A function, phrase, kind or `when` handler containing `else if` or `otherwise if` no longer hides
  every line after it (the script stopped there without an error, and checkers missed later
  mistakes).
- A `when` handler that triggers its own event no longer crashes with a stack overflow.

## 1.0.0 (2026-11-15)

The first version: the language (natural-language statements, phrases, kinds, events, tasks with
`wait`, `use`), its compiler and virtual machine, the standard library, the `forgescript` tool with
its interactive console, and the C++ embedding API.
