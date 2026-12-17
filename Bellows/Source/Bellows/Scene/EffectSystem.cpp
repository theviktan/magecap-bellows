#include "bwpch.h"
#include "Bellows/Scene/EffectSystem.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Audio/AudioEngine.h"
#include "Bellows/Renderer/GpuParticles.h"
#include "Bellows/Scene/CameraShake.h"
#include "Bellows/Scene/EffectShapeSystem.h"
#include "Bellows/Scene/ParticleSystem.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scene/TrailSystem.h"
#include "Bellows/Scripting/ScriptApi.h"

#include <filesystem>

namespace Bellows::EffectSystem {

	namespace {

		// More wraps of a looping effect than this in one step are skipped over (a tiny effect after a hitch).
		constexpr int c_MaxWraps = 4;

		// The layers of an effect: the root's children that have an Effect Layer.
		std::vector<Entity> GetLayers(Entity root)
		{
			std::vector<Entity> layers;
			if (!root)
				return layers;
			for (Entity child : root.GetChildren())
			{
				if (child.HasComponent<EffectLayerComponent>())
					layers.push_back(child);
			}
			return layers;
		}

		// An entity and everything under it.
		void ForTree(Entity entity, const std::function<void(Entity)>& visit)
		{
			visit(entity);
			for (Entity child : entity.GetChildren())
				ForTree(child, visit);
		}

		bool HasLiveParticles(Entity entity)
		{
			bool alive = false;
			ForTree(entity, [&](Entity at)
			{
				if (const auto* emitter = at.TryGetComponent<ParticleEmitterComponent>())
				{
					// Sent but not born yet: a layer shorter than a frame still shows its burst.
					if (emitter->RuntimePending > 0 || emitter->RuntimeGpuSend > 0)
						alive = true;
					else if (emitter->SimulateOnGpu)
						alive = alive || (emitter->RuntimeGpu && emitter->RuntimeGpu->GetAliveCount() > 0);
					else
						alive = alive || !emitter->RuntimeParticles.empty();
				}
			});
			return alive;
		}

		void StartLayer(Scene& scene, Entity entity, EffectLayerComponent& layer)
		{
			layer.RuntimeStarted = true;
			layer.RuntimeEnded = false;
			layer.RuntimeFade = 1.0f;
			scene.SetActive(entity, true);
			ForTree(entity, [&](Entity at)
			{
				if (auto* emitter = at.TryGetComponent<ParticleEmitterComponent>())
				{
					// Its own Play On Start would send a second burst at its next update.
					emitter->RuntimeStarted = true;
					ParticleSystem::Play(*emitter);
				}
				if (auto* trail = at.TryGetComponent<TrailComponent>())
					TrailSystem::Clear(*trail);
				// A shape that plays once plays from its start.
				if (auto* shape = at.TryGetComponent<EffectShapeComponent>())
					EffectShapeSystem::Play(*shape);
				if (at.HasComponent<AudioSourceComponent>() && scene.GetAudio())
					scene.GetAudio()->Play(at);
			});
			if (layer.ShakeStrength > 0.0f)
			{
				// Felt by the camera that draws the game, by how far it is from the layer.
				float distance = 0.0f;
				if (Entity camera = scene.GetPrimaryCameraEntity())
					distance = glm::distance(scene.GetWorldPosition(camera), scene.GetWorldPosition(entity));
				const float strength = GetShakeStrength(layer, distance);
				if (strength > 0.0f)
					scene.GetCameraShake().Start(strength, layer.ShakeLength);
			}
		}

		// Emitters stop sending; with 'clear' their particles go too. The layer goes off once no particle
		// of it is alive (its light at once).
		void EndLayer(Scene& scene, Entity entity, EffectLayerComponent& layer, bool clear)
		{
			layer.RuntimeEnded = true;
			layer.RuntimeFade = 0.0f;
			ForTree(entity, [&](Entity at)
			{
				if (auto* emitter = at.TryGetComponent<ParticleEmitterComponent>())
				{
					// Particles the layer already sent are still born, unless they're cleared.
					const uint32_t sent = emitter->RuntimePending;
					ParticleSystem::Stop(*emitter, clear);
					if (!clear)
						emitter->RuntimePending = sent;
				}
				if (at.HasComponent<AudioSourceComponent>() && scene.GetAudio() && clear)
					scene.GetAudio()->Stop(at);
			});
			if (!HasLiveParticles(entity))
				scene.SetActive(entity, false);
		}

		// Every layer off and waiting for its start; with 'clear', particles already sent go too.
		void ResetLayers(Scene& scene, Entity root, bool clear)
		{
			for (Entity entity : GetLayers(root))
			{
				EffectLayerComponent& layer = entity.GetComponent<EffectLayerComponent>();
				if (layer.RuntimeStarted && !layer.RuntimeEnded)
					EndLayer(scene, entity, layer, clear);
				else if (clear)
					EndLayer(scene, entity, layer, true);
				layer.RuntimeStarted = false;
				layer.RuntimeEnded = false;
			}
		}

		// Steps the layers under 'root' from 'time' by 'seconds' on an effect 'length' long: starts and ends
		// them as the time passes them, and fades their lights. True when it reached the end without looping.
		bool Advance(Scene& scene, Entity root, float length, bool looping, float& time, float seconds)
		{
			const std::vector<Entity> layers = GetLayers(root);
			bool finished = false;
			float to = time + seconds;
			for (int wrap = 0; ; wrap++)
			{
				const float reached = std::min(to, length);
				for (Entity layerEntity : layers)
				{
					EffectLayerComponent& layer = layerEntity.GetComponent<EffectLayerComponent>();
					if (!layer.RuntimeStarted && layer.Start <= reached && layer.Start < length)
						StartLayer(scene, layerEntity, layer);
					if (layer.RuntimeStarted && !layer.RuntimeEnded && GetLayerEnd(layer, length) <= reached && GetLayerEnd(layer, length) < length)
						EndLayer(scene, layerEntity, layer, false);
				}
				if (to < length)
				{
					time = to;
					break;
				}
				// The end of the effect: every layer still on ends with it.
				for (Entity layerEntity : layers)
				{
					EffectLayerComponent& layer = layerEntity.GetComponent<EffectLayerComponent>();
					if (layer.RuntimeStarted && !layer.RuntimeEnded)
						EndLayer(scene, layerEntity, layer, false);
				}
				if (!looping)
				{
					time = length;
					finished = true;
					break;
				}
				// Round again: particles already sent live on.
				to -= length;
				if (wrap + 1 >= c_MaxWraps)
					to = std::fmod(to, length);
				for (Entity layerEntity : layers)
				{
					EffectLayerComponent& layer = layerEntity.GetComponent<EffectLayerComponent>();
					layer.RuntimeStarted = false;
					layer.RuntimeEnded = false;
				}
			}
			for (Entity layerEntity : layers)
			{
				EffectLayerComponent& layer = layerEntity.GetComponent<EffectLayerComponent>();
				if (layer.RuntimeStarted && !layer.RuntimeEnded)
					layer.RuntimeFade = GetFade(layer, time, length);
			}
			return finished;
		}

		// Ended layers go off once their last particle has died. True while any ended layer's particles live.
		bool SettleLayers(Scene& scene, Entity root)
		{
			bool alive = false;
			for (Entity layerEntity : GetLayers(root))
			{
				const EffectLayerComponent& layer = layerEntity.GetComponent<EffectLayerComponent>();
				if (!layer.RuntimeEnded || !scene.IsActiveInHierarchy(layerEntity))
					continue;
				if (HasLiveParticles(layerEntity))
					alive = true;
				else
					scene.SetActive(layerEntity, false);
			}
			return alive;
		}

		// Makes the effect's layers again when its file or path changed. The root, or a null entity when
		// there's nothing to play (the reason in RuntimeError).
		Entity Refresh(Scene& scene, Entity entity, EffectComponent& effect)
		{
			Ref<Effect> asset = effect.EffectPath.empty() ? nullptr : AssetManager::GetEffect(effect.EffectPath);
			Entity root = effect.RuntimeRoot != 0 ? scene.TryGetEntityByUUID(effect.RuntimeRoot) : Entity();
			if (!asset)
			{
				effect.RuntimeError = effect.EffectPath.empty() ? "Choose an effect (.beffect) to play"
					: "The effect '" + effect.EffectPath + "' can't be read";
				if (root)
					scene.DestroyEntity(root);
				effect.RuntimeEffect = nullptr;
				effect.RuntimeBuiltVersion = 0;
				effect.RuntimeRoot = 0;
				effect.RuntimePlaying = false;
				return {};
			}
			if (root && asset == effect.RuntimeEffect && asset->GetVersion() == effect.RuntimeBuiltVersion)
				return root;

			if (root)
				scene.DestroyEntity(root);
			effect.RuntimeEffect = asset;
			effect.RuntimeBuiltVersion = asset->GetVersion();
			effect.RuntimeRoot = 0;
			effect.RuntimeTime = 0.0f;
			effect.RuntimeError.clear();
			if (asset->GetEntities().empty())
			{
				effect.RuntimeError = "The effect '" + effect.EffectPath + "' has no layers yet";
				return {};
			}
			root = SceneSerializer::DeserializeEntityTree(scene, asset->GetEntities(), true, entity);
			if (!root)
			{
				effect.RuntimeError = "The effect '" + effect.EffectPath + "' couldn't be made";
				return {};
			}
			root.AddOrReplaceComponent<GeneratedComponent>().Owner = entity.GetUUID();
			effect.RuntimeRoot = root.GetUUID();
			ForTree(root, [&](Entity at)
			{
				// Nothing plays on its own: each layer's parts start with the layer.
				if (auto* emitter = at.TryGetComponent<ParticleEmitterComponent>())
				{
					emitter->RuntimeStarted = true;
					ParticleSystem::Stop(*emitter, true);
				}
				if (at.HasComponent<AudioSourceComponent>() && scene.GetAudio())
					scene.GetAudio()->Stop(at);
			});
			for (Entity layerEntity : GetLayers(root))
			{
				EffectLayerComponent& layer = layerEntity.GetComponent<EffectLayerComponent>();
				Clamp(layer);
				layer.RuntimeStarted = false;
				layer.RuntimeEnded = false;
				scene.SetActive(layerEntity, false);
			}
			return root;
		}

	}

	float GetLayerEnd(const EffectLayerComponent& layer, float effectLength)
	{
		return layer.Duration > 0.0f ? std::min(layer.Start + layer.Duration, effectLength) : effectLength;
	}

	float GetFade(const EffectLayerComponent& layer, float time, float effectLength)
	{
		if (layer.Fade.empty())
			return 1.0f;
		const float span = GetLayerEnd(layer, effectLength) - layer.Start;
		const float t = span > 0.0f ? std::clamp((time - layer.Start) / span, 0.0f, 1.0f) : 1.0f;
		return std::max(ParticleSystem::EvaluateCurve(layer.Fade, t, 1.0f), 0.0f);
	}

	float GetShakeStrength(const EffectLayerComponent& layer, float distance)
	{
		if (layer.ShakeStrength <= 0.0f)
			return 0.0f;
		if (layer.ShakeRadius <= 0.0f)
			return layer.ShakeStrength;
		const float left = 1.0f - std::max(distance, 0.0f) / layer.ShakeRadius;
		return layer.ShakeStrength * std::clamp(left, 0.0f, 1.0f);
	}

	void Clamp(EffectLayerComponent& layer)
	{
		const auto held = [](float value, float low, float high, float fallback)
		{
			return std::isfinite(value) ? std::clamp(value, low, high) : fallback;
		};
		layer.Start = held(layer.Start, 0.0f, EffectLayerComponent::MaxTime, 0.0f);
		layer.Duration = held(layer.Duration, 0.0f, EffectLayerComponent::MaxTime, 0.0f);
		layer.ShakeStrength = held(layer.ShakeStrength, 0.0f, CameraShake::MaxStrength, 0.0f);
		layer.ShakeLength = held(layer.ShakeLength, 0.0f, CameraShake::MaxSeconds, 0.4f);
		layer.ShakeRadius = held(layer.ShakeRadius, 0.0f, 100000.0f, 0.0f);
		std::erase_if(layer.Fade, [](const ParticleCurveKey& key) { return !std::isfinite(key.Time) || !std::isfinite(key.Value); });
		for (ParticleCurveKey& key : layer.Fade)
		{
			key.Time = std::clamp(key.Time, 0.0f, 1.0f);
			key.Value = std::clamp(key.Value, 0.0f, 100.0f);
		}
		std::stable_sort(layer.Fade.begin(), layer.Fade.end(), [](const ParticleCurveKey& a, const ParticleCurveKey& b) { return a.Time < b.Time; });
		if (layer.Fade.size() > EffectLayerComponent::MaxFadeKeys)
			layer.Fade.resize(EffectLayerComponent::MaxFadeKeys);
	}

	void PreviewStep(Scene& scene, Entity root, float length, float& time, float seconds)
	{
		if (!root)
			return;
		length = std::isfinite(length) ? std::clamp(length, Effect::MinLength, Effect::MaxLength) : Effect::DefaultLength;
		seconds = std::isfinite(seconds) ? std::max(seconds, 0.0f) : 0.0f;
		Advance(scene, root, length, true, time, seconds);
		SettleLayers(scene, root);
		// Layers turned on this step are updated by the systems that run next in the same frame.
		scene.RefreshActiveStates();
	}

	void PreviewStop(Scene& scene, Entity root)
	{
		for (Entity entity : GetLayers(root))
		{
			EffectLayerComponent& layer = entity.GetComponent<EffectLayerComponent>();
			ForTree(entity, [](Entity at)
			{
				if (auto* emitter = at.TryGetComponent<ParticleEmitterComponent>())
					ParticleSystem::Stop(*emitter, true);
			});
			layer.RuntimeStarted = false;
			layer.RuntimeEnded = false;
			layer.RuntimeFade = 1.0f;
			scene.SetActive(entity, true);
		}
	}

	void PreviewStart(Scene& scene, Entity root)
	{
		ResetLayers(scene, root, true);
		for (Entity entity : GetLayers(root))
			scene.SetActive(entity, false);
	}

	void Play(Entity entity)
	{
		if (!entity || !entity.HasComponent<EffectComponent>())
			return;
		Scene& scene = *entity.GetScene();
		Entity root = Refresh(scene, entity, entity.GetComponent<EffectComponent>());
		EffectComponent& effect = entity.GetComponent<EffectComponent>();
		effect.RuntimeStarted = true;
		effect.RuntimeTime = 0.0f;
		if (!root)
			return;
		ResetLayers(scene, root, true);
		effect.RuntimePlaying = true;
		effect.RuntimeFinishing = false;
	}

	void Stop(Entity entity, bool clear)
	{
		if (!entity || !entity.HasComponent<EffectComponent>())
			return;
		Scene& scene = *entity.GetScene();
		EffectComponent& effect = entity.GetComponent<EffectComponent>();
		effect.RuntimeStarted = true;
		effect.RuntimePlaying = false;
		effect.RuntimeFinishing = false;
		Entity root = effect.RuntimeRoot != 0 ? scene.TryGetEntityByUUID(effect.RuntimeRoot) : Entity();
		for (Entity layerEntity : GetLayers(root))
		{
			EffectLayerComponent& layer = layerEntity.GetComponent<EffectLayerComponent>();
			if ((layer.RuntimeStarted && !layer.RuntimeEnded) || clear)
				EndLayer(scene, layerEntity, layer, clear);
		}
	}

	Entity PlayAt(Scene& scene, const std::string& effectPath, const glm::vec3& position, Entity parent, std::string& outError)
	{
		if (!AssetManager::GetEffect(effectPath))
		{
			outError = "The effect '" + effectPath + "' can't be read";
			return {};
		}
		const std::string name = std::filesystem::path(effectPath).stem().string();
		Entity entity = scene.CreateEntity(name.empty() ? "Effect" : name);
		if (parent)
			scene.SetParent(entity, parent, false);
		entity.GetTransform().Translation = position;
		EffectComponent& effect = entity.AddComponent<EffectComponent>();
		effect.EffectPath = effectPath;
		effect.PlayOnStart = false;
		effect.RuntimeAutoDestroy = true;
		Play(entity);
		return entity;
	}

	void Update(Scene& scene, float seconds)
	{
		seconds = std::isfinite(seconds) ? std::max(seconds, 0.0f) : 0.0f;
		std::vector<Entity> players;
		for (const entt::entity handle : scene.GetActiveEntitiesWith<EffectComponent>())
			players.emplace_back(handle, &scene);

		std::vector<std::pair<UUID, bool>> finished;	// The entity, and whether it goes now
		for (Entity entity : players)
		{
			if (!entity || scene.IsPendingDestroy(entity))
				continue;
			// An effect among another effect's layers would make layers under layers without end.
			if (Entity owner = scene.GetGeneratedOwner(entity); owner && owner.HasComponent<EffectComponent>())
			{
				entity.GetComponent<EffectComponent>().RuntimeError = "An Effect inside another effect's layers doesn't play";
				continue;
			}
			Entity root = Refresh(scene, entity, entity.GetComponent<EffectComponent>());
			EffectComponent& effect = entity.GetComponent<EffectComponent>();
			if (!root)
				continue;
			if (!effect.RuntimeStarted)
			{
				effect.RuntimeStarted = true;
				if (effect.PlayOnStart)
				{
					Play(entity);
					root = scene.TryGetEntityByUUID(effect.RuntimeRoot);
					if (!root)
						continue;
				}
			}

			const float length = effect.RuntimeEffect->GetLength();
			bool justFinished = false;
			if (effect.RuntimePlaying)
			{
				justFinished = Advance(scene, root, length, effect.Looping, effect.RuntimeTime, seconds);
				if (justFinished)
					effect.RuntimePlaying = false;
			}
			const bool alive = SettleLayers(scene, root);
			// A finished effect is done when its last particle has died.
			if (justFinished)
				effect.RuntimeFinishing = true;
			if (effect.RuntimeFinishing && !alive)
			{
				effect.RuntimeFinishing = false;
				finished.emplace_back(entity.GetUUID(), effect.RuntimeAutoDestroy);
			}
		}

		// Layers turned on this step are updated by the systems that run next in the same frame.
		scene.RefreshActiveStates();

		// Scripts hear of it once every effect has stepped, so one that plays or removes an effect can't
		// disturb the walk above.
		for (const auto& [id, remove] : finished)
		{
			Entity entity = scene.TryGetEntityByUUID(id);
			if (!entity || scene.IsPendingDestroy(entity))
				continue;
			Scripting::ScriptEntity source;
			source.SceneID = scene.GetID();
			source.ID = id;
			Scripting::EmitScriptEventAbout(source, "effect finished", { source });
			if (remove)
			{
				Entity stillThere = scene.TryGetEntityByUUID(id);
				if (stillThere)
					scene.DestroyEntity(stillThere);
			}
		}
	}

}
