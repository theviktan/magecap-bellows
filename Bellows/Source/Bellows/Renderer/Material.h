#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Renderer/CustomShader.h"
#include "Bellows/Renderer/Texture.h"

#include <glm/glm.hpp>
#include <nvrhi/nvrhi.h>

#include <array>
#include <map>
#include <optional>
#include <string>

namespace Bellows {

	enum class AlphaMode : uint8_t
	{
		Opaque = 0,
		Mask,		// Alpha-tested against AlphaCutoff
		Blend,		// Alpha-blended, rendered in the transparent pass
	};

	const char* AlphaModeToString(AlphaMode mode);
	AlphaMode AlphaModeFromString(std::string_view text);

	// How a material's textures are read between their pixels.
	enum class TextureFilter : uint8_t
	{
		Linear = 0,		// Smooth: trilinear and anisotropic
		Nearest,		// Pixelated: each pixel a sharp square (pixel art, palette textures)
	};

	// What a material's textures do past their edges (UVs outside 0 to 1).
	enum class TextureWrap : uint8_t
	{
		Repeat = 0,
		Clamp,			// The edge pixels stretch on
		Mirror,			// Every other repeat is flipped
	};

	const char* TextureFilterToString(TextureFilter filter);
	std::optional<TextureFilter> TextureFilterFromString(std::string_view text);
	const char* TextureWrapToString(TextureWrap wrap);
	std::optional<TextureWrap> TextureWrapFromString(std::string_view text);

	// A material's textures, in the order of their bits in the shaders (SceneBindings.glsl).
	enum class MaterialTexture : uint8_t
	{
		Albedo = 0,
		Normal,
		MetallicRoughness,
		Occlusion,
		Emissive,
		Roughness,
		Metallic,
		Count
	};
	constexpr size_t c_MaterialTextureCount = static_cast<size_t>(MaterialTexture::Count);
	// The names .bmat files and the Inspector use: "Albedo", "Normal", "MetallicRoughness" and so on.
	const char* MaterialTextureToString(MaterialTexture texture);

	// Scalar PBR parameters of a material (metallic/roughness workflow).
	struct MaterialProperties
	{
		glm::vec4 AlbedoColor { 0.8f, 0.8f, 0.8f, 1.0f };	// Linear RGBA
		float Metallic = 0.0f;
		float Roughness = 0.5f;
		glm::vec3 EmissiveColor { 0.0f };	// Linear RGB
		float EmissiveIntensity = 1.0f;
		float NormalStrength = 1.0f;
		float AlphaCutoff = 0.5f;
		glm::vec2 UVTiling { 1.0f };
		glm::vec2 UVOffset { 0.0f };
		AlphaMode Mode = AlphaMode::Opaque;
		bool DoubleSided = false;
		TextureFilter Filter = TextureFilter::Linear;	// For all of its textures
		TextureWrap WrapU = TextureWrap::Repeat;
		TextureWrap WrapV = TextureWrap::Repeat;
		// Shown as its base color (and emissive) with no lights, shade or shadows on it: flat-shaded
		// art, sprites on cards, UI in the world. glTF's KHR_materials_unlit. It still casts shadows.
		bool Unlit = false;
		// Which of the mesh's UV maps each texture uses, 0 (the first) to Mesh::MaxUVMaps - 1, as a glTF
		// texture's texCoord says. A map the mesh doesn't have reads the first.
		std::array<uint8_t, c_MaterialTextureCount> UVMaps {};
		// How far, in meters, a custom shader's vertex() may move the mesh's points: culling gives the mesh
		// that much more room, so a swaying top isn't cut off at the screen's edge or lost from shadows.
		// Unused without a shader that has vertex().
		float CullMargin = 1.0f;

		uint8_t GetUVMap(MaterialTexture texture) const { return UVMaps[static_cast<size_t>(texture)]; }
		bool operator==(const MaterialProperties&) const = default;
	};

	// A PBR material: parameters plus optional texture maps.
	// GPU resources are created lazily and refreshed automatically after edits.
	class Material
	{
	public:
		explicit Material(std::string name = "Material");

		// The most room a material's Cull Margin can give (meters).
		static constexpr float MaxCullMargin = 1000.0f;

		const std::string& GetName() const { return m_Name; }
		void SetName(const std::string& name) { m_Name = name; }

		const MaterialProperties& GetProperties() const { return m_Properties; }
		// Returns mutable properties and schedules a GPU upload.
		MaterialProperties& EditProperties() { m_Dirty = true; return m_Properties; }
		void SetProperties(const MaterialProperties& properties) { m_Properties = properties; m_Dirty = true; }

		const Ref<Texture2D>& GetAlbedoMap() const { return m_AlbedoMap; }
		const Ref<Texture2D>& GetNormalMap() const { return m_NormalMap; }
		const Ref<Texture2D>& GetMetallicRoughnessMap() const { return m_MetallicRoughnessMap; }
		const Ref<Texture2D>& GetOcclusionMap() const { return m_OcclusionMap; }
		const Ref<Texture2D>& GetEmissiveMap() const { return m_EmissiveMap; }
		// Grayscale maps, as downloaded PBR texture sets ship them; they multiply Roughness / Metallic
		// (and the packed metallic-roughness map, when both are set).
		const Ref<Texture2D>& GetRoughnessMap() const { return m_RoughnessMap; }
		const Ref<Texture2D>& GetMetallicMap() const { return m_MetallicMap; }

		void SetAlbedoMap(Ref<Texture2D> texture) { m_AlbedoMap = std::move(texture); m_BindingSetDirty = true; m_Dirty = true; }
		void SetNormalMap(Ref<Texture2D> texture) { m_NormalMap = std::move(texture); m_BindingSetDirty = true; m_Dirty = true; }
		void SetMetallicRoughnessMap(Ref<Texture2D> texture) { m_MetallicRoughnessMap = std::move(texture); m_BindingSetDirty = true; m_Dirty = true; }
		void SetOcclusionMap(Ref<Texture2D> texture) { m_OcclusionMap = std::move(texture); m_BindingSetDirty = true; m_Dirty = true; }
		void SetEmissiveMap(Ref<Texture2D> texture) { m_EmissiveMap = std::move(texture); m_BindingSetDirty = true; m_Dirty = true; }
		void SetRoughnessMap(Ref<Texture2D> texture) { m_RoughnessMap = std::move(texture); m_BindingSetDirty = true; m_Dirty = true; }
		void SetMetallicMap(Ref<Texture2D> texture) { m_MetallicMap = std::move(texture); m_BindingSetDirty = true; m_Dirty = true; }

		// Texture asset paths (project-relative) used for serialization.
		std::string AlbedoMapPath, NormalMapPath, MetallicRoughnessMapPath, OcclusionMapPath, EmissiveMapPath, RoughnessMapPath, MetallicMapPath;

		// A custom shader (.bshader) that changes the surface; null for the material as it is. One that
		// isn't ready (it didn't compile) draws the material as it is too.
		const Ref<CustomShader>& GetShader() const { return m_Shader; }
		void SetShader(Ref<CustomShader> shader) { m_Shader = std::move(shader); m_BindingSetDirty = true; m_SettingsDirty = true; }
		bool HasReadyShader() const { return m_Shader && m_Shader->IsReady(); }
		std::string ShaderPath;		// Its asset path, for saving; kept when the file can't be loaded

		// The shader's settings this material sets, by name: numbers in x to w (bool and int as 0 and 1,
		// whole numbers), and textures with their asset paths. A setting it doesn't set reads its default.
		// Values are kept for names the shader doesn't have (yet), so a file edited back keeps them.
		const std::map<std::string, glm::vec4>& GetShaderValues() const { return m_ShaderValues; }
		void SetShaderValue(const std::string& name, const glm::vec4& value) { m_ShaderValues[name] = value; m_SettingsDirty = true; }
		void ClearShaderValue(const std::string& name) { m_ShaderValues.erase(name); m_SettingsDirty = true; }
		// What a setting reads: this material's value, else the shader's default; nothing for a name the
		// shader hasn't got.
		std::optional<glm::vec4> GetShaderValue(const std::string& name) const;

		struct ShaderTexture
		{
			std::string Path;
			Ref<Texture2D> Texture;
		};
		const std::map<std::string, ShaderTexture>& GetShaderTextures() const { return m_ShaderTextures; }
		void SetShaderTexture(const std::string& name, std::string path, Ref<Texture2D> texture);
		void ClearShaderTexture(const std::string& name);

		// Uploads changed parameters and returns the binding set for set 1 of the mesh passes.
		nvrhi::IBindingSet* Prepare(nvrhi::ICommandList* commandList);

		Ref<Material> Clone() const;
		// Makes this material the same as 'source' but for its albedo color: a per-entity tint of a shared
		// material that keeps up with edits to it. Schedules a GPU upload only when something changed.
		void MatchExceptAlbedo(const Material& source, const glm::vec4& albedo);
	private:
		std::string m_Name;
		MaterialProperties m_Properties;
		Ref<Texture2D> m_AlbedoMap, m_NormalMap, m_MetallicRoughnessMap, m_OcclusionMap, m_EmissiveMap, m_RoughnessMap, m_MetallicMap;

		Ref<CustomShader> m_Shader;
		std::map<std::string, glm::vec4> m_ShaderValues;
		std::map<std::string, ShaderTexture> m_ShaderTextures;

		nvrhi::BufferHandle m_ConstantBuffer;
		nvrhi::BufferHandle m_SettingsBuffer;	// The custom shader's settings, made when it has some
		nvrhi::BindingSetHandle m_BindingSet;
		uint64_t m_BoundShaderID = 0;			// The custom shader the binding set was made for (0 for none)
		bool m_Dirty = true;
		bool m_BindingSetDirty = true;
		bool m_SettingsDirty = true;
		nvrhi::ISampler* m_BoundSampler = nullptr;	// The sampler m_BindingSet has, to rebuild it when Filter or a wrap changes
	};

}
