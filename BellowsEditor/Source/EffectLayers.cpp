#include "EffectLayers.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Effect.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Serialization/JsonUtils.h"

#include <array>
#include <string>

namespace Bellows::EffectLayers {

	namespace {

		struct KindInfo
		{
			const char* Label;
			const char* ScriptName;
		};

		constexpr std::array<KindInfo, c_EffectLayerKindCount> c_Kinds = { {
			{ "Particles", "particles" },
			{ "Mesh Debris", "mesh_debris" },
			{ "Trail", "trail" },
			{ "Beam", "beam" },
			{ "Effect Shape", "effect_shape" },
			{ "Light", "light" },
			{ "Sound", "sound" },
			{ "Camera Shake", "camera_shake" },
		} };

		std::string UniqueChildName(Entity root, const std::string& base)
		{
			const auto taken = [&](const std::string& name)
			{
				for (Entity child : root.GetChildren())
				{
					if (child.GetName() == name)
						return true;
				}
				return false;
			};
			if (!taken(base))
				return base;
			for (int n = 2; ; n++)
			{
				const std::string name = base + " " + std::to_string(n);
				if (!taken(name))
					return name;
			}
		}

	}

	const char* GetLabel(EffectLayerKind kind)
	{
		return c_Kinds[static_cast<size_t>(kind)].Label;
	}

	const char* GetScriptName(EffectLayerKind kind)
	{
		return c_Kinds[static_cast<size_t>(kind)].ScriptName;
	}

	std::optional<EffectLayerKind> FromScriptName(std::string_view name)
	{
		for (size_t i = 0; i < c_Kinds.size(); i++)
		{
			if (name == c_Kinds[i].ScriptName)
				return static_cast<EffectLayerKind>(i);
		}
		return std::nullopt;
	}

	Entity Add(Scene& scene, Entity root, EffectLayerKind kind, float start)
	{
		if (!root)
			return {};
		Entity layer = scene.CreateChildEntity(root, UniqueChildName(root, GetLabel(kind)));
		EffectLayerComponent& timing = layer.AddComponent<EffectLayerComponent>();
		timing.Start = std::isfinite(start) ? std::clamp(start, 0.0f, EffectLayerComponent::MaxTime) : 0.0f;
		switch (kind)
		{
			case EffectLayerKind::Particles:
			{
				// A burst of sparks that fade: a start for most effects.
				ParticleEmitterComponent& emitter = layer.AddComponent<ParticleEmitterComponent>();
				emitter.Looping = false;
				emitter.Rate = 0.0f;
				emitter.Burst = 24;
				emitter.Speed = 4.0f;
				emitter.SpreadAngle = 60.0f;
				emitter.Lifetime = 0.6f;
				emitter.Clamp();
				break;
			}
			case EffectLayerKind::MeshDebris:
			{
				ParticleEmitterComponent& emitter = layer.AddComponent<ParticleEmitterComponent>();
				emitter.Look = ParticleLook::Mesh;
				emitter.Meshes = { "Builtin/Cube" };
				emitter.Looping = false;
				emitter.Rate = 0.0f;
				emitter.Burst = 12;
				emitter.Speed = 4.0f;
				emitter.SpreadAngle = 60.0f;
				emitter.Lifetime = 3.0f;
				emitter.StartSize = emitter.EndSize = 0.15f;
				emitter.GravityScale = 1.0f;
				emitter.SpinSpeed = 360.0f;
				emitter.SpinVariation = 180.0f;
				emitter.Collision = ParticleCollision::Light;
				emitter.Dust = true;
				emitter.Clamp();
				break;
			}
			case EffectLayerKind::Trail:
				layer.AddComponent<TrailComponent>();
				break;
			case EffectLayerKind::Beam:
				layer.AddComponent<BeamComponent>();
				break;
			case EffectLayerKind::EffectShape:
				layer.AddComponent<EffectShapeComponent>();
				break;
			case EffectLayerKind::Light:
			{
				// A flash: bright at once, fading out over half a second.
				PointLightComponent& light = layer.AddComponent<PointLightComponent>();
				light.Color = glm::vec3(1.0f, 0.75f, 0.45f);
				light.Intensity = 6.0f;
				timing.Duration = 0.5f;
				timing.Fade = { { 0.0f, 1.0f }, { 0.15f, 0.4f }, { 1.0f, 0.0f } };
				break;
			}
			case EffectLayerKind::Sound:
				layer.AddComponent<AudioSourceComponent>();
				break;
			case EffectLayerKind::CameraShake:
				timing.ShakeStrength = 0.5f;
				timing.ShakeLength = 0.4f;
				break;
		}
		return layer;
	}

	EffectLayerKind GetKind(Entity layer)
	{
		if (const auto* emitter = layer.TryGetComponent<ParticleEmitterComponent>())
			return emitter->Look == ParticleLook::Mesh ? EffectLayerKind::MeshDebris : EffectLayerKind::Particles;
		if (layer.HasComponent<TrailComponent>())
			return EffectLayerKind::Trail;
		if (layer.HasComponent<BeamComponent>())
			return EffectLayerKind::Beam;
		if (layer.HasComponent<EffectShapeComponent>())
			return EffectLayerKind::EffectShape;
		if (layer.HasComponent<PointLightComponent>() || layer.HasComponent<SpotLightComponent>())
			return EffectLayerKind::Light;
		if (layer.HasComponent<AudioSourceComponent>())
			return EffectLayerKind::Sound;
		return EffectLayerKind::CameraShake;
	}

	std::vector<StarterGroup> LoadStarters(const std::filesystem::path& folder)
	{
		std::vector<StarterGroup> groups;
		const std::optional<std::string> text = FileSystem::ReadTextFile(folder / "Starters.json");
		const Json json = text ? ParseJson(*text) : Json();
		if (!json.is_object() || !json.contains("Groups") || !json["Groups"].is_array())
			return groups;
		for (const Json& entry : json["Groups"])
		{
			StarterGroup group;
			JsonRead(entry, "Name", group.Name);
			JsonRead(entry, "Effects", group.Effects);
			if (!group.Name.empty() && !group.Effects.empty())
				groups.push_back(std::move(group));
		}
		return groups;
	}

	bool CreateEffect(const std::filesystem::path& folder, const std::string& starter, const std::string& assetPath, std::string& outError)
	{
		if (starter.empty())
		{
			if (!AssetManager::SaveEffect(CreateRef<Effect>(), assetPath))
			{
				outError = "'" + assetPath + "' couldn't be written.";
				return false;
			}
			return true;
		}
		const std::optional<std::string> text = FileSystem::ReadTextFile(folder / (starter + ".beffect"));
		const Json json = text ? ParseJson(*text) : Json();
		Ref<Effect> effect = Effect::FromJson(json);
		if (!effect)
		{
			outError = "The starter effect '" + starter + "' can't be read: the editor's Resources/Effects folder may be incomplete.";
			return false;
		}
		// The models it names under Effects/Models come with it.
		static constexpr std::string_view c_ModelFolder = "Effects/Models/";
		const std::string dump = json.dump();
		for (size_t at = dump.find(c_ModelFolder); at != std::string::npos; at = dump.find(c_ModelFolder, at + 1))
		{
			const size_t end = dump.find('"', at);
			if (end == std::string::npos)
				break;
			const std::string model = dump.substr(at, end - at);
			const std::filesystem::path target = AssetManager::GetAbsolutePath(model);
			if (FileSystem::Exists(target))
				continue;
			const std::filesystem::path source = folder / "Models" / std::filesystem::path(model).filename();
			std::error_code error;
			std::filesystem::create_directories(target.parent_path(), error);
			if (error || !std::filesystem::copy_file(source, target, error) || error)
			{
				outError = "The model '" + model + "' the starter uses couldn't be copied into the project.";
				return false;
			}
		}
		if (!AssetManager::SaveEffect(effect, assetPath))
		{
			outError = "'" + assetPath + "' couldn't be written.";
			return false;
		}
		return true;
	}

	float GetRulerStep(float pixelsPerSecond, float minimumPixels)
	{
		static constexpr float c_Steps[] = { 0.05f, 0.1f, 0.25f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f, 30.0f, 60.0f, 120.0f, 300.0f };
		for (float step : c_Steps)
		{
			if (step * pixelsPerSecond >= minimumPixels)
				return step;
		}
		return 600.0f;
	}

}
