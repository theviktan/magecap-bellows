#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Core/Timestep.h"
#include "Bellows/Core/Input.h"
#include "Bellows/Core/UUID.h"
#include "Bellows/Navigation/NavMesh.h"
#include "Bellows/Renderer/LightProbes.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/CameraShake.h"
#include "Bellows/Scene/SceneGroups.h"
#include "Bellows/Text/RichText.h"
#include "Bellows/UI/AccessTree.h"
#include "Bellows/UI/UILayout.h"
#include "Bellows/UI/UITheme.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <nlohmann/json_fwd.hpp>

#include <chrono>
#include <functional>
#include <optional>
#include <set>
#include <string_view>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace Bellows {

	class Entity;
	class Mesh;
	class TerrainData;
	class VoxelData;
	struct AnimatorComponent;
	struct DebrisImpact;
	namespace DebrisSystem { struct Landing; }
	struct ParticleEmitterComponent;
	struct RagdollComponent;
	struct InactiveComponent;
	class SceneNavAgents;
	class PhysicsWorld;
	class Physics2DWorld;
	class SceneAudio;
	class SceneTweens;
	struct TextComponent;

	struct SceneSettings
	{
		glm::vec3 Gravity { 0.0f, -9.81f, 0.0f };
		float FixedTimestep = 1.0f / 60.0f;		// Physics step
		// Moving bodies are shown between their last two physics steps, so they move smoothly when the
		// frame rate isn't the physics rate (PhysicsWorld::InterpolatePoses).
		bool PhysicsInterpolation = true;
		glm::vec3 AmbientColor { 0.03f, 0.035f, 0.04f };
		SceneRendererSettings Rendering;
		NavMeshSettings Navigation;				// The agents its navmesh is baked for
	};

	// The editor's guides for the 2D view: lines across the X-Y plane to line things up against, saved
	// with the scene. They're for editing only: the game never sees them.
	struct SceneGuides
	{
		static constexpr size_t MaxPerAxis = 256;
		std::vector<float> Vertical;	// Each at an X
		std::vector<float> Horizontal;	// Each at a Y

		bool IsEmpty() const { return Vertical.empty() && Horizontal.empty(); }
		bool operator==(const SceneGuides&) const = default;
	};

	// A collection of entities plus the systems that animate them during play.
	class Scene
	{
	public:
		explicit Scene(std::string name = "Untitled");
		~Scene();

		Scene(const Scene&) = delete;
		Scene& operator=(const Scene&) = delete;

		// Deep copy (entities keep their UUIDs). Used to enter play mode without touching the edited scene.
		static Ref<Scene> Copy(const Ref<Scene>& source);

		Entity CreateEntity(const std::string& name = "Entity");
		Entity CreateEntityWithUUID(UUID uuid, const std::string& name = "Entity");
		Entity CreateChildEntity(Entity parent, const std::string& name = "Entity");

		// In play mode destruction is deferred to the end of the frame; in edit mode it is immediate.
		// Children are destroyed with their parent.
		void DestroyEntity(Entity entity);
		bool IsPendingDestroy(Entity entity) const;

		// Copies an entity and its children with new UUIDs, as a sibling of the original.
		// Copies the entity and everything under it, next to it among its siblings. The copy's name counts
		// up from the highest number its siblings use ("Stone 1" gives "Stone 2"; "Stone" gives "Stone 2").
		Entity DuplicateEntity(Entity entity);
		// The name a copy of 'name' gets among 'siblings': its trailing number, or 1 for none, raised past
		// every sibling of the same name and number, keeping the number's zero padding ("Crate 09" gives
		// "Crate 10", "Wall_007" gives "Wall_008").
		static std::string NextDuplicateName(std::string_view name, const std::vector<std::string>& siblings);

		Entity FindEntityByName(std::string_view name);
		Entity TryGetEntityByUUID(UUID uuid);
		Entity GetEntityByRenderID(uint32_t renderID);
		std::vector<Entity> GetRootEntities();
		std::vector<Entity> GetAllEntities();
		size_t GetEntityCount() const { return m_EntityMap.size(); }

		// Re-parents 'child'. With keepWorldTransform the entity stays where it is in the world.
		// Returns false if the change would create a cycle.
		bool SetParent(Entity child, Entity parent, bool keepWorldTransform = true);
		void Unparent(Entity child, bool keepWorldTransform = true);
		// Moves a root entity (or a child within its parent) to a new index in its sibling list.
		void SetSiblingIndex(Entity entity, size_t index);

		// Hierarchy groups (Scene/SceneGroups.h), in the order the Hierarchy shows them. Top-level entities
		// are filed under a group; their children follow them. A group never moves anything.
		const std::vector<SceneGroup>& GetGroups() const { return m_Groups; }
		SceneGroup* FindGroup(UUID id);
		// By name, in any letter case; null when there is none.
		SceneGroup* FindGroup(std::string_view name);
		// Adds a group at the end and returns it. Throws std::invalid_argument with the reason when the
		// name can't be used or another group has it, or the scene has MaxGroups already.
		SceneGroup& CreateGroup(std::string_view name);
		// Throws std::invalid_argument as CreateGroup does; renaming a group to its own name in another
		// letter case is allowed.
		void RenameGroup(UUID id, std::string_view name);
		// Removes a group; its entities stay where they are, in no group. False when there is no such group.
		bool DeleteGroup(UUID id);
		// Moves a group to a new place in the list.
		void MoveGroup(UUID id, size_t index);
		// The group of a top-level entity, or of a child's top-level ancestor; 0 for none.
		UUID GetEntityGroup(Entity entity);
		// Files a top-level entity under a group (0 for none). False, with nothing changed, when the entity
		// has a parent (it follows its parent's) or the group doesn't exist.
		bool SetEntityGroup(Entity entity, UUID group);
		// The top-level entities filed under a group, in hierarchy order, leaving out those destroyed this
		// frame; with descendants, each one's children follow it.
		std::vector<Entity> GetGroupEntities(UUID group, bool withDescendants = false);
		// Replaces every group (scene files, undo); entities filed under a group that is gone are in none.
		void SetGroups(std::vector<SceneGroup> groups);
		SceneGuides& GetGuides() { return m_Guides; }
		const SceneGuides& GetGuides() const { return m_Guides; }

		// Whether the entity's group (its top-level ancestor's) is hidden or locked in the editor.
		bool IsHiddenInEditor(Entity entity);
		bool IsLockedInEditor(Entity entity);

		// Active (TagComponent::Active): an inactive entity, and everything under it, is left out of the
		// view and the game. IsActiveInHierarchy is false when the entity or any parent is inactive.
		void SetActive(Entity entity, bool active);
		bool IsActiveInHierarchy(Entity entity);
		// The entities with these components that are active in the hierarchy.
		template<typename... Components>
		auto GetActiveEntitiesWith()
		{
			RefreshActiveStates();
			return m_Registry.view<Components...>(entt::exclude<InactiveComponent>);
		}
		// Brings the InactiveComponent markers up to date after an entity's Active, its parent or its
		// entities changed (cheap when nothing did).
		void RefreshActiveStates();

		glm::mat4 GetWorldTransform(Entity entity);
		// An Animator's pose now, in its skeleton's model space: its clips and layers, with root motion
		// taken out and its IK chains applied. False when nothing poses it (the rest pose shows).
		bool ComposeAnimatorPose(Entity entity, AnimatorComponent& animator, const Mesh& mesh, const Skeleton& skeleton, std::vector<JointPose>& pose);
		void SetWorldTransform(Entity entity, const glm::mat4& worldTransform);
		// Puts a Path Follower where it is on its path now (StartDistance before it has moved), turned
		// by its Facing. Nothing happens without a path to follow.
		void PlacePathFollower(Entity entity);
		// The entity whose component (a Path Spawner, an Effect) made this entity or one above it, or nothing.
		Entity GetGeneratedOwner(Entity entity);
		glm::vec3 GetWorldPosition(Entity entity);
		// The space an entity's own Transform is in: its parent's world transform, times the parent's bone
		// when a BoneAttachmentComponent puts it on one; identity for an entity with no parent.
		glm::mat4 GetParentSpace(Entity entity);
		// Where a skinned model's bone is now, in its entity's space (the model's turn, then the bone's
		// pose: an Animator's this frame, or the rest pose); null when the entity's model has no such bone.
		std::optional<glm::mat4> GetBoneSpace(Entity entity, std::string_view bone);
		// Brings each Mesh Renderer's hidden submeshes up to date with its HiddenParts and model.
		void UpdateHiddenParts();

		// Play mode
		void OnRuntimeStart();
		void OnRuntimeStop();
		// load_scene while running: loads the scene in json (from path) into this one. Everything that isn't
		// kept (TagComponent::KeepAcrossScenes, with its children) is destroyed; the new scene's settings and
		// entities come in, except trees whose root is already here, so a kept entity also placed in the new
		// scene stays one entity. Kept entities keep their scripts, physics bodies and sounds; time() keeps
		// counting; the game starts unpaused. Then 'scene loaded' goes to every script. False, with nothing
		// changed, when json isn't a scene or the scene isn't running.
		bool ChangeScene(const nlohmann::ordered_json& json, const std::string& path);
		void OnUpdateRuntime(Timestep timestep);
		void OnUpdateEditor(Timestep timestep);
		bool IsRunning() const { return m_IsRunning; }
		// A Terrain's data, loaded on first use (no GPU needed); a missing or damaged file leaves a flat
		// terrain, logged. Null only for an entity without a Terrain.
		TerrainData* GetTerrainData(Entity entity);
		// The same, to change: a playing scene first makes its own copy, so play never changes the shared
		// .bterrain the edited scene shows and saves.
		TerrainData* GetEditableTerrainData(Entity entity);
		// A Voxel Terrain's voxels, loaded on first use (no GPU needed); without a file, or with one that can't
		// be read (logged), a grid of its Size with a floor a quarter of its height deep. Null only for an
		// entity without a Voxel Terrain.
		VoxelData* GetVoxelData(Entity entity);
		// The same, to change: a playing scene first makes its own copy, so play never changes the shared
		// .bvoxel the edited scene shows and saves.
		VoxelData* GetEditableVoxelData(Entity entity);
		// A Voxel Terrain's grid in world space (its voxels' corner at grid coordinates; one grid unit a voxel).
		glm::mat4 GetVoxelGridTransform(Entity entity);
		// Debris for voxels a script dug out while the game runs: 'removed' are the voxels that became air,
		// with the materials they were, each sending 'amount' chunks (the terrain's DebrisAmount when none)
		// from its material's emitter. Nothing outside play or with no amount.
		void SpawnVoxelDebris(Entity entity, const std::vector<std::pair<glm::ivec3, uint8_t>>& removed, std::optional<float> amount = std::nullopt);
		// Bakes the navmesh under a Voxel Terrain's grid again now, or under 'area' (world) when given, the way
		// BakeNavigationArea does. False, with the reason in 'error', when it couldn't start.
		bool RebuildVoxelNavigation(Entity entity, const std::optional<AABB>& area, std::string& error);
		// The editor's Pause: nothing runs until it resumes or steps.
		bool IsPaused() const { return m_IsPaused; }
		void SetPaused(bool paused) { m_IsPaused = paused; }
		// The game's own pause (set_paused): physics, time() and scripts stop, except scripts marked Run
		// While Paused, which get real frame times; the UI still answers, so a pause menu works. A scene
		// starts unpaused, including one loaded while paused.
		bool IsGamePaused() const { return m_GamePaused && !m_GameStepping; }
		void SetGamePaused(bool paused) { m_GamePaused = paused; }
		// While the game is paused (set_paused), run that many frames of one physics step each, as if
		// it weren't: scripts, animation, physics and time() all move one step.
		void StepGame(uint32_t frames = 1) { m_GameStepFrames += frames; }
		// The game's speed (set_time_scale): game time runs this many times as fast as real time, so
		// physics, animation, navigation, effects, tweens, scripts' frame time and time() all speed up or
		// slow down together. The UI, sound and real_time() keep real time. 1 when play starts; kept
		// across load_scene.
		float GetTimeScale() const { return m_TimeScale; }
		void SetTimeScale(float scale) { m_TimeScale = scale; }
		static constexpr float c_MinTimeScale = 0.05f;
		static constexpr float c_MaxTimeScale = 32.0f;
		// While paused, advance the given number of frames.
		void Step(uint32_t frames = 1) { m_StepFrames += frames; }

		// The text's world layout (Size and BoxSize as they are), laid out again only when it changed;
		// null when no font could be loaded.
		static const TextLayout* UpdateTextLayout(TextComponent& text);
		// The size the text takes at its own Size, wrapped at BoxSize.x when that is set (meters for
		// world text, reference pixels for screen text). Leaves the cached layout alone.
		static glm::vec2 MeasureTextSize(TextComponent& text);
		// How many characters a Text shows when all show: what VisibleCharacters counts (rich text's
		// tags left out, an image one character).
		static size_t GetTextCharacterCount(TextComponent& text);
		// The [url] link of a Text's rich text at a point of its layout (its box's top-left is (0, 0), y
		// down, in its own units), from the last layout; -1 for none.
		static int FindRichTextLink(const TextComponent& text, const glm::vec2& point);
		// Submits every renderable, light, the environment and the screen UI. Uses 'camera' as the view.
		// 'submitExtras' runs before the frame is finished (editor overlays, debug lines). With
		// 'editorView', groups hidden in the editor leave out their entities' meshes, lights and world text.
		void OnRender(SceneRenderer& renderer, const RenderCamera& camera, const std::function<void(SceneRenderer&)>& submitExtras = {},
			bool editorView = false);

		// Lays out every UI canvas for a screen of 'screenSize' pixels: sets each UIRectComponent's
		// RuntimeRect and the order UI elements are drawn in (OnRender does this every frame).
		void UpdateUILayout(const glm::vec2& screenSize);
		// True for a canvas and everything under it (until another canvas starts), as of the last layout.
		bool IsUIEntity(Entity entity) const;
		// The UI entities that are shown, in drawing order (back to front), as of the last layout.
		std::vector<Entity> GetVisibleUIEntities();
		// True for an entity that is a canvas or has one above it, from the hierarchy alone.
		bool IsInsideUICanvas(Entity entity);
		// Where a shown UI rect was laid out last frame, for editing it on screen: its rect, the area its
		// anchors are in, the canvas scale, and whether a layout placed it. Empty when it isn't shown.
		struct UIRectPlacement
		{
			UIRectangle Rect;
			UIRectangle ParentArea;
			float Scale = 1.0f;
			bool PlacedByLayout = false;
		};
		std::optional<UIRectPlacement> GetUIRectPlacement(Entity entity) const;
		// The front-most shown UI rect under 'pixel' (screen pixels of the last layout), for picking UI in
		// the editor: interactable or not, canvases excluded. Null when there is none.
		Entity FindUIRectAt(const glm::vec2& pixel);

		// The game UI's input for this frame, run by OnUpdateRuntime before scripts: what the pointer is
		// over and pressing, keyboard and gamepad focus and navigation, the events they raise (clicked,
		// focused, unfocused, cancelled, sent up from the UI entity through its parents), and the input
		// the UI takes from the game (Input::SetCapture).
		void UpdateUIInput();
		// A UIBinding button starts waiting for the input to bind, as a click does (false when it can't: not a
		// keyboard or gamepad binding of a known action, or the game isn't playing); stopping keeps its binding.
		bool StartUIBindingListen(Entity entity);
		void StopUIBindingListen();
		bool IsUIBindingListening() const { return m_UIListening != 0; }
		// The UI entity under the pointer that the pointer can use, the one a press started on (until
		// the button is let go), and the one with keyboard and gamepad focus. Empty when there is none.
		Entity GetUIHovered();
		Entity GetUIPressed();
		Entity GetUIFocused();
		// Gives focus to a UI entity that can take it (focusable, shown, interactable, not behind a modal
		// canvas), or clears focus with an empty entity. False (and nothing changes) when it cannot.
		bool SetUIFocus(Entity entity);
		// The theme an entity's UI is drawn with: its canvas's (the nearest ancestor with a UICanvas), or the default.
		Ref<const UITheme> GetUIThemeFor(Entity entity) const;
		// The game's UI theme: what every canvas without a theme of its own is drawn with, the project's
		// (Project Settings > Game UI > UI Theme) until a script sets one. It lasts across scenes; with 'fadeSeconds'
		// the canvases' colors blend into it over that long (real time, while the game runs).
		static void SetGameUITheme(const std::string& path, float fadeSeconds = 0.0f);
		static std::string GetGameUITheme();
		// Back to the project's theme with no fade. The editor calls it as play starts and stops; another host
		// that plays a scene more than once calls it itself.
		static void ResetGameUITheme();
		// Moves a fade into the game's theme on (the running scene does, each frame).
		static void AdvanceGameUITheme(float seconds);
		// A canvas theme setting ("" for the game's) as the theme to draw with now, mid-fade included.
		static Ref<const UITheme> ResolveCanvasTheme(const std::string& canvasTheme);

		// Screen readers (SceneAccess.cpp). What the shown game UI is, for a screen reader: canvases, their widgets
		// and text, with the subtitles as a line read aloud when it changes. Built from the last layout; behind a
		// modal canvas, only the modal canvas. Bounds are in the view's pixels.
		AccessTree BuildAccessTree() const;
		// Does what a screen reader asked, as the player would by focusing or clicking the widget (its events
		// and sounds included). A node that's gone, hidden or outside the modal canvas while one shows is passed over.
		void DoAccessAction(const AccessAction& action);

		// Subtitles (SceneSubtitles.cpp): lines shown over everything at the bottom of the game's view, for
		// 'seconds' of game time, with an optional speaker in bold, while the player has subtitles on
		// (AccessibilitySettings::Subtitles, their size and box too). Up to c_MaxSubtitles show at once,
		// the newest at the bottom; play stopping clears them.
		struct Subtitle
		{
			std::string Text;
			std::string Speaker;
			float Remaining = 0.0f;		// Seconds of game time left
		};
		static constexpr size_t c_MaxSubtitles = 3;
		static constexpr float c_MaxSubtitleSeconds = 600.0f;
		void ShowSubtitle(const std::string& text, float seconds, const std::string& speaker = {});
		void ClearSubtitles() { m_Subtitles.clear(); }
		const std::vector<Subtitle>& GetSubtitles() const { return m_Subtitles; }
		// Whether the UI is using the pointer (over a panel, or held after a press on one) or the
		// keyboard (a modal canvas is shown) this frame, so the game should leave them alone.
		bool UIWantsPointer() const { return m_UICapture.Pointer; }
		bool UIWantsKeyboard() const { return m_UICapture.Keyboard; }
		// The UI whose tooltip is showing (the pointer has rested on it for its theme's tooltip delay), or 0.
		UUID GetShownUITooltip() const;
		// For previews (the theme editor): draws a UI element in a given state whatever the input says (the
		// focus ring too, for Focused), or as the input says again with no state. It lasts until changed.
		void SetUIStateOverride(UUID id, std::optional<UIWidgetState> state);
		// For previews: shows a UI element's tooltip now, as if the pointer had rested at 'pointer' (screen
		// pixels); 0 shows none. The next UI input decides again.
		void PreviewUITooltip(UUID id, const glm::vec2& pointer);
		// For previews: shows a dropdown's list open, with row 'highlight' (from 0; -1 for none) lit; 0 closes it.
		void PreviewUIDropdownList(UUID id, int highlight);
		// Finds the primary camera entity and builds a RenderCamera for the given aspect ratio.
		// The primary camera's view. 'withShake' adds a running camera shake: for the rendered game view
		// only, so scripts' screen_to_world_ray and world_to_screen stay steady.
		bool GetPrimaryCamera(float aspectRatio, RenderCamera& outCamera, bool withShake = false);
		// What a camera entity sees on a viewport of 'viewportSize' pixels (without a camera shake); a 2D
		// camera's view is worked out from its Camera2D. False without a Camera.
		bool GetCameraView(Entity cameraEntity, glm::vec2 viewportSize, RenderCamera& outCamera);
		// During play, each active camera with a TargetTexture draws its view into that texture, with the
		// view's settings and without the game's UI. OnRender does it first, once for the game's view.
		void RenderCameraTextures(const SceneRendererSettings& viewSettings);
		Entity GetPrimaryCameraEntity();

		void OnViewportResize(uint32_t width, uint32_t height);
		uint32_t GetViewportWidth() const { return m_ViewportWidth; }
		uint32_t GetViewportHeight() const { return m_ViewportHeight; }

		const std::string& GetName() const { return m_Name; }
		void SetName(const std::string& name) { m_Name = name; }
		SceneSettings& GetSettings() { return m_Settings; }
		const SceneSettings& GetSettings() const { return m_Settings; }

		PhysicsWorld* GetPhysicsWorld() const { return m_PhysicsWorld.get(); }
		Physics2DWorld* GetPhysics2DWorld() const { return m_Physics2DWorld.get(); }
		// Puts the entity's body (3D or 2D) where the entity now is, with no interpolation across the
		// jump: for code that moves a simulated entity (scripts, the editor's gizmo during play). A
		// kinematic body is left to follow its entity at the next physics step instead, moving there at
		// the speed that takes so it carries what rests on it, unless 'kinematicToo' (a teleport()).
		void TeleportSimulatedBody(Entity entity, bool kinematicToo = false);
		SceneAudio* GetAudio() const { return m_Audio.get(); }
		// The running tweens; null when the scene isn't playing.
		SceneTweens* GetTweens() const { return m_Tweens.get(); }
		// The game camera's shake (shake_camera); cleared when play starts and stops.
		// How bright an effect layer's light is now (its fade), 1 for a light not in an effect.
		float GetEffectFade(Entity entity);
		CameraShake& GetCameraShake() { return m_CameraShake; }
		const CameraShake& GetCameraShake() const { return m_CameraShake; }

		// Readies an Animator for 'mesh' (a new mesh, or the game's start): its clip starts when Play On
		// Start is on (always in the editor's preview), otherwise it holds the rest pose. The scene's update
		// calls it, and so do scripts that reach an Animator before that, so both start it the same way.
		void StartAnimator(Entity entity, AnimatorComponent& animator, const Ref<Mesh>& mesh, bool warnUnknownClip = true);
		// Its Animator's IK chains on a pose: targets, poles and the ground found in the world.
		void ApplyIK(Entity entity, AnimatorComponent& animator, const Mesh& mesh, const Skeleton& skeleton, std::vector<JointPose>& pose);
		// Moves (and turns) the entity by its Animator's root motion this frame.
		void ApplyRootMotion(Entity entity, const AnimatorComponent& animator, const Mesh& mesh, float seconds);
		// What agents walk on, or null before a bake. Loaded with the scene from its .bnav file, shared
		// with copies (Play), and replaced by BakeNavigation.
		const Ref<NavMesh>& GetNavMesh() const { return m_NavMesh; }
		// Its GI Volumes' baked probes, or null before a bake. Loaded with the scene from its .bgi file,
		// shared with copies (Play), and replaced by a bake (GIBake.h).
		const Ref<LightProbeData>& GetLightProbes() const { return m_LightProbes; }
		void SetLightProbes(Ref<LightProbeData> probes) { m_LightProbes = std::move(probes); }
		void SetNavMesh(Ref<NavMesh> navMesh) { m_NavMesh = std::move(navMesh); }
		// Bakes a navmesh from the static colliders, terrains and links with the scene's Navigation
		// settings, right away. False, with the reason in 'error' and the old navmesh kept, when nothing
		// could be baked.
		bool BakeNavigation(std::string& error);
		// Bakes the navmesh's tiles under 'area' again (sideways; its height doesn't matter) on the job
		// system's workers while the game goes on: the new navmesh takes over in a later update, and
		// agents walk on, finding new paths. Areas asked for while one bakes are baked together after it.
		// With no navmesh yet, the whole scene bakes this way. False, with the reason in 'error', for an
		// area that isn't a box of numbers.
		bool BakeNavigationArea(const AABB& area, std::string& error);
		// True while a BakeNavigationArea is baking or waiting to.
		bool IsNavigationBaking() const;
		// Waits for the area bakes asked for so far (and any they queue) and puts the result in place.
		void FinishNavigationBakes();
		// Puts a finished area bake in place and starts the queued one: each update calls it.
		void UpdateNavigationBakes();
		// The NavAgents being moved during play; null while the game isn't running.
		SceneNavAgents* GetNavAgents() const { return m_NavAgents.get(); }
		float GetTime() const { return m_Time; }
		// The clock animated tiles follow: it runs in the editor too, and stops while the game is paused.
		double GetTileClock() const { return m_TileClock; }
		uint64_t GetFrameCount() const { return m_FrameCount; }

		template<typename... Components>
		auto GetAllEntitiesWith()
		{
			return m_Registry.view<Components...>();
		}

		entt::registry& GetRegistry() { return m_Registry; }

		// Unique for the lifetime of the process; lets external handles (Python) detect deleted scenes.
		uint64_t GetID() const { return m_SceneID; }
		static Scene* GetSceneByID(uint64_t id);
		// Frees the models, materials, textures and skies no live scene uses (AssetManager::ReleaseUnused),
		// keeping the images the scenes' sprite animations show by path. Returns how many were freed.
		static size_t FreeUnusedAssets();
		// Frees them at the end of the next frame, by when a model a script or a new scene replaced this
		// frame has been let go (a Mesh Renderer takes up its new model in the next frame's update) and
		// what was preloaded has been taken up. load_scene, the editor's Stop and scripts use this.
		static void RequestFreeUnusedAssets();
		// The end of a frame: counts it for the asset cache and frees what was requested (the Application calls it).
		static void OnEndOfFrame();
		// Has the effects that draw with a picture (particles, trails, beams, effect shapes, decals) load it
		// again at the next render: after its import settings change (AssetManager::Invalidate forgets the
		// cached copy, these let go of theirs).
		void ReloadEffectTexture(const std::string& texturePath);

		// The scene currently running scripts (play mode). Null when nothing is playing.
		static Scene* GetActiveScene() { return s_ActiveScene; }
	private:
		void DestroyEntityImmediate(Entity entity);
		void FlushPendingDestroys();
		void RemoveFromParentList(Entity entity);
		void UpdateRuntimeCaches();
		// Loads the files UpdateRuntimeCaches is about to ask for on many threads at once.
		void PreloadAssets();
		// Moves every Animator on by 'seconds' and poses its mesh. During play they all run; otherwise only
		// those the editor previews do, and the rest go back to their rest pose.
		void UpdateAnimators(float seconds);
		void UpdateSpriteAnimators(float seconds);
		void UpdateTimelines(float seconds);
		// After physics: ragdolls turned on make their bodies, ragdolls move their skeletons, and ones
		// turned off blend back to their animation.
		void UpdateRagdolls(float seconds);
		bool MakeRagdoll(Entity entity, RagdollComponent& ragdoll, const Skeleton& skeleton, const std::vector<glm::mat4>& model, const glm::mat4& world);
		// Moves 2D cameras that follow an entity (during play).
		void UpdateCameras2D(float seconds);
		// Moves every particle emitter on by 'seconds' (in the editor too, so effects show while editing).
		void UpdateParticles(float seconds);
		// A mesh emitter's models and material, loaded again when their paths change.
		void LoadDebrisMeshes(ParticleEmitterComponent& emitter);
		void SubmitDebris(SceneRenderer& renderer, const ParticleEmitterComponent& emitter, const glm::mat4& entityToWorld, uint32_t renderID) const;
		// A chunk's landing, for the 'debris landed' event sent once every emitter has moved.
		struct DebrisLanded
		{
			UUID Emitter = 0;
			glm::vec3 Position { 0.0f };
			float Speed = 0.0f;
		};
		// Light collisions of a mesh emitter's chunks, with their landing dust, sounds and events.
		void CollideDebris(Entity entity, ParticleEmitterComponent& emitter, float seconds, std::vector<DebrisLanded>& outLanded);
		// A frame's landings of one emitter's chunks: dust, the hardest few's sounds, and events to send.
		void AddDebrisLandings(ParticleEmitterComponent& emitter, UUID owner, std::vector<DebrisSystem::Landing>& landings,
			std::vector<DebrisLanded>& outLanded);
		// Full collisions: makes a rigid body for each new chunk, moves each chunk where its body is, notes
		// landings from the bodies' touches ('impacts', by body) and removes the bodies of chunks that died.
		void SyncDebrisBodies(Entity entity, ParticleEmitterComponent& emitter, const std::unordered_map<uint64_t, DebrisImpact>& impacts,
			std::vector<DebrisLanded>& outLanded);
		// An emitter that SimulateOnGpu: its GPU step, made after Update decided what it sends.
		void StepGpuParticles(ParticleEmitterComponent& emitter, const glm::mat4& transform);
		// Builds each Path Mesh again when its path or settings changed since it was last built (and loads
		// its model and material when there's a GPU). Without a GPU an extruded mesh is still built, for
		// its collider.
		void UpdatePathMeshes();
		// Points Mesh Renderers and Mesh Instances with a script-made mesh's path at that mesh (RuntimeMeshes.h).
		void UpdateScriptMeshes();
		// Brings every Voxel Terrain's chunk meshes up to date with its voxels (without a GPU too, for colliders).
		void UpdateVoxelTerrains();
		// While the game runs: notes the navmesh tiles under Voxel Terrain chunks that changed, and once
		// changes pause, bakes them again one tile at a time (only in a scene with a navmesh).
		void UpdateVoxelNavigation(float seconds);
		// Places each Path Spawner's copies again when its path or settings changed since it last did:
		// models as transforms drawn instanced, prefabs as child entities marked GeneratedComponent.
		void UpdatePathSpawners();
		// Moves Path Followers along their paths, after scripts and agents, before physics.
		void UpdatePathFollowers(float seconds);
		void UpdateTrails(float seconds);
		// Works out each beam's start and end (casting rays for raycast beams while physics runs).
		void UpdateBeams(float seconds);
		void UpdateEffectShapes(float seconds);
		static const TextLayout* LayoutTextComponent(TextComponent& text, float size, const glm::vec2& boxSize);
		// The player's text size (Accessibility::Get().TextScale), which every screen text is drawn at.
		static float GetUITextScale();
		// How much bigger, in reference pixels, the player's text size makes a screen text laid out 'width'
		// reference pixels wide (0: no wrap width): its extra width when it doesn't wrap, and its extra height.
		static glm::vec2 MeasureUITextGrowth(TextComponent& text, float width);
		// How much a UI entity grows with the player's text size: its own text's growth, and, with a
		// UILayout, its children's added up along the layout (so a panel of rows grows with its rows).
		glm::vec2 GetUIGrowth(entt::entity handle, float width, int depth = 0);
		// Rich text (and text shown a character at a time), SceneRichText.cpp: laid out into
		// TextComponent::RuntimeRichLayout (and its lines and size into RuntimeLayout), measured, and drawn
		// with this moment's effects into the UI or into the world.
		static const RichTextLayout* LayoutRichTextComponent(TextComponent& text, const TextLayoutSettings& settings);
		static glm::vec2 MeasureRichTextComponent(TextComponent& text, const TextLayoutSettings& settings);
		void SubmitRichTextUI(SceneRenderer& renderer, const TextComponent& text, const glm::vec2& origin, const glm::vec4& baseColor,
			uint32_t entityID, const glm::vec4* clip);
		void SubmitRichTextWorld(SceneRenderer& renderer, const TextComponent& text, const glm::mat4& layoutToWorld, uint32_t entityID,
			const glm::vec4* clip);
		// Grows the VisibleCharacters of Texts with a typing speed, and says 'typed' when one has shown all.
		void UpdateTypingTexts(float seconds);
		void UpdateSubtitles(float seconds);
		void SubmitSubtitles(SceneRenderer& renderer);
		void SubmitUI(SceneRenderer& renderer);

		// A visible UI entity and where it is drawn, in drawing order.
		struct UIElement
		{
			entt::entity Handle = entt::null;
			entt::entity Canvas = entt::null;	// The canvas it belongs to
			UIRectangle Rect;
			UIRectangle Clip;					// Where it may draw and be pointed at (scroll areas cut it)
			float Scale = 1.0f;					// Screen pixels per reference pixel
			bool Interactable = true;			// Itself and everything above it up to the canvas
			size_t SubtreeEnd = 0;				// The index after its last shown descendant
			UIRectangle ParentArea;				// The rect its anchors are in (its parent's, scrolled)
			bool PlacedByLayout = false;		// Its parent's UILayout placed it, not its anchors and offsets
		};
		struct UIEvent
		{
			std::string Name;
			UUID Source = 0;
			std::variant<std::monostate, bool, double, std::string> Value;	// Sent before the entity when set ('changed', 'submitted')
		};
		enum class UIPointerOwner : uint8_t { None = 0, UI, Game };

		const UIElement* FindUIElement(UUID id) const;
		void UpdateUIBindingListen(std::vector<UIEvent>& events);
		// A click on a UIBinding among 'events' starts it waiting for an input, or puts the controls back.
		void ApplyUIBindingClicks(std::vector<UIEvent>& events);
		bool CanTakeUIFocus(UUID id) const;
		void ChangeUIFocus(UUID id, std::vector<UIEvent>& events);
		void ScrollUIIntoView(UUID id);
		bool IsUIWidget(entt::entity handle) const;
		// What a click or ui_accept does to a widget beyond 'clicked': flips a toggle, opens a dropdown.
		void ActivateUIWidget(UUID id, std::vector<UIEvent>& events);
		void SetUISliderValue(UUID id, float value, std::vector<UIEvent>& events);
		void SelectUIDropdownOption(UUID id, int index, std::vector<UIEvent>& events);
		// Runs the open dropdown list, which takes every input while it is open.
		void UpdateUIDropdownList(const glm::vec2& pointer, const glm::vec2& screen, std::vector<UIEvent>& events);
		void SubmitUIDropdownList(SceneRenderer& renderer);
		void SubmitUITooltip(SceneRenderer& renderer);
		// The frontmost UI under the pointer with tooltip text, unless UI that stops the pointer is in front.
		UUID FindUITooltipOwner(const glm::vec2& pointer) const;
		// The theme of the element's canvas, its style class (from its UIRect), and the state it shows.
		const UITheme& GetUITheme(const UIElement& element) const;
		const std::string& GetUIStyleClass(const UIElement& element) const;
		UIWidgetState GetUIWidgetState(const UIElement& element) const;
		// A label's color: its own, dimmed when its widget is off, or its theme's for its widget's state.
		glm::vec4 GetUITextColor(const UIElement& element, const TextComponent& text) const;
		// Text fields: typing and editing keys for the focused one, the caret placed (or a selection
		// extended) by the pointer, the caret kept in view, and drawing.
		void UpdateUITextInput(const UIElement& element, std::vector<UIEvent>& events);
		void PlaceUITextCaret(const UIElement& element, const glm::vec2& point, bool extend);
		void KeepUITextCaretVisible(const UIElement& element);
		void SubmitUITextInput(SceneRenderer& renderer, const UIElement& element, const glm::vec4& clip);
		void EmitUIEvents(const std::vector<UIEvent>& events);
		// The theme sounds for this frame's UI events: Click, Toggle, Focus (when 'navigated' moved the focus)
		// and Hover (for 'hovered', the widget the pointer just moved onto, or 0). Each at most once a frame.
		void PlayUISounds(const std::vector<UIEvent>& events, UUID hovered, bool navigated);
		void ResetUIInput();
	private:
		uint64_t m_SceneID = 0;
		std::string m_Name;
		entt::registry m_Registry;
		std::unordered_map<UUID, entt::entity> m_EntityMap;
		std::vector<UUID> m_RootEntities;
		bool m_ActiveStatesDirty = true;	// An Active flag, a parent or the entities changed since RefreshActiveStates
		std::vector<UUID> m_PendingDestroy;
		std::vector<SceneGroup> m_Groups;
		SceneGuides m_Guides;
		SceneSettings m_Settings;

		uint32_t m_ViewportWidth = 1280;
		uint32_t m_ViewportHeight = 720;

		std::vector<UIElement> m_UIElements;
		std::unordered_map<entt::entity, size_t> m_UIElementIndex;
		std::unordered_set<entt::entity> m_UIEntities;
		std::unordered_map<entt::entity, Ref<const UITheme>> m_UICanvasThemes;	// Each shown canvas's theme
		entt::entity m_UIModalCanvas = entt::null;		// The top shown modal canvas
		UUID m_UIHovered = 0;
		UUID m_UIPressed = 0;
		UUID m_UIFocused = 0;
		UIPointerOwner m_UIPointerOwner = UIPointerOwner::None;	// Who a held pointer press belongs to
		UUID m_UIOpenDropdown = 0;								// The dropdown whose list is open
		int m_UIDropdownHighlight = -1;							// The option row the keys or pointer are on
		std::chrono::steady_clock::time_point m_UICaretMoved;	// The caret shows steadily for a moment after it moves
		glm::vec2 m_UIPointer = glm::vec2(-1.0f);				// Where the pointer was at the last UI input, in screen pixels
		UUID m_UITooltipOwner = 0;								// The UI the pointer rests on that has a tooltip
		std::chrono::steady_clock::time_point m_UITooltipSince;	// When the pointer came to rest on it
		bool m_UITooltipDismissed = false;						// A press hides it until the pointer moves to other UI
		bool m_UITooltipPreview = false;						// PreviewUITooltip's: shown without waiting
		std::unordered_map<UUID, UIWidgetState> m_UIStateOverrides;	// SetUIStateOverride's
		// A rich text link: the Text's entity and the link's index among its links.
		struct TextLink
		{
			UUID Entity = 0;
			int Link = -1;
			bool operator==(const TextLink&) const = default;
		};
		TextLink m_LinkHovered;									// The link under the pointer, on screen or in the world
		TextLink m_LinkPressed;									// The link a held press started on
		UUID m_UIListening = 0;									// A UIBinding waiting for the input to bind
		TextLink FindTextLinkAt(const glm::vec2& pointer, const glm::vec2& screen, UUID uiTarget);
		InputCapture m_UICapture;

		bool m_IsRunning = false;
		// Cameras drawing into textures (RenderCameraTextures): a renderer each, by camera, while it draws.
		std::unordered_map<UUID, Scope<SceneRenderer>> m_CameraTextureRenderers;
		std::unordered_set<UUID> m_MissingCameraTextures;
		bool m_RenderingCameraTextures = false;
		entt::entity m_CameraTextureEntity = entt::null;	// The camera drawing into its texture while that's so
		bool m_IsPaused = false;
		bool m_GamePaused = false;
		bool m_GameStepping = false;			// This frame runs as one step of a paused game
		uint32_t m_GameStepFrames = 0;
		float m_TimeScale = 1.0f;
		uint32_t m_StepFrames = 0;
		float m_Time = 0.0f;
		double m_TileClock = 0.0;
		uint64_t m_FrameCount = 0;
		float m_PhysicsAccumulator = 0.0f;

		Scope<PhysicsWorld> m_PhysicsWorld;
		Scope<Physics2DWorld> m_Physics2DWorld;
		Scope<SceneAudio> m_Audio;
		Scope<SceneTweens> m_Tweens;
		CameraShake m_CameraShake;
		Ref<NavMesh> m_NavMesh;
		Ref<LightProbeData> m_LightProbes;
		Scope<SceneNavAgents> m_NavAgents;
		struct NavMeshBake;
		Scope<NavMeshBake> m_NavMeshBake;		// The area bake under way, if any
		std::optional<AABB> m_NavMeshBakeQueued;	// Areas asked for since it started
		std::set<std::pair<int, int>> m_VoxelNavDirty;	// Tiles (TileSize meters, world x and z) voxel changes left to bake
		float m_VoxelNavQuiet = 0.0f;				// Seconds since a voxel terrain last changed

		std::vector<Subtitle> m_Subtitles;
		UIRectangle m_SubtitleBounds;		// Where the subtitles were last drawn, for screen readers; empty when none were
		Ref<TextComponent> m_SubtitleText;	// How the subtitles are laid out and drawn (rich text, the bold speakers); made when first shown

		static Scene* s_ActiveScene;
		static int s_FreeAssetsCountdown;	// Frame ends left until the requested free, or 0
		static bool s_FreeAssetsAgain;		// Asked for again while one waited: another follows it
		// The theme set by SetGameUITheme (empty Set: the project's), and its fade from the one before.
		struct GameUITheme
		{
			bool Set = false;
			std::string Path;
			Ref<const UITheme> From;		// What canvases showed when it was set, while fading
			float Fade = 0.0f;				// Seconds the fade lasts
			float Elapsed = 0.0f;
			Ref<const UITheme> Blended;		// This moment's blend, made once per step
		};
		static GameUITheme s_GameUITheme;

		friend class Entity;
		friend class SceneSerializer;
	};

}
