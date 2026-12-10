#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Renderer/Material.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Serialization/JsonUtils.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cstring>
#include <vector>

using namespace Bellows;

namespace {

	// A binary glTF (.glb): the JSON chunk, then the BIN chunk, each padded to 4 bytes.
	std::vector<uint8_t> MakeGLB(const Json& document, std::vector<uint8_t> bin)
	{
		std::string json = document.dump();
		while (json.size() % 4 != 0)
			json.push_back(' ');
		while (bin.size() % 4 != 0)
			bin.push_back(0);
		std::vector<uint8_t> glb;
		auto put32 = [&](uint32_t value) { for (int i = 0; i < 4; i++) glb.push_back(static_cast<uint8_t>(value >> (8 * i))); };
		put32(0x46546C67);	// "glTF"
		put32(2);
		put32(static_cast<uint32_t>(12 + 8 + json.size() + 8 + bin.size()));
		put32(static_cast<uint32_t>(json.size()));
		put32(0x4E4F534A);	// "JSON"
		glb.insert(glb.end(), json.begin(), json.end());
		put32(static_cast<uint32_t>(bin.size()));
		put32(0x004E4942);	// "BIN"
		glb.insert(glb.end(), bin.begin(), bin.end());
		return glb;
	}

	// Builds a glTF's buffer, buffer views and accessors as data is added.
	struct GLTFBuffer
	{
		std::vector<uint8_t> Bin;
		Json BufferViews = Json::array();
		Json Accessors = Json::array();

		int AddFloats(const std::vector<float>& values, int components, const char* type)
		{
			const size_t offset = Bin.size();
			Bin.resize(offset + values.size() * sizeof(float));
			std::memcpy(Bin.data() + offset, values.data(), values.size() * sizeof(float));
			BufferViews.push_back({ { "buffer", 0 }, { "byteOffset", offset }, { "byteLength", values.size() * sizeof(float) } });
			Json accessor = { { "bufferView", BufferViews.size() - 1 }, { "componentType", 5126 }, { "count", values.size() / components }, { "type", type } };
			if (std::strcmp(type, "VEC3") == 0)
			{
				glm::vec3 low(std::numeric_limits<float>::max()), high(-std::numeric_limits<float>::max());
				for (size_t i = 0; i < values.size(); i += 3)
				{
					low = glm::min(low, glm::vec3(values[i], values[i + 1], values[i + 2]));
					high = glm::max(high, glm::vec3(values[i], values[i + 1], values[i + 2]));
				}
				accessor["min"] = { low.x, low.y, low.z };
				accessor["max"] = { high.x, high.y, high.z };
			}
			Accessors.push_back(accessor);
			return static_cast<int>(Accessors.size() - 1);
		}
	};

	// What TEXCOORD_<map> holds at vertex 'vertex' of the first triangle in the multi-map model below.
	glm::vec2 TriangleUV(int map, int vertex)
	{
		const glm::vec2 corners[3] = { { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 0.0f, 1.0f } };
		if (map == 0)
			return corners[vertex];
		if (map == 2)	// The normal map's: turned a quarter, so its tangents run along +Z, not +X
			return glm::vec2(corners[vertex].y, corners[vertex].x);
		return glm::vec2(static_cast<float>(map), 0.1f * static_cast<float>(vertex));
	}

	// A model of two triangles on the ground. The first has ten UV maps (TEXCOORD_0 to TEXCOORD_9) and a
	// material with its textures on maps 1, 2, 3 (through KHR_texture_transform), 7 and 9; the second has
	// two maps and no material.
	std::filesystem::path WriteMultiMapModel(const std::filesystem::path& folder)
	{
		GLTFBuffer buffer;
		const std::vector<float> positions = { 0, 0, 0, 1, 0, 0, 0, 0, 1 };
		const std::vector<float> normals = { 0, 1, 0, 0, 1, 0, 0, 1, 0 };
		Json first = { { "POSITION", buffer.AddFloats(positions, 3, "VEC3") }, { "NORMAL", buffer.AddFloats(normals, 3, "VEC3") } };
		for (int map = 0; map < 10; map++)
		{
			std::vector<float> uvs;
			for (int vertex = 0; vertex < 3; vertex++)
			{
				uvs.push_back(TriangleUV(map, vertex).x);
				uvs.push_back(TriangleUV(map, vertex).y);
			}
			first["TEXCOORD_" + std::to_string(map)] = buffer.AddFloats(uvs, 2, "VEC2");
		}
		const std::vector<float> secondPositions = { 2, 0, 0, 3, 0, 0, 2, 0, 1 };
		const Json second = { { "POSITION", buffer.AddFloats(secondPositions, 3, "VEC3") }, { "NORMAL", buffer.AddFloats(normals, 3, "VEC3") },
			{ "TEXCOORD_0", buffer.AddFloats({ 0.5f, 0.5f, 0.6f, 0.5f, 0.5f, 0.6f }, 2, "VEC2") },
			{ "TEXCOORD_1", buffer.AddFloats({ 5.0f, 5.0f, 6.0f, 5.0f, 5.0f, 6.0f }, 2, "VEC2") } };

		const Json document = {
			{ "asset", { { "version", "2.0" } } },
			{ "extensionsUsed", { "KHR_texture_transform" } },
			{ "scene", 0 },
			{ "scenes", { { { "nodes", { 0, 1 } } } } },
			{ "nodes", { { { "name", "Ten" }, { "mesh", 0 } }, { { "name", "Two" }, { "mesh", 1 } } } },
			{ "meshes", {
				{ { "primitives", { { { "attributes", first }, { "material", 0 } } } } },
				{ { "primitives", { { { "attributes", second } } } } } } },
			{ "textures", { Json::object() } },
			{ "materials", { {
				{ "name", "Layered" },
				{ "pbrMetallicRoughness", { { "baseColorTexture", { { "index", 0 }, { "texCoord", 1 } } },
					{ "metallicRoughnessTexture", { { "index", 0 }, { "texCoord", 9 } } } } },
				{ "normalTexture", { { "index", 0 }, { "texCoord", 2 } } },
				{ "occlusionTexture", { { "index", 0 }, { "texCoord", 7 } } },
				{ "emissiveTexture", { { "index", 0 }, { "texCoord", 0 },
					{ "extensions", { { "KHR_texture_transform", { { "texCoord", 3 } } } } } } } } } },
			{ "buffers", { { { "byteLength", buffer.Bin.size() } } } },
			{ "bufferViews", buffer.BufferViews },
			{ "accessors", buffer.Accessors } };
		const std::vector<uint8_t> glb = MakeGLB(document, buffer.Bin);
		const std::filesystem::path path = folder / "MultiMap.glb";
		REQUIRE(FileSystem::WriteBinaryFile(path, glb.data(), glb.size()));
		return path;
	}

}

TEST_CASE("A model's UV maps all import, up to eight, and each texture reads the map its file names")
{
	const std::filesystem::path folder = BellowsTests::GetTestOutputDirectory() / "UVMapsImport";
	REQUIRE(FileSystem::CreateDirectories(folder));
	const Ref<Mesh> mesh = MeshImporter::ImportGLTF(WriteMultiMapModel(folder));
	REQUIRE(mesh);
	REQUIRE(mesh->GetSubmeshes().size() == 2);
	REQUIRE(mesh->GetVertices().size() == 6);

	// Eight maps: TEXCOORD_0 in the vertices, 1 to 7 beside them; 8 and 9 are past what Bellows reads.
	REQUIRE(mesh->GetUVMapCount() == Mesh::MaxUVMaps);
	const std::vector<glm::vec2>& extra = mesh->GetExtraUVMaps();
	REQUIRE(extra.size() == 6 * (Mesh::MaxUVMaps - 1));
	auto extraMap = [&](size_t vertex, uint32_t map) { return extra[vertex * (Mesh::MaxUVMaps - 1) + map - 1]; };
	for (int vertex = 0; vertex < 3; vertex++)
	{
		INFO("vertex ", vertex);
		CHECK(mesh->GetVertices()[vertex].TexCoord == TriangleUV(0, vertex));
		for (uint32_t map = 1; map < Mesh::MaxUVMaps; map++)
			CHECK(extraMap(vertex, map) == TriangleUV(static_cast<int>(map), vertex));
	}

	// The second triangle has two maps: its second is read, and the maps it lacks repeat its first.
	const uint32_t base = mesh->GetSubmeshes()[1].BaseVertex;
	CHECK(base == 3);
	CHECK(mesh->GetVertices()[base].TexCoord == glm::vec2(0.5f, 0.5f));
	CHECK(extraMap(base, 1) == glm::vec2(5.0f, 5.0f));
	CHECK(extraMap(base + 1, 1) == glm::vec2(6.0f, 5.0f));
	for (uint32_t map = 2; map < Mesh::MaxUVMaps; map++)
		CHECK(extraMap(base + 2, map) == glm::vec2(0.5f, 0.6f));

	// Each texture is on the map the file gives it; one past the last map Bellows reads falls back to 0.
	const MaterialProperties& properties = mesh->GetMaterials()[mesh->GetSubmeshes()[0].MaterialIndex]->GetProperties();
	CHECK(properties.GetUVMap(MaterialTexture::Albedo) == 1);
	CHECK(properties.GetUVMap(MaterialTexture::Normal) == 2);
	CHECK(properties.GetUVMap(MaterialTexture::Emissive) == 3);		// KHR_texture_transform's texCoord wins
	CHECK(properties.GetUVMap(MaterialTexture::Occlusion) == 7);
	CHECK(properties.GetUVMap(MaterialTexture::MetallicRoughness) == 0);	// TEXCOORD_9

	// With no tangents in the file, they follow the normal map's UV map (2, whose U runs along +Z).
	const glm::vec4 tangent = mesh->GetVertices()[0].Tangent;
	CHECK(std::abs(tangent.z) == doctest::Approx(1.0f));
	CHECK(std::abs(tangent.x) == doctest::Approx(0.0f).epsilon(1e-4));
}

TEST_CASE("A model with one UV map keeps its vertices as they were, with no maps beside them")
{
	const std::vector<Vertex> vertices(3);
	const Ref<Mesh> mesh = CreateRef<Mesh>("One", vertices, std::vector<uint32_t> { 0, 1, 2 }, std::vector<Submesh> {}, std::vector<Ref<Material>> {});
	CHECK(mesh->GetUVMapCount() == 1);
	CHECK(mesh->GetExtraUVMaps().empty());

	// A list of the wrong size, or a count out of range, leaves the mesh with its first map only.
	mesh->SetUVMaps(3, std::vector<glm::vec2>(5));
	CHECK(mesh->GetUVMapCount() == 1);
	mesh->SetUVMaps(0, {});
	CHECK(mesh->GetUVMapCount() == 1);
	mesh->SetUVMaps(3, std::vector<glm::vec2>(6, glm::vec2(2.0f)));
	CHECK(mesh->GetUVMapCount() == 3);
	CHECK(mesh->GetExtraUVMaps().size() == 6);
	mesh->SetUVMaps(20, std::vector<glm::vec2>(3 * (Mesh::MaxUVMaps - 1)));
	CHECK(mesh->GetUVMapCount() == Mesh::MaxUVMaps);
}

TEST_CASE("Materials save and load the UV map of each texture; older files read map 0")
{
	const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "MaterialUVMaps";
	AssetManager::SetAssetDirectory(assets);
	Ref<Material> material = CreateRef<Material>("Layered");
	material->EditProperties().UVMaps[static_cast<size_t>(MaterialTexture::Albedo)] = 1;
	material->EditProperties().UVMaps[static_cast<size_t>(MaterialTexture::Occlusion)] = 7;
	material->EditProperties().UVMaps[static_cast<size_t>(MaterialTexture::Metallic)] = 3;
	REQUIRE(AssetManager::SaveMaterial(material, "Materials/Layered.bmat"));
	const std::optional<std::string> text = FileSystem::ReadTextFile(assets / "Materials" / "Layered.bmat");
	REQUIRE(text);
	CHECK(text->find("\"Occlusion\": 7") != std::string::npos);
	CHECK(text->find("\"Normal\"") == std::string::npos);		// Textures on map 0 aren't written
	Ref<Material> loaded = AssetManager::LoadMaterialFile(assets / "Materials" / "Layered.bmat");
	REQUIRE(loaded);
	CHECK(loaded->GetProperties().UVMaps == material->GetProperties().UVMaps);

	// Older files, a map past the last and a value of the wrong kind.
	REQUIRE(FileSystem::WriteTextFile(assets / "Materials" / "Old.bmat", R"({ "Name": "Old" })"));
	Ref<Material> old = AssetManager::LoadMaterialFile(assets / "Materials" / "Old.bmat");
	REQUIRE(old);
	CHECK(old->GetProperties().UVMaps == std::array<uint8_t, c_MaterialTextureCount> {});
	REQUIRE(FileSystem::WriteTextFile(assets / "Materials" / "Odd.bmat", R"({ "Name": "Odd", "UVMaps": { "Albedo": 12, "Normal": "two", "Emissive": -3, "Roughness": 2 } })"));
	Ref<Material> odd = AssetManager::LoadMaterialFile(assets / "Materials" / "Odd.bmat");
	REQUIRE(odd);
	CHECK(odd->GetProperties().GetUVMap(MaterialTexture::Albedo) == Mesh::MaxUVMaps - 1);
	CHECK(odd->GetProperties().GetUVMap(MaterialTexture::Normal) == 0);
	CHECK(odd->GetProperties().GetUVMap(MaterialTexture::Emissive) == 0);
	CHECK(odd->GetProperties().GetUVMap(MaterialTexture::Roughness) == 2);

	for (size_t texture = 0; texture < c_MaterialTextureCount; texture++)
		CHECK(std::string(MaterialTextureToString(static_cast<MaterialTexture>(texture))).size() > 0);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("[gpu] A texture reads the UV map it's set to, on every part of a mesh, and alpha masks follow it")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	// Two squares on the ground, left and right, as two parts (the right one's vertices start at 4). Every
	// vertex's first map points at the texture's red pixel; map 3 points the left square at green and the
	// right at blue; the other maps at red.
	std::vector<Vertex> vertices;
	std::vector<glm::vec2> extra;
	constexpr uint32_t mapCount = 5;
	const glm::vec2 red(1.0f / 8.0f, 0.5f), green(3.0f / 8.0f, 0.5f), blue(5.0f / 8.0f, 0.5f);
	for (int square = 0; square < 2; square++)
	{
		const float left = square == 0 ? -1.05f : 0.05f;
		for (const glm::vec2 corner : { glm::vec2(0, 0), glm::vec2(1, 0), glm::vec2(1, 1), glm::vec2(0, 1) })
		{
			Vertex vertex;
			vertex.Position = glm::vec3(left + corner.x, 0.0f, -0.5f + corner.y);
			vertex.Normal = glm::vec3(0.0f, 1.0f, 0.0f);
			vertex.Tangent = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
			vertex.TexCoord = red;
			vertices.push_back(vertex);
			for (uint32_t map = 1; map < mapCount; map++)
				extra.push_back(map == 3 ? (square == 0 ? green : blue) : red);
		}
	}
	const std::vector<uint32_t> indices = { 0, 3, 2, 0, 2, 1, 0, 3, 2, 0, 2, 1 };
	std::vector<Submesh> submeshes(2);
	submeshes[0].IndexCount = submeshes[1].IndexCount = 6;
	submeshes[0].VertexCount = submeshes[1].VertexCount = 4;
	submeshes[1].BaseVertex = 4;
	submeshes[1].BaseIndex = 6;
	const Ref<Mesh> mesh = CreateRef<Mesh>("Squares", vertices, indices, submeshes, std::vector<Ref<Material>> {});
	mesh->SetUVMaps(mapCount, extra);
	const Ref<Mesh> oneMap = CreateRef<Mesh>("OneMap", vertices, indices, submeshes, std::vector<Ref<Material>> {});

	// Four pixels: red, green, blue, and a fourth with no alpha (for the mask). Red, green and blue
	// are opaque.
	const uint8_t pixels[16] = { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 0 };
	const Ref<Texture2D> texture = Texture2D::CreateFromRGBA8(4, 1, pixels, TextureColorSpace::SRGB, "UVMapColors");
	REQUIRE(texture);

	auto render = [&](const Ref<Mesh>& drawn, const Ref<Material>& material, const char* name)
	{
		SceneRenderer renderer;
		renderer.SetViewportSize(160, 90);
		RenderCamera camera;
		camera.Position = glm::vec3(0.0f, 3.0f, 0.001f);
		camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
		camera.Projection = Math::PerspectiveProjection(glm::radians(50.0f), 160.0f / 90.0f, 0.1f, 100.0f);
		for (int frame = 0; frame < 2; frame++)
		{
			renderer.BeginScene(camera);
			DirectionalLightData sun;
			sun.Direction = glm::normalize(glm::vec3(-0.3f, -1.0f, -0.6f));
			renderer.SubmitDirectionalLight(sun);
			renderer.SubmitMesh(drawn, glm::mat4(1.0f), 1, material);
			renderer.EndScene();
		}
		Image image = Renderer::ReadbackTexture(renderer.GetFinalImage());
		REQUIRE(image.SavePNG(BellowsTests::GetTestOutputDirectory() / (std::string("UVMaps_") + name + ".png")));
		return std::make_pair(image.GetAverageColor(55, 40, 10, 10), image.GetAverageColor(90, 40, 10, 10));
	};
	// The tonemapper bends pure colors a little (green comes out about (0.21, 0.75, 0.11)).
	auto isColor = [](const glm::vec4& color, int channel)
	{
		return color[channel] > 0.5f && color[(channel + 1) % 3] < 0.3f && color[(channel + 2) % 3] < 0.3f;
	};

	Ref<Material> material = CreateRef<Material>("Layered");
	material->SetAlbedoMap(texture);
	material->EditProperties().Unlit = true;
	material->EditProperties().Filter = TextureFilter::Nearest;
	material->EditProperties().UVMaps[static_cast<size_t>(MaterialTexture::Albedo)] = 3;
	material->SetProperties(material->GetProperties());

	// Map 3: green on the left part, blue on the right.
	auto [left, right] = render(mesh, material, "Map3");
	CHECK(isColor(left, 1));
	CHECK(isColor(right, 2));
	// Map 0, and a map the mesh doesn't have (7): the first map, red.
	material->EditProperties().UVMaps[static_cast<size_t>(MaterialTexture::Albedo)] = 0;
	material->SetProperties(material->GetProperties());
	std::tie(left, right) = render(mesh, material, "Map0");
	CHECK(isColor(left, 0));
	CHECK(isColor(right, 0));
	material->EditProperties().UVMaps[static_cast<size_t>(MaterialTexture::Albedo)] = 7;
	material->SetProperties(material->GetProperties());
	std::tie(left, right) = render(mesh, material, "Map7");
	CHECK(isColor(left, 0));
	CHECK(isColor(right, 0));
	// A mesh with one map: every map reads it.
	material->EditProperties().UVMaps[static_cast<size_t>(MaterialTexture::Albedo)] = 3;
	material->SetProperties(material->GetProperties());
	std::tie(left, right) = render(oneMap, material, "OneMap");
	CHECK(isColor(left, 0));
	CHECK(isColor(right, 0));

	// An alpha mask reads the albedo's map too, in the depth prepass: the first map on the clear pixel
	// cuts the squares away, map 3 keeps them.
	Ref<Material> masked = material->Clone();
	masked->EditProperties().Mode = AlphaMode::Mask;
	masked->EditProperties().AlphaCutoff = 0.5f;
	masked->SetProperties(masked->GetProperties());
	std::tie(left, right) = render(mesh, masked, "Mask3");
	CHECK(isColor(left, 1));
	CHECK(isColor(right, 2));
	std::vector<glm::vec2> clear(extra.size(), glm::vec2(7.0f / 8.0f, 0.5f));
	const Ref<Mesh> clearMesh = CreateRef<Mesh>("Clear", vertices, indices, submeshes, std::vector<Ref<Material>> {});
	clearMesh->SetUVMaps(mapCount, clear);
	std::tie(left, right) = render(clearMesh, masked, "MaskClear");
	CHECK_FALSE(isColor(left, 1));
	CHECK_FALSE(isColor(right, 2));
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}
