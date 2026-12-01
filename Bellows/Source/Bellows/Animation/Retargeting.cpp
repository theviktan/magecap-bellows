#include "bwpch.h"
#include "Bellows/Animation/Retargeting.h"

#include <glm/gtc/quaternion.hpp>

namespace Bellows::Retargeting {

	namespace {

		// The rotation part of a transform that may carry scale.
		glm::quat RotationOf(const glm::mat4& transform)
		{
			glm::mat3 basis(transform);
			for (int axis = 0; axis < 3; axis++)
			{
				const float length = glm::length(basis[axis]);
				basis[axis] = length > 1e-8f ? basis[axis] / length : glm::vec3(0.0f);
			}
			return glm::normalize(glm::quat_cast(basis));
		}

		// The transform a joint's local pose sits in: its parent's model matrix and the nodes between.
		glm::mat4 ParentFrame(const std::vector<Joint>& joints, const std::vector<glm::mat4>& model, size_t joint)
		{
			const Joint& info = joints[joint];
			return (info.Parent >= 0 ? model[static_cast<size_t>(info.Parent)] : glm::mat4(1.0f)) * info.ParentTransform;
		}

		bool IsAncestor(const std::vector<Joint>& joints, int32_t ancestor, int32_t joint)
		{
			for (int32_t parent = joints[static_cast<size_t>(joint)].Parent; parent >= 0; parent = joints[static_cast<size_t>(parent)].Parent)
			{
				if (parent == ancestor)
					return true;
			}
			return false;
		}

	}

	std::string NormalizeBoneName(std::string_view name)
	{
		const size_t prefix = name.find_last_of(":|");
		if (prefix != std::string_view::npos)
			name.remove_prefix(prefix + 1);
		std::string normalized;
		for (const char c : name)
		{
			const unsigned char u = static_cast<unsigned char>(c);
			if (std::isalnum(u))
				normalized.push_back(static_cast<char>(std::tolower(u)));
		}
		return normalized;
	}

	std::vector<int32_t> MatchBones(const Skeleton& source, const Skeleton& target, const std::vector<BoneMapping>& mappings)
	{
		const std::vector<Joint>& sourceJoints = source.GetJoints();
		const std::vector<Joint>& targetJoints = target.GetJoints();
		std::vector<std::string> sourceNames;
		for (const Joint& joint : sourceJoints)
			sourceNames.push_back(NormalizeBoneName(joint.Name));

		std::vector<int32_t> match(targetJoints.size(), -1);
		for (size_t t = 0; t < targetJoints.size(); t++)
		{
			for (const BoneMapping& mapping : mappings)
			{
				if (mapping.Target == targetJoints[t].Name)
				{
					match[t] = source.FindJoint(mapping.Source);
					break;
				}
			}
			if (match[t] >= 0)
				continue;
			// A source bone mapped elsewhere doesn't also match by name.
			const std::string name = NormalizeBoneName(targetJoints[t].Name);
			for (size_t s = 0; s < sourceJoints.size() && !name.empty(); s++)
			{
				const bool mappedElsewhere = std::any_of(mappings.begin(), mappings.end(),
					[&](const BoneMapping& mapping) { return mapping.Source == sourceJoints[s].Name; });
				if (sourceNames[s] == name && !mappedElsewhere)
				{
					match[t] = static_cast<int32_t>(s);
					break;
				}
			}
		}
		return match;
	}

	Ref<AnimationClip> RetargetClip(const AnimationClip& clip, const Skeleton& source, const Skeleton& target,
		const std::vector<int32_t>& match, float frameRate)
	{
		const std::vector<Joint>& targetJoints = target.GetJoints();
		if (match.size() != targetJoints.size() || std::none_of(match.begin(), match.end(), [](int32_t s) { return s >= 0; }))
			return nullptr;

		const std::vector<JointPose> sourceRest = source.GetRestPose();
		const std::vector<JointPose> targetRest = target.GetRestPose();
		std::vector<glm::mat4> sourceRestModel, targetRestModel;
		source.ComputeModelMatrices(sourceRest, sourceRestModel);
		target.ComputeModelMatrices(targetRest, targetRestModel);

		// The topmost matched bones (the hips) carry the clip's movement, scaled by the skeletons' sizes:
		// how high each stands in its rest pose.
		std::vector<bool> carriesMovement(targetJoints.size(), false);
		std::vector<float> movementScale(targetJoints.size(), 1.0f);
		for (size_t t = 0; t < targetJoints.size(); t++)
		{
			if (match[t] < 0)
				continue;
			bool topmost = true;
			for (size_t other = 0; other < targetJoints.size() && topmost; other++)
				topmost = !(match[other] >= 0 && IsAncestor(targetJoints, static_cast<int32_t>(other), static_cast<int32_t>(t)));
			// Only a bone the clip moves itself (the hips): a knee that's the highest match still moves
			// only because the bones above it turn.
			const bool moved = std::any_of(clip.GetTracks().begin(), clip.GetTracks().end(), [&](const AnimationTrack& track)
				{ return track.Path == AnimationPath::Translation && track.Joint == static_cast<uint32_t>(match[t]); });
			if (!topmost || !moved)
				continue;
			carriesMovement[t] = true;
			const float sourceHeight = sourceRestModel[static_cast<size_t>(match[t])][3].y;
			const float targetHeight = targetRestModel[t][3].y;
			if (std::abs(sourceHeight) > 1e-4f && std::isfinite(targetHeight / sourceHeight))
				movementScale[t] = targetHeight / sourceHeight;
		}

		// The times sampled: a steady rate, and the clip's end.
		const float duration = clip.GetDuration();
		const float rate = std::clamp(std::isfinite(frameRate) ? frameRate : 30.0f, 1.0f, 240.0f);
		std::vector<float> times;
		const size_t steps = static_cast<size_t>(std::floor(duration * rate + 1e-3f));
		for (size_t i = 0; i <= steps; i++)
			times.push_back(static_cast<float>(i) / rate);
		if (times.back() < duration - 1e-4f)
			times.push_back(duration);

		std::vector<AnimationTrack> rotations(targetJoints.size()), translations(targetJoints.size());
		for (size_t t = 0; t < targetJoints.size(); t++)
		{
			rotations[t].Joint = translations[t].Joint = static_cast<uint32_t>(t);
			rotations[t].Path = AnimationPath::Rotation;
			translations[t].Path = AnimationPath::Translation;
		}

		std::vector<JointPose> sourcePose;
		std::vector<glm::mat4> sourceModel, targetModel(targetJoints.size());
		for (const float time : times)
		{
			sourcePose = sourceRest;
			clip.Sample(time, sourcePose);
			source.ComputeModelMatrices(sourcePose, sourceModel);

			// Parents come before their children, so each target joint's frame is ready when it's reached.
			for (size_t t = 0; t < targetJoints.size(); t++)
			{
				const glm::mat4 frame = ParentFrame(targetJoints, targetModel, t);
				JointPose local = targetRest[t];
				if (match[t] >= 0)
				{
					const size_t s = static_cast<size_t>(match[t]);
					// The source bone's turn away from its rest pose, in model space, given to the target
					// bone's rest pose in model space; then seen from the target bone's parent.
					const glm::quat turn = RotationOf(sourceModel[s]) * glm::inverse(RotationOf(sourceRestModel[s]));
					const glm::quat wanted = turn * RotationOf(targetRestModel[t]);
					local.Rotation = glm::normalize(glm::inverse(RotationOf(frame)) * wanted);
					if (carriesMovement[t])
					{
						const glm::vec3 moved = (glm::vec3(sourceModel[s][3]) - glm::vec3(sourceRestModel[s][3])) * movementScale[t];
						const glm::mat3 parent(frame);
						if (std::abs(glm::determinant(parent)) > 1e-12f)
							local.Translation = targetRest[t].Translation + glm::inverse(parent) * moved;
					}
					// q and -q are the same turn; keep each key on the side of the one before, so the
					// interpolation between them takes the short way.
					AnimationTrack& rotation = rotations[t];
					if (!rotation.Values.empty())
					{
						const glm::vec4& before = rotation.Values.back();
						if (before.x * local.Rotation.x + before.y * local.Rotation.y + before.z * local.Rotation.z + before.w * local.Rotation.w < 0.0f)
							local.Rotation = -local.Rotation;
					}
					rotation.Times.push_back(time);
					rotation.Values.push_back(glm::vec4(local.Rotation.x, local.Rotation.y, local.Rotation.z, local.Rotation.w));
					if (carriesMovement[t])
					{
						translations[t].Times.push_back(time);
						translations[t].Values.push_back(glm::vec4(local.Translation, 0.0f));
					}
				}
				targetModel[t] = frame * local.ToMatrix();
			}
		}

		std::vector<AnimationTrack> tracks;
		for (size_t t = 0; t < targetJoints.size(); t++)
		{
			if (!rotations[t].Times.empty())
				tracks.push_back(std::move(rotations[t]));
			if (!translations[t].Times.empty())
				tracks.push_back(std::move(translations[t]));
		}
		Ref<AnimationClip> retargeted = CreateRef<AnimationClip>(clip.GetName(), std::move(tracks));
		retargeted->SetEvents(clip.GetEvents());
		return retargeted;
	}

}
