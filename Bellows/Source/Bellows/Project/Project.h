#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Audio/AudioMixer.h"
#include "Bellows/Core/InputMap.h"
#include "Bellows/UI/Accessibility.h"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace Bellows {

	// Whether a project makes a 2D or a 3D game: what its starter scene holds and the view the editor
	// opens in. Either kind can use everything; it's a starting point, not a limit.
	enum class ProjectDimension : uint8_t
	{
		ThreeD = 0,
		TwoD,
	};
	const char* ProjectDimensionToString(ProjectDimension dimension);
	std::optional<ProjectDimension> ProjectDimensionFromString(std::string_view text);

	// What a new project starts with. Starter and Empty suit both kinds of game; the game templates are
	// small finished games of one kind, to play and then change.
	enum class ProjectTemplate : uint8_t
	{
		Starter = 0,	// A small scene for the kind of game, ready to play
		Empty,			// An empty start scene
		Platformer,		// 2D: a side-on level to run and jump through, with coins, enemies and a goal flag
		TopDown,		// 2D: a map seen from above, with gems, slimes, a key, a locked gate and treasure
		Puzzle,			// 2D: falling blocks, Tetris-style
	};
	// "Starter", "Empty", "Platformer", "TopDown", "Puzzle".
	const char* ProjectTemplateToString(ProjectTemplate kind);
	// Letter case, spaces, hyphens and underscores don't count ("platformer", "top-down").
	std::optional<ProjectTemplate> ProjectTemplateFromString(std::string_view text);
	// Whether a template makes that kind of game: the game templates are for one kind only.
	bool ProjectTemplateFits(ProjectTemplate kind, ProjectDimension dimension);

	struct ProjectConfig
	{
		std::string Name = "Untitled";
		ProjectDimension Dimension = ProjectDimension::ThreeD;	// A project file without it is 3D
		std::string StartScene = "Scenes/Main.bscene";	// Relative to the asset directory
		std::string AssetDirectory = "Assets";			// Relative to the project folder

		// Settings used by exported games
		uint32_t WindowWidth = 1600;
		uint32_t WindowHeight = 900;
		bool Fullscreen = false;
		// Alt+Enter and F11 switch the game between a window and fullscreen. Off for a game that has its own
		// fullscreen option (scripts' set_fullscreen works either way).
		bool FullscreenShortcut = true;
		bool VSync = true;
		// HDR output (HDROutput.h), in the game and the editor, on screens that take it. Brightness in
		// nits: the brightest highlights, and white in UI, sprites and text.
		bool HDR = false;
		float HDRPeakBrightness = 1000.0f;
		float HDRUIBrightness = 200.0f;

		// Starting volume of each audio bus ("Master", "Music", "Effects"); scripts may change them while playing.
		// The audio mixer: its buses, their volumes and effects (Project Settings > Audio). Each play starts from it.
		AudioMixerConfig Mixer;

		// The UI theme every canvas without one of its own is drawn with (a .btheme, or a built-in one); empty
		// for the built-in MageCap look. Scripts can switch it while the game runs (set_ui_theme).
		std::string UITheme;

		// What a new player's accessibility settings start as (Project Settings > Accessibility); a player's
		// own choices, saved in the game's user folder, win over them.
		AccessibilitySettings AccessibilityDefaults;

		// Named input actions scripts ask for (is_action_down("jump")); new projects get InputMap's defaults.
		InputActionMap InputActions;

		// Which way the front of a model with no '.bimport' file faces (see MeshImportSettings). New
		// projects start at +Z; a project file without the setting (made before 0.5.0) means -Z.
		ModelFront ModelFrontFaces = ModelFront::NegativeZ;
	};

	// A game project: a folder containing '<Name>.bproject' and an asset directory.
	class Project
	{
	public:
		static constexpr const char* FileExtension = ".bproject";

		// Creates the folder structure, the template's start scene and assets, and the project file. A start
		// scene already in the folder is kept. Null, with an error, for a template that doesn't fit the
		// dimension or a folder that can't be written.
		static Ref<Project> Create(const std::filesystem::path& directory, const std::string& name,
			ProjectDimension dimension = ProjectDimension::ThreeD, ProjectTemplate kind = ProjectTemplate::Starter);
		// Loads a .bproject file (or the first .bproject inside a folder) and makes it active.
		static Ref<Project> Load(const std::filesystem::path& path);
		bool Save();
		// Sets the audio buses to the project's starting volumes, unmuted (at game and play start).
		void ApplyAudioSettings() const;
		// Turns HDR on or off on the running application's screen, with the project's brightness.
		void ApplyDisplaySettings() const;
		// Makes the project's input actions the ones scripts see.
		void ApplyInputSettings() const;
		// Hands ModelFrontFaces to the AssetManager, for models without their own import settings.
		void ApplyImportSettings() const;

		static Ref<Project> GetActive() { return s_ActiveProject; }
		static void SetActive(const Ref<Project>& project);

		ProjectConfig& GetConfig() { return m_Config; }
		const ProjectConfig& GetConfig() const { return m_Config; }

		const std::filesystem::path& GetProjectDirectory() const { return m_ProjectDirectory; }
		// The file the project was loaded from (or created as); renaming the project keeps this file.
		std::filesystem::path GetProjectFilePath() const { return m_ProjectDirectory / m_ProjectFileName; }
		std::filesystem::path GetAssetDirectory() const;
		// Per-project editor data (layout, agent session); not part of exported games.
		std::filesystem::path GetEditorDataDirectory() const { return m_ProjectDirectory / ".bellows"; }
	private:
		ProjectConfig m_Config;
		std::filesystem::path m_ProjectDirectory;
		std::filesystem::path m_ProjectFileName;

		static Ref<Project> s_ActiveProject;
	};

}
