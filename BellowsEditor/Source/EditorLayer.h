#pragma once

#include "AgentServer.h"
#include "CommandSearch.h"
#include "EditorCamera.h"
#include "EditorSettings.h"
#include "GameWindowSession.h"
#include "ScriptDebugger.h"
#include "TilePainting.h"
#include "UIRectTool.h"
#include "UndoHistory.h"
#include "UpdateChecker.h"
#include "ViewportGuides.h"
#include "VoxelSculpting.h"

#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Core/FileWatcher.h"
#include "Bellows/Core/Layer.h"
#include "Bellows/Project/Project.h"
#include "Bellows/Project/ProjectExporter.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Renderer/Texture.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/GIBake.h"
#include "Bellows/Scene/PrefabInstances.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/VoxelGenerator.h"

#include <array>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

struct ImDrawList;
struct ImVec2;
struct ImDrawListSplitter;

namespace Bellows {

	class SceneHierarchyPanel;
	class InspectorPanel;
	class ContentBrowserPanel;
	class ConsolePanel;
	class SettingsPanel;
	class ProfilerPanel;
	class StatisticsPanel;
	class ScriptEditorPanel;
	class DebuggerPanel;
	class TilePalettePanel;
	class StateMachinePanel;
	class EffectPanel;
	class TimelinePanel;
	class ProjectManager;

	enum class SceneState : uint8_t
	{
		Edit = 0,
		Play,
		Pause,
	};

	// The main areas of the editor, switched from the rail at the left like Godot's 2D/3D/Script buttons.
	enum class Workspace : uint8_t
	{
		Scene = 0,	// The 3D viewport
		Script,		// The built-in Script Editor
		Animation	// The viewport and the Timeline panel
	};

	enum class GizmoMode : uint8_t
	{
		None = 0,
		Translate,
		Rotate,
		Scale,
	};

	struct EditorOptions
	{
		std::filesystem::path ProjectPath;		// Open this project at startup
		std::filesystem::path StartupScript;	// Python automation script to run once the editor is ready
		bool ExitAfterScript = false;
		bool Headless = false;
		bool DisableAgentServer = false;
		uint16_t AgentServerPort = 0;			// 0 = use the saved preference
	};

	// The editor: project and scene management, play mode, selection, undo, the viewport,
	// all panels and the automation surface used by AI agents.
	class EditorLayer : public Layer
	{
	public:
		explicit EditorLayer(EditorOptions options);
		~EditorLayer() override;

		void OnAttach() override;
		void OnDetach() override;
		void OnUpdate(Timestep timestep) override;
		void OnImGuiRender() override;
		void OnEvent(Event& event) override;

		static EditorLayer& Get() { return *s_Instance; }
		// Shows a message in the editor's message window (a command that couldn't be done, and why).
		void ShowMessage(std::string message) { m_DialogMessage = std::move(message); }
		static bool HasInstance() { return s_Instance != nullptr; }

		// Project ------------------------------------------------------------
		// Creates a project in 'directory' from a template (see ProjectTemplate) and opens it.
		bool NewProject(const std::filesystem::path& directory, const std::string& name,
			ProjectTemplate kind = ProjectTemplate::Starter, ProjectDimension dimension = ProjectDimension::ThreeD);
		bool OpenProject(const std::filesystem::path& path);
		Ref<Project> GetProject() const { return m_Project; }
		// Saves open scripts, closes the project and returns to the Project Manager.
		void CloseProject();

		// Scenes (paths are asset paths or absolute paths) -------------------
		void NewScene(const std::string& name = "Untitled");
		bool OpenScene(const std::string& path);
		bool SaveScene();
		bool SaveSceneAs(const std::string& assetPath);
		// Bakes the edited scene's navmesh and saves it beside the scene (which must have been saved).
		// False with the reason in 'error'.
		bool BakeNavigation(std::string& error);
		// Bakes the edited scene's GI Volumes and Reflection Probes (GIBake.h) a few probes a frame, with a progress window,
		// and saves the probes beside the scene (which must have been saved). False, with the reason in
		// 'error', when it can't start.
		bool StartGIBake(std::string& error);
		// The same, all at once: returns when it's done (for scripts).
		bool BakeGI(std::string& error);
		bool IsBakingGI() const { return m_GIBake != nullptr; }
		const GIBake* GetGIBake() const { return m_GIBake.get(); }
		void CancelGIBake();
		const std::string& GetScenePath() const { return m_ScenePath; }
		bool IsSceneDirty() const;
		// After the Content panel renamed or moved an asset (a file or a folder): every project file that
		// names it, the open scene and its undo steps name it where it is now (AssetDatabase). Scripts that
		// name it are listed in the Console, since their text isn't changed.
		void OnAssetMoved(const std::string& oldPath, const std::string& newPath);
		const Ref<Scene>& GetEditorScene() const { return m_EditorScene; }
		// The scene being shown: the play-mode copy while playing, otherwise the edited scene.
		const Ref<Scene>& GetActiveScene() const { return m_RuntimeScene ? m_RuntimeScene : m_EditorScene; }

		// Play mode ----------------------------------------------------------
		// Play in the editor viewport, with a copy of the edited scene (the debugger and live Inspector work here).
		void Play();
		void Stop();
		// Play the way the settings say: in a game window or in the viewport. The toolbar's Play and Ctrl+P.
		void PlayInPreferredMode();
		// Play in a game window: BellowsRuntime in its own window and process. startScene plays the project's
		// start scene, otherwise the open scene; unsaved edits to the open scene play too.
		bool PlayInGameWindow(bool startScene, bool headless = false, uint64_t frames = 0);
		void StopGameWindow();
		bool IsGameWindowRunning() { return m_GameWindow.IsRunning(); }
		std::optional<int> GetGameWindowExitCode() const { return m_GameWindow.GetLastExitCode(); }
		void SetPaused(bool paused);
		void Step(uint32_t frames = 1);
		SceneState GetSceneState() const { return m_SceneState; }

		// Selection ----------------------------------------------------------
		void Select(Entity entity, bool additive = false);
		void SetSelection(const std::vector<UUID>& selection);
		void ClearSelection();
		// Selects an asset in the Content panel (the Inspector shows it), clearing the entity selection;
		// an empty path selects none.
		void SelectAsset(const std::string& assetPath);
		const std::string& GetSelectedAsset() const;
		Entity GetPrimarySelection() const;
		// Opens the State Machine panel (for the selected entity's Animator).
		void ShowStateMachine() { m_ShowStateMachine = true; }
		const std::vector<UUID>& GetSelection() const { return m_Selection; }
		bool IsSelected(Entity entity) const;

		// Commands (undoable) -------------------------------------------------
		Entity CreateEntity(const std::string& name, Entity parent = {});
		Entity CreatePrimitive(const std::string& meshPath, const std::string& name);
		Entity CreateMeshEntity(const std::string& meshPath, const glm::vec3& position);
		// A sprite of 'texturePath' at 'position', selected (an image dropped on the 2D view).
		Entity CreateSpriteEntity(const std::string& texturePath, const glm::vec3& position);
		// A pixel-art sprite playing a sprite frames set (.bspriteframes).
		Entity CreateAnimatedSpriteEntity(const std::string& framesPath, const glm::vec3& position);
		// Writes a model's '.bimport' with this front and reloads it everywhere it is placed. False when
		// the path isn't a model file or the settings can't be written.
		bool SetModelFront(const std::string& meshPath, ModelFront front);
		// Whether a texture is compressed when a material uses it (its .bimport's Texture.Compression),
		// and the materials and models in the open scenes that use it loaded again. False when the setting
		// can't be saved.
		bool SetTextureCompression(const std::string& texturePath, bool compressed);
		// Saves a clip's events in the model's '.bimport' and gives them to the loaded clip at once (the
		// model isn't reloaded, so a clip playing goes on). False for a model that isn't the project's,
		// or settings that can't be saved.
		bool SetClipEvents(const std::string& meshPath, const std::string& clip, std::vector<AnimationEvent> events);
		// Placed models load their mesh again (all of them when meshPath is empty), after import settings change.
		void ReloadPlacedMeshes(const std::string& meshPath = {});
		Entity InstantiatePrefab(const std::string& prefabPath, const glm::vec3& position);
		void DeleteSelection();
		void DuplicateSelection();
		void FocusSelection();
		// Saves an entity and its children as a prefab, and links the entity to it (a linked copy now).
		bool SavePrefab(Entity entity, const std::string& assetPath);

		// Linked prefab copies (Scene/PrefabInstances.h) -----------------------
		// Each acts on the linked copy the entity is in, as one undo step; false with the reason in 'error'.
		// Apply writes the copy into its prefab file (undo writes the file back) and updates every copy.
		bool ApplyPrefab(Entity entity, std::string& error);
		bool RevertPrefab(Entity entity, std::string& error);
		bool RevertPrefabOverride(Entity entity, const PrefabInstances::Override& change, std::string& error);
		bool UnlinkPrefab(Entity entity, std::string& error);
		// Links a plain copy (an entity with an unlinked PrefabComponent) to the prefab it was placed from.
		bool LinkPrefab(Entity entity, std::string& error);
		// Writes '<base> Variant.bprefab' (or the path given) beside the base; returns its asset path.
		std::optional<std::string> CreatePrefabVariant(const std::string& basePath, const std::string& variantPath, std::string& error);
		// Every linked copy in the edited scene made again from its prefab file as it is now (after a
		// prefab was saved here or changed on disk). While playing, it waits until play stops.
		void RefreshPrefabCopies();
		void ReloadChangedShaders();

		// Prefab mode: a prefab opened in place of the scene (the editor shows one scene at a time). The
		// scene is put aside with its undo steps and comes back as it was, its copies updated.
		bool OpenPrefab(const std::string& assetPath, std::string& error);
		bool IsInPrefabMode() const { return m_PrefabMode.has_value(); }
		const std::string& GetPrefabModePath() const;
		// Saves the open prefab (a variant as a variant). False with the reason in 'error'.
		bool SavePrefabMode(std::string& error);
		// Back to the scene, saving the prefab first when 'save', or letting its unsaved changes go.
		bool ClosePrefabMode(bool save, std::string& error);

		// The effect tab: OpenPrefab on a .beffect opens the effect the same way (its root and layers in
		// place of the scene), and saving writes the .beffect with its length.
		bool IsInEffectMode() const { return m_PrefabMode.has_value() && m_PrefabMode->IsEffect; }
		// The effect's root: the one entity at the top that isn't the tab's lighting (null when there's
		// none, or more than one).
		Entity GetEffectRoot() const;
		float GetEffectLength() const { return IsInEffectMode() ? m_PrefabMode->EffectLength : 0.0f; }
		// Held to Effect::MinLength to MaxLength; an undo step.
		void SetEffectLength(float seconds);
		// The looping preview of the open effect's layers on its timeline.
		bool IsEffectPreviewPlaying() const { return IsInEffectMode() && m_PrefabMode->PreviewPlaying; }
		float GetEffectPreviewTime() const { return IsInEffectMode() ? m_PrefabMode->PreviewTime : 0.0f; }
		void PlayEffectPreview();
		// Stops the preview: every layer is back on, as it's edited, its particles cleared.
		void StopEffectPreview();
		// Writes the open effect (its root's tree and length) to its .beffect.
		bool SaveEffectMode(Entity root, std::string& error);
		// Gives the entity a Script component running 'scriptPath' (.forge or .py), replacing any script it had.
		bool AttachScript(Entity entity, const std::string& scriptPath);
		void DetachScript(Entity entity);

		// Undo: call CommitChange after any change to the edited scene.
		void CommitChange(const std::string& description);
		void Undo();
		void Redo();
		const UndoHistory& GetUndoHistory() const { return m_UndoHistory; }

		// Terrain tools (the Inspector's Terrain section chooses them; they work in the viewport) -----------
		TerrainSculpting::TerrainTool GetTerrainTool() const { return m_TerrainTool; }
		void SetTerrainTool(TerrainSculpting::TerrainTool tool) { m_TerrainTool = tool; }
		TerrainSculpting::BrushSettings& GetTerrainBrush() { return m_TerrainBrush; }
		// One stroke of a tool on a terrain through 'points' (world, a frame's brushing each), as one undo
		// step, the way a drag in the viewport makes one. False when the entity has no terrain file to
		// change (the edited scene's terrains keep their ground in .bterrain files) or nothing changed.
		bool SculptTerrain(Entity entity, TerrainSculpting::TerrainTool tool, const std::vector<glm::vec3>& points,
			const TerrainSculpting::BrushSettings& brush);
		// Makes a flat .bterrain under Assets/Terrains, named after the entity, and gives it to its Terrain.
		bool CreateTerrainFile(Entity entity, uint32_t resolution);
		// Terrain files changed since they were last saved; saving the scene saves them.
		const std::set<std::string>& GetUnsavedTerrains() const { return m_UnsavedTerrains; }
		// Voxel terrain tools (the Inspector's Voxel Terrain section chooses them; they work in the viewport)
		VoxelSculpting::VoxelTool GetVoxelTool() const { return m_VoxelTool; }
		void SetVoxelTool(VoxelSculpting::VoxelTool tool) { m_VoxelTool = tool; }
		VoxelSculpting::BrushSettings& GetVoxelBrush() { return m_VoxelBrush; }
		// One stroke of a voxel tool along rays (world origin and direction, a frame each, where the mouse's
		// would be), as one undo step, the way a drag in the viewport makes one. A Voxel Terrain without a
		// file first gets one. False when nothing changed.
		bool SculptVoxels(Entity entity, VoxelSculpting::VoxelTool tool, const std::vector<std::pair<glm::vec3, glm::vec3>>& rays,
			const VoxelSculpting::BrushSettings& brush);
		// Fills a Voxel Terrain from the generator as one undo step, first making it a .bvoxel file under
		// Voxels (named after the entity) when it has none, so the land is kept. False when nothing was made.
		bool GenerateVoxelTerrain(Entity entity, const VoxelGenerateSettings& settings);
		const std::set<std::string>& GetUnsavedVoxels() const { return m_UnsavedVoxels; }

		// Viewport -----------------------------------------------------------
		EditorCamera& GetCamera() { return m_Camera; }
		SceneRenderer& GetViewportRenderer() { return *m_ViewportRenderer; }
		// Renders the active scene now and returns the image (used by screenshots and agents).
		Image CaptureViewport();
		// What bellows.save_screenshot() saves: the game camera's image without editor overlays.
		std::optional<Image> CaptureGameView();
		void SetViewportSizeOverride(uint32_t width, uint32_t height);
		GizmoMode GetGizmoMode() const { return m_GizmoMode; }
		bool IsUsingGameCamera() const;
		// The UI view (edit mode only): the viewport shows the game's screen at the UI view size, fitted,
		// with handles on the selected UI rect.
		bool IsInUIView() const;
		// Hot reload: hands scripts saved since the last poll to the script engine.
		void ReloadChangedScripts();

		// Workspaces and the Script Editor ----------------------------------
		void SetWorkspace(Workspace workspace);
		Workspace GetWorkspace() const;
		ScriptEditorPanel& GetScriptEditor() { return *m_ScriptEditorPanel; }
		// Opens a script in the Script Editor and shows the Debugger panel beside it, ready for breakpoints.
		void DebugScript(const std::string& scriptPath);
		SceneHierarchyPanel& GetHierarchyPanel() { return *m_HierarchyPanel; }
		// The app icon (Resources/Icons/Bellows.png) for logos; null when it could not be loaded.
		const Ref<Texture2D>& GetLogo() const { return m_Logo; }
		// ForgeScript's icon (Resources/Icons/ForgeScript.png) for .forge files; null when it could not be loaded.
		const Ref<Texture2D>& GetForgeScriptIcon() const { return m_ForgeScriptIcon; }
		// Draws the logo as a square item of the given size (the flame glyph if the icon is missing).
		void DrawLogo(float size) const;

		// The title bar's search (Ctrl+K) ------------------------------------
		// One thing it can find, with what picking it does.
		struct SearchEntry
		{
			CommandSearch::Item Item;
			std::function<void()> Run;
		};
		// Every command, entity, scene and script the search can find right now.
		std::vector<SearchEntry> CollectSearchEntries();
		// Opens the search with 'query' typed in it.
		void OpenSearch(const std::string& query = {});
		void CloseSearch() { m_SearchOpen = false; m_SearchEntries.clear(); }
		bool IsSearchOpen() const { return m_SearchOpen; }

		// ForgeScript debugger -----------------------------------------------
		// Breakpoints and the current stop. A stop pauses the game until the script goes on.
		ScriptDebugger& GetScriptDebugger() { return m_ScriptDebugger; }
		enum class DebugAction : uint8_t { Continue, StepOver, StepIn, StepOut };
		// Lets the stopped script go on; the game runs again unless a script stopped again.
		// Returns false when no script is stopped.
		bool ResumeScripts(DebugAction action);
		// Stops at the next ForgeScript line that runs (the game must be running).
		bool PauseScripts();

		// Updates -------------------------------------------------------------
		// Looks for a newer version on a background thread (Help > Check for Updates). A manual check
		// shows its answer even when there's nothing new; the startup one only shows a new version that
		// wasn't skipped. 'url' replaces the update server (tests). False while one is under way.
		bool CheckForUpdates(bool manual, const std::string& url = {});
		const UpdateChecker& GetUpdateChecker() const { return m_Updates; }
		// Whether a new version is waiting (the title bar shows Update).
		bool IsUpdateOffered() const { return m_UpdateOffered; }
		bool IsUpdateDialogOpen() const { return m_ShowUpdateDialog; }
		void ShowUpdateDialog() { m_ShowUpdateDialog = true; }
		void CloseUpdateDialog() { m_ShowUpdateDialog = false; }

		// Build and settings -------------------------------------------------
		ExportResult ExportGame(const std::filesystem::path& outputDirectory);
		EditorSettings& GetSettings() { return m_Settings; }
		AgentServer& GetAgentServer() { return m_AgentServer; }

		// Advances the editor by whole frames (automation scripts use this to let time pass).
		// Only valid inside RunAtFrameBoundary, where no frame is in progress.
		void RunFrames(uint32_t frames);
		bool CanRunFrames() const { return m_AtFrameBoundary && !m_RunningFrames; }
		// Runs 'function' at the start of the next frame, before any frame work begins. Automation
		// (agent requests, the console prompt, startup scripts) runs there so it may call RunFrames.
		void RunAtFrameBoundary(std::function<void()> function);
		void RequestExit(int exitCode = 0);

		// Executes Python in the editor context and records one undo step if the scene changed.
		bool ExecutePython(const std::string& source, std::string& outOutput);
	private:
		void DrawMenuBar();
		// The right end of the title bar: the project and scene, Play, Update (when one is offered), Export game.
		// Returns its left edge, so the search box can stay clear of it.
		float DrawTitleBarActions(float barTop, float barHeight);
		void ShowExportDialog();
		// Play (ember) with where it plays, Pause and Step, starting at 'position'; returns their width.
		float DrawPlayControls(ImVec2 position, float height);
		float GetPlayControlsWidth(float height) const;
		// The orientation gizmo in the viewport's corner; clicking an axis looks along it.
		void DrawOrientationGizmo(ImVec2 center, float radius);
		void DrawRail();
		// The docked panels' rounded cards, their corners and outlines, and grips in the gaps.
		void DrawPanelCards(ImDrawList* drawList, ImDrawListSplitter& layers, unsigned int dockspaceID);
		void DrawSearch();
		void DrawStatusBar();
		void DrawViewport();
		void DrawViewportToolbar();
		void DrawUIViewSizeMenu();
		void DrawGizmo();
		// The 2D view's rulers and guides show in Edit mode, through the editor's camera, unless turned off.
		bool ShowsRulers() const;
		ViewportGuides::Frame GetGuidesFrame() const;
		// Pixels per world unit for the 2D view's step labels: the primary Camera 2D's, or 0 without one.
		float GetPixelsPerUnit2D() const;
		// The step moving snaps to: the 2D grid's in the 2D view, the Move step in 3D.
		float GetMoveSnapStep() const;
		// The Tile Palette's tools in the viewport, on the selected TileMap: a press starts a stroke, a
		// drag continues it, letting go ends it as one undo step. Returns true while a tool has the mouse
		// (the viewport then doesn't pick, and the gizmo is hidden).
		bool UpdateTilePainting();
		// True when the selected entity has a TileMap and a tile tool other than Select is chosen, in Edit mode.
		bool IsTilePainting() const;
		// The terrain tools in the viewport, as UpdateTilePainting for tiles: true while a tool has the mouse.
		bool UpdateTerrainSculpting();
		// True when the selected entity has a Terrain with a file and a terrain tool other than Select is chosen, in Edit mode.
		bool IsTerrainSculpting() const;
		// A finished stroke as an undo step: 'before' is the ground it changed, as it was.
		void CommitTerrainStroke(TerrainSculpting::TerrainPatch before, const std::string& description);
		// The ground the patches cover, as it is now (to redo or undo back to).
		std::vector<TerrainSculpting::TerrainPatch> CaptureTerrainPatches(const std::vector<TerrainSculpting::TerrainPatch>& like);
		// Puts patches of ground back (undo and redo).
		void ApplyTerrainPatches(const std::vector<TerrainSculpting::TerrainPatch>& patches);
		// Ends a stroke in progress as its undo step (before undo, play or another scene).
		void FinishTerrainStroke();
		// The selected Path's curve, and a Path Follower's path and start, drawn over the viewport.
		void DrawPathOverlays();
		// Editing a Path's points in the viewport, while the Inspector's Edit Points is on: a click on a
		// point chooses it (the gizmo then moves it), Shift+click adds a point at the end, and a Bezier
		// point's handles drag. Returns true while it's on, so the viewport doesn't pick other entities.
		bool UpdatePathEditing();
		// True when Edit Points is on for the selected entity's Path, in Edit mode.
		bool IsEditingPath() const;
		// Turns Edit Points on or off for a Path entity (0: off), choosing its last point.
		void SetEditingPath(UUID entity);
		// Moves the chosen point with the gizmo, in place of the entity, while Edit Points is on.
		void DrawPathPointGizmo();
		// Removes the chosen point (the Delete key while Edit Points is on); false when it can't.
		bool RemoveChosenPathPoint();
		bool SaveTerrains();
		bool SaveVoxels();
		// The Voxel Terrain's .bvoxel path, first making one under Voxels (named after the entity, with the
		// voxels it shows now) when it has none; empty when that failed.
		std::string EnsureVoxelFile(Entity entity);
		bool IsVoxelSculpting() const;
		bool UpdateVoxelSculpting();
		void FinishVoxelStroke();
		std::vector<VoxelSculpting::VoxelPatch> CaptureVoxelPatches(const std::vector<VoxelSculpting::VoxelPatch>& like) const;
		void ApplyVoxelPatches(const std::vector<VoxelSculpting::VoxelPatch>& patches);
		std::vector<std::pair<std::string, std::vector<uint8_t>>> CaptureVoxelFiles(const std::vector<std::pair<std::string, std::vector<uint8_t>>>& like) const;
		void RestoreVoxelFiles(const std::vector<std::pair<std::string, std::vector<uint8_t>>>& files);
		void DrawDialogs();
		// Notices when an update check finishes and opens the dialog when it should.
		void PollUpdates();
		void DrawUpdateDialog();
		void DrawGIBakeDialog();
		void UpdateGIBake();
		bool FinishGIBake(std::string& error);
		// Saves the scene, starts the downloaded installer and closes the editor so it can be replaced.
		void InstallDownloadedUpdate();
		void BuildDefaultLayout(unsigned int dockspaceID);

		void RenderViewport();
		void SubmitEditorOverlays(SceneRenderer& renderer);
		void HandleShortcuts();
		// Ctrl+P: stop whatever plays, otherwise play in the preferred mode.
		void TogglePlay();
		void HandlePlayKeys(bool ctrl);
		void HandleViewportDrop(const std::string& assetPath);
		// Makes the image the scene's sky (adding a Sky entity when there is none).
		void SetSkyEnvironment(const std::string& assetPath);
		void PickEntity(const glm::vec2& viewportPosition);
		void ResetEditorStateForScene();
		std::string SerializeEditorScene() const;
		void LoadSnapshot(const UndoHistory::Snapshot& snapshot);
		// The prefab files a step names, with their text as it is now; and writing such texts back.
		std::vector<std::pair<std::string, std::string>> CapturePrefabFiles(const std::vector<std::pair<std::string, std::string>>& like) const;
		void RestorePrefabFiles(const std::vector<std::pair<std::string, std::string>>& files);
		// The linked copy 'entity' is in, or null with the reason in 'error'.
		Entity FindPrefabCopy(Entity entity, std::string& error) const;
		void UpdateWindowTitle();
		void StartAgentServer();
		Json HandleAgentRequest(const std::string& method, const Json& params);
		void RunStartupScript();
		void SaveLayout();
		bool IsViewportInputActive() const;
		// After a script stopped: pause the game and show the stop in the Script Editor.
		void HandleDebugStop();
		// After a script went on: let the game run again if the debugger paused it.
		void ResumeAfterDebugStop();
	private:
		static EditorLayer* s_Instance;

		EditorOptions m_Options;
		EditorSettings m_Settings;
		GameWindowSession m_GameWindow;
		Ref<Project> m_Project;

		Ref<Scene> m_EditorScene;
		Ref<Scene> m_RuntimeScene;
		std::string m_ScenePath;			// Asset path of the open scene; empty for unsaved scenes
		SceneState m_SceneState = SceneState::Edit;
		std::optional<std::string> m_PendingSceneLoad;

		std::vector<UUID> m_Selection;
		UndoHistory m_UndoHistory;
		// The scene put aside while a prefab is open in its place.
		struct PrefabModeState
		{
			std::string PrefabPath;
			bool Variant = false;
			Ref<Scene> SceneAside;
			std::string ScenePath;
			UndoHistory History;
			std::string CurrentSnapshot;
			std::string SavedSnapshot;
			std::vector<UUID> Selection;
			glm::vec3 CameraPosition { 0.0f };
			glm::vec3 CameraFocus { 0.0f };
			// The sun and sky that light the prefab while it's open (in their own group); never saved with it.
			std::vector<UUID> Lighting;
			// An effect (.beffect) open in the tab, its length and its preview.
			bool IsEffect = false;
			float EffectLength = 2.0f;
			bool PreviewPlaying = false;
			float PreviewTime = 0.0f;
		};
		std::optional<PrefabModeState> m_PrefabMode;
		bool m_PrefabRefreshPending = false;
		std::string m_CurrentSnapshot;		// Serialized edited scene as of the last commit
		std::string m_SavedSnapshot;		// Serialized edited scene as of the last save
		bool m_WasEditingWidget = false;

		EditorCamera m_Camera;
		Scope<SceneRenderer> m_ViewportRenderer;
		// Renders the game camera for screenshots while the viewport shows the free camera; made on first use.
		Scope<SceneRenderer> m_ScreenshotRenderer;
		// True when the viewport's last image came from the game camera (no editor overlays).
		bool m_ViewportShowsGameView = false;
		glm::vec2 m_ViewportSize { 1280.0f, 720.0f };
		glm::vec2 m_ViewportPosition { 0.0f };
		glm::uvec2 m_ViewportSizeOverride { 0, 0 };
		// Where the rendered image is drawn in the viewport window, and screen pixels per rendered pixel.
		glm::vec2 m_ViewportImageOrigin { 0.0f };
		glm::vec2 m_ViewportImageScale { 1.0f };
		UIRectTool m_UIRectTool;
		bool m_ViewportHovered = false;
		bool m_ViewportFocused = false;
		float m_ViewportMouseWheel = 0.0f;		// Collected during the UI frame for the next camera update
		bool m_CameraControlActive = false;
		// Hot reload: script files saved during play are polled a few times a second.
		static constexpr float c_ScriptWatchInterval = 0.5f;
		FileWatcher m_ScriptWatcher;
		float m_ScriptWatchElapsed = 0.0f;
		// Prefab files saved outside the editor (or by it) update the linked copies in the open scene.
		static constexpr float c_PrefabWatchInterval = 1.0f;
		FileWatcher m_PrefabWatcher;
		float m_PrefabWatchElapsed = 0.0f;
		// Custom shaders saved on disk (in the script editor or another one) are compiled again, in play too.
		static constexpr float c_ShaderWatchInterval = 1.0f;
		FileWatcher m_ShaderWatcher;
		float m_ShaderWatchElapsed = 0.0f;
		// Declared before the panels, which use it, so it outlives them.
		ScriptDebugger m_ScriptDebugger;
		bool m_DebugStopPending = false;	// A script stopped; the game pauses at the end of the update
		bool m_PausedByDebugger = false;	// The game was running when the script stopped
		bool m_FreeCameraInPlay = false;
		bool m_ShowColliders = true;
		GizmoMode m_GizmoMode = GizmoMode::Translate;
		bool m_GizmoLocal = false;
		bool m_GizmoWasUsing = false;
		// Moving in the 2D view snaps the position itself to the grid and guides: where the drag started,
		// and the guides it landed on (drawn brighter).
		glm::vec3 m_GizmoStartTranslation { 0.0f };
		std::optional<size_t> m_SnappedVerticalGuide;
		std::optional<size_t> m_SnappedHorizontalGuide;
		ViewportGuides m_ViewportGuides;
		bool m_GuidesHaveMouse = false;		// The rulers or a guide have the mouse: no picking, painting or gizmo
		size_t m_RulerOverlayCount = 0;		// m_ViewportOverlays starts with the rulers' strips

		Scope<SceneHierarchyPanel> m_HierarchyPanel;
		Scope<InspectorPanel> m_InspectorPanel;
		Scope<ContentBrowserPanel> m_ContentBrowserPanel;
		Scope<ConsolePanel> m_ConsolePanel;
		Scope<SettingsPanel> m_SettingsPanel;
		Scope<StatisticsPanel> m_StatisticsPanel;
		Scope<ProfilerPanel> m_ProfilerPanel;
		Scope<ScriptEditorPanel> m_ScriptEditorPanel;
		Scope<DebuggerPanel> m_DebuggerPanel;
		Scope<TilePalettePanel> m_TilePalettePanel;
		Scope<StateMachinePanel> m_StateMachinePanel;
		Scope<TimelinePanel> m_TimelinePanel;
		Scope<EffectPanel> m_EffectPanel;
		Ref<Texture2D> m_Logo;
		Ref<Texture2D> m_ForgeScriptIcon;
		Scope<ProjectManager> m_ProjectManager;
		bool m_ViewportVisible = false;
		bool m_FocusViewport = false;

		// Dialog state
		bool m_ShowCloseProjectDialog = false;
		bool m_ShowClosePrefabDialog = false;	// Back to Scene with the prefab unsaved
		bool m_ShowOpenProjectDialog = false;
		bool m_ShowExportDialog = false;
		bool m_ShowAboutDialog = false;
		bool m_ShowUpdateDialog = false;
		bool m_ShowSaveSceneAsDialog = false;
		bool m_ShowStatistics = false;
		bool m_ShowProfiler = false;
		bool m_ShowTilePalette = false;
		bool m_ShowStateMachine = false;
		bool m_ShowTimeline = false;
		bool m_FocusTimeline = false;	// The Animation workspace brings the Timeline panel to the front next frame
		UUID m_TilePaletteShownFor = 0;		// The TileMap the palette last opened itself for
		TileStroke m_TileStroke;
		UUID m_TileStrokeEntity = 0;
		TerrainSculpting::TerrainTool m_TerrainTool = TerrainSculpting::TerrainTool::Select;
		TerrainSculpting::BrushSettings m_TerrainBrush;
		TerrainSculpting::TerrainStroke m_TerrainStroke;
		VoxelSculpting::VoxelTool m_VoxelTool = VoxelSculpting::VoxelTool::Select;
		VoxelSculpting::BrushSettings m_VoxelBrush;
		VoxelSculpting::VoxelStroke m_VoxelStroke;
		std::set<std::string> m_UnsavedTerrains;
		std::set<std::string> m_UnsavedVoxels;
		UUID m_PathEditEntity = 0;		// The Path entity Edit Points is on for; 0 when it's off
		size_t m_PathPoint = 0;			// The chosen point
		int m_PathHandleDrag = 0;		// A Bezier handle being dragged: 1 its in handle, 2 its out handle
		bool m_PathHandleMoved = false;
		bool m_PathGizmoWasUsing = false;
		// The floating toolbar, chips and gizmo over the viewport, as drawn last frame (min xy, max xy):
		// a click on them isn't a click on the scene.
		std::vector<glm::vec4> m_ViewportOverlays;
		// Updates: the checker, what it was last frame (to notice when it finishes), and whether a new version is on offer.
		UpdateChecker m_Updates;
		UpdateChecker::State m_UpdateSeenState = UpdateChecker::State::Idle;
		bool m_UpdateOffered = false;
		bool m_UpdateInstallWhenDownloaded = false;		// The download was "Download and install", not the zip
		std::string m_UpdateInstallError;
		bool m_SearchOpen = false;
		bool m_SearchJustOpened = false;
		std::string m_SearchQuery;
		int m_SearchSelected = 0;
		std::vector<SearchEntry> m_SearchEntries;	// Gathered when the search opens
		bool m_ShowDemoWindow = false;
		std::string m_DialogPath;
		std::string m_DialogMessage;
		Scope<GIBake> m_GIBake;
		ExportResult m_LastExport;

		AgentServer m_AgentServer;
		std::array<float, 60> m_FrameTimes{};	// The status bar's sparkline, in milliseconds (a ring)
		size_t m_FrameTimeIndex = 0;
		bool m_StartupScriptPending = false;
		bool m_LayoutInitialized = false;
		bool m_RunningFrames = false;
		bool m_AtFrameBoundary = false;
		bool m_AgentRequestsQueued = false;
		bool m_ProcessingAgentRequests = false;
		float m_LastFrameTime = 0.0f;
		std::filesystem::path m_LayoutPath;

		friend class SceneHierarchyPanel;
		friend class InspectorPanel;
		friend class ContentBrowserPanel;
		friend class TilePalettePanel;
	};

}
