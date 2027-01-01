# MageCap ForgeScript Quick Reference

Everything in the language on one page. For explanations and examples, see the [Language Guide](LanguageGuide.md); for the exact rules, the [Specification](Specification.md); coming from another language, [Coming from Python or GDScript](ComingFromPythonAndGDScript.md).

## Statements

| Statement | Example |
|---|---|
| Make / change a variable | `set health to 100`; with a type for the checker (1.8.0): `set score as number to 0`, `set names as list of text to []`; 1.10.0: `as grid`, `as queue`, `as priority queue` (or `priority_queue`), `as set`, and `set of text`, `queue of Enemy`, `priority queue of Spot` (never changes what runs; the checker warns on a plain value or list item of another type, and on a set's items written out in `set_of([...])`) |
| Change a property or item | `set enemy.health to 0`, `set list[2] to "x"`, `set my speed to 3` |
| Take a list apart | `set name, score to entry` (one item per name, exactly), `set x, y, z to position` (a vector: 2 or 3 names), `set a, b to [b, a]` (swaps) |
| Constant (top level only) | `constant MAX_HP is 100` |
| Choices / enum (top level only) | `choices State are idle, running and jumping`; `State.idle` is the text `"idle"`; a misspelled choice is a compile error, and a `match` over the choices with no `otherwise` warns about a missing one |
| Add / subtract | `add 5 to score`, `take 10 from health` |
| Add to / remove from a list | `add "key" to items`, `take "key" from items` |
| Sort, shuffle, turn around | `sort scores`, `sort enemies by health` (a field or key), `sort words by function(w) return w.length end`, `shuffle deck`, `reverse items` (on text, `reverse name` changes the variable) |
| Multiply / divide | `multiply speed by 2`, `divide damage by 4` |
| Show a value | `say "Hello"`, `print(a, b, c)` |
| If | `if x is 1 then ... else if ... else ... end` (`otherwise` = `else`) |
| Match | `match weapon` / `is "sword" then ...` / `is "bow", "crossbow" then ...` / `is above 100 then ...` / `otherwise ...` / `end`: the first choice that fits runs; each `is` works like an `if`'s |
| Repeat | `repeat 3 times ... end`, `repeat forever ... end` |
| Count | `for i from 1 to 10 [by 2] do ... end` |
| Each | `for each item [, position] in list do ... end` (maps: `key, value`; objects made from a kind: `field, value`) |
| Each, spread over frames | `for each item in list over 15 frames do ... end` (1.10.0): the items are shared out, the same number each frame (rounded up), the first share right away; waits for the next frame between shares and after the last one (also when empty or after `stop`), like `wait`, so only where `wait` works |
| While / until | `while x is below 5 do ... end`, `until done do ... end` |
| Leave / skip a loop | `stop`, `skip` |
| Function | `function name(a, b) ... return x ... end`; defaults: `function attack(target, damage is 10)` (worked out at each call that leaves the value out; defaults come last); named values in a call, after the others: `attack(goblin, crit: 5)`, also for engine functions, methods and constructors (1.9.0: `raycast(origin, down, ignore: self)`, with the Scripting API's names; 2.0.2: keywords too, `create_entity("Sword", parent: self)`), but not for ForgeScript's own built-ins like `max`; any number of values: `function total(numbers...)` (the last parameter gets the rest as a list, `[]` when none); optional types: `function heal(amount as number)`, `xs as list of number` (1.8.0) (never changes what runs; the checker warns on a call with a plain value of another type); what it gives back: `function health_left() as number` (1.7.0; the checker warns on a `return` with a plain value of another type, and when there's no `return` with a value) |
| Anonymous function | `function(x) return x * 2 end` |
| Phrase | `phrase heal (target) by (amount) ... end` → `heal hero by 5` |
| Kind | `kind Enemy [extends Base] set field [as number] to 1  function method() ... end end` |
| Change handler | `when my health changes [with now, before] ... end` inside a kind: runs right after a write that changes the field (not for its first value; not again for a write inside it) |
| Contract | `contract Damageable  needs health  needs take_hit(amount)  end` at the top level (1.8.0); `kind Crate [extends Box] follows Damageable, Named`; `x is a Damageable`; a missing need is a mistake at the `kind` line |
| Property | `property health_percent [as number] ... return ... end` inside a kind (1.8.0): read like a field (`hero.health_percent`), worked out by its block at each read; can't be set or `wait`; a kind that extends it can replace it, and `parent.health_percent` reads the one it replaced |
| Keep in range | `keep my health between 0 and my max_health` inside a kind (1.8.0): every write to the field (`set`, `add`, `take`, ..., from anywhere) is clamped into the range, with the ends worked out at that write; a value that isn't a number is an error; the kind's own `set` line gives the first value as written |
| Set handler | `when my is_open is set to wanted ... end` inside a kind (1.8.0): runs instead of each write to the field, right away (no `wait`); inside it, `set my is_open to ...` stores the value; storing nothing leaves the field as it was; `when my is_open changes` runs after a stored change |
| Shared value | `shared count is 0` inside a kind: one value for the kind and all its objects, read and changed as `Enemy.count` (also inside its functions; `Boss.count` for a kind that extends it) |
| New object | `new Enemy("Goblin")`, `new Point` |
| Event handler | `when hit by damage ... end`, `when key pressed with key and shift ... end` |
| Event from one entity | `when "Start" is clicked ... end`: runs only when the entity named Start (any letter case) raised the event, like a UI widget's events on their way up to its parents' scripts |
| Send an event | `trigger hit with 25`, `trigger "game over"` |
| Wait | `wait 2 seconds`, `wait 250 ms`, `wait 3 frames`, `wait`, `wait until ready` |
| Wait for an event | `wait for door opened`, `wait for hit with damage, source`, `wait for "Start" is clicked` (the script's `when` blocks run first; a wait begun during the event waits for the next one) |
| Timers | `every 3 seconds ... end` (waits, runs, again; `stop` ends it), `after 2 seconds ... end` (once). Same units as `wait`; the line after runs right away |
| Run as a task | `start patrol()`, `start guard.patrol(3)`; keep it: `set p to start patrol()`, then `p.running`, `p.done`, `p.failed`, `p.cancelled`, `p.result`, `p.problem`, `p.cancel()`, `wait until p.done` |
| Worker (another core) | `set planner to start worker "Scripts/Planner.forge"` (1.10.0); `tell planner new day with hour, people`; in the worker, `when new day with hour, people ... reply plans ready with plans ... end`; in the main script, `when planner says plans ready with plans ... end` (main thread, a later frame); `planner.stop()`. Messages carry copies of data only (no functions, tasks or entities); a worker can't use the engine or `self`, and can't `wait`, `wait for`, use `over ... frames` or timers; it handles messages one at a time, in order |
| Errors | `try ... catch problem ... end`, `fail "message"`, cleanup that always runs: `try ... catch problem ... finally ... end` (without `catch`, the error goes on after the finally code) |
| Tests | `test "name" ... end` at the top level (runs only with `forgescript --test file.forge`); `expect x is 5` anywhere: an error naming what was found unless it's true |
| Use another script | `use "helpers"`, `use "helpers" as h`; names that start with `_` stay that script's own, and reaching them from another script is a warning (1.9.0) |
| Comments | `# line`, `#[ block ]#` |

## Expressions

| | |
|---|---|
| Math | `+ - * / % ^` and `-x`. `%` is the remainder, `^` is power. |
| Join text | `"a" + "b"`, `"Score: " + 10`, `"Hi {name}!"` |
| Equal | `a is b`, `a is equal to b`, `a == b` (lists and maps: same items; kinds' objects: the same object) |
| Not equal | `a is not b`, `a != b` |
| Greater | `a is above b`, `a is greater than b`, `a > b` |
| Less | `a is below b`, `a is less than b`, `a < b` |
| At least / most | `a is at least b` (`>=`), `a is at most b` (`<=`) |
| Range | `x is between 1 and 10`, `x is not between 1 and 10` (both ends included, in either order; numbers or text) |
| Membership | `list contains x`, `x is in list`, `x is not in list` (also maps, sets and text) |
| Empty | `x is empty`, `x is not empty` |
| Numbers | `x is even`, `x is odd`, `x is a whole number`, and each with `is not` (a name `even`/`odd` of your own keeps the comparison) |
| Type | `x is a number` / `text` / `boolean` / `list` / `map` / `function` / `vector` / `object` / `kind` / `grid` / `queue` / `priority queue` / `set`, `x is a Enemy`, `x is an Enemy`, `x is a Damageable` (a contract) |
| Logic | `and`, `or`, `not` |
| Pick a value | `"big" if x > 3 otherwise "small"` (only the picked value runs; chains: `a if p otherwise b if q otherwise c`; `else` works too) |
| Property | `player.health`, `player's health`, `my health` (= `self.health`) |
| Index | `list[1]`, `list[-1]`, `map["key"]`, `text[1]` |
| Call | `f(1, 2)`, `object.method()`, `length of list` (= `length(list)`) |
| Every / any | `every x in list is above 0` (= `list.all(...)`), `any x in list contains "a"` (= `list.any(...)`), `every enemy in enemies is defeated` (the field is true). One comparison after the list; a name `every`/`any` of your own keeps its meaning |
| List words | `the length of items`, `first of items` (= `items.first`), `the last item of items` (= `items.last`), `item 2 of items` (= `items[2]`), `item (i + 1) of items`; `the` before a name changes nothing. A name `the`/`first`/`last`/`item` of your own keeps its meaning |
| Parent method | `parent.setup(name)` inside a kind |

Precedence from loosest to tightest: `... if ... otherwise ...` → `or` → `and` → `not` → comparisons → `+ -` → `* / %` → unary `-` → `^` → `of` → `.` `[ ]` `( )`.

## Values

`nothing` · `true` / `yes` · `false` / `no` · numbers (`42`, `3.5`, `1_000`, `0xFF`, `1e3`) · text (`"..."`) · lists (`[1, 2]`) · maps (`{ key: value }`) · vectors (`vector(x, y, z)`) · grids, queues, priority queues and sets (1.9.0) · functions · kinds and objects.

Only `false` and `nothing` are false. Positions start at **1**; negative positions count from the end.

Text escapes: `\n` `\t` `\r` `\"` `\\` `\{` `\}` `\0`.

Long text: `"""` ... `"""`, over any number of lines. `"` needs no escape; `{ }` and escapes work. The line break after the opening `"""`, a last line holding only the closing `"""`, and the indentation every line shares are left out, and every line ends with a plain `\n` (also in files with Windows line endings). It ends at the last three quotes of a run, so `"""a "b""""` is `a "b"`.

## Built-in functions

| Group | Functions |
|---|---|
| Output | `print(...)`, `say (value)`, `show(value)` |
| Types | `text(x)`, `number(x)` (nothing if not a number), `number(text, base)` (`number("ff", 16)` is 255), `type(x)`, `length(x)`, `copy(x)`, `assert(condition, message)` |
| Formatting | `format_number(x [, decimals])` (`"1,250.50"`), `format_time(seconds)` (`"1:05"`, `"1:02:03"`) |
| Math | `abs`, `floor`, `ceil`, `round(x [, digits])`, `sqrt`, `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `atan2(y, x)`, `exp`, `log(x [, base])`, `sign`, `min(...)`, `max(...)`, `clamp(x, low, high)`, `lerp(a, b, t)`, `radians`, `degrees`, `pi`, `infinity` |
| Whole numbers and bits (1.8.0) | `truncate(x)` (toward zero), `quotient(a, b)` (whole-number division that agrees with `%`), `to_base(n, base)` (`"ff"`); for flags, on whole numbers from 0 to 9,007,199,254,740,991: `bit_and(a, b)`, `bit_or(a, b)`, `bit_xor(a, b)`, `shift_left(x, n)`, `shift_right(x, n)`, `has_bit(x, n)`, `with_bit(x, n)`, `without_bit(x, n)`, `flip_bit(x, n)`, `count_bits(x)`. Bits count from 0: bit 0 is worth 1, bit 3 is worth 8 |
| Game math | `move_toward(from, to, step)` (numbers or vectors), `inverse_lerp(a, b, value)`, `remap(value, from_low, from_high, to_low, to_high)`, `smoothstep(a, b, x)`, `wrap(value, low, high)`, `snapped(value, step)` |
| Lists of numbers | `range(from, to [, step])` (both ends included, counts down when `to` is smaller), `zip(first, second)` |
| JSON | `to_json(value)`, `from_json(text)` |
| Saving objects (1.9.0) | `to_data(value)` (objects, grids, queues and sets as plain data, each marked with a `"kind of"` entry, for `save_data`), `from_data(data)` (turns them back: fields get their starting values, then the saved ones; `setup` and field handlers don't run) |
| Random | `random_seed(n)`, `random()` (0 to 1), `random(n)` (1 to n), `random(a, b)`, `random number from (a) to (b)`, `random item from (list)`, `random_chance(p)` (true with chance p), `random_direction()` (length 1), `random_point_in_circle(radius)` (on the ground, y is 0) |
| Easing and noise | `ease(t, style)` with style `"linear"`, `"in"`, `"out"`, `"in out"`, `"sine in"`, `"sine out"`, `"sine in out"`, `"back in"`, `"back out"`, `"bounce out"`, `"elastic out"` (t from 0 to 1); `noise(x [, y [, z]])` or `noise(position)`: smooth, -1 to 1, the same every run |
| Colors | `color(r, g, b [, a])`, `color("#ff8800")` (also `"#f80"`, and with alpha), `hsv(hue, saturation, value [, alpha])`: each an `[r, g, b, a]` list from 0 to 1 |
| Time | `time()` (seconds since start), `frame()` |
| Dates and the real clock | `real_time()` (seconds since 1970, keeps counting while paused or closed), `date([moment])` and `utc_date([moment])` (a map: year, month, day, hour, minute, second, weekday, weekday_number, month_name, day_of_year), `format_date(moment [, pattern])` (`YYYY` `MM` `DD` `hh` `mm` `ss` `Month` `Mon` `Weekday` `Wkd`; default `"YYYY-MM-DD hh:mm"`), `days_between(from, to)` (calendar days, local time) |
| Vectors | `vector(x, y [, z])`, `distance(a, b)`, `distance from (a) to (b)` |
| Grids, queues and sets (1.9.0) | `grid(width, height [, fill])` (spots from (1, 1) at the top left; 1 to 10,000 a side, 1,000,000 spots in all), `queue()` (first in, first out), `priority_queue()` (lowest priority first, equal ones in the order added), `set_of([list])` (each value once, matched as `is` matches) |

## Methods

**Text:** `length` · `upper()` · `lower()` · `trim()` · `split([separator])` · `contains(x)` · `starts_with(x)` · `ends_with(x)` · `find(x)` · `replace(a, b)` · `slice(start [, end])` · `repeat(n)` · `reverse()` · `pad_start(width [, fill])` · `pad_end(width [, fill])` · `characters()` · `is_number()` · `is_empty()` · `capitalize()` · `title()` · `count(part)` · (1.9.0, patterns) `matches(pattern)` · `parts(pattern)` · `find_pattern(pattern)` · `find_all(pattern)` · `replace_pattern(pattern, with)` · `split_pattern(pattern)`

**Text patterns** (1.9.0): plain text matches itself (case and spaces exactly); pieces go in `< >`: `<number>` · `<whole number>` · `<digits>` · `<word>` · `<letters>` · `<space>` · `<any>` · `<one of red, green or blue>` · `<maybe s>` · `<<` for a plain `<`. `<number as amount>` names a piece for `parts` and `replace_pattern`: `"gold=120".parts("<word as key>=<number as value>")` is `{"key": "gold", "value": 120}`; `"10 gold".replace_pattern("<number as n> gold", "<n> coins")` is `"10 coins"`.

**Lists:** `length` · `first` · `last` · `add(x)` · `insert(position, x)` · `remove(x)` · `remove_at(position)` · `pop()` · `clear()` · `contains(x)` · `index_of(x)` · `is_empty()` · `copy()` · `reverse()` · `shuffle()` · `pick()` · `sort()` · `sort_by(f)` · `join([separator])` · `slice(start [, end])` · `sum()` · `average()` · `min()` · `max()` · `count(f or value)` · `remove_where(f)` · `any(f)` · `all(f)` · `map(f)` · `filter(f)` · `find(f)` · `each(f)` · `unique()` · `flatten()` · `chunk(size)` · `max_by(f)` · `min_by(f)`

**Maps:** `length` · `keys()` · `values()` · `has(key)` · `get(key [, default])` · `merge(other)` · `remove(key)` · `clear()` · `copy()` · `is_empty()`

**Vectors:** `x` · `y` · `z` · `length` · `normalized()` · `dot(v)` · `cross(v)` · `distance_to(v)` · `lerp(v, t)` · `copy()`; turning (1.9.0, degrees, positive turns left seen from above): `angle_to(v)` · `signed_angle_to(v [, axis])` · `rotated(degrees [, axis])` · `turned_toward(v, degrees)` · `heading()` · `project_onto(v)` · `bounce_off(normal)` · `slide_along(normal)`

**Grids** (a spot is `x, y` or an `[x, y]` list): `width` · `height` · `at(spot)` · `put(spot, value)` · `inside(spot)` · `neighbors(spot [, corners])` (4, or 8 with `true`; in reading order; off-grid spots left out) · `find(value)` · `count(value)` · `fill(value)` · `positions()` · `rows()` · `copy()`. `for each` needs `positions()` or `rows()`

**Queues:** `length` · `add(x)` · `next()` · `peek()` · `count()` · `is_empty()` · `clear()` · `copy()`; `for each` goes front to back without taking anything

**Priority queues:** `length` · `add(item, priority)` · `next()` · `peek()` · `count()` · `is_empty()` · `clear()` · `copy()`

**Sets:** `length` · `add(x)` · `remove(x)` · `contains(x)` · `count()` · `is_empty()` · `clear()` · `to_list()` · `union(s)` · `intersection(s)` · `difference(s)` · `copy()`; `for each` in the order added. Lists and maps go in, and come out, as copies

**Kinds:** `Kind.name`. Objects can define `setup(...)` (runs on `new`) and `to_text()` (how they print).

## Reserved words

These cannot be used as variable or function names (they can be used as property names, like `map.end`):

`add` `and` `by` `catch` `constant` `contains` `divide` `do` `each` `else` `end` `extends` `fail` `false` `for` `from` `function` `if` `in` `is` `kind` `multiply` `my` `new` `no` `not` `nothing` `of` `or` `otherwise` `parent` `phrase` `repeat` `return` `self` `set` `skip` `start` `stop` `take` `then` `to` `trigger` `true` `try` `until` `use` `wait` `when` `while` `with` `yes`

Words such as `times`, `forever`, `over`, `tell`, `reply`, `says`, `worker`, `seconds`, `frames`, `above`, `below`, `least`, `most`, `than`, `empty`, `match`, `every`, `after`, `a`, `an` and `as` only have a special meaning in their own spot, so you can still use them as names.

## Scope rules

- At the top of a script, `set` makes a script variable that every function in the script can see.
- Inside a function, `set` makes a local variable, unless the script (or an outer function) already has a variable with that name.
- Loop variables (`for each x`, `for i from`) and `catch` names belong to their block.
- Top-level `function` and `phrase` definitions can be used anywhere in the file, even above the line that defines them.
- Inside a kind's functions, use `my field` (or `self.field`) for the object's fields.

## Tasks and time

- Every `when` handler, every `start` and every timer (`every`, `after`) runs as its own task.
- `start` gives back its task. `p.done` is true once the task has ended in any way (returned, failed or cancelled), so `wait until p.done` never waits forever; `p.cancel()` stops it where it is.
- `wait` pauses only the current task. The engine moves time forward once per frame.
- While the game is paused (`pause the game`), waits hold and `time()` stops, except in scripts marked Run While Paused, whose waits count down in real time. Held waits carry on with the time they had left (guide, [Pausing the game](LanguageGuide.md#pausing-the-game)).
- Code called directly by the engine or by a built-in function (such as the function given to `sort_by`) must finish right away and cannot `wait`.
- A task that runs too long without waiting is stopped with an error when the engine sets an instruction limit.
