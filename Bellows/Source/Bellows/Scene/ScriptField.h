#pragma once

#include "Bellows/Core/UUID.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <variant>

namespace Bellows {

	// An entity of the same scene picked for a script field, by its ID. 0 means none; an ID whose entity
	// was deleted since stays as it is, and the script reads it as none.
	struct ScriptFieldEntity
	{
		UUID ID = 0;

		bool operator==(const ScriptFieldEntity& other) const { return static_cast<uint64_t>(ID) == static_cast<uint64_t>(other.ID); }
	};

	// A value exposed by a script and edited in the inspector. Python script classes declare fields as
	// annotated class attributes (`speed: float = 4.0`, `target: bellows.Entity = None`); ForgeScript
	// scripts as top-level `set speed to 4.0` or `set target as Entity to nothing`.
	using ScriptFieldValue = std::variant<bool, int64_t, double, std::string, glm::vec2, glm::vec3, glm::vec4, ScriptFieldEntity>;

	enum class ScriptFieldType : uint8_t
	{
		Bool = 0,
		Int,
		Float,
		String,
		Vec2,
		Vec3,
		Vec4,
		Entity,
	};

	inline ScriptFieldType GetScriptFieldType(const ScriptFieldValue& value)
	{
		return static_cast<ScriptFieldType>(value.index());
	}

	const char* ScriptFieldTypeToString(ScriptFieldType type);

	// Converts 'value' to the type of 'field' when both are numbers (a whole number set on a decimal
	// field, or the other way round, for example from a script's set_field). Whole-number fields round.
	// Returns false when the types cannot be converted; values of the same type are returned unchanged.
	bool ConvertScriptFieldValue(const ScriptFieldValue& value, const ScriptFieldValue& field, ScriptFieldValue& outValue);

}
