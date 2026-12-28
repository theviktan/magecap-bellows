#include "RuntimeLayer.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Core/Events.h"
#include "Bellows/Core/Input.h"
#include "Bellows/Core/PlayerControls.h"
#include "Bellows/Core/Window.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scripting/ScriptApi.h"
#include "Bellows/Scripting/ScriptEngine.h"
#include "Bellows/UI/ScreenReader.h"

#include <glm/gtc/matrix_transform.hpp>

namespace Bellows {

	RuntimeLayer::RuntimeLayer(Ref<Project> project, RuntimeOptions options)
		: Layer("RuntimeLayer"), m_Project(std::move(project)), m_Options(std::move(options))
	{
	}

	void RuntimeLayer::OnAttach()
	{
		m_Renderer = CreateScope<SceneRenderer>();
		// Screenshots are the SDR picture, also with HDR on.
		m_Renderer->SetKeepSDRImage(true);
		m_Renderer->SetGpuTimingName("Scene");
		m_Blitter = CreateScope<Blitter>();
		m_CommandList = Renderer::GetDevice()->createCommandList();
		m_Project->ApplyAudioSettings();
		m_Project->ApplyInputSettings();
		m_Project->ApplyImportSettings();
		m_Project->ApplyDisplaySettings();
		// The player's accessibility choices from earlier runs, over the project's defaults.
		Accessibility::BeginPlay(m_Project->GetConfig().AccessibilityDefaults, Accessibility::GetPlayerFile(Scripting::GetUserFolder()));
		// The keys and buttons the player rebound, over the project's input actions.
		PlayerControls::BeginPlay(m_Project->GetConfig().InputActions, PlayerControls::GetPlayerFile(Scripting::GetUserFolder()));
		// The game's window is its own, so its scripts may turn HDR on and off (a settings menu).
		Scripting::SetHDRDevice(&Application::Get().GetRenderDevice(), true);

		Scripting::SetStartedFromEditor(m_Options.StartedByEditor);
		ScriptEngine::SetQuitHandler([](int exitCode) { Application::Get().Close(exitCode); });
		ScriptEngine::SetLoadSceneHandler([this](const std::string& path)
		{
			if (!AssetManager::Exists(path))
				return false;
			m_PendingScene = path;
			return true;
		});
		// The game window, when there is one (a headless run has none).
		Scripting::SetFullscreenHandlers(
			[]() { const Window* window = Application::Get().GetWindow(); return window && window->IsFullscreen(); },
			[](bool fullscreen)
			{
				if (Window* window = Application::Get().GetWindow())
					window->SetFullscreen(fullscreen);
			});
		// The last frame drawn is the one on screen while scripts run.
		ScriptEngine::SetScreenshotHandler([this]() -> std::optional<Image>
		{
			if (!m_HasRenderedFrame)
				return std::nullopt;
			return Renderer::ReadbackTexture(m_Renderer->GetScreenshotImage());
		});

		const std::string startScene = m_Options.SceneOverride.empty() ? m_Project->GetConfig().StartScene : m_Options.SceneOverride;
		const bool loaded = m_Options.SceneFile.empty() ? LoadScene(startScene) : LoadSceneFile(m_Options.SceneFile, m_Options.SceneFile.string());
		if (!loaded)
		{
			m_Failed = true;
			Application::Get().Close(1);
		}
	}

	void RuntimeLayer::OnDetach()
	{
		if (m_Scene)
		{
			Scripting::EmitGameQuitting();
			m_Scene->OnRuntimeStop();
		}
		m_Scene.reset();
		m_Renderer.reset();
		m_Blitter.reset();
		ScriptEngine::SetQuitHandler(nullptr);
		ScriptEngine::SetLoadSceneHandler(nullptr);
		ScriptEngine::SetScreenshotHandler(nullptr);
		Scripting::SetFullscreenHandlers(nullptr, nullptr);
		Scripting::SetHDRDevice(nullptr, false);
		Scripting::SetStartedFromEditor(false);
		Accessibility::EndPlay(m_Project->GetConfig().AccessibilityDefaults);
		PlayerControls::EndPlay(m_Project->GetConfig().InputActions);
	}

	bool RuntimeLayer::LoadScene(const std::string& assetPath)
	{
		return LoadSceneFile(AssetManager::GetAbsolutePath(assetPath), assetPath);
	}

	bool RuntimeLayer::LoadSceneFile(const std::filesystem::path& path, const std::string& displayName)
	{
		Ref<Scene> scene = CreateRef<Scene>();
		if (!SceneSerializer::Deserialize(*scene, path))
		{
			BW_CORE_ERROR("Runtime: could not load scene '{}'", displayName);
			return false;
		}

		if (m_Scene)
			m_Scene->OnRuntimeStop();
		m_Scene = scene;

		RenderDevice& device = Application::Get().GetRenderDevice();
		m_Scene->OnViewportResize(device.GetBackBufferWidth(), device.GetBackBufferHeight());
		m_Scene->OnRuntimeStart();
		// What a scene played before left behind (a restart or another scene).
		Scene::RequestFreeUnusedAssets();
		BW_CORE_INFO("Runtime: playing '{}'", displayName);
		Log::Flush();
		return true;
	}

	void RuntimeLayer::OnUpdate(Timestep timestep)
	{
		if (!m_Scene)
			return;

		if (m_PendingScene)
		{
			// load_scene loads into the running scene, so entities marked Keep Across Scenes stay.
			const std::string next = *m_PendingScene;
			m_PendingScene.reset();
			const std::optional<Json> json = SceneSerializer::ReadSceneFile(AssetManager::GetAbsolutePath(next));
			if (json && m_Scene->ChangeScene(*json, next))
			{
				BW_CORE_INFO("Runtime: playing '{}'", next);
				Log::Flush();
			}
			else
				BW_CORE_ERROR("Runtime: could not load scene '{}'", next);
		}

		Application& application = Application::Get();
		RenderDevice& device = application.GetRenderDevice();
		const uint32_t width = device.GetBackBufferWidth();
		const uint32_t height = device.GetBackBufferHeight();
		Input::SetViewportRect(glm::vec2(0.0f), glm::vec2(static_cast<float>(width), static_cast<float>(height)));
		m_Scene->OnViewportResize(width, height);
		m_Renderer->SetViewportSize(width, height);
		m_Renderer->SetDisplayOutput(device.GetDisplayOutput());

		// What a screen reader asked for happens as the player's own input does, before the frame runs.
		ScreenReader* screenReader = application.GetWindow() ? application.GetWindow()->GetScreenReader() : nullptr;
		if (screenReader)
		{
			for (const AccessAction& action : screenReader->TakeActions())
				m_Scene->DoAccessAction(action);
		}

		m_Scene->OnUpdateRuntime(timestep);

		RenderCamera camera;
		if (!m_Scene->GetPrimaryCamera(static_cast<float>(width) / static_cast<float>(std::max(height, 1u)), camera, true))
		{
			// No camera in the scene: look at the origin from a sensible default.
			camera.Position = glm::vec3(0.0f, 2.0f, 8.0f);
			camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
			camera.Projection = Math::PerspectiveProjection(glm::radians(60.0f), static_cast<float>(width) / static_cast<float>(std::max(height, 1u)), 0.1f, 1000.0f);
		}
		m_Renderer->GetSettings().ShowGrid = false;
		m_Renderer->GetSettings().ShowSelectionOutline = false;
		m_Scene->OnRender(*m_Renderer, camera);
		m_HasRenderedFrame = true;
		if (screenReader && screenReader->IsActive())
			screenReader->Update(m_Scene->BuildAccessTree());

		m_CommandList->open();
		m_Blitter->Blit(m_CommandList, m_Renderer->GetFinalImage(), device.GetCurrentFramebuffer());
		m_CommandList->close();
		Renderer::GetDevice()->executeCommandList(m_CommandList);

		if (m_Options.ScreenshotFrame > 0 && application.GetFrameCount() + 1 == m_Options.ScreenshotFrame)
		{
			const Image image = Renderer::ReadbackTexture(m_Renderer->GetScreenshotImage());
			if (image.SavePNG(m_Options.ScreenshotPath))
				BW_CORE_INFO("Runtime: screenshot saved to '{}'", m_Options.ScreenshotPath.string());
		}
	}

	void RuntimeLayer::OnEvent(Event& event)
	{
		EventDispatcher dispatcher(event);
		dispatcher.Dispatch<KeyPressedEvent>([this](KeyPressedEvent& e)
		{
			// Alt+Enter or F11 switches fullscreen, unless the project turned the shortcut off.
			const bool altDown = Input::IsKeyDown(KeyCode::LeftAlt, InputAccess::Raw) || Input::IsKeyDown(KeyCode::RightAlt, InputAccess::Raw);
			if (m_Options.FullscreenShortcut && Window::IsFullscreenShortcut(e.GetKeyCode(), altDown, e.IsRepeat()))
			{
				if (Window* window = Application::Get().GetWindow())
				{
					window->SetFullscreen(!window->IsFullscreen());
					BW_CORE_INFO("Runtime: {} with {}", window->IsFullscreen() ? "fullscreen" : "windowed", e.GetKeyCode() == KeyCode::F11 ? "F11" : "Alt+Enter");
				}
				return true;
			}
			// The game window takes the keyboard focus when it opens, so the editor's stop key has to work here too.
			if (!m_Options.StartedByEditor || e.GetKeyCode() != KeyCode::F8 || e.IsRepeat())
				return false;
			BW_CORE_INFO("Runtime: stopped with F8");
			Application::Get().Close(0);
			return true;
		});
	}

}
