#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "AssetThumbnails.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/Material.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/SceneRenderer.h"

#include <filesystem>

using namespace Bellows;

TEST_CASE("Only models and materials get rendered previews")
{
	CHECK(AssetThumbnails::HasPreview(AssetType::Mesh));
	CHECK(AssetThumbnails::HasPreview(AssetType::Material));
	CHECK_FALSE(AssetThumbnails::HasPreview(AssetType::Texture));
	CHECK_FALSE(AssetThumbnails::HasPreview(AssetType::Script));
	CHECK_FALSE(AssetThumbnails::HasPreview(AssetType::Scene));
}

TEST_CASE("[gpu] A material's preview is a lit ball on a transparent background")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	const std::filesystem::path previous = AssetManager::GetAssetDirectory();
	const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "Thumbnails";
	AssetManager::SetAssetDirectory(assets);
	Ref<Material> material = CreateRef<Material>("Red");
	material->EditProperties().AlbedoColor = glm::vec4(0.9f, 0.05f, 0.05f, 1.0f);
	REQUIRE(AssetManager::SaveMaterial(material, "Materials/Red.bmat"));

	SceneRenderer renderer;
	const Image preview = AssetThumbnails::Render(renderer, "Materials/Red.bmat");
	REQUIRE(preview.IsValid());
	CHECK(preview.Width == AssetThumbnails::Size);
	CHECK(preview.Height == AssetThumbnails::Size);
	preview.SavePNG(BellowsTests::GetTestOutputDirectory() / "ThumbnailMaterial.png");

	// The corners are sky, which the preview leaves out; the middle is the ball, red and solid.
	CHECK(preview.GetPixel(0, 0).a == 0);
	CHECK(preview.GetPixel(AssetThumbnails::Size - 1, AssetThumbnails::Size - 1).a == 0);
	const glm::u8vec4 middle = preview.GetPixel(AssetThumbnails::Size / 2, AssetThumbnails::Size / 2);
	CHECK(middle.a == 255);
	CHECK(middle.r > middle.g + 40);
	CHECK(middle.r > middle.b + 40);

	// A file without a preview, or a missing one, gives nothing.
	CHECK_FALSE(AssetThumbnails::Render(renderer, "Textures/Missing.png").IsValid());
	CHECK_FALSE(AssetThumbnails::Render(renderer, "Materials/Missing.bmat").IsValid());

	AssetManager::SetAssetDirectory(previous);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}
