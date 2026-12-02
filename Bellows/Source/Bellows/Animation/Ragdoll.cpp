#include "bwpch.h"
#include "Bellows/Animation/Ragdoll.h"

#include "Bellows/Animation/Retargeting.h"
#include "Bellows/Renderer/Mesh.h"

#include <glm/gtx/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cctype>

namespace Bellows {

	namespace {

		struct NamedJoint { RagdollJoint Joint; const char* Name; };
		constexpr NamedJoint c_Joints[] = { { RagdollJoint::Ball, "Ball" }, { RagdollJoint::HingeBack, "HingeBack" }, { RagdollJoint::HingeFront, "HingeFront" } };

		// A bone's name split into its side (L, R or none) and the rest, normalized: "LeftUpperArm",
		// "mixamorig:LeftArm", "upper_arm.L", "thigh_r" and "L_Calf" all say which side they're on.
		struct NameParts
		{
			char Side = 0;
			std::string Base;
		};

		NameParts SplitName(std::string_view name)
		{
			const size_t cut = name.find_last_of(":|");
			std::string raw(cut == std::string_view::npos ? name : name.substr(cut + 1));
			std::transform(raw.begin(), raw.end(), raw.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			const std::string normal = Retargeting::NormalizeBoneName(name);
			NameParts parts { 0, normal };
			const auto starts = [](const std::string& text, std::string_view with) { return text.size() > with.size() && text.compare(0, with.size(), with) == 0; };
			const auto ends = [](const std::string& text, std::string_view with) { return text.size() > with.size() && text.compare(text.size() - with.size(), with.size(), with) == 0; };
			if (starts(normal, "left"))
				parts = { 'L', normal.substr(4) };
			else if (starts(normal, "right"))
				parts = { 'R', normal.substr(5) };
			else if (ends(normal, "left"))
				parts = { 'L', normal.substr(0, normal.size() - 4) };
			else if (ends(normal, "right"))
				parts = { 'R', normal.substr(0, normal.size() - 5) };
			else
			{
				for (std::string_view separator : { ".", "_", "-", " " })
				{
					for (char side : { 'l', 'r' })
					{
						const std::string suffix = std::string(separator) + side;
						const std::string prefix = std::string(1, side) + std::string(separator);
						if (ends(raw, suffix) && !normal.empty())
							return { static_cast<char>(std::toupper(side)), normal.substr(0, normal.size() - 1) };
						if (starts(raw, prefix) && !normal.empty())
							return { static_cast<char>(std::toupper(side)), normal.substr(1) };
					}
				}
			}
			return parts;
		}

		bool IsOneOf(const std::string& base, std::initializer_list<std::string_view> names)
		{
			return std::any_of(names.begin(), names.end(), [&](std::string_view name) { return base == name; });
		}

		bool IsDescendant(const std::vector<Joint>& joints, int32_t joint, int32_t ancestor)
		{
			for (int32_t at = joint; at >= 0; at = joints[static_cast<size_t>(at)].Parent)
			{
				if (at == ancestor)
					return true;
			}
			return false;
		}

		glm::vec3 Place(const glm::mat4& matrix) { return glm::vec3(matrix[3]); }

		float DistanceToSegment(const glm::vec3& point, const glm::vec3& a, const glm::vec3& b)
		{
			const glm::vec3 ab = b - a;
			const float length2 = glm::dot(ab, ab);
			const float t = length2 > 1e-12f ? std::clamp(glm::dot(point - a, ab) / length2, 0.0f, 1.0f) : 0.0f;
			return glm::distance(point, a + ab * t);
		}

	}

	const char* RagdollJointToString(RagdollJoint joint)
	{
		for (const NamedJoint& named : c_Joints)
		{
			if (named.Joint == joint)
				return named.Name;
		}
		return "Ball";
	}

	std::optional<RagdollJoint> RagdollJointFromString(std::string_view text)
	{
		for (const NamedJoint& named : c_Joints)
		{
			if (text == named.Name)
				return named.Joint;
		}
		return std::nullopt;
	}

	namespace Ragdoll {

		std::vector<int32_t> FindJoints(const Skeleton& skeleton, const std::vector<RagdollBone>& bones)
		{
			std::vector<int32_t> joints;
			joints.reserve(bones.size());
			for (const RagdollBone& bone : bones)
				joints.push_back(skeleton.FindJoint(bone.Bone));
			return joints;
		}

		std::vector<int> FindParentParts(const Skeleton& skeleton, const std::vector<int32_t>& joints)
		{
			const std::vector<Joint>& skeletonJoints = skeleton.GetJoints();
			std::vector<int> parents(joints.size(), -1);
			for (size_t part = 0; part < joints.size(); part++)
			{
				if (joints[part] < 0)
					continue;
				for (int32_t at = skeletonJoints[static_cast<size_t>(joints[part])].Parent; at >= 0 && parents[part] < 0; at = skeletonJoints[static_cast<size_t>(at)].Parent)
				{
					for (size_t other = 0; other < joints.size(); other++)
					{
						if (other != part && joints[other] == at)
						{
							parents[part] = static_cast<int>(other);
							break;
						}
					}
				}
			}
			return parents;
		}

		RagdollShape ComputeShape(const Skeleton& skeleton, const std::vector<glm::mat4>& model, const glm::mat4& world, const RagdollBone& bone)
		{
			RagdollShape shape;
			const int32_t joint = skeleton.FindJoint(bone.Bone);
			if (joint < 0 || static_cast<size_t>(joint) >= model.size())
				return shape;
			const glm::mat3 basis(world);
			const float scale = std::max({ glm::length(basis[0]), glm::length(basis[1]), glm::length(basis[2]) });
			const glm::mat4 jointWorld = world * model[static_cast<size_t>(joint)];
			shape.Start = Place(jointWorld);
			shape.Radius = std::max(bone.Radius * scale, 0.001f);

			const int32_t end = bone.EndBone.empty() ? -1 : skeleton.FindJoint(bone.EndBone);
			glm::vec3 direction(0.0f);
			float length = 0.0f;
			const glm::vec3 y = glm::vec3(jointWorld[1]);
			if (end >= 0 && static_cast<size_t>(end) < model.size())
			{
				const glm::vec3 endPlace = Place(world * model[static_cast<size_t>(end)]);
				direction = endPlace - shape.Start;
				length = glm::length(direction);
			}
			else if (bone.Length > 0.0f && glm::length(y) > 1e-6f)
			{
				length = bone.Length * scale;
				direction = glm::normalize(y) * length;
			}
			if (length > 1e-4f)
			{
				shape.Direction = direction / length;
				shape.End = shape.Start + direction;
				shape.Center = shape.Start + direction * 0.5f;
				// The caps reach half a radius past each end, so neighboring parts overlap a little at the joints
				// (they don't collide with each other) and the limbs have no gaps.
				shape.HalfHeight = std::max(length * 0.5f - shape.Radius * 0.5f, length * 0.05f);
			}
			else
			{
				// A sphere along the bone's own Y axis.
				shape.Direction = glm::length(y) > 1e-6f ? glm::normalize(y) : glm::vec3(0.0f, 1.0f, 0.0f);
				shape.Center = shape.Start + shape.Direction * shape.Radius;
				shape.End = shape.Center;
				shape.HalfHeight = 0.0f;
			}
			// Turn the body's Y onto the direction; the rest of its turn follows the bone, so the part twists
			// with it.
			const glm::vec3 x = glm::vec3(jointWorld[0]);
			glm::vec3 side = x - glm::dot(x, shape.Direction) * shape.Direction;
			if (glm::length(side) < 1e-4f)
			{
				const glm::vec3 other = std::abs(shape.Direction.x) < 0.9f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
				side = glm::cross(shape.Direction, other);
			}
			side = glm::normalize(side);
			const glm::vec3 third = glm::cross(side, shape.Direction);
			shape.Rotation = glm::quat_cast(glm::mat3(side, shape.Direction, third));
			return shape;
		}

		std::vector<RagdollBone> CreateFromSkeleton(const Skeleton& skeleton, const Mesh* mesh, bool* outHumanoid)
		{
			const std::vector<Joint>& joints = skeleton.GetJoints();
			std::vector<glm::mat4> rest;
			skeleton.ComputeModelMatrices(skeleton.GetRestPose(), rest);

			// The humanoid's bones by role, each the first (nearest the root) that fits.
			enum Role { Pelvis, Spine, Neck, Head, UpperArm, LowerArm, Hand, UpperLeg, LowerLeg, Foot, RoleCount };
			std::array<std::array<int32_t, 3>, RoleCount> found;	// [role][side: none, L, R]
			for (auto& sides : found)
				sides.fill(-1);
			for (size_t i = 0; i < joints.size(); i++)
			{
				const NameParts name = SplitName(joints[i].Name);
				const std::string& base = name.Base;
				int role = -1;
				if (name.Side == 0)
				{
					if (IsOneOf(base, { "hips", "hip", "pelvis" }))
						role = Pelvis;
					else if (base.rfind("spine", 0) == 0 || IsOneOf(base, { "chest", "upperchest", "torso" }))
						role = Spine;
					else if (base.rfind("neck", 0) == 0)
						role = Neck;
					else if (base == "head")
						role = Head;
				}
				else
				{
					if (IsOneOf(base, { "upperarm", "arm", "uparm" }))
						role = UpperArm;
					else if (IsOneOf(base, { "lowerarm", "forearm" }))
						role = LowerArm;
					else if (IsOneOf(base, { "hand", "wrist" }))
						role = Hand;
					else if (IsOneOf(base, { "upperleg", "upleg", "thigh" }))
						role = UpperLeg;
					else if (IsOneOf(base, { "lowerleg", "leg", "calf", "shin" }))
						role = LowerLeg;
					else if (IsOneOf(base, { "foot", "ankle" }))
						role = Foot;
				}
				const size_t side = name.Side == 'L' ? 1 : name.Side == 'R' ? 2 : 0;
				if (role >= 0 && found[static_cast<size_t>(role)][side] < 0)
					found[static_cast<size_t>(role)][side] = static_cast<int32_t>(i);
			}
			const auto at = [&](Role role, size_t side = 0) { return found[role][side]; };
			const auto name = [&](int32_t joint) { return joint >= 0 ? joints[static_cast<size_t>(joint)].Name : std::string(); };

			glm::vec3 low(FLT_MAX), high(-FLT_MAX);
			for (const glm::mat4& matrix : rest)
			{
				low = glm::min(low, Place(matrix));
				high = glm::max(high, Place(matrix));
			}
			const float size = std::max(glm::length(high - low), 1e-3f);

			// How far the skin a bone moves (as its strongest bone) reaches along the bone's Y axis: the length of
			// a part with no end bone (a head with no bone at its top, a tail's tip).
			const MeshSkin* lengthSkin = mesh ? mesh->GetSkin() : nullptr;
			const auto skinLength = [&](size_t joint)
			{
				if (!lengthSkin || lengthSkin->Vertices.size() != mesh->GetVertices().size())
					return 0.0f;
				const glm::vec3 start = Place(rest[joint]);
				const glm::vec3 along = glm::vec3(rest[joint][1]);
				if (glm::length(along) < 1e-6f)
					return 0.0f;
				const glm::vec3 axis = glm::normalize(along);
				std::vector<float> reach;
				for (size_t v = 0; v < lengthSkin->Vertices.size(); v++)
				{
					const SkinVertex& weights = lengthSkin->Vertices[v];
					int strongest = 0;
					for (int k = 1; k < 4; k++)
					{
						if (weights.Weights[k] > weights.Weights[strongest])
							strongest = k;
					}
					if (weights.Joints[strongest] == joint && weights.Weights[strongest] > 0.0f)
						reach.push_back(std::max(glm::dot(mesh->GetVertices()[v].Position - start, axis), 0.0f));
				}
				if (reach.size() < 8)
					return 0.0f;
				// Nearly the farthest: one stray vertex can't stretch it.
				const size_t farthest = reach.size() * 95 / 100;
				std::nth_element(reach.begin(), reach.begin() + static_cast<std::ptrdiff_t>(farthest), reach.end());
				return reach[farthest];
			};
			std::vector<RagdollBone> bones;
			const bool humanoid = at(Pelvis) >= 0 && at(Spine) >= 0 && at(UpperLeg, 1) >= 0 && at(UpperLeg, 2) >= 0
				&& at(LowerLeg, 1) >= 0 && at(LowerLeg, 2) >= 0;
			if (outHumanoid)
				*outHumanoid = humanoid;
			const auto add = [&](int32_t joint, int32_t end, float share, RagdollJoint type, float swing, float twist, float length = 0.0f)
			{
				RagdollBone bone;
				bone.Bone = name(joint);
				bone.EndBone = name(end);
				bone.Length = end < 0 ? length : 0.0f;
				bone.MassShare = share;
				bone.Joint = type;
				bone.SwingLimit = swing;
				bone.TwistLimit = twist;
				bone.MinAngle = -5.0f;
				bone.MaxAngle = 140.0f;
				bones.push_back(bone);
			};
			if (humanoid)
			{
				// The body runs from the first spine bone to the neck (or the head, or the last spine bone).
				int32_t bodyEnd = at(Neck) >= 0 ? at(Neck) : at(Head);
				if (bodyEnd < 0)
				{
					for (size_t i = 0; i < joints.size(); i++)
					{
						if (SplitName(joints[i].Name).Base.rfind("spine", 0) == 0 && IsDescendant(joints, static_cast<int32_t>(i), at(Spine)))
							bodyEnd = static_cast<int32_t>(i);
					}
				}
				add(at(Pelvis), at(Spine), 14.0f, RagdollJoint::Ball, 0.0f, 0.0f);
				add(at(Spine), bodyEnd != at(Spine) ? bodyEnd : -1, 30.0f, RagdollJoint::Ball, 30.0f, 20.0f);
				if (at(Head) >= 0)
				{
					// A bone at the top of the head, if the rig has one ("HeadTop_End"), ends its capsule.
					int32_t top = -1;
					for (size_t i = 0; i < joints.size() && top < 0; i++)
					{
						const std::string base = SplitName(joints[i].Name).Base;
						if (joints[i].Parent == at(Head) && (base.find("top") != std::string::npos || base.find("end") != std::string::npos))
							top = static_cast<int32_t>(i);
					}
					add(at(Head), top, 8.0f, RagdollJoint::Ball, 40.0f, 40.0f, top < 0 ? skinLength(static_cast<size_t>(at(Head))) : 0.0f);
				}
				for (size_t side : { size_t(1), size_t(2) })
				{
					if (at(UpperArm, side) >= 0 && at(LowerArm, side) >= 0 && at(Hand, side) >= 0)
					{
						add(at(UpperArm, side), at(LowerArm, side), 3.0f, RagdollJoint::Ball, 80.0f, 40.0f);
						add(at(LowerArm, side), at(Hand, side), 2.5f, RagdollJoint::HingeFront, 0.0f, 0.0f);
					}
				}
				for (size_t side : { size_t(1), size_t(2) })
				{
					add(at(UpperLeg, side), at(LowerLeg, side), 11.0f, RagdollJoint::Ball, 60.0f, 20.0f);
					add(at(LowerLeg, side), at(Foot, side), 6.0f, RagdollJoint::HingeBack, 0.0f, 0.0f);
				}
			}
			else
			{
				// Any other skeleton: its longest bones (to their farthest child), at most 12, in skeleton order.
				// A bone with no child is as long as its skin.
				struct Candidate { int32_t Joint; int32_t End; float Length; };
				std::vector<Candidate> candidates;
				for (size_t i = 0; i < joints.size(); i++)
				{
					Candidate best { static_cast<int32_t>(i), -1, 0.0f };
					bool hasChild = false;
					for (size_t child = i + 1; child < joints.size(); child++)
					{
						if (joints[child].Parent != static_cast<int32_t>(i))
							continue;
						hasChild = true;
						const float length = glm::distance(Place(rest[i]), Place(rest[child]));
						if (length > best.Length)
							best = { static_cast<int32_t>(i), static_cast<int32_t>(child), length };
					}
					if (!hasChild)
						best.Length = skinLength(i);
					if (best.Length >= 0.08f * size)
						candidates.push_back(best);
				}
				std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) { return a.Length > b.Length; });
				if (candidates.size() > 12)
					candidates.resize(12);
				std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) { return a.Joint < b.Joint; });
				for (const Candidate& candidate : candidates)
					add(candidate.Joint, candidate.End, candidate.Length, RagdollJoint::Ball, 45.0f, 20.0f, candidate.Length);
			}
			if (bones.empty())
				return bones;

			// Radii. Without a mesh, a share of each part's length; with one, the skin each part moves: the
			// vertices whose strongest bone is the part's own bone or one that moves with it, and the distance
			// 60 percent of them lie within.
			const std::vector<int32_t> partJoints = FindJoints(skeleton, bones);
			std::vector<std::vector<float>> distances(bones.size()), beyond(bones.size());
			std::vector<RagdollShape> shapes;
			for (RagdollBone& bone : bones)
			{
				RagdollBone unit = bone;
				unit.Radius = 0.0f;
				shapes.push_back(ComputeShape(skeleton, rest, glm::mat4(1.0f), unit));
			}
			const MeshSkin* skin = mesh ? mesh->GetSkin() : nullptr;
			if (skin && skin->Vertices.size() == mesh->GetVertices().size())
			{
				// Each joint's part: its own, or the nearest part above it.
				std::vector<int> owner(joints.size(), -1);
				for (size_t j = 0; j < joints.size(); j++)
				{
					for (int32_t at = static_cast<int32_t>(j); at >= 0 && owner[j] < 0; at = joints[static_cast<size_t>(at)].Parent)
					{
						auto it = std::find(partJoints.begin(), partJoints.end(), at);
						if (it != partJoints.end())
							owner[j] = static_cast<int>(it - partJoints.begin());
					}
				}
				for (const Submesh& submesh : mesh->GetSubmeshes())
				{
					if (!submesh.Skinned)
						continue;
					for (uint32_t v = submesh.BaseVertex; v < submesh.BaseVertex + submesh.VertexCount && v < skin->Vertices.size(); v++)
					{
						const SkinVertex& weights = skin->Vertices[v];
						int strongest = 0;
						for (int k = 1; k < 4; k++)
						{
							if (weights.Weights[k] > weights.Weights[strongest])
								strongest = k;
						}
						const size_t joint = weights.Joints[strongest];
						if (joint >= owner.size() || owner[joint] < 0)
							continue;
						const size_t part = static_cast<size_t>(owner[joint]);
						const glm::vec3 position = mesh->GetVertices()[v].Position;
						const RagdollShape& shape = shapes[part];
						if (shape.HalfHeight <= 0.0f)
						{
							distances[part].push_back(glm::distance(position, shape.Start));
							continue;
						}
						// A limb is as thick as its skin alongside the bone: a hand or foot with no part of its own
						// moves with the forearm or shin, but past its end it doesn't make the limb thicker.
						const glm::vec3 segment = shape.End - shape.Start;
						const float along = glm::dot(position - shape.Start, segment) / std::max(glm::dot(segment, segment), 1e-8f);
						(along >= 0.0f && along <= 1.0f ? distances[part] : beyond[part]).push_back(DistanceToSegment(position, shape.Start, shape.End));
					}
				}
			}
			for (size_t part = 0; part < bones.size(); part++)
			{
				const float length = glm::distance(shapes[part].Start, shapes[part].End);
				float radius = length > 1e-4f ? 0.25f * length : 0.0f;
				// Too little skin alongside (a short bone): all of the part's skin.
				std::vector<float>& near = distances[part];
				if (near.size() < 8)
					near.insert(near.end(), beyond[part].begin(), beyond[part].end());
				if (near.size() >= 8)
				{
					const size_t middle = near.size() * 6 / 10;
					std::nth_element(near.begin(), near.begin() + static_cast<std::ptrdiff_t>(middle), near.end());
					radius = near[middle];
					// A sphere is measured from the bone's place, its center a radius along it: half the distance.
					if (shapes[part].HalfHeight <= 0.0f)
						radius *= 0.5f;
				}
				if (radius <= 1e-4f)
					radius = 0.05f * size;
				// Never more than a fifth of the whole skeleton's size: a stray vertex can't make a giant part.
				bones[part].Radius = std::min(radius, 0.2f * size);
			}
			return bones;
		}

	}

}
