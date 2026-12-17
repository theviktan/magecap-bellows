#pragma once

#include "Bellows/Scene/Entity.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	class Scene;

	// What the effect tab adds as a layer: each kind is a child of the effect's root with an Effect Layer
	// and the component that shows it, set up as a starting point for that kind.
	enum class EffectLayerKind
	{
		Particles = 0,
		MeshDebris,
		Trail,
		Beam,
		EffectShape,
		Light,
		Sound,
		CameraShake,
	};
	inline constexpr int c_EffectLayerKindCount = 8;

	namespace EffectLayers {

		// "Particles", "Mesh Debris"... as the Add Layer menu says it; and its script name ("particles",
		// "mesh_debris", ...).
		const char* GetLabel(EffectLayerKind kind);
		const char* GetScriptName(EffectLayerKind kind);
		std::optional<EffectLayerKind> FromScriptName(std::string_view name);

		// Adds a layer of 'kind' under 'root', starting at 'start' seconds, named after its kind (made unique
		// among the root's children). Returns it.
		Entity Add(Scene& scene, Entity root, EffectLayerKind kind, float start);

		// What a layer shows, from its components (a layer with none of them is a camera shake).
		EffectLayerKind GetKind(Entity layer);

		// The starter effects the editor offers (Resources/Effects: Starters.json and a .beffect for each), by group.
		struct StarterGroup
		{
			std::string Name;
			std::vector<std::string> Effects;
		};
		std::vector<StarterGroup> LoadStarters(const std::filesystem::path& folder);

		// Writes a new effect at 'assetPath' in the active project: blank with an empty 'starter', or a copy of
		// that starter from 'folder', with the models it uses copied to the project's Effects/Models (those
		// already there are kept). False with the reason in 'outError'.
		bool CreateEffect(const std::filesystem::path& folder, const std::string& starter, const std::string& assetPath, std::string& outError);

		// A ruler step for 'pixelsPerSecond' that keeps labels about 'minimumPixels' apart: 0.05, 0.1,
		// 0.25, 0.5, 1, 2, 5, 10... seconds.
		float GetRulerStep(float pixelsPerSecond, float minimumPixels);

	}

}
