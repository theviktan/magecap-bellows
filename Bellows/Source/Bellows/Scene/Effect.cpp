#include "bwpch.h"
#include "Bellows/Scene/Effect.h"

#include <atomic>

namespace Bellows {

	namespace {

		uint64_t NextVersion()
		{
			static std::atomic<uint64_t> s_Counter = 0;
			return ++s_Counter;
		}

	}

	Effect::Effect()
		: m_Version(NextVersion())
	{
	}

	void Effect::Changed()
	{
		m_Version = NextVersion();
	}

	void Effect::SetLength(float seconds)
	{
		m_Length = std::isfinite(seconds) ? std::clamp(seconds, MinLength, MaxLength) : DefaultLength;
		Changed();
	}

	void Effect::SetEntities(Json entities)
	{
		m_Entities = entities.is_array() ? std::move(entities) : Json::array();
		Changed();
	}

	Json Effect::ToJson() const
	{
		Json json;
		json["Effect"] = 1;
		json["Length"] = m_Length;
		json["Entities"] = m_Entities;
		return json;
	}

	Ref<Effect> Effect::FromJson(const Json& json)
	{
		if (!json.is_object())
			return nullptr;
		auto entities = json.find("Entities");
		if (entities == json.end() || !entities->is_array())
			return nullptr;
		Ref<Effect> effect = CreateRef<Effect>();
		float length = DefaultLength;
		JsonRead(json, "Length", length);
		if (!std::isfinite(length) || length < MinLength || length > MaxLength)
		{
			JsonReadIssues::Report(json, "Length");
			length = std::isfinite(length) ? std::clamp(length, MinLength, MaxLength) : DefaultLength;
		}
		effect->m_Length = length;
		effect->m_Entities = *entities;
		return effect;
	}

}
