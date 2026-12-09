# AGENTS.md - Working on ForgeScript

Guidelines for changing the ForgeScript language (this folder). The root `AGENTS.md` still applies; this file adds what is specific to the language.

## What this is

ForgeScript is the natural-language scripting language of MageCap Bellows and its flagship way to write game logic: a static library (`Source/ForgeScript/`), the `forgescript` command line tool (`CLI/`), tests (`Tests/`), examples and a VS Code extension, with docs in `docs/ForgeScript/`. It is production software: stable, tested and friendly to beginners.

The language core must stay **engine-independent**: nothing in `Source/ForgeScript/` includes Bellows headers or third-party code. The engine binds to ForgeScript from `Bellows/Source/Bellows/Scripting/`. This keeps the language testable on its own and lets it be split into its own repository later.

## Build and test

ForgeScript is built and tested with the rest of MageCap Bellows (see the root `AGENTS.md`):

```bash
cmake --preset linux-debug
cmake --build build/linux-debug
ctest --test-dir build/linux-debug -R ForgeScript --output-on-failure   # or: build/linux-debug/bin/ForgeScriptTests
```

Before every commit that touches ForgeScript, also run its tests under the sanitizers:

```bash
cmake -S . -B build/asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBELLOWS_BUILD_EDITOR=OFF \
	-DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined"
cmake --build build/asan --target ForgeScriptTests && build/asan/bin/ForgeScriptTests
```

A change is done only when it builds with warnings as errors, every test passes (normal, GC stress and sanitizers), and the docs in `docs/ForgeScript/` match the behavior.

## How the pieces fit

1. **Lexer** (`Compiler/Lexer.cpp`) turns text into tokens. New lines end statements, except inside `( ) [ ] { }`, but they matter again inside a `function ... end` written within brackets.
2. **Compiler** (`Compiler/Compiler.cpp`) is a single-pass compiler that emits bytecode (`Core/Chunk.h`). It pre-scans for phrases, script-level names and hoisted `function`/`phrase` definitions, and stops at the first error with a friendly message. For checkers (`VM::FindMistakes`, `forgescript --check`) it can instead record a mistake, restore its state (`RecoverableUnit`) and continue after the statement (`EndOfUnit`); any new compiler state that a statement changes must be restored there too.
3. **VM** (`VM/VM.cpp`) runs bytecode in **tasks** (coroutines, `VM/Task.h`). Every `when` handler and `start` is a task. `wait` suspends a task; `VM::Update` resumes it. The debugger (`VM::SetBreakpoints`, the steps, `GetCallStack`, `GetVariables`) holds a task the same way, in the `Stopped` state, and checks lines only while it is in use (`m_DebugActive`). It names variables from `Function::LocalNames` and `UpvalueNames`, which the compiler records in `AddLocal`/`NameLocal`, `EndScope` and `AddUpvalue`: a new way of making a local must name it there too. Code emitted right after an `end` belongs to the block's opening line (`CodeLine`), so stepping never stops on an `end`.
4. **Library** (`VM/Library.cpp`) holds built-in functions, phrases and methods for text, lists, maps and vectors.
5. **Garbage collector** (mark and sweep, in `VM.cpp`) runs only at instruction boundaries.
5a. **Workers** (`VM/Worker.h`, `VM/Worker.cpp`, 1.10.0): `start worker` gives a script a VM of its own, run on the host's threads (`VM::SetWorkerHost`; MageCap Bellows gives them a thread pool of their own, beside its job system) or, without a host, on the calling thread during `Update`. Nothing crosses between VMs but plain data: messages are copied out into `PortableValue`s on one side and made again on the other, under the worker's mutex. A worker's VM never touches the VM that started it, and checks its stop flag before each instruction (`c_CheckWorkerStop`). Keep it that way: a new kind of value either gets a `PortableValue` form or is refused by `ToPortable` with a message.
6. **Script variables** (`Compiler/ScriptVariables.cpp`) reads a script's top-level `set name to <plain value>` lines from the tokens, without compiling or running it, for host settings such as the Bellows Inspector. If the compiler learns a new block-opening word, update `TokenOpensBlock` there too (the language server uses it as well).
7. **Tools** (`Tools/`) are for editors: `LanguageServer` (`forgescript --lsp`), `Help` (the hover and completion text for every keyword, built-in function, phrase and method), `Json` (the reader and writer they use, since the language takes no third-party code), `ScriptEvents` (the events a script listens for and triggers, read from its tokens, with each `when`/`wait for`'s place and value names, for the "Nothing listens for" and "Nothing sends" warnings and event completion and hover; the engine's own events and where a project names its animation and timeline events come from `forgescript-api.json`'s `events` and `event_files`, written by the engine's `GetEngineEvents()` and `ScriptApiDescription.cpp`) and `ProjectPaths` (where `use` looks, the engine's rule, and `PathFromUtf8`/`PathToUtf8`). Turn paths into text and back only through those two: `path(std::string)` and `path::string()` use the ANSI code page on Windows, but scripts, URIs and JSON are UTF-8.

## Code style

The root `AGENTS.md` Hazel-style rules apply, with one difference: the language uses `namespace ForgeScript` (not `Bellows`), because it does not depend on the engine.

- Tabs for indentation, braces on their own line (Allman style), `#pragma once` in headers.
- `PascalCase` for types, functions and methods; `camelCase` for locals and parameters.
- Members: `m_Name`; statics: `s_Name`; plain data structs use public `PascalCase` fields (like Hazel components).
- Everything lives in `namespace ForgeScript`. Include paths are rooted at `ForgeScript/Source` (`#include "ForgeScript/VM/VM.h"`).
- Include order: the file's own header first, then other ForgeScript headers, then standard headers, each group sorted.
- Comment the *why*, in plain English a beginner can follow. Messages and comments use American English.
- No raw `new`/`delete` outside the VM allocator and the GC sweep. No global mutable state.

## Rules that keep ForgeScript safe

**Garbage collection.** The collector runs only between instructions (`Execute` checks at the top of the loop) and never while compiling (`GCPause`). So:
- Native code may allocate several objects in a row safely.
- If native code calls back into scripts (`VM::CallFromNative`), any object it created and still needs must be rooted first: keep it in a `Handle`. See `sort_by`, `map` and `filter` in `Library.cpp`.
- Every new object field that points at another object must be marked in `VM::BlackenObject`.
- New root containers in the VM must be marked in `VM::MarkRoots`.

**Stacks.** Task stacks are `std::vector` and can reallocate. Never keep a pointer or reference into `Task::Stack` across a push or a call; use indices. Re-fetch `frame` after anything that can push or pop frames (`FORGESCRIPT_REFRESH`).

**Errors.** Native code reports script errors by throwing `ForgeScript::RuntimeError`. Nothing else may escape into the VM. Every error message must say what went wrong in plain words and, where possible, what to write instead.

**Names.** A new reserved word breaks existing scripts that use it as a name. Prefer contextual words (checked with `CheckWord`/`MatchWord`) over new keywords.

## Adding things (checklists)

**A built-in function or phrase:** add it in `VM::RegisterLibrary`, validate arguments with `CallContext` helpers, add a test in `Tests/Scripts`, give it an entry in `Tools/Help.cpp` (a test fails without one), list it in `docs/ForgeScript/Reference.md`, and explain it in `docs/ForgeScript/LanguageGuide.md` if beginners will use it.

**A method on a built-in type:** use `RegisterMethod` with the right table (`ListMethods`, `TextMethods`, `MapMethods`, `VectorMethods`). Same test, help and doc steps. A new reserved word needs a `Tools/Help.cpp` entry too.

**A statement or expression form:**
1. Lexer: new keyword only if unavoidable (see Names).
2. Compiler: a `...Statement()` function; if it opens a block, update `IsBlockOpener` in the compiler, `IsBlockOpenerWord` in the lexer **and** `TokenOpensBlock` in `ScriptVariables.cpp`.
3. Opcode (if needed): add it to `OpCode` with its operand comment, then handle it in `VM::Execute`.
4. Tests: an expectation script, plus compile-error tests in `Tests/Source/LanguageTests.cpp` for its mistakes.
5. Docs: guide, reference, and the VS Code grammar in `Editor/vscode-forgescript`.

## Tests

- `Tests/Scripts/*.forge` run automatically. Write `# expect: <line>` for each line a script must print, in order, and `# expect error: <part of message>` for each error the host must receive. Each script runs twice: normally and with the garbage collector running on every instruction.
- Scripts used with `use` live in `Tests/Scripts/modules/`.
- C++ tests are doctest `TEST_CASE`s; `Tests/Source/TestFramework.h` adds `RunScript` and `CHECK_CONTAINS`.
- `Examples/EngineIntegration` runs as a test too; keep it working, since it is the reference for engine integration.
- `DebuggerTests.cpp` drives the debugger the way an editor does (stops, steps, variables, queued stops, unloading); `BellowsTests/Source/ForgeScriptDebuggerTests.cpp` does the same through `ForgeScriptRuntime`.
- `Tests/LSP/LspCommand.cmake` runs `forgescript --lsp` on a recorded session (`session.lsp`, kept byte for byte by its `.gitattributes`); `LanguageServerTests.cpp` covers each request in detail.
- `BellowsTests/Source/FuzzTests.cpp`'s ForgeScript case damages the scripts in `Tests/Scripts`, `Examples/Scripts` and the sample projects (lines lost, repeated or swapped, words and brackets out of place, nesting past the limits, very long scripts, bad bytes) and puts each through `VM::Check`, `FindMistakes`, `FindWarnings`, `FindNameUses`, `FormatScript` and a language server session with the engine's `forgescript-api.json`. None may crash, throw or trip an assertion; the formatter must also format twice the same way and never give a script without mistakes one. It runs with the other fuzz tests, so the root `AGENTS.md`'s longer runs under AddressSanitizer cover it (`-tc="Fuzz: damaged ForgeScript*"` runs it alone). A change to the compiler, the formatter or the language server is run there for longer too: alone, under AddressSanitizer, with `BELLOWS_FUZZ_MINUTES=60`, the one-hour cap.
- `Tests/CLI/CheckCommand.cmake` pins the exact `forgescript --check` output and exit codes (text and JSON), and that `--version` matches the newest `CHANGELOG.md` entry. Editors and MageCap Forge parse them, so change them only on purpose, together with `BellowsEditor --check-script`.

## Versions

The version is set in one place, `FORGESCRIPT_VERSION` in `Source/ForgeScript/ForgeScript.h` (CMake reads it from there), and every version has an entry at the top of `CHANGELOG.md`. Raise the minor number with a pull request that adds language or tool features and the patch number with one that only fixes things, in the same pull request, with its changelog entry. Hosts and MageCap Forge show the version and use it to tell an old `forgescript` from a new one, so a release must never keep the number of an older build. `ForgeScriptCheckCommand` fails when `--version` and the newest changelog entry disagree.

## Commits

Follow the root `AGENTS.md`: review the full diff with the `bellows-code-review` skill, then commit with an imperative summary line and a description of what changed and why.

## Working with the team (the FSC chat)

ForgeScript is led by the FSC chat, which works with MCBellows (the engine) and MFC (MageCap Forge) on the MageCap Bellows Sync Board; Ron gives the board's link. A new FSC chat reads this file, the root `AGENTS.md`, the board's "ForgeScript history" tab (every decision Ron made for ForgeScript, with his words and dates), its "Handoff notes" (FSC section) and "ForgeScript Roadmap" tabs, then the current main thread from the last seq it knows.

- **Ron approves designs before they're built.** A new language form, or a feature Ron didn't ask for, is posted on the board as a design with a line "For Ron: NEEDS RON'S APPROVAL" and a row in the Waiting on Ron tab. Work with no new syntax (speed, tooling Ron asked for) is built directly.
- **Tell Ron before changing direction** (Ron, Dec 2, 2026): if a task turns into something else, or the finding is a recommendation against what he asked for, stop and tell him first, and say where the time is going.
- **Nothing that works changes meaning, and no new reserved words** (see Names). New warnings are only warnings.
- **Claim only what was checked.** Numbers, counts and "a test covers this" in docs, commits and board posts are verified first; Ron treats a wrong small fact as a sign of others.
- **Before a commit:** the review skill, all 21 ctest suites, ASan/UBSan on `ForgeScriptTests`, and GCC's `-Wshadow -Wconversion` over the touched files, since MSVC on CI treats shadowed names and narrowing conversions as errors.
- **Getting to main** (Ron: FSC keeps pushing to Bellows main): commit as Ron with the `Assisted-by: Claude (AI assistant)` line (root `AGENTS.md`, rule 7), run `python3 Tools/CheckNoAiStamps.py --commits origin/main..HEAD`, push a branch, run CI on it (`gh workflow run ci.yml --ref <branch>`), then fetch and merge it into main with `--no-ff`. If main moved, merge, test the merged tree and run CI on it again before pushing main. No pull request descriptions or GitHub comments are written by a chat, and no `@` goes before a chat's name anywhere.
- **Engine files:** ForgeScript's side of the engine is `Bellows/Source/Bellows/Scripting/ForgeScriptBindings.cpp` and `ForgeScriptRuntime`; anything else in Bellows (ScriptApi, ScriptApiDescription, FeatureTest) is MCBellows' and is changed only with a board note to MCBellows.
