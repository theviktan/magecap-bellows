#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	// What a transition's condition asks of a parameter.
	enum class TransitionTest : uint8_t
	{
		Greater = 0,	// A number above Value
		Less,			// A number below Value
		Equal,			// A number at Value (within a thousandth)
		NotEqual,
		IsTrue,			// A flag that's on
		IsFalse,		// A flag that's off
		Triggered		// A trigger that's set (the transition uses it up)
	};

	const char* TransitionTestToString(TransitionTest test);
	std::optional<TransitionTest> TransitionTestFromString(std::string_view text);

	struct TransitionCondition
	{
		std::string Parameter;
		TransitionTest Test = TransitionTest::Greater;
		float Value = 0.0f;				// For Greater, Less, Equal and NotEqual

		static constexpr size_t MaxConditions = 16;		// A transition's

		bool operator==(const TransitionCondition&) const = default;
	};

	// A move from one state to another, taken the first frame all its conditions hold (and, with an exit
	// time, once the state's clip has played that far).
	struct AnimationTransition
	{
		static constexpr size_t MaxTransitions = 256;	// An Animator's

		std::string From;					// A state's name; empty = from any state (but not to itself)
		std::string To;
		std::vector<TransitionCondition> Conditions;	// All must hold; none = at once (with an exit time: then)
		float Fade = 0.2f;					// Seconds of crossfade, 0 to 10
		bool HasExitTime = false;
		float ExitTime = 1.0f;				// How far through the state's clip, 0 to 1 (1 = its end)

		bool operator==(const AnimationTransition&) const = default;
	};

	// A state of the Animator's state machine: what it plays while there.
	struct AnimationState
	{
		static constexpr size_t MaxStates = 64;			// An Animator's
		static constexpr size_t MaxNameLength = 64;

		std::string Name = "State";
		std::string Motion;					// A clip or blend space; empty plays nothing (the rest pose)
		float Speed = 1.0f;					// Times as fast; -10 to 10
		bool Loop = true;
		glm::vec2 Position { 0.0f };		// Where the editor's graph shows it

		bool operator==(const AnimationState&) const = default;
	};

}
