#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Renderer/CustomShader.h"
#include "Bellows/Renderer/GpuParticles.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/Material.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Renderer/ShaderParameters.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/ParticleSystem.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <string>

using namespace Bellows;

namespace {

	constexpr uint32_t c_Size = 160;

	Ref<CustomShader> DrawShader(const char* name, const std::string& code)
	{
		const Ref<CustomShader> shader = CustomShader::FromSource(std::string(name) + ".bshader", "shader_type particle_draw;\n" + code);
		INFO(name << ": " << (shader->GetErrors().empty() ? std::string() : shader->GetErrors().front()));
		REQUIRE(shader->IsReady());
		REQUIRE(shader->GetKind() == CustomShaderKind::ParticleDraw);
		return shader;
	}

	RenderCamera SideCamera()
	{
		RenderCamera camera;
		camera.Position = glm::vec3(0.0f, 1.0f, 3.0f);
		camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		camera.Projection = Math::PerspectiveProjection(glm::radians(50.0f), 1.0f, 0.1f, 100.0f);
		return camera;
	}

	void PlainLook(Scene& scene)
	{
		SceneRendererSettings& rendering = scene.GetSettings().Rendering;
		rendering.ToneMapper = Tonemapper::None;
		rendering.BloomEnabled = false;
		rendering.SSAOEnabled = false;
		rendering.FXAAEnabled = false;
		rendering.ShadowsEnabled = false;
		rendering.TAAEnabled = false;
		rendering.Vignette = 0.0f;
	}

	// A column of particles rising from the origin with nothing random about where they are, so two runs
	// put each particle in the same place.
	ParticleEmitterComponent& AddFountain(Scene& scene, bool gpu, ParticleBlend blend, ParticleFacing facing, bool worldSpace)
	{
		Entity entity = scene.CreateEntity("Fountain");
		entity.GetTransform().Translation = glm::vec3(0.3f, 0.0f, 0.0f);
		ParticleEmitterComponent& emitter = entity.AddComponent<ParticleEmitterComponent>();
		emitter.SimulateOnGpu = gpu;
		emitter.Rate = 20.0f;
		emitter.Speed = 2.0f;
		emitter.SpeedVariation = 0.0f;
		emitter.SpreadAngle = 0.0f;
		emitter.Lifetime = 2.0f;
		emitter.LifetimeVariation = 0.0f;
		emitter.GravityScale = 0.2f;
		emitter.Drag = 0.3f;
		emitter.StartSize = 0.35f;
		emitter.SizeCurve = { { 0.0f, 0.5f }, { 0.4f, 1.0f }, { 1.0f, 0.3f } };
		emitter.ColorGradient = { { 0.0f, glm::vec4(1.0f, 0.8f, 0.2f, 1.0f) }, { 1.0f, glm::vec4(0.2f, 0.3f, 1.0f, 0.4f) } };
		emitter.Blend = blend;
		emitter.Facing = facing;
		emitter.StretchAmount = 0.2f;
		emitter.WorldSpace = worldSpace;
		emitter.SpinSpeed = 1.0f;
		return emitter;
	}

	// A trail laid across the view from left to right, and a beam above it.
	void AddRibbons(Scene& scene, const Ref<CustomShader>& shader, float alpha = -1.0f)
	{
		Entity comet = scene.CreateEntity("Comet");
		TrailComponent& trail = comet.AddComponent<TrailComponent>();
		trail.Lifetime = 100.0f;
		trail.MinDistance = 0.1f;
		trail.StartWidth = 0.4f;
		trail.EndWidth = 0.2f;
		trail.StartColor = glm::vec4(1.0f, 0.4f, 0.1f, 1.0f);
		trail.EndColor = glm::vec4(0.1f, 0.4f, 1.0f, 0.6f);
		trail.Intensity = 1.0f;
		trail.Blend = ParticleBlend::Alpha;
		trail.Shader.SetShader(shader);
		Entity laser = scene.CreateEntity("Laser");
		laser.GetTransform().Translation = glm::vec3(-1.2f, 1.6f, 0.0f);
		BeamComponent& beam = laser.AddComponent<BeamComponent>();
		beam.EndPoint = glm::vec3(2.4f, 0.0f, 0.0f);
		beam.StartWidth = 0.3f;
		beam.EndWidth = 0.15f;
		beam.StartColor = glm::vec4(0.2f, 1.0f, 0.3f, 1.0f);
		beam.EndColor = glm::vec4(1.0f, 1.0f, 0.2f, 1.0f);
		beam.Intensity = 1.0f;
		beam.Blend = ParticleBlend::Alpha;
		beam.Shader.SetShader(shader);
		// Given an alpha, both draw with it all along.
		if (alpha >= 0.0f)
		{
			trail.StartColor.a = trail.EndColor.a = alpha;
			beam.StartColor.a = beam.EndColor.a = alpha;
		}
		for (int step = 0; step <= 16; step++)
		{
			comet.GetTransform().Translation = glm::vec3(-1.2f + 0.15f * static_cast<float>(step), 0.4f, 0.0f);
			scene.OnUpdateEditor(Timestep(0.05f));
		}
	}

	Image Draw(Scene& scene, const char* name)
	{
		SceneRenderer renderer;
		renderer.SetViewportSize(c_Size, c_Size);
		for (int frame = 0; frame < 2; frame++)
			scene.OnRender(renderer, SideCamera());
		const Image image = Renderer::ReadbackTexture(renderer.GetFinalImage());
		image.SavePNG(BellowsTests::GetTestOutputDirectory() / (std::string("ParticleShader_") + name + ".png"));
		return image;
	}

	// A fountain run for 1.5 seconds and drawn, with each emitter given 'shader'.
	Image Fountain(bool gpu, ParticleBlend blend, ParticleFacing facing, bool worldSpace, const Ref<CustomShader>& shader, const std::string& name,
		const std::function<void(ShaderParameters&)>& set = {})
	{
		Scene scene("Fountain");
		PlainLook(scene);
		ParticleEmitterComponent& emitter = AddFountain(scene, gpu, blend, facing, worldSpace);
		emitter.DrawShader.SetShader(shader);
		if (set)
			set(emitter.DrawShader);
		for (int frame = 0; frame < 45; frame++)
			scene.OnUpdateEditor(Timestep(1.0f / 30.0f));
		return Draw(scene, name.c_str());
	}

	bool Lit(const Image& image, const Image& background, uint32_t x, uint32_t y)
	{
		const glm::ivec4 a(image.GetPixel(x, y));
		const glm::ivec4 b(background.GetPixel(x, y));
		const glm::ivec4 change = glm::abs(a - b);
		return std::max({ change.r, change.g, change.b }) > 20;
	}

	// Pixels that differ by more than a few steps of 255, and those 'a' changed from 'background'.
	uint32_t CountDifferent(const Image& a, const Image& b, const Image& background, uint32_t& lit)
	{
		uint32_t different = 0;
		lit = 0;
		for (uint32_t y = 0; y < a.Height; y++)
		{
			for (uint32_t x = 0; x < a.Width; x++)
			{
				const glm::ivec4 delta = glm::abs(glm::ivec4(a.GetPixel(x, y)) - glm::ivec4(b.GetPixel(x, y)));
				if (std::max({ delta.r, delta.g, delta.b }) > 6)
					different++;
				lit += Lit(a, background, x, y) ? 1 : 0;
			}
		}
		return different;
	}

	uint32_t CountLit(const Image& image, const Image& background)
	{
		uint32_t lit = 0;
		for (uint32_t y = 0; y < image.Height; y++)
			for (uint32_t x = 0; x < image.Width; x++)
				lit += Lit(image, background, x, y) ? 1 : 0;
		return lit;
	}

	Image Background()
	{
		Scene scene("Empty");
		PlainLook(scene);
		return Draw(scene, "Background");
	}

}

TEST_CASE("A particle_draw shader compiles for CPU particles, GPU particles and their pixels, and particles shaders aren't one")
{
	REQUIRE(CustomShaders::HasCompiler());
	const Ref<CustomShader> shader = DrawShader("Everything", R"(
uniform float amount = 1.0;
uniform sampler2D noise : white;
void vertex() {
	VERTEX *= 1.0 + 0.1 * sin(TIME + RANDOM * 6.28);
	SIZE *= amount * textureLod(TEXTURE, UV, 0.0).a;
	ROTATION += LIFE + AGE + float(INDEX) + CUSTOM.x;
	COLOR.a *= 1.0 - LIFE;
}
void fragment() {
	COLOR *= texture(TEXTURE, UV) * texture(noise, UV * 2.0);
	COLOR.rgb += vec3(LIFE, AGE, RANDOM) * 0.0 + float(INDEX) * 0.0 + CUSTOM.rgb + SIZE * 0.0 + ROTATION * 0.0;
}
)");
	for (const CustomShaderStage stage : { CustomShaderStage::ParticleVertex, CustomShaderStage::GpuParticleVertex, CustomShaderStage::ParticleFragment })
		CHECK_FALSE(shader->GetSpirv()[static_cast<size_t>(stage)].empty());

	ShaderParameters parameters(CustomShaderKind::ParticleDraw);
	parameters.SetShader(CustomShader::FromSource("Surface.bshader", "shader_type surface;\nvoid surface() {}\n"));
	CHECK_FALSE(parameters.HasReadyShader());
	parameters.SetShader(shader);
	CHECK(parameters.HasReadyShader());
	// A particle_draw shader needs fragment(); discard works only there.
	CHECK_FALSE(CustomShader::FromSource("NoFragment.bshader", "shader_type particle_draw;\nvoid vertex() {}\n")->IsReady());
	const Ref<CustomShader> discarding = CustomShader::FromSource("Discard.bshader", "shader_type particle_draw;\nvoid vertex() { discard; }\nvoid fragment() {}\n");
	CHECK_FALSE(discarding->IsReady());
	REQUIRE_FALSE(discarding->GetErrors().empty());
	CHECK(discarding->GetErrors().front().find("discard") != std::string::npos);
}

TEST_CASE("[gpu] An empty particle_draw shader draws particles, trails and beams as the built-in does")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	const Image background = Background();
	const Ref<CustomShader> empty = DrawShader("Empty", "void fragment() {}\n");
	const Ref<CustomShader> emptyBoth = DrawShader("EmptyBoth", "void vertex() {}\nvoid fragment() {}\n");

	struct Case
	{
		std::string Name;
		ParticleBlend Blend;
		ParticleFacing Facing;
		bool WorldSpace;
	};
	for (const bool gpu : { false, true })
	{
		for (const Case& test : { Case { "AdditiveCamera", ParticleBlend::Additive, ParticleFacing::Camera, true },
			Case { "AlphaSorted", ParticleBlend::Alpha, ParticleFacing::Camera, true },
			Case { "Stretched", ParticleBlend::Additive, ParticleFacing::Stretched, true },
			Case { "FlatLocal", ParticleBlend::Alpha, ParticleFacing::Flat, false } })
		{
			const std::string name = std::string(gpu ? "Gpu" : "Cpu") + test.Name;
			CAPTURE(name);
			const Image builtIn = Fountain(gpu, test.Blend, test.Facing, test.WorldSpace, nullptr, name + "_BuiltIn");
			for (const Ref<CustomShader>& shader : { empty, emptyBoth })
			{
				const Image custom = Fountain(gpu, test.Blend, test.Facing, test.WorldSpace, shader, name + "_" + shader->GetPath());
				uint32_t lit = 0;
				const uint32_t different = CountDifferent(builtIn, custom, background, lit);
				MESSAGE(name << " " << shader->GetPath() << ": " << lit << " lit pixels, " << different << " differ");
				CHECK(lit > 200);
				// The corners are placed on the GPU instead of the CPU, so an edge may land a pixel apart.
				CHECK(different < lit / 50 + 5);
			}
		}
	}

	Scene builtInScene("Ribbons");
	PlainLook(builtInScene);
	AddRibbons(builtInScene, nullptr);
	const Image ribbons = Draw(builtInScene, "Ribbons_BuiltIn");
	Scene customScene("Ribbons");
	PlainLook(customScene);
	AddRibbons(customScene, emptyBoth);
	const Image customRibbons = Draw(customScene, "Ribbons_Empty");
	uint32_t lit = 0;
	const uint32_t different = CountDifferent(ribbons, customRibbons, background, lit);
	MESSAGE("Ribbons: " << lit << " lit pixels, " << different << " differ");
	CHECK(lit > 500);
	CHECK(different < lit / 50 + 5);

	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] particle_draw shaders change particles' color, size and corners, and read their life, settings and ribbons' places")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	const Image background = Background();
	for (const bool gpu : { false, true })
	{
		const std::string side = gpu ? "Gpu" : "Cpu";
		CAPTURE(side);
		const Image builtIn = Fountain(gpu, ParticleBlend::Alpha, ParticleFacing::Camera, true, nullptr, side + "_Plain");
		const uint32_t plainLit = CountLit(builtIn, background);

		// fragment() sets the color: every lit pixel turns green.
		const Image green = Fountain(gpu, ParticleBlend::Alpha, ParticleFacing::Camera, true,
			DrawShader("Green", "void fragment() { COLOR = vec4(0.0, 1.0, 0.0, 1.0); }\n"), side + "_Green");
		uint32_t greenPixels = 0, otherPixels = 0;
		for (uint32_t y = 0; y < c_Size; y++)
		{
			for (uint32_t x = 0; x < c_Size; x++)
			{
				if (!Lit(green, background, x, y))
					continue;
				const glm::u8vec4 pixel = green.GetPixel(x, y);
				(pixel.g > 200 && pixel.r < 40 && pixel.b < 40 ? greenPixels : otherPixels)++;
			}
		}
		CHECK(greenPixels > 200);
		CHECK(otherPixels < greenPixels / 20 + 5);

		// vertex() doubles SIZE: the particles cover far more of the picture (they overlap, so not four times
		// as much). VERTEX halved undoes it.
		const uint32_t doubled = CountLit(Fountain(gpu, ParticleBlend::Alpha, ParticleFacing::Camera, true,
			DrawShader("Doubled", "void vertex() { SIZE *= 2.0; }\nvoid fragment() {}\n"), side + "_Doubled"), background);
		CHECK(doubled > plainLit * 3 / 2);
		const Image undone = Fountain(gpu, ParticleBlend::Alpha, ParticleFacing::Camera, true,
			DrawShader("Undone", "void vertex() { SIZE *= 2.0; VERTEX *= 0.5; }\nvoid fragment() {}\n"), side + "_Undone");
		uint32_t lit = 0;
		CHECK(CountDifferent(builtIn, undone, background, lit) < lit / 50 + 5);

		// LIFE: the particles rise as they age, so in red-by-LIFE the higher ones are redder.
		const Image life = Fountain(gpu, ParticleBlend::Alpha, ParticleFacing::Camera, true,
			DrawShader("Life", "void fragment() { COLOR = vec4(LIFE, 0.0, 1.0 - LIFE, 1.0); }\n"), side + "_Life");
		// The column's top and bottom thirds, from where it's lit.
		uint32_t top = c_Size, bottom = 0;
		for (uint32_t y = 0; y < c_Size; y++)
		{
			for (uint32_t x = 0; x < c_Size; x++)
			{
				if (Lit(life, background, x, y))
				{
					top = std::min(top, y);
					bottom = std::max(bottom, y);
				}
			}
		}
		REQUIRE(bottom > top + 9);
		const uint32_t third = (bottom - top) / 3;
		float lowRed = 0.0f, highRed = 0.0f;
		uint32_t low = 0, high = 0;
		for (uint32_t y = top; y <= bottom; y++)
		{
			for (uint32_t x = 0; x < c_Size; x++)
			{
				if (!Lit(life, background, x, y))
					continue;
				const float red = static_cast<float>(life.GetPixel(x, y).r);
				if (y > bottom - third)
				{
					lowRed += red;
					low++;
				}
				else if (y < top + third)
				{
					highRed += red;
					high++;
				}
			}
		}
		REQUIRE(low > 0);
		REQUIRE(high > 0);
		CHECK(highRed / static_cast<float>(high) > lowRed / static_cast<float>(low) + 40.0f);

		// A setting, as the emitter has it.
		const Image tinted = Fountain(gpu, ParticleBlend::Alpha, ParticleFacing::Camera, true,
			DrawShader("Tint", "uniform vec3 tint : color = vec3(1.0);\nvoid fragment() { COLOR = vec4(tint, 1.0); }\n"), side + "_Tint",
			[](ShaderParameters& parameters) { parameters.SetValue("tint", glm::vec4(0.0f, 0.0f, 1.0f, 0.0f)); });
		uint32_t blue = 0;
		for (uint32_t y = 0; y < c_Size; y++)
			for (uint32_t x = 0; x < c_Size; x++)
				blue += Lit(tinted, background, x, y) && tinted.GetPixel(x, y).b > 200 && tinted.GetPixel(x, y).r < 40 ? 1 : 0;
		CHECK(blue > 200);
	}

	// Ribbons: a trail's LIFE grows toward its tail (the older points, at the left); a beam's is 0 all
	// along. UV.x runs along both, from the head.
	Scene scene("Ribbons");
	PlainLook(scene);
	AddRibbons(scene, DrawShader("RibbonLife", "void fragment() { COLOR = vec4(LIFE * 100.0, 1.0, 0.0, 1.0); }\n"));
	const Image ribbons = Draw(scene, "Ribbons_Life");
	// The beam's row (y = 1.6 m) is green with no red; the trail's (y = 0.4 m) is redder at its old end.
	const auto rowOf = [](float height) { return static_cast<uint32_t>(c_Size * (0.5f - (height - 1.0f) / (2.0f * 3.0f * std::tan(glm::radians(25.0f))))); };
	const uint32_t beamRow = rowOf(1.6f), trailRow = rowOf(0.4f);
	uint32_t beamGreen = 0, beamRed = 0;
	for (uint32_t x = 0; x < c_Size; x++)
	{
		if (!Lit(ribbons, background, x, beamRow))
			continue;
		const glm::u8vec4 pixel = ribbons.GetPixel(x, beamRow);
		(pixel.r < 30 && pixel.g > 200 ? beamGreen : beamRed)++;
	}
	CHECK(beamGreen > 40);
	CHECK(beamRed == 0);
	const glm::u8vec4 trailOld = ribbons.GetPixel(c_Size / 5, trailRow);
	const glm::u8vec4 trailNew = ribbons.GetPixel(c_Size * 4 / 5, trailRow);
	CHECK(trailOld.r > trailNew.r + 60);

	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] Mesh debris draws with its material's custom surface shader")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	const Ref<CustomShader> shader = CustomShader::FromSource("GreenChunks.bshader",
		"shader_type surface;\nrender_mode unlit;\nvoid surface() { ALBEDO = vec3(0.0, 1.0, 0.0); }\n");
	REQUIRE(shader->IsReady());
	Ref<Material> material = CreateRef<Material>("Green Chunks");
	material->GetShaderParameters().SetShader(shader);
	// The emitter finds it by path, as it would a project's .bmat file.
	AssetManager::RegisterMaterial("Materials/GreenChunks.bmat", material);

	const Image background = Background();
	for (const bool instanced : { true, false })
	{
		CAPTURE(instanced);
		Scene scene("Debris");
		PlainLook(scene);
		Entity rubble = scene.CreateEntity("Rubble");
		rubble.GetTransform().Translation = glm::vec3(0.0f, 1.0f, 0.0f);
		ParticleEmitterComponent& emitter = rubble.AddComponent<ParticleEmitterComponent>();
		emitter.Look = ParticleLook::Mesh;
		// Instanced: each model's chunks in one batch; otherwise a model's parts, one draw each.
		emitter.Meshes = { "Builtin/Cube" };
		emitter.MeshParts = !instanced;
		emitter.Rate = 0.0f;
		emitter.Burst = 12;
		emitter.Speed = 0.6f;
		emitter.SpreadAngle = 180.0f;
		emitter.GravityScale = 0.0f;
		emitter.Lifetime = 100.0f;
		emitter.LifetimeVariation = 0.0f;
		emitter.StartSize = emitter.EndSize = 0.2f;
		emitter.MeshMaterialPath = "Materials/GreenChunks.bmat";
		emitter.Clamp();
		for (int frame = 0; frame < 20; frame++)
			scene.OnUpdateEditor(Timestep(1.0f / 30.0f));
		REQUIRE(emitter.RuntimeMeshMaterial == material);
		const Image image = Draw(scene, instanced ? "Debris_Instanced" : "Debris_Parts");
		uint32_t green = 0, other = 0;
		for (uint32_t y = 0; y < c_Size; y++)
		{
			for (uint32_t x = 0; x < c_Size; x++)
			{
				if (!Lit(image, background, x, y))
					continue;
				const glm::u8vec4 pixel = image.GetPixel(x, y);
				(pixel.g > 200 && pixel.r < 40 && pixel.b < 40 ? green : other)++;
			}
		}
		CHECK(green > 100);
		CHECK(other < green / 10 + 10);
	}
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

namespace {

	Ref<CustomShader> MotionShader(const char* name, const std::string& code)
	{
		const Ref<CustomShader> shader = CustomShader::FromSource(std::string(name) + ".bshader", "shader_type particles;\n" + code);
		INFO(name << ": " << (shader->GetErrors().empty() ? std::string() : shader->GetErrors().front()));
		REQUIRE(shader->IsReady());
		REQUIRE(shader->GetKind() == CustomShaderKind::Particles);
		return shader;
	}

	// The GPU fountain with a particles shader moving it (and a particle_draw shader, if given).
	Image MovedFountain(const Ref<CustomShader>& motion, const std::string& name, const Ref<CustomShader>& draw = nullptr)
	{
		Scene scene("Fountain");
		PlainLook(scene);
		ParticleEmitterComponent& emitter = AddFountain(scene, true, ParticleBlend::Alpha, ParticleFacing::Camera, true);
		emitter.MotionShader.SetShader(motion);
		emitter.DrawShader.SetShader(draw);
		for (int frame = 0; frame < 45; frame++)
			scene.OnUpdateEditor(Timestep(1.0f / 30.0f));
		return Draw(scene, name.c_str());
	}

	// The middle of the lit pixels, across.
	float LitCenterX(const Image& image, const Image& background)
	{
		double sum = 0.0;
		uint32_t count = 0;
		for (uint32_t y = 0; y < c_Size; y++)
		{
			for (uint32_t x = 0; x < c_Size; x++)
			{
				if (!Lit(image, background, x, y))
					continue;
				sum += x;
				count++;
			}
		}
		return count ? static_cast<float>(sum / count) : -1.0f;
	}

}

TEST_CASE("A particles shader compiles for the GPU emitter's start and step, and has no fragment()")
{
	REQUIRE(CustomShaders::HasCompiler());
	const Ref<CustomShader> shader = MotionShader("Everything", R"(
uniform float pull = 1.0;
uniform sampler2D noise : white;
void start() {
	COLOR = vec4(RANDOM, 1.0, 1.0, 1.0);
	SIZE = 0.5 + RANDOM;
	CUSTOM = vec4(POSITION, float(INDEX));
}
void process() {
	VELOCITY += vec3(0.0, pull * DELTA, 0.0) * textureLod(noise, vec2(LIFE, RANDOM), 0.0).r;
	POSITION += (EMITTER_TRANSFORM * vec4(0.0, 0.0, 0.0, 1.0)).xyz * 0.0;
	ROTATION += DELTA * sin(TIME);
	ACTIVE = AGE < LIFETIME * 0.9;
	CUSTOM.w += DELTA;
}
)");
	CHECK_FALSE(shader->GetSpirv()[static_cast<size_t>(CustomShaderStage::ParticleStart)].empty());
	CHECK_FALSE(shader->GetSpirv()[static_cast<size_t>(CustomShaderStage::ParticleProcess)].empty());
	CHECK(shader->GetSpirv()[static_cast<size_t>(CustomShaderStage::ParticleFragment)].empty());
	CHECK_FALSE(CustomShader::FromSource("Look.bshader", "shader_type particles;\nvoid fragment() {}\n")->IsReady());
	CHECK_FALSE(CustomShader::FromSource("Nothing.bshader", "shader_type particles;\nuniform float a;\n")->IsReady());
	const Ref<CustomShader> discarding = CustomShader::FromSource("Discard.bshader", "shader_type particles;\nvoid process() { discard; }\n");
	CHECK_FALSE(discarding->IsReady());
	REQUIRE_FALSE(discarding->GetErrors().empty());
	CHECK(discarding->GetErrors().front().find("discard") != std::string::npos);
}

TEST_CASE("[gpu] A particles shader moves GPU particles, tints and scales them, turns them off and keeps CUSTOM for drawing")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	const Image background = Background();
	const Image builtIn = Fountain(true, ParticleBlend::Alpha, ParticleFacing::Camera, true, nullptr, "Motion_BuiltIn");
	const uint32_t builtInLit = CountLit(builtIn, background);
	REQUIRE(builtInLit > 200);

	// Empty start() and process() leave the particles as the emitter moves them.
	uint32_t lit = 0;
	const Image empty = MovedFountain(MotionShader("Empty", "void start() {}\nvoid process() {}\n"), "Motion_Empty");
	CHECK(CountDifferent(builtIn, empty, background, lit) < lit / 50 + 5);

	// process() pushes them to the right, after the emitter's own motion.
	const Image pushed = MovedFountain(MotionShader("Pushed", "void process() { POSITION.x += 0.6 * DELTA; }\n"), "Motion_Pushed");
	CHECK(LitCenterX(pushed, background) > LitCenterX(builtIn, background) + 8.0f);

	// start() tints them green (times the emitter's color over life) and doubles their size.
	const Image green = MovedFountain(MotionShader("GreenBig", "void start() { COLOR = vec4(0.0, 1.0, 0.0, 1.0); SIZE = 2.0; }\n"), "Motion_GreenBig");
	uint32_t greenPixels = 0, redPixels = 0;
	for (uint32_t y = 0; y < c_Size; y++)
	{
		for (uint32_t x = 0; x < c_Size; x++)
		{
			if (!Lit(green, background, x, y))
				continue;
			const glm::u8vec4 pixel = green.GetPixel(x, y);
			greenPixels += pixel.g > pixel.r + 30 ? 1 : 0;
			redPixels += pixel.r > pixel.g + 30 ? 1 : 0;
		}
	}
	CHECK(greenPixels > builtInLit * 3 / 2);
	CHECK(redPixels == 0);

	// ACTIVE false at birth: nothing is ever seen; in process(), once they're older than half a second.
	CHECK(CountLit(MovedFountain(MotionShader("Off", "void start() { ACTIVE = false; }\n"), "Motion_Off"), background) == 0);
	const uint32_t young = CountLit(MovedFountain(MotionShader("Young", "void process() { ACTIVE = AGE < 0.5; }\n"), "Motion_Young"), background);
	CHECK(young > 0);
	CHECK(young < builtInLit * 2 / 3);

	// CUSTOM is kept from start() through every process() and reaches a particle_draw shader.
	const Image custom = MovedFountain(MotionShader("Custom", "void start() { CUSTOM = vec4(0.0, 0.0, 1.0, 7.0); }\n"
		"void process() { if (CUSTOM.w != 7.0) { ACTIVE = false; } }\n"), "Motion_Custom",
		DrawShader("ShowCustom", "void fragment() { COLOR = vec4(CUSTOM.rgb, 1.0); }\n"));
	uint32_t blue = 0, notBlue = 0;
	for (uint32_t y = 0; y < c_Size; y++)
	{
		for (uint32_t x = 0; x < c_Size; x++)
		{
			if (!Lit(custom, background, x, y))
				continue;
			const glm::u8vec4 pixel = custom.GetPixel(x, y);
			(pixel.b > 200 && pixel.r < 40 && pixel.g < 40 ? blue : notBlue)++;
		}
	}
	CHECK(blue > 200);
	CHECK(notBlue < blue / 20 + 5);

	// On a CPU emitter a motion shader does nothing (the Inspector says it needs Simulate on GPU).
	Scene cpuScene("Cpu");
	PlainLook(cpuScene);
	ParticleEmitterComponent& cpuEmitter = AddFountain(cpuScene, false, ParticleBlend::Alpha, ParticleFacing::Camera, true);
	cpuEmitter.MotionShader.SetShader(MotionShader("CpuOff", "void start() { ACTIVE = false; }\n"));
	for (int frame = 0; frame < 45; frame++)
		cpuScene.OnUpdateEditor(Timestep(1.0f / 30.0f));
	CHECK(CountLit(Draw(cpuScene, "Motion_Cpu"), background) > 200);

	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("Particle Emitters, Trails and Beams save and load their shaders and settings, and older scenes load without them")
{
	const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "ParticleShaderFiles";
	std::filesystem::remove_all(assets);
	AssetManager::SetAssetDirectory(assets);
	// The asset folder goes back even if a check below stops the test.
	struct RestoreAssets
	{
		~RestoreAssets() { AssetManager::SetAssetDirectory({}); }
	} restoreAssets;
	REQUIRE(FileSystem::WriteTextFile(assets / "Shaders" / "Glow.bshader",
		"shader_type particle_draw;\nuniform float glow = 1.0;\nvoid fragment() { COLOR.rgb *= glow; }\n"));
	REQUIRE(FileSystem::WriteTextFile(assets / "Shaders" / "Push.bshader",
		"shader_type particles;\nuniform vec3 push = vec3(0.0);\nvoid process() { VELOCITY += push * DELTA; }\n"));

	Scene scene("Shaders");
	const auto use = [](ShaderParameters& parameters, const char* path, const char* name, const glm::vec4& value)
	{
		parameters.ShaderPath = path;
		parameters.SetShader(AssetManager::GetShader(path));
		REQUIRE(parameters.HasReadyShader());
		parameters.SetValue(name, value);
	};
	ParticleEmitterComponent& emitter = scene.CreateEntity("Sparks").AddComponent<ParticleEmitterComponent>();
	emitter.SimulateOnGpu = true;
	use(emitter.DrawShader, "Shaders/Glow.bshader", "glow", glm::vec4(2.5f, 0.0f, 0.0f, 0.0f));
	use(emitter.MotionShader, "Shaders/Push.bshader", "push", glm::vec4(0.0f, 1.5f, -2.0f, 0.0f));
	use(scene.CreateEntity("Comet").AddComponent<TrailComponent>().Shader, "Shaders/Glow.bshader", "glow", glm::vec4(3.0f, 0.0f, 0.0f, 0.0f));
	use(scene.CreateEntity("Laser").AddComponent<BeamComponent>().Shader, "Shaders/Glow.bshader", "glow", glm::vec4(0.5f, 0.0f, 0.0f, 0.0f));
	scene.CreateEntity("Plain").AddComponent<ParticleEmitterComponent>();

	const Json json = SceneSerializer::SerializeToJson(scene);
	Scene loaded("Loaded");
	REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
	Entity sparksEntity = loaded.FindEntityByName("Sparks");
	Entity cometEntity = loaded.FindEntityByName("Comet");
	Entity laserEntity = loaded.FindEntityByName("Laser");
	Entity plainEntity = loaded.FindEntityByName("Plain");
	REQUIRE((sparksEntity && cometEntity && laserEntity && plainEntity));
	const ParticleEmitterComponent& sparks = sparksEntity.GetComponent<ParticleEmitterComponent>();
	CHECK(sparks.DrawShader.ShaderPath == "Shaders/Glow.bshader");
	CHECK(sparks.DrawShader.HasReadyShader());
	CHECK(sparks.DrawShader.GetValue("glow")->x == doctest::Approx(2.5f));
	CHECK(sparks.MotionShader.ShaderPath == "Shaders/Push.bshader");
	CHECK(sparks.MotionShader.HasReadyShader());
	CHECK(sparks.MotionShader.GetValue("push") == glm::vec4(0.0f, 1.5f, -2.0f, 0.0f));
	const TrailComponent& trail = cometEntity.GetComponent<TrailComponent>();
	CHECK(trail.Shader.ShaderPath == "Shaders/Glow.bshader");
	CHECK(trail.Shader.GetValue("glow")->x == doctest::Approx(3.0f));
	const BeamComponent& beam = laserEntity.GetComponent<BeamComponent>();
	CHECK(beam.Shader.ShaderPath == "Shaders/Glow.bshader");
	CHECK(beam.Shader.GetValue("glow")->x == doctest::Approx(0.5f));
	const ParticleEmitterComponent& plain = plainEntity.GetComponent<ParticleEmitterComponent>();
	CHECK(plain.DrawShader.ShaderPath.empty());
	CHECK(plain.MotionShader.ShaderPath.empty());
	CHECK(SceneSerializer::SerializeToJson(loaded).dump() == json.dump());

	// A scene saved before these shaders existed has none of their keys: it loads with no shaders.
	Json older = json;
	for (Json& entity : older["Entities"])
	{
		if (entity.contains("ParticleEmitter"))
		{
			entity["ParticleEmitter"].erase("DrawShader");
			entity["ParticleEmitter"].erase("MotionShader");
		}
		for (const char* key : { "Trail", "Beam" })
		{
			if (!entity.contains(key))
				continue;
			for (const char* shaderKey : { "Shader", "ShaderValues", "ShaderTextures" })
				entity[key].erase(shaderKey);
		}
	}
	Scene old("Older");
	REQUIRE(SceneSerializer::DeserializeFromJson(old, older));
	CHECK(old.FindEntityByName("Sparks").GetComponent<ParticleEmitterComponent>().DrawShader.ShaderPath.empty());
	CHECK(old.FindEntityByName("Sparks").GetComponent<ParticleEmitterComponent>().MotionShader.ShaderPath.empty());
	CHECK(old.FindEntityByName("Comet").GetComponent<TrailComponent>().Shader.ShaderPath.empty());
	CHECK(old.FindEntityByName("Laser").GetComponent<BeamComponent>().Shader.ShaderPath.empty());

	std::filesystem::remove_all(assets);
}

TEST_CASE("CPU particles keep their INDEX all their life, while older ones die")
{
	Scene scene("Numbers");
	ParticleEmitterComponent& emitter = AddFountain(scene, false, ParticleBlend::Alpha, ParticleFacing::Camera, true);
	emitter.Lifetime = 0.5f;
	for (int frame = 0; frame < 20; frame++)
		scene.OnUpdateEditor(Timestep(1.0f / 30.0f));
	REQUIRE(emitter.RuntimeParticles.size() > 3);
	const uint32_t youngest = emitter.RuntimeParticles.back().Serial;
	const uint32_t oldest = emitter.RuntimeParticles.front().Serial;
	// Ten more frames: the oldest die, and the youngest stays, with its number.
	for (int frame = 0; frame < 10; frame++)
		scene.OnUpdateEditor(Timestep(1.0f / 30.0f));
	CHECK(emitter.RuntimeParticles.front().Serial > oldest);
	const auto found = std::find_if(emitter.RuntimeParticles.begin(), emitter.RuntimeParticles.end(),
		[youngest](const Particle& particle) { return particle.Serial == youngest; });
	CHECK(found != emitter.RuntimeParticles.end());
	for (size_t i = 1; i < emitter.RuntimeParticles.size(); i++)
		CHECK(emitter.RuntimeParticles[i].Serial > emitter.RuntimeParticles[i - 1].Serial);

	// A restart (as Play's copy gets) numbers from 0 again, however long the emitter ran before.
	ParticleSystem::Reset(emitter, 1);
	for (int frame = 0; frame < 5; frame++)
		scene.OnUpdateEditor(Timestep(1.0f / 30.0f));
	REQUIRE_FALSE(emitter.RuntimeParticles.empty());
	CHECK(emitter.RuntimeParticles.front().Serial == 0);
}

TEST_CASE("[gpu] particle_draw shaders draw hidden particles, follow a reloaded shader, and fall back to the built-in look when broken")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	const Image background = Background();
	for (const bool gpu : { false, true })
	{
		const std::string side = gpu ? "Gpu" : "Cpu";
		CAPTURE(side);

		// Fully transparent particles: none are drawn, until a shader gives them back their alpha.
		const auto hidden = [&](const Ref<CustomShader>& shader, const char* name)
		{
			Scene scene("Hidden");
			PlainLook(scene);
			ParticleEmitterComponent& emitter = AddFountain(scene, gpu, ParticleBlend::Alpha, ParticleFacing::Camera, true);
			emitter.ColorGradient = { { 0.0f, glm::vec4(1.0f, 0.8f, 0.2f, 0.0f) }, { 1.0f, glm::vec4(0.2f, 0.3f, 1.0f, 0.0f) } };
			emitter.DrawShader.SetShader(shader);
			for (int frame = 0; frame < 45; frame++)
				scene.OnUpdateEditor(Timestep(1.0f / 30.0f));
			return CountLit(Draw(scene, (side + name).c_str()), background);
		};
		CHECK(hidden(nullptr, "_Hidden") == 0);
		CHECK(hidden(DrawShader("Shown", "void fragment() { COLOR.a = 1.0; }\n"), "_Shown") > 200);
		if (!gpu)
		{
			// No size, on CPU particles: a shader that gives it back draws them.
			Scene scene("Sizeless");
			PlainLook(scene);
			ParticleEmitterComponent& emitter = AddFountain(scene, false, ParticleBlend::Alpha, ParticleFacing::Camera, true);
			emitter.StartSize = 0.0f;
			emitter.DrawShader.SetShader(DrawShader("Sized", "void vertex() { SIZE = 0.3; }\nvoid fragment() {}\n"));
			for (int frame = 0; frame < 45; frame++)
				scene.OnUpdateEditor(Timestep(1.0f / 30.0f));
			CHECK(CountLit(Draw(scene, "Cpu_Sized"), background) > 200);

			// A fully transparent trail and beam, shown by their shader.
			const auto ribbons = [&](const Ref<CustomShader>& shader, const char* name)
			{
				Scene ribbonScene("HiddenRibbons");
				PlainLook(ribbonScene);
				AddRibbons(ribbonScene, shader, 0.0f);
				return CountLit(Draw(ribbonScene, name), background);
			};
			CHECK(ribbons(nullptr, "Ribbons_Hidden") == 0);
			CHECK(ribbons(DrawShader("RibbonsShown", "void fragment() { COLOR.a = 1.0; }\n"), "Ribbons_Shown") > 200);
		}

		// One scene, its shader reloaded twice: red, then green, then broken (the built-in look).
		Scene scene("Reloaded");
		PlainLook(scene);
		ParticleEmitterComponent& emitter = AddFountain(scene, gpu, ParticleBlend::Alpha, ParticleFacing::Camera, true);
		for (int frame = 0; frame < 45; frame++)
			scene.OnUpdateEditor(Timestep(1.0f / 30.0f));
		const Image builtIn = Draw(scene, (side + "_ReloadBuiltIn").c_str());
		const Ref<CustomShader> shader = DrawShader("Reloaded", "void fragment() { COLOR = vec4(1.0, 0.0, 0.0, 1.0); }\n");
		emitter.DrawShader.SetShader(shader);
		const auto count = [&](const Image& image, bool red)
		{
			uint32_t matching = 0;
			for (uint32_t y = 0; y < c_Size; y++)
			{
				for (uint32_t x = 0; x < c_Size; x++)
				{
					const glm::u8vec4 pixel = image.GetPixel(x, y);
					matching += Lit(image, background, x, y) && (red ? pixel.r > 200 && pixel.g < 40 : pixel.g > 200 && pixel.r < 40) && pixel.b < 40;
				}
			}
			return matching;
		};
		CHECK(count(Draw(scene, (side + "_ReloadRed").c_str()), true) > 200);
		const Ref<CustomShader> green = DrawShader("Reloaded", "void fragment() { COLOR = vec4(0.0, 1.0, 0.0, 1.0); }\n");
		shader->TakeFrom(*green);
		const Image greened = Draw(scene, (side + "_ReloadGreen").c_str());
		CHECK(count(greened, false) > 200);
		CHECK(count(greened, true) == 0);
		const Ref<CustomShader> broken = CustomShader::FromSource("Reloaded.bshader", "shader_type particle_draw;\nvoid fragment() { COLOR = nope; }\n");
		REQUIRE_FALSE(broken->IsReady());
		shader->TakeFrom(*broken);
		uint32_t lit = 0;
		CHECK(CountDifferent(builtIn, Draw(scene, (side + "_ReloadBroken").c_str()), background, lit) == 0);
		CHECK(lit > 200);
	}
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] Two GPU emitters share one particles shader, and a broken reload moves new particles the built-in way")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	const Image background = Background();
	const float builtInX = LitCenterX(Fountain(true, ParticleBlend::Alpha, ParticleFacing::Camera, true, nullptr, "Shared_BuiltIn"), background);
	const Ref<CustomShader> shader = MotionShader("Shared", "void process() { POSITION.x += 0.6 * DELTA; }\n");

	// Two emitters in one place, both pushed right by the same shader.
	Scene scene("Shared");
	PlainLook(scene);
	for (int i = 0; i < 2; i++)
		AddFountain(scene, true, ParticleBlend::Alpha, ParticleFacing::Camera, true).MotionShader.SetShader(shader);
	for (int frame = 0; frame < 45; frame++)
		scene.OnUpdateEditor(Timestep(1.0f / 30.0f));
	CHECK(LitCenterX(Draw(scene, "Shared_Pushed"), background) > builtInX + 8.0f);
	// One set of pipelines for the shader, not one per emitter.
	CHECK(GpuParticleEmitter::GetMotionShaderCount() == 1);

	// The file breaks: once the pushed ones have died (they live 2 seconds), the fountains rise straight again.
	const Ref<CustomShader> broken = CustomShader::FromSource("Shared.bshader", "shader_type particles;\nvoid process() { POSITION = nope; }\n");
	REQUIRE_FALSE(broken->IsReady());
	shader->TakeFrom(*broken);
	for (int frame = 0; frame < 75; frame++)
		scene.OnUpdateEditor(Timestep(1.0f / 30.0f));
	CHECK(LitCenterX(Draw(scene, "Shared_Broken"), background) == doctest::Approx(builtInX).epsilon(0.03));
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}
