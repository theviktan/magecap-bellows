#include "bwpch.h"
#include "Bellows/Scene/Components.h"

#include "Bellows/Math/Math.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cctype>
#include <string>

namespace Bellows {

	namespace {

		float ClampOrDefault(float value, float minimum, float maximum, float fallback)
		{
			return std::isfinite(value) ? std::clamp(value, minimum, maximum) : fallback;
		}

		// Curves and gradients over a life or a length: at most MaxCurveKeys, times 0 to 1 in order,
		// values 0 to 'maximum', colors 0 to 1.
		void ClampCurve(std::vector<ParticleCurveKey>& keys, float maximum)
		{
			if (keys.size() > ParticleEmitterComponent::MaxCurveKeys)
				keys.resize(ParticleEmitterComponent::MaxCurveKeys);
			for (ParticleCurveKey& key : keys)
			{
				key.Time = ClampOrDefault(key.Time, 0.0f, 1.0f, 0.0f);
				key.Value = ClampOrDefault(key.Value, 0.0f, maximum, 1.0f);
			}
			std::stable_sort(keys.begin(), keys.end(), [](const ParticleCurveKey& a, const ParticleCurveKey& b) { return a.Time < b.Time; });
		}

		void ClampGradient(std::vector<ParticleColorKey>& keys)
		{
			if (keys.size() > ParticleEmitterComponent::MaxCurveKeys)
				keys.resize(ParticleEmitterComponent::MaxCurveKeys);
			for (ParticleColorKey& key : keys)
			{
				key.Time = ClampOrDefault(key.Time, 0.0f, 1.0f, 0.0f);
				for (int channel = 0; channel < 4; channel++)
					key.Color[channel] = ClampOrDefault(key.Color[channel], 0.0f, 1.0f, 1.0f);
			}
			std::stable_sort(keys.begin(), keys.end(), [](const ParticleColorKey& a, const ParticleColorKey& b) { return a.Time < b.Time; });
		}

	}

	void NavAgentComponent::Clamp()
	{
		const NavAgentComponent defaults;
		Speed = ClampOrDefault(Speed, 0.0f, MaxSpeed, defaults.Speed);
		Acceleration = ClampOrDefault(Acceleration, MinAcceleration, MaxAcceleration, defaults.Acceleration);
		Radius = ClampOrDefault(Radius, MinRadius, MaxRadius, defaults.Radius);
		Height = ClampOrDefault(Height, MinHeight, MaxHeight, defaults.Height);
		BaseOffset = ClampOrDefault(BaseOffset, -MaxBaseOffset, MaxBaseOffset, defaults.BaseOffset);
		StoppingDistance = ClampOrDefault(StoppingDistance, MinStoppingDistance, MaxStoppingDistance, defaults.StoppingDistance);
		TurnSpeed = ClampOrDefault(TurnSpeed, 0.0f, MaxTurnSpeed, defaults.TurnSpeed);
	}

	void NavLinkComponent::Clamp()
	{
		if (!std::isfinite(End.x) || !std::isfinite(End.y) || !std::isfinite(End.z))
			End = NavLinkComponent().End;
		const float length = glm::length(End);
		if (length > MaxLength)
			End *= MaxLength / length;
		if (Kind != NavLinkKind::Jump && Kind != NavLinkKind::Climb)
			Kind = NavLinkKind::Jump;
	}

	void ParticleEmitterComponent::Clamp()
	{
		const ParticleEmitterComponent defaults;
		if (static_cast<uint8_t>(Look) > static_cast<uint8_t>(ParticleLook::Mesh))
			Look = defaults.Look;
		if (static_cast<uint8_t>(Collision) > static_cast<uint8_t>(ParticleCollision::Full))
			Collision = defaults.Collision;
		// Mesh particles are moved on the CPU, where they can collide; collisions are worked out in the
		// world, so those particles stay where they were born when the entity moves.
		if (Look == ParticleLook::Mesh)
			SimulateOnGpu = false;
		if (Look == ParticleLook::Mesh && Collision != ParticleCollision::None)
			WorldSpace = true;
		MaxParticles = std::min(MaxParticles, GetParticleLimit());
		if (Look == ParticleLook::Mesh && Collision == ParticleCollision::Full)
			MaxParticles = std::min(MaxParticles, MaxRigidChunks);
		Burst = std::min(Burst, SimulateOnGpu ? MaxGpuParticles : MaxBurst);
		Duration = ClampOrDefault(Duration, MinDuration, MaxDuration, defaults.Duration);
		Rate = ClampOrDefault(Rate, 0.0f, GetRateLimit(), defaults.Rate);
		Lifetime = ClampOrDefault(Lifetime, MinLifetime, MaxLifetime, defaults.Lifetime);
		LifetimeVariation = ClampOrDefault(LifetimeVariation, 0.0f, 1.0f, defaults.LifetimeVariation);
		Speed = ClampOrDefault(Speed, 0.0f, MaxSpeed, defaults.Speed);
		SpeedVariation = ClampOrDefault(SpeedVariation, 0.0f, 1.0f, defaults.SpeedVariation);
		SpreadAngle = ClampOrDefault(SpreadAngle, 0.0f, 180.0f, defaults.SpreadAngle);
		for (int axis = 0; axis < 3; axis++)
			ShapeSize[axis] = ClampOrDefault(ShapeSize[axis], 0.0f, MaxShapeSize, defaults.ShapeSize[axis]);
		GravityScale = ClampOrDefault(GravityScale, -MaxGravityScale, MaxGravityScale, defaults.GravityScale);
		Drag = ClampOrDefault(Drag, 0.0f, MaxDrag, defaults.Drag);
		StartSize = ClampOrDefault(StartSize, 0.0f, MaxSize, defaults.StartSize);
		EndSize = ClampOrDefault(EndSize, 0.0f, MaxSize, defaults.EndSize);
		for (int channel = 0; channel < 4; channel++)
		{
			StartColor[channel] = ClampOrDefault(StartColor[channel], 0.0f, 1.0f, defaults.StartColor[channel]);
			EndColor[channel] = ClampOrDefault(EndColor[channel], 0.0f, 1.0f, defaults.EndColor[channel]);
		}
		Intensity = ClampOrDefault(Intensity, 0.0f, MaxIntensity, defaults.Intensity);
		if (static_cast<uint8_t>(Shape) > static_cast<uint8_t>(ParticleShape::Line))
			Shape = defaults.Shape;
		if (Blend != ParticleBlend::Additive && Blend != ParticleBlend::Alpha)
			Blend = defaults.Blend;
		if (static_cast<uint8_t>(Facing) > static_cast<uint8_t>(ParticleFacing::Flat))
			Facing = defaults.Facing;
		NoiseStrength = ClampOrDefault(NoiseStrength, 0.0f, MaxNoise, defaults.NoiseStrength);
		NoiseFrequency = ClampOrDefault(NoiseFrequency, 0.0f, MaxNoiseFrequency, defaults.NoiseFrequency);
		NoiseSpeed = ClampOrDefault(NoiseSpeed, 0.0f, MaxNoiseSpeed, defaults.NoiseSpeed);
		FlipbookColumns = std::clamp<uint32_t>(FlipbookColumns, 1, MaxFlipbookFrames);
		FlipbookRows = std::clamp<uint32_t>(FlipbookRows, 1, MaxFlipbookFrames);
		FlipbookFps = ClampOrDefault(FlipbookFps, 0.0f, MaxFlipbookFps, defaults.FlipbookFps);
		StretchAmount = ClampOrDefault(StretchAmount, 0.0f, MaxStretch, defaults.StretchAmount);
		StartRotation = ClampOrDefault(StartRotation, -360.0f, 360.0f, defaults.StartRotation);
		RotationVariation = ClampOrDefault(RotationVariation, 0.0f, 180.0f, defaults.RotationVariation);
		SpinSpeed = ClampOrDefault(SpinSpeed, -MaxSpin, MaxSpin, defaults.SpinSpeed);
		SpinVariation = ClampOrDefault(SpinVariation, 0.0f, MaxSpin, defaults.SpinVariation);

		ClampCurve(SizeCurve, MaxSize);
		ClampGradient(ColorGradient);

		if (Meshes.size() > MaxMeshes)
			Meshes.resize(MaxMeshes);
		Bounce = ClampOrDefault(Bounce, 0.0f, 1.0f, defaults.Bounce);
		Friction = ClampOrDefault(Friction, 0.0f, 1.0f, defaults.Friction);
		MinImpactSpeed = ClampOrDefault(MinImpactSpeed, 0.0f, MaxImpactSpeed, defaults.MinImpactSpeed);
		for (int channel = 0; channel < 4; channel++)
			DustColor[channel] = ClampOrDefault(DustColor[channel], 0.0f, 1.0f, defaults.DustColor[channel]);
		DustSize = ClampOrDefault(DustSize, 0.0f, MaxSize, defaults.DustSize);
		LandingVolume = ClampOrDefault(LandingVolume, 0.0f, 4.0f, defaults.LandingVolume);
		LandingPitchVariation = ClampOrDefault(LandingPitchVariation, 0.0f, 1.0f, defaults.LandingPitchVariation);
	}

	void PathSpawnerSettings::Clamp()
	{
		const PathSpawnerSettings defaults;
		Spacing = ClampOrDefault(Spacing, MinSpacing, MaxSpacing, defaults.Spacing);
		StartOffset = ClampOrDefault(StartOffset, 0.0f, MaxDistance, defaults.StartOffset);
		SideDistance = ClampOrDefault(SideDistance, -MaxDistance, MaxDistance, defaults.SideDistance);
		RotationJitter = ClampOrDefault(RotationJitter, 0.0f, MaxRotationJitter, defaults.RotationJitter);
		ScaleJitter = ClampOrDefault(ScaleJitter, 0.0f, MaxScaleJitter, defaults.ScaleJitter);
		PositionJitter = ClampOrDefault(PositionJitter, 0.0f, MaxDistance, defaults.PositionJitter);
		if (static_cast<uint8_t>(Item) > static_cast<uint8_t>(PathSpawnItem::Prefab))
			Item = defaults.Item;
		if (static_cast<uint8_t>(Side) > static_cast<uint8_t>(PathSpawnSide::Both))
			Side = defaults.Side;
	}

	void PathMeshSettings::Clamp()
	{
		const PathMeshSettings defaults;
		Width = ClampOrDefault(Width, MinSize, MaxSize, defaults.Width);
		Depth = ClampOrDefault(Depth, 0.0f, MaxSize, defaults.Depth);
		Radius = ClampOrDefault(Radius, MinSize, MaxSize, defaults.Radius);
		Sides = std::clamp(Sides, MinSides, MaxSides);
		if (CustomShape.size() > MaxCustomPoints)
			CustomShape.resize(MaxCustomPoints);
		for (glm::vec2& point : CustomShape)
		{
			point.x = ClampOrDefault(point.x, -MaxSize, MaxSize, 0.0f);
			point.y = ClampOrDefault(point.y, -MaxSize, MaxSize, 0.0f);
		}
		Offset.x = ClampOrDefault(Offset.x, -MaxSize, MaxSize, defaults.Offset.x);
		Offset.y = ClampOrDefault(Offset.y, -MaxSize, MaxSize, defaults.Offset.y);
		Spacing = ClampOrDefault(Spacing, MinSpacing, MaxSpacing, defaults.Spacing);
		TileLength = ClampOrDefault(TileLength, MinTileLength, MaxTileLength, defaults.TileLength);
		if (static_cast<uint8_t>(Mode) > static_cast<uint8_t>(PathMeshMode::Bend))
			Mode = defaults.Mode;
		if (static_cast<uint8_t>(Shape) > static_cast<uint8_t>(PathMeshShape::Custom))
			Shape = defaults.Shape;
	}

	void PathFollowerComponent::Clamp()
	{
		const PathFollowerComponent defaults;
		Speed = ClampOrDefault(Speed, -MaxSpeed, MaxSpeed, defaults.Speed);
		StartDistance = ClampOrDefault(StartDistance, -MaxDistance, MaxDistance, defaults.StartDistance);
		if (static_cast<uint8_t>(EndMode) > static_cast<uint8_t>(PathEndMode::Stop))
			EndMode = defaults.EndMode;
		if (static_cast<uint8_t>(Facing) > static_cast<uint8_t>(PathFacing::Forward2D))
			Facing = defaults.Facing;
	}

	void TrailComponent::Clamp()
	{
		const TrailComponent defaults;
		Lifetime = ClampOrDefault(Lifetime, MinLifetime, MaxLifetime, defaults.Lifetime);
		MinDistance = ClampOrDefault(MinDistance, MinMinDistance, MaxMinDistance, defaults.MinDistance);
		MaxPoints = std::clamp<uint32_t>(MaxPoints, 2, MaxMaxPoints);
		StartWidth = ClampOrDefault(StartWidth, 0.0f, MaxWidth, defaults.StartWidth);
		EndWidth = ClampOrDefault(EndWidth, 0.0f, MaxWidth, defaults.EndWidth);
		for (int channel = 0; channel < 4; channel++)
		{
			StartColor[channel] = ClampOrDefault(StartColor[channel], 0.0f, 1.0f, defaults.StartColor[channel]);
			EndColor[channel] = ClampOrDefault(EndColor[channel], 0.0f, 1.0f, defaults.EndColor[channel]);
		}
		Intensity = ClampOrDefault(Intensity, 0.0f, ParticleEmitterComponent::MaxIntensity, defaults.Intensity);
		if (Blend != ParticleBlend::Additive && Blend != ParticleBlend::Alpha)
			Blend = defaults.Blend;
		if (TextureMode != TrailTextureMode::Stretch && TextureMode != TrailTextureMode::Tile)
			TextureMode = defaults.TextureMode;
		if (Facing != TrailFacing::Camera && Facing != TrailFacing::Entity && Facing != TrailFacing::Ground)
			Facing = defaults.Facing;
		TileLength = ClampOrDefault(TileLength, MinTileLength, MaxTileLength, defaults.TileLength);
		ClampCurve(WidthCurve, MaxWidth);
		ClampGradient(ColorGradient);
	}

	void EffectShapeComponent::Clamp()
	{
		const EffectShapeComponent defaults;
		if (static_cast<uint8_t>(Shape) > static_cast<uint8_t>(EffectShapeType::Dome))
			Shape = defaults.Shape;
		Radius = ClampOrDefault(Radius, 0.0f, MaxSize, defaults.Radius);
		InnerRadius = ClampOrDefault(InnerRadius, 0.0f, MaxSize, defaults.InnerRadius);
		TopRadius = ClampOrDefault(TopRadius, 0.0f, MaxSize, defaults.TopRadius);
		Height = ClampOrDefault(Height, 0.0f, MaxSize, defaults.Height);
		Arc = ClampOrDefault(Arc, MinArc, MaxArc, defaults.Arc);
		Segments = std::clamp(Segments, MinSegments, MaxSegments);
		Duration = ClampOrDefault(Duration, MinDuration, MaxDuration, defaults.Duration);
		ClampCurve(SizeCurve, MaxSize);
		ClampGradient(ColorGradient);
		ClampCurve(DissolveCurve, 1.0f);
		SpinSpeed = ClampOrDefault(SpinSpeed, -MaxSpinSpeed, MaxSpinSpeed, defaults.SpinSpeed);
		for (int channel = 0; channel < 4; channel++)
		{
			Color[channel] = ClampOrDefault(Color[channel], 0.0f, 1.0f, defaults.Color[channel]);
			DissolveEdgeColor[channel] = ClampOrDefault(DissolveEdgeColor[channel], 0.0f, 1.0f, defaults.DissolveEdgeColor[channel]);
		}
		Intensity = ClampOrDefault(Intensity, 0.0f, ParticleEmitterComponent::MaxIntensity, defaults.Intensity);
		if (Blend != ParticleBlend::Additive && Blend != ParticleBlend::Alpha)
			Blend = defaults.Blend;
		for (int axis = 0; axis < 2; axis++)
		{
			Tiling[axis] = ClampOrDefault(Tiling[axis], 0.0f, MaxTiling, defaults.Tiling[axis]);
			Scroll[axis] = ClampOrDefault(Scroll[axis], -MaxScroll, MaxScroll, defaults.Scroll[axis]);
		}
		EdgeFade = ClampOrDefault(EdgeFade, 0.0f, 0.5f, defaults.EdgeFade);
		Rim = ClampOrDefault(Rim, 0.0f, MaxRim, defaults.Rim);
		Dissolve = ClampOrDefault(Dissolve, 0.0f, 1.0f, defaults.Dissolve);
		DissolveEdgeWidth = ClampOrDefault(DissolveEdgeWidth, 0.0f, 0.5f, defaults.DissolveEdgeWidth);
		DissolveScale = ClampOrDefault(DissolveScale, MinDissolveScale, MaxDissolveScale, defaults.DissolveScale);
		Distortion = ClampOrDefault(Distortion, 0.0f, 1.0f, defaults.Distortion);
		DistortionScale = ClampOrDefault(DistortionScale, MinDistortionScale, MaxDistortionScale, defaults.DistortionScale);
		DistortionSpeed = ClampOrDefault(DistortionSpeed, -MaxDistortionSpeed, MaxDistortionSpeed, defaults.DistortionSpeed);
	}

	void BeamComponent::Clamp()
	{
		const BeamComponent defaults;
		if (static_cast<uint8_t>(EndMode) > static_cast<uint8_t>(BeamEndMode::Raycast))
			EndMode = defaults.EndMode;
		for (int axis = 0; axis < 3; axis++)
			EndPoint[axis] = ClampOrDefault(EndPoint[axis], -MaxLength, MaxLength, defaults.EndPoint[axis]);
		Length = ClampOrDefault(Length, 0.0f, MaxLength, defaults.Length);
		StartWidth = ClampOrDefault(StartWidth, 0.0f, MaxWidth, defaults.StartWidth);
		EndWidth = ClampOrDefault(EndWidth, 0.0f, MaxWidth, defaults.EndWidth);
		for (int channel = 0; channel < 4; channel++)
		{
			StartColor[channel] = ClampOrDefault(StartColor[channel], 0.0f, 1.0f, defaults.StartColor[channel]);
			EndColor[channel] = ClampOrDefault(EndColor[channel], 0.0f, 1.0f, defaults.EndColor[channel]);
		}
		Intensity = ClampOrDefault(Intensity, 0.0f, ParticleEmitterComponent::MaxIntensity, defaults.Intensity);
		if (Blend != ParticleBlend::Additive && Blend != ParticleBlend::Alpha)
			Blend = defaults.Blend;
		TileLength = ClampOrDefault(TileLength, MinTileLength, MaxTileLength, defaults.TileLength);
		ScrollSpeed = ClampOrDefault(ScrollSpeed, -MaxScrollSpeed, MaxScrollSpeed, defaults.ScrollSpeed);
		Segments = std::clamp(Segments, MinSegments, MaxSegments);
		NoiseAmplitude = ClampOrDefault(NoiseAmplitude, 0.0f, MaxNoiseAmplitude, defaults.NoiseAmplitude);
		NoiseFrequency = ClampOrDefault(NoiseFrequency, 0.0f, MaxNoiseFrequency, defaults.NoiseFrequency);
		NoiseSpeed = ClampOrDefault(NoiseSpeed, 0.0f, MaxNoiseSpeed, defaults.NoiseSpeed);
	}

	void DecalComponent::Clamp()
	{
		const DecalComponent defaults;
		for (int axis = 0; axis < 3; axis++)
			Size[axis] = ClampOrDefault(Size[axis], MinSize, MaxSize, defaults.Size[axis]);
		for (int channel = 0; channel < 4; channel++)
			Color[channel] = ClampOrDefault(Color[channel], 0.0f, 1.0f, defaults.Color[channel]);
		MaxAngle = ClampOrDefault(MaxAngle, MinMaxAngle, MaxMaxAngle, defaults.MaxAngle);
		SortOrder = std::clamp(SortOrder, -MaxSortOrder, MaxSortOrder);
	}

	const char* ScriptFieldTypeToString(ScriptFieldType type)
	{
		switch (type)
		{
			case ScriptFieldType::Bool:		return "bool";
			case ScriptFieldType::Int:		return "int";
			case ScriptFieldType::Float:	return "float";
			case ScriptFieldType::String:	return "str";
			case ScriptFieldType::Vec2:		return "Vec2";
			case ScriptFieldType::Vec3:		return "Vec3";
			case ScriptFieldType::Vec4:		return "Vec4";
			case ScriptFieldType::Entity:	return "Entity";
		}
		return "float";
	}

	bool ConvertScriptFieldValue(const ScriptFieldValue& value, const ScriptFieldValue& field, ScriptFieldValue& outValue)
	{
		if (value.index() == field.index())
		{
			outValue = value;
			return true;
		}
		if (std::holds_alternative<int64_t>(value) && std::holds_alternative<double>(field))
		{
			outValue = static_cast<double>(std::get<int64_t>(value));
			return true;
		}
		if (std::holds_alternative<double>(value) && std::holds_alternative<int64_t>(field))
		{
			outValue = static_cast<int64_t>(std::llround(std::get<double>(value)));
			return true;
		}
		return false;
	}

	glm::mat4 MeshInstance::GetTransform() const
	{
		return Math::ComposeTransform(Position, glm::quat(Rotation), Scale);
	}

	glm::mat4 TransformComponent::GetTransform() const
	{
		return Math::ComposeTransform(Translation, m_Rotation, Scale);
	}

	void TransformComponent::SetTransform(const glm::mat4& transform)
	{
		glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
		if (Math::DecomposeTransform(transform, Translation, rotation, Scale))
			SetRotation(rotation);
	}

	void TransformComponent::SetRotation(const glm::quat& rotation)
	{
		m_Rotation = glm::normalize(rotation);
		// glm gives -0 for an angle of nothing (asin(-0)); adding 0 makes it +0, so the Inspector never
		// shows "-0.0" after an entity is moved.
		m_RotationEuler = glm::eulerAngles(m_Rotation) + glm::vec3(0.0f);
	}

	void TransformComponent::SetRotationEuler(const glm::vec3& euler)
	{
		m_RotationEuler = euler;
		m_Rotation = glm::quat(euler);
	}

	glm::mat4 CameraComponent::GetProjection(float aspectRatio) const
	{
		if (Projection == ProjectionType::Orthographic)
		{
			const float halfHeight = OrthographicSize * 0.5f;
			const float halfWidth = halfHeight * aspectRatio;
			return Math::OrthographicProjection(-halfWidth, halfWidth, -halfHeight, halfHeight, NearClip, FarClip);
		}
		return Math::PerspectiveProjection(FieldOfView, aspectRatio, NearClip, FarClip);
	}

	const char* UIBindingKindToString(UIBindingKind kind)
	{
		switch (kind)
		{
			case UIBindingKind::Gamepad:	return "gamepad";
			case UIBindingKind::ResetAll:	return "reset";
			case UIBindingKind::Keyboard:	break;
		}
		return "keyboard";
	}

	std::optional<UIBindingKind> UIBindingKindFromString(std::string_view text)
	{
		std::string lower(text);
		std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		for (UIBindingKind kind : { UIBindingKind::Keyboard, UIBindingKind::Gamepad, UIBindingKind::ResetAll })
		{
			if (lower == UIBindingKindToString(kind))
				return kind;
		}
		return std::nullopt;
	}

	const char* RigidBodyTypeToString(RigidBodyType type)
	{
		switch (type)
		{
			case RigidBodyType::Static:		return "Static";
			case RigidBodyType::Dynamic:	return "Dynamic";
			case RigidBodyType::Kinematic:	return "Kinematic";
		}
		return "Dynamic";
	}

	RigidBodyType RigidBodyTypeFromString(std::string_view text)
	{
		if (text == "Static")
			return RigidBodyType::Static;
		if (text == "Kinematic")
			return RigidBodyType::Kinematic;
		return RigidBodyType::Dynamic;
	}

	namespace {

		struct NamedJointType { JointType Type; const char* Name; };
		constexpr NamedJointType c_JointTypes[] = { { JointType::Fixed, "Fixed" }, { JointType::Hinge, "Hinge" }, { JointType::Ball, "Ball" },
			{ JointType::Slider, "Slider" }, { JointType::Distance, "Distance" }, { JointType::Spring, "Spring" }, { JointType::Rope, "Rope" } };

		struct NamedJointMotor { JointMotor Motor; const char* Name; };
		constexpr NamedJointMotor c_JointMotors[] = { { JointMotor::Off, "Off" }, { JointMotor::Velocity, "Velocity" }, { JointMotor::Position, "Position" } };

	}

	const char* JointTypeToString(JointType type)
	{
		for (const NamedJointType& named : c_JointTypes)
		{
			if (named.Type == type)
				return named.Name;
		}
		return "Hinge";
	}

	std::optional<JointType> JointTypeFromString(std::string_view text)
	{
		for (const NamedJointType& named : c_JointTypes)
		{
			if (text == named.Name)
				return named.Type;
		}
		return std::nullopt;
	}

	const char* JointMotorToString(JointMotor motor)
	{
		for (const NamedJointMotor& named : c_JointMotors)
		{
			if (named.Motor == motor)
				return named.Name;
		}
		return "Off";
	}

	std::optional<JointMotor> JointMotorFromString(std::string_view text)
	{
		for (const NamedJointMotor& named : c_JointMotors)
		{
			if (text == named.Name)
				return named.Motor;
		}
		return std::nullopt;
	}

	const char* AnimatorParameterTypeToString(AnimatorParameterType type)
	{
		switch (type)
		{
			case AnimatorParameterType::Number:		return "Number";
			case AnimatorParameterType::Flag:		return "Flag";
			case AnimatorParameterType::Trigger:	return "Trigger";
		}
		return "Number";
	}

	std::optional<AnimatorParameterType> AnimatorParameterTypeFromString(std::string_view text)
	{
		if (text == "Number")
			return AnimatorParameterType::Number;
		if (text == "Flag")
			return AnimatorParameterType::Flag;
		if (text == "Trigger")
			return AnimatorParameterType::Trigger;
		return std::nullopt;
	}

}
