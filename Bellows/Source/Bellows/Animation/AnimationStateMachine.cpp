#include "bwpch.h"
#include "Bellows/Animation/AnimationStateMachine.h"

namespace Bellows {

	namespace {

		constexpr const char* c_TestNames[] = { "Greater", "Less", "Equal", "NotEqual", "IsTrue", "IsFalse", "Triggered" };

	}

	const char* TransitionTestToString(TransitionTest test)
	{
		const size_t index = static_cast<size_t>(test);
		return index < std::size(c_TestNames) ? c_TestNames[index] : c_TestNames[0];
	}

	std::optional<TransitionTest> TransitionTestFromString(std::string_view text)
	{
		for (size_t i = 0; i < std::size(c_TestNames); i++)
		{
			if (text == c_TestNames[i])
				return static_cast<TransitionTest>(i);
		}
		return std::nullopt;
	}

}
