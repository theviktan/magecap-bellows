#include "ForgeScript/Tools/Help.h"

#include <algorithm>

namespace ForgeScript {

	namespace {

		using Kind = HelpEntry::Kind;

		HelpEntry Keyword(const char* name, const char* signature, const char* doc)
		{
			return { Kind::Keyword, "", name, signature, doc, false };
		}

		HelpEntry Function(const char* name, const char* signature, const char* doc)
		{
			return { Kind::Function, "", name, signature, doc, false };
		}

		HelpEntry Phrase(const char* name, const char* doc)
		{
			return { Kind::Phrase, "", name, name, doc, false };
		}

		HelpEntry Method(const char* owner, const char* name, const char* signature, const char* doc)
		{
			return { Kind::Method, owner, name, signature, doc, false };
		}

		HelpEntry Property(const char* owner, const char* name, const char* signature, const char* doc)
		{
			return { Kind::Method, owner, name, signature, doc, true };
		}

		std::vector<HelpEntry> BuildHelp()
		{
			return {
				// Reserved words
				Keyword("add", "add value to target", "Adds a number to a variable (add 5 to score) or an item to the end of a list (add \"key\" to items)."),
				Keyword("and", "a and b", "True when both sides are true. Also separates names after with or by."),
				Keyword("by", "multiply x by n, when hit by damage", "Part of multiply and divide, of for counting steps, and names a value an event brings."),
				Keyword("catch", "try ... catch problem ... end", "Runs when something inside try fails; the name after catch holds the error message."),
				Keyword("constant", "constant NAME is value", "A script value that never changes. Only at the top of a script."),
				Keyword("contains", "list contains x", "True when a list, map or text holds the value."),
				Keyword("divide", "divide target by n", "Divides a variable by a number and keeps the result in it."),
				Keyword("do", "while x do ... end", "Optional word that starts the body of a loop."),
				Keyword("each", "for each item in list ... end, for each item in list over 15 frames ... end", "Goes through every item of a list (or every key and value of a map, or every field and value of an object). With over 15 frames, the items are shared out over that many frames, a share each frame, so a long list never slows one frame; the next line runs the frame after the last share."),
				Keyword("else", "if ... else ... end", "The part of an if that runs when the condition is false. otherwise means the same."),
				Keyword("end", "... end", "Closes a block: if, loops, function, phrase, kind, when, try."),
				Keyword("extends", "kind Boss extends Enemy", "Makes a kind that starts with everything another kind has."),
				Keyword("fail", "fail \"message\"", "Stops with an error that try ... catch can handle."),
				Keyword("false", "false", "The value for no. Only false and nothing count as false."),
				Keyword("for", "for i from 1 to 10 ... end", "Counts through numbers, or goes through a list with for each."),
				Keyword("from", "for i from 1 to 10, take 5 from health", "Part of counting loops and of take ... from."),
				Keyword("function", "function name(a, b is 10) ... end", "Defines a function; 'is' gives a value a default for calls that leave it out, and calls can name values: attack(goblin, crit: 5). A last value written numbers... collects the rest as a list: function total(numbers...). 'as' gives a value a type for the checker: function heal(amount as number). Without a name it makes a function value: function(x) return x * 2 end."),
				Keyword("if", "if condition then ... else ... end", "Runs a block only when the condition is true. After a value it picks one of two: \"big\" if x > 3 otherwise \"small\"."),
				Keyword("in", "for each x in list, x is in list", "Names the list a loop goes through, or tests membership."),
				Keyword("is", "a is b, x is above 3, x is between 1 and 10, x is a number, x is even", "Compares values. Lists and maps are equal when they hold the same items. 'between' includes both ends, in either order. 'is even', 'is odd' and 'is a whole number' test numbers, unless the script has its own value named even or odd."),
				Keyword("kind", "kind Enemy ... end", "Defines a kind of object, with fields and functions; make one with new Enemy()."),
				Keyword("multiply", "multiply target by n", "Multiplies a variable by a number and keeps the result in it."),
				Keyword("my", "my health", "A field of the object or entity this script belongs to; the same as self.health."),
				Keyword("new", "new Enemy(\"Goblin\")", "Makes an object of a kind and runs its setup function."),
				Keyword("no", "no", "The same as false."),
				Keyword("not", "not x, x is not y", "Turns true into false and false into true."),
				Keyword("nothing", "nothing", "No value. Missing values and empty results are nothing."),
				Keyword("of", "length of list, first of list, item 2 of list", "Calls a function with one value: length of list is length(list). first of list and last of list are list.first and list.last, and item 2 of list is list[2], unless the script has its own first, last or item."),
				Keyword("or", "a or b", "True when either side is true."),
				Keyword("otherwise", "if ... otherwise ... end", "The same as else. Also the second choice in value if test otherwise other."),
				Keyword("parent", "parent.setup(name)", "Inside a kind that extends another, calls the other kind's version of a function."),
				Keyword("phrase", "phrase heal (target) by (amount) ... end", "Defines words that call code: heal hero by 5."),
				Keyword("repeat", "repeat 3 times ... end, repeat forever ... end", "Runs a block a number of times, or until stop."),
				Keyword("return", "return value", "Ends a function and gives back a value."),
				Keyword("self", "self.position", "The object or entity this code belongs to."),
				Keyword("set", "set name to value, set x, y to list, set score as number to 0", "Makes or changes a variable, property or list item. With several names it takes a list (or a vector) apart, one item per name. 'as' says what a variable holds, for the checker only: set names as list of text to []. The types are number, text, boolean, list, map, set, queue, priority queue, grid, vector, object, function and a kind's name; lists, maps, sets and queues may say what their items are (set of text). A kind's field gets its type on its line at the top of the kind."),
				Keyword("skip", "skip", "Jumps to the next round of the loop."),
				Keyword("start", "start patrol(), set planner to start worker \"Planner.forge\"", "Runs a function as its own task, so it can wait while the rest of the game goes on. 'set p to start patrol()' keeps the task, to ask p.running, p.done or p.result, or to p.cancel() it. start worker runs a script as a worker, on a thread of its own: tell it things, and hear its replies with when planner says."),
				Keyword("stop", "stop", "Leaves the loop right away."),
				Keyword("take", "take value from target", "Subtracts a number from a variable, or removes an item from a list."),
				Keyword("then", "if condition then ... end", "Optional word after the condition of an if."),
				Keyword("to", "set x to 5, add 1 to score", "Part of set, add and counting loops."),
				Keyword("trigger", "trigger event with values", "Sends an event: every matching when block runs right away."),
				Keyword("tell", "tell planner new day with hour", "Sends a message to a worker (start worker). Its when new day with hour runs on the worker's own thread, with copies of the values, so changing them afterwards changes nothing there. Not a reserved word."),
				Keyword("reply", "reply plans ready with plans", "In a worker's script: answers the script that started the worker, whose when planner says plans ready with plans runs on the main thread, on a frame after. Not a reserved word."),
				Keyword("says", "when planner says plans ready with plans ... end", "Runs when the worker in the variable planner replies plans ready, on the main thread. Only for a variable the script sets from start worker; otherwise it's part of an event's name, as before. Not a reserved word."),
				Keyword("true", "true", "The value for yes."),
				Keyword("match", "match value / is \"a\", \"b\" then ... / is above 10 then ... / otherwise ... / end", "Runs the first choice whose 'is' fits the value, which is worked out once. Each 'is' works like an if's; commas mean any one of them. Not a reserved word: it only starts a match when the next line starts with is."),
				Keyword("every", "every 3 seconds ... end, every x in list is above 0", "A timer: runs the block again and again, waiting the time before each run (counted from when the last run finished). stop inside it ends it. Not a reserved word: it only starts a timer on a line that ends in a time word. In a value, every x in list is ... is true when it holds for each item (list.all), and any x in list is ... when it holds for one (list.any)."),
				Keyword("test", "test \"name\" ... end", "A test of the script, with expect lines. Tests run only with forgescript --test, never when the script runs. Write them at the top level. Not a reserved word."),
				Keyword("expect", "expect total(2, 3) is 5", "An error naming what was expected and what was found, unless the condition is true. In a test, the first failed expect fails the test. Not a reserved word."),
				Keyword("property", "property health_percent ... end", "Inside a kind: a value read like a field (hero.health_percent) and worked out by its block each time it's read. It can't be set, and it can't wait. Not a reserved word."),
				Keyword("keep", "keep my health between 0 and my max_health", "Inside a kind: every change to the field is kept between the two ends, which are worked out at each change. Not a reserved word."),
				Keyword("contract", "contract Damageable ... needs take_hit(amount) ... end", "What a kind promises to have, one 'needs' line each: 'needs name' for a field or property, 'needs name(values)' for a function. Kinds write 'kind Crate follows Damageable', and 'x is a Damageable' checks an object. At the top level of a script. Not a reserved word."),
				Keyword("follows", "kind Crate follows Damageable, Named", "On a kind line, after 'extends' if there is one: the contracts the kind promises to meet. A missing need is a mistake at the kind line. Not a reserved word."),
				Keyword("needs", "needs take_hit(amount)", "Inside a contract: something a kind that follows it must have. 'needs health' is a field or property; 'needs take_hit(amount)' is a function that takes that many values. Not a reserved word."),
				Keyword("shared", "shared count is 0", "Inside a kind: one value for the kind and every object made from it, read and changed as Enemy.count (also inside the kind's functions). Worked out once, when the kind is made. 'shared count as number is 0' gives it a type for the checker. Not a reserved word."),
				Keyword("choices", "choices State are idle, running, jumping", "Makes a set of choices (an enum): State.idle is the text \"idle\". A misspelled choice is a mistake the checker names, and a match over the choices warns about one it leaves out. Write it at the top level of a script. Not a reserved word."),
				Keyword("after", "after 2 seconds ... end", "A timer: runs the block once, after the time. The script goes on right away. Not a reserved word: it only starts a timer on a line that ends in a time word."),
				Keyword("try", "try ... catch problem ... finally ... end", "Runs a block and catches any error inside it. Code after finally always runs, however the try ends; without catch the error then goes on."),
				Keyword("until", "until done ... end, wait until ready", "Repeats until the condition is true, or waits until it is."),
				Keyword("use", "use \"helpers\", use \"helpers\" as h", "Brings in another script's functions, phrases and kinds."),
				Keyword("wait", "wait 2 seconds, wait 3 frames, wait until ready, wait for hit with damage", "Pauses only this task while the game keeps running. 'wait for' pauses it until this script gets the event, with its values in the names."),
				Keyword("when", "when event with values ... end", "Runs every time the event happens. Inside a kind, when my health changes with now, before ... end runs right after an object's field changes. when my is_open is set to wanted ... end runs instead of each change, and sets the field itself."),
				Keyword("while", "while condition ... end", "Repeats a block while the condition is true."),
				Keyword("with", "trigger hit with 25, when hit with damage", "Introduces the values that go with an event."),
				Keyword("yes", "yes", "The same as true."),

				// Built-in functions and values
				Function("print", "print(values...)", "Shows values on one line, separated by spaces."),
				Function("show", "show(value)", "Shows a value the way a programmer sees it, with quotes around text."),
				Function("text", "text(value)", "The value as text: text(42) is \"42\"."),
				Function("number", "number(value), number(text, base)", "The value as a number, or nothing when it is not one: number(\"3.5\") is 3.5. With a base from 2 to 36 it reads text written in that base: number(\"ff\", 16) is 255, number(\"101\", 2) is 5."),
				Function("type", "type(value)", "The name of the value's type: \"number\", \"text\", \"list\", or a kind's name."),
				Function("length", "length(value)", "How many items a list or map has, or characters a text has."),
				Function("copy", "copy(value)", "A separate copy of a list, map or vector, so changing one leaves the other alone."),
				Function("assert", "assert(condition, message)", "Fails with the message when the condition is false."),
				Function("abs", "abs(x)", "The number without its minus sign."),
				Function("floor", "floor(x)", "The whole number at or below x."),
				Function("ceil", "ceil(x)", "The whole number at or above x."),
				Function("round", "round(x, digits)", "x rounded to the nearest whole number, or to that many digits after the point."),
				Function("truncate", "truncate(x)", "x without its fraction, toward zero: truncate(-2.5) is -2 (floor(-2.5) is -3)."),
				Function("quotient", "quotient(a, b)", "Whole-number division that agrees with %: quotient(7, 2) is 3, quotient(-7, 2) is -4, so quotient(a, b) * b + a % b is a."),
				Function("to_base", "to_base(n, base)", "A whole number written in a base from 2 to 36, as text: to_base(255, 16) is \"ff\", to_base(5, 2) is \"101\". number(text, base) reads it back."),
				Function("bit_and", "bit_and(a, b)", "The bits that are on in both a and b: bit_and(12, 10) is 8. Bits work on whole numbers from 0 to 9,007,199,254,740,991."),
				Function("bit_or", "bit_or(a, b)", "The bits that are on in a, b or both: bit_or(5, 2) is 7."),
				Function("bit_xor", "bit_xor(a, b)", "The bits that are on in a or b but not both: bit_xor(12, 10) is 6."),
				Function("shift_left", "shift_left(x, n)", "x with its bits moved n places up, the same as x times 2^n: shift_left(1, 3) is 8."),
				Function("shift_right", "shift_right(x, n)", "x with its bits moved n places down, dropping the lowest: shift_right(256, 4) is 16."),
				Function("has_bit", "has_bit(x, n)", "Whether bit n of x is on, for flags. Bits count from 0: bit 0 is worth 1, bit 3 is worth 8. if has_bit(flags, 3) then"),
				Function("with_bit", "with_bit(x, n)", "x with bit n on (bits count from 0): set flags to with_bit(flags, 3)."),
				Function("without_bit", "without_bit(x, n)", "x with bit n off (bits count from 0): set flags to without_bit(flags, 3)."),
				Function("flip_bit", "flip_bit(x, n)", "x with bit n switched, on to off or off to on (bits count from 0)."),
				Function("to_data", "to_data(value)", "The value as plain data that save_data takes: objects made from kinds, grids, queues and sets become maps marked with \"kind of\". Use it to save an object: save_data(\"ship\", to_data(ship))."),
				Function("from_data", "from_data(data)", "Turns what to_data made back into objects of their kinds (and grids, queues and sets): set ship to from_data(load_data(\"ship\")). Fields get their starting values, then the saved ones; setup doesn't run."),
				Function("grid", "grid(width, height, fill)", "A board of width by height spots, each holding fill (nothing when left out): set board to grid(8, 8, \"empty\"). Spots count from (1, 1) at the top left; read and change them with board.at(x, y) and board.put(x, y, value)."),
				Function("queue", "queue()", "An empty queue: first in, first out. turns.add(\"Ana\") puts a value at the back and turns.next() takes the one at the front."),
				Function("priority_queue", "priority_queue()", "An empty priority queue: open.add(item, priority), and open.next() takes the item with the lowest priority first (equal priorities in the order added). For highest first, add with the priority negated."),
				Function("set_of", "set_of(list)", "A set of the list's values, each kept once and matched the way 'is' matches: set_of([[1, 1], [2, 1]]). set_of() makes an empty one. Lists and maps go in as copies."),
				Function("count_bits", "count_bits(x)", "How many bits of x are on, like how many flags are set: count_bits(7) is 3."),
				Function("format_number", "format_number(x, decimals)", "x as text with its thousands grouped and that many decimals, for scores and money: format_number(1250.5, 2) is \"1,250.50\"."),
				Function("move_toward", "move_toward(from, to, step)", "from moved toward to by at most step, never past it (numbers or vectors): call it every frame for steady movement that stops on the target."),
				Function("inverse_lerp", "inverse_lerp(a, b, value)", "Where value sits between a and b: 0 at a, 1 at b. lerp backwards."),
				Function("remap", "remap(value, from_low, from_high, to_low, to_high)", "value moved from one range to another: remap(5, 0, 10, 0, 100) is 50."),
				Function("smoothstep", "smoothstep(a, b, x)", "0 before a, 1 after b, and a smooth S-curve between, for easing in and out."),
				Function("wrap", "wrap(value, low, high)", "value kept between low and high by going around, like an angle: wrap(370, 0, 360) is 10. high itself wraps to low."),
				Function("snapped", "snapped(value, step)", "The nearest multiple of step, for grids: snapped(17, 5) is 15."),
				Function("random_seed", "random_seed(number)", "Makes random numbers repeat the same way for the same seed, for levels made from a seed."),
				Function("range", "range(from, to, step)", "A list of the numbers from from to to, both included, like for i from 1 to 5: range(1, 5) is [1, 2, 3, 4, 5]. Counts down when to is smaller."),
				Function("zip", "zip(first, second)", "The items of two lists paired by position: zip([\"a\", \"b\"], [1, 2]) is [[\"a\", 1], [\"b\", 2]]."),
				Function("to_json", "to_json(value)", "The value as JSON text (nothing, true/false, numbers, text, lists and maps with text keys)."),
				Function("from_json", "from_json(text)", "The value JSON text describes, made of nothing, true/false, numbers, text, lists and maps."),
				Function("format_time", "format_time(seconds)", "Seconds as a clock, for timers: format_time(65) is \"1:05\", format_time(3723) is \"1:02:03\"."),
				Function("sqrt", "sqrt(x)", "The square root of x."),
				Function("sin", "sin(radians)", "The sine of an angle in radians (use radians(degrees) to convert)."),
				Function("cos", "cos(radians)", "The cosine of an angle in radians (use radians(degrees) to convert)."),
				Function("tan", "tan(radians)", "The tangent of an angle in radians (use radians(degrees) to convert)."),
				Function("asin", "asin(x)", "The angle in radians whose sine is x."),
				Function("acos", "acos(x)", "The angle in radians whose cosine is x."),
				Function("atan", "atan(x)", "The angle in radians whose tangent is x."),
				Function("atan2", "atan2(y, x)", "The angle in radians of the point (x, y), from -pi to pi."),
				Function("exp", "exp(x)", "e raised to the power x."),
				Function("log", "log(x, base)", "The logarithm of x: natural without a base, or in the base given."),
				Function("sign", "sign(x)", "-1, 0 or 1, depending on whether x is below, at or above zero."),
				Function("min", "min(values...)", "The smallest of the numbers, or of the numbers in a list."),
				Function("max", "max(values...)", "The largest of the numbers, or of the numbers in a list."),
				Function("clamp", "clamp(x, low, high)", "x kept between low and high."),
				Function("lerp", "lerp(a, b, t)", "The value t of the way from a to b: lerp(0, 10, 0.5) is 5."),
				Function("radians", "radians(degrees)", "Converts degrees to radians."),
				Function("degrees", "degrees(radians)", "Converts radians to degrees."),
				Function("pi", "pi", "The number pi, about 3.14159."),
				Function("infinity", "infinity", "A number larger than every other number."),
				Function("random", "random(), random(n), random(a, b)", "A random number: from 0 to 1, a whole number from 1 to n, or from a to b."),
				Function("real_time", "real_time()", "Seconds since the start of 1970 (UTC) by the computer's clock, with fractions. Unlike time(), it keeps counting while the game is paused or closed: for daily rewards, streaks and save stamps."),
				Function("date", "date() or date(moment)", "The local date and time, now or at a moment from real_time(), as a map: year, month (1 to 12), day, hour, minute, second, weekday (\"Monday\"), weekday_number (1 = Monday to 7), month_name and day_of_year."),
				Function("utc_date", "utc_date() or utc_date(moment)", "Like date(), in UTC instead of the computer's time zone, so it gives the same answer everywhere."),
				Function("format_date", "format_date(moment, pattern)", "A moment from real_time() as text in local time: \"2026-11-22 02:00\" by default, or by a pattern of YYYY, MM, DD, hh, mm, ss, Month, Mon, Weekday and Wkd, like format_date(saved_at, \"Weekday, Month DD\")."),
				Function("days_between", "days_between(from, to)", "Whole calendar days from one moment to another in local time: 1 from 11 PM to 1 AM the next day, so a daily reward knows a new day began. Negative when to is earlier."),
				Function("random_chance", "random_chance(chance)", "True with that chance, from 0 (never) to 1 (always): if random_chance(0.25) then drop a coin."),
				Function("random_direction", "random_direction()", "A random direction of length 1, any way round with the same chance."),
				Function("random_point_in_circle", "random_point_in_circle(radius)", "A random point on the ground (y is 0) within radius of (0, 0, 0), every spot with the same chance. Add it to a position to spawn around it."),
				Function("noise", "noise(x), noise(x, y), noise(x, y, z) or noise(position)", "Smooth noise from -1 to 1 that changes gently as the position moves, for terrain, wobble and camera shake. The same position always gives the same value."),
				Function("ease", "ease(t, style)", "t from 0 to 1 bent into a curve, for smooth animation: ease(t, \"out\"). Styles: \"linear\", \"in\", \"out\", \"in out\", \"sine in\", \"sine out\", \"sine in out\", \"back in\", \"back out\", \"bounce out\", \"elastic out\"."),
				Function("color", "color(r, g, b, a) or color(\"#ff8800\")", "A color as the [r, g, b, a] list engine colors take, from 0 to 1 each (alpha is 1 when left out), or from hex text like \"#ff8800\" or \"#ff880080\"."),
				Function("hsv", "hsv(hue, saturation, value, alpha)", "A color from hue, saturation and value, each from 0 to 1, as an [r, g, b, a] list. The hue goes round the color wheel: 0 red, 1/3 green, 2/3 blue."),
				Function("time", "time()", "Seconds since the game started."),
				Function("frame", "frame()", "Frames since the game started."),
				Function("vector", "vector(x, y, z)", "A position or direction with x, y and z (z is 0 when left out)."),
				Function("distance", "distance(a, b)", "How far apart two vectors are."),

				// Built-in phrases
				Phrase("say (message)", "Shows a value on its own line."),
				Phrase("random number from (low) to (high)", "A random whole number from low to high."),
				Phrase("random item from (items)", "A random item of a list."),
				Phrase("distance from (a) to (b)", "How far apart two vectors are."),

				// Text
				Property("text", "length", "text.length", "How many characters the text has (also size and count)."),
				Method("text", "upper", "text.upper()", "The text in capital letters."),
				Method("text", "lower", "text.lower()", "The text in small letters."),
				Method("text", "trim", "text.trim()", "The text without spaces at the start and end."),
				Method("text", "split", "text.split(separator)", "A list of the parts between separators (spaces when left out)."),
				Method("text", "contains", "text.contains(part)", "True when the text holds the part."),
				Method("text", "starts_with", "text.starts_with(part)", "True when the text begins with the part."),
				Method("text", "ends_with", "text.ends_with(part)", "True when the text ends with the part."),
				Method("text", "find", "text.find(part)", "The position where the part starts, or nothing."),
				Method("text", "replace", "text.replace(old, new)", "The text with every old part replaced by new."),
				Method("text", "slice", "text.slice(start, end)", "The characters from start to end (to the end when left out)."),
				Method("text", "repeat", "text.repeat(n)", "The text n times in a row."),
				Method("text", "reverse", "text.reverse()", "The text backwards, letter by letter. As a sentence, reverse name changes the variable."),
				Method("text", "pad_start", "text.pad_start(width, fill)", "The text made at least width letters long by adding fill (a space if left out) in front: \"7\".pad_start(3, \"0\") is \"007\"."),
				Method("text", "pad_end", "text.pad_end(width, fill)", "The text made at least width letters long by adding fill (a space if left out) at the end."),
				Method("text", "characters", "text.characters()", "A list of the text's characters."),
				Method("text", "is_number", "text.is_number()", "True when the text is a number, like \"3.5\"."),
				Method("text", "is_empty", "text.is_empty()", "True when the text has no characters."),
				Method("text", "capitalize", "text.capitalize()", "The text with its first letter in capitals (a to z only): \"sword of fire\".capitalize() is \"Sword of fire\"."),
				Method("text", "title", "text.title()", "The text with the first letter of each word in capitals (a to z only): \"sword of fire\".title() is \"Sword Of Fire\"."),
				Method("text", "count", "text.count(part)", "How many times part is in the text, without overlapping: \"banana\".count(\"an\") is 2."),
				Method("text", "matches", "text.matches(pattern)", "True when the whole text fits the pattern (1.9.0). Plain text in a pattern matches itself, and pieces go in < >: <number>, <whole number>, <digits>, <word>, <letters>, <space>, <any>, <one of red, green or blue>, <maybe s>, and << for a plain <. \"coins\".matches(\"coin<maybe s>\") is true."),
				Method("text", "parts", "text.parts(pattern)", "When the whole text fits the pattern, a map of its named pieces, otherwise nothing (1.9.0). Name a piece with as: \"gold=120\".parts(\"<word as key>=<number as value>\") is {\"key\": \"gold\", \"value\": 120}. <number> and <whole number> give numbers; the other pieces give text."),
				Method("text", "find_pattern", "text.find_pattern(pattern)", "Where the first fit of the pattern starts, counting letters from 1 like find, or nothing (1.9.0): \"hp 12\".find_pattern(\"<number>\") is 4."),
				Method("text", "find_all", "text.find_all(pattern)", "A list of every piece of the text that fits the pattern, left to right and never overlapping (1.9.0): \"hp 12, mp 5\".find_all(\"<number>\") is [\"12\", \"5\"]."),
				Method("text", "replace_pattern", "text.replace_pattern(pattern, with)", "The text with every fit of the pattern replaced (1.9.0). In with, <name> puts that named piece back and any other <...> stays as typed: \"10 gold\".replace_pattern(\"<number as n> gold\", \"<n> coins\") is \"10 coins\". with can also be a function that gets the map of named pieces and gives the new text."),
				Method("text", "split_pattern", "text.split_pattern(pattern)", "Like split, cutting the text wherever the pattern fits (1.9.0): \"a, b,c\".split_pattern(\",<maybe  >\") is [\"a\", \"b\", \"c\"]."),

				// Lists
				Property("list", "length", "list.length", "How many items the list has (also size and count)."),
				Property("list", "first", "list.first", "The first item, or nothing when the list is empty."),
				Property("list", "last", "list.last", "The last item, or nothing when the list is empty."),
				Method("list", "add", "list.add(item)", "Puts the item at the end of the list."),
				Method("list", "insert", "list.insert(position, item)", "Puts the item at a position, moving later items back."),
				Method("list", "remove", "list.remove(item)", "Removes the first equal item; true when one was found."),
				Method("list", "remove_at", "list.remove_at(position)", "Removes the item at a position and gives it back."),
				Method("list", "pop", "list.pop()", "Removes the last item and gives it back."),
				Method("list", "clear", "list.clear()", "Removes every item."),
				Method("list", "contains", "list.contains(item)", "True when the list holds an equal item."),
				Method("list", "index_of", "list.index_of(item)", "The position of the first equal item, or nothing."),
				Method("list", "is_empty", "list.is_empty()", "True when the list has no items."),
				Method("list", "copy", "list.copy()", "A separate copy of the list."),
				Method("list", "reverse", "list.reverse(), or: reverse list", "Turns the list around, last item first."),
				Method("list", "shuffle", "list.shuffle(), or: shuffle list", "Puts the items in a random order."),
				Method("list", "pick", "list.pick()", "A random item."),
				Method("list", "sort", "list.sort(), or: sort list", "Sorts the list from smallest to largest."),
				Method("list", "sort_by", "list.sort_by(function), or: sort list by field, sort list by function(x) ... end", "Sorts the list by what the function gives back for each item (or by each item's field)."),
				Method("list", "join", "list.join(separator)", "The items as one text, with the separator between them (\", \" when left out)."),
				Method("list", "slice", "list.slice(start, end)", "A new list of the items from start to end."),
				Method("list", "sum", "list.sum()", "All the numbers added together."),
				Method("list", "average", "list.average()", "The numbers' average, or nothing for an empty list."),
				Method("list", "min", "list.min()", "The smallest number, or nothing for an empty list."),
				Method("list", "max", "list.max()", "The largest number, or nothing for an empty list."),
				Method("list", "count", "list.count(function or value)", "How many items the function gives back true for, or how many items equal the value."),
				Method("list", "remove_where", "list.remove_where(function)", "Removes every item the function gives back true for, and gives back how many went."),
				Method("list", "any", "list.any(function)", "True when the function gives back true for at least one item."),
				Method("list", "all", "list.all(function)", "True when the function gives back true for every item (and for an empty list)."),
				Method("list", "map", "list.map(function)", "A new list of what the function gives back for each item."),
				Method("list", "filter", "list.filter(function)", "A new list of the items for which the function gives back true."),
				Method("list", "find", "list.find(function)", "The first item for which the function gives back true, or nothing."),
				Method("list", "each", "list.each(function)", "Calls the function with every item."),
				Method("list", "unique", "list.unique()", "A new list with each item once, where it first comes: [3, 1, 3, 2].unique() is [3, 1, 2]."),
				Method("list", "flatten", "list.flatten()", "A new list with the items of the lists inside, one level deep: [[1, 2], [3], 4].flatten() is [1, 2, 3, 4]."),
				Method("list", "chunk", "list.chunk(size)", "The list cut into lists of size items (the last may be shorter): [1, 2, 3, 4, 5].chunk(2) is [[1, 2], [3, 4], [5]]."),
				Method("list", "max_by", "list.max_by(function)", "The item for which the function gives the biggest number (the first on a tie), or nothing for an empty list."),
				Method("list", "min_by", "list.min_by(function)", "The item for which the function gives the smallest number (the first on a tie), or nothing for an empty list: enemies.min_by(function(e) return e.position.distance_to(my position) end)."),

				// Maps
				Property("map", "length", "map.length", "How many keys the map has (also size and count)."),
				Method("map", "keys", "map.keys()", "A list of the keys, in the order they were added."),
				Method("map", "values", "map.values()", "A list of the values, in the order they were added."),
				Method("map", "has", "map.has(key)", "True when the map has the key."),
				Method("map", "get", "map.get(key, default)", "The value for the key, or the default (nothing when left out)."),
				Method("map", "remove", "map.remove(key)", "Removes the key; true when it was there."),
				Method("map", "merge", "map.merge(other)", "Copies every entry of other into this map, replacing values with the same keys, and gives back this map."),
				Method("map", "clear", "map.clear()", "Removes every key."),
				Method("map", "copy", "map.copy()", "A separate copy of the map."),
				Method("map", "is_empty", "map.is_empty()", "True when the map has no keys."),

				// Vectors
				Property("vector", "x", "vector.x", "The x part (left and right)."),
				Property("vector", "y", "vector.y", "The y part (up and down)."),
				Property("vector", "z", "vector.z", "The z part (forward and back)."),
				Property("vector", "length", "vector.length", "How long the vector is."),
				Method("vector", "normalized", "vector.normalized()", "The same direction with a length of 1."),
				Method("vector", "dot", "vector.dot(other)", "The dot product: how much two directions point the same way."),
				Method("vector", "cross", "vector.cross(other)", "A vector at right angles to both."),
				Method("vector", "distance_to", "vector.distance_to(other)", "How far it is to the other vector."),
				Method("vector", "lerp", "vector.lerp(other, t)", "The point t of the way to the other vector."),
				Method("vector", "copy", "vector.copy()", "A separate copy of the vector."),
				Method("vector", "angle_to", "vector.angle_to(other)", "The angle between two directions, in degrees from 0 to 180: forward.angle_to(vector(1, 0, 0)) is 90."),
				Method("vector", "signed_angle_to", "vector.signed_angle_to(other, axis)", "The angle to another direction in degrees, from -180 to 180: positive when it is to the left, seen from above (or around the axis, when given)."),
				Method("vector", "rotated", "vector.rotated(degrees, axis)", "The vector turned by that many degrees around the up axis (or the axis, when given), with its length kept. Positive turns left: vector(0, 0, -1).rotated(90) is (-1, 0, 0)."),
				Method("vector", "turned_toward", "vector.turned_toward(target, degrees)", "The vector turned toward the target direction by at most that many degrees, with its length kept, so it never overshoots: for turrets and smooth turning."),
				Method("vector", "heading", "vector.heading()", "Which way the vector points on the ground, in degrees from -180 to 180, as the y of an entity's rotation: set my rotation to vector(0, aim.heading(), 0) faces aim."),
				Method("vector", "project_onto", "vector.project_onto(other)", "The part of the vector that goes along the other one."),
				Method("vector", "bounce_off", "vector.bounce_off(normal)", "The vector bounced off a surface with that normal, like a ball off a wall: velocity.bounce_off(hit.normal)."),
				Method("vector", "slide_along", "vector.slide_along(normal)", "The vector with the part going into the surface taken out, for sliding along walls: velocity.slide_along(hit.normal)."),
				Property("task", "running", "task.running", "Yes until the task has ended: set p to start patrol(), then if p.running then ... end."),
				Property("task", "done", "task.done", "Yes once the task has ended in any way (returned, failed or cancelled), so 'wait until p.done' never waits forever."),
				Property("task", "failed", "task.failed", "Yes when an error ended the task; task.problem says what went wrong."),
				Property("task", "cancelled", "task.cancelled", "Yes when task.cancel() stopped it."),
				Property("task", "result", "task.result", "What the task's function returned, or nothing until it has."),
				Property("task", "problem", "task.problem", "The message of the error that ended the task, like 'catch problem' gets; nothing otherwise."),
				Method("task", "cancel", "task.cancel()", "Stops the task where it is: its waits end and it never runs again. A task that has ended stays as it is."),
				Method("worker", "stop", "planner.stop()", "Ends the worker: it stops at its next instruction, and the messages it hasn't handled and the replies not yet heard are dropped. Telling it more is an error."),

				// Grids
				Property("grid", "width", "grid.width", "How many spots wide the grid is."),
				Property("grid", "height", "grid.height", "How many spots tall the grid is."),
				Method("grid", "at", "grid.at(x, y)", "The value at a spot: board.at(3, 4), or board.at(spot) for a spot list like [3, 4]. A spot off the grid is an error; check first with inside."),
				Method("grid", "put", "grid.put(x, y, value)", "Changes the value at a spot and gives back the grid: board.put(3, 4, \"rook\"), or board.put(spot, \"rook\")."),
				Method("grid", "inside", "grid.inside(x, y)", "True when (x, y) is a spot on the grid, so a script can check before stepping off an edge."),
				Method("grid", "neighbors", "grid.neighbors(x, y, corners)", "A list of the [x, y] spots beside one: the 4 above, left, right and below, or the 8 with corners when corners is true. Spots off the grid are left out."),
				Method("grid", "find", "grid.find(value)", "The first [x, y] spot holding the value, reading row by row from the top left, or nothing."),
				Method("grid", "count", "grid.count(value)", "How many spots hold the value."),
				Method("grid", "fill", "grid.fill(value)", "Puts the value in every spot and gives back the grid."),
				Method("grid", "positions", "grid.positions()", "Every spot as an [x, y] list, row by row from the top left: for each spot in board.positions()."),
				Method("grid", "rows", "grid.rows()", "The grid as a list of rows, the top row first; each row is a list of its values."),
				Method("grid", "copy", "grid.copy()", "A separate copy of the grid."),

				// Queues
				Property("queue", "length", "queue.length", "How many values are waiting (also size and count)."),
				Method("queue", "add", "queue.add(value)", "Puts the value at the back and gives back the queue."),
				Method("queue", "next", "queue.next()", "Takes the value at the front out and gives it back. An empty queue is an error; check first with is_empty."),
				Method("queue", "peek", "queue.peek()", "The value at the front, without taking it out, or nothing when the queue is empty."),
				Method("queue", "count", "queue.count()", "How many values are waiting."),
				Method("queue", "is_empty", "queue.is_empty()", "True when nothing is waiting."),
				Method("queue", "clear", "queue.clear()", "Takes everything out and gives back the queue."),
				Method("queue", "copy", "queue.copy()", "A separate copy of the queue."),

				// Priority queues
				Property("priority queue", "length", "priority_queue.length", "How many items are waiting (also size and count)."),
				Method("priority queue", "add", "priority_queue.add(item, priority)", "Puts the item in with its priority, a number, and gives back the queue. The lowest priority comes out first."),
				Method("priority queue", "next", "priority_queue.next()", "Takes the item with the lowest priority out and gives it back; of equal priorities, the one added first. An empty queue is an error; check first with is_empty."),
				Method("priority queue", "peek", "priority_queue.peek()", "The item next() would give, without taking it out, or nothing when the queue is empty."),
				Method("priority queue", "count", "priority_queue.count()", "How many items are waiting."),
				Method("priority queue", "is_empty", "priority_queue.is_empty()", "True when nothing is waiting."),
				Method("priority queue", "clear", "priority_queue.clear()", "Takes everything out and gives back the queue."),
				Method("priority queue", "copy", "priority_queue.copy()", "A separate copy of the queue."),

				// Sets
				Property("set", "length", "set.length", "How many values the set has (also size and count)."),
				Method("set", "add", "set.add(value)", "Adds the value unless an equal one is there already, and gives back the set. A list or map goes in as a copy."),
				Method("set", "remove", "set.remove(value)", "Removes the value; true when it was there."),
				Method("set", "contains", "set.contains(value)", "True when the set has the value, like: value is in set."),
				Method("set", "count", "set.count()", "How many values the set has."),
				Method("set", "is_empty", "set.is_empty()", "True when the set has no values."),
				Method("set", "clear", "set.clear()", "Removes every value and gives back the set."),
				Method("set", "to_list", "set.to_list()", "A list of the values, in the order they were added."),
				Method("set", "union", "set.union(other)", "A new set of the values in either set."),
				Method("set", "intersection", "set.intersection(other)", "A new set of the values in both sets."),
				Method("set", "difference", "set.difference(other)", "A new set of the values in this set but not in the other."),
				Method("set", "copy", "set.copy()", "A separate copy of the set."),
			};
		}

		const HelpEntry* Find(Kind kind, const std::string& owner, const std::string& name)
		{
			const std::vector<HelpEntry>& help = GetLanguageHelp();
			auto it = std::find_if(help.begin(), help.end(), [&](const HelpEntry& entry)
			{
				return entry.EntryKind == kind && entry.Owner == owner && entry.Name == name;
			});
			return it == help.end() ? nullptr : &*it;
		}

	}

	const std::vector<HelpEntry>& GetLanguageHelp()
	{
		static const std::vector<HelpEntry> s_Help = BuildHelp();
		return s_Help;
	}

	const HelpEntry* FindKeywordHelp(const std::string& word)
	{
		return Find(Kind::Keyword, "", word);
	}

	const HelpEntry* FindFunctionHelp(const std::string& name)
	{
		if (const HelpEntry* function = Find(Kind::Function, "", name))
			return function;
		return Find(Kind::Phrase, "", name);
	}

	const HelpEntry* FindMethodHelp(const std::string& owner, const std::string& name)
	{
		return Find(Kind::Method, owner, name);
	}

}
