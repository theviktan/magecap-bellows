#include "bwpch.h"
#include "Bellows/Project/Project.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/AssetPack.h"
#include "Bellows/Asset/ImportCache.h"
#include "Bellows/Audio/AudioEngine.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/InputMap.h"
#include "Bellows/Project/ProjectExporter.h"
#include "Bellows/Project/ProjectTemplates.h"
#include "Bellows/Renderer/HDROutput.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Serialization/JsonUtils.h"

#include <cctype>
#include <string>
#include <vector>

namespace Bellows {

	Ref<Project> Project::s_ActiveProject;

	const char* ProjectDimensionToString(ProjectDimension dimension)
	{
		return dimension == ProjectDimension::TwoD ? "2D" : "3D";
	}

	std::optional<ProjectDimension> ProjectDimensionFromString(std::string_view text)
	{
		if (text == "3D")
			return ProjectDimension::ThreeD;
		if (text == "2D")
			return ProjectDimension::TwoD;
		return std::nullopt;
	}

	const char* ProjectTemplateToString(ProjectTemplate kind)
	{
		switch (kind)
		{
			case ProjectTemplate::Starter:		return "Starter";
			case ProjectTemplate::Empty:		return "Empty";
			case ProjectTemplate::Platformer:	return "Platformer";
			case ProjectTemplate::TopDown:		return "TopDown";
			case ProjectTemplate::Puzzle:		return "Puzzle";
		}
		return "Starter";
	}

	std::optional<ProjectTemplate> ProjectTemplateFromString(std::string_view text)
	{
		std::string wanted;
		for (const char c : text)
		{
			if (c != ' ' && c != '-' && c != '_')
				wanted += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		for (const ProjectTemplate kind : { ProjectTemplate::Starter, ProjectTemplate::Empty, ProjectTemplate::Platformer, ProjectTemplate::TopDown,
			ProjectTemplate::Puzzle })
		{
			std::string name = ProjectTemplateToString(kind);
			for (char& c : name)
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			if (name == wanted)
				return kind;
		}
		return std::nullopt;
	}

	bool ProjectTemplateFits(ProjectTemplate kind, ProjectDimension dimension)
	{
		const bool only2D = kind == ProjectTemplate::Platformer || kind == ProjectTemplate::TopDown || kind == ProjectTemplate::Puzzle;
		return !only2D || dimension == ProjectDimension::TwoD;
	}

	void Project::SetActive(const Ref<Project>& project)
	{
		s_ActiveProject = project;
		// An exported game's assets are one pack beside where its asset folder would be (Assets.bpak).
		FileSystem::UnmountPacks();
		if (project)
		{
			const std::filesystem::path pack = project->GetAssetDirectory().string() + AssetPackExtension;
			std::string error;
			if (FileSystem::Exists(pack) && !FileSystem::MountPack(pack, project->GetAssetDirectory(), error))
				BW_CORE_ERROR("The game's assets in '{}' can't be read: the file {}", pack.filename().string(), error);
		}
		AssetManager::SetAssetDirectory(project ? project->GetAssetDirectory() : std::filesystem::path());
		// Until a game plays, the project's accessibility defaults are in force (the editor shows them).
		if (!Accessibility::IsPlaying())
			Accessibility::EndPlay(project ? project->GetConfig().AccessibilityDefaults : AccessibilitySettings {});
	}

	std::filesystem::path Project::GetAssetDirectory() const
	{
		return m_ProjectDirectory / m_Config.AssetDirectory;
	}

	Ref<Project> Project::Create(const std::filesystem::path& directory, const std::string& name, ProjectDimension dimension, ProjectTemplate kind)
	{
		if (name.empty())
		{
			BW_CORE_ERROR("A project needs a name");
			return nullptr;
		}
		if (!ProjectTemplateFits(kind, dimension))
		{
			BW_CORE_ERROR("The {} template makes a {} game, not a {} one", ProjectTemplateToString(kind),
				ProjectDimensionToString(dimension == ProjectDimension::TwoD ? ProjectDimension::ThreeD : ProjectDimension::TwoD),
				ProjectDimensionToString(dimension));
			return nullptr;
		}

		Ref<Project> project = CreateRef<Project>();
		project->m_ProjectDirectory = std::filesystem::absolute(directory);
		project->m_Config.Name = name;
		project->m_Config.Dimension = dimension;
		// The file is named after the cleaned name: the name itself may hold anything ("../../Escape",
		// "Tëst?"), and a file named after it could land outside the folder or not be allowed at all.
		project->m_ProjectFileName = ProjectExporter::SanitizeName(name) + FileExtension;
		project->m_Config.InputActions = InputMap::GetDefaultActions();
		// New projects turn +Z-front models (Blender's and glTF's convention) to face forward; projects
		// made before 0.5.0 have no setting and keep -Z, so nothing already placed turns around.
		project->m_Config.ModelFrontFaces = ModelFront::PositiveZ;

		const std::filesystem::path assets = project->GetAssetDirectory();
		std::vector<const char*> folders = { "Scenes", "Scripts", "Models", "Materials", "Textures", "Environments", "Audio", "Prefabs" };
		if (dimension == ProjectDimension::TwoD)
		{
			folders.push_back("Tiles");
			folders.push_back("Sprites");
		}
		for (const char* folder : folders)
		{
			if (!FileSystem::CreateDirectories(assets / folder))
			{
				BW_CORE_ERROR("Could not create project folder '{}'", (assets / folder).string());
				return nullptr;
			}
		}

		const std::filesystem::path startScene = assets / project->m_Config.StartScene;
		if (!FileSystem::Exists(startScene) && !ProjectTemplates::WriteStartScene(kind, dimension, startScene, assets))
		{
			BW_CORE_ERROR("Could not write the start scene '{}'", startScene.string());
			return nullptr;
		}

		if (!project->Save())
			return nullptr;
		SetActive(project);
		return project;
	}

	Ref<Project> Project::Load(const std::filesystem::path& path)
	{
		std::filesystem::path projectFile = path;
		std::error_code error;
		if (std::filesystem::is_directory(path, error))
		{
			projectFile.clear();
			for (const auto& entry : std::filesystem::directory_iterator(path, error))
			{
				if (entry.path().extension() == FileExtension)
				{
					projectFile = entry.path();
					break;
				}
			}
			if (projectFile.empty())
			{
				BW_CORE_ERROR("No {} file in '{}'", FileExtension, path.string());
				return nullptr;
			}
		}

		const std::optional<std::string> text = FileSystem::ReadTextFile(projectFile);
		if (!text)
		{
			BW_CORE_ERROR("Project file '{}' could not be read", projectFile.string());
			return nullptr;
		}
		const Json json = ParseJson(*text);
		if (json.is_discarded() || !json.is_object())
		{
			BW_CORE_ERROR("Project file '{}' is not valid JSON", projectFile.string());
			return nullptr;
		}

		Ref<Project> project = CreateRef<Project>();
		project->m_ProjectDirectory = std::filesystem::absolute(projectFile).parent_path();
		project->m_ProjectFileName = projectFile.filename();
		ProjectConfig& config = project->m_Config;
		config.Name = projectFile.stem().string();
		JsonRead(json, "Name", config.Name);
		JsonRead(json, "StartScene", config.StartScene);
		if (auto it = json.find("Dimension"); it != json.end())
		{
			const std::string value = it->is_string() ? it->get<std::string>() : std::string();
			if (const std::optional<ProjectDimension> dimension = ProjectDimensionFromString(value))
				config.Dimension = *dimension;
			else
				BW_CORE_WARN("Project '{}': Dimension is {}; it must be \"2D\" or \"3D\"", config.Name, it->dump());
		}
		JsonRead(json, "AssetDirectory", config.AssetDirectory);
		if (auto it = json.find("Runtime"); it != json.end())
		{
			JsonRead(*it, "WindowWidth", config.WindowWidth);
			JsonRead(*it, "WindowHeight", config.WindowHeight);
			JsonRead(*it, "Fullscreen", config.Fullscreen);
			JsonRead(*it, "FullscreenShortcut", config.FullscreenShortcut);	// Files from before 0.10 have none: on
			JsonRead(*it, "VSync", config.VSync);
			// Files from before 0.10 have none: off, at the default brightness.
			JsonRead(*it, "HDR", config.HDR);
			JsonRead(*it, "HDRPeakBrightness", config.HDRPeakBrightness);
			JsonRead(*it, "HDRUIBrightness", config.HDRUIBrightness);
			config.HDRPeakBrightness = HDR::ClampPeakNits(config.HDRPeakBrightness);
			config.HDRUIBrightness = HDR::ClampUINits(config.HDRUIBrightness, config.HDRPeakBrightness);
		}
		if (auto it = json.find("UI"); it != json.end())
			JsonRead(*it, "Theme", config.UITheme);
		if (auto it = json.find("Audio"); it != json.end())
			config.Mixer = AudioMixerConfig::FromJson(*it);
		// Files from before 0.11 have none: the defaults.
		if (auto it = json.find("Accessibility"); it != json.end())
			config.AccessibilityDefaults = AccessibilitySettings::FromJson(*it);
		if (auto input = json.find("Input"); input != json.end())
		{
			if (auto actions = input->find("Actions"); actions != input->end() && actions->is_object())
			{
				for (const auto& [action, bindings] : actions->items())
				{
					std::vector<InputBinding>& list = config.InputActions[action];
					if (!bindings.is_array())
						continue;
					for (const Json& binding : bindings)
					{
						std::optional<InputBinding> parsed = binding.is_string() ? InputBinding::Parse(binding.get<std::string>()) : std::nullopt;
						if (parsed)
							list.push_back(*parsed);
						else
							BW_CORE_WARN("Project '{}': input action '{}' has an unknown binding {}", config.Name, action, binding.dump());
					}
				}
			}
		}
		if (auto it = json.find("Import"); it != json.end())
		{
			std::string front = ModelFrontToString(config.ModelFrontFaces);
			JsonRead(*it, "ModelFrontFaces", front);
			if (const std::optional<ModelFront> parsed = ModelFrontFromString(front))
				config.ModelFrontFaces = *parsed;
			else
				BW_CORE_WARN("Project '{}': ModelFrontFaces is \"{}\"; it must be \"-Z\" or \"+Z\"", config.Name, front);
		}
		// The game UI navigates with these, so every project has them.
		InputMap::AddMissingUIActions(config.InputActions);

		SetActive(project);
		BW_CORE_INFO("Opened project '{}' ({})", config.Name, project->m_ProjectDirectory.string());
		return project;
	}

	void Project::ApplyAudioSettings() const
	{
		AudioEngine::ApplyMixer(m_Config.Mixer);
	}

	void Project::ApplyDisplaySettings() const
	{
		if (!Application::HasInstance() || !Application::Get().IsValid())
			return;
		RenderDevice& device = Application::Get().GetRenderDevice();
		device.SetHDRBrightness(m_Config.HDRPeakBrightness, m_Config.HDRUIBrightness);
		device.SetHDR(m_Config.HDR);
	}

	void Project::ApplyInputSettings() const
	{
		InputMap::SetActions(m_Config.InputActions);
	}

	void Project::ApplyImportSettings() const
	{
		AssetManager::SetDefaultModelFront(m_Config.ModelFrontFaces);
		// Imported textures are kept with the project's editor data, so a project being worked on (its
		// editor data exists) imports; an exported game (it has none) loads what it ships with.
		const std::filesystem::path editorData = GetEditorDataDirectory();
		ImportCache::SetDirectory(FileSystem::Exists(editorData) ? editorData / "Imported" : std::filesystem::path());
	}

	bool Project::Save()
	{
		Json json;
		json["Name"] = m_Config.Name;
		json["Engine"] = "MageCap Bellows " BW_VERSION;
		json["Dimension"] = ProjectDimensionToString(m_Config.Dimension);
		json["StartScene"] = m_Config.StartScene;
		json["AssetDirectory"] = m_Config.AssetDirectory;
		Json& runtime = json["Runtime"];
		runtime["WindowWidth"] = m_Config.WindowWidth;
		runtime["WindowHeight"] = m_Config.WindowHeight;
		runtime["Fullscreen"] = m_Config.Fullscreen;
		runtime["FullscreenShortcut"] = m_Config.FullscreenShortcut;
		runtime["VSync"] = m_Config.VSync;
		runtime["HDR"] = m_Config.HDR;
		runtime["HDRPeakBrightness"] = m_Config.HDRPeakBrightness;
		runtime["HDRUIBrightness"] = m_Config.HDRUIBrightness;
		json["UI"]["Theme"] = m_Config.UITheme;
		json["Audio"] = m_Config.Mixer.ToJson();
		json["Accessibility"] = m_Config.AccessibilityDefaults.ToJson();
		json["Import"]["ModelFrontFaces"] = ModelFrontToString(m_Config.ModelFrontFaces);
		Json& actions = json["Input"]["Actions"];
		actions = Json::object();
		for (const auto& [action, bindings] : m_Config.InputActions)
		{
			Json& list = actions[action];
			list = Json::array();
			for (const InputBinding& binding : bindings)
				list.push_back(binding.ToString());
		}

		if (!FileSystem::WriteTextFile(GetProjectFilePath(), json.dump(1, '\t')))
		{
			BW_CORE_ERROR("Failed to save project '{}'", GetProjectFilePath().string());
			return false;
		}
		return true;
	}

}
