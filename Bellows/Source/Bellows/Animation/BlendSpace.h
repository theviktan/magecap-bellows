#pragma once

#include "Bellows/Animation/AnimationClip.h"
#include "Bellows/Core/Base.h"

#include <glm/glm.hpp>

#include <string>
#include <vector>

namespace Bellows {

	// A clip placed at a spot of a blend space: Walk at speed 1.5, Run at 5.
	struct BlendSpacePoint
	{
		std::string Clip;
		glm::vec2 Position { 0.0f };	// x for a 1D space; x and y for a 2D one

		bool operator==(const BlendSpacePoint&) const = default;
	};

	// Clips blended by one or two of the Animator's parameters: walk to run by speed, or strafing by
	// speed and direction. The clips' times are kept in step (a walk's and a run's footfalls line up).
	struct BlendSpace
	{
		static constexpr size_t MaxSpaces = 16;		// An Animator's
		static constexpr size_t MaxPoints = 32;		// A space's
		static constexpr size_t MaxNameLength = 64;

		std::string Name = "Locomotion";
		bool TwoD = false;
		std::string ParameterX = "speed";
		std::string ParameterY;			// 2D only
		std::vector<BlendSpacePoint> Points;

		bool operator==(const BlendSpace&) const = default;
	};

	// A blend space with its clips found: what an AnimationPlayer plays.
	class BlendSpaceMotion
	{
	public:
		// Null when none of the space's clips is among 'clips' (points whose clip is missing are left out).
		static Ref<BlendSpaceMotion> Create(const BlendSpace& space, const std::vector<Ref<AnimationClip>>& clips);

		const std::string& GetName() const { return m_Name; }
		bool IsTwoD() const { return m_TwoD; }
		size_t GetCount() const { return m_Clips.size(); }
		const Ref<AnimationClip>& GetClip(size_t index) const { return m_Clips[index]; }
		glm::vec2 GetPosition(size_t index) const { return m_Positions[index]; }
		// The space as it was defined, to tell when it has been edited.
		const BlendSpace& GetDefinition() const { return m_Definition; }

		// How much each clip shows at 'input', adding up to 1. A 1D space blends the two points either
		// side of x (held to its ends); a 2D one uses gradient bands, so any layout of points works.
		void ComputeWeights(glm::vec2 input, std::vector<float>& outWeights) const;
		// The length of one round for these weights: the clips' lengths by how much each shows.
		float GetDuration(const std::vector<float>& weights) const;
	private:
		std::string m_Name;
		bool m_TwoD = false;
		std::vector<Ref<AnimationClip>> m_Clips;
		std::vector<glm::vec2> m_Positions;
		BlendSpace m_Definition;
	};

}
