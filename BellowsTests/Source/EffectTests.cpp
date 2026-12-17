#include <doctest/doctest.h>

#include "EffectLayers.h"
#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Effect.h"
#include "Bellows/Scene/EffectSystem.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/ParticleSystem.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"

#include <filesystem>

using namespace Bellows;

namespace {

	// A small project of its own for each test's effect files.
	std::filesystem::path UseEffectProject(const char* name)
	{
		const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "Effects" / name;
		std::filesystem::remove_all(assets);
		std::filesystem::create_directories(assets / "Effects");
		AssetManager::SetAssetDirectory(assets);
		AssetManager::ClearCache();
		return assets;
	}

	// "Effects/Boom.beffect", one second long: sparks at once for half a second, a light from 0.2 s to
	// 0.6 s fading out, and a camera shake at 0.5 s.
	Ref<Effect> SaveBoom(float length = 1.0f)
	{
		Scene maker("Maker");
		Entity root = maker.CreateEntity("Boom");
		Entity sparks = maker.CreateChildEntity(root, "Sparks");
		EffectLayerComponent& sparkLayer = sparks.AddComponent<EffectLayerComponent>();
		sparkLayer.Start = 0.0f;
		sparkLayer.Duration = 0.5f;
		ParticleEmitterComponent& emitter = sparks.AddComponent<ParticleEmitterComponent>();
		emitter.Burst = 5;
		emitter.Rate = 0.0f;
		emitter.Looping = false;
		emitter.Lifetime = 0.3f;
		emitter.LifetimeVariation = 0.0f;

		Entity glow = maker.CreateChildEntity(root, "Glow");
		EffectLayerComponent& glowLayer = glow.AddComponent<EffectLayerComponent>();
		glowLayer.Start = 0.2f;
		glowLayer.Duration = 0.4f;
		glowLayer.Fade = { { 0.0f, 1.0f }, { 1.0f, 0.0f } };
		glow.AddComponent<PointLightComponent>().Intensity = 8.0f;

		Entity thump = maker.CreateChildEntity(root, "Thump");
		EffectLayerComponent& thumpLayer = thump.AddComponent<EffectLayerComponent>();
		thumpLayer.Start = 0.5f;
		thumpLayer.ShakeStrength = 2.0f;
		thumpLayer.ShakeLength = 0.3f;

		Ref<Effect> effect = CreateRef<Effect>();
		effect->SetLength(length);
		effect->SetEntities(SceneSerializer::SerializeEntityTree(root));
		REQUIRE(AssetManager::SaveEffect(effect, "Effects/Boom.beffect"));
		return effect;
	}

	Entity FindLayer(Scene& scene, Entity player, const char* name)
	{
		const EffectComponent& effect = player.GetComponent<EffectComponent>();
		Entity root = scene.TryGetEntityByUUID(effect.RuntimeRoot);
		if (!root)
			return {};
		for (Entity child : root.GetChildren())
		{
			if (child.GetName() == name)
				return child;
		}
		return {};
	}

	void Step(Scene& scene, float seconds, int frames)
	{
		for (int i = 0; i < frames; i++)
			scene.OnUpdateRuntime(Timestep(seconds));
	}

}

TEST_CASE("An effect file: its length and layers saved, read back and held to their limits")
{
	UseEffectProject("File");
	const Ref<Effect> saved = SaveBoom(1.5f);
	AssetManager::ClearCache();
	const Ref<Effect> read = AssetManager::GetEffect("Effects/Boom.beffect");
	REQUIRE(read);
	CHECK(read->GetLength() == doctest::Approx(1.5f));
	REQUIRE(read->GetEntities().size() == 4);	// The root and its three layers
	CHECK(read->GetEntities()[0]["Name"] == "Boom");
	CHECK(read->GetVersion() != saved->GetVersion());

	// Each change makes a new version, so players make their layers again.
	const uint64_t before = read->GetVersion();
	read->SetLength(0.0f);
	CHECK(read->GetLength() == doctest::Approx(Effect::MinLength));
	CHECK(read->GetVersion() != before);
	read->SetLength(std::nanf(""));
	CHECK(read->GetLength() == doctest::Approx(Effect::DefaultLength));

	Json bad = saved->ToJson();
	bad["Length"] = 99999.0f;
	REQUIRE(Effect::FromJson(bad));
	CHECK(Effect::FromJson(bad)->GetLength() == doctest::Approx(Effect::MaxLength));
	CHECK_FALSE(Effect::FromJson(Json { { "Length", 1.0f } }));
	CHECK_FALSE(Effect::FromJson(Json::array()));
	CHECK_FALSE(AssetManager::GetEffect("Effects/Missing.beffect"));
	CHECK(AssetManager::GetAssetType("Effects/Boom.beffect") == AssetType::Effect);
}

TEST_CASE("Effect layers: where they end, how a light fades and how far a shake is felt")
{
	EffectLayerComponent layer;
	layer.Start = 0.5f;
	CHECK(EffectSystem::GetLayerEnd(layer, 2.0f) == doctest::Approx(2.0f));
	layer.Duration = 1.0f;
	CHECK(EffectSystem::GetLayerEnd(layer, 2.0f) == doctest::Approx(1.5f));
	CHECK(EffectSystem::GetLayerEnd(layer, 1.2f) == doctest::Approx(1.2f));

	// No fade keys: steady. Keys run over the layer, from its start to its end.
	CHECK(EffectSystem::GetFade(layer, 1.0f, 2.0f) == doctest::Approx(1.0f));
	layer.Fade = { { 0.0f, 1.0f }, { 1.0f, 0.0f } };
	CHECK(EffectSystem::GetFade(layer, 0.5f, 2.0f) == doctest::Approx(1.0f));
	CHECK(EffectSystem::GetFade(layer, 1.0f, 2.0f) == doctest::Approx(0.5f));
	CHECK(EffectSystem::GetFade(layer, 1.5f, 2.0f) == doctest::Approx(0.0f));

	layer.ShakeStrength = 2.0f;
	CHECK(EffectSystem::GetShakeStrength(layer, 500.0f) == doctest::Approx(2.0f));
	layer.ShakeRadius = 10.0f;
	CHECK(EffectSystem::GetShakeStrength(layer, 0.0f) == doctest::Approx(2.0f));
	CHECK(EffectSystem::GetShakeStrength(layer, 5.0f) == doctest::Approx(1.0f));
	CHECK(EffectSystem::GetShakeStrength(layer, 12.0f) == doctest::Approx(0.0f));

	layer.Start = -3.0f;
	layer.Duration = std::nanf("");
	layer.ShakeStrength = 50.0f;
	layer.Fade = { { 0.8f, 2.0f }, { 0.2f, 0.5f }, { 3.0f, -1.0f } };
	EffectSystem::Clamp(layer);
	CHECK(layer.Start == 0.0f);
	CHECK(layer.Duration == 0.0f);
	CHECK(layer.ShakeStrength == doctest::Approx(CameraShake::MaxStrength));
	REQUIRE(layer.Fade.size() == 3);
	CHECK(layer.Fade[0].Time == doctest::Approx(0.2f));
	CHECK(layer.Fade[2].Time == doctest::Approx(1.0f));
	CHECK(layer.Fade[2].Value == 0.0f);
}

TEST_CASE("An Effect component plays its layers at their times, finishes, loops and is saved without them")
{
	UseEffectProject("Play");
	SaveBoom();

	Ref<Scene> edited = CreateRef<Scene>("Effects");
	Entity camera = edited->CreateEntity("Camera");
	camera.AddComponent<CameraComponent>().Primary = true;
	camera.GetTransform().Translation = glm::vec3(0.0f, 0.0f, 5.0f);
	Entity blast = edited->CreateEntity("Blast");
	EffectComponent& placed = blast.AddComponent<EffectComponent>();
	placed.EffectPath = "Effects/Boom.beffect";

	// In the editor it plays too: its layers are made under it, but they are never saved.
	edited->OnUpdateEditor(Timestep(0.05f));
	REQUIRE(blast.GetComponent<EffectComponent>().RuntimeRoot != 0);
	Entity editorRoot = edited->TryGetEntityByUUID(blast.GetComponent<EffectComponent>().RuntimeRoot);
	REQUIRE(editorRoot);
	CHECK(editorRoot.GetParent() == blast);
	CHECK(editorRoot.HasComponent<GeneratedComponent>());
	CHECK(edited->GetGeneratedOwner(FindLayer(*edited, blast, "Sparks")) == blast);
	const Json json = SceneSerializer::SerializeToJson(*edited);
	CHECK(json.dump().find("Sparks") == std::string::npos);
	Scene loaded("Loaded");
	REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
	Entity loadedBlast = loaded.FindEntityByName("Blast");
	REQUIRE(loadedBlast);
	CHECK(loadedBlast.GetComponent<EffectComponent>().EffectPath == "Effects/Boom.beffect");
	CHECK(loadedBlast.GetComponent<EffectComponent>().PlayOnStart);
	CHECK(loadedBlast.GetChildren().empty());

	// In play it starts afresh.
	Ref<Scene> game = Scene::Copy(edited);
	game->OnRuntimeStart();
	Entity player = game->FindEntityByName("Blast");
	REQUIRE(player);
	Step(*game, 0.1f, 1);	// 0.1 s
	Entity sparks = FindLayer(*game, player, "Sparks");
	Entity glow = FindLayer(*game, player, "Glow");
	Entity thump = FindLayer(*game, player, "Thump");
	REQUIRE(sparks);
	REQUIRE(glow);
	REQUIRE(thump);
	CHECK(game->IsActiveInHierarchy(sparks));
	CHECK(sparks.GetComponent<ParticleEmitterComponent>().RuntimeParticles.size() == 5);
	CHECK_FALSE(game->IsActiveInHierarchy(glow));
	CHECK_FALSE(game->IsActiveInHierarchy(thump));
	CHECK_FALSE(game->GetCameraShake().IsShaking());

	Step(*game, 0.1f, 2);	// 0.3 s: the light is on, a quarter through its fade
	CHECK(game->IsActiveInHierarchy(glow));
	CHECK(glow.GetComponent<EffectLayerComponent>().RuntimeFade == doctest::Approx(0.75f).epsilon(0.02));
	CHECK(game->GetEffectFade(glow) == doctest::Approx(0.75f).epsilon(0.02));

	Step(*game, 0.1f, 3);	// 0.6 s: the sparks' layer ended and its particles died; the shake started
	CHECK(sparks.GetComponent<EffectLayerComponent>().RuntimeEnded);
	CHECK_FALSE(game->IsActiveInHierarchy(sparks));
	CHECK(game->IsActiveInHierarchy(thump));
	CHECK(game->GetCameraShake().IsShaking());
	CHECK(game->GetCameraShake().GetCurrentStrength() > 0.5f);	// Strength 2, fading over 0.3 s

	Step(*game, 0.1f, 5);	// 1.1 s: past its end, everything off
	const EffectComponent& done = player.GetComponent<EffectComponent>();
	CHECK_FALSE(done.RuntimePlaying);
	CHECK_FALSE(done.RuntimeFinishing);
	CHECK(done.RuntimeTime == doctest::Approx(1.0f));
	CHECK_FALSE(game->IsActiveInHierarchy(glow));
	CHECK_FALSE(game->IsActiveInHierarchy(thump));
	CHECK(game->FindEntityByName("Blast"));	// A placed Effect stays

	// Looping, it plays again from the start each time round.
	player.GetComponent<EffectComponent>().Looping = true;
	EffectSystem::Play(player);
	Step(*game, 0.1f, 12);	// 1.2 s: round again, 0.2 s in
	CHECK(player.GetComponent<EffectComponent>().RuntimePlaying);
	CHECK(player.GetComponent<EffectComponent>().RuntimeTime == doctest::Approx(0.2f).epsilon(0.01));
	CHECK(game->IsActiveInHierarchy(FindLayer(*game, player, "Sparks")));
	CHECK(FindLayer(*game, player, "Sparks").GetComponent<EffectLayerComponent>().RuntimeStarted);

	// Stopped with clear, everything goes at once.
	EffectSystem::Stop(player, true);
	Step(*game, 0.1f, 1);
	CHECK_FALSE(player.GetComponent<EffectComponent>().RuntimePlaying);
	CHECK(FindLayer(*game, player, "Sparks").GetComponent<ParticleEmitterComponent>().RuntimeParticles.empty());
	CHECK_FALSE(game->IsActiveInHierarchy(FindLayer(*game, player, "Sparks")));

	// Editing the effect makes its layers again.
	const UUID oldRoot = player.GetComponent<EffectComponent>().RuntimeRoot;
	Ref<Effect> asset = AssetManager::GetEffect("Effects/Boom.beffect");
	asset->SetLength(0.8f);
	Step(*game, 0.1f, 2);
	CHECK(player.GetComponent<EffectComponent>().RuntimeRoot != oldRoot);
	CHECK_FALSE(game->TryGetEntityByUUID(oldRoot));
	game->OnRuntimeStop();
}

TEST_CASE("play_effect's entity plays once and removes itself; one on an entity follows it")
{
	UseEffectProject("PlayAt");
	SaveBoom(0.6f);
	Scene scene("PlayAt");
	scene.OnRuntimeStart();
	std::string error;
	Entity boom = EffectSystem::PlayAt(scene, "Effects/Boom.beffect", glm::vec3(3.0f, 1.0f, 0.0f), {}, error);
	REQUIRE(boom);
	CHECK(error.empty());
	CHECK(boom.GetName() == "Boom");
	CHECK(boom.GetTransform().Translation == glm::vec3(3.0f, 1.0f, 0.0f));
	CHECK(boom.GetComponent<EffectComponent>().RuntimePlaying);
	Step(scene, 0.1f, 3);
	CHECK(scene.FindEntityByName("Boom"));
	Step(scene, 0.1f, 8);
	CHECK_FALSE(scene.FindEntityByName("Boom"));

	Entity torch = scene.CreateEntity("Torch");
	torch.GetTransform().Translation = glm::vec3(-2.0f, 0.0f, 0.0f);
	Entity onTorch = EffectSystem::PlayAt(scene, "Effects/Boom.beffect", glm::vec3(0.0f), torch, error);
	REQUIRE(onTorch);
	CHECK(onTorch.GetParent() == torch);
	CHECK(scene.GetWorldPosition(onTorch) == glm::vec3(-2.0f, 0.0f, 0.0f));

	CHECK_FALSE(EffectSystem::PlayAt(scene, "Effects/Missing.beffect", glm::vec3(0.0f), {}, error));
	CHECK(error == "The effect 'Effects/Missing.beffect' can't be read");
	scene.OnRuntimeStop();
}

TEST_CASE("An Effect says why it plays nothing, and an effect inside an effect's layers doesn't play")
{
	UseEffectProject("Errors");
	Scene scene("Errors");
	Entity empty = scene.CreateEntity("Empty");
	empty.AddComponent<EffectComponent>();
	Entity missing = scene.CreateEntity("Missing");
	missing.AddComponent<EffectComponent>().EffectPath = "Effects/Nope.beffect";
	scene.OnUpdateEditor(Timestep(0.1f));
	CHECK(empty.GetComponent<EffectComponent>().RuntimeError == "Choose an effect (.beffect) to play");
	CHECK(missing.GetComponent<EffectComponent>().RuntimeError == "The effect 'Effects/Nope.beffect' can't be read");

	// An effect whose layer plays the effect itself.
	Scene maker("Maker");
	Entity root = maker.CreateEntity("Loop");
	Entity inner = maker.CreateChildEntity(root, "Inner");
	inner.AddComponent<EffectLayerComponent>();
	inner.AddComponent<EffectComponent>().EffectPath = "Effects/Loop.beffect";
	Ref<Effect> loop = CreateRef<Effect>();
	loop->SetEntities(SceneSerializer::SerializeEntityTree(root));
	REQUIRE(AssetManager::SaveEffect(loop, "Effects/Loop.beffect"));
	Entity outer = scene.CreateEntity("Outer");
	outer.AddComponent<EffectComponent>().EffectPath = "Effects/Loop.beffect";
	for (int i = 0; i < 5; i++)
		scene.OnUpdateEditor(Timestep(0.1f));
	Entity innerCopy = FindLayer(scene, outer, "Inner");
	REQUIRE(innerCopy);
	CHECK(innerCopy.GetComponent<EffectComponent>().RuntimeError == "An Effect inside another effect's layers doesn't play");
	CHECK(innerCopy.GetComponent<EffectComponent>().RuntimeRoot == 0);
}

TEST_CASE("The effect tab's layers: each kind added under the root, named, and known again")
{
	Scene scene("Tab");
	Entity root = scene.CreateEntity("Boom");
	for (int i = 0; i < c_EffectLayerKindCount; i++)
	{
		const EffectLayerKind kind = static_cast<EffectLayerKind>(i);
		CHECK(EffectLayers::FromScriptName(EffectLayers::GetScriptName(kind)) == kind);
		Entity layer = EffectLayers::Add(scene, root, kind, 0.25f);
		REQUIRE(layer);
		CHECK(layer.GetParent() == root);
		CHECK(layer.GetName() == EffectLayers::GetLabel(kind));
		CHECK(layer.GetComponent<EffectLayerComponent>().Start == doctest::Approx(0.25f));
		CHECK(EffectLayers::GetKind(layer) == kind);
	}
	CHECK_FALSE(EffectLayers::FromScriptName("smoke"));
	CHECK(EffectLayers::Add(scene, root, EffectLayerKind::Light, 0.0f).GetName() == "Light 2");
	// A light starts as a flash; mesh debris falls and collides.
	Entity light = EffectLayers::Add(scene, root, EffectLayerKind::Light, 0.0f);
	CHECK(light.GetComponent<EffectLayerComponent>().Fade.size() == 3);
	Entity debris = EffectLayers::Add(scene, root, EffectLayerKind::MeshDebris, 0.0f);
	CHECK(debris.GetComponent<ParticleEmitterComponent>().GravityScale == 1.0f);
	CHECK(debris.GetComponent<ParticleEmitterComponent>().Collision == ParticleCollision::Light);
	CHECK_FALSE(EffectLayers::Add(scene, Entity(), EffectLayerKind::Sound, 0.0f));

	// Ruler labels stay at least the asked distance apart.
	CHECK(EffectLayers::GetRulerStep(1000.0f, 50.0f) == doctest::Approx(0.05f));
	CHECK(EffectLayers::GetRulerStep(220.0f, 50.0f) == doctest::Approx(0.25f));
	CHECK(EffectLayers::GetRulerStep(220.0f, 56.0f) == doctest::Approx(0.5f));
	CHECK(EffectLayers::GetRulerStep(10.0f, 56.0f) == doctest::Approx(10.0f));
}

TEST_CASE("A layer's burst is born in its first frame, even when the layer is shorter than a frame")
{
	UseEffectProject("Flash");
	{
		Scene maker("Maker");
		Entity root = maker.CreateEntity("Flash");
		const auto addFlash = [&](const char* name, float duration)
		{
			Entity layerEntity = maker.CreateChildEntity(root, name);
			EffectLayerComponent& layer = layerEntity.AddComponent<EffectLayerComponent>();
			layer.Duration = duration;
			ParticleEmitterComponent& emitter = layerEntity.AddComponent<ParticleEmitterComponent>();
			emitter.Burst = 5;
			emitter.Rate = 0.0f;
			emitter.Looping = false;
			emitter.Lifetime = 0.1f;
			emitter.LifetimeVariation = 0.0f;
		};
		addFlash("Two Frames", 0.03f);
		addFlash("Blink", 0.005f);
		Ref<Effect> effect = CreateRef<Effect>();
		effect->SetLength(0.5f);
		effect->SetEntities(SceneSerializer::SerializeEntityTree(root));
		REQUIRE(AssetManager::SaveEffect(effect, "Effects/Flash.beffect"));
	}
	Scene scene("Flash");
	scene.OnRuntimeStart();
	std::string error;
	Entity flash = EffectSystem::PlayAt(scene, "Effects/Flash.beffect", glm::vec3(0.0f), {}, error);
	REQUIRE(flash);
	const float frame = 1.0f / 60.0f;
	Step(scene, frame, 1);
	for (const char* name : { "Two Frames", "Blink" })
	{
		CAPTURE(name);
		Entity layer = FindLayer(scene, flash, name);
		REQUIRE(layer);
		CHECK(scene.IsActiveInHierarchy(layer));
		CHECK(layer.GetComponent<ParticleEmitterComponent>().RuntimeParticles.size() == 5);
	}
	// Both have ended now; their particles live on until they die, and the layers go off after them.
	Step(scene, frame, 2);
	CHECK(FindLayer(scene, flash, "Two Frames").GetComponent<ParticleEmitterComponent>().RuntimeParticles.size() == 5);
	Step(scene, frame, 6);
	CHECK_FALSE(scene.IsActiveInHierarchy(FindLayer(scene, flash, "Blink")));
	scene.OnRuntimeStop();
}
