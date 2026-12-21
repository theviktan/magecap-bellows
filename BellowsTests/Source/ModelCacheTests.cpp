#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/ImportCache.h"
#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Asset/ModelCache.h"
#include "Bellows/Asset/RuntimeMeshes.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/Log.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Renderer/Environment.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <thread>

using namespace Bellows;

namespace {

	// Every test model. Without the GPU the house's textures aren't made, but they're still imported.
	const char* const c_Models[] = { "FoundryCharacter.glb", "FoundryMovingParts.glb", "FoundryStarterHouse.glb", "SkinnedColumn.glb",
		"SkinnedImportCases.glb", "SkinnedLeg.glb", "SkinnedLegShort.glb", "TwoMaterials.glb" };

	std::filesystem::path GetModel(const char* name)
	{
		return BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / name;
	}

	// A new, empty import cache for one test, turned off again when it ends.
	struct CacheFolder
	{
		std::filesystem::path Path;

		explicit CacheFolder(const char* name)
		{
			Path = BellowsTests::GetTestOutputDirectory() / name;
			std::filesystem::remove_all(Path);
			std::filesystem::create_directories(Path);
			ImportCache::SetDirectory(Path);
		}
		~CacheFolder()
		{
			ImportCache::SetDirectory({});
		}

		std::vector<std::filesystem::path> GetFiles(const char* extension) const
		{
			std::vector<std::filesystem::path> files;
			for (const auto& entry : std::filesystem::recursive_directory_iterator(Path))
			{
				if (entry.is_regular_file() && entry.path().extension() == extension)
					files.push_back(entry.path());
			}
			std::sort(files.begin(), files.end());
			return files;
		}
	};

	Ref<Mesh> ImportWithoutCache(const std::filesystem::path& file, const MeshImportSettings& settings = {})
	{
		const std::filesystem::path previous = ImportCache::GetDirectory();
		ImportCache::SetDirectory({});
		Ref<Mesh> mesh = MeshImporter::ImportGLTF(file, settings);
		ImportCache::SetDirectory(previous);
		return mesh;
	}

	template<typename T>
	bool SameBytes(const std::vector<T>& a, const std::vector<T>& b)
	{
		return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0);
	}

	// Everything the importer makes is the same in both meshes (textures by which slots have one).
	void CheckSameMesh(const Mesh& expected, const Mesh& actual)
	{
		CHECK(actual.GetName() == expected.GetName());
		CHECK(SameBytes(actual.GetVertices(), expected.GetVertices()));
		CHECK(actual.GetIndices() == expected.GetIndices());
		CHECK(actual.GetUVMapCount() == expected.GetUVMapCount());
		CHECK(SameBytes(actual.GetExtraUVMaps(), expected.GetExtraUVMaps()));
		CHECK(SameBytes(actual.GetColors(), expected.GetColors()));
		CHECK(actual.GetBoundingBox().Min == expected.GetBoundingBox().Min);
		CHECK(actual.GetBoundingBox().Max == expected.GetBoundingBox().Max);

		REQUIRE(actual.GetSubmeshes().size() == expected.GetSubmeshes().size());
		for (size_t i = 0; i < expected.GetSubmeshes().size(); i++)
		{
			const Submesh& a = actual.GetSubmeshes()[i];
			const Submesh& e = expected.GetSubmeshes()[i];
			CHECK(a.BaseVertex == e.BaseVertex);
			CHECK(a.BaseIndex == e.BaseIndex);
			CHECK(a.IndexCount == e.IndexCount);
			CHECK(a.VertexCount == e.VertexCount);
			CHECK(a.MaterialIndex == e.MaterialIndex);
			CHECK(a.Transform == e.Transform);
			CHECK(a.BoundingBox.Min == e.BoundingBox.Min);
			CHECK(a.BoundingBox.Max == e.BoundingBox.Max);
			CHECK(a.Name == e.Name);
			CHECK(a.Skinned == e.Skinned);
			CHECK(SameBytes(a.Lods, e.Lods));
		}

		REQUIRE(actual.GetMaterials().size() == expected.GetMaterials().size());
		for (size_t i = 0; i < expected.GetMaterials().size(); i++)
		{
			const Material& a = *actual.GetMaterials()[i];
			const Material& e = *expected.GetMaterials()[i];
			CHECK(a.GetName() == e.GetName());
			CHECK(a.GetProperties() == e.GetProperties());
			CHECK(static_cast<bool>(a.GetAlbedoMap()) == static_cast<bool>(e.GetAlbedoMap()));
			CHECK(static_cast<bool>(a.GetNormalMap()) == static_cast<bool>(e.GetNormalMap()));
			CHECK(static_cast<bool>(a.GetMetallicRoughnessMap()) == static_cast<bool>(e.GetMetallicRoughnessMap()));
			CHECK(static_cast<bool>(a.GetOcclusionMap()) == static_cast<bool>(e.GetOcclusionMap()));
			CHECK(static_cast<bool>(a.GetEmissiveMap()) == static_cast<bool>(e.GetEmissiveMap()));
		}

		REQUIRE(static_cast<bool>(actual.GetSkin()) == static_cast<bool>(expected.GetSkin()));
		if (!expected.GetSkin())
			return;
		const MeshSkin& a = *actual.GetSkin();
		const MeshSkin& e = *expected.GetSkin();
		REQUIRE(a.Rig->GetJointCount() == e.Rig->GetJointCount());
		for (size_t j = 0; j < e.Rig->GetJointCount(); j++)
		{
			const Joint& aj = a.Rig->GetJoints()[j];
			const Joint& ej = e.Rig->GetJoints()[j];
			CHECK(aj.Name == ej.Name);
			CHECK(aj.Parent == ej.Parent);
			CHECK(std::memcmp(&aj.Rest, &ej.Rest, sizeof(JointPose)) == 0);
			CHECK(aj.InverseBind == ej.InverseBind);
			CHECK(aj.ParentTransform == ej.ParentTransform);
		}
		CHECK(SameBytes(a.Vertices, e.Vertices));
		CHECK(a.RestSkinMatrices == e.RestSkinMatrices);
		REQUIRE(a.Clips.size() == e.Clips.size());
		for (size_t c = 0; c < e.Clips.size(); c++)
		{
			const AnimationClip& ac = *a.Clips[c];
			const AnimationClip& ec = *e.Clips[c];
			CHECK(ac.GetName() == ec.GetName());
			CHECK(ac.GetDuration() == ec.GetDuration());
			CHECK(ac.GetLoop() == ec.GetLoop());
			CHECK(ac.GetEvents() == ec.GetEvents());
			REQUIRE(ac.GetTracks().size() == ec.GetTracks().size());
			for (size_t t = 0; t < ec.GetTracks().size(); t++)
			{
				const AnimationTrack& at = ac.GetTracks()[t];
				const AnimationTrack& et = ec.GetTracks()[t];
				CHECK(at.Joint == et.Joint);
				CHECK(at.Path == et.Path);
				CHECK(at.Interpolation == et.Interpolation);
				CHECK(at.Times == et.Times);
				CHECK(SameBytes(at.Values, et.Values));
			}
		}
	}

	std::vector<std::string> Texts(const std::vector<LogMessage>& messages, LogLevel level)
	{
		std::vector<std::string> texts;
		for (const LogMessage& message : messages)
		{
			if (message.Level == level)
				texts.push_back(message.Text);
		}
		return texts;
	}

	std::vector<uint8_t> ReadAll(const std::filesystem::path& file)
	{
		const Buffer bytes = FileSystem::ReadBinaryFile(file);
		REQUIRE(bytes);
		return std::vector<uint8_t>(bytes.Data(), bytes.Data() + bytes.Size());
	}

}

TEST_CASE("Models load from the import cache exactly as they import")
{
	CacheFolder cache("ModelCacheSame");
	for (const char* name : c_Models)
	{
		INFO(name);
		const Ref<Mesh> expected = ImportWithoutCache(GetModel(name));
		REQUIRE(expected);
		const Ref<Mesh> first = MeshImporter::ImportGLTF(GetModel(name));
		REQUIRE(first);
		CheckSameMesh(*expected, *first);
		const Ref<Mesh> cached = MeshImporter::ImportGLTF(GetModel(name));
		REQUIRE(cached);
		CheckSameMesh(*expected, *cached);
	}
	// One cached copy per model.
	CHECK(cache.GetFiles(".bmodel").size() == std::size(c_Models));
}

TEST_CASE("A model's point colors import, and load from the import cache the same")
{
	// A model with COLOR_0 on its points, written by a script mesh's save.
	const std::filesystem::path file = BellowsTests::GetTestOutputDirectory() / "PointColors" / "Colored.glb";
	std::filesystem::remove_all(file.parent_path());
	RuntimeMesh triangle("Colored");
	const std::vector<glm::vec4> colors = { { 1.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 1.0f, 0.0f, 0.5f }, { 0.0f, 0.0f, 1.0f, 1.0f } };
	REQUIRE(triangle.Set({ { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f } }, { 0, 1, 2 }, {}, {}, colors).empty());
	REQUIRE(triangle.SaveGLB(file).empty());

	const Ref<Mesh> expected = ImportWithoutCache(file);
	REQUIRE(expected);
	CHECK(expected->GetColors() == colors);
	CacheFolder cache("ModelCachePointColors");
	const Ref<Mesh> first = MeshImporter::ImportGLTF(file);
	REQUIRE(first);
	CheckSameMesh(*expected, *first);
	const Ref<Mesh> cached = MeshImporter::ImportGLTF(file);
	REQUIRE(cached);
	CheckSameMesh(*expected, *cached);
	CHECK(cache.GetFiles(".bmodel").size() == 1);

	// Models without point colors have none, not white ones.
	const Ref<Mesh> plain = ImportWithoutCache(GetModel("TwoMaterials.glb"));
	REQUIRE(plain);
	CHECK(plain->GetColors().empty());
}

TEST_CASE("A model loads from its cached copy, and says what its import said")
{
	CacheFolder cache("ModelCacheHit");
	const std::filesystem::path model = GetModel("SkinnedImportCases.glb");
	uint64_t before = Log::GetLatestSequence();
	const Ref<Mesh> imported = MeshImporter::ImportGLTF(model);
	const std::vector<LogMessage> importMessages = Log::GetMessagesSince(before);
	REQUIRE(imported);
	const std::vector<std::filesystem::path> files = cache.GetFiles(".bmodel");
	REQUIRE(files.size() == 1);

	// The same warnings, word for word, when it loads from the cache.
	before = Log::GetLatestSequence();
	REQUIRE(MeshImporter::ImportGLTF(model));
	const std::vector<LogMessage> cachedMessages = Log::GetMessagesSince(before);
	const std::vector<std::string> warnings = Texts(importMessages, LogLevel::Warn);
	CHECK(warnings.size() >= 2);
	CHECK(Texts(cachedMessages, LogLevel::Warn) == warnings);

	// It's the cached copy that loads: one with a message of its own says it.
	ModelCache::Record record;
	record.Messages.push_back({ LogLevel::Warn, "Read from the cached copy" });
	const std::vector<uint8_t> marked = ModelCache::Save(*imported, record);
	REQUIRE(FileSystem::WriteBinaryFile(files[0], marked.data(), marked.size()));
	before = Log::GetLatestSequence();
	REQUIRE(MeshImporter::ImportGLTF(model));
	CHECK(Texts(Log::GetMessagesSince(before), LogLevel::Warn) == std::vector<std::string> { "Read from the cached copy" });

	// A damaged copy is imported again, with a warning, and replaced.
	REQUIRE(FileSystem::WriteTextFile(files[0], "not a model"));
	before = Log::GetLatestSequence();
	const Ref<Mesh> again = MeshImporter::ImportGLTF(model);
	REQUIRE(again);
	CheckSameMesh(*imported, *again);
	const std::vector<std::string> repairedWarnings = Texts(Log::GetMessagesSince(before), LogLevel::Warn);
	CHECK(std::count_if(repairedWarnings.begin(), repairedWarnings.end(),
		[](const std::string& text) { return text.find("isn't an imported model, so it's imported again") != std::string::npos; }) == 1);
	std::string reason;
	const std::vector<uint8_t> rewritten = ReadAll(files[0]);
	CHECK(ModelCache::Load(rewritten, reason));
}

TEST_CASE("A model's cached copy follows its file and its turn, and its clip events come from its settings")
{
	CacheFolder cache("ModelCacheKeys");
	const std::filesystem::path folder = BellowsTests::GetTestOutputDirectory() / "ModelCacheKeysModel";
	std::filesystem::remove_all(folder);
	std::filesystem::create_directories(folder);
	const std::filesystem::path model = folder / "Column.glb";
	std::filesystem::copy_file(GetModel("SkinnedColumn.glb"), model);

	REQUIRE(MeshImporter::ImportGLTF(model));
	CHECK(cache.GetFiles(".bmodel").size() == 1);

	// Clip events don't change the import: the same cached copy, with the events on its clips.
	MeshImportSettings settings;
	const Ref<Mesh> plain = ImportWithoutCache(model);
	REQUIRE(plain);
	REQUIRE(plain->GetSkin());
	const std::string clip = plain->GetSkin()->Clips[0]->GetName();
	settings.Clips[clip].Events = { { 0.25f, "Step" } };
	const Ref<Mesh> withEvents = MeshImporter::ImportGLTF(model, settings);
	REQUIRE(withEvents);
	CHECK(cache.GetFiles(".bmodel").size() == 1);
	REQUIRE(withEvents->GetSkin()->FindClip(clip));
	CHECK(withEvents->GetSkin()->FindClip(clip)->GetEvents() == settings.Clips[clip].Events);
	CheckSameMesh(*ImportWithoutCache(model, settings), *withEvents);
	// Loaded again without them, the clip has none (the cache never kept them).
	CHECK(MeshImporter::ImportGLTF(model)->GetSkin()->FindClip(clip)->GetEvents().empty());

	// The model's turn does: a cached copy of its own.
	settings.Front = ModelFront::PositiveZ;
	const Ref<Mesh> turned = MeshImporter::ImportGLTF(model, settings);
	REQUIRE(turned);
	CHECK(cache.GetFiles(".bmodel").size() == 2);
	CheckSameMesh(*ImportWithoutCache(model, settings), *turned);
	CheckSameMesh(*ImportWithoutCache(model, settings), *MeshImporter::ImportGLTF(model, settings));

	// A changed file is imported again.
	std::this_thread::sleep_for(std::chrono::milliseconds(20));
	std::filesystem::copy_file(GetModel("SkinnedLeg.glb"), model, std::filesystem::copy_options::overwrite_existing);
	const Ref<Mesh> changed = MeshImporter::ImportGLTF(model);
	REQUIRE(changed);
	CheckSameMesh(*ImportWithoutCache(model), *changed);
	CHECK(cache.GetFiles(".bmodel").size() == 3);
}

TEST_CASE("Damaged cached models are refused")
{
	const Ref<Mesh> mesh = ImportWithoutCache(GetModel("SkinnedColumn.glb"));
	REQUIRE(mesh);
	ModelCache::Record record;
	record.MaterialTextures.resize(mesh->GetMaterials().size());
	const std::vector<uint8_t> bytes = ModelCache::Save(*mesh, record);
	std::string reason;
	REQUIRE(ModelCache::Load(bytes, reason));
	CHECK(reason.empty());

	auto refused = [](std::vector<uint8_t> damaged)
	{
		std::string why;
		return !ModelCache::Load(damaged, why) ? why : std::string();
	};
	CHECK(refused({}) == "isn't an imported model");
	std::vector<uint8_t> wrongMagic = bytes;
	wrongMagic[0] = 'X';
	CHECK(refused(wrongMagic) == "isn't an imported model");
	std::vector<uint8_t> newer = bytes;
	newer[4] = 99;
	CHECK(refused(newer) == "was made by a newer version of Bellows");
	CHECK(refused(std::vector<uint8_t>(bytes.begin(), bytes.end() - 1)) == "is damaged");
	std::vector<uint8_t> longer = bytes;
	longer.push_back(0);
	CHECK(refused(longer) == "is damaged");

	// A triangle that names a vertex past its part's: the name, then the vertex count and the vertices,
	// then the index count, so the first index sits right after them.
	const size_t firstIndex = 8 + 4 + mesh->GetName().size() + 4 + mesh->GetVertices().size() * sizeof(Vertex) + 4;
	std::vector<uint8_t> badIndex = bytes;
	const uint32_t past = mesh->GetSubmeshes()[0].VertexCount;
	std::memcpy(&badIndex[firstIndex], &past, sizeof(past));
	CHECK(refused(badIndex) == "is damaged");
}

TEST_CASE("[gpu] A cached model with textures draws as it imported")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	CacheFolder cache("ModelCacheGpu");
	const std::filesystem::path model = GetModel("FoundryStarterHouse.glb");

	const Ref<Mesh> imported = MeshImporter::ImportGLTF(model);
	REQUIRE(imported);
	const Ref<Mesh> cached = MeshImporter::ImportGLTF(model);
	REQUIRE(cached);
	CheckSameMesh(*imported, *cached);
	// The house's one image, for the uses its materials put it to.
	CHECK(!cache.GetFiles(".btex").empty());
	CHECK(cache.GetFiles(".bmodel").size() == 1);
	bool textured = false;
	for (const Ref<Material>& material : cached->GetMaterials())
		textured = textured || material->GetAlbedoMap();
	CHECK(textured);

	Ref<Environment> environment = Environment::CreateProcedural(ProceduralSkySettings {}, EnvironmentQuality { 64, 16, 32, 32 });
	auto render = [&](const Ref<Mesh>& mesh, const char* name)
	{
		SceneRenderer renderer;
		renderer.SetViewportSize(160, 120);
		renderer.GetSettings().TAAEnabled = false;
		const glm::vec3 size = mesh->GetBoundingBox().Max - mesh->GetBoundingBox().Min;
		const glm::vec3 center = (mesh->GetBoundingBox().Max + mesh->GetBoundingBox().Min) * 0.5f;
		RenderCamera camera;
		camera.Position = center + glm::vec3(1.0f, 0.7f, 1.2f) * glm::length(size);
		camera.View = glm::lookAt(camera.Position, center, glm::vec3(0.0f, 1.0f, 0.0f));
		camera.Projection = Math::PerspectiveProjection(glm::radians(45.0f), 160.0f / 120.0f, 0.1f, 1000.0f);
		renderer.BeginScene(camera);
		EnvironmentSettings settings;
		settings.EnvironmentMap = environment;
		renderer.SetEnvironment(settings);
		DirectionalLightData sun;
		sun.Direction = glm::normalize(glm::vec3(-0.4f, -0.8f, -0.5f));
		sun.Intensity = 3.0f;
		renderer.SubmitDirectionalLight(sun);
		renderer.SubmitMesh(mesh, glm::mat4(1.0f), 1);
		renderer.EndScene();
		Image image = Renderer::ReadbackTexture(renderer.GetFinalImage());
		image.SavePNG(BellowsTests::GetTestOutputDirectory() / (std::string("ModelCache_") + name + ".png"));
		return image;
	};
	const Image importedImage = render(imported, "Imported");
	const Image cachedImage = render(cached, "Cached");
	REQUIRE(importedImage.Pixels.size() == cachedImage.Pixels.size());
	CHECK(importedImage.Pixels == cachedImage.Pixels);

	// With the textures gone from the cache, the model is imported from its file again.
	for (const std::filesystem::path& texture : cache.GetFiles(".btex"))
		std::filesystem::remove(texture);
	const Ref<Mesh> reimported = MeshImporter::ImportGLTF(model);
	REQUIRE(reimported);
	CheckSameMesh(*imported, *reimported);
	CHECK(!cache.GetFiles(".btex").empty());
	CHECK(render(reimported, "Reimported").Pixels == importedImage.Pixels);

	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}
