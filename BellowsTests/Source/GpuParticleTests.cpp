#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Core/Application.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Renderer/GpuParticles.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/ParticleSystem.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <cstdlib>
#include <string>

using namespace Bellows;

TEST_CASE("A GPU emitter's limits, and what the CPU hands its GPU steps")
{
	ParticleEmitterComponent emitter;
	CHECK_FALSE(emitter.SimulateOnGpu);
	emitter.MaxParticles = 500000;
	emitter.Rate = 300000.0f;
	emitter.Burst = 50000;
	emitter.Clamp();
	CHECK(emitter.MaxParticles == ParticleEmitterComponent::MaxMaxParticles);
	CHECK(emitter.Rate == ParticleEmitterComponent::MaxRate);
	CHECK(emitter.Burst == ParticleEmitterComponent::MaxBurst);

	emitter.SimulateOnGpu = true;
	emitter.MaxParticles = 2000000;
	emitter.Rate = 300000.0f;
	emitter.Burst = 50000;
	emitter.Clamp();
	CHECK(emitter.MaxParticles == ParticleEmitterComponent::MaxGpuParticles);
	CHECK(emitter.Rate == 300000.0f);
	CHECK(emitter.Burst == 50000);

	// The CPU keeps time and counts what to send; the particles themselves wait for the GPU step.
	emitter.Rate = 100.0f;
	emitter.Burst = 7;
	emitter.Looping = true;
	ParticleSystem::Reset(emitter, 42);
	ParticleSystem::Update(emitter, glm::mat4(1.0f), glm::vec3(0.0f, -9.8f, 0.0f), 0.1f);
	CHECK(emitter.RuntimeParticles.empty());
	CHECK(emitter.RuntimeGpuSend == 7 + 10);
	CHECK(emitter.RuntimeGpuStep == doctest::Approx(0.1f));
	ParticleSystem::Emit(emitter, 20000);
	ParticleSystem::Update(emitter, glm::mat4(1.0f), glm::vec3(0.0f), 0.1f);
	CHECK(emitter.RuntimeGpuSend == 7 + 10 + 20000 + 10);

	// The step's settings, as the compute passes read them.
	emitter.WorldSpace = false;
	emitter.GravityScale = 2.0f;
	emitter.SizeCurve = { { 0.0f, 1.0f }, { 1.0f, 0.0f } };
	const glm::mat4 turned = glm::rotate(glm::mat4(1.0f), glm::radians(90.0f), glm::vec3(0.0f, 0.0f, 1.0f));
	const ShaderInterop::GpuParticleData data = ParticleSystem::GetGpuData(emitter, turned, glm::vec3(0.0f, -10.0f, 0.0f));
	CHECK(data.Counts.x == emitter.RuntimeGpuSend);
	CHECK(data.Counts.y == emitter.MaxParticles);
	CHECK(data.Size.z == 2.0f);
	// In a turned emitter's own space, gravity pulls along its local X.
	CHECK(data.Pull.x == doctest::Approx(-20.0f));
	CHECK(std::abs(data.Pull.y) < 1e-4f);
	CHECK(data.Life.z == 0.0f);

	// Stopping with clear empties the GPU's particles at its next step; a fresh start gets new storage.
	ParticleSystem::Stop(emitter, true);
	CHECK(emitter.RuntimeGpuClear);
	CHECK(emitter.RuntimeGpuSend == 0);
	ParticleSystem::Reset(emitter, 42);
	CHECK_FALSE(emitter.RuntimeGpuClear);
	CHECK_FALSE(emitter.RuntimeGpu);

	// Saved and loaded.
	Scene scene("GpuSaved");
	Entity entity = scene.CreateEntity("Sparks");
	entity.AddComponent<ParticleEmitterComponent>(emitter);
	Scene loaded("Loaded");
	REQUIRE(SceneSerializer::DeserializeFromJson(loaded, SceneSerializer::SerializeToJson(scene)));
	Entity copy = loaded.FindEntityByName("Sparks");
	REQUIRE(copy);
	CHECK(copy.GetComponent<ParticleEmitterComponent>().SimulateOnGpu);
	CHECK(copy.GetComponent<ParticleEmitterComponent>().MaxParticles == ParticleEmitterComponent::MaxGpuParticles);
}

namespace {

	// Steps until the GPU's count of live particles is current (it reads back a few steps late).
	uint32_t SettledCount(GpuParticleEmitter& emitter, ShaderInterop::GpuParticleData data)
	{
		data.Counts.x = 0;
		data.Step.x = 0.0f;
		for (int i = 0; i < 4; i++)
			emitter.Step(data, false);
		Renderer::GetDevice()->waitForIdle();
		return emitter.GetAliveCount();
	}

}

TEST_CASE("[gpu] A GPU emitter sends, keeps, ages and clears its particles, never more than it has room for")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	ParticleEmitterComponent settings;
	settings.SimulateOnGpu = true;
	settings.Lifetime = 10.0f;
	settings.LifetimeVariation = 0.0f;
	ParticleSystem::Reset(settings, 7);

	GpuParticleEmitter emitter(1000);
	REQUIRE(emitter.IsValid());
	CHECK(emitter.GetCapacity() == 1000);
	CHECK_FALSE(emitter.HasStepped());

	ShaderInterop::GpuParticleData data = ParticleSystem::GetGpuData(settings, glm::mat4(1.0f), glm::vec3(0.0f));
	data.Counts.x = 300;
	data.Step.x = 0.1f;
	emitter.Step(data, false);
	CHECK(emitter.HasStepped());
	CHECK(SettledCount(emitter, data) == 300);

	// Asked for more than there's room for: it fills up and stops there.
	data.Counts.x = 5000;
	emitter.Step(data, false);
	CHECK(SettledCount(emitter, data) == 1000);

	// They live out their lives: ten seconds later, none is left, and the slots are free again.
	data.Counts.x = 0;
	data.Step.x = 0.25f;
	for (int i = 0; i < 41; i++)
		emitter.Step(data, false);
	CHECK(SettledCount(emitter, data) == 0);
	data.Counts.x = 640;
	data.Step.x = 0.1f;
	emitter.Step(data, false);
	CHECK(SettledCount(emitter, data) == 640);

	// Cleared: none left.
	data.Counts.x = 0;
	emitter.Step(data, true);
	CHECK(SettledCount(emitter, data) == 0);

	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

namespace {

	constexpr uint32_t c_Size = 160;

	RenderCamera SideCamera()
	{
		RenderCamera camera;
		camera.Position = glm::vec3(0.0f, 1.0f, 3.0f);
		camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		camera.Projection = Math::PerspectiveProjection(glm::radians(50.0f), 1.0f, 0.1f, 100.0f);
		return camera;
	}

	// A column of particles rising from the origin with nothing random about where they are: every
	// setting that would scatter them is off, so the CPU and the GPU put each in the same place.
	void PlainLook(Scene& scene)
	{
		SceneRendererSettings& rendering = scene.GetSettings().Rendering;
		rendering.ToneMapper = Tonemapper::None;
		rendering.BloomEnabled = false;
		rendering.SSAOEnabled = false;
		rendering.FXAAEnabled = false;
		rendering.ShadowsEnabled = false;
		rendering.Vignette = 0.0f;
	}

	Scene& MakeFountain(Scene& scene, bool gpu, ParticleBlend blend, ParticleFacing facing, bool worldSpace)
	{
		PlainLook(scene);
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
		return scene;
	}

	Image RunAndDraw(Scene& scene, SceneRenderer& renderer)
	{
		for (int frame = 0; frame < 45; frame++)
			scene.OnUpdateEditor(Timestep(1.0f / 30.0f));
		for (int frame = 0; frame < 2; frame++)
			scene.OnRender(renderer, SideCamera());
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	}

	// Pixels that differ by more than a few steps of 255 (the GPU rounds its own way), and the pixels
	// of 'a' the particles changed from the empty 'background'.
	uint32_t CountDifferent(const Image& a, const Image& b, const Image& background, uint32_t& lit)
	{
		uint32_t different = 0;
		lit = 0;
		for (uint32_t y = 0; y < a.Height; y++)
		{
			for (uint32_t x = 0; x < a.Width; x++)
			{
				const glm::ivec4 pa(a.GetPixel(x, y));
				const glm::ivec4 pb(b.GetPixel(x, y));
				const glm::ivec4 delta = glm::abs(pa - pb);
				if (std::max({ delta.r, delta.g, delta.b }) > 6)
					different++;
				const glm::ivec4 empty(background.GetPixel(x, y));
				const glm::ivec4 change = glm::abs(pa - empty);
				if (std::max({ change.r, change.g, change.b }) > 20)
					lit++;
			}
		}
		return different;
	}

}

TEST_CASE("[gpu] GPU particles look like the same particles on the CPU, in every facing and blend")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	SceneRenderer emptyRenderer;
	emptyRenderer.SetViewportSize(c_Size, c_Size);
	Scene emptyScene("Empty");
	PlainLook(emptyScene);
	const Image background = RunAndDraw(emptyScene, emptyRenderer);

	struct Case
	{
		std::string Name;
		ParticleBlend Blend;
		ParticleFacing Facing;
		bool WorldSpace;
	};
	for (const Case& test : { Case { "AdditiveCamera", ParticleBlend::Additive, ParticleFacing::Camera, true },
		Case { "AlphaSorted", ParticleBlend::Alpha, ParticleFacing::Camera, true },
		Case { "Stretched", ParticleBlend::Additive, ParticleFacing::Stretched, true },
		Case { "FlatLocal", ParticleBlend::Alpha, ParticleFacing::Flat, false } })
	{
		CAPTURE(test.Name);
		SceneRenderer cpuRenderer, gpuRenderer;
		cpuRenderer.SetViewportSize(c_Size, c_Size);
		gpuRenderer.SetViewportSize(c_Size, c_Size);
		Scene cpuScene("Cpu"), gpuScene("Gpu");
		const Image cpu = RunAndDraw(MakeFountain(cpuScene, false, test.Blend, test.Facing, test.WorldSpace), cpuRenderer);
		const Image gpu = RunAndDraw(MakeFountain(gpuScene, true, test.Blend, test.Facing, test.WorldSpace), gpuRenderer);
		REQUIRE(gpu.IsValid());
		uint32_t lit = 0;
		const uint32_t different = CountDifferent(cpu, gpu, background, lit);
		gpu.SavePNG(BellowsTests::GetTestOutputDirectory() / ("GpuParticles_" + test.Name + ".png"));
		cpu.SavePNG(BellowsTests::GetTestOutputDirectory() / ("CpuParticles_" + test.Name + ".png"));
		MESSAGE(test.Name << ": " << lit << " lit pixels, " << different << " differ");
		CHECK(lit > 200);
		// Edges of quads may land a pixel apart; the picture is the same.
		CHECK(different < lit / 50 + 5);
	}
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}
