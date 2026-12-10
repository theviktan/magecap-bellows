#pragma once

#include "ForgeScript/API/Native.h"
#include "ForgeScript/Compiler/Compiler.h"
#include "ForgeScript/Compiler/Phrase.h"
#include "ForgeScript/Core/Object.h"
#include "ForgeScript/Core/Value.h"
#include "ForgeScript/VM/StringTable.h"
#include "ForgeScript/VM/Task.h"
#include "ForgeScript/VM/Worker.h"

#include <chrono>
#include <functional>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ForgeScript {

	// One step of the way to an error: where a function was when it called the next one (or failed).
	struct StackFrame
	{
		std::string File;     // the script's name, as it was loaded
		int Line = 0;         // 0 when unknown
		std::string Function; // the function's name, or "" for code at the top of a script
		int Repeats = 1;      // a function calling itself shows once, with how many times in a row
	};

	// A runtime error that was not caught by the script, reported to the host.
	struct ScriptError
	{
		std::string Message;
		std::string File;
		int Line = 0;
		std::vector<std::string> Trace; // "in function hurt (enemy.forge line 12)", innermost first.
		std::vector<StackFrame> Frames; // The same way, as data for tools, innermost first.

		std::string ToString() const;
	};

	// Result of loading or running a script.
	struct LoadResult
	{
		Module* LoadedModule = nullptr;
		bool Success = false;
		std::string ErrorMessage;
		Value ReturnValue;
	};

	using PrintHandler = std::function<void(const std::string&)>;
	using ErrorHandler = std::function<void(const ScriptError&)>;
	// Given the text after "use", find the script. Return false if it does not exist.
	using ModuleLoader = std::function<bool(const std::string& path, std::string& outName, std::string& outSource)>;
	// Called by "trigger name with values". The default sends the event to the same script. A handler
	// may throw RuntimeError: it becomes an error on the 'trigger' line, which scripts can catch.
	using TriggerHandler = std::function<void(Module* source, const std::string& event, const std::vector<Value>& values)>;
	// Called after a watched script variable gets a different value (VM::WatchScriptVariables). It runs
	// in the middle of the script's instruction: queue what it starts (an event) instead of running
	// scripts from inside it.
	using ScriptVariableChangedHandler = std::function<void(Module* module, const std::string& name, const Value& now, const Value& before)>;
	// Called around every run of a task, so a host can time it (MageCap Bellows' profiler): with 'begin'
	// true just before the task runs, and false just after it finishes, fails, waits or stops. A task
	// that runs inside another (a 'trigger' inside a 'when' handler) begins and ends before the outer one
	// ends. 'owner' is the module the task belongs to and 'entry' the function it began with: its
	// handler, the function a 'start' or a timer called, or the module's top level. Both stay loaded for
	// the whole run, but may be gone when 'begin' is false, so read them only when it is true.
	using TaskRunHandler = std::function<void(bool begin, const Module* owner, const Function* entry)>;

	// ---------------------------------------------------------------- Debugger

	// Why the debugger stopped a task.
	enum class DebugStopReason
	{
		Breakpoint,
		Step,
		Pause
	};

	struct DebugStop
	{
		DebugStopReason Reason = DebugStopReason::Breakpoint;
		std::string File; // The name the script was loaded with, as in error messages.
		int Line = 0;
		// Set when a breakpoint's condition couldn't be worked out ("'nothing' has no 'hp'"): the task
		// stops there instead of going on, so a typo in a condition is never skipped silently.
		std::string Message;
	};

	// A breakpoint with more to it (VM::SetDetailedBreakpoints). With a Condition, the task stops only when it
	// is true there ("hp < 10"). With a LogMessage, the task never stops: the message is printed, with
	// {...} worked out as in text ("hp is {hp}"). Both are worked out like Evaluate: no calls.
	struct Breakpoint
	{
		int Line = 0;
		std::string Condition;
		std::string LogMessage;
	};

	// One function call on the stopped task's stack.
	struct DebugFrame
	{
		std::string Function; // Empty for a script's own top level.
		std::string File;
		int Line = 0;
		Module* Owner = nullptr; // For GetGlobals.
	};

	// A variable as the debugger shows it.
	struct DebugVariable
	{
		std::string Name;
		std::string Type; // As type() names it, or the kind's name.
		std::string Text; // As 'say' would print it, with text in quotes; long values are shortened.
	};

	// Called when a task stops. It must not wait for the user: note the stop, pause the game and return.
	// It may call Continue or a step, which take effect when it returns.
	using DebugHandler = std::function<void(const DebugStop&)>;

	class VM;

	// Keeps a value alive while C++ holds it. Values stored in C++ between frames must use a Handle,
	// otherwise the garbage collector may free them.
	class Handle
	{
	public:
		Handle() = default;
		Handle(VM& vm, Value value);
		~Handle();

		Handle(const Handle& other);
		Handle& operator=(const Handle& other);
		Handle(Handle&& other) noexcept;
		Handle& operator=(Handle&& other) noexcept;

		Value Get() const { return m_Value; }
		bool IsValid() const { return m_VM != nullptr; }
		void Reset();

	private:
		VM* m_VM = nullptr;
		Value m_Value;
	};

	// The most bytes one step may make of text: 'text * count', text.repeat(count), 'a + b' and
	// "{a}{b}" (100 MB), so a runaway loop gets a script error instead of using all the memory.
	constexpr size_t c_MaxTextBytes = 100'000'000;
	constexpr size_t c_MaxRepeatedTextBytes = c_MaxTextBytes;

	// One function's part of a profile (VM::StartProfile): the instructions executed in its own code
	// (not in the functions it calls, nor inside built-in functions) and how often it was called.
	// One line's share of a profile (ProfileEntry::Lines).
	struct ProfileLine
	{
		int Line = 0;
		uint64_t Instructions = 0;
		double Seconds = 0.0; // about: see ProfileEntry::Seconds
	};

	struct ProfileEntry
	{
		std::string Function; // "" for the code at the top of a script, "(a function value)" for function(x) ... end
		std::string File;
		int Line = 0;
		uint64_t Instructions = 0;
		uint64_t Calls = 0;
		// About how long its code ran, engine calls included, by the real clock: the time between samples
		// taken every 256 instructions goes to the code running at the sample. Instructions stay the exact
		// measure; time shows where engine calls (which count as one instruction) are slow.
		double Seconds = 0.0;
		std::vector<ProfileLine> Lines; // its lines that ran, busiest first (by instructions)
	};

	struct VMConfig
	{
		// Stop runaway recursion with a clear error instead of a crash.
		size_t MaxCallDepth = 512;
		// Limit for built-in functions calling back into scripts (sort_by, map, to_text ...), and for
		// 'trigger' inside 'when' handlers, which run inside the triggering line.
		size_t MaxNestedCalls = 64;
		// Garbage collection starts after this many bytes have been allocated.
		size_t InitialGCThreshold = 1024 * 1024;
		// Stop a single run after this many instructions without a wait (0 = unlimited).
		// Protects the game from frozen frames caused by "while true do ... end" without a wait.
		uint64_t InstructionLimit = 0;
		// Count every instruction executed, for GetInstructionsRun ('forgescript --benchmark'). Off by
		// default: counting costs a little time on every instruction.
		bool CountInstructions = false;
	};

	class VM
	{
	public:
		explicit VM(const VMConfig& config = VMConfig());
		~VM();

		VM(const VM&) = delete;
		VM& operator=(const VM&) = delete;

		// ---------------------------------------------------------- Host setup

		void SetPrintHandler(PrintHandler handler) { m_PrintHandler = std::move(handler); }
		void SetErrorHandler(ErrorHandler handler) { m_ErrorHandler = std::move(handler); }
		void SetModuleLoader(ModuleLoader loader) { m_ModuleLoader = std::move(loader); }
		void SetTriggerHandler(TriggerHandler handler) { m_TriggerHandler = std::move(handler); }
		// The threads worker scripts run on ('start worker'). Without one (or with nullptr), workers handle
		// their messages on the calling thread during Update. Set it before scripts start workers; the
		// host must outlive this VM's workers' work.
		void SetWorkerHost(WorkerHost* host) { m_WorkerHost = host; }
		// Names a worker can't use, with why (the engine's, in MageCap Bellows), so a worker that calls
		// one hears why instead of only that the name has no value. Copied into each worker started later.
		void SetWorkerUnavailableNames(std::vector<std::string> names, std::string reason);
		// Ends the workers a module started (all of them for nullptr): each stops at its next instruction,
		// and its messages and replies not yet handled are dropped. Unloading a module and destroying the
		// VM do this too.
		void StopWorkers(Module* module = nullptr);
		size_t GetWorkerCount() const { return m_Workers.size(); }
		// Whether a running worker still has messages to handle or replies to deliver: a host that runs
		// until scripts are done (forgescript, tests) keeps calling Update while this or GetTaskCount says so.
		bool HasWorkerWork() const;
		// For checkers: whether the worker script 'path' would start, as 'start worker' finds it. Its
		// mistakes, its waits and the names it can't use (those of SetWorkerUnavailableNames, and 'more')
		// come back in outProblem, naming the worker's file and line.
		bool CheckWorkerScript(const std::string& path, const std::vector<std::string>* more, std::string& outProblem);
		// The EventSource the compiler gives 'when planner says ...': a mark no entity name holds, then
		// the variable's name.
		static std::string SaysSource(const std::string& variable);
		// Script variables to report when they change: every write to them in the script ('set', 'add ...
		// to', 'take ... from', from its functions and handlers), from another script ('other.health = 5')
		// and from the host (SetGlobal). A write of the same value (==: numbers, text and vectors by
		// contents, lists and maps by identity) reports nothing, so changing what is inside a list doesn't
		// either. Hot reload (CarryOverVariables) and 'use' never report. Call it after the script's first
		// run, so its starting values aren't reported. Names replace the module's earlier ones; none stops.
		void WatchScriptVariables(Module* module, const std::vector<std::string>& names);
		void SetScriptVariableChangedHandler(ScriptVariableChangedHandler handler) { m_ScriptVariableChangedHandler = std::move(handler); }
		// No handler (the default) costs one check per run of a task.
		void SetTaskRunHandler(TaskRunHandler handler) { m_TaskRunHandler = std::move(handler); }

		// Makes a C++ function callable from every script:  random(1, 6)
		// With paramNames (1.9.0), calls can give its values by name: raycast(origin, down, ignore: self).
		// A value a call skipped reads as nothing, and CallContext::IsGiven tells it apart.
		void RegisterFunction(const std::string& name, int arity, NativeFn fn, std::vector<std::string> paramNames = {});
		// Makes a C++ phrase usable from every script:  RegisterPhrase("move (thing) toward (target) by (amount)", ...)
		// Returns false (and reports why through outError) if the pattern is not valid.
		// With yieldToCalls, the phrase's first word stays a plain name wherever a call or value could
		// follow it, as it was before the phrase existed: "show(value)" still calls the show function,
		// and only "show menu" is the phrase. For phrases whose first word may already be a name.
		bool RegisterPhrase(const std::string& pattern, NativeFn fn, std::string* outError = nullptr, bool yieldToCalls = false);
		bool PhraseYieldsToCalls(const std::string& firstWord) const { return m_YieldingPhraseWords.count(firstWord) > 0; }
		// Shares a value with every script, like "player" or "gravity".
		void SetSharedGlobal(const std::string& name, Value value);
		Value GetSharedGlobal(const std::string& name);
		bool HasSharedGlobal(const std::string& name) const;
		// Every name shared by all scripts (built-in functions, values like pi, host functions), sorted.
		// For tools such as the language server.
		std::vector<std::string> GetSharedGlobalNames() const;

		// ---------------------------------------------------------- Making values

		Value MakeText(std::string_view text);
		Value MakeList(std::vector<Value> items = {});
		Value MakeMap();
		Value MakeVector(double x, double y, double z);
		// to_data and from_data (Roadmap 3.0 item 10): a value as plain data that save_data and to_json
		// take, with objects made from kinds, grids, queues and sets as maps marked "kind of"; and back,
		// finding kinds by name from 'scope' (the calling script). Both throw RuntimeError on a value
		// that can't be turned.
		Value ToData(const Value& value);
		Value FromData(const Value& data, Module* scope);

		// The collections of Roadmap 3.0 item 8. A grid's size is checked by the caller (grid() allows
		// 1 to 10,000 on each side and at most c_MaxGridSpots spots).
		Value MakeGrid(int32_t width, int32_t height, const Value& fill);
		Value MakeQueue();
		Value MakePriorityQueue();
		Value MakeSet();
		// A copy of a value with its lists and maps copied all the way down (a list inside a list too),
		// so nothing in the copy is shared with the original. Other values are themselves.
		Value CopyDeep(const Value& value);
		Value MakeNative(const NativeType& type, void* data);
		// With paramNames (1.9.0), calls can give its values by name, like a script function's.
		Value MakeFunction(const std::string& name, int arity, NativeFn fn, std::vector<std::string> paramNames = {});
		// Attaches a value to a native function so scripts can reach it as function.name.
		// Returns false when 'function' is not a native function.
		bool SetFunctionMember(const Value& function, const std::string& name, Value member);

		std::string ToText(const Value& value);
		std::string TypeOf(const Value& value) const;
		// The type's name as a sentence says it: "a number", "an Entity", "text" (or "A number" at the start).
		static std::string WithArticle(const std::string& typeName, bool startOfSentence = false);

		// ---------------------------------------------------------- Scripts

		// Creates an empty module (one per entity script is typical).
		Module* CreateModule(const std::string& name);
		// Compiles and runs code inside a module. The module keeps its variables and event handlers.
		LoadResult RunInModule(Module* module, std::string_view source, const std::string& fileName, const CompileOptions& options = CompileOptions());
		// Convenience: creates a module and runs the code in it.
		LoadResult Load(std::string_view source, const std::string& fileName);
		// Checks code for mistakes without running it, including a 'use' whose script the module
		// loader cannot find. Reports the first mistake.
		bool Check(std::string_view source, const std::string& fileName, CompileError& outError);
		// Like Check, but reports every mistake it can find (sorted by line), not only the first.
		std::vector<CompileError> FindMistakes(std::string_view source, const std::string& fileName);
		// Things that are allowed but probably not meant, in order of line: a value named like a built-in
		// function the script also calls, or "show (menu)" calling a function where a phrase was meant.
		// Warnings never stop a script; FindMistakes and running don't report them.
		// moreBuiltinParams gives the value names of some of them (1.9.0), for the warning about a call that
		// names a value the function doesn't have.
		std::vector<CompileError> FindWarnings(std::string_view source, const std::string& fileName,
			const std::vector<std::string>& moreBuiltinFunctions = {},
			const std::unordered_map<std::string, std::vector<std::string>>& moreBuiltinParams = {});
		// Which variable each name in a script means, in the order they are written (see NameUse),
		// for an editor's find-all-references and rename. Fills outMistakes with FindMistakes' list; the
		// uses of a script with mistakes may be incomplete.
		std::vector<NameUse> FindNameUses(std::string_view source, const std::string& fileName,
			std::vector<CompileError>* outMistakes = nullptr);
		// Removes a module, cancels its tasks and lets the garbage collector free it.
		void UnloadModule(Module* module);
		// Forgets every script loaded with "use", so the next "use" reads the file again (hot reload).
		void ClearModuleCache();
		// The names of a module's script variables, functions and other globals, in the order they were made.
		std::vector<std::string> GetGlobalNames(Module* module) const;
		// Hot reload: gives every variable of 'to' that 'from' also has the value it has in 'from', so a
		// reloaded script keeps its state. Skipped: names in 'skip', constants, and functions, phrases, kinds
		// and modules (the new code wins), and values whose type changed (2 became "fast": the new value).
		// Returns the names that were carried over.
		std::vector<std::string> CarryOverVariables(Module* from, Module* to, const std::vector<std::string>& skip = {});

		Value GetGlobal(Module* module, const std::string& name);
		void SetGlobal(Module* module, const std::string& name, Value value);
		// True when the module has a 'when' handler for the event, or a task waiting for it ('wait for').
		bool HasHandler(Module* module, const std::string& event);

		// Runs every "when <event>" handler in the module, then the module's tasks that wait for the event
		// ('wait for'), in the order they began waiting. Returns false if one of them failed. 'source' is
		// the name of the entity that raised the event, for handlers written 'when "Start" is clicked'
		// (and 'wait for "Start" is clicked'): those run only when it matches their name, ignoring letter
		// case, and never for an event without a source.
		bool Emit(Module* module, const std::string& event, const std::vector<Value>& values = {}, const std::string& source = {});
		// Sends an event to every loaded module. With a source, handlers written 'when "Hero" is
		// destination reached' run too, as with Emit.
		void EmitAll(const std::string& event, const std::vector<Value>& values = {}, const std::string& source = {});

		// The names of a module's 'test "name" ... end' blocks, in the order they were written. Tests never
		// run when the script runs; a host runs them with RunTest ('forgescript --test' does).
		std::vector<std::string> GetTestNames(Module* module) const;
		// Runs one of a module's tests as a task of its own, calling Update(step) until it ends, so it may
		// 'wait' (as much game time as it needs, without waiting really). Returns true when it passed;
		// otherwise outFailure gives the error (a failed 'expect', or any other), with its line. A test still
		// waiting after maxSeconds of game time fails.
		bool RunTest(Module* module, size_t index, std::string& outFailure, double step = 1.0 / 60.0, double maxSeconds = 600.0);

		// Calls a ForgeScript function and waits for its result. The function may not use "wait".
		// Returns false if it failed; outResult receives the return value.
		bool Call(const Value& callee, const std::vector<Value>& args, Value* outResult = nullptr);

		// Advances time: resumes every task whose "wait" has finished. Call once per frame.
		void Update(double deltaSeconds);
		// The frame of a host whose game is paused. Time and frames stand still, so every task's wait
		// holds and time() stops, except the tasks of modules 'keepsRunning' accepts (a pause menu's
		// script): their waits come nearer by the real frame time, as if their own clock went on. When
		// the game goes on, Update carries on from where the held waits were.
		void UpdatePaused(double deltaSeconds, const std::function<bool(const Module*)>& keepsRunning);
		double GetTime() const { return m_Time; }
		uint64_t GetFrame() const { return m_Frame; }

		size_t GetTaskCount() const { return m_Tasks.size(); }
		// How many instructions every script of this VM has executed so far, when
		// VMConfig::CountInstructions is on (or an InstructionLimit is set). The same script does the same
		// count on every machine, which is what 'forgescript --benchmark' compares.
		uint64_t GetInstructionsRun() const { return m_InstructionsRun; }
		// Profiling ('forgescript --profile'): between StartProfile and TakeProfile, every instruction is
		// counted against the function it runs in. The counts are exact and the same on every machine;
		// work inside built-in functions (sort, map's own loop) isn't counted, only script code. Costs a
		// little time per instruction while on. TakeProfile gives the entries, most instructions first,
		// and stops.
		void StartProfile();
		std::vector<ProfileEntry> TakeProfile();
		void CancelTasks(Module* module);
		// Stops one task, as 'task.cancel()' does: a waiting or debugger-held task at once, a running one
		// before its next instruction. A task that has ended is left as it is.
		void CancelTask(Task* task);
	private:
		void CancelTasksWhere(const std::function<bool(Task*)>& match);
		void DropFrames(Task* task);
	public:

		// ---------------------------------------------------------- Debugger
		//
		// A stop holds one task where it is, like a 'wait' with no end, until Continue or a step. While
		// a task is stopped, Update runs nothing and time does not move, so the game behind it stays
		// still. Only code that may wait can stop: code that native functions call back (sort_by, map,
		// filter, to_text) and VM::Call never stop, and their breakpoints are passed over. Lines are
		// only checked while there are breakpoints, a pause request or a step, so a game without them
		// runs at full speed. Another task that reaches a breakpoint while one is stopped stops too and
		// waits its turn: when the first one goes on, the handler is called for the next.

		void SetDebugHandler(DebugHandler handler) { m_DebugHandler = std::move(handler); }
		// The lines (1-based) to stop at in one script, by the name it was loaded with. Replaces that
		// script's earlier breakpoints; an empty list removes them.
		void SetBreakpoints(const std::string& file, const std::vector<int>& lines);
		// The same, with conditions and log messages (a Breakpoint with neither is a plain one).
		void SetDetailedBreakpoints(const std::string& file, const std::vector<Breakpoint>& breakpoints);
		void ClearBreakpoints();
		// Stops the next task that runs a line.
		void Pause();
		// Turns the debugger off for what this VM runs from now on, for example while a game shuts down:
		// removes every breakpoint, the pause request and every step, and cancels the stopped tasks
		// (the current stop and those waiting their turn) without calling the handler. The handler
		// stays set.
		void StopDebugging();
		bool IsStopped() const { return m_StoppedTask != nullptr; }
		const DebugStop& GetStop() const { return m_Stop; }
		// Lets the stopped task go on. Each returns false when no task is stopped.
		bool Continue();
		bool StepOver();
		bool StepIn();
		bool StepOut();
		// The stopped task's calls, innermost first. Empty when nothing is stopped.
		std::vector<DebugFrame> GetCallStack() const;
		// The variables of one frame of the stopped task (0 = innermost): parameters, its own
		// variables that are in use at its line, 'self' in a kind's functions, and the outer variables
		// it uses.
		std::vector<DebugVariable> GetVariables(size_t frame);
		// A script's variables. Functions, phrases, kinds and used scripts are left out.
		std::vector<DebugVariable> GetGlobals(Module* module);
		// Works out one line of ForgeScript ("enemy.health * 2", "hp < 10") in a frame of the stopped
		// task (0 = innermost), with its variables, the script's variables and engine values. It can read
		// anything, engine properties included (me.position), but never calls a function or method, so it
		// can't change the game. False, with the reason in outError, when it can't.
		bool Evaluate(size_t frame, const std::string& expression, DebugVariable& outValue, std::string& outError);

		void CollectGarbage();
		size_t GetBytesAllocated() const { return m_BytesAllocated; }
		size_t GetObjectCount() const { return m_ObjectCount; }

		void Print(const std::string& text);

		// Makes random numbers repeatable (useful for tests and replays).
		void SetRandomSeed(uint64_t seed) { m_Random.seed(seed); }
		std::mt19937_64& GetRandom() { return m_Random; }

		// ---------------------------------------------------------- Internal (used by the compiler and library)

		String* Intern(std::string_view text);
		Function* NewFunction();
		Contract* NewContract();
		const PhraseTable& GetPhraseTable() const { return m_Phrases; }
		bool ResolveModuleSource(const std::string& path, std::string& outName, std::string& outSource);

		void Pin(Object* object);
		void Unpin(Object* object);

		// Calls a function from native code and returns its result, throwing RuntimeError on failure.
		Value CallFromNative(const Value& callee, const std::vector<Value>& args);
		// The script meaning of 'is' (lists and maps compare their contents); see ContentsEqual.
		bool ValuesEqual(const Value& a, const Value& b) const { return ContentsEqual(a, b); }

	private:
		template<typename T, typename... Args>
		T* Allocate(size_t extraBytes, Args&&... args);

		void RegisterLibrary();
		std::string Describe(const Value& value, bool quoteText);
		bool DescribeInto(const Value& value, bool quoteText, std::string& out);
		// ToText for use inside the interpreter loop: a failing "to_text" becomes a script error.
		bool SafeToText(const Value& value, std::string& outText);
		void RegisterMethod(std::unordered_map<String*, NativeFunction*>& table, const std::string& name, int arity, NativeFn fn);

		// Execution
		Task* NewTask(Module* owner);
		// Calls the callee that sits on the task's stack (with its arguments above it) and runs the task.
		void StartCall(Task* task, size_t argCount);
		void RunTask(Task* task);
		void Execute(Task* task);
		void RemovePending(Task* task);
		// A task's 'wait for' ended (the event came, or the task was cancelled): it no longer counts.
		void EndEventWait(Task* task);
		// How many items 'for each' takes from a value: a list's items, a map's keys, text's characters,
		// an object's fields, a queue's or a set's members. 0 for what 'for each' can't go through.
		static size_t CountForEachItems(const Value& iterable);
		// Runs the waiting tasks whose wait is over; with 'only', just those of the modules it accepts.
		void ResumeFinishedWaits(const std::function<bool(const Module*)>* only);
		NativeFunction* NativeMethod(const NativeType::MethodInfo& info, const std::string& name);
		bool Fail(const std::string& message);

		bool CallValue(Task* task, Value callee, size_t argCount);
		bool CallClosure(Task* task, Closure* closure, size_t argCount, uint8_t flags);
		bool CallNative(Task* task, NativeFunction* native, size_t argCount, const Value& self);
		bool PlaceNamedValues(Task* task, NativeFunction* native, size_t& argCount, List* names, std::vector<bool>& given);
		bool Invoke(Task* task, String* name, size_t argCount);
		bool InvokeFromKind(Task* task, Kind* kind, String* name, size_t argCount);
		bool ConstructInstance(Task* task, Kind* kind, size_t argCount);
		bool BindMethod(Task* task, const Value& receiver, String* name, Value& outValue);

		Upvalue* CaptureUpvalue(Task* task, size_t slot);
		void CloseUpvalues(Task* task, size_t fromSlot);

		bool GetProperty(Task* task, const Value& object, String* name, Value& outValue);
		bool SetProperty(Task* task, const Value& object, String* name, const Value& value);
		// Writes a field of an object whose kind has 'when my field changes' handlers, then runs the ones
		// for that field when the value changed (see the Specification, 9).
		bool SetWatchedField(Task* task, Instance* instance, String* name, const Value& value);
		// A write to a field of a kind with properties, keeps or set handlers (Kind::HasFieldRules).
		bool SetFieldWithRules(Task* task, Instance* instance, String* name, const Value& value);
		// Runs a property, a keep's ends or a set handler on the object, right away. 'setField' marks the
		// run as that field's set handler, so the field's own writes inside it store the value.
		bool RunFieldRule(Task* task, Instance* instance, Closure* rule, const Value* argument, String* setField, Value& outResult);
		bool GetIndex(Task* task, const Value& object, const Value& index, Value& outValue);
		bool SetIndex(Task* task, const Value& object, const Value& index, const Value& value);
		// Where a global's value is kept: the module's own name first, then a built-in; null if neither.
		Value* FindGlobalSlot(Module* module, String* name);
		bool LookupGlobal(Module* module, String* name, Value& outValue);
		// Whether 'slot' is the module's own variable 'name' (not a constant, not a built-in), which 'set' may write.
		bool IsWritableGlobal(Module* module, String* name, const Value* slot) const;
		// Every name code in this function can read, for a "Did you mean ...?" hint: its variables, its
		// script's and the shared ones.
		std::vector<std::string_view> GlobalNameCandidates(const Function* fn) const;

		bool AddOrTake(Task* task, bool isAdd, const Value& current, const Value& amount, Value& outValue);
		// The long ways of GetGlobal and SetGlobal, past their cache, which they fill: the script variable
		// 'fn' names with its constant 'nameIndex'. False with m_ErrorMessage when it has no value, or is
		// a constant.
		bool ReadGlobal(Function* fn, uint16_t nameIndex, Value& outValue);
		bool WriteGlobal(Function* fn, uint16_t nameIndex, const Value& value);
		bool Arithmetic(Task* task, OpCode op, const Value& a, const Value& b, Value& outValue);
		// Arithmetic's text, list and vector cases, which may run out of memory.
		bool ArithmeticOnObjects(OpCode op, const Value& a, const Value& b, Value& outValue);
		bool Compare(Task* task, OpCode op, const Value& a, const Value& b, bool& outResult);
		bool ContainsValue(Task* task, const Value& container, const Value& item, bool& outResult);
		Module* UseModule(Task* task, const std::string& path);

		// Debugger
		bool DebugLineReached(Task* task, CallFrame* frame);
		void TaskStopped(Task* task);
		bool Resume(StepMode step);
		void RunStops();
		void ReleaseStep(Task* task);
		void RefreshDebugActive();
		DebugVariable DescribeForDebugger(const std::string& name, const Value& value);

		// Errors
		bool RuntimeFailure(Task* task, const std::string& message);
		bool ThrowValue(Task* task, const Value& error, const Value* where = nullptr);
		bool CallWithNames(Task* task, Closure* closure, size_t argCount, uint8_t flags, List* names);
		void ReportFailure(Task* task, const Value& error, const Value* where = nullptr);
		Value DescribeWhere(Task* task);
		std::vector<std::string> BuildTrace(Task* task, std::string& outFile, int& outLine, std::vector<StackFrame>* outFrames = nullptr);

		// Garbage collection
		void MarkValue(const Value& value);
		void MarkObject(Object* object);
		void MarkRoots();
		void TraceReferences();
		void BlackenObject(Object* object);
		void Sweep();
		void MaybeCollect();

	public:
		// Methods available on built in types ("list.add(x)").
		std::unordered_map<String*, NativeFunction*> ListMethods;
		std::unordered_map<String*, NativeFunction*> TextMethods;
		std::unordered_map<String*, NativeFunction*> MapMethods;
		std::unordered_map<String*, NativeFunction*> VectorMethods;
		std::unordered_map<String*, NativeFunction*> TaskMethods;
		std::unordered_map<String*, NativeFunction*> GridMethods;
		std::unordered_map<String*, NativeFunction*> QueueMethods;
		std::unordered_map<String*, NativeFunction*> PriorityQueueMethods;
		std::unordered_map<String*, NativeFunction*> SetMethods;
		std::unordered_map<String*, NativeFunction*> WorkerMethods;

	private:
		VMConfig m_Config;
		PrintHandler m_PrintHandler;
		ErrorHandler m_ErrorHandler;
		ModuleLoader m_ModuleLoader;
		TriggerHandler m_TriggerHandler;
		ScriptVariableChangedHandler m_ScriptVariableChangedHandler;
		TaskRunHandler m_TaskRunHandler;
		// Sets a script variable, reporting it when it is watched and its value changed.
		void WriteScriptVariable(Module* module, String* name, const Value& value);

		PhraseTable m_Phrases;
		std::unordered_map<String*, Value> m_SharedGlobals;
		uint32_t m_SharedGlobalsVersion = 0; // Goes up each time m_SharedGlobals gains a name (Chunk::GlobalCacheEntry).
		StringTable m_Strings;
		std::vector<Module*> m_Modules;
		std::unordered_map<std::string, Module*> m_UsedModules;
		struct CachedSource
		{
			std::string Name;
			std::string Source;
		};
		std::unordered_map<std::string, CachedSource> m_SourceCache;
		std::vector<Task*> m_Tasks;          // Tasks that are waiting to resume.
		std::vector<Task*> m_RunningTasks;   // Tasks currently executing (can be nested).
		std::vector<Task*> m_PendingTasks;   // Tasks created but not started yet.
		// Finished, emptied tasks of CallFromNative, used again for its next calls.
		std::vector<Task*> m_SpareTasks;
		static constexpr size_t c_MaxSpareTasks = 8;
		std::unordered_map<Object*, int> m_Pinned;
		std::unordered_map<const NativeType::MethodInfo*, NativeFunction*> m_NativeMethodCache;
		std::string m_ErrorMessage;
		// The last nested failure given its place, so the tasks it fails on its way out add no more.
		std::string m_LastPlacedNestedFailure;

		// Garbage collector state
		Object* m_Objects = nullptr;
		std::vector<Object*> m_GrayStack;
		size_t m_BytesAllocated = 0;
		size_t m_NextGC = 0;
		size_t m_ObjectCount = 0;
		int m_GCPaused = 0;
		std::set<std::string> m_YieldingPhraseWords;

		// Workers ('start worker'): those this VM started, which it keeps until they stop, and, when this
		// VM is itself a worker's, what it shares with the VM that started it.
		WorkerHost* m_WorkerHost = nullptr;
		std::vector<WorkerObject*> m_Workers;
		WorkerShared* m_AsWorker = nullptr;
		std::vector<std::string> m_WorkerUnavailableNames;
		std::string m_WorkerUnavailableReason;
		Value StartWorker(Module* owner, const std::string& path);
		void Tell(WorkerObject* worker, const std::string& event, const std::vector<Value>& values);
		void Reply(const std::string& event, const std::vector<Value>& values);
		// Moves each worker's replies, printed lines and errors into this VM, and without a host, has the
		// workers handle their messages first. Called at the start of Update.
		void DeliverWorkerReports();
		void StopWorker(WorkerObject* worker);
		void DeliverWorkerReply(WorkerObject* worker, const WorkerMessage& message);
		// Emit's work, with the test for a handler's or a waiting task's source given: Emit's own matches
		// an entity's name; a worker's reply matches 'when planner says ...'.
		bool EmitMatching(Module* module, const std::string& event, const std::vector<Value>& values,
			const std::function<bool(const std::string&)>& fits);
		PortableValue ToPortable(const Value& value, const std::string& what);
		Value FromPortable(const PortableValue& value, Module* scope);
		// The message a worker's file hears when it uses a name it can't (see SetWorkerUnavailableNames),
		// or "" when the name isn't one of them.
		std::string WorkerUnavailableMessage(const std::string& name) const;
		// The kind named 'name' as a script sees it: one of its own, or of a script it uses (from_data's rule).
		static Kind* FindKindNamed(Module* scope, const std::string& name);
		friend void RunWorkerMessages(const std::shared_ptr<WorkerShared>& shared);

		// Debugger state
		DebugHandler m_DebugHandler;
		std::unordered_map<std::string, std::vector<int>> m_Breakpoints; // Sorted lines per script.
		// Lines with a condition or a log message, per script.
		std::unordered_map<std::string, std::unordered_map<int, Breakpoint>> m_BreakpointDetails;
		// Evaluate's work, for one task's frame: false with outError when the code can't be worked out.
		bool EvaluateIn(Task* task, const CallFrame& frame, const std::string& expression, Value& outValue, std::string& outError);
		// The variables a frame can see now, by name: what GetVariables shows.
		std::vector<std::pair<std::string, Value>> VisibleValues(Task* task, const CallFrame& frame) const;
		bool m_DebugActive = false;
		uint64_t m_InstructionsRun = 0;
		bool m_Profiling = false;
		// InstructionLimit, CountInstructions or profiling: anything that looks at every instruction. One
		// test of this per instruction is cheaper than testing all three.
		bool m_WatchEachInstruction = false;
		// What Execute must look at before an instruction, as bits, so the usual run tests one byte: the
		// collector is due (c_CheckCollect), instructions are counted or profiled (c_CheckWatch), or the
		// debugger is on (c_CheckDebug), or a running task was asked to cancel (c_CheckCancel).
		static constexpr uint8_t c_CheckCollect = 1;
		static constexpr uint8_t c_CheckWatch = 2;
		static constexpr uint8_t c_CheckDebug = 4;
		static constexpr uint8_t c_CheckCancel = 8;
		// A worker's VM checks before each instruction whether its worker was stopped.
		static constexpr uint8_t c_CheckWorkerStop = 16;
		size_t m_PendingCancels = 0; // running tasks with CancelRequested set
		uint8_t m_DispatchChecks = 0;
		void SetDispatchCheck(uint8_t check, bool on) { m_DispatchChecks = on ? (m_DispatchChecks | check) : (m_DispatchChecks & ~check); }
		std::unordered_map<const Function*, ProfileEntry> m_Profile;
		const Function* m_ProfiledFunction = nullptr; // the last function counted, and its entry
		ProfileEntry* m_ProfiledEntry = nullptr;
		// Per function, by line number: instructions and seconds, gathered into ProfileEntry::Lines.
		struct LineCounts
		{
			std::vector<uint64_t> Instructions;
			std::vector<double> Seconds;
		};
		std::unordered_map<const Function*, LineCounts> m_ProfileLines;
		LineCounts* m_ProfiledLines = nullptr;
		uint32_t m_ProfileTick = 0;
		std::chrono::steady_clock::time_point m_ProfileClock;
		void ProfileSample(int line);
		ProfileEntry& ProfileOf(const Function* fn);
		bool m_PauseRequested = false;
		size_t m_SteppingTasks = 0;
		Task* m_StoppedTask = nullptr;
		std::vector<std::pair<Task*, DebugStop>> m_QueuedStops;
		DebugStop m_PendingStop; // Set by DebugLineReached for the task that is stopping.
		DebugStop m_Stop;
		bool m_InDebugHandler = false;
		bool m_RunningStops = false;
		bool m_ResumeRequested = false;
		StepMode m_ResumeStep = StepMode::None;
		bool m_Evaluating = false; // Evaluate is running: calls from its NoCalls code fail (one test per call otherwise)
		bool m_PlainText = false; // Describe without calling kinds' to_text (the debugger runs no script code).

		double m_Time = 0.0;
		uint64_t m_Frame = 0;
		std::mt19937_64 m_Random{ 0x5eed };
		int m_TextDepth = 0;
		std::vector<Object*> m_TextOpen;        // Lists, maps and objects Describe is inside of right now.
		size_t m_TextLimit = c_MaxTextBytes;    // Describe stops once its text is longer than this.

		String* m_SetupName = nullptr;
		String* m_SelfName = nullptr;

		friend class Handle;
		friend class CallContext;
		friend struct GCPause;
	};

	template<typename T, typename... Args>
	T* VM::Allocate(size_t extraBytes, Args&&... args)
	{
		// Objects are only ever freed by the garbage collector, which runs between instructions,
		// so a new object is safe until the code that made it finishes its current step.
		T* object = new T(std::forward<Args>(args)...);
		size_t size = sizeof(T) + extraBytes;
		object->m_AllocatedSize = static_cast<uint32_t>(size < 0xffffffffu ? size : 0xffffffffu);
		object->m_Next = m_Objects;
		m_Objects = object;
		m_BytesAllocated += object->m_AllocatedSize;
		m_ObjectCount++;
		if (m_BytesAllocated > m_NextGC)
			m_DispatchChecks |= c_CheckCollect;
		return object;
	}

	// Pauses the garbage collector while it exists (used while compiling).
	struct GCPause
	{
		explicit GCPause(VM& vm) : m_VM(vm) { m_VM.m_GCPaused++; }
		~GCPause() { m_VM.m_GCPaused--; }
		GCPause(const GCPause&) = delete;
		GCPause& operator=(const GCPause&) = delete;

	private:
		VM& m_VM;
	};

}
