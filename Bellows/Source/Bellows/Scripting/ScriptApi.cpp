#include "bwpch.h"
#include "Bellows/Scripting/ScriptApi.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Audio/AudioEngine.h"
#include "Bellows/Core/Platform.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Project/Project.h"
#include "Bellows/Renderer/HDROutput.h"
#include "Bellows/Renderer/RenderDevice.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/quaternion.hpp>

#include <cctype>
#include <cmath>
#include <ctime>

namespace Bellows::Scripting {

	namespace {

		// Each thread's calls count positions their own way: a ForgeScript call on the main thread and the
		// engine's own code on a job never mix.
		thread_local int t_ScriptPositionBase = 0;

	}

	int GetScriptPositionBase()
	{
		return t_ScriptPositionBase;
	}

	ScopedScriptPositionBase::ScopedScriptPositionBase(int base)
		: m_Previous(t_ScriptPositionBase)
	{
		t_ScriptPositionBase = base;
	}

	ScopedScriptPositionBase::~ScopedScriptPositionBase()
	{
		t_ScriptPositionBase = m_Previous;
	}

	std::string ShowPosition(int position)
	{
		// None is -1 in Python and 0 in ForgeScript; below that a mistaken number shows as the script wrote it.
		if (position < 0 && t_ScriptPositionBase != 0)
			return std::to_string(position == -1 ? 0 : position);
		return std::to_string(position + t_ScriptPositionBase);
	}

	std::string ShowPositions(size_t count)
	{
		return std::to_string(t_ScriptPositionBase) + " to " + std::to_string(static_cast<int64_t>(count) - 1 + t_ScriptPositionBase);
	}

	double PositionToNumber(int position, int base)
	{
		if (position < 0 && base != 0)
			return position == -1 ? 0.0 : static_cast<double>(position);
		return static_cast<double>(position) + base;
	}

	double NumberToPosition(double number, int base)
	{
		if (base == 0 || number < 0.0)
			return number;
		return number == 0.0 ? -1.0 : number - base;
	}

	std::string FillFirstPosition(const char* doc, int first)
	{
		std::string text = doc ? doc : "";
		// A language counting from 1 writes none as 0; one counting from 0 writes it as -1.
		const std::pair<std::string, std::string> fills[] = {
			{ "{first}", std::to_string(first) },
			{ "{none}", first == 0 ? "-1" : "0" },
		};
		for (const auto& [marker, number] : fills)
		{
			for (size_t at = text.find(marker); at != std::string::npos; at = text.find(marker, at + number.size()))
				text.replace(at, marker.size(), number);
		}
		return text;
	}

	namespace {

		// The pointer is only used after the ID confirms the scene still exists, because the scene may
		// have been deleted while it was still the context (reading a deleted scene is undefined).
		Scene* s_ContextScene = nullptr;
		uint64_t s_ContextSceneID = 0;
		std::function<void(int)> s_QuitHandler;
		std::function<bool()> s_IsFullscreenHandler;
		std::function<void(bool)> s_SetFullscreenHandler;
		RenderDevice* s_HDRDevice = nullptr;
		bool s_ScriptsMayChangeHDR = false;
		bool s_StartedFromEditor = false;
		std::function<bool(const std::string&)> s_LoadSceneHandler;
		std::function<std::optional<Image>()> s_ScreenshotHandler;
		float s_DeltaTime = 0.0f;
		float s_Time = 0.0f;
		uint64_t s_Frame = 0;
		uint64_t s_RuntimeMaterialCounter = 0;

		template<typename T>
		ComponentInfo MakeComponentInfo(const char* name)
		{
			return ComponentInfo {
				name,
				[](Entity e) { return e.HasComponent<T>(); },
				[](Entity e) { if (!e.HasComponent<T>()) e.AddComponent<T>(); },
				[](Entity e) { if (e.HasComponent<T>()) e.RemoveComponent<T>(); },
				[](const ScriptEntity& owner) { return ComponentHandle(ComponentRef<T> { owner }); },
			};
		}

	}

	// -------------------------------------------------------------------------
	// Entities and the active scene
	// -------------------------------------------------------------------------

	ScriptEntity::ScriptEntity(Entity entity)
		: SceneID(entity ? entity.GetScene()->GetID() : 0), ID(entity ? entity.GetUUID() : UUID(0))
	{
	}

	Scene* ScriptEntity::GetScene() const
	{
		return Scene::GetSceneByID(SceneID);
	}

	Entity ScriptEntity::TryResolve() const
	{
		Scene* scene = GetScene();
		return scene ? scene->TryGetEntityByUUID(ID) : Entity();
	}

	Entity ScriptEntity::Resolve() const
	{
		Entity entity = TryResolve();
		if (!entity)
			throw std::runtime_error("This entity no longer exists (it was destroyed or its scene was unloaded)");
		return entity;
	}

	void SetContextScene(Scene* scene)
	{
		s_ContextScene = scene;
		s_ContextSceneID = scene ? scene->GetID() : 0;
	}

	Scene* GetContextScene()
	{
		if (!s_ContextScene)
			return nullptr;
		Scene* live = Scene::GetSceneByID(s_ContextSceneID);
		return live == s_ContextScene ? live : nullptr;
	}

	Scene& RequireContextScene()
	{
		Scene* scene = GetContextScene();
		if (!scene)
			throw std::runtime_error("No scene is active");
		return *scene;
	}

	void SetQuitHandler(std::function<void(int)> handler) { s_QuitHandler = std::move(handler); }
	void SetStartedFromEditor(bool started) { s_StartedFromEditor = started; }
	bool IsStartedFromEditor() { return s_StartedFromEditor; }
	void SetLoadSceneHandler(std::function<bool(const std::string&)> handler) { s_LoadSceneHandler = std::move(handler); }
	void SetScreenshotHandler(std::function<std::optional<Image>()> handler) { s_ScreenshotHandler = std::move(handler); }

	void SetFullscreenHandlers(std::function<bool()> isFullscreen, std::function<void(bool)> setFullscreen)
	{
		s_IsFullscreenHandler = std::move(isFullscreen);
		s_SetFullscreenHandler = std::move(setFullscreen);
	}

	bool IsFullscreen()
	{
		return s_IsFullscreenHandler ? s_IsFullscreenHandler() : false;
	}

	bool RequestFullscreen(bool fullscreen)
	{
		if (!s_SetFullscreenHandler)
			return false;
		s_SetFullscreenHandler(fullscreen);
		return true;
	}

	void SetHDRDevice(RenderDevice* device, bool scriptsMayChange)
	{
		s_HDRDevice = device;
		s_ScriptsMayChangeHDR = scriptsMayChange;
	}

	bool IsHDRSupported()
	{
		return s_HDRDevice && s_HDRDevice->IsHDRSupported();
	}

	bool IsHDR()
	{
		return s_HDRDevice && s_HDRDevice->IsHDR();
	}

	bool RequestHDR(bool enabled)
	{
		if (!s_HDRDevice || !s_ScriptsMayChangeHDR || (enabled && !s_HDRDevice->IsHDRSupported()))
			return false;
		s_HDRDevice->SetHDR(enabled);
		return true;
	}

	float GetHDRPeakBrightness()
	{
		return s_HDRDevice ? s_HDRDevice->GetDisplayOutput().PeakNits : HDR::c_DefaultPeakNits;
	}

	float GetHDRUIBrightness()
	{
		return s_HDRDevice ? s_HDRDevice->GetDisplayOutput().UINits : HDR::c_DefaultUINits;
	}

	bool RequestHDRBrightness(float peakNits, float uiNits)
	{
		if (!s_HDRDevice || !s_ScriptsMayChangeHDR)
			return false;
		s_HDRDevice->SetHDRBrightness(peakNits, uiNits);
		return true;
	}

	void RequestQuit(int exitCode)
	{
		if (s_QuitHandler)
			s_QuitHandler(exitCode);
	}

	bool RequestLoadScene(const std::string& path)
	{
		return s_LoadSceneHandler ? s_LoadSceneHandler(path) : false;
	}

	namespace {

		// File names keep letters, digits, spaces, '-', '_' and '.'; anything else becomes '_'.
		std::string SafeFileName(const std::string& name, const char* fallback)
		{
			std::string safe;
			for (unsigned char c : name)
				safe += std::isalnum(c) || c == ' ' || c == '-' || c == '_' || c == '.' || c >= 0x80 ? static_cast<char>(c) : '_';
			while (!safe.empty() && (safe.back() == '.' || safe.back() == ' '))
				safe.pop_back();
			return safe.empty() ? fallback : safe;
		}

		std::string Timestamp()
		{
			const std::time_t now = std::time(nullptr);
			std::tm local {};
#if defined(BW_PLATFORM_WINDOWS)
			localtime_s(&local, &now);
#else
			localtime_r(&now, &local);
#endif
			char text[32];
			std::strftime(text, sizeof(text), "%Y-%m-%d-%H%M%S", &local);
			return text;
		}

	}

	std::filesystem::path GetUserFolder()
	{
		const Ref<Project> project = Project::GetActive();
		const std::string game = SafeFileName(project ? project->GetConfig().Name : std::string(), "Untitled");
		return Platform::GetUserDataDirectory() / "MageCapBellows" / "Games" / std::filesystem::path(game);
	}

	std::filesystem::path GetLogFolder()
	{
		return GetUserFolder() / "Logs";
	}

	std::string SaveScreenshot(const std::string& path, int maxWidth)
	{
		if (maxWidth < 0)
			throw ScriptValueError("max_width can't be negative (0 keeps the full size)");

		std::filesystem::path file;
		if (path.empty())
		{
			const Scene* scene = GetContextScene();
			const std::string stem = SafeFileName(scene ? scene->GetName() : std::string(), "Screenshot") + "-" + Timestamp();
			const std::filesystem::path folder = GetUserFolder() / "Screenshots";
			file = folder / std::filesystem::path(stem + ".png");
			// Two shots in the same second get -2, -3, ...
			for (int n = 2; std::filesystem::exists(file) && n < 1000; n++)
				file = folder / std::filesystem::path(stem + "-" + std::to_string(n) + ".png");
		}
		else
		{
			file = std::filesystem::path(path);
			if (file.is_relative())
				file = GetUserFolder() / file;
			std::string extension = file.extension().string();
			std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			if (extension.empty())
				file += ".png";
			else if (extension != ".png" && extension != ".jpg" && extension != ".jpeg")
				throw ScriptValueError("Screenshots are saved as .png, .jpg or .jpeg, not '" + extension + "'");
		}

		std::optional<Image> image = s_ScreenshotHandler ? s_ScreenshotHandler() : std::nullopt;
		if (!image || !image->IsValid())
			throw ScriptValueError("There is no game image to save yet: nothing has been drawn, or this program shows no game view");
		if (maxWidth > 0 && image->Width > static_cast<uint32_t>(maxWidth))
		{
			const uint32_t width = static_cast<uint32_t>(maxWidth);
			const uint32_t height = std::max(1u, static_cast<uint32_t>(std::lround(static_cast<double>(image->Height) * width / image->Width)));
			image = image->Resized(width, height);
		}

		file = std::filesystem::absolute(file);
		if (!image->SaveOpaque(file))
			throw ScriptValueError("Could not write the screenshot to '" + file.string() + "'");
		return file.string();
	}

	void SetFrameTiming(float deltaTime, float time, uint64_t frame)
	{
		s_DeltaTime = deltaTime;
		s_Time = time;
		s_Frame = frame;
	}

	float GetDeltaTime() { return s_DeltaTime; }
	float GetTime() { return s_Time; }
	uint64_t GetFrame() { return s_Frame; }

	std::optional<ScriptEntity> EntityOrNone(Entity entity)
	{
		if (!entity)
			return std::nullopt;
		return ScriptEntity(entity);
	}

	// -------------------------------------------------------------------------
	// Components
	// -------------------------------------------------------------------------

	const std::vector<ComponentInfo>& GetComponentInfos()
	{
		static const std::vector<ComponentInfo> s_Infos = {
			MakeComponentInfo<TransformComponent>("Transform"),
			MakeComponentInfo<MeshRendererComponent>("MeshRenderer"),
			MakeComponentInfo<MeshInstancesComponent>("MeshInstances"),
			MakeComponentInfo<TerrainComponent>("Terrain"),
			MakeComponentInfo<VoxelTerrainComponent>("VoxelTerrain"),
			// A 2D camera rides on a Camera: adding one adds a Camera, and removing the Camera removes it.
			ComponentInfo {
				"Camera",
				[](Entity e) { return e.HasComponent<CameraComponent>(); },
				[](Entity e) { if (!e.HasComponent<CameraComponent>()) e.AddComponent<CameraComponent>(); },
				[](Entity e)
				{
					if (e.HasComponent<Camera2DComponent>()) e.RemoveComponent<Camera2DComponent>();
					if (e.HasComponent<CameraComponent>()) e.RemoveComponent<CameraComponent>();
				},
				[](const ScriptEntity& owner) { return ComponentHandle(CameraRef { owner }); },
			},
			ComponentInfo {
				"Camera2D",
				[](Entity e) { return e.HasComponent<Camera2DComponent>(); },
				[](Entity e)
				{
					if (!e.HasComponent<CameraComponent>()) e.AddComponent<CameraComponent>();
					if (!e.HasComponent<Camera2DComponent>()) e.AddComponent<Camera2DComponent>();
				},
				[](Entity e) { if (e.HasComponent<Camera2DComponent>()) e.RemoveComponent<Camera2DComponent>(); },
				[](const ScriptEntity& owner) { return ComponentHandle(Camera2DRef { owner }); },
			},
			MakeComponentInfo<ScreenEffectsComponent>("ScreenEffects"),
			MakeComponentInfo<SpriteRendererComponent>("SpriteRenderer"),
			// A sprite animator plays on a SpriteRenderer: adding one adds a SpriteRenderer.
			ComponentInfo {
				"SpriteAnimator",
				[](Entity e) { return e.HasComponent<SpriteAnimatorComponent>(); },
				[](Entity e)
				{
					if (!e.HasComponent<SpriteRendererComponent>()) e.AddComponent<SpriteRendererComponent>();
					if (!e.HasComponent<SpriteAnimatorComponent>()) e.AddComponent<SpriteAnimatorComponent>();
				},
				[](Entity e) { if (e.HasComponent<SpriteAnimatorComponent>()) e.RemoveComponent<SpriteAnimatorComponent>(); },
				[](const ScriptEntity& owner) { return ComponentHandle(SpriteAnimatorRef { owner }); },
			},
			MakeComponentInfo<TileMapComponent>("TileMap"),
			MakeComponentInfo<DirectionalLightComponent>("DirectionalLight"),
			MakeComponentInfo<PointLightComponent>("PointLight"),
			MakeComponentInfo<SpotLightComponent>("SpotLight"),
			MakeComponentInfo<AreaLightComponent>("AreaLight"),
			MakeComponentInfo<GIVolumeComponent>("GIVolume"),
			MakeComponentInfo<ReflectionProbeComponent>("ReflectionProbe"),
			MakeComponentInfo<SkyLightComponent>("SkyLight"),
			MakeComponentInfo<RigidBodyComponent>("RigidBody"),
			MakeComponentInfo<BoxColliderComponent>("BoxCollider"),
			MakeComponentInfo<SphereColliderComponent>("SphereCollider"),
			MakeComponentInfo<CapsuleColliderComponent>("CapsuleCollider"),
			MakeComponentInfo<MeshColliderComponent>("MeshCollider"),
			MakeComponentInfo<JointComponent>("Joint"),
			MakeComponentInfo<RagdollComponent>("Ragdoll"),
			MakeComponentInfo<CharacterControllerComponent>("CharacterController"),
			MakeComponentInfo<RigidBody2DComponent>("RigidBody2D"),
			MakeComponentInfo<BoxCollider2DComponent>("BoxCollider2D"),
			MakeComponentInfo<CircleCollider2DComponent>("CircleCollider2D"),
			MakeComponentInfo<CapsuleCollider2DComponent>("CapsuleCollider2D"),
			MakeComponentInfo<ScriptComponent>("Script"),
			MakeComponentInfo<AudioSourceComponent>("AudioSource"),
			MakeComponentInfo<AnimatorComponent>("Animator"),
			MakeComponentInfo<TimelineComponent>("Timeline"),
			MakeComponentInfo<NavAgentComponent>("NavAgent"),
			MakeComponentInfo<NavLinkComponent>("NavLink"),
			MakeComponentInfo<BoneAttachmentComponent>("BoneAttachment"),
			MakeComponentInfo<AudioListenerComponent>("AudioListener"),
			MakeComponentInfo<TextComponent>("Text"),
			MakeComponentInfo<ParticleEmitterComponent>("ParticleEmitter"),
			MakeComponentInfo<TrailComponent>("Trail"),
			MakeComponentInfo<BeamComponent>("Beam"),
			MakeComponentInfo<PathComponent>("Path"),
			MakeComponentInfo<PathFollowerComponent>("PathFollower"),
			MakeComponentInfo<PathMeshComponent>("PathMesh"),
			MakeComponentInfo<PathSpawnerComponent>("PathSpawner"),
			MakeComponentInfo<EffectShapeComponent>("EffectShape"),
			MakeComponentInfo<EffectComponent>("Effect"),
			MakeComponentInfo<EffectLayerComponent>("EffectLayer"),
			MakeComponentInfo<DecalComponent>("Decal"),
			MakeComponentInfo<UICanvasComponent>("UICanvas"),
			MakeComponentInfo<UIRectComponent>("UIRect"),
			MakeComponentInfo<UIImageComponent>("UIImage"),
			MakeComponentInfo<UILayoutComponent>("UILayout"),
			MakeComponentInfo<UIScrollComponent>("UIScroll"),
			MakeComponentInfo<UIButtonComponent>("UIButton"),
			MakeComponentInfo<UIToggleComponent>("UIToggle"),
			MakeComponentInfo<UISliderComponent>("UISlider"),
			MakeComponentInfo<UIDropdownComponent>("UIDropdown"),
			MakeComponentInfo<UITextInputComponent>("UITextInput"),
			MakeComponentInfo<UIBindingComponent>("UIBinding"),
		};
		return s_Infos;
	}

	const ComponentInfo& FindComponentInfo(const std::string& requested)
	{
		// The Script component's Python class is ScriptComponent (bellows.Script is the script base class).
		const std::string name = requested == "ScriptComponent" ? std::string("Script") : requested;
		for (const ComponentInfo& info : GetComponentInfos())
		{
			if (name == info.Name)
				return info;
		}

		std::string valid;
		for (const ComponentInfo& info : GetComponentInfos())
			valid += (valid.empty() ? "" : ", ") + std::string(info.Name);
		throw ScriptValueError("Unknown component '" + requested + "'. Valid components: " + valid);
	}

	const char* ComponentDisplayName(const std::type_info& type)
	{
		if (type == typeid(TransformComponent)) return "Transform";
		if (type == typeid(MeshRendererComponent)) return "MeshRenderer";
		if (type == typeid(MeshInstancesComponent)) return "MeshInstances";
		if (type == typeid(TerrainComponent)) return "Terrain";
		if (type == typeid(VoxelTerrainComponent)) return "Voxel Terrain";
		if (type == typeid(CameraComponent)) return "Camera";
		if (type == typeid(Camera2DComponent)) return "Camera2D";
		if (type == typeid(ScreenEffectsComponent)) return "ScreenEffects";
		if (type == typeid(SpriteRendererComponent)) return "SpriteRenderer";
		if (type == typeid(SpriteAnimatorComponent)) return "SpriteAnimator";
		if (type == typeid(TileMapComponent)) return "TileMap";
		if (type == typeid(DirectionalLightComponent)) return "DirectionalLight";
		if (type == typeid(PointLightComponent)) return "PointLight";
		if (type == typeid(SpotLightComponent)) return "SpotLight";
		if (type == typeid(AreaLightComponent)) return "AreaLight";
		if (type == typeid(GIVolumeComponent)) return "GIVolume";
		if (type == typeid(ReflectionProbeComponent)) return "ReflectionProbe";
		if (type == typeid(SkyLightComponent)) return "SkyLight";
		if (type == typeid(RigidBodyComponent)) return "RigidBody";
		if (type == typeid(BoxColliderComponent)) return "BoxCollider";
		if (type == typeid(SphereColliderComponent)) return "SphereCollider";
		if (type == typeid(CapsuleColliderComponent)) return "CapsuleCollider";
		if (type == typeid(MeshColliderComponent)) return "MeshCollider";
		if (type == typeid(JointComponent)) return "Joint";
		if (type == typeid(RagdollComponent)) return "Ragdoll";
		if (type == typeid(CharacterControllerComponent)) return "CharacterController";
		if (type == typeid(RigidBody2DComponent)) return "RigidBody2D";
		if (type == typeid(BoxCollider2DComponent)) return "BoxCollider2D";
		if (type == typeid(CircleCollider2DComponent)) return "CircleCollider2D";
		if (type == typeid(CapsuleCollider2DComponent)) return "CapsuleCollider2D";
		if (type == typeid(ScriptComponent)) return "Script";
		if (type == typeid(AudioSourceComponent)) return "AudioSource";
		if (type == typeid(AnimatorComponent)) return "Animator";
		if (type == typeid(TimelineComponent)) return "Timeline";
		if (type == typeid(NavAgentComponent)) return "NavAgent";
		if (type == typeid(NavLinkComponent)) return "NavLink";
		if (type == typeid(BoneAttachmentComponent)) return "BoneAttachment";
		if (type == typeid(AudioListenerComponent)) return "AudioListener";
		if (type == typeid(TextComponent)) return "Text";
		if (type == typeid(ParticleEmitterComponent)) return "ParticleEmitter";
		if (type == typeid(TrailComponent)) return "Trail";
		if (type == typeid(BeamComponent)) return "Beam";
		if (type == typeid(PathComponent)) return "Path";
		if (type == typeid(PathFollowerComponent)) return "Path Follower";
		if (type == typeid(PathMeshComponent)) return "Path Mesh";
		if (type == typeid(PathSpawnerComponent)) return "Path Spawner";
		if (type == typeid(EffectShapeComponent)) return "EffectShape";
		if (type == typeid(EffectComponent)) return "Effect";
		if (type == typeid(EffectLayerComponent)) return "EffectLayer";
		if (type == typeid(DecalComponent)) return "Decal";
		if (type == typeid(UICanvasComponent)) return "UICanvas";
		if (type == typeid(UIRectComponent)) return "UIRect";
		if (type == typeid(UIImageComponent)) return "UIImage";
		if (type == typeid(UILayoutComponent)) return "UILayout";
		if (type == typeid(UIScrollComponent)) return "UIScroll";
		if (type == typeid(UIButtonComponent)) return "UIButton";
		if (type == typeid(UIToggleComponent)) return "UIToggle";
		if (type == typeid(UISliderComponent)) return "UISlider";
		if (type == typeid(UIDropdownComponent)) return "UIDropdown";
		if (type == typeid(UITextInputComponent)) return "UITextInput";
		if (type == typeid(UIBindingComponent)) return "UIBinding";
		return "Unknown";
	}

	// -------------------------------------------------------------------------
	// Keys and mouse buttons
	// -------------------------------------------------------------------------

	const std::vector<KeyName>& GetKeyNames()
	{
		return GetKeyCodeNames();
	}

	KeyCode KeyFromName(const std::string& name)
	{
		if (std::optional<KeyCode> key = FindKeyCode(name))
			return *key;
		throw ScriptValueError("Unknown key '" + name + "'");
	}

	MouseButton MouseButtonFromName(const std::string& name)
	{
		if (std::optional<MouseButton> button = FindMouseButton(name))
			return *button;
		throw ScriptValueError("Expected a mouse button: 'left', 'right', 'middle', 'back' or 'forward'");
	}

	// -------------------------------------------------------------------------
	// Engine helpers
	// -------------------------------------------------------------------------

	glm::vec3 GetWorldPosition(const ScriptEntity& handle)
	{
		Entity entity = handle.Resolve();
		return entity.GetScene()->GetWorldPosition(entity);
	}

	void TeleportIfSimulated(Entity entity)
	{
		entity.GetScene()->TeleportSimulatedBody(entity);
	}

	void SetWorldPosition(const ScriptEntity& handle, const glm::vec3& position)
	{
		// Only the translation changes. Rebuilding the whole transform would turn the rotation into a
		// quaternion and back, which folds its Euler angles (a Y of 120 comes back as 60 with X and Z at
		// 180), so a script turning an entity a little each frame while moving it would stop near 90.
		Entity entity = handle.Resolve();
		Scene* scene = entity.GetScene();
		glm::vec3 local = position;
		if (Entity parent = entity.GetParent())
			local = glm::vec3(glm::inverse(scene->GetWorldTransform(parent)) * glm::vec4(position, 1.0f));
		entity.GetComponent<TransformComponent>().Translation = local;
		TeleportIfSimulated(entity);
	}

	void TeleportTo(const ScriptEntity& handle, const glm::vec3& position)
	{
		SetWorldPosition(handle, position);
		Entity entity = handle.Resolve();
		entity.GetScene()->TeleportSimulatedBody(entity, true);
	}

	void LookAt(const ScriptEntity& handle, const glm::vec3& target, const glm::vec3& up)
	{
		Entity entity = handle.Resolve();
		Scene* scene = entity.GetScene();
		const glm::mat4 world = scene->GetWorldTransform(entity);
		glm::vec3 position, scale;
		glm::quat rotation;
		Math::DecomposeTransform(world, position, rotation, scale);
		glm::vec3 direction = target - position;
		if (glm::length(direction) < 1e-6f)
			return;
		direction = glm::normalize(direction);
		glm::vec3 worldUp = up;
		if (std::abs(glm::dot(direction, glm::normalize(worldUp))) > 0.999f)
			worldUp = std::abs(direction.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(0, 0, 1);
		const glm::quat look = glm::quatLookAtRH(direction, worldUp);
		scene->SetWorldTransform(entity, Math::ComposeTransform(position, look, scale));
		TeleportIfSimulated(entity);
	}

	PhysicsWorld* GetPhysics(Entity entity)
	{
		return entity.GetScene()->GetPhysicsWorld();
	}

	Physics2DWorld* GetPhysics2D(Entity entity)
	{
		return entity.GetScene()->GetPhysics2DWorld();
	}

	SceneAudio* GetAudio(Entity entity)
	{
		return entity.GetScene()->GetAudio();
	}

	void ApplyBodySettings(Entity entity)
	{
		if (PhysicsWorld* physics = GetPhysics(entity))
			physics->ApplyBodySettings(entity);
		if (Physics2DWorld* physics2D = GetPhysics2D(entity))
			physics2D->ApplyBodySettings(entity);
	}

	void ApplyJointSettings(Entity entity)
	{
		if (PhysicsWorld* physics = GetPhysics(entity))
			physics->ApplyJointSettings(entity);
	}

	namespace {

		struct EventListenerSlot
		{
			ScriptEventListenerID ID = 0;
			ScriptEventListener Listener;
		};

		std::vector<EventListenerSlot> s_EventListeners;
		ScriptEventListenerID s_NextEventListenerID = 1;
		int s_EventDepth = 0;
		constexpr int c_MaxEventDepth = 64;
		// Events sent while one outer event runs. Two languages that both answer an event by sending it
		// again double the work at every level, so a depth limit alone would still take forever.
		int s_EventsInDispatch = 0;
		constexpr int c_MaxEventsPerDispatch = 10000;

	}

	ScriptEventListenerID AddScriptEventListener(ScriptEventListener listener)
	{
		const ScriptEventListenerID id = s_NextEventListenerID++;
		s_EventListeners.push_back({ id, std::move(listener) });
		return id;
	}

	void RemoveScriptEventListener(ScriptEventListenerID id)
	{
		std::erase_if(s_EventListeners, [id](const EventListenerSlot& slot) { return slot.ID == id; });
	}

	namespace {

		// Counts one more event against the limits and holds one level of nesting while it lives.
		struct EventNesting
		{
			explicit EventNesting(const std::string& name)
			{
				if (s_EventDepth >= c_MaxEventDepth)
				{
					throw ScriptValueError("The event '" + name + "' was sent from inside " + std::to_string(c_MaxEventDepth) +
						" other events; scripts that answer each other's events need a way to stop");
				}
				if (s_EventDepth == 0)
					s_EventsInDispatch = 0;
				if (++s_EventsInDispatch > c_MaxEventsPerDispatch)
				{
					throw ScriptValueError("The event '" + name + "' is one of more than " + std::to_string(c_MaxEventsPerDispatch) +
						" events sent while handling a single event; scripts that answer each other's events need a way to stop");
				}
				s_EventDepth++;
			}
			~EventNesting() { s_EventDepth--; }
			EventNesting(const EventNesting&) = delete;
			EventNesting& operator=(const EventNesting&) = delete;
		};

		// Listeners may be added or removed while handling the event (a script that stops play mode),
		// so this delivers to the ones present when it starts and skips any that are gone by their turn.
		void DeliverToListeners(const std::string& name, const ScriptValueList& values, const ScriptEventDelivery& delivery,
			ScriptEventListenerID skip)
		{
			std::vector<ScriptEventListenerID> ids;
			for (const EventListenerSlot& slot : s_EventListeners)
			{
				if (slot.ID != skip)
					ids.push_back(slot.ID);
			}
			for (ScriptEventListenerID id : ids)
			{
				auto it = std::find_if(s_EventListeners.begin(), s_EventListeners.end(), [id](const EventListenerSlot& slot) { return slot.ID == id; });
				if (it == s_EventListeners.end())
					continue;
				// Copy it: the listener may remove itself while running.
				const ScriptEventListener listener = it->Listener;
				listener(name, values, delivery);
			}
		}

	}

	const std::vector<EngineEvent>& GetEngineEvents()
	{
		static const std::vector<EngineEvent> s_Events = {
			{ "script error", { { "message", "str" }, { "file", "str" }, { "line", "int" }, { "stack", "list[str]" }, { "language", "str" }, { "name", "str" } },
				"Sent to every script when a script raises an error: the message, the script's file and line, the calls that led there, \"python\" or \"forgescript\", and a Python error's class" },
			{ "scene loaded", { { "name", "str" }, { "path", "str" } },
				"Sent to every script after load_scene has loaded a scene: the new scene's name and asset path" },
			{ "tween finished", { { "entity", "Entity" }, { "property", "str" }, { "id", "int" } },
				"Sent to every script when a tween reaches its end" },
			{ "animation finished", { { "entity", "Entity" }, { "clip", "str" } },
				"Sent to every script when a clip that doesn't loop reaches its end, a model's or a sprite's" },
			{ "animation state changed", { { "entity", "Entity" }, { "state", "str" }, { "previous", "str" } },
				"Sent to every script when an Animator's state machine takes a transition: the state it entered, and the one it left" },
			{ "timeline finished", { { "entity", "Entity" }, { "timeline", "str" } },
				"Sent to every script when a timeline that doesn't loop reaches its end: the entity playing it, and the timeline's asset path" },
			{ "field changed", { { "entity", "Entity" }, { "field", "str" }, { "now", "Value" }, { "before", "Value" } },
				"Sent to every script when an entity script's Inspector field gets a different value during play" },
			{ "destination reached", { { "entity", "Entity" }, { "reached", "bool" } },
				"Sent to every script when a NavAgent stops at the end of its path: reached is false when it couldn't get there" },
			{ "link reached", { { "entity", "Entity" }, { "link", "Entity" } },
				"Sent to every script when a NavAgent sets off over a NavLink on its path (to play a jump or climb animation): the agent, and the link's entity" },
			{ "link crossed", { { "entity", "Entity" }, { "link", "Entity" } },
				"Sent to every script when a NavAgent has crossed a NavLink and walks on: the agent, and the link's entity" },
			{ "path ended", { { "entity", "Entity" }, { "path", "Entity" } },
				"Sent to every script when a PathFollower reaches an end of its path: the follower, and the path's entity. With end_mode \"loop\" it comes each lap, with \"ping_pong\" at each turn, and with \"stop\" once" },
			{ "debris landed", { { "entity", "Entity" }, { "position", "Vec3" }, { "speed", "float" } },
				"Sent to every script when a mesh chunk of a ParticleEmitter with a collision first hits something at least min_impact_speed hard: the emitter, where it hit, and how fast it came in (m/s)" },
			{ "effect finished", { { "entity", "Entity" } },
				"Sent to every script when an Effect that doesn't loop reaches its end and its last particle has died; one made by play_effect removes itself right after" },
			{ "game quitting", {},
				"Sent to every script once, just before a normal quit, so it can still save" },
			{ "created", {},
				"Sent to an entity's script once, after every script in the scene has been created" },
			{ "update", { { "delta", "float" } },
				"Sent to an entity's script every frame, with the seconds since the last frame" },
			{ "physics update", { { "delta", "float" } },
				"Sent to an entity's script every physics step (60 a second by default), with the step's seconds: use it for forces" },
			{ "destroyed", {},
				"Sent to an entity's script when its entity is destroyed or play stops" },
			{ "reloaded", {},
				"Sent to an entity's script after its file was saved during play and its new code took over" },
			{ "collided", { { "other", "Entity" } },
				"Sent to an entity's script when its entity starts touching another body" },
			{ "collision ends", { { "other", "Entity" } },
				"Sent to an entity's script when its entity stops touching another body" },
			{ "entered", { { "other", "Entity" } },
				"Sent to an entity's script when something enters its trigger, or its entity enters a trigger" },
			{ "exited", { { "other", "Entity" } },
				"Sent to an entity's script when something leaves its trigger, or its entity leaves a trigger" },
			{ "clicked", { { "widget", "Entity" } },
				"Sent to the scripts of a button and the entities above it when the button is clicked" },
			{ "changed", { { "value", "bool | float | str" }, { "widget", "Entity" } },
				"Sent up from a toggle (yes/no), a slider (a number), a dropdown (the option's number, the first is {first}) or a text box "
				"(its text) when its value changes" },
			{ "submitted", { { "text", "str" }, { "widget", "Entity" } },
				"Sent up from a text box when the player presses Enter" },
			{ "focused", { { "widget", "Entity" } },
				"Sent up from a widget when keyboard or gamepad focus moves to it" },
			{ "unfocused", { { "widget", "Entity" } },
				"Sent up from a widget when keyboard or gamepad focus moves away from it" },
			{ "cancelled", { { "widget", "Entity" } },
				"Sent up from a focused widget (or a modal canvas) when the player presses Esc or the gamepad's B" },
			{ "link clicked", { { "target", "str" }, { "text", "Entity" } },
				"Sent up from a Text with rich on when the player clicks one of its [url] links: the link's target, and the text" },
			{ "typed", { { "text", "Entity" } },
				"Sent up from a Text when its typing_speed has shown its last character" },
		};
		return s_Events;
	}

	bool IsEngineEventName(std::string_view name)
	{
		std::string lower(name);
		std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		for (const EngineEvent& event : GetEngineEvents())
		{
			if (lower == event.Name)
				return true;
		}
		return false;
	}

	void EmitScriptEvent(const std::string& name, const ScriptValueList& values, ScriptEventListenerID skip)
	{
		EventNesting nesting(name);
		DeliverToListeners(name, values, ScriptEventDelivery(), skip);
	}

	void ReportScriptError(const ScriptErrorReport& report)
	{
		static bool s_Reporting = false;
		if (s_Reporting)
			return;
		struct ReportingScope
		{
			ReportingScope() { s_Reporting = true; }
			~ReportingScope() { s_Reporting = false; }
		} scope;

		try
		{
			ScriptValueList stack;
			stack.reserve(report.Stack.size());
			for (const std::string& line : report.Stack)
				stack.emplace_back(line);
			EmitScriptEvent("script error", { ScriptValue(report.Message), ScriptValue(report.File),
				ScriptValue(static_cast<double>(std::max(report.Line, 0))), ScriptValue(std::move(stack)),
				ScriptValue(report.Language), ScriptValue(report.Name) });
		}
		catch (const std::exception& exception)
		{
			BW_CORE_ERROR("The 'script error' event could not be sent: {}", exception.what());
		}
	}

	void EmitGameQuitting()
	{
		try
		{
			EmitScriptEvent("game quitting", {});
		}
		catch (const std::exception& exception)
		{
			BW_CORE_ERROR("The 'game quitting' event could not be sent: {}", exception.what());
		}
	}

	void EmitSceneLoaded(const std::string& name, const std::string& path)
	{
		try
		{
			EmitScriptEvent("scene loaded", { ScriptValue(name), ScriptValue(path) });
		}
		catch (const std::exception& exception)
		{
			BW_CORE_ERROR("The 'scene loaded' event could not be sent: {}", exception.what());
		}
	}

	void EmitScriptEventAbout(ScriptEntity source, const std::string& name, const ScriptValueList& values)
	{
		EventNesting nesting(name);
		ScriptEventDelivery delivery;
		delivery.Source = source;
		DeliverToListeners(name, values, delivery, 0);
	}

	namespace {

		struct QueuedEvent
		{
			ScriptEntity Source;
			std::string Name;
			ScriptValueList Values;
		};
		std::vector<QueuedEvent> s_QueuedEvents;

	}

	void QueueScriptEventAbout(ScriptEntity source, const std::string& name, const ScriptValueList& values)
	{
		s_QueuedEvents.push_back({ source, name, values });
	}

	void FlushQueuedScriptEvents()
	{
		size_t sent = 0;
		while (!s_QueuedEvents.empty())
		{
			std::vector<QueuedEvent> events = std::move(s_QueuedEvents);
			s_QueuedEvents.clear();
			for (const QueuedEvent& event : events)
			{
				// About an entity that's gone since (destroyed, or its scene closed): nothing to tell.
				if (!event.Source.TryResolve())
					continue;
				if (++sent > c_MaxQueuedEventsPerFlush)
				{
					BW_CORE_ERROR("Script events: more than {} '{}' events in one frame, each causing more; the rest are dropped. "
						"Do two fields keep changing each other?", c_MaxQueuedEventsPerFlush, event.Name);
					s_QueuedEvents.clear();
					return;
				}
				try
				{
					EmitScriptEventAbout(event.Source, event.Name, event.Values);
				}
				catch (const ScriptValueError& error)
				{
					BW_CORE_ERROR("The '{}' event could not be sent: {}", event.Name, error.what());
				}
			}
		}
	}

	void ClearQueuedScriptEvents()
	{
		s_QueuedEvents.clear();
	}

	void EmitScriptEventFrom(ScriptEntity source, const std::string& name, const ScriptValueList& values, std::optional<size_t> positionAt)
	{
		EventNesting nesting(name);
		ScriptEventDelivery delivery;
		delivery.Source = source;
		delivery.PositionAt = positionAt;
		for (Entity entity = source.TryResolve(); entity; )
		{
			const ScriptEntity target(entity);
			delivery.Target = target;
			DeliverToListeners(name, values, delivery, 0);
			// A handler may have destroyed the entity, or the whole scene with it (stopping play).
			const Entity still = target.TryResolve();
			entity = still ? still.GetParent() : Entity();
		}
	}

	std::string RegisterRuntimeMaterial(const Ref<Material>& material)
	{
		const std::string path = "Runtime/Material_" + std::to_string(++s_RuntimeMaterialCounter);
		AssetManager::RegisterMaterial(path, material);
		return path;
	}

}
