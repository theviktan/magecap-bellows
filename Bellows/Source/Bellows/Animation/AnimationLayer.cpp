#include "bwpch.h"
#include "Bellows/Animation/AnimationLayer.h"

namespace Bellows {

	const char* AnimationLayerBlendToString(AnimationLayerBlend blend)
	{
		return blend == AnimationLayerBlend::Additive ? "Additive" : "Override";
	}

	std::optional<AnimationLayerBlend> AnimationLayerBlendFromString(std::string_view text)
	{
		std::string lower(text);
		std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		if (lower == "override")
			return AnimationLayerBlend::Override;
		if (lower == "additive")
			return AnimationLayerBlend::Additive;
		return std::nullopt;
	}

	namespace {

		float FadeRate(float fade)
		{
			fade = std::isfinite(fade) ? std::clamp(fade, 0.0f, AnimationPlayer::MaxFadeSeconds) : 0.0f;
			return fade > 0.0f ? 1.0f / fade : 0.0f;
		}

	}

	void AnimationLayer::Play(const AnimationMotion& motion, float fade)
	{
		if (!motion)
		{
			Stop(fade);
			return;
		}
		const bool showing = RuntimePlayer.HasMotion() && RuntimeFade > 0.0f;
		const bool fadingOut = RuntimeFadeTarget <= 0.0f;
		if (showing && RuntimePlayer.GetMotion() == motion && RuntimePlayer.IsPlaying() && !fadingOut)
			return;

		if (!showing)
		{
			// Nothing of the layer shows: it starts at once and the layer fades in over the pose under it.
			RuntimePlayer.Reset();
			RuntimePlayer.Play(motion, 0.0f, Speed);
			RuntimeFade = 0.0f;
		}
		else
			RuntimePlayer.Play(motion, fade, Speed);	// Crossfades within the layer (the same clip ended: starts over)
		RuntimeFadeTarget = 1.0f;
		RuntimeFadeRate = FadeRate(fade);
		if (RuntimeFadeRate == 0.0f)
			RuntimeFade = 1.0f;
	}

	void AnimationLayer::Stop(float fade)
	{
		RuntimeFadeTarget = 0.0f;
		RuntimeFadeRate = FadeRate(fade);
		if (RuntimeFadeRate == 0.0f)
		{
			RuntimeFade = 0.0f;
			RuntimePlayer.Reset();
		}
	}

	void AnimationLayer::Reset()
	{
		RuntimePlayer.Reset();
		RuntimeFade = 1.0f;
		RuntimeFadeTarget = 1.0f;
		RuntimeFadeRate = 0.0f;
	}

	float AnimationLayer::GetShownWeight() const
	{
		const float weight = std::isfinite(Weight) ? std::clamp(Weight, 0.0f, 1.0f) : 0.0f;
		return weight * std::clamp(RuntimeFade, 0.0f, 1.0f);
	}

	bool AnimationLayer::UpdateFade(float seconds)
	{
		if (RuntimeFade == RuntimeFadeTarget || !std::isfinite(seconds) || seconds <= 0.0f)
			return false;
		const float step = RuntimeFadeRate > 0.0f ? seconds * RuntimeFadeRate : 1.0f;
		RuntimeFade = RuntimeFade < RuntimeFadeTarget ? std::min(RuntimeFade + step, RuntimeFadeTarget) : std::max(RuntimeFade - step, RuntimeFadeTarget);
		if (RuntimeFade <= 0.0f && RuntimeFadeTarget <= 0.0f)
		{
			RuntimePlayer.Reset();
			return true;
		}
		return false;
	}

	namespace AnimationLayers {

		void BuildMask(const Skeleton& skeleton, const std::vector<std::string>& bones, std::vector<float>& outMask)
		{
			const std::vector<Joint>& joints = skeleton.GetJoints();
			outMask.assign(joints.size(), bones.empty() ? 1.0f : 0.0f);
			if (bones.empty())
				return;
			for (const std::string& bone : bones)
			{
				const int32_t joint = skeleton.FindJoint(bone);
				if (joint >= 0)
					outMask[static_cast<size_t>(joint)] = 1.0f;
			}
			// Parents come before their children, so one pass carries a bone's place in the mask down.
			for (size_t joint = 0; joint < joints.size(); joint++)
			{
				const int32_t parent = joints[joint].Parent;
				if (parent >= 0 && outMask[static_cast<size_t>(parent)] > 0.0f)
					outMask[joint] = 1.0f;
			}
		}

		void Apply(const Skeleton& skeleton, AnimationLayer& layer, std::vector<JointPose>& pose)
		{
			const float weight = layer.GetShownWeight();
			if (!layer.RuntimePlayer.HasMotion() || weight <= 0.0f || pose.size() != skeleton.GetJointCount())
				return;

			if (layer.RuntimeMaskRig != skeleton.GetID() || layer.RuntimeMaskNames != layer.Mask || layer.RuntimeMask.size() != pose.size())
			{
				BuildMask(skeleton, layer.Mask, layer.RuntimeMask);
				layer.RuntimeMaskNames = layer.Mask;
				layer.RuntimeMaskRig = skeleton.GetID();
			}

			layer.RuntimePlayer.ComputePose(skeleton);
			const std::vector<JointPose>& layerPose = layer.RuntimePlayer.GetPose();
			if (layer.Blend == AnimationLayerBlend::Override)
			{
				for (size_t joint = 0; joint < pose.size(); joint++)
				{
					const float t = weight * layer.RuntimeMask[joint];
					if (t > 0.0f)
						pose[joint] = JointPose::Blend(pose[joint], layerPose[joint], t);
				}
				return;
			}

			// Additive: what the clip changes from its first frame, added to the pose under it. For a blend
			// space, the first frame of the clip that shows most.
			const Ref<AnimationClip>& clip = layer.RuntimePlayer.GetClip() ? layer.RuntimePlayer.GetClip()
				: layer.RuntimePlayer.GetBlendSpace()->GetClip(std::max_element(layer.RuntimePlayer.GetBlendWeights().begin(),
					layer.RuntimePlayer.GetBlendWeights().end()) - layer.RuntimePlayer.GetBlendWeights().begin());
			layer.RuntimeReference = skeleton.GetRestPose();
			clip->Sample(0.0f, layer.RuntimeReference);
			const glm::quat identity(1.0f, 0.0f, 0.0f, 0.0f);
			for (size_t joint = 0; joint < pose.size(); joint++)
			{
				const float t = weight * layer.RuntimeMask[joint];
				if (t <= 0.0f)
					continue;
				const JointPose& reference = layer.RuntimeReference[joint];
				const JointPose& now = layerPose[joint];
				JointPose& result = pose[joint];
				result.Translation += (now.Translation - reference.Translation) * t;
				glm::quat turn = glm::inverse(reference.Rotation) * now.Rotation;
				if (turn.w < 0.0f)
					turn = -turn;	// The short way round
				result.Rotation = glm::normalize(result.Rotation * glm::slerp(identity, turn, t));
				glm::vec3 grown(1.0f);	// How much each axis grew from the first frame (unchanged where it was 0)
				for (int axis = 0; axis < 3; axis++)
				{
					if (std::abs(reference.Scale[axis]) > 1e-6f)
						grown[axis] = now.Scale[axis] / reference.Scale[axis];
				}
				result.Scale *= glm::mix(glm::vec3(1.0f), grown, t);
			}
		}

		bool ComposePose(const Skeleton& skeleton, AnimationPlayer& base, std::vector<AnimationLayer>& layers, std::vector<JointPose>& outPose)
		{
			base.ComputePose(skeleton);
			outPose = base.GetPose();
			bool moving = base.HasMotion();
			for (AnimationLayer& layer : layers)
			{
				if (!layer.RuntimePlayer.HasMotion() || layer.GetShownWeight() <= 0.0f)
					continue;
				Apply(skeleton, layer, outPose);
				moving = true;
			}
			return moving;
		}

	}

}
