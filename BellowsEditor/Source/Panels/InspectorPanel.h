#pragma once

#include "SpriteFramesEditor.h"
#include "SpriteRegionEditor.h"
#include "TileSetEditor.h"
#include "UIThemeEditor.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Renderer/Material.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/PrefabInstances.h"
#include "Bellows/Scene/VoxelGenerator.h"
#include "Bellows/Scripting/ScriptEngine.h"

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace Bellows {

	class EditorLayer;

	// Shows and edits the selected entity's components (or the selected material asset).
	class InspectorPanel
	{
	public:
		explicit InspectorPanel(EditorLayer& editor)
			: m_Editor(editor) {}

		// The panel is drawn as a closable tab; closing it clears *open (View > Panels shows it again).
		void OnImGuiRender(bool* open);
	private:
		void FlushMaterialSave();
		void FlushTileSetSave();
		// What the Inspector shows for an asset picked in the Content panel (a material, tileset or sprite frames).
		void DrawAsset(const std::string& asset, AssetType assetType);
		void DrawEntity(Entity entity);
		void DrawMeshInstances(MeshInstancesComponent& c);
		void DrawTerrain(Entity entity, TerrainComponent& c);
		void DrawVoxelTerrain(Entity entity, VoxelTerrainComponent& c);
		void DrawVoxelTools(VoxelTerrainComponent& c);
		void DrawTerrainTools(Entity entity, TerrainComponent& c);
		void DrawAddComponentMenu(Entity entity);
		void DrawTags(Entity entity);
		// For an entity in a prefab copy: which prefab, Open, Apply, Revert, Unlink (or Link), and its overrides.
		// True when one of them was done (the copy may have been made again: its entities are new).
		bool DrawPrefabSection(Entity entity);
		void DrawScriptComponent(Entity entity, ScriptComponent& component);
		void DrawMeshRenderer(Entity entity, MeshRendererComponent& component);
		void DrawAnimator(Entity entity, AnimatorComponent& component);
		void DrawClipEvents(const std::string& meshPath, AnimatorComponent& component, const Ref<AnimationClip>& clip);
		void DrawAnimatorLayers(AnimatorComponent& component, const MeshSkin& skin);
		void DrawAnimatorIK(Entity entity, AnimatorComponent& component, const MeshSkin& skin);
		void DrawClipSources(AnimatorComponent& component, const MeshSkin& skin);
		void DrawAnimatorParameters(AnimatorComponent& component);
		void DrawBlendSpaces(AnimatorComponent& component, const MeshSkin& skin);
		void DrawBlendSpacePlot(AnimatorComponent& component, const BlendSpace& space, const MeshSkin& skin);
		void DrawSpriteAnimator(Entity entity, SpriteAnimatorComponent& component);
		bool DrawMaterialEditor(const Ref<Material>& material, const std::string& assetPath);
		// A material's custom shader: a button to open it, its errors and its settings. True when one changed.
		// A custom shader's settings, with its errors and an Open Shader button; 'users' finishes "saving it
		// updates ..." in the button's tooltip. True when a value changed.
		bool DrawShaderParameters(ShaderParameters& parameters, const char* users);
		// A tileset's image, tile size, margin, spacing and filter, and its tiles to click solid or not.
		// Changes are saved to its file when the mouse lets go.
		void DrawTileSetEditor(const Ref<TileSet>& tileSet, const std::string& assetPath);
		const ScriptClassInfo* GetScriptInfo(const std::string& scriptPath, const std::string& className);
		// The first lines of a script's code, for its card: re-read only when the file changes.
		const std::vector<std::string>& GetScriptPreview(const std::string& scriptPath);
	private:
		VoxelGenerateSettings m_VoxelGenerate;	// The Voxel Terrain section's Generate settings
		int m_NewTerrainResolution = 1;	// Index into the Create Terrain File choices (256 cells)
		struct CachedScriptInfo
		{
			ScriptClassInfo Info;
			std::filesystem::file_time_type WriteTime;
			bool Valid = false;
			std::string Error;
		};

		struct CachedScriptPreview
		{
			std::filesystem::file_time_type WriteTime;
			std::vector<std::string> Lines;
			bool Read = false;	// Lines holds the file as of WriteTime (possibly none: only comments)
		};

		EditorLayer& m_Editor;
		std::unordered_map<std::string, CachedScriptInfo> m_ScriptInfoCache;
		std::unordered_map<std::string, CachedScriptPreview> m_ScriptPreviewCache;
		std::string m_ComponentFilter;
		// The selected copy's overrides, worked out again a few times a second (not every frame: it compares
		// the whole copy with its prefab).
		struct CachedPrefabOverrides
		{
			UUID Copy = 0;
			double Time = -1.0;
			std::vector<PrefabInstances::Override> List;
		};
		CachedPrefabOverrides m_PrefabOverrides;
		std::string m_NewTag;		// The tag being typed into the Tags field
		std::string m_TagProblem;	// Why the last tag typed there can't be used
		std::string m_GIBakeMessage;	// Why the last Bake GI couldn't start
		UUID m_TagEntity = 0;		// The entity they belong to

		// Material edits are written to disk once the edit is finished, not every frame of a drag.
		Ref<Material> m_PendingMaterialSave;
		std::string m_PendingMaterialPath;
		Ref<TileSet> m_PendingTileSetSave;
		std::string m_PendingTileSetPath;
		SpriteFramesEditor m_SpriteFramesEditor;
		UIThemeEditor m_UIThemeEditor;
		TileSetEditor m_TileSetEditor;
		SpriteRegionEditor m_SpriteRegionEditor;
		bool m_ShowSpriteRegion = false;	// The Sprite Renderer's region picker is open

		// A clip's events while one is being typed or dragged; saved when the edit ends.
		std::vector<AnimationEvent> m_ClipEventsDraft;
		std::string m_ClipEventsKey;		// "<model>|<clip>" the draft is of
		bool m_ClipEventsEditing = false;
		std::string m_ClipEventProblem;		// Why the last name typed wasn't kept
	};

}
