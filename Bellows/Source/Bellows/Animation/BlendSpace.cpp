#include "bwpch.h"
#include "Bellows/Animation/BlendSpace.h"

namespace Bellows {

	Ref<BlendSpaceMotion> BlendSpaceMotion::Create(const BlendSpace& space, const std::vector<Ref<AnimationClip>>& clips)
	{
		Ref<BlendSpaceMotion> motion = CreateRef<BlendSpaceMotion>();
		motion->m_Name = space.Name;
		motion->m_TwoD = space.TwoD;
		motion->m_Definition = space;
		for (const BlendSpacePoint& point : space.Points)
		{
			if (motion->m_Clips.size() >= BlendSpace::MaxPoints)
				break;
			const auto found = std::find_if(clips.begin(), clips.end(), [&](const Ref<AnimationClip>& clip) { return clip->GetName() == point.Clip; });
			if (found == clips.end() || !std::isfinite(point.Position.x) || !std::isfinite(point.Position.y))
				continue;
			motion->m_Clips.push_back(*found);
			motion->m_Positions.push_back(space.TwoD ? point.Position : glm::vec2(point.Position.x, 0.0f));
		}
		return motion->m_Clips.empty() ? nullptr : motion;
	}

	void BlendSpaceMotion::ComputeWeights(glm::vec2 input, std::vector<float>& outWeights) const
	{
		const size_t count = m_Clips.size();
		outWeights.assign(count, 0.0f);
		if (count == 0)
			return;
		if (!std::isfinite(input.x))
			input.x = 0.0f;
		if (!std::isfinite(input.y))
			input.y = 0.0f;
		if (count == 1)
		{
			outWeights[0] = 1.0f;
			return;
		}

		if (!m_TwoD)
		{
			// The nearest point at or below x and the nearest above it; past the ends, the end point.
			size_t below = count, above = count;
			for (size_t i = 0; i < count; i++)
			{
				const float x = m_Positions[i].x;
				if (x <= input.x && (below == count || x > m_Positions[below].x))
					below = i;
				if (x > input.x && (above == count || x < m_Positions[above].x))
					above = i;
			}
			if (below == count)
				outWeights[above] = 1.0f;
			else if (above == count)
				outWeights[below] = 1.0f;
			else
			{
				const float t = (input.x - m_Positions[below].x) / (m_Positions[above].x - m_Positions[below].x);
				outWeights[below] = 1.0f - t;
				outWeights[above] += t;
			}
			return;
		}

		// Gradient band interpolation (freeform): each point's weight falls off toward every other point,
		// and is the least of those falloffs; the weights are then made to add up to 1.
		float total = 0.0f;
		for (size_t i = 0; i < count; i++)
		{
			float weight = 1.0f;
			const glm::vec2 toInput = input - m_Positions[i];
			for (size_t j = 0; j < count && weight > 0.0f; j++)
			{
				if (j == i)
					continue;
				const glm::vec2 toOther = m_Positions[j] - m_Positions[i];
				const float lengthSquared = glm::dot(toOther, toOther);
				if (lengthSquared <= 1e-12f)
					continue;	// Two points in one place share it
				weight = std::min(weight, std::clamp(1.0f - glm::dot(toInput, toOther) / lengthSquared, 0.0f, 1.0f));
			}
			outWeights[i] = weight;
			total += weight;
		}
		if (total <= 0.0f)
		{
			// Can't happen with distinct points, but every point in one place leaves none: share evenly.
			std::fill(outWeights.begin(), outWeights.end(), 1.0f / static_cast<float>(count));
			return;
		}
		for (float& weight : outWeights)
			weight /= total;
	}

	float BlendSpaceMotion::GetDuration(const std::vector<float>& weights) const
	{
		float duration = 0.0f;
		for (size_t i = 0; i < m_Clips.size() && i < weights.size(); i++)
			duration += weights[i] * m_Clips[i]->GetDuration();
		return duration;
	}

}
