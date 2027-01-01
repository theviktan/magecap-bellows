#include "EditorLayer.h"

#include "EditorTheme.h"
#include "EditorUI.h"
#include "IconsLucide.h"
#include "Panels/ConsolePanel.h"
#include "Panels/ContentBrowserPanel.h"
#include "Panels/DebuggerPanel.h"
#include "Panels/InspectorPanel.h"
#include "Panels/SceneHierarchyPanel.h"
#include "Panels/ScriptEditorPanel.h"
#include "Panels/SettingsPanel.h"
#include "Panels/ProfilerPanel.h"
#include "Panels/StatisticsPanel.h"
#include "Panels/StateMachinePanel.h"
#include "Panels/EffectPanel.h"
#include "Panels/TimelinePanel.h"
#include "Panels/TilePalettePanel.h"
#include "PathEditing.h"
#include "ProjectManager.h"
#include "View2D.h"

#include "Bellows/Asset/AssetDatabase.h"
#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/ShaderParameterFiles.h"
#include "Bellows/Asset/TextureImport.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Core/BuildInfo.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/Input.h"
#include "Bellows/Core/InputMap.h"
#include "Bellows/Core/PlayerControls.h"
#include "Bellows/Core/Platform.h"
#include "Bellows/Core/Process.h"
#include "Bellows/Core/Profiler.h"
#include "Bellows/ImGui/ImGuiRenderer.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Navigation/SceneNavigation.h"
#include "Bellows/Scene/SceneLightProbes.h"
#include "Bellows/Physics/PhysicsWorld.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Scene/AnimatorSystem.h"
#include "Bellows/Scene/EffectSystem.h"
#include "Bellows/Scene/PathSystem.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scene/TileMapSystem.h"
#include "Bellows/Scene/SpriteSystem.h"
#include "Bellows/Scripting/PythonWatchdog.h"
#include "Bellows/Scripting/ScriptApi.h"
#include "Bellows/Scripting/ScriptEngine.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>
#include <ImGuizmo.h>

#include <algorithm>
#include <chrono>

namespace Bellows {

	EditorLayer* EditorLayer::s_Instance = nullptr;

	namespace {

		glm::vec4 Rgba(ImU32 color)
		{
			const ImVec4 v = ImGui::ColorConvertU32ToFloat4(color);
			return glm::vec4(v.x, v.y, v.z, v.w);
		}

		// Asset path for an absolute or project-relative input.
		std::string ToAssetPath(const std::string& path)
		{
			const std::filesystem::path candidate(reinterpret_cast<const char8_t*>(path.c_str()));
			if (candidate.is_absolute())
			{
				const std::string relative = AssetManager::GetAssetPath(candidate);
				return relative.empty() ? path : relative;
			}
			return path;
		}

	}

	EditorLayer::EditorLayer(EditorOptions options)
		: Layer("EditorLayer"), m_Options(std::move(options))
	{
		s_Instance = this;
	}

	EditorLayer::~EditorLayer()
	{
		if (s_Instance == this)
			s_Instance = nullptr;
	}

	void EditorLayer::OnAttach()
	{
		m_Settings = EditorSettings::Load();
		if (!EditorSettings::WriteInstallInfo(Platform::GetExecutableDirectory()))
			BW_CORE_WARN("Could not write Install.json; other tools will not find this editor automatically");
		if (m_Options.AgentServerPort != 0)
			m_Settings.AgentServerPort = m_Options.AgentServerPort;

		Application& application = Application::Get();
		float scale = m_Settings.UIScale;
		if (scale <= 0.0f)
			scale = application.GetWindow() ? application.GetWindow()->GetContentScale() : 1.0f;
		Theme::Apply(Platform::GetExecutableDirectory() / "Resources", scale);

		ImGuiIO& io = ImGui::GetIO();
		io.ConfigWindowsMoveFromTitleBarOnly = true;
		io.ConfigDragClickToInputText = true;
		m_LayoutPath = EditorSettings::GetConfigDirectory() / "EditorLayout.ini";
		if (!m_Options.Headless && FileSystem::Exists(m_LayoutPath))
		{
			ImGui::LoadIniSettingsFromDisk(m_LayoutPath.string().c_str());
			m_LayoutInitialized = true;
		}

		m_ViewportRenderer = CreateScope<SceneRenderer>();
		// Screenshots are the SDR picture, also with HDR on.
		m_ViewportRenderer->SetKeepSDRImage(true);
		m_ViewportRenderer->SetGpuTimingName("Viewport");
		m_Camera.SetFlySpeed(m_Settings.CameraSpeed);

		m_HierarchyPanel = CreateScope<SceneHierarchyPanel>(*this);
		m_InspectorPanel = CreateScope<InspectorPanel>(*this);
		m_ContentBrowserPanel = CreateScope<ContentBrowserPanel>(*this);
		m_ConsolePanel = CreateScope<ConsolePanel>(*this);
		m_SettingsPanel = CreateScope<SettingsPanel>(*this);
		m_StatisticsPanel = CreateScope<StatisticsPanel>(*this);
		m_ProfilerPanel = CreateScope<ProfilerPanel>();
		m_ScriptEditorPanel = CreateScope<ScriptEditorPanel>(*this);
		m_DebuggerPanel = CreateScope<DebuggerPanel>(*this);
		m_TilePalettePanel = CreateScope<TilePalettePanel>(*this);
		m_StateMachinePanel = CreateScope<StateMachinePanel>(*this);
		m_TimelinePanel = CreateScope<TimelinePanel>(*this);
		m_EffectPanel = CreateScope<EffectPanel>(*this);
		// Linear: the UI draws texture values as they are, so decoding sRGB here would darken the icons.
		const std::filesystem::path iconFolder = Platform::GetExecutableDirectory() / "Resources" / "Icons";
		if (FileSystem::Exists(iconFolder / "Bellows.png"))
			m_Logo = Texture2D::LoadFromFile(iconFolder / "Bellows.png", TextureColorSpace::Linear);
		if (FileSystem::Exists(iconFolder / "ForgeScript.png"))
			m_ForgeScriptIcon = Texture2D::LoadFromFile(iconFolder / "ForgeScript.png", TextureColorSpace::Linear);
		m_ProjectManager = CreateScope<ProjectManager>(*this);

		// The daily look for a new version; never in automation or headless runs, which must not reach the network.
		if (!m_Options.Headless && m_Options.StartupScript.empty()
			&& UpdateLogic::IsCheckDue(m_Settings.CheckForUpdates, m_Settings.LastUpdateCheck, EditorSettings::Now()))
			CheckForUpdates(false);

		// A script stops inside the game's update; the game pauses once that update has finished. A stop
		// with a message (a condition or log message that couldn't be worked out) also goes to the Console.
		m_ScriptDebugger.SetStopCallback([this](const ForgeScript::DebugStop& stop)
		{
			if (!stop.Message.empty())
				BW_WARN("{} line {}: {}", stop.File, stop.Line, stop.Message);
			m_DebugStopPending = true;
		});
		m_ScriptDebugger.Connect(ScriptEngine::GetForgeScriptRuntime());

		Scripting::SetStartedFromEditor(true);
		ScriptEngine::SetQuitHandler([this](int exitCode)
		{
			// Games quitting during play mode just stop playing; automation can quit the editor.
			if (m_SceneState != SceneState::Edit)
				Application::Get().SubmitToMainThread([this] { Stop(); });
			else
				RequestExit(exitCode);
		});
		ScriptEngine::SetScreenshotHandler([this] { return CaptureGameView(); });
		// Scripts see the editor's HDR but can't switch it: the editor follows Project Settings.
		Scripting::SetHDRDevice(&Application::Get().GetRenderDevice(), false);
		ScriptEngine::SetLoadSceneHandler([this](const std::string& path)
		{
			if (!AssetManager::Exists(path))
				return false;
			if (m_SceneState != SceneState::Edit)
				m_PendingSceneLoad = path;
			else
				Application::Get().SubmitToMainThread([this, path] { OpenScene(path); });
			return true;
		});

		if (!m_Options.ProjectPath.empty())
			OpenProject(m_Options.ProjectPath);

		if (!m_Options.DisableAgentServer && m_Settings.AgentServerEnabled)
			StartAgentServer();

		m_StartupScriptPending = !m_Options.StartupScript.empty();
		UpdateWindowTitle();
	}

	void EditorLayer::OnDetach()
	{
		if (m_SceneState != SceneState::Edit)
			Stop();
		StopGameWindow();
		m_ScriptEditorPanel->SaveAll();
		m_AgentServer.Stop();
		SaveLayout();
		m_Settings.CameraSpeed = m_Camera.GetFlySpeed();
		m_Settings.Save();

		ScriptEngine::SetQuitHandler(nullptr);
		ScriptEngine::SetLoadSceneHandler(nullptr);
		ScriptEngine::SetScreenshotHandler(nullptr);
		Scripting::SetHDRDevice(nullptr, false);
		Scripting::SetStartedFromEditor(false);
		ScriptEngine::SetContextScene(nullptr);
		m_ScriptDebugger.Connect(nullptr);
		m_ScriptDebugger.SetStopCallback(nullptr);

		m_HierarchyPanel.reset();
		m_InspectorPanel.reset();
		m_ContentBrowserPanel.reset();
		m_ConsolePanel.reset();
		m_SettingsPanel.reset();
		m_StatisticsPanel.reset();
		m_ProfilerPanel.reset();
		m_DebuggerPanel.reset();
		m_TilePalettePanel.reset();
		m_StateMachinePanel.reset();
		m_TimelinePanel.reset();
		m_EffectPanel.reset();
		m_Logo.reset();
		m_ForgeScriptIcon.reset();
		m_RuntimeScene.reset();
		m_EditorScene.reset();
		m_ScreenshotRenderer.reset();
		m_ViewportRenderer.reset();
		Project::SetActive(nullptr);
	}

	void EditorLayer::SaveLayout()
	{
		if (m_Options.Headless || !ImGui::GetCurrentContext())
			return;
		FileSystem::CreateDirectories(m_LayoutPath.parent_path());
		ImGui::SaveIniSettingsToDisk(m_LayoutPath.string().c_str());
	}

	// -------------------------------------------------------------------------
	// Project and scene management
	// -------------------------------------------------------------------------

	bool EditorLayer::NewProject(const std::filesystem::path& directory, const std::string& name, ProjectTemplate kind, ProjectDimension dimension)
	{
		if (m_SceneState != SceneState::Edit)
			Stop();
		Ref<Project> project = Project::Create(directory, name, dimension, kind);
		if (!project)
			return false;
		return OpenProject(project->GetProjectFilePath());
	}

	void EditorLayer::CloseProject()
	{
		if (!m_Project)
			return;
		if (m_SceneState != SceneState::Edit)
			Stop();
		StopGameWindow();
		m_ScriptEditorPanel->SaveAll();
		m_ScriptEditorPanel->CloseAll();
		// Breakpoints name the project's scripts.
		m_ScriptDebugger.ClearBreakpoints();
		SaveLayout();

		m_Selection.clear();
		m_UndoHistory.Clear();
		m_PrefabMode.reset();
		m_PrefabWatcher.Stop();
		m_ShaderWatcher.Stop();
		ScriptEngine::SetContextScene(nullptr);
		m_RuntimeScene.reset();
		m_EditorScene.reset();
		m_PendingSceneLoad.reset();
		m_ScenePath.clear();
		m_CurrentSnapshot.clear();
		m_SavedSnapshot.clear();
		m_Project.reset();
		Project::SetActive(nullptr);
		InputMap::SetActions({});
		m_ProjectManager->Invalidate();
		UpdateWindowTitle();
		BW_INFO("Closed the project");
	}

	bool EditorLayer::OpenProject(const std::filesystem::path& path)
	{
		if (m_SceneState != SceneState::Edit)
			Stop();
		m_ScriptEditorPanel->SaveAll();

		Ref<Project> project = Project::Load(path);
		if (!project)
		{
			m_DialogMessage = "Could not open the project at '" + path.string() + "'.";
			return false;
		}
		m_Project = project;
		m_PrefabMode.reset();
		m_Settings.AddRecentProject(project->GetProjectFilePath().string(), EditorSettings::Now());
		m_ProjectManager->Invalidate();
		m_Settings.Save();
		FileSystem::CreateDirectories(project->GetEditorDataDirectory());

		m_ContentBrowserPanel->SetCurrentDirectory(project->GetAssetDirectory());
		m_ScriptEditorPanel->CloseAll();
		project->ApplyAudioSettings();
		project->ApplyInputSettings();
		project->ApplyImportSettings();
		project->ApplyDisplaySettings();
		// IDs found in another project's files mean nothing here, nor its expanded prefabs.
		AssetDatabase::Clear();
		PrefabInstances::ClearCache();
		m_PrefabWatcher.Start(project->GetAssetDirectory(), { ".bprefab" });
		m_PrefabWatchElapsed = 0.0f;
		m_ShaderWatcher.Start(project->GetAssetDirectory(), { ".bshader" });
		m_ShaderWatchElapsed = 0.0f;
		// A 2D project opens in the 2D view, a 3D one in the 3D view (before the scene frames its camera).
		m_Camera.Set2D(project->GetConfig().Dimension == ProjectDimension::TwoD);

		const std::string startScene = project->GetConfig().StartScene;
		if (!startScene.empty() && AssetManager::Exists(startScene))
			OpenScene(startScene);
		else
			NewScene("Main");
		return true;
	}

	void EditorLayer::NewScene(const std::string& name)
	{
		if (m_PrefabMode)
		{
			m_DialogMessage = "Go back to the scene first: Back to Scene, in the bar over the view.";
			return;
		}
		// A bake in progress belongs to the scene being replaced.
		CancelGIBake();
		if (m_SceneState != SceneState::Edit)
			Stop();
		m_TimelinePanel->EndPreview(false);

		m_EditorScene = CreateRef<Scene>(name);
		Entity camera = m_EditorScene->CreateEntity("Main Camera");
		if (m_Project && m_Project->GetConfig().Dimension == ProjectDimension::TwoD)
		{
			// A 2D project's new scene: just a 2D camera, at the middle of the world.
			camera.AddComponent<CameraComponent>().OrthographicSize = 10.0f;
			camera.AddComponent<Camera2DComponent>();
		}
		else
		{
			camera.AddComponent<CameraComponent>();
			camera.GetTransform().Translation = { 0.0f, 2.5f, 7.0f };
			camera.GetTransform().SetRotationEuler(glm::radians(glm::vec3(-15.0f, 0.0f, 0.0f)));
			Entity sun = m_EditorScene->CreateEntity("Sun");
			sun.AddComponent<DirectionalLightComponent>();
			sun.GetTransform().SetRotationEuler(glm::radians(glm::vec3(-50.0f, 70.0f, 0.0f)));
			m_EditorScene->CreateEntity("Sky").AddComponent<SkyLightComponent>();
		}

		m_ScenePath.clear();
		ResetEditorStateForScene();
		m_SavedSnapshot.clear();	// Unsaved until written to disk
	}

	bool EditorLayer::OpenScene(const std::string& path)
	{
		if (m_PrefabMode)
		{
			m_DialogMessage = "Go back to the scene first: Back to Scene, in the bar over the view.";
			return false;
		}
		// A bake in progress belongs to the scene being replaced.
		CancelGIBake();
		if (m_SceneState != SceneState::Edit)
			Stop();
		m_TimelinePanel->EndPreview(false);

		const std::string assetPath = ToAssetPath(path);
		Ref<Scene> scene = CreateRef<Scene>();
		if (!SceneSerializer::Deserialize(*scene, AssetManager::GetAbsolutePath(assetPath)))
		{
			m_DialogMessage = "Could not open the scene '" + assetPath + "'.";
			return false;
		}
		m_EditorScene = scene;
		m_ScenePath = assetPath;
		ResetEditorStateForScene();
		BW_INFO("Opened scene '{}'", assetPath);
		return true;
	}

	void EditorLayer::ResetEditorStateForScene()
	{
		// Terrain changes that weren't saved are let go with the scene: the files load again as they are.
		m_TerrainStroke.Cancel();
		m_VoxelStroke.Cancel();
		for (const std::string& path : m_UnsavedTerrains)
			AssetManager::Invalidate(path);
		m_UnsavedTerrains.clear();
		for (const std::string& path : m_UnsavedVoxels)
			AssetManager::Invalidate(path);
		m_UnsavedVoxels.clear();
		m_Selection.clear();
		m_UndoHistory.Clear();
		m_CurrentSnapshot = SerializeEditorScene();
		m_SavedSnapshot = m_CurrentSnapshot;
		ScriptEngine::SetContextScene(m_EditorScene.get());

		// Frame the scene's primary camera view, so the first look matches the game.
		RenderCamera gameCamera;
		const Entity gameCameraEntity = m_EditorScene->GetPrimaryCameraEntity();
		if (gameCameraEntity && gameCameraEntity.HasComponent<Camera2DComponent>() && m_EditorScene->GetPrimaryCamera(16.0f / 9.0f, gameCamera))
		{
			// A 2D camera: what it shows, a little larger so its edges are in view.
			const glm::vec2 center = glm::vec2(glm::inverse(gameCamera.View)[3]);
			const float height = 2.0f / std::max(std::abs(gameCamera.Projection[1][1]), 1e-6f);
			m_Camera.Frame2D(center, height * 1.15f);
		}
		else if (m_EditorScene->GetPrimaryCamera(16.0f / 9.0f, gameCamera))
		{
			const glm::mat4 world = glm::inverse(gameCamera.View);
			const glm::vec3 position = glm::vec3(world[3]);
			const glm::vec3 forward = -glm::normalize(glm::vec3(world[2]));
			m_Camera.SetPose(position + forward * -2.0f + glm::vec3(0.0f, 1.0f, 0.0f), position + forward * 8.0f);
		}
		UpdateWindowTitle();
	}

	bool EditorLayer::SaveScene()
	{
		if (!m_EditorScene || !m_Project)
			return false;
		// Ctrl+S in prefab mode saves the prefab.
		if (m_PrefabMode)
		{
			std::string error;
			if (!SavePrefabMode(error))
				m_DialogMessage = error;
			return error.empty();
		}
		if (m_ScenePath.empty())
		{
			m_DialogPath = "Scenes/" + m_EditorScene->GetName() + ".bscene";
			m_ShowSaveSceneAsDialog = true;
			return false;
		}
		return SaveSceneAs(m_ScenePath);
	}

	bool EditorLayer::SaveSceneAs(const std::string& path)
	{
		if (!m_EditorScene || !m_Project)
			return false;
		if (m_PrefabMode)
		{
			m_DialogMessage = "Go back to the scene first: Back to Scene, in the bar over the view.";
			return false;
		}
		// A timeline's previewed pose isn't saved.
		m_TimelinePanel->EndPreview();

		std::string assetPath = ToAssetPath(path);
		if (std::filesystem::path(assetPath).extension() != ".bscene")
			assetPath += ".bscene";

		const std::string name = std::filesystem::path(assetPath).stem().string();
		if (m_EditorScene->GetName() == "Untitled" || m_ScenePath.empty())
			m_EditorScene->SetName(name);

		if (!SceneSerializer::Serialize(*m_EditorScene, AssetManager::GetAbsolutePath(assetPath)))
		{
			m_DialogMessage = "Could not save the scene to '" + assetPath + "'.";
			return false;
		}
		// Saved under a new name, the scene takes its navmesh and baked GI along.
		if (assetPath != m_ScenePath && m_EditorScene->GetNavMesh())
			SaveSceneNavMesh(*m_EditorScene->GetNavMesh(), AssetManager::GetAbsolutePath(assetPath));
		if (assetPath != m_ScenePath && m_EditorScene->GetLightProbes())
			SaveSceneLightProbes(*m_EditorScene->GetLightProbes(), AssetManager::GetAbsolutePath(assetPath));
		m_ScenePath = assetPath;
		m_CurrentSnapshot = SerializeEditorScene();
		m_SavedSnapshot = m_CurrentSnapshot;
		// Its terrains' ground lives in their own files, saved with it.
		if (!SaveTerrains())
			m_DialogMessage = "The scene was saved, but a terrain file could not be: see the Console.";
		if (!SaveVoxels())
			m_DialogMessage = "The scene was saved, but a voxel terrain file could not be: see the Console.";
		UpdateWindowTitle();
		BW_INFO("Saved scene '{}'", assetPath);
		return true;
	}

	void EditorLayer::OnAssetMoved(const std::string& oldPath, const std::string& newPath)
	{
		if (oldPath.empty() || newPath.empty() || oldPath == newPath)
			return;
		AssetDatabase::Clear();
		std::vector<std::string> errors;
		const std::vector<std::string> changed = AssetDatabase::RewriteReferences(oldPath, newPath, errors);
		for (const std::string& file : changed)
			BW_INFO("'{}' now names '{}' where it was '{}'", file, newPath, oldPath);
		for (const std::string& file : errors)
			BW_ERROR("'{}' names '{}' but couldn't be changed to name '{}': change it by hand", file, oldPath, newPath);
		for (const std::string& script : AssetDatabase::FindScriptMentions(oldPath))
			BW_WARN("The script '{}' names '{}', which is now '{}'. Scripts aren't changed for you: change it there", script, oldPath, newPath);

		// The open scene, as it is and in every undo step, and as it was last saved (the file was just
		// changed the same way), so whether it has unsaved changes stays as it was.
		auto rewrite = [&](std::string& text)
		{
			if (text.empty() || text.find(oldPath) == std::string::npos)
				return false;
			Json json = ParseJson(text);
			if (json.is_discarded() || !AssetDatabase::RewritePaths(json, oldPath, newPath))
				return false;
			text = json.dump();
			return true;
		};
		if (!m_ScenePath.empty() && (m_ScenePath == oldPath || m_ScenePath.starts_with(oldPath + "/")))
		{
			m_ScenePath = newPath + m_ScenePath.substr(oldPath.size());
			UpdateWindowTitle();
		}
		if (m_SceneState != SceneState::Edit || !m_EditorScene)
			return;
		m_UndoHistory.ForEachSnapshot([&](UndoHistory::Snapshot& snapshot) { rewrite(snapshot.SceneJson); });
		rewrite(m_SavedSnapshot);
		std::string current = m_CurrentSnapshot;
		if (rewrite(current))
			LoadSnapshot({ current, m_Selection });
	}

	bool EditorLayer::IsSceneDirty() const
	{
		return m_CurrentSnapshot != m_SavedSnapshot || !m_UnsavedTerrains.empty() || !m_UnsavedVoxels.empty();
	}

	std::string EditorLayer::SerializeEditorScene() const
	{
		if (!m_EditorScene)
			return {};
		Json json = SceneSerializer::SerializeToJson(*m_EditorScene);
		if (IsInEffectMode())
		{
			// The preview turns layers on and off as it plays; as edited and saved, every layer is on.
			if (json.contains("Entities"))
			{
				for (Json& entity : json["Entities"])
				{
					if (entity.contains("EffectLayer"))
						entity.erase("Active");
				}
			}
			json["EffectLength"] = m_PrefabMode->EffectLength;
		}
		return json.dump();
	}

	void EditorLayer::UpdateWindowTitle()
	{
		Window* window = Application::Get().GetWindow();
		if (!window)
			return;
		std::string title = "MageCap Bellows";
		if (m_Project)
		{
			title = m_Project->GetConfig().Name + "  -  ";
			if (m_PrefabMode)
				title += (m_PrefabMode->IsEffect ? "Effect " : "Prefab ") + m_PrefabMode->PrefabPath;
			else
				title += m_ScenePath.empty() ? std::string("Untitled scene") : m_ScenePath;
			if (IsSceneDirty())
				title += " *";
			title += "  -  MageCap Bellows";
		}
		if (window->GetTitle() != title)
			window->SetTitle(title);
	}

	// -------------------------------------------------------------------------
	// Undo
	// -------------------------------------------------------------------------

	void EditorLayer::CommitChange(const std::string& description)
	{
		if (m_SceneState != SceneState::Edit || !m_EditorScene)
			return;
		std::string current = SerializeEditorScene();
		if (current == m_CurrentSnapshot)
			return;
		m_UndoHistory.Push({ std::move(m_CurrentSnapshot), m_Selection, description });
		m_CurrentSnapshot = std::move(current);
		UpdateWindowTitle();
	}

	bool EditorLayer::StartGIBake(std::string& error)
	{
		if (m_GIBake)
		{
			error = "GI is already baking.";
			return false;
		}
		if (m_SceneState != SceneState::Edit || !m_EditorScene)
		{
			error = "Stop the game to bake GI.";
			return false;
		}
		if (m_ScenePath.empty())
		{
			error = "Save the scene first: its baked GI is saved beside it.";
			return false;
		}
		m_GIBake = GIBake::Start(m_EditorScene, error);
		if (!m_GIBake)
			return false;
		BW_INFO("Baking GI for '{}': {} probes, {} of them in the open, and {} reflection probes", m_ScenePath, m_GIBake->GetProbeCount(),
			m_GIBake->GetValidProbeCount(), m_GIBake->GetReflectionProbeCount());
		return true;
	}

	bool EditorLayer::BakeGI(std::string& error)
	{
		if (!StartGIBake(error))
			return false;
		// A script waiting on a bake is making progress, not stuck: keep the Python time limit from stopping it.
		while (!m_GIBake->Step(8))
			Scripting::PythonWatchdog::Restart();
		Scripting::PythonWatchdog::Restart();
		return FinishGIBake(error);
	}

	void EditorLayer::CancelGIBake()
	{
		if (!m_GIBake)
			return;
		m_GIBake.reset();
		BW_INFO("GI bake canceled: the scene keeps the GI it had");
	}

	void EditorLayer::UpdateGIBake()
	{
		if (!m_GIBake)
			return;
		// A share of each frame, so the progress window keeps up.
		const auto start = std::chrono::steady_clock::now();
		while (!m_GIBake->IsDone() && std::chrono::steady_clock::now() - start < std::chrono::milliseconds(40))
			m_GIBake->Step(1);
		if (m_GIBake->IsDone())
		{
			std::string error;
			if (!FinishGIBake(error))
				m_DialogMessage = error;
		}
	}

	bool EditorLayer::FinishGIBake(std::string& error)
	{
		Scope<GIBake> bake = std::move(m_GIBake);
		const Ref<LightProbeData> result = bake->GetResult();
		if (!result)
		{
			error = "The GI bake didn't finish.";
			return false;
		}
		m_EditorScene->SetLightProbes(result);
		if (!SaveSceneLightProbes(*result, AssetManager::GetAbsolutePath(m_ScenePath)))
		{
			error = "The GI was baked but couldn't be saved beside the scene.";
			return false;
		}
		BW_INFO("Baked GI for '{}': {} probes, {} in the open, and {} reflection probes", m_ScenePath, bake->GetProbeCount(),
			bake->GetValidProbeCount(), bake->GetReflectionProbeCount());
		return true;
	}

	void EditorLayer::DrawGIBakeDialog()
	{
		const char* title = "Baking GI";
		if (!m_GIBake)
		{
			if (ImGui::IsPopupOpen(title))
			{
				if (ImGui::BeginPopupModal(title))
				{
					ImGui::CloseCurrentPopup();
					ImGui::EndPopup();
				}
			}
			return;
		}
		const float scale = Theme::GetScale();
		if (!ImGui::IsPopupOpen(title))
			ImGui::OpenPopup(title);
		ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
		ImGui::SetNextWindowSize(ImVec2(420.0f * scale, 0.0f));
		if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize))
			return;
		ImGui::TextUnformatted(m_GIBake->GetStatus().c_str());
		ImGui::ProgressBar(m_GIBake->GetProgress(), ImVec2(-1.0f, 0.0f));
		ImGui::PushTextWrapPos(0.0f);
		UI::TextMuted("Each probe looks around the scene once a bounce. Canceling keeps the GI the scene had.");
		ImGui::PopTextWrapPos();
		if (ImGui::Button("Cancel", ImVec2(120.0f * scale, 0.0f)))
		{
			CancelGIBake();
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}

	bool EditorLayer::BakeNavigation(std::string& error)
	{
		if (m_SceneState != SceneState::Edit || !m_EditorScene)
		{
			error = "Stop the game to bake navigation.";
			return false;
		}
		if (m_ScenePath.empty())
		{
			error = "Save the scene first: its navmesh is saved beside it.";
			return false;
		}
		if (!m_EditorScene->BakeNavigation(error))
			return false;
		if (!SaveSceneNavMesh(*m_EditorScene->GetNavMesh(), AssetManager::GetAbsolutePath(m_ScenePath)))
		{
			error = "The navmesh was baked but couldn't be saved beside the scene.";
			return false;
		}
		const NavMesh& navMesh = *m_EditorScene->GetNavMesh();
		BW_INFO("Baked navigation for '{}': {} tiles, {} polygons, {} links", m_ScenePath, navMesh.GetTileCount(), navMesh.GetPolygonCount(),
			navMesh.GetLinkCount());
		return true;
	}

	void EditorLayer::LoadSnapshot(const UndoHistory::Snapshot& snapshot)
	{
		Ref<Scene> scene = CreateRef<Scene>();
		const Json json = ParseJson(snapshot.SceneJson);
		if (json.is_discarded() || !SceneSerializer::DeserializeFromJson(*scene, json))
		{
			BW_CORE_ERROR("Undo: the stored scene state could not be restored");
			return;
		}
		// The navmesh and baked GI aren't part of the scene's JSON; undo leaves the baked ones in place.
		scene->SetNavMesh(m_EditorScene ? m_EditorScene->GetNavMesh() : nullptr);
		scene->SetLightProbes(m_EditorScene ? m_EditorScene->GetLightProbes() : nullptr);
		m_EditorScene = scene;
		m_CurrentSnapshot = snapshot.SceneJson;
		if (IsInEffectMode() && json.contains("EffectLength") && json["EffectLength"].is_number())
			m_PrefabMode->EffectLength = json["EffectLength"].get<float>();
		m_Selection.clear();
		for (UUID uuid : snapshot.Selection)
		{
			if (m_EditorScene->TryGetEntityByUUID(uuid))
				m_Selection.push_back(uuid);
		}
		ScriptEngine::SetContextScene(m_EditorScene.get());
		UpdateWindowTitle();
	}

	void EditorLayer::Undo()
	{
		if (m_SceneState != SceneState::Edit)
			return;
		m_TimelinePanel->EndPreview(false);
		StopEffectPreview();
		FinishTerrainStroke();
		FinishVoxelStroke();
		const UndoHistory::Snapshot* previous = m_UndoHistory.PeekUndo();
		if (!previous)
			return;
		// The ground a terrain step changed, as it is now, goes to the redo side with the scene.
		UndoHistory::Snapshot current { m_CurrentSnapshot, m_Selection, {}, CaptureTerrainPatches(previous->Terrain), CapturePrefabFiles(previous->PrefabFiles),
			CaptureVoxelFiles(previous->VoxelFiles), CaptureVoxelPatches(previous->VoxelPatches) };
		if (!m_UndoHistory.Undo(current))
			return;
		// A prefab file goes back first, so the scene's copies are made from it.
		RestorePrefabFiles(current.PrefabFiles);
		if (current.SceneJson != m_CurrentSnapshot || !current.PrefabFiles.empty())
			LoadSnapshot(current);
		ApplyTerrainPatches(current.Terrain);
		RestoreVoxelFiles(current.VoxelFiles);
		ApplyVoxelPatches(current.VoxelPatches);
	}

	void EditorLayer::Redo()
	{
		if (m_SceneState != SceneState::Edit)
			return;
		m_TimelinePanel->EndPreview(false);
		StopEffectPreview();
		FinishTerrainStroke();
		FinishVoxelStroke();
		const UndoHistory::Snapshot* next = m_UndoHistory.PeekRedo();
		if (!next)
			return;
		UndoHistory::Snapshot current { m_CurrentSnapshot, m_Selection, {}, CaptureTerrainPatches(next->Terrain), CapturePrefabFiles(next->PrefabFiles),
			CaptureVoxelFiles(next->VoxelFiles), CaptureVoxelPatches(next->VoxelPatches) };
		if (!m_UndoHistory.Redo(current))
			return;
		RestorePrefabFiles(current.PrefabFiles);
		if (current.SceneJson != m_CurrentSnapshot || !current.PrefabFiles.empty())
			LoadSnapshot(current);
		ApplyTerrainPatches(current.Terrain);
		RestoreVoxelFiles(current.VoxelFiles);
		ApplyVoxelPatches(current.VoxelPatches);
	}

	// -------------------------------------------------------------------------
	// Terrain tools
	// -------------------------------------------------------------------------

	void EditorLayer::CommitTerrainStroke(TerrainSculpting::TerrainPatch before, const std::string& description)
	{
		if (m_SceneState != SceneState::Edit || !m_EditorScene)
			return;
		if (Entity entity = m_EditorScene->TryGetEntityByUUID(before.Entity); entity && entity.HasComponent<TerrainComponent>())
			m_UnsavedTerrains.insert(entity.GetComponent<TerrainComponent>().TerrainPath);
		m_UndoHistory.Push({ m_CurrentSnapshot, m_Selection, description, { std::move(before) } });
		UpdateWindowTitle();
	}

	std::vector<TerrainSculpting::TerrainPatch> EditorLayer::CaptureTerrainPatches(const std::vector<TerrainSculpting::TerrainPatch>& like)
	{
		std::vector<TerrainSculpting::TerrainPatch> now;
		for (const TerrainSculpting::TerrainPatch& patch : like)
		{
			Entity entity = m_EditorScene ? m_EditorScene->TryGetEntityByUUID(patch.Entity) : Entity();
			if (TerrainData* data = entity ? m_EditorScene->GetTerrainData(entity) : nullptr)
				now.push_back(TerrainSculpting::TerrainPatch::Capture(patch.Entity, *data, patch.Region));
		}
		return now;
	}

	void EditorLayer::ApplyTerrainPatches(const std::vector<TerrainSculpting::TerrainPatch>& patches)
	{
		for (const TerrainSculpting::TerrainPatch& patch : patches)
		{
			Entity entity = m_EditorScene ? m_EditorScene->TryGetEntityByUUID(patch.Entity) : Entity();
			TerrainData* data = entity ? m_EditorScene->GetTerrainData(entity) : nullptr;
			if (!data)
				continue;
			patch.Apply(*data);
			m_UnsavedTerrains.insert(entity.GetComponent<TerrainComponent>().TerrainPath);
		}
		UpdateWindowTitle();
	}

	void EditorLayer::FinishTerrainStroke()
	{
		if (!m_TerrainStroke.IsActive())
			return;
		const TerrainSculpting::TerrainTool tool = m_TerrainStroke.GetTool();
		if (std::optional<TerrainSculpting::TerrainPatch> before = m_TerrainStroke.End())
		{
			const char* description = tool == TerrainSculpting::TerrainTool::Paint ? "Paint terrain"
				: tool == TerrainSculpting::TerrainTool::Holes ? "Cut terrain holes"
				: tool == TerrainSculpting::TerrainTool::FillHoles ? "Fill terrain holes" : "Sculpt terrain";
			CommitTerrainStroke(std::move(*before), description);
		}
	}

	bool EditorLayer::SaveTerrains()
	{
		bool saved = true;
		for (auto it = m_UnsavedTerrains.begin(); it != m_UnsavedTerrains.end();)
		{
			const Ref<TerrainData> data = AssetManager::FindLoadedTerrain(*it);
			if (data && !AssetManager::SaveTerrain(data, *it))
			{
				saved = false;
				++it;
				continue;
			}
			it = m_UnsavedTerrains.erase(it);
		}
		return saved;
	}

	bool EditorLayer::SaveVoxels()
	{
		bool saved = true;
		for (auto it = m_UnsavedVoxels.begin(); it != m_UnsavedVoxels.end();)
		{
			const Ref<VoxelData> data = AssetManager::GetVoxels(*it);
			if (data && !AssetManager::SaveVoxels(data, *it))
			{
				saved = false;
				++it;
				continue;
			}
			it = m_UnsavedVoxels.erase(it);
		}
		return saved;
	}

	std::vector<std::pair<std::string, std::vector<uint8_t>>> EditorLayer::CaptureVoxelFiles(
		const std::vector<std::pair<std::string, std::vector<uint8_t>>>& like) const
	{
		std::vector<std::pair<std::string, std::vector<uint8_t>>> files;
		for (const auto& [path, bytes] : like)
		{
			const Ref<VoxelData> data = AssetManager::GetVoxels(path);
			files.emplace_back(path, data ? data->Serialize() : std::vector<uint8_t>());
		}
		return files;
	}

	void EditorLayer::RestoreVoxelFiles(const std::vector<std::pair<std::string, std::vector<uint8_t>>>& files)
	{
		for (const auto& [path, bytes] : files)
		{
			// Put back into the loaded grid itself, which every Voxel Terrain showing the file draws.
			const Ref<VoxelData> data = AssetManager::GetVoxels(path);
			std::string error;
			const Ref<VoxelData> stored = bytes.empty() ? nullptr : VoxelData::Deserialize(bytes, error);
			if (!data || !stored)
			{
				BW_ERROR("Undo couldn't put the voxels of '{}' back", path);
				continue;
			}
			data->CopyFrom(*stored);
			m_UnsavedVoxels.insert(path);
		}
		UpdateWindowTitle();
	}

	std::string EditorLayer::EnsureVoxelFile(Entity entity)
	{
		VoxelTerrainComponent& terrain = entity.GetComponent<VoxelTerrainComponent>();
		if (!terrain.VoxelPath.empty())
			return terrain.VoxelPath;
		// Named after the entity, with what a file name can't hold left out; it starts as the grid shown now.
		std::string name;
		for (char c : entity.GetName())
		{
			if (std::isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '-' || c == '_')
				name += c;
		}
		if (name.empty())
			name = "Voxel Terrain";
		std::string path = "Voxels/" + name + ".bvoxel";
		for (int n = 2; AssetManager::Exists(path); n++)
			path = "Voxels/" + name + " " + std::to_string(n) + ".bvoxel";
		FileSystem::CreateDirectories(AssetManager::GetAbsolutePath("Voxels"));
		const VoxelData* shown = m_EditorScene->GetVoxelData(entity);
		if (!shown || !AssetManager::SaveVoxels(shown->Clone(), path))
		{
			BW_ERROR("Couldn't make the voxel terrain file '{}'", path);
			return {};
		}
		terrain.VoxelPath = path;
		return path;
	}

	std::vector<VoxelSculpting::VoxelPatch> EditorLayer::CaptureVoxelPatches(const std::vector<VoxelSculpting::VoxelPatch>& like) const
	{
		std::vector<VoxelSculpting::VoxelPatch> now;
		for (const VoxelSculpting::VoxelPatch& patch : like)
		{
			if (const Ref<VoxelData> data = AssetManager::GetVoxels(patch.Path))
				now.push_back(patch.CaptureLike(*data));
		}
		return now;
	}

	void EditorLayer::ApplyVoxelPatches(const std::vector<VoxelSculpting::VoxelPatch>& patches)
	{
		for (const VoxelSculpting::VoxelPatch& patch : patches)
		{
			const Ref<VoxelData> data = AssetManager::GetVoxels(patch.Path);
			if (!data)
			{
				BW_ERROR("Undo couldn't put the voxels of '{}' back", patch.Path);
				continue;
			}
			patch.Apply(*data);
			m_UnsavedVoxels.insert(patch.Path);
		}
		UpdateWindowTitle();
	}

	void EditorLayer::FinishVoxelStroke()
	{
		if (!m_VoxelStroke.IsActive())
			return;
		const VoxelSculpting::VoxelTool tool = m_VoxelStroke.GetTool();
		Entity entity = m_EditorScene ? m_EditorScene->TryGetEntityByUUID(m_VoxelStroke.GetEntity()) : Entity();
		const VoxelTerrainComponent* terrain = entity ? entity.TryGetComponent<VoxelTerrainComponent>() : nullptr;
		const Ref<VoxelData> data = terrain && !terrain->VoxelPath.empty() ? AssetManager::GetVoxels(terrain->VoxelPath) : nullptr;
		if (m_SceneState != SceneState::Edit || !data)
		{
			m_VoxelStroke.Cancel();
			return;
		}
		std::optional<VoxelSculpting::VoxelPatch> before = m_VoxelStroke.End(*data);
		if (!before)
			return;
		m_UnsavedVoxels.insert(before->Path);
		// "Place voxel", "Dig voxels", "Box of voxels"...
		const std::string name = VoxelSculpting::VoxelToolName(tool);
		const std::string description = tool == VoxelSculpting::VoxelTool::Place || tool == VoxelSculpting::VoxelTool::Remove ? name + " voxel"
			: tool == VoxelSculpting::VoxelTool::Box ? "Box of voxels" : name + " voxels";
		m_UndoHistory.Push({ m_CurrentSnapshot, m_Selection, description, {}, {}, {}, { std::move(*before) } });
		UpdateWindowTitle();
	}

	bool EditorLayer::SculptVoxels(Entity entity, VoxelSculpting::VoxelTool tool, const std::vector<std::pair<glm::vec3, glm::vec3>>& rays,
		const VoxelSculpting::BrushSettings& brush)
	{
		if (m_SceneState != SceneState::Edit || !m_EditorScene || !entity || !entity.HasComponent<VoxelTerrainComponent>() || rays.empty()
			|| tool == VoxelSculpting::VoxelTool::Select)
			return false;
		FinishVoxelStroke();
		// Edits made before it stay their own undo step; the file the stroke changes is made first.
		CommitChange("Edit");
		const std::string path = EnsureVoxelFile(entity);
		const Ref<VoxelData> data = path.empty() ? nullptr : AssetManager::GetVoxels(path);
		if (!data)
			return false;
		CommitChange("Make voxel terrain file");
		const VoxelTerrainComponent& terrain = entity.GetComponent<VoxelTerrainComponent>();
		const VoxelSculpting::GridPlace place = VoxelSculpting::GridPlace::Make(m_EditorScene->GetWorldTransform(entity),
			terrain.GetGridOrigin(data->GetSize()), terrain.VoxelSize);
		const bool smooth = terrain.Style == VoxelStyle::Smooth;
		const size_t before = m_UndoHistory.GetUndoCount();
		for (const auto& [origin, direction] : rays)
		{
			const std::optional<VoxelSculpting::VoxelHit> hit = m_VoxelStroke.IsActive() && VoxelSculpting::KeepsToStartPlane(tool)
				? m_VoxelStroke.OnStartPlane(place, origin, direction) : VoxelSculpting::RayToVoxels(*data, place, origin, direction);
			if (!hit)
				continue;
			if (!m_VoxelStroke.IsActive())
				m_VoxelStroke.Begin(tool, entity.GetUUID(), path, *hit, brush);
			m_VoxelStroke.Step(*data, *hit, brush, brush.Radius / place.MetersPerVoxel, smooth, 1.0f / 60.0f);
		}
		FinishVoxelStroke();
		return m_UndoHistory.GetUndoCount() != before;
	}

	bool EditorLayer::GenerateVoxelTerrain(Entity entity, const VoxelGenerateSettings& settings)
	{
		if (m_SceneState != SceneState::Edit || !m_EditorScene || !m_Project || !entity || !entity.HasComponent<VoxelTerrainComponent>())
			return false;
		// Edits made before it stay their own undo step.
		CommitChange("Edit");
		const std::string before = m_CurrentSnapshot;
		VoxelTerrainComponent& terrain = entity.GetComponent<VoxelTerrainComponent>();
		if (EnsureVoxelFile(entity).empty())
			return false;
		// The file's loaded grid, which the terrain shows; one that can't be read isn't written over.
		const Ref<VoxelData> data = AssetManager::GetVoxels(terrain.VoxelPath);
		if (!data)
		{
			m_DialogMessage = "'" + terrain.VoxelPath + "' couldn't be read, so nothing was generated: see the Console.";
			return false;
		}
		std::vector<std::pair<std::string, std::vector<uint8_t>>> files { { terrain.VoxelPath, data->Serialize() } };
		VoxelGenerator::Generate(*data, settings, static_cast<int>(terrain.Materials.size()), terrain.Style == VoxelStyle::Smooth);
		m_UnsavedVoxels.insert(terrain.VoxelPath);
		m_UndoHistory.Push({ before, m_Selection, "Generate voxel terrain", {}, {}, std::move(files) });
		m_CurrentSnapshot = SerializeEditorScene();
		UpdateWindowTitle();
		return true;
	}

	bool EditorLayer::SculptTerrain(Entity entity, TerrainSculpting::TerrainTool tool, const std::vector<glm::vec3>& points,
		const TerrainSculpting::BrushSettings& brush)
	{
		if (m_SceneState != SceneState::Edit || !m_EditorScene || !entity || points.empty() || tool == TerrainSculpting::TerrainTool::Select)
			return false;
		const TerrainComponent* terrain = entity.TryGetComponent<TerrainComponent>();
		if (!terrain || terrain->TerrainPath.empty())
			return false;
		FinishTerrainStroke();
		TerrainData* data = m_EditorScene->GetTerrainData(entity);
		const glm::mat4 world = m_EditorScene->GetWorldTransform(entity);
		m_TerrainStroke.Begin(tool, entity.GetUUID(), *data, terrain->Size, world, points.front());
		for (const glm::vec3& point : points)
			m_TerrainStroke.Step(*data, terrain->Size, world, point, brush, 1.0f / 60.0f);
		const size_t before = m_UndoHistory.GetUndoCount();
		FinishTerrainStroke();
		return m_UndoHistory.GetUndoCount() != before;
	}

	bool EditorLayer::CreateTerrainFile(Entity entity, uint32_t resolution)
	{
		if (m_SceneState != SceneState::Edit || !m_Project || !entity || !entity.HasComponent<TerrainComponent>())
			return false;
		// Named after the entity, with what a file name can't hold left out.
		std::string name;
		for (char c : entity.GetName())
		{
			if (std::isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '-' || c == '_')
				name += c;
		}
		if (name.empty())
			name = "Terrain";
		std::string path = "Terrains/" + name + ".bterrain";
		for (int n = 2; AssetManager::Exists(path); n++)
			path = "Terrains/" + name + " " + std::to_string(n) + ".bterrain";
		FileSystem::CreateDirectories(AssetManager::GetAbsolutePath("Terrains"));
		if (!AssetManager::SaveTerrain(CreateRef<TerrainData>(resolution), path))
			return false;
		entity.GetComponent<TerrainComponent>().TerrainPath = path;
		CommitChange("Create terrain file");
		return true;
	}

	// -------------------------------------------------------------------------
	// Play mode
	// -------------------------------------------------------------------------

	void EditorLayer::Play()
	{
		if (!m_EditorScene || m_SceneState != SceneState::Edit)
			return;
		// Each play starts with the project's UI theme; a theme a script set in the last play is gone.
		Scene::ResetGameUITheme();
		if (m_PrefabMode)
		{
			m_DialogMessage = "A prefab can't be played on its own: go back to the scene to play.";
			return;
		}
		// The game starts from the scene as it is, not as a timeline's preview shows it.
		m_TimelinePanel->EndPreview();
		FinishTerrainStroke();
		FinishVoxelStroke();
		CommitChange("Edit");
		// Scripts load from disk, so the game runs what is in the Script Editor.
		m_ScriptEditorPanel->SaveAll();
		// Every play starts from the project's mixer, whatever the last session's scripts changed.
		m_Project->ApplyAudioSettings();
		m_Project->ApplyInputSettings();
		m_Project->ApplyImportSettings();
		// The player's accessibility choices and controls from earlier plays (saved in the game's user folder,
		// as an exported game keeps them), over the project's. After the input settings, which put the
		// project's actions back.
		Accessibility::BeginPlay(m_Project->GetConfig().AccessibilityDefaults, Accessibility::GetPlayerFile(Scripting::GetUserFolder()));
		PlayerControls::BeginPlay(m_Project->GetConfig().InputActions, PlayerControls::GetPlayerFile(Scripting::GetUserFolder()));

		m_RuntimeScene = Scene::Copy(m_EditorScene);
		m_RuntimeScene->OnViewportResize(static_cast<uint32_t>(m_ViewportSize.x), static_cast<uint32_t>(m_ViewportSize.y));
		m_SceneState = SceneState::Play;
		Input::ResetState();
		ScriptEngine::ResetErrorCount();
		m_RuntimeScene->OnRuntimeStart();
		// Saving a script during play swaps in its new code (hot reload).
		m_ScriptWatcher.Start(m_Project->GetAssetDirectory(), { ".py", ".forge" });
		m_ScriptWatchElapsed = 0.0f;
		BW_INFO("Play mode started");
	}

	void EditorLayer::PlayInPreferredMode()
	{
		if (m_Settings.PlayInGameWindow)
			PlayInGameWindow(false);
		else
			Play();
	}

	bool EditorLayer::PlayInGameWindow(bool startScene, bool headless, uint64_t frames)
	{
		m_TimelinePanel->EndPreview();
		if (!m_Project || !m_EditorScene)
			return false;
		if (m_PrefabMode)
		{
			m_DialogMessage = "A prefab can't be played on its own: go back to the scene to play.";
			return false;
		}
		// One game at a time.
		if (m_SceneState != SceneState::Edit)
			Stop();
		// The game loads scripts from disk, so it runs what is in the Script Editor.
		m_ScriptEditorPanel->SaveAll();

		const ProjectConfig& config = m_Project->GetConfig();
		GameWindowSession::Options options;
		options.RuntimeProgram = Platform::GetExecutableDirectory() / ("BellowsRuntime" + Platform::GetExecutableExtension());
		options.ProjectFile = m_Project->GetProjectFilePath();
		options.Title = config.Name + " (DEBUG)";
		options.Headless = headless;
		options.Frames = frames;
		// The open scene plays as it is in the editor, unsaved changes included.
		if (!startScene || m_ScenePath == config.StartScene)
		{
			const std::filesystem::path sceneFile = m_Project->GetEditorDataDirectory() / "PlayScene.bscene";
			std::error_code error;
			std::filesystem::create_directories(sceneFile.parent_path(), error);
			if (!SceneSerializer::Serialize(*m_EditorScene, sceneFile))
			{
				BW_ERROR("Could not save the scene for the game window to '{}'", sceneFile.string());
				return false;
			}
			options.SceneFile = sceneFile;
		}
		if (m_ScriptDebugger.GetBreakpointCount() > 0)
			BW_WARN("Breakpoints stop the game only when it plays in the editor viewport (Game > Play in Editor Viewport)");
		return m_GameWindow.Start(options);
	}

	void EditorLayer::StopGameWindow()
	{
		m_GameWindow.Stop();
	}

	void EditorLayer::Stop()
	{
		if (m_SceneState == SceneState::Edit)
			return;
		Scene::ResetGameUITheme();
		m_ScriptWatcher.Stop();
		// The runtime ends a stop when play stops (the held code does not go on).
		m_DebugStopPending = false;
		m_PausedByDebugger = false;
		if (m_RuntimeScene)
		{
			// Like 'when destroyed', 'game quitting' runs to the end: code held at a breakpoint does not go
			// on, and the handlers do not stop at breakpoints.
			m_ScriptDebugger.EndSession();
			Scripting::EmitGameQuitting();
			m_RuntimeScene->OnRuntimeStop();
		}
		m_RuntimeScene.reset();
		// After the game's quitting handlers, which still see the player's settings and controls, as an
		// exported game's do.
		if (const Ref<Project> project = Project::GetActive())
		{
			Accessibility::EndPlay(project->GetConfig().AccessibilityDefaults);
			PlayerControls::EndPlay(project->GetConfig().InputActions);
		}
		m_SceneState = SceneState::Edit;
		m_PendingSceneLoad.reset();
		// A game's bellows.set_python_time_limit lasts for its play only; the Console gets the editor's again.
		Scripting::PythonWatchdog::ResetTimeLimit();
		Input::ResetState();
		ScriptEngine::SetContextScene(m_EditorScene.get());
		// What only the game used (scenes it loaded, models its scripts chose), so each play starts as lean.
		Scene::RequestFreeUnusedAssets();

		std::erase_if(m_Selection, [this](UUID uuid) { return !m_EditorScene->TryGetEntityByUUID(uuid); });
		BW_INFO("Play mode stopped");
		if (m_PrefabRefreshPending)
			RefreshPrefabCopies();
	}

	void EditorLayer::SetPaused(bool paused)
	{
		if (m_SceneState == SceneState::Edit || !m_RuntimeScene)
			return;
		if (!paused && m_ScriptDebugger.IsStopped())
		{
			// A held script would keep every ForgeScript still; resuming the game resumes it.
			m_PausedByDebugger = true;
			ResumeScripts(DebugAction::Continue);
			return;
		}
		m_RuntimeScene->SetPaused(paused);
		m_SceneState = paused ? SceneState::Pause : SceneState::Play;
		if (!paused)
			m_PausedByDebugger = false;
	}

	void EditorLayer::Step(uint32_t frames)
	{
		// While a script is stopped no ForgeScript runs, so stepping frames would only move physics.
		if (m_SceneState == SceneState::Pause && m_RuntimeScene && !m_ScriptDebugger.IsStopped())
			m_RuntimeScene->Step(frames);
	}

	void EditorLayer::DrawLogo(float size) const
	{
		if (m_Logo)
		{
			ImGui::Image(ImTextureRef(reinterpret_cast<ImTextureID>(m_Logo->GetHandle())), ImVec2(size, size));
			return;
		}
		ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Accent));
		ImGui::TextUnformatted(ICON_FLAME);
		ImGui::PopStyleColor();
	}

	// -------------------------------------------------------------------------
	// ForgeScript debugger
	// -------------------------------------------------------------------------

	bool EditorLayer::ResumeScripts(DebugAction action)
	{
		bool resumed = false;
		switch (action)
		{
			case DebugAction::Continue: resumed = m_ScriptDebugger.Continue(); break;
			case DebugAction::StepOver: resumed = m_ScriptDebugger.StepOver(); break;
			case DebugAction::StepIn:   resumed = m_ScriptDebugger.StepIn(); break;
			case DebugAction::StepOut:  resumed = m_ScriptDebugger.StepOut(); break;
		}
		if (!resumed)
			return false;
		// The script runs right away and may stop again before Continue or the step returns.
		if (m_DebugStopPending)
			HandleDebugStop();
		else
			ResumeAfterDebugStop();
		return true;
	}

	bool EditorLayer::PauseScripts()
	{
		if (m_SceneState == SceneState::Edit)
			return false;
		return m_ScriptDebugger.Pause();
	}

	void EditorLayer::HandleDebugStop()
	{
		m_DebugStopPending = false;
		if (!m_ScriptDebugger.IsStopped() || !m_RuntimeScene)
			return;
		if (m_SceneState == SceneState::Play)
		{
			m_RuntimeScene->SetPaused(true);
			m_SceneState = SceneState::Pause;
			m_PausedByDebugger = true;
		}
		const ForgeScript::DebugStop& stop = m_ScriptDebugger.GetStop();
		BW_INFO("Stopped at {} line {}", stop.File, stop.Line);
		if (!stop.File.empty() && AssetManager::Exists(stop.File))
			m_ScriptEditorPanel->OpenScript(stop.File, static_cast<size_t>(stop.Line));
		m_Settings.Panels.Debugger = true;
		m_DebuggerPanel->Focus();
	}

	void EditorLayer::DebugScript(const std::string& scriptPath)
	{
		m_ScriptEditorPanel->OpenScript(scriptPath);
		m_Settings.Panels.Debugger = true;
		m_DebuggerPanel->Focus();
	}

	void EditorLayer::ResumeAfterDebugStop()
	{
		if (m_ScriptDebugger.IsStopped() || !m_PausedByDebugger)
			return;
		m_PausedByDebugger = false;
		if (m_SceneState == SceneState::Pause && m_RuntimeScene)
		{
			m_RuntimeScene->SetPaused(false);
			m_SceneState = SceneState::Play;
		}
	}

	// -------------------------------------------------------------------------
	// Selection and commands
	// -------------------------------------------------------------------------

	void EditorLayer::Select(Entity entity, bool additive)
	{
		if (!additive)
			m_Selection.clear();
		if (!entity)
			return;
		const UUID uuid = entity.GetUUID();
		auto it = std::find(m_Selection.begin(), m_Selection.end(), uuid);
		if (it != m_Selection.end())
		{
			if (additive)
				m_Selection.erase(it);
			return;
		}
		m_Selection.push_back(uuid);
	}

	void EditorLayer::SetSelection(const std::vector<UUID>& selection)
	{
		m_Selection.clear();
		for (UUID uuid : selection)
		{
			if (GetActiveScene() && GetActiveScene()->TryGetEntityByUUID(uuid))
				m_Selection.push_back(uuid);
		}
	}

	void EditorLayer::ClearSelection()
	{
		m_Selection.clear();
	}

	void EditorLayer::SelectAsset(const std::string& assetPath)
	{
		m_Selection.clear();
		m_ContentBrowserPanel->SelectAsset(assetPath);
	}

	const std::string& EditorLayer::GetSelectedAsset() const
	{
		return m_ContentBrowserPanel->GetSelectedAsset();
	}

	Entity EditorLayer::GetPrimarySelection() const
	{
		if (m_Selection.empty() || !GetActiveScene())
			return {};
		return GetActiveScene()->TryGetEntityByUUID(m_Selection.back());
	}

	bool EditorLayer::IsSelected(Entity entity) const
	{
		return entity && std::find(m_Selection.begin(), m_Selection.end(), entity.GetUUID()) != m_Selection.end();
	}

	Entity EditorLayer::CreateEntity(const std::string& name, Entity parent)
	{
		const Ref<Scene>& scene = GetActiveScene();
		if (!scene)
			return {};
		Entity entity = scene->CreateChildEntity(parent, name);
		Select(entity);
		CommitChange("Create " + name);
		return entity;
	}

	Entity EditorLayer::CreatePrimitive(const std::string& meshPath, const std::string& name)
	{
		const Ref<Scene>& scene = GetActiveScene();
		if (!scene)
			return {};
		Entity entity = scene->CreateEntity(name);
		entity.AddComponent<MeshRendererComponent>().MeshPath = meshPath;
		// Place it where the camera looks, on the ground (in the 2D view, in the middle of it).
		glm::vec3 position = m_Camera.GetFocusPoint();
		if (!m_Camera.Is2D())
			position.y = std::max(position.y, 0.5f);
		entity.GetTransform().Translation = position;
		Select(entity);
		CommitChange("Create " + name);
		return entity;
	}

	Entity EditorLayer::CreateSpriteEntity(const std::string& texturePath, const glm::vec3& position)
	{
		const Ref<Scene>& scene = GetActiveScene();
		if (!scene)
			return {};
		Entity entity = scene->CreateEntity(std::filesystem::path(texturePath).stem().string());
		entity.AddComponent<SpriteRendererComponent>().TexturePath = texturePath;
		entity.GetTransform().Translation = position;
		Select(entity);
		CommitChange("Create sprite");
		return entity;
	}

	Entity EditorLayer::CreateAnimatedSpriteEntity(const std::string& framesPath, const glm::vec3& position)
	{
		const Ref<Scene>& scene = GetActiveScene();
		if (!scene)
			return {};
		Entity entity = scene->CreateEntity(std::filesystem::path(framesPath).stem().string());
		entity.AddComponent<SpriteRendererComponent>().Filter = TextureFilter::Nearest;
		entity.AddComponent<SpriteAnimatorComponent>().FramesPath = framesPath;
		entity.GetTransform().Translation = position;
		Select(entity);
		CommitChange("Create animated sprite");
		return entity;
	}

	bool EditorLayer::SetModelFront(const std::string& meshPath, ModelFront front)
	{
		if (AssetManager::IsBuiltinPath(meshPath) || AssetManager::GetAssetType(meshPath) != AssetType::Mesh || !AssetManager::Exists(meshPath))
			return false;
		MeshImportSettings settings = AssetManager::GetMeshImportSettings(meshPath);
		settings.Front = front;
		if (!settings.Save(AssetManager::GetAbsolutePath(meshPath)))
		{
			BW_ERROR("Could not save the import settings of '{}'", meshPath);
			return false;
		}

		AssetManager::Invalidate(meshPath);
		ReloadPlacedMeshes(meshPath);
		return true;
	}

	bool EditorLayer::SetClipEvents(const std::string& meshPath, const std::string& clip, std::vector<AnimationEvent> events)
	{
		if (clip.empty() || AssetManager::IsBuiltinPath(meshPath) || AssetManager::GetAssetType(meshPath) != AssetType::Mesh || !AssetManager::Exists(meshPath))
			return false;
		// Kept as the clip keeps them (trimmed, held to its length, in time order) when it's loaded.
		const Ref<Mesh> mesh = AssetManager::GetMesh(meshPath);
		const Ref<AnimationClip> loaded = mesh && mesh->GetSkin() ? mesh->GetSkin()->FindClip(clip) : nullptr;
		if (loaded)
		{
			loaded->SetEvents(std::move(events));
			events = loaded->GetEvents();
		}
		MeshImportSettings settings = AssetManager::GetMeshImportSettings(meshPath);
		if (events.empty())
			settings.Clips.erase(clip);
		else
			settings.Clips[clip].Events = std::move(events);
		if (!settings.Save(AssetManager::GetAbsolutePath(meshPath)))
		{
			BW_ERROR("Could not save the import settings of '{}'", meshPath);
			return false;
		}
		return true;
	}

	bool EditorLayer::SetTextureCompression(const std::string& texturePath, bool compressed)
	{
		if (AssetManager::GetAssetType(texturePath) != AssetType::Texture || !AssetManager::Exists(texturePath))
			return false;
		if (!TextureImport::SetCompressionAllowed(AssetManager::GetAbsolutePath(texturePath), compressed))
		{
			BW_ERROR("Could not save the import settings of '{}'", texturePath);
			return false;
		}
		AssetManager::Invalidate(texturePath);
		// Materials and effects hold the texture they loaded: each material that names it is loaded again,
		// and so is every placed copy that draws with one, and every effect that draws with the picture.
		std::vector<std::string> materials;
		for (const std::string& user : AssetDatabase::FindUsers(texturePath))
		{
			if (AssetManager::GetAssetType(user) == AssetType::Material)
			{
				AssetManager::Invalidate(user);
				materials.push_back(user);
			}
		}
		for (const Ref<Scene>& scene : { m_EditorScene, m_RuntimeScene })
		{
			if (!scene)
				continue;
			scene->ReloadEffectTexture(texturePath);
			for (entt::entity handle : scene->GetAllEntitiesWith<MeshRendererComponent>())
			{
				MeshRendererComponent& renderer = Entity(handle, scene.get()).GetComponent<MeshRendererComponent>();
				if (std::find(materials.begin(), materials.end(), renderer.MaterialPath) != materials.end())
					renderer.LoadedMaterialPath.clear();
			}
			for (entt::entity handle : scene->GetAllEntitiesWith<MeshInstancesComponent>())
			{
				MeshInstancesComponent& instances = Entity(handle, scene.get()).GetComponent<MeshInstancesComponent>();
				if (std::find(materials.begin(), materials.end(), instances.MaterialPath) != materials.end())
					instances.LoadedMaterialPath.clear();
			}
		}
		return true;
	}

	void EditorLayer::ReloadPlacedMeshes(const std::string& meshPath)
	{
		// Placed copies hold the mesh they loaded; clearing its path makes them load it again.
		for (const Ref<Scene>& scene : { m_EditorScene, m_RuntimeScene })
		{
			if (!scene)
				continue;
			for (entt::entity handle : scene->GetAllEntitiesWith<MeshRendererComponent>())
			{
				MeshRendererComponent& renderer = Entity(handle, scene.get()).GetComponent<MeshRendererComponent>();
				if (meshPath.empty() || renderer.MeshPath == meshPath)
					renderer.LoadedMeshPath.clear();
			}
		}
	}

	Entity EditorLayer::CreateMeshEntity(const std::string& meshPath, const glm::vec3& position)
	{
		const Ref<Scene>& scene = GetActiveScene();
		if (!scene)
			return {};
		Entity entity = scene->CreateEntity(std::filesystem::path(meshPath).stem().string());
		entity.AddComponent<MeshRendererComponent>().MeshPath = meshPath;
		entity.GetTransform().Translation = position;
		Select(entity);
		CommitChange("Add " + meshPath);
		return entity;
	}

	Entity EditorLayer::InstantiatePrefab(const std::string& prefabPath, const glm::vec3& position)
	{
		const Ref<Scene>& scene = GetActiveScene();
		if (!scene)
			return {};
		Entity entity = SceneSerializer::InstantiatePrefab(*scene, prefabPath);
		if (!entity)
			return {};
		entity.GetTransform().Translation = position;
		Select(entity);
		CommitChange("Instantiate " + prefabPath);
		return entity;
	}

	void EditorLayer::DeleteSelection()
	{
		const Ref<Scene>& scene = GetActiveScene();
		if (!scene || m_Selection.empty())
			return;
		for (UUID uuid : m_Selection)
		{
			if (Entity entity = scene->TryGetEntityByUUID(uuid))
				scene->DestroyEntity(entity);
		}
		m_Selection.clear();
		CommitChange("Delete");
	}

	void EditorLayer::DuplicateSelection()
	{
		const Ref<Scene>& scene = GetActiveScene();
		if (!scene || m_Selection.empty())
			return;
		std::vector<UUID> copies;
		for (UUID uuid : m_Selection)
		{
			Entity entity = scene->TryGetEntityByUUID(uuid);
			// Skip entities whose ancestor is also selected (it is copied with the ancestor).
			bool ancestorSelected = false;
			for (Entity parent = entity ? entity.GetParent() : Entity(); parent; parent = parent.GetParent())
				ancestorSelected |= IsSelected(parent);
			if (entity && !ancestorSelected)
				copies.push_back(scene->DuplicateEntity(entity).GetUUID());
		}
		m_Selection = copies;
		CommitChange("Duplicate");
	}

	void EditorLayer::FocusSelection()
	{
		Entity entity = GetPrimarySelection();
		if (!entity)
			return;
		const Ref<Scene>& scene = GetActiveScene();
		const glm::mat4 world = scene->GetWorldTransform(entity);
		AABB bounds;
		if (auto* meshRenderer = entity.TryGetComponent<MeshRendererComponent>(); meshRenderer && meshRenderer->RuntimeMesh)
			bounds = meshRenderer->RuntimeMesh->GetBoundingBox().Transformed(world);
		if (auto* sprite = entity.TryGetComponent<SpriteRendererComponent>(); sprite && !bounds.IsValid())
		{
			// The sprite as drawn: an animated one's current frame.
			SpriteRendererComponent scratch;
			Ref<Texture2D> texture;
			const SpriteRendererComponent& drawn = SpriteSystem::ResolveDrawn(*sprite, entity.TryGetComponent<SpriteAnimatorComponent>(), scratch, texture);
			const glm::vec2 imageSize = texture
				? glm::vec2(static_cast<float>(texture->GetWidth()), static_cast<float>(texture->GetHeight()))
				: glm::vec2(0.0f);
			std::vector<SpriteVertex> vertices;
			SpriteSystem::BuildVertices(drawn, imageSize, world, 0, vertices);
			for (const SpriteVertex& vertex : vertices)
				bounds.Expand(vertex.Position);
		}
		if (entity.HasComponent<TerrainComponent>() && !bounds.IsValid())
		{
			// The whole ground, from its lowest point to its highest.
			const TerrainComponent& terrain = entity.GetComponent<TerrainComponent>();
			const glm::vec2 heights = scene->GetTerrainData(entity)->GetHeightRange();
			const float half = terrain.Size * 0.5f;
			bounds = AABB(glm::vec3(-half, heights.x, -half), glm::vec3(half, heights.y, half)).Transformed(world);
		}
		if (!bounds.IsValid())
			bounds = AABB(glm::vec3(world[3]) - 0.5f, glm::vec3(world[3]) + 0.5f);
		m_Camera.Focus(bounds.GetCenter(), glm::length(bounds.GetExtents()));
	}

	bool EditorLayer::AttachScript(Entity entity, const std::string& scriptPath)
	{
		if (!entity || m_SceneState != SceneState::Edit)
			return false;
		if (AssetManager::GetAssetType(scriptPath) != AssetType::Script)
		{
			BW_ERROR("'{}' is not a script (.forge or .py)", scriptPath);
			return false;
		}
		ScriptComponent& script = entity.AddOrReplaceComponent<ScriptComponent>();
		script.ScriptPath = scriptPath;
		script.ClassName.clear();
		script.Fields.clear();
		CommitChange("Attach Script");
		return true;
	}

	void EditorLayer::DetachScript(Entity entity)
	{
		if (!entity || m_SceneState != SceneState::Edit || !entity.HasComponent<ScriptComponent>())
			return;
		entity.RemoveComponent<ScriptComponent>();
		CommitChange("Detach Script");
	}

	bool EditorLayer::SavePrefab(Entity entity, const std::string& assetPath)
	{
		if (!entity)
			return false;
		std::string path = ToAssetPath(assetPath);
		if (std::filesystem::path(path).extension() != ".bprefab")
			path += ".bprefab";
		if (!SceneSerializer::SavePrefab(entity, AssetManager::GetAbsolutePath(path)))
			return false;
		BW_INFO("Saved prefab '{}'", path);

		// The entity becomes a linked copy of what it was saved as (not while playing: the edited scene
		// isn't the one shown, and play never changes it). One inside another copy stays a part of that
		// copy: linking it would take its entities out of the copy it's in.
		if (Entity copy = PrefabInstances::FindCopy(entity))
		{
			BW_INFO("'{}' stays part of its copy of '{}'; place the new prefab to use it", entity.GetName(), copy.GetComponent<PrefabComponent>().PrefabPath);
			return true;
		}
		if (m_SceneState == SceneState::Edit && entity.GetScene() == m_EditorScene.get())
		{
			const bool wasSelected = IsSelected(entity);
			std::string error;
			Entity linked = PrefabInstances::Link(entity, path, error);
			if (!linked)
			{
				BW_WARN("'{}' was saved as a prefab, but couldn't be linked to it: {}", path, error);
				return true;
			}
			if (wasSelected)
				Select(linked);
			CommitChange("Save as Prefab " + path);
		}
		return true;
	}

	Entity EditorLayer::FindPrefabCopy(Entity entity, std::string& error) const
	{
		if (m_SceneState != SceneState::Edit)
		{
			error = "Stop the game to change prefab copies.";
			return {};
		}
		Entity copy = PrefabInstances::FindCopy(entity);
		if (!copy)
			error = "This entity isn't in a linked prefab copy.";
		return copy;
	}

	bool EditorLayer::ApplyPrefab(Entity entity, std::string& error)
	{
		Entity copy = FindPrefabCopy(entity, error);
		if (!copy)
			return false;
		const std::string path = copy.GetComponent<PrefabComponent>().PrefabPath;
		const std::optional<std::string> before = FileSystem::ReadTextFile(AssetManager::GetAbsolutePath(path));
		if (!before)
		{
			error = "'" + path + "' can't be read.";
			return false;
		}
		UndoHistory::Snapshot previous { m_CurrentSnapshot, m_Selection, "Apply to Prefab " + path, {}, { { path, *before } } };
		if (!PrefabInstances::ApplyToPrefab(copy, error))
			return false;
		m_UndoHistory.Push(std::move(previous));
		// Every copy of it, here and in the copies nested in other prefabs, is made again from the file.
		RefreshPrefabCopies();
		m_CurrentSnapshot = SerializeEditorScene();
		UpdateWindowTitle();
		BW_INFO("Applied the copy to '{}'", path);
		return true;
	}

	bool EditorLayer::RevertPrefab(Entity entity, std::string& error)
	{
		Entity copy = FindPrefabCopy(entity, error);
		if (!copy)
			return false;
		if (!PrefabInstances::RevertAll(copy))
		{
			error = "The copy couldn't be made again from its prefab.";
			return false;
		}
		std::erase_if(m_Selection, [this](UUID uuid) { return !m_EditorScene->TryGetEntityByUUID(uuid); });
		CommitChange("Revert Prefab Copy");
		return true;
	}

	bool EditorLayer::RevertPrefabOverride(Entity entity, const PrefabInstances::Override& change, std::string& error)
	{
		Entity copy = FindPrefabCopy(entity, error);
		if (!copy)
			return false;
		if (!PrefabInstances::RevertOverride(copy, change))
		{
			error = "That override couldn't be reverted.";
			return false;
		}
		std::erase_if(m_Selection, [this](UUID uuid) { return !m_EditorScene->TryGetEntityByUUID(uuid); });
		CommitChange("Revert " + change.Entity + " " + change.What);
		return true;
	}

	bool EditorLayer::UnlinkPrefab(Entity entity, std::string& error)
	{
		Entity copy = FindPrefabCopy(entity, error);
		if (!copy)
			return false;
		PrefabInstances::Unlink(copy);
		CommitChange("Unlink Prefab Copy");
		return true;
	}

	bool EditorLayer::LinkPrefab(Entity entity, std::string& error)
	{
		if (m_SceneState != SceneState::Edit)
		{
			error = "Stop the game to change prefab copies.";
			return false;
		}
		const PrefabComponent* prefab = entity ? entity.TryGetComponent<PrefabComponent>() : nullptr;
		if (!prefab || prefab->Linked)
		{
			error = prefab ? "This copy is linked already." : "This entity wasn't placed from a prefab.";
			return false;
		}
		const bool wasSelected = IsSelected(entity);
		Entity linked = PrefabInstances::Link(entity, prefab->PrefabPath, error);
		if (!linked)
			return false;
		std::erase_if(m_Selection, [this](UUID uuid) { return !m_EditorScene->TryGetEntityByUUID(uuid); });
		if (wasSelected && !IsSelected(linked))
			Select(linked, true);
		CommitChange("Link to Prefab");
		return true;
	}

	std::optional<std::string> EditorLayer::CreatePrefabVariant(const std::string& basePath, const std::string& variantPath, std::string& error)
	{
		const std::string base = ToAssetPath(basePath);
		std::string path = variantPath.empty() ? std::string() : ToAssetPath(variantPath);
		if (path.empty())
		{
			// "Car Variant.bprefab", then "Car Variant 2.bprefab"... beside the base.
			const std::filesystem::path folder = std::filesystem::path(base).parent_path();
			const std::string stem = std::filesystem::path(base).stem().string() + " Variant";
			for (int number = 1; path.empty() || AssetManager::Exists(path); number++)
				path = (folder / (number == 1 ? stem : stem + " " + std::to_string(number))).generic_string() + ".bprefab";
		}
		else if (std::filesystem::path(path).extension() != ".bprefab")
		{
			path += ".bprefab";
		}
		if (!PrefabInstances::CreateVariant(base, path, error))
			return std::nullopt;
		BW_INFO("Made '{}', a variant of '{}'", path, base);
		return path;
	}

	void EditorLayer::RefreshPrefabCopies()
	{
		if (!m_EditorScene)
			return;
		if (m_SceneState != SceneState::Edit)
		{
			m_PrefabRefreshPending = true;
			return;
		}
		m_PrefabRefreshPending = false;
		// A scene with no linked copies has nothing to update (and reloading it would cost scripts their
		// entity handles for nothing).
		bool hasCopies = false;
		for (auto [handle, prefab] : m_EditorScene->GetAllEntitiesWith<PrefabComponent>().each())
			hasCopies |= prefab.Linked;
		if (!hasCopies)
			return;
		// Saved as it is (each copy against the prefab it was made from) and loaded again: the copies are
		// made from the files as they are now, and keep their own changes. Not an undo step: nothing the
		// scene saves changes.
		UndoHistory::Snapshot now { SerializeEditorScene(), m_Selection };
		const bool wasDirty = IsSceneDirty();
		LoadSnapshot(now);
		if (!wasDirty)
			m_SavedSnapshot = m_CurrentSnapshot;
	}

	std::vector<std::pair<std::string, std::string>> EditorLayer::CapturePrefabFiles(const std::vector<std::pair<std::string, std::string>>& like) const
	{
		std::vector<std::pair<std::string, std::string>> files;
		for (const auto& [path, text] : like)
		{
			const std::optional<std::string> now = FileSystem::ReadTextFile(AssetManager::GetAbsolutePath(path));
			files.emplace_back(path, now.value_or(std::string()));
		}
		return files;
	}

	void EditorLayer::RestorePrefabFiles(const std::vector<std::pair<std::string, std::string>>& files)
	{
		for (const auto& [path, text] : files)
		{
			if (!FileSystem::WriteTextFile(AssetManager::GetAbsolutePath(path), text))
				BW_ERROR("Undo couldn't write '{}' back", path);
		}
	}

	const std::string& EditorLayer::GetPrefabModePath() const
	{
		static const std::string none;
		return m_PrefabMode ? m_PrefabMode->PrefabPath : none;
	}

	bool EditorLayer::OpenPrefab(const std::string& path, std::string& error)
	{
		if (!m_Project)
		{
			error = "Open a project first.";
			return false;
		}
		const std::string assetPath = ToAssetPath(path);
		if (m_PrefabMode)
		{
			if (m_PrefabMode->PrefabPath == assetPath)
				return true;
			error = "Finish the open prefab first: Back to Scene, in the bar over the view.";
			return false;
		}
		const std::optional<std::string> text = FileSystem::ReadTextFile(AssetManager::GetAbsolutePath(assetPath));
		Json file = text ? ParseJson(*text) : Json();
		if (!file.is_object())
		{
			error = "'" + assetPath + "' can't be read.";
			return false;
		}
		AssetDatabase::ResolveMovedAssets(file, assetPath);
		const bool isEffect = AssetManager::GetAssetType(assetPath) == AssetType::Effect;
		Ref<Effect> effect = isEffect ? Effect::FromJson(file) : nullptr;
		if (isEffect && !effect)
		{
			error = "'" + assetPath + "' isn't an effect: it has no layers list.";
			return false;
		}
		CancelGIBake();
		if (m_SceneState != SceneState::Edit)
			Stop();
		m_TimelinePanel->EndPreview(false);
		FinishTerrainStroke();
		FinishVoxelStroke();

		// A variant opens as a linked copy of its base with the variant's changes, and is saved back as them.
		Ref<Scene> scene = CreateRef<Scene>(std::filesystem::path(assetPath).stem().string());
		const bool variant = file.contains("Base");
		Entity root;
		if (variant)
		{
			Json spec = { { "Prefab", file["Base"] } };
			for (const char* key : { "Overrides", "Added", "Removed" })
			{
				if (file.contains(key))
					spec[key] = file[key];
			}
			const Json entry = Json::array({ Json{ { "ID", static_cast<uint64_t>(UUID()) }, { "Name", file.value("Prefab", scene->GetName()) }, { "Parent", 0 }, { "Instance", spec } } });
			root = SceneSerializer::DeserializeEntityTree(*scene, entry, false);
			if (root && !root.GetComponent<PrefabComponent>().Unexpanded.empty())
				root = {};
		}
		else if (effect && effect->GetEntities().empty())
		{
			// A new effect: a root to put layers under.
			root = scene->CreateEntity(scene->GetName());
		}
		else if (file.contains("Entities"))
		{
			root = SceneSerializer::DeserializeEntityTree(*scene, file["Entities"], false);
		}
		if (!root)
		{
			error = "'" + assetPath + "' can't be opened: see the Console.";
			return false;
		}

		// A prefab has no lights of its own: a sun and a sky light it while it's open, in a group that says
		// they aren't saved with it.
		std::vector<UUID> lighting;
		{
			const UUID group = scene->CreateGroup(isEffect ? "Stage (not saved)" : "Lighting (not saved)").ID;
			Entity sky = scene->CreateEntity("Sky");
			sky.AddComponent<SkyLightComponent>();
			Entity sun = scene->CreateEntity("Sun");
			sun.AddComponent<DirectionalLightComponent>();
			sun.GetTransform().SetRotationEuler(glm::radians(glm::vec3(-50.0f, 35.0f, 0.0f)));
			for (Entity light : { sky, sun })
			{
				scene->SetEntityGroup(light, group);
				lighting.push_back(light.GetUUID());
			}
			if (isEffect)
			{
				// Effects are judged against ground: where sparks fall, how high a flash reaches. A dark one,
				// as glowing particles show against it the way they do at night or indoors.
				Entity ground = scene->CreateEntity("Ground");
				MeshRendererComponent& groundMesh = ground.AddComponent<MeshRendererComponent>();
				groundMesh.MeshPath = "Builtin/Plane";
				groundMesh.MaterialColors.push_back({ "Default", glm::vec4(0.14f, 0.14f, 0.15f, 1.0f) });
				ground.GetTransform().Scale = glm::vec3(20.0f, 1.0f, 20.0f);
				scene->SetEntityGroup(ground, group);
				lighting.push_back(ground.GetUUID());
			}
		}

		PrefabModeState aside;
		aside.PrefabPath = assetPath;
		aside.Lighting = std::move(lighting);
		aside.Variant = variant;
		aside.IsEffect = isEffect;
		aside.EffectLength = effect ? effect->GetLength() : Effect::DefaultLength;
		aside.SceneAside = m_EditorScene;
		aside.ScenePath = m_ScenePath;
		aside.History = std::move(m_UndoHistory);
		aside.CurrentSnapshot = m_CurrentSnapshot;
		aside.SavedSnapshot = m_SavedSnapshot;
		aside.Selection = m_Selection;
		aside.CameraPosition = m_Camera.GetPosition();
		aside.CameraFocus = m_Camera.GetFocusPoint();
		m_PrefabMode = std::move(aside);

		m_EditorScene = scene;
		// Nothing scene-bound (navmesh and GI bakes, Save As) writes beside the scene from here.
		m_ScenePath.clear();
		m_UndoHistory = UndoHistory();
		m_CurrentSnapshot = SerializeEditorScene();
		m_SavedSnapshot = m_CurrentSnapshot;
		m_Selection = { root.GetUUID() };
		ScriptEngine::SetContextScene(m_EditorScene.get());

		// The view frames the whole prefab: each entity's mesh where it's loaded, or a box around it.
		AABB bounds;
		std::function<void(Entity)> addBounds = [&](Entity entity)
		{
			const glm::mat4 world = scene->GetWorldTransform(entity);
			const auto* mesh = entity.TryGetComponent<MeshRendererComponent>();
			if (mesh && mesh->RuntimeMesh)
				bounds.Expand(mesh->RuntimeMesh->GetBoundingBox().Transformed(world));
			else
				bounds.Expand(AABB(glm::vec3(world[3]) - 0.5f, glm::vec3(world[3]) + 0.5f));
			for (Entity child : entity.GetChildren())
				addBounds(child);
		};
		addBounds(root);
		m_Camera.Focus(bounds.GetCenter(), glm::length(bounds.GetExtents()) * 2.0f);
		UpdateWindowTitle();
		BW_INFO("Editing {} '{}'", isEffect ? "effect" : "prefab", assetPath);
		if (isEffect)
			PlayEffectPreview();
		return true;
	}

	Entity EditorLayer::GetEffectRoot() const
	{
		if (!IsInEffectMode() || !m_EditorScene)
			return {};
		std::vector<Entity> roots = m_EditorScene->GetRootEntities();
		const std::vector<UUID>& lighting = m_PrefabMode->Lighting;
		std::erase_if(roots, [&](Entity root) { return std::find(lighting.begin(), lighting.end(), root.GetUUID()) != lighting.end(); });
		return roots.size() == 1 ? roots[0] : Entity();
	}

	void EditorLayer::SetEffectLength(float seconds)
	{
		if (!IsInEffectMode())
			return;
		m_PrefabMode->EffectLength = std::isfinite(seconds) ? std::clamp(seconds, Effect::MinLength, Effect::MaxLength) : Effect::DefaultLength;
		CommitChange("Effect length");
	}

	void EditorLayer::PlayEffectPreview()
	{
		if (!IsInEffectMode() || m_SceneState != SceneState::Edit)
			return;
		if (Entity root = GetEffectRoot())
			EffectSystem::PreviewStart(*m_EditorScene, root);
		m_PrefabMode->PreviewTime = 0.0f;
		m_PrefabMode->PreviewPlaying = true;
	}

	void EditorLayer::StopEffectPreview()
	{
		if (!IsInEffectMode() || !m_PrefabMode->PreviewPlaying)
			return;
		m_PrefabMode->PreviewPlaying = false;
		m_PrefabMode->PreviewTime = 0.0f;
		if (Entity root = GetEffectRoot())
			EffectSystem::PreviewStop(*m_EditorScene, root);
	}

	bool EditorLayer::SavePrefabMode(std::string& error)
	{
		if (!m_PrefabMode || !m_EditorScene)
		{
			error = "No prefab is open.";
			return false;
		}
		std::vector<Entity> roots = m_EditorScene->GetRootEntities();
		const std::vector<UUID>& lighting = m_PrefabMode->Lighting;
		std::erase_if(roots, [&](Entity root) { return std::find(lighting.begin(), lighting.end(), root.GetUUID()) != lighting.end(); });
		if (roots.size() != 1)
		{
			error = roots.empty() ? "The prefab is empty: it needs one entity at the top."
				: "A prefab has one entity at the top: move '" + roots[1].GetName() + "' under '" + roots[0].GetName() + "' first.";
			return false;
		}
		m_TimelinePanel->EndPreview();
		if (m_PrefabMode->IsEffect)
			return SaveEffectMode(roots[0], error);
		const std::filesystem::path file = AssetManager::GetAbsolutePath(m_PrefabMode->PrefabPath);
		const bool saved = m_PrefabMode->Variant ? SceneSerializer::SavePrefabVariant(roots[0], file) : SceneSerializer::SavePrefab(roots[0], file);
		if (!saved)
		{
			error = "'" + m_PrefabMode->PrefabPath + "' wasn't saved: see the Console.";
			return false;
		}
		m_CurrentSnapshot = SerializeEditorScene();
		m_SavedSnapshot = m_CurrentSnapshot;
		UpdateWindowTitle();
		BW_INFO("Saved prefab '{}'", m_PrefabMode->PrefabPath);
		return true;
	}

	bool EditorLayer::SaveEffectMode(Entity root, std::string& error)
	{
		// Saved as edited: with the preview stopped, every layer is on.
		const bool previewing = m_PrefabMode->PreviewPlaying;
		StopEffectPreview();
		Json entities = SceneSerializer::SerializeEntityTree(root);
		if (!entities.empty())
		{
			entities[0]["Parent"] = 0;
			entities[0].erase("Prefab");
		}
		Ref<Effect> effect = CreateRef<Effect>();
		effect->SetLength(m_PrefabMode->EffectLength);
		effect->SetEntities(std::move(entities));
		const bool saved = AssetManager::SaveEffect(effect, m_PrefabMode->PrefabPath);
		if (previewing)
			PlayEffectPreview();
		if (!saved)
		{
			error = "'" + m_PrefabMode->PrefabPath + "' wasn't saved: see the Console.";
			return false;
		}
		m_CurrentSnapshot = SerializeEditorScene();
		m_SavedSnapshot = m_CurrentSnapshot;
		UpdateWindowTitle();
		BW_INFO("Saved effect '{}'", m_PrefabMode->PrefabPath);
		return true;
	}

	bool EditorLayer::ClosePrefabMode(bool save, std::string& error)
	{
		if (!m_PrefabMode)
			return true;
		if (save && IsSceneDirty() && !SavePrefabMode(error))
			return false;
		m_TimelinePanel->EndPreview(false);
		StopEffectPreview();
		FinishTerrainStroke();
		FinishVoxelStroke();
		PrefabModeState aside = std::move(*m_PrefabMode);
		m_PrefabMode.reset();
		m_EditorScene = aside.SceneAside;
		m_ScenePath = aside.ScenePath;
		m_UndoHistory = std::move(aside.History);
		m_CurrentSnapshot = aside.CurrentSnapshot;
		m_SavedSnapshot = aside.SavedSnapshot;
		m_Selection = aside.Selection;
		m_Camera.SetPose(aside.CameraPosition, aside.CameraFocus);
		ScriptEngine::SetContextScene(m_EditorScene.get());
		// The scene's copies show what was saved.
		RefreshPrefabCopies();
		UpdateWindowTitle();
		return true;
	}

	// -------------------------------------------------------------------------
	// Frame update
	// -------------------------------------------------------------------------

	bool EditorLayer::IsViewportInputActive() const
	{
		return m_SceneState != SceneState::Edit && (m_ViewportFocused || m_Options.Headless);
	}

	void EditorLayer::OnUpdate(Timestep timestep)
	{
		m_LastFrameTime = timestep.GetSeconds();
		// The game window's log lines reach the Console every frame.
		m_GameWindow.Update();
		PollUpdates();
		UpdateGIBake();

		// Agent requests run at the next frame boundary, once per frame, and never nested
		// inside one another (a request calling run_frames must not run other requests meanwhile).
		if (m_AgentServer.IsRunning() && !m_AgentRequestsQueued && !m_ProcessingAgentRequests)
		{
			m_AgentRequestsQueued = true;
			RunAtFrameBoundary([this]
			{
				m_AgentRequestsQueued = false;
				m_ProcessingAgentRequests = true;
				m_AgentServer.ProcessRequests();
				m_ProcessingAgentRequests = false;
			});
		}

		if (m_StartupScriptPending && Application::Get().GetFrameCount() >= 2)
		{
			m_StartupScriptPending = false;
			RunAtFrameBoundary([this] { RunStartupScript(); });
		}

		if (m_PendingSceneLoad && m_SceneState != SceneState::Edit)
		{
			// bellows.load_scene() during play loads into the running scene, never the edited one; entities
			// marked Keep Across Scenes stay.
			const std::string path = *m_PendingSceneLoad;
			m_PendingSceneLoad.reset();
			const std::optional<Json> json = SceneSerializer::ReadSceneFile(AssetManager::GetAbsolutePath(path));
			if (json && m_RuntimeScene->ChangeScene(*json, path))
				m_Selection.clear();
			else
				BW_CORE_ERROR("Play: could not load scene '{}'", path);
		}

		Input::SetEnabled(IsViewportInputActive());
		Input::SetViewportRect(m_ViewportPosition, m_ViewportSize);

		if (m_ScriptWatcher.IsWatching())
		{
			m_ScriptWatchElapsed += timestep.GetSeconds();
			if (m_ScriptWatchElapsed >= c_ScriptWatchInterval)
			{
				m_ScriptWatchElapsed = 0.0f;
				ReloadChangedScripts();
			}
		}

		if (m_ShaderWatcher.IsWatching())
		{
			m_ShaderWatchElapsed += timestep.GetSeconds();
			if (m_ShaderWatchElapsed >= c_ShaderWatchInterval)
			{
				m_ShaderWatchElapsed = 0.0f;
				ReloadChangedShaders();
			}
		}

		// Prefab files changed on disk: polled while editing; changes made during play wait for its end.
		if (m_PrefabWatcher.IsWatching() && m_SceneState == SceneState::Edit)
		{
			m_PrefabWatchElapsed += timestep.GetSeconds();
			if (m_PrefabWatchElapsed >= c_PrefabWatchInterval)
			{
				m_PrefabWatchElapsed = 0.0f;
				if (!m_PrefabWatcher.Poll().empty())
					RefreshPrefabCopies();
			}
		}

		if (m_SceneState == SceneState::Edit)
		{
			// The open effect's preview steps its layers before the scene moves their particles.
			if (IsEffectPreviewPlaying())
			{
				if (Entity root = GetEffectRoot())
					EffectSystem::PreviewStep(*m_EditorScene, root, m_PrefabMode->EffectLength, m_PrefabMode->PreviewTime, timestep.GetSeconds());
			}
			if (m_EditorScene)
				m_EditorScene->OnUpdateEditor(timestep);
		}
		else if (m_RuntimeScene)
		{
			m_RuntimeScene->OnUpdateRuntime(timestep);
		}
		if (m_DebugStopPending)
			HandleDebugStop();

		// The UI view looks through the game camera when there is one, so flying the editor camera would do nothing.
		const bool uiViewOwnsCamera = IsInUIView() && m_EditorScene && m_EditorScene->GetPrimaryCameraEntity();
		const bool cameraAllowed = !uiViewOwnsCamera && (m_SceneState == SceneState::Edit || m_FreeCameraInPlay || !IsUsingGameCamera());
		m_CameraControlActive = cameraAllowed && m_Camera.OnUpdate(timestep, m_ViewportHovered && !ImGuizmo::IsUsing(), m_ViewportMouseWheel);
		m_ViewportMouseWheel = 0.0f;

		RenderViewport();
	}

	void EditorLayer::ReloadChangedScripts()
	{
		// Scripts saved while one is stopped reload once it goes on (the watcher keeps the changes).
		if (m_ScriptDebugger.IsStopped())
			return;
		for (const std::string& path : m_ScriptWatcher.Poll())
		{
			if (ScriptEngine::ReloadScripts(path))
				BW_INFO("Reloaded {}", path);
			else
				BW_WARN("{} was not reloaded; the game keeps running the old code", path);
		}
	}

	void EditorLayer::ReloadChangedShaders()
	{
		for (const std::string& path : m_ShaderWatcher.Poll())
		{
			if (AssetManager::ReloadShader(path)->IsReady())
				BW_INFO("Compiled {}", path);
			else
				BW_WARN("{} has errors (above); what uses it draws without it until it's fixed", path);
			// The shader took the new code in place; a setting's hint can change how a sprite's texture for it
			// is read, as AssetManager does for materials.
			if (m_EditorScene)
			{
				for (auto [handle, sprite] : m_EditorScene->GetRegistry().view<SpriteRendererComponent>().each())
				{
					if (sprite.Shader.ShaderPath == path)
						ShaderParameterFiles::ReloadTextures(sprite.Shader);
				}
			}
		}
	}

	bool EditorLayer::IsUsingGameCamera() const
	{
		if (m_SceneState == SceneState::Edit || m_FreeCameraInPlay || !m_RuntimeScene)
			return false;
		return static_cast<bool>(m_RuntimeScene->GetPrimaryCameraEntity());
	}

	bool EditorLayer::IsInUIView() const
	{
		return m_Settings.UIView && m_SceneState == SceneState::Edit;
	}

	void EditorLayer::SetViewportSizeOverride(uint32_t width, uint32_t height)
	{
		m_ViewportSizeOverride = glm::uvec2(width, height);
	}

	void EditorLayer::RenderViewport()
	{
		const Ref<Scene>& scene = GetActiveScene();
		if (!scene || !m_ViewportRenderer)
			return;

		const bool uiView = IsInUIView();
		uint32_t width = static_cast<uint32_t>(std::max(m_ViewportSize.x, 1.0f));
		uint32_t height = static_cast<uint32_t>(std::max(m_ViewportSize.y, 1.0f));
		if (m_ViewportSizeOverride.x > 0 && m_ViewportSizeOverride.y > 0)
		{
			width = m_ViewportSizeOverride.x;
			height = m_ViewportSizeOverride.y;
		}
		else if (uiView)
		{
			// The game's screen size, so the UI is laid out as players will see it.
			width = m_Settings.UIViewWidth;
			height = m_Settings.UIViewHeight;
		}
		const float aspect = static_cast<float>(width) / static_cast<float>(height);

		m_ViewportRenderer->SetViewportSize(width, height);
		// The viewport shows the scene as players see it on this screen, HDR included.
		m_ViewportRenderer->SetDisplayOutput(Application::Get().GetRenderDevice().GetDisplayOutput());
		scene->OnViewportResize(width, height);
		m_Camera.SetViewportSize(static_cast<float>(width), static_cast<float>(height));
		m_Camera.SetViewportOrigin(m_ViewportPosition);

		RenderCamera camera = m_Camera.GetRenderCamera();
		if (IsUsingGameCamera() || uiView)
			scene->GetPrimaryCamera(aspect, camera, true);	// The UI view keeps the editor camera when there is no game camera

		// Through the game camera the viewport shows exactly what the player sees.
		m_ViewportShowsGameView = IsUsingGameCamera();
		SceneRendererSettings& settings = m_ViewportRenderer->GetSettings();
		settings.ShowGrid = m_Settings.ShowGrid && m_SceneState == SceneState::Edit && !uiView;
		settings.GridOnXY = m_Camera.Is2D() && !m_ViewportShowsGameView;
		// The 2D view's grid shows its snapping step; the 3D grid is in meters.
		settings.GridCellSize = settings.GridOnXY ? m_Settings.GridStep2D : 1.0f;
		settings.GridMajorEvery = settings.GridOnXY ? View2D::MajorEvery(m_Settings.GridStep2D) : 10;
		settings.ShowSelectionOutline = !m_ViewportShowsGameView && !uiView;
		settings.ShowSelectionGlow = m_Settings.SelectionGlow;
		settings.ShowUI = m_ViewportShowsGameView || uiView || m_Settings.ShowUI;
		settings.ShowScreenEffects = m_ViewportShowsGameView || m_Settings.ShowScreenEffects;

		std::vector<uint32_t> selectedIDs;
		for (UUID uuid : m_Selection)
		{
			if (Entity entity = scene->TryGetEntityByUUID(uuid))
			{
				selectedIDs.push_back(entity.GetRenderID());
				for (Entity child : scene->GetAllEntities())
				{
					if (child.IsDescendantOf(entity))
						selectedIDs.push_back(child.GetRenderID());
				}
			}
		}
		m_ViewportRenderer->SetSelectedEntities(selectedIDs);

		scene->OnRender(*m_ViewportRenderer, camera, [this](SceneRenderer& renderer) { SubmitEditorOverlays(renderer); },
			m_SceneState == SceneState::Edit);
	}

	void EditorLayer::SubmitEditorOverlays(SceneRenderer& renderer)
	{
		if (IsUsingGameCamera() || IsInUIView())
			return;

		const Ref<Scene>& scene = GetActiveScene();
		const glm::vec4 colliderColor = Rgba(IM_COL32(110, 220, 140, 220));
		const glm::vec4 lightColor = Rgba(IM_COL32(250, 210, 90, 200));
		const glm::vec4 cameraColor = Rgba(IM_COL32(200, 205, 215, 200));
		const glm::vec4 agentColor = Rgba(IM_COL32(120, 190, 250, 220));

		auto drawColliders = [&](Entity entity)
		{
			glm::vec3 translation(0.0f), scale(1.0f);
			glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
			Math::DecomposeTransform(scene->GetWorldTransform(entity), translation, rotation, scale);
			const glm::mat4 rigid = glm::translate(glm::mat4(1.0f), translation) * glm::mat4_cast(rotation);

			if (auto* box = entity.TryGetComponent<BoxColliderComponent>())
				renderer.SubmitWireBox(rigid * glm::translate(glm::mat4(1.0f), box->Offset * scale), box->HalfExtents * scale, colliderColor);
			if (auto* sphere = entity.TryGetComponent<SphereColliderComponent>())
			{
				const glm::vec3 center = glm::vec3(rigid * glm::vec4(sphere->Offset * scale, 1.0f));
				renderer.SubmitWireSphere(center, sphere->Radius * std::max({ scale.x, scale.y, scale.z }), colliderColor);
			}
			if (auto* capsule = entity.TryGetComponent<CapsuleColliderComponent>())
			{
				renderer.SubmitWireCapsule(rigid * glm::translate(glm::mat4(1.0f), capsule->Offset * scale),
					capsule->Radius * std::max(scale.x, scale.z), capsule->HalfHeight * scale.y, colliderColor);
			}
			// A character controller's capsule stands upright whatever the entity's turn, as physics has it.
			if (auto* character = entity.TryGetComponent<CharacterControllerComponent>())
			{
				const glm::vec3 size = glm::abs(scale);
				const float radius = character->Radius * std::max(size.x, size.z);
				const float halfHeight = std::max(0.5f * std::max(character->Height * size.y, 2.0f * radius) - radius, 0.0f);
				renderer.SubmitWireCapsule(glm::translate(glm::mat4(1.0f), translation + character->Offset * size), radius, halfHeight, colliderColor);
			}

			// 2D colliders, flat in the entity's X-Y plane: sized as Physics2DWorld sizes them.
			const glm::vec2 scale2D = glm::abs(glm::vec2(scale));
			auto point2D = [&](const glm::vec2& local) { return glm::vec3(rigid * glm::vec4(local, 0.0f, 1.0f)); };
			auto arc2D = [&](const glm::vec2& center, float radius, float from, float to)
			{
				constexpr int segments = 16;
				for (int i = 0; i < segments; i++)
				{
					const float a0 = from + (to - from) * static_cast<float>(i) / segments;
					const float a1 = from + (to - from) * static_cast<float>(i + 1) / segments;
					renderer.SubmitLine(point2D(center + radius * glm::vec2(std::cos(a0), std::sin(a0))),
						point2D(center + radius * glm::vec2(std::cos(a1), std::sin(a1))), colliderColor);
				}
			};
			// A one-way collider gets an arrow up from its top: the way bodies pass through it.
			const auto* rigidBody2D = entity.TryGetComponent<RigidBody2DComponent>();
			const bool oneWay = rigidBody2D && rigidBody2D->OneWay && !rigidBody2D->IsTrigger;
			auto oneWayArrow = [&](const glm::vec2& top, float width)
			{
				if (!oneWay)
					return;
				const float length = std::clamp(width * 0.35f, 0.05f, 0.5f), head = length * 0.4f;
				const glm::vec2 tip = top + glm::vec2(0.0f, length);
				renderer.SubmitLine(point2D(top), point2D(tip), colliderColor);
				renderer.SubmitLine(point2D(tip), point2D(tip + glm::vec2(-head, -head)), colliderColor);
				renderer.SubmitLine(point2D(tip), point2D(tip + glm::vec2(head, -head)), colliderColor);
			};
			if (auto* box = entity.TryGetComponent<BoxCollider2DComponent>())
			{
				const glm::vec2 center = box->Offset * scale2D, half = box->HalfExtents * scale2D;
				const glm::vec2 corners[4] = { center + glm::vec2(-half.x, -half.y), center + glm::vec2(half.x, -half.y),
					center + glm::vec2(half.x, half.y), center + glm::vec2(-half.x, half.y) };
				for (int i = 0; i < 4; i++)
					renderer.SubmitLine(point2D(corners[i]), point2D(corners[(i + 1) % 4]), colliderColor);
				oneWayArrow(center + glm::vec2(0.0f, half.y), half.x * 2.0f);
			}
			if (auto* circle = entity.TryGetComponent<CircleCollider2DComponent>())
			{
				const float radius = circle->Radius * std::max(scale2D.x, scale2D.y);
				arc2D(circle->Offset * scale2D, radius, 0.0f, glm::two_pi<float>());
				oneWayArrow(circle->Offset * scale2D + glm::vec2(0.0f, radius), radius * 2.0f);
			}
			if (auto* capsule = entity.TryGetComponent<CapsuleCollider2DComponent>())
			{
				const glm::vec2 center = capsule->Offset * scale2D;
				const float radius = capsule->Radius * scale2D.x, halfHeight = capsule->HalfHeight * scale2D.y;
				arc2D(center + glm::vec2(0.0f, halfHeight), radius, 0.0f, glm::pi<float>());
				arc2D(center - glm::vec2(0.0f, halfHeight), radius, glm::pi<float>(), glm::two_pi<float>());
				for (float side : { -1.0f, 1.0f })
					renderer.SubmitLine(point2D(center + glm::vec2(side * radius, -halfHeight)), point2D(center + glm::vec2(side * radius, halfHeight)), colliderColor);
				oneWayArrow(center + glm::vec2(0.0f, halfHeight + radius), radius * 2.0f);
			}
		};

		// A joint: a cross at its anchor, its axis, the range its limits allow, and a line to what it joins.
		const glm::vec4 jointColor = Rgba(IM_COL32(250, 160, 70, 230));
		const glm::vec4 jointLinkColor = Rgba(IM_COL32(250, 160, 70, 120));
		auto drawJoint = [&](Entity entity)
		{
			const JointComponent& joint = entity.GetComponent<JointComponent>();
			glm::vec3 translation(0.0f), scale(1.0f);
			glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
			const glm::mat4 world = scene->GetWorldTransform(entity);
			Math::DecomposeTransform(world, translation, rotation, scale);
			const glm::vec3 anchor = glm::vec3(world * glm::vec4(joint.Anchor, 1.0f));
			glm::vec3 axis = rotation * joint.Axis;
			axis = glm::length(axis) > 1e-6f ? glm::normalize(axis) : rotation * glm::vec3(0.0f, 1.0f, 0.0f);
			const float size = 0.08f;
			for (const glm::vec3& direction : { glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f) })
				renderer.SubmitLine(anchor - direction * size, anchor + direction * size, jointColor);

			// Zero on an arc points from the anchor toward the body's middle, where a door hangs from its hinge.
			glm::vec3 out = translation - anchor;
			out -= glm::dot(out, axis) * axis;
			if (glm::length(out) < 1e-4f)
			{
				const glm::vec3 other = std::abs(axis.x) < 0.9f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
				out = glm::cross(axis, other);
			}
			out = glm::normalize(out);
			const glm::vec3 side = glm::cross(axis, out);
			const auto arc = [&](const glm::vec3& center, float radius, float fromDegrees, float toDegrees)
			{
				constexpr int segments = 24;
				glm::vec3 previous(0.0f);
				for (int i = 0; i <= segments; i++)
				{
					const float a = glm::radians(fromDegrees + (toDegrees - fromDegrees) * static_cast<float>(i) / segments);
					const glm::vec3 p = center + radius * (std::cos(a) * out + std::sin(a) * side);
					if (i > 0)
						renderer.SubmitLine(previous, p, jointColor);
					previous = p;
				}
			};

			Entity connected = joint.ConnectedEntity ? scene->TryGetEntityByUUID(joint.ConnectedEntity) : Entity();
			switch (joint.Type)
			{
				case JointType::Hinge:
				{
					renderer.SubmitLine(anchor - axis * 0.3f, anchor + axis * 0.3f, jointColor);
					const float from = joint.UseLimits ? std::clamp(joint.MinAngle, -180.0f, 0.0f) : -180.0f;
					const float to = joint.UseLimits ? std::clamp(joint.MaxAngle, 0.0f, 180.0f) : 180.0f;
					arc(anchor, 0.25f, from, to);
					if (joint.UseLimits)
					{
						for (float stop : { from, to })
						{
							const float a = glm::radians(stop);
							renderer.SubmitLine(anchor, anchor + 0.25f * (std::cos(a) * out + std::sin(a) * side), jointColor);
						}
					}
					break;
				}
				case JointType::Slider:
				{
					const float from = joint.UseLimits ? std::min(joint.MinPosition, 0.0f) : -0.5f;
					const float to = joint.UseLimits ? std::max(joint.MaxPosition, 0.0f) : 0.5f;
					renderer.SubmitLine(anchor + axis * from, anchor + axis * to, jointColor);
					if (joint.UseLimits)
					{
						for (float stop : { from, to })
							renderer.SubmitLine(anchor + axis * stop - out * size, anchor + axis * stop + out * size, jointColor);
					}
					break;
				}
				case JointType::Ball:
				{
					renderer.SubmitLine(anchor, anchor + axis * 0.3f, jointColor);
					if (joint.UseLimits)
					{
						// The cone its twist axis stays in.
						const float swing = glm::radians(std::clamp(joint.SwingLimit, 0.0f, 180.0f));
						const float length = 0.25f;
						const glm::vec3 center = anchor + axis * (length * std::cos(swing));
						const float radius = length * std::sin(swing);
						glm::vec3 previous(0.0f);
						for (int i = 0; i <= 24; i++)
						{
							const float a = glm::two_pi<float>() * static_cast<float>(i) / 24.0f;
							const glm::vec3 p = center + radius * (std::cos(a) * out + std::sin(a) * side);
							if (i > 0)
								renderer.SubmitLine(previous, p, jointColor);
							if (i % 6 == 0)
								renderer.SubmitLine(anchor, p, jointColor);
							previous = p;
						}
					}
					break;
				}
				case JointType::Distance:
				case JointType::Spring:
				case JointType::Rope:
				{
					const glm::vec3 other = connected ? glm::vec3(scene->GetWorldTransform(connected) * glm::vec4(joint.ConnectedAnchor, 1.0f)) : joint.ConnectedAnchor;
					renderer.SubmitLine(anchor, other, jointColor);
					for (const glm::vec3& direction : { glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f) })
						renderer.SubmitLine(other - direction * size, other + direction * size, jointColor);
					break;
				}
				case JointType::Fixed:
					break;
			}
			// What it's joined to: the connected body, or nothing (the world).
			if (connected && joint.Type != JointType::Distance && joint.Type != JointType::Spring && joint.Type != JointType::Rope)
				renderer.SubmitLine(anchor, glm::vec3(scene->GetWorldTransform(connected)[3]), jointLinkColor);
		};

		// A ragdoll's parts on the pose shown (the rest pose when nothing animates the model).
		const glm::vec4 ragdollColor = Rgba(IM_COL32(190, 130, 250, 220));
		auto drawRagdoll = [&](Entity entity)
		{
			const RagdollComponent& ragdoll = entity.GetComponent<RagdollComponent>();
			const auto* meshRenderer = entity.TryGetComponent<MeshRendererComponent>();
			const MeshSkin* skin = meshRenderer && meshRenderer->RuntimeMesh ? meshRenderer->RuntimeMesh->GetSkin() : nullptr;
			if (!skin)
				return;
			std::vector<glm::mat4> model;
			const auto* animator = entity.TryGetComponent<AnimatorComponent>();
			if (animator && animator->RuntimeModelMatrices.size() == skin->Rig->GetJointCount())
				model = animator->RuntimeModelMatrices;
			else
				skin->Rig->ComputeModelMatrices(skin->Rig->GetRestPose(), model);
			const glm::mat4 world = scene->GetWorldTransform(entity) * AnimatorSystem::SkinnedPartTransform(*meshRenderer->RuntimeMesh);
			for (const RagdollBone& bone : ragdoll.Bones)
			{
				if (skin->Rig->FindJoint(bone.Bone) < 0)
					continue;
				const RagdollShape shape = Ragdoll::ComputeShape(*skin->Rig, model, world, bone);
				if (shape.HalfHeight > 0.0f)
					renderer.SubmitWireCapsule(glm::translate(glm::mat4(1.0f), shape.Center) * glm::mat4_cast(shape.Rotation), shape.Radius, shape.HalfHeight, ragdollColor);
				else
					renderer.SubmitWireSphere(shape.Center, shape.Radius, ragdollColor);
			}
		};

		if (m_ShowColliders)
		{
			for (Entity entity : scene->GetAllEntities())
			{
				if (entity.HasComponent<JointComponent>())
					drawJoint(entity);
				if (entity.HasComponent<RagdollComponent>())
					drawRagdoll(entity);
				if (entity.HasComponent<BoxColliderComponent>() || entity.HasComponent<SphereColliderComponent>() || entity.HasComponent<CapsuleColliderComponent>()
					|| entity.HasComponent<CharacterControllerComponent>() || entity.HasComponent<BoxCollider2DComponent>() || entity.HasComponent<CircleCollider2DComponent>() || entity.HasComponent<CapsuleCollider2DComponent>())
					drawColliders(entity);
			}
		}

		for (UUID uuid : m_Selection)
		{
			Entity entity = scene->TryGetEntityByUUID(uuid);
			if (!entity)
				continue;
			const glm::mat4 world = scene->GetWorldTransform(entity);
			const glm::vec3 position(world[3]);
			const glm::vec3 forward = -glm::normalize(glm::vec3(world[2]));

			if (!m_ShowColliders)
				drawColliders(entity);

			// A decal's box, with a line down the way it projects.
			if (const auto* decal = entity.TryGetComponent<DecalComponent>())
			{
				const glm::vec4 decalColor = Rgba(IM_COL32(110, 220, 140, 220));
				renderer.SubmitWireBox(world, decal->Size * 0.5f, decalColor);
				const glm::vec3 down = glm::vec3(world * glm::vec4(0.0f, -decal->Size.y * 0.5f, 0.0f, 1.0f));
				renderer.SubmitLine(position, down, decalColor);
			}

			if (auto* light = entity.TryGetComponent<PointLightComponent>())
				renderer.SubmitWireSphere(position, light->Range, lightColor);

			if (auto* light = entity.TryGetComponent<SpotLightComponent>())
			{
				const glm::vec3 right = glm::normalize(glm::vec3(world[0]));
				const glm::vec3 up = glm::normalize(glm::vec3(world[1]));
				const float radius = std::tan(light->OuterAngle) * light->Range;
				const glm::vec3 center = position + forward * light->Range;
				constexpr int segments = 32;
				for (int i = 0; i < segments; i++)
				{
					const float a0 = static_cast<float>(i) / segments * glm::two_pi<float>();
					const float a1 = static_cast<float>(i + 1) / segments * glm::two_pi<float>();
					const glm::vec3 p0 = center + (right * std::cos(a0) + up * std::sin(a0)) * radius;
					const glm::vec3 p1 = center + (right * std::cos(a1) + up * std::sin(a1)) * radius;
					renderer.SubmitLine(p0, p1, lightColor);
					if (i % 8 == 0)
						renderer.SubmitLine(position, p0, lightColor);
				}
			}

			// An area light's shape, with a short line out of the side a one-sided light shines from.
			if (auto* light = entity.TryGetComponent<AreaLightComponent>())
			{
				const glm::vec3 right = glm::normalize(glm::vec3(world[0]));
				const glm::vec3 up = glm::normalize(glm::vec3(world[1]) - right * glm::dot(right, glm::vec3(world[1])));
				const glm::vec3 front = glm::cross(up, right);
				auto circle = [&](const glm::vec3& center, const glm::vec3& x, const glm::vec3& y, float radius)
				{
					constexpr int segments = 32;
					for (int i = 0; i < segments; i++)
					{
						const float a0 = static_cast<float>(i) / segments * glm::two_pi<float>();
						const float a1 = static_cast<float>(i + 1) / segments * glm::two_pi<float>();
						renderer.SubmitLine(center + (x * std::cos(a0) + y * std::sin(a0)) * radius, center + (x * std::cos(a1) + y * std::sin(a1)) * radius, lightColor);
					}
				};
				switch (light->Shape)
				{
					case AreaLightShape::Rectangle:
					{
						const glm::vec3 x = right * (0.5f * light->Width), y = up * (0.5f * light->Height);
						const glm::vec3 corners[4] = { position - x - y, position + x - y, position + x + y, position - x + y };
						for (int i = 0; i < 4; i++)
							renderer.SubmitLine(corners[i], corners[(i + 1) % 4], lightColor);
						break;
					}
					case AreaLightShape::Disk:
						circle(position, right, up, light->Radius);
						break;
					case AreaLightShape::Sphere:
						renderer.SubmitWireSphere(position, light->Radius, lightColor);
						break;
					case AreaLightShape::Tube:
					{
						const glm::vec3 end = right * (0.5f * light->Length);
						renderer.SubmitWireSphere(position + end, light->Radius, lightColor);
						renderer.SubmitWireSphere(position - end, light->Radius, lightColor);
						for (const glm::vec3& side : { up, -up, front, -front })
							renderer.SubmitLine(position - end + side * light->Radius, position + end + side * light->Radius, lightColor);
						break;
					}
				}
				if ((light->Shape == AreaLightShape::Rectangle || light->Shape == AreaLightShape::Disk) && !light->TwoSided)
				{
					const float reach = light->Shape == AreaLightShape::Rectangle ? 0.5f * std::max(light->Width, light->Height) : light->Radius;
					renderer.SubmitLine(position, position + front * std::max(reach, 0.25f), lightColor);
				}
			}
			if (entity.HasComponent<GIVolumeComponent>())
			{
				// The box, and its baked probes as small crosses in the light each one holds (red: inside a wall).
				renderer.SubmitWireBox(GetGIVolumeBox(*scene, entity), glm::vec3(0.5f), glm::vec4(0.55f, 0.75f, 0.96f, 1.0f));
				const LightProbeGrid* grid = scene->GetLightProbes() ? scene->GetLightProbes()->Find(entity.GetUUID()) : nullptr;
				if (grid && grid->GetProbeCount() <= 8192)
				{
					const glm::vec3 spacing = grid->GetSpacing();
					const float size = 0.08f * std::min(std::min(spacing.x, spacing.y), spacing.z);
					for (uint32_t z = 0; z < grid->Counts.z; z++)
						for (uint32_t y = 0; y < grid->Counts.y; y++)
							for (uint32_t x = 0; x < grid->Counts.x; x++)
							{
								const size_t index = grid->Index(x, y, z);
								const glm::vec3 light = grid->Probes[index].C0 * SH::c_Y0;
								const glm::vec3 shown = light / (1.0f + glm::max(light.r, glm::max(light.g, light.b)));
								const glm::vec4 color = grid->Valid[index] ? glm::vec4(glm::max(shown, glm::vec3(0.08f)), 1.0f) : glm::vec4(0.9f, 0.2f, 0.2f, 1.0f);
								const glm::vec3 p = grid->GetProbePosition(x, y, z);
								renderer.SubmitLine(p - glm::vec3(size, 0, 0), p + glm::vec3(size, 0, 0), color);
								renderer.SubmitLine(p - glm::vec3(0, size, 0), p + glm::vec3(0, size, 0), color);
								renderer.SubmitLine(p - glm::vec3(0, 0, size), p + glm::vec3(0, 0, size), color);
							}
				}
			}

			if (entity.HasComponent<ReflectionProbeComponent>())
			{
				// The box it reflects into, and a small star where it looks from.
				const glm::vec4 probeColor(0.75f, 0.85f, 0.95f, 1.0f);
				renderer.SubmitWireBox(GetReflectionProbeBox(*scene, entity), glm::vec3(0.5f), probeColor);
				for (const glm::vec3& axis : { glm::vec3(0.2f, 0.0f, 0.0f), glm::vec3(0.0f, 0.2f, 0.0f), glm::vec3(0.0f, 0.0f, 0.2f) })
					renderer.SubmitLine(position - axis, position + axis, probeColor);
			}

			if (entity.HasComponent<DirectionalLightComponent>())
			{
				const glm::vec3 right = glm::normalize(glm::vec3(world[0]));
				const glm::vec3 up = glm::normalize(glm::vec3(world[1]));
				for (int i = -1; i <= 1; i++)
				{
					const glm::vec3 start = position + right * (0.3f * static_cast<float>(i)) + up * (0.15f * static_cast<float>(i * i));
					renderer.SubmitLine(start, start + forward * 2.0f, lightColor);
				}
			}

			if (auto* agent = entity.TryGetComponent<NavAgentComponent>())
			{
				// The space it takes, standing on its feet, and the way it's heading during play.
				const glm::vec3 feet = position - glm::vec3(0.0f, agent->BaseOffset, 0.0f);
				const glm::vec3 head = feet + glm::vec3(0.0f, agent->Height, 0.0f);
				constexpr int segments = 32;
				for (int i = 0; i < segments; i++)
				{
					const float a0 = static_cast<float>(i) / segments * glm::two_pi<float>();
					const float a1 = static_cast<float>(i + 1) / segments * glm::two_pi<float>();
					const glm::vec3 d0(std::cos(a0) * agent->Radius, 0.0f, std::sin(a0) * agent->Radius);
					const glm::vec3 d1(std::cos(a1) * agent->Radius, 0.0f, std::sin(a1) * agent->Radius);
					renderer.SubmitLine(feet + d0, feet + d1, agentColor);
					renderer.SubmitLine(head + d0, head + d1, agentColor);
					if (i % 8 == 0)
						renderer.SubmitLine(feet + d0, head + d0, agentColor);
				}
				if (agent->RuntimeDestination)
					renderer.SubmitLine(feet, *agent->RuntimeDestination, agentColor);
			}

			if (auto* link = entity.TryGetComponent<NavLinkComponent>())
			{
				// The way across, as agents take it: an arc for a jump, a ladder's corner for a climb, and a
				// head at each end they cross toward.
				const glm::vec3 end = glm::vec3(world * glm::vec4(link->End, 1.0f));
				const auto pointAt = [&](float u)
				{
					if (link->Kind == NavLinkKind::Jump)
					{
						const float across = glm::length(glm::vec2(end.x - position.x, end.z - position.z));
						return glm::mix(position, end, u) + glm::vec3(0.0f, 4.0f * (0.35f + 0.25f * across) * u * (1.0f - u), 0.0f);
					}
					const bool up = end.y >= position.y;
					const glm::vec3 lower = up ? position : end;
					const glm::vec3 corner(lower.x, up ? end.y : position.y, lower.z);
					return u < 0.5f ? glm::mix(position, corner, u * 2.0f) : glm::mix(corner, end, u * 2.0f - 1.0f);
				};
				constexpr int segments = 16;
				for (int i = 0; i < segments; i++)
					renderer.SubmitLine(pointAt(static_cast<float>(i) / segments), pointAt(static_cast<float>(i + 1) / segments), agentColor);
				const auto arrowHead = [&](const glm::vec3& tip, const glm::vec3& from)
				{
					glm::vec3 back = from - tip;
					if (glm::length(back) < 1e-4f)
						return;
					back = glm::normalize(back) * 0.3f;
					const glm::vec3 side = glm::length(glm::cross(back, glm::vec3(0.0f, 1.0f, 0.0f))) > 1e-4f
						? glm::normalize(glm::cross(back, glm::vec3(0.0f, 1.0f, 0.0f))) * 0.15f : glm::vec3(0.15f, 0.0f, 0.0f);
					renderer.SubmitLine(tip, tip + back + side, agentColor);
					renderer.SubmitLine(tip, tip + back - side, agentColor);
				};
				arrowHead(end, pointAt(1.0f - 1.0f / segments));
				if (link->TwoWay)
					arrowHead(position, pointAt(1.0f / segments));
			}

			RenderCamera cameraView;
			if (auto* camera = entity.TryGetComponent<CameraComponent>(); camera
				&& scene->GetCameraView(entity, glm::max(m_ViewportSize, glm::vec2(1.0f)), cameraView))
			{
				const glm::mat4 inverseViewProjection = glm::inverse(cameraView.Projection * cameraView.View);
				if (entity.HasComponent<Camera2DComponent>())
				{
					// A 2D camera: the rectangle it shows, at its own Z.
					const float z = world[3].z;
					std::array<glm::vec3, 4> rectangle;
					for (int i = 0; i < 4; i++)
					{
						const glm::vec4 ndc((i == 1 || i == 2) ? 1.0f : -1.0f, i >= 2 ? 1.0f : -1.0f, 0.0f, 1.0f);
						const glm::vec4 point = inverseViewProjection * ndc;
						rectangle[i] = glm::vec3(glm::vec2(point) / point.w, z);
					}
					for (int i = 0; i < 4; i++)
						renderer.SubmitLine(rectangle[i], rectangle[(i + 1) % 4], cameraColor);
				}
				else
				{
					// Draw the frustum out to a short preview distance.
					std::array<glm::vec3, 8> corners;
					for (int i = 0; i < 8; i++)
					{
						const glm::vec4 ndc((i & 1) ? 1.0f : -1.0f, (i & 2) ? 1.0f : -1.0f, (i & 4) ? 1.0f : 0.0f, 1.0f);
						glm::vec4 point = inverseViewProjection * ndc;
						corners[i] = glm::vec3(point) / point.w;
					}
					for (int i = 4; i < 8; i++)
						corners[i] = corners[i - 4] + glm::normalize(corners[i] - corners[i - 4]) * std::min(5.0f, camera->FarClip);
					constexpr int edges[12][2] = { { 0, 1 }, { 1, 3 }, { 3, 2 }, { 2, 0 }, { 4, 5 }, { 5, 7 }, { 7, 6 }, { 6, 4 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
					for (const auto& edge : edges)
						renderer.SubmitLine(corners[edge[0]], corners[edge[1]], cameraColor);
				}
			}
		}
	}

	Image EditorLayer::CaptureViewport()
	{
		RenderViewport();
		return Renderer::ReadbackTexture(m_ViewportRenderer->GetScreenshotImage());
	}

	std::optional<Image> EditorLayer::CaptureGameView()
	{
		// The image on screen, when it is the game's.
		if (m_ViewportShowsGameView && IsUsingGameCamera())
			return Renderer::ReadbackTexture(m_ViewportRenderer->GetScreenshotImage());

		// Otherwise (free camera in play, or edit mode) the game camera is drawn on its own, without overlays.
		const Ref<Scene>& scene = GetActiveScene();
		if (!scene || !m_ViewportRenderer)
			return std::nullopt;
		const uint32_t width = std::max(m_ViewportRenderer->GetViewportWidth(), 1u);
		const uint32_t height = std::max(m_ViewportRenderer->GetViewportHeight(), 1u);
		RenderCamera camera;
		if (!scene->GetPrimaryCamera(static_cast<float>(width) / static_cast<float>(height), camera, true))
			return std::nullopt;
		if (!m_ScreenshotRenderer)
			m_ScreenshotRenderer = CreateScope<SceneRenderer>();
		m_ScreenshotRenderer->SetViewportSize(width, height);
		m_ScreenshotRenderer->GetSettings().ShowGrid = false;
		m_ScreenshotRenderer->GetSettings().ShowSelectionOutline = false;
		scene->OnRender(*m_ScreenshotRenderer, camera);
		return Renderer::ReadbackTexture(m_ScreenshotRenderer->GetFinalImage());
	}

	void EditorLayer::PickEntity(const glm::vec2& viewportPosition)
	{
		const Ref<Scene>& scene = GetActiveScene();
		if (!scene)
			return;
		const uint32_t width = m_ViewportRenderer->GetViewportWidth();
		const uint32_t height = m_ViewportRenderer->GetViewportHeight();
		const glm::vec2 scaled = (viewportPosition + m_ViewportPosition - m_ViewportImageOrigin) / glm::max(m_ViewportImageScale, glm::vec2(1e-4f));
		if (scaled.x < 0.0f || scaled.y < 0.0f || scaled.x >= static_cast<float>(width) || scaled.y >= static_cast<float>(height))
			return;

		// The UI view picks the UI rect itself (it is what gets moved), in front of the 3D scene.
		if (IsInUIView())
		{
			if (Entity rect = scene->FindUIRectAt(scaled))
			{
				Select(rect, ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyShift);
				return;
			}
		}

		const uint32_t id = m_ViewportRenderer->ReadEntityID(static_cast<uint32_t>(scaled.x), static_cast<uint32_t>(scaled.y));
		Entity entity = scene->GetEntityByRenderID(id);
		// A Path Spawner's copy picks its spawner: the copies aren't edited one by one.
		if (Entity owner = entity ? scene->GetGeneratedOwner(entity) : Entity())
			entity = owner;
		// A locked group's entities can't be picked here (they can still be selected in the Hierarchy).
		if (entity && m_SceneState == SceneState::Edit && scene->IsLockedInEditor(entity))
			entity = {};

		// Clicking a part of a selected prefab/hierarchy selects the root first, then the part.
		if (entity && !ImGui::GetIO().KeyAlt)
		{
			Entity root = entity;
			while (root.GetParent())
				root = root.GetParent();
			if (root != entity && !IsSelected(root) && !IsSelected(entity))
				entity = root;
		}
		Select(entity, ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyShift);
	}

	// -------------------------------------------------------------------------
	// Automation
	// -------------------------------------------------------------------------

	void EditorLayer::RunAtFrameBoundary(std::function<void()> function)
	{
		Application::Get().SubmitToMainThread([this, function = std::move(function)]
		{
			const bool previous = m_AtFrameBoundary;
			m_AtFrameBoundary = true;
			try
			{
				function();
			}
			catch (...)
			{
				m_AtFrameBoundary = previous;
				throw;
			}
			m_AtFrameBoundary = previous;
		});
	}

	void EditorLayer::RunFrames(uint32_t frames)
	{
		if (m_RunningFrames)
			throw std::runtime_error("run_frames cannot be nested");
		if (!m_AtFrameBoundary)
			throw std::runtime_error("run_frames can only be called from automation (agent requests, the console or --run-script)");

		// Frames run from here are ordinary frames; code inside them is not at a boundary.
		m_RunningFrames = true;
		m_AtFrameBoundary = false;
		Application& application = Application::Get();
		try
		{
			for (uint32_t i = 0; i < frames && application.IsRunning(); i++)
			{
				// Python that runs frames is letting time pass, not stuck: each frame restarts its clock.
				Scripting::PythonWatchdog::Restart();
				application.RunFrame();
			}
		}
		catch (...)
		{
			m_RunningFrames = false;
			m_AtFrameBoundary = true;
			throw;
		}
		m_RunningFrames = false;
		m_AtFrameBoundary = true;
	}

	void EditorLayer::RequestExit(int exitCode)
	{
		Application::Get().Close(exitCode);
	}

	// -------------------------------------------------------------------------
	// Updates

	bool EditorLayer::CheckForUpdates(bool manual, const std::string& url)
	{
		const std::string address = !url.empty() ? url
			: !m_Settings.UpdateUrl.empty() ? m_Settings.UpdateUrl : std::string(UpdateLogic::c_DefaultUpdateUrl);
		if (manual)
			m_ShowUpdateDialog = true;
		if (!m_Updates.StartCheck(address, BuildInfo::GetVersionText(), manual))
			return false;
		// A quick check can end before the next poll sees it running.
		m_UpdateSeenState = UpdateChecker::State::Checking;
		m_UpdateInstallError.clear();
		m_UpdateInstallWhenDownloaded = false;
		m_Settings.LastUpdateCheck = EditorSettings::Now();
		m_Settings.Save();
		return true;
	}

	void EditorLayer::PollUpdates()
	{
		using State = UpdateChecker::State;
		const State state = m_Updates.GetState();
		if (state == m_UpdateSeenState)
			return;
		const State previous = m_UpdateSeenState;
		m_UpdateSeenState = state;

		const std::optional<UpdateManifest> manifest = m_Updates.GetManifest();
		if (previous == State::Checking)
		{
			// Only the end of a check decides whether a version is on offer.
			m_UpdateOffered = state == State::Available && manifest
				&& UpdateLogic::ShouldOffer(*manifest, BuildInfo::GetVersionText(), m_Settings.SkippedVersion, m_Updates.IsManual());
			if (m_UpdateOffered)
			{
				BW_CORE_INFO("MageCap Bellows {} is available (this is {})", manifest->Version, BuildInfo::GetVersionText());
				m_ShowUpdateDialog = true;
			}
			else if (state == State::Failed)
			{
				BW_CORE_INFO("Couldn't check for updates: {}", m_Updates.GetError());
			}
			return;
		}
		if (previous == State::Downloading && state == State::Downloaded)
		{
			if (m_UpdateInstallWhenDownloaded)
			{
				InstallDownloadedUpdate();
			}
			else
			{
				// The zip: show it where it was saved, to unpack by hand.
				const std::filesystem::path file = m_Updates.GetDownloadedFile();
				BW_CORE_INFO("Downloaded {}", file.string());
				Platform::OpenWithDefaultApplication(file.parent_path());
			}
		}
	}

	void EditorLayer::InstallDownloadedUpdate()
	{
		m_UpdateInstallWhenDownloaded = false;
		const std::filesystem::path installer = m_Updates.GetDownloadedFile();
		if (installer.empty())
			return;
		if (m_SceneState != SceneState::Edit)
			Stop();
		// Nothing is lost when the editor closes: the scripts and the scene are saved first.
		if (m_ScriptEditorPanel->HasUnsavedChanges() && !m_ScriptEditorPanel->SaveAll())
		{
			m_UpdateInstallError = "A script couldn't be saved, so the update waited. Save or close it, then try again.";
			return;
		}
		if (m_PrefabMode)
		{
			m_UpdateInstallError = "Go back to the scene first (Back to Scene, in the bar over the view), then install the update.";
			return;
		}
		if (m_Project && IsSceneDirty())
		{
			if (m_ScenePath.empty())
			{
				m_UpdateInstallError = "Save the scene first (File, Save Scene As), then install the update.";
				return;
			}
			if (!SaveScene())
			{
				m_UpdateInstallError = "The scene couldn't be saved, so the update waited.";
				return;
			}
		}
		// Checked again: it may have waited in the downloads folder while the scene was saved.
		const std::optional<UpdateManifest> expected = m_Updates.GetManifest();
		std::string verifyError;
		if (!expected || !UpdateLogic::VerifyFile(installer, expected->Installer, verifyError))
		{
			m_UpdateInstallError = "The downloaded installer changed since it was checked, so it wasn't run. Download it again.";
			return;
		}
		if (!Process::StartDetached({ installer, UpdateLogic::InstallerArguments(), installer.parent_path() }))
		{
			m_UpdateInstallError = "The installer didn't start. It's in " + installer.parent_path().string() + " to run by hand.";
			return;
		}
		BW_CORE_INFO("Installing MageCap Bellows {}; Bellows closes now and opens again when it's done", expected->Version);
		RequestExit(0);
	}

	bool EditorLayer::ExecutePython(const std::string& source, std::string& outOutput)
	{
		const bool success = ScriptEngine::ExecuteSource(source, outOutput, "<agent>");
		CommitChange("Script");
		return success;
	}

	void EditorLayer::RunStartupScript()
	{
		std::string output;
		BW_INFO("Running automation script '{}'", m_Options.StartupScript.string());
		const bool success = ScriptEngine::ExecuteFile(m_Options.StartupScript, output);
		CommitChange("Script");
		if (!output.empty())
		{
			std::istringstream stream(output);
			std::string line;
			while (std::getline(stream, line))
			{
				if (success)
					BW_INFO("{}", line);
				else
					BW_ERROR("{}", line);
			}
		}
		if (m_Options.ExitAfterScript)
			RequestExit(success && ScriptEngine::GetErrorCount() == 0 ? 0 : 1);
	}

	void EditorLayer::StartAgentServer()
	{
		m_AgentServer.Start(m_Settings.AgentServerPort, [this](const std::string& method, const Json& params) { return HandleAgentRequest(method, params); });
	}

	Json EditorLayer::HandleAgentRequest(const std::string& method, const Json& params)
	{
		if (method == "ping")
		{
			Json result;
			result["engine"] = "MageCap Bellows";
			result["version"] = BW_VERSION;
			result["commit"] = BuildInfo::GetCommit();
			result["project"] = m_Project ? m_Project->GetConfig().Name : "";
			result["scene"] = m_ScenePath;
			result["state"] = m_SceneState == SceneState::Edit ? "edit" : (m_SceneState == SceneState::Play ? "play" : "pause");
			return result;
		}
		if (method == "exec")
		{
			const std::string code = params.value("code", std::string());
			std::string output;
			const bool success = ExecutePython(code, output);
			Json result;
			result["success"] = success;
			result["output"] = output;
			return result;
		}
		if (method == "logs")
		{
			const uint64_t since = params.value("since", uint64_t(0));
			Json messages = Json::array();
			for (const LogMessage& message : Log::GetMessagesSince(since))
			{
				static const char* levels[] = { "trace", "info", "warning", "error", "critical" };
				Json entry;
				entry["sequence"] = message.Sequence;
				entry["level"] = levels[static_cast<int>(message.Level)];
				entry["source"] = message.Source == LogSource::Core ? "engine" : "game";
				entry["text"] = message.Text;
				messages.push_back(entry);
			}
			return messages;
		}
		throw std::runtime_error("Unknown method '" + method + "'. Available: ping, exec, logs, wait_frames");
	}

	// -------------------------------------------------------------------------
	// Events and shortcuts
	// -------------------------------------------------------------------------

	void EditorLayer::OnEvent(Event& event)
	{
		EventDispatcher dispatcher(event);
		dispatcher.Dispatch<WindowFileDropEvent>([this](WindowFileDropEvent& e)
		{
			if (m_ContentBrowserPanel && m_Project)
				m_ContentBrowserPanel->ImportFiles(e.GetPaths());
			return true;
		});
	}

	void EditorLayer::TogglePlay()
	{
		if (m_SceneState != SceneState::Edit)
			Stop();
		else if (m_GameWindow.IsRunning())
			StopGameWindow();
		else
			PlayInPreferredMode();
	}

	void EditorLayer::HandlePlayKeys(bool ctrl)
	{
		// Godot's keys: F5 plays the project, F6 the open scene, F8 stops. While playing in the viewport
		// F5 belongs to the debugger (Continue), above.
		if (ctrl)
			return;
		if (m_SceneState == SceneState::Edit && ImGui::IsKeyPressed(ImGuiKey_F5, false))
			PlayInGameWindow(true);
		if (m_SceneState == SceneState::Edit && ImGui::IsKeyPressed(ImGuiKey_F6, false))
			PlayInGameWindow(false);
		if (ImGui::IsKeyPressed(ImGuiKey_F8, false))
		{
			if (m_SceneState != SceneState::Edit)
				Stop();
			StopGameWindow();
		}
	}

	void EditorLayer::HandleShortcuts()
	{
		const ImGuiIO& io = ImGui::GetIO();
		if (!m_Project)
			return;

		const bool ctrl = io.KeyCtrl;
		const bool shift = io.KeyShift;

		// Debugger keys type nothing, so they work wherever the focus is, the Script Editor included.
		if (m_SceneState != SceneState::Edit && !ctrl)
		{
			if (ImGui::IsKeyPressed(ImGuiKey_F5, false))
				ResumeScripts(DebugAction::Continue);
			if (ImGui::IsKeyPressed(ImGuiKey_F10, false))
				ResumeScripts(DebugAction::StepOver);
			if (ImGui::IsKeyPressed(ImGuiKey_F11, false))
				ResumeScripts(shift ? DebugAction::StepOut : DebugAction::StepIn);
		}
		HandlePlayKeys(ctrl);
		// Ctrl+K types nothing, so the search opens from anywhere, the Script Editor's code included
		// (Ctrl+Shift+K stays the code editor's: it deletes lines).
		if (ctrl && !shift && ImGui::IsKeyPressed(ImGuiKey_K, false))
			OpenSearch();
		if (io.WantTextInput)
			return;

		// The Script Editor handles its own editing keys (save, undo, ...); only play mode passes through.
		if (m_ScriptEditorPanel->IsFocused())
		{
			if (ctrl && ImGui::IsKeyPressed(ImGuiKey_P, false))
				TogglePlay();
			return;
		}

		if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S, false))
		{
			if (shift)
			{
				m_DialogPath = m_ScenePath.empty() ? "Scenes/NewScene.bscene" : m_ScenePath;
				m_ShowSaveSceneAsDialog = true;
			}
			else
			{
				SaveScene();
			}
		}
		if (ctrl && ImGui::IsKeyPressed(ImGuiKey_N, false))
			NewScene();
		// The Timeline panel undoes its own edits (the timeline file's) while it has the keyboard.
		if (m_ShowTimeline && m_TimelinePanel->IsFocused())
		{
			if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Z, false))
				shift ? m_TimelinePanel->Redo() : m_TimelinePanel->Undo();
			if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Y, false))
				m_TimelinePanel->Redo();
		}
		else
		{
			if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Z, false))
				shift ? Redo() : Undo();
			if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Y, false))
				Redo();
		}
		if (ctrl && ImGui::IsKeyPressed(ImGuiKey_P, false))
			TogglePlay();

		// Viewport and hierarchy commands need one of those panels to be in focus.
		const bool sceneFocus = m_ViewportHovered || m_ViewportFocused || m_HierarchyPanel->IsFocused();
		if (!sceneFocus || IsViewportInputActive())
			return;

		if (ctrl && ImGui::IsKeyPressed(ImGuiKey_D, false))
			DuplicateSelection();
		// While Edit Points is on, Delete removes the chosen point (never the entity) and Escape stops
		// editing points.
		if (IsEditingPath() && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
			SetEditingPath(0);
		if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) && !RemoveChosenPathPoint() && !IsEditingPath())
			DeleteSelection();
		if (ImGui::IsKeyPressed(ImGuiKey_F, false) && !ctrl)
			FocusSelection();

		if (!m_Camera.IsFlying() && !ctrl && !ImGuizmo::IsUsing())
		{
			const TileTool toolBefore = m_TilePalettePanel->GetTool();
			if (ImGui::IsKeyPressed(ImGuiKey_Q, false)) m_GizmoMode = GizmoMode::None;
			if (ImGui::IsKeyPressed(ImGuiKey_W, false)) m_GizmoMode = GizmoMode::Translate;
			if (ImGui::IsKeyPressed(ImGuiKey_E, false)) m_GizmoMode = GizmoMode::Rotate;
			if (ImGui::IsKeyPressed(ImGuiKey_R, false)) m_GizmoMode = GizmoMode::Scale;
			Entity selected = GetPrimarySelection();
			if (selected && selected.HasComponent<TileMapComponent>() && m_SceneState == SceneState::Edit && !m_TileStroke.IsActive())
			{
				// Unity's keys for the tile tools; a gizmo key or Escape goes back to selecting.
				if (ImGui::IsKeyPressed(ImGuiKey_Q, false) || ImGui::IsKeyPressed(ImGuiKey_W, false) || ImGui::IsKeyPressed(ImGuiKey_E, false)
					|| ImGui::IsKeyPressed(ImGuiKey_R, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false))
					m_TilePalettePanel->SetTool(TileTool::Select);
				if (ImGui::IsKeyPressed(ImGuiKey_B, false)) m_TilePalettePanel->SetTool(TileTool::Paint);
				if (ImGui::IsKeyPressed(ImGuiKey_D, false)) m_TilePalettePanel->SetTool(TileTool::Erase);
				if (ImGui::IsKeyPressed(ImGuiKey_U, false)) m_TilePalettePanel->SetTool(TileTool::Rectangle);
				if (ImGui::IsKeyPressed(ImGuiKey_I, false)) m_TilePalettePanel->SetTool(TileTool::Pick);
				if (toolBefore == TileTool::Select && m_TilePalettePanel->GetTool() != TileTool::Select)
					m_ShowTilePalette = true;
			}
		}
	}

	// -------------------------------------------------------------------------
	// UI
	// -------------------------------------------------------------------------

	void EditorLayer::OnImGuiRender()
	{
		if (!m_Project)
		{
			m_ProjectManager->OnImGuiRender();
			DrawDialogs();
			return;
		}

		const ImGuiViewport* viewport = ImGui::GetMainViewport();
		const float statusHeight = ImGui::GetFrameHeight() + 2.0f * Theme::GetScale();

		// Root window: title bar, rail, dock space and status bar.
		ImGui::SetNextWindowPos(viewport->WorkPos);
		ImGui::SetNextWindowSize(viewport->WorkSize);
		ImGui::SetNextWindowViewport(viewport->ID);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
		// The title bar's height comes from the frame padding when the window begins.
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 11.0f));
		ImGui::PushStyleColor(ImGuiCol_WindowBg, Theme::ToVec4(Theme::Background));
		const ImGuiWindowFlags rootFlags = ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse
			| ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus
			| ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
		ImGui::Begin("##EditorRoot", nullptr, rootFlags);
		ImGui::PopStyleColor();
		ImGui::PopStyleVar(4);

		DrawMenuBar();

		const ImGuiID dockspaceID = ImGui::GetID("EditorDockspace");
		if (!m_LayoutInitialized || !ImGui::DockBuilderGetNode(dockspaceID))
		{
			BuildDefaultLayout(dockspaceID);
			m_LayoutInitialized = true;
		}
		// The rail of workspaces at the left, then the panels: rounded cards with gaps between them and
		// around them.
		const float railWidth = 56.0f * Theme::GetScale();
		const float panelGap = Theme::PanelGap * Theme::GetScale();
		const float areaHeight = ImGui::GetContentRegionAvail().y - statusHeight;
		ImGui::SetCursorPosX(0.0f);
		const float areaTop = ImGui::GetCursorScreenPos().y;
		ImGui::BeginChild("##Rail", ImVec2(railWidth, areaHeight), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
		DrawRail();
		ImGui::EndChild();
		ImGui::SameLine(0.0f, 0.0f);
		const ImVec2 dockPos(ImGui::GetCursorScreenPos().x, areaTop + panelGap);
		const ImVec2 dockSize(std::max(ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - dockPos.x - panelGap, 1.0f), std::max(areaHeight - panelGap * 2.0f, 1.0f));
		ImGui::SetCursorScreenPos(dockPos);

		// The dock space draws its tab bars into this window; the cards go under them (channel 0) and
		// the cards' corners and outlines over them (channel 2). The splitters fill the gaps with the
		// window background, so that is the app's background here.
		ImDrawList* rootDrawList = ImGui::GetWindowDrawList();
		ImDrawListSplitter cardLayers;
		cardLayers.Split(rootDrawList, 3);
		cardLayers.SetCurrentChannel(rootDrawList, 1);
		ImGui::PushStyleColor(ImGuiCol_WindowBg, Theme::ToVec4(Theme::Background));
		ImGui::DockSpace(dockspaceID, dockSize, ImGuiDockNodeFlags_None);
		ImGui::PopStyleColor();
		DrawPanelCards(rootDrawList, cardLayers, dockspaceID);
		cardLayers.Merge(rootDrawList);

		ImGui::SetCursorScreenPos(ImVec2(ImGui::GetWindowPos().x, areaTop + areaHeight));
		DrawStatusBar();
		ImGui::End();
		DrawSearch();

		EditorPanelVisibility& panels = m_Settings.Panels;
		if (panels.Hierarchy)
			m_HierarchyPanel->OnImGuiRender(&panels.Hierarchy);
		if (panels.Inspector)
			m_InspectorPanel->OnImGuiRender(&panels.Inspector);
		if (panels.Content)
			m_ContentBrowserPanel->OnImGuiRender(&panels.Content);
		if (panels.Console)
			m_ConsolePanel->OnImGuiRender(&panels.Console);
		if (panels.Debugger)
			m_DebuggerPanel->OnImGuiRender(&panels.Debugger);
		if (panels.Settings)
			m_SettingsPanel->OnImGuiRender(&panels.Settings);
		if (m_ShowStatistics)
			m_StatisticsPanel->OnImGuiRender(&m_ShowStatistics);
		if (m_ShowProfiler)
			m_ProfilerPanel->OnImGuiRender(&m_ShowProfiler);
		// Selecting a Tile Map shows the palette to paint it with (once per selection: closing it keeps it closed).
		Entity primary = GetPrimarySelection();
		const UUID tileMapSelected = primary && primary.HasComponent<TileMapComponent>() ? primary.GetUUID() : UUID(0);
		if (tileMapSelected != 0 && tileMapSelected != m_TilePaletteShownFor)
			m_ShowTilePalette = true;
		m_TilePaletteShownFor = tileMapSelected;
		if (m_ShowTilePalette)
		{
			// A layout saved before the palette existed has no place for it: it joins the Content panel's tabs.
			if (!ImGui::FindWindowByName(TilePalettePanel::WindowName))
			{
				if (const ImGuiWindow* content = ImGui::FindWindowByName("Content"); content && content->DockId != 0)
					ImGui::SetNextWindowDockID(content->DockId, ImGuiCond_FirstUseEver);
			}
			m_TilePalettePanel->OnImGuiRender(&m_ShowTilePalette);
		}
		if (m_ShowStateMachine)
		{
			// A layout saved before the panel existed has no place for it: it joins the Content panel's tabs.
			if (!ImGui::FindWindowByName(StateMachinePanel::WindowName))
			{
				if (const ImGuiWindow* content = ImGui::FindWindowByName("Content"); content && content->DockId != 0)
					ImGui::SetNextWindowDockID(content->DockId, ImGuiCond_FirstUseEver);
			}
			m_StateMachinePanel->OnImGuiRender(&m_ShowStateMachine);
		}
		if (IsInEffectMode())
		{
			// It joins the Content panel's tabs, at the front, the first time an effect opens.
			if (!ImGui::FindWindowByName(EffectPanel::WindowName))
			{
				if (const ImGuiWindow* content = ImGui::FindWindowByName("Content"); content && content->DockId != 0)
					ImGui::SetNextWindowDockID(content->DockId, ImGuiCond_FirstUseEver);
				ImGui::SetNextWindowFocus();
			}
			m_EffectPanel->OnImGuiRender();
		}
		if (m_ShowTimeline)
		{
			// A layout saved before the panel existed has no place for it: it joins the Content panel's tabs.
			if (!ImGui::FindWindowByName(TimelinePanel::WindowName))
			{
				if (const ImGuiWindow* content = ImGui::FindWindowByName("Content"); content && content->DockId != 0)
					ImGui::SetNextWindowDockID(content->DockId, ImGuiCond_FirstUseEver);
			}
			m_TimelinePanel->OnImGuiRender(&m_ShowTimeline);
			// Brought to the front of its dock once it exists (the first frame it may not be docked yet). A dock
			// shows the tab of the window that has focus, so this waits until the viewport's own focus (the
			// Animation workspace shows it too) has been given, or that would take the focus back.
			if (m_FocusTimeline && !m_FocusViewport)
			{
				if (m_TimelinePanel->IsVisible())
					m_FocusTimeline = false;
				else
					ImGui::SetWindowFocus(TimelinePanel::WindowName);
			}
		}
		else
			m_TimelinePanel->EndPreview();
		DrawViewport();
		m_ScriptEditorPanel->OnImGuiRender();
		DrawDialogs();
		if (m_ShowDemoWindow)
			ImGui::ShowDemoWindow(&m_ShowDemoWindow);

		HandleShortcuts();

		// Any finished widget interaction (drag, text edit, checkbox, gizmo) becomes one undo step.
		const bool editing = (ImGui::IsAnyItemActive() && !m_TimelinePanel->HasActiveItem()) || ImGuizmo::IsUsing();
		if (m_WasEditingWidget && !editing)
			CommitChange("Edit");
		m_WasEditingWidget = editing;

		UpdateWindowTitle();
	}

	void EditorLayer::SetWorkspace(Workspace workspace)
	{
		if (workspace == Workspace::Script)
			m_ScriptEditorPanel->Focus();
		else
			m_FocusViewport = true;
		if (workspace == Workspace::Animation)
		{
			m_ShowTimeline = true;
			m_FocusTimeline = true;
		}
	}

	Workspace EditorLayer::GetWorkspace() const
	{
		if (m_ScriptEditorPanel->IsVisible() && !m_ViewportVisible)
			return Workspace::Script;
		return m_ShowTimeline && m_TimelinePanel->IsVisible() ? Workspace::Animation : Workspace::Scene;
	}

	void EditorLayer::BuildDefaultLayout(unsigned int dockspaceID)
	{
		ImGui::DockBuilderRemoveNode(dockspaceID);
		ImGui::DockBuilderAddNode(dockspaceID, ImGuiDockNodeFlags_DockSpace);
		const ImVec2 size = ImGui::GetMainViewport()->WorkSize;
		ImGui::DockBuilderSetNodeSize(dockspaceID, size);

		ImGuiID center = dockspaceID;
		ImGuiID left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.18f, nullptr, &center);
		ImGuiID right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.26f, nullptr, &center);
		ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.30f, nullptr, &center);

		ImGui::DockBuilderDockWindow("Hierarchy", left);
		ImGui::DockBuilderDockWindow("Inspector", right);
		ImGui::DockBuilderDockWindow("Settings", right);
		ImGui::DockBuilderDockWindow("Content", bottom);
		ImGui::DockBuilderDockWindow("Console", bottom);
		ImGui::DockBuilderDockWindow(DebuggerPanel::WindowName, bottom);
		ImGui::DockBuilderDockWindow(TilePalettePanel::WindowName, bottom);
		ImGui::DockBuilderDockWindow(TimelinePanel::WindowName, bottom);
		ImGui::DockBuilderDockWindow("Viewport", center);
		ImGui::DockBuilderDockWindow(ScriptEditorPanel::WindowName, center);
		ImGui::DockBuilderFinish(dockspaceID);

		SetWorkspace(Workspace::Scene);
		ImGui::SetWindowFocus("Inspector");
		ImGui::SetWindowFocus("Content");
	}

	void EditorLayer::DrawMenuBar()
	{
		// Design F's title bar (made taller when the root window begins), with the search, the scene and Play in it.
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 11.0f));
		if (!ImGui::BeginMenuBar())
		{
			ImGui::PopStyleVar();
			return;
		}

		// Brand mark, centered in the bar
		const ImGuiWindow* barWindow = ImGui::GetCurrentWindow();
		const float barHeight = barWindow->MenuBarHeight;
		const float logoSize = std::round(barHeight * 0.86f);
		ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, barWindow->Pos.y + barWindow->TitleBarHeight + (barHeight - logoSize) * 0.5f));
		DrawLogo(logoSize);
		ImGui::PushFont(Theme::GetFonts().Bold, 0.0f);
		ImGui::TextUnformatted("MageCap Bellows");
		ImGui::PopFont();
		ImGui::Dummy(ImVec2(8.0f, 0.0f));

		const bool editing = m_SceneState == SceneState::Edit;
		if (ImGui::BeginMenu("File"))
		{
			if (ImGui::MenuItem(ICON_FOLDER_PLUS "  New Project..."))
				m_ProjectManager->ShowNewProjectDialog();
			if (ImGui::MenuItem(ICON_FOLDER_OPEN "  Open Project..."))
				m_ShowOpenProjectDialog = true;
			const std::vector<std::string> recentProjects = m_Settings.GetRecentProjects(12);
			if (ImGui::BeginMenu(ICON_REFRESH_CW "  Recent Projects", !recentProjects.empty()))
			{
				for (const std::string& recent : recentProjects)
				{
					if (ImGui::MenuItem(recent.c_str()))
					{
						const std::string path = recent;
						Application::Get().SubmitToMainThread([this, path] { OpenProject(path); });
					}
				}
				ImGui::EndMenu();
			}
			if (ImGui::MenuItem(ICON_LAYOUT_GRID "  Project Manager..."))
			{
				// Like Godot's "Quit to Project List": asks about unsaved scene changes first.
				if (m_PrefabMode)
					m_DialogMessage = "Go back to the scene first: Back to Scene, in the bar over the view.";
				else if (IsSceneDirty() && m_SceneState == SceneState::Edit)
					m_ShowCloseProjectDialog = true;
				else
					Application::Get().SubmitToMainThread([this] { CloseProject(); });
			}
			ImGui::Separator();
			if (ImGui::MenuItem(ICON_FILE_PLUS "  New Scene", "Ctrl+N", false, editing))
				NewScene();
			if (ImGui::MenuItem(ICON_SAVE "  Save Scene", "Ctrl+S", false, editing))
				SaveScene();
			if (ImGui::MenuItem(ICON_SAVE "  Save Scene As...", "Ctrl+Shift+S", false, editing))
			{
				m_DialogPath = m_ScenePath.empty() ? "Scenes/NewScene.bscene" : m_ScenePath;
				m_ShowSaveSceneAsDialog = true;
			}
			if (ImGui::MenuItem(ICON_FILE_CODE "  New Script..."))
				m_ScriptEditorPanel->ShowCreateDialog();
			ImGui::Separator();
			if (ImGui::MenuItem(ICON_ROCKET "  Export Game..."))
				ShowExportDialog();
			ImGui::Separator();
			if (ImGui::MenuItem(ICON_X "  Exit"))
				RequestExit(0);
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("Edit"))
		{
			const std::string undoLabel = std::string(ICON_UNDO_2 "  Undo ") + m_UndoHistory.GetUndoDescription();
			const std::string redoLabel = std::string(ICON_REDO_2 "  Redo ") + m_UndoHistory.GetRedoDescription();
			if (ImGui::MenuItem(undoLabel.c_str(), "Ctrl+Z", false, editing && m_UndoHistory.CanUndo()))
				Undo();
			if (ImGui::MenuItem(redoLabel.c_str(), "Ctrl+Y", false, editing && m_UndoHistory.CanRedo()))
				Redo();
			ImGui::Separator();
			if (ImGui::MenuItem(ICON_COPY "  Duplicate", "Ctrl+D", false, !m_Selection.empty()))
				DuplicateSelection();
			if (ImGui::MenuItem(ICON_TRASH_2 "  Delete", "Del", false, !m_Selection.empty()))
				DeleteSelection();
			if (ImGui::MenuItem(ICON_FOCUS "  Focus Selection", "F", false, !m_Selection.empty()))
				FocusSelection();
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("Entity"))
		{
			m_HierarchyPanel->DrawCreateMenu({});
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("View"))
		{
			if (ImGui::BeginMenu(ICON_PANEL_LEFT "  Panels"))
			{
				EditorPanelVisibility& panels = m_Settings.Panels;
				ImGui::MenuItem(ICON_LIST_TREE "  Hierarchy", nullptr, &panels.Hierarchy);
				ImGui::MenuItem(ICON_SLIDERS_HORIZONTAL "  Inspector", nullptr, &panels.Inspector);
				ImGui::MenuItem(ICON_FOLDER "  Content", nullptr, &panels.Content);
				ImGui::MenuItem(ICON_TERMINAL "  Console", nullptr, &panels.Console);
				ImGui::MenuItem(ICON_BUG "  Debugger", nullptr, &panels.Debugger);
				ImGui::MenuItem(ICON_SETTINGS "  Settings", nullptr, &panels.Settings);
				ImGui::EndMenu();
			}
			ImGui::Separator();
			if (ImGui::MenuItem(ICON_LAYERS "  2D View", nullptr, m_Camera.Is2D()))
				m_Camera.Set2D(!m_Camera.Is2D());
			ImGui::MenuItem(ICON_GRID_3X3 "  Grid", nullptr, &m_Settings.ShowGrid);
			if (ImGui::MenuItem(ICON_RULER "  Rulers and Guides", "2D view", m_Settings.ShowRulers))
			{
				m_Settings.ShowRulers = !m_Settings.ShowRulers;
				m_Settings.Save();
			}
			const bool hasGuides = m_SceneState == SceneState::Edit && m_EditorScene && !m_EditorScene->GetGuides().IsEmpty();
			if (ImGui::MenuItem(ICON_TRASH_2 "  Remove All Guides", nullptr, false, hasGuides))
			{
				m_EditorScene->GetGuides() = SceneGuides();
				CommitChange("Remove all guides");
			}
			ImGui::MenuItem(ICON_MONITOR "  Game UI", nullptr, &m_Settings.ShowUI);
			ImGui::MenuItem(ICON_APERTURE "  Screen Effects", nullptr, &m_Settings.ShowScreenEffects);
			ImGui::MenuItem(ICON_LAYOUT_TEMPLATE "  UI View", nullptr, &m_Settings.UIView);
			if (ImGui::BeginMenu(ICON_SCAN "  UI View Size"))
			{
				DrawUIViewSizeMenu();
				ImGui::EndMenu();
			}
			ImGui::MenuItem(ICON_BOX "  Collider Outlines", nullptr, &m_ShowColliders);
			if (ImGui::MenuItem(ICON_SPARKLES "  Selection Glow", nullptr, m_Settings.SelectionGlow))
			{
				m_Settings.SelectionGlow = !m_Settings.SelectionGlow;
				m_Settings.Save();
			}
			ImGui::MenuItem(ICON_ACTIVITY "  Statistics", nullptr, &m_ShowStatistics);
			ImGui::MenuItem(ICON_GAUGE "  Profiler", nullptr, &m_ShowProfiler);
			ImGui::MenuItem(ICON_WORKFLOW "  State Machine", nullptr, &m_ShowStateMachine);
			ImGui::MenuItem(ICON_CHART_GANTT "  Timeline", nullptr, &m_ShowTimeline);
			ImGui::MenuItem(ICON_PAINTBRUSH "  Tile Palette", nullptr, &m_ShowTilePalette);
			ImGui::Separator();
			if (ImGui::MenuItem(ICON_LAYOUT_GRID "  Reset Layout"))
			{
				// Back to the default arrangement, with every panel shown.
				m_Settings.Panels = EditorPanelVisibility();
				m_LayoutInitialized = false;
			}
#ifdef BW_DEBUG
			ImGui::Separator();
			ImGui::MenuItem("Dear ImGui Demo", nullptr, &m_ShowDemoWindow);
#endif
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("Game"))
		{
			const bool gameWindowRunning = m_GameWindow.IsRunning();
			if (ImGui::MenuItem(ICON_PLAY "  Play", "Ctrl+P", false, editing && !gameWindowRunning))
				PlayInPreferredMode();
			if (ImGui::MenuItem(ICON_MONITOR "  Play Project in Game Window", "F5", false, editing))
				PlayInGameWindow(true);
			if (ImGui::MenuItem(ICON_MONITOR "  Play Scene in Game Window", "F6", false, editing))
				PlayInGameWindow(false);
			if (ImGui::MenuItem(ICON_PLAY "  Play Scene in Editor Viewport", nullptr, false, editing && !gameWindowRunning))
				Play();
			if (ImGui::MenuItem(ICON_PAUSE "  Pause", nullptr, m_SceneState == SceneState::Pause, !editing))
				SetPaused(m_SceneState != SceneState::Pause);
			if (ImGui::MenuItem(ICON_SQUARE "  Stop", "F8", false, !editing || gameWindowRunning))
			{
				if (!editing)
					Stop();
				StopGameWindow();
			}
			ImGui::Separator();
			if (ImGui::MenuItem("Use a Game Window for Play", nullptr, m_Settings.PlayInGameWindow))
			{
				m_Settings.PlayInGameWindow = !m_Settings.PlayInGameWindow;
				m_Settings.Save();
			}
			ImGui::Separator();
			if (ImGui::MenuItem(ICON_ROCKET "  Export Game..."))
				ShowExportDialog();
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("Help"))
		{
			m_ScriptEditorPanel->DrawHelpMenuItems();
			ImGui::Separator();
			if (ImGui::MenuItem(ICON_REFRESH_CW "  Check for Updates...", nullptr, false, !m_Updates.IsBusy()))
				CheckForUpdates(true);
			if (ImGui::MenuItem(ICON_INFO "  About MageCap Bellows"))
				m_ShowAboutDialog = true;
			ImGui::EndMenu();
		}

		const float menusEnd = ImGui::GetCursorScreenPos().x;
		const float barTop = barWindow->Pos.y + barWindow->TitleBarHeight;
		const float actionsLeft = DrawTitleBarActions(barTop, barHeight);

		// The search box (Ctrl+K), centered in the window when there's room, else between the menus
		// and the actions; just its icon when the window is narrow.
		const float scale = Theme::GetScale();
		const float gap = 14.0f * scale;
		const float room = actionsLeft - menusEnd - gap * 2.0f;
		const float boxHeight = 30.0f * scale;
		if (room > 36.0f * scale)
		{
			const bool compact = room < 200.0f * scale;
			const float boxWidth = compact ? boxHeight : std::min(380.0f * scale, room);
			const float centered = barWindow->Pos.x + (barWindow->Size.x - boxWidth) * 0.5f;
			const float x = std::clamp(centered, menusEnd + gap, actionsLeft - gap - boxWidth);
			const ImVec2 min(x, barTop + (barHeight - boxHeight) * 0.5f);
			const ImVec2 max(min.x + boxWidth, min.y + boxHeight);
			ImGui::SetCursorScreenPos(min);
			if (ImGui::InvisibleButton("##SearchBox", ImVec2(boxWidth, boxHeight)))
				OpenSearch();
			const bool hovered = ImGui::IsItemHovered();
			ImGui::SetItemTooltip("Search commands, entities, scenes and scripts (Ctrl+K)");
			ImDrawList* drawList = ImGui::GetWindowDrawList();
			drawList->AddRectFilled(min, max, Theme::Field, 9.0f * scale);
			drawList->AddRect(min, max, hovered ? Theme::BorderStrong : Theme::Border, 9.0f * scale);
			const float textY = min.y + (boxHeight - ImGui::GetFontSize()) * 0.5f;
			const float iconX = compact ? min.x + (boxWidth - ImGui::CalcTextSize(ICON_SEARCH).x) * 0.5f : min.x + 11.0f * scale;
			drawList->AddText(ImVec2(iconX, textY), Theme::TextMuted, ICON_SEARCH);
			if (!compact)
			{
				// Key caps at the right end, then the hint where there's room for it.
				float capRight = max.x - 6.0f * scale;
				for (const char* key : { "K", "Ctrl" })
				{
					const float capWidth = ImGui::CalcTextSize(key).x + 10.0f * scale;
					const ImVec2 capMin(capRight - capWidth, min.y + 6.0f * scale), capMax(capRight, max.y - 6.0f * scale);
					drawList->AddRectFilled(capMin, capMax, Theme::PanelRaised, 5.0f * scale);
					drawList->AddText(ImVec2(capMin.x + 5.0f * scale, textY), Theme::TextMuted, key);
					capRight = capMin.x - 3.0f * scale;
				}
				const char* hint = "Search or run a command";
				const float hintX = iconX + ImGui::CalcTextSize(ICON_SEARCH).x + 9.0f * scale;
				if (hintX + ImGui::CalcTextSize(hint).x < capRight - 8.0f * scale)
					drawList->AddText(ImVec2(hintX, textY), Theme::Neutral, hint);
			}
		}

		ImGui::EndMenuBar();
		ImGui::PopStyleVar();

		// A thin line under the title bar while the game runs makes play mode impossible to miss.
		if (m_SceneState != SceneState::Edit || m_GameWindow.IsRunning())
		{
			ImDrawList* drawList = ImGui::GetWindowDrawList();
			const float y = barTop + barHeight;
			drawList->AddRectFilled(ImVec2(barWindow->Pos.x, y - 2.0f * scale), ImVec2(barWindow->Pos.x + barWindow->Size.x, y),
				m_SceneState == SceneState::Pause ? Theme::Warning : Theme::Accent);
		}
	}

	float EditorLayer::DrawTitleBarActions(float barTop, float barHeight)
	{
		const float scale = Theme::GetScale();
		const ImGuiWindow* barWindow = ImGui::GetCurrentWindow();
		const float height = 30.0f * scale;
		const float y = barTop + (barHeight - height) * 0.5f;
		// Widths first, so the group can sit flush with the right edge.
		const std::string project = m_Project->GetConfig().Name;
		const std::string scene = m_PrefabMode ? std::filesystem::path(m_PrefabMode->PrefabPath).stem().string() + (m_PrefabMode->IsEffect ? " (effect)" : " (prefab)")
			: m_ScenePath.empty() ? std::string("Untitled") : std::filesystem::path(m_ScenePath).stem().string();
		const bool dirty = IsSceneDirty();
		const float slashWidth = ImGui::CalcTextSize(" / ").x;
		const float crumbsWidth = ImGui::CalcTextSize(project.c_str()).x + slashWidth + ImGui::CalcTextSize(scene.c_str()).x + (dirty ? 14.0f * scale : 0.0f);
		const bool showPlay = !m_ViewportVisible;
		const char* exportLabel = "Export game";
		const float exportWidth = ImGui::CalcTextSize(exportLabel).x + 26.0f * scale;
		const char* updateLabel = ICON_DOWNLOAD "  Update";
		const float updateWidth = m_UpdateOffered ? ImGui::CalcTextSize(updateLabel).x + 26.0f * scale : 0.0f;
		const float total = crumbsWidth + 16.0f * scale + (showPlay ? GetPlayControlsWidth(height) + 10.0f * scale : 0.0f)
			+ (m_UpdateOffered ? updateWidth + 8.0f * scale : 0.0f) + exportWidth + 12.0f * scale;
		const float left = barWindow->Pos.x + barWindow->Size.x - total;
		float x = left;

		// Project / scene, with a dot while the scene has unsaved changes.
		const float textY = barTop + (barHeight - ImGui::GetFontSize()) * 0.5f;
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		drawList->AddText(ImVec2(x, textY), Theme::TextMuted, project.c_str());
		x += ImGui::CalcTextSize(project.c_str()).x;
		drawList->AddText(ImVec2(x, textY), Theme::BorderStrong, " / ");
		x += slashWidth;
		drawList->AddText(ImVec2(x, textY), Theme::Text, scene.c_str());
		x += ImGui::CalcTextSize(scene.c_str()).x;
		if (dirty)
		{
			const ImVec2 center(x + 9.0f * scale, barTop + barHeight * 0.5f);
			drawList->AddCircleFilled(center, 3.5f * scale, Theme::NeutralBright);
			ImGui::SetCursorScreenPos(ImVec2(center.x - 6.0f * scale, center.y - 6.0f * scale));
			ImGui::InvisibleButton("##UnsavedDot", ImVec2(12.0f * scale, 12.0f * scale));
			ImGui::SetItemTooltip("Unsaved changes (Ctrl+S saves)");
			x += 14.0f * scale;
		}
		x += 16.0f * scale;

		// The bar's tall padding would push button labels down; these center them in their height.
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8.0f * scale, (height - ImGui::GetFontSize()) * 0.5f));

		// Play sits in the viewport's toolbar; here only while the viewport is hidden (the Script workspace).
		if (showPlay)
			x += DrawPlayControls(ImVec2(x, y), height) + 10.0f * scale;

		// Update: an accent button while a new version waits; it opens what's new.
		if (m_UpdateOffered)
		{
			ImGui::SetCursorScreenPos(ImVec2(x, y));
			ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f * scale);
			UI::PushPrimaryButtonColors();
			if (ImGui::Button(updateLabel, ImVec2(updateWidth, height)))
				m_ShowUpdateDialog = true;
			UI::PopPrimaryButtonColors();
			ImGui::PopStyleVar();
			if (const std::optional<UpdateManifest> manifest = m_Updates.GetManifest())
				ImGui::SetItemTooltip("MageCap Bellows %s is available", manifest->Version.c_str());
			x += updateWidth + 8.0f * scale;
		}

		// Export game: a plain raised button.
		ImGui::SetCursorScreenPos(ImVec2(x, y));
		ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f * scale);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
		ImGui::PushStyleColor(ImGuiCol_Button, Theme::ToVec4(Theme::PanelRaised));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Theme::ToVec4(Theme::BorderStrong));
		ImGui::PushStyleColor(ImGuiCol_Border, Theme::ToVec4(Theme::BorderStrong));
		if (ImGui::Button(exportLabel, ImVec2(exportWidth, height)))
			ShowExportDialog();
		ImGui::SetItemTooltip("Build the game for players to run (File, Export Game)");
		ImGui::PopStyleColor(3);
		ImGui::PopStyleVar(3);
		return left;
	}

	float EditorLayer::GetPlayControlsWidth(float height) const
	{
		const float scale = Theme::GetScale();
		const float playWidth = std::max(ImGui::CalcTextSize(ICON_PLAY "  Play").x, ImGui::CalcTextSize(ICON_SQUARE "  Stop").x) + 26.0f * scale;
		return playWidth + 1.0f * scale + 22.0f * scale + (6.0f * scale + height) * 2.0f;
	}

	float EditorLayer::DrawPlayControls(ImVec2 position, float height)
	{
		const float scale = Theme::GetScale();
		const float gap = 6.0f * scale;
		const bool editing = m_SceneState == SceneState::Edit;
		const bool running = !editing || m_GameWindow.IsRunning();
		const char* playLabel = running ? ICON_SQUARE "  Stop" : ICON_PLAY "  Play";
		const float playWidth = std::max(ImGui::CalcTextSize(ICON_PLAY "  Play").x, ImGui::CalcTextSize(ICON_SQUARE "  Stop").x) + 26.0f * scale;
		const float chevronWidth = 22.0f * scale;
		const float y = position.y;
		float x = position.x;
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8.0f * scale, (height - ImGui::GetFontSize()) * 0.5f));

		// Play (ember: the one warm button), where it plays, Pause and Step.
		ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f * scale);
		ImGui::PushStyleColor(ImGuiCol_Button, Theme::ToVec4(Theme::Accent));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Theme::ToVec4(Theme::AccentHovered));
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, Theme::ToVec4(Theme::Accent));
		// The dark label color is only for the buttons' own labels: a tooltip drawn while it's pushed
		// would take it too and be unreadable on the dark tooltip background.
		const ImVec4 labelColor(0.12f, 0.06f, 0.01f, 1.0f);
		ImGui::SetCursorScreenPos(ImVec2(x, y));
		ImGui::PushStyleColor(ImGuiCol_Text, labelColor);
		const bool togglePlay = ImGui::Button(playLabel, ImVec2(playWidth, height));
		ImGui::PopStyleColor();
		if (running)
			ImGui::SetItemTooltip("Stop (Ctrl+P or F8)");
		else
			ImGui::SetItemTooltip(m_Settings.PlayInGameWindow ? "Play in a game window (Ctrl+P; F5 plays the project, F6 the scene)"
				: "Play in the editor viewport (Ctrl+P)");
		x += playWidth + 1.0f * scale;
		ImGui::SetCursorScreenPos(ImVec2(x, y));
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, ImGui::GetStyle().FramePadding.y));
		ImGui::PushStyleColor(ImGuiCol_Text, labelColor);
		const bool openModeMenu = ImGui::Button(ICON_CHEVRON_DOWN "##PlayMode", ImVec2(chevronWidth, height));
		ImGui::PopStyleColor();
		ImGui::PopStyleVar();
		ImGui::SetItemTooltip("Where Play runs the game");
		ImGui::PopStyleColor(3);
		if (togglePlay)
			TogglePlay();
		ImGui::PopStyleVar();
		if (openModeMenu)
			ImGui::OpenPopup("##PlayModeMenu");
		if (ImGui::BeginPopup("##PlayModeMenu"))
		{
			if (ImGui::MenuItem(ICON_MONITOR "  Game window", nullptr, m_Settings.PlayInGameWindow))
			{
				m_Settings.PlayInGameWindow = true;
				m_Settings.Save();
			}
			if (ImGui::MenuItem(ICON_PLAY "  Editor viewport (debugger, live Inspector)", nullptr, !m_Settings.PlayInGameWindow))
			{
				m_Settings.PlayInGameWindow = false;
				m_Settings.Save();
			}
			ImGui::EndPopup();
		}
		x += chevronWidth + gap;
		ImGui::SetCursorScreenPos(ImVec2(x, y));
		ImGui::BeginDisabled(editing);
		if (UI::IconButton(ICON_PAUSE, "Pause", m_SceneState == SceneState::Pause, ImVec2(height, height)))
			SetPaused(m_SceneState != SceneState::Pause);
		x += height + gap;
		ImGui::SetCursorScreenPos(ImVec2(x, y));
		ImGui::BeginDisabled(m_SceneState != SceneState::Pause || m_ScriptDebugger.IsStopped());
		if (UI::IconButton(ICON_STEP_FORWARD, "Advance one frame", false, ImVec2(height, height)))
			Step(1);
		ImGui::EndDisabled();
		ImGui::EndDisabled();
		x += height + gap + 10.0f * scale;

		ImGui::PopStyleVar();
		return x - gap - 10.0f * scale - position.x;
	}

	void EditorLayer::ShowExportDialog()
	{
		if (m_DialogPath.empty() || !m_ShowExportDialog)
			m_DialogPath = (m_Project->GetProjectDirectory() / "Build").string();
		m_LastExport = {};
		m_ShowExportDialog = true;
	}

	void EditorLayer::DrawRail()
	{
		const float scale = Theme::GetScale();
		const float size = 42.0f * scale;
		const float x = (ImGui::GetWindowWidth() - size) * 0.5f;
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		ImFont* font = ImGui::GetFont();
		const float iconSize = 19.0f * scale;

		// One square button: filled with a ring and a dot under it when on, lit when hovered.
		const auto button = [&](const char* icon, const char* id, const char* tooltip, bool on)
		{
			ImGui::SetCursorPosX(x);
			const bool clicked = ImGui::InvisibleButton(id, ImVec2(size, size));
			const bool hovered = ImGui::IsItemHovered();
			ImGui::SetItemTooltip("%s", tooltip);
			const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
			if (on)
			{
				drawList->AddRectFilled(min, max, Theme::PanelRaised, 12.0f * scale);
				drawList->AddRect(min, max, Theme::BorderStrong, 12.0f * scale);
				drawList->AddCircleFilled(ImVec2((min.x + max.x) * 0.5f, max.y - 6.0f * scale), 2.0f * scale, Theme::Text);
			}
			else if (hovered)
			{
				drawList->AddRectFilled(min, max, Theme::WithAlpha(Theme::PanelRaised, 150), 12.0f * scale);
			}
			const ImVec2 glyph = font->CalcTextSizeA(iconSize, FLT_MAX, 0.0f, icon);
			drawList->AddText(font, iconSize, ImVec2(min.x + (size - glyph.x) * 0.5f, min.y + (size - glyph.y) * 0.5f - (on ? 2.0f * scale : 0.0f)),
				on || hovered ? Theme::Text : Theme::TextMuted, icon);
			ImGui::Dummy(ImVec2(0.0f, 4.0f * scale));
			return clicked;
		};

		ImGui::Dummy(ImVec2(0.0f, 4.0f * scale));
		const Workspace workspace = GetWorkspace();
		if (button(ICON_BOX, "##RailScene", "Scene: the 3D scene and viewport", workspace == Workspace::Scene))
			SetWorkspace(Workspace::Scene);
		if (button(ICON_CODE, "##RailScript", "Script: the Script Editor for ForgeScript and Python", workspace == Workspace::Script))
			SetWorkspace(Workspace::Script);
		if (button(ICON_CHART_GANTT, "##RailAnimation", "Animation: the viewport and the Timeline, to keyframe the selected entity's timeline", workspace == Workspace::Animation))
			SetWorkspace(Workspace::Animation);
		if (button(ICON_GAUGE, "##RailProfiler", "Profiler: where each frame's time goes (show or hide)", m_ShowProfiler))
			m_ShowProfiler = !m_ShowProfiler;
		EditorPanelVisibility& panels = m_Settings.Panels;
		if (button(ICON_FOLDER, "##RailContent", "Content: the project's assets (show or hide)", panels.Content))
		{
			panels.Content = !panels.Content;
			if (panels.Content)
				ImGui::SetWindowFocus("Content");
		}

		// Settings at the bottom.
		ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY(), ImGui::GetWindowHeight() - size - 12.0f * scale));
		if (button(ICON_SETTINGS, "##RailSettings", "Settings: the scene's and project's settings (show or hide)", panels.Settings))
		{
			panels.Settings = !panels.Settings;
			if (panels.Settings)
				ImGui::SetWindowFocus("Settings");
		}
	}

	void EditorLayer::DrawPanelCards(ImDrawList* drawList, ImDrawListSplitter& layers, unsigned int dockspaceID)
	{
		const float scale = Theme::GetScale();
		const float radius = Theme::PanelRadius * scale;

		// The visible panels (leaf nodes holding windows) and the gaps between neighbors.
		std::vector<ImRect> cards;
		struct Gap { ImRect Rect; ImGuiAxis Axis; };
		std::vector<Gap> gaps;
		const std::function<void(ImGuiDockNode*)> visit = [&](ImGuiDockNode* node)
		{
			if (!node || !node->IsVisible)
				return;
			if (node->IsLeafNode())
			{
				if (node->Windows.Size > 0)
					cards.emplace_back(node->Pos, node->Pos + node->Size);
				return;
			}
			ImGuiDockNode* first = node->ChildNodes[0];
			ImGuiDockNode* second = node->ChildNodes[1];
			visit(first);
			visit(second);
			if (first && second && first->IsVisible && second->IsVisible)
			{
				const ImGuiAxis axis = node->SplitAxis;
				ImRect gap(node->Pos, node->Pos + node->Size);
				gap.Min[axis] = first->Pos[axis] + first->Size[axis];
				gap.Max[axis] = second->Pos[axis];
				gaps.push_back({ gap, axis });
			}
		};
		visit(ImGui::DockBuilderGetNode(dockspaceID));

		layers.SetCurrentChannel(drawList, 0);
		for (const ImRect& card : cards)
			drawList->AddRectFilled(card.Min, card.Max, Theme::Panel, radius);

		layers.SetCurrentChannel(drawList, 2);
		for (const ImRect& card : cards)
		{
			// The tab bar is drawn square over the card's top corners: cut them back to round.
			drawList->PathLineTo(card.Min);
			drawList->PathArcTo(ImVec2(card.Min.x + radius, card.Min.y + radius), radius, IM_PI, IM_PI * 1.5f, 8);
			drawList->PathFillConcave(Theme::Background);
			drawList->PathLineTo(ImVec2(card.Max.x, card.Min.y));
			drawList->PathArcTo(ImVec2(card.Max.x - radius, card.Min.y + radius), radius, IM_PI * 1.5f, IM_PI * 2.0f, 8);
			drawList->PathFillConcave(Theme::Background);
			drawList->AddRect(card.Min, card.Max, Theme::Border, radius);
		}
		// A small grip in the middle of each gap shows it can be dragged.
		for (const Gap& gap : gaps)
		{
			const ImVec2 center = gap.Rect.GetCenter();
			const float length = 14.0f * scale, width = 1.5f * scale;
			const ImVec2 half = gap.Axis == ImGuiAxis_X ? ImVec2(width, length) : ImVec2(length, width);
			drawList->AddRectFilled(center - half, center + half, Theme::BorderStrong, width);
		}
	}

	void EditorLayer::OpenSearch(const std::string& query)
	{
		m_SearchEntries = CollectSearchEntries();
		m_SearchQuery = query;
		m_SearchSelected = 0;
		m_SearchOpen = true;
		m_SearchJustOpened = true;
	}

	std::vector<EditorLayer::SearchEntry> EditorLayer::CollectSearchEntries()
	{
		using CommandSearch::ResultKind;
		std::vector<SearchEntry> entries;
		const auto add = [&](ResultKind kind, std::string name, std::string detail, bool enabled, std::function<void()> run)
		{
			entries.push_back({ { kind, std::move(name), std::move(detail), enabled }, std::move(run) });
		};
		const auto command = [&](std::string name, std::string shortcut, bool enabled, std::function<void()> run)
		{
			add(ResultKind::Command, std::move(name), std::move(shortcut), enabled, std::move(run));
		};
		const bool editing = m_SceneState == SceneState::Edit;
		const bool gameWindowRunning = m_GameWindow.IsRunning();
		const bool hasSelection = !m_Selection.empty();

		// Commands: the menus' items, named as there.
		command("Save Scene", "Ctrl+S", editing, [this] { SaveScene(); });
		command("Save Scene As...", "Ctrl+Shift+S", editing, [this]
		{
			m_DialogPath = m_ScenePath.empty() ? "Scenes/NewScene.bscene" : m_ScenePath;
			m_ShowSaveSceneAsDialog = true;
		});
		command("New Scene", "Ctrl+N", editing, [this] { NewScene(); });
		command("New Script...", "", true, [this] { m_ScriptEditorPanel->ShowCreateDialog(); });
		command("Play", "Ctrl+P", editing && !gameWindowRunning, [this] { PlayInPreferredMode(); });
		command("Play Project in Game Window", "F5", editing, [this] { PlayInGameWindow(true); });
		command("Play Scene in Game Window", "F6", editing, [this] { PlayInGameWindow(false); });
		command("Play Scene in Editor Viewport", "", editing && !gameWindowRunning, [this] { Play(); });
		command("Pause", "", !editing, [this] { SetPaused(m_SceneState != SceneState::Pause); });
		command("Stop", "F8", !editing || gameWindowRunning, [this]
		{
			if (m_SceneState != SceneState::Edit)
				Stop();
			StopGameWindow();
		});
		command("Undo", "Ctrl+Z", editing && m_UndoHistory.CanUndo(), [this] { Undo(); });
		command("Redo", "Ctrl+Y", editing && m_UndoHistory.CanRedo(), [this] { Redo(); });
		command("Duplicate", "Ctrl+D", hasSelection, [this] { DuplicateSelection(); });
		command("Delete", "Del", hasSelection, [this] { DeleteSelection(); });
		command("Focus Selection", "F", hasSelection, [this] { FocusSelection(); });
		command("Export Game...", "", true, [this] { ShowExportDialog(); });
		command("Scene Workspace", "", true, [this] { SetWorkspace(Workspace::Scene); });
		command("Script Workspace", "", true, [this] { SetWorkspace(Workspace::Script); });
		command("Animation Workspace", "", true, [this] { SetWorkspace(Workspace::Animation); });

		// Switches show their state in their name, so the one listed is the one that happens.
		const auto toggle = [&](const char* what, bool& value)
		{
			command(std::string(value ? "Hide " : "Show ") + what, "View", true, [&value] { value = !value; });
		};
		EditorPanelVisibility& panels = m_Settings.Panels;
		toggle("Hierarchy", panels.Hierarchy);
		toggle("Inspector", panels.Inspector);
		toggle("Content", panels.Content);
		toggle("Console", panels.Console);
		toggle("Debugger", panels.Debugger);
		toggle("Settings", panels.Settings);
		toggle("Grid", m_Settings.ShowGrid);
		toggle("Game UI", m_Settings.ShowUI);
		toggle("Screen Effects", m_Settings.ShowScreenEffects);
		toggle("UI View", m_Settings.UIView);
		toggle("Collider Outlines", m_ShowColliders);
		command(m_Settings.SelectionGlow ? "Hide Selection Glow" : "Show Selection Glow", "View", true, [this]
		{
			m_Settings.SelectionGlow = !m_Settings.SelectionGlow;
			m_Settings.Save();
		});
		toggle("Statistics", m_ShowStatistics);
		toggle("Profiler", m_ShowProfiler);
		toggle("Tile Palette", m_ShowTilePalette);
		toggle("State Machine", m_ShowStateMachine);
		toggle("Timeline", m_ShowTimeline);
		command("Reset Layout", "View", true, [this]
		{
			m_Settings.Panels = EditorPanelVisibility();
			m_LayoutInitialized = false;
		});
		command("Open Project...", "", true, [this] { m_ShowOpenProjectDialog = true; });
		command("Project Manager...", "", true, [this]
		{
			if (m_PrefabMode)
				m_DialogMessage = "Go back to the scene first: Back to Scene, in the bar over the view.";
			else if (IsSceneDirty() && m_SceneState == SceneState::Edit)
				m_ShowCloseProjectDialog = true;
			else
				Application::Get().SubmitToMainThread([this] { CloseProject(); });
		});
		command("About MageCap Bellows", "Help", true, [this] { m_ShowAboutDialog = true; });
		command("Check for Updates", "Help", !m_Updates.IsBusy(), [this] { CheckForUpdates(true); });

		// Entities of the scene being edited or played: picking one selects it and frames it.
		if (const Ref<Scene>& scene = GetActiveScene())
		{
			for (Entity entity : scene->GetAllEntities())
			{
				std::string detail;
				if (Entity parent = entity.GetParent())
					detail = "in " + parent.GetName();
				else if (const SceneGroup* group = scene->FindGroup(scene->GetEntityGroup(entity)))
					detail = group->Name;
				const UUID id = entity.GetUUID();
				add(ResultKind::Entity, entity.GetName(), std::move(detail), true, [this, id]
				{
					const Ref<Scene>& active = GetActiveScene();
					Entity found = active ? active->TryGetEntityByUUID(id) : Entity();
					if (!found)
						return;
					SetWorkspace(Workspace::Scene);
					Select(found);
					FocusSelection();
				});
			}
		}

		// Scenes and scripts in the project's assets.
		const std::filesystem::path assets = m_Project->GetAssetDirectory();
		std::error_code error;
		size_t visited = 0;
		for (auto it = std::filesystem::recursive_directory_iterator(assets, std::filesystem::directory_options::skip_permission_denied, error);
			it != std::filesystem::recursive_directory_iterator() && !error && visited < 20000; it.increment(error), visited++)
		{
			const std::filesystem::path& path = it->path();
			const std::string fileName = path.filename().string();
			if (!fileName.empty() && fileName[0] == '.')
			{
				// Hidden folders (.bellows caches and the like) hold nothing to open.
				if (it->is_directory(error))
					it.disable_recursion_pending();
				continue;
			}
			if (!it->is_regular_file(error))
				continue;
			const AssetType type = AssetManager::GetAssetType(path);
			if (type != AssetType::Scene && type != AssetType::Script)
				continue;
			std::string folder = std::filesystem::relative(path.parent_path(), assets, error).generic_string();
			if (folder == ".")
				folder.clear();
			if (type == AssetType::Scene)
			{
				const std::string assetPath = std::filesystem::relative(path, assets, error).generic_string();
				add(ResultKind::Scene, fileName, std::move(folder), editing, [this, assetPath]
				{
					Application::Get().SubmitToMainThread([this, assetPath] { OpenScene(assetPath); });
				});
			}
			else
			{
				add(ResultKind::Script, fileName, std::move(folder), true, [this, path]
				{
					m_ScriptEditorPanel->OpenScript(path);
					SetWorkspace(Workspace::Script);
				});
			}
		}
		return entries;
	}

	void EditorLayer::DrawSearch()
	{
		if (!m_SearchOpen)
			return;

		const float scale = Theme::GetScale();
		const ImGuiViewport* viewport = ImGui::GetMainViewport();
		const float width = std::min(600.0f * scale, viewport->WorkSize.x - 40.0f * scale);
		ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + (viewport->WorkSize.x - width) * 0.5f, viewport->WorkPos.y + 52.0f * scale));
		ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(width, FLT_MAX));
		ImGui::SetNextWindowViewport(viewport->ID);
		if (m_SearchJustOpened)
			ImGui::SetNextWindowFocus();
		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 12.0f * scale);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f * scale, 8.0f * scale));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
		ImGui::PushStyleColor(ImGuiCol_WindowBg, Theme::ToVec4(Theme::Panel));
		ImGui::PushStyleColor(ImGuiCol_Border, Theme::ToVec4(Theme::BorderStrong));
		const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings
			| ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoScrollbar;
		ImGui::Begin("##Search", nullptr, flags);
		ImGui::PopStyleColor(2);
		ImGui::PopStyleVar(3);

		std::function<void()> run;
		bool close = false;

		if (m_SearchJustOpened)
			ImGui::SetKeyboardFocusHere();
		ImGui::SetNextItemWidth(-FLT_MIN);
		if (ImGui::InputTextWithHint("##SearchQuery", ICON_SEARCH "  Search commands, entities, scenes and scripts", &m_SearchQuery))
			m_SearchSelected = 0;

		std::vector<CommandSearch::Item> items;
		items.reserve(m_SearchEntries.size());
		for (const SearchEntry& entry : m_SearchEntries)
			items.push_back(entry.Item);
		const std::vector<size_t> results = CommandSearch::Rank(items, m_SearchQuery, 12);
		const int count = static_cast<int>(results.size());
		if (count > 0)
		{
			if (ImGui::IsKeyPressed(ImGuiKey_DownArrow))
				m_SearchSelected = (m_SearchSelected + 1) % count;
			if (ImGui::IsKeyPressed(ImGuiKey_UpArrow))
				m_SearchSelected = (m_SearchSelected + count - 1) % count;
		}
		m_SearchSelected = count > 0 ? std::clamp(m_SearchSelected, 0, count - 1) : 0;
		if (ImGui::IsKeyPressed(ImGuiKey_Escape))
			close = true;
		if ((ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)) && count > 0)
		{
			const SearchEntry& entry = m_SearchEntries[results[m_SearchSelected]];
			if (entry.Item.Enabled)
			{
				run = entry.Run;
				close = true;
			}
		}

		ImGui::Dummy(ImVec2(0.0f, 2.0f * scale));
		if (count == 0)
			UI::TextMuted("Nothing matches. Try fewer letters.");
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const float rowHeight = 30.0f * scale;
		for (int i = 0; i < count; i++)
		{
			const SearchEntry& entry = m_SearchEntries[results[i]];
			const CommandSearch::Item& item = entry.Item;
			ImGui::PushID(i);
			const bool clicked = ImGui::InvisibleButton("##Result", ImVec2(ImGui::GetContentRegionAvail().x, rowHeight));
			const bool hovered = ImGui::IsItemHovered();
			// The mouse picks a row only when it moves, so a still pointer doesn't fight the arrow keys.
			const ImVec2 mouseDelta = ImGui::GetIO().MouseDelta;
			if (hovered && (mouseDelta.x != 0.0f || mouseDelta.y != 0.0f))
				m_SearchSelected = i;
			const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
			if (i == m_SearchSelected)
				drawList->AddRectFilled(min, max, Theme::PanelRaised, 7.0f * scale);
			const char* icon = item.Kind == CommandSearch::ResultKind::Command ? ICON_ZAP
				: item.Kind == CommandSearch::ResultKind::Entity ? ICON_BOX
				: item.Kind == CommandSearch::ResultKind::Scene ? ICON_CLAPPERBOARD : ICON_FILE_CODE;
			const ImU32 textColor = item.Enabled ? Theme::Text : Theme::TextDisabled;
			const float textY = min.y + (rowHeight - ImGui::GetFontSize()) * 0.5f;
			drawList->AddText(ImVec2(min.x + 10.0f * scale, textY), item.Enabled ? Theme::TextMuted : Theme::TextDisabled, icon);
			drawList->AddText(ImVec2(min.x + 36.0f * scale, textY), textColor, item.Name.c_str());
			const std::string detail = item.Detail.empty() ? std::string(CommandSearch::KindName(item.Kind)) : item.Detail;
			const float detailWidth = ImGui::CalcTextSize(detail.c_str()).x;
			drawList->AddText(ImVec2(max.x - detailWidth - 10.0f * scale, textY), item.Enabled ? Theme::Neutral : Theme::TextDisabled, detail.c_str());
			if (clicked && item.Enabled)
			{
				run = entry.Run;
				close = true;
			}
			ImGui::PopID();
		}
		ImGui::Dummy(ImVec2(0.0f, 2.0f * scale));
		UI::TextMuted("Up and Down choose, Enter runs, Esc closes");

		// Clicking anywhere else closes it, as a menu would.
		if (!m_SearchJustOpened && !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
			close = true;
		m_SearchJustOpened = false;
		ImGui::End();

		if (close)
			CloseSearch();
		if (run)
			run();
	}

	void EditorLayer::DrawStatusBar()
	{
		const float scale = Theme::GetScale();
		ImGui::PushStyleColor(ImGuiCol_ChildBg, Theme::ToVec4(Theme::Background));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f * scale, 3.0f * scale));
		ImGui::BeginChild("##StatusBar", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
		ImGui::PopStyleVar();
		ImGui::PopStyleColor();

		ImGui::PushFont(Theme::GetFonts().Regular, 0.0f);
		const bool gameWindowRunning = m_GameWindow.IsRunning();
		const char* stateText = m_SceneState == SceneState::Edit ? (gameWindowRunning ? "Running in a game window" : "Editing")
			: (m_SceneState == SceneState::Play ? "Playing" : (m_ScriptDebugger.IsStopped() ? "Stopped in a script" : "Paused"));
		const ImU32 stateColor = m_SceneState == SceneState::Edit ? (gameWindowRunning ? Theme::Accent : Theme::TextMuted)
			: (m_SceneState == SceneState::Play ? Theme::Accent : Theme::Warning);
		ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(stateColor));
		ImGui::Text(ICON_CIRCLE " %s", stateText);
		ImGui::PopStyleColor();

		ImGui::SameLine(0.0f, 18.0f * scale);
		const std::string scene = (m_PrefabMode ? (m_PrefabMode->IsEffect ? "Effect " : "Prefab ") + m_PrefabMode->PrefabPath : m_ScenePath.empty() ? std::string("Untitled scene") : m_ScenePath)
			+ (IsSceneDirty() ? "  (unsaved)" : "");
		UI::TextMuted(scene.c_str());

		const SceneRendererStatistics& stats = m_ViewportRenderer->GetStatistics();
		const float frameTime = Application::Get().GetLastFrameTime() * 1000.0f;
		m_FrameTimes[m_FrameTimeIndex] = frameTime;
		m_FrameTimeIndex = (m_FrameTimeIndex + 1) % m_FrameTimes.size();

		std::string right = fmt::format("{:.1f} ms    {} entities    {} draws    {:.1f}k tris",
			frameTime, GetActiveScene() ? GetActiveScene()->GetEntityCount() : 0, stats.DrawCalls, static_cast<double>(stats.Triangles) / 1000.0);
		if (m_AgentServer.IsRunning())
			right += fmt::format("    " ICON_BOT " Agent :{}", m_AgentServer.GetPort());
		const std::string version = "MageCap Bellows " BW_VERSION;
		const float gap = 18.0f * scale;
		const float versionWidth = ImGui::CalcTextSize(version.c_str()).x;
		const float rightWidth = ImGui::CalcTextSize(right.c_str()).x;
		const ImVec2 sparkSize(std::round(60.0f * scale), std::round(ImGui::GetTextLineHeight() * 0.8f));
		const float rightEdge = ImGui::GetWindowWidth() - 12.0f * scale;
		const float versionX = rightEdge - versionWidth;
		const float rightX = versionX - gap - rightWidth;
		const float sparkX = rightX - 8.0f * scale - sparkSize.x;

		// The frame-time sparkline: the last 60 frames, with headroom over the slowest (at least 33 ms, two
		// 60 Hz frames), so a steady frame rate draws a line through the middle rather than along the top.
		if (sparkX > ImGui::GetCursorPosX() + gap)
		{
			ImGui::SameLine(sparkX);
			const ImVec2 origin = ImGui::GetCursorScreenPos();
			const ImVec2 sparkMin(origin.x, origin.y + (ImGui::GetTextLineHeight() - sparkSize.y) * 0.5f);
			const float slowest = *std::max_element(m_FrameTimes.begin(), m_FrameTimes.end());
			const float top = std::max(slowest * 1.6f, 33.3f);
			ImDrawList* drawList = ImGui::GetWindowDrawList();
			std::array<ImVec2, 60> points{};
			for (size_t i = 0; i < m_FrameTimes.size(); ++i)
			{
				const float value = m_FrameTimes[(m_FrameTimeIndex + i) % m_FrameTimes.size()];
				points[i] = ImVec2(sparkMin.x + sparkSize.x * static_cast<float>(i) / static_cast<float>(m_FrameTimes.size() - 1),
					sparkMin.y + sparkSize.y * (1.0f - std::clamp(value / top, 0.0f, 1.0f)));
			}
			drawList->AddPolyline(points.data(), static_cast<int>(points.size()), Theme::Accent, 1.25f * scale);
			ImGui::Dummy(sparkSize);
			if (ImGui::IsItemHovered())
				ImGui::SetTooltip("Frame time over the last %d frames (the slowest took %.1f ms)", static_cast<int>(m_FrameTimes.size()), static_cast<double>(slowest));
		}
		if (rightX > ImGui::GetCursorPosX())
		{
			ImGui::SameLine(rightX);
			UI::TextMuted(right.c_str());
		}
		ImGui::SameLine(versionX);
		UI::TextMuted(version.c_str());
		ImGui::PopFont();

		ImGui::EndChild();
	}

	void EditorLayer::DrawViewport()
	{
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
		if (m_FocusViewport)
		{
			ImGui::SetNextWindowFocus();
			m_FocusViewport = false;
		}
		UI::PrepareDockedBackground("Viewport");
		const bool visible = ImGui::Begin("Viewport", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
		ImGui::PopStyleVar();
		m_ViewportVisible = visible;
		if (!visible)
		{
			m_ViewportFocused = false;
			m_ViewportHovered = false;
			ImGui::End();
			return;
		}

		m_ViewportFocused = ImGui::IsWindowFocused();
		m_ViewportHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && !ImGui::IsAnyItemHovered();
		if (m_ViewportHovered)
			m_ViewportMouseWheel += ImGui::GetIO().MouseWheel;

		const ImVec2 available = ImGui::GetContentRegionAvail();
		const ImVec2 cursor = ImGui::GetCursorScreenPos();
		m_ViewportSize = glm::vec2(std::max(available.x, 1.0f), std::max(available.y, 1.0f));
		m_ViewportPosition = glm::vec2(cursor.x, cursor.y);

		// The image fills the viewport, except in the UI view, where the game's screen is fitted and letterboxed.
		ImVec2 imageSize = available;
		m_ViewportImageOrigin = m_ViewportPosition;
		const glm::vec2 rendered(static_cast<float>(std::max(m_ViewportRenderer->GetViewportWidth(), 1u)),
			static_cast<float>(std::max(m_ViewportRenderer->GetViewportHeight(), 1u)));
		if (IsInUIView())
		{
			const float fit = std::min(m_ViewportSize.x / rendered.x, m_ViewportSize.y / rendered.y);
			imageSize = ImVec2(std::max(std::floor(rendered.x * fit), 1.0f), std::max(std::floor(rendered.y * fit), 1.0f));
			m_ViewportImageOrigin = glm::floor(m_ViewportPosition + (m_ViewportSize - glm::vec2(imageSize.x, imageSize.y)) * 0.5f);
			ImGui::GetWindowDrawList()->AddRectFilled(cursor, ImVec2(cursor.x + available.x, cursor.y + available.y), Theme::Background,
				Theme::PanelRadius * Theme::GetScale(), ImDrawFlags_RoundBottom);
			ImGui::SetCursorScreenPos(ImVec2(m_ViewportImageOrigin.x, m_ViewportImageOrigin.y));
		}
		m_ViewportImageScale = glm::vec2(imageSize.x, imageSize.y) / rendered;
		// Filling its card, the image's bottom corners are rounded like the card's.
		const ImVec2 imageMin = ImGui::GetCursorScreenPos();
		const ImVec2 imageMax(imageMin.x + imageSize.x, imageMin.y + imageSize.y);
		ImGui::Dummy(imageSize);
		if (nvrhi::ITexture* image = m_ViewportRenderer->GetFinalImage())
		{
			const float rounding = IsInUIView() ? 0.0f : Theme::PanelRadius * Theme::GetScale();
			ImGui::GetWindowDrawList()->AddImageRounded(ImTextureRef(reinterpret_cast<ImTextureID>(image)), imageMin, imageMax,
				ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), IM_COL32_WHITE, rounding, ImDrawFlags_RoundBottom);
		}

		if (ImGui::BeginDragDropTarget())
		{
			if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(UI::AssetPayload))
				HandleViewportDrop(std::string(static_cast<const char*>(payload->Data)));
			ImGui::EndDragDropTarget();
		}

		// The 2D view's guides take the mouse first (they're thin, and the gizmo's handles still win), and
		// draw under the gizmo.
		m_GuidesHaveMouse = false;
		if (ShowsRulers())
		{
			const ViewportGuides::Frame frame = GetGuidesFrame();
			m_GuidesHaveMouse = m_ViewportGuides.Update(frame, GetActiveScene()->GetGuides());
			const std::string change = m_ViewportGuides.TakeFinishedChange();
			if (!change.empty())
				CommitChange(change);
			m_ViewportGuides.DrawGuides(frame, GetActiveScene()->GetGuides(), m_SnappedVerticalGuide, m_SnappedHorizontalGuide);
		}

		DrawPathOverlays();
		ImGuizmo::Enable(!m_GuidesHaveMouse);
		DrawGizmo();
		ImGuizmo::Enable(true);

		bool rectToolHasMouse = false;
		if (IsInUIView() && GetActiveScene())
		{
			const UIRectTool::ImageMapping mapping { m_ViewportImageOrigin, m_ViewportImageScale };
			rectToolHasMouse = m_UIRectTool.OnImGui(*GetActiveScene(), GetPrimarySelection(), mapping, m_ViewportHovered, m_SceneState == SceneState::Edit);
			const std::string finished = m_UIRectTool.TakeFinishedDrag();
			if (!finished.empty())
				CommitChange(finished);
			if (m_UIRectTool.TakeClick())
			{
				const ImVec2 mouse = ImGui::GetMousePos();
				PickEntity(glm::vec2(mouse.x - cursor.x, mouse.y - cursor.y));
			}
		}

		const bool tilePainting = UpdateTilePainting();
		const bool terrainSculpting = UpdateTerrainSculpting();
		const bool voxelSculpting = UpdateVoxelSculpting();
		const bool pathEditing = UpdatePathEditing();
		const bool canPick = (m_SceneState == SceneState::Edit || !IsUsingGameCamera()) && !tilePainting && !terrainSculpting && !voxelSculpting
			&& !pathEditing
			&& !m_GuidesHaveMouse;
		const ImVec2 pointer = ImGui::GetMousePos();
		const bool overOverlay = std::any_of(m_ViewportOverlays.begin(), m_ViewportOverlays.end(), [&](const glm::vec4& rect)
		{
			return pointer.x >= rect.x && pointer.y >= rect.y && pointer.x <= rect.z && pointer.y <= rect.w;
		});
		if (canPick && !rectToolHasMouse && !overOverlay && m_ViewportHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::GetIO().KeyAlt
			&& !ImGuizmo::IsOver() && !ImGuizmo::IsUsing() && !m_CameraControlActive)
		{
			const ImVec2 mouse = ImGui::GetMousePos();
			PickEntity(glm::vec2(mouse.x - cursor.x, mouse.y - cursor.y));
		}

		// Right-click capture: keep the viewport focused while flying.
		if (m_ViewportHovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle)))
			ImGui::SetWindowFocus();

		if (ShowsRulers())
			m_ViewportGuides.DrawRulers(GetGuidesFrame());
		DrawViewportToolbar();

		if (!GetActiveScene())
			UI::CenteredText("No scene is open");

		ImGui::End();
	}

	void EditorLayer::DrawViewportToolbar()
	{
		// Design F: one floating toolbar at the top center (tools, snapping, space, Play), the view
		// switches and the orientation gizmo at the top right, the camera speed and the frame's times
		// along the bottom. Centered, the toolbar keeps clear of a game UI anchored to a corner.
		const float scale = Theme::GetScale();
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const float buttonSize = ImGui::GetFrameHeight();
		const float padding = 4.0f * scale;
		const float margin = 10.0f * scale;
		const ImU32 floatFill = Theme::WithAlpha(Theme::Panel, 235);
		m_ViewportOverlays.clear();
		// The 2D view's rulers: the toolbars sit below the top one, and clicks on them aren't picks.
		const float rulerSize = ShowsRulers() ? ViewportGuides::GetRulerSize() : 0.0f;
		if (rulerSize > 0.0f)
		{
			m_ViewportOverlays.emplace_back(m_ViewportPosition.x, m_ViewportPosition.y, m_ViewportPosition.x + m_ViewportSize.x, m_ViewportPosition.y + rulerSize);
			m_ViewportOverlays.emplace_back(m_ViewportPosition.x, m_ViewportPosition.y, m_ViewportPosition.x + rulerSize, m_ViewportPosition.y + m_ViewportSize.y);
		}
		m_RulerOverlayCount = m_ViewportOverlays.size();
		const auto floatingBox = [&](ImVec2 min, ImVec2 max)
		{
			m_ViewportOverlays.emplace_back(min.x, min.y, max.x, max.y);
			drawList->AddRectFilled(min, max, floatFill, 12.0f * scale);
			drawList->AddRect(min, max, Theme::BorderStrong, 12.0f * scale);
		};

		// Widths first, so the toolbar can be centered.
		const char* snapUnit = m_GizmoMode == GizmoMode::Rotate ? "%.0f deg" : (m_GizmoMode == GizmoMode::Scale ? "x %.2g" : "%.2g m");
		const float snapValue = m_GizmoMode == GizmoMode::Rotate ? m_Settings.RotateSnap : (m_GizmoMode == GizmoMode::Scale ? m_Settings.ScaleSnap : m_Settings.TranslateSnap);
		char snapText[32];
		std::snprintf(snapText, sizeof(snapText), snapUnit, static_cast<double>(snapValue));
		// The 2D view moves on its grid: its step, in pixels where it's a whole number of them.
		const bool gridSnap2D = m_Camera.Is2D() && m_GizmoMode != GizmoMode::Rotate && m_GizmoMode != GizmoMode::Scale;
		const std::string snapLabel = std::string(ICON_MAGNET "  ")
			+ (gridSnap2D ? View2D::StepLabel(m_Settings.GridStep2D, GetPixelsPerUnit2D()) : std::string(snapText));
		const bool localSpace = m_GizmoLocal || m_GizmoMode == GizmoMode::Scale;
		const char* spaceLabel = localSpace ? "Local" : "World";
		const float toolsWidth = buttonSize * 4.0f + padding * 5.0f;
		const float snapWidth = ImGui::CalcTextSize(snapLabel.c_str()).x + 18.0f * scale;
		const float spaceWidth = std::max(ImGui::CalcTextSize("World").x, ImGui::CalcTextSize("Local").x) + 18.0f * scale;
		const float playWidth = GetPlayControlsWidth(buttonSize);
		const float barWidth = padding + toolsWidth + padding + snapWidth + padding + spaceWidth + 9.0f * scale + playWidth + padding;
		const float barHeight = buttonSize + padding * 4.0f;
		const ImVec2 barMin(std::floor(m_ViewportPosition.x + (m_ViewportSize.x - barWidth) * 0.5f), m_ViewportPosition.y + rulerSize + margin);
		floatingBox(barMin, ImVec2(barMin.x + barWidth, barMin.y + barHeight));

		ImGui::PushID("ViewportToolbar");
		float x = barMin.x + padding;
		const float y = barMin.y + padding * 2.0f;

		// The tools, on a darker tray.
		drawList->AddRectFilled(ImVec2(x, barMin.y + padding), ImVec2(x + toolsWidth, barMin.y + barHeight - padding), Theme::Field, 9.0f * scale);
		x += padding;
		struct Tool { const char* Icon; const char* Tooltip; GizmoMode Mode; };
		const Tool tools[] = {
			{ ICON_MOUSE_POINTER_2, "Select (Q)", GizmoMode::None }, { ICON_MOVE, "Move (W)", GizmoMode::Translate },
			{ ICON_ROTATE_3D, "Rotate (E)", GizmoMode::Rotate }, { ICON_SCALE_3D, "Scale (R)", GizmoMode::Scale },
		};
		for (const Tool& tool : tools)
		{
			ImGui::SetCursorScreenPos(ImVec2(x, y));
			if (UI::IconButton(tool.Icon, tool.Tooltip, m_GizmoMode == tool.Mode, ImVec2(buttonSize, buttonSize)))
				m_GizmoMode = tool.Mode;
			x += buttonSize + padding;
		}
		x += padding;

		// Snapping: click to turn it on or off; right-click to set its steps.
		ImGui::SetCursorScreenPos(ImVec2(x, y));
		ImGui::PushStyleColor(ImGuiCol_Button, m_Settings.Snap ? Theme::ToVec4(Theme::PanelRaised) : ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
		ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(m_Settings.Snap ? Theme::Text : Theme::TextMuted));
		if (ImGui::Button(snapLabel.c_str(), ImVec2(snapWidth, buttonSize)))
		{
			m_Settings.Snap = !m_Settings.Snap;
			m_Settings.Save();
		}
		ImGui::PopStyleColor(2);
		if (m_Camera.Is2D())
			ImGui::SetItemTooltip(m_Settings.Snap ? "Snapping is on: moving lands on the grid and on guides (hold Ctrl to move freely). "
				"Right-click to set the grid step." : "Snapping is off (hold Ctrl to snap to the grid and guides). Right-click to set the grid step.");
		else
			ImGui::SetItemTooltip(m_Settings.Snap ? "Snapping is on (hold Ctrl to move freely). Right-click to set the steps."
				: "Snapping is off (hold Ctrl to snap). Right-click to set the steps.");
		if (ImGui::BeginPopupContextItem("##SnapSteps"))
		{
			UI::TextMuted("Snap steps");
			bool changed = false;
			ImGui::SetNextItemWidth(140.0f * scale);
			if (m_Camera.Is2D())
			{
				// The 2D grid's step, which the grid shows; quick picks in pixels at the Camera 2D's size.
				changed |= ImGui::DragFloat("Grid step (units)", &m_Settings.GridStep2D, 0.01f, View2D::MinGridStep, View2D::MaxGridStep, "%.4g",
					ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic);
				if (ImGui::IsItemDeactivatedAfterEdit())
					m_Settings.Save();
				ImGui::SetItemTooltip("World units between the 2D grid's lines; moving snaps to them");
				const float pixelsPerUnit = GetPixelsPerUnit2D();
				std::vector<float> presets;
				if (pixelsPerUnit > 0.0f)
				{
					for (float pixels : { 1.0f, std::round(pixelsPerUnit * 0.5f), std::round(pixelsPerUnit) })
					{
						if (pixels >= 1.0f && std::find(presets.begin(), presets.end(), pixels / pixelsPerUnit) == presets.end())
							presets.push_back(pixels / pixelsPerUnit);
					}
				}
				for (float units : { 0.5f, 1.0f })
				{
					if (std::find(presets.begin(), presets.end(), units) == presets.end())
						presets.push_back(units);
				}
				ImGui::PushStyleColor(ImGuiCol_Button, Theme::ToVec4(Theme::Field));
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Theme::ToVec4(Theme::Hover));
				for (size_t i = 0; i < presets.size(); i++)
				{
					if (i > 0)
						ImGui::SameLine();
					const bool chosen = std::abs(m_Settings.GridStep2D - presets[i]) < 1e-6f;
					if (chosen)
						ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Accent));
					const std::string label = View2D::StepLabel(presets[i], pixelsPerUnit) + "##Preset" + std::to_string(i);
					if (ImGui::SmallButton(label.c_str()))
					{
						m_Settings.GridStep2D = presets[i];
						m_Settings.Save();
					}
					if (chosen)
						ImGui::PopStyleColor();
				}
				ImGui::PopStyleColor(2);
			}
			else
			{
				changed |= ImGui::DragFloat("Move (m)", &m_Settings.TranslateSnap, 0.01f, 0.001f, 1000.0f, "%.3g", ImGuiSliderFlags_AlwaysClamp);
				if (ImGui::IsItemDeactivatedAfterEdit())
					m_Settings.Save();
			}
			ImGui::SetNextItemWidth(140.0f * scale);
			changed |= ImGui::DragFloat("Rotate (deg)", &m_Settings.RotateSnap, 0.5f, 0.1f, 180.0f, "%.3g", ImGuiSliderFlags_AlwaysClamp);
			ImGui::SetNextItemWidth(140.0f * scale);
			changed |= ImGui::DragFloat("Scale", &m_Settings.ScaleSnap, 0.01f, 0.001f, 100.0f, "%.3g", ImGuiSliderFlags_AlwaysClamp);
			if (changed && ImGui::IsItemDeactivatedAfterEdit())
				m_Settings.Save();
			if (ImGui::MenuItem("Always snap", "Ctrl flips it", m_Settings.Snap))
			{
				m_Settings.Snap = !m_Settings.Snap;
				m_Settings.Save();
			}
			ImGui::EndPopup();
		}
		x += snapWidth + padding;

		// World or local space (scaling is always local).
		ImGui::SetCursorScreenPos(ImVec2(x, y));
		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
		ImGui::BeginDisabled(m_GizmoMode == GizmoMode::Scale);
		if (ImGui::Button(spaceLabel, ImVec2(spaceWidth, buttonSize)))
			m_GizmoLocal = !m_GizmoLocal;
		ImGui::EndDisabled();
		ImGui::PopStyleColor();
		ImGui::SetItemTooltip("Move and rotate along the world's axes or the entity's own (scaling is always the entity's own)");
		x += spaceWidth + padding;

		drawList->AddLine(ImVec2(x + 2.0f * scale, y + 6.0f * scale), ImVec2(x + 2.0f * scale, y + buttonSize - 6.0f * scale), Theme::BorderStrong);
		x += 9.0f * scale - padding;
		DrawPlayControls(ImVec2(x, y), buttonSize);
		ImGui::PopID();

		// View switches, at the top right.
		const int viewButtons = 6;
		const float viewWidth = buttonSize * static_cast<float>(viewButtons) + padding * static_cast<float>(viewButtons + 1);
		const ImVec2 viewMin(m_ViewportPosition.x + m_ViewportSize.x - viewWidth - margin, barMin.y);
		const float viewHeight = buttonSize + padding * 2.0f;
		if (viewMin.x > barMin.x + barWidth + padding)
		{
			floatingBox(viewMin, ImVec2(viewMin.x + viewWidth, viewMin.y + viewHeight));
			ImGui::SetCursorScreenPos(ImVec2(viewMin.x + padding, viewMin.y + padding));
			ImGui::PushID("View");
			ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(padding, padding));
			if (UI::IconButton("2D", m_Camera.Is2D() ? "2D view: flat, looking at the X-Y plane; right or middle mouse pans, the wheel zooms (click for 3D)"
				: "2D view (the camera looks flat at the X-Y plane)", m_Camera.Is2D()))
				m_Camera.Set2D(!m_Camera.Is2D());
			ImGui::SameLine();
			if (UI::IconButton(ICON_GRID_3X3, "Grid", m_Settings.ShowGrid))
				m_Settings.ShowGrid = !m_Settings.ShowGrid;
			ImGui::SameLine();
			if (UI::IconButton(ICON_MONITOR, "Game UI (always shown through the game camera)", m_Settings.ShowUI))
				m_Settings.ShowUI = !m_Settings.ShowUI;
			ImGui::SameLine();
			if (UI::IconButton(ICON_APERTURE, "The main camera's screen effects (always shown through the game camera)", m_Settings.ShowScreenEffects))
				m_Settings.ShowScreenEffects = !m_Settings.ShowScreenEffects;
			ImGui::SameLine();
			if (UI::IconButton(ICON_BOX, "Collider outlines", m_ShowColliders))
				m_ShowColliders = !m_ShowColliders;
			ImGui::SameLine();
			if (UI::IconButton(ICON_ACTIVITY, "Statistics", m_ShowStatistics))
				m_ShowStatistics = !m_ShowStatistics;
			ImGui::SameLine();
			if (m_SceneState == SceneState::Edit)
			{
				const std::string tooltip = fmt::format("UI view: the game's screen at {} x {}, for laying out UI (View > UI View Size)",
					m_Settings.UIViewWidth, m_Settings.UIViewHeight);
				if (UI::IconButton(ICON_LAYOUT_TEMPLATE, tooltip.c_str(), m_Settings.UIView))
					m_Settings.UIView = !m_Settings.UIView;
			}
			else
			{
				if (UI::IconButton(ICON_CAMERA, m_FreeCameraInPlay ? "Free camera (click for game camera)" : "Game camera (click for free camera)", m_FreeCameraInPlay))
					m_FreeCameraInPlay = !m_FreeCameraInPlay;
			}
			ImGui::PopStyleVar();
			ImGui::PopID();
		}

		// The orientation gizmo under them, for the editor's 3D camera (not the 2D view, the game's, nor the UI view).
		if (!IsUsingGameCamera() && !IsInUIView() && !m_Camera.Is2D())
		{
			const float radius = 32.0f * scale;
			const ImVec2 center(m_ViewportPosition.x + m_ViewportSize.x - margin - radius, viewMin.y + viewHeight + 8.0f * scale + radius);
			m_ViewportOverlays.emplace_back(center.x - radius, center.y - radius, center.x + radius, center.y + radius);
			DrawOrientationGizmo(center, radius);
		}

		// Along the bottom: the camera's speed, and the frame rate with the CPU and GPU times.
		const float chipHeight = ImGui::GetTextLineHeight() + 8.0f * scale;
		const float chipY = m_ViewportPosition.y + m_ViewportSize.y - chipHeight - margin;
		if (!IsUsingGameCamera() && !IsInUIView() && !m_Camera.Is2D())
		{
			const std::string speed = fmt::format("Camera speed  {:.1f}", m_Camera.GetFlySpeed());
			const ImVec2 min(m_ViewportPosition.x + margin, chipY);
			const ImVec2 max(min.x + ImGui::CalcTextSize(speed.c_str()).x + 18.0f * scale, chipY + chipHeight);
			floatingBox(min, max);
			drawList->AddText(ImVec2(min.x + 9.0f * scale, min.y + 4.0f * scale), m_Camera.IsFlying() ? Theme::Text : Theme::TextMuted, speed.c_str());
			ImGui::SetCursorScreenPos(min);
			ImGui::InvisibleButton("##CameraSpeed", ImVec2(max.x - min.x, max.y - min.y));
			ImGui::SetItemTooltip("Meters per second when flying (right mouse button and W A S D); the mouse wheel changes it while flying");
		}
		if (!IsInUIView())
		{
			const std::vector<ProfileFrame> frames = Profiler::GetRecentFrames(30);
			double cpu = 0.0, gpu = 0.0;
			int gpuFrames = 0;
			for (const ProfileFrame& frame : frames)
			{
				cpu += frame.CpuMs;
				if (frame.GpuTimed)
				{
					gpu += frame.GpuMs;
					gpuFrames++;
				}
			}
			const float fps = ImGui::GetIO().Framerate;
			const std::string rate = fmt::format("{:.0f} FPS", fps);
			std::string times = frames.empty() ? std::string() : fmt::format("  CPU {:.1f} ms", cpu / static_cast<double>(frames.size()));
			if (gpuFrames > 0)
				times += fmt::format("  GPU {:.1f} ms", gpu / static_cast<double>(gpuFrames));
			const float width = ImGui::CalcTextSize(rate.c_str()).x + ImGui::CalcTextSize(times.c_str()).x + 18.0f * scale;
			const ImVec2 min(m_ViewportPosition.x + m_ViewportSize.x - margin - width, chipY);
			floatingBox(min, ImVec2(min.x + width, chipY + chipHeight));
			const ImU32 rateColor = fps >= 55.0f ? Theme::Success : (fps >= 30.0f ? Theme::Warning : Theme::Error);
			drawList->AddText(ImVec2(min.x + 9.0f * scale, min.y + 4.0f * scale), rateColor, rate.c_str());
			drawList->AddText(ImVec2(min.x + 9.0f * scale + ImGui::CalcTextSize(rate.c_str()).x, min.y + 4.0f * scale), Theme::TextMuted, times.c_str());
			ImGui::SetCursorScreenPos(min);
			ImGui::InvisibleButton("##FrameTimes", ImVec2(width, chipHeight));
			ImGui::SetItemTooltip("Frames per second, and the average time the CPU and GPU spent on each of the last 30 frames (View > Profiler has the details)");
		}

		// The UI view's size, under the image, opens the size menu.
		if (IsInUIView())
		{
			const std::string label = fmt::format(ICON_LAYOUT_TEMPLATE "  {} x {}", m_Settings.UIViewWidth, m_Settings.UIViewHeight);
			const ImVec2 textSize = ImGui::CalcTextSize(label.c_str());
			ImGui::SetCursorScreenPos(ImVec2(m_ViewportPosition.x + m_ViewportSize.x - textSize.x - 22.0f * scale,
				m_ViewportPosition.y + m_ViewportSize.y - textSize.y - 18.0f * scale));
			if (ImGui::SmallButton(label.c_str()))
				ImGui::OpenPopup("UIViewSize");
			UI::Tooltip("The size of the game's screen in the UI view");
			if (ImGui::BeginPopup("UIViewSize"))
			{
				DrawUIViewSizeMenu();
				ImGui::EndPopup();
			}
		}

		// Prefab mode: which prefab is open, Save, and Back to Scene, under the toolbar.
		if (m_PrefabMode)
		{
			const bool unsaved = IsSceneDirty();
			const std::string label = std::string(m_PrefabMode->IsEffect ? ICON_SPARKLES "  Effect  " : ICON_PACKAGE "  Prefab  ") + m_PrefabMode->PrefabPath
				+ (m_PrefabMode->Variant ? "  (variant)" : "") + (unsaved ? "  *" : "");
			const char* saveLabel = ICON_SAVE "  Save";
			const char* backLabel = ICON_ARROW_LEFT "  Back to Scene";
			const float framePadding = ImGui::GetStyle().FramePadding.x * 2.0f;
			const float textWidth = ImGui::CalcTextSize(label.c_str()).x;
			const float saveWidth = ImGui::CalcTextSize(saveLabel).x + framePadding;
			const float backWidth = ImGui::CalcTextSize(backLabel).x + framePadding;
			const float width = padding * 4.0f + textWidth + 14.0f * scale + saveWidth + padding + backWidth;
			const float height = buttonSize + padding * 2.0f;
			const ImVec2 min(std::floor(m_ViewportPosition.x + (m_ViewportSize.x - width) * 0.5f), barMin.y + barHeight + padding * 2.0f);
			floatingBox(min, ImVec2(min.x + width, min.y + height));
			drawList->AddText(ImVec2(min.x + padding * 3.0f, min.y + (height - ImGui::GetTextLineHeight()) * 0.5f), Theme::Text, label.c_str());
			ImGui::PushID("PrefabModeBar");
			ImGui::SetCursorScreenPos(ImVec2(min.x + padding * 3.0f + textWidth + 14.0f * scale, min.y + padding));
			ImGui::BeginDisabled(!unsaved);
			UI::PushPrimaryButtonColors();
			if (ImGui::Button(saveLabel))
			{
				std::string error;
				if (!SavePrefabMode(error))
					m_DialogMessage = error;
			}
			UI::PopPrimaryButtonColors();
			ImGui::EndDisabled();
			UI::Tooltip(m_PrefabMode->IsEffect ? "Saves the effect (Ctrl+S). Every Effect playing it shows the change."
				: "Saves the prefab (Ctrl+S). Every copy of it shows the change.");
			ImGui::SameLine(0.0f, padding);
			if (ImGui::Button(backLabel))
			{
				if (unsaved)
					m_ShowClosePrefabDialog = true;
				else
					Application::Get().SubmitToMainThread([this] { std::string error; ClosePrefabMode(false, error); });
			}
			UI::Tooltip(m_PrefabMode->IsEffect ? "Back to the scene, as you left it." : "Back to the scene, as you left it, with its copies of this prefab updated.");
			ImGui::PopID();
		}
	}

	void EditorLayer::DrawOrientationGizmo(ImVec2 center, float radius)
	{
		const float scale = Theme::GetScale();
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		drawList->AddCircleFilled(center, radius, Theme::WithAlpha(Theme::Panel, 200));
		drawList->AddCircle(center, radius, Theme::BorderStrong);

		struct Axis { glm::vec3 Direction; ImU32 Color; const char* Label; ImVec2 Tip; float Depth; };
		Axis axes[6] = {
			{ { 1.0f, 0.0f, 0.0f }, Theme::AxisX, "X" }, { { 0.0f, 1.0f, 0.0f }, Theme::AxisY, "Y" }, { { 0.0f, 0.0f, 1.0f }, Theme::AxisZ, "Z" },
			{ { -1.0f, 0.0f, 0.0f }, Theme::AxisX, nullptr }, { { 0.0f, -1.0f, 0.0f }, Theme::AxisY, nullptr }, { { 0.0f, 0.0f, -1.0f }, Theme::AxisZ, nullptr },
		};
		const glm::mat3 view(m_Camera.GetViewMatrix());
		const float reach = radius - 10.0f * scale;
		for (Axis& axis : axes)
		{
			const glm::vec3 seen = view * axis.Direction;
			axis.Tip = ImVec2(center.x + seen.x * reach, center.y - seen.y * reach);
			axis.Depth = seen.z;		// Toward the camera is +z in view space
		}
		// Far axes first, so the near ones are drawn over them.
		std::sort(std::begin(axes), std::end(axes), [](const Axis& a, const Axis& b) { return a.Depth < b.Depth; });

		// Clicking an axis looks along it, from that side, at the same distance from the focus point.
		const ImVec2 mouse = ImGui::GetIO().MousePos;
		const bool clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::IsWindowHovered();
		const Axis* hovered = nullptr;
		for (const Axis& axis : axes)
		{
			const float dx = mouse.x - axis.Tip.x, dy = mouse.y - axis.Tip.y;
			if (dx * dx + dy * dy <= (9.0f * scale) * (9.0f * scale))
				hovered = &axis;	// The nearest of overlapping tips wins, as it's drawn on top
		}
		for (const Axis& axis : axes)
		{
			const bool lit = &axis == hovered;
			if (axis.Label)
			{
				drawList->AddLine(center, axis.Tip, axis.Color, 2.0f * scale);
				drawList->AddCircleFilled(axis.Tip, (lit ? 8.0f : 7.0f) * scale, axis.Color);
				const ImVec2 size = ImGui::CalcTextSize(axis.Label);
				drawList->AddText(ImVec2(axis.Tip.x - size.x * 0.5f, axis.Tip.y - size.y * 0.5f), Theme::Background, axis.Label);
			}
			else
			{
				drawList->AddCircleFilled(axis.Tip, (lit ? 6.0f : 5.0f) * scale, Theme::WithAlpha(axis.Color, lit ? 200 : 110));
			}
		}
		if (hovered)
		{
			ImGui::SetTooltip("Look along %s%s", hovered->Label ? "+" : "-", hovered->Direction.x != 0.0f ? "X" : (hovered->Direction.y != 0.0f ? "Y" : "Z"));
			if (clicked)
			{
				const glm::vec3 focus = m_Camera.GetFocusPoint();
				const float distance = std::max(glm::length(m_Camera.GetPosition() - focus), 1.0f);
				// Straight up or down would leave the camera no "up"; a hair off it keeps the view steady.
				glm::vec3 side = hovered->Direction;
				if (side.y != 0.0f)
					side = glm::normalize(side + glm::vec3(0.0f, 0.0f, 0.02f));
				m_Camera.SetPose(focus + side * distance, focus);
			}
		}
	}

	void EditorLayer::DrawUIViewSizeMenu()
	{
		struct Preset { const char* Name; uint32_t Width; uint32_t Height; };
		static constexpr Preset presets[] = {
			{ "1280 x 720 (HD)", 1280, 720 },
			{ "1920 x 1080 (Full HD)", 1920, 1080 },
			{ "2560 x 1440 (QHD)", 2560, 1440 },
			{ "3840 x 2160 (4K)", 3840, 2160 },
			{ "2560 x 1080 (Ultrawide)", 2560, 1080 },
			{ "1280 x 800 (16:10)", 1280, 800 },
			{ "1024 x 768 (4:3)", 1024, 768 },
			{ "1080 x 1920 (Portrait)", 1080, 1920 },
		};
		for (const Preset& preset : presets)
		{
			const bool current = m_Settings.UIViewWidth == preset.Width && m_Settings.UIViewHeight == preset.Height;
			if (ImGui::MenuItem(preset.Name, nullptr, current))
			{
				m_Settings.UIViewWidth = preset.Width;
				m_Settings.UIViewHeight = preset.Height;
				m_Settings.UIView = true;
			}
		}
		ImGui::Separator();
		int size[2] = { static_cast<int>(m_Settings.UIViewWidth), static_cast<int>(m_Settings.UIViewHeight) };
		ImGui::SetNextItemWidth(140.0f * Theme::GetScale());
		if (ImGui::InputInt2("Custom", size, ImGuiInputTextFlags_EnterReturnsTrue))
		{
			m_Settings.UIViewWidth = static_cast<uint32_t>(std::clamp(size[0], 64, 8192));
			m_Settings.UIViewHeight = static_cast<uint32_t>(std::clamp(size[1], 64, 8192));
			m_Settings.UIView = true;
		}
	}

	void EditorLayer::DrawGizmo()
	{
		// UI entities are placed by their UI rect, not their transform, so the 3D gizmo would mislead.
		Entity entity = GetPrimarySelection();
		// The UI view looks through the game camera, and is for laying out UI. While painting tiles the
		// handles would only be in the way of the strokes.
		if (!entity || m_GizmoMode == GizmoMode::None || IsUsingGameCamera() || IsInUIView() || GetActiveScene()->IsInsideUICanvas(entity)
			|| IsTilePainting() || IsTerrainSculpting() || IsVoxelSculpting())
		{
			if (m_GizmoWasUsing && !ImGuizmo::IsUsing())
				m_GizmoWasUsing = false;
			return;
		}

		// While Edit Points is on, the gizmo moves the chosen point instead of the entity.
		if (IsEditingPath())
		{
			DrawPathPointGizmo();
			return;
		}
		const Ref<Scene>& scene = GetActiveScene();
		ImGuizmo::SetOrthographic(m_Camera.Is2D());
		ImGuizmo::SetDrawlist();
		ImGuizmo::SetRect(m_ViewportPosition.x, m_ViewportPosition.y, m_ViewportSize.x, m_ViewportSize.y);
		ImGuizmo::Style& style = ImGuizmo::GetStyle();
		style.TranslationLineThickness = 3.0f * Theme::GetScale();
		style.RotationLineThickness = 3.0f * Theme::GetScale();

		const glm::mat4 view = m_Camera.GetViewMatrix();
		const glm::mat4 projection = m_Camera.GetProjectionMatrix();
		glm::mat4 world = scene->GetWorldTransform(entity);

		// The 2D view moves along X and Y (and on their plane), turns around Z and scales X and Y: the
		// handles for depth would point straight at the camera.
		const bool flat = m_Camera.Is2D();
		ImGuizmo::OPERATION operation = flat ? ImGuizmo::TRANSLATE_X | ImGuizmo::TRANSLATE_Y : ImGuizmo::TRANSLATE;
		float snapValue = GetMoveSnapStep();
		if (m_GizmoMode == GizmoMode::Rotate)
		{
			operation = flat ? ImGuizmo::ROTATE_Z : ImGuizmo::ROTATE;
			snapValue = m_Settings.RotateSnap;
		}
		else if (m_GizmoMode == GizmoMode::Scale)
		{
			operation = flat ? ImGuizmo::SCALE_X | ImGuizmo::SCALE_Y : ImGuizmo::SCALE;
			snapValue = m_Settings.ScaleSnap;
		}
		// Ctrl flips snapping for as long as it's held: on when it's off, off when it's on.
		const bool snap = m_Settings.Snap != ImGui::GetIO().KeyCtrl;
		const float snapValues[3] = { snapValue, snapValue, snapValue };
		// Moving along the world's axes in the 2D view snaps the position itself (onto the grid and the
		// guides) rather than the distance moved, so things line up with the grid however they started.
		const bool snapPosition2D = snap && flat && m_GizmoMode == GizmoMode::Translate && !m_GizmoLocal;
		const glm::vec3 before(world[3]);

		ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), operation,
			m_GizmoLocal || m_GizmoMode == GizmoMode::Scale ? ImGuizmo::LOCAL : ImGuizmo::WORLD,
			glm::value_ptr(world), nullptr, snap && !snapPosition2D ? snapValues : nullptr);

		if (ImGuizmo::IsUsing())
		{
			if (!m_GizmoWasUsing)
				m_GizmoStartTranslation = before;
			m_SnappedVerticalGuide.reset();
			m_SnappedHorizontalGuide.reset();
			if (snapPosition2D)
			{
				// Only the axes the drag moves along snap: dragging the X arrow leaves Y where it was.
				const glm::vec2 moved = glm::vec2(world[3]) - glm::vec2(m_GizmoStartTranslation);
				const glm::bvec2 axes(std::abs(moved.x) > 1e-6f, std::abs(moved.y) > 1e-6f);
				const float reach = View2D::GuideReachPixels * Theme::GetScale() * m_Camera.GetViewHeight2D() / std::max(m_ViewportSize.y, 1.0f);
				const View2D::SnapResult snapped = View2D::Snap(glm::vec2(world[3]), axes, m_Settings.GridStep2D,
					ShowsRulers() ? scene->GetGuides() : SceneGuides(), reach);
				world[3].x = snapped.Position.x;
				world[3].y = snapped.Position.y;
				m_SnappedVerticalGuide = snapped.VerticalGuide;
				m_SnappedHorizontalGuide = snapped.HorizontalGuide;
			}
			scene->SetWorldTransform(entity, world);
			scene->TeleportSimulatedBody(entity);
			m_GizmoWasUsing = true;
		}
		else if (m_GizmoWasUsing)
		{
			m_GizmoWasUsing = false;
			m_SnappedVerticalGuide.reset();
			m_SnappedHorizontalGuide.reset();
			CommitChange("Transform");
		}
	}

	bool EditorLayer::IsEditingPath() const
	{
		const Ref<Scene>& scene = GetActiveScene();
		Entity entity = GetPrimarySelection();
		return scene && m_SceneState == SceneState::Edit && !IsUsingGameCamera() && !IsInUIView() && entity && m_PathEditEntity != 0
			&& entity.GetUUID() == m_PathEditEntity && entity.HasComponent<PathComponent>();
	}

	void EditorLayer::SetEditingPath(UUID entity)
	{
		m_PathEditEntity = entity;
		m_PathHandleDrag = 0;
		m_PathHandleMoved = false;
		const Ref<Scene>& scene = GetActiveScene();
		Entity found = entity != 0 && scene ? scene->TryGetEntityByUUID(entity) : Entity();
		const auto* path = found ? found.TryGetComponent<PathComponent>() : nullptr;
		m_PathPoint = path && !path->Points.empty() ? path->Points.size() - 1 : 0;
	}

	bool EditorLayer::RemoveChosenPathPoint()
	{
		if (!IsEditingPath())
			return false;
		PathComponent& path = GetPrimarySelection().GetComponent<PathComponent>();
		if (!PathEditing::RemovePoint(path, m_PathPoint))
			return false;
		m_PathPoint = std::min(m_PathPoint, path.Points.size() - 1);
		CommitChange("Remove path point");
		return true;
	}

	void EditorLayer::DrawPathOverlays()
	{
		const Ref<Scene>& scene = GetActiveScene();
		Entity selected = GetPrimarySelection();
		if (!scene || !selected || IsUsingGameCamera() || IsInUIView())
			return;
		// A Path Follower shows the path it follows, and where on it it starts.
		Entity pathEntity = selected;
		const PathFollowerComponent* follower = selected.TryGetComponent<PathFollowerComponent>();
		if (!selected.HasComponent<PathComponent>() && follower)
			pathEntity = follower->Path != 0 ? scene->TryGetEntityByUUID(follower->Path) : Entity();
		if (!pathEntity || !pathEntity.HasComponent<PathComponent>())
			return;

		PathComponent& path = pathEntity.GetComponent<PathComponent>();
		const PathCurve& curve = PathSystem::GetCurve(path);
		const glm::mat4 world = scene->GetWorldTransform(pathEntity);
		const glm::mat4 viewProjection = m_Camera.GetProjectionMatrix() * m_Camera.GetViewMatrix();
		const auto toScreen = [&](const glm::vec3& local) -> std::optional<glm::vec2>
		{
			return PathEditing::WorldToScreen(glm::vec3(world * glm::vec4(local, 1.0f)), viewProjection, m_ViewportPosition, m_ViewportSize);
		};

		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const float scale = Theme::GetScale();
		drawList->PushClipRect(ImVec2(m_ViewportPosition.x, m_ViewportPosition.y),
			ImVec2(m_ViewportPosition.x + m_ViewportSize.x, m_ViewportPosition.y + m_ViewportSize.y), true);

		// The curve, as a line broken where it passes behind the camera, over a dark edge so it shows on
		// light ground and dark sky alike.
		std::vector<ImVec2> run;
		const auto flush = [&]
		{
			if (run.size() >= 2)
			{
				drawList->AddPolyline(run.data(), static_cast<int>(run.size()), Theme::Background, 4.5f * scale, ImDrawFlags_None);
				drawList->AddPolyline(run.data(), static_cast<int>(run.size()), Theme::NeutralBright, 2.0f * scale, ImDrawFlags_None);
			}
			run.clear();
		};
		for (const glm::vec3& local : PathEditing::CurvePolyline(curve, 24))
		{
			if (const std::optional<glm::vec2> screen = toScreen(local))
				run.push_back(ImVec2(screen->x, screen->y));
			else
				flush();
		}
		flush();

		const bool editing = IsEditingPath() && pathEntity == selected;
		if (editing && m_PathPoint < path.Points.size() && path.Points[m_PathPoint].Mode == PathPointMode::Bezier)
		{
			// The chosen Bezier point's handles: a line to each, and a square to drag.
			const PathPoint& point = path.Points[m_PathPoint];
			const std::optional<glm::vec2> center = toScreen(point.Position);
			for (const glm::vec3& handle : { point.InHandle, point.OutHandle })
			{
				const std::optional<glm::vec2> end = toScreen(point.Position + handle);
				if (!center || !end)
					continue;
				drawList->AddLine(ImVec2(center->x, center->y), ImVec2(end->x, end->y), Theme::Neutral, 1.5f * scale);
				const float half = 4.0f * scale;
				drawList->AddRectFilled(ImVec2(end->x - half, end->y - half), ImVec2(end->x + half, end->y + half), Theme::Text);
				drawList->AddRect(ImVec2(end->x - half, end->y - half), ImVec2(end->x + half, end->y + half), Theme::Background, 0.0f, 1.0f * scale);
			}
		}

		// The points: filled while editing, outlined otherwise; the chosen one in the selection color.
		for (size_t i = 0; i < path.Points.size(); i++)
		{
			const std::optional<glm::vec2> screen = toScreen(path.Points[i].Position);
			if (!screen)
				continue;
			const ImVec2 at(screen->x, screen->y);
			const bool chosen = editing && i == m_PathPoint;
			const float radius = (chosen ? 6.0f : 4.5f) * scale;
			if (editing)
			{
				drawList->AddCircleFilled(at, radius + 1.5f * scale, Theme::Background);
				drawList->AddCircleFilled(at, radius, chosen ? Theme::Accent : Theme::Text);
			}
			else
			{
				drawList->AddCircle(at, radius, Theme::Background, 0, 3.5f * scale);
				drawList->AddCircle(at, radius, Theme::NeutralBright, 0, 1.5f * scale);
			}
		}

		// A follower's start: a ring on the path where it begins.
		if (follower && pathEntity != selected)
		{
			const float pathScale = PathSystem::GetWorldScale(world);
			const float start = std::clamp(follower->StartDistance / pathScale, 0.0f, curve.GetLength());
			if (const std::optional<glm::vec2> screen = toScreen(curve.SampleAtDistance(start).Position))
			{
				drawList->AddCircle(ImVec2(screen->x, screen->y), 7.0f * scale, Theme::Background, 0, 4.5f * scale);
				drawList->AddCircle(ImVec2(screen->x, screen->y), 7.0f * scale, Theme::Text, 0, 2.0f * scale);
			}
		}
		drawList->PopClipRect();
	}

	bool EditorLayer::UpdatePathEditing()
	{
		const Ref<Scene>& scene = GetActiveScene();
		if (!IsEditingPath())
		{
			// Edit Points ends when its path stops being the one shown (another selection, play, the
			// component removed).
			Entity selected = GetPrimarySelection();
			if (m_PathEditEntity != 0 && (!selected || selected.GetUUID() != m_PathEditEntity || !selected.HasComponent<PathComponent>()))
				SetEditingPath(0);
			return false;
		}

		Entity entity = GetPrimarySelection();
		PathComponent& path = entity.GetComponent<PathComponent>();
		if (!path.Points.empty())
			m_PathPoint = std::min(m_PathPoint, path.Points.size() - 1);
		const glm::mat4 world = scene->GetWorldTransform(entity);
		const glm::mat4 viewProjection = m_Camera.GetProjectionMatrix() * m_Camera.GetViewMatrix();
		const ImVec2 mouse = ImGui::GetMousePos();
		const glm::vec2 mousePoint(mouse.x, mouse.y);
		const glm::vec2 viewportPoint = (mousePoint - m_ViewportPosition) / glm::max(m_ViewportSize, glm::vec2(1.0f));
		const auto [rayOrigin, rayDirection] = TilePainting::ViewportRay(viewProjection, viewportPoint);
		const auto toScreen = [&](const glm::vec3& local)
		{
			return PathEditing::WorldToScreen(glm::vec3(world * glm::vec4(local, 1.0f)), viewProjection, m_ViewportPosition, m_ViewportSize);
		};
		// New points go on the ground's plane in 3D, and on the 2D view's plane in 2D.
		const glm::vec3 planeNormal = m_Camera.Is2D() ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);

		// A Bezier handle being dragged moves on the plane through its point facing the camera, so it
		// stays under the mouse.
		if (m_PathHandleDrag != 0)
		{
			if (m_PathPoint < path.Points.size() && ImGui::IsMouseDown(ImGuiMouseButton_Left))
			{
				PathPoint& point = path.Points[m_PathPoint];
				const glm::vec3 center = glm::vec3(world * glm::vec4(point.Position, 1.0f));
				const glm::vec3 facing = m_Camera.Is2D() ? planeNormal : glm::normalize(m_Camera.GetPosition() - center);
				if (const std::optional<glm::vec3> hit = PathEditing::RayToPlane(rayOrigin, rayDirection, center, facing))
				{
					const glm::vec3 handle = glm::vec3(glm::inverse(world) * glm::vec4(*hit, 1.0f)) - point.Position;
					if (std::isfinite(handle.x) && std::isfinite(handle.y) && std::isfinite(handle.z))
					{
						(m_PathHandleDrag == 1 ? point.InHandle : point.OutHandle) = handle;
						m_PathHandleMoved = true;
					}
				}
			}
			else
			{
				if (m_PathHandleMoved)
					CommitChange("Move path handle");
				m_PathHandleDrag = 0;
				m_PathHandleMoved = false;
			}
			return true;
		}

		const bool overOverlay = std::any_of(m_ViewportOverlays.begin(), m_ViewportOverlays.end(), [&](const glm::vec4& rect)
		{
			return mouse.x >= rect.x && mouse.y >= rect.y && mouse.x <= rect.z && mouse.y <= rect.w;
		});
		const bool canPress = m_ViewportHovered && !overOverlay && !m_GuidesHaveMouse && !m_CameraControlActive && !ImGui::GetIO().KeyAlt
			&& !ImGuizmo::IsOver() && !ImGuizmo::IsUsing();
		if (!canPress || !ImGui::IsMouseClicked(ImGuiMouseButton_Left))
			return true;

		const float pickRadius = 9.0f * Theme::GetScale();
		// The chosen Bezier point's handles first: they sit on top of the points.
		if (m_PathPoint < path.Points.size() && path.Points[m_PathPoint].Mode == PathPointMode::Bezier)
		{
			const PathPoint& point = path.Points[m_PathPoint];
			const std::vector<std::optional<glm::vec2>> handles { toScreen(point.Position + point.InHandle), toScreen(point.Position + point.OutHandle) };
			if (const std::optional<size_t> handle = PathEditing::PickPoint(handles, mousePoint, pickRadius))
			{
				m_PathHandleDrag = static_cast<int>(*handle) + 1;
				m_PathHandleMoved = false;
				return true;
			}
		}

		if (ImGui::GetIO().KeyShift)
		{
			// Shift+click adds a point at the end, where the mouse meets the plane through the last point.
			if (const std::optional<glm::vec3> hit = PathEditing::NewPointPosition(path, world, rayOrigin, rayDirection, planeNormal))
			{
				glm::vec3 local = glm::vec3(glm::inverse(world) * glm::vec4(*hit, 1.0f));
				if (std::isfinite(local.x) && std::isfinite(local.y) && std::isfinite(local.z))
				{
					if (const std::optional<size_t> added = PathEditing::AppendPoint(path, local))
					{
						m_PathPoint = *added;
						CommitChange("Add path point");
					}
				}
			}
			return true;
		}

		std::vector<std::optional<glm::vec2>> screenPoints;
		screenPoints.reserve(path.Points.size());
		for (const PathPoint& point : path.Points)
			screenPoints.push_back(toScreen(point.Position));
		if (const std::optional<size_t> picked = PathEditing::PickPoint(screenPoints, mousePoint, pickRadius))
			m_PathPoint = *picked;
		return true;
	}

	void EditorLayer::DrawPathPointGizmo()
	{
		const Ref<Scene>& scene = GetActiveScene();
		Entity entity = GetPrimarySelection();
		PathComponent& path = entity.GetComponent<PathComponent>();
		if (m_PathPoint >= path.Points.size() || m_PathHandleDrag != 0)
			return;

		ImGuizmo::SetOrthographic(m_Camera.Is2D());
		ImGuizmo::SetDrawlist();
		ImGuizmo::SetRect(m_ViewportPosition.x, m_ViewportPosition.y, m_ViewportSize.x, m_ViewportSize.y);
		const glm::mat4 view = m_Camera.GetViewMatrix();
		const glm::mat4 projection = m_Camera.GetProjectionMatrix();
		const glm::mat4 world = scene->GetWorldTransform(entity);
		// The gizmo moves the point along the world's axes, whatever the path entity's turn.
		glm::mat4 pointMatrix = glm::translate(glm::mat4(1.0f), glm::vec3(world * glm::vec4(path.Points[m_PathPoint].Position, 1.0f)));
		const bool flat = m_Camera.Is2D();
		const bool snap = m_Settings.Snap != ImGui::GetIO().KeyCtrl;
		const float snapValue = GetMoveSnapStep();
		const float snapValues[3] = { snapValue, snapValue, snapValue };
		ImGuizmo::PushID(static_cast<int>(m_PathPoint));
		ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), flat ? ImGuizmo::TRANSLATE_X | ImGuizmo::TRANSLATE_Y : ImGuizmo::TRANSLATE,
			ImGuizmo::WORLD, glm::value_ptr(pointMatrix), nullptr, snap ? snapValues : nullptr);
		ImGuizmo::PopID();
		if (ImGuizmo::IsUsing())
		{
			const glm::vec3 local = glm::vec3(glm::inverse(world) * glm::vec4(glm::vec3(pointMatrix[3]), 1.0f));
			if (std::isfinite(local.x) && std::isfinite(local.y) && std::isfinite(local.z))
				path.Points[m_PathPoint].Position = local;
			m_PathGizmoWasUsing = true;
		}
		else if (m_PathGizmoWasUsing)
		{
			m_PathGizmoWasUsing = false;
			CommitChange("Move path point");
		}
	}

	bool EditorLayer::ShowsRulers() const
	{
		return m_Settings.ShowRulers && m_Camera.Is2D() && m_SceneState == SceneState::Edit && !IsUsingGameCamera() && !IsInUIView()
			&& GetActiveScene();
	}

	ViewportGuides::Frame EditorLayer::GetGuidesFrame() const
	{
		ViewportGuides::Frame frame;
		frame.ViewportPosition = m_ViewportPosition;
		frame.ViewportSize = m_ViewportSize;
		frame.ViewProjection = m_Camera.GetProjectionMatrix() * m_Camera.GetViewMatrix();
		frame.GridStep = m_Settings.Snap != ImGui::GetIO().KeyCtrl ? m_Settings.GridStep2D : 0.0f;
		// The floating toolbars (after the rulers' strips in the list) keep their clicks.
		const ImVec2 mouse = ImGui::GetMousePos();
		const bool overToolbar = std::any_of(m_ViewportOverlays.begin() + static_cast<std::ptrdiff_t>(std::min(m_RulerOverlayCount, m_ViewportOverlays.size())),
			m_ViewportOverlays.end(), [&](const glm::vec4& rect)
		{
			return mouse.x >= rect.x && mouse.y >= rect.y && mouse.x <= rect.z && mouse.y <= rect.w;
		});
		frame.Hovered = m_ViewportHovered && !overToolbar && !ImGui::GetIO().KeyAlt;
		frame.CameraActive = m_CameraControlActive;
		frame.GizmoHovered = ImGuizmo::IsOver() && GetPrimarySelection() && m_GizmoMode != GizmoMode::None;
		return frame;
	}

	float EditorLayer::GetPixelsPerUnit2D() const
	{
		const Ref<Scene>& scene = GetActiveScene();
		Entity camera = scene ? scene->GetPrimaryCameraEntity() : Entity();
		const auto* camera2D = camera ? camera.TryGetComponent<Camera2DComponent>() : nullptr;
		return camera2D && std::isfinite(camera2D->PixelsPerUnit) && camera2D->PixelsPerUnit > 0.0f ? camera2D->PixelsPerUnit : 0.0f;
	}

	float EditorLayer::GetMoveSnapStep() const
	{
		return m_Camera.Is2D() ? m_Settings.GridStep2D : m_Settings.TranslateSnap;
	}

	bool EditorLayer::IsTilePainting() const
	{
		if (m_SceneState != SceneState::Edit || IsInUIView() || IsUsingGameCamera() || m_TilePalettePanel->GetTool() == TileTool::Select)
			return false;
		Entity entity = GetPrimarySelection();
		return entity && entity.HasComponent<TileMapComponent>();
	}

	bool EditorLayer::IsTerrainSculpting() const
	{
		if (m_SceneState != SceneState::Edit || IsInUIView() || IsUsingGameCamera() || m_TerrainTool == TerrainSculpting::TerrainTool::Select)
			return false;
		Entity entity = GetPrimarySelection();
		const TerrainComponent* terrain = entity ? entity.TryGetComponent<TerrainComponent>() : nullptr;
		return terrain && !terrain->TerrainPath.empty();
	}

	bool EditorLayer::UpdateTerrainSculpting()
	{
		const Ref<Scene>& scene = GetActiveScene();
		Entity entity = GetPrimarySelection();
		// A stroke ends as one undo step when the mouse lets go, or when its terrain stops being the one
		// worked on (another selection, another tool, play started).
		if (!scene || !IsTerrainSculpting())
		{
			FinishTerrainStroke();
			return false;
		}
		if (m_TerrainStroke.IsActive() && (entity.GetUUID() != m_TerrainStroke.GetEntity() || m_TerrainStroke.GetTool() != m_TerrainTool))
			FinishTerrainStroke();

		// The ground under the mouse: the camera's ray through it, met with the terrain.
		const TerrainComponent& terrain = entity.GetComponent<TerrainComponent>();
		TerrainData* data = scene->GetTerrainData(entity);
		const glm::mat4 world = scene->GetWorldTransform(entity);
		const glm::mat4 viewProjection = m_Camera.GetProjectionMatrix() * m_Camera.GetViewMatrix();
		const ImVec2 mouse = ImGui::GetMousePos();
		const glm::vec2 point = (glm::vec2(mouse.x, mouse.y) - m_ViewportPosition) / glm::max(m_ViewportSize, glm::vec2(1.0f));
		const auto [rayOrigin, rayDirection] = TilePainting::ViewportRay(viewProjection, point);
		const std::optional<glm::vec3> hit = TerrainSculpting::RayToTerrain(*data, terrain.Size, world, rayOrigin, rayDirection);

		const bool overOverlay = std::any_of(m_ViewportOverlays.begin(), m_ViewportOverlays.end(), [&](const glm::vec4& rect)
		{
			return mouse.x >= rect.x && mouse.y >= rect.y && mouse.x <= rect.z && mouse.y <= rect.w;
		});
		const bool canPress = m_ViewportHovered && !overOverlay && !m_GuidesHaveMouse && !m_CameraControlActive && !ImGui::GetIO().KeyAlt;
		if (hit && canPress && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
			m_TerrainStroke.Begin(m_TerrainTool, entity.GetUUID(), *data, terrain.Size, world, *hit);
		if (m_TerrainStroke.IsActive())
		{
			if (hit && ImGui::IsMouseDown(ImGuiMouseButton_Left))
				m_TerrainStroke.Step(*data, terrain.Size, world, *hit, m_TerrainBrush, ImGui::GetIO().DeltaTime);
			if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
				FinishTerrainStroke();
		}

		// The brush: a ring lying on the ground, the brush's radius around the point under the mouse.
		if (hit && m_ViewportHovered)
		{
			const glm::mat4 toLocal = glm::inverse(world);
			const glm::vec3 center = glm::vec3(toLocal * glm::vec4(*hit, 1.0f));
			const float scale = std::max(glm::length(glm::vec3(world[0])), 1e-6f);
			const float cellSize = terrain.GetCellSize(data->GetResolution());
			const float half = terrain.Size * 0.5f;
			constexpr int c_RingPoints = 64;
			ImVec2 ring[c_RingPoints];
			int count = 0;
			for (int i = 0; i < c_RingPoints; i++)
			{
				const float angle = glm::two_pi<float>() * static_cast<float>(i) / c_RingPoints;
				glm::vec3 local = center + glm::vec3(std::cos(angle), 0.0f, std::sin(angle)) * (m_TerrainBrush.Radius / scale);
				local.y = data->SampleHeight((local.x + half) / cellSize, (local.z + half) / cellSize) + 0.05f;
				const glm::vec4 clip = viewProjection * world * glm::vec4(local, 1.0f);
				if (clip.w <= 1e-6f)
					continue;
				const glm::vec2 ndc = glm::vec2(clip) / clip.w;
				const glm::vec2 screen = m_ViewportPosition + glm::vec2(ndc.x + 1.0f, 1.0f - ndc.y) * 0.5f * m_ViewportSize;
				ring[count++] = ImVec2(screen.x, screen.y);
			}
			const bool erasing = m_TerrainTool == TerrainSculpting::TerrainTool::Lower || m_TerrainTool == TerrainSculpting::TerrainTool::Holes;
			if (count > 2)
				ImGui::GetWindowDrawList()->AddPolyline(ring, count, erasing ? IM_COL32(240, 96, 84, 235) : Theme::Accent, 2.0f * Theme::GetScale(), ImDrawFlags_Closed);
		}
		return true;
	}

	bool EditorLayer::IsVoxelSculpting() const
	{
		if (m_SceneState != SceneState::Edit || IsInUIView() || IsUsingGameCamera() || m_VoxelTool == VoxelSculpting::VoxelTool::Select)
			return false;
		Entity entity = GetPrimarySelection();
		return entity && entity.HasComponent<VoxelTerrainComponent>();
	}

	bool EditorLayer::UpdateVoxelSculpting()
	{
		using VoxelSculpting::VoxelTool;
		const Ref<Scene>& scene = GetActiveScene();
		Entity entity = GetPrimarySelection();
		// A stroke ends as one undo step when the mouse lets go, or when its terrain stops being the one
		// worked on (another selection, another tool, play started).
		if (!scene || !IsVoxelSculpting())
		{
			FinishVoxelStroke();
			return false;
		}
		if (m_VoxelStroke.IsActive() && (entity.GetUUID() != m_VoxelStroke.GetEntity() || m_VoxelStroke.GetTool() != m_VoxelTool))
			FinishVoxelStroke();

		// The voxel under the mouse: the camera's ray through it, met with the terrain's solid voxels.
		const VoxelTerrainComponent& terrain = entity.GetComponent<VoxelTerrainComponent>();
		VoxelData* shown = scene->GetVoxelData(entity);
		if (!shown)
			return true;
		VoxelSculpting::GridPlace place = VoxelSculpting::GridPlace::Make(scene->GetWorldTransform(entity), terrain.GetGridOrigin(shown->GetSize()),
			terrain.VoxelSize);
		const glm::mat4 viewProjection = m_Camera.GetProjectionMatrix() * m_Camera.GetViewMatrix();
		const ImVec2 mouse = ImGui::GetMousePos();
		const glm::vec2 point = (glm::vec2(mouse.x, mouse.y) - m_ViewportPosition) / glm::max(m_ViewportSize, glm::vec2(1.0f));
		const auto [rayOrigin, rayDirection] = TilePainting::ViewportRay(viewProjection, point);
		const std::optional<VoxelSculpting::VoxelHit> hit = VoxelSculpting::RayToVoxels(*shown, place, rayOrigin, rayDirection);

		const bool overOverlay = std::any_of(m_ViewportOverlays.begin(), m_ViewportOverlays.end(), [&](const glm::vec4& rect)
		{
			return mouse.x >= rect.x && mouse.y >= rect.y && mouse.x <= rect.z && mouse.y <= rect.w;
		});
		const bool canPress = m_ViewportHovered && !overOverlay && !m_GuidesHaveMouse && !m_CameraControlActive && !ImGui::GetIO().KeyAlt;
		const bool smooth = terrain.Style == VoxelStyle::Smooth;
		if (hit && canPress && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
		{
			if (ImGui::GetIO().KeyCtrl)
			{
				// Ctrl+click picks the material of the voxel clicked.
				m_VoxelBrush.Material = std::max<uint8_t>(shown->Get(hit->Voxel).Material, 1);
			}
			else
			{
				// The stroke works on the terrain's file, made first when it has none.
				CommitChange("Edit");
				const std::string path = EnsureVoxelFile(entity);
				if (!path.empty())
				{
					CommitChange("Make voxel terrain file");
					m_VoxelStroke.Begin(m_VoxelTool, entity.GetUUID(), path, *hit, m_VoxelBrush);
				}
			}
		}
		if (m_VoxelStroke.IsActive())
		{
			const VoxelTerrainComponent& current = entity.GetComponent<VoxelTerrainComponent>();
			const Ref<VoxelData> data = current.VoxelPath.empty() ? nullptr : AssetManager::GetVoxels(current.VoxelPath);
			const std::optional<VoxelSculpting::VoxelHit> worked = VoxelSculpting::KeepsToStartPlane(m_VoxelTool)
				? m_VoxelStroke.OnStartPlane(place, rayOrigin, rayDirection) : hit;
			if (data && worked && ImGui::IsMouseDown(ImGuiMouseButton_Left))
				m_VoxelStroke.Step(*data, *worked, m_VoxelBrush, m_VoxelBrush.Radius / place.MetersPerVoxel, smooth, ImGui::GetIO().DeltaTime);
			if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
				FinishVoxelStroke();
		}

		// Where the tool will work: the block it places or removes, the brush's ball, or the box.
		if (!m_ViewportHovered)
			return true;
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const bool removing = m_VoxelTool == VoxelTool::Remove || m_VoxelTool == VoxelTool::Dig
			|| (m_VoxelTool == VoxelTool::Box && !m_VoxelBrush.BoxFill);
		const ImU32 color = removing ? IM_COL32(240, 96, 84, 235) : Theme::Accent;
		const float thickness = 2.0f * Theme::GetScale();
		auto toScreen = [&](const glm::vec3& grid) -> std::optional<ImVec2>
		{
			const glm::vec4 clip = viewProjection * glm::vec4(place.WorldPoint(grid), 1.0f);
			if (clip.w <= 1e-6f)
				return std::nullopt;
			const glm::vec2 ndc = glm::vec2(clip) / clip.w;
			const glm::vec2 screen = m_ViewportPosition + glm::vec2(ndc.x + 1.0f, 1.0f - ndc.y) * 0.5f * m_ViewportSize;
			return ImVec2(screen.x, screen.y);
		};
		auto drawBox = [&](const VoxelBox& box)
		{
			const glm::vec3 low(box.Min), high = glm::vec3(box.Max) + 1.0f;
			for (int edge = 0; edge < 12; edge++)
			{
				// Each edge runs along one axis, at one of the four corners across the other two.
				const int axis = edge / 4, corner = edge % 4;
				glm::vec3 a, b;
				for (int i = 0, k = 0; i < 3; i++)
				{
					if (i == axis)
					{
						a[i] = low[i];
						b[i] = high[i];
					}
					else
					{
						a[i] = b[i] = (corner >> k) & 1 ? high[i] : low[i];
						k++;
					}
				}
				const std::optional<ImVec2> from = toScreen(a), to = toScreen(b);
				if (from && to)
					drawList->AddLine(*from, *to, color, thickness);
			}
		};
		if (const std::optional<VoxelBox> box = m_VoxelStroke.GetBox())
			drawBox(*box);
		else if (hit && m_VoxelTool == VoxelTool::Box)
			drawBox(VoxelSculpting::BoxBetween(*hit, *hit, m_VoxelBrush));
		else if (hit && (m_VoxelTool == VoxelTool::Place || m_VoxelTool == VoxelTool::Remove))
		{
			const glm::ivec3 voxel = m_VoxelTool == VoxelTool::Place ? hit->Voxel + hit->Face : hit->Voxel;
			drawBox({ voxel, voxel });
		}
		else if (const std::optional<VoxelSculpting::VoxelHit> brushAt = m_VoxelStroke.IsActive() && VoxelSculpting::KeepsToStartPlane(m_VoxelTool)
			? m_VoxelStroke.OnStartPlane(place, rayOrigin, rayDirection) : hit; brushAt && VoxelSculpting::UsesBrush(m_VoxelTool))
		{
			// The ball as two rings: one lying flat and one facing the camera.
			const float radius = m_VoxelBrush.Radius / place.MetersPerVoxel;
			const glm::vec3 toCamera = glm::normalize(place.GridPoint(m_Camera.GetPosition()) - brushAt->Point);
			glm::vec3 side = glm::cross(toCamera, glm::vec3(0.0f, 1.0f, 0.0f));
			side = glm::length(side) > 1e-3f ? glm::normalize(side) : glm::vec3(1.0f, 0.0f, 0.0f);
			const glm::vec3 up = glm::normalize(glm::cross(side, toCamera));
			const std::pair<glm::vec3, glm::vec3> rings[2] = { { glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f) }, { side, up } };
			for (const auto& [u, v] : rings)
			{
				constexpr int c_RingPoints = 48;
				ImVec2 ring[c_RingPoints];
				int count = 0;
				for (int i = 0; i < c_RingPoints; i++)
				{
					const float angle = glm::two_pi<float>() * static_cast<float>(i) / c_RingPoints;
					if (const std::optional<ImVec2> screen = toScreen(brushAt->Point + (u * std::cos(angle) + v * std::sin(angle)) * radius))
						ring[count++] = *screen;
				}
				if (count > 2)
					drawList->AddPolyline(ring, count, color, thickness, ImDrawFlags_Closed);
			}
		}
		return true;
	}

	bool EditorLayer::UpdateTilePainting()
	{
		const Ref<Scene>& scene = GetActiveScene();
		// A stroke ends as one undo step when the mouse lets go, or when its map stops being the one
		// painted (another selection, another tool, play started, the map removed).
		const auto finishStroke = [&]
		{
			if (!m_TileStroke.IsActive())
				return;
			Entity strokeEntity = scene ? scene->TryGetEntityByUUID(m_TileStrokeEntity) : Entity();
			auto* strokeMap = strokeEntity ? strokeEntity.TryGetComponent<TileMapComponent>() : nullptr;
			const bool emptied = m_TileStroke.GetTool() == TileTool::Erase || m_TileStroke.GetTile() < 0;
			const bool filled = m_TileStroke.GetTool() == TileTool::Rectangle;
			const bool terrain = m_TileStroke.GetTerrain() >= 0;
			if (strokeMap && m_TileStroke.End(strokeMap->Cells))
				CommitChange(emptied ? "Erase tiles" : filled ? (terrain ? "Fill terrain" : "Fill tiles") : (terrain ? "Paint terrain" : "Paint tiles"));
			else
				m_TileStroke.Cancel();
		};
		Entity entity = GetPrimarySelection();
		if (!scene || !IsTilePainting())
		{
			finishStroke();
			return false;
		}
		const TileTool tool = m_TilePalettePanel->GetTool();
		if (m_TileStroke.IsActive() && (entity.GetUUID() != m_TileStrokeEntity || m_TileStroke.GetTool() != tool))
			finishStroke();

		// The cell under the mouse: the camera's ray through it, met with the map's X-Y plane.
		TileMapComponent& map = entity.GetComponent<TileMapComponent>();
		const glm::mat4 world = scene->GetWorldTransform(entity);
		const glm::mat4 viewProjection = m_Camera.GetProjectionMatrix() * m_Camera.GetViewMatrix();
		const ImVec2 mouse = ImGui::GetMousePos();
		const glm::vec2 point = (glm::vec2(mouse.x, mouse.y) - m_ViewportPosition) / glm::max(m_ViewportSize, glm::vec2(1.0f));
		const auto [rayOrigin, rayDirection] = TilePainting::ViewportRay(viewProjection, point);
		std::optional<glm::ivec2> cell;
		if (const std::optional<glm::vec2> local = TilePainting::RayToPlane(world, rayOrigin, rayDirection))
		{
			const glm::ivec2 under = TileMapSystem::LocalToCell(map, *local);
			if (TileCells::IsInRange(under))
				cell = under;
		}

		const bool overOverlay = std::any_of(m_ViewportOverlays.begin(), m_ViewportOverlays.end(), [&](const glm::vec4& rect)
		{
			return mouse.x >= rect.x && mouse.y >= rect.y && mouse.x <= rect.z && mouse.y <= rect.w;
		});
		const bool canPress = m_ViewportHovered && !overOverlay && !m_GuidesHaveMouse && !m_CameraControlActive && !ImGui::GetIO().KeyAlt;
		if (cell && canPress && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
		{
			if (tool == TileTool::Pick)
			{
				const int picked = map.Cells.Get(*cell);
				if (picked >= 0)
				{
					m_TilePalettePanel->SetTile(picked);
					m_TilePalettePanel->SetTool(TileTool::Paint);
				}
			}
			else
			{
				const int tile = tool == TileTool::Rectangle && ImGui::GetIO().KeyShift ? -1 : m_TilePalettePanel->GetTile();
				// A terrain chosen in the palette is painted instead of the tile.
				TileMapSystem::RefreshTileSet(map);
				m_TileStroke.SetTerrain(map.RuntimeTileSet, m_TilePalettePanel->GetTerrain());
				m_TileStroke.Begin(tool, tile, *cell, map.Cells);
				m_TileStrokeEntity = entity.GetUUID();
			}
		}
		if (m_TileStroke.IsActive())
		{
			if (cell)
				m_TileStroke.MoveTo(*cell, map.Cells);
			if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
				finishStroke();
		}

		// The overlay: the cells the tool works on, outlined over the scene (a ghost of the tile for Paint).
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const glm::vec2 cellSize = TileMapSystem::GetCellSize(map);
		const auto toScreen = [&](glm::vec2 localPoint, ImVec2& out)
		{
			const glm::vec4 clip = viewProjection * world * glm::vec4(localPoint, 0.0f, 1.0f);
			if (clip.w <= 1e-6f)
				return false;
			const glm::vec2 ndc = glm::vec2(clip) / clip.w;
			const glm::vec2 screen = m_ViewportPosition + glm::vec2(ndc.x + 1.0f, 1.0f - ndc.y) * 0.5f * m_ViewportSize;
			out = ImVec2(screen.x, screen.y);
			return true;
		};
		const auto cellsQuad = [&](glm::ivec2 first, glm::ivec2 last, ImVec2 (&corners)[4])
		{
			const glm::vec2 min = glm::vec2(glm::min(first, last)) * cellSize;
			const glm::vec2 max = glm::vec2(glm::max(first, last) + 1) * cellSize;
			return toScreen(min, corners[0]) && toScreen({ max.x, min.y }, corners[1]) && toScreen(max, corners[2]) && toScreen({ min.x, max.y }, corners[3]);
		};
		const float thickness = 2.0f * Theme::GetScale();
		const ImU32 eraseColor = IM_COL32(240, 96, 84, 235);
		ImVec2 corners[4];
		if (m_TileStroke.IsActive() && m_TileStroke.GetTool() == TileTool::Rectangle)
		{
			const auto [first, last] = m_TileStroke.GetRectangle();
			const bool tooBig = m_TileStroke.IsRectangleTooBig();
			const ImU32 color = tooBig || m_TileStroke.GetTile() < 0 ? eraseColor : Theme::Accent;
			if (cellsQuad(first, last, corners))
			{
				drawList->AddQuadFilled(corners[0], corners[1], corners[2], corners[3], Theme::WithAlpha(color, 48));
				drawList->AddQuad(corners[0], corners[1], corners[2], corners[3], color, thickness);
			}
			const glm::ivec2 span = glm::abs(last - first) + 1;
			if (tooBig)
				ImGui::SetTooltip("Too big to fill at once: 1,000,000 cells at most");
			else
				ImGui::SetTooltip("%d x %d", span.x, span.y);
		}
		else if (cell && m_ViewportHovered && cellsQuad(*cell, *cell, corners))
		{
			ImU32 outline = Theme::Text;
			if (tool == TileTool::Erase)
			{
				outline = eraseColor;
				drawList->AddQuadFilled(corners[0], corners[1], corners[2], corners[3], Theme::WithAlpha(eraseColor, 60));
			}
			else if (tool == TileTool::Paint || tool == TileTool::Rectangle)
			{
				TileMapSystem::Refresh(map);
				const glm::ivec2 image = TileMapSystem::GetImageSize(map);
				// For a terrain, the ghost is the tile the cell would take on its own.
				const int terrain = m_TilePalettePanel->GetTerrain();
				const int ghost = terrain >= 0 && map.RuntimeTileSet ? TileMapSystem::PickTerrainTile(*map.RuntimeTileSet, terrain, 0, *cell)
					: m_TilePalettePanel->GetTile();
				const std::optional<glm::ivec4> rect = map.RuntimeTileSet && ghost >= 0 ? map.RuntimeTileSet->GetTileRect(ghost, image) : std::nullopt;
				if (rect && map.RuntimeTexture)
				{
					// The tile's top-left pixel at the cell's top-left corner (corners run counterclockwise from bottom-left).
					const glm::vec2 uvMin = glm::vec2(rect->x, rect->y) / glm::vec2(image);
					const glm::vec2 uvMax = glm::vec2(rect->x + rect->z, rect->y + rect->w) / glm::vec2(image);
					ImGuiRenderer::SetNearestSampling(drawList, true);
					drawList->AddImageQuad(ImTextureRef(reinterpret_cast<ImTextureID>(map.RuntimeTexture->GetHandle())),
						corners[3], corners[2], corners[1], corners[0], ImVec2(uvMin.x, uvMin.y), ImVec2(uvMax.x, uvMin.y),
						ImVec2(uvMax.x, uvMax.y), ImVec2(uvMin.x, uvMax.y), IM_COL32(255, 255, 255, 170));
					ImGuiRenderer::SetNearestSampling(drawList, false);
				}
				outline = Theme::Accent;
			}
			drawList->AddQuad(corners[0], corners[1], corners[2], corners[3], outline, thickness);
		}
		return true;
	}

	void EditorLayer::SetSkyEnvironment(const std::string& assetPath)
	{
		Entity sky;
		for (Entity entity : GetActiveScene()->GetAllEntities())
		{
			if (entity.HasComponent<SkyLightComponent>())
			{
				sky = entity;
				break;
			}
		}
		if (!sky)
			sky = GetActiveScene()->CreateEntity("Sky");
		sky.AddOrReplaceComponent<SkyLightComponent>().EnvironmentPath = assetPath;
		CommitChange("Set environment");
	}

	void EditorLayer::HandleViewportDrop(const std::string& assetPath)
	{
		const AssetType type = AssetManager::GetAssetType(assetPath);

		// Drop point: where the mouse ray hits the ground plane (or in front of the camera).
		const ImVec2 mouse = ImGui::GetMousePos();
		glm::vec3 origin(0.0f), direction(0.0f);
		const RenderCamera camera = m_Camera.GetRenderCamera();
		Math::ScreenPointToRay(glm::vec2(mouse.x, mouse.y) - m_ViewportPosition, m_ViewportSize,
			glm::inverse(camera.Projection * camera.View), origin, direction);
		glm::vec3 position = origin + direction * 8.0f;
		if (m_Camera.Is2D())
		{
			// The 2D view drops on the X-Y plane, under the mouse.
			position = glm::vec3(glm::vec2(origin), 0.0f);
		}
		else if (direction.y < -1e-3f)
		{
			const float t = -origin.y / direction.y;
			if (t > 0.0f && t < 200.0f)
				position = origin + direction * t;
		}

		switch (type)
		{
			case AssetType::Mesh:
				CreateMeshEntity(assetPath, position);
				break;
			case AssetType::Prefab:
				InstantiatePrefab(assetPath, position);
				break;
			case AssetType::Scene:
				Application::Get().SubmitToMainThread([this, assetPath] { OpenScene(assetPath); });
				break;
			case AssetType::Environment:
				SetSkyEnvironment(assetPath);
				break;
			case AssetType::Texture:
				// An OpenEXR image dropped on the scene is a sky (HDRIs); as a material map it goes on a material.
				if (AssetManager::CanUseAs(assetPath, AssetType::Environment))
					SetSkyEnvironment(assetPath);
				else if (m_Camera.Is2D())
					CreateSpriteEntity(assetPath, position);	// In the 2D view an image becomes a sprite where it's dropped
				break;
			case AssetType::SpriteFrames:
				CreateAnimatedSpriteEntity(assetPath, position);
				break;
			case AssetType::Material:
			{
				// Materials apply to whatever is under the cursor.
				PickEntity(glm::vec2(mouse.x, mouse.y) - m_ViewportPosition);
				if (Entity entity = GetPrimarySelection(); entity && entity.HasComponent<MeshRendererComponent>())
				{
					entity.GetComponent<MeshRendererComponent>().MaterialPath = assetPath;
					CommitChange("Assign material");
				}
				break;
			}
			default:
				break;
		}
	}

	ExportResult EditorLayer::ExportGame(const std::filesystem::path& outputDirectory)
	{
		if (!m_Project)
		{
			ExportResult result;
			result.Messages.push_back("Error: no project is open");
			return result;
		}
		if (IsSceneDirty() && !m_ScenePath.empty())
			SaveScene();
		ExportOptions options;
		options.OutputDirectory = outputDirectory;
		return ProjectExporter::Export(*m_Project, options);
	}

	// -------------------------------------------------------------------------
	// Project hub and dialogs
	// -------------------------------------------------------------------------

	void EditorLayer::DrawDialogs()
	{
		const float scale = Theme::GetScale();
		const ImVec2 center = ImGui::GetMainViewport()->GetCenter();

		auto beginModal = [&](const char* title, bool& open, float width)
		{
			if (open && !ImGui::IsPopupOpen(title))
				ImGui::OpenPopup(title);
			ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
			ImGui::SetNextWindowSize(ImVec2(width * scale, 0.0f));
			ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0f * scale, 16.0f * scale));
			const bool visible = ImGui::BeginPopupModal(title, &open, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize);
			ImGui::PopStyleVar();
			// Escape cancels a dialog unless a text field is using the key.
			if (visible && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsAnyItemActive())
			{
				open = false;
				ImGui::CloseCurrentPopup();
			}
			return visible;
		};

		auto primaryButton = [&](const char* label, bool enabled = true)
		{
			ImGui::BeginDisabled(!enabled);
			UI::PushPrimaryButtonColors();
			const bool pressed = ImGui::Button(label, ImVec2(120.0f * scale, 0.0f));
			UI::PopPrimaryButtonColors();
			ImGui::EndDisabled();
			return pressed;
		};

		auto pathField = [&](const char* id, std::string& value, bool folder, const std::vector<std::string>& filters)
		{
			ImGui::PushID(id);
			ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.x);
			ImGui::InputText("##path", &value);
			ImGui::SameLine();
			if (ImGui::Button(ICON_FOLDER_OPEN, ImVec2(ImGui::GetFrameHeight(), 0.0f)))
			{
				const std::string chosen = folder ? UI::SelectFolderDialog("Choose a folder", value) : UI::OpenFileDialog("Open", filters, value);
				if (!chosen.empty())
					value = chosen;
			}
			UI::Tooltip("Browse...");
			ImGui::PopID();
		};

		if (m_Project)
			m_ProjectManager->DrawDialogs();

		if (beginModal("Unsaved Prefab", m_ShowClosePrefabDialog, 480.0f))
		{
			ImGui::PushTextWrapPos(0.0f);
			ImGui::Text("Save changes to '%s' before going back to the scene?", GetPrefabModePath().c_str());
			ImGui::PopTextWrapPos();
			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Spacing();
			std::optional<bool> close;
			if (primaryButton(ICON_SAVE "  Save"))
				close = true;
			ImGui::SameLine();
			if (ImGui::Button("Don't Save", ImVec2(120.0f * scale, 0.0f)))
				close = false;
			ImGui::SameLine();
			if (ImGui::Button("Cancel", ImVec2(120.0f * scale, 0.0f)))
			{
				m_ShowClosePrefabDialog = false;
				ImGui::CloseCurrentPopup();
			}
			if (close)
			{
				m_ShowClosePrefabDialog = false;
				ImGui::CloseCurrentPopup();
				const bool save = *close;
				Application::Get().SubmitToMainThread([this, save]
				{
					std::string error;
					if (!ClosePrefabMode(save, error))
						m_DialogMessage = error;
				});
			}
			ImGui::EndPopup();
		}

		if (beginModal("Close Project", m_ShowCloseProjectDialog, 480.0f))
		{
			const bool untitled = m_ScenePath.empty();
			ImGui::PushTextWrapPos(0.0f);
			if (untitled)
				ImGui::TextUnformatted("The scene has never been saved. Close the project anyway? Its changes will be lost.");
			else
				ImGui::Text("Save changes to '%s' before closing the project?", m_ScenePath.c_str());
			ImGui::PopTextWrapPos();
			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Spacing();
			bool close = false;
			if (!untitled)
			{
				if (primaryButton(ICON_SAVE "  Save & Close"))
					close = SaveScene();
				ImGui::SameLine();
			}
			if (ImGui::Button("Close Without Saving", ImVec2(170.0f * scale, 0.0f)))
				close = true;
			ImGui::SameLine();
			if (ImGui::Button("Cancel", ImVec2(120.0f * scale, 0.0f)))
			{
				m_ShowCloseProjectDialog = false;
				ImGui::CloseCurrentPopup();
			}
			if (close)
			{
				m_ShowCloseProjectDialog = false;
				ImGui::CloseCurrentPopup();
				Application::Get().SubmitToMainThread([this] { CloseProject(); });
			}
			ImGui::EndPopup();
		}

		if (beginModal("Open Project", m_ShowOpenProjectDialog, 560.0f))
		{
			UI::TextMuted("Project file (.bproject) or project folder");
			pathField("project", m_DialogPath, false, { "MageCap Bellows project", "*.bproject" });
			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Spacing();
			if (primaryButton("Open", !m_DialogPath.empty()))
			{
				if (OpenProject(m_DialogPath))
					m_ShowOpenProjectDialog = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel", ImVec2(120.0f * scale, 0.0f)))
			{
				m_ShowOpenProjectDialog = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}

		if (beginModal("Save Scene As", m_ShowSaveSceneAsDialog, 520.0f))
		{
			UI::TextMuted("Scene path inside the project's assets");
			ImGui::SetNextItemWidth(-FLT_MIN);
			if (ImGui::IsWindowAppearing())
				ImGui::SetKeyboardFocusHere();
			const bool enter = ImGui::InputText("##scenepath", &m_DialogPath, ImGuiInputTextFlags_EnterReturnsTrue);
			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Spacing();
			if (primaryButton("Save", !m_DialogPath.empty()) || (enter && !m_DialogPath.empty()))
			{
				SaveSceneAs(m_DialogPath);
				m_ShowSaveSceneAsDialog = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel", ImVec2(120.0f * scale, 0.0f)))
			{
				m_ShowSaveSceneAsDialog = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}

		if (beginModal("Export Game", m_ShowExportDialog, 600.0f))
		{
			UI::TextMuted("Output folder");
			pathField("output", m_DialogPath, true, {});
			ImGui::Spacing();
			ImGui::PushFont(Theme::GetFonts().Regular, 0.0f);
			ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
			ImGui::TextWrapped("Builds a standalone game for this platform: the runtime, your assets and a bundled Python runtime.");
			ImGui::PopStyleColor();
			ImGui::PopFont();
			if (!m_LastExport.Messages.empty())
			{
				ImGui::Spacing();
				ImGui::BeginChild("##ExportLog", ImVec2(0.0f, 110.0f * scale), ImGuiChildFlags_Borders);
				for (const std::string& message : m_LastExport.Messages)
				{
					const bool isError = message.rfind("Error", 0) == 0;
					ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(isError ? Theme::Error : Theme::TextMuted));
					ImGui::TextWrapped("%s", message.c_str());
					ImGui::PopStyleColor();
				}
				ImGui::EndChild();
			}
			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Spacing();
			if (primaryButton("Export", !m_DialogPath.empty()))
				m_LastExport = ExportGame(m_DialogPath);
			ImGui::SameLine();
			ImGui::BeginDisabled(!m_LastExport.Success);
			if (ImGui::Button(ICON_EXTERNAL_LINK "  Open Folder", ImVec2(140.0f * scale, 0.0f)))
				Platform::OpenWithDefaultApplication(m_DialogPath);
			ImGui::EndDisabled();
			ImGui::SameLine();
			if (ImGui::Button("Close", ImVec2(120.0f * scale, 0.0f)))
			{
				m_ShowExportDialog = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}

		DrawUpdateDialog();
		DrawGIBakeDialog();

		if (beginModal("About MageCap Bellows", m_ShowAboutDialog, 480.0f))
		{
			DrawLogo(56.0f * scale);
			ImGui::SameLine();
			ImGui::BeginGroup();
			ImGui::PushFont(Theme::GetFonts().Bold, Theme::BaseFontSize * scale * 1.4f);
			ImGui::TextUnformatted("MageCap Bellows");
			ImGui::PopFont();
			UI::TextMuted(("Version " + BuildInfo::GetVersionText() + "  -  Copyright 2026 MageCap Games").c_str());
			ImGui::EndGroup();
			ImGui::Spacing();
			ImGui::TextWrapped("Renderer: %s (Vulkan via NVRHI)", Application::Get().GetRenderDevice().GetAdapterName().c_str());
			ImGui::Spacing();
			ImGui::PushFont(Theme::GetFonts().Regular, 0.0f);
			ImGui::TextWrapped("MageCap Bellows and MageCap ForgeScript are free and open source under the Apache License 2.0 (LICENSE and NOTICE). "
				"The games you make with Bellows are yours, with no royalties.");
			ImGui::Spacing();
			ImGui::TextWrapped("Built with GLFW, NVRHI, Dear ImGui, ImGuizmo, EnTT, Jolt Physics, miniaudio, pybind11, glm, spdlog, cgltf, "
				"stb, nlohmann/json, portable-file-dialogs, Inter, JetBrains Mono and Lucide icons. See ThirdPartyNotices.md.");
			ImGui::PopFont();
			ImGui::Spacing();
			if (ImGui::Button("Close", ImVec2(120.0f * scale, 0.0f)))
			{
				m_ShowAboutDialog = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}

		bool showMessage = !m_DialogMessage.empty();
		if (beginModal("Notice", showMessage, 460.0f))
		{
			ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Warning));
			ImGui::TextUnformatted(ICON_TRIANGLE_ALERT);
			ImGui::PopStyleColor();
			ImGui::SameLine();
			ImGui::TextWrapped("%s", m_DialogMessage.c_str());
			ImGui::Spacing();
			if (primaryButton("OK"))
			{
				m_DialogMessage.clear();
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}
		if (!showMessage)
			m_DialogMessage.clear();
	}

	void EditorLayer::DrawUpdateDialog()
	{
		using State = UpdateChecker::State;
		const char* title = "Updates";
		if (!m_ShowUpdateDialog)
			return;
		const float scale = Theme::GetScale();
		if (!ImGui::IsPopupOpen(title))
			ImGui::OpenPopup(title);
		ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
		ImGui::SetNextWindowSize(ImVec2(540.0f * scale, 0.0f));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0f * scale, 16.0f * scale));
		const bool visible = ImGui::BeginPopupModal(title, &m_ShowUpdateDialog, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize);
		ImGui::PopStyleVar();
		if (!visible)
			return;

		const State state = m_Updates.GetState();
		const std::optional<UpdateManifest> manifest = m_Updates.GetManifest();
		const std::string running = BuildInfo::GetVersionText();
		const ImVec2 buttonSize(0.0f, ImGui::GetFrameHeight() + 4.0f * scale);
		bool close = ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsAnyItemActive() && state != State::Downloading;

		auto heading = [&](const std::string& text)
		{
			ImGui::PushFont(Theme::GetFonts().Bold, Theme::BaseFontSize * scale * 1.25f);
			ImGui::TextUnformatted(text.c_str());
			ImGui::PopFont();
		};

		if (state == State::Idle || state == State::Checking)
		{
			heading("Looking for a new version...");
			UI::TextMuted(("This is MageCap Bellows " + running + ".").c_str());
		}
		else if (state == State::UpToDate)
		{
			heading(ICON_CIRCLE_CHECK "  MageCap Bellows is up to date");
			UI::TextMuted(("This is " + running + (manifest ? ", and the newest release is " + manifest->Version : std::string()) + ".").c_str());
		}
		else if (!manifest)
		{
			heading("Couldn't check for updates");
			ImGui::TextWrapped("%s.", m_Updates.GetError().c_str());
			UI::TextMuted("Check the internet connection, or try again later.");
		}
		else
		{
			heading(ICON_SPARKLES "  MageCap Bellows " + manifest->Version + " is available");
			UI::TextMuted(("You have " + running + (manifest->Published.empty() ? std::string() : ". Released " + manifest->Published) + ".").c_str());
			ImGui::Spacing();

			// What's new: the release notes' headings, bullets and paragraphs, without the rest of Markdown.
			ImGui::BeginChild("##UpdateNotes", ImVec2(0.0f, 240.0f * scale), ImGuiChildFlags_Borders);
			std::string_view notes = manifest->Notes;
			if (notes.empty())
				UI::TextMuted("No notes came with this release.");
			while (!notes.empty())
			{
				const size_t end = notes.find('\n');
				std::string line(notes.substr(0, end));
				notes = end == std::string_view::npos ? std::string_view() : notes.substr(end + 1);
				if (!line.empty() && line.back() == '\r')
					line.pop_back();
				std::erase(line, '`');
				for (size_t bold; (bold = line.find("**")) != std::string::npos;)
					line.erase(bold, 2);
				if (line.empty())
				{
					ImGui::Spacing();
				}
				else if (line[0] == '#')
				{
					line.erase(0, line.find_first_not_of("# "));
					ImGui::PushFont(Theme::GetFonts().Bold, 0.0f);
					ImGui::TextWrapped("%s", line.c_str());
					ImGui::PopFont();
				}
				else if (line.starts_with("- ") || line.starts_with("* "))
				{
					ImGui::Bullet();
					ImGui::TextWrapped("%s", line.c_str() + 2);
				}
				else
				{
					ImGui::TextWrapped("%s", line.c_str());
				}
			}
			ImGui::EndChild();
			ImGui::Spacing();

			const std::string error = !m_UpdateInstallError.empty() ? m_UpdateInstallError : state == State::Failed ? m_Updates.GetError() : std::string();
			if (!error.empty())
			{
				ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Warning));
				ImGui::TextWrapped(ICON_TRIANGLE_ALERT "  %s", error.c_str());
				ImGui::PopStyleColor();
			}

#if defined(BW_PLATFORM_WINDOWS)
			const bool installed = UpdateLogic::IsInstalledCopy(Platform::GetExecutableDirectory());
#else
			const bool installed = false;		// The installer is for Windows; other systems unpack the release by hand
#endif
			const std::filesystem::path downloads = EditorSettings::GetConfigDirectory() / "Updates";
			if (state == State::Downloading)
			{
				const auto [done, total] = m_Updates.GetProgress();
				const float fraction = total > 0 ? static_cast<float>(static_cast<double>(done) / static_cast<double>(total)) : 0.0f;
				const std::string label = std::to_string(done / (1024 * 1024)) + " of " + std::to_string(total / (1024 * 1024)) + " MB";
				ImGui::ProgressBar(fraction, ImVec2(-1.0f, 0.0f), label.c_str());
				if (ImGui::Button("Cancel", buttonSize))
					m_Updates.CancelDownload();
			}
			else if (state == State::Downloaded)
			{
				const std::filesystem::path file = m_Updates.GetDownloadedFile();
				if (file.extension() == ".zip")
				{
					ImGui::TextWrapped("Saved %s. Close Bellows, then unpack it over this copy or in a new folder.", file.filename().string().c_str());
					if (ImGui::Button(ICON_EXTERNAL_LINK "  Show the zip", buttonSize))
						Platform::OpenWithDefaultApplication(file.parent_path());
				}
				else
				{
					// The installer is here and checked; the install waited for something (an unsaved scene).
					UI::PushPrimaryButtonColors();
					if (ImGui::Button(ICON_DOWNLOAD "  Install and restart", buttonSize))
						InstallDownloadedUpdate();
					UI::PopPrimaryButtonColors();
				}
				ImGui::SameLine();
				if (ImGui::Button("Later", buttonSize))
					close = true;
			}
			else
			{
				if (installed)
				{
					UI::PushPrimaryButtonColors();
					if (ImGui::Button(ICON_DOWNLOAD "  Download and install", buttonSize) && m_Updates.StartDownload(downloads, false))
					{
						m_UpdateSeenState = State::Downloading;
						m_UpdateInstallError.clear();
						m_UpdateInstallWhenDownloaded = true;
					}
					UI::PopPrimaryButtonColors();
					ImGui::SetItemTooltip("Downloads the setup program, checks it, saves your work, then installs and reopens Bellows");
					ImGui::SameLine();
				}
				else if (manifest->Portable)
				{
					UI::PushPrimaryButtonColors();
					if (ImGui::Button(ICON_DOWNLOAD "  Download the zip", buttonSize) && m_Updates.StartDownload(downloads, true))
					{
						m_UpdateSeenState = State::Downloading;
						m_UpdateInstallError.clear();
					}
					UI::PopPrimaryButtonColors();
					ImGui::SetItemTooltip("This copy wasn't installed: the new one comes as a zip to unpack, and the folder opens when it's done");
					ImGui::SameLine();
				}
				if (!manifest->ReleaseUrl.empty())
				{
					if (ImGui::Button(ICON_EXTERNAL_LINK "  Release page", buttonSize))
						Platform::OpenWithDefaultApplication(manifest->ReleaseUrl);
					ImGui::SameLine();
				}
				if (ImGui::Button("Skip this version", buttonSize))
				{
					m_Settings.SkippedVersion = manifest->Version;
					m_Settings.Save();
					m_UpdateOffered = false;
					close = true;
				}
				ImGui::SetItemTooltip("Don't offer %s again when Bellows starts (Help, Check for Updates still finds it)", manifest->Version.c_str());
				ImGui::SameLine();
				if (ImGui::Button("Later", buttonSize))
					close = true;
				if (!installed)
					UI::TextMuted("This copy was unzipped by hand. To have updates install themselves, use the setup program once.");
			}
		}

		ImGui::Spacing();
		ImGui::Separator();
		ImGui::Spacing();
		if (ImGui::Checkbox("Look for updates when Bellows starts", &m_Settings.CheckForUpdates))
			m_Settings.Save();
		if (!manifest || state == State::UpToDate)
		{
			ImGui::SameLine();
			ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - 120.0f * scale));
			if (ImGui::Button("Close", ImVec2(120.0f * scale, 0.0f)))
				close = true;
		}

		if (close)
		{
			m_ShowUpdateDialog = false;
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}

}
