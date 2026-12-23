#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Core/UUID.h"
#include "Bellows/Physics/PhysicsWorld.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Scene/ScriptField.h"

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Bellows {

	class Scene;
	class Entity;

	namespace Scripting { class ForgeScriptRuntime; }

	// Describes one field a script class exposes to the editor.
	struct ScriptFieldInfo
	{
		std::string Name;
		ScriptFieldValue DefaultValue;
	};

	// A script's event handler, by the event as written ("clicked", "\"Resume\" is clicked") and its line.
	struct ScriptHandlerInfo
	{
		std::string Event;
		int Line = 0;
	};

	struct ScriptClassInfo
	{
		std::string ClassName;
		std::vector<ScriptFieldInfo> Fields;
		// ForgeScript only: UI event handlers that wait (directly or through the script's functions).
		// While the game is paused their waits hold, unless the script is marked Run While Paused.
		std::vector<ScriptHandlerInfo> WaitingUIHandlers;
	};

	// Runs game scripts: Python (embedded CPython) and ForgeScript (.forge, through ForgeScriptRuntime).
	//
	// Python scripts are modules inside the project's asset folder. A script class derives from
	// bellows.Script and implements any of: on_create, on_update(dt), on_fixed_update(dt), on_destroy,
	// on_collision_enter(other), on_collision_exit(other), on_trigger_enter(other), on_trigger_exit(other).
	// ForgeScript scripts handle the matching events with 'when' (see ForgeScriptRuntime.h).
	// Script errors are logged with their location and never crash the engine.
	class ScriptEngine
	{
	public:
		// Starts the interpreter. 'pythonHome' points at a bundled Python runtime (exported games); empty = system Python.
		static bool Init(const std::filesystem::path& pythonHome = {});
		static void Shutdown();
		static bool IsInitialized();
		// The ForgeScript runtime, for the editor's debugger (breakpoints, stepping). Null before Init.
		static Scripting::ForgeScriptRuntime* GetForgeScriptRuntime();

		// Folder that holds the 'bellows' Python package (engine Resources/Python).
		static void SetEngineModuleDirectory(const std::filesystem::path& directory);

		// Folder next to the executable that holds a bundled Python runtime (exported games).
		// Distinct from the "Python" folder of the bellows package, which Windows would treat as
		// the same folder if only the letter case differed.
		static constexpr const char* BundledRuntimeFolder = "PythonRuntime";

		// Play mode lifecycle
		static void OnRuntimeStart(Scene& scene);
		static void OnRuntimeStop(Scene& scene);
		// Creates instances for scripted entities that appeared since the last call and runs on_create for them.
		static void InstantiatePendingScripts(Scene& scene);
		static void OnUpdate(Scene& scene, float timestep);
		static void OnFixedUpdate(Scene& scene, float timestep);
		static void OnEntityDestroyed(Entity entity);
		static void OnContactEvent(Scene& scene, const ContactEvent& event);

		// Hot reload during play: the script file at 'scriptPath' (asset-relative) changed on disk.
		// Python: the module runs again and each running instance switches to the new class, keeping its
		// attribute values, then on_reload() runs; a changed helper module (imported by other scripts)
		// reloads every script. ForgeScript: see ForgeScriptRuntime::Reload. A script with mistakes keeps
		// running its old version. Returns false when any script kept its old version (problems are reported).
		static bool ReloadScripts(const std::string& scriptPath);

		// Reads the class (and its annotated fields) declared in a script file without running play mode.
		static bool GetClassInfo(const std::string& scriptPath, const std::string& className, ScriptClassInfo& outInfo);

		// Runs Python source in the engine's global namespace (editor automation, agents, tests).
		// Returns false on exception; output and errors are written to 'outOutput'.
		static bool ExecuteSource(const std::string& source, std::string& outOutput, const std::string& filename = "<bellows>");
		static bool ExecuteFile(const std::filesystem::path& path, std::string& outOutput);

		// Number of exceptions raised by scripts since the last reset (tests assert this stays zero).
		static uint32_t GetErrorCount();
		// Zeroes the count and clears the last error.
		static void ResetErrorCount();
		static const std::string& GetLastError();

		// Python object for an entity's script instance (nullptr if none). Returned as a borrowed PyObject*.
		static void* GetScriptInstance(UUID entity);

		// Adds functions/classes to the native '_bellows' module (the editor adds its automation API this way).
		// The callback receives the module as a PyObject*.
		static void RegisterModuleExtension(const std::function<void(void* module)>& extension);

		// The scene module-level functions (create_entity, find_entity, ...) operate on outside of play mode.
		static void SetContextScene(Scene* scene);
		// What bellows.quit(exit_code) and bellows.load_scene(path) do is decided by the host application.
		static void SetQuitHandler(std::function<void(int)> handler);
		static void SetLoadSceneHandler(std::function<bool(const std::string&)> handler);
		// What bellows.save_screenshot() captures: the game view the host shows (see ScriptApi.h).
		static void SetScreenshotHandler(std::function<std::optional<Image>()> handler);
	};

}
