// Fuzz tests for every loader that reads a file a user or a download could hand the engine: images,
// glTF models, fonts, audio, scenes, prefabs, materials, custom shaders, UI themes, import settings and project files;
// and for ForgeScript's tools, which read every script a user types: the compiler, the checker, the
// formatter and the language server.
// Each test mutates a valid file many times over (flipped bits, special values, cut and copied
// ranges, and for JSON files, values swapped for huge numbers, long strings, deep nesting or the
// wrong type) and loads every result. A loader may refuse a file; it must never crash, throw, trip
// an engine assertion or return something broken.
//
// The mutations come from a fixed seed, so a run is the same on every machine. Each input is written
// to TestOutput/Fuzz/<target>/ before it is loaded, so a crash leaves the file that caused it there.
// BELLOWS_FUZZ_ITERATIONS sets how many inputs each test tries (the default keeps CI quick),
// BELLOWS_FUZZ_MINUTES stops each test after that many minutes instead, and BELLOWS_FUZZ_SEED picks
// another seed; see AGENTS.md for longer runs and AddressSanitizer.

#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Animation/Timeline.h"
#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/AssetPack.h"
#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Asset/ModelCache.h"
#include "Bellows/Asset/TextureImport.h"
#include "Bellows/Core/Buffer.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/InputMap.h"
#include "Bellows/Core/Log.h"
#include "Bellows/Core/PlayerControls.h"
#include "Bellows/Navigation/NavMesh.h"
#include "Bellows/Project/Project.h"
#include "Bellows/Renderer/CustomShader.h"
#include "Bellows/Renderer/LightProbes.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Renderer/Texture.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/TerrainData.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scene/VoxelMesher.h"
#include "Bellows/Scene/TileMapSystem.h"
#include "Bellows/Scene/SpriteFrames.h"
#include "Bellows/Scene/TileSet.h"
#include "Bellows/Serialization/JsonUtils.h"
#include "Bellows/Text/Font.h"
#include "Bellows/UI/Accessibility.h"
#include "Bellows/UI/UITheme.h"
#include "ForgeScript/Tools/Formatter.h"
#include "ForgeScript/Tools/Json.h"
#include "ForgeScript/Tools/LanguageServer.h"
#include "ForgeScript/Tools/ProjectPaths.h"
#include "ForgeScript/VM/VM.h"

#include <miniaudio.h>
#include <stb_image_write.h>
#include <tinyexr.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

using namespace Bellows;

namespace {

	using Bytes = std::vector<uint8_t>;

	uint32_t ReadEnvironmentNumber(const char* name, uint32_t fallback)
	{
		const char* text = std::getenv(name);
		if (!text || !*text)
			return fallback;
		char* end = nullptr;
		const unsigned long value = std::strtoul(text, &end, 10);
		return end && *end == '\0' && value > 0 ? static_cast<uint32_t>(value) : fallback;
	}

	uint32_t GetIterations(uint32_t defaultCount) { return ReadEnvironmentNumber("BELLOWS_FUZZ_ITERATIONS", defaultCount); }

	// A time limit keeps a long run from going on for hours when the inputs get slow, as they do under
	// AddressSanitizer. With it and no iteration count, a test tries inputs until the time is up.
	uint32_t GetMinutes() { return ReadEnvironmentNumber("BELLOWS_FUZZ_MINUTES", 0); }

	// Each test has its own default seed, so the tests don't all try the same mutations.
	uint32_t GetSeed(uint32_t testSeed) { return ReadEnvironmentNumber("BELLOWS_FUZZ_SEED", 0) ^ testSeed; }

	// Mutates files. Picks numbers with plain modulo rather than std::uniform_int_distribution, whose
	// results differ between standard libraries, so a seed gives the same inputs on Windows and Linux.
	class Mutator
	{
	public:
		explicit Mutator(uint32_t seed) : m_Random(seed) {}

		size_t Below(size_t count) { return count == 0 ? 0 : static_cast<size_t>(m_Random()) % count; }
		bool OneIn(size_t count) { return Below(count) == 0; }

		// A mutator of its own, seeded from this one's next number, for a part of a test whose number
		// of draws depends on more than the seed. Whatever that part does, this mutator moves on by one.
		Mutator Fork() { return Mutator(static_cast<uint32_t>(m_Random())); }

		// One to eight byte-level changes.
		Bytes MutateBytes(Bytes bytes)
		{
			const size_t changes = 1 + Below(8);
			for (size_t i = 0; i < changes; i++)
				MutateOnce(bytes);
			return bytes;
		}

		// Changes one to four values in a JSON document, then sometimes the text as well, so both the
		// loader's reading of values and the JSON parser itself get bad input.
		std::string MutateJson(const Json& document)
		{
			Json copy = document;
			const size_t changes = 1 + Below(4);
			for (size_t i = 0; i < changes; i++)
			{
				std::vector<Json*> nodes;
				CollectNodes(copy, nodes);
				MutateValue(*nodes[Below(nodes.size())]);
			}
			std::string text = copy.dump(1, '\t');
			if (OneIn(4))
			{
				const Bytes bytes = MutateBytes(Bytes(text.begin(), text.end()));
				text.assign(bytes.begin(), bytes.end());
			}
			return text;
		}

	private:
		void MutateOnce(Bytes& bytes)
		{
			static constexpr std::array<uint8_t, 8> c_Interesting8 = { 0x00, 0x01, 0x10, 0x20, 0x7F, 0x80, 0xFE, 0xFF };
			static constexpr std::array<uint32_t, 8> c_Interesting32 = { 0u, 1u, 0x7FFFu, 0xFFFFu, 0x10000u, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu };

			if (bytes.empty())
			{
				bytes.push_back(static_cast<uint8_t>(m_Random()));
				return;
			}
			const size_t at = Below(bytes.size());
			switch (Below(9))
			{
				case 0:		// Flip a bit
					bytes[at] ^= static_cast<uint8_t>(1u << Below(8));
					break;
				case 1:		// A random byte
					bytes[at] = static_cast<uint8_t>(m_Random());
					break;
				case 2:		// A byte at a boundary
					bytes[at] = c_Interesting8[Below(c_Interesting8.size())];
					break;
				case 3:		// A 32-bit size or count at a boundary, either byte order
				{
					uint32_t value = c_Interesting32[Below(c_Interesting32.size())];
					const bool bigEndian = OneIn(2);
					for (size_t i = 0; i < 4 && at + i < bytes.size(); i++)
						bytes[at + i] = static_cast<uint8_t>(bigEndian ? value >> (24 - 8 * i) : value >> (8 * i));
					break;
				}
				case 4:		// Insert random bytes
				{
					Bytes inserted(1 + Below(16));
					for (uint8_t& byte : inserted)
						byte = static_cast<uint8_t>(m_Random());
					bytes.insert(bytes.begin() + static_cast<std::ptrdiff_t>(at), inserted.begin(), inserted.end());
					break;
				}
				case 5:		// Delete a range
				{
					const size_t count = std::min(bytes.size() - at, 1 + Below(64));
					bytes.erase(bytes.begin() + static_cast<std::ptrdiff_t>(at), bytes.begin() + static_cast<std::ptrdiff_t>(at + count));
					break;
				}
				case 6:		// Cut the file short
					bytes.resize(at);
					break;
				case 7:		// Repeat a range in place
				{
					const size_t count = std::min(bytes.size() - at, 1 + Below(256));
					const Bytes range(bytes.begin() + static_cast<std::ptrdiff_t>(at), bytes.begin() + static_cast<std::ptrdiff_t>(at + count));
					bytes.insert(bytes.begin() + static_cast<std::ptrdiff_t>(at), range.begin(), range.end());
					break;
				}
				default:	// Copy a range over another part of the file
				{
					const size_t from = Below(bytes.size());
					const size_t count = std::min({ bytes.size() - from, bytes.size() - at, 1 + Below(64) });
					std::memmove(bytes.data() + at, bytes.data() + from, count);
					break;
				}
			}
		}

		static void CollectNodes(Json& node, std::vector<Json*>& nodes)
		{
			nodes.push_back(&node);
			if (node.is_structured())
			{
				for (Json& child : node)
					CollectNodes(child, nodes);
			}
		}

		void MutateValue(Json& value)
		{
			switch (Below(14))
			{
				case 0:		value = nullptr; break;
				case 1:		value = OneIn(2); break;
				case 2:		value = -1; break;
				case 3:		value = 0; break;
				case 4:		value = std::numeric_limits<int64_t>::max(); break;
				case 5:		value = std::numeric_limits<uint64_t>::max(); break;
				case 6:		value = 1e308; break;
				case 7:		value = -1e308; break;
				case 8:		value = std::string(1 + Below(70000), 'x'); break;
				case 9:		value = Json::array(); break;
				case 10:	value = Json::object(); break;
				case 11:	// Deep nesting, past what any loader should walk by recursion
				{
					Json nested = 1;
					const size_t depth = 64 + Below(2000);
					for (size_t i = 0; i < depth; i++)
						nested = Json::array({ std::move(nested) });
					value = std::move(nested);
					break;
				}
				case 12:	// Repeat an array element or object (duplicate IDs, many copies of an entity)
				{
					if (value.is_array() && !value.empty())
					{
						const Json element = value[Below(value.size())];
						const size_t copies = 1 + Below(OneIn(8) ? 300 : 3);
						for (size_t i = 0; i < copies; i++)
							value.push_back(element);
					}
					else
						value = Json::array({ value, value });
					break;
				}
				default:	// Drop a key from an object
				{
					if (value.is_object() && !value.empty())
					{
						auto it = value.begin();
						std::advance(it, static_cast<std::ptrdiff_t>(Below(value.size())));
						value.erase(it);
					}
					else
						value = "";
					break;
				}
			}
		}

		std::mt19937 m_Random;
	};

	std::filesystem::path GetFuzzDirectory(const char* target)
	{
		const std::filesystem::path folder = BellowsTests::GetTestOutputDirectory() / "Fuzz" / target;
		REQUIRE(FileSystem::CreateDirectories(folder));
		return folder;
	}

	Bytes ReadFile(const std::filesystem::path& path)
	{
		const Buffer buffer = FileSystem::ReadBinaryFile(path);
		REQUIRE(buffer.Size() > 0);
		return Bytes(buffer.Data(), buffer.Data() + buffer.Size());
	}

	Json ReadJsonFile(const std::filesystem::path& path)
	{
		const std::optional<std::string> text = FileSystem::ReadTextFile(path);
		REQUIRE(text);
		Json json = Json::parse(*text, nullptr, false);
		REQUIRE(!json.is_discarded());
		return json;
	}

	void WriteInput(const std::filesystem::path& path, const void* data, size_t size)
	{
		REQUIRE(FileSystem::WriteBinaryFile(path, data, size));
	}

	// Runs 'load' on mutated copies of the seeds. 'load' gets the iteration and the seed it starts from
	// and makes its own input (bytes or JSON), so each target writes files the way its loader reads them.
	template<typename LoadFunction>
	void RunFuzzer(uint32_t testSeed, uint32_t defaultIterations, size_t seedCount, LoadFunction&& load)
	{
		const uint32_t seed = GetSeed(testSeed);
		const uint32_t minutes = GetMinutes();
		const uint32_t iterations = GetIterations(minutes > 0 ? std::numeric_limits<uint32_t>::max() : defaultIterations);
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(minutes);
		Mutator mutator(seed);
		const uint32_t assertionsBefore = Log::GetAssertionFailureCount();
		INFO("fuzz seed ", seed, " (BELLOWS_FUZZ_SEED changes it)");
		uint32_t iteration = 0;
		for (; iteration < iterations; iteration++)
		{
			if (minutes > 0 && std::chrono::steady_clock::now() >= deadline)
				break;
			CAPTURE(iteration);
			REQUIRE_NOTHROW(load(mutator, iteration % seedCount));
			// An assertion is the engine noticing it got into a state it shouldn't be in.
			REQUIRE(Log::GetAssertionFailureCount() == assertionsBefore);
		}
		// A timed run tries a different number of inputs each time, so it says how many it got through.
		if (minutes > 0)
			MESSAGE(iteration, " inputs tried, with a time limit of ", minutes, " min");
	}

	// Small images in every format Bellows reads, each a different size and with an alpha channel.
	std::vector<Bytes> MakeImageSeeds()
	{
		constexpr int c_Width = 7, c_Height = 5;
		std::vector<uint8_t> rgba(c_Width * c_Height * 4);
		std::vector<float> floats(rgba.size());
		for (size_t i = 0; i < rgba.size(); i++)
		{
			rgba[i] = static_cast<uint8_t>(i * 37);
			floats[i] = static_cast<float>(i % 11) * 0.7f;
		}

		std::vector<Bytes> seeds;
		const auto collect = [](void* context, void* data, int size)
		{
			auto* bytes = static_cast<Bytes*>(context);
			bytes->insert(bytes->end(), static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
		};
		const auto add = [&](auto write)
		{
			Bytes bytes;
			REQUIRE(write(&bytes) != 0);
			seeds.push_back(std::move(bytes));
		};
		add([&](Bytes* out) { return stbi_write_png_to_func(collect, out, c_Width, c_Height, 4, rgba.data(), c_Width * 4); });
		add([&](Bytes* out) { return stbi_write_jpg_to_func(collect, out, c_Width, c_Height, 4, rgba.data(), 90); });
		add([&](Bytes* out) { return stbi_write_bmp_to_func(collect, out, c_Width, c_Height, 4, rgba.data()); });
		add([&](Bytes* out) { return stbi_write_tga_to_func(collect, out, c_Width, c_Height, 4, rgba.data()); });
		add([&](Bytes* out) { return stbi_write_hdr_to_func(collect, out, c_Width, c_Height, 4, floats.data()); });

		// OpenEXR, through a file (tinyexr writes RGBA EXR to memory only through its lower-level API).
		const std::filesystem::path exr = GetFuzzDirectory("ImageSeeds") / "Seed.exr";
		const char* error = nullptr;
		const int result = SaveEXR(floats.data(), c_Width, c_Height, 4, 0, exr.string().c_str(), &error);
		if (error)
			FreeEXRErrorMessage(error);
		REQUIRE(result == TINYEXR_SUCCESS);
		seeds.push_back(ReadFile(exr));

		seeds.push_back(ReadFile(BellowsTests::GetSourceDirectory() / "Projects" / "FeatureTest" / "Assets" / "Textures" / "GroundTiles.png"));
		return seeds;
	}

	// A one-triangle glTF model with indices, normals and texture coordinates, so the importer's
	// index, normal and tangent code all run.
	struct GLTFSeed
	{
		Json Document;
		Bytes Buffer;
	};

	GLTFSeed MakeGLTFSeed()
	{
		const std::array<float, 9> positions = { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f };
		const std::array<float, 9> normals = { 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f };
		const std::array<float, 6> texCoords = { 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f };
		const std::array<uint16_t, 4> indices = { 0, 1, 2, 0 };	// The last one pads to 4 bytes

		GLTFSeed seed;
		const auto append = [&](const void* data, size_t size)
		{
			seed.Buffer.insert(seed.Buffer.end(), static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
		};
		append(positions.data(), sizeof(positions));
		append(normals.data(), sizeof(normals));
		append(texCoords.data(), sizeof(texCoords));
		append(indices.data(), sizeof(indices));

		seed.Document = Json::parse(R"({
			"asset": { "version": "2.0" },
			"scene": 0,
			"scenes": [ { "nodes": [ 0 ] } ],
			"nodes": [ { "name": "Parent", "children": [ 1 ], "rotation": [ 0, 0.7071068, 0, 0.7071068 ] },
				{ "mesh": 0, "translation": [ 0, 0, 3 ], "scale": [ 2, 2, 2 ] } ],
			"materials": [ { "name": "Red", "pbrMetallicRoughness": { "baseColorFactor": [ 1, 0, 0, 1 ], "roughnessFactor": 0.5 },
				"alphaMode": "MASK", "alphaCutoff": 0.3, "doubleSided": true, "normalTexture": { "index": 0, "texCoord": 1 } } ],
			"textures": [ { } ],
			"meshes": [ { "name": "Triangle", "primitives": [ { "attributes": { "POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2, "TEXCOORD_1": 2, "TEXCOORD_8": 2 },
				"indices": 3, "material": 0 } ] } ],
			"buffers": [ { "uri": "Model.bin", "byteLength": 104 } ],
			"bufferViews": [ { "buffer": 0, "byteOffset": 0, "byteLength": 36 }, { "buffer": 0, "byteOffset": 36, "byteLength": 36 },
				{ "buffer": 0, "byteOffset": 72, "byteLength": 24 }, { "buffer": 0, "byteOffset": 96, "byteLength": 8 } ],
			"accessors": [
				{ "bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [ 0, 0, 0 ], "max": [ 1, 1, 0 ] },
				{ "bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3" },
				{ "bufferView": 2, "componentType": 5126, "count": 3, "type": "VEC2" },
				{ "bufferView": 3, "componentType": 5123, "count": 3, "type": "SCALAR" } ]
		})");
		return seed;
	}

	// The same model as one binary .glb file: header, JSON chunk and BIN chunk.
	Bytes MakeGLB(const GLTFSeed& seed)
	{
		Json document = seed.Document;
		document["buffers"][0].erase("uri");
		std::string json = document.dump();
		json.resize((json.size() + 3) & ~size_t(3), ' ');
		Bytes buffer = seed.Buffer;
		buffer.resize((buffer.size() + 3) & ~size_t(3), 0);

		Bytes glb;
		const auto appendU32 = [&](uint32_t value)
		{
			for (int i = 0; i < 4; i++)
				glb.push_back(static_cast<uint8_t>(value >> (8 * i)));
		};
		appendU32(0x46546C67);	// "glTF"
		appendU32(2);
		appendU32(static_cast<uint32_t>(12 + 8 + json.size() + 8 + buffer.size()));
		appendU32(static_cast<uint32_t>(json.size()));
		appendU32(0x4E4F534A);	// "JSON"
		glb.insert(glb.end(), json.begin(), json.end());
		appendU32(static_cast<uint32_t>(buffer.size()));
		appendU32(0x004E4942);	// "BIN\0"
		glb.insert(glb.end(), buffer.begin(), buffer.end());
		return glb;
	}

	void CheckMesh(const Ref<Mesh>& mesh)
	{
		if (!mesh)
			return;
		const size_t vertexCount = mesh->GetVertices().size();
		const size_t indexCount = mesh->GetIndices().size();
		REQUIRE_FALSE(mesh->GetSubmeshes().empty());
		for (const Submesh& submesh : mesh->GetSubmeshes())
		{
			REQUIRE(static_cast<size_t>(submesh.BaseIndex) + submesh.IndexCount <= indexCount);
			REQUIRE(static_cast<size_t>(submesh.BaseVertex) + submesh.VertexCount <= vertexCount);
			REQUIRE(submesh.MaterialIndex < mesh->GetMaterials().size());
			for (uint32_t i = 0; i < submesh.IndexCount; i++)
				REQUIRE(mesh->GetIndices()[submesh.BaseIndex + i] < submesh.VertexCount);
		}

		const MeshSkin* skin = mesh->GetSkin();
		if (!skin)
			return;
		const Skeleton& skeleton = *skin->Rig;
		REQUIRE(skeleton.GetJointCount() > 0);
		REQUIRE(skeleton.GetJointCount() <= Skeleton::MaxJoints);
		REQUIRE(skin->Vertices.size() == vertexCount);
		for (const SkinVertex& vertex : skin->Vertices)
		{
			for (int k = 0; k < 4; k++)
			{
				REQUIRE(vertex.Joints[k] < skeleton.GetJointCount());
				REQUIRE(std::isfinite(vertex.Weights[k]));
			}
		}
		REQUIRE(skin->Clips.size() <= AnimationClip::MaxClips);
		// Every clip samples to a pose the skeleton can turn into matrices.
		std::vector<JointPose> pose = skeleton.GetRestPose();
		std::vector<glm::mat4> model;
		for (const Ref<AnimationClip>& clip : skin->Clips)
		{
			REQUIRE(std::isfinite(clip->GetDuration()));
			for (const AnimationTrack& track : clip->GetTracks())
				REQUIRE(track.Joint < skeleton.GetJointCount());
			clip->Sample(clip->GetDuration() * 0.37f, pose);
			skeleton.ComputeModelMatrices(pose, model);
			REQUIRE(model.size() == skeleton.GetJointCount());
		}
	}

	// A .glb split into its JSON and its binary chunk (the model the skinning tests read).
	GLTFSeed SplitGLB(const Bytes& glb)
	{
		const auto readU32 = [&](size_t offset)
		{
			REQUIRE(offset + 4 <= glb.size());
			return static_cast<uint32_t>(glb[offset]) | static_cast<uint32_t>(glb[offset + 1]) << 8
				| static_cast<uint32_t>(glb[offset + 2]) << 16 | static_cast<uint32_t>(glb[offset + 3]) << 24;
		};
		const uint32_t jsonSize = readU32(12);
		const size_t binOffset = 20 + jsonSize;
		const uint32_t binSize = readU32(binOffset);
		REQUIRE(binOffset + 8 + binSize <= glb.size());
		GLTFSeed seed;
		seed.Document = Json::parse(glb.begin() + 20, glb.begin() + 20 + jsonSize);
		seed.Buffer.assign(glb.begin() + static_cast<std::ptrdiff_t>(binOffset + 8), glb.begin() + static_cast<std::ptrdiff_t>(binOffset + 8 + binSize));
		return seed;
	}

	// A 16-bit mono WAV of a short tone.
	Bytes MakeWav()
	{
		constexpr uint32_t c_SampleRate = 8000, c_Frames = 400;
		Bytes wav;
		const auto appendU32 = [&](uint32_t value) { for (int i = 0; i < 4; i++) wav.push_back(static_cast<uint8_t>(value >> (8 * i))); };
		const auto appendU16 = [&](uint16_t value) { wav.push_back(static_cast<uint8_t>(value)); wav.push_back(static_cast<uint8_t>(value >> 8)); };
		const auto appendTag = [&](const char* tag) { wav.insert(wav.end(), tag, tag + 4); };
		appendTag("RIFF");
		appendU32(36 + c_Frames * 2);
		appendTag("WAVE");
		appendTag("fmt ");
		appendU32(16);
		appendU16(1);					// PCM
		appendU16(1);					// Mono
		appendU32(c_SampleRate);
		appendU32(c_SampleRate * 2);	// Bytes per second
		appendU16(2);					// Bytes per frame
		appendU16(16);
		appendTag("data");
		appendU32(c_Frames * 2);
		for (uint32_t i = 0; i < c_Frames; i++)
			appendU16(static_cast<uint16_t>(static_cast<int16_t>(std::sin(static_cast<float>(i) * 0.3f) * 12000.0f)));
		return wav;
	}

}

TEST_CASE("Fuzz: damaged images are decoded or refused, never crash")
{
	const std::vector<Bytes> seeds = MakeImageSeeds();
	const std::filesystem::path input = GetFuzzDirectory("Images") / "Input.bin";
	RunFuzzer(0x1A6E5u, 1400, seeds.size(), [&](Mutator& mutator, size_t seedIndex)
	{
		const Bytes bytes = mutator.MutateBytes(seeds[seedIndex]);
		WriteInput(input, bytes.data(), bytes.size());
		const std::optional<DecodedImage> image = Texture2D::Decode(bytes.data(), bytes.size(), "Fuzz");
		if (!image)
			return;
		REQUIRE(image->Width > 0);
		REQUIRE(image->Height > 0);
		REQUIRE(image->Pixels);
		// Touch the last pixel: the buffer must hold every one the size claims (AddressSanitizer checks).
		const size_t last = static_cast<size_t>(image->Width) * image->Height * 4 - 1;
		volatile float sink = image->HighDynamicRange ? image->GetPixelsFloat()[last] : image->GetPixels8()[last];
		(void)sink;
	});
}

TEST_CASE("Fuzz: damaged glTF and .glb models are imported or refused, never crash")
{
	const GLTFSeed seed = MakeGLTFSeed();
	const Bytes glb = MakeGLB(seed);
	const std::filesystem::path folder = GetFuzzDirectory("Models");
	const std::filesystem::path gltfPath = folder / "Model.gltf";
	const std::filesystem::path glbPath = folder / "Model.glb";
	const std::filesystem::path binPath = folder / "Model.bin";

	// The seeds import as they are.
	WriteInput(gltfPath, seed.Document.dump().data(), seed.Document.dump().size());
	WriteInput(binPath, seed.Buffer.data(), seed.Buffer.size());
	WriteInput(glbPath, glb.data(), glb.size());
	REQUIRE(MeshImporter::ImportGLTF(gltfPath));
	const Ref<Mesh> seedMesh = MeshImporter::ImportGLTF(glbPath);
	REQUIRE(seedMesh);
	CHECK(seedMesh->GetUVMapCount() == 2);		// TEXCOORD_0 and 1; TEXCOORD_8 is past the last map read

	// 0: the .gltf JSON, 1: its .bin buffer, 2: the .glb's bytes.
	RunFuzzer(0x6175u, 900, 3, [&](Mutator& mutator, size_t target)
	{
		Ref<Mesh> mesh;
		if (target == 0)
		{
			const std::string text = mutator.MutateJson(seed.Document);
			WriteInput(gltfPath, text.data(), text.size());
			WriteInput(binPath, seed.Buffer.data(), seed.Buffer.size());
			MeshImportSettings settings;
			settings.Front = mutator.OneIn(2) ? ModelFront::PositiveZ : ModelFront::NegativeZ;
			mesh = MeshImporter::ImportGLTF(gltfPath, settings);
		}
		else if (target == 1)
		{
			const std::string text = seed.Document.dump();
			const Bytes buffer = mutator.MutateBytes(seed.Buffer);
			WriteInput(gltfPath, text.data(), text.size());
			WriteInput(binPath, buffer.data(), buffer.size());
			mesh = MeshImporter::ImportGLTF(gltfPath);
		}
		else
		{
			const Bytes bytes = mutator.MutateBytes(glb);
			WriteInput(glbPath, bytes.data(), bytes.size());
			mesh = MeshImporter::ImportGLTF(glbPath);
		}
		CheckMesh(mesh);
	});
}

namespace {

	// Mutates an animated model (a skinned one, or one whose animations move its parts) as .gltf JSON,
	// as its buffer and as .glb bytes, and imports each.
	void FuzzAnimatedModel(const char* file, const char* folderName, uint32_t testSeed)
	{
		const Bytes glb = ReadFile(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / file);
		GLTFSeed seed = SplitGLB(glb);
		seed.Document["buffers"][0]["uri"] = "Animated.bin";
		const std::string text = seed.Document.dump();
		const std::filesystem::path folder = GetFuzzDirectory(folderName);
		const std::filesystem::path gltfPath = folder / "Animated.gltf";
		const std::filesystem::path glbPath = folder / "Animated.glb";
		const std::filesystem::path binPath = folder / "Animated.bin";

		WriteInput(gltfPath, text.data(), text.size());
		WriteInput(binPath, seed.Buffer.data(), seed.Buffer.size());
		WriteInput(glbPath, glb.data(), glb.size());
		const Ref<Mesh> asIs = MeshImporter::ImportGLTF(gltfPath);
		REQUIRE(asIs);
		REQUIRE(asIs->GetSkin());
		REQUIRE(MeshImporter::ImportGLTF(glbPath));

		// 0: the JSON (skin, joints, animations), 1: the buffer (weights, matrices, keys), 2: the .glb's bytes.
		RunFuzzer(testSeed, 900, 3, [&](Mutator& mutator, size_t target)
		{
			Ref<Mesh> mesh;
			if (target == 0)
			{
				const std::string mutated = mutator.MutateJson(seed.Document);
				WriteInput(gltfPath, mutated.data(), mutated.size());
				WriteInput(binPath, seed.Buffer.data(), seed.Buffer.size());
				mesh = MeshImporter::ImportGLTF(gltfPath);
			}
			else if (target == 1)
			{
				const Bytes buffer = mutator.MutateBytes(seed.Buffer);
				WriteInput(gltfPath, text.data(), text.size());
				WriteInput(binPath, buffer.data(), buffer.size());
				mesh = MeshImporter::ImportGLTF(gltfPath);
			}
			else
			{
				const Bytes bytes = mutator.MutateBytes(glb);
				WriteInput(glbPath, bytes.data(), bytes.size());
				mesh = MeshImporter::ImportGLTF(glbPath);
			}
			CheckMesh(mesh);
		});
	}

}

TEST_CASE("Fuzz: damaged skinned models are imported or refused, never crash")
{
	FuzzAnimatedModel("SkinnedColumn.glb", "SkinnedModels", 0x534Bu);
}

TEST_CASE("Fuzz: damaged models with moving parts (Foundry's) are imported or refused, never crash")
{
	FuzzAnimatedModel("FoundryMovingParts.glb", "MovingPartModels", 0x4D50u);
}

TEST_CASE("Fuzz: damaged navmesh files are loaded or refused, never crash")
{
	// Two tiles of floor with a wall, so links between tiles, detail meshes and search trees are all there.
	NavMeshGeometry geometry;
	const auto quad = [&geometry](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d)
	{
		geometry.AddTriangle(a, b, c);
		geometry.AddTriangle(a, c, d);
	};
	quad({ -10.0f, 0.0f, -10.0f }, { -10.0f, 0.0f, 10.0f }, { 40.0f, 0.0f, 10.0f }, { 40.0f, 0.0f, -10.0f });
	quad({ -0.2f, 3.0f, -10.0f }, { -0.2f, 3.0f, 6.0f }, { 0.2f, 3.0f, 6.0f }, { 0.2f, 3.0f, -10.0f });
	quad({ -0.2f, 0.0f, -10.0f }, { -0.2f, 3.0f, -10.0f }, { -0.2f, 3.0f, 6.0f }, { -0.2f, 0.0f, 6.0f });
	quad({ 0.2f, 0.0f, -10.0f }, { 0.2f, 0.0f, 6.0f }, { 0.2f, 3.0f, 6.0f }, { 0.2f, 3.0f, -10.0f });
	// Links: one over the wall inside a tile, a one-way climb onto it, and one across the tiles' seam.
	geometry.AddLink({ { -1.0f, 0.0f, -5.0f }, { 1.0f, 0.0f, -5.0f }, true, NavLinkKind::Jump, UUID(11) });
	geometry.AddLink({ { -1.0f, 0.0f, -8.0f }, { 0.0f, 3.0f, -8.0f }, false, NavLinkKind::Climb, UUID(12) });
	geometry.AddLink({ { 21.0f, 0.0f, 0.0f }, { 23.0f, 0.0f, 0.0f }, true, NavLinkKind::Jump, UUID(13) });
	std::string error;
	const Scope<NavMesh> baked = NavMesh::Build(geometry, {}, error);
	REQUIRE(baked);
	REQUIRE(baked->GetTileCount() == 2);
	REQUIRE(baked->GetLinkCount() == 3);
	const std::vector<uint8_t> saved = baked->Save();
	const Bytes seed(saved.begin(), saved.end());
	const std::filesystem::path path = GetFuzzDirectory("NavMeshes") / "Level.bnav";
	WriteInput(path, seed.data(), seed.size());
	REQUIRE(NavMesh::Load(saved, error));

	RunFuzzer(0x4E41u, 900, 1, [&](Mutator& mutator, size_t)
	{
		const Bytes bytes = mutator.MutateBytes(seed);
		WriteInput(path, bytes.data(), bytes.size());
		std::string reason;
		Scope<NavMesh> navMesh = NavMesh::Load(std::vector<uint8_t>(bytes.begin(), bytes.end()), reason);
		if (!navMesh)
		{
			REQUIRE_FALSE(reason.empty());
			return;
		}
		// Whatever loads can be searched and drawn.
		navMesh->FindPath(glm::vec3(-5.0f, 0.0f, 0.0f), glm::vec3(30.0f, 0.0f, 0.0f));
		navMesh->FindNearestPoint(glm::vec3(0.0f), 2.0f);
		navMesh->IsNavigable(glm::vec3(5.0f, 0.0f, 5.0f));
		std::vector<glm::vec3> triangles;
		navMesh->GetTriangles(triangles);
		REQUIRE(triangles.size() % 3 == 0);
		std::vector<glm::vec3> links;
		navMesh->GetLinks(links);
		REQUIRE(links.size() == static_cast<size_t>(navMesh->GetLinkCount()) * 2);

		// And agents can walk it, over its links.
		Scene scene("Fuzz");
		scene.SetNavMesh(Ref<NavMesh>(navMesh.release()));
		Entity agent = scene.CreateEntity("Agent");
		agent.GetComponent<TransformComponent>().Translation = glm::vec3(-5.0f, 0.0f, -5.0f);
		NavAgentComponent& component = agent.AddComponent<NavAgentComponent>();
		component.Speed = 20.0f;
		component.RuntimeDestination = glm::vec3(5.0f, 0.0f, -5.0f);
		component.RuntimeDestinationChanged = true;
		scene.OnRuntimeStart();
		for (int frame = 0; frame < 20; frame++)
			scene.OnUpdateRuntime(Timestep(1.0f / 20.0f));
		scene.OnRuntimeStop();
	});
}

TEST_CASE("Fuzz: damaged asset packs (.bpak) are opened or refused, never crash")
{
	AssetPackWriter writer;
	REQUIRE(writer.AddBytes("Scenes/Main.bscene", { '{', '}' }));
	REQUIRE(writer.AddBytes("Scripts/Player.forge", { 's', 'a', 'y', ' ', '1' }));
	REQUIRE(writer.AddBytes("Textures/Crate.png", std::vector<uint8_t>(40, 7)));
	const std::filesystem::path path = GetFuzzDirectory("AssetPacks") / "Assets.bpak";
	std::string error;
	REQUIRE(writer.Finish(path, error));
	const Buffer saved = FileSystem::ReadBinaryFile(path);
	REQUIRE(saved);
	const Bytes seed(saved.Data(), saved.Data() + saved.Size());

	RunFuzzer(0xB9A4u, 900, 1, [&](Mutator& mutator, size_t)
	{
		const Bytes bytes = mutator.MutateBytes(seed);
		WriteInput(path, bytes.data(), bytes.size());
		std::string why;
		const Scope<AssetPackReader> pack = AssetPackReader::OpenBytes(std::vector<uint8_t>(bytes.begin(), bytes.end()), why);
		if (!pack)
		{
			REQUIRE_FALSE(why.empty());
			return;
		}
		// What opens can be read whole, every file inside the pack.
		for (const AssetPackEntry& entry : pack->GetEntries())
		{
			REQUIRE(pack->Find(entry.Path));
			const Buffer file = pack->Read(entry);
			REQUIRE((entry.Size == 0 || file));
		}
	});
}

TEST_CASE("Fuzz: damaged imported models (.bmodel) are loaded or refused, never crash")
{
	// A skinned, animated model, with a material that names one of its images.
	const Ref<Mesh> mesh = MeshImporter::ImportGLTF(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / "SkinnedColumn.glb");
	REQUIRE(mesh);
	ModelCache::Record record;
	record.MaterialTextures.resize(mesh->GetMaterials().size());
	record.MaterialTextures[0][0] = { 0, "Image 0" };
	record.Messages.push_back({ LogLevel::Warn, "A note from the import" });
	const std::vector<uint8_t> saved = ModelCache::Save(*mesh, record);
	const Bytes seed(saved.begin(), saved.end());
	const std::filesystem::path path = GetFuzzDirectory("ImportedModels") / "Model.bmodel";
	std::string reason;
	REQUIRE(ModelCache::Load(saved, reason));

	RunFuzzer(0xB30DEu, 600, 1, [&](Mutator& mutator, size_t)
	{
		const Bytes bytes = mutator.MutateBytes(seed);
		WriteInput(path, bytes.data(), bytes.size());
		std::string why;
		std::optional<ModelCache::CachedModel> model = ModelCache::Load(std::span<const uint8_t>(bytes.data(), bytes.size()), why);
		if (!model)
		{
			REQUIRE_FALSE(why.empty());
			return;
		}
		// What loads makes a mesh the engine can use: every part's triangles inside it (Mesh checks).
		const Ref<Mesh> loaded = ModelCache::CreateMesh(std::move(*model), path);
		if (loaded)
			REQUIRE(loaded->GetSubmeshes().size() >= 1);
	});
}

TEST_CASE("Fuzz: damaged imported textures (.btex) are loaded or refused, never crash")
{
	// A normal map's import: 12x8, so its mips end in levels smaller than a block.
	std::vector<uint8_t> pixels(12 * 8 * 4);
	for (size_t i = 0; i < pixels.size(); i++)
		pixels[i] = static_cast<uint8_t>(i * 37);
	const std::vector<uint8_t> saved = TextureImport::Save(TextureImport::Compress(pixels.data(), 12, 8, MaterialTextureUse::Normal));
	const Bytes seed(saved.begin(), saved.end());
	const std::filesystem::path path = GetFuzzDirectory("ImportedTextures") / "Texture.btex";
	std::string reason;
	REQUIRE(TextureImport::Load(saved, reason));

	RunFuzzer(0xB7E5u, 900, 1, [&](Mutator& mutator, size_t)
	{
		const Bytes bytes = mutator.MutateBytes(seed);
		WriteInput(path, bytes.data(), bytes.size());
		std::string why;
		const std::optional<CompressedImage> image = TextureImport::Load(std::span<const uint8_t>(bytes.data(), bytes.size()), why);
		if (!image)
		{
			REQUIRE_FALSE(why.empty());
			return;
		}
		// What loads holds every byte each level of its size needs, which is what the GPU upload reads.
		uint32_t width = image->Width, height = image->Height;
		for (const std::vector<uint8_t>& level : image->Levels)
		{
			REQUIRE(level.size() == CompressedImage::GetLevelSize(width, height));
			volatile uint8_t sink = level.back();
			(void)sink;
			width = std::max(width / 2, 1u);
			height = std::max(height / 2, 1u);
		}
	});
}

TEST_CASE("Fuzz: damaged custom shaders (.bshader, .bshaderc) and their materials are read or refused, never crash")
{
	// The starters (Resources/Shaders), with Windows' line ends taken out so a seed makes the same inputs everywhere.
	const std::filesystem::path source = BellowsTests::GetSourceDirectory();
	std::vector<std::filesystem::path> files;
	for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(source / "Resources" / "Shaders"))
	{
		if (entry.path().extension() == ".bshader")
			files.push_back(entry.path());
	}
	std::sort(files.begin(), files.end());
	std::vector<Bytes> texts;
	for (const std::filesystem::path& file : files)
	{
		std::optional<std::string> text = FileSystem::ReadTextFile(file);
		REQUIRE(text);
		text->erase(std::remove(text->begin(), text->end(), '\r'), text->end());
		texts.emplace_back(text->begin(), text->end());
	}
	REQUIRE(texts.size() >= 4);

	// A compiled shader, as the import cache and an exported game keep it.
	const std::string firstText(texts.front().begin(), texts.front().end());
	const Ref<CustomShader> compiled = CustomShader::FromSource("Starter.bshader", firstText);
	REQUIRE(compiled->IsReady());
	const std::vector<uint8_t> saved = CustomShader::SaveCompiled(compiled->GetKind(), compiled->GetSpirv());
	const Bytes compiledSeed(saved.begin(), saved.end());

	// A material that uses a shader, with values of every shape and a texture.
	const std::filesystem::path folder = GetFuzzDirectory("CustomShaders");
	AssetManager::SetAssetDirectory(folder);
	REQUIRE(FileSystem::WriteTextFile(folder / "Shaders" / "Starter.bshader", firstText));
	Json material;
	material["Name"] = "Shaded";
	material["Shader"] = "Shaders/Starter.bshader";
	material["ShaderValues"]["amount"] = 0.5;
	material["ShaderValues"]["edge_color"] = Json::array({ 1.0, 0.5, 0.0 });
	material["ShaderValues"]["flag"] = true;
	material["ShaderTextures"]["ripples"] = "Textures/Ripples.png";

	RunFuzzer(0x5BADu, 900, 3, [&](Mutator& mutator, size_t target)
	{
		if (target == 0)
		{
			const Bytes bytes = mutator.MutateBytes(texts[mutator.Below(texts.size())]);
			WriteInput(folder / "Input.bshader", bytes.data(), bytes.size());
			const std::string text(bytes.begin(), bytes.end());
			const ShaderDescription description = CustomShaders::Parse(text);
			if (!description.IsValid())
			{
				for (const ShaderMessage& message : description.Errors)
					REQUIRE_FALSE(message.Text.empty());
				return;
			}
			// What's read fits the GPU's limits, and makes an include for every stage of its kind.
			REQUIRE(description.BlockSize <= CustomShaders::c_MaxSettingsBytes);
			REQUIRE(description.TextureCount <= CustomShaders::c_MaxTextures);
			const std::vector<CustomShaderStage> stages = GetCustomShaderStages(description.Kind);
			REQUIRE_FALSE(stages.empty());
			for (const CustomShaderStage stage : stages)
				REQUIRE_FALSE(CustomShaders::MakeInclude(description, stage, "Input.bshader").empty());
			// Compiling is slow, so only some inputs are compiled: they compile, or say why not.
			if (mutator.OneIn(20))
			{
				const Ref<CustomShader> shader = CustomShader::FromSource("Input.bshader", text);
				REQUIRE((shader->IsReady() || !shader->GetErrors().empty()));
			}
		}
		else if (target == 1)
		{
			const Bytes bytes = mutator.MutateBytes(compiledSeed);
			WriteInput(folder / "Input.bshaderc", bytes.data(), bytes.size());
			std::array<std::vector<uint32_t>, c_CustomShaderStageCount> spirv;
			if (!CustomShader::LoadCompiled(std::span<const uint8_t>(bytes.data(), bytes.size()), CustomShaderKind::Surface, spirv))
				return;
			// What loads is SPIR-V for every stage of its kind: whole words, starting with its magic number.
			for (const CustomShaderStage stage : GetCustomShaderStages(CustomShaderKind::Surface))
			{
				const std::vector<uint32_t>& words = spirv[static_cast<size_t>(stage)];
				REQUIRE((!words.empty() && words.front() == 0x07230203u));
			}
		}
		else
		{
			const std::string text = mutator.MutateJson(material);
			WriteInput(folder / "Input.bmat", text.data(), text.size());
			if (const Ref<Material> loaded = AssetManager::LoadMaterialFile(folder / "Input.bmat"))
			{
				for (const auto& [name, value] : loaded->GetShaderValues())
					REQUIRE((std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) && std::isfinite(value.w)));
			}
		}
	});
	AssetManager::ClearCache();
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("Fuzz: damaged voxel terrain files are loaded or refused, never crash, and what loads digs and meshes")
{
	VoxelData voxels({ 40, 20, 36 });
	voxels.SetBox({ 0.0f, 0.0f, 0.0f }, { 40.0f, 6.0f, 36.0f }, 2, false);
	voxels.SetSphere({ 20.0f, 6.0f, 18.0f }, 5.0f, 1, true);
	voxels.SetDamage({ 3, 2, 3 }, 2);
	const std::vector<uint8_t> saved = voxels.Serialize();
	const Bytes seed(saved.begin(), saved.end());
	const std::filesystem::path folder = GetFuzzDirectory("Voxels");
	const std::filesystem::path path = folder / "Ground.bvoxel";

	RunFuzzer(0x7E45u, 600, 1, [&](Mutator& mutator, size_t)
	{
		const Bytes bytes = mutator.MutateBytes(seed);
		WriteInput(path, bytes.data(), bytes.size());
		const Ref<VoxelData> read = AssetManager::LoadVoxelsFile(path);
		if (!read)
			return;
		// Whatever loads keeps to its limits, digs, and meshes both ways.
		const glm::ivec3 size = read->GetSize();
		REQUIRE(glm::all(glm::greaterThanEqual(size, glm::ivec3(1))));
		REQUIRE(glm::all(glm::lessThanEqual(size, VoxelData::c_MaxSize)));
		CHECK(read->CountSolid() <= static_cast<size_t>(size.x) * size.y * size.z);
		read->SetSphere(glm::vec3(size) * 0.5f, 4.0f, 0, true);
		for (VoxelStyle style : { VoxelStyle::Blocky, VoxelStyle::Smooth })
		{
			for (const VoxelMeshPart& part : VoxelMesher::BuildChunk(*read, { 0, 0, 0 }, style, 1.0f, glm::vec3(0.0f)))
			{
				for (uint32_t index : part.Indices)
					REQUIRE(index < part.Vertices.size());
				for (const Vertex& vertex : part.Vertices)
					CHECK(std::isfinite(vertex.Position.x + vertex.Position.y + vertex.Position.z));
			}
		}
	});
}

TEST_CASE("Fuzz: damaged terrain files are loaded or refused, never crash, and what loads samples and sculpts")
{
	TerrainData terrain(16);
	terrain.ApplyBrush(TerrainBrush::Raise, { 8.0f, 8.0f }, 5.0f, 3.0f);
	terrain.Paint(4, { 4.0f, 4.0f }, 3.0f, 1.0f);
	terrain.SetHoles({ 12.0f, 12.0f }, 2.0f, true);
	const std::vector<uint8_t> saved = terrain.Serialize();
	const Bytes seed(saved.begin(), saved.end());
	const std::filesystem::path folder = GetFuzzDirectory("Terrains");
	const std::filesystem::path path = folder / "Ground.bterrain";

	RunFuzzer(0x7E44u, 600, 1, [&](Mutator& mutator, size_t)
	{
		const Bytes bytes = mutator.MutateBytes(seed);
		WriteInput(path, bytes.data(), bytes.size());
		const Ref<TerrainData> read = AssetManager::LoadTerrainFile(path);
		if (!read)
			return;
		// Whatever loads has ordinary heights everywhere and takes every brush.
		REQUIRE(read->GetResolution() >= TerrainData::c_MinResolution);
		REQUIRE(read->GetResolution() <= TerrainData::c_MaxResolution);
		const float last = static_cast<float>(read->GetResolution());
		for (const glm::vec2& at : { glm::vec2(0.0f), glm::vec2(last), glm::vec2(3.3f, 7.9f), glm::vec2(-9.0f, 1e9f) })
			CHECK(std::isfinite(read->SampleHeight(at.x, at.y)));
		read->ApplyBrush(TerrainBrush::Smooth, { 5.0f, 5.0f }, 4.0f, 1.0f);
		read->Paint(7, { 9.0f, 9.0f }, 4.0f, 1.0f);
		read->SetHoles({ 2.0f, 2.0f }, 3.0f, true);
		CHECK(std::isfinite(read->GetHeightRange().x));
	});
}

TEST_CASE("Fuzz: damaged baked GI files are loaded or refused, never crash, and what loads lights surfaces")
{
	LightProbeData probes;
	for (uint64_t volume : { 3ull, 4ull })
	{
		LightProbeGrid grid;
		grid.Volume = UUID(volume);
		grid.BoxToWorld = glm::scale(glm::translate(glm::mat4(1.0f), glm::vec3(static_cast<float>(volume), 2.0f, 0.0f)), glm::vec3(6.0f, 3.0f, 4.0f));
		grid.Counts = glm::uvec3(3, 2, volume == 3 ? 2 : 3);
		grid.Probes.resize(grid.GetProbeCount());
		grid.Valid.assign(grid.GetProbeCount(), 1);
		for (size_t i = 0; i < grid.Probes.size(); i++)
			grid.Probes[i] = ProbeSH { glm::vec3(0.5f + 0.1f * static_cast<float>(i)), glm::vec3(0.2f), glm::vec3(-0.1f), glm::vec3(0.05f) };
		grid.Valid[0] = 0;
		probes.Grids.push_back(grid);
	}
	const std::vector<uint8_t> saved = probes.Save();
	// And one with a Reflection Probe's view (a small one, so damage lands in its header as often as its light).
	ReflectionProbeCapture capture;
	capture.Probe = UUID(9);
	capture.BoxToWorld = glm::scale(glm::mat4(1.0f), glm::vec3(4.0f, 3.0f, 5.0f));
	capture.Position = glm::vec3(0.0f, 1.5f, 0.0f);
	capture.Size = ReflectionProbeCapture::c_MinSize;
	capture.Faces.assign(capture.GetValueCount(), 0x3C00);		// 1.0 everywhere
	probes.ReflectionProbes.push_back(capture);
	const std::vector<uint8_t> savedWithReflections = probes.Save();
	const std::vector<Bytes> seeds = { Bytes(saved.begin(), saved.end()), Bytes(savedWithReflections.begin(), savedWithReflections.end()) };
	const std::filesystem::path path = GetFuzzDirectory("BakedGI") / "Level.bgi";

	RunFuzzer(0x4247u, 900, seeds.size(), [&](Mutator& mutator, size_t seedIndex)
	{
		const Bytes bytes = mutator.MutateBytes(seeds[seedIndex]);
		WriteInput(path, bytes.data(), bytes.size());
		std::string reason;
		const Scope<LightProbeData> read = LightProbeData::Load(std::span<const uint8_t>(bytes.data(), bytes.size()), reason);
		if (!read)
		{
			REQUIRE_FALSE(reason.empty());
			return;
		}
		// Whatever loads has whole grids of ordinary numbers that light a surface with ordinary light.
		for (const LightProbeGrid& grid : read->Grids)
		{
			REQUIRE(grid.Probes.size() == grid.GetProbeCount());
			REQUIRE(grid.Valid.size() == grid.GetProbeCount());
			for (const ProbeSH& probe : grid.Probes)
			{
				const glm::vec3 light = SH::Irradiance(probe, glm::vec3(0.0f, 1.0f, 0.0f));
				CHECK(std::isfinite(light.r + light.g + light.b));
			}
			CHECK(std::isfinite(grid.GetProbePosition(grid.Counts.x - 1, 0, 0).x));
		}
		// And whole reflection views of a size the renderer takes.
		for (const ReflectionProbeCapture& reflection : read->ReflectionProbes)
		{
			REQUIRE(reflection.Size >= ReflectionProbeCapture::c_MinSize);
			REQUIRE(reflection.Size <= ReflectionProbeCapture::c_MaxSize);
			REQUIRE(reflection.Faces.size() == reflection.GetValueCount());
			CHECK(std::isfinite(reflection.Position.x + reflection.Position.y + reflection.Position.z));
		}
	});
}

TEST_CASE("Fuzz: damaged fonts are loaded or refused, never crash")
{
	// A TrueType font, and a small CFF one (Tools/GenerateTestFonts.py), which most .otf files are.
	const std::vector<Bytes> seeds = {
		ReadFile(BellowsTests::GetSourceDirectory() / "Resources" / "Fonts" / "Inter" / "Inter-Regular.ttf"),
		ReadFile(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / "CFFTest.otf"),
	};
	const std::filesystem::path input = GetFuzzDirectory("Fonts") / "Input.bin";
	// A small atlas keeps each load quick; damage to any glyph's outline is still found, since the
	// font's tables (where most damage lands) are read whatever characters are asked for.
	FontAtlasSettings settings;
	settings.GlyphSize = 12.0f;
	settings.DistanceRange = 2.0f;
	settings.Ranges = { { ' ', ' ' }, { 'A', 'E' }, { 'a', 'e' } };
	RunFuzzer(0xF047u, 400, seeds.size(), [&](Mutator& mutator, size_t seedIndex)
	{
		Bytes bytes = mutator.MutateBytes(seeds[seedIndex]);
		WriteInput(input, bytes.data(), bytes.size());
		const Ref<Font> font = Font::LoadFromMemory(std::move(bytes), "Fuzz", settings);
		if (!font)
			return;
		REQUIRE(std::isfinite(font->GetLineHeight()));
		REQUIRE(std::isfinite(font->GetGlyph('A').Advance));
		REQUIRE(std::isfinite(font->GetKerning('A', 'B')));
	});
}

TEST_CASE("Fuzz: damaged audio files are decoded or refused, never crash")
{
	const std::vector<Bytes> seeds = { MakeWav(), ReadFile(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / "Tone.ogg") };
	const std::filesystem::path input = GetFuzzDirectory("Audio") / "Input.bin";
	// Audio Sources load through miniaudio's decoders, which read a file the same way they read memory.
	RunFuzzer(0xA0D1u, 800, seeds.size(), [&](Mutator& mutator, size_t seedIndex)
	{
		const Bytes bytes = mutator.MutateBytes(seeds[seedIndex]);
		WriteInput(input, bytes.data(), bytes.size());
		ma_decoder decoder;
		if (ma_decoder_init_memory(bytes.data(), bytes.size(), nullptr, &decoder) != MA_SUCCESS)
			return;
		// Read it all, as MA_SOUND_FLAG_DECODE does, up to a minute of 48 kHz stereo: damage can make a
		// file claim to be hours long.
		std::vector<float> samples(4096 * 8);
		ma_uint64 total = 0;
		while (total < 48000ull * 60)
		{
			ma_uint64 read = 0;
			if (ma_decoder_read_pcm_frames(&decoder, samples.data(), 4096, &read) != MA_SUCCESS || read == 0)
				break;
			total += read;
		}
		ma_decoder_uninit(&decoder);
	});
}

TEST_CASE("Fuzz: damaged scenes and prefabs are loaded or refused, never crash")
{
	const std::filesystem::path project = BellowsTests::GetSourceDirectory() / "Projects" / "FeatureTest" / "Assets";
	Json scene = ReadJsonFile(project / "Scenes" / "FeatureTest.bscene");
	// The 2D view's guides, which the sample scene has none of.
	scene["Guides"] = { { "Vertical", { -2.5, 0.0, 8.0 } }, { "Horizontal", { 1.25 } } };
	// An Animator with layers, parameters and blend spaces, which the sample scene has none of.
	Json animated = { { "ID", 4242424242u }, { "Name", "Animated" }, { "Parent", 0 }, { "Transform", scene["Entities"][0]["Transform"] } };
	animated["MeshRenderer"] = { { "Mesh", "Models/Hero.glb" } };
	animated["Animator"] = Json::parse(R"({ "Clip": "Locomotion", "PlayOnStart": true, "Loop": true, "Speed": 1.0,
		"Layers": [ { "Name": "Upper Body", "Clip": "Wave", "Mask": [ "Spine", "Head" ], "Blend": "Additive", "Weight": 0.5, "Loop": true, "Speed": -1.0 } ],
		"Parameters": [ { "Name": "speed", "Value": 1.5 }, { "Name": "direction", "Value": -0.25 }, { "Name": "grounded", "Value": 1, "Type": "Flag" },
			{ "Name": "jump", "Value": 0, "Type": "Trigger" } ],
		"States": [ { "Name": "Idle", "Motion": "Idle", "Speed": 1.0, "Loop": true, "Position": [ 0, 0 ] },
			{ "Name": "Move", "Motion": "Locomotion", "Speed": 1.0, "Loop": true, "Position": [ 200, 0 ] } ],
		"StartState": "Idle", "RootMotion": true, "RootBone": "Hips", "RootMotionY": false, "IKLowerHips": true,
		"ClipSources": [ "Models/Animations.glb" ], "BoneMap": [ { "Source": "mixamorig:Hips", "Target": "Hips" } ],
		"IK": [ { "Name": "Left Foot", "Type": "TwoBone", "Active": true, "Bone": "Ankle", "Target": 0, "TargetPosition": [ 0.0, 0.1, 0.2 ],
			"Weight": 1.0, "Pole": 0, "Ground": true, "GroundRange": 0.5, "AlignToGround": true, "Forward": "+Z", "MaxAngle": 90.0 },
			{ "Name": "Head", "Type": "LookAt", "Bone": "Head", "Forward": "-Y", "MaxAngle": 60.0, "Weight": 0.5 } ],
		"Transitions": [ { "From": "Idle", "To": "Move", "Fade": 0.2, "HasExitTime": false, "ExitTime": 1.0,
			"Conditions": [ { "Parameter": "speed", "Test": "Greater", "Value": 0.1 } ] },
			{ "From": "", "To": "Idle", "Fade": 0.1, "HasExitTime": true, "ExitTime": 0.9,
			"Conditions": [ { "Parameter": "jump", "Test": "Triggered", "Value": 0 }, { "Parameter": "grounded", "Test": "IsTrue", "Value": 0 } ] } ],
		"BlendSpaces": [ { "Name": "Locomotion", "TwoD": true, "ParameterX": "speed", "ParameterY": "direction",
			"Points": [ { "Clip": "Idle", "X": 0.0, "Y": 0.0 }, { "Clip": "Run", "X": 4.0, "Y": 1.0 } ] } ] })");
	scene["Entities"].push_back(animated);
	// A path, with smooth and Bezier points, and a follower on it, which the sample scene has none of.
	scene["Entities"].push_back(Json::parse(R"({ "ID": 4343434343, "Name": "Track", "Parent": 0, "Path": { "Closed": true, "Points": [
		{ "Position": [0, 0, 0], "Mode": "smooth" }, { "Position": [4, 0, 2], "Mode": "bezier", "In": [-1, 0, 0], "Out": [1, 0, 0.5] },
		{ "Position": [8, 1, 0] } ] },
		"PathMesh": { "Mode": "extrude", "Shape": "custom", "Width": 3.0, "Depth": 0.5, "Radius": 0.3, "Sides": 10,
			"CustomShape": [[-1, 0], [-1, 0.2], [1, 0.2], [1, 0]], "Offset": [0, 0.02], "Spacing": 0.5, "Mesh": "", "Material": "",
			"TileLength": 2.0, "CastShadows": true, "Visible": true, "Collider": true },
		"PathSpawner": { "Item": "prefab", "Mesh": "Builtin/Cube", "Material": "", "Prefab": "Wheel.bprefab", "Spacing": 2.0,
			"StartOffset": 0.5, "Side": "both", "SideDistance": 1.5, "FacePath": true, "RotationJitter": 20.0, "ScaleJitter": 0.1,
			"PositionJitter": 0.2, "Seed": 5, "CastShadows": true, "Visible": true } })"));
	scene["Entities"].push_back(Json::parse(R"({ "ID": 4343434344, "Name": "Cart", "Parent": 0, "PathFollower": { "Path": 4343434343,
		"Speed": -1.5, "EndMode": "ping_pong", "Facing": "forward_2d", "StartDistance": 2.0, "Playing": true } })"));
	// A camera with screen effects, their settings and textures, which the sample scene has none of.
	scene["Entities"].push_back(Json::parse(R"({ "ID": 4343434345, "Name": "Effects Camera", "Parent": 0, "Camera": { "Primary": false },
		"ScreenEffects": { "Effects": [
			{ "Enabled": true, "Shader": "Shaders/Screen Tint.bshader", "ShaderValues": { "tint": [1.0, 0.5, 0.25], "amount": 0.5 },
				"ShaderTextures": { "overlay": "Textures/GroundTiles.png" } },
			{ "Enabled": false, "Shader": "Shaders/Missing.bshader" }, {} ] } })"));
	// A sprite with a custom shader, its settings and a texture, which the sample scene has none of.
	scene["Entities"].push_back(Json::parse(R"({ "ID": 4343434346, "Name": "Glinting Sprite", "Parent": 0,
		"SpriteRenderer": { "Texture": "Textures/GroundTiles.png", "Shader": "Shaders/Sprite Glint.bshader",
			"ShaderValues": { "speed": 2.0, "glint_color": [1.0, 0.0, 0.0, 1.0] }, "ShaderTextures": { "streaks": "Textures/GroundTiles.png" } } })"));
	const Json prefab = ReadJsonFile(project / "Prefabs" / "Ball.bprefab");
	// An asset folder of its own, so references in a damaged scene find nothing to load.
	const std::filesystem::path assets = GetFuzzDirectory("Scenes");
	AssetManager::SetAssetDirectory(assets);

	// Linked prefab copies (format 2): a wheel, a car holding two wheels, and a variant of the car; the
	// scene places the car and the variant with overrides, added entities and removed parts.
	const Json wheel = Json::parse(R"({ "Prefab": "Wheel", "Version": 2, "Entities": [
		{ "ID": 1, "Name": "Wheel", "Parent": 0, "SphereCollider": { "Radius": 0.4, "Offset": [0, 0, 0] } },
		{ "ID": 2, "Name": "Hub", "Parent": 1, "Beam": { "Target": 1 } } ] })");
	const Json car = Json::parse(R"({ "Prefab": "Car", "Version": 2, "Entities": [
		{ "ID": 10, "Name": "Car", "Parent": 0, "PointLight": { "Intensity": 2.0 } },
		{ "ID": 11, "Parent": 10, "Instance": { "Prefab": "Wheel.bprefab",
			"Overrides": [ { "Target": [], "Component": "Transform", "Key": "Translation", "Value": [0, 0, 1] } ] } },
		{ "ID": 12, "Parent": 10, "Instance": { "Prefab": "Wheel.bprefab", "Removed": [ [2] ] } } ] })");
	const Json variant = Json::parse(R"({ "Prefab": "Car Variant", "Version": 2, "Base": "Car.bprefab",
		"Overrides": [ { "Target": [], "Component": "PointLight", "Key": "Intensity", "Value": 0.5 },
			{ "Target": [11, 2], "RemoveComponent": "Beam" }, { "Target": [12], "Key": "Name", "Value": "Back" } ],
		"Added": [ { "ID": 30, "Name": "Crate", "Parent": 10, "BoxCollider": {} } ] })");
	for (const auto& [name, json] : { std::pair{ "Wheel.bprefab", &wheel }, std::pair{ "Car.bprefab", &car }, std::pair{ "Car Variant.bprefab", &variant } })
	{
		const std::string text = json->dump();
		WriteInput(assets / name, text.data(), text.size());
	}
	scene["Entities"].push_back(Json::parse(R"({ "ID": 5000, "Name": "Car", "Parent": 0, "Instance": { "Prefab": "Car.bprefab",
		"Overrides": [ { "Target": [11], "Component": "SphereCollider", "Key": "Radius", "Value": 0.7 },
			{ "Target": [11, 2], "Key": "Parent", "Value": 12 }, { "Target": [], "AddComponent": "BoxCollider", "Value": {} } ],
		"Added": [ { "ID": 5001, "Name": "Flag", "Parent": 5000 },
			{ "ID": 5002, "Parent": 5001, "Instance": { "Prefab": "Wheel.bprefab" } } ],
		"Removed": [ [12] ] } })"));
	scene["Entities"].push_back(Json::parse(R"({ "ID": 6000, "Name": "Loaded Car", "Parent": 0, "Instance": { "Prefab": "Car Variant.bprefab",
		"Overrides": [ { "Target": [30], "Component": "Transform", "Key": "Scale", "Value": [2, 2, 2] } ] } })"));

	RunFuzzer(0x5CE7u, 300, 4, [&](Mutator& mutator, size_t target)
	{
		Ref<Scene> loaded = CreateRef<Scene>("Fuzz");
		if (target == 0)
		{
			const std::string text = mutator.MutateJson(scene);
			WriteInput(assets / "Input.bscene", text.data(), text.size());
			SceneSerializer::Deserialize(*loaded, assets / "Input.bscene");
		}
		else if (target == 1)
		{
			const std::string text = mutator.MutateJson(prefab);
			WriteInput(assets / "Input.bprefab", text.data(), text.size());
			SceneSerializer::InstantiatePrefab(*loaded, "Input.bprefab");
		}
		else
		{
			// A damaged car holding wheels, or a damaged variant of the car (which may name itself).
			const std::string text = mutator.MutateJson(target == 2 ? car : variant);
			WriteInput(assets / "Input Linked.bprefab", text.data(), text.size());
			SceneSerializer::InstantiatePrefab(*loaded, "Input Linked.bprefab");
		}
		// Whatever loaded can be saved again and updated.
		const Json saved = SceneSerializer::SerializeToJson(*loaded);
		REQUIRE(saved.is_object());
		loaded->OnUpdateEditor(1.0f / 60.0f);
	});
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("Fuzz: damaged materials, themes, import settings, project files and player settings are read or refused, never crash")
{
	const std::filesystem::path source = BellowsTests::GetSourceDirectory() / "Projects" / "FeatureTest";
	const Json material = ReadJsonFile(source / "Assets" / "Materials" / "Crate.bmat");
	const Json project = ReadJsonFile(source / "FeatureTest.bproject");
	const Json theme = Json::parse(WriteUITheme(GetDefaultUITheme()));
	Json importSettings;
	importSettings["Version"] = 1;
	importSettings["FrontFaces"] = "+Z";
	importSettings["Clips"]["Walk"]["Events"] = Json::array({ { { "Time", 0.25 }, { "Name", "footstep" } }, { { "Time", 0.75 }, { "Name", "footstep" } } });
	importSettings["Clips"]["Attack"]["Events"] = Json::array({ { { "Time", 0.4 }, { "Name", "hit" } } });
	// A player's own files in their user folder: accessibility choices and rebound controls.
	AccessibilitySettings chosen;
	chosen.TextScale = 1.5f;
	chosen.ColorBlind = ColorBlindMode::Tritanopia;
	chosen.ReduceMotion = true;
	const Json accessibility = chosen.ToJson();
	Json controls;
	controls["Actions"]["jump"] = Json::array({ "Key:E", "Gamepad:B" });
	controls["Actions"]["fire"] = Json::array({ "Mouse:Right" });
	const InputActionMap projectActions = InputMap::GetDefaultActions();
	const InputActionMap actionsBefore = InputMap::GetActions();

	// Loading a project makes it the active one; the project active before comes back at the end, so
	// tests run after this one (a screenshot's folder is named after the active project) don't see it.
	const Ref<Project> previousProject = Project::GetActive();
	const std::filesystem::path folder = GetFuzzDirectory("Settings");
	AssetManager::SetAssetDirectory(folder);
	RunFuzzer(0x5E77u, 800, 6, [&](Mutator& mutator, size_t target)
	{
		switch (target)
		{
			case 0:
			{
				const std::string text = mutator.MutateJson(material);
				WriteInput(folder / "Input.bmat", text.data(), text.size());
				AssetManager::LoadMaterialFile(folder / "Input.bmat");
				break;
			}
			case 1:
			{
				const std::string text = mutator.MutateJson(theme);
				WriteInput(folder / "Input.btheme", text.data(), text.size());
				std::string error, warnings;
				ParseUITheme(text, &error, &warnings);
				break;
			}
			case 2:
			{
				const std::string text = mutator.MutateJson(importSettings);
				WriteInput(folder / "Model.glb.bimport", text.data(), text.size());
				if (const std::optional<MeshImportSettings> read = MeshImportSettings::Load(folder / "Model.glb"))
				{
					CHECK(read->Clips.size() <= MeshImportSettings::MaxClips);
					for (const auto& [name, clip] : read->Clips)
					{
						CHECK((!name.empty() && clip.Events.size() <= AnimationEvent::MaxEvents));
						for (const AnimationEvent& event : clip.Events)
							CHECK((!event.Name.empty() && std::isfinite(event.Time)));
					}
				}
				break;
			}
			case 3:
			{
				const std::string text = mutator.MutateJson(accessibility);
				WriteInput(folder / "Accessibility.json", text.data(), text.size());
				const AccessibilitySettings defaults;
				Accessibility::BeginPlay(defaults, folder / "Accessibility.json");
				AccessibilitySettings clamped = Accessibility::Get();
				clamped.Clamp();
				CHECK(clamped == Accessibility::Get());
				Accessibility::EndPlay(defaults);
				break;
			}
			case 4:
			{
				const std::string text = mutator.MutateJson(controls);
				WriteInput(folder / "Controls.json", text.data(), text.size());
				PlayerControls::BeginPlay(projectActions, folder / "Controls.json");
				// The player's file only changes the project's actions: it never adds one.
				for (const auto& [action, bindings] : InputMap::GetActions())
					CHECK(projectActions.contains(action));
				PlayerControls::EndPlay(projectActions);
				break;
			}
			default:
			{
				const std::string text = mutator.MutateJson(project);
				WriteInput(folder / "Input.bproject", text.data(), text.size());
				Project::Load(folder / "Input.bproject");
				break;
			}
		}
	});
	InputMap::SetActions(actionsBefore);
	Project::SetActive(previousProject);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("Fuzz: damaged tilesets and tile cell runs are read or refused, never crash")
{
	TileSet tiles;
	tiles.SetTexturePath("Tiles/Ground.png");
	tiles.SetTileSize({ 16, 16 });
	tiles.SetMargin({ 1, 1 });
	tiles.SetSpacing({ 2, 2 });
	for (int tile : { 0, 3, 17, 40 })
		tiles.SetCollision(tile, TileCollision::Solid);
	tiles.SetCollision(9, TileCollision::Platform);
	TileTerrain ground;
	ground.Name = "Ground";
	tiles.AddTerrain(ground);
	TileTerrain water;
	water.Name = "Water";
	water.Mode = TerrainMode::Sides;
	tiles.AddTerrain(water);
	tiles.SetTerrainBits(5, { 0, TerrainBits::N | TerrainBits::NE | TerrainBits::E });
	tiles.SetTerrainBits(6, { 1, TerrainBits::S });
	tiles.SetAnimation(9, { { 9, 10, 11 }, 5.0f });
	const Json tileSet = tiles.ToJson();
	TileCells cells;
	TileMapSystem::Fill(cells, { -3, -1 }, { 6, 0 }, 4);
	cells.Set({ 40, 12 }, 1023);
	const std::vector<std::string> runs = TileMapSystem::SaveCells(cells);

	const std::filesystem::path folder = GetFuzzDirectory("TileSets");
	AssetManager::SetAssetDirectory(folder);
	RunFuzzer(0x711Eu, 600, 2, [&](Mutator& mutator, size_t target)
	{
		if (target == 0)
		{
			const std::string text = mutator.MutateJson(tileSet);
			WriteInput(folder / "Input.btileset", text.data(), text.size());
			if (const Ref<TileSet> read = AssetManager::LoadTileSetFile(folder / "Input.btileset"))
			{
				// Whatever was read cuts any image into tiles within it.
				for (glm::ivec2 image : { glm::ivec2(64, 64), glm::ivec2(1, 1), glm::ivec2(16384, 3) })
				{
					const int count = read->GetTileCount(image);
					for (int tile : { 0, count - 1, count, TileSet::MaxTiles - 1 })
					{
						if (const std::optional<glm::ivec4> rect = read->GetTileRect(tile, image))
							CHECK((rect->x >= 0 && rect->y >= 0 && rect->x + rect->z <= image.x && rect->y + rect->w <= image.y));
					}
				}
				// Its terrains and animations hold together: tiles name terrains it has, frames are tiles,
				// and painting each terrain works.
				CHECK(read->GetTerrains().size() <= TileSet::MaxTerrains);
				for (const auto& [tile, bits] : read->GetAllTerrainBits())
					CHECK((bits.Terrain >= 0 && static_cast<size_t>(bits.Terrain) < read->GetTerrains().size()));
				for (const auto& [tile, animation] : read->GetAnimations())
				{
					CHECK((!animation.Frames.empty() && animation.Frames.size() <= TileAnimation::MaxFrames));
					const int shown = read->GetShownTile(tile, 123.456);
					CHECK((shown >= 0 && shown < TileSet::MaxTiles));
				}
				for (size_t terrain = 0; terrain < read->GetTerrains().size(); terrain++)
				{
					TileCells painted;
					const std::vector<glm::ivec2> block = { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 1 } };
					TileMapSystem::PaintTerrain(painted, *read, block, static_cast<int>(terrain));
					TileMapSystem::PaintTerrain(painted, *read, std::vector<glm::ivec2> { { 0, 0 } }, -1);
				}
			}
		}
		else
		{
			const std::string& run = runs[mutator.Below(runs.size())];
			const Bytes bytes = mutator.MutateBytes(Bytes(run.begin(), run.end()));
			const std::string text(bytes.begin(), bytes.end());
			WriteInput(folder / "Input.cells", text.data(), text.size());
			TileCells read;
			if (TileMapSystem::LoadCellRun(text, read))
			{
				for (const auto& [key, tile] : read)
					CHECK((TileCells::IsInRange({ key.second, key.first }) && tile >= 0 && tile < TileSet::MaxTiles));
			}
			else
				CHECK(read.IsEmpty());
		}
	});
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("Fuzz: damaged sprite frames are read or refused, never crash, and what's read plays")
{
	SpriteFrames frames;
	SpriteClip run;
	run.Name = "Run";
	run.Texture = "Sprites/Hero.png";
	run.Grid.CellSize = { 24, 32 };
	run.Grid.Margin = { 1, 1 };
	run.Grid.Spacing = { 2, 2 };
	run.Fps = 12.0f;
	for (int cell = 0; cell < 6; cell++)
		run.Frames.push_back({ "", cell, cell == 3 ? 2.0f : 1.0f, cell % 3 == 1 ? "footstep" : "" });
	frames.AddClip(run);
	SpriteClip hit;
	hit.Name = "Hit";
	hit.Loop = false;
	hit.Frames.push_back({ "Sprites/Hit 1.png", 0, 1.0f });
	hit.Frames.push_back({ "Sprites/Hit 2.png", 0, 0.5f });
	frames.AddClip(hit);
	const Json json = frames.ToJson();

	const std::filesystem::path folder = GetFuzzDirectory("SpriteFrames");
	AssetManager::SetAssetDirectory(folder);
	RunFuzzer(0x5F2Au, 600, 1, [&](Mutator& mutator, size_t)
	{
		const std::string text = mutator.MutateJson(json);
		WriteInput(folder / "Input.bspriteframes", text.data(), text.size());
		const Ref<SpriteFrames> read = AssetManager::LoadSpriteFramesFile(folder / "Input.bspriteframes");
		if (!read)
			return;
		CHECK(read->GetClips().size() <= SpriteFrames::MaxClips);
		for (const SpriteClip& clip : read->GetClips())
		{
			CHECK((!clip.Name.empty() && clip.Frames.size() <= SpriteClip::MaxFrames));
			CHECK((clip.Fps >= SpriteClip::MinFps && clip.Fps <= SpriteClip::MaxFps));
			// Whatever was read plays forward and backward, and its cells stay inside any image.
			for (float speed : { 1.0f, -3.0f })
			{
				SpriteAnimation::PlayState state;
				SpriteAnimation::Start(clip, state, 0, speed);
				std::vector<int> shown;
				SpriteAnimation::Advance(clip, state, 12.345f, speed, &shown);
				CHECK((clip.Frames.empty() || (state.Frame >= 0 && static_cast<size_t>(state.Frame) < clip.Frames.size())));
				CHECK(shown.size() <= 2 * clip.Frames.size() + 3);
				for (const int frame : shown)
					CHECK((frame >= 0 && static_cast<size_t>(frame) < clip.Frames.size()));
			}
			for (const SpriteFrame& frame : clip.Frames)
			{
				CHECK(frame.Event.size() <= SpriteFrame::MaxEventLength);
				if (const std::optional<glm::ivec4> rect = clip.Grid.GetCellRect(frame.Cell, { 200, 100 }, 1 << 20))
					CHECK((rect->x >= 0 && rect->y >= 0 && rect->x + rect->z <= 200 && rect->y + rect->w <= 100));
			}
		}
	});
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("Fuzz: damaged timelines are read or refused, never crash, and what's read samples in range")
{
	Timeline timeline;
	timeline.SetLength(4.0f);
	timeline.SetLooping(true);
	TimelineTrack door;
	door.Target = "Door/Panel";
	door.Property = "position";
	door.Keys = { { 0.0f, { 0.0f, 1.0f, 0.0f, 0.0f } }, { 1.5f, { 2.0f, 1.0f, 0.0f, 0.0f }, "in out" }, { 3.0f, { 2.0f, 3.0f, 0.0f, 0.0f }, "hold" } };
	timeline.AddTrack(door);
	TimelineTrack events;
	events.Type = TimelineTrackType::Event;
	events.Keys = { { 0.5f, {}, "", "open" }, { 2.0f, {}, "", "slam" } };
	timeline.AddTrack(events);
	TimelineTrack clips;
	clips.Type = TimelineTrackType::Clip;
	clips.Target = "Guard";
	clips.Keys = { { 1.0f, {}, "", "Walk", 0.3f } };
	timeline.AddTrack(clips);
	const Json json = timeline.ToJson();

	const std::filesystem::path folder = GetFuzzDirectory("Timeline");
	AssetManager::SetAssetDirectory(folder);
	RunFuzzer(0x71E5u, 600, 1, [&](Mutator& mutator, size_t)
	{
		const std::string text = mutator.MutateJson(json);
		WriteInput(folder / "Input.btimeline", text.data(), text.size());
		const Ref<Timeline> read = AssetManager::LoadTimelineFile(folder / "Input.btimeline");
		if (!read)
			return;
		CHECK((read->GetLength() >= Timeline::MinLength && read->GetLength() <= Timeline::MaxLength));
		CHECK(read->GetTracks().size() <= Timeline::MaxTracks);
		std::vector<size_t> passed;
		for (const TimelineTrack& track : read->GetTracks())
		{
			CHECK(track.Keys.size() <= TimelineTrack::MaxKeys);
			CHECK(track.Target.size() <= TimelineTrack::MaxPathLength);
			for (size_t key = 0; key < track.Keys.size(); key++)
			{
				CHECK((track.Keys[key].Time >= 0.0f && track.Keys[key].Time <= read->GetLength()));
				CHECK((key == 0 || track.Keys[key - 1].Time <= track.Keys[key].Time));
			}
			// Whatever was read samples to ordinary numbers anywhere, and passes each key once over the whole.
			for (float at : { -1.0f, 0.0f, 0.7f, read->GetLength(), 1e30f })
			{
				const glm::vec4 value = Timeline::Sample(track, at);
				CHECK((std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) && std::isfinite(value.w)));
			}
			passed.clear();
			Timeline::KeysPassed(track, 0.0f, read->GetLength(), true, passed);
			CHECK(passed.size() == track.Keys.size());
		}
	});
	AssetManager::SetAssetDirectory({});
}

namespace {

	// Pieces of ForgeScript that open, close or join its blocks, brackets, text and comments, so a
	// damaged script has an extra 'end', an 'if' with no 'then', or a bracket, quote or comment left open.
	constexpr std::array<std::string_view, 56> c_ForgeScriptPieces = {
		"end", "if", "then", "else", "else if", "otherwise", "function", "phrase", "kind", "when", "wait",
		"wait for", "repeat", "times", "forever", "for each", "in", "do", "while", "until", "match", "is",
		"try", "catch", "finally", "start", "trigger", "set", "to", "add", "every", "after", "property",
		"keep", "contract", "follows", "choices", "test", "use", "return", "my", "(", ")", "[", "]", "{", "}",
		",", ".", ":", "\"", "\"\"\"", "#[", "]#", "...", "\t"
	};

	constexpr size_t c_MaxScriptSize = 1024 * 1024;

	std::vector<std::string> SplitLines(const std::string& text)
	{
		std::vector<std::string> lines;
		size_t start = 0;
		while (start <= text.size())
		{
			const size_t end = text.find('\n', start);
			if (end == std::string::npos)
			{
				lines.push_back(text.substr(start));
				break;
			}
			lines.push_back(text.substr(start, end - start));
			start = end + 1;
		}
		return lines;
	}

	std::string JoinLines(const std::vector<std::string>& lines)
	{
		std::string text;
		for (size_t i = 0; i < lines.size(); i++)
		{
			if (i > 0)
				text += '\n';
			text += lines[i];
		}
		return text;
	}

	std::string_view PickPiece(Mutator& mutator) { return c_ForgeScriptPieces[mutator.Below(c_ForgeScriptPieces.size())]; }

	// Damages a script the way typing, a bad paste or a cut-off file would: lines lost, repeated, swapped
	// or taken from another script, ForgeScript's own words and brackets put where they don't belong,
	// nesting past the limits, and very long scripts. Then, sometimes, bytes too (bad UTF-8, a NUL).
	std::string MutateScript(Mutator& mutator, const std::vector<std::string>& seeds, size_t seedIndex)
	{
		std::vector<std::string> lines = SplitLines(seeds[seedIndex]);
		const size_t changes = 1 + mutator.Below(6);
		for (size_t change = 0; change < changes; change++)
		{
			const size_t at = mutator.Below(lines.size());
			switch (mutator.Below(9))
			{
				case 0:		// Lose a run of lines
				{
					const size_t count = std::min(lines.size() - at, 1 + mutator.Below(12));
					lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(at), lines.begin() + static_cast<std::ptrdiff_t>(at + count));
					break;
				}
				case 1:		// Repeat a line
					lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(at), lines[at]);
					break;
				case 2:		// Swap two lines
					std::swap(lines[at], lines[mutator.Below(lines.size())]);
					break;
				case 3:		// A line from another script
				{
					const std::vector<std::string> other = SplitLines(seeds[mutator.Below(seeds.size())]);
					lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(at), other[mutator.Below(other.size())]);
					break;
				}
				case 4:		// A word or mark inside a line
				{
					std::string& line = lines[at];
					const size_t column = mutator.Below(line.size() + 1);
					line.insert(column, " " + std::string(PickPiece(mutator)) + " ");
					break;
				}
				case 5:		// Cut a line short
					lines[at].resize(mutator.Below(lines[at].size() + 1));
					break;
				case 6:		// Nesting past what the compiler allows (256 levels)
				{
					static constexpr std::array<std::string_view, 6> c_Openers = { "(", "[", "{", "-", "not ", "if true then\n" };
					const std::string_view opener = c_Openers[mutator.Below(c_Openers.size())];
					std::string nested = "set deep to ";
					const size_t depth = 64 + mutator.Below(1200);
					for (size_t i = 0; i < depth; i++)
						nested += opener;
					nested += "1";
					lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(at), nested);
					break;
				}
				case 7:		// A very long script, or a very long line
				{
					if (mutator.OneIn(2))
					{
						const std::string line = lines[at];
						const size_t copies = 100 + mutator.Below(2000);
						lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(at), copies, line);
					}
					else
						lines[at] += " " + std::string(1 + mutator.Below(70000), 'x');
					break;
				}
				default:	// A whole line of pieces
				{
					std::string line;
					const size_t count = 1 + mutator.Below(8);
					for (size_t i = 0; i < count; i++)
						line += std::string(PickPiece(mutator)) + " ";
					lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(at), line);
					break;
				}
			}
			if (lines.empty())
				lines.emplace_back();
		}

		std::string text = JoinLines(lines);
		if (mutator.OneIn(3))
		{
			const Bytes bytes = mutator.MutateBytes(Bytes(text.begin(), text.end()));
			text.assign(bytes.begin(), bytes.end());
		}
		// Changes can stack into a script of a hundred megabytes, which only makes a run slow. A megabyte
		// is over 25 times the longest script in this repository (FeatureTest.forge, 39 KB).
		if (text.size() > c_MaxScriptSize)
			text.resize(c_MaxScriptSize);
		return text;
	}

	// Sends one message to the language server. Whatever comes back must be JSON it can write out.
	std::vector<ForgeScript::Json> SendToServer(ForgeScript::LanguageServer& server, const ForgeScript::Json& message)
	{
		std::vector<ForgeScript::Json> replies = server.Handle(message);
		for (const ForgeScript::Json& reply : replies)
			CHECK_FALSE(reply.Dump().empty());
		return replies;
	}

	// A request with an id, or with id 0 a notification, which gets no reply.
	ForgeScript::Json MakeMessage(int id, const char* method, ForgeScript::Json params)
	{
		ForgeScript::Json message;
		message.Set("jsonrpc", "2.0");
		if (id > 0)
			message.Set("id", id);
		message.Set("method", method);
		message.Set("params", std::move(params));
		return message;
	}

	// A place in the script: usually inside it, sometimes past its end, before its start or far away.
	ForgeScript::Json MakePosition(Mutator& mutator, size_t lineCount)
	{
		ForgeScript::Json position;
		switch (mutator.Below(8))
		{
			case 0:		position.Set("line", -1).Set("character", 0); break;
			case 1:		position.Set("line", 1e12).Set("character", 1e12); break;
			case 2:		position.Set("line", static_cast<int>(lineCount)).Set("character", 5); break;
			default:	position.Set("line", static_cast<int>(mutator.Below(lineCount))).Set("character", static_cast<int>(mutator.Below(90))); break;
		}
		return position;
	}

	// One request of every kind an editor sends about a place in a script.
	ForgeScript::Json MakeEditorRequest(Mutator& mutator, int id, const std::string& uri, size_t lineCount, const ForgeScript::Json& diagnostics)
	{
		static constexpr std::array<const char*, 10> c_Methods = {
			"textDocument/completion", "textDocument/hover", "textDocument/definition", "textDocument/signatureHelp",
			"textDocument/references", "textDocument/prepareRename", "textDocument/rename", "textDocument/documentSymbol",
			"textDocument/formatting", "textDocument/codeAction"
		};
		static constexpr std::array<const char*, 6> c_NewNames = { "renamed", "", "end", "two words", "x(", "_hidden" };

		const char* method = c_Methods[mutator.Below(c_Methods.size())];
		ForgeScript::Json params;
		params.Set("textDocument", ForgeScript::Json().Set("uri", uri));
		params.Set("position", MakePosition(mutator, lineCount));
		const std::string_view name = method;
		if (name == "textDocument/references")
			params.Set("context", ForgeScript::Json().Set("includeDeclaration", mutator.OneIn(2)));
		else if (name == "textDocument/rename")
			params.Set("newName", c_NewNames[mutator.Below(c_NewNames.size())]);
		else if (name == "textDocument/formatting")
			params.Set("options", ForgeScript::Json().Set("tabSize", 4).Set("insertSpaces", mutator.OneIn(2)));
		else if (name == "textDocument/codeAction")
		{
			ForgeScript::Json range;
			range.Set("start", MakePosition(mutator, lineCount)).Set("end", MakePosition(mutator, lineCount));
			params.Set("range", std::move(range));
			params.Set("context", ForgeScript::Json().Set("diagnostics", diagnostics));
		}
		return MakeMessage(id, method, std::move(params));
	}

	// The diagnostics the server published, so a code action asks for the quick fixes of real ones.
	ForgeScript::Json CollectDiagnostics(const std::vector<ForgeScript::Json>& replies)
	{
		ForgeScript::Json diagnostics = ForgeScript::Json(ForgeScript::Json::Array());
		for (const ForgeScript::Json& reply : replies)
		{
			if (reply.Get("method").IsString() && reply.GetString("method") == "textDocument/publishDiagnostics")
			{
				for (const ForgeScript::Json& diagnostic : reply.Get("params").Get("diagnostics").AsArray())
					diagnostics.Add(diagnostic);
			}
		}
		return diagnostics;
	}

	// Plays a short editor session on the damaged script: open, a few requests anywhere in it, an edit
	// to another damaged script, a damaged message now and then, and close.
	void RunLanguageServerSession(Mutator& mutator, const std::filesystem::path& apiFile, const std::filesystem::path& scriptPath,
		const std::string& text, const std::string& editedText)
	{
		ForgeScript::LanguageServer server(ForgeScript::LanguageServer::Options { apiFile });
		REQUIRE(server.GetApiError().empty());
		const std::string uri = ForgeScript::LanguageServer::PathToUri(scriptPath);
		int id = 1;

		SendToServer(server, MakeMessage(id++, "initialize", ForgeScript::Json().Set("capabilities", ForgeScript::Json(ForgeScript::Json::Object()))));
		SendToServer(server, MakeMessage(0, "initialized", ForgeScript::Json(ForgeScript::Json::Object())));

		ForgeScript::Json document;
		document.Set("uri", uri).Set("languageId", "forgescript").Set("version", 1).Set("text", text);
		const ForgeScript::Json diagnostics = CollectDiagnostics(SendToServer(server, MakeMessage(0, "textDocument/didOpen", ForgeScript::Json().Set("textDocument", document))));
		size_t lineCount = SplitLines(text).size();

		const size_t requests = 2 + mutator.Below(5);
		for (size_t i = 0; i < requests; i++)
			SendToServer(server, MakeEditorRequest(mutator, id++, uri, lineCount, diagnostics));

		ForgeScript::Json change;
		change.Set("textDocument", ForgeScript::Json().Set("uri", uri).Set("version", 2));
		change.Set("contentChanges", ForgeScript::Json(ForgeScript::Json::Array()).Add(ForgeScript::Json().Set("text", editedText)));
		const ForgeScript::Json changedDiagnostics = CollectDiagnostics(SendToServer(server, MakeMessage(0, "textDocument/didChange", std::move(change))));
		lineCount = SplitLines(editedText).size();
		SendToServer(server, MakeEditorRequest(mutator, id++, uri, lineCount, changedDiagnostics));

		// A damaged message: the server must answer a bad one with an error, never crash on it.
		if (mutator.OneIn(3))
		{
			const std::string request = MakeEditorRequest(mutator, id++, uri, lineCount, changedDiagnostics).Dump();
			const Bytes damaged = mutator.MutateBytes(Bytes(request.begin(), request.end()));
			ForgeScript::Json message;
			std::string error;
			if (ForgeScript::Json::Parse(std::string_view(reinterpret_cast<const char*>(damaged.data()), damaged.size()), message, error))
				SendToServer(server, message);
		}

		SendToServer(server, MakeMessage(0, "textDocument/didClose", ForgeScript::Json().Set("textDocument", ForgeScript::Json().Set("uri", uri))));
		SendToServer(server, MakeMessage(id++, "shutdown", ForgeScript::Json(ForgeScript::Json::Object())));
		SendToServer(server, MakeMessage(0, "exit", ForgeScript::Json(ForgeScript::Json::Object())));
		CHECK(server.ExitRequested());
	}

}

// The damaged scripts must not depend on the language server session after each one. Two runs here
// damage requests of different lengths, as two build folders make (the script's path is in each
// request), so their sessions take different numbers of draws; the scripts' mutators stay together.
TEST_CASE("ForgeScript fuzz: a session drawing more or less leaves the next scripts the same")
{
	constexpr uint32_t c_Seed = 0xF0E6u;
	Mutator first(c_Seed), second(c_Seed);
	const Bytes shorter(219, 'a'), longer(226, 'a');
	for (int round = 0; round < 2000; round++)
	{
		Mutator firstSession = first.Fork();
		Mutator secondSession = second.Fork();
		firstSession.MutateBytes(shorter);
		secondSession.MutateBytes(longer);
		REQUIRE(first.Below(1u << 30) == second.Below(1u << 30));
	}
}

TEST_CASE("Fuzz: damaged ForgeScript scripts are checked, formatted and served to editors, never crash")
{
	const std::filesystem::path source = BellowsTests::GetSourceDirectory();
	const std::filesystem::path folder = GetFuzzDirectory("ForgeScript");

	// Every script in ForgeScript's own tests, its examples and the sample projects: together they use
	// every statement, phrase and built-in the language has, and the engine's phrases with the API file.
	// Sorted, since folders list in a different order on each system, and with Windows' line ends taken
	// out, since Git may check scripts out with them: a seed must make the same inputs everywhere.
	std::vector<std::filesystem::path> scripts;
	for (const std::filesystem::path& directory : { source / "ForgeScript" / "Tests" / "Scripts", source / "ForgeScript" / "Examples" / "Scripts",
		source / "Projects" / "FeatureTest" / "Assets" / "Scripts", source / "Projects" / "FeatureTest2D" / "Assets" / "Scripts" })
	{
		for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(directory))
		{
			if (entry.path().extension() == ".forge")
				scripts.push_back(entry.path());
		}
	}
	std::sort(scripts.begin(), scripts.end());
	std::vector<std::string> seeds;
	for (const std::filesystem::path& script : scripts)
	{
		std::optional<std::string> text = FileSystem::ReadTextFile(script);
		REQUIRE(text);
		text->erase(std::remove(text->begin(), text->end(), '\r'), text->end());
		seeds.push_back(*text);
	}
	REQUIRE(seeds.size() >= 60);

	// The scripts some tests 'use', next to the input, so 'use' finds them and reads them too.
	REQUIRE(FileSystem::CreateDirectories(folder / "modules"));
	for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(source / "ForgeScript" / "Tests" / "Scripts" / "modules"))
	{
		const std::optional<std::string> module = FileSystem::ReadTextFile(entry.path());
		REQUIRE(module);
		WriteInput(folder / "modules" / entry.path().filename(), module->data(), module->size());
	}

	const std::filesystem::path apiFile = source / "Resources" / "forgescript-api.json";
	const std::filesystem::path scriptPath = folder / "Input.forge";
	// Scripts name their files in UTF-8, so a user folder with accents reaches the compiler intact.
	const std::string fileName = ForgeScript::GenericPathToUtf8(scriptPath);

	RunFuzzer(0xF0E6u, 300, seeds.size(), [&](Mutator& mutator, size_t seedIndex)
	{
		const std::string text = MutateScript(mutator, seeds, seedIndex);
		const std::string editedText = MutateScript(mutator, seeds, mutator.Below(seeds.size()));
		WriteInput(scriptPath, text.data(), text.size());
		WriteInput(folder / "Edited.forge", editedText.data(), editedText.size());

		// The compiler, the way a game loads a script (stopping at the first mistake) and the way checkers
		// read one (every mistake, then the warnings and which name each use means).
		{
			ForgeScript::VM vm;
			ForgeScript::CompileError firstMistake;
			const bool clean = vm.Check(text, fileName, firstMistake);
			const std::vector<ForgeScript::CompileError> mistakes = vm.FindMistakes(text, fileName);
			CHECK(clean == mistakes.empty());
			vm.FindWarnings(text, fileName);
			vm.FindNameUses(text, fileName);
		}

		// The formatter: it leaves a script it can't read alone, and formats any other script the same way
		// twice. Formatting changes no meaning, so a script without mistakes has none afterwards.
		const ForgeScript::FormatResult formatted = ForgeScript::FormatScript(text);
		if (formatted.Error.empty())
		{
			CHECK_FALSE(ForgeScript::FormatScript(formatted.Text).Changed);
			ForgeScript::VM vm;
			if (vm.FindMistakes(text, fileName).empty())
				CHECK(vm.FindMistakes(formatted.Text, fileName).empty());
		}
		else
			CHECK(formatted.Text == text);

		// The session draws from its own mutator. Its requests carry the script's path, which differs
		// between build folders and systems, and the compiler's diagnostics, which differ where a build's
		// bigger stack frames reach the stack limit sooner. Damaging a request then takes a different
		// number of draws, which would change every script after it.
		Mutator sessionMutator = mutator.Fork();
		RunLanguageServerSession(sessionMutator, apiFile, scriptPath, text, editedText);
	});
}

TEST_CASE("Fuzz: damaged effects are read or refused, and what's read plays without crashing")
{
	Scene maker("Maker");
	Entity root = maker.CreateEntity("Burst");
	Entity sparks = maker.CreateChildEntity(root, "Sparks");
	sparks.AddComponent<EffectLayerComponent>().Duration = 0.3f;
	sparks.AddComponent<ParticleEmitterComponent>().Burst = 4;
	Entity glow = maker.CreateChildEntity(root, "Glow");
	EffectLayerComponent& glowLayer = glow.AddComponent<EffectLayerComponent>();
	glowLayer.Start = 0.1f;
	glowLayer.Fade = { { 0.0f, 1.0f }, { 1.0f, 0.0f } };
	glowLayer.ShakeStrength = 1.0f;
	glow.AddComponent<PointLightComponent>();
	Effect effect;
	effect.SetLength(0.5f);
	effect.SetEntities(SceneSerializer::SerializeEntityTree(root));
	const Json json = effect.ToJson();

	const std::filesystem::path folder = GetFuzzDirectory("Effect");
	AssetManager::SetAssetDirectory(folder);
	RunFuzzer(0xEFFEu, 400, 1, [&](Mutator& mutator, size_t)
	{
		const std::string text = mutator.MutateJson(json);
		WriteInput(folder / "Input.beffect", text.data(), text.size());
		AssetManager::Invalidate("Input.beffect");
		const Ref<Effect> read = AssetManager::LoadEffectFile(folder / "Input.beffect");
		if (!read)
			return;
		CHECK((read->GetLength() >= Effect::MinLength && read->GetLength() <= Effect::MaxLength));
		Scene scene("Fuzz");
		Entity player = scene.CreateEntity("Player");
		player.AddComponent<EffectComponent>().EffectPath = "Input.beffect";
		scene.OnRuntimeStart();
		for (int frame = 0; frame < 8; frame++)
			scene.OnUpdateRuntime(Timestep(0.1f));
		scene.OnRuntimeStop();
	});
}
