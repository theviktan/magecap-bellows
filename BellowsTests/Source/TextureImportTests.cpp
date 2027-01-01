#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/ImportCache.h"
#include "Bellows/Asset/TextureImport.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Renderer/Environment.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/Material.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"

#include <bc7decomp.h>
#include <rgbcx.h>
#include <glm/gtc/matrix_transform.hpp>

#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <thread>

using namespace Bellows;

namespace {

	// A picture with smooth gradients and some sharp detail, as a material texture has.
	Image MakePicture(uint32_t width, uint32_t height)
	{
		Image image;
		image.Width = width;
		image.Height = height;
		image.Pixels.resize(static_cast<size_t>(width) * height * 4);
		for (uint32_t y = 0; y < height; y++)
		{
			for (uint32_t x = 0; x < width; x++)
			{
				uint8_t* pixel = &image.Pixels[(static_cast<size_t>(y) * width + x) * 4];
				const bool stripe = (x / 8 + y / 8) % 2 == 0;
				pixel[0] = static_cast<uint8_t>(x * 255 / std::max(width - 1, 1u));
				pixel[1] = static_cast<uint8_t>(y * 255 / std::max(height - 1, 1u));
				pixel[2] = stripe ? 200 : 40;
				pixel[3] = 255;
			}
		}
		return image;
	}

	// An effect's picture: a white glow fading to see-through, with a soft, speckled smoke edge, as
	// particles, trails and decals use. Colors stay white where the picture is see-through.
	Image MakeSoftPicture(uint32_t size)
	{
		Image image;
		image.Width = size;
		image.Height = size;
		image.Pixels.resize(static_cast<size_t>(size) * size * 4);
		const float center = static_cast<float>(size - 1) * 0.5f;
		for (uint32_t y = 0; y < size; y++)
		{
			for (uint32_t x = 0; x < size; x++)
			{
				const float distance = std::hypot(static_cast<float>(x) - center, static_cast<float>(y) - center) / center;
				const float speckle = 0.85f + 0.15f * std::sin(static_cast<float>(x) * 1.7f) * std::cos(static_cast<float>(y) * 2.3f);
				const float alpha = std::clamp(1.0f - distance, 0.0f, 1.0f);
				uint8_t* pixel = &image.Pixels[(static_cast<size_t>(y) * size + x) * 4];
				pixel[0] = 255;
				pixel[1] = static_cast<uint8_t>(std::lround(255.0f * (0.6f + 0.4f * alpha)));
				pixel[2] = static_cast<uint8_t>(std::lround(255.0f * (0.3f + 0.7f * alpha * alpha)));
				pixel[3] = static_cast<uint8_t>(std::lround(255.0f * alpha * alpha * speckle));
			}
		}
		return image;
	}

	// A normal map of round bumps: unit normals stored as 0..255.
	Image MakeNormalMap(uint32_t size)
	{
		Image image;
		image.Width = size;
		image.Height = size;
		image.Pixels.resize(static_cast<size_t>(size) * size * 4);
		for (uint32_t y = 0; y < size; y++)
		{
			for (uint32_t x = 0; x < size; x++)
			{
				const float u = std::sin(static_cast<float>(x) * 0.4f) * 0.5f;
				const float v = std::cos(static_cast<float>(y) * 0.3f) * 0.5f;
				const glm::vec3 normal = glm::normalize(glm::vec3(u, v, 1.0f));
				uint8_t* pixel = &image.Pixels[(static_cast<size_t>(y) * size + x) * 4];
				for (int c = 0; c < 3; c++)
					pixel[c] = static_cast<uint8_t>(std::lround((normal[c] * 0.5f + 0.5f) * 255.0f));
				pixel[3] = 255;
			}
		}
		return image;
	}

	// Level 0 of a compressed image decoded back to RGBA8 (BC5 fills red and green only).
	std::vector<uint8_t> DecodeLevel0(const CompressedImage& image)
	{
		std::vector<uint8_t> pixels(static_cast<size_t>(image.Width) * image.Height * 4, 0);
		const uint32_t blocksX = image.Width / 4, blocksY = image.Height / 4;
		for (uint32_t by = 0; by < blocksY; by++)
		{
			for (uint32_t bx = 0; bx < blocksX; bx++)
			{
				const uint8_t* block = image.Levels[0].data() + (static_cast<size_t>(by) * blocksX + bx) * CompressedImage::c_BlockBytes;
				uint8_t decoded[16 * 4] = {};
				if (image.Format == CompressedFormat::BC5)
					rgbcx::unpack_bc5(block, decoded);
				else
					REQUIRE(bc7decomp::unpack_bc7(block, reinterpret_cast<bc7decomp::color_rgba*>(decoded)));
				for (uint32_t row = 0; row < 4; row++)
					std::memcpy(&pixels[((static_cast<size_t>(by) * 4 + row) * image.Width + bx * 4) * 4], &decoded[row * 16], 16);
			}
		}
		return pixels;
	}

	// The average and the largest difference of the given channels.
	std::pair<double, int> CompareChannels(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int channels)
	{
		double total = 0.0;
		int largest = 0;
		size_t count = 0;
		for (size_t i = 0; i < a.size(); i += 4)
		{
			for (int c = 0; c < channels; c++)
			{
				const int difference = std::abs(static_cast<int>(a[i + c]) - static_cast<int>(b[i + c]));
				total += difference;
				largest = std::max(largest, difference);
				count++;
			}
		}
		return { total / static_cast<double>(count), largest };
	}

	// A folder for one test: a source picture and an import cache, both new.
	struct ImportFolder
	{
		std::filesystem::path Root;
		std::filesystem::path Cache;

		explicit ImportFolder(const char* name)
		{
			Root = BellowsTests::GetTestOutputDirectory() / name;
			std::filesystem::remove_all(Root);
			std::filesystem::create_directories(Root);
			Cache = Root / "Imported";
			ImportCache::SetDirectory(Cache);
		}
		~ImportFolder()
		{
			ImportCache::SetDirectory({});
		}

		std::vector<std::filesystem::path> GetCacheFiles() const
		{
			std::vector<std::filesystem::path> files;
			if (!std::filesystem::exists(Cache))
				return files;
			for (const auto& entry : std::filesystem::recursive_directory_iterator(Cache))
			{
				if (entry.is_regular_file())
					files.push_back(entry.path());
			}
			return files;
		}
	};

	TextureImport::ImportedImage ImportFile(const std::filesystem::path& file, MaterialTextureUse use)
	{
		const Buffer bytes = FileSystem::ReadBinaryFile(file);
		REQUIRE(bytes);
		return TextureImport::ImportImage(bytes.Data(), static_cast<size_t>(bytes.Size()), file, std::nullopt, use, file.filename().string());
	}

}

TEST_CASE("Textures compress only in whole 4 by 4 blocks")
{
	CHECK(TextureImport::CanCompress(4, 4));
	CHECK(TextureImport::CanCompress(1024, 512));
	CHECK(TextureImport::CanCompress(12, 20));
	CHECK_FALSE(TextureImport::CanCompress(2, 2));
	CHECK_FALSE(TextureImport::CanCompress(100, 99));
	CHECK_FALSE(TextureImport::CanCompress(0, 16));
	CHECK_FALSE(TextureImport::CanCompress(32768, 4));

	CHECK(TextureImport::GetFormat(MaterialTextureUse::Color) == CompressedFormat::BC7SRGB);
	CHECK(TextureImport::GetFormat(MaterialTextureUse::Data) == CompressedFormat::BC7);
	CHECK(TextureImport::GetFormat(MaterialTextureUse::Normal) == CompressedFormat::BC5);
	CHECK(TextureImport::GetColorSpace(MaterialTextureUse::Color) == TextureColorSpace::SRGB);
	CHECK(TextureImport::GetColorSpace(MaterialTextureUse::Normal) == TextureColorSpace::Linear);
}

TEST_CASE("Compressed textures keep every mip and stay close to the picture")
{
	const Image picture = MakePicture(64, 32);
	for (MaterialTextureUse use : { MaterialTextureUse::Color, MaterialTextureUse::Data })
	{
		const CompressedImage image = TextureImport::Compress(picture.Pixels.data(), 64, 32, use);
		CHECK(image.Format == TextureImport::GetFormat(use));
		CHECK(image.Width == 64);
		CHECK(image.Height == 32);
		// 64x32 down to 1x1: seven levels, each in whole blocks of 16 bytes.
		REQUIRE(image.Levels.size() == 7);
		uint32_t width = 64, height = 32;
		for (const std::vector<uint8_t>& level : image.Levels)
		{
			CHECK(level.size() == CompressedImage::GetLevelSize(width, height));
			CHECK(level.size() == static_cast<size_t>((width + 3) / 4) * ((height + 3) / 4) * 16);
			width = std::max(width / 2, 1u);
			height = std::max(height / 2, 1u);
		}
		const auto [average, largest] = CompareChannels(DecodeLevel0(image), picture.Pixels, 4);
		INFO("average difference " << average << ", largest " << largest);
		CHECK(average < 2.0);
		CHECK(largest < 24);
	}

	// Normal maps keep red and green (x and y), which is all the shader reads.
	const Image normals = MakeNormalMap(32);
	const CompressedImage normalImage = TextureImport::Compress(normals.Pixels.data(), 32, 32, MaterialTextureUse::Normal);
	CHECK(normalImage.Format == CompressedFormat::BC5);
	REQUIRE(normalImage.Levels.size() == 6);
	const auto [average, largest] = CompareChannels(DecodeLevel0(normalImage), normals.Pixels, 2);
	INFO("normal map: average difference " << average << ", largest " << largest);
	CHECK(average < 1.5);
	CHECK(largest < 8);
}

TEST_CASE("Imported texture files save and load, and damaged ones are refused")
{
	const Image picture = MakePicture(16, 8);
	const CompressedImage image = TextureImport::Compress(picture.Pixels.data(), 16, 8, MaterialTextureUse::Normal);
	const std::vector<uint8_t> bytes = TextureImport::Save(image);

	std::string reason;
	const std::optional<CompressedImage> loaded = TextureImport::Load(bytes, reason);
	REQUIRE(loaded);
	CHECK(loaded->Format == image.Format);
	CHECK(loaded->Width == 16);
	CHECK(loaded->Height == 8);
	CHECK(loaded->Levels == image.Levels);

	auto refused = [](std::vector<uint8_t> damaged)
	{
		std::string why;
		const bool refusedIt = !TextureImport::Load(damaged, why);
		return refusedIt && !why.empty() ? why : std::string();
	};
	CHECK(refused({}) == "isn't an imported texture");
	std::vector<uint8_t> wrongMagic = bytes;
	wrongMagic[0] = 'X';
	CHECK(refused(wrongMagic) == "isn't an imported texture");
	std::vector<uint8_t> newer = bytes;
	newer[4] = 99;
	CHECK(refused(newer) == "was made by a newer version of Bellows");
	CHECK(refused(std::vector<uint8_t>(bytes.begin(), bytes.end() - 1)) == "is damaged");
	std::vector<uint8_t> longer = bytes;
	longer.push_back(0);
	CHECK(refused(longer) == "is damaged");
	std::vector<uint8_t> unknownFormat = bytes;
	unknownFormat[8] = 7;
	CHECK(refused(unknownFormat) == "is damaged");
	std::vector<uint8_t> tooManyLevels = bytes;
	tooManyLevels[20] = 40;
	CHECK(refused(tooManyLevels) == "is damaged");
}

TEST_CASE("Material textures are imported once into the cache and loaded from it afterwards")
{
	ImportFolder folder("TextureImportCache");
	const std::filesystem::path file = folder.Root / "Bricks.png";
	REQUIRE(MakePicture(32, 32).SavePNG(file));

	// The first import compresses the picture and keeps it in the cache.
	const TextureImport::ImportedImage first = ImportFile(file, MaterialTextureUse::Color);
	REQUIRE(first.Compressed);
	CHECK_FALSE(first.Decoded);
	CHECK(first.Compressed->Format == CompressedFormat::BC7SRGB);
	std::vector<std::filesystem::path> cached = folder.GetCacheFiles();
	REQUIRE(cached.size() == 1);
	CHECK(cached[0].extension() == ".btex");

	// The next one reads the cache: a different picture put in the cached file is what comes back.
	const Image red = [] { Image image = MakePicture(32, 32); for (size_t i = 0; i < image.Pixels.size(); i += 4) { image.Pixels[i] = 255; image.Pixels[i + 1] = 0; image.Pixels[i + 2] = 0; } return image; }();
	const CompressedImage marker = TextureImport::Compress(red.Pixels.data(), 32, 32, MaterialTextureUse::Color);
	const std::vector<uint8_t> markerBytes = TextureImport::Save(marker);
	REQUIRE(FileSystem::WriteBinaryFile(cached[0], markerBytes.data(), markerBytes.size()));
	const TextureImport::ImportedImage second = ImportFile(file, MaterialTextureUse::Color);
	REQUIRE(second.Compressed);
	CHECK(second.Compressed->Levels == marker.Levels);

	// The same picture used for another purpose is a separate import.
	const TextureImport::ImportedImage asData = ImportFile(file, MaterialTextureUse::Data);
	REQUIRE(asData.Compressed);
	CHECK(asData.Compressed->Format == CompressedFormat::BC7);
	CHECK(folder.GetCacheFiles().size() == 2);

	// A damaged cached file is imported again, and replaced.
	REQUIRE(FileSystem::WriteTextFile(cached[0], "not a texture"));
	const TextureImport::ImportedImage repaired = ImportFile(file, MaterialTextureUse::Color);
	REQUIRE(repaired.Compressed);
	CHECK(repaired.Compressed->Levels == first.Compressed->Levels);
	std::string reason;
	const Buffer rewritten = FileSystem::ReadBinaryFile(cached[0]);
	CHECK(TextureImport::Load(std::span<const uint8_t>(rewritten.Data(), static_cast<size_t>(rewritten.Size())), reason));

	// A changed picture is imported again (its new size and time make a new cache entry).
	std::this_thread::sleep_for(std::chrono::milliseconds(20));
	REQUIRE(MakePicture(64, 32).SavePNG(file));
	const TextureImport::ImportedImage changed = ImportFile(file, MaterialTextureUse::Color);
	REQUIRE(changed.Compressed);
	CHECK(changed.Compressed->Width == 64);
	CHECK(folder.GetCacheFiles().size() == 3);
}

TEST_CASE("Textures that can't or mustn't be compressed load as they are")
{
	ImportFolder folder("TextureImportUncompressed");

	// Sides that aren't a multiple of 4.
	const std::filesystem::path odd = folder.Root / "Odd.png";
	REQUIRE(MakePicture(30, 18).SavePNG(odd));
	const TextureImport::ImportedImage oddImage = ImportFile(odd, MaterialTextureUse::Color);
	CHECK_FALSE(oddImage.Compressed);
	REQUIRE(oddImage.Decoded);
	CHECK(oddImage.Decoded->Width == 30);

	// Compression turned off in the texture's .bimport, which keeps its other settings.
	const std::filesystem::path pixelArt = folder.Root / "PixelArt.png";
	REQUIRE(MakePicture(32, 32).SavePNG(pixelArt));
	REQUIRE(FileSystem::WriteTextFile(pixelArt.string() + ".bimport", R"({ "ID": "12345" })"));
	CHECK(TextureImport::IsCompressionAllowed(pixelArt));
	REQUIRE(TextureImport::SetCompressionAllowed(pixelArt, false));
	CHECK_FALSE(TextureImport::IsCompressionAllowed(pixelArt));
	const std::optional<std::string> sidecar = FileSystem::ReadTextFile(pixelArt.string() + ".bimport");
	REQUIRE(sidecar);
	CHECK(sidecar->find("\"12345\"") != std::string::npos);
	CHECK(sidecar->find("\"None\"") != std::string::npos);
	const TextureImport::ImportedImage kept = ImportFile(pixelArt, MaterialTextureUse::Color);
	CHECK_FALSE(kept.Compressed);
	CHECK(kept.Decoded);
	REQUIRE(TextureImport::SetCompressionAllowed(pixelArt, true));
	CHECK(ImportFile(pixelArt, MaterialTextureUse::Color).Compressed);

	// Nothing went into the cache except the one import allowed.
	CHECK(folder.GetCacheFiles().size() == 1);

	// Without a cache (unit tests, tools), nothing is imported.
	ImportCache::SetDirectory({});
	const TextureImport::ImportedImage noCache = ImportFile(pixelArt, MaterialTextureUse::Color);
	CHECK_FALSE(noCache.Compressed);
	CHECK(noCache.Decoded);

	// A file that isn't a picture gives neither, and nothing goes into the cache.
	ImportCache::SetDirectory(folder.Cache);
	const std::filesystem::path junk = folder.Root / "Junk.png";
	REQUIRE(FileSystem::WriteTextFile(junk, "not a picture"));
	const TextureImport::ImportedImage nothing = ImportFile(junk, MaterialTextureUse::Color);
	CHECK_FALSE(nothing.Compressed);
	CHECK_FALSE(nothing.Decoded);
	CHECK(folder.GetCacheFiles().size() == 1);
}

TEST_CASE("[gpu] Compressed material textures draw like the pictures they came from")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	Ref<Environment> environment = Environment::CreateProcedural(ProceduralSkySettings {}, EnvironmentQuality { 64, 16, 32, 32 });
	REQUIRE(environment);

	auto render = [&](const Ref<Material>& material, const char* name)
	{
		SceneRenderer renderer;
		renderer.SetViewportSize(160, 90);
		RenderCamera camera;
		camera.Position = glm::vec3(0.0f, 0.0f, 2.2f);
		camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		camera.Projection = Math::PerspectiveProjection(glm::radians(50.0f), 160.0f / 90.0f, 0.1f, 100.0f);
		for (int frame = 0; frame < 2; frame++)
		{
			renderer.BeginScene(camera);
			EnvironmentSettings settings;
			settings.EnvironmentMap = environment;
			renderer.SetEnvironment(settings);
			DirectionalLightData sun;
			sun.Direction = glm::normalize(glm::vec3(-0.5f, -0.4f, -0.7f));
			sun.Intensity = 3.0f;
			renderer.SubmitDirectionalLight(sun);
			renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Cube), glm::rotate(glm::mat4(1.0f), 0.5f, glm::vec3(0.3f, 1.0f, 0.0f)), 1, material);
			renderer.EndScene();
		}
		Image image = Renderer::ReadbackTexture(renderer.GetFinalImage());
		image.SavePNG(BellowsTests::GetTestOutputDirectory() / (std::string("TextureImport_") + name + ".png"));
		return image;
	};
	auto difference = [](const Image& a, const Image& b)
	{
		double total = 0.0;
		for (size_t i = 0; i < a.Pixels.size(); i++)
			total += std::abs(static_cast<int>(a.Pixels[i]) - static_cast<int>(b.Pixels[i]));
		return total / static_cast<double>(a.Pixels.size());
	};

	// The albedo, compressed (BC7, sRGB) and as it is.
	const Image picture = MakePicture(64, 64);
	Ref<Material> plain = CreateRef<Material>("Plain");
	plain->SetAlbedoMap(Texture2D::CreateFromRGBA8(64, 64, picture.Pixels.data(), TextureColorSpace::SRGB, "Picture"));
	Ref<Material> compressed = CreateRef<Material>("Compressed");
	Ref<Texture2D> compressedTexture = Texture2D::CreateCompressed(TextureImport::Compress(picture.Pixels.data(), 64, 64, MaterialTextureUse::Color), "Picture BC7");
	REQUIRE(compressedTexture);
	compressed->SetAlbedoMap(compressedTexture);
	const Image plainImage = render(plain, "Albedo");
	const Image compressedImage = render(compressed, "AlbedoBC7");
	CHECK(difference(plainImage, compressedImage) < 1.5);
	// The picture is on the cube: it differs from a cube without it.
	const Image untextured = render(CreateRef<Material>("Untextured"), "Untextured");
	CHECK(difference(plainImage, untextured) > 10.0);

	// The normal map, compressed (BC5: x and y only, the shader works out z) and as it is.
	const Image normals = MakeNormalMap(64);
	Ref<Material> plainNormals = CreateRef<Material>("PlainNormals");
	plainNormals->SetNormalMap(Texture2D::CreateFromRGBA8(64, 64, normals.Pixels.data(), TextureColorSpace::Linear, "Normals"));
	Ref<Material> compressedNormals = CreateRef<Material>("CompressedNormals");
	compressedNormals->SetNormalMap(Texture2D::CreateCompressed(TextureImport::Compress(normals.Pixels.data(), 64, 64, MaterialTextureUse::Normal), "Normals BC5"));
	const Image plainNormalImage = render(plainNormals, "Normals");
	const Image compressedNormalImage = render(compressedNormals, "NormalsBC5");
	CHECK(difference(plainNormalImage, compressedNormalImage) < 1.0);
	CHECK(difference(plainNormalImage, untextured) > 2.0);

	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("An effect's soft, see-through picture keeps its edges when compressed")
{
	// Particles, trails, beams, effect shapes and decals load their pictures compressed (BC7, sRGB).
	// Their see-through edges are what shows: the glow's fade must stay smooth, and where the picture
	// ends mustn't move (with additive, bright particles a faint square would show around it).
	const Image picture = MakeSoftPicture(64);
	const CompressedImage compressed = TextureImport::Compress(picture.Pixels.data(), 64, 64, MaterialTextureUse::Effect);
	CHECK(compressed.Format == CompressedFormat::BC7SRGB);
	// A material's color texture weights alpha less: it lets see-through pixels show around the glow.
	const std::vector<uint8_t> asMaterial = DecodeLevel0(TextureImport::Compress(picture.Pixels.data(), 64, 64, MaterialTextureUse::Color));
	size_t materialMoved = 0;
	for (size_t i = 3; i < asMaterial.size(); i += 4)
		materialMoved += picture.Pixels[i] == 0 && asMaterial[i] != 0 ? 1 : 0;
	MESSAGE("See-through pixels a material's import would let show: ", materialMoved);
	CHECK(materialMoved > 0);
	const std::vector<uint8_t> decoded = DecodeLevel0(compressed);
	std::vector<uint8_t> alphaOnly(decoded.size()), pictureAlpha(decoded.size());
	for (size_t i = 0; i < decoded.size(); i += 4)
	{
		alphaOnly[i] = decoded[i + 3];
		pictureAlpha[i] = picture.Pixels[i + 3];
	}
	const auto [alphaAverage, alphaLargest] = CompareChannels(alphaOnly, pictureAlpha, 1);
	const auto [colorAverage, colorLargest] = CompareChannels(decoded, picture.Pixels, 3);
	MESSAGE("Soft edge alpha: average ", alphaAverage, ", largest ", alphaLargest, "; color: average ", colorAverage, ", largest ", colorLargest);
	CHECK(alphaAverage < 0.75);
	CHECK(alphaLargest <= 8);
	// Where a pixel is see-through its color barely shows, so the color that shows is what's compared.
	std::vector<uint8_t> shown(decoded.size()), pictureShown(decoded.size());
	for (size_t i = 0; i < decoded.size(); i++)
	{
		const size_t alpha = i - i % 4 + 3;
		shown[i] = static_cast<uint8_t>(decoded[i] * decoded[alpha] / 255);
		pictureShown[i] = static_cast<uint8_t>(picture.Pixels[i] * picture.Pixels[alpha] / 255);
	}
	const auto [shownAverage, shownLargest] = CompareChannels(shown, pictureShown, 3);
	MESSAGE("Color that shows: average ", shownAverage, ", largest ", shownLargest);
	CHECK(shownAverage < 0.75);
	CHECK(shownLargest <= 14);
	// Every fully see-through pixel stays fully see-through, on every mip of 4 by 4 or more (the smaller
	// ones are padded blocks), and none that was more than faintly visible (alpha above 8 of 255)
	// vanishes; the middle stays solid.
	CHECK(decoded[(32 * 64 + 32) * 4 + 3] > 200);
	uint32_t levelSize = 64;
	std::vector<std::vector<uint8_t>> mips = Texture2D::BuildMipLevels(64, 64, picture.Pixels.data(), Texture2D::CalculateMipCount(64, 64), true);
	for (size_t level = 0; level < compressed.Levels.size(); level++, levelSize = std::max(levelSize / 2, 1u))
	{
		if (levelSize < 4)
			break;
		CAPTURE(level);
		CompressedImage one;
		one.Format = compressed.Format;
		one.Width = levelSize;
		one.Height = levelSize;
		one.Levels = { compressed.Levels[level] };
		const std::vector<uint8_t> levelPixels = DecodeLevel0(one);
		size_t shows = 0, vanished = 0;
		for (size_t i = 3; i < levelPixels.size(); i += 4)
		{
			shows += mips[level][i] == 0 && levelPixels[i] != 0 ? 1 : 0;
			vanished += mips[level][i] > 8 && levelPixels[i] == 0 ? 1 : 0;
		}
		CHECK(shows == 0);
		CHECK(vanished == 0);
	}
}

TEST_CASE("[gpu] Effects load their pictures compressed, ahead of the scene, once")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	ImportFolder folder("TextureImportEffects");
	const std::filesystem::path assets = folder.Root / "Assets";
	std::filesystem::create_directories(assets / "Textures");
	REQUIRE(MakeSoftPicture(64).SavePNG(assets / "Textures" / "Glow.png"));
	REQUIRE(MakeSoftPicture(32).SavePNG(assets / "Textures" / "Scorch.png"));
	AssetManager::SetAssetDirectory(assets);

	{
		Scene scene;
		scene.CreateEntity("Sparks").AddComponent<ParticleEmitterComponent>().TexturePath = "Textures/Glow.png";
		scene.CreateEntity("Trail").AddComponent<TrailComponent>().TexturePath = "Textures/Glow.png";
		scene.CreateEntity("Beam").AddComponent<BeamComponent>().TexturePath = "Textures/Glow.png";
		scene.CreateEntity("Ring").AddComponent<EffectShapeComponent>().TexturePath = "Textures/Glow.png";
		scene.CreateEntity("Scorch").AddComponent<DecalComponent>().TexturePath = "Textures/Scorch.png";

		// Loading the scene imports each picture once, compressed, on the job system (Preload loads two
		// files or more together; one alone loads when it's asked for), for every effect that uses it.
		scene.OnUpdateEditor(0.0f);
		const std::vector<std::filesystem::path> cached = folder.GetCacheFiles();
		CHECK(cached.size() == 2);
		for (const std::filesystem::path& file : cached)
			CHECK(file.extension() == ".btex");
		const Ref<Texture2D> glow = AssetManager::GetMaterialTexture("Textures/Glow.png", MaterialTextureUse::Effect);
		REQUIRE(glow);
		REQUIRE(glow->GetHandle());
		CHECK(glow->GetHandle()->getDesc().format == nvrhi::Format::BC7_UNORM_SRGB);
		CHECK(glow->GetMipCount() == Texture2D::CalculateMipCount(64, 64));
		const Ref<Texture2D> scorch = AssetManager::GetMaterialTexture("Textures/Scorch.png", MaterialTextureUse::Effect);
		REQUIRE(scorch);
		CHECK(scorch->GetHandle()->getDesc().format == nvrhi::Format::BC7_UNORM_SRGB);
		CHECK(folder.GetCacheFiles().size() == 2);

		// Drawn, each effect uses that same texture.
		SceneRenderer renderer;
		renderer.SetViewportSize(64, 64);
		RenderCamera camera;
		camera.Position = glm::vec3(0.0f, 0.0f, 5.0f);
		camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		camera.Projection = Math::PerspectiveProjection(glm::radians(50.0f), 1.0f, 0.1f, 100.0f);
		scene.OnRender(renderer, camera);
		entt::registry& registry = scene.GetRegistry();
		for (auto [entity, emitter] : registry.view<ParticleEmitterComponent>().each())
			CHECK(emitter.RuntimeTexture == glow);
		for (auto [entity, trail] : registry.view<TrailComponent>().each())
			CHECK(trail.RuntimeTexture == glow);
		for (auto [entity, beam] : registry.view<BeamComponent>().each())
			CHECK(beam.RuntimeTexture == glow);
		for (auto [entity, shape] : registry.view<EffectShapeComponent>().each())
			CHECK(shape.RuntimeTexture == glow);
		for (auto [entity, decal] : registry.view<DecalComponent>().each())
			CHECK(decal.RuntimeTexture == scorch);
		CHECK(folder.GetCacheFiles().size() == 2);

		// With compression turned off for the picture, the effects load it again, as it is.
		REQUIRE(TextureImport::SetCompressionAllowed(assets / "Textures" / "Glow.png", false));
		AssetManager::Invalidate("Textures/Glow.png");
		scene.ReloadEffectTexture("Textures/Glow.png");
		scene.OnUpdateEditor(0.0f);
		scene.OnRender(renderer, camera);
		for (auto [entity, emitter] : registry.view<ParticleEmitterComponent>().each())
		{
			REQUIRE(emitter.RuntimeTexture);
			CHECK(emitter.RuntimeTexture != glow);
			CHECK(emitter.RuntimeTexture->GetHandle()->getDesc().format == nvrhi::Format::SRGBA8_UNORM);
		}
		for (auto [entity, trail] : registry.view<TrailComponent>().each())
		{
			REQUIRE(trail.RuntimeTexture);
			CHECK(trail.RuntimeTexture->GetHandle()->getDesc().format == nvrhi::Format::SRGBA8_UNORM);
		}
		// The other picture's effect keeps its compressed copy.
		for (auto [entity, decal] : registry.view<DecalComponent>().each())
			CHECK(decal.RuntimeTexture == scorch);
	}

	CHECK(RenderDevice::GetValidationErrorCount() == 0);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("The see-through block keeps fully see-through pixels exact and stays close to the rest")
{
	// The last resort for an effect's block the encoder can't keep see-through: faint, uneven edges, the
	// kind small mips have, and random ones.
	uint32_t seed = 12345;
	const auto next = [&seed] { seed = seed * 1664525u + 1013904223u; return seed >> 24; };
	std::vector<std::array<uint8_t, 64>> blocks;
	const uint8_t faintEdge[16] = { 4, 1, 0, 0, 28, 16, 3, 0, 77, 47, 16, 1, 142, 77, 28, 4 };
	std::array<uint8_t, 64> edge {};
	for (int i = 0; i < 16; i++)
	{
		edge[i * 4] = 255;
		edge[i * 4 + 1] = static_cast<uint8_t>(150 + faintEdge[i] / 2);
		edge[i * 4 + 2] = static_cast<uint8_t>(80 + faintEdge[i]);
		edge[i * 4 + 3] = faintEdge[i];
	}
	blocks.push_back(edge);
	for (int b = 0; b < 500; b++)
	{
		std::array<uint8_t, 64> block {};
		for (int i = 0; i < 64; i++)
			block[i] = static_cast<uint8_t>(next());
		for (int i = 0; i < 16; i++)
		{
			if (next() % 3 == 0)
				block[i * 4 + 3] = 0;
		}
		blocks.push_back(block);
	}
	for (size_t b = 0; b < blocks.size(); b++)
	{
		CAPTURE(b);
		const std::array<uint8_t, 64>& rgba = blocks[b];
		uint8_t encoded[CompressedImage::c_BlockBytes];
		TextureImport::WriteSeeThroughBlock(rgba.data(), encoded);
		bc7decomp::color_rgba decoded[16];
		REQUIRE(bc7decomp::unpack_bc7(encoded, decoded));
		uint8_t alphaHigh = 0;
		for (int i = 0; i < 16; i++)
			alphaHigh = std::max(alphaHigh, rgba[i * 4 + 3]);
		for (int i = 0; i < 16; i++)
		{
			if (rgba[i * 4 + 3] == 0)
				CHECK(decoded[i].m_comps[3] == 0);
			// Alpha has four steps from 0 to the block's most: each pixel is within half a step of its own.
			CHECK(std::abs(decoded[i].m_comps[3] - rgba[i * 4 + 3]) <= alphaHigh * 22 / 128 + 1);
			// A pixel that shows keeps its color inside the box of the pixels that show (a see-through pixel's
			// color, never seen, doesn't widen it).
			if (rgba[i * 4 + 3] == 0 && alphaHigh != 0)
				continue;
			for (int c = 0; c < 3; c++)
			{
				uint8_t low = 255, high = 0;
				for (int j = 0; j < 16; j++)
				{
					if (rgba[j * 4 + 3] == 0 && alphaHigh != 0)
						continue;
					low = std::min(low, rgba[j * 4 + c]);
					high = std::max(high, rgba[j * 4 + c]);
				}
				CHECK(decoded[i].m_comps[c] + 1 >= low);
				CHECK(decoded[i].m_comps[c] <= high + 1);
			}
		}
	}
	// The faint edge keeps its shape: alpha within a few steps of 255.
	uint8_t encoded[CompressedImage::c_BlockBytes];
	TextureImport::WriteSeeThroughBlock(blocks[0].data(), encoded);
	bc7decomp::color_rgba decoded[16];
	REQUIRE(bc7decomp::unpack_bc7(encoded, decoded));
	for (int i = 0; i < 16; i++)
		CHECK(std::abs(decoded[i].m_comps[3] - faintEdge[i]) <= 25);
}
