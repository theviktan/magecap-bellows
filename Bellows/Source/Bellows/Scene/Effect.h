#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Serialization/JsonUtils.h"

#include <cstdint>

namespace Bellows {

	// A visual effect (.beffect): an explosion, a spell, a campfire. It holds an entity tree saved like a
	// prefab's (a root, and under it one entity per layer: a particle emitter, a trail, a beam, an effect
	// shape, a light, a sound or a camera shake, each with an Effect Layer saying when it plays) and how
	// long the effect lasts. Made in the editor's effect tab; Effect components play it.
	class Effect
	{
	public:
		static constexpr float MinLength = 0.05f, MaxLength = 600.0f, DefaultLength = 2.0f;

		Effect();

		float GetLength() const { return m_Length; }
		// Held to MinLength to MaxLength.
		void SetLength(float seconds);
		// The root and its layers, as SceneSerializer::SerializeEntityTree writes them (the root first).
		const Json& GetEntities() const { return m_Entities; }
		void SetEntities(Json entities);

		// Different after every change (and for every effect ever made), so Effect components playing it
		// make their layers again when it's edited.
		uint64_t GetVersion() const { return m_Version; }

		Json ToJson() const;
		// Null when 'json' isn't an effect (no entity list); a bad length keeps the default and is reported
		// to the active JsonReadIssues.
		static Ref<Effect> FromJson(const Json& json);
	private:
		void Changed();
	private:
		float m_Length = DefaultLength;
		Json m_Entities = Json::array();
		uint64_t m_Version = 0;
	};

}
