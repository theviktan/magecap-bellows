// MageCap Bellows runtime: plays an exported (or any) project without editing features.
//
// Usage: <Game> [--project <path>] [--scene <asset path>] [--headless] [--width N] [--height N]
//               [--frames N] [--screenshot <file.png>] [--validation]
//               [--scene-file <path>] [--title <text>] [--editor] [--console]
//
// The last three are what the editor's Play in a game window passes: the scene being edited (saved
// to a file outside the assets, so unsaved changes play), the window title, and --editor: a console
// log with levels that the editor reads into its Console (even in shipping builds), and F8 to stop.
// On Windows a game never opens a console window; --console opens one for its log.

#include "RuntimeLayer.h"

#include "Bellows/Core/Application.h"
#include "Bellows/Core/Log.h"
#include "Bellows/Core/Platform.h"
#include "Bellows/Scripting/PythonWatchdog.h"
#include "Bellows/Scripting/ScriptApi.h"
#include "Bellows/Scripting/ScriptEngine.h"

using namespace Bellows;

int main(int argc, char** argv)
{
	const ApplicationCommandLineArgs args = ApplicationCommandLineArgs::FromArgv(argc, argv);
	Platform::ConnectConsole(args.Has("--console"));

	// The log file opens once the project is known: it goes in the game's user folder (see below).
	Log::Specification logSpecification;
#ifdef BW_DIST
	// Shipped games log to Game.log only; headless (automated) runs and --console also print to the console.
	logSpecification.EnableConsole = args.Has("--headless") || args.Has("--console");
#endif
	if (args.Has("--editor"))
	{
		logSpecification.EnableConsole = true;
		logSpecification.ConsoleIncludesLevel = true;
	}
	Log::Init(logSpecification);

	// The project file sits next to the executable in exported builds.
	std::filesystem::path projectPath = args.GetValue("--project");
	if (projectPath.empty())
		projectPath = Platform::GetExecutableDirectory();

	Ref<Project> project = Project::Load(projectPath);
	// user_folder()/Logs is writable even when the game is installed somewhere read-only, and keeps
	// the last run's log as Game.previous.log for crash reports. Without a project there is no user
	// folder, so the log goes next to the program.
	const std::filesystem::path logFolder = project ? Scripting::GetLogFolder() : Platform::GetExecutableDirectory();
	Log::OpenFile(logFolder / "Game.log", logFolder / "Game.previous.log");
	if (!project)
	{
		BW_CORE_CRITICAL("No project found (looked in '{}')", projectPath.string());
		Log::Shutdown();
		return 1;
	}

	const ProjectConfig& config = project->GetConfig();
	ApplicationSpecification specification;
	specification.Name = config.Name;
	specification.CommandLineArgs = args;
	specification.Window.Title = args.GetValue("--title", config.Name);
	// Next to the engine's programs; an exported game has no Resources folder and keeps the program's icon.
	specification.Window.IconPath = (Platform::GetExecutableDirectory() / "Resources" / "Icons" / "Bellows.png").string();
	specification.Window.Width = static_cast<uint32_t>(std::stoul(args.GetValue("--width", std::to_string(config.WindowWidth))));
	specification.Window.Height = static_cast<uint32_t>(std::stoul(args.GetValue("--height", std::to_string(config.WindowHeight))));
	specification.Window.Fullscreen = config.Fullscreen && !args.Has("--windowed");
	// Screen readers can read the game's UI; nothing runs until one asks.
	specification.Window.ScreenReader = true;
	specification.VSync = config.VSync;
	specification.Headless = args.Has("--headless");
	specification.HeadlessWidth = specification.Window.Width;
	specification.HeadlessHeight = specification.Window.Height;
	specification.EnableValidation = args.Has("--validation");
	specification.EnableImGui = false;
	specification.MaxFrames = std::stoull(args.GetValue("--frames", "0"));
	if (specification.Headless)
		specification.FixedTimestep = 1.0f / 60.0f;

	RuntimeOptions options;
	options.SceneOverride = args.GetValue("--scene");
	options.SceneFile = args.GetValue("--scene-file");
	options.StartedByEditor = args.Has("--editor");
	options.FullscreenShortcut = config.FullscreenShortcut;
	// A shipped game has no Python time limit, so a long load (generating a world) is never cut off;
	// a game started by the editor keeps the editor's, so a loop with no end can't hang it.
	if (!options.StartedByEditor)
		Scripting::PythonWatchdog::SetDefaultTimeLimit(0.0);
	options.ScreenshotPath = args.GetValue("--screenshot");
	if (!options.ScreenshotPath.empty())
		options.ScreenshotFrame = specification.MaxFrames > 0 ? specification.MaxFrames : 1;

	int exitCode = 1;
	{
		Application application(specification);
		if (application.IsValid())
		{
			application.PushLayer(new RuntimeLayer(project, options));
			exitCode = application.Run();
			// Automated runs fail when scripts raised errors.
			if (exitCode == 0 && specification.Headless && ScriptEngine::GetErrorCount() > 0)
			{
				BW_CORE_ERROR("{} script error(s) occurred", ScriptEngine::GetErrorCount());
				exitCode = 2;
			}
		}
	}

	Project::SetActive(nullptr);
	Log::Shutdown();
	return exitCode;
}
