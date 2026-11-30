#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/ImGui/ImGuiRenderer.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/Texture.h"

#include <imgui.h>

#include <cstdint>

using namespace Bellows;

namespace {

	glm::u8vec4 PixelAt(const Image& image, uint32_t x, uint32_t y)
	{
		const size_t index = (static_cast<size_t>(y) * image.Width + x) * 4;
		return { image.Pixels[index], image.Pixels[index + 1], image.Pixels[index + 2], image.Pixels[index + 3] };
	}

}

TEST_CASE("[gpu] ImGui images can be drawn sharp (nearest) or smooth, per draw list")
{
	BellowsTests::GetTestApplication();
	nvrhi::IDevice* device = Renderer::GetDevice();

	// A 2 x 1 image, red then blue, stretched over 64 x 16 pixels twice: smooth, then sharp below it.
	const uint8_t pixels[8] = { 255, 0, 0, 255, 0, 0, 255, 255 };
	const Ref<Texture2D> image = Texture2D::CreateFromRGBA8(2, 1, pixels, TextureColorSpace::Linear, "TwoPixels", false);
	REQUIRE(image);
	nvrhi::TextureHandle target = device->createTexture(nvrhi::TextureDesc().setWidth(64).setHeight(32).setFormat(nvrhi::Format::RGBA8_UNORM)
		.setIsRenderTarget(true).setInitialState(nvrhi::ResourceStates::RenderTarget).setKeepInitialState(true).setDebugName("ImGuiTarget"));
	nvrhi::FramebufferHandle framebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(target));

	ImGuiContext* previous = ImGui::GetCurrentContext();
	ImGuiContext* context = ImGui::CreateContext();
	ImGui::SetCurrentContext(context);
	{
		ImGuiRenderer renderer;
		ImGuiIO& io = ImGui::GetIO();
		io.IniFilename = nullptr;	// No imgui.ini left in the build folder
		io.DisplaySize = ImVec2(64.0f, 32.0f);
		io.DeltaTime = 1.0f / 60.0f;
		ImGui::NewFrame();
		ImDrawList* drawList = ImGui::GetForegroundDrawList();
		const ImTextureRef texture(reinterpret_cast<ImTextureID>(image->GetHandle()));
		drawList->AddImage(texture, ImVec2(0.0f, 0.0f), ImVec2(64.0f, 16.0f));
		ImGuiRenderer::SetNearestSampling(drawList, true);
		drawList->AddImage(texture, ImVec2(0.0f, 16.0f), ImVec2(64.0f, 32.0f));
		ImGuiRenderer::SetNearestSampling(drawList, false);
		ImGui::Render();
		renderer.Render(ImGui::GetDrawData(), framebuffer, true);
		device->waitForIdle();
		renderer.Shutdown();
	}
	ImGui::DestroyContext(context);
	ImGui::SetCurrentContext(previous);

	const Image drawn = Renderer::ReadbackTexture(target);
	REQUIRE(drawn.IsValid());
	// Just left of the middle: smooth blends toward blue, sharp is still pure red.
	const glm::u8vec4 smooth = PixelAt(drawn, 30, 8);
	const glm::u8vec4 sharp = PixelAt(drawn, 30, 24);
	CHECK(smooth.b > 40);
	CHECK(smooth.r < 230);
	CHECK(sharp == glm::u8vec4(255, 0, 0, 255));
	CHECK(PixelAt(drawn, 33, 24) == glm::u8vec4(0, 0, 255, 255));
	CHECK(PixelAt(drawn, 2, 24) == glm::u8vec4(255, 0, 0, 255));
}
