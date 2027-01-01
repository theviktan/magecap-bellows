#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Animation/Timeline.h"
#include "Bellows/Scene/Effect.h"
#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Asset/TextureImport.h"
#include "Bellows/Renderer/Environment.h"
#include "Bellows/Renderer/Material.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Renderer/Texture.h"
#include "Bellows/Scene/SpriteFrames.h"
#include "Bellows/Scene/TerrainData.h"
#include "Bellows/Scene/TileSet.h"
#include "Bellows/Scene/VoxelData.h"
#include "Bellows/Text/Font.h"
#include "Bellows/UI/UITheme.h"

#include <filesystem>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Bellows {

	enum class AssetType : uint8_t
	{
		None = 0,
		Scene,			// .bscene
		Prefab,			// .bprefab
		Mesh,			// .gltf .glb
		Material,		// .bmat
		Texture,		// .png .jpg .jpeg .tga .bmp
		Environment,	// .hdr
		Audio,			// .wav .mp3 .flac .ogg
		Script,			// .py
		Font,			// .ttf .otf
		Theme,			// .btheme
		TileSet,		// .btileset
		SpriteFrames,	// .bspriteframes
		Timeline,		// .btimeline
		Terrain,		// .bterrain
		Effect,			// .beffect
		Voxels,			// .bvoxel
		Shader,			// .bshader
	};

	const char* AssetTypeToString(AssetType type);

	// Loads and caches assets by project-relative path ("Models/Ship.glb").
	// Paths starting with "Builtin/" refer to engine-provided assets (primitive meshes, default material).
	// The asset paths a scene uses, for AssetManager::Preload. Materials stand for the textures they use.
	struct AssetPreloadList
	{
		std::vector<std::string> Meshes;
		std::vector<std::string> Materials;
		std::vector<std::pair<std::string, TextureColorSpace>> Textures;
		// Pictures loaded through GetMaterialTexture (effects' too): imported, compressed, with mips.
		std::vector<std::pair<std::string, MaterialTextureUse>> MaterialTextures;
	};

	class AssetManager
	{
	public:
		static void SetAssetDirectory(const std::filesystem::path& directory);
		static const std::filesystem::path& GetAssetDirectory();

		static std::filesystem::path GetAbsolutePath(const std::string& assetPath);
		// Converts an absolute path inside the asset directory to an asset path (empty if outside).
		static std::string GetAssetPath(const std::filesystem::path& absolutePath);
		static bool Exists(const std::string& assetPath);
		static AssetType GetAssetType(const std::filesystem::path& path);
		// True when the file can fill a slot of the given type. Besides its own type, an OpenEXR image
		// (a Texture) can be a sky Environment, and a .hdr image (an Environment) can be a material map.
		static bool CanUseAs(const std::filesystem::path& path, AssetType type);

		static bool IsBuiltinPath(std::string_view assetPath);
		// Whether a path names a place inside the assets: not empty, not absolute, no drive letter or
		// network path, and no part of only dots and spaces ("..", and ".. " or "..." that Windows reads
		// as ".."). What writes a file a script or an editor command names checks it first.
		static bool IsInsideAssets(std::string_view assetPath);
		static const std::vector<std::string>& GetBuiltinMeshPaths();

		// A path "Runtime/Meshes/<name>.glb" is a mesh a script built (RuntimeMeshes.h), never cached here: the
		// script's mesh is looked up each time, and reported once when there's none.
		static Ref<Mesh> GetMesh(const std::string& assetPath);
		// Loads the models and textures that aren't loaded yet on the job system's threads, all at once,
		// so a scene with many assets opens faster; GetMesh, GetMaterial and GetTexture then find them
		// ready. Files that fail are reported when they're asked for. Main thread only.
		static void Preload(const AssetPreloadList& assets);
		// How a model is imported: its '.bimport' file beside it, else the project's default front.
		static MeshImportSettings GetMeshImportSettings(const std::string& assetPath);
		// The front of models with no '.bimport' file (the project's ModelFrontFaces).
		static void SetDefaultModelFront(ModelFront front);
		static ModelFront GetDefaultModelFront();
		static Ref<Material> GetMaterial(const std::string& assetPath);
		// A custom shader (.bshader, CustomShader.h). Never null for a path that isn't empty: a shader that
		// can't be read or compiled comes back not ready, with its errors, and materials draw the plain look.
		static Ref<CustomShader> GetShader(const std::string& assetPath);
		// Loads a changed .bshader again. The shader already loaded takes on the new code in place, so every
		// material holding it updates (loaded ones, ones scripts made, copies); loaded materials load its
		// textures again too, in case a setting's hint changed. Its errors are logged.
		static Ref<CustomShader> ReloadShader(const std::string& assetPath);
		// A path "Runtime/Textures/<name>.png" is a texture a script made (RuntimeTextures.h), here as for
		// GetMaterialTexture.
		static Ref<Texture2D> GetTexture(const std::string& assetPath, TextureColorSpace colorSpace);
		// A texture for a material's map: imported (compressed, from the project's import cache) where it
		// can be (TextureImport.h), kept apart from the same file loaded with GetTexture.
		static Ref<Texture2D> GetMaterialTexture(const std::string& assetPath, MaterialTextureUse use);
		// A script-made texture's GPU texture; reported once and null when no texture has that path.
		static Ref<Texture2D> GetRuntimeTexture(const std::string& assetPath, TextureColorSpace colorSpace);
		// A material file's maps and its custom shader's textures (each texture's asset path and use), as
		// loading it reads them; a file that can't be read adds nothing. Preloading and exporting use it.
		// 'assetDirectory' is the folder its paths are in (empty for the open project's).
		static void AddMaterialFileTextures(const std::filesystem::path& absolutePath, std::vector<std::pair<std::string, MaterialTextureUse>>& textures,
			const std::filesystem::path& assetDirectory = {});
		static Ref<Environment> GetEnvironment(const std::string& assetPath);
		// A font with its distance-field atlas. An empty path is the built-in font (Inter, shipped in
		// Resources/Fonts next to the programs and in exported games), and BuiltinFontFaces its bold and
		// italic faces. Fonts load without a GPU.
		static Ref<Font> GetFont(const std::string& assetPath);
		static std::filesystem::path GetDefaultFontFile();
		// "Builtin/Inter-Bold.ttf", "Builtin/Inter-Italic.ttf", "Builtin/Inter-BoldItalic.ttf".
		static const std::vector<std::string>& GetBuiltinFontFaces();
		// A UI theme (.btheme). Empty or "Builtin/MageCap.btheme" is the built-in default; a theme that
		// can't be loaded is reported once and the default is used. Never null.
		static Ref<const UITheme> GetUITheme(const std::string& assetPath);

		// A tileset (.btileset), shared by every TileMap that names it: editing it changes them all.
		static Ref<TileSet> GetTileSet(const std::string& assetPath);
		// The tileset loaded (or saved) under a path, without reading the file; null when there's none.
		static Ref<TileSet> FindLoadedTileSet(const std::string& assetPath);
		static bool SaveTileSet(const Ref<TileSet>& tileSet, const std::string& assetPath);
		static Ref<TileSet> LoadTileSetFile(const std::filesystem::path& absolutePath);

		// Sprite animation clips (.bspriteframes), shared by every SpriteAnimator that names them.
		static Ref<SpriteFrames> GetSpriteFrames(const std::string& assetPath);
		// The set loaded (or saved) under a path, without reading the file; null when there's none.
		static Ref<SpriteFrames> FindLoadedSpriteFrames(const std::string& assetPath);
		static bool SaveSpriteFrames(const Ref<SpriteFrames>& frames, const std::string& assetPath);
		static Ref<SpriteFrames> LoadSpriteFramesFile(const std::filesystem::path& absolutePath);

		// Keyframed animations (.btimeline), shared by every Timeline component that names them.
		static Ref<Timeline> GetTimeline(const std::string& assetPath);
		// The timeline loaded (or saved) under a path, without reading the file; null when there's none.
		static Ref<Timeline> FindLoadedTimeline(const std::string& assetPath);
		static bool SaveTimeline(const Ref<Timeline>& timeline, const std::string& assetPath);
		static Ref<Timeline> LoadTimelineFile(const std::filesystem::path& absolutePath);

		// Visual effects (.beffect), shared by every Effect component that names them.
		static Ref<Effect> GetEffect(const std::string& assetPath);
		// The effect loaded (or saved) under a path, without reading the file; null when there's none.
		static Ref<Effect> FindLoadedEffect(const std::string& assetPath);
		static bool SaveEffect(const Ref<Effect>& effect, const std::string& assetPath);
		static Ref<Effect> LoadEffectFile(const std::filesystem::path& absolutePath);

		// A terrain's heights, layer weights and holes (.bterrain), shared by every Terrain that names it;
		// play works on a copy (TerrainComponent). Reading it needs no GPU.
		static Ref<TerrainData> GetTerrain(const std::string& assetPath);
		// The terrain loaded (or saved) under a path, without reading the file; null when there's none.
		static Ref<TerrainData> FindLoadedTerrain(const std::string& assetPath);
		static bool SaveTerrain(const Ref<TerrainData>& terrain, const std::string& assetPath);
		static Ref<TerrainData> LoadTerrainFile(const std::filesystem::path& absolutePath);

		// A voxel terrain's voxels (.bvoxel), shared by every Voxel Terrain that names it; play works on a copy
		// (VoxelTerrainComponent). Reading it needs no GPU.
		static Ref<VoxelData> GetVoxels(const std::string& assetPath);
		static bool SaveVoxels(const Ref<VoxelData>& voxels, const std::string& assetPath);
		static Ref<VoxelData> LoadVoxelsFile(const std::filesystem::path& absolutePath);

		// Registers an in-memory material under a path (e.g. materials created by scripts at runtime).
		static void RegisterMaterial(const std::string& assetPath, const Ref<Material>& material);
		// Whether a material is held under the path now, without loading it.
		static bool HasMaterial(const std::string& assetPath);
		// Paths of materials made by scripts ("Runtime/Material_3"): they live only in memory, so a saved
		// scene can't load them again.
		static bool IsScriptMaterialPath(std::string_view assetPath);

		static bool SaveMaterial(const Ref<Material>& material, const std::string& assetPath);
		static Ref<Material> LoadMaterialFile(const std::filesystem::path& absolutePath);

		// Drops one cached asset (it is reloaded on next use) or everything.
		static void Invalidate(const std::string& assetPath);
		static void ClearCache();

		// Frees the cached meshes, materials, textures and skies that nothing else holds, so the cache is
		// their only owner. Kept anyway: one asked for this frame or the last (AdvanceFrame counts them),
		// whose path is in 'keep' (used by path without being held, such as a sprite animation's frames),
		// or a material registered with no file. A mesh goes before the materials it holds, and a material
		// before its textures. Returns how many were freed. Scene::FreeUnusedAssets fills 'keep'.
		static size_t ReleaseUnused(const std::unordered_set<std::string>& keep = {});
		// The end of a frame, for ReleaseUnused's count (the Application calls it).
		static void AdvanceFrame();
	};

}
