#pragma once

// The engine API that scripts can use, described once for every scripting language.
//
// DefineScriptApi is instantiated by each language's binder (PythonApi in ScriptBindings.cpp,
// ForgeScriptApi in ForgeScriptBindings.cpp). A binder provides:
//
//   api.Function(name, function, doc, Arg(...)...)
//   auto c = api.template Class<T>(name, doc);
//   c.Property(name, getter, setter, doc)   c.ReadOnly(name, getter, doc)
//   c.Method(name, function, doc, Arg(...)...)
//   c.Constructor(function, Arg(...)...)    c.Static(name, function, doc, Arg(...)...)
//
// Functions only use the language-neutral types from ScriptApi.h, so a new engine feature added here
// appears in Python and ForgeScript at once. Language-specific extras (Python operators and
// __repr__, script objects) are added by the binders themselves.

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/ShaderParameterFiles.h"
#include "Bellows/Audio/AudioEngine.h"
#include "Bellows/Core/Input.h"
#include "Bellows/Core/InputMap.h"
#include "Bellows/Core/InputNames.h"
#include "Bellows/Core/PlayerControls.h"
#include "Bellows/Math/Easing.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Navigation/NavAgents.h"
#include "Bellows/Project/Project.h"
#include "Bellows/Renderer/GpuParticles.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Scene/EntityTags.h"
#include "Bellows/Scene/AnimatorSystem.h"
#include "Bellows/Scene/BeamSystem.h"
#include "Bellows/Scene/EffectShapeSystem.h"
#include "Bellows/Scene/EffectSystem.h"
#include "Bellows/Scene/ParticleSystem.h"
#include "Bellows/Scene/PathSpawner.h"
#include "Bellows/Scene/PathSystem.h"
#include "Bellows/Scene/SpriteSystem.h"
#include "Bellows/Scene/TileMapSystem.h"
#include "Bellows/Scene/TimelineSystem.h"
#include "Bellows/Scene/TrailSystem.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scene/Tweens.h"
#include "Bellows/Scene/VoxelGenerator.h"
#include "Bellows/Scripting/DataFiles.h"
#include "Bellows/Scripting/ScriptApi.h"
#include "Bellows/Scripting/TweenProperties.h"
#include "Bellows/Text/TextLayout.h"
#include "Bellows/UI/Accessibility.h"
#include "Bellows/UI/UILayout.h"
#include "Bellows/UI/UIWidgets.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Bellows::Scripting {

	namespace Detail {

		// save() and create_file() write into the project's assets, so a path that would land anywhere else
		// (absolute, a drive letter, or a ".." part) raises ValueError, as use() refuses one. Windows drops
		// trailing dots and spaces from a part, so a part of only dots and spaces (".. ", "...") is refused
		// too; a lone "." is harmless.
		inline const std::string& RequireProjectPath(const std::string& path, const char* what)
		{
			bool inside = !path.empty() && path.front() != '/' && path.front() != '\\' && path.find(':') == std::string::npos;
			for (size_t start = 0; inside && start <= path.size();)
			{
				const size_t end = std::min(path.find_first_of("/\\", start), path.size());
				const std::string_view part(path.data() + start, end - start);
				inside = part == "." || part.empty() || part.find_first_not_of(". ") != std::string_view::npos;
				start = end + 1;
			}
			if (!inside)
				throw ScriptValueError(std::string(what) + " goes inside the project's assets, at a path from the Assets folder, not '" + path + "'");
			return path;
		}

		// Script calls that name an input action or gamepad button raise ValueError for unknown names.
		inline const std::string& RequireAction(const std::string& action)
		{
			if (!InputMap::HasAction(action))
				throw ScriptValueError("Unknown input action '" + action + "'. Actions are set in Project Settings > Input actions");
			return action;
		}

		inline GamepadButton RequireGamepadButton(const std::string& name)
		{
			if (std::optional<GamepadButton> button = FindGamepadButton(name))
				return *button;
			throw ScriptValueError("Unknown gamepad button '" + name + "'. Buttons: A, B, X, Y, LeftBumper, RightBumper, Back, Start, Guide, LeftThumb, RightThumb, DPadUp, DPadRight, DPadDown, DPadLeft");
		}

		// Script calls that name an audio bus raise ValueError for unknown names.
		inline void RequireBus(const std::string& bus)
		{
			if (AudioEngine::IsBus(bus))
				return;
			std::string names;
			for (const std::string& name : AudioEngine::GetBusNames())
				names += (names.empty() ? "" : ", ") + name;
			throw ScriptValueError("Unknown audio bus '" + bus + "'. Buses: " + names);
		}

		// A bus's effect by its place in the chain; ValueError past the end.
		inline const AudioEffectConfig& RequireBusEffect(const std::string& bus, int index)
		{
			RequireBus(bus);
			const std::vector<AudioEffectConfig>& effects = AudioEngine::GetMixer().Find(bus)->Effects;
			if (index < 0 || static_cast<size_t>(index) >= effects.size())
				throw ScriptValueError("The '" + bus + "' bus has " + std::to_string(effects.size()) + " effects; there's no number "
					+ ShowPosition(index) + " (the first is " + ShowPosition(0) + ")");
			return effects[static_cast<size_t>(index)];
		}

		inline ScreenEffect& RequireScreenEffect(const ScreenEffectsRef& r, int index)
		{
			std::vector<ScreenEffect>& effects = r.Get().Effects;
			if (index < 0 || static_cast<size_t>(index) >= effects.size())
				throw ScriptValueError("ScreenEffects has " + std::to_string(effects.size()) + (effects.size() == 1 ? " effect" : " effects")
					+ "; there's no number " + ShowPosition(index) + (effects.empty() ? std::string()
					: effects.size() == 1 ? " (it's " + ShowPosition(0) + ")" : " (they're " + ShowPositions(effects.size()) + ")"));
			return effects[static_cast<size_t>(index)];
		}

		inline AudioEffectType RequireEffectName(const std::string& name)
		{
			if (std::optional<AudioEffectType> type = AudioEffects::FromName(name))
				return *type;
			std::string names;
			for (AudioEffectType type : AudioEffects::GetTypes())
				names += (names.empty() ? "" : ", ") + std::string(AudioEffects::GetName(type));
			throw ScriptValueError("Unknown audio effect '" + name + "'. Effects: " + names);
		}

		inline const AudioEffectSetting& RequireEffectSetting(const AudioEffectConfig& effect, const std::string& setting)
		{
			const std::vector<AudioEffectSetting>& settings = AudioEffects::GetSettings(effect.Type);
			if (std::optional<size_t> index = AudioEffects::FindSetting(effect.Type, setting))
				return settings[*index];
			std::string names;
			for (const AudioEffectSetting& known : settings)
				names += (names.empty() ? "" : ", ") + std::string(known.Name);
			throw ScriptValueError("A " + std::string(AudioEffects::GetName(effect.Type)) + " has no setting '" + setting + "'. Its settings: " + names);
		}

		// Text settings named in scripts raise ValueError for unknown names.
		inline TextAlignment RequireTextAlignment(const std::string& name)
		{
			if (name != "left" && name != "center" && name != "right")
				throw ScriptValueError("Unknown text alignment '" + name + "'. Alignments: left, center, right");
			return TextAlignmentFromString(name);
		}

		inline TextVerticalAlignment RequireTextVerticalAlignment(const std::string& name)
		{
			if (name != "top" && name != "middle" && name != "bottom")
				throw ScriptValueError("Unknown vertical alignment '" + name + "'. Vertical alignments: top, middle, bottom");
			return TextVerticalAlignmentFromString(name);
		}

		inline TextOverflow RequireTextOverflow(const std::string& name)
		{
			if (name != "visible" && name != "clip" && name != "ellipsis")
				throw ScriptValueError("Unknown text overflow '" + name + "'. Overflows: visible, clip, ellipsis");
			return TextOverflowFromString(name);
		}

		inline ParticleShape RequireParticleShape(const std::string& name)
		{
			const std::optional<ParticleShape> shape = ParticleShapeFromString(name);
			if (!shape)
				throw ScriptValueError("Unknown particle shape '" + name + "'. Shapes: point, sphere, box, ring, line");
			return *shape;
		}

		// 'owner' names what the blend is for, as other choices' messages do ("Unknown beam end_mode").
		inline ParticleBlend RequireParticleBlend(const char* owner, const std::string& name)
		{
			const std::optional<ParticleBlend> blend = ParticleBlendFromString(name);
			if (!blend)
				throw ScriptValueError(std::string("Unknown ") + owner + " blend '" + name + "'. Blends: additive, alpha");
			return *blend;
		}

		inline ParticleFacing RequireParticleFacing(const std::string& name)
		{
			const std::optional<ParticleFacing> facing = ParticleFacingFromString(name);
			if (!facing)
				throw ScriptValueError("Unknown particle facing '" + name + "'. Facings: camera, stretched, flat");
			return *facing;
		}

		// The numbers of one curve key, a list of 'count' (or, with 'optionalLast', count - 1) numbers.
		inline bool CurveKeyNumbers(const ScriptValue& key, size_t count, bool optionalLast, float* out)
		{
			const ScriptValueList* list = std::get_if<ScriptValueList>(&key.Data);
			if (!list || (list->size() != count && !(optionalLast && list->size() == count - 1)))
				return false;
			for (size_t i = 0; i < list->size(); i++)
			{
				const double* number = std::get_if<double>(&(*list)[i].Data);
				if (!number || !std::isfinite(*number))
					return false;
				out[i] = static_cast<float>(*number);
			}
			if (list->size() == count - 1)
				out[count - 1] = 1.0f;
			return true;
		}

		inline const ScriptValueList& RequireCurveList(const ScriptValue& value, const char* property, const char* example)
		{
			const ScriptValueList* keys = std::get_if<ScriptValueList>(&value.Data);
			if (!keys)
				throw ScriptValueError(std::string(property) + " is a list of keys, like " + example + ". [] turns it off");
			if (keys->size() > ParticleEmitterComponent::MaxCurveKeys)
				throw ScriptValueError(std::string(property) + " has at most 8 keys");
			return *keys;
		}

		// [[time, value], ...]: times 0 to 1 (born to dies, or head to tail), values 0 to 1000 multiplying a start value.
		inline std::vector<ParticleCurveKey> ToCurve(const ScriptValue& value, const char* property, const char* what,
			float maximum = ParticleEmitterComponent::MaxSize, const char* range = "0 to 1000")
		{
			const ScriptValueList& keys = RequireCurveList(value, property, "[[0, 0], [0.2, 1], [1, 0]]");
			std::vector<ParticleCurveKey> curve;
			for (const ScriptValue& key : keys)
			{
				float numbers[2];
				if (!CurveKeyNumbers(key, 2, false, numbers) || numbers[0] < 0.0f || numbers[0] > 1.0f || numbers[1] < 0.0f
					|| numbers[1] > maximum)
					throw ScriptValueError(std::string("Each ") + property + " key is [time, " + what + "]: a time from 0 to 1 and a " + what
						+ " from " + range + ", like [0.5, " + (maximum >= 2.0f ? "2" : "0.5") + "]");
				curve.push_back({ numbers[0], numbers[1] });
			}
			std::stable_sort(curve.begin(), curve.end(), [](const ParticleCurveKey& a, const ParticleCurveKey& b) { return a.Time < b.Time; });
			return curve;
		}

		inline ScriptValue FromCurve(const std::vector<ParticleCurveKey>& curve)
		{
			ScriptValueList keys;
			for (const ParticleCurveKey& key : curve)
				keys.push_back(ScriptValueList { static_cast<double>(key.Time), static_cast<double>(key.Value) });
			return keys;
		}

		// [[time, red, green, blue, alpha], ...], each 0 to 1 (alpha may be left out: 1).
		inline std::vector<ParticleColorKey> ToColorGradient(const ScriptValue& value)
		{
			const ScriptValueList& keys = RequireCurveList(value, "color_gradient", "[[0, 1, 1, 1, 1], [1, 1, 0.3, 0, 0]]");
			std::vector<ParticleColorKey> gradient;
			for (const ScriptValue& key : keys)
			{
				float numbers[5];
				if (!CurveKeyNumbers(key, 5, true, numbers) || std::any_of(numbers, numbers + 5, [](float n) { return n < 0.0f || n > 1.0f; }))
					throw ScriptValueError("Each color_gradient key is [time, red, green, blue, alpha], each from 0 to 1, like [0.5, 1, 0.4, 0, 1]");
				gradient.push_back({ numbers[0], glm::vec4(numbers[1], numbers[2], numbers[3], numbers[4]) });
			}
			std::stable_sort(gradient.begin(), gradient.end(), [](const ParticleColorKey& a, const ParticleColorKey& b) { return a.Time < b.Time; });
			return gradient;
		}

		inline ScriptValue FromColorGradient(const std::vector<ParticleColorKey>& gradient)
		{
			ScriptValueList keys;
			for (const ParticleColorKey& key : gradient)
				keys.push_back(ScriptValueList { static_cast<double>(key.Time), static_cast<double>(key.Color.r), static_cast<double>(key.Color.g),
					static_cast<double>(key.Color.b), static_cast<double>(key.Color.a) });
			return keys;
		}

		// An EffectLayer number, checked against its range.
		inline float EffectLayerValue(const char* property, float value, float minimum, float maximum, const char* range)
		{
			if (!std::isfinite(value))
				throw ScriptValueError(std::string("EffectLayer.") + property + " needs ordinary numbers, not NaN or infinity");
			if (value < minimum || value > maximum)
				throw ScriptValueError(std::string("An EffectLayer's ") + property + " is from " + range);
			return value;
		}

		// A ParticleEmitter number, checked against its range ('range' says it the way people read it).
		inline float ParticleValue(const char* property, float value, float minimum, float maximum, const char* range)
		{
			if (!std::isfinite(value))
				throw ScriptValueError(std::string("ParticleEmitter.") + property + " needs ordinary numbers, not NaN or infinity");
			if (value < minimum || value > maximum)
				throw ScriptValueError(std::string("A ParticleEmitter's ") + property + " is from " + range);
			return value;
		}

		// The copy at 'index' of a MeshInstances, or an error saying how many there are.
		inline MeshInstance& InstanceAt(const MeshInstancesRef& r, int index)
		{
			std::vector<MeshInstance>& instances = r.Get().Instances;
			if (index < 0 || static_cast<size_t>(index) >= instances.size())
				throw ScriptValueError("MeshInstances has no copy " + ShowPosition(index) + "; it has " + std::to_string(instances.size())
					+ (instances.empty() ? "" : " (" + ShowPositions(instances.size()) + ")"));
			return instances[static_cast<size_t>(index)];
		}

		// A Terrain's data and where it lies, for the Terrain class's methods.
		struct TerrainPlace
		{
			Entity Owner;
			TerrainComponent* Component = nullptr;
			TerrainData* Data = nullptr;
			glm::mat4 World { 1.0f };
			float CellSize = 1.0f;

			// A world position on the terrain's grid (fractions of a sample), and a distance in meters as samples.
			glm::vec2 ToGrid(const glm::vec3& position) const
			{
				const glm::vec3 local = glm::vec3(glm::inverse(World) * glm::vec4(position, 1.0f));
				const float half = Component->Size * 0.5f;
				return (glm::vec2(local.x, local.z) + half) / CellSize;
			}
			float ToSamples(float meters) const { return meters / (CellSize * std::max(glm::length(glm::vec3(World[0])), 1e-6f)); }
			float ToLocalHeight(float meters) const { return meters / std::max(glm::length(glm::vec3(World[1])), 1e-6f); }
		};

		// Where a Voxel Terrain's grid is in the world, to turn world positions and meters into voxels.
		struct VoxelPlace
		{
			Entity Owner;
			VoxelTerrainComponent* Component = nullptr;
			VoxelData* Data = nullptr;
			glm::mat4 World { 1.0f };
			glm::mat4 ToLocal { 1.0f };

			// A world position in grid units (a voxel's middle is at its coordinates + 0.5).
			glm::vec3 ToGrid(const glm::vec3& position) const
			{
				const glm::vec3 local = glm::vec3(ToLocal * glm::vec4(position, 1.0f));
				return (local - Component->GetGridOrigin(Data->GetSize())) / Component->VoxelSize;
			}
			glm::ivec3 VoxelAt(const glm::vec3& position) const { return glm::ivec3(glm::floor(ToGrid(position))); }
			// A voxel's middle in the world.
			glm::vec3 ToWorld(const glm::vec3& grid) const
			{
				return glm::vec3(World * glm::vec4(Component->GetGridOrigin(Data->GetSize()) + grid * Component->VoxelSize, 1.0f));
			}
			float ToVoxels(float meters) const
			{
				return meters / (Component->VoxelSize * std::max(glm::length(glm::vec3(World[0])), 1e-6f));
			}
		};

		inline VoxelPlace GetVoxelPlace(const VoxelTerrainRef& r, bool editable)
		{
			VoxelPlace place;
			place.Owner = r.GetEntity();
			place.Component = &r.Get();
			Scene* scene = place.Owner.GetScene();
			place.Data = editable ? scene->GetEditableVoxelData(place.Owner) : scene->GetVoxelData(place.Owner);
			place.World = scene->GetWorldTransform(place.Owner);
			place.ToLocal = glm::inverse(place.World);
			return place;
		}

		// A material number a voxel can be made of: 1 to the terrain's material count.
		inline uint8_t RequireVoxelMaterial(const VoxelTerrainRef& r, int material)
		{
			const int count = static_cast<int>(r.Get().Materials.size());
			if (material < 1 || material > count)
				throw ScriptValueError("This Voxel Terrain's materials are numbered 1 to " + std::to_string(count) + ", not " + std::to_string(material)
					+ " (0 is air: dig to empty voxels)");
			return static_cast<uint8_t>(material);
		}

		// The solid voxels of a grid box, with their materials: what a dig may turn to debris.
		inline std::vector<std::pair<glm::ivec3, uint8_t>> SolidVoxels(const VoxelData& data, const VoxelBox& box)
		{
			std::vector<std::pair<glm::ivec3, uint8_t>> solid;
			if (box.IsEmpty())
				return solid;
			const glm::ivec3 low = glm::max(box.Min, glm::ivec3(0)), high = glm::min(box.Max, data.GetSize() - 1);
			for (int z = low.z; z <= high.z; z++)
				for (int y = low.y; y <= high.y; y++)
					for (int x = low.x; x <= high.x; x++)
						if (const Voxel voxel = data.Get({ x, y, z }); voxel.IsSolid())
							solid.push_back({ { x, y, z }, voxel.Material });
			return solid;
		}

		// Of the voxels that were solid, those a dig left empty: they become debris while the game runs.
		inline void DigDebris(const VoxelPlace& place, std::vector<std::pair<glm::ivec3, uint8_t>> before, const std::optional<float>& debris)
		{
			if (debris && (!std::isfinite(*debris) || *debris < 0.0f || *debris > VoxelTerrainComponent::MaxDebrisAmount))
				throw ScriptValueError("debris is 0 to 16 chunks for each voxel dug");
			if (!place.Owner.GetScene()->IsRunning())
				return;
			std::erase_if(before, [&place](const std::pair<glm::ivec3, uint8_t>& voxel) { return place.Data->Get(voxel.first).IsSolid(); });
			place.Owner.GetScene()->SpawnVoxelDebris(place.Owner, before, debris);
		}

		// The grid box a ball of 'radius' grid units around 'center' may change.
		inline VoxelBox BallReach(const glm::vec3& center, float radius)
		{
			return { glm::ivec3(glm::floor(center - radius - 1.0f)), glm::ivec3(glm::floor(center + radius + 1.0f)) };
		}

		inline float RequireVoxelRadius(float radius)
		{
			if (!(radius > 0.0f) || !std::isfinite(radius))
				throw ScriptValueError("A radius is more than 0 meters");
			return radius;
		}

		// 'editable': the data to change, which a playing scene first copies (play never changes the file).
		inline TerrainPlace GetTerrainPlace(const TerrainRef& r, bool editable)
		{
			TerrainPlace place;
			place.Owner = r.GetEntity();
			place.Component = &r.Get();
			Scene* scene = place.Owner.GetScene();
			place.Data = editable ? scene->GetEditableTerrainData(place.Owner) : scene->GetTerrainData(place.Owner);
			place.World = scene->GetWorldTransform(place.Owner);
			place.CellSize = place.Component->GetCellSize(place.Data->GetResolution());
			return place;
		}

		inline TerrainLayer& TerrainLayerAt(const TerrainRef& r, int index)
		{
			std::vector<TerrainLayer>& layers = r.Get().Layers;
			if (index < 0 || static_cast<size_t>(index) >= layers.size())
				throw ScriptValueError("Terrain has no layer " + ShowPosition(index) + "; it has " + std::to_string(layers.size())
					+ (layers.empty() ? "" : " (" + ShowPositions(layers.size()) + ")"));
			return layers[static_cast<size_t>(index)];
		}

		inline uint32_t TerrainGridIndex(const TerrainPlace& place, int value, const char* what)
		{
			const int last = static_cast<int>(place.Data->GetResolution());
			if (value < 0 || value > last)
				throw ScriptValueError(std::string("Terrain ") + what + " is from 0 to " + std::to_string(last) + ", not " + std::to_string(value));
			return static_cast<uint32_t>(value);
		}

		inline std::string RequireTerrainPath(const std::string& path)
		{
			if (path.empty())
				return path;
			// save() writes back to this file, so it has to be one in the project.
			RequireProjectPath(path, "A Terrain's file");
			if (AssetManager::GetAssetType(path) != AssetType::Terrain)
				throw ScriptValueError("A Terrain reads a .bterrain file, not '" + path + "'");
			return path;
		}

		// A copy's place from a script's values, rotation in degrees. (The binders already refuse NaN and infinity.)
		inline MeshInstance MakeInstance(const glm::vec3& position, const glm::vec3& rotation, const glm::vec3& scale)
		{
			return MeshInstance { position, glm::radians(rotation), scale };
		}

		// A number checked against its range; 'what' names it the way the error reads ("A Trail's lifetime").
		inline float RangeValue(const char* what, float value, float minimum, float maximum, const char* range)
		{
			if (!std::isfinite(value))
				throw ScriptValueError(std::string(what) + " needs an ordinary number, not NaN or infinity");
			if (value < minimum || value > maximum)
				throw ScriptValueError(std::string(what) + " is from " + range);
			return value;
		}

		// A Path's point index from a script, checked.
		template<typename PathRefT>
		size_t PathIndex(const PathRefT& r, int index)
		{
			const size_t count = r.Get().Points.size();
			if (index < 0 || static_cast<size_t>(index) >= count)
				throw ScriptValueError(count == 0 ? std::string("The Path has no points")
					: "A Path's point number must be from " + ShowPositions(count) + ", not " + ShowPosition(index));
			return static_cast<size_t>(index);
		}

		template<typename PathRefT>
		glm::mat4 PathWorld(const PathRefT& r)
		{
			Entity entity = r.GetEntity();
			return entity.GetScene()->GetWorldTransform(entity);
		}

		template<typename PathRefT>
		glm::vec3 PathToWorld(const PathRefT& r, const glm::vec3& local) { return glm::vec3(PathWorld(r) * glm::vec4(local, 1.0f)); }

		template<typename PathRefT>
		glm::vec3 PathToLocal(const PathRefT& r, const glm::vec3& world)
		{
			const glm::mat4 transform = PathWorld(r);
			if (std::abs(glm::determinant(transform)) < 1e-12f)
				throw ScriptValueError("The Path's entity is scaled to nothing, so a world position can't be placed on it");
			return glm::vec3(glm::inverse(transform) * glm::vec4(world, 1.0f));
		}

		template<typename PathRefT>
		float PathScale(const PathRefT& r) { return PathSystem::GetWorldScale(PathWorld(r)); }

		template<typename PathRefT>
		float PathDistance(const PathRefT& r, float distance)
		{
			if (!std::isfinite(distance))
				throw ScriptValueError("A distance along a Path needs an ordinary number, not NaN or infinity");
			return distance / PathScale(r);
		}

		// A color for 'className.property', each channel held to 0 to 1.
		inline glm::vec4 EffectColor(const char* className, const char* property, const ColorValue& color)
		{
			RequireFiniteNumbers(color, std::string(className) + "." + property);
			return glm::clamp(color.Value, glm::vec4(0.0f), glm::vec4(1.0f));
		}

		inline uint32_t ParticleCount(const char* property, int value, uint32_t maximum)
		{
			if (value < 0 || static_cast<uint32_t>(value) > maximum)
				throw ScriptValueError(std::string("A ParticleEmitter's ") + property + " is from 0 to " + std::to_string(maximum));
			return static_cast<uint32_t>(value);
		}

		inline uint32_t FlipbookCount(const char* property, int value)
		{
			if (value < 1 || static_cast<uint32_t>(value) > ParticleEmitterComponent::MaxFlipbookFrames)
				throw ScriptValueError(std::string("A ParticleEmitter's ") + property + " is from 1 to 16");
			return static_cast<uint32_t>(value);
		}

		inline glm::vec4 ParticleColor(const char* property, const ColorValue& color)
		{
			RequireFiniteNumbers(color, std::string("ParticleEmitter.") + property);
			return glm::clamp(color.Value, glm::vec4(0.0f), glm::vec4(1.0f));
		}

		inline UIScaleMode RequireUIScaleMode(const std::string& name)
		{
			if (!IsUIScaleModeName(name))
				throw ScriptValueError("Unknown UI scale mode '" + name + "'. Scale modes: fit_height, fit_width, expand, constant_pixels");
			return UIScaleModeFromString(name);
		}

		inline UILayoutDirection RequireUILayoutDirection(const std::string& name)
		{
			if (!IsUILayoutDirectionName(name))
				throw ScriptValueError("Unknown layout direction '" + name + "'. Directions: vertical, horizontal, grid");
			return UILayoutDirectionFromString(name);
		}

		inline UIAlignment RequireUIAlignment(const std::string& name)
		{
			if (!IsUIAlignmentName(name))
				throw ScriptValueError("Unknown alignment '" + name + "'. Alignments: start, center, end");
			return UIAlignmentFromString(name);
		}

		inline UISizing RequireUISizing(const std::string& name)
		{
			if (!IsUISizingName(name))
				throw ScriptValueError("Unknown sizing '" + name + "'. Sizings: fixed, fill");
			return UISizingFromString(name);
		}

		// Four edges (left, top, right, bottom) as a list of four numbers, none below 0.
		inline glm::vec4 RequireEdges(const std::vector<float>& values, const char* what)
		{
			if (values.size() != 4)
				throw ScriptValueError(std::string(what) + " needs 4 numbers (left, top, right, bottom), but got " + std::to_string(values.size()));
			return glm::max(glm::vec4(values[0], values[1], values[2], values[3]), glm::vec4(0.0f));
		}

		inline std::vector<float> ToList(const glm::vec4& value)
		{
			return { value.x, value.y, value.z, value.w };
		}

		// The everyday UI properties on Entity (text, visible, interactable, focus) work on the component
		// that carries them, and say which entity lacks it otherwise.
		template<typename T>
		T& RequireUIComponent(const ScriptEntity& handle, const char* property, const char* needs)
		{
			Entity entity = handle.Resolve();
			T* component = entity.TryGetComponent<T>();
			if (!component)
				throw std::runtime_error("Entity '" + entity.GetName() + "' has no " + needs + " for '" + property + "'");
			return *component;
		}

		// A UI entity's own visibility: its UIRect's, or its UICanvas's when it is a canvas.
		inline bool& RequireUIVisible(const ScriptEntity& handle)
		{
			Entity entity = handle.Resolve();
			if (auto* rect = entity.TryGetComponent<UIRectComponent>())
				return rect->Visible;
			if (auto* canvas = entity.TryGetComponent<UICanvasComponent>())
				return canvas->Visible;
			throw std::runtime_error("Entity '" + entity.GetName() + "' has no UIRect or UICanvas for 'visible'");
		}

		// A dropdown's option, counted from 0 (-1 for none), from a number the script counted its own way.
		inline int RequireDropdownIndex(const UIDropdownComponent& dropdown, double number)
		{
			const double index = NumberToPosition(number, GetScriptPositionBase());
			if (index != std::floor(index) || index < -1.0 || index >= static_cast<double>(dropdown.Options.size()))
			{
				const std::string none = ShowPosition(-1) + " for none";
				const std::string given = number == std::floor(number) && std::abs(number) < 1e9
					? std::to_string(static_cast<int64_t>(number)) : std::to_string(number);
				if (dropdown.Options.empty())
					throw ScriptValueError("A dropdown with no options takes only " + none + ", not " + given);
				throw ScriptValueError("A dropdown with " + std::to_string(dropdown.Options.size()) + " options takes an option number from "
					+ ShowPositions(dropdown.Options.size()) + " (or " + none + "), not " + given);
			}
			return static_cast<int>(index);
		}

		inline double RequireNumberValue(const ScriptValue& value, const char* widget)
		{
			if (const double* number = std::get_if<double>(&value.Data))
				return *number;
			throw ScriptValueError(std::string("The value of a ") + widget + " is a number");
		}

		// What a text field keeps of text set from a script: what typing it in would keep.
		inline std::string CleanTextInputValue(const UITextInputComponent& input, const std::string& text)
		{
			std::string value;
			UITextSelection selection;
			InsertUIText(value, selection, text, input.MultiLine && !input.Password, input.MaxLength);
			return value;
		}

		// Entity.value: a toggle's on/off, a slider's value, a dropdown's selected option (counted the script's way) or a text field's text.
		inline ScriptValue GetWidgetValue(const ScriptEntity& handle)
		{
			Entity entity = handle.Resolve();
			if (entity.HasComponent<UITextInputComponent>())
			{
				const auto* text = entity.TryGetComponent<TextComponent>();
				return ScriptValue(text ? text->Text : std::string());
			}
			if (const auto* toggle = entity.TryGetComponent<UIToggleComponent>())
				return ScriptValue(toggle->On);
			if (const auto* slider = entity.TryGetComponent<UISliderComponent>())
				return ScriptValue(static_cast<double>(slider->Value));
			if (const auto* dropdown = entity.TryGetComponent<UIDropdownComponent>())
				return ScriptValue(PositionToNumber(dropdown->Selected, GetScriptPositionBase()));
			throw std::runtime_error("Entity '" + entity.GetName() + "' has no UIToggle, UISlider, UIDropdown or UITextInput for 'value'");
		}

		inline void SetWidgetValue(const ScriptEntity& handle, const ScriptValue& value)
		{
			Entity entity = handle.Resolve();
			if (const auto* input = entity.TryGetComponent<UITextInputComponent>())
			{
				const std::string* text = std::get_if<std::string>(&value.Data);
				if (!text)
					throw ScriptValueError("The value of a text input is text");
				const std::string clean = CleanTextInputValue(*input, *text);
				(entity.HasComponent<TextComponent>() ? entity.GetComponent<TextComponent>() : entity.AddComponent<TextComponent>()).Text = clean;
			}
			else if (auto* toggle = entity.TryGetComponent<UIToggleComponent>())
			{
				const bool* on = std::get_if<bool>(&value.Data);
				if (!on)
					throw ScriptValueError("The value of a toggle is true or false");
				toggle->On = *on;
			}
			else if (auto* slider = entity.TryGetComponent<UISliderComponent>())
			{
				slider->Value = SnapUISliderValue(static_cast<float>(RequireNumberValue(value, "slider")), slider->Min, slider->Max, slider->Step);
			}
			else if (auto* dropdown = entity.TryGetComponent<UIDropdownComponent>())
			{
				dropdown->Selected = RequireDropdownIndex(*dropdown, RequireNumberValue(value, "dropdown"));
			}
			else
			{
				throw std::runtime_error("Entity '" + entity.GetName() + "' has no UIToggle, UISlider, UIDropdown or UITextInput for 'value'");
			}
		}

		// Script vectors are 3D; UI positions and sizes use x and y.
		inline glm::vec3 ToScriptVector(const glm::vec2& value) { return glm::vec3(value, 0.0f); }

		// Assigns (or clears) one texture slot of a material from an asset path.
		inline void SetMaterialTexture(Material& material, const std::optional<std::string>& value, std::string& pathSlot,
			MaterialTextureUse use, void (Material::*setter)(Ref<Texture2D>))
		{
			if (!value || value->empty())
			{
				pathSlot.clear();
				(material.*setter)(nullptr);
				return;
			}
			Ref<Texture2D> texture = AssetManager::GetMaterialTexture(*value, use);
			if (!texture)
				throw ScriptValueError("Texture '" + *value + "' could not be loaded");
			pathSlot = *value;
			(material.*setter)(std::move(texture));
		}

		inline glm::vec2 ScriptViewportSize(const Scene& scene)
		{
			return Input::GetViewportSize().x > 0 ? Input::GetViewportSize()
				: glm::vec2(static_cast<float>(scene.GetViewportWidth()), static_cast<float>(scene.GetViewportHeight()));
		}

		inline Entity ResolveOptional(const std::optional<ScriptEntity>& entity)
		{
			return entity ? entity->Resolve() : Entity();
		}

		// --- Groups ----------------------------------------------------------

		inline ScriptGroup MakeScriptGroup(const Scene& scene, const SceneGroup& group)
		{
			return ScriptGroup { scene.GetID(), group.ID };
		}

		// The scene and the group a handle names; throws when either is gone.
		inline std::pair<Scene*, SceneGroup*> ResolveGroup(const ScriptGroup& handle)
		{
			Scene* scene = Scene::GetSceneByID(handle.SceneID);
			SceneGroup* group = scene ? scene->FindGroup(handle.ID) : nullptr;
			if (!group)
				throw std::runtime_error("This group no longer exists (it was deleted, or its scene was closed)");
			return { scene, group };
		}

		inline std::vector<ScriptEntity> GroupEntities(const ScriptGroup& handle, bool withDescendants)
		{
			auto [scene, group] = ResolveGroup(handle);
			std::vector<ScriptEntity> result;
			for (Entity entity : scene->GetGroupEntities(group->ID, withDescendants))
				result.emplace_back(entity);
			return result;
		}

		// Files a top-level entity under a group (none for no group); a child can't be filed by itself.
		inline void SetEntityGroup(const ScriptEntity& entity, const std::optional<ScriptGroup>& handle)
		{
			Entity resolved = entity.Resolve();
			Scene& scene = *resolved.GetScene();
			UUID group = 0;
			if (handle)
			{
				auto [groupScene, sceneGroup] = ResolveGroup(*handle);
				if (groupScene != &scene)
					throw ScriptValueError("The group '" + sceneGroup->Name + "' is in another scene");
				group = sceneGroup->ID;
			}
			if (resolved.GetParent())
				throw ScriptValueError("'" + resolved.GetName() + "' has a parent, so it is in its top-level ancestor's group; move that one, or unparent it first");
			scene.SetEntityGroup(resolved, group);
		}

		inline std::string RequireGroupIcon(const std::string& icon)
		{
			if (SceneGroups::IsIcon(icon))
				return icon;
			std::string names;
			for (std::string_view name : SceneGroups::GetIcons())
				names += (names.empty() ? "" : ", ") + std::string(name);
			throw ScriptValueError("Unknown group icon '" + icon + "'. Icons: " + names);
		}

		// --- Tweens ----------------------------------------------------------

		inline double RequireTweenSeconds(double seconds, const char* what)
		{
			if (!std::isfinite(seconds) || seconds < 0.0 || seconds > SceneTweens::c_MaxSeconds)
				throw ScriptValueError(std::string("A tween's ") + what + " is a number of seconds from 0 to 1,000,000");
			return seconds;
		}

		inline Math::EaseCurve RequireEaseCurve(const std::string& style)
		{
			if (Math::EaseCurve curve = Math::FindEaseCurve(style))
				return curve;
			std::string names;
			for (const std::string& name : Math::GetEaseStyleNames())
				names += (names.empty() ? "\"" : ", \"") + name + "\"";
			throw ScriptValueError("'" + style + "' isn't an easing style. The styles are " + names);
		}

		// The value a script gave for a property, as the vec4 tweens work in: a number for a number,
		// and a vector or a list of numbers of the property's size for a vector (colors take 4).
		inline glm::vec4 ToTweenValue(const ScriptValue& value, const TweenProperty& property)
		{
			const int size = static_cast<int>(property.Type);
			if (const double* number = std::get_if<double>(&value.Data))
			{
				if (size == 1 && std::isfinite(*number))
					return glm::vec4(static_cast<float>(*number), 0.0f, 0.0f, 0.0f);
			}
			else if (const glm::vec3* vector = std::get_if<glm::vec3>(&value.Data))
			{
				if (size == 3 && std::isfinite(vector->x) && std::isfinite(vector->y) && std::isfinite(vector->z))
					return glm::vec4(*vector, 0.0f);
			}
			else if (const ScriptValueList* list = std::get_if<ScriptValueList>(&value.Data))
			{
				glm::vec4 result(0.0f);
				bool numbers = static_cast<int>(list->size()) == size && size > 1;
				for (size_t i = 0; numbers && i < list->size(); i++)
				{
					const double* item = std::get_if<double>(&(*list)[i].Data);
					numbers = item && std::isfinite(*item);
					if (numbers)
						result[static_cast<int>(i)] = static_cast<float>(*item);
				}
				if (numbers)
					return result;
			}
			static constexpr const char* c_Kinds[] = { "", "a number", "a vector of 2 numbers", "a vector of 3 numbers", "4 numbers (red, green, blue, alpha)" };
			throw ScriptValueError("Tweening '" + property.Name + "' needs " + c_Kinds[size] + ", in ordinary numbers");
		}

		inline ScriptTween StartTween(const ScriptEntity& target, const std::string& propertyName, const ScriptValue& value, double seconds,
			const std::string& ease, double delay, bool relative)
		{
			Entity entity = target.Resolve();
			SceneTweens* tweens = entity.GetScene()->GetTweens();
			if (!tweens)
				throw ScriptValueError("Tweens run while the game is playing");
			const TweenProperty& property = FindTweenProperty(propertyName);
			TweenSettings settings;
			settings.Property = &property;
			settings.Value = ToTweenValue(value, property);
			settings.Relative = relative;
			settings.Duration = RequireTweenSeconds(seconds, "length");
			settings.Delay = RequireTweenSeconds(delay, "delay");
			settings.Ease = RequireEaseCurve(ease);
			uint64_t id = 0;
			try
			{
				id = tweens->Start(target.ID, settings);
			}
			catch (const std::length_error& error)
			{
				throw ScriptValueError(error.what());
			}
			return ScriptTween { target.SceneID, id, target, property.Name };
		}

		// --- Tags --------------------------------------------------------------

		inline bool AddTag(const ScriptEntity& entity, const std::string& tag)
		{
			try
			{
				return EntityTags::AddTag(entity.Resolve().GetComponent<TagComponent>(), tag);
			}
			catch (const std::invalid_argument& error)
			{
				throw ScriptValueError(error.what());
			}
		}

		// --- Camera shake ------------------------------------------------------

		inline void ShakeCamera(double strength, double seconds)
		{
			// The same words as every other refused NaN or infinity (B-19).
			if (!std::isfinite(strength) || !std::isfinite(seconds))
				throw ScriptValueError("shake_camera needs ordinary numbers, not NaN or infinity");
			if (strength < 0.0 || strength > CameraShake::MaxStrength)
				throw ScriptValueError("A camera shake's strength is a number from 0 to 10");
			if (seconds < 0.0 || seconds > CameraShake::MaxSeconds)
				throw ScriptValueError("A camera shake lasts from 0 to 10 seconds");
			Scene& scene = RequireContextScene();
			if (!scene.IsRunning())
				throw ScriptValueError("The camera shakes while the game is playing");
			scene.GetCameraShake().Start(static_cast<float>(strength), static_cast<float>(seconds));
		}

		// --- Animation ---------------------------------------------------------

		// The skin of the Animator's mesh, made ready for a script to play it now (before the scene's
		// next update would start it).
		inline const MeshSkin& RequireSkin(const AnimatorRef& r)
		{
			AnimatorComponent& animator = r.Get();
			Entity entity = r.GetEntity();
			const MeshRendererComponent* meshRenderer = entity.TryGetComponent<MeshRendererComponent>();
			const Ref<Mesh> mesh = meshRenderer ? meshRenderer->RuntimeMesh : nullptr;
			if (!mesh || !mesh->GetSkin())
				throw ScriptValueError("'" + entity.GetName() + "' has an Animator, but " +
					(meshRenderer ? std::string("its mesh has no skeleton to animate") : std::string("no MeshRenderer with a skinned model")));
			// Before the scene's first update of this Animator (just added, or a new mesh): start it as that
			// update would, so Play On Start still plays.
			if (animator.RuntimeMesh != mesh)
				entity.GetScene()->StartAnimator(entity, animator, mesh);
			return *mesh->GetSkin();
		}

		inline std::string RequireTileSetPath(const std::string& path)
		{
			if (!path.empty() && AssetManager::GetAssetType(path) != AssetType::TileSet)
				throw ScriptValueError("A TileMap's tileset is a .btileset file, not '" + path + "'");
			return path;
		}

		inline std::vector<ScriptPosition> ToPositions(const std::vector<int>& values)
		{
			std::vector<ScriptPosition> positions;
			positions.reserve(values.size());
			for (int value : values)
				positions.push_back(ScriptPosition { value });
			return positions;
		}

		inline int RequireTile(int tile)
		{
			if (tile < 0 || tile >= TileSet::MaxTiles)
				throw ScriptValueError("A tile is a number from " + ShowPositions(static_cast<size_t>(TileSet::MaxTiles)) + ", not " + ShowPosition(tile));
			return tile;
		}

		// A color as an 8-bit pixel: each channel from 0 to 1, rounded to the nearest of 256 steps.
		inline glm::u8vec4 ToPixel(const ColorValue& color)
		{
			const glm::vec4 clamped = glm::clamp(color.Value, glm::vec4(0.0f), glm::vec4(1.0f));
			return glm::u8vec4(glm::round(clamped * 255.0f));
		}

		inline void RequirePixel(const RuntimeTexture& texture, int x, int y)
		{
			if (x < 0 || y < 0 || x >= static_cast<int>(texture.GetWidth()) || y >= static_cast<int>(texture.GetHeight()))
				throw ScriptValueError("(" + std::to_string(x) + ", " + std::to_string(y) + ") is outside the texture '" + texture.GetName()
					+ "', whose pixels go from (0, 0) to (" + std::to_string(texture.GetWidth() - 1) + ", "
					+ std::to_string(texture.GetHeight() - 1) + ")");
		}

		inline std::string RequireTexturePath(const std::string& path, const char* what)
		{
			if (!path.empty() && AssetManager::GetAssetType(path) != AssetType::Texture)
				throw ScriptValueError(std::string(what) + " is an image (.png, .jpg, ...), not '" + path + "'");
			return path;
		}

		// Whole pixels on x and y, each from 'minimum' to 'maximum'.
		inline glm::ivec2 RequirePixelPair(const glm::vec3& v, int minimum, int maximum, const char* what)
		{
			RequireFiniteNumbers(v, what);
			if (v.x != std::floor(v.x) || v.y != std::floor(v.y) || v.x < minimum || v.y < minimum || v.x > maximum || v.y > maximum)
				throw ScriptValueError(std::string(what) + " is whole pixels from " + std::to_string(minimum) + " to " + std::to_string(maximum) + " on x and y");
			return glm::ivec2(static_cast<int>(v.x), static_cast<int>(v.y));
		}

		inline void RequireCell(int x, int y)
		{
			if (!TileCells::IsInRange({ x, y }))
				throw ScriptValueError("Cells run from -1,000,000 to 1,000,000 on x and y, not (" + std::to_string(x) + ", " + std::to_string(y) + ")");
		}

		inline std::string ListNames(const std::vector<std::string>& names)
		{
			std::string text;
			for (size_t i = 0; i < names.size() && i < 12; i++)
				text += (i ? ", " : "") + names[i];
			if (names.size() > 12)
				text += " and " + std::to_string(names.size() - 12) + " more";
			return text.empty() ? "none" : text;
		}

		// The custom shader's setting names, in the file's order (none without a shader). The helpers below
		// serve everything that holds a custom shader (materials, and components of other kinds); 'owner'
		// names it in messages ("Material 'Rock'").
		inline std::vector<std::string> ShaderParameterNames(const ShaderParameters& parameters)
		{
			std::vector<std::string> names;
			if (const Ref<CustomShader>& shader = parameters.GetShader())
			{
				for (const ShaderSetting& setting : shader->GetDescription().Settings)
					names.push_back(setting.Name);
			}
			return names;
		}

		// A setting of the custom shader, or a ScriptValueError naming the ones it has.
		inline const ShaderSetting& RequireShaderSetting(const ShaderParameters& parameters, const std::string& owner, const std::string& name)
		{
			const Ref<CustomShader>& shader = parameters.GetShader();
			if (!shader)
				throw ScriptValueError(owner + " has no shader: set its shader to a .bshader first");
			if (const ShaderSetting* setting = shader->GetDescription().FindSetting(name))
				return *setting;
			throw ScriptValueError("The shader '" + shader->GetPath() + "' has no parameter '" + name + "'; it has: " + ListNames(ShaderParameterNames(parameters)));
		}

		// Sets the custom shader by its asset path ("" for none), refusing a file that isn't a .bshader in
		// the project or is a shader of another kind.
		inline void SetShaderPath(ShaderParameters& parameters, const std::string& path)
		{
			if (path.empty())
			{
				parameters.ShaderPath.clear();
				parameters.SetShader(nullptr);
				return;
			}
			if (AssetManager::GetAssetType(path) != AssetType::Shader || !AssetManager::Exists(path))
				throw ScriptValueError("'" + path + "' isn't a custom shader in the project (a .bshader file)");
			Ref<CustomShader> shader = AssetManager::GetShader(path);
			if (shader && shader->GetDescription().IsValid() && shader->GetKind() != parameters.GetKind())
				throw ScriptValueError("'" + path + "' is a " + GetCustomShaderKindName(shader->GetKind()) + " shader: this takes a "
					+ GetCustomShaderKindName(parameters.GetKind()) + " shader");
			parameters.ShaderPath = path;
			parameters.SetShader(std::move(shader));
		}

		// Sets a custom shader's setting: true or false for a bool, a number for a float or int (a whole
		// one), a vector or a list of numbers for a vecN (Vec2 and Vec4 come as lists), a texture's path for
		// a sampler2D ("" for none).
		inline void SetShaderParameter(ShaderParameters& parameters, const std::string& owner, const std::string& name, const ScriptValue& value)
		{
			const ShaderSetting& setting = RequireShaderSetting(parameters, owner, name);
			if (setting.Type == ShaderSettingType::Texture)
			{
				const std::string* path = std::get_if<std::string>(&value.Data);
				if (!path)
					throw ScriptValueError("The shader parameter '" + name + "' is a texture: give its path, or \"\" for none");
				if (path->empty())
				{
					parameters.ClearTexture(name);
					return;
				}
				Ref<Texture2D> texture = AssetManager::GetMaterialTexture(*path, ShaderParameterFiles::GetTextureUse(parameters, name));
				if (!texture)
					throw ScriptValueError("Texture '" + *path + "' could not be loaded");
				parameters.SetTexture(name, *path, std::move(texture));
				return;
			}

			const uint32_t components = setting.GetComponentCount();
			glm::vec4 result(0.0f);
			bool good = false;
			if (setting.Type == ShaderSettingType::Bool)
			{
				if (const bool* on = std::get_if<bool>(&value.Data))
				{
					result.x = *on ? 1.0f : 0.0f;
					good = true;
				}
			}
			else if (components == 1)
			{
				if (const double* number = std::get_if<double>(&value.Data))
				{
					result.x = static_cast<float>(*number);
					good = std::isfinite(result.x) && (setting.Type != ShaderSettingType::Int || std::floor(*number) == *number);
				}
			}
			else if (const glm::vec3* vector = std::get_if<glm::vec3>(&value.Data))
			{
				// Script vectors are 3D: a vec2 takes x and y.
				result = glm::vec4(*vector, 0.0f);
				good = components <= 3;
			}
			else if (const ScriptValueList* list = std::get_if<ScriptValueList>(&value.Data); list && list->size() == components)
			{
				good = true;
				for (size_t i = 0; i < components && good; i++)
				{
					const double* number = std::get_if<double>(&(*list)[i].Data);
					good = number != nullptr;
					if (good)
						result[static_cast<glm::length_t>(i)] = static_cast<float>(*number);
				}
			}
			good = good && std::isfinite(result.x) && std::isfinite(result.y) && std::isfinite(result.z) && std::isfinite(result.w);
			if (!good)
			{
				const char* expected = setting.Type == ShaderSettingType::Bool ? "true or false"
					: setting.Type == ShaderSettingType::Int ? "a whole number"
					: setting.Type == ShaderSettingType::Float ? "a number"
					: setting.Type == ShaderSettingType::Vec2 ? "a Vec2 (or a vector, or a list of 2 numbers)"
					: setting.Type == ShaderSettingType::Vec3 ? "a vector, or a list of 3 numbers"
					: "a Vec4 or Color, or a list of 4 numbers";
				throw ScriptValueError("The shader parameter '" + name + "' takes " + expected);
			}
			parameters.SetValue(name, result);
		}

		// What a custom shader's setting reads now: the value set, else the shader's default.
		inline ScriptValue GetShaderParameter(const ShaderParameters& parameters, const std::string& owner, const std::string& name)
		{
			const ShaderSetting& setting = RequireShaderSetting(parameters, owner, name);
			if (setting.Type == ShaderSettingType::Texture)
			{
				const auto& textures = parameters.GetTextures();
				const auto found = textures.find(name);
				return found != textures.end() ? found->second.Path : std::string();
			}
			const glm::vec4 value = parameters.GetValue(name).value_or(setting.Default);
			switch (setting.Type)
			{
				case ShaderSettingType::Bool:	return value.x != 0.0f;
				case ShaderSettingType::Float:
				case ShaderSettingType::Int:	return static_cast<double>(value.x);
				case ShaderSettingType::Vec3:	return glm::vec3(value);
				case ShaderSettingType::Vec2:	return ScriptValueList { double(value.x), double(value.y) };
				default:						return ScriptValueList { double(value.x), double(value.y), double(value.z), double(value.w) };
			}
		}

		// A MeshRenderer's mesh, loaded if need be. Built-in shapes come from the renderer, so without one
		// (a dedicated server, CPU-only tests) there is none, and no missing-file error for it either.
		inline Ref<Mesh> LoadMesh(const MeshRendererComponent& c)
		{
			if (c.RuntimeMesh && c.LoadedMeshPath == c.MeshPath)
				return c.RuntimeMesh;
			if (AssetManager::IsBuiltinPath(c.MeshPath) && !Renderer::IsInitialized())
				return nullptr;
			return AssetManager::GetMesh(c.MeshPath);
		}

		// The names of a MeshRenderer's own mesh materials that its parts use, each once, in the mesh's order.
		inline std::vector<std::string> MeshMaterialNames(const MeshRendererRef& r)
		{
			std::vector<std::string> names;
			if (const Ref<Mesh> mesh = LoadMesh(r.Get()))
			{
				for (const Ref<Material>& material : mesh->GetUsedMaterials())
				{
					if (std::find(names.begin(), names.end(), material->GetName()) == names.end())
						names.push_back(material->GetName());
				}
			}
			return names;
		}

		// The mesh material named 'name', or a ScriptValueError naming the ones there are.
		inline Ref<Material> RequireMeshMaterial(const MeshRendererRef& r, const std::string& name)
		{
			if (const Ref<Mesh> mesh = LoadMesh(r.Get()))
			{
				for (const Ref<Material>& material : mesh->GetUsedMaterials())
				{
					if (material->GetName() == name)
						return material;
				}
			}
			throw ScriptValueError("The mesh of '" + r.GetEntity().GetName() + "' has no material '" + name + "'; it has: " + ListNames(MeshMaterialNames(r)));
		}

		// The piece names of a MeshRenderer's mesh, for hide_part.
		inline std::vector<std::string> MeshPartNames(const MeshRendererRef& r)
		{
			if (const Ref<Mesh> mesh = AssetManager::GetMesh(r.Get().MeshPath))
				return mesh->GetPartNames();
			return {};
		}

		// 'name' if the mesh has that piece, or a ScriptValueError naming the ones it has.
		inline void RequireMeshPart(const MeshRendererRef& r, const std::string& name)
		{
			const std::vector<std::string> parts = MeshPartNames(r);
			if (std::find(parts.begin(), parts.end(), name) == parts.end())
				throw ScriptValueError("The mesh of '" + r.GetEntity().GetName() + "' has no piece '" + name + "'; it has: " + ListNames(parts));
		}

		// The bones of the skinned model an entity's parent draws (empty without one).
		inline std::vector<std::string> ParentBones(Entity entity)
		{
			std::vector<std::string> names;
			Entity parent = entity.GetParent();
			const MeshRendererComponent* meshRenderer = parent ? parent.TryGetComponent<MeshRendererComponent>() : nullptr;
			if (meshRenderer && meshRenderer->RuntimeMesh && meshRenderer->RuntimeMesh->GetSkin())
			{
				for (const Joint& joint : meshRenderer->RuntimeMesh->GetSkin()->Rig->GetJoints())
					names.push_back(joint.Name);
			}
			return names;
		}

		inline std::vector<std::string> AnimatorClips(const AnimatorRef& r)
		{
			std::vector<std::string> names;
			const MeshRendererComponent* meshRenderer = r.GetEntity().TryGetComponent<MeshRendererComponent>();
			AnimatorComponent& animator = r.Get();
			if (meshRenderer && meshRenderer->RuntimeMesh && meshRenderer->RuntimeMesh->GetSkin())
			{
				for (const Ref<AnimationClip>& clip : AnimatorSystem::GetClips(animator, *meshRenderer->RuntimeMesh->GetSkin()))
					names.push_back(clip->GetName());
			}
			return names;
		}

		inline std::vector<std::string> AnimatorBones(const AnimatorRef& r)
		{
			std::vector<std::string> names;
			const MeshRendererComponent* meshRenderer = r.GetEntity().TryGetComponent<MeshRendererComponent>();
			r.Get();
			if (meshRenderer && meshRenderer->RuntimeMesh && meshRenderer->RuntimeMesh->GetSkin())
			{
				for (const Joint& joint : meshRenderer->RuntimeMesh->GetSkin()->Rig->GetJoints())
					names.push_back(joint.Name);
			}
			return names;
		}

		// A terrain of a tileset by name ("" = -1, for erasing when 'allowNone').
		inline int RequireTerrain(const TileSet& tileSet, const std::string& name, bool allowNone)
		{
			if (name.empty() && allowNone)
				return -1;
			const int terrain = tileSet.FindTerrain(name);
			if (terrain < 0)
			{
				std::vector<std::string> names;
				for (const TileTerrain& existing : tileSet.GetTerrains())
					names.push_back(existing.Name);
				throw ScriptValueError("The tileset has no terrain '" + name + "'" + (names.empty() ? std::string(": it has none") : "; it has: " + ListNames(names)));
			}
			return terrain;
		}

		// The map's tileset, loaded now if its path changed; a map without one can't paint terrains.
		inline const TileSet& RequireMapTileSet(const TileMapRef& r)
		{
			TileMapComponent& map = r.Get();
			TileMapSystem::RefreshTileSet(map);
			if (!map.RuntimeTileSet)
				throw ScriptValueError("'" + r.GetEntity().GetName() + "' has no tileset, so it has no terrains (set its TileMap's tileset)");
			return *map.RuntimeTileSet;
		}

		inline size_t PaintMapTerrain(const TileMapRef& r, glm::ivec2 a, glm::ivec2 b, const std::string& terrain)
		{
			RequireCell(a.x, a.y);
			RequireCell(b.x, b.y);
			if (TileMapSystem::FillCount(a, b) > TileMapSystem::MaxFillCells)
				throw ScriptValueError("fill_terrain covers at most 1,000,000 cells at a time");
			const TileSet& tileSet = RequireMapTileSet(r);
			const int index = RequireTerrain(tileSet, terrain, true);
			if (index >= 0 && TileMapSystem::PickTerrainTile(tileSet, index, 0, { 0, 0 }) < 0)
				throw ScriptValueError("The terrain '" + terrain + "' has no tiles yet (mark some in its tileset)");
			std::vector<glm::ivec2> cells;
			const glm::ivec2 min = glm::min(a, b), max = glm::max(a, b);
			cells.reserve(static_cast<size_t>(TileMapSystem::FillCount(a, b)));
			for (int y = min.y; y <= max.y; y++)
			{
				for (int x = min.x; x <= max.x; x++)
					cells.emplace_back(x, y);
			}
			return TileMapSystem::PaintTerrain(r.Get().Cells, tileSet, cells, index);
		}

		inline std::string RequireTimelinePath(const std::string& path)
		{
			if (!path.empty() && AssetManager::GetAssetType(path) != AssetType::Timeline)
				throw ScriptValueError("A Timeline plays a .btimeline file, not '" + path + "'");
			return path;
		}

		// The component's timeline, loaded now if its path changed since the last frame (a script may set
		// the timeline and play it at once), or null.
		inline const Timeline* LoadedTimeline(TimelineComponent& timeline)
		{
			TimelineSystem::Refresh(timeline);
			return timeline.RuntimeTimeline.get();
		}

		inline void TimelinePlay(const TimelineRef& r)
		{
			TimelineComponent& timeline = r.Get();
			if (!RequireContextScene().IsRunning())
				throw ScriptValueError("Timelines play while the game is playing");
			if (!LoadedTimeline(timeline))
				throw ScriptValueError("'" + r.GetEntity().GetName() + "' has no timeline to play" + (timeline.TimelinePath.empty() ? "" : ": '" + timeline.TimelinePath + "' couldn't be loaded"));
			// Played before the game's first update: that update doesn't play it again from the start.
			timeline.RuntimeStarted = true;
			TimelineSystem::Play(timeline);
		}

		inline void TimelineSeek(const TimelineRef& r, float seconds)
		{
			TimelineComponent& timeline = r.Get();
			if (!std::isfinite(seconds))
				throw ScriptValueError("Timeline.time needs ordinary numbers, not NaN or infinity");
			const Timeline* loaded = LoadedTimeline(timeline);
			const float length = loaded ? loaded->GetLength() : 0.0f;
			if (seconds < 0.0f || seconds > length)
				throw ScriptValueError(fmt::format("'{}''s timeline is {} seconds long; time can't be {}", r.GetEntity().GetName(), length, seconds));
			TimelineSystem::Seek(timeline, seconds);
		}

		inline std::string RequireSpriteFramesPath(const std::string& path)
		{
			if (!path.empty() && AssetManager::GetAssetType(path) != AssetType::SpriteFrames)
				throw ScriptValueError("A SpriteAnimator's frames are a .bspriteframes file, not '" + path + "'");
			return path;
		}

		// The animator's set, loaded now if its path changed since the last frame (a script may set
		// frames and play at once).
		inline const SpriteFrames* SpriteAnimatorFrames(SpriteAnimatorComponent& animator)
		{
			if (animator.LoadedFramesPath != animator.FramesPath)
			{
				animator.RuntimeFrames = animator.FramesPath.empty() ? nullptr : AssetManager::GetSpriteFrames(animator.FramesPath);
				animator.LoadedFramesPath = animator.FramesPath;
				animator.RuntimeStarted = false;
				animator.RuntimeClip = -1;
			}
			return animator.RuntimeFrames.get();
		}

		inline std::vector<std::string> SpriteAnimatorClips(const SpriteAnimatorRef& r)
		{
			std::vector<std::string> names;
			if (const SpriteFrames* frames = SpriteAnimatorFrames(r.Get()))
			{
				for (const SpriteClip& clip : frames->GetClips())
					names.push_back(clip.Name);
			}
			return names;
		}

		// The clip shown, or null.
		inline const SpriteClip* SpriteAnimatorClip(const SpriteAnimatorComponent& animator)
		{
			if (!animator.RuntimeFrames || animator.RuntimeClip < 0 || static_cast<size_t>(animator.RuntimeClip) >= animator.RuntimeFrames->GetClips().size())
				return nullptr;
			return &animator.RuntimeFrames->GetClips()[animator.RuntimeClip];
		}

		// Shared by RigidBody2D.drop_through and ForgeScript's 'drop (entity) through platforms'; 'label' names
		// the seconds in the range message.
		inline void RigidBody2DDropThrough(const RigidBody2DRef& r, float seconds, const char* label)
		{
			RangeValue(label, seconds, 0.0f, 1000000.0f, "0 to 1000000");
			Entity e = r.GetEntity();
			r.Get();
			if (GetPhysics2D(e))
				GetPhysics2D(e)->DropThrough(e, seconds);
		}

		// Shared by SpriteAnimator's pause and resume and ForgeScript's animation phrases.
		inline void SpriteAnimatorPause(const SpriteAnimatorRef& r)
		{
			r.Get().RuntimeState.Playing = false;
		}

		inline void SpriteAnimatorResume(const SpriteAnimatorRef& r)
		{
			SpriteAnimatorComponent& animator = r.Get();
			const SpriteClip* clip = SpriteAnimatorClip(animator);
			if (clip && !clip->Frames.empty() && !animator.RuntimeState.Ended && RequireContextScene().IsRunning())
				animator.RuntimeState.Playing = true;
		}

		inline void SpriteAnimatorPlay(const SpriteAnimatorRef& r, const std::string& name)
		{
			if (!RequireContextScene().IsRunning())
				throw ScriptValueError("Sprite animations play while the game is playing");
			SpriteAnimatorComponent& animator = r.Get();
			const SpriteFrames* frames = SpriteAnimatorFrames(animator);
			if (!frames)
				throw ScriptValueError("'" + r.GetEntity().GetName() + "' has no sprite frames to play (set its SpriteAnimator's frames)");
			const int index = frames->FindClip(name);
			if (index < 0)
				throw ScriptValueError("'" + r.GetEntity().GetName() + "' has no sprite animation '" + name + "'; it has: " + ListNames(SpriteAnimatorClips(r)));
			const SpriteClip& clip = frames->GetClips()[index];
			if (animator.RuntimeStarted && animator.RuntimeClip == index && !animator.RuntimeState.Ended)
			{
				animator.RuntimeState.Playing = !clip.Frames.empty();
				return;
			}
			animator.RuntimeClip = index;
			animator.RuntimeClipName = clip.Name;
			animator.RuntimeFramesVersion = frames->GetVersion();
			animator.RuntimeStarted = true;
			SpriteAnimation::Start(clip, animator.RuntimeState, animator.Speed < 0.0f ? -1 : 0, animator.Speed);
		}

		inline void SpriteAnimatorSetFrame(const SpriteAnimatorRef& r, int frame)
		{
			if (!RequireContextScene().IsRunning())
				throw ScriptValueError("A sprite animation's frame is set while the game is playing (start_frame is the one it starts on)");
			SpriteAnimatorComponent& animator = r.Get();
			const SpriteClip* clip = SpriteAnimatorClip(animator);
			if (!clip || clip->Frames.empty())
				throw ScriptValueError("'" + r.GetEntity().GetName() + "' shows no sprite animation, so it has no frames");
			if (frame < 0 || static_cast<size_t>(frame) >= clip->Frames.size())
				throw ScriptValueError("'" + clip->Name + "' has frames " + ShowPositions(clip->Frames.size()) + ", not " + ShowPosition(frame));
			animator.RuntimeState.Frame = frame;
			animator.RuntimeState.FrameTime = animator.Speed < 0.0f ? clip->GetFrameSeconds(frame) : 0.0f;
			animator.RuntimeState.Ended = false;
			animator.RuntimeState.Shown = false;	// Its event is sent as it shows
		}

		// A clip's frame events as [frame, name] pairs in frame order; "" means the clip on show.
		inline ScriptValue SpriteAnimatorEvents(const SpriteAnimatorRef& r, const std::string& name)
		{
			SpriteAnimatorComponent& animator = r.Get();
			const SpriteClip* clip = SpriteAnimatorClip(animator);
			if (!name.empty())
			{
				const SpriteFrames* frames = SpriteAnimatorFrames(animator);
				const int index = frames ? frames->FindClip(name) : -1;
				if (index < 0)
					throw ScriptValueError("'" + r.GetEntity().GetName() + "' has no sprite animation '" + name + "'; it has: " + ListNames(SpriteAnimatorClips(r)));
				clip = &frames->GetClips()[static_cast<size_t>(index)];
			}
			ScriptValueList events;
			if (clip)
			{
				for (size_t frame = 0; frame < clip->Frames.size(); frame++)
				{
					if (!clip->Frames[frame].Event.empty())
						events.push_back(ScriptValueList { PositionToNumber(static_cast<int>(frame), GetScriptPositionBase()), clip->Frames[frame].Event });
				}
			}
			return ScriptValue(std::move(events));
		}

		inline std::vector<std::string> AnimatorLayerNames(const AnimatorRef& r)
		{
			std::vector<std::string> names;
			for (const AnimationLayer& layer : r.Get().Layers)
				names.push_back(layer.Name);
			return names;
		}

		inline AnimationLayer& RequireLayer(const AnimatorRef& r, const std::string& name)
		{
			AnimationLayer* layer = r.Get().FindLayer(name);
			if (!layer)
				throw ScriptValueError("'" + r.GetEntity().GetName() + "' has no animation layer '" + name + "'; its layers are: " + ListNames(AnimatorLayerNames(r)));
			return *layer;
		}

		inline std::vector<std::string> AnimatorIKNames(const AnimatorRef& r)
		{
			std::vector<std::string> names;
			for (const IKChain& chain : r.Get().IK)
				names.push_back(chain.Name);
			return names;
		}

		inline IKChain& RequireIK(const AnimatorRef& r, const std::string& name)
		{
			IKChain* chain = r.Get().FindIK(name);
			if (!chain)
				throw ScriptValueError("'" + r.GetEntity().GetName() + "' has no IK chain '" + name + "'; its chains are: " + ListNames(AnimatorIKNames(r)));
			return *chain;
		}

		// A ragdoll set up for its entity's skeleton; returns how many parts it has.
		inline double RagdollCreateFromSkeleton(const RagdollRef& r)
		{
			Entity entity = r.GetEntity();
			RagdollComponent& ragdoll = r.Get();
			MeshRendererComponent* renderer = entity.TryGetComponent<MeshRendererComponent>();
			// A model given this frame loads now, so a script can set the mesh and make the ragdoll in one go.
			if (renderer && renderer->LoadedMeshPath != renderer->MeshPath && Renderer::IsInitialized())
			{
				renderer->RuntimeMesh = AssetManager::GetMesh(renderer->MeshPath);
				renderer->LoadedMeshPath = renderer->MeshPath;
			}
			const MeshSkin* skin = renderer && renderer->RuntimeMesh ? renderer->RuntimeMesh->GetSkin() : nullptr;
			if (!skin)
				throw ScriptValueError("'" + entity.GetName() + "' has no skinned mesh: a Ragdoll moves a rigged model's skeleton");
			ragdoll.Bones = Ragdoll::CreateFromSkeleton(*skin->Rig, renderer->RuntimeMesh.get());
			return static_cast<double>(ragdoll.Bones.size());
		}

		// Pushes a ragdoll (newton-seconds): one part by its bone's name, or the whole body. Given as it's
		// turned on, the push waits for its bodies.
		inline void RagdollAddImpulse(const RagdollRef& r, const glm::vec3& impulse, const std::string& bone)
		{
			RagdollComponent& ragdoll = r.Get();
			if (!std::isfinite(impulse.x) || !std::isfinite(impulse.y) || !std::isfinite(impulse.z))
				throw ScriptValueError("A ragdoll's impulse must be finite numbers");
			if (!ragdoll.Active)
				throw ScriptValueError("'" + r.GetEntity().GetName() + "' isn't a ragdoll now: set active first");
			int part = -1;
			if (!bone.empty())
			{
				for (size_t i = 0; i < ragdoll.Bones.size() && part < 0; i++)
				{
					if (ragdoll.Bones[i].Bone == bone)
						part = static_cast<int>(i);
				}
				if (part < 0)
				{
					std::vector<std::string> names;
					for (const RagdollBone& each : ragdoll.Bones)
						names.push_back(each.Bone);
					throw ScriptValueError("'" + r.GetEntity().GetName() + "' has no ragdoll part on bone '" + bone + "'; its parts are: " + ListNames(names));
				}
			}
			Entity entity = r.GetEntity();
			if (ragdoll.RuntimeRagdoll && GetPhysics(entity))
				GetPhysics(entity)->AddRagdollImpulse(entity, part, impulse);
			else
				ragdoll.RuntimeImpulses.push_back({ part, impulse });
		}

		// Which way a two-bone chain's knee or elbow bends without a pole, by the name scenes save it under.
		inline void AnimatorSetIKBend(const AnimatorRef& r, const std::string& name, const std::string& bend)
		{
			const std::optional<IKBend> parsed = IKBendFromString(bend);
			if (!parsed)
				throw ScriptValueError("An IK chain's bend is \"AsAnimated\", \"Forward\" or \"Backward\", not '" + bend + "'");
			RequireIK(r, name).Bend = *parsed;
		}

		// An IK chain's target: an entity (in the same scene), a point in the world, or nothing (the
		// point it had stays).
		inline void AnimatorSetIKTarget(const AnimatorRef& r, const std::string& name, const ScriptValue& target)
		{
			IKChain& chain = RequireIK(r, name);
			if (target.IsNothing())
			{
				chain.Target = 0;
				return;
			}
			if (const ScriptEntity* entity = std::get_if<ScriptEntity>(&target.Data))
			{
				Entity resolved = entity->Resolve();
				if (resolved.GetScene() != r.GetEntity().GetScene())
					throw ScriptValueError("An IK chain's target must be in the same scene as its Animator");
				chain.Target = resolved.GetUUID();
				return;
			}
			if (const glm::vec3* point = std::get_if<glm::vec3>(&target.Data))
			{
				if (!std::isfinite(point->x) || !std::isfinite(point->y) || !std::isfinite(point->z))
					throw ScriptValueError("An IK chain's target point must be finite");
				chain.Target = 0;
				chain.TargetPosition = *point;
				return;
			}
			throw ScriptValueError("An IK chain's target is an entity, a Vec3 point in the world, or nothing");
		}

		inline ScriptValue AnimatorIKTarget(const AnimatorRef& r, const std::string& name)
		{
			const IKChain& chain = RequireIK(r, name);
			if (Entity target = chain.Target ? r.GetEntity().GetScene()->TryGetEntityByUUID(chain.Target) : Entity())
				return ScriptEntity(target);
			return chain.TargetPosition;
		}

		inline std::vector<std::string> AnimatorBlendSpaceNames(const AnimatorRef& r)
		{
			std::vector<std::string> names;
			for (const BlendSpace& space : r.Get().BlendSpaces)
				names.push_back(space.Name);
			return names;
		}

		inline std::vector<std::string> AnimatorParameterNames(const AnimatorRef& r)
		{
			std::vector<std::string> names;
			for (const AnimatorParameter& parameter : r.Get().Parameters)
				names.push_back(parameter.Name);
			return names;
		}

		inline size_t RequireParameter(const AnimatorRef& r, const std::string& name)
		{
			AnimatorComponent& animator = r.Get();
			const int index = animator.FindParameter(name);
			if (index < 0)
				throw ScriptValueError("'" + r.GetEntity().GetName() + "' has no animation parameter '" + name + "'; its parameters are: "
					+ ListNames(AnimatorParameterNames(r)));
			if (animator.RuntimeParameters.size() != animator.Parameters.size())
				AnimatorSystem::ResetParameters(animator);
			return static_cast<size_t>(index);
		}

		inline float AnimatorGetParameter(const AnimatorRef& r, const std::string& name)
		{
			return r.Get().RuntimeParameters[RequireParameter(r, name)];
		}

		inline void AnimatorSetParameter(const AnimatorRef& r, const std::string& name, double value)
		{
			if (!std::isfinite(value))
				throw ScriptValueError("Animator.set_parameter needs ordinary numbers, not NaN or infinity");
			const size_t index = RequireParameter(r, name);
			AnimatorComponent& animator = r.Get();
			switch (animator.Parameters[index].Type)
			{
				case AnimatorParameterType::Number:
					animator.RuntimeParameters[index] = static_cast<float>(value);
					break;
				case AnimatorParameterType::Flag:
					animator.RuntimeParameters[index] = value != 0.0 ? 1.0f : 0.0f;
					break;
				case AnimatorParameterType::Trigger:
					throw ScriptValueError("'" + name + "' is a trigger: set it with trigger(\"" + name + "\")");
			}
		}

		inline void AnimatorSetFlag(const AnimatorRef& r, const std::string& name, bool value)
		{
			const size_t index = RequireParameter(r, name);
			AnimatorComponent& animator = r.Get();
			if (animator.Parameters[index].Type != AnimatorParameterType::Flag)
				throw ScriptValueError("'" + name + "' isn't a flag: " + (animator.Parameters[index].Type == AnimatorParameterType::Trigger
					? "set it with trigger(\"" + name + "\")" : "set it with set_parameter"));
			animator.RuntimeParameters[index] = value ? 1.0f : 0.0f;
		}

		inline void AnimatorSetTrigger(const AnimatorRef& r, const std::string& name, bool set)
		{
			const size_t index = RequireParameter(r, name);
			AnimatorComponent& animator = r.Get();
			if (animator.Parameters[index].Type != AnimatorParameterType::Trigger)
				throw ScriptValueError("'" + name + "' isn't a trigger: set it with " + (animator.Parameters[index].Type == AnimatorParameterType::Flag
					? "set_flag" : "set_parameter"));
			animator.RuntimeParameters[index] = set ? 1.0f : 0.0f;
		}

		inline std::vector<std::string> AnimatorStateNames(const AnimatorRef& r)
		{
			std::vector<std::string> names;
			for (const AnimationState& state : r.Get().States)
				names.push_back(state.Name);
			return names;
		}

		inline std::string AnimatorState(const AnimatorRef& r)
		{
			const AnimatorComponent& animator = r.Get();
			return animator.RuntimeState >= 0 && static_cast<size_t>(animator.RuntimeState) < animator.States.size()
				? animator.States[static_cast<size_t>(animator.RuntimeState)].Name : std::string();
		}

		inline void AnimatorPlay(const AnimatorRef& r, const std::string& name, double fade, const std::string& layerName = std::string())
		{
			if (!std::isfinite(fade))
				throw ScriptValueError("Animator.play needs ordinary numbers, not NaN or infinity");
			if (fade < 0.0 || fade > AnimationPlayer::MaxFadeSeconds)
				throw ScriptValueError("An animation's fade is from 0 to 10 seconds");
			if (!RequireContextScene().IsRunning())
				throw ScriptValueError("Animations play while the game is playing");
			const MeshSkin& skin = RequireSkin(r);
			AnimatorComponent& animator = r.Get();
			// A state's name moves the state machine there (the state it's in: nothing changes).
			if (layerName.empty() && AnimatorSystem::PlayNamed(animator, skin, name, static_cast<float>(fade)))
				return;
			const AnimationMotion motion = AnimatorSystem::FindMotion(animator, skin, name);
			if (!motion)
			{
				std::vector<std::string> names = AnimatorClips(r);
				for (const std::string& space : AnimatorBlendSpaceNames(r))
					names.push_back(space);
				for (const std::string& state : AnimatorStateNames(r))
					names.push_back(state);
				throw ScriptValueError("'" + r.GetEntity().GetName() + "' has no animation, blend space or state '" + name + "' (a blend space needs at "
					"least one clip the model has); it has: " + ListNames(names));
			}
			// Only a layer's clip gets here: PlayNamed played any other the model has.
			RequireLayer(r, layerName).Play(motion, static_cast<float>(fade));
			AnimatorSystem::UpdateBlendInputs(animator);
		}

		inline void AnimatorStopLayer(const AnimatorRef& r, const std::string& layerName, double fade)
		{
			if (!std::isfinite(fade))
				throw ScriptValueError("Animator.stop_layer needs ordinary numbers, not NaN or infinity");
			if (fade < 0.0 || fade > AnimationPlayer::MaxFadeSeconds)
				throw ScriptValueError("An animation's fade is from 0 to 10 seconds");
			RequireLayer(r, layerName).Stop(static_cast<float>(fade));
		}

		inline void AnimatorSetLayerWeight(const AnimatorRef& r, const std::string& layerName, double weight)
		{
			if (!std::isfinite(weight) || weight < 0.0 || weight > 1.0)
				throw ScriptValueError("A layer's weight is from 0 to 1");
			RequireLayer(r, layerName).Weight = static_cast<float>(weight);
		}

		// A clip's events as [time, name] pairs in time order; "" means the clip playing (or held).
		inline ScriptValue AnimatorEvents(const AnimatorRef& r, const std::string& name)
		{
			const MeshSkin& skin = RequireSkin(r);
			const AnimationPlayer& player = r.Get().RuntimePlayer;
			Ref<AnimationClip> clip = !name.empty() ? AnimatorSystem::FindClip(r.Get(), skin, name) : player.GetClip() ? player.GetClip() : player.GetEventClip();
			if (!clip && !name.empty())
				throw ScriptValueError("'" + r.GetEntity().GetName() + "' has no animation '" + name + "'; it has: " + ListNames(AnimatorClips(r)));
			ScriptValueList events;
			if (clip)
			{
				for (const AnimationEvent& event : clip->GetEvents())
					events.push_back(ScriptValueList { static_cast<double>(event.Time), event.Name });
			}
			return ScriptValue(std::move(events));
		}

		// A joint's transform in the world this frame.
		inline glm::mat4 BoneTransform(const AnimatorRef& r, const std::string& name)
		{
			const MeshSkin& skin = RequireSkin(r);
			const int32_t joint = skin.Rig->FindJoint(name);
			if (joint < 0)
				throw ScriptValueError("'" + r.GetEntity().GetName() + "' has no bone '" + name + "'; its bones are: " + ListNames(AnimatorBones(r)));
			Entity entity = r.GetEntity();
			const Mesh& mesh = *entity.GetComponent<MeshRendererComponent>().RuntimeMesh;
			// The skeleton is in the model's own space; the skinned parts' transform turns it.
			const glm::mat4 turn = AnimatorSystem::SkinnedPartTransform(mesh);
			// The pose now, as it's drawn: layers, root motion and IK included (a clip a script just set
			// shows at once).
			AnimatorComponent& animator = r.Get();
			std::vector<JointPose> pose;
			std::vector<glm::mat4> model;
			// A ragdoll's pose is physics', as last drawn: scripts run before the ragdolls update in a frame, so
			// the animator's own matrices hold the animation's pose then.
			if (const RagdollComponent* ragdoll = entity.TryGetComponent<RagdollComponent>(); ragdoll && (ragdoll->RuntimeRagdoll || ragdoll->RuntimeBlend > 0.0f)
				&& ragdoll->RuntimeLastModel.size() == skin.Rig->GetJointCount())
				return entity.GetScene()->GetWorldTransform(entity) * turn * ragdoll->RuntimeLastModel[static_cast<size_t>(joint)];
			if (!entity.GetScene()->ComposeAnimatorPose(entity, animator, mesh, *skin.Rig, pose))
				pose = skin.Rig->GetRestPose();
			skin.Rig->ComputeModelMatrices(pose, model);
			return entity.GetScene()->GetWorldTransform(entity) * turn * model[static_cast<size_t>(joint)];
		}

		inline glm::vec3 BonePosition(const AnimatorRef& r, const std::string& name)
		{
			return glm::vec3(BoneTransform(r, name)[3]);
		}

		inline glm::vec3 BoneRotation(const AnimatorRef& r, const std::string& name)
		{
			glm::vec3 translation(0.0f), scale(1.0f);
			glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
			Math::DecomposeTransform(BoneTransform(r, name), translation, rotation, scale);
			return glm::degrees(glm::eulerAngles(rotation));
		}

		// --- Navigation --------------------------------------------------------

		inline const NavMesh& RequireNavMesh()
		{
			Scene& scene = RequireContextScene();
			if (!scene.GetNavMesh())
				throw ScriptValueError("This scene has no navmesh to walk on yet: bake it in Scene Settings > Navigation, or call bake_navigation()");
			return *scene.GetNavMesh();
		}

		inline std::optional<glm::vec3> NearestNavigablePoint(const glm::vec3& point, double search)
		{
			if (!std::isfinite(search))
				throw ScriptValueError("nearest_navigable_point needs ordinary numbers, not NaN or infinity");
			if (search < 0.0 || search > 1000.0)
				throw ScriptValueError("nearest_navigable_point searches from 0 to 1000 meters away");
			return RequireNavMesh().FindNearestPoint(point, static_cast<float>(search));
		}

		// A NavAgent setting from a script: an ordinary number within its range, or a ValueError saying so.
		inline float NavAgentValue(const char* property, float value, float minimum, float maximum, const char* range)
		{
			if (!std::isfinite(value))
				throw ScriptValueError(std::string("NavAgent.") + property + " needs ordinary numbers, not NaN or infinity");
			if (value < minimum || value > maximum)
				throw ScriptValueError(std::string("A NavAgent's ") + property + " is from " + range);
			return value;
		}

		// Sends an agent toward the navmesh spot nearest 'point'; false (and nothing changes) when no
		// agent could stand within reach of it.
		inline bool NavAgentSetDestination(const NavAgentRef& agent, const glm::vec3& point)
		{
			NavAgentComponent& component = agent.Get();
			const std::optional<glm::vec3> spot = RequireNavMesh().FindNearestPoint(point, SceneNavAgents::PlacementDistance);
			if (!spot)
				return false;
			component.RuntimeDestination = *spot;
			component.RuntimeDestinationChanged = true;
			return true;
		}

		inline void NavAgentStop(const NavAgentRef& agent)
		{
			NavAgentComponent& component = agent.Get();
			component.RuntimeDestination.reset();
			component.RuntimeDestinationChanged = true;
		}

		// The whole scene now, or with both corners of an area, its tiles in the background.
		inline void BakeSceneNavigation(const std::optional<glm::vec3>& areaMin, const std::optional<glm::vec3>& areaMax)
		{
			Scene& scene = RequireContextScene();
			std::string error;
			if (areaMin.has_value() != areaMax.has_value())
				throw ScriptValueError("bake_navigation: give both corners of the area (area_min and area_max), or neither to bake the whole scene");
			if (!areaMin)
			{
				if (!scene.BakeNavigation(error))
					throw ScriptValueError("bake_navigation: " + error);
				return;
			}
			AABB area;
			area.Expand(*areaMin);
			area.Expand(*areaMax);
			if (!scene.BakeNavigationArea(area, error))
				throw ScriptValueError("bake_navigation: " + error);
		}

		// --- Physics -----------------------------------------------------------

		inline void AddImpulse(const RigidBodyRef& body, const glm::vec3& impulse)
		{
			Entity entity = body.GetEntity();
			body.Get();
			if (PhysicsWorld* physics = GetPhysics(entity))
				physics->AddImpulse(entity, impulse);
		}

		inline SceneTweens* FindTweens(const ScriptTween& tween)
		{
			Scene* scene = Scene::GetSceneByID(tween.SceneID);
			return scene ? scene->GetTweens() : nullptr;
		}
	}

	template<typename Api>
	void DefineScriptApi(Api& api)
	{
		// --- Input ------------------------------------------------------------
		api.Function("is_key_down", [](const KeyArg& k) { return Input::IsKeyDown(k.Code); }, "True while the key is held", Arg("key"));
		api.Function("is_key_pressed", [](const KeyArg& k) { return Input::IsKeyPressed(k.Code); }, "True on the frame the key went down", Arg("key"));
		api.Function("is_key_released", [](const KeyArg& k) { return Input::IsKeyReleased(k.Code); }, "True on the frame the key went up", Arg("key"));
		api.Function("is_mouse_down", [](const MouseButtonArg& b) { return Input::IsMouseButtonDown(b.Button); }, "", Arg("button", MouseButtonArg { MouseButton::Left }));
		api.Function("is_mouse_pressed", [](const MouseButtonArg& b) { return Input::IsMouseButtonPressed(b.Button); }, "", Arg("button", MouseButtonArg { MouseButton::Left }));
		api.Function("is_mouse_released", [](const MouseButtonArg& b) { return Input::IsMouseButtonReleased(b.Button); }, "", Arg("button", MouseButtonArg { MouseButton::Left }));
		api.Function("mouse_position", []() { return Input::GetMousePosition(); }, "Mouse position in viewport pixels (top-left origin)");
		api.Function("mouse_delta", []() { return Input::GetMouseDelta(); }, "Mouse movement this frame in pixels");
		api.Function("scroll_delta", []() { return Input::GetScrollDelta(); }, "Scroll wheel movement this frame");
		api.Function("viewport_size", []() { return Input::GetViewportSize(); }, "Size of the game viewport in pixels");
		api.Function("action_names", []()
			{
				std::vector<std::string> names;
				for (const auto& [name, bindings] : InputMap::GetActions())
					names.push_back(name);
				return names;
			}, "The project's input actions, sorted by name");
		api.Function("is_action_down", [](const std::string& action) { return InputMap::IsActionDown(Detail::RequireAction(action)); },
			"True while any input bound to the action is held", Arg("action"));
		api.Function("is_action_pressed", [](const std::string& action) { return InputMap::IsActionPressed(Detail::RequireAction(action)); },
			"True on the frame the action started", Arg("action"));
		api.Function("is_action_released", [](const std::string& action) { return InputMap::IsActionReleased(Detail::RequireAction(action)); },
			"True on the frame the action ended", Arg("action"));
		api.Function("action_binding", [](const std::string& action, const std::string& side)
			{
				const std::optional<PlayerControls::Side> parsed = PlayerControls::SideFromString(side);
				if (!parsed)
					throw ScriptValueError("Unknown side '" + side + "'. Sides: keyboard (keys and mouse buttons), gamepad");
				const std::optional<InputBinding> binding = PlayerControls::GetBinding(Detail::RequireAction(action), *parsed);
				return binding ? binding->ToString() : std::string();
			}, "The input bound to the action on that side, as \"Key:Space\", \"Mouse:Left\" or \"Gamepad:A\"; \"\" when it has none",
			Arg("action"), Arg("side", std::string("keyboard")));
		api.Function("binding_label", [](const std::string& binding)
			{
				const std::optional<InputBinding> parsed = InputBinding::Parse(binding);
				if (!parsed)
					throw ScriptValueError("Unknown input '" + binding + "': give it as \"Key:Space\", \"Mouse:Left\" or \"Gamepad:A\"");
				return PlayerControls::GetLabel(*parsed);
			}, "A name to show players for an input: \"Key:LeftShift\" is \"Left Shift\", \"Gamepad:A\" is \"Gamepad A\"", Arg("binding"));
		api.Function("rebind_action", [](const std::string& action, const std::string& binding)
			{
				const std::optional<InputBinding> parsed = InputBinding::Parse(binding);
				if (!parsed)
					throw ScriptValueError("Unknown input '" + binding + "': give it as \"Key:Space\", \"Mouse:Left\" or \"Gamepad:A\"");
				const std::string& known = Detail::RequireAction(action);
				if (!PlayerControls::IsPlaying())
					throw ScriptValueError("rebind_action works only while the game plays: outside play the actions are the project's");
				std::string takenFrom;
				PlayerControls::Rebind(known, *parsed, &takenFrom);
				return takenFrom;
			}, "Binds the input to the action in place of the one on its side (keyboard or gamepad), and saves it for the player. An action "
			"that had the same input loses it; its name is returned (\"\" when none). Only while the game plays", Arg("action"), Arg("binding"));
		api.Function("reset_controls", []()
			{
				if (!PlayerControls::IsPlaying())
					throw ScriptValueError("reset_controls works only while the game plays: outside play the actions are the project's");
				PlayerControls::Reset();
			}, "Puts every input action back to the project's (Project Settings > Input), and saves that for the player. Only while the game plays");
		api.Function("pressed_binding", []()
			{
				const std::optional<InputBinding> pressed = PlayerControls::GetPressedBinding();
				return pressed ? pressed->ToString() : std::string();
			}, "The key, mouse button or gamepad button pressed this frame, as \"Key:W\" (even while the UI takes input); \"\" when none was");
		api.Function("gamepad_connected", []() { return Input::IsGamepadConnected(); }, "True while a gamepad is connected");
		api.Function("ui_wants_pointer", []() { return RequireContextScene().UIWantsPointer(); },
			"True while the game UI is using the pointer (over a panel or button, or a modal canvas is shown); the mouse buttons then read as up");
		api.Function("ui_wants_keyboard", []() { return RequireContextScene().UIWantsKeyboard(); },
			"True while the game UI is using the keyboard and gamepad (a modal canvas is shown); keys and buttons then read as up");
		api.Function("ui_clear_focus", []() { RequireContextScene().SetUIFocus(Entity()); }, "Takes focus away from the UI");
		api.Function("is_gamepad_down", [](const std::string& button) { return Input::IsGamepadButtonDown(Detail::RequireGamepadButton(button)); },
			"True while the gamepad button (\"A\", \"Start\", \"DPadLeft\", ...) is held", Arg("button"));
		api.Function("is_gamepad_pressed", [](const std::string& button) { return Input::IsGamepadButtonPressed(Detail::RequireGamepadButton(button)); },
			"True on the frame the gamepad button went down", Arg("button"));
		api.Function("is_gamepad_released", [](const std::string& button) { return Input::IsGamepadButtonReleased(Detail::RequireGamepadButton(button)); },
			"True on the frame the gamepad button went up", Arg("button"));

		// --- Time -------------------------------------------------------------
		api.Function("delta_time", []() { return GetDeltaTime(); }, "Seconds since the previous frame");
		api.Function("time", []() { return GetTime(); }, "Seconds since play started");
		// A signed count, so ForgeScript sees a number (its unsigned 64-bit values are IDs, shown as text).
		api.Function("frame", []() { return static_cast<int64_t>(GetFrame()); }, "Frames since play started");

		// --- Materials --------------------------------------------------------
		auto material = api.template Class<ScriptMaterial>("Material", "PBR material that can be assigned to a MeshRenderer");
		material.Constructor([](const std::string& name, const std::optional<ColorValue>& color, float metallic, float roughness)
			{
				ScriptMaterial result;
				result.Instance = CreateRef<Material>(name);
				MaterialProperties& properties = result.Instance->EditProperties();
				if (color)
					properties.AlbedoColor = color->Value;
				properties.Metallic = metallic;
				properties.Roughness = roughness;
				result.Path = RegisterRuntimeMaterial(result.Instance);
				return result;
			}, Arg("name", std::string("Material")), Arg("color", std::optional<ColorValue>()), Arg("metallic", 0.0f), Arg("roughness", 0.5f));
		material.Static("load", [](const std::string& path)
			{
				Ref<Material> loaded = AssetManager::GetMaterial(path);
				if (!loaded)
					throw ScriptValueError("Material '" + path + "' could not be loaded");
				return ScriptMaterial { loaded, path };
			}, "Loads a .bmat material from the project", Arg("path"));
		material.ReadOnly("path", [](const ScriptMaterial& m) { return m.Path; }, "");
		material.Property("name", [](const ScriptMaterial& m) { return m.Instance->GetName(); },
			[](const ScriptMaterial& m, const std::string& v) { m.Instance->SetName(v); }, "");
		material.Property("color", [](const ScriptMaterial& m) { return ColorValue { m.Instance->GetProperties().AlbedoColor }; },
			[](const ScriptMaterial& m, const ColorValue& v) { m.Instance->EditProperties().AlbedoColor = v.Value; }, "");
		material.Property("metallic", [](const ScriptMaterial& m) { return m.Instance->GetProperties().Metallic; },
			[](const ScriptMaterial& m, float v) { m.Instance->EditProperties().Metallic = std::clamp(v, 0.0f, 1.0f); }, "");
		material.Property("roughness", [](const ScriptMaterial& m) { return m.Instance->GetProperties().Roughness; },
			[](const ScriptMaterial& m, float v) { m.Instance->EditProperties().Roughness = std::clamp(v, 0.0f, 1.0f); }, "");
		material.Property("emissive", [](const ScriptMaterial& m) { return m.Instance->GetProperties().EmissiveColor; },
			[](const ScriptMaterial& m, const glm::vec3& v) { m.Instance->EditProperties().EmissiveColor = v; }, "");
		material.Property("emissive_intensity", [](const ScriptMaterial& m) { return m.Instance->GetProperties().EmissiveIntensity; },
			[](const ScriptMaterial& m, float v) { m.Instance->EditProperties().EmissiveIntensity = std::max(v, 0.0f); }, "");
		material.Property("alpha_mode", [](const ScriptMaterial& m) { return std::string(AlphaModeToString(m.Instance->GetProperties().Mode)); },
			[](const ScriptMaterial& m, const std::string& v)
			{
				if (v != "Opaque" && v != "Mask" && v != "Blend")
					throw ScriptValueError("A material's alpha_mode is \"Opaque\", \"Mask\" or \"Blend\", not '" + v + "'");
				m.Instance->EditProperties().Mode = AlphaModeFromString(v);
			}, "\"Opaque\", \"Mask\" (see-through where alpha is under alpha_cutoff) or \"Blend\" (see-through by alpha)");
		material.Property("double_sided", [](const ScriptMaterial& m) { return m.Instance->GetProperties().DoubleSided; },
			[](const ScriptMaterial& m, bool v) { m.Instance->EditProperties().DoubleSided = v; }, "");
		material.Property("unlit", [](const ScriptMaterial& m) { return m.Instance->GetProperties().Unlit; },
			[](const ScriptMaterial& m, bool v) { m.Instance->EditProperties().Unlit = v; },
			"Shown as its albedo (and emissive) with no lights, shade or shadows on it, for flat-shaded art and sprites. It still casts shadows");
		material.Property("cull_margin", [](const ScriptMaterial& m) { return m.Instance->GetProperties().CullMargin; },
			[](const ScriptMaterial& m, float v)
			{
				if (!std::isfinite(v) || v < 0.0f || v > Material::MaxCullMargin)
					throw ScriptValueError("A material's cull_margin is 0 to " + std::to_string(static_cast<int>(Material::MaxCullMargin)) + " meters");
				m.Instance->EditProperties().CullMargin = v;
			},
			"How far, in meters, its custom shader's vertex() may move the mesh's points: culling gives the mesh that much more room");
		material.Property("texture_filter", [](const ScriptMaterial& m) { return std::string(TextureFilterToString(m.Instance->GetProperties().Filter)); },
			[](const ScriptMaterial& m, const std::string& v)
			{
				const std::optional<TextureFilter> filter = TextureFilterFromString(v);
				if (!filter)
					throw ScriptValueError("A material's texture_filter is \"Linear\" (smooth) or \"Nearest\" (pixelated), not '" + v + "'");
				m.Instance->EditProperties().Filter = *filter;
			}, "How its textures are read between pixels: \"Linear\" (smooth) or \"Nearest\" (pixelated, for pixel art and palettes)");
		auto wrapProperty = [&](const char* name, TextureWrap MaterialProperties::* field, const char* doc)
		{
			material.Property(name, [field](const ScriptMaterial& m) { return std::string(TextureWrapToString(m.Instance->GetProperties().*field)); },
				[name, field](const ScriptMaterial& m, const std::string& v)
				{
					const std::optional<TextureWrap> wrap = TextureWrapFromString(v);
					if (!wrap)
						throw ScriptValueError(std::string("A material's ") + name + " is \"Repeat\", \"Clamp\" or \"Mirror\", not '" + v + "'");
					m.Instance->EditProperties().*field = *wrap;
				}, doc);
		};
		wrapProperty("wrap_u", &MaterialProperties::WrapU, "What its textures do past their left and right edges: \"Repeat\", \"Clamp\" or \"Mirror\"");
		wrapProperty("wrap_v", &MaterialProperties::WrapV, "What its textures do past their top and bottom edges: \"Repeat\", \"Clamp\" or \"Mirror\"");
		material.Property("normal_strength", [](const ScriptMaterial& m) { return m.Instance->GetProperties().NormalStrength; },
			[](const ScriptMaterial& m, float v) { m.Instance->EditProperties().NormalStrength = std::max(v, 0.0f); }, "");
		material.Property("alpha_cutoff", [](const ScriptMaterial& m) { return m.Instance->GetProperties().AlphaCutoff; },
			[](const ScriptMaterial& m, float v) { m.Instance->EditProperties().AlphaCutoff = std::clamp(v, 0.0f, 1.0f); }, "");
		material.Property("uv_tiling", [](const ScriptMaterial& m) { return m.Instance->GetProperties().UVTiling; },
			[](const ScriptMaterial& m, const glm::vec2& v) { m.Instance->EditProperties().UVTiling = v; }, "");
		material.Property("uv_offset", [](const ScriptMaterial& m) { return m.Instance->GetProperties().UVOffset; },
			[](const ScriptMaterial& m, const glm::vec2& v) { m.Instance->EditProperties().UVOffset = v; }, "");
		material.Property("albedo_map", [](const ScriptMaterial& m) { return m.Instance->AlbedoMapPath; },
			[](const ScriptMaterial& m, const std::optional<std::string>& v) { Detail::SetMaterialTexture(*m.Instance, v, m.Instance->AlbedoMapPath, MaterialTextureUse::Color, &Material::SetAlbedoMap); },
			"Albedo (base color) texture path, or None");
		material.Property("normal_map", [](const ScriptMaterial& m) { return m.Instance->NormalMapPath; },
			[](const ScriptMaterial& m, const std::optional<std::string>& v) { Detail::SetMaterialTexture(*m.Instance, v, m.Instance->NormalMapPath, MaterialTextureUse::Normal, &Material::SetNormalMap); },
			"Tangent-space normal map path, or None");
		material.Property("roughness_map", [](const ScriptMaterial& m) { return m.Instance->RoughnessMapPath; },
			[](const ScriptMaterial& m, const std::optional<std::string>& v) { Detail::SetMaterialTexture(*m.Instance, v, m.Instance->RoughnessMapPath, MaterialTextureUse::Data, &Material::SetRoughnessMap); },
			"Grayscale roughness texture path (as downloaded texture sets have it), or None");
		material.Property("metallic_map", [](const ScriptMaterial& m) { return m.Instance->MetallicMapPath; },
			[](const ScriptMaterial& m, const std::optional<std::string>& v) { Detail::SetMaterialTexture(*m.Instance, v, m.Instance->MetallicMapPath, MaterialTextureUse::Data, &Material::SetMetallicMap); },
			"Grayscale metallic texture path, or None");
		material.Property("metallic_roughness_map", [](const ScriptMaterial& m) { return m.Instance->MetallicRoughnessMapPath; },
			[](const ScriptMaterial& m, const std::optional<std::string>& v) { Detail::SetMaterialTexture(*m.Instance, v, m.Instance->MetallicRoughnessMapPath, MaterialTextureUse::Data, &Material::SetMetallicRoughnessMap); },
			"glTF metallic (B) / roughness (G) texture path, or None");
		material.Property("occlusion_map", [](const ScriptMaterial& m) { return m.Instance->OcclusionMapPath; },
			[](const ScriptMaterial& m, const std::optional<std::string>& v) { Detail::SetMaterialTexture(*m.Instance, v, m.Instance->OcclusionMapPath, MaterialTextureUse::Data, &Material::SetOcclusionMap); },
			"Ambient occlusion (R) texture path, or None");
		material.Property("emissive_map", [](const ScriptMaterial& m) { return m.Instance->EmissiveMapPath; },
			[](const ScriptMaterial& m, const std::optional<std::string>& v) { Detail::SetMaterialTexture(*m.Instance, v, m.Instance->EmissiveMapPath, MaterialTextureUse::Color, &Material::SetEmissiveMap); },
			"Emissive texture path, or None");
		// Which of the mesh's UV maps each texture reads (a model's file sets them on import).
		auto uvMapProperty = [&](const char* name, MaterialTexture texture, const char* doc)
		{
			material.Property(name, [texture](const ScriptMaterial& m) { return static_cast<int>(m.Instance->GetProperties().GetUVMap(texture)); },
				[name, texture](const ScriptMaterial& m, int v)
				{
					if (v < 0 || v >= static_cast<int>(Mesh::MaxUVMaps))
						throw ScriptValueError(std::string("A material's ") + name + " is a UV map from 0 to " + std::to_string(Mesh::MaxUVMaps - 1)
							+ ", not " + std::to_string(v));
					m.Instance->EditProperties().UVMaps[static_cast<size_t>(texture)] = static_cast<uint8_t>(v);
				}, doc);
		};
		uvMapProperty("albedo_uv_map", MaterialTexture::Albedo, "The UV map (0 to 7) the albedo texture reads; a map the mesh doesn't have reads map 0");
		uvMapProperty("normal_uv_map", MaterialTexture::Normal, "The UV map (0 to 7) the normal map reads");
		uvMapProperty("roughness_uv_map", MaterialTexture::Roughness, "The UV map (0 to 7) the roughness texture reads");
		uvMapProperty("metallic_uv_map", MaterialTexture::Metallic, "The UV map (0 to 7) the metallic texture reads");
		uvMapProperty("metallic_roughness_uv_map", MaterialTexture::MetallicRoughness, "The UV map (0 to 7) the metallic/roughness texture reads");
		uvMapProperty("occlusion_uv_map", MaterialTexture::Occlusion, "The UV map (0 to 7) the occlusion texture reads");
		uvMapProperty("emissive_uv_map", MaterialTexture::Emissive, "The UV map (0 to 7) the emissive texture reads");
		material.Property("shader", [](const ScriptMaterial& m) { return m.Instance->GetShaderParameters().ShaderPath; },
			[](const ScriptMaterial& m, const std::string& path)
			{
				Detail::SetShaderPath(m.Instance->GetShaderParameters(), path);
			}, "The custom surface shader (.bshader) the material draws with, or \"\" for none; see docs/Shaders.md");
		material.ReadOnly("shader_parameters", [](const ScriptMaterial& m) { return Detail::ShaderParameterNames(m.Instance->GetShaderParameters()); },
			"The names of the shader's settings (its uniforms), in the file's order");
		material.ReadOnly("shader_errors", [](const ScriptMaterial& m) { return m.Instance->GetShaderParameters().GetErrors(); },
			"Why the shader isn't used, as 'file:line: message' (empty when it compiled)");
		material.Method("set_shader_parameter", [](const ScriptMaterial& m, const std::string& name, const ScriptValue& value)
			{
				Detail::SetShaderParameter(m.Instance->GetShaderParameters(), "Material '" + m.Instance->GetName() + "'", name, value);
			}, "Sets one of the shader's settings for this material: a number, true or false, a vector, Vec4 or Color, or a texture's path",
			Arg("name"), Arg("value"));
		material.Method("get_shader_parameter", [](const ScriptMaterial& m, const std::string& name)
			{
				return Detail::GetShaderParameter(m.Instance->GetShaderParameters(), "Material '" + m.Instance->GetName() + "'", name);
			}, "One of the shader's settings as this material has it, or the shader's default", Arg("name"));
		material.Method("save", [](ScriptMaterial& m, const std::string& path)
			{
				Detail::RequireProjectPath(path, "A Material");
				if (AssetManager::GetAssetType(path) != AssetType::Material)
					throw ScriptValueError("A Material is saved as a .bmat file, not '" + path + "'");
				if (!AssetManager::SaveMaterial(m.Instance, path))
					throw std::runtime_error("Could not save material to '" + path + "'");
				m.Path = path;
			}, "Writes the material to a .bmat file in the project", Arg("path"));

		// --- Tilesets ---------------------------------------------------------
		auto tileSet = api.template Class<ScriptTileSet>("TileSet",
			"An image cut into a grid of numbered tiles (from {first}, left to right, then top to bottom) and which of them are solid. "
			"TileMaps name it by its path: save it, then set a TileMap's tileset to that path");
		tileSet.Constructor([](const std::string& texture, const glm::vec3& tileSize)
			{
				ScriptTileSet result { CreateRef<TileSet>(), std::string() };
				result.Instance->SetTexturePath(Detail::RequireTexturePath(texture, "A TileSet's texture"));
				result.Instance->SetTileSize(Detail::RequirePixelPair(tileSize, 1, TileSet::MaxTileSize, "A TileSet's tile_size"));
				return result;
			}, Arg("texture", std::string()), Arg("tile_size", glm::vec3(16.0f, 16.0f, 0.0f)));
		tileSet.Static("load", [](const std::string& path)
			{
				Ref<TileSet> loaded = AssetManager::GetAssetType(path) == AssetType::TileSet ? AssetManager::GetTileSet(path) : nullptr;
				if (!loaded)
					throw ScriptValueError("TileSet '" + path + "' could not be loaded");
				return ScriptTileSet { loaded, path };
			}, "Loads a .btileset from the project (the same one its TileMaps use)", Arg("path"));
		tileSet.ReadOnly("path", [](const ScriptTileSet& t) { return t.Path; }, "Where it was loaded from or saved to; empty before that");
		tileSet.Property("texture", [](const ScriptTileSet& t) { return t.Instance->GetTexturePath(); },
			[](const ScriptTileSet& t, const std::string& v) { t.Instance->SetTexturePath(Detail::RequireTexturePath(v, "A TileSet's texture")); },
			"The image its tiles are cut from (an asset path)");
		tileSet.Property("tile_size", [](const ScriptTileSet& t) { return glm::vec3(glm::vec2(t.Instance->GetTileSize()), 0.0f); },
			[](const ScriptTileSet& t, const glm::vec3& v) { t.Instance->SetTileSize(Detail::RequirePixelPair(v, 1, TileSet::MaxTileSize, "A TileSet's tile_size")); },
			"A tile's width and height in the image, in whole pixels (1 to 4096)");
		tileSet.Property("margin", [](const ScriptTileSet& t) { return glm::vec3(glm::vec2(t.Instance->GetMargin()), 0.0f); },
			[](const ScriptTileSet& t, const glm::vec3& v) { t.Instance->SetMargin(Detail::RequirePixelPair(v, 0, TileSet::MaxGap, "A TileSet's margin")); },
			"Pixels left empty around the image's edge (x: left and right, y: top and bottom)");
		tileSet.Property("spacing", [](const ScriptTileSet& t) { return glm::vec3(glm::vec2(t.Instance->GetSpacing()), 0.0f); },
			[](const ScriptTileSet& t, const glm::vec3& v) { t.Instance->SetSpacing(Detail::RequirePixelPair(v, 0, TileSet::MaxGap, "A TileSet's spacing")); },
			"Pixels left empty between neighboring tiles");
		tileSet.Property("filter", [](const ScriptTileSet& t) { return std::string(TextureFilterToString(t.Instance->GetFilter())); },
			[](const ScriptTileSet& t, const std::string& v)
			{
				const std::optional<TextureFilter> filter = TextureFilterFromString(v);
				if (!filter)
					throw ScriptValueError("A TileSet's filter is \"Nearest\" (sharp pixel art) or \"Linear\" (smooth), not '" + v + "'");
				t.Instance->SetFilter(*filter);
			}, "\"Nearest\" (sharp pixel art, the default) or \"Linear\" (smooth: give tiles spacing in the image)");
		tileSet.Method("get_collision", [](const ScriptTileSet& t, ScriptPosition tile)
			{
				return std::string(TileCollisionToString(t.Instance->GetCollision(Detail::RequireTile(tile.Value))));
			}, "What the tile does to 2D bodies: \"Solid\", \"Platform\" (one-way: they land on it but pass up through it) or \"None\"", Arg("tile"));
		tileSet.Method("set_collision", [](const ScriptTileSet& t, ScriptPosition tile, const std::string& collision)
			{
				const std::optional<TileCollision> parsed = TileCollisionFromString(collision);
				if (!parsed)
					throw ScriptValueError("A tile's collision is \"Solid\", \"Platform\" or \"None\", not '" + collision + "'");
				t.Instance->SetCollision(Detail::RequireTile(tile.Value), *parsed);
			}, "Makes the tile \"Solid\" (it blocks 2D bodies), \"Platform\" (one-way: bodies land on its top but pass through it "
			"from below and the sides) or \"None\"", Arg("tile"), Arg("collision"));
		tileSet.ReadOnly("solid_tiles", [](const ScriptTileSet& t)
			{
				std::vector<ScriptPosition> tiles;
				for (const auto& [tile, collision] : t.Instance->GetCollisions())
				{
					if (collision == TileCollision::Solid)
						tiles.push_back(ScriptPosition { tile });
				}
				return tiles;
			}, "The tiles marked solid, in order");
		tileSet.ReadOnly("platform_tiles", [](const ScriptTileSet& t)
			{
				std::vector<ScriptPosition> tiles;
				for (const auto& [tile, collision] : t.Instance->GetCollisions())
				{
					if (collision == TileCollision::Platform)
						tiles.push_back(ScriptPosition { tile });
				}
				return tiles;
			}, "The tiles marked as one-way platforms, in order");
		tileSet.ReadOnly("terrains", [](const ScriptTileSet& t)
			{
				std::vector<std::string> names;
				for (const TileTerrain& terrain : t.Instance->GetTerrains())
					names.push_back(terrain.Name);
				return names;
			}, "The terrains' names, in order");
		tileSet.Method("add_terrain", [](ScriptTileSet& t, const std::string& name, const std::string& mode)
			{
				TileTerrain terrain;
				terrain.Name = name;
				const std::optional<TerrainMode> parsed = TerrainModeFromString(mode);
				if (!parsed)
					throw ScriptValueError("A terrain's mode is \"CornersAndSides\" or \"Sides\", not '" + mode + "'");
				terrain.Mode = *parsed;
				if (t.Instance->GetTerrains().size() >= TileSet::MaxTerrains)
					throw ScriptValueError("A tileset has at most " + std::to_string(TileSet::MaxTerrains) + " terrains");
				if (!t.Instance->AddTerrain(std::move(terrain)))
					throw ScriptValueError("A terrain needs a name no other terrain of the set has, not '" + name + "'");
			}, "Adds a terrain: \"CornersAndSides\" (a 47-tile blob set) or \"Sides\" (16 tiles)", Arg("name"), Arg("mode", std::string("CornersAndSides")));
		tileSet.Method("remove_terrain", [](ScriptTileSet& t, const std::string& name)
			{ t.Instance->RemoveTerrain(static_cast<size_t>(Detail::RequireTerrain(*t.Instance, name, false))); },
			"Removes a terrain; its tiles belong to none", Arg("name"));
		tileSet.Method("get_tile_terrain", [](const ScriptTileSet& t, ScriptPosition tile)
			{
				const int terrain = t.Instance->GetTerrainBits(Detail::RequireTile(tile.Value)).Terrain;
				return terrain < 0 ? std::string() : t.Instance->GetTerrains()[static_cast<size_t>(terrain)].Name;
			}, "The tile's terrain, or \"\" for none", Arg("tile"));
		tileSet.Method("get_tile_joins", [](const ScriptTileSet& t, ScriptPosition tile)
			{
				std::vector<std::string> joins;
				const uint8_t bits = t.Instance->GetTerrainBits(Detail::RequireTile(tile.Value)).Bits;
				for (int bit = 0; bit < 8; bit++)
				{
					if (bits & (1 << bit))
						joins.emplace_back(TerrainBits::ToString(static_cast<uint8_t>(1 << bit)));
				}
				return joins;
			}, "The neighbors the tile joins up with: \"N\", \"NE\", \"E\", \"SE\", \"S\", \"SW\", \"W\", \"NW\"", Arg("tile"));
		tileSet.Method("set_tile_terrain", [](ScriptTileSet& t, ScriptPosition tile, const std::string& terrain, const std::vector<std::string>& joins)
			{
				TileTerrainBits bits;
				bits.Terrain = Detail::RequireTerrain(*t.Instance, terrain, true);
				for (const std::string& name : joins)
				{
					const std::optional<uint8_t> bit = TerrainBits::FromString(name);
					if (!bit)
						throw ScriptValueError("A join is \"N\", \"NE\", \"E\", \"SE\", \"S\", \"SW\", \"W\" or \"NW\", not '" + name + "'");
					bits.Bits |= *bit;
				}
				t.Instance->SetTerrainBits(Detail::RequireTile(tile.Value), bits);
			}, "Puts the tile in a terrain (\"\" for none), joining up with the neighbors listed (\"N\", \"NE\"...)",
			Arg("tile"), Arg("terrain"), Arg("joins", std::vector<std::string>()));
		tileSet.Method("set_animation", [](ScriptTileSet& t, ScriptPosition tile, const std::vector<ScriptPosition>& frames, float fps)
			{
				if (!std::isfinite(fps) || fps < TileAnimation::MinFps || fps > TileAnimation::MaxFps)
					throw ScriptValueError("A tile animation's fps is from 0.1 to 1000");
				if (frames.size() > TileAnimation::MaxFrames)
					throw ScriptValueError("A tile animation has at most 256 frames");
				std::vector<int> tiles;
				tiles.reserve(frames.size());
				for (ScriptPosition frame : frames)
					tiles.push_back(Detail::RequireTile(frame.Value));
				t.Instance->SetAnimation(Detail::RequireTile(tile.Value), { std::move(tiles), fps });
			}, "Makes cells painted with the tile show these tiles in turn, fps a second (usually starting with the tile itself); "
			"no frames stops it animating", Arg("tile"), Arg("frames"), Arg("fps", 6.0f));
		tileSet.Method("get_animation", [](const ScriptTileSet& t, ScriptPosition tile)
			{
				const TileAnimation* animation = t.Instance->GetAnimation(Detail::RequireTile(tile.Value));
				return animation ? Detail::ToPositions(animation->Frames) : std::vector<ScriptPosition>();
			}, "The tiles an animated tile shows in turn, or [] for one that doesn't animate", Arg("tile"));
		tileSet.Method("get_animation_fps", [](const ScriptTileSet& t, ScriptPosition tile)
			{
				const TileAnimation* animation = t.Instance->GetAnimation(Detail::RequireTile(tile.Value));
				return animation ? animation->Fps : 0.0f;
			}, "An animated tile's frames a second, or 0", Arg("tile"));
		tileSet.Method("save", [](ScriptTileSet& t, const std::string& path)
			{
				Detail::RequireProjectPath(path, "A TileSet");
				if (AssetManager::GetAssetType(path) != AssetType::TileSet)
					throw ScriptValueError("A TileSet is saved as a .btileset file, not '" + path + "'");
				if (!AssetManager::SaveTileSet(t.Instance, path))
					throw std::runtime_error("Could not save the tileset to '" + path + "'");
				t.Path = path;
			}, "Writes it to a .btileset file in the project; TileMaps naming that path use it from then on", Arg("path"));

		// --- Textures scripts draw on -------------------------------------------
		auto texture = api.template Class<ScriptTexture>("Texture",
			"A picture a script makes and draws on, pixel by pixel. Anything that takes an image takes its path: a material's "
			"albedo_texture, a Sprite's or UI Image's texture, a particle emitter's. Changes show from the next frame. "
			"x counts from the left and y from the top, from 0");
		texture.Constructor([](const std::string& name, int width, int height, const std::optional<ColorValue>& color)
			{
				const int maximum = static_cast<int>(RuntimeTexture::MaxSize);
				if (width < 1 || height < 1 || width > maximum || height > maximum)
					throw ScriptValueError("A Texture is 1 to " + std::to_string(maximum) + " pixels wide and high, not "
						+ std::to_string(width) + " by " + std::to_string(height));
				std::string error;
				Ref<RuntimeTexture> made = RuntimeTextures::Create(name, static_cast<uint32_t>(width), static_cast<uint32_t>(height),
					Detail::ToPixel(color.value_or(ColorValue { glm::vec4(0.0f) })), error);
				if (!made)
					throw ScriptValueError(error);
				return ScriptTexture { made };
			}, Arg("name"), Arg("width"), Arg("height"), Arg("color", std::optional<ColorValue>()));
		texture.Static("find", [](const std::string& name) -> std::optional<ScriptTexture>
			{
				Ref<RuntimeTexture> found = RuntimeTextures::Find(name);
				if (!found)
					return std::nullopt;
				return ScriptTexture { found };
			}, "The texture a script made with this name (or path), or None", Arg("name"));
		texture.ReadOnly("name", [](const ScriptTexture& t) { return t.Instance->GetName(); }, "");
		texture.ReadOnly("path", [](const ScriptTexture& t) { return t.Instance->GetPath(); },
			"\"Runtime/Textures/<name>.png\": give it wherever an image path goes");
		texture.ReadOnly("width", [](const ScriptTexture& t) { return static_cast<int>(t.Instance->GetWidth()); }, "");
		texture.ReadOnly("height", [](const ScriptTexture& t) { return static_cast<int>(t.Instance->GetHeight()); }, "");
		texture.Method("set_pixel", [](const ScriptTexture& t, int x, int y, const ColorValue& color)
			{
				Detail::RequirePixel(*t.Instance, x, y);
				t.Instance->SetPixel(static_cast<uint32_t>(x), static_cast<uint32_t>(y), Detail::ToPixel(color));
			}, "Sets one pixel. Each channel is kept to 8 bits (256 steps), as in an image file", Arg("x"), Arg("y"), Arg("color"));
		texture.Method("get_pixel", [](const ScriptTexture& t, int x, int y)
			{
				Detail::RequirePixel(*t.Instance, x, y);
				return ColorValue { glm::vec4(t.Instance->GetPixel(static_cast<uint32_t>(x), static_cast<uint32_t>(y))) / 255.0f };
			}, "One pixel's color", Arg("x"), Arg("y"));
		texture.Method("fill", [](const ScriptTexture& t, const ColorValue& color) { t.Instance->Fill(Detail::ToPixel(color)); },
			"Sets every pixel", Arg("color"));
		texture.Method("fill_rect", [](const ScriptTexture& t, int x, int y, int width, int height, const ColorValue& color)
			{
				t.Instance->FillRect(x, y, width, height, Detail::ToPixel(color));
			}, "Sets a rectangle of pixels, from (x, y) at its top left; the part outside the texture is left out",
			Arg("x"), Arg("y"), Arg("width"), Arg("height"), Arg("color"));
		texture.Method("save", [](const ScriptTexture& t, const std::string& path)
			{
				Detail::RequireProjectPath(path, "A Texture");
				if (!path.ends_with(".png") || AssetManager::IsBuiltinPath(path) || RuntimeTextures::IsPath(path) || path.starts_with("Runtime/"))
					throw ScriptValueError("A Texture is saved as a .png file in the project's assets, not '" + path + "'");
				if (!t.Instance->ToImage().SavePNG(AssetManager::GetAbsolutePath(path)))
					throw std::runtime_error("Could not save the texture to '" + path + "'");
				AssetManager::Invalidate(path);
			}, "Writes it to a .png file in the project (\"Textures/Painting.png\"), which can be used like any image from then on",
			Arg("path"));
		texture.Method("remove", [](const ScriptTexture& t) { RuntimeTextures::Remove(t.Instance->GetName()); },
			"Forgets it, so its name can be used again. What already shows it keeps its last pixels");

		auto meshClass = api.template Class<ScriptMesh>("Mesh",
			"A mesh a script builds from points and triangles, and may change every frame. Give its path to a Mesh "
			"Renderer's mesh_path (with a Mesh Collider on a static body, it collides as it is each frame), Mesh "
			"Instances or a Path Spawner. Points are in the entity's own space; changes show from the next frame");
		meshClass.Constructor([](const std::string& name)
			{
				std::string error;
				Ref<RuntimeMesh> made = RuntimeMeshes::Create(name, error);
				if (!made)
					throw ScriptValueError(error);
				return ScriptMesh { made };
			}, Arg("name"));
		meshClass.Static("find", [](const std::string& name) -> std::optional<ScriptMesh>
			{
				Ref<RuntimeMesh> found = RuntimeMeshes::Find(name);
				if (!found)
					return std::nullopt;
				return ScriptMesh { found };
			}, "The mesh a script made with this name (or path), or None", Arg("name"));
		meshClass.ReadOnly("name", [](const ScriptMesh& m) { return m.Instance->GetName(); }, "");
		meshClass.ReadOnly("path", [](const ScriptMesh& m) { return m.Instance->GetPath(); },
			"\"Runtime/Meshes/<name>.glb\": give it wherever a mesh path goes");
		meshClass.ReadOnly("point_count", [](const ScriptMesh& m) { return static_cast<int>(m.Instance->GetPoints().size()); }, "");
		meshClass.ReadOnly("triangle_count", [](const ScriptMesh& m) { return static_cast<int>(m.Instance->GetTriangles().size() / 3); }, "");
		meshClass.Method("build", [](const ScriptMesh& m, const std::vector<glm::vec3>& points, const std::vector<ScriptPosition>& triangles,
			const std::vector<glm::vec3>& normals, const std::vector<glm::vec3>& uvs, const std::vector<ColorValue>& colors)
			{
				std::vector<uint32_t> indices;
				indices.reserve(triangles.size());
				for (ScriptPosition index : triangles)
				{
					// Checked here, not left to the mesh, so the message counts the way the script does.
					if (index.Value < 0 || static_cast<size_t>(index.Value) >= points.size())
					{
						if (points.empty())
							throw ScriptValueError("A triangle uses point " + ShowPosition(index.Value) + ", but there are no points");
						throw ScriptValueError("A triangle uses point " + ShowPosition(index.Value) + ", but the points are " + ShowPositions(points.size()));
					}
					indices.push_back(static_cast<uint32_t>(index.Value));
				}
				std::vector<glm::vec2> textureCoordinates;
				textureCoordinates.reserve(uvs.size());
				for (const glm::vec3& uv : uvs)
					textureCoordinates.emplace_back(uv.x, uv.y);
				std::vector<glm::vec4> pointColors;
				pointColors.reserve(colors.size());
				for (const ColorValue& color : colors)
					pointColors.push_back(color.Value);
				const std::string error = m.Instance->Set(points, std::move(indices), normals, std::move(textureCoordinates), std::move(pointColors));
				if (!error.empty())
					throw ScriptValueError(error);
			}, "Builds it anew. triangles lists three point numbers (from {first}) per triangle, counter-clockwise seen from its front. "
			"With no normals they're worked out from the triangles, smooth where triangles share a point, and again whenever "
			"the points move; uvs are each point's texture position (x and y; z is ignored), 0 when left out; colors, one per "
			"point, multiply the material's color (none when left out)",
			Arg("points"), Arg("triangles"), Arg("normals", std::vector<glm::vec3>()), Arg("uvs", std::vector<glm::vec3>()),
			Arg("colors", std::vector<ColorValue>()));
		meshClass.Property("points", [](const ScriptMesh& m) { return m.Instance->GetPoints(); },
			[](const ScriptMesh& m, const std::vector<glm::vec3>& v)
			{
				const std::string error = m.Instance->SetPoints(v);
				if (!error.empty())
					throw ScriptValueError(error);
			}, "Where its points are. Setting it moves them (as many as before; the triangles stay), as often as every frame");
		meshClass.Property("normals", [](const ScriptMesh& m) { return m.Instance->GetNormals(); },
			[](const ScriptMesh& m, const std::vector<glm::vec3>& v)
			{
				const std::string error = m.Instance->SetNormals(v);
				if (!error.empty())
					throw ScriptValueError(error);
			}, "The way each point's surface faces. Setting them stops working them out until the next build()");
		meshClass.Property("uvs",
			[](const ScriptMesh& m)
			{
				std::vector<glm::vec3> uvs;
				uvs.reserve(m.Instance->GetUVs().size());
				for (const glm::vec2& uv : m.Instance->GetUVs())
					uvs.push_back(Detail::ToScriptVector(uv));
				return uvs;
			},
			[](const ScriptMesh& m, const std::vector<glm::vec3>& v)
			{
				std::vector<glm::vec2> uvs;
				uvs.reserve(v.size());
				for (const glm::vec3& uv : v)
					uvs.emplace_back(uv.x, uv.y);
				const std::string error = m.Instance->SetUVs(std::move(uvs));
				if (!error.empty())
					throw ScriptValueError(error);
			}, "Each point's texture position (x and y; z is ignored)");
		meshClass.Property("colors",
			[](const ScriptMesh& m)
			{
				std::vector<ColorValue> colors;
				colors.reserve(m.Instance->GetColors().size());
				for (const glm::vec4& color : m.Instance->GetColors())
					colors.push_back(ColorValue { color });
				return colors;
			},
			[](const ScriptMesh& m, const std::vector<ColorValue>& v)
			{
				std::vector<glm::vec4> colors;
				colors.reserve(v.size());
				for (const ColorValue& color : v)
					colors.push_back(color.Value);
				const std::string error = m.Instance->SetColors(std::move(colors));
				if (!error.empty())
					throw ScriptValueError(error);
			}, "Each point's color, which multiplies the material's color; an empty list for none (white)");
		meshClass.ReadOnly("triangles",
			[](const ScriptMesh& m)
			{
				std::vector<ScriptPosition> triangles;
				triangles.reserve(m.Instance->GetTriangles().size());
				for (uint32_t index : m.Instance->GetTriangles())
					triangles.push_back(ScriptPosition { static_cast<int>(index) });
				return triangles;
			}, "Three point numbers per triangle, as build() was given them");
		meshClass.Method("save", [](const ScriptMesh& m, const std::string& path)
			{
				Detail::RequireProjectPath(path, "A Mesh");
				if (!path.ends_with(".glb") || AssetManager::IsBuiltinPath(path) || path.starts_with("Runtime/"))
					throw ScriptValueError("A Mesh is saved as a .glb model in the project's assets, not '" + path + "'");
				const std::string error = m.Instance->SaveGLB(AssetManager::GetAbsolutePath(path));
				if (!error.empty())
					throw std::runtime_error(error);
				AssetManager::Invalidate(path);
			}, "Writes it to a .glb model in the project (\"Models/Rock.glb\"), which can be used like any model from then on",
			Arg("path"));
		meshClass.Method("remove", [](const ScriptMesh& m) { RuntimeMeshes::Remove(m.Instance->GetName()); },
			"Forgets it, so its name can be used again. What already shows it keeps its last shape");

		// --- Components -------------------------------------------------------
		auto transform = api.template Class<TransformRef>("Transform", "Position, rotation and scale relative to the parent");
		transform.Property("translation", [](const TransformRef& r) { return r.Get().Translation; },
			[](const TransformRef& r, const glm::vec3& v) { r.Get().Translation = v; TeleportIfSimulated(r.GetEntity()); }, "");
		transform.Property("position", [](const TransformRef& r) { return r.Get().Translation; },
			[](const TransformRef& r, const glm::vec3& v) { r.Get().Translation = v; TeleportIfSimulated(r.GetEntity()); }, "Local position (same as translation)");
		transform.Property("rotation", [](const TransformRef& r) { return r.Get().GetRotationEuler(); },
			[](const TransformRef& r, const glm::vec3& v) { r.Get().SetRotationEuler(v); TeleportIfSimulated(r.GetEntity()); }, "Euler angles in radians");
		transform.Property("rotation_degrees", [](const TransformRef& r) { return glm::degrees(r.Get().GetRotationEuler()); },
			[](const TransformRef& r, const glm::vec3& v) { r.Get().SetRotationEuler(glm::radians(v)); TeleportIfSimulated(r.GetEntity()); }, "");
		transform.Property("quaternion", [](const TransformRef& r) { return r.Get().GetRotation(); },
			[](const TransformRef& r, const glm::quat& q) { r.Get().SetRotation(q); TeleportIfSimulated(r.GetEntity()); }, "");
		transform.Property("scale", [](const TransformRef& r) { return r.Get().Scale; }, [](const TransformRef& r, const glm::vec3& v) { r.Get().Scale = v; }, "");
		transform.Property("world_position", [](const TransformRef& r) { return GetWorldPosition(r.Owner); },
			[](const TransformRef& r, const glm::vec3& v) { SetWorldPosition(r.Owner, v); }, "");
		transform.ReadOnly("forward", [](const TransformRef& r) { return r.Get().GetForward(); }, "");
		transform.ReadOnly("right", [](const TransformRef& r) { return r.Get().GetRight(); }, "");
		transform.ReadOnly("up", [](const TransformRef& r) { return r.Get().GetUp(); }, "");

		auto meshInstances = api.template Class<MeshInstancesRef>("MeshInstances",
			"Draws many copies of one mesh from one entity (props, trees, a city's buildings), each placed relative to the entity. "
			"Copies share the mesh and material and draw in instanced batches; they have no colliders and are picked as the entity");
		meshInstances.Property("mesh", [](const MeshInstancesRef& r) { return r.Get().MeshPath; }, [](const MeshInstancesRef& r, const std::string& v) { r.Get().MeshPath = v; }, "");
		meshInstances.Property("material", [](const MeshInstancesRef& r) { return r.Get().MaterialPath; },
			[](const MeshInstancesRef& r, const MaterialAssignment& v)
			{
				if (!v)
					r.Get().MaterialPath.clear();
				else if (const ScriptMaterial* m = std::get_if<ScriptMaterial>(&*v))
					r.Get().MaterialPath = m->Path;
				else
					r.Get().MaterialPath = std::get<std::string>(*v);
			}, "Material path (.bmat or runtime material) for every copy; None uses the mesh's own materials");
		meshInstances.Property("cast_shadows", [](const MeshInstancesRef& r) { return r.Get().CastShadows; }, [](const MeshInstancesRef& r, bool v) { r.Get().CastShadows = v; }, "");
		meshInstances.Property("visible", [](const MeshInstancesRef& r) { return r.Get().Visible; }, [](const MeshInstancesRef& r, bool v) { r.Get().Visible = v; }, "");
		meshInstances.ReadOnly("instance_count", [](const MeshInstancesRef& r) { return static_cast<int>(r.Get().Instances.size()); }, "How many copies it draws");
		meshInstances.Method("add_instance", [](const MeshInstancesRef& r, const glm::vec3& position, const glm::vec3& rotation, const glm::vec3& scale)
			{
				std::vector<MeshInstance>& instances = r.Get().Instances;
				if (instances.size() >= MeshInstancesComponent::MaxInstances)
					throw ScriptValueError("A MeshInstances holds at most " + std::to_string(MeshInstancesComponent::MaxInstances) + " copies");
				instances.push_back(Detail::MakeInstance(position, rotation, scale));
				return ScriptPosition { static_cast<int>(instances.size() - 1) };
			}, "Adds a copy at a position relative to the entity, turned by 'rotation' (degrees) and scaled; returns its number (the first is {first})",
			Arg("position"), Arg("rotation", glm::vec3(0.0f)), Arg("scale", glm::vec3(1.0f)));
		meshInstances.Method("set_instance", [](const MeshInstancesRef& r, ScriptPosition index, const glm::vec3& position, const glm::vec3& rotation, const glm::vec3& scale)
			{
				Detail::InstanceAt(r, index.Value) = Detail::MakeInstance(position, rotation, scale);
			}, "Places copy 'index' again: position, rotation (degrees) and scale", Arg("index"), Arg("position"), Arg("rotation", glm::vec3(0.0f)), Arg("scale", glm::vec3(1.0f)));
		meshInstances.Method("instance_position", [](const MeshInstancesRef& r, ScriptPosition index) { return Detail::InstanceAt(r, index.Value).Position; }, "Copy 'index''s position, relative to the entity", Arg("index"));
		meshInstances.Method("instance_rotation", [](const MeshInstancesRef& r, ScriptPosition index) { return glm::degrees(Detail::InstanceAt(r, index.Value).Rotation); }, "Copy 'index''s rotation in degrees", Arg("index"));
		meshInstances.Method("instance_scale", [](const MeshInstancesRef& r, ScriptPosition index) { return Detail::InstanceAt(r, index.Value).Scale; }, "Copy 'index''s scale", Arg("index"));
		meshInstances.Method("remove_instance", [](const MeshInstancesRef& r, ScriptPosition index)
			{
				Detail::InstanceAt(r, index.Value);
				std::vector<MeshInstance>& instances = r.Get().Instances;
				instances.erase(instances.begin() + index.Value);
			}, "Removes copy 'index'; the copies after it move down one", Arg("index"));
		meshInstances.Method("clear_instances", [](const MeshInstancesRef& r) { r.Get().Instances.clear(); }, "Removes every copy");

		auto terrainClass = api.template Class<TerrainRef>("Terrain",
			"Heightmap ground, 'size' meters across and centered on the entity: its shape, painted layers and holes come from a "
			".bterrain file. It draws in chunks, casts and takes shadows, and collides as static ground without a RigidBody. "
			"Positions are in the world; changes made while the game runs stay in the running game");
		terrainClass.Property("terrain", [](const TerrainRef& r) { return r.Get().TerrainPath; },
			[](const TerrainRef& r, const std::string& v) { r.Get().TerrainPath = Detail::RequireTerrainPath(v); },
			"The .bterrain file it shows; empty for a flat terrain that lasts while the game runs");
		terrainClass.Property("size", [](const TerrainRef& r) { return r.Get().Size; },
			[](const TerrainRef& r, float v) { r.Get().Size = Detail::RangeValue("A Terrain's size", v, TerrainComponent::MinSize, TerrainComponent::MaxSize, "1 to 100000 meters"); },
			"Meters along each side");
		terrainClass.Property("cast_shadows", [](const TerrainRef& r) { return r.Get().CastShadows; }, [](const TerrainRef& r, bool v) { r.Get().CastShadows = v; }, "");
		terrainClass.Property("visible", [](const TerrainRef& r) { return r.Get().Visible; }, [](const TerrainRef& r, bool v) { r.Get().Visible = v; }, "");
		terrainClass.Property("collision", [](const TerrainRef& r) { return r.Get().Collision; }, [](const TerrainRef& r, bool v) { r.Get().Collision = v; },
			"Whether bodies and characters stand on it");
		terrainClass.ReadOnly("resolution", [](const TerrainRef& r) { return static_cast<int>(Detail::GetTerrainPlace(r, false).Data->GetResolution()); },
			"Cells along each side; its grid has one more height than that along each side");
		terrainClass.Method("height_at", [](const TerrainRef& r, const glm::vec3& position)
			{
				const Detail::TerrainPlace place = Detail::GetTerrainPlace(r, false);
				const glm::vec2 grid = place.ToGrid(position);
				const float local = place.Data->SampleHeight(grid.x, grid.y);
				const glm::vec3 localPoint((grid.x * place.CellSize) - place.Component->Size * 0.5f, local, (grid.y * place.CellSize) - place.Component->Size * 0.5f);
				return (place.World * glm::vec4(localPoint, 1.0f)).y;
			}, "The ground's height (world y) under a world position (its y is ignored); past an edge, the edge's", Arg("position"));
		terrainClass.Method("normal_at", [](const TerrainRef& r, const glm::vec3& position)
			{
				const Detail::TerrainPlace place = Detail::GetTerrainPlace(r, false);
				const glm::vec2 grid = glm::clamp(glm::round(place.ToGrid(position)), glm::vec2(0.0f), glm::vec2(static_cast<float>(place.Data->GetResolution())));
				const glm::vec3 normal = place.Data->SampleNormal(static_cast<uint32_t>(grid.x), static_cast<uint32_t>(grid.y), place.CellSize);
				return glm::normalize(glm::transpose(glm::inverse(glm::mat3(place.World))) * normal);
			}, "The ground's up direction (world space) at the height nearest a world position", Arg("position"));
		terrainClass.Method("sculpt", [](const TerrainRef& r, const glm::vec3& position, float radius, float amount)
			{
				const Detail::TerrainPlace place = Detail::GetTerrainPlace(r, true);
				place.Data->ApplyBrush(TerrainBrush::Raise, place.ToGrid(position), place.ToSamples(radius), place.ToLocalHeight(amount));
			}, "Raises the ground by 'amount' meters at a world position, less towards 'radius' meters out (a negative amount lowers it)",
			Arg("position"), Arg("radius"), Arg("amount"));
		terrainClass.Method("smooth", [](const TerrainRef& r, const glm::vec3& position, float radius, float strength)
			{
				const Detail::TerrainPlace place = Detail::GetTerrainPlace(r, true);
				place.Data->ApplyBrush(TerrainBrush::Smooth, place.ToGrid(position), place.ToSamples(radius), strength);
			}, "Evens out bumps within 'radius' meters, 'strength' (0 to 1) of the way at the center", Arg("position"), Arg("radius"), Arg("strength", 0.5f));
		terrainClass.Method("flatten", [](const TerrainRef& r, const glm::vec3& position, float radius, float height, float strength)
			{
				const Detail::TerrainPlace place = Detail::GetTerrainPlace(r, true);
				const float local = (glm::inverse(place.World) * glm::vec4(position.x, height, position.z, 1.0f)).y;
				place.Data->ApplyBrush(TerrainBrush::Flatten, place.ToGrid(position), place.ToSamples(radius), strength, local);
			}, "Moves the ground within 'radius' meters towards a world height, 'strength' (0 to 1) of the way at the center",
			Arg("position"), Arg("radius"), Arg("height"), Arg("strength", 1.0f));
		terrainClass.Method("paint", [](const TerrainRef& r, ScriptPosition layer, const glm::vec3& position, float radius, float strength)
			{
				Detail::TerrainLayerAt(r, layer.Value);
				const Detail::TerrainPlace place = Detail::GetTerrainPlace(r, true);
				place.Data->Paint(static_cast<uint32_t>(layer.Value), place.ToGrid(position), place.ToSamples(radius), strength);
			}, "Paints a layer (its number, the first is {first}) within 'radius' meters of a world position, 'strength' (0 to 1) of the way at the center",
			Arg("layer"), Arg("position"), Arg("radius"), Arg("strength", 1.0f));
		terrainClass.Method("set_hole", [](const TerrainRef& r, const glm::vec3& position, float radius, bool hole)
			{
				const Detail::TerrainPlace place = Detail::GetTerrainPlace(r, true);
				place.Data->SetHoles(place.ToGrid(position), place.ToSamples(radius), hole);
			}, "Cuts a hole (or fills one, hole=False) in every cell within 'radius' meters: nothing is drawn there and nothing stands on it",
			Arg("position"), Arg("radius"), Arg("hole", true));
		terrainClass.Method("grid_height", [](const TerrainRef& r, int column, int row)
			{
				const Detail::TerrainPlace place = Detail::GetTerrainPlace(r, false);
				return place.Data->GetHeight(Detail::TerrainGridIndex(place, column, "column"), Detail::TerrainGridIndex(place, row, "row"));
			}, "The height (meters, on the terrain's own scale) of one grid point; column and row are from 0 to 'resolution'",
			Arg("column"), Arg("row"));
		terrainClass.Method("set_grid_height", [](const TerrainRef& r, int column, int row, float height)
			{
				const Detail::TerrainPlace place = Detail::GetTerrainPlace(r, true);
				place.Data->SetHeight(Detail::TerrainGridIndex(place, column, "column"), Detail::TerrainGridIndex(place, row, "row"),
					Detail::RangeValue("A Terrain's height", height, -100000.0f, 100000.0f, "-100000 to 100000 meters"));
			}, "Sets one grid point's height, for making ground from code (column and row from 0 to 'resolution')",
			Arg("column"), Arg("row"), Arg("height"));
		terrainClass.ReadOnly("layer_count", [](const TerrainRef& r) { return static_cast<int>(r.Get().Layers.size()); }, "How many texture layers it has (up to 8)");
		terrainClass.Method("add_layer", [](const TerrainRef& r, const std::string& albedo, const ColorValue& tint, float tileSize, const std::string& normal)
			{
				std::vector<TerrainLayer>& layers = r.Get().Layers;
				if (layers.size() >= TerrainComponent::MaxLayers)
					throw ScriptValueError("A Terrain has at most " + std::to_string(TerrainComponent::MaxLayers) + " layers");
				TerrainLayer layer;
				layer.AlbedoPath = albedo;
				layer.NormalPath = normal;
				layer.Tint = glm::vec3(Detail::EffectColor("Terrain", "add_layer's tint", tint));
				layer.TileSize = Detail::RangeValue("A Terrain layer's tile_size", tileSize, 0.01f, 100000.0f, "0.01 to 100000 meters");
				layers.push_back(std::move(layer));
				return ScriptPosition { static_cast<int>(layers.size() - 1) };
			}, "Adds a texture layer (an image, or just a tint) whose textures repeat every 'tile_size' meters; returns its number for paint() (the first is {first})",
			Arg("albedo", std::string()), Arg("tint", ColorValue {}), Arg("tile_size", 4.0f), Arg("normal", std::string()));
		terrainClass.Method("set_layer", [](const TerrainRef& r, ScriptPosition index, const std::string& albedo, const ColorValue& tint, float tileSize, const std::string& normal)
			{
				TerrainLayer& layer = Detail::TerrainLayerAt(r, index.Value);
				layer.AlbedoPath = albedo;
				layer.NormalPath = normal;
				layer.Tint = glm::vec3(Detail::EffectColor("Terrain", "set_layer's tint", tint));
				layer.TileSize = Detail::RangeValue("A Terrain layer's tile_size", tileSize, 0.01f, 100000.0f, "0.01 to 100000 meters");
			}, "Changes layer 'index''s image, tint, tile size and normal map",
			Arg("index"), Arg("albedo", std::string()), Arg("tint", ColorValue {}), Arg("tile_size", 4.0f), Arg("normal", std::string()));
		terrainClass.Method("layer_albedo", [](const TerrainRef& r, ScriptPosition index) { return Detail::TerrainLayerAt(r, index.Value).AlbedoPath; }, "Layer 'index''s image", Arg("index"));
		terrainClass.Method("layer_tint", [](const TerrainRef& r, ScriptPosition index) { return ColorValue { glm::vec4(Detail::TerrainLayerAt(r, index.Value).Tint, 1.0f) }; },
			"Layer 'index''s tint", Arg("index"));
		terrainClass.Method("layer_tile_size", [](const TerrainRef& r, ScriptPosition index) { return Detail::TerrainLayerAt(r, index.Value).TileSize; },
			"Meters one repeat of layer 'index''s textures covers", Arg("index"));
		terrainClass.Method("remove_layer", [](const TerrainRef& r, ScriptPosition index)
			{
				Detail::TerrainLayerAt(r, index.Value);
				std::vector<TerrainLayer>& layers = r.Get().Layers;
				layers.erase(layers.begin() + index.Value);
			}, "Removes layer 'index'; the layers after it move down one, and what was painted with them shows the next one's paint", Arg("index"));
		terrainClass.Method("save", [](const TerrainRef& r)
			{
				Entity owner = r.GetEntity();
				if (owner.GetScene()->IsRunning())
					throw ScriptValueError("A Terrain can't be saved while the game runs: changes made in play stay in play");
				const std::string& path = r.Get().TerrainPath;
				if (path.empty())
					throw ScriptValueError("This Terrain has no .bterrain file to save to; set 'terrain' to one first");
				// A scene file can name any path, so it's checked here too, not only when a script sets it.
				Detail::RequireProjectPath(path, "A Terrain's file");
				owner.GetScene()->GetTerrainData(owner);
				if (!AssetManager::SaveTerrain(r.Get().RuntimeData, path))
					throw ScriptValueError("The terrain could not be saved to '" + path + "'");
			}, "Saves its shape, paint and holes to its .bterrain file (in the editor, not while the game runs)");
		terrainClass.Method("create_file", [](const TerrainRef& r, const std::string& path, int resolution)
			{
				Entity owner = r.GetEntity();
				if (owner.GetScene()->IsRunning())
					throw ScriptValueError("A terrain file can't be made while the game runs");
				Detail::RequireProjectPath(path, "A terrain file");
				if (AssetManager::GetAssetType(path) != AssetType::Terrain)
					throw ScriptValueError("A terrain file's name ends in .bterrain, not '" + path + "'");
				const int clamped = static_cast<int>(Detail::RangeValue("A terrain's resolution", static_cast<float>(resolution),
					static_cast<float>(TerrainData::c_MinResolution), static_cast<float>(TerrainData::c_MaxResolution), "16 to 4096"));
				if (!AssetManager::SaveTerrain(CreateRef<TerrainData>(static_cast<uint32_t>(clamped)), path))
					throw ScriptValueError("The terrain file '" + path + "' could not be written");
				r.Get().TerrainPath = path;
			}, "Makes a new flat .bterrain file (cells along a side: 16 to 4096) and shows it (in the editor, not while the game runs)",
			Arg("path"), Arg("resolution", static_cast<int>(TerrainData::c_DefaultResolution)));

		auto voxelClass = api.template Class<VoxelTerrainRef>("VoxelTerrain",
			"Ground made of voxels, centered on the entity across x and z with its bottom at the entity: each voxel is a "
			"material (numbered from 1 in the materials list) or air (0), drawn as blocks or as a smooth surface. Scripts dig, "
			"fill and damage it; it collides as static ground without a RigidBody. Positions are in the world; changes made "
			"while the game runs stay in the running game");
		voxelClass.Property("voxels", [](const VoxelTerrainRef& r) { return r.Get().VoxelPath; },
			[](const VoxelTerrainRef& r, const std::string& v)
			{
				// save() writes back to this file, so it has to be one in the project.
				if (!v.empty())
					Detail::RequireProjectPath(v, "A voxel terrain file");
				if (!v.empty() && AssetManager::GetAssetType(v) != AssetType::Voxels)
					throw ScriptValueError("A voxel terrain file's name ends in .bvoxel, not '" + v + "'");
				r.Get().VoxelPath = v;
			}, "The .bvoxel file it shows; empty for a grid of its own (a floor a quarter of its height deep) that lasts while the game runs");
		voxelClass.Property("grid_size", [](const VoxelTerrainRef& r) { return glm::vec3(Detail::GetVoxelPlace(r, false).Data->GetSize()); },
			[](const VoxelTerrainRef& r, const glm::vec3& v)
			{
				const glm::ivec3 size = glm::ivec3(glm::round(v));
				if (glm::any(glm::lessThan(size, glm::ivec3(1))) || glm::any(glm::greaterThan(size, VoxelData::c_MaxSize)))
					throw ScriptValueError("A Voxel Terrain's grid is 1 to 512 voxels across, 1 to 256 high and 1 to 512 deep");
				if (!r.Get().VoxelPath.empty())
					throw ScriptValueError("This Voxel Terrain's grid comes from its .bvoxel file; set grid_size only without one");
				if (r.GetEntity().GetScene()->IsRunning())
					throw ScriptValueError("A Voxel Terrain's grid size can't change while the game runs");
				r.Get().Size = size;
			}, "Voxels along x, y (up) and z; set it (in the editor) only for a terrain without a .bvoxel file");
		voxelClass.Property("voxel_size", [](const VoxelTerrainRef& r) { return r.Get().VoxelSize; },
			[](const VoxelTerrainRef& r, float v)
			{
				r.Get().VoxelSize = Detail::RangeValue("A Voxel Terrain's voxel_size", v, VoxelTerrainComponent::MinVoxelSize, VoxelTerrainComponent::MaxVoxelSize, "0.05 to 100 meters");
			}, "Meters along each side of a voxel");
		voxelClass.Property("style", [](const VoxelTerrainRef& r) { return std::string(r.Get().Style == VoxelStyle::Smooth ? "smooth" : "blocky"); },
			[](const VoxelTerrainRef& r, const std::string& v)
			{
				if (v != "blocky" && v != "smooth")
					throw ScriptValueError("A Voxel Terrain's style is \"blocky\" or \"smooth\", not '" + v + "'");
				r.Get().Style = v == "smooth" ? VoxelStyle::Smooth : VoxelStyle::Blocky;
			}, "How it's drawn: \"blocky\" (every voxel a cube) or \"smooth\" (a rounded surface through the voxels)");
		voxelClass.Property("cast_shadows", [](const VoxelTerrainRef& r) { return r.Get().CastShadows; }, [](const VoxelTerrainRef& r, bool v) { r.Get().CastShadows = v; }, "");
		voxelClass.Property("visible", [](const VoxelTerrainRef& r) { return r.Get().Visible; }, [](const VoxelTerrainRef& r, bool v) { r.Get().Visible = v; }, "");
		voxelClass.Property("collision", [](const VoxelTerrainRef& r) { return r.Get().Collision; }, [](const VoxelTerrainRef& r, bool v) { r.Get().Collision = v; },
			"Whether bodies and characters stand on it");
		voxelClass.Property("nav_rebuild", [](const VoxelTerrainRef& r) { return r.Get().NavRebuild; },
			[](const VoxelTerrainRef& r, bool v) { r.Get().NavRebuild = v; },
			"While the game runs, whether the navmesh under the voxels it changes bakes again once digging pauses (in a scene with a navmesh)");
		voxelClass.Property("debris_amount", [](const VoxelTerrainRef& r) { return r.Get().DebrisAmount; },
			[](const VoxelTerrainRef& r, float v) { r.Get().DebrisAmount = Detail::RangeValue("debris_amount", v, 0.0f, VoxelTerrainComponent::MaxDebrisAmount, "0 to 16"); },
			"Debris chunks for each voxel scripts dig out while the game runs: 0 for none");
		voxelClass.Property("debris_size", [](const VoxelTerrainRef& r) { return r.Get().DebrisSize; },
			[](const VoxelTerrainRef& r, float v)
			{
				r.Get().DebrisSize = Detail::RangeValue("debris_size", v, VoxelTerrainComponent::MinDebrisSize, VoxelTerrainComponent::MaxDebrisSize, "0.01 to 10 meters");
			}, "How big each debris chunk is, meters across");
		voxelClass.Property("debris_lifetime", [](const VoxelTerrainRef& r) { return r.Get().DebrisLifetime; },
			[](const VoxelTerrainRef& r, float v)
			{
				r.Get().DebrisLifetime = Detail::RangeValue("debris_lifetime", v, VoxelTerrainComponent::MinDebrisLifetime,
					VoxelTerrainComponent::MaxDebrisLifetime, "0.1 to 60 seconds");
			}, "Seconds a debris chunk lasts");
		voxelClass.Method("debris_mesh", [](const VoxelTerrainRef& r, int number)
			{
				return r.Get().Materials[Detail::RequireVoxelMaterial(r, number) - 1].DebrisMesh;
			}, "The model material 'material's debris chunks are; empty: small cubes of its look", Arg("material"));
		voxelClass.Method("set_debris_mesh", [](const VoxelTerrainRef& r, int number, const std::string& mesh)
			{
				r.Get().Materials[Detail::RequireVoxelMaterial(r, number) - 1].DebrisMesh = mesh;
			}, "Makes material 'material's debris chunks this model (a .glb or .gltf); empty for small cubes of its look",
			Arg("material"), Arg("mesh"));
		voxelClass.Method("rebuild_navmesh", [](const VoxelTerrainRef& r, const std::optional<glm::vec3>& corner, const std::optional<glm::vec3>& other)
			{
				Entity owner = r.GetEntity();
				if (corner.has_value() != other.has_value())
					throw ScriptValueError("rebuild_navmesh takes two corners, or none for the whole terrain");
				std::optional<AABB> area;
				if (corner)
				{
					area = AABB {};
					area->Expand(*corner);
					area->Expand(*other);
				}
				std::string error;
				if (!owner.GetScene()->RebuildVoxelNavigation(owner, area, error))
					throw ScriptValueError("The navmesh couldn't be baked there: " + error);
			}, "Bakes the navmesh again under the box between two world corners, or under the whole terrain without them, now "
			"(on the job system's workers: the new navmesh takes over a few frames later)", Arg("corner", std::optional<glm::vec3>()),
			Arg("other", std::optional<glm::vec3>()));
		voxelClass.ReadOnly("material_count", [](const VoxelTerrainRef& r) { return static_cast<int>(r.Get().Materials.size()); },
			"How many materials it has; their numbers are 1 to this");
		voxelClass.Method("add_material", [](const VoxelTerrainRef& r, const std::string& name, const ColorValue& color, const std::string& top,
			const std::string& side, const std::string& bottom, int hits)
			{
				std::vector<VoxelMaterial>& materials = r.Get().Materials;
				if (materials.size() >= VoxelMaterial::MaxMaterials)
					throw ScriptValueError("A Voxel Terrain has at most 255 materials");
				VoxelMaterial added;
				added.Name = name;
				added.Color = glm::vec3(Detail::EffectColor("VoxelTerrain", "add_material's color", color));
				added.TopTexture = top;
				added.SideTexture = side;
				added.BottomTexture = bottom;
				added.Hits = static_cast<int>(Detail::RangeValue("A voxel material's hits", static_cast<float>(hits), 1.0f, static_cast<float>(VoxelMaterial::MaxHits), "1 to 255"));
				materials.push_back(std::move(added));
				return static_cast<int>(materials.size());
			}, "Adds a material and returns its number. Its color tints the textures; 'top' shows on surfaces facing up, 'side' "
			"on the sides (empty: the top's) and 'bottom' underneath (empty: the side's); 'hits' is how much damage breaks one of its voxels",
			Arg("name"), Arg("color", ColorValue {}), Arg("top", std::string()), Arg("side", std::string()), Arg("bottom", std::string()), Arg("hits", 1));
		voxelClass.Method("material_number", [](const VoxelTerrainRef& r, const std::string& name)
			{
				const std::vector<VoxelMaterial>& materials = r.Get().Materials;
				for (size_t i = 0; i < materials.size(); i++)
					if (materials[i].Name == name)
						return static_cast<int>(i + 1);
				return 0;
			}, "The number of the material with this name, or 0 when there's none", Arg("name"));
		voxelClass.Method("material_name", [](const VoxelTerrainRef& r, int number)
			{
				return r.Get().Materials[Detail::RequireVoxelMaterial(r, number) - 1].Name;
			}, "The name of material 'material'", Arg("material"));
		voxelClass.Method("get_voxel", [](const VoxelTerrainRef& r, const glm::vec3& position)
			{
				const Detail::VoxelPlace place = Detail::GetVoxelPlace(r, false);
				return static_cast<int>(place.Data->Get(place.VoxelAt(position)).Material);
			}, "The material of the voxel at a world position: 0 for air, and outside the grid", Arg("position"));
		voxelClass.Method("set_voxel", [](const VoxelTerrainRef& r, const glm::vec3& position, int number)
			{
				const uint8_t chosen = number == 0 ? uint8_t(0) : Detail::RequireVoxelMaterial(r, number);
				const Detail::VoxelPlace place = Detail::GetVoxelPlace(r, true);
				return place.Data->Set(place.VoxelAt(position), { chosen, static_cast<uint8_t>(chosen == 0 ? 0 : 255) });
			}, "Makes the voxel at a world position a material (0 for air), whole; False outside the grid", Arg("position"), Arg("material"));
		voxelClass.Method("fill_sphere", [](const VoxelTerrainRef& r, const glm::vec3& position, float radius, int number)
			{
				const uint8_t chosen = Detail::RequireVoxelMaterial(r, number);
				const Detail::VoxelPlace place = Detail::GetVoxelPlace(r, true);
				return !place.Data->SetSphere(place.ToGrid(position), place.ToVoxels(Detail::RequireVoxelRadius(radius)), chosen,
					place.Component->Style == VoxelStyle::Smooth).IsEmpty();
			}, "Fills a ball of 'radius' meters with a material (a smooth terrain gets a round surface); True when any voxel changed",
			Arg("position"), Arg("radius"), Arg("material"));
		voxelClass.Method("dig_sphere", [](const VoxelTerrainRef& r, const glm::vec3& position, float radius, const std::optional<float>& debris)
			{
				const Detail::VoxelPlace place = Detail::GetVoxelPlace(r, true);
				const glm::vec3 center = place.ToGrid(position);
				const float size = place.ToVoxels(Detail::RequireVoxelRadius(radius));
				auto before = Detail::SolidVoxels(*place.Data, Detail::BallReach(center, size));
				const bool changed = !place.Data->SetSphere(center, size, 0, place.Component->Style == VoxelStyle::Smooth).IsEmpty();
				Detail::DigDebris(place, std::move(before), debris);
				return changed;
			}, "Empties a ball of 'radius' meters; True when any voxel changed. While the game runs the voxels dug out make debris: "
			"'debris' chunks for each (0 to 16), or the terrain's debris_amount when left out",
			Arg("position"), Arg("radius"), Arg("debris", std::optional<float>()));
		voxelClass.Method("fill_box", [](const VoxelTerrainRef& r, const glm::vec3& corner, const glm::vec3& other, int number)
			{
				const uint8_t chosen = Detail::RequireVoxelMaterial(r, number);
				const Detail::VoxelPlace place = Detail::GetVoxelPlace(r, true);
				return !place.Data->SetBox(place.ToGrid(corner), place.ToGrid(other), chosen, place.Component->Style == VoxelStyle::Smooth).IsEmpty();
			}, "Fills the box between two world corners with a material; True when any voxel changed", Arg("corner"), Arg("other"), Arg("material"));
		voxelClass.Method("dig_box", [](const VoxelTerrainRef& r, const glm::vec3& corner, const glm::vec3& other, const std::optional<float>& debris)
			{
				const Detail::VoxelPlace place = Detail::GetVoxelPlace(r, true);
				const glm::vec3 a = place.ToGrid(corner), b = place.ToGrid(other);
				auto before = Detail::SolidVoxels(*place.Data,
					{ glm::ivec3(glm::floor(glm::min(a, b) - 1.0f)), glm::ivec3(glm::floor(glm::max(a, b) + 1.0f)) });
				const bool changed = !place.Data->SetBox(a, b, 0, place.Component->Style == VoxelStyle::Smooth).IsEmpty();
				Detail::DigDebris(place, std::move(before), debris);
				return changed;
			}, "Empties the box between two world corners; True when any voxel changed. Debris as for dig_sphere",
			Arg("corner"), Arg("other"), Arg("debris", std::optional<float>()));
		voxelClass.Method("damage", [](const VoxelTerrainRef& r, const glm::vec3& position, int amount, const std::optional<float>& debris)
			{
				const Detail::VoxelPlace place = Detail::GetVoxelPlace(r, true);
				const glm::ivec3 voxel = place.VoxelAt(position);
				const Voxel here = place.Data->Get(voxel);
				const VoxelMaterial* kind = place.Component->GetMaterial(here.Material);
				if (!kind || amount <= 0)
					return false;
				const int taken = place.Data->GetDamage(voxel) + amount;
				if (taken >= kind->Hits)
				{
					place.Data->Set(voxel, {});
					Detail::DigDebris(place, { { voxel, here.Material } }, debris);
					return true;
				}
				place.Data->SetDamage(voxel, static_cast<uint8_t>(taken));
				return false;
			}, "Hits the voxel at a world position 'amount' times; it breaks (becomes air) once its material's hits are used up. "
			"True when it broke; a voxel that breaks while the game runs makes debris, as for dig_sphere",
			Arg("position"), Arg("amount", 1), Arg("debris", std::optional<float>()));
		voxelClass.Method("hits_left", [](const VoxelTerrainRef& r, const glm::vec3& position)
			{
				const Detail::VoxelPlace place = Detail::GetVoxelPlace(r, false);
				const glm::ivec3 voxel = place.VoxelAt(position);
				const VoxelMaterial* kind = place.Component->GetMaterial(place.Data->Get(voxel).Material);
				return kind ? std::max(0, kind->Hits - place.Data->GetDamage(voxel)) : 0;
			}, "How many more hits break the voxel at a world position (0 for air)", Arg("position"));
		voxelClass.Method("voxel_center", [](const VoxelTerrainRef& r, const glm::vec3& position)
			{
				const Detail::VoxelPlace place = Detail::GetVoxelPlace(r, false);
				return place.ToWorld(glm::vec3(place.VoxelAt(position)) + 0.5f);
			}, "The world position of the middle of the voxel at a world position", Arg("position"));
		voxelClass.Method("generate", [](const VoxelTerrainRef& r, int seed, float hillHeight, float bumpiness, float caves, int topDepth, int middleDepth)
			{
				if (seed < 0)
					throw ScriptValueError("A seed is 0 or more, not " + std::to_string(seed));
				VoxelGenerateSettings settings;
				settings.Seed = static_cast<uint32_t>(seed);
				settings.HillHeight = Detail::RangeValue("Hill height", hillHeight, 0.0f, VoxelGenerateSettings::MaxHillHeight, "0 to 256 voxels");
				settings.Bumpiness = Detail::RangeValue("Bumpiness", bumpiness, 0.0f, 1.0f, "0 to 1");
				settings.Caves = Detail::RangeValue("Caves", caves, 0.0f, 1.0f, "0 to 1");
				settings.TopDepth = static_cast<int>(Detail::RangeValue("The top layer's depth", static_cast<float>(topDepth), 0.0f,
					static_cast<float>(VoxelGenerateSettings::MaxLayerDepth), "0 to 64 voxels"));
				settings.MiddleDepth = static_cast<int>(Detail::RangeValue("The middle layer's depth", static_cast<float>(middleDepth), 0.0f,
					static_cast<float>(VoxelGenerateSettings::MaxLayerDepth), "0 to 64 voxels"));
				const Detail::VoxelPlace place = Detail::GetVoxelPlace(r, true);
				VoxelGenerator::Generate(*place.Data, settings, static_cast<int>(place.Component->Materials.size()),
					place.Component->Style == VoxelStyle::Smooth);
			}, "Fills the whole grid with hills from a seed (the same seed gives the same land): 'hill_height' voxels from valley to top, "
			"'bumpiness' 0 (long, gentle hills) to 1 (small, rough ones), 'caves' 0 (none) to 1 (much of the stone hollow), and layers of "
			"materials 1 (top_depth voxels deep), 2 (middle_depth deep) and 3 below; every voxel's damage is cleared",
			Arg("seed"), Arg("hill_height", 8.0f), Arg("bumpiness", 0.5f), Arg("caves", 0.3), Arg("top_depth", 1), Arg("middle_depth", 3));
		voxelClass.ReadOnly("solid_count", [](const VoxelTerrainRef& r) { return static_cast<int>(Detail::GetVoxelPlace(r, false).Data->CountSolid()); },
			"How many voxels aren't air");
		voxelClass.Method("save", [](const VoxelTerrainRef& r)
			{
				Entity owner = r.GetEntity();
				if (owner.GetScene()->IsRunning())
					throw ScriptValueError("A Voxel Terrain can't be saved while the game runs: changes made in play stay in play");
				const std::string& path = r.Get().VoxelPath;
				if (path.empty())
					throw ScriptValueError("This Voxel Terrain has no .bvoxel file to save to; use create_file first");
				// A scene file can name any path, so it's checked here too, not only when a script sets it.
				Detail::RequireProjectPath(path, "A voxel terrain file");
				owner.GetScene()->GetVoxelData(owner);
				if (!AssetManager::SaveVoxels(r.Get().RuntimeData, path))
					throw ScriptValueError("The voxel terrain could not be saved to '" + path + "'");
			}, "Saves its voxels to its .bvoxel file (in the editor, not while the game runs)");
		voxelClass.Method("create_file", [](const VoxelTerrainRef& r, const std::string& path)
			{
				Entity owner = r.GetEntity();
				if (owner.GetScene()->IsRunning())
					throw ScriptValueError("A voxel terrain file can't be made while the game runs");
				Detail::RequireProjectPath(path, "A voxel terrain file");
				if (AssetManager::GetAssetType(path) != AssetType::Voxels)
					throw ScriptValueError("A voxel terrain file's name ends in .bvoxel, not '" + path + "'");
				// The voxels it shows now go into the file, so building a terrain from code and keeping it is one step.
				const Ref<VoxelData> current = owner.GetScene()->GetVoxelData(owner)->Clone();
				if (!AssetManager::SaveVoxels(current, path))
					throw ScriptValueError("The voxel terrain file '" + path + "' could not be written");
				r.Get().VoxelPath = path;
			}, "Saves the voxels it shows now to a new .bvoxel file and shows that file from then on (in the editor, not while the game runs)",
			Arg("path"));

		auto meshRenderer = api.template Class<MeshRendererRef>("MeshRenderer", "Draws a mesh (glTF file or Builtin/Cube, Sphere, Plane, Capsule, Cylinder, Cone, Quad)");
		meshRenderer.Property("mesh", [](const MeshRendererRef& r) { return r.Get().MeshPath; }, [](const MeshRendererRef& r, const std::string& v) { r.Get().MeshPath = v; }, "");
		meshRenderer.Property("material", [](const MeshRendererRef& r) { return r.Get().MaterialPath; },
			[](const MeshRendererRef& r, const MaterialAssignment& v)
			{
				if (!v)
					r.Get().MaterialPath.clear();
				else if (const ScriptMaterial* m = std::get_if<ScriptMaterial>(&*v))
					r.Get().MaterialPath = m->Path;
				else
					r.Get().MaterialPath = std::get<std::string>(*v);
			}, "Material path (.bmat or runtime material); None uses the mesh's own materials");
		meshRenderer.Property("color", [](const MeshRendererRef& r)
			{
				const MeshRendererComponent& c = r.Get();
				if (!c.MaterialPath.empty())
				{
					// This entity's color for its material, or the material's own.
					if (c.OverrideColor)
						return ColorValue { *c.OverrideColor };
					const Ref<Material> assigned = c.RuntimeMaterial ? c.RuntimeMaterial : AssetManager::GetMaterial(c.MaterialPath);
					return ColorValue { assigned ? assigned->GetProperties().AlbedoColor : glm::vec4(1.0f) };
				}
				// The color the mesh's first material is drawn in: this entity's own (the Inspector's Color) or the mesh's.
				if (const Ref<Mesh> mesh = Detail::LoadMesh(c))
				{
					const std::vector<Ref<Material>> used = mesh->GetUsedMaterials();
					if (!used.empty())
					{
						if (const glm::vec4* own = c.FindMaterialColor(used.front()->GetName()))
							return ColorValue { *own };
						return ColorValue { used.front()->GetProperties().AlbedoColor };
					}
				}
				if (const glm::vec4* own = c.FindMaterialColor("Default"))
					return ColorValue { *own };
				return ColorValue { glm::vec4(1.0f) };
			},
			[](const MeshRendererRef& r, const ColorValue& v)
			{
				// Kept in the component, so it is saved with the scene; other entities keep their colors.
				MeshRendererComponent& c = r.Get();
				if (!c.MaterialPath.empty())
				{
					c.OverrideColor = v.Value;
					return;
				}
				std::vector<std::string> names = Detail::MeshMaterialNames(r);
				// Built-in shapes have one material, "Default", even where the shape can't be made (no GPU).
				if (names.empty() && AssetManager::IsBuiltinPath(c.MeshPath))
					names.push_back("Default");
				if (names.empty())
					throw ScriptValueError("The mesh of '" + r.GetEntity().GetName() + "' ('" + c.MeshPath
						+ "') isn't loaded, so it has no materials to color");
				for (const std::string& name : names)
				{
					auto it = std::find_if(c.MaterialColors.begin(), c.MaterialColors.end(), [&name](const MeshMaterialColor& entry) { return entry.Material == name; });
					if (it != c.MaterialColors.end())
						it->Color = v.Value;
					else if (c.MaterialColors.size() < MeshRendererComponent::MaxMaterialColors)
						c.MaterialColors.push_back({ name, v.Value });
				}
			}, "This entity's color (still multiplied by textures); other entities with the same mesh or material keep theirs. "
			"Saved with the scene. With a material set, it colors that material; without one, every material of the mesh "
			"(set_material_color colors one)");
		meshRenderer.ReadOnly("material_names", [](const MeshRendererRef& r) { return Detail::MeshMaterialNames(r); },
			"The names of the mesh's own materials, for set_material_color");
		meshRenderer.Method("set_material_color", [](const MeshRendererRef& r, const std::string& name, const std::optional<ColorValue>& color)
			{
				Detail::RequireMeshMaterial(r, name);
				MeshRendererComponent& c = r.Get();
				auto it = std::find_if(c.MaterialColors.begin(), c.MaterialColors.end(), [&name](const MeshMaterialColor& entry) { return entry.Material == name; });
				if (!color)
				{
					if (it != c.MaterialColors.end())
						c.MaterialColors.erase(it);
				}
				else if (it != c.MaterialColors.end())
					it->Color = color->Value;
				else
					c.MaterialColors.push_back({ name, color->Value });
			}, "Colors one of the mesh's own materials (by name, see material_names) for this entity only: the mesh's other materials, "
			"and other entities with the mesh, keep theirs. Saved with the scene. None gives it back the mesh's color. Unused while material is set",
			Arg("material"), Arg("color"));
		meshRenderer.Method("material_color", [](const MeshRendererRef& r, const std::string& name)
			{
				const Ref<Material> meshMaterial = Detail::RequireMeshMaterial(r, name);
				if (const glm::vec4* color = r.Get().FindMaterialColor(name))
					return ColorValue { *color };
				return ColorValue { meshMaterial->GetProperties().AlbedoColor };
			}, "The color one of the mesh's own materials has on this entity: its set_material_color color, or the mesh's", Arg("material"));
		meshRenderer.ReadOnly("part_names", [](const MeshRendererRef& r) { return Detail::MeshPartNames(r); },
			"The names of the mesh's pieces (its glTF nodes: \"Sword\", \"Helmet\"), for hide_part");
		meshRenderer.Method("hide_part", [](const MeshRendererRef& r, const std::string& name)
			{
				Detail::RequireMeshPart(r, name);
				MeshRendererComponent& c = r.Get();
				if (!c.IsPartHidden(name) && c.HiddenParts.size() < MeshRendererComponent::MaxHiddenParts)
					c.HiddenParts.push_back(name);
			}, "Stops drawing one piece of the mesh (by name, see part_names) on this entity only; other entities with the mesh still draw it. "
			"Saved with the scene", Arg("part"));
		meshRenderer.Method("show_part", [](const MeshRendererRef& r, const std::string& name)
			{
				Detail::RequireMeshPart(r, name);
				std::erase(r.Get().HiddenParts, name);
			}, "Draws a piece hide_part hid again", Arg("part"));
		meshRenderer.Method("is_part_visible", [](const MeshRendererRef& r, const std::string& name)
			{
				Detail::RequireMeshPart(r, name);
				return !r.Get().IsPartHidden(name);
			}, "Whether one piece of the mesh is drawn on this entity (visible can still hide the whole mesh)", Arg("part"));
		meshRenderer.Property("cast_shadows", [](const MeshRendererRef& r) { return r.Get().CastShadows; }, [](const MeshRendererRef& r, bool v) { r.Get().CastShadows = v; }, "");
		meshRenderer.Property("visible", [](const MeshRendererRef& r) { return r.Get().Visible; }, [](const MeshRendererRef& r, bool v) { r.Get().Visible = v; }, "");

		auto camera = api.template Class<CameraRef>("Camera", "");
		camera.Property("projection", [](const CameraRef& r) { return std::string(r.Get().Projection == ProjectionType::Orthographic ? "Orthographic" : "Perspective"); },
			[](const CameraRef& r, const std::string& v)
			{
				if (v != "Perspective" && v != "Orthographic")
					throw ScriptValueError("A camera's projection is \"Perspective\" or \"Orthographic\", not '" + v + "'");
				r.Get().Projection = v == "Orthographic" ? ProjectionType::Orthographic : ProjectionType::Perspective;
			}, "\"Perspective\" or \"Orthographic\"");
		camera.Property("fov", [](const CameraRef& r) { return glm::degrees(r.Get().FieldOfView); },
			[](const CameraRef& r, float v) { r.Get().FieldOfView = glm::radians(std::clamp(v, 1.0f, 179.0f)); }, "Vertical field of view in degrees");
		camera.Property("orthographic_size", [](const CameraRef& r) { return r.Get().OrthographicSize; }, [](const CameraRef& r, float v) { r.Get().OrthographicSize = std::max(v, 0.001f); }, "");
		camera.Property("near_clip", [](const CameraRef& r) { return r.Get().NearClip; }, [](const CameraRef& r, float v) { r.Get().NearClip = std::max(v, 0.0001f); }, "");
		camera.Property("far_clip", [](const CameraRef& r) { return r.Get().FarClip; }, [](const CameraRef& r, float v) { r.Get().FarClip = v; }, "");
		camera.Property("primary", [](const CameraRef& r) { return r.Get().Primary; }, [](const CameraRef& r, bool v) { r.Get().Primary = v; }, "");
		camera.Property("target_texture", [](const CameraRef& r) { return r.Get().TargetTexture; },
			[](const CameraRef& r, const std::string& v)
			{
				if (!v.empty() && !RuntimeTextures::CheckName(v).empty() && !RuntimeTextures::IsPath(v))
					throw ScriptValueError("A Camera's target_texture is a Texture's name or path (\"Runtime/Textures/Minimap.png\"), not '" + v + "'");
				r.Get().TargetTexture = v;
			},
			"A Texture's name or path: the camera draws its view into it every frame from the next one (a minimap, a screen, a "
			"mirror) instead of into the game's view. Empty for an ordinary camera");

		auto directionalLight = api.template Class<DirectionalLightRef>("DirectionalLight", "Sun-like light shining along the entity's forward (-Z)");
		directionalLight.Property("color", [](const DirectionalLightRef& r) { return r.Get().Color; }, [](const DirectionalLightRef& r, const glm::vec3& v) { r.Get().Color = v; }, "");
		directionalLight.Property("intensity", [](const DirectionalLightRef& r) { return r.Get().Intensity; }, [](const DirectionalLightRef& r, float v) { r.Get().Intensity = std::max(v, 0.0f); }, "");
		directionalLight.Property("cast_shadows", [](const DirectionalLightRef& r) { return r.Get().CastShadows; }, [](const DirectionalLightRef& r, bool v) { r.Get().CastShadows = v; }, "");

		auto pointLight = api.template Class<PointLightRef>("PointLight", "");
		pointLight.Property("color", [](const PointLightRef& r) { return r.Get().Color; }, [](const PointLightRef& r, const glm::vec3& v) { r.Get().Color = v; }, "");
		pointLight.Property("intensity", [](const PointLightRef& r) { return r.Get().Intensity; }, [](const PointLightRef& r, float v) { r.Get().Intensity = std::max(v, 0.0f); }, "");
		pointLight.Property("range", [](const PointLightRef& r) { return r.Get().Range; }, [](const PointLightRef& r, float v) { r.Get().Range = std::max(v, 0.01f); }, "");

		auto spotLight = api.template Class<SpotLightRef>("SpotLight", "Cone light shining along the entity's forward (-Z)");
		spotLight.Property("color", [](const SpotLightRef& r) { return r.Get().Color; }, [](const SpotLightRef& r, const glm::vec3& v) { r.Get().Color = v; }, "");
		spotLight.Property("intensity", [](const SpotLightRef& r) { return r.Get().Intensity; }, [](const SpotLightRef& r, float v) { r.Get().Intensity = std::max(v, 0.0f); }, "");
		spotLight.Property("range", [](const SpotLightRef& r) { return r.Get().Range; }, [](const SpotLightRef& r, float v) { r.Get().Range = std::max(v, 0.01f); }, "");
		spotLight.Property("inner_angle", [](const SpotLightRef& r) { return glm::degrees(r.Get().InnerAngle); }, [](const SpotLightRef& r, float v) { r.Get().InnerAngle = glm::radians(v); }, "Degrees");
		spotLight.Property("outer_angle", [](const SpotLightRef& r) { return glm::degrees(r.Get().OuterAngle); }, [](const SpotLightRef& r, float v) { r.Get().OuterAngle = glm::radians(v); }, "Degrees");

		auto areaLight = api.template Class<AreaLightRef>("AreaLight",
			"Light from a shape with a size: soft light and shaped highlights. Rectangles and disks shine along the entity's forward (-Z)");
		areaLight.Property("shape", [](const AreaLightRef& r) { return std::string(AreaLightShapeName(r.Get().Shape)); },
			[](const AreaLightRef& r, const std::string& v)
			{
				const std::optional<AreaLightShape> shape = AreaLightShapeFromName(v);
				if (!shape)
					throw ScriptValueError("An area light's shape is \"Rectangle\", \"Disk\", \"Sphere\" or \"Tube\", not '" + v + "'");
				r.Get().Shape = *shape;
			}, "\"Rectangle\", \"Disk\", \"Sphere\" or \"Tube\"");
		areaLight.Property("color", [](const AreaLightRef& r) { return r.Get().Color; }, [](const AreaLightRef& r, const glm::vec3& v) { r.Get().Color = v; }, "");
		areaLight.Property("intensity", [](const AreaLightRef& r) { return r.Get().Intensity; }, [](const AreaLightRef& r, float v) { r.Get().Intensity = std::max(v, 0.0f); },
			"From far away, as bright straight in front as a point light of this intensity");
		areaLight.Property("range", [](const AreaLightRef& r) { return r.Get().Range; }, [](const AreaLightRef& r, float v) { r.Get().Range = std::clamp(v, 0.01f, 1000.0f); }, "Meters");
		areaLight.Property("width", [](const AreaLightRef& r) { return r.Get().Width; }, [](const AreaLightRef& r, float v) { r.Get().Width = std::clamp(v, 0.001f, 1000.0f); },
			"Meters along the entity's X (rectangles)");
		areaLight.Property("height", [](const AreaLightRef& r) { return r.Get().Height; }, [](const AreaLightRef& r, float v) { r.Get().Height = std::clamp(v, 0.001f, 1000.0f); },
			"Meters along the entity's Y (rectangles)");
		areaLight.Property("radius", [](const AreaLightRef& r) { return r.Get().Radius; }, [](const AreaLightRef& r, float v) { r.Get().Radius = std::clamp(v, 0.001f, 1000.0f); },
			"Meters (disks, spheres, tubes)");
		areaLight.Property("length", [](const AreaLightRef& r) { return r.Get().Length; }, [](const AreaLightRef& r, float v) { r.Get().Length = std::clamp(v, 0.0f, 1000.0f); },
			"Meters of a tube's straight part, along the entity's X");
		areaLight.Property("two_sided", [](const AreaLightRef& r) { return r.Get().TwoSided; }, [](const AreaLightRef& r, bool v) { r.Get().TwoSided = v; },
			"Rectangles and disks shine from both faces");
		areaLight.Property("cast_shadows", [](const AreaLightRef& r) { return r.Get().CastShadows; }, [](const AreaLightRef& r, bool v) { r.Get().CastShadows = v; }, "");

		auto giVolume = api.template Class<GIVolumeRef>("GIVolume",
			"Baked global illumination: a box of light probes that lights everything inside it with light bounced off the "
			"surfaces around. Bake it in the editor (Inspector > Bake GI); changes here take effect at the next bake");
		giVolume.Property("size", [](const GIVolumeRef& r) { return r.Get().Size; },
			[](const GIVolumeRef& r, const glm::vec3& v)
			{
				if (!(std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z)))
					throw ScriptValueError("A GI volume's size needs ordinary numbers");
				r.Get().Size = glm::clamp(glm::abs(v), glm::vec3(0.1f), glm::vec3(10000.0f));
			}, "Meters along the entity's axes, times its scale");
		giVolume.Property("probe_spacing", [](const GIVolumeRef& r) { return r.Get().ProbeSpacing; },
			[](const GIVolumeRef& r, float v)
			{
				if (!std::isfinite(v))
					throw ScriptValueError("A GI volume's probe spacing needs an ordinary number of meters");
				r.Get().ProbeSpacing = std::clamp(v, 0.1f, 100.0f);
			}, "Meters between probes (kept from 0.1 to 100; at most 64 probes along each side)");
		giVolume.Property("bounces", [](const GIVolumeRef& r) { return static_cast<int>(r.Get().Bounces); },
			[](const GIVolumeRef& r, int v) { r.Get().Bounces = static_cast<uint32_t>(std::clamp(v, 1, static_cast<int>(GIVolumeComponent::c_MaxBounces))); },
			"Times light bounces off surfaces (1 to 4)");
		giVolume.Property("intensity", [](const GIVolumeRef& r) { return r.Get().Intensity; },
			[](const GIVolumeRef& r, float v) { r.Get().Intensity = std::isfinite(v) ? std::clamp(v, 0.0f, 100.0f) : 1.0f; },
			"How strong its bounced light is (1 as baked); takes effect right away");
		giVolume.Property("fade", [](const GIVolumeRef& r) { return r.Get().Fade; },
			[](const GIVolumeRef& r, float v) { r.Get().Fade = std::isfinite(v) ? std::clamp(v, 0.0f, 100.0f) : 0.5f; },
			"Meters outside the box over which its light blends into the sky's; takes effect right away");
		giVolume.ReadOnly("is_baked", [](const GIVolumeRef& r)
			{
				const Entity entity = r.GetEntity();
				const Ref<LightProbeData>& probes = entity.GetScene()->GetLightProbes();
				return probes && probes->Find(entity.GetUUID()) != nullptr;
			}, "Whether the scene has baked probes for this volume");

		auto reflectionProbe = api.template Class<ReflectionProbeRef>("ReflectionProbe",
			"A box whose surfaces reflect what was seen from its middle when baked, in place of the sky: a room's shiny floor "
			"shows the room. Baked in the editor with the GI Volumes (Inspector > Bake GI); size and box projection take effect "
			"at the next bake");
		reflectionProbe.Property("size", [](const ReflectionProbeRef& r) { return r.Get().Size; },
			[](const ReflectionProbeRef& r, const glm::vec3& v)
			{
				if (!(std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z)))
					throw ScriptValueError("A reflection probe's size needs ordinary numbers");
				r.Get().Size = glm::clamp(glm::abs(v), glm::vec3(0.1f), glm::vec3(10000.0f));
			}, "Meters along the entity's axes, times its scale");
		reflectionProbe.Property("box_projection", [](const ReflectionProbeRef& r) { return r.Get().BoxProjection; },
			[](const ReflectionProbeRef& r, bool v) { r.Get().BoxProjection = v; },
			"Reflections line up with the box's walls, as in a room (True), or are drawn as if far away (False); takes effect right away");
		reflectionProbe.Property("intensity", [](const ReflectionProbeRef& r) { return r.Get().Intensity; },
			[](const ReflectionProbeRef& r, float v) { r.Get().Intensity = std::isfinite(v) ? std::clamp(v, 0.0f, 100.0f) : 1.0f; },
			"How bright its reflections are (1 as baked); takes effect right away");
		reflectionProbe.Property("fade", [](const ReflectionProbeRef& r) { return r.Get().Fade; },
			[](const ReflectionProbeRef& r, float v) { r.Get().Fade = std::isfinite(v) ? std::clamp(v, 0.0f, 100.0f) : 0.5f; },
			"Meters outside the box over which its reflections blend into the ones around; takes effect right away");
		reflectionProbe.ReadOnly("is_baked", [](const ReflectionProbeRef& r)
			{
				const Entity entity = r.GetEntity();
				const Ref<LightProbeData>& probes = entity.GetScene()->GetLightProbes();
				return probes && probes->FindReflectionProbe(entity.GetUUID()) != nullptr;
			}, "Whether the scene has a baked view for this probe");

		auto skyLight = api.template Class<SkyLightRef>("SkyLight", "Environment lighting: an HDRI (.hdr) or the procedural sky");
		skyLight.Property("environment", [](const SkyLightRef& r) { return r.Get().EnvironmentPath; }, [](const SkyLightRef& r, const std::string& v) { r.Get().EnvironmentPath = v; }, "");
		skyLight.Property("intensity", [](const SkyLightRef& r) { return r.Get().Intensity; }, [](const SkyLightRef& r, float v) { r.Get().Intensity = std::max(v, 0.0f); }, "");
		skyLight.Property("rotation", [](const SkyLightRef& r) { return glm::degrees(r.Get().Rotation); }, [](const SkyLightRef& r, float v) { r.Get().Rotation = glm::radians(v); }, "Degrees");
		skyLight.Property("skybox_blur", [](const SkyLightRef& r) { return r.Get().SkyboxBlur; }, [](const SkyLightRef& r, float v) { r.Get().SkyboxBlur = std::max(v, 0.0f); }, "");

		auto rigidBody = api.template Class<RigidBodyRef>("RigidBody", "Physics body. Needs a collider component on the same entity.");
		rigidBody.Property("type", [](const RigidBodyRef& r) { return std::string(RigidBodyTypeToString(r.Get().Type)); },
			[](const RigidBodyRef& r, const std::string& v)
			{
				if (v != "Static" && v != "Dynamic" && v != "Kinematic")
					throw ScriptValueError("A RigidBody's type is \"Static\", \"Dynamic\" or \"Kinematic\", not '" + v + "'");
				r.Get().Type = RigidBodyTypeFromString(v);
			}, "\"Static\" (never moves), \"Dynamic\" (moved by physics) or \"Kinematic\" (moved by scripts, pushes dynamic bodies); set before play");
		rigidBody.Property("mass", [](const RigidBodyRef& r) { return r.Get().Mass; }, [](const RigidBodyRef& r, float v) { r.Get().Mass = std::max(v, 0.001f); }, "");
		rigidBody.Property("friction", [](const RigidBodyRef& r) { return r.Get().Friction; }, [](const RigidBodyRef& r, float v) { r.Get().Friction = v; ApplyBodySettings(r.GetEntity()); }, "");
		rigidBody.Property("restitution", [](const RigidBodyRef& r) { return r.Get().Restitution; }, [](const RigidBodyRef& r, float v) { r.Get().Restitution = v; ApplyBodySettings(r.GetEntity()); }, "");
		rigidBody.Property("linear_damping", [](const RigidBodyRef& r) { return r.Get().LinearDamping; }, [](const RigidBodyRef& r, float v) { r.Get().LinearDamping = v; ApplyBodySettings(r.GetEntity()); }, "");
		rigidBody.Property("angular_damping", [](const RigidBodyRef& r) { return r.Get().AngularDamping; }, [](const RigidBodyRef& r, float v) { r.Get().AngularDamping = v; ApplyBodySettings(r.GetEntity()); }, "");
		rigidBody.Property("gravity_scale", [](const RigidBodyRef& r) { return r.Get().GravityScale; }, [](const RigidBodyRef& r, float v) { r.Get().GravityScale = v; ApplyBodySettings(r.GetEntity()); }, "");
		rigidBody.Property("is_trigger", [](const RigidBodyRef& r) { return r.Get().IsTrigger; }, [](const RigidBodyRef& r, bool v) { r.Get().IsTrigger = v; }, "");
		rigidBody.Property("lock_rotation_x", [](const RigidBodyRef& r) { return r.Get().LockRotationX; }, [](const RigidBodyRef& r, bool v) { r.Get().LockRotationX = v; }, "");
		rigidBody.Property("lock_rotation_y", [](const RigidBodyRef& r) { return r.Get().LockRotationY; }, [](const RigidBodyRef& r, bool v) { r.Get().LockRotationY = v; }, "");
		rigidBody.Property("lock_rotation_z", [](const RigidBodyRef& r) { return r.Get().LockRotationZ; }, [](const RigidBodyRef& r, bool v) { r.Get().LockRotationZ = v; }, "");
		rigidBody.Property("continuous", [](const RigidBodyRef& r) { return r.Get().ContinuousCollision; }, [](const RigidBodyRef& r, bool v) { r.Get().ContinuousCollision = v; },
			"Continuous collision detection for fast bodies (set before play)");
		rigidBody.Property("velocity",
			[](const RigidBodyRef& r) { Entity e = r.GetEntity(); r.Get(); return GetPhysics(e) ? GetPhysics(e)->GetLinearVelocity(e) : glm::vec3(0.0f); },
			[](const RigidBodyRef& r, const glm::vec3& v) { Entity e = r.GetEntity(); r.Get(); if (GetPhysics(e)) GetPhysics(e)->SetLinearVelocity(e, v); }, "Linear velocity (play mode)");
		rigidBody.Property("angular_velocity",
			[](const RigidBodyRef& r) { Entity e = r.GetEntity(); r.Get(); return GetPhysics(e) ? GetPhysics(e)->GetAngularVelocity(e) : glm::vec3(0.0f); },
			[](const RigidBodyRef& r, const glm::vec3& v) { Entity e = r.GetEntity(); r.Get(); if (GetPhysics(e)) GetPhysics(e)->SetAngularVelocity(e, v); }, "");
		rigidBody.Method("add_force", [](const RigidBodyRef& r, const glm::vec3& f) { Entity e = r.GetEntity(); r.Get(); if (GetPhysics(e)) GetPhysics(e)->AddForce(e, f); }, "", Arg("force"));
		rigidBody.Method("add_impulse", [](const RigidBodyRef& r, const glm::vec3& i) { Detail::AddImpulse(r, i); }, "", Arg("impulse"));
		rigidBody.Method("add_torque", [](const RigidBodyRef& r, const glm::vec3& t) { Entity e = r.GetEntity(); r.Get(); if (GetPhysics(e)) GetPhysics(e)->AddTorque(e, t); }, "", Arg("torque"));
		rigidBody.Method("teleport", [](const RigidBodyRef& r, const glm::vec3& position) { r.Get(); TeleportTo(r.Owner, position); }, "", Arg("position"));

		auto boxCollider = api.template Class<BoxColliderRef>("BoxCollider", "");
		boxCollider.Property("half_extents", [](const BoxColliderRef& r) { return r.Get().HalfExtents; }, [](const BoxColliderRef& r, const glm::vec3& v) { r.Get().HalfExtents = v; }, "");
		boxCollider.Property("offset", [](const BoxColliderRef& r) { return r.Get().Offset; }, [](const BoxColliderRef& r, const glm::vec3& v) { r.Get().Offset = v; }, "");

		auto sphereCollider = api.template Class<SphereColliderRef>("SphereCollider", "");
		sphereCollider.Property("radius", [](const SphereColliderRef& r) { return r.Get().Radius; }, [](const SphereColliderRef& r, float v) { r.Get().Radius = v; }, "");
		sphereCollider.Property("offset", [](const SphereColliderRef& r) { return r.Get().Offset; }, [](const SphereColliderRef& r, const glm::vec3& v) { r.Get().Offset = v; }, "");

		auto capsuleCollider = api.template Class<CapsuleColliderRef>("CapsuleCollider", "");
		capsuleCollider.Property("radius", [](const CapsuleColliderRef& r) { return r.Get().Radius; }, [](const CapsuleColliderRef& r, float v) { r.Get().Radius = v; }, "");
		capsuleCollider.Property("half_height", [](const CapsuleColliderRef& r) { return r.Get().HalfHeight; }, [](const CapsuleColliderRef& r, float v) { r.Get().HalfHeight = v; }, "");
		capsuleCollider.Property("offset", [](const CapsuleColliderRef& r) { return r.Get().Offset; }, [](const CapsuleColliderRef& r, const glm::vec3& v) { r.Get().Offset = v; }, "");

		auto meshCollider = api.template Class<MeshColliderRef>("MeshCollider", "Static triangle-mesh collider built from the MeshRenderer");
		meshCollider.Property("use_mesh_renderer", [](const MeshColliderRef& r) { return r.Get().UseMeshRenderer; }, [](const MeshColliderRef& r, bool v) { r.Get().UseMeshRenderer = v; }, "");

		auto joint = api.template Class<JointRef>("Joint",
			"Joins this entity's RigidBody to another entity's (connected_entity), or to the world. Made when play starts, from where "
			"the bodies are then: angles and slider positions count from there. Changes during play remake it from where they are now; "
			"a motor's target and the limits change in place");
		joint.Property("type",
			[](const JointRef& r) { return std::string(JointTypeToString(r.Get().Type)); },
			[](const JointRef& r, const std::string& v)
			{
				const std::optional<JointType> parsed = JointTypeFromString(v);
				if (!parsed)
					throw ScriptValueError("A Joint's type is \"Fixed\", \"Hinge\", \"Ball\", \"Slider\", \"Distance\", \"Spring\" or \"Rope\", not '" + v + "'");
				r.Get().Type = *parsed;
				ApplyJointSettings(r.GetEntity());
			},
			"\"Fixed\", \"Hinge\" (turns about axis), \"Ball\" (turns any way), \"Slider\" (slides along axis), \"Distance\" (a rod), "
			"\"Spring\" or \"Rope\" (at most length apart)");
		const auto vectorProperty = [&](const char* name, glm::vec3 JointComponent::*field, const char* doc)
		{
			joint.Property(name, [field](const JointRef& r) { return r.Get().*field; },
				[field](const JointRef& r, const glm::vec3& v)
				{
					if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z))
						throw ScriptValueError("A Joint's vectors must be finite numbers");
					r.Get().*field = v;
					ApplyJointSettings(r.GetEntity());
				}, doc);
		};
		vectorProperty("anchor", &JointComponent::Anchor, "The point it holds, turns or slides about, in this entity's local space");
		vectorProperty("axis", &JointComponent::Axis, "In local space: a Hinge's turning axis, a Slider's direction, a Ball's twist axis");
		vectorProperty("connected_anchor", &JointComponent::ConnectedAnchor,
			"Distance, Spring and Rope: the other end, in the connected entity's local space (the world's, with none)");
		const auto boolProperty = [&](const char* name, bool JointComponent::*field, const char* doc)
		{
			joint.Property(name, [field](const JointRef& r) { return r.Get().*field; },
				[field](const JointRef& r, bool v) { r.Get().*field = v; ApplyJointSettings(r.GetEntity()); }, doc);
		};
		const auto floatProperty = [&](const char* name, float JointComponent::*field, float low, float high, const char* doc)
		{
			joint.Property(name, [field](const JointRef& r) { return r.Get().*field; },
				[field, low, high, name](const JointRef& r, float v)
				{
					if (!std::isfinite(v) || v < low || v > high)
						throw ScriptValueError(fmt::format("A Joint's {} is from {} to {}, not {}", name, low, high, v));
					r.Get().*field = v;
					ApplyJointSettings(r.GetEntity());
				}, doc);
		};
		boolProperty("collide_connected", &JointComponent::CollideConnected, "Whether the two joined bodies still collide with each other");
		boolProperty("use_limits", &JointComponent::UseLimits, "Hinge, Slider and Ball: keep it between min and max (or within swing and twist limits)");
		floatProperty("min_angle", &JointComponent::MinAngle, -180.0f, 0.0f, "Hinge: degrees it may turn back from where it started");
		floatProperty("max_angle", &JointComponent::MaxAngle, 0.0f, 180.0f, "Hinge: degrees it may turn forward from where it started");
		floatProperty("min_position", &JointComponent::MinPosition, -1.0e4f, 0.0f, "Slider: meters it may slide back from where it started");
		floatProperty("max_position", &JointComponent::MaxPosition, 0.0f, 1.0e4f, "Slider: meters it may slide forward along axis");
		floatProperty("swing_limit", &JointComponent::SwingLimit, 0.0f, 180.0f, "Ball: degrees the twist axis may lean from where it started");
		floatProperty("twist_limit", &JointComponent::TwistLimit, 0.0f, 180.0f, "Ball: degrees it may turn about the twist axis, either way");
		boolProperty("auto_length", &JointComponent::AutoLength, "Distance, Spring and Rope: length is the anchors' distance when it's made");
		floatProperty("length", &JointComponent::Length, 0.001f, 1.0e4f, "Distance, Spring and Rope: meters apart (Rope: at most)");
		floatProperty("spring_frequency", &JointComponent::SpringFrequency, 0.1f, 100.0f, "Spring: how fast it springs back, in hertz");
		floatProperty("spring_damping", &JointComponent::SpringDamping, 0.0f, 10.0f, "Spring: 0 bounces on, 1 settles without bouncing");
		joint.Property("motor",
			[](const JointRef& r) { return std::string(JointMotorToString(r.Get().Motor)); },
			[](const JointRef& r, const std::string& v)
			{
				const std::optional<JointMotor> parsed = JointMotorFromString(v);
				if (!parsed)
					throw ScriptValueError("A Joint's motor is \"Off\", \"Velocity\" or \"Position\", not '" + v + "'");
				r.Get().Motor = *parsed;
				ApplyJointSettings(r.GetEntity());
			},
			"Hinge and Slider: \"Off\", \"Velocity\" (drives at motor_target degrees or meters a second) or \"Position\" (drives to motor_target)");
		floatProperty("motor_target", &JointComponent::MotorTarget, -1.0e6f, 1.0e6f, "Degrees or meters (a second, for Velocity), as motor says");
		floatProperty("motor_max_force", &JointComponent::MotorMaxForce, 0.0f, JointComponent::MaxForce, "Newton-meters (Hinge) or newtons (Slider) the motor may use");
		floatProperty("break_force", &JointComponent::BreakForce, 0.0f, JointComponent::MaxForce, "Newtons that break the joint; 0: never");
		floatProperty("break_torque", &JointComponent::BreakTorque, 0.0f, JointComponent::MaxForce, "Newton-meters that break the joint; 0: never");
		joint.ReadOnly("broken", [](const JointRef& r) { return r.Get().RuntimeBroken; }, "Whether it broke during this play");
		joint.ReadOnly("angle", [](const JointRef& r) { Entity e = r.GetEntity(); r.Get(); return GetPhysics(e) ? GetPhysics(e)->GetJointAngle(e) : 0.0f; },
			"Hinge: degrees it has turned from where it started (play mode)");
		joint.ReadOnly("position", [](const JointRef& r) { Entity e = r.GetEntity(); r.Get(); return GetPhysics(e) ? GetPhysics(e)->GetJointPosition(e) : 0.0f; },
			"Slider: meters it has slid from where it started (play mode)");

		auto character = api.template Class<CharacterControllerRef>("CharacterController",
			"A capsule that walks through the world without tipping over: set velocity to walk (and up to jump); physics adds gravity, "
			"slides it along walls, steps it up stairs up to step_height and slopes up to max_slope, and carries it on what it stands on. "
			"It pushes dynamic bodies, triggers notice it and raycasts hit it. It never turns: the entity's rotation is the script's");
		const auto characterFloat = [&](const char* name, float CharacterControllerComponent::*field, float low, float high, const char* doc)
		{
			character.Property(name, [field](const CharacterControllerRef& r) { return r.Get().*field; },
				[field, low, high, name](const CharacterControllerRef& r, float v)
				{
					if (!std::isfinite(v) || v < low || v > high)
						throw ScriptValueError(fmt::format("A CharacterController's {} is from {} to {}, not {}", name, low, high, v));
					CharacterControllerComponent& c = r.Get();
					c.*field = v;
					c.Height = std::max(c.Height, 2.0f * c.Radius);
				}, doc);
		};
		characterFloat("radius", &CharacterControllerComponent::Radius, 0.01f, 100.0f, "Meters; height grows to twice the radius if it's less");
		characterFloat("height", &CharacterControllerComponent::Height, 0.02f, 1000.0f, "Meters, of the whole capsule; at least twice the radius");
		character.Property("offset", [](const CharacterControllerRef& r) { return r.Get().Offset; },
			[](const CharacterControllerRef& r, const glm::vec3& v)
			{
				if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z))
					throw ScriptValueError("A CharacterController's offset must be finite numbers");
				r.Get().Offset = v;
			}, "The capsule's middle from the entity's origin; (0, 0.9, 0) puts a 1.8 m capsule's feet at the origin");
		characterFloat("max_slope", &CharacterControllerComponent::MaxSlope, 0.0f, 89.0f, "Degrees: steeper ground can't be walked up, and it slides down");
		characterFloat("step_height", &CharacterControllerComponent::StepHeight, 0.0f, 10.0f,
			"Meters it steps up onto (stairs, curbs) and down from without leaving the ground");
		characterFloat("gravity_scale", &CharacterControllerComponent::GravityScale, -100.0f, 100.0f, "How strongly the scene's gravity pulls it");
		characterFloat("mass", &CharacterControllerComponent::Mass, 0.1f, 1.0e5f, "Kilograms: how hard it presses on what it stands on");
		characterFloat("push_strength", &CharacterControllerComponent::PushStrength, 0.0f, 1.0e6f, "Newtons it pushes dynamic bodies with; 0 pushes nothing");
		character.Property("velocity", [](const CharacterControllerRef& r) { return r.Get().RuntimeVelocity; },
			[](const CharacterControllerRef& r, const glm::vec3& v)
			{
				if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z))
					throw ScriptValueError("A CharacterController's velocity must be finite numbers");
				r.Get().RuntimeVelocity = v;
			}, "Meters a second it walks (x and z) and rises (y), not counting what it stands on. Gravity adds to y in the air; "
			"on the ground and against a ceiling, y goes back to 0");
		character.Method("jump", [](const CharacterControllerRef& r, float speed)
			{
				if (!std::isfinite(speed) || speed < 0.0f)
					throw ScriptValueError(fmt::format("A jump's speed is 0 or more meters a second, not {}", speed));
				CharacterControllerComponent& c = r.Get();
				if (!c.RuntimeGrounded)
					return false;
				c.RuntimeVelocity.y = speed;
				return true;
			}, "Sets velocity's y to 'speed' when it's on the ground, and says whether it did", Arg("speed"));
		character.ReadOnly("actual_velocity", [](const CharacterControllerRef& r) { return r.Get().RuntimeActualVelocity; },
			"How fast it really moved in the last physics step, walls, steps and what it stands on included");
		character.ReadOnly("grounded", [](const CharacterControllerRef& r) { return r.Get().RuntimeGrounded; }, "On ground it can walk on (play mode)");
		character.ReadOnly("on_steep_slope", [](const CharacterControllerRef& r) { return r.Get().RuntimeOnSteepSlope; },
			"On ground steeper than max_slope, sliding down (play mode)");
		character.ReadOnly("ground_normal", [](const CharacterControllerRef& r) { return r.Get().RuntimeGroundNormal; },
			"The way the ground under it faces; straight up in the air");

		auto ragdoll = api.template Class<RagdollRef>("Ragdoll",
			"Physics moves a rigged model's skeleton: each part is a body joined to the one above it, other bones following. Needs a "
			"skinned MeshRenderer and an Animator. Turned on (active, in the game) it starts from the pose shown, moving as it was; "
			"turned off it blends back to the animation over blend_time. The entity itself stays where it is");
		ragdoll.Property("active", [](const RagdollRef& r) { return r.Get().Active; }, [](const RagdollRef& r, bool v) { r.Get().Active = v; },
			"Physics moves the skeleton (in the game); off blends back to the animation");
		ragdoll.ReadOnly("is_ragdoll", [](const RagdollRef& r) { return r.Get().RuntimeRagdoll; }, "Whether its bodies are in the physics world now");
		const auto ragdollNumber = [&](const char* name, float RagdollComponent::*field, float low, float high, const char* doc)
		{
			ragdoll.Property(name, [field](const RagdollRef& r) { return r.Get().*field; },
				[field, low, high, name](const RagdollRef& r, float v)
				{
					if (!std::isfinite(v) || v < low || v > high)
						throw ScriptValueError(fmt::format("A Ragdoll's {} is from {} to {}, not {}", name, low, high, v));
					r.Get().*field = v;
				}, doc);
		};
		ragdollNumber("mass", &RagdollComponent::Mass, 0.1f, 100000.0f, "Kilograms, shared by the parts (when it's next made)");
		ragdollNumber("blend_time", &RagdollComponent::BlendTime, 0.0f, 10.0f, "Seconds back to the animation when it's turned off");
		ragdollNumber("friction", &RagdollComponent::Friction, 0.0f, 10.0f, "The parts' friction (when it's next made)");
		ragdollNumber("linear_damping", &RagdollComponent::LinearDamping, 0.0f, 100.0f, "How fast the parts' movement dies down (when it's next made)");
		ragdollNumber("angular_damping", &RagdollComponent::AngularDamping, 0.0f, 100.0f, "How fast the parts' turning dies down (when it's next made)");
		ragdoll.Property("bodies_collide", [](const RagdollRef& r) { return r.Get().BodiesCollide; }, [](const RagdollRef& r, bool v) { r.Get().BodiesCollide = v; },
			"Whether the parts collide with the entity's own RigidBody (when it's next made)");
		ragdoll.ReadOnly("parts", [](const RagdollRef& r)
			{
				ScriptValueList names;
				for (const RagdollBone& bone : r.Get().Bones)
					names.push_back(bone.Bone);
				return ScriptValue(std::move(names));
			}, "The bones that have a body, in order");
		ragdoll.Method("create_from_skeleton", [](const RagdollRef& r) { return Detail::RagdollCreateFromSkeleton(r); },
			"Sets the parts up for the model's skeleton (a humanoid by its bones' names, or its longest bones) and returns how many there are");
		ragdoll.Method("add_impulse", [](const RagdollRef& r, const glm::vec3& impulse, const std::string& bone) { Detail::RagdollAddImpulse(r, impulse, bone); },
			"Pushes it (newton-seconds): the part on 'bone', or with none the whole body", Arg("impulse"), Arg("bone", std::string()));

		auto rigidBody2D = api.template Class<RigidBody2DRef>("RigidBody2D",
			"2D physics body (Box2D): moves its entity on X and Y and turns it around Z. Needs a 2D collider on the same entity; "
			"2D and 3D bodies don't touch. Gravity is the scene's gravity on X and Y");
		rigidBody2D.Property("type", [](const RigidBody2DRef& r) { return std::string(RigidBodyTypeToString(r.Get().Type)); },
			[](const RigidBody2DRef& r, const std::string& v)
			{
				if (v != "Static" && v != "Dynamic" && v != "Kinematic")
					throw ScriptValueError("A RigidBody2D's type is \"Static\", \"Dynamic\" or \"Kinematic\", not '" + v + "'");
				r.Get().Type = RigidBodyTypeFromString(v);
			}, "\"Static\" (never moves), \"Dynamic\" (moved by physics) or \"Kinematic\" (moved by scripts, pushes dynamic bodies); set before play");
		rigidBody2D.Property("mass", [](const RigidBody2DRef& r) { return r.Get().Mass; },
			[](const RigidBody2DRef& r, float v) { r.Get().Mass = Detail::RangeValue("A RigidBody2D's mass", v, 0.001f, 1000000.0f, "0.001 to 1000000 kg"); },
			"Kilograms (set before play)");
		const auto bodySetting2D = [&](const char* name, float RigidBody2DComponent::* field, float minimum, float maximum, const char* range, const char* doc)
		{
			rigidBody2D.Property(name, [field](const RigidBody2DRef& r) { return r.Get().*field; },
				[name, field, minimum, maximum, range](const RigidBody2DRef& r, float v)
				{
					r.Get().*field = Detail::RangeValue((std::string("A RigidBody2D's ") + name).c_str(), v, minimum, maximum, range);
					ApplyBodySettings(r.GetEntity());
				}, doc);
		};
		bodySetting2D("friction", &RigidBody2DComponent::Friction, 0.0f, 10.0f, "0 to 10", "0 slides like ice; about 0.6 grips");
		bodySetting2D("restitution", &RigidBody2DComponent::Restitution, 0.0f, 10.0f, "0 to 10", "Bounciness: 0 stops dead, 1 bounces back as fast");
		bodySetting2D("linear_damping", &RigidBody2DComponent::LinearDamping, 0.0f, 1000.0f, "0 to 1000", "Slows its movement, like air");
		bodySetting2D("angular_damping", &RigidBody2DComponent::AngularDamping, 0.0f, 1000.0f, "0 to 1000", "Slows its turning");
		bodySetting2D("gravity_scale", &RigidBody2DComponent::GravityScale, -100.0f, 100.0f, "-100 to 100", "1 falls normally, 0 floats, below 0 falls up");
		rigidBody2D.Property("is_trigger", [](const RigidBody2DRef& r) { return r.Get().IsTrigger; }, [](const RigidBody2DRef& r, bool v) { r.Get().IsTrigger = v; },
			"Detects overlaps (trigger enter and exit) without colliding (set before play)");
		rigidBody2D.Property("fixed_rotation", [](const RigidBody2DRef& r) { return r.Get().FixedRotation; }, [](const RigidBody2DRef& r, bool v) { r.Get().FixedRotation = v; },
			"Never turns, like a platformer's character (set before play)");
		rigidBody2D.Property("continuous", [](const RigidBody2DRef& r) { return r.Get().ContinuousCollision; }, [](const RigidBody2DRef& r, bool v) { r.Get().ContinuousCollision = v; },
			"For fast, small bodies that could pass through thin ones (set before play)");
		rigidBody2D.Property("one_way", [](const RigidBody2DRef& r) { return r.Get().OneWay; },
			[](const RigidBody2DRef& r, bool v) { r.Get().OneWay = v; ApplyBodySettings(r.GetEntity()); },
			"Its colliders (or tiles) are one-way platforms: bodies land on top (its up, +y) and pass through from below and the sides");
		rigidBody2D.Property("velocity",
			[](const RigidBody2DRef& r) { Entity e = r.GetEntity(); r.Get(); return glm::vec3(GetPhysics2D(e) ? GetPhysics2D(e)->GetLinearVelocity(e) : glm::vec2(0.0f), 0.0f); },
			[](const RigidBody2DRef& r, const glm::vec3& v)
			{
				RequireFiniteNumbers(v, "RigidBody2D.velocity");
				Entity e = r.GetEntity();
				r.Get();
				if (GetPhysics2D(e))
					GetPhysics2D(e)->SetLinearVelocity(e, glm::vec2(v));
			}, "Units per second on x and y (play mode)");
		rigidBody2D.Property("angular_velocity",
			[](const RigidBody2DRef& r) { Entity e = r.GetEntity(); r.Get(); return GetPhysics2D(e) ? glm::degrees(GetPhysics2D(e)->GetAngularVelocity(e)) : 0.0f; },
			[](const RigidBody2DRef& r, float v)
			{
				Detail::RangeValue("A RigidBody2D's angular_velocity", v, -1000000.0f, 1000000.0f, "-1000000 to 1000000 degrees per second");
				Entity e = r.GetEntity();
				r.Get();
				if (GetPhysics2D(e))
					GetPhysics2D(e)->SetAngularVelocity(e, glm::radians(v));
			}, "Degrees per second around Z, counterclockwise (play mode)");
		rigidBody2D.Method("add_force", [](const RigidBody2DRef& r, const glm::vec3& f)
			{
				RequireFiniteNumbers(f, "add_force");
				Entity e = r.GetEntity();
				r.Get();
				if (GetPhysics2D(e))
					GetPhysics2D(e)->AddForce(e, glm::vec2(f));
			}, "Pushes it (x and y) for this step: call it every fixed update for a steady push", Arg("force"));
		rigidBody2D.Method("add_impulse", [](const RigidBody2DRef& r, const glm::vec3& i)
			{
				RequireFiniteNumbers(i, "add_impulse");
				Entity e = r.GetEntity();
				r.Get();
				if (GetPhysics2D(e))
					GetPhysics2D(e)->AddImpulse(e, glm::vec2(i));
			}, "A sudden push (x and y), like a jump", Arg("impulse"));
		rigidBody2D.Method("drop_through", [](const RigidBody2DRef& r, float seconds) { Detail::RigidBody2DDropThrough(r, seconds, "drop_through's seconds"); }, "Passes through one-way platforms (both ways) for 'seconds', to drop down from one; 0 ends it (play mode)",
			Arg("seconds", 0.25f));
		rigidBody2D.ReadOnly("dropping_through",
			[](const RigidBody2DRef& r) { Entity e = r.GetEntity(); r.Get(); return GetPhysics2D(e) && GetPhysics2D(e)->IsDroppingThrough(e); },
			"Whether drop_through is still letting it pass through one-way platforms");
		rigidBody2D.Method("add_torque", [](const RigidBody2DRef& r, float t)
			{
				Detail::RangeValue("add_torque", t, -1.0e9f, 1.0e9f, "-1000000000 to 1000000000");
				Entity e = r.GetEntity();
				r.Get();
				if (GetPhysics2D(e))
					GetPhysics2D(e)->AddTorque(e, t);
			}, "Turns it (counterclockwise above 0) for this step", Arg("torque"));
		rigidBody2D.Method("teleport", [](const RigidBody2DRef& r, const glm::vec3& position) { r.Get(); TeleportTo(r.Owner, position); },
			"Puts it at 'position' at once", Arg("position"));

		auto boxCollider2D = api.template Class<BoxCollider2DRef>("BoxCollider2D", "A 2D box collider; changes take effect when its body is made");
		boxCollider2D.Property("half_extents", [](const BoxCollider2DRef& r) { return glm::vec3(r.Get().HalfExtents, 0.0f); },
			[](const BoxCollider2DRef& r, const glm::vec3& v)
			{
				RequireFiniteNumbers(v, "BoxCollider2D.half_extents");
				if (v.x <= 0.0f || v.y <= 0.0f)
					throw ScriptValueError("A BoxCollider2D's half_extents need x and y above 0");
				r.Get().HalfExtents = glm::vec2(v);
			}, "Half its width and height, in the entity's own units");
		boxCollider2D.Property("offset", [](const BoxCollider2DRef& r) { return glm::vec3(r.Get().Offset, 0.0f); },
			[](const BoxCollider2DRef& r, const glm::vec3& v)
			{
				RequireFiniteNumbers(v, "BoxCollider2D.offset");
				r.Get().Offset = glm::vec2(v);
			}, "From the entity's position, in its own units (x and y)");
		auto circleCollider2D = api.template Class<CircleCollider2DRef>("CircleCollider2D", "A 2D circle collider; changes take effect when its body is made");
		circleCollider2D.Property("radius", [](const CircleCollider2DRef& r) { return r.Get().Radius; },
			[](const CircleCollider2DRef& r, float v) { r.Get().Radius = Detail::RangeValue("A CircleCollider2D's radius", v, 0.001f, 100000.0f, "0.001 to 100000"); }, "");
		circleCollider2D.Property("offset", [](const CircleCollider2DRef& r) { return glm::vec3(r.Get().Offset, 0.0f); },
			[](const CircleCollider2DRef& r, const glm::vec3& v)
			{
				RequireFiniteNumbers(v, "CircleCollider2D.offset");
				r.Get().Offset = glm::vec2(v);
			}, "From the entity's position, in its own units (x and y)");
		auto capsuleCollider2D = api.template Class<CapsuleCollider2DRef>("CapsuleCollider2D",
			"A 2D capsule collider, upright: 2 * (half_height + radius) tall; changes take effect when its body is made");
		capsuleCollider2D.Property("radius", [](const CapsuleCollider2DRef& r) { return r.Get().Radius; },
			[](const CapsuleCollider2DRef& r, float v) { r.Get().Radius = Detail::RangeValue("A CapsuleCollider2D's radius", v, 0.001f, 100000.0f, "0.001 to 100000"); }, "");
		capsuleCollider2D.Property("half_height", [](const CapsuleCollider2DRef& r) { return r.Get().HalfHeight; },
			[](const CapsuleCollider2DRef& r, float v) { r.Get().HalfHeight = Detail::RangeValue("A CapsuleCollider2D's half_height", v, 0.0f, 100000.0f, "0 to 100000"); },
			"Half the distance between its two round ends' middles");
		capsuleCollider2D.Property("offset", [](const CapsuleCollider2DRef& r) { return glm::vec3(r.Get().Offset, 0.0f); },
			[](const CapsuleCollider2DRef& r, const glm::vec3& v)
			{
				RequireFiniteNumbers(v, "CapsuleCollider2D.offset");
				r.Get().Offset = glm::vec2(v);
			}, "From the entity's position, in its own units (x and y)");

		auto script = api.template Class<ScriptRef>("ScriptComponent", "Attaches a script to the entity");
		script.Property("path", [](const ScriptRef& r) { return r.Get().ScriptPath; }, [](const ScriptRef& r, const std::string& v) { r.Get().ScriptPath = v; }, "");
		script.Property("class_name", [](const ScriptRef& r) { return r.Get().ClassName; }, [](const ScriptRef& r, const std::string& v) { r.Get().ClassName = v; }, "");
		script.Property("run_while_paused", [](const ScriptRef& r) { return r.Get().RunWhilePaused; }, [](const ScriptRef& r, bool v) { r.Get().RunWhilePaused = v; },
			"Keeps updating while the game is paused (pause menus); its delta time is the real frame time then");

		auto audioSource = api.template Class<AudioSourceRef>("AudioSource", "");
		audioSource.Property("clip", [](const AudioSourceRef& r) { return r.Get().ClipPath; }, [](const AudioSourceRef& r, const std::string& v) { r.Get().ClipPath = v; }, "");
		audioSource.Property("volume", [](const AudioSourceRef& r) { return r.Get().Volume; },
			[](const AudioSourceRef& r, float v) { r.Get().Volume = std::max(v, 0.0f); Entity e = r.GetEntity(); if (GetAudio(e)) GetAudio(e)->ApplySettings(e); }, "");
		audioSource.Property("pitch", [](const AudioSourceRef& r) { return r.Get().Pitch; },
			[](const AudioSourceRef& r, float v) { r.Get().Pitch = std::max(v, 0.01f); Entity e = r.GetEntity(); if (GetAudio(e)) GetAudio(e)->ApplySettings(e); }, "");
		audioSource.Property("loop", [](const AudioSourceRef& r) { return r.Get().Loop; },
			[](const AudioSourceRef& r, bool v) { r.Get().Loop = v; Entity e = r.GetEntity(); if (GetAudio(e)) GetAudio(e)->ApplySettings(e); }, "");
		audioSource.Property("play_on_start", [](const AudioSourceRef& r) { return r.Get().PlayOnStart; }, [](const AudioSourceRef& r, bool v) { r.Get().PlayOnStart = v; }, "");
		audioSource.Property("spatial", [](const AudioSourceRef& r) { return r.Get().Spatial; }, [](const AudioSourceRef& r, bool v) { r.Get().Spatial = v; }, "");
		audioSource.Property("min_distance", [](const AudioSourceRef& r) { return r.Get().MinDistance; }, [](const AudioSourceRef& r, float v) { r.Get().MinDistance = v; }, "");
		audioSource.Property("max_distance", [](const AudioSourceRef& r) { return r.Get().MaxDistance; }, [](const AudioSourceRef& r, float v) { r.Get().MaxDistance = v; }, "");
		audioSource.Property("bus", [](const AudioSourceRef& r) { return r.Get().Bus; },
			[](const AudioSourceRef& r, const std::string& v)
			{
				Detail::RequireBus(v);
				r.Get().Bus = v;
			}, "The bus the source plays on: 'Master', 'Music' or 'Effects'");
		audioSource.Method("play", [](const AudioSourceRef& r) { r.Get(); Entity e = r.GetEntity(); return GetAudio(e) ? GetAudio(e)->Play(e) : false; }, "");
		audioSource.Method("stop", [](const AudioSourceRef& r) { r.Get(); Entity e = r.GetEntity(); if (GetAudio(e)) GetAudio(e)->Stop(e); }, "");
		audioSource.Method("pause", [](const AudioSourceRef& r) { r.Get(); Entity e = r.GetEntity(); if (GetAudio(e)) GetAudio(e)->Pause(e); }, "");
		audioSource.ReadOnly("is_playing", [](const AudioSourceRef& r) { r.Get(); Entity e = r.GetEntity(); return GetAudio(e) ? GetAudio(e)->IsPlaying(e) : false; }, "");

		auto timeline = api.template Class<TimelineRef>("Timeline",
			"Plays a keyframed animation (.btimeline) on its entity and the entities under it: properties moving between keys, "
			"events sent to scripts and clips played on Animators, each track naming its entity by child names from this one. "
			"Each event key is sent under its own name with the entity and the timeline; a timeline that doesn't loop sends "
			"'timeline finished' at its end");
		timeline.Property("timeline", [](const TimelineRef& r) { return r.Get().TimelinePath; },
			[](const TimelineRef& r, const std::string& v) { r.Get().TimelinePath = Detail::RequireTimelinePath(v); },
			"The timeline it plays (a .btimeline asset path); changing it stops the one playing and goes to the new one's start");
		timeline.Property("play_on_start", [](const TimelineRef& r) { return r.Get().PlayOnStart; },
			[](const TimelineRef& r, bool v) { r.Get().PlayOnStart = v; }, "Off: it waits at its start until a script plays it");
		timeline.Property("speed", [](const TimelineRef& r) { return r.Get().Speed; },
			[](const TimelineRef& r, float v)
			{
				if (!std::isfinite(v))
					throw ScriptValueError("Timeline.speed needs ordinary numbers, not NaN or infinity");
				if (v < 0.0f || v > TimelineComponent::MaxSpeed)
					throw ScriptValueError("A Timeline's speed is from 0 to 10");
				r.Get().Speed = v;
			}, "Times as fast, from 0 to 10");
		timeline.Property("time", [](const TimelineRef& r) { return r.Get().RuntimeTime; },
			[](const TimelineRef& r, float v) { Detail::TimelineSeek(r, v); },
			"Seconds into the timeline. Setting it jumps there: its values show from the next frame, and keys at that very time "
			"are passed when it plays on");
		timeline.ReadOnly("length", [](const TimelineRef& r) { const Timeline* t = Detail::LoadedTimeline(r.Get()); return t ? t->GetLength() : 0.0f; },
			"Its timeline's length in seconds (0 for none)");
		timeline.ReadOnly("loop", [](const TimelineRef& r) { const Timeline* t = Detail::LoadedTimeline(r.Get()); return t ? t->IsLooping() : false; },
			"Whether its timeline starts over at its end (set in the timeline itself)");
		timeline.ReadOnly("playing", [](const TimelineRef& r) { return r.Get().RuntimePlaying; }, "Whether it's moving now");
		timeline.Method("play", [](const TimelineRef& r) { Detail::TimelinePlay(r); },
			"Plays from where it is: from the start when it was stopped or has reached its end. Only while the game is playing");
		timeline.Method("pause", [](const TimelineRef& r) { TimelineSystem::Pause(r.Get()); }, "Holds it where it is; play goes on from there");
		timeline.Method("stop", [](const TimelineRef& r) { TimelineSystem::Stop(r.Get()); },
			"Stops it and goes back to its start for the next play; what it set stays as it is");

		auto effectClass = api.template Class<EffectRef>("Effect",
			"Plays a visual effect (.beffect, made in the editor's effect tab) at its entity: its layers (particles, trails, beams, "
			"effect shapes, lights, sounds and camera shakes) start and end at their times. It plays in the editor too. When an "
			"effect that doesn't loop has ended and its last particle has died, scripts get 'effect finished' with the entity");
		effectClass.Property("effect", [](const EffectRef& r) { return r.Get().EffectPath; },
			[](const EffectRef& r, const std::string& v)
			{
				if (!v.empty() && std::filesystem::path(v).extension() != ".beffect")
					throw ScriptValueError("An Effect plays a .beffect file, not '" + v + "'");
				r.Get().EffectPath = v;
			}, "The effect it plays (a .beffect asset path); changing it makes the new one's layers, ready to play");
		effectClass.Property("play_on_start", [](const EffectRef& r) { return r.Get().PlayOnStart; },
			[](const EffectRef& r, bool v) { r.Get().PlayOnStart = v; }, "Off: it waits until a script plays it");
		effectClass.Property("looping", [](const EffectRef& r) { return r.Get().Looping; },
			[](const EffectRef& r, bool v) { r.Get().Looping = v; }, "Plays again from the start each time it reaches its end");
		effectClass.ReadOnly("playing", [](const EffectRef& r) { return r.Get().RuntimePlaying; },
			"Whether it's playing now (false once it reached its end, while its last particles live on)");
		effectClass.ReadOnly("time", [](const EffectRef& r) { return r.Get().RuntimeTime; }, "Seconds into the effect");
		effectClass.ReadOnly("length", [](const EffectRef& r) { const EffectComponent& c = r.Get(); return c.RuntimeEffect ? c.RuntimeEffect->GetLength() : 0.0f; },
			"Its effect's length in seconds (0 before it's read)");
		effectClass.Method("play", [](const EffectRef& r) { r.Get(); EffectSystem::Play(r.GetEntity()); },
			"Plays from the start: if it was playing, its layers start over and particles already sent are cleared");
		effectClass.Method("stop", [](const EffectRef& r, bool clear) { r.Get(); EffectSystem::Stop(r.GetEntity(), clear); },
			"Every layer ends now (emitters stop sending; their particles live out their lives), or with clear=True everything goes at once",
			Arg("clear", false));

		auto effectLayer = api.template Class<EffectLayerRef>("EffectLayer",
			"One layer of an effect, on the entity that is the layer: when it starts and how long it lasts, how a light on it fades, "
			"and a camera shake at its start");
		effectLayer.Property("start", [](const EffectLayerRef& r) { return r.Get().Start; },
			[](const EffectLayerRef& r, float v) { r.Get().Start = Detail::EffectLayerValue("start", v, 0.0f, EffectLayerComponent::MaxTime, "0 to 600"); },
			"Seconds into the effect it starts, from 0 to 600");
		effectLayer.Property("duration", [](const EffectLayerRef& r) { return r.Get().Duration; },
			[](const EffectLayerRef& r, float v) { r.Get().Duration = Detail::EffectLayerValue("duration", v, 0.0f, EffectLayerComponent::MaxTime, "0 to 600"); },
			"Seconds it lasts, from 0 to 600; 0 lasts to the effect's end");
		effectLayer.Property("fade", [](const EffectLayerRef& r) { return Detail::FromCurve(r.Get().Fade); },
			[](const EffectLayerRef& r, const ScriptValue& v) { r.Get().Fade = Detail::ToCurve(v, "fade", "brightness", 100.0f, "0 to 100"); },
			"A light's brightness over the layer as up to 8 [time, brightness] keys (time 0 at its start, 1 at its end; brightness "
			"multiplies the light's intensity), like [[0, 1], [1, 0]] to fade out. [] keeps it steady");
		effectLayer.Property("shake_strength", [](const EffectLayerRef& r) { return r.Get().ShakeStrength; },
			[](const EffectLayerRef& r, float v) { r.Get().ShakeStrength = Detail::EffectLayerValue("shake_strength", v, 0.0f, CameraShake::MaxStrength, "0 to 10"); },
			"A camera shake at its start, as strong as shake_camera's (0 to 10; 0 for none)");
		effectLayer.Property("shake_length", [](const EffectLayerRef& r) { return r.Get().ShakeLength; },
			[](const EffectLayerRef& r, float v) { r.Get().ShakeLength = Detail::EffectLayerValue("shake_length", v, 0.0f, CameraShake::MaxSeconds, "0 to 10"); },
			"Seconds the shake lasts, from 0 to 10");
		effectLayer.Property("shake_radius", [](const EffectLayerRef& r) { return r.Get().ShakeRadius; },
			[](const EffectLayerRef& r, float v) { r.Get().ShakeRadius = Detail::EffectLayerValue("shake_radius", v, 0.0f, 100000.0f, "0 or more"); },
			"Meters from the layer where the shake fades to nothing, for the camera that draws the game; 0 is felt everywhere");

		auto navAgent = api.template Class<NavAgentRef>("NavAgent",
			"Walks the entity over the scene's navmesh, steering around walls and other agents. It moves the transform, so the entity "
			"has no rigid body or a kinematic one");
		navAgent.Property("speed", [](const NavAgentRef& r) { return r.Get().Speed; },
			[](const NavAgentRef& r, float v) { r.Get().Speed = Detail::NavAgentValue("speed", v, 0.0f, NavAgentComponent::MaxSpeed, "0 to 100"); },
			"Top speed in meters per second, from 0 to 100");
		navAgent.Property("acceleration", [](const NavAgentRef& r) { return r.Get().Acceleration; },
			[](const NavAgentRef& r, float v) { r.Get().Acceleration = Detail::NavAgentValue("acceleration", v, NavAgentComponent::MinAcceleration, NavAgentComponent::MaxAcceleration, "0.1 to 1000"); },
			"How fast it speeds up and slows down, in meters per second per second, from 0.1 to 1000");
		navAgent.Property("radius", [](const NavAgentRef& r) { return r.Get().Radius; },
			[](const NavAgentRef& r, float v) { r.Get().Radius = Detail::NavAgentValue("radius", v, NavAgentComponent::MinRadius, NavAgentComponent::MaxRadius, "0.05 to 5"); },
			"Meters it keeps from other agents, from 0.05 to 5");
		navAgent.Property("height", [](const NavAgentRef& r) { return r.Get().Height; },
			[](const NavAgentRef& r, float v) { r.Get().Height = Detail::NavAgentValue("height", v, NavAgentComponent::MinHeight, NavAgentComponent::MaxHeight, "0.1 to 20"); },
			"Meters, from 0.1 to 20");
		navAgent.Property("base_offset", [](const NavAgentRef& r) { return r.Get().BaseOffset; },
			[](const NavAgentRef& r, float v) { r.Get().BaseOffset = Detail::NavAgentValue("base_offset", v, -NavAgentComponent::MaxBaseOffset, NavAgentComponent::MaxBaseOffset, "-20 to 20"); },
			"How far the entity's origin is above the ground, in meters (half a capsule's height, say), from -20 to 20");
		navAgent.Property("stopping_distance", [](const NavAgentRef& r) { return r.Get().StoppingDistance; },
			[](const NavAgentRef& r, float v) { r.Get().StoppingDistance = Detail::NavAgentValue("stopping_distance", v, NavAgentComponent::MinStoppingDistance, NavAgentComponent::MaxStoppingDistance, "0.01 to 100"); },
			"It arrives this close to its destination, in meters, from 0.01 to 100");
		navAgent.Property("turn_speed", [](const NavAgentRef& r) { return r.Get().TurnSpeed; },
			[](const NavAgentRef& r, float v) { r.Get().TurnSpeed = Detail::NavAgentValue("turn_speed", v, 0.0f, NavAgentComponent::MaxTurnSpeed, "0 to 10000"); },
			"Degrees per second it turns to face where it walks, from 0 (it doesn't turn) to 10000");
		navAgent.Property("avoid_others", [](const NavAgentRef& r) { return r.Get().AvoidOthers; }, [](const NavAgentRef& r, bool v) { r.Get().AvoidOthers = v; },
			"Steers around other agents");
		navAgent.ReadOnly("velocity", [](const NavAgentRef& r) { return r.Get().RuntimeVelocity; },
			"How fast and which way it's walking, in meters per second; zero while it stands or the game isn't running");
		navAgent.ReadOnly("destination", [](const NavAgentRef& r) { return r.Get().RuntimeDestination; },
			"Where it's walking (the navmesh spot set_destination found), or None while it stands");
		navAgent.ReadOnly("moving", [](const NavAgentRef& r) { return r.Get().RuntimeDestination.has_value(); },
			"True from set_destination until it arrives or is stopped");
		navAgent.Method("set_destination", [](const NavAgentRef& r, const glm::vec3& point) { return Detail::NavAgentSetDestination(r, point); },
			"Walks to the point (the nearest spot on the navmesh within 2 meters of it). It sends 'destination reached' when it gets there, "
			"or when it can't and stops as close as it could. False, and nothing changes, when no agent can stand near the point",
			Arg("point"));
		navAgent.Method("stop", [](const NavAgentRef& r) { Detail::NavAgentStop(r); },
			"Stops walking: it slows to a stop where it is, and sends no 'destination reached'");

		auto navLink = api.template Class<NavLinkRef>("NavLink",
			"A jump, drop or ladder NavAgents may take between two places on the navmesh that aren't walkably connected. It starts at the "
			"entity's position and ends at 'end'; both ends go on the ground, within half a meter (past the agents' radius) of the navmesh. "
			"It's baked into the navmesh, so a change shows after the next bake_navigation");
		navLink.Property("end", [](const NavLinkRef& r) { return r.Get().End; },
			[](const NavLinkRef& r, const glm::vec3& v)
			{
				if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z))
					throw ScriptValueError("NavLink.end needs ordinary numbers, not NaN or infinity");
				if (glm::length(v) > NavLinkComponent::MaxLength)
					throw ScriptValueError("A NavLink reaches at most 32 meters");
				r.Get().End = v;
			}, "Where it ends, in the entity's own space (moving and turning with it), at most 32 meters away");
		navLink.Property("two_way", [](const NavLinkRef& r) { return r.Get().TwoWay; }, [](const NavLinkRef& r, bool v) { r.Get().TwoWay = v; },
			"Agents also cross from its end back to its start");
		navLink.Property("kind", [](const NavLinkRef& r) { return std::string(r.Get().Kind == NavLinkKind::Climb ? "Climb" : "Jump"); },
			[](const NavLinkRef& r, const std::string& v)
			{
				if (v != "Jump" && v != "Climb")
					throw ScriptValueError("A NavLink's kind is \"Jump\" or \"Climb\", not '" + v + "'");
				r.Get().Kind = v == "Climb" ? NavLinkKind::Climb : NavLinkKind::Jump;
			}, "\"Jump\": agents cross in an arc through the air. \"Climb\": straight up or down at the lower end (a ladder), then across");

		auto boneAttachment = api.template Class<BoneAttachmentRef>("BoneAttachment",
			"Puts the entity on a bone of its parent's skinned model, so it moves with that bone through every clip: a sword in a hand, a hat "
			"on a head. The entity's own local_position, rotation and scale are its place on the bone");
		boneAttachment.Property("bone", [](const BoneAttachmentRef& r) { return r.Get().Bone; },
			[](const BoneAttachmentRef& r, const std::string& v)
			{
				const std::vector<std::string> bones = Detail::ParentBones(r.GetEntity());
				if (!v.empty() && !bones.empty() && std::find(bones.begin(), bones.end(), v) == bones.end())
					throw ScriptValueError("The parent of '" + r.GetEntity().GetName() + "' has no bone '" + v + "'; its bones are: " + Detail::ListNames(bones));
				r.Get().Bone = v;
			}, "The bone's name in the parent's model (\"RightHand\"); empty puts it back under the parent as usual");
		boneAttachment.ReadOnly("bone_names", [](const BoneAttachmentRef& r) { return Detail::ParentBones(r.GetEntity()); },
			"The bones of the parent's skinned model (empty when the parent draws none)");
		boneAttachment.ReadOnly("attached", [](const BoneAttachmentRef& r)
			{
				Entity entity = r.GetEntity();
				Entity parent = entity.GetParent();
				return parent && !r.Get().Bone.empty() && entity.GetScene()->GetBoneSpace(parent, r.Get().Bone).has_value();
			}, "Whether it's on its bone now: its parent draws a skinned model with that bone");

		auto animator = api.template Class<AnimatorRef>("Animator",
			"Plays the animation clips of the entity's skinned model, or a model whose clips move its parts (its MeshRenderer's mesh), one at a "
			"time, crossfading between them");
		animator.Property("start_clip", [](const AnimatorRef& r) { return r.Get().Clip; }, [](const AnimatorRef& r, const std::string& v) { r.Get().Clip = v; },
			"The clip played when the game starts; empty plays the mesh's first");
		animator.Property("play_on_start", [](const AnimatorRef& r) { return r.Get().PlayOnStart; }, [](const AnimatorRef& r, bool v) { r.Get().PlayOnStart = v; }, "");
		animator.Property("loop", [](const AnimatorRef& r) { return r.Get().Loop; }, [](const AnimatorRef& r, bool v) { r.Get().Loop = v; },
			"When off, a clip stops at its end, holds its last pose and sends 'animation finished'. A clip whose file says whether it loops "
			"(a glTF animation's extras.magecapFoundry.loop, or a name ending in -loop) plays as its file says");
		animator.Property("speed", [](const AnimatorRef& r) { return r.Get().Speed; },
			[](const AnimatorRef& r, float v)
			{
				if (!std::isfinite(v))
					throw ScriptValueError("Animator.speed needs ordinary numbers, not NaN or infinity");
				if (v < -AnimationPlayer::MaxSpeed || v > AnimationPlayer::MaxSpeed)
					throw ScriptValueError("An Animator's speed is from -10 to 10");
				r.Get().Speed = v;
			}, "Times as fast, from -10 to 10; negative plays backward");
		animator.Property("root_motion", [](const AnimatorRef& r) { return r.Get().RootMotion; }, [](const AnimatorRef& r, bool v) { r.Get().RootMotion = v; },
			"When on, the root bone's movement in the clips moves and turns the entity (feet don't slide) and the model plays in place. "
			"A dynamic RigidBody is moved by its velocity, so it still collides and falls");
		animator.Property("root_bone", [](const AnimatorRef& r) { return r.Get().RootBone; },
			[](const AnimatorRef& r, const std::string& v)
			{
				if (v.size() > 256)
					throw ScriptValueError("Animator.root_bone is a bone's name: at most 256 characters");
				r.Get().RootBone = v;
			}, "The bone root motion follows; \"\" takes the skeleton's first root bone");
		animator.Property("vertical_root_motion", [](const AnimatorRef& r) { return r.Get().RootMotionY; }, [](const AnimatorRef& r, bool v) { r.Get().RootMotionY = v; },
			"Root motion moves the entity up and down too (a jump that rises); otherwise only along the ground");
		animator.Property("time", [](const AnimatorRef& r) { return r.Get().RuntimePlayer.GetTime(); },
			[](const AnimatorRef& r, float v)
			{
				if (!std::isfinite(v))
					throw ScriptValueError("Animator.time needs ordinary numbers, not NaN or infinity");
				r.Get().RuntimePlayer.SetTime(v);
			}, "Seconds into the clip (held to its length); set it to 0 to start the clip over");
		animator.ReadOnly("clip", [](const AnimatorRef& r) { return r.Get().RuntimePlayer.GetMotionName(); },
			"The clip or blend space playing or held, or \"\" for none (the model stands in its rest pose)");
		animator.ReadOnly("playing", [](const AnimatorRef& r) { return r.Get().RuntimePlayer.IsPlaying(); },
			"True while the clip moves: not stopped, paused or at the end of a clip that doesn't loop");
		animator.ReadOnly("length", [](const AnimatorRef& r) { return r.Get().RuntimePlayer.GetDuration(); },
			"The current clip's length in seconds (0 for none); a blend space's, one round at its parameters' values now");
		animator.ReadOnly("blend_spaces", [](const AnimatorRef& r) { return Detail::AnimatorBlendSpaceNames(r); },
			"The blend spaces' names: play one by name, like a clip");
		animator.ReadOnly("parameters", [](const AnimatorRef& r) { return Detail::AnimatorParameterNames(r); },
			"The animation parameters' names, which blend spaces read");
		animator.Method("parameter", [](const AnimatorRef& r, const std::string& name) { return Detail::AnimatorGetParameter(r, name); },
			"An animation parameter's value now", Arg("name"));
		animator.Method("set_parameter", [](const AnimatorRef& r, const std::string& name, double value) { Detail::AnimatorSetParameter(r, name, value); },
			"Sets a number (or flag) parameter, like speed: blend spaces and transitions read it from this frame on", Arg("name"), Arg("value"));
		animator.Method("set_flag", [](const AnimatorRef& r, const std::string& name, bool value) { Detail::AnimatorSetFlag(r, name, value); },
			"Turns a flag parameter on or off, like grounded", Arg("name"), Arg("value"));
		animator.Method("trigger", [](const AnimatorRef& r, const std::string& name) { Detail::AnimatorSetTrigger(r, name, true); },
			"Sets a trigger parameter, like jump: it stays set until a transition that tests it is taken, which uses it up", Arg("name"));
		animator.Method("reset_trigger", [](const AnimatorRef& r, const std::string& name) { Detail::AnimatorSetTrigger(r, name, false); },
			"Clears a trigger that no transition has used yet", Arg("name"));
		animator.ReadOnly("state", [](const AnimatorRef& r) { return Detail::AnimatorState(r); },
			"The state machine's state now, or \"\" for none (no states, or a script played a clip by name)");
		animator.ReadOnly("states", [](const AnimatorRef& r) { return Detail::AnimatorStateNames(r); },
			"The state machine's states' names: play one by name to go there");
		animator.ReadOnly("clips", [](const AnimatorRef& r) { return Detail::AnimatorClips(r); }, "The model's clip names, in file order");
		animator.ReadOnly("bones", [](const AnimatorRef& r) { return Detail::AnimatorBones(r); }, "The model's bone (joint) names, parents first");
		animator.Method("play", [](const AnimatorRef& r, const std::string& clip, double fade, const std::string& layer) { Detail::AnimatorPlay(r, clip, fade, layer); },
			"Plays a clip, fading from the current pose over 'fade' seconds (0 cuts). Asking for the clip that's already playing changes "
			"nothing (and resumes it if paused), so it's safe every frame for a looping clip; set time to 0 to restart it. A clip that "
			"doesn't loop and has ended starts over, sending 'animation finished' again at its end. With a layer's name, the clip plays "
			"on that layer, over the Animator's own clip (a layer showing nothing fades in over 'fade' seconds)",
			Arg("clip"), Arg("fade", 0.2), Arg("layer", std::string()));
		animator.ReadOnly("layers", [](const AnimatorRef& r) { return Detail::AnimatorLayerNames(r); },
			"The layers' names, in the order they apply (each over the ones before it)");
		animator.Method("stop_layer", [](const AnimatorRef& r, const std::string& layer, double fade) { Detail::AnimatorStopLayer(r, layer, fade); },
			"Fades a layer out over 'fade' seconds, then stops its clip, so the pose under it shows again", Arg("layer"), Arg("fade", 0.2));
		animator.Method("layer_clip", [](const AnimatorRef& r, const std::string& layer)
			{
				const AnimationLayer& found = Detail::RequireLayer(r, layer);
				return found.RuntimePlayer.HasMotion() && found.RuntimeFadeTarget > 0.0f ? found.RuntimePlayer.GetMotionName() : std::string();
			}, "The clip a layer plays, or \"\" when it shows nothing (or is fading out)", Arg("layer"));
		animator.Method("layer_weight", [](const AnimatorRef& r, const std::string& layer) { return Detail::RequireLayer(r, layer).Weight; },
			"How much of a layer's clip shows, from 0 to 1", Arg("layer"));
		animator.Method("set_layer_weight", [](const AnimatorRef& r, const std::string& layer, double weight) { Detail::AnimatorSetLayerWeight(r, layer, weight); },
			"Sets how much of a layer's clip shows, from 0 to 1: 0.5 is halfway between the pose under it and the clip", Arg("layer"), Arg("weight"));
		animator.Property("clip_sources", [](const AnimatorRef& r) { return r.Get().ClipSources; },
			[](const AnimatorRef& r, const std::vector<std::string>& sources)
			{
				if (sources.size() > AnimatorComponent::MaxClipSources)
					throw ScriptValueError("An Animator takes clips from at most " + std::to_string(AnimatorComponent::MaxClipSources) + " other models");
				for (const std::string& source : sources)
				{
					if (source.empty() || source.size() > 1024)
						throw ScriptValueError("Animator.clip_sources are model paths in the project, like \"Models/Run.glb\"");
				}
				r.Get().ClipSources = sources;
			}, "Other models whose clips also play on this one's skeleton (retargeted), like [\"Models/Animations.glb\"]: bones match by name, "
			"or by the Animator's bone map; the mesh's own clips keep their names");
		animator.ReadOnly("ik_chains", [](const AnimatorRef& r) { return Detail::AnimatorIKNames(r); },
			"The IK chains' names, in the order they apply");
		animator.Method("set_ik_target", [](const AnimatorRef& r, const std::string& chain, const ScriptValue& target) { Detail::AnimatorSetIKTarget(r, chain, target); },
			"Points an IK chain at an entity (it follows it) or a Vec3 point in the world; nothing lets go of the entity and keeps the "
			"last point", Arg("chain"), Arg("target"));
		animator.Method("ik_target", [](const AnimatorRef& r, const std::string& chain) { return Detail::AnimatorIKTarget(r, chain); },
			"An IK chain's target: its entity, or the point in the world it reaches for", Arg("chain"));
		animator.Method("ik_weight", [](const AnimatorRef& r, const std::string& chain) { return Detail::RequireIK(r, chain).Weight; },
			"How much of an IK chain's solved pose shows, from 0 to 1", Arg("chain"));
		animator.Method("set_ik_weight", [](const AnimatorRef& r, const std::string& chain, double weight)
			{
				if (!std::isfinite(weight) || weight < 0.0 || weight > 1.0)
					throw ScriptValueError("An IK chain's weight is from 0 to 1");
				Detail::RequireIK(r, chain).Weight = static_cast<float>(weight);
			}, "Sets how much of an IK chain's solved pose shows: 0 is the clip's pose, 1 the target reached; change it over time to ease in",
			Arg("chain"), Arg("weight"));
		animator.Method("ik_bend", [](const AnimatorRef& r, const std::string& chain) { return std::string(IKBendToString(Detail::RequireIK(r, chain).Bend)); },
			"Which way a two-bone chain's knee or elbow bends without a pole: \"AsAnimated\", \"Forward\" or \"Backward\"", Arg("chain"));
		animator.Method("set_ik_bend", [](const AnimatorRef& r, const std::string& chain, const std::string& bend)
			{ Detail::AnimatorSetIKBend(r, chain, bend); }, "Sets which way a two-bone chain's knee or elbow bends without a pole: \"AsAnimated\" (the way the clip bends it), "
			"\"Forward\" (pushed toward the character's front, for knees) or \"Backward\" (for elbows); a clear bend in the clip still shows",
			Arg("chain"), Arg("bend"));
		animator.Method("ik_grounded", [](const AnimatorRef& r, const std::string& chain) { return Detail::RequireIK(r, chain).RuntimeGrounded; },
			"Whether a foot placement chain found ground under its foot this frame", Arg("chain"));
		animator.Method("events", [](const AnimatorRef& r, const std::string& clip) { return Detail::AnimatorEvents(r, clip); },
			"A clip's events as [time, name] pairs in time order (\"\" for the clip playing). Each is sent to scripts as an event of "
			"its name, with the entity and the clip, when the clip plays past its time; they are set in the Animator's Inspector",
			Arg("clip", std::string()));
		animator.Method("stop", [](const AnimatorRef& r) { r.Get().RuntimePlayer.Stop(); }, "Stops the clip and holds the current pose");
		animator.Method("pause", [](const AnimatorRef& r) { r.Get().RuntimePlayer.Pause(); }, "");
		animator.Method("resume", [](const AnimatorRef& r) { r.Get().RuntimePlayer.Resume(); }, "");
		animator.Method("bone_position", [](const AnimatorRef& r, const std::string& bone) { return Detail::BonePosition(r, bone); },
			"Where a bone is in the world this frame, to put something in a hand", Arg("bone"));
		animator.Method("bone_rotation", [](const AnimatorRef& r, const std::string& bone) { return Detail::BoneRotation(r, bone); },
			"A bone's rotation in the world this frame, in degrees like rotation", Arg("bone"));

		auto audioListener = api.template Class<AudioListenerRef>("AudioListener", "");
		audioListener.Property("active", [](const AudioListenerRef& r) { return r.Get().Active; }, [](const AudioListenerRef& r, bool v) { r.Get().Active = v; }, "");

		auto text = api.template Class<TextRef>("Text", "Text drawn crisp at any size: in the world (centered on its entity) or, under a UI canvas, on screen");
		text.Property("text", [](const TextRef& r) { return r.Get().Text; }, [](const TextRef& r, const std::string& v) { r.Get().Text = v; }, "");
		text.Property("font", [](const TextRef& r) { return r.Get().FontPath; }, [](const TextRef& r, const std::string& v) { r.Get().FontPath = v; },
			"A .ttf or .otf in the assets; empty for the built-in font (Inter)");
		text.Property("size", [](const TextRef& r) { return r.Get().Size; }, [](const TextRef& r, float v) { r.Get().Size = std::max(v, 0.0f); },
			"The height of one em: meters for world text, reference pixels for screen text under a UI canvas");
		text.Property("color", [](const TextRef& r) { return ColorValue { r.Get().Color }; }, [](const TextRef& r, const ColorValue& v) { r.Get().Color = v.Value; }, "");
		text.Property("alignment", [](const TextRef& r) { return std::string(TextAlignmentToString(r.Get().Alignment)); },
			[](const TextRef& r, const std::string& v) { r.Get().Alignment = Detail::RequireTextAlignment(v); }, "'left', 'center' or 'right'");
		text.Property("vertical_alignment", [](const TextRef& r) { return std::string(TextVerticalAlignmentToString(r.Get().VerticalAlignment)); },
			[](const TextRef& r, const std::string& v) { r.Get().VerticalAlignment = Detail::RequireTextVerticalAlignment(v); }, "'top', 'middle' or 'bottom'");
		text.Property("box_size", [](const TextRef& r) { return glm::vec3(r.Get().BoxSize, 0.0f); },
			[](const TextRef& r, const glm::vec3& v) { r.Get().BoxSize = glm::max(glm::vec2(v), glm::vec2(0.0f)); },
			"The box the text sits in (x width, y height; z unused); 0 sizes it to the text");
		text.Property("wrap", [](const TextRef& r) { return r.Get().Wrap; }, [](const TextRef& r, bool v) { r.Get().Wrap = v; }, "Wrap lines at the box's width");
		text.Property("overflow", [](const TextRef& r) { return std::string(TextOverflowToString(r.Get().Overflow)); },
			[](const TextRef& r, const std::string& v) { r.Get().Overflow = Detail::RequireTextOverflow(v); },
			"What text past the box does: 'visible', 'clip' or 'ellipsis'");
		text.Property("line_spacing", [](const TextRef& r) { return r.Get().LineSpacing; },
			[](const TextRef& r, float v) { r.Get().LineSpacing = std::max(v, 0.0f); }, "A multiple of the font's line height");
		text.Property("outline_width", [](const TextRef& r) { return r.Get().OutlineWidth; },
			[](const TextRef& r, float v) { r.Get().OutlineWidth = std::clamp(v, 0.0f, 0.1f); }, "In ems, 0 to 0.1");
		text.Property("outline_color", [](const TextRef& r) { return ColorValue { r.Get().OutlineColor }; },
			[](const TextRef& r, const ColorValue& v) { r.Get().OutlineColor = v.Value; }, "");
		text.Property("face_camera", [](const TextRef& r) { return r.Get().FaceCamera; }, [](const TextRef& r, bool v) { r.Get().FaceCamera = v; },
			"World text always turned toward the camera");
		text.Property("theme_color", [](const TextRef& r) { return r.Get().ThemeColor; }, [](const TextRef& r, bool v) { r.Get().ThemeColor = v; },
			"Screen text takes its color from its canvas's theme (for its widget's state) instead of color");
		text.Property("style", [](const TextRef& r)
			{
				const UITextStyleKind kind = r.Get().Style;
				if (kind == UITextStyleKind::None)
					return std::string();
				std::string name = UITextStyleKindToString(kind);
				std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
				return name;
			},
			[](const TextRef& r, const std::string& v)
			{
				const std::optional<UITextStyleKind> kind = UITextStyleKindFromString(v);
				if (!kind || (*kind == UITextStyleKind::None && !v.empty()))
					throw ScriptValueError("style is \"title\", \"heading\", \"body\", \"caption\" or \"\" (none), not '" + v + "'");
				r.Get().Style = *kind;
			},
			"A text style of its canvas's theme: \"title\", \"heading\", \"body\" or \"caption\". On screen text it sets the size and font "
			"(and the color, with theme_color on); \"\" uses the text's own size and font");
		text.Property("visible", [](const TextRef& r) { return r.Get().Visible; }, [](const TextRef& r, bool v) { r.Get().Visible = v; }, "");
		text.ReadOnly("measured_size", [](const TextRef& r) { return glm::vec3(Scene::MeasureTextSize(r.Get()), 0.0f); },
			"The size the text takes up (x width, y height; meters, or reference pixels on a UI), for fitting boxes and backgrounds to it");
		text.Property("rich", [](const TextRef& r) { return r.Get().Rich; }, [](const TextRef& r, bool v) { r.Get().Rich = v; },
			"Godot-style tags shape the text: [b], [i], [u], [s], [color=red], [size=24], [font=...], [outline_size=2], [shadow], "
			"[url=...] (clicks say 'link clicked'), [img]...[/img], [wave], [shake], [rainbow], [pulse], [fade], [tornado]; "
			"off, brackets show as typed");
		text.Property("bold_font", [](const TextRef& r) { return r.Get().BoldFontPath; }, [](const TextRef& r, const std::string& v) { r.Get().BoldFontPath = v; },
			"Rich text's bold face of font's family: a .ttf or .otf; empty finds one beside font named like it (Lato-Bold.ttf beside "
			"Lato-Regular.ttf), or Inter's for the built-in font");
		text.Property("italic_font", [](const TextRef& r) { return r.Get().ItalicFontPath; }, [](const TextRef& r, const std::string& v) { r.Get().ItalicFontPath = v; },
			"Rich text's italic face of font's family, found like bold_font when empty");
		text.Property("bold_italic_font", [](const TextRef& r) { return r.Get().BoldItalicFontPath; },
			[](const TextRef& r, const std::string& v) { r.Get().BoldItalicFontPath = v; },
			"Rich text's bold italic face of font's family, found like bold_font when empty");
		text.Property("visible_characters", [](const TextRef& r) { return r.Get().VisibleCharacters; },
			[](const TextRef& r, int v)
			{
				if (v < -1)
					throw ScriptValueError("visible_characters is 0 or more, or -1 for all");
				r.Get().VisibleCharacters = v;
			},
			"How many characters show from the start, for text that types itself out (with typing_speed) or is revealed by a script; "
			"-1 shows them all");
		text.Property("typing_speed", [](const TextRef& r) { return r.Get().TypingSpeed; },
			[](const TextRef& r, float v)
			{
				if (!std::isfinite(v) || v < 0.0f || v > 10000.0f)
					throw ScriptValueError("typing_speed is 0 to 10000 characters a second");
				r.Get().TypingSpeed = v;
			},
			"Characters a second visible_characters grows by while the game runs, from where it is, until all show; then it's -1 "
			"and the text says 'typed'. Set visible_characters to 0 to type again; 0 for no typing");
		text.ReadOnly("character_count", [](const TextRef& r) { return static_cast<int>(Scene::GetTextCharacterCount(r.Get())); },
			"How many characters visible_characters counts when all show (rich text's tags left out, an image one character)");
		text.ReadOnly("plain_text", [](const TextRef& r)
			{
				const TextComponent& c = r.Get();
				return c.Rich ? StripRichText(c.Text) : c.Text;
			}, "The words without rich text's tags (and images)");

		// --- UI -----------------------------------------------------------------
		using Limits = ParticleEmitterComponent;
		auto particles = api.template Class<ParticleEmitterRef>("ParticleEmitter",
			"Sends out particles (fire, sparks, smoke, dust) in a cone around the entity's local +Y: camera-facing pictures, or "
			"3D models that tumble, collide and land (look 'mesh': rock chunks, splinters; scripts hear 'debris landed'). It plays in "
			"the editor too, so the effect shows while you edit");
		particles.Property("play_on_start", [](const ParticleEmitterRef& r) { return r.Get().PlayOnStart; },
			[](const ParticleEmitterRef& r, bool v) { r.Get().PlayOnStart = v; }, "Starts playing by itself when the game starts");
		particles.Property("looping", [](const ParticleEmitterRef& r) { return r.Get().Looping; },
			[](const ParticleEmitterRef& r, bool v) { r.Get().Looping = v; }, "Starts a new cycle when one ends; otherwise it stops after one");
		particles.Property("duration", [](const ParticleEmitterRef& r) { return r.Get().Duration; },
			[](const ParticleEmitterRef& r, float v) { r.Get().Duration = Detail::ParticleValue("duration", v, Limits::MinDuration, Limits::MaxDuration, "0.05 to 3600"); },
			"Seconds one cycle lasts, from 0.05 to 3600");
		particles.Property("rate", [](const ParticleEmitterRef& r) { return r.Get().Rate; },
			[](const ParticleEmitterRef& r, float v)
			{
				const ParticleEmitterComponent& c = r.Get();
				r.Get().Rate = Detail::ParticleValue("rate", v, 0.0f, c.GetRateLimit(), c.SimulateOnGpu ? "0 to 1000000 on the GPU" : "0 to 10000");
			},
			"Particles per second while playing, from 0 to 10000 (1000000 on the GPU)");
		particles.Property("burst", [](const ParticleEmitterRef& r) { return static_cast<int>(r.Get().Burst); },
			[](const ParticleEmitterRef& r, int v) { r.Get().Burst = Detail::ParticleCount("burst", v, r.Get().SimulateOnGpu ? Limits::MaxGpuParticles : Limits::MaxBurst); },
			"Particles sent at once when each cycle starts, from 0 to 10000 (1000000 on the GPU)");
		particles.Property("max_particles", [](const ParticleEmitterRef& r) { return static_cast<int>(r.Get().MaxParticles); },
			[](const ParticleEmitterRef& r, int v) { r.Get().MaxParticles = Detail::ParticleCount("max_particles", v, r.Get().GetParticleLimit()); },
			"The most alive at once, from 0 to 10000 (1000000 on the GPU); past it no more are born");
		particles.Property("simulate_on_gpu", [](const ParticleEmitterRef& r) { return r.Get().SimulateOnGpu; },
			[](const ParticleEmitterRef& r, bool v)
			{
				if (v && r.Get().Look == ParticleLook::Mesh)
					throw ScriptValueError("A ParticleEmitter with look 'mesh' runs on the CPU, where its chunks can collide; set look to 'sprite' first");
				// Back on the CPU, counts above its limits come down to them.
				r.Get().SimulateOnGpu = v;
				r.Get().Clamp();
			},
			"The GPU moves and draws the particles: up to 1000000 alive. particle_count is then a few frames late");
		particles.Property("lifetime", [](const ParticleEmitterRef& r) { return r.Get().Lifetime; },
			[](const ParticleEmitterRef& r, float v) { r.Get().Lifetime = Detail::ParticleValue("lifetime", v, Limits::MinLifetime, Limits::MaxLifetime, "0.01 to 600"); },
			"Seconds each particle lives, from 0.01 to 600");
		particles.Property("lifetime_variation", [](const ParticleEmitterRef& r) { return r.Get().LifetimeVariation; },
			[](const ParticleEmitterRef& r, float v) { r.Get().LifetimeVariation = Detail::ParticleValue("lifetime_variation", v, 0.0f, 1.0f, "0 to 1"); },
			"How much lifetimes vary, from 0 (all the same) to 1 (anywhere from none to double)");
		particles.Property("speed", [](const ParticleEmitterRef& r) { return r.Get().Speed; },
			[](const ParticleEmitterRef& r, float v) { r.Get().Speed = Detail::ParticleValue("speed", v, 0.0f, Limits::MaxSpeed, "0 to 1000"); },
			"Meters per second particles leave at, from 0 to 1000");
		particles.Property("speed_variation", [](const ParticleEmitterRef& r) { return r.Get().SpeedVariation; },
			[](const ParticleEmitterRef& r, float v) { r.Get().SpeedVariation = Detail::ParticleValue("speed_variation", v, 0.0f, 1.0f, "0 to 1"); },
			"How much speeds vary, from 0 to 1, like lifetime_variation");
		particles.Property("spread_angle", [](const ParticleEmitterRef& r) { return r.Get().SpreadAngle; },
			[](const ParticleEmitterRef& r, float v) { r.Get().SpreadAngle = Detail::ParticleValue("spread_angle", v, 0.0f, 180.0f, "0 to 180"); },
			"Degrees from the entity's +Y they may leave at: 0 a straight line, 180 every way");
		particles.Property("shape", [](const ParticleEmitterRef& r) { return std::string(ParticleShapeToString(r.Get().Shape)); },
			[](const ParticleEmitterRef& r, const std::string& v) { r.Get().Shape = Detail::RequireParticleShape(v); },
			"Where particles are born: 'point' (the entity), 'sphere', 'box', 'ring' (a circle around +Y) or 'line' (along X)");
		particles.Property("shape_size", [](const ParticleEmitterRef& r) { return r.Get().ShapeSize; },
			[](const ParticleEmitterRef& r, const glm::vec3& v)
			{
				for (int axis = 0; axis < 3; axis++)
					Detail::ParticleValue("shape_size", v[axis], 0.0f, Limits::MaxShapeSize, "0 to 1000 on each axis");
				r.Get().ShapeSize = v;
			}, "A sphere's or ring's radius (x), a line's length (x) or a box's half size, in meters");
		particles.Property("outward", [](const ParticleEmitterRef& r) { return r.Get().Outward; },
			[](const ParticleEmitterRef& r, bool v) { r.Get().Outward = v; },
			"Particles leave away from the center (bursts, rings that expand) instead of up +Y; spread_angle tilts them");
		particles.Property("gravity_scale", [](const ParticleEmitterRef& r) { return r.Get().GravityScale; },
			[](const ParticleEmitterRef& r, float v) { r.Get().GravityScale = Detail::ParticleValue("gravity_scale", v, -Limits::MaxGravityScale, Limits::MaxGravityScale, "-100 to 100"); },
			"How much the scene's gravity pulls them: 0 none, 1 full, below 0 they rise");
		particles.Property("drag", [](const ParticleEmitterRef& r) { return r.Get().Drag; },
			[](const ParticleEmitterRef& r, float v) { r.Get().Drag = Detail::ParticleValue("drag", v, 0.0f, Limits::MaxDrag, "0 to 100"); },
			"Air resistance, from 0 to 100: how quickly they slow down");
		particles.Property("noise_strength", [](const ParticleEmitterRef& r) { return r.Get().NoiseStrength; },
			[](const ParticleEmitterRef& r, float v) { r.Get().NoiseStrength = Detail::ParticleValue("noise_strength", v, 0.0f, Limits::MaxNoise, "0 to 1000"); },
			"A swirling push, in m/s² (wisps, embers, curling smoke); 0 is none");
		particles.Property("noise_frequency", [](const ParticleEmitterRef& r) { return r.Get().NoiseFrequency; },
			[](const ParticleEmitterRef& r, float v) { r.Get().NoiseFrequency = Detail::ParticleValue("noise_frequency", v, 0.0f, Limits::MaxNoiseFrequency, "0 to 100"); },
			"How tight the swirls are: swirls per meter, from 0 to 100");
		particles.Property("noise_speed", [](const ParticleEmitterRef& r) { return r.Get().NoiseSpeed; },
			[](const ParticleEmitterRef& r, float v) { r.Get().NoiseSpeed = Detail::ParticleValue("noise_speed", v, 0.0f, Limits::MaxNoiseSpeed, "0 to 100"); },
			"How fast the swirls change, from 0 (still) to 100");
		particles.Property("start_size", [](const ParticleEmitterRef& r) { return r.Get().StartSize; },
			[](const ParticleEmitterRef& r, float v) { r.Get().StartSize = Detail::ParticleValue("start_size", v, 0.0f, Limits::MaxSize, "0 to 1000"); },
			"Meters across when born");
		particles.Property("end_size", [](const ParticleEmitterRef& r) { return r.Get().EndSize; },
			[](const ParticleEmitterRef& r, float v) { r.Get().EndSize = Detail::ParticleValue("end_size", v, 0.0f, Limits::MaxSize, "0 to 1000"); },
			"Meters across when it dies");
		particles.Property("size_curve", [](const ParticleEmitterRef& r) { return Detail::FromCurve(r.Get().SizeCurve); },
			[](const ParticleEmitterRef& r, const ScriptValue& v) { r.Get().SizeCurve = Detail::ToCurve(v, "size_curve", "size"); },
			"Size over life as up to 8 [time, size] keys (time 0 born to 1 dies; size multiplies start_size), straight between keys, "
			"like [[0, 0], [0.2, 1], [1, 0]] to grow then shrink. [] goes from start_size to end_size");
		particles.Property("start_color", [](const ParticleEmitterRef& r) { return ColorValue { r.Get().StartColor }; },
			[](const ParticleEmitterRef& r, const ColorValue& v) { r.Get().StartColor = Detail::ParticleColor("start_color", v); },
			"Color and alpha when born (each 0 to 1)");
		particles.Property("end_color", [](const ParticleEmitterRef& r) { return ColorValue { r.Get().EndColor }; },
			[](const ParticleEmitterRef& r, const ColorValue& v) { r.Get().EndColor = Detail::ParticleColor("end_color", v); },
			"Color and alpha when it dies; set alpha to 0 to fade out");
		particles.Property("color_gradient", [](const ParticleEmitterRef& r) { return Detail::FromColorGradient(r.Get().ColorGradient); },
			[](const ParticleEmitterRef& r, const ScriptValue& v) { r.Get().ColorGradient = Detail::ToColorGradient(v); },
			"Color over life as up to 8 [time, red, green, blue, alpha] keys (each 0 to 1), like [[0, 1, 1, 1, 1], [0.3, 0.3, 0.6, 1, 1], "
			"[1, 0, 0, 1, 0]] for a white flash fading to blue. [] goes from start_color to end_color");
		particles.Property("intensity", [](const ParticleEmitterRef& r) { return r.Get().Intensity; },
			[](const ParticleEmitterRef& r, float v) { r.Get().Intensity = Detail::ParticleValue("intensity", v, 0.0f, Limits::MaxIntensity, "0 to 1000"); },
			"Brightness, from 0 to 1000; above 1 they glow");
		particles.Property("blend", [](const ParticleEmitterRef& r) { return std::string(ParticleBlendToString(r.Get().Blend)); },
			[](const ParticleEmitterRef& r, const std::string& v) { r.Get().Blend = Detail::RequireParticleBlend("particle", v); },
			"'additive' adds light (fire, sparks); 'alpha' covers what's behind (smoke, dust)");
		particles.Property("texture", [](const ParticleEmitterRef& r) { return r.Get().TexturePath; },
			[](const ParticleEmitterRef& r, const std::string& v) { r.Get().TexturePath = v; },
			"The image each particle shows (an asset path); empty for a soft round dot");
		particles.Property("draw_shader", [](const ParticleEmitterRef& r) { return r.Get().DrawShader.ShaderPath; },
			[](const ParticleEmitterRef& r, const std::string& path) { Detail::SetShaderPath(r.Get().DrawShader, path); },
			"The particle_draw shader (.bshader) each particle draws with, or \"\" for the built-in look; see docs/Shaders.md");
		particles.ReadOnly("draw_shader_parameters", [](const ParticleEmitterRef& r) { return Detail::ShaderParameterNames(r.Get().DrawShader); },
			"The names of the shader's settings (its uniforms), in the file's order");
		particles.ReadOnly("draw_shader_errors", [](const ParticleEmitterRef& r) { return r.Get().DrawShader.GetErrors(); },
			"Why the shader isn't used, as 'file:line: message' (empty when it compiled)");
		particles.Method("set_draw_shader_parameter", [](const ParticleEmitterRef& r, const std::string& name, const ScriptValue& value)
			{
				Detail::SetShaderParameter(r.Get().DrawShader, "A ParticleEmitter's draw shader", name, value);
			}, "Sets one of the shader's settings: a number, true or false, a vector, Vec4 or Color, or a texture's path",
			Arg("name"), Arg("value"));
		particles.Method("get_draw_shader_parameter", [](const ParticleEmitterRef& r, const std::string& name)
			{
				return Detail::GetShaderParameter(r.Get().DrawShader, "A ParticleEmitter's draw shader", name);
			}, "One of the shader's settings, or the shader's default", Arg("name"));
		particles.Property("motion_shader", [](const ParticleEmitterRef& r) { return r.Get().MotionShader.ShaderPath; },
			[](const ParticleEmitterRef& r, const std::string& path) { Detail::SetShaderPath(r.Get().MotionShader, path); },
			"The particles shader (.bshader) whose start() and process() move the particles, or \"\" for none; GPU particles "
			"only (simulate_on_gpu); see docs/Shaders.md");
		particles.ReadOnly("motion_shader_parameters", [](const ParticleEmitterRef& r) { return Detail::ShaderParameterNames(r.Get().MotionShader); },
			"The names of the motion shader's settings (its uniforms), in the file's order");
		particles.ReadOnly("motion_shader_errors", [](const ParticleEmitterRef& r) { return r.Get().MotionShader.GetErrors(); },
			"Why the motion shader isn't used, as 'file:line: message' (empty when it compiled)");
		particles.Method("set_motion_shader_parameter", [](const ParticleEmitterRef& r, const std::string& name, const ScriptValue& value)
			{
				Detail::SetShaderParameter(r.Get().MotionShader, "A ParticleEmitter's motion shader", name, value);
			}, "Sets one of the motion shader's settings: a number, true or false, a vector, Vec4 or Color, or a texture's path",
			Arg("name"), Arg("value"));
		particles.Method("get_motion_shader_parameter", [](const ParticleEmitterRef& r, const std::string& name)
			{
				return Detail::GetShaderParameter(r.Get().MotionShader, "A ParticleEmitter's motion shader", name);
			}, "One of the motion shader's settings, or the shader's default", Arg("name"));
		particles.Property("flipbook_columns", [](const ParticleEmitterRef& r) { return static_cast<int>(r.Get().FlipbookColumns); },
			[](const ParticleEmitterRef& r, int v) { r.Get().FlipbookColumns = Detail::FlipbookCount("flipbook_columns", v); },
			"A flipbook texture's columns of frames, from 1 to 16 (frames go left to right, then top to bottom)");
		particles.Property("flipbook_rows", [](const ParticleEmitterRef& r) { return static_cast<int>(r.Get().FlipbookRows); },
			[](const ParticleEmitterRef& r, int v) { r.Get().FlipbookRows = Detail::FlipbookCount("flipbook_rows", v); },
			"A flipbook texture's rows of frames, from 1 to 16");
		particles.Property("flipbook_fps", [](const ParticleEmitterRef& r) { return r.Get().FlipbookFps; },
			[](const ParticleEmitterRef& r, float v) { r.Get().FlipbookFps = Detail::ParticleValue("flipbook_fps", v, 0.0f, Limits::MaxFlipbookFps, "0 to 240"); },
			"Flipbook frames per second, from 0 to 240; 0 plays the whole sheet once over each particle's life");
		particles.Property("flipbook_random_start", [](const ParticleEmitterRef& r) { return r.Get().FlipbookRandomStart; },
			[](const ParticleEmitterRef& r, bool v) { r.Get().FlipbookRandomStart = v; }, "Each particle starts on a random frame");
		particles.Property("facing", [](const ParticleEmitterRef& r) { return std::string(ParticleFacingToString(r.Get().Facing)); },
			[](const ParticleEmitterRef& r, const std::string& v) { r.Get().Facing = Detail::RequireParticleFacing(v); },
			"'camera' faces the camera; 'stretched' stretches along the way each moves (streaks, rain); 'flat' lies across the entity's +Y (ground rings, shockwaves)");
		particles.Property("stretch_amount", [](const ParticleEmitterRef& r) { return r.Get().StretchAmount; },
			[](const ParticleEmitterRef& r, float v) { r.Get().StretchAmount = Detail::ParticleValue("stretch_amount", v, 0.0f, Limits::MaxStretch, "0 to 10"); },
			"For 'stretched': seconds of motion its length shows (length = speed × this + size), from 0 to 10");
		particles.Property("start_rotation", [](const ParticleEmitterRef& r) { return r.Get().StartRotation; },
			[](const ParticleEmitterRef& r, float v) { r.Get().StartRotation = Detail::ParticleValue("start_rotation", v, -360.0f, 360.0f, "-360 to 360"); },
			"Degrees each particle is turned when born");
		particles.Property("rotation_variation", [](const ParticleEmitterRef& r) { return r.Get().RotationVariation; },
			[](const ParticleEmitterRef& r, float v) { r.Get().RotationVariation = Detail::ParticleValue("rotation_variation", v, 0.0f, 180.0f, "0 to 180"); },
			"Degrees the start rotation varies either way, from 0 to 180 (180: any angle)");
		particles.Property("spin_speed", [](const ParticleEmitterRef& r) { return r.Get().SpinSpeed; },
			[](const ParticleEmitterRef& r, float v) { r.Get().SpinSpeed = Detail::ParticleValue("spin_speed", v, -Limits::MaxSpin, Limits::MaxSpin, "-7200 to 7200"); },
			"Degrees per second each particle turns (below 0 the other way)");
		particles.Property("spin_variation", [](const ParticleEmitterRef& r) { return r.Get().SpinVariation; },
			[](const ParticleEmitterRef& r, float v) { r.Get().SpinVariation = Detail::ParticleValue("spin_variation", v, 0.0f, Limits::MaxSpin, "0 to 7200"); },
			"Degrees per second the spin varies either way");
		particles.Property("world_space", [](const ParticleEmitterRef& r) { return r.Get().WorldSpace; },
			[](const ParticleEmitterRef& r, bool v)
			{
				const ParticleEmitterComponent& c = r.Get();
				if (!v && c.Look == ParticleLook::Mesh && c.Collision != ParticleCollision::None)
					throw ScriptValueError("A ParticleEmitter whose chunks collide keeps them in world space; set collision to 'none' first");
				r.Get().WorldSpace = v;
			},
			"Born particles stay where they are when the entity moves; off, they move with it");
		particles.Property("look", [](const ParticleEmitterRef& r) { return std::string(ParticleLookToString(r.Get().Look)); },
			[](const ParticleEmitterRef& r, const std::string& v)
			{
				const std::optional<ParticleLook> look = ParticleLookFromString(v);
				if (!look)
					throw ScriptValueError("Unknown particle look '" + v + "'. Looks: sprite, mesh");
				r.Get().Look = *look;
				r.Get().Clamp();
			}, "'sprite' draws flat pictures (fire, smoke, sparks); 'mesh' draws 3D models that tumble (rock chunks, splinters, "
			"shell casings), on the CPU, with size scaling each model (1 is its own size)");
		particles.Property("meshes", [](const ParticleEmitterRef& r) { return r.Get().Meshes; },
			[](const ParticleEmitterRef& r, const std::vector<std::string>& v)
			{
				if (v.size() > Limits::MaxMeshes)
					throw ScriptValueError("A ParticleEmitter has at most 16 meshes");
				r.Get().Meshes = v;
			}, "For look 'mesh': the models (asset paths) each particle is one of, picked at random");
		particles.Property("mesh_parts", [](const ParticleEmitterRef& r) { return r.Get().MeshParts; },
			[](const ParticleEmitterRef& r, bool v) { r.Get().MeshParts = v; },
			"For look 'mesh': the first model's parts fly apart instead, one particle each, starting where each part is in the "
			"model (break a crate into its boards: burst = its number of parts)");
		particles.Property("mesh_material", [](const ParticleEmitterRef& r) { return r.Get().MeshMaterialPath; },
			[](const ParticleEmitterRef& r, const std::string& v) { r.Get().MeshMaterialPath = v; },
			"A material (.bmat) for every model; empty for the models' own");
		particles.Property("collision", [](const ParticleEmitterRef& r) { return std::string(ParticleCollisionToString(r.Get().Collision)); },
			[](const ParticleEmitterRef& r, const std::string& v)
			{
				const std::optional<ParticleCollision> collision = ParticleCollisionFromString(v);
				if (!collision)
					throw ScriptValueError("Unknown particle collision '" + v + "'. Collisions: none, light, full");
				r.Get().Collision = *collision;
				r.Get().Clamp();
			}, "For look 'mesh', while the game plays: 'none' passes through everything; 'light' bounces chunks off colliders "
			"and lets them come to rest, pushing nothing (hundreds at once); 'full' makes each a rigid body that piles up and "
			"pushes things (up to 200). Colliding chunks stay in world space");
		particles.Property("bounce", [](const ParticleEmitterRef& r) { return r.Get().Bounce; },
			[](const ParticleEmitterRef& r, float v) { r.Get().Bounce = Detail::ParticleValue("bounce", v, 0.0f, 1.0f, "0 to 1"); },
			"How much speed a chunk keeps bouncing off something, from 0 to 1");
		particles.Property("friction", [](const ParticleEmitterRef& r) { return r.Get().Friction; },
			[](const ParticleEmitterRef& r, float v) { r.Get().Friction = Detail::ParticleValue("friction", v, 0.0f, 1.0f, "0 to 1"); },
			"How much a chunk slows sliding along something, from 0 to 1");
		particles.Property("min_impact_speed", [](const ParticleEmitterRef& r) { return r.Get().MinImpactSpeed; },
			[](const ParticleEmitterRef& r, float v) { r.Get().MinImpactSpeed = Detail::ParticleValue("min_impact_speed", v, 0.0f, Limits::MaxImpactSpeed, "0 to 1000"); },
			"Meters per second: a chunk's first hit at least this hard is its landing, with dust, a sound and the 'debris landed' event");
		particles.Property("dust", [](const ParticleEmitterRef& r) { return r.Get().Dust; },
			[](const ParticleEmitterRef& r, bool v) { r.Get().Dust = v; }, "A puff of dust where each chunk lands");
		particles.Property("dust_color", [](const ParticleEmitterRef& r) { return ColorValue { r.Get().DustColor }; },
			[](const ParticleEmitterRef& r, const ColorValue& v) { r.Get().DustColor = Detail::ParticleColor("dust_color", v); },
			"The dust's color and alpha (each 0 to 1)");
		particles.Property("dust_size", [](const ParticleEmitterRef& r) { return r.Get().DustSize; },
			[](const ParticleEmitterRef& r, float v) { r.Get().DustSize = Detail::ParticleValue("dust_size", v, 0.0f, Limits::MaxSize, "0 to 1000"); },
			"Meters across a puff of dust grows to");
		particles.Property("landing_sound", [](const ParticleEmitterRef& r) { return r.Get().LandingSound; },
			[](const ParticleEmitterRef& r, const std::string& v) { r.Get().LandingSound = v; },
			"A sound (asset path) played where each chunk lands, on the Effects bus; empty for none");
		particles.Property("landing_volume", [](const ParticleEmitterRef& r) { return r.Get().LandingVolume; },
			[](const ParticleEmitterRef& r, float v) { r.Get().LandingVolume = Detail::ParticleValue("landing_volume", v, 0.0f, 4.0f, "0 to 4"); },
			"The landing sound's volume, from 0 to 4 (1 as recorded)");
		particles.Property("landing_pitch_variation", [](const ParticleEmitterRef& r) { return r.Get().LandingPitchVariation; },
			[](const ParticleEmitterRef& r, float v) { r.Get().LandingPitchVariation = Detail::ParticleValue("landing_pitch_variation", v, 0.0f, 1.0f, "0 to 1"); },
			"How much each landing's pitch varies either way, from 0 to 1 (0.15: up to 15 percent higher or lower)");
		particles.Method("play", [](const ParticleEmitterRef& r) { ParticleSystem::Play(r.Get()); },
			"Starts a cycle (sending its burst), whether or not it was playing");
		particles.Method("stop", [](const ParticleEmitterRef& r, bool clear) { ParticleSystem::Stop(r.Get(), clear); },
			"Stops sending particles. The live ones live out their lives, unless 'clear' removes them now", Arg("clear", false));
		particles.Method("emit", [](const ParticleEmitterRef& r, int count) { ParticleSystem::Emit(r.Get(), Detail::ParticleCount("emit count", count, r.Get().GetParticleLimit())); },
			"Sends 'count' particles at once (up to 10000, or 1000000 on the GPU), playing or not", Arg("count"));
		particles.ReadOnly("is_playing", [](const ParticleEmitterRef& r)
			{
				// One that plays on start counts as playing before its first update.
				const ParticleEmitterComponent& c = r.Get();
				return c.RuntimePlaying || (!c.RuntimeStarted && c.PlayOnStart);
			}, "Whether it's sending particles");
		particles.ReadOnly("particle_count", [](const ParticleEmitterRef& r)
			{
				const ParticleEmitterComponent& c = r.Get();
				if (c.SimulateOnGpu)
					return c.RuntimeGpu ? static_cast<int>(c.RuntimeGpu->GetAliveCount()) : 0;
				return static_cast<int>(c.RuntimeParticles.size());
			}, "How many are alive now (on the GPU, as it reported a few frames ago)");

		using TrailLimits = TrailComponent;
		auto trail = api.template Class<TrailRef>("Trail",
			"A ribbon that follows the entity, left behind where it has been and fading out: sword slashes, comet tails, spell "
			"streaks, tire tracks. It faces the camera, spreads along the entity's up, or lies flat (facing), and shows in the editor too "
			"when you move the entity");
		trail.Property("emitting", [](const TrailRef& r) { return r.Get().Emitting; }, [](const TrailRef& r, bool v) { r.Get().Emitting = v; },
			"Leaves new points while the entity moves; off, the trail lets go of the entity and shrinks away");
		trail.Property("lifetime", [](const TrailRef& r) { return r.Get().Lifetime; },
			[](const TrailRef& r, float v) { r.Get().Lifetime = Detail::RangeValue("A Trail's lifetime", v, TrailLimits::MinLifetime, TrailLimits::MaxLifetime, "0.01 to 60"); },
			"Seconds each point lasts: how long the trail is, in time");
		trail.Property("facing", [](const TrailRef& r) { return std::string(TrailFacingToString(r.Get().Facing)); },
			[](const TrailRef& r, const std::string& v)
			{
				const std::optional<TrailFacing> facing = TrailFacingFromString(v);
				if (!facing)
					throw ScriptValueError("Unknown trail facing '" + v + "'. Facings: camera, entity, ground");
				r.Get().Facing = *facing;
			}, "'camera' turns it to the camera; 'entity' spreads it along the entity's up (Y) as it was at each point, "
			"for a sword's swipe; 'ground' lays it flat, facing up, for tire tracks");
		trail.Property("min_distance", [](const TrailRef& r) { return r.Get().MinDistance; },
			[](const TrailRef& r, float v) { r.Get().MinDistance = Detail::RangeValue("A Trail's min_distance", v, TrailLimits::MinMinDistance, TrailLimits::MaxMinDistance, "0.001 to 100"); },
			"Meters the entity moves before the trail leaves another point (smaller is smoother)");
		trail.Property("max_points", [](const TrailRef& r) { return static_cast<int>(r.Get().MaxPoints); },
			[](const TrailRef& r, int v)
			{
				if (v < 2 || v > static_cast<int>(TrailLimits::MaxMaxPoints))
					throw ScriptValueError("A Trail's max_points is from 2 to 4096");
				r.Get().MaxPoints = static_cast<uint32_t>(v);
			}, "The most points it keeps; the oldest go first");
		trail.Property("start_width", [](const TrailRef& r) { return r.Get().StartWidth; },
			[](const TrailRef& r, float v) { r.Get().StartWidth = Detail::RangeValue("A Trail's start_width", v, 0.0f, TrailLimits::MaxWidth, "0 to 1000"); },
			"Meters across at the entity");
		trail.Property("end_width", [](const TrailRef& r) { return r.Get().EndWidth; },
			[](const TrailRef& r, float v) { r.Get().EndWidth = Detail::RangeValue("A Trail's end_width", v, 0.0f, TrailLimits::MaxWidth, "0 to 1000"); },
			"Meters across at its tail");
		trail.Property("width_curve", [](const TrailRef& r) { return Detail::FromCurve(r.Get().WidthCurve); },
			[](const TrailRef& r, const ScriptValue& v) { r.Get().WidthCurve = Detail::ToCurve(v, "width_curve", "width"); },
			"Width along the trail as up to 8 [time, width] keys (0 at the entity, 1 at the tail; width multiplies start_width). "
			"[] goes from start_width to end_width");
		trail.Property("start_color", [](const TrailRef& r) { return ColorValue { r.Get().StartColor }; },
			[](const TrailRef& r, const ColorValue& v) { r.Get().StartColor = Detail::EffectColor("Trail", "start_color", v); }, "Color and alpha at the entity");
		trail.Property("end_color", [](const TrailRef& r) { return ColorValue { r.Get().EndColor }; },
			[](const TrailRef& r, const ColorValue& v) { r.Get().EndColor = Detail::EffectColor("Trail", "end_color", v); }, "Color and alpha at the tail");
		trail.Property("color_gradient", [](const TrailRef& r) { return Detail::FromColorGradient(r.Get().ColorGradient); },
			[](const TrailRef& r, const ScriptValue& v) { r.Get().ColorGradient = Detail::ToColorGradient(v); },
			"Color along the trail as up to 8 [time, red, green, blue, alpha] keys (0 at the entity, 1 at the tail). [] goes from start_color to end_color");
		trail.Property("intensity", [](const TrailRef& r) { return r.Get().Intensity; },
			[](const TrailRef& r, float v) { r.Get().Intensity = Detail::RangeValue("A Trail's intensity", v, 0.0f, ParticleEmitterComponent::MaxIntensity, "0 to 1000"); },
			"Brightness, from 0 to 1000; above 1 it glows");
		trail.Property("blend", [](const TrailRef& r) { return std::string(ParticleBlendToString(r.Get().Blend)); },
			[](const TrailRef& r, const std::string& v) { r.Get().Blend = Detail::RequireParticleBlend("trail", v); },
			"'additive' adds light (glows, magic); 'alpha' covers what's behind (smoke, tire marks)");
		trail.Property("texture", [](const TrailRef& r) { return r.Get().TexturePath; },
			[](const TrailRef& r, const std::string& v) { r.Get().TexturePath = v; }, "An image along the trail (an asset path); empty is soft toward its edges");
		trail.Property("shader", [](const TrailRef& r) { return r.Get().Shader.ShaderPath; },
			[](const TrailRef& r, const std::string& path) { Detail::SetShaderPath(r.Get().Shader, path); },
			"The particle_draw shader (.bshader) the trail draws with, or \"\" for the built-in look; see docs/Shaders.md");
		trail.ReadOnly("shader_parameters", [](const TrailRef& r) { return Detail::ShaderParameterNames(r.Get().Shader); },
			"The names of the shader's settings (its uniforms), in the file's order");
		trail.ReadOnly("shader_errors", [](const TrailRef& r) { return r.Get().Shader.GetErrors(); },
			"Why the shader isn't used, as 'file:line: message' (empty when it compiled)");
		trail.Method("set_shader_parameter", [](const TrailRef& r, const std::string& name, const ScriptValue& value)
			{
				Detail::SetShaderParameter(r.Get().Shader, "A Trail's shader", name, value);
			}, "Sets one of the shader's settings: a number, true or false, a vector, Vec4 or Color, or a texture's path",
			Arg("name"), Arg("value"));
		trail.Method("get_shader_parameter", [](const TrailRef& r, const std::string& name)
			{
				return Detail::GetShaderParameter(r.Get().Shader, "A Trail's shader", name);
			}, "One of the shader's settings, or the shader's default", Arg("name"));
		trail.Property("texture_mode", [](const TrailRef& r) { return std::string(TrailTextureModeToString(r.Get().TextureMode)); },
			[](const TrailRef& r, const std::string& v)
			{
				const std::optional<TrailTextureMode> mode = TrailTextureModeFromString(v);
				if (!mode)
					throw ScriptValueError("Unknown trail texture_mode '" + v + "'. Modes: stretch, tile");
				r.Get().TextureMode = *mode;
			}, "'stretch' lays the texture once along the whole trail; 'tile' repeats it every tile_length meters");
		trail.Property("tile_length", [](const TrailRef& r) { return r.Get().TileLength; },
			[](const TrailRef& r, float v) { r.Get().TileLength = Detail::RangeValue("A Trail's tile_length", v, TrailLimits::MinTileLength, TrailLimits::MaxTileLength, "0.01 to 1000"); },
			"For 'tile': meters one copy of the texture covers");
		trail.Method("clear", [](const TrailRef& r) { TrailSystem::Clear(r.Get()); }, "Forgets every point at once (after a teleport, say)");
		trail.ReadOnly("point_count", [](const TrailRef& r) { return static_cast<int>(r.Get().RuntimePoints.size()); }, "How many points it has now");

		using BeamLimits = BeamComponent;
		auto beam = api.template Class<BeamRef>("Beam",
			"A glowing strip from the entity to a point, another entity, or whatever it hits along its forward: lasers, lightning, "
			"tethers, healing rays. It faces the camera along its length, and can scroll its texture and wobble");
		beam.Property("active", [](const BeamRef& r) { return r.Get().Active; }, [](const BeamRef& r, bool v) { r.Get().Active = v; },
			"Off, it isn't drawn and doesn't cast");
		beam.Property("end_mode", [](const BeamRef& r) { return std::string(BeamEndModeToString(r.Get().EndMode)); },
			[](const BeamRef& r, const std::string& v)
			{
				const std::optional<BeamEndMode> mode = BeamEndModeFromString(v);
				if (!mode)
					throw ScriptValueError("Unknown beam end_mode '" + v + "'. Modes: point, entity, raycast");
				r.Get().EndMode = *mode;
			}, "'point' ends at end_point; 'entity' at target; 'raycast' along the entity's forward (-Z) until it hits something, at most length");
		beam.Property("end_point", [](const BeamRef& r) { return r.Get().EndPoint; },
			[](const BeamRef& r, const glm::vec3& v)
			{
				for (int axis = 0; axis < 3; axis++)
					Detail::RangeValue("A Beam's end_point", v[axis], -BeamLimits::MaxLength, BeamLimits::MaxLength, "-10000 to 10000 on each axis");
				r.Get().EndPoint = v;
			}, "For 'point': where it ends, in the entity's own space (it turns and moves with the entity)");
		beam.Property("length", [](const BeamRef& r) { return r.Get().Length; },
			[](const BeamRef& r, float v) { r.Get().Length = Detail::RangeValue("A Beam's length", v, 0.0f, BeamLimits::MaxLength, "0 to 10000"); },
			"For 'raycast': the farthest it reaches, in meters");
		beam.Property("start_width", [](const BeamRef& r) { return r.Get().StartWidth; },
			[](const BeamRef& r, float v) { r.Get().StartWidth = Detail::RangeValue("A Beam's start_width", v, 0.0f, BeamLimits::MaxWidth, "0 to 1000"); },
			"Meters across at the entity");
		beam.Property("end_width", [](const BeamRef& r) { return r.Get().EndWidth; },
			[](const BeamRef& r, float v) { r.Get().EndWidth = Detail::RangeValue("A Beam's end_width", v, 0.0f, BeamLimits::MaxWidth, "0 to 1000"); },
			"Meters across at its end");
		beam.Property("start_color", [](const BeamRef& r) { return ColorValue { r.Get().StartColor }; },
			[](const BeamRef& r, const ColorValue& v) { r.Get().StartColor = Detail::EffectColor("Beam", "start_color", v); }, "Color and alpha at the entity");
		beam.Property("end_color", [](const BeamRef& r) { return ColorValue { r.Get().EndColor }; },
			[](const BeamRef& r, const ColorValue& v) { r.Get().EndColor = Detail::EffectColor("Beam", "end_color", v); }, "Color and alpha at its end");
		beam.Property("intensity", [](const BeamRef& r) { return r.Get().Intensity; },
			[](const BeamRef& r, float v) { r.Get().Intensity = Detail::RangeValue("A Beam's intensity", v, 0.0f, ParticleEmitterComponent::MaxIntensity, "0 to 1000"); },
			"Brightness, from 0 to 1000; above 1 it glows");
		beam.Property("blend", [](const BeamRef& r) { return std::string(ParticleBlendToString(r.Get().Blend)); },
			[](const BeamRef& r, const std::string& v) { r.Get().Blend = Detail::RequireParticleBlend("beam", v); },
			"'additive' adds light; 'alpha' covers what's behind");
		beam.Property("texture", [](const BeamRef& r) { return r.Get().TexturePath; },
			[](const BeamRef& r, const std::string& v) { r.Get().TexturePath = v; }, "An image repeated along it (an asset path); empty is soft toward its edges");
		beam.Property("shader", [](const BeamRef& r) { return r.Get().Shader.ShaderPath; },
			[](const BeamRef& r, const std::string& path) { Detail::SetShaderPath(r.Get().Shader, path); },
			"The particle_draw shader (.bshader) the beam draws with, or \"\" for the built-in look; see docs/Shaders.md");
		beam.ReadOnly("shader_parameters", [](const BeamRef& r) { return Detail::ShaderParameterNames(r.Get().Shader); },
			"The names of the shader's settings (its uniforms), in the file's order");
		beam.ReadOnly("shader_errors", [](const BeamRef& r) { return r.Get().Shader.GetErrors(); },
			"Why the shader isn't used, as 'file:line: message' (empty when it compiled)");
		beam.Method("set_shader_parameter", [](const BeamRef& r, const std::string& name, const ScriptValue& value)
			{
				Detail::SetShaderParameter(r.Get().Shader, "A Beam's shader", name, value);
			}, "Sets one of the shader's settings: a number, true or false, a vector, Vec4 or Color, or a texture's path",
			Arg("name"), Arg("value"));
		beam.Method("get_shader_parameter", [](const BeamRef& r, const std::string& name)
			{
				return Detail::GetShaderParameter(r.Get().Shader, "A Beam's shader", name);
			}, "One of the shader's settings, or the shader's default", Arg("name"));
		beam.Property("tile_length", [](const BeamRef& r) { return r.Get().TileLength; },
			[](const BeamRef& r, float v) { r.Get().TileLength = Detail::RangeValue("A Beam's tile_length", v, BeamLimits::MinTileLength, BeamLimits::MaxTileLength, "0.01 to 1000"); },
			"Meters one copy of the texture covers");
		beam.Property("scroll_speed", [](const BeamRef& r) { return r.Get().ScrollSpeed; },
			[](const BeamRef& r, float v) { r.Get().ScrollSpeed = Detail::RangeValue("A Beam's scroll_speed", v, -BeamLimits::MaxScrollSpeed, BeamLimits::MaxScrollSpeed, "-1000 to 1000"); },
			"Texture copies per second it scrolls outward from the entity (below 0, inward)");
		beam.Property("segments", [](const BeamRef& r) { return static_cast<int>(r.Get().Segments); },
			[](const BeamRef& r, int v)
			{
				if (v < static_cast<int>(BeamLimits::MinSegments) || v > static_cast<int>(BeamLimits::MaxSegments))
					throw ScriptValueError("A Beam's segments is from 1 to 256");
				r.Get().Segments = static_cast<uint32_t>(v);
			}, "Pieces it's drawn in, from 1 to 256: more is smoother when it wobbles");
		beam.Property("noise_amplitude", [](const BeamRef& r) { return r.Get().NoiseAmplitude; },
			[](const BeamRef& r, float v) { r.Get().NoiseAmplitude = Detail::RangeValue("A Beam's noise_amplitude", v, 0.0f, BeamLimits::MaxNoiseAmplitude, "0 to 100"); },
			"Meters it wobbles sideways at its middle (its ends stay put): lightning, crackling energy; 0 is straight");
		beam.Property("noise_frequency", [](const BeamRef& r) { return r.Get().NoiseFrequency; },
			[](const BeamRef& r, float v) { r.Get().NoiseFrequency = Detail::RangeValue("A Beam's noise_frequency", v, 0.0f, BeamLimits::MaxNoiseFrequency, "0 to 100"); },
			"Wobbles per meter along it");
		beam.Property("noise_speed", [](const BeamRef& r) { return r.Get().NoiseSpeed; },
			[](const BeamRef& r, float v) { r.Get().NoiseSpeed = Detail::RangeValue("A Beam's noise_speed", v, 0.0f, BeamLimits::MaxNoiseSpeed, "0 to 1000"); },
			"How fast the wobble changes");
		beam.ReadOnly("end_position", [](const BeamRef& r) { return r.Get().RuntimeEnd; },
			"Where it ended this frame, in world space (for 'raycast', where it hit or its full length)");
		beam.ReadOnly("is_hitting", [](const BeamRef& r) { return r.Get().RuntimeHit; }, "For 'raycast': whether it stopped on something this frame");
		beam.ReadOnly("hit_normal", [](const BeamRef& r) { return r.Get().RuntimeHitNormal; },
			"For 'raycast': which way the surface it stopped on faces (for sparks and scorch marks)");

		using ShapeLimits = EffectShapeComponent;
		auto pathClass = api.template Class<PathRef>("Path",
			"A curve through points that entities follow and meshes are laid along: patrol routes, rails, roads, camera tracks. "
			"Positions given and returned here are in world space; the points stay with the entity when it moves");
		pathClass.ReadOnly("point_count", [](const PathRef& r) { return static_cast<int>(r.Get().Points.size()); }, "How many points it has");
		pathClass.Property("closed", [](const PathRef& r) { return r.Get().Closed; }, [](const PathRef& r, bool v) { r.Get().Closed = v; },
			"True when the last point joins back to the first, making a loop");
		pathClass.ReadOnly("length", [](const PathRef& r) { return PathSystem::GetCurve(r.Get()).GetLength() * Detail::PathScale(r); },
			"Meters along the whole curve, in the world");
		pathClass.Method("point", [](const PathRef& r, ScriptPosition index) { return Detail::PathToWorld(r, r.Get().Points[Detail::PathIndex(r, index.Value)].Position); },
			"Where point 'index' is ({first} is the first)", Arg("index"));
		pathClass.Method("set_point", [](const PathRef& r, ScriptPosition index, const glm::vec3& position)
			{
				r.Get().Points[Detail::PathIndex(r, index.Value)].Position = Detail::PathToLocal(r, position);
			}, "Moves point 'index' to a position", Arg("index"), Arg("position"));
		pathClass.Method("add_point", [](const PathRef& r, const glm::vec3& position, ScriptPosition index)
			{
				std::vector<PathPoint>& points = r.Get().Points;
				if (points.size() >= PathComponent::MaxPoints)
					throw ScriptValueError("A Path has at most " + std::to_string(PathComponent::MaxPoints) + " points");
				if (index.Value < -1 || index.Value > static_cast<int>(points.size()))
					throw ScriptValueError("A Path's add_point index must be from " + ShowPosition(0) + " to " + ShowPosition(static_cast<int>(points.size()))
						+ ", or " + ShowPosition(-1) + " for the end");
				const size_t at = index.Value < 0 ? points.size() : static_cast<size_t>(index.Value);
				points.insert(points.begin() + static_cast<std::ptrdiff_t>(at), PathPoint { Detail::PathToLocal(r, position) });
				return ScriptPosition { static_cast<int>(at) };
			}, "Adds a point at a position, at the end or before point 'index', and returns its number (the first is {first})",
			Arg("position"), Arg("index", ScriptPosition { -1 }));
		pathClass.Method("remove_point", [](const PathRef& r, ScriptPosition index)
			{
				std::vector<PathPoint>& points = r.Get().Points;
				points.erase(points.begin() + static_cast<std::ptrdiff_t>(Detail::PathIndex(r, index.Value)));
			}, "Removes point 'index'", Arg("index"));
		pathClass.Method("point_at", [](const PathRef& r, float distance)
			{
				return Detail::PathToWorld(r, PathSystem::GetCurve(r.Get()).SampleAtDistance(Detail::PathDistance(r, distance)).Position);
			}, "The position 'distance' meters along it from the first point (a closed path wraps round; an open one stops at its ends)", Arg("distance"));
		pathClass.Method("direction_at", [](const PathRef& r, float distance)
			{
				const PathSample sample = PathSystem::GetCurve(r.Get()).SampleAtDistance(Detail::PathDistance(r, distance));
				const glm::vec3 direction = glm::mat3(Detail::PathWorld(r)) * sample.Direction;
				const float length = glm::length(direction);
				return length > 1e-6f ? direction / length : glm::vec3(0.0f, 0.0f, -1.0f);
			}, "The way it runs 'distance' meters along it, a direction of length 1", Arg("distance"));
		pathClass.Method("nearest_distance", [](const PathRef& r, const glm::vec3& position)
			{
				const PathCurve& curve = PathSystem::GetCurve(r.Get());
				return curve.GetNearestDistance(Detail::PathToLocal(r, position)) * Detail::PathScale(r);
			}, "How far along it the point of the path nearest a position is, in meters", Arg("position"));

		using MeshLimits = PathMeshSettings;
		auto pathMesh = api.template Class<PathMeshRef>("PathMesh",
			"A mesh made from the Path on the same entity: a cross-section swept along it (roads, rivers, pipes, curbs) or a model "
			"bent along it (road pieces, rails, fences). It's built again whenever the path or these settings change, and with "
			"collider on it collides as a static body");
		pathMesh.Property("mode", [](const PathMeshRef& r) { return std::string(PathMeshModeToString(r.Get().Mode)); },
			[](const PathMeshRef& r, const std::string& v)
			{
				const std::optional<PathMeshMode> mode = PathMeshModeFromString(v);
				if (!mode)
					throw ScriptValueError("Unknown path mesh mode '" + v + "'. Modes: extrude, bend");
				r.Get().Mode = *mode;
			}, "'extrude' sweeps shape along the path; 'bend' repeats mesh along it");
		pathMesh.Property("shape", [](const PathMeshRef& r) { return std::string(PathMeshShapeToString(r.Get().Shape)); },
			[](const PathMeshRef& r, const std::string& v)
			{
				const std::optional<PathMeshShape> shape = PathMeshShapeFromString(v);
				if (!shape)
					throw ScriptValueError("Unknown path mesh shape '" + v + "'. Shapes: strip, tube, channel, custom");
				r.Get().Shape = *shape;
			}, "For 'extrude': 'strip' (flat, width across), 'tube' (radius, sides), 'channel' (width, sides depth high) or 'custom' (custom_shape)");
		pathMesh.Property("width", [](const PathMeshRef& r) { return r.Get().Width; },
			[](const PathMeshRef& r, float v) { r.Get().Width = Detail::RangeValue("A PathMesh's width", v, MeshLimits::MinSize, MeshLimits::MaxSize, "0.001 to 10000"); },
			"Strip and channel: meters across");
		pathMesh.Property("depth", [](const PathMeshRef& r) { return r.Get().Depth; },
			[](const PathMeshRef& r, float v) { r.Get().Depth = Detail::RangeValue("A PathMesh's depth", v, 0.0f, MeshLimits::MaxSize, "0 to 10000"); },
			"Channel: meters its sides rise");
		pathMesh.Property("radius", [](const PathMeshRef& r) { return r.Get().Radius; },
			[](const PathMeshRef& r, float v) { r.Get().Radius = Detail::RangeValue("A PathMesh's radius", v, MeshLimits::MinSize, MeshLimits::MaxSize, "0.001 to 10000"); },
			"Tube: meters from its middle to its surface");
		pathMesh.Property("sides", [](const PathMeshRef& r) { return static_cast<int>(r.Get().Sides); },
			[](const PathMeshRef& r, int v)
			{
				if (v < static_cast<int>(MeshLimits::MinSides) || v > static_cast<int>(MeshLimits::MaxSides))
					throw ScriptValueError("A PathMesh's sides must be from 3 to 128");
				r.Get().Sides = static_cast<uint32_t>(v);
			}, "Tube: how many flat sides go round it, from 3 to 128");
		pathMesh.Property("custom_shape",
			[](const PathMeshRef& r)
			{
				std::vector<glm::vec3> points;
				for (const glm::vec2& point : r.Get().CustomShape)
					points.push_back(Detail::ToScriptVector(point));
				return points;
			},
			[](const PathMeshRef& r, const std::vector<glm::vec3>& v)
			{
				if (v.size() > MeshLimits::MaxCustomPoints)
					throw ScriptValueError("A PathMesh's custom_shape has at most 256 points");
				std::vector<glm::vec2> points;
				for (const glm::vec3& point : v)
				{
					if (!HasOnlyFiniteNumbers(point) || std::abs(point.x) > MeshLimits::MaxSize || std::abs(point.y) > MeshLimits::MaxSize)
						throw ScriptValueError("A PathMesh's custom_shape points need ordinary numbers from -10000 to 10000");
					points.emplace_back(point.x, point.y);
				}
				r.Get().CustomShape = std::move(points);
			}, "For 'custom': points across (x, + to the right of the path) and up (y), joined in order; z is ignored. Going left to right, each piece faces up");
		pathMesh.Property("offset", [](const PathMeshRef& r) { return Detail::ToScriptVector(r.Get().Offset); },
			[](const PathMeshRef& r, const glm::vec3& v)
			{
				r.Get().Offset = { Detail::RangeValue("A PathMesh's offset", v.x, -MeshLimits::MaxSize, MeshLimits::MaxSize, "-10000 to 10000"),
					Detail::RangeValue("A PathMesh's offset", v.y, -MeshLimits::MaxSize, MeshLimits::MaxSize, "-10000 to 10000") };
			}, "The cross-section moved across (x) and up (y) from the path, in meters; z is ignored");
		pathMesh.Property("spacing", [](const PathMeshRef& r) { return r.Get().Spacing; },
			[](const PathMeshRef& r, float v) { r.Get().Spacing = Detail::RangeValue("A PathMesh's spacing", v, MeshLimits::MinSpacing, MeshLimits::MaxSpacing, "0.01 to 1000"); },
			"For 'extrude': the most meters between cross-sections; smaller is smoother");
		pathMesh.Property("mesh", [](const PathMeshRef& r) { return r.Get().MeshPath; },
			[](const PathMeshRef& r, const std::string& v) { r.Get().MeshPath = v; }, "For 'bend': the model (an asset path), its forward (-Z) along the path");
		pathMesh.Property("material", [](const PathMeshRef& r) { return r.Get().MaterialPath; },
			[](const PathMeshRef& r, const std::string& v) { r.Get().MaterialPath = v; }, "A material (an asset path); empty uses the default, or the model's own");
		pathMesh.Property("tile_length", [](const PathMeshRef& r) { return r.Get().TileLength; },
			[](const PathMeshRef& r, float v) { r.Get().TileLength = Detail::RangeValue("A PathMesh's tile_length", v, MeshLimits::MinTileLength, MeshLimits::MaxTileLength, "0.01 to 10000"); },
			"For 'extrude': meters along the path one copy of the texture covers");
		pathMesh.Property("cast_shadows", [](const PathMeshRef& r) { return r.Get().CastShadows; }, [](const PathMeshRef& r, bool v) { r.Get().CastShadows = v; }, "");
		pathMesh.Property("visible", [](const PathMeshRef& r) { return r.Get().Visible; }, [](const PathMeshRef& r, bool v) { r.Get().Visible = v; }, "");
		pathMesh.Property("collider", [](const PathMeshRef& r) { return r.Get().Collider; }, [](const PathMeshRef& r, bool v) { r.Get().Collider = v; },
			"True: it collides as a static body, without a RigidBody");
		pathMesh.ReadOnly("vertex_count", [](const PathMeshRef& r) { return r.Get().RuntimeMesh ? static_cast<int>(r.Get().RuntimeMesh->GetVertices().size()) : 0; },
			"How many vertices its mesh has now (0 when there's nothing to build); a change shows after the next frame");

		using SpawnLimits = PathSpawnerSettings;
		auto pathSpawner = api.template Class<PathSpawnerRef>("PathSpawner",
			"Places copies of a model or prefab along the Path on the same entity, every spacing meters, kept in step with the path: "
			"fence posts, trees, lamps, crates. The copies are made again whenever the path or these settings change; they aren't saved");
		pathSpawner.Property("item", [](const PathSpawnerRef& r) { return std::string(PathSpawnItemToString(r.Get().Item)); },
			[](const PathSpawnerRef& r, const std::string& v)
			{
				const std::optional<PathSpawnItem> item = PathSpawnItemFromString(v);
				if (!item)
					throw ScriptValueError("Unknown path spawner item '" + v + "'. Items: model, prefab");
				r.Get().Item = *item;
			}, "'model' draws mesh at every place (fast, nothing else); 'prefab' places a copy of prefab there, with its colliders, lights and scripts");
		pathSpawner.Property("mesh", [](const PathSpawnerRef& r) { return r.Get().MeshPath; },
			[](const PathSpawnerRef& r, const std::string& v) { r.Get().MeshPath = v; }, "For 'model': the model (an asset path or a built-in shape)");
		pathSpawner.Property("material", [](const PathSpawnerRef& r) { return r.Get().MaterialPath; },
			[](const PathSpawnerRef& r, const std::string& v) { r.Get().MaterialPath = v; }, "For 'model': a material; empty uses the model's own");
		pathSpawner.Property("prefab", [](const PathSpawnerRef& r) { return r.Get().PrefabPath; },
			[](const PathSpawnerRef& r, const std::string& v) { r.Get().PrefabPath = v; }, "For 'prefab': the prefab (an asset path)");
		pathSpawner.Property("spacing", [](const PathSpawnerRef& r) { return r.Get().Spacing; },
			[](const PathSpawnerRef& r, float v) { r.Get().Spacing = Detail::RangeValue("A PathSpawner's spacing", v, SpawnLimits::MinSpacing, SpawnLimits::MaxSpacing, "0.05 to 10000"); },
			"Meters along the path between copies");
		pathSpawner.Property("start_offset", [](const PathSpawnerRef& r) { return r.Get().StartOffset; },
			[](const PathSpawnerRef& r, float v) { r.Get().StartOffset = Detail::RangeValue("A PathSpawner's start_offset", v, 0.0f, SpawnLimits::MaxDistance, "0 to 10000"); },
			"Meters along the path to the first copy");
		pathSpawner.Property("side", [](const PathSpawnerRef& r) { return std::string(PathSpawnSideToString(r.Get().Side)); },
			[](const PathSpawnerRef& r, const std::string& v)
			{
				const std::optional<PathSpawnSide> side = PathSpawnSideFromString(v);
				if (!side)
					throw ScriptValueError("Unknown path spawner side '" + v + "'. Sides: center, left, right, both");
				r.Get().Side = *side;
			}, "'center' on the path, 'left' or 'right' side_distance off it, 'both' a copy on each side");
		pathSpawner.Property("side_distance", [](const PathSpawnerRef& r) { return r.Get().SideDistance; },
			[](const PathSpawnerRef& r, float v) { r.Get().SideDistance = Detail::RangeValue("A PathSpawner's side_distance", v, -SpawnLimits::MaxDistance, SpawnLimits::MaxDistance, "-10000 to 10000"); },
			"Meters across the path for 'left', 'right' and 'both'");
		pathSpawner.Property("face_path", [](const PathSpawnerRef& r) { return r.Get().FacePath; }, [](const PathSpawnerRef& r, bool v) { r.Get().FacePath = v; },
			"True: each copy's forward (-Z) points along the path; false: they keep the path entity's turn");
		pathSpawner.Property("rotation_jitter", [](const PathSpawnerRef& r) { return r.Get().RotationJitter; },
			[](const PathSpawnerRef& r, float v) { r.Get().RotationJitter = Detail::RangeValue("A PathSpawner's rotation_jitter", v, 0.0f, SpawnLimits::MaxRotationJitter, "0 to 180"); },
			"Degrees each copy may turn either way about its up, at random");
		pathSpawner.Property("scale_jitter", [](const PathSpawnerRef& r) { return r.Get().ScaleJitter; },
			[](const PathSpawnerRef& r, float v) { r.Get().ScaleJitter = Detail::RangeValue("A PathSpawner's scale_jitter", v, 0.0f, SpawnLimits::MaxScaleJitter, "0 to 0.9"); },
			"How much bigger or smaller each copy may be at random, as a fraction (0.2: from 0.8 to 1.2 times)");
		pathSpawner.Property("position_jitter", [](const PathSpawnerRef& r) { return r.Get().PositionJitter; },
			[](const PathSpawnerRef& r, float v) { r.Get().PositionJitter = Detail::RangeValue("A PathSpawner's position_jitter", v, 0.0f, SpawnLimits::MaxDistance, "0 to 10000"); },
			"Meters each copy may move either way across the path, at random");
		pathSpawner.Property("seed", [](const PathSpawnerRef& r) { return static_cast<int>(r.Get().Seed); },
			[](const PathSpawnerRef& r, int v)
			{
				if (v < 0)
					throw ScriptValueError("A PathSpawner's seed must be 0 or more");
				r.Get().Seed = static_cast<uint32_t>(v);
			}, "The jitter's seed: the same seed always places the same way");
		pathSpawner.Property("cast_shadows", [](const PathSpawnerRef& r) { return r.Get().CastShadows; }, [](const PathSpawnerRef& r, bool v) { r.Get().CastShadows = v; }, "For 'model'");
		pathSpawner.Property("visible", [](const PathSpawnerRef& r) { return r.Get().Visible; }, [](const PathSpawnerRef& r, bool v) { r.Get().Visible = v; }, "For 'model'");
		pathSpawner.ReadOnly("count", [](const PathSpawnerRef& r)
			{
				const PathSpawnerComponent& c = r.Get();
				return static_cast<int>(c.Item == PathSpawnItem::Model ? c.RuntimePlacements.size() : c.RuntimeSpawned.size());
			}, "How many copies it has placed now; a change shows after the next frame");

		using FollowerLimits = PathFollowerComponent;
		auto pathFollower = api.template Class<PathFollowerRef>("PathFollower",
			"Moves its entity along a Path during play: moving platforms, patrols, rails, camera tracks. Scripts hear 'path ended' when it "
			"reaches an end");
		pathFollower.Property("speed", [](const PathFollowerRef& r) { return r.Get().Speed; },
			[](const PathFollowerRef& r, float v) { r.Get().Speed = Detail::RangeValue("A PathFollower's speed", v, -FollowerLimits::MaxSpeed, FollowerLimits::MaxSpeed, "-100000 to 100000"); },
			"Meters a second along the path; below 0 it goes backward");
		pathFollower.Property("end_mode", [](const PathFollowerRef& r) { return std::string(PathEndModeToString(r.Get().EndMode)); },
			[](const PathFollowerRef& r, const std::string& v)
			{
				const std::optional<PathEndMode> mode = PathEndModeFromString(v);
				if (!mode)
					throw ScriptValueError("Unknown path end_mode '" + v + "'. Modes: loop, ping_pong, stop");
				r.Get().EndMode = *mode;
			}, "At an end: 'loop' starts again from the other end, 'ping_pong' turns back, 'stop' stays there and stops playing");
		pathFollower.Property("facing", [](const PathFollowerRef& r) { return std::string(PathFacingToString(r.Get().Facing)); },
			[](const PathFollowerRef& r, const std::string& v)
			{
				const std::optional<PathFacing> facing = PathFacingFromString(v);
				if (!facing)
					throw ScriptValueError("Unknown path facing '" + v + "'. Facings: none, forward_3d, forward_2d");
				r.Get().Facing = *facing;
			}, "'forward_3d' points its forward (-Z) along the path; 'forward_2d' turns it around Z so its right (+X) does; 'none' leaves it turned as it is");
		pathFollower.Property("start_distance", [](const PathFollowerRef& r) { return r.Get().StartDistance; },
			[](const PathFollowerRef& r, float v) { r.Get().StartDistance = Detail::RangeValue("A PathFollower's start_distance", v, -FollowerLimits::MaxDistance, FollowerLimits::MaxDistance, "-10000000 to 10000000"); },
			"Meters along the path where it starts");
		pathFollower.Property("playing", [](const PathFollowerRef& r) { return r.Get().Playing; }, [](const PathFollowerRef& r, bool v) { r.Get().Playing = v; },
			"False while it stays where it is");
		pathFollower.Property("distance",
			[](const PathFollowerRef& r)
			{
				const PathFollowerComponent& c = r.Get();
				return c.RuntimeStarted ? c.RuntimeDistance : std::max(0.0f, c.StartDistance);
			},
			[](const PathFollowerRef& r, float v)
			{
				PathFollowerComponent& c = r.Get();
				c.RuntimeDistance = Detail::RangeValue("A PathFollower's distance", v, -FollowerLimits::MaxDistance, FollowerLimits::MaxDistance, "-10000000 to 10000000");
				c.RuntimeStarted = true;
				Entity entity = r.GetEntity();
				if (Entity pathEntity = entity.GetScene()->TryGetEntityByUUID(c.Path); pathEntity && pathEntity.HasComponent<PathComponent>())
				{
					const float worldLength = PathSystem::GetCurve(pathEntity.GetComponent<PathComponent>()).GetLength()
						* PathSystem::GetWorldScale(entity.GetScene()->GetWorldTransform(pathEntity));
					c.RuntimeDistance = std::clamp(c.RuntimeDistance, 0.0f, worldLength);
				}
				entity.GetScene()->PlacePathFollower(entity);
			}, "Meters along the path it is now; setting it moves the entity there at once");
		pathFollower.Method("play", [](const PathFollowerRef& r) { r.Get().Playing = true; }, "Starts it moving (again, after it stopped at an end)");
		pathFollower.Method("stop", [](const PathFollowerRef& r) { r.Get().Playing = false; }, "Stops it where it is");

		auto effectShape = api.template Class<EffectShapeRef>("EffectShape",
			"A glowing or textured surface for effects: shockwave rings, magic circles, shields, light pillars, portals. It plays a "
			"cycle that changes its size, color and dissolve, and can spin, scroll its texture, fade at its edges and rim, and dissolve away");
		effectShape.Property("shape", [](const EffectShapeRef& r) { return std::string(EffectShapeTypeToString(r.Get().Shape)); },
			[](const EffectShapeRef& r, const std::string& v)
			{
				const std::optional<EffectShapeType> shape = EffectShapeTypeFromString(v);
				if (!shape)
					throw ScriptValueError("Unknown effect shape '" + v + "'. Shapes: ring, cylinder, cone, sphere, dome");
				r.Get().Shape = *shape;
			}, "'ring' (flat; an inner_radius of 0 makes a disc), 'cylinder', 'cone', 'sphere' or 'dome', around the entity's up");
		effectShape.Property("radius", [](const EffectShapeRef& r) { return r.Get().Radius; },
			[](const EffectShapeRef& r, float v) { r.Get().Radius = Detail::RangeValue("An EffectShape's radius", v, 0.0f, ShapeLimits::MaxSize, "0 to 1000"); },
			"Meters (a cylinder's and a cone's at the bottom)");
		effectShape.Property("inner_radius", [](const EffectShapeRef& r) { return r.Get().InnerRadius; },
			[](const EffectShapeRef& r, float v) { r.Get().InnerRadius = Detail::RangeValue("An EffectShape's inner_radius", v, 0.0f, ShapeLimits::MaxSize, "0 to 1000"); },
			"For 'ring': the hole's radius; 0 is a disc");
		effectShape.Property("top_radius", [](const EffectShapeRef& r) { return r.Get().TopRadius; },
			[](const EffectShapeRef& r, float v) { r.Get().TopRadius = Detail::RangeValue("An EffectShape's top_radius", v, 0.0f, ShapeLimits::MaxSize, "0 to 1000"); },
			"For 'cylinder': the radius at its top");
		effectShape.Property("height", [](const EffectShapeRef& r) { return r.Get().Height; },
			[](const EffectShapeRef& r, float v) { r.Get().Height = Detail::RangeValue("An EffectShape's height", v, 0.0f, ShapeLimits::MaxSize, "0 to 1000"); },
			"For 'cylinder' and 'cone': meters tall, up from the entity");
		effectShape.Property("arc", [](const EffectShapeRef& r) { return r.Get().Arc; },
			[](const EffectShapeRef& r, float v) { r.Get().Arc = Detail::RangeValue("An EffectShape's arc", v, ShapeLimits::MinArc, ShapeLimits::MaxArc, "1 to 360"); },
			"Degrees drawn around its axis, centered on the entity's forward; below 360 it's a slice (a slash arc, a fan)");
		effectShape.Property("segments", [](const EffectShapeRef& r) { return static_cast<int>(r.Get().Segments); },
			[](const EffectShapeRef& r, int v)
			{
				if (v < static_cast<int>(ShapeLimits::MinSegments) || v > static_cast<int>(ShapeLimits::MaxSegments))
					throw ScriptValueError("An EffectShape's segments is from 3 to 256");
				r.Get().Segments = static_cast<uint32_t>(v);
			}, "Pieces around a full turn: more is rounder");
		effectShape.Property("playing", [](const EffectShapeRef& r) { return r.Get().Playing; }, [](const EffectShapeRef& r, bool v) { r.Get().Playing = v; },
			"Its cycle, spin and scroll run; off, it holds where it is");
		effectShape.Property("loop", [](const EffectShapeRef& r) { return r.Get().Loop; }, [](const EffectShapeRef& r, bool v) { r.Get().Loop = v; },
			"Repeats its cycle; off, it plays once and hides at the end");
		effectShape.Property("duration", [](const EffectShapeRef& r) { return r.Get().Duration; },
			[](const EffectShapeRef& r, float v) { r.Get().Duration = Detail::RangeValue("An EffectShape's duration", v, ShapeLimits::MinDuration, ShapeLimits::MaxDuration, "0.01 to 3600"); },
			"Seconds per cycle");
		effectShape.Property("size_curve", [](const EffectShapeRef& r) { return Detail::FromCurve(r.Get().SizeCurve); },
			[](const EffectShapeRef& r, const ScriptValue& v) { r.Get().SizeCurve = Detail::ToCurve(v, "size_curve", "size"); },
			"Size over a cycle as up to 8 [time, size] keys (0 at its start, 1 at its end; size multiplies the shape). [] is size 1");
		effectShape.Property("color_gradient", [](const EffectShapeRef& r) { return Detail::FromColorGradient(r.Get().ColorGradient); },
			[](const EffectShapeRef& r, const ScriptValue& v) { r.Get().ColorGradient = Detail::ToColorGradient(v); },
			"Color over a cycle as up to 8 [time, red, green, blue, alpha] keys, multiplying color. [] is white");
		effectShape.Property("dissolve_curve", [](const EffectShapeRef& r) { return Detail::FromCurve(r.Get().DissolveCurve); },
			[](const EffectShapeRef& r, const ScriptValue& v) { r.Get().DissolveCurve = Detail::ToCurve(v, "dissolve_curve", "dissolve", 1.0f, "0 to 1"); },
			"Dissolve over a cycle as up to 8 [time, dissolve] keys (0 whole to 1 gone). [] keeps dissolve throughout");
		effectShape.Property("spin_speed", [](const EffectShapeRef& r) { return r.Get().SpinSpeed; },
			[](const EffectShapeRef& r, float v) { r.Get().SpinSpeed = Detail::RangeValue("An EffectShape's spin_speed", v, -ShapeLimits::MaxSpinSpeed, ShapeLimits::MaxSpinSpeed, "-36000 to 36000"); },
			"Degrees per second it turns around its axis");
		effectShape.Property("color", [](const EffectShapeRef& r) { return ColorValue { r.Get().Color }; },
			[](const EffectShapeRef& r, const ColorValue& v) { r.Get().Color = Detail::EffectColor("EffectShape", "color", v); }, "Color and alpha");
		effectShape.Property("intensity", [](const EffectShapeRef& r) { return r.Get().Intensity; },
			[](const EffectShapeRef& r, float v) { r.Get().Intensity = Detail::RangeValue("An EffectShape's intensity", v, 0.0f, ParticleEmitterComponent::MaxIntensity, "0 to 1000"); },
			"Brightness, from 0 to 1000; above 1 it glows");
		effectShape.Property("blend", [](const EffectShapeRef& r) { return std::string(ParticleBlendToString(r.Get().Blend)); },
			[](const EffectShapeRef& r, const std::string& v) { r.Get().Blend = Detail::RequireParticleBlend("effect shape", v); },
			"'additive' adds light (energy, magic); 'alpha' covers what's behind (smoke, dark magic)");
		effectShape.Property("texture", [](const EffectShapeRef& r) { return r.Get().TexturePath; },
			[](const EffectShapeRef& r, const std::string& v) { r.Get().TexturePath = v; }, "An image over the surface (an asset path); empty is plain color");
		effectShape.Property("tiling", [](const EffectShapeRef& r) { return r.Get().Tiling; },
			[](const EffectShapeRef& r, const glm::vec2& v)
			{
				for (int axis = 0; axis < 2; axis++)
					Detail::RangeValue("An EffectShape's tiling", v[axis], 0.0f, ShapeLimits::MaxTiling, "0 to 1000 on each axis");
				r.Get().Tiling = v;
			}, "Copies of the texture around (x) and across (y)");
		effectShape.Property("scroll", [](const EffectShapeRef& r) { return r.Get().Scroll; },
			[](const EffectShapeRef& r, const glm::vec2& v)
			{
				for (int axis = 0; axis < 2; axis++)
					Detail::RangeValue("An EffectShape's scroll", v[axis], -ShapeLimits::MaxScroll, ShapeLimits::MaxScroll, "-1000 to 1000 on each axis");
				r.Get().Scroll = v;
			}, "Texture copies per second it scrolls around (x) and across (y)");
		effectShape.Property("edge_fade", [](const EffectShapeRef& r) { return r.Get().EdgeFade; },
			[](const EffectShapeRef& r, float v) { r.Get().EdgeFade = Detail::RangeValue("An EffectShape's edge_fade", v, 0.0f, 0.5f, "0 to 0.5"); },
			"How much of each edge across the surface fades out softly (a ring's inside and outside, a pillar's bottom and top)");
		effectShape.Property("rim", [](const EffectShapeRef& r) { return r.Get().Rim; },
			[](const EffectShapeRef& r, float v) { r.Get().Rim = Detail::RangeValue("An EffectShape's rim", v, 0.0f, ShapeLimits::MaxRim, "0 to 16"); },
			"Fades the faces turned toward the camera, so a shield glows at its outline; higher is a thinner rim. 0 is off");
		effectShape.Property("dissolve", [](const EffectShapeRef& r) { return r.Get().Dissolve; },
			[](const EffectShapeRef& r, float v) { r.Get().Dissolve = Detail::RangeValue("An EffectShape's dissolve", v, 0.0f, 1.0f, "0 to 1"); },
			"0 whole to 1 gone, eaten away in a noisy pattern");
		effectShape.Property("dissolve_edge_width", [](const EffectShapeRef& r) { return r.Get().DissolveEdgeWidth; },
			[](const EffectShapeRef& r, float v) { r.Get().DissolveEdgeWidth = Detail::RangeValue("An EffectShape's dissolve_edge_width", v, 0.0f, 0.5f, "0 to 0.5"); },
			"How wide the glowing edge of the dissolve is");
		effectShape.Property("dissolve_edge_color", [](const EffectShapeRef& r) { return ColorValue { r.Get().DissolveEdgeColor }; },
			[](const EffectShapeRef& r, const ColorValue& v) { r.Get().DissolveEdgeColor = Detail::EffectColor("EffectShape", "dissolve_edge_color", v); },
			"The dissolve edge's color (brightened by intensity)");
		effectShape.Property("dissolve_scale", [](const EffectShapeRef& r) { return r.Get().DissolveScale; },
			[](const EffectShapeRef& r, float v) { r.Get().DissolveScale = Detail::RangeValue("An EffectShape's dissolve_scale", v, ShapeLimits::MinDissolveScale, ShapeLimits::MaxDissolveScale, "0.01 to 1000"); },
			"Dissolve blobs per meter");
		effectShape.Property("distortion", [](const EffectShapeRef& r) { return r.Get().Distortion; },
			[](const EffectShapeRef& r, float v) { r.Get().Distortion = Detail::RangeValue("An EffectShape's distortion", v, 0.0f, 1.0f, "0 to 1"); },
			"How much it bends what's behind it, like heat haze or a shockwave's ripple: 0 is off, 1 the strongest. "
			"With intensity 0 it's only the distortion");
		effectShape.Property("distortion_scale", [](const EffectShapeRef& r) { return r.Get().DistortionScale; },
			[](const EffectShapeRef& r, float v) { r.Get().DistortionScale = Detail::RangeValue("An EffectShape's distortion_scale", v, ShapeLimits::MinDistortionScale, ShapeLimits::MaxDistortionScale, "0.01 to 100"); },
			"Distortion waves per meter");
		effectShape.Property("distortion_speed", [](const EffectShapeRef& r) { return r.Get().DistortionSpeed; },
			[](const EffectShapeRef& r, float v) { r.Get().DistortionSpeed = Detail::RangeValue("An EffectShape's distortion_speed", v, -ShapeLimits::MaxDistortionSpeed, ShapeLimits::MaxDistortionSpeed, "-100 to 100"); },
			"How fast the distortion's waves drift, in cycles per second");
		effectShape.Method("play", [](const EffectShapeRef& r) { EffectShapeSystem::Play(r.Get()); }, "Starts its cycle over, shown and playing");
		effectShape.Method("stop", [](const EffectShapeRef& r) { EffectShapeSystem::Stop(r.Get()); }, "Hides it until play() is called");
		effectShape.ReadOnly("time", [](const EffectShapeRef& r) { return r.Get().RuntimeTime; }, "Seconds into its cycle");
		effectShape.ReadOnly("finished", [](const EffectShapeRef& r) { return r.Get().RuntimeFinished; },
			"True once it has played through without looping, or was stopped: hidden until play()");

		auto decal = api.template Class<DecalRef>("Decal",
			"Projects an image (or a plain color) onto the opaque surfaces inside its box, down the entity's -Y with the image's top "
			"toward its -Z, lit and shadowed like the surface: footprints, cracks, posters, puddles");
		decal.Property("texture", [](const DecalRef& r) { return r.Get().TexturePath; },
			[](const DecalRef& r, const std::string& v) { r.Get().TexturePath = v; }, "The image (an asset path); empty for a plain rectangle of color");
		decal.Property("color", [](const DecalRef& r) { return ColorValue { r.Get().Color }; },
			[](const DecalRef& r, const ColorValue& v)
			{
				RequireFiniteNumbers(v, "Decal.color");
				r.Get().Color = glm::clamp(v.Value, glm::vec4(0.0f), glm::vec4(1.0f));
			}, "Tint (each 0 to 1); its alpha is the decal's opacity");
		decal.Property("size", [](const DecalRef& r) { return r.Get().Size; },
			[](const DecalRef& r, const glm::vec3& v)
			{
				RequireFiniteNumbers(v, "Decal.size");
				if (glm::any(glm::lessThan(v, glm::vec3(DecalComponent::MinSize))) || glm::any(glm::greaterThan(v, glm::vec3(DecalComponent::MaxSize))))
					throw ScriptValueError("A Decal's size is from 0.001 to 1000 meters on each axis");
				r.Get().Size = v;
			}, "Meters: x the image's width, y how deep it reaches, z the image's height");
		decal.Property("max_angle", [](const DecalRef& r) { return r.Get().MaxAngle; },
			[](const DecalRef& r, float v)
			{
				if (!std::isfinite(v) || v < DecalComponent::MinMaxAngle || v > DecalComponent::MaxMaxAngle)
					throw ScriptValueError("A Decal's max_angle is from 1 to 89 degrees");
				r.Get().MaxAngle = v;
			}, "Degrees a surface may turn from the decal's up before the decal fades out on it, from 1 to 89");
		decal.Property("sort_order", [](const DecalRef& r) { return r.Get().SortOrder; },
			[](const DecalRef& r, int v)
			{
				if (v < -DecalComponent::MaxSortOrder || v > DecalComponent::MaxSortOrder)
					throw ScriptValueError("A Decal's sort_order is from -1000 to 1000");
				r.Get().SortOrder = v;
			}, "Higher ones are drawn on top of lower ones (and win when too many are in view)");

		auto screenEffects = api.template Class<ScreenEffectsRef>("ScreenEffects",
			"On a camera: full-screen effects that run in order over what it draws, each a screen shader (.bshader with "
			"shader_type screen) and its settings; see docs/Shaders.md. The first effect is {first}");
		screenEffects.ReadOnly("effect_count", [](const ScreenEffectsRef& r) { return static_cast<int>(r.Get().Effects.size()); },
			"How many effects it has, on or off");
		screenEffects.Method("add_effect", [](const ScreenEffectsRef& r, const std::string& shader)
			{
				std::vector<ScreenEffect>& effects = r.Get().Effects;
				if (effects.size() >= ScreenEffectsComponent::MaxEffects)
					throw ScriptValueError("ScreenEffects has " + std::to_string(ScreenEffectsComponent::MaxEffects) + " effects, the most it can have");
				ScreenEffect effect;
				Detail::SetShaderPath(effect.Parameters, shader);
				effects.push_back(std::move(effect));
				return ScriptPosition { static_cast<int>(effects.size() - 1) };
			}, "Adds an effect at the end, running after the others, with a screen shader's path (or \"\" to set it later); "
			"gives back its number", Arg("shader", std::string()));
		screenEffects.Method("remove_effect", [](const ScreenEffectsRef& r, ScriptPosition index)
			{
				Detail::RequireScreenEffect(r, index.Value);
				r.Get().Effects.erase(r.Get().Effects.begin() + index.Value);
			}, "Removes the effect with that number; the ones after it move up", Arg("index"));
		screenEffects.Method("move_effect", [](const ScreenEffectsRef& r, ScriptPosition index, ScriptPosition to)
			{
				Detail::RequireScreenEffect(r, index.Value);
				Detail::RequireScreenEffect(r, to.Value);
				std::vector<ScreenEffect>& effects = r.Get().Effects;
				ScreenEffect moved = std::move(effects[static_cast<size_t>(index.Value)]);
				effects.erase(effects.begin() + index.Value);
				effects.insert(effects.begin() + to.Value, std::move(moved));
			}, "Moves an effect to another number in the order, the others making room", Arg("index"), Arg("to"));
		screenEffects.Method("get_effect_shader", [](const ScreenEffectsRef& r, ScriptPosition index)
			{
				return Detail::RequireScreenEffect(r, index.Value).Parameters.ShaderPath;
			}, "The screen shader's path of that effect, or \"\" for none", Arg("index"));
		screenEffects.Method("set_effect_shader", [](const ScreenEffectsRef& r, ScriptPosition index, const std::string& shader)
			{
				Detail::SetShaderPath(Detail::RequireScreenEffect(r, index.Value).Parameters, shader);
			}, "Sets that effect's screen shader by its path (\"\" for none)", Arg("index"), Arg("shader"));
		screenEffects.Method("is_effect_enabled", [](const ScreenEffectsRef& r, ScriptPosition index)
			{
				return Detail::RequireScreenEffect(r, index.Value).Enabled;
			}, "Whether that effect runs", Arg("index"));
		screenEffects.Method("set_effect_enabled", [](const ScreenEffectsRef& r, ScriptPosition index, bool enabled)
			{
				Detail::RequireScreenEffect(r, index.Value).Enabled = enabled;
			}, "Turns that effect on or off, keeping its shader and settings", Arg("index"), Arg("enabled"));
		screenEffects.Method("set_effect_parameter", [](const ScreenEffectsRef& r, ScriptPosition index, const std::string& name, const ScriptValue& value)
			{
				Detail::SetShaderParameter(Detail::RequireScreenEffect(r, index.Value).Parameters, "Screen effect " + ShowPosition(index.Value), name, value);
			}, "Sets one of that effect's shader settings: a number, true or false, a vector, Vec4 or Color, or a texture's path",
			Arg("index"), Arg("name"), Arg("value"));
		screenEffects.Method("get_effect_parameter", [](const ScreenEffectsRef& r, ScriptPosition index, const std::string& name)
			{
				return Detail::GetShaderParameter(Detail::RequireScreenEffect(r, index.Value).Parameters, "Screen effect " + ShowPosition(index.Value), name);
			}, "One of that effect's shader settings, or the shader's default", Arg("index"), Arg("name"));
		screenEffects.Method("effect_errors", [](const ScreenEffectsRef& r, ScriptPosition index)
			{
				return Detail::RequireScreenEffect(r, index.Value).Parameters.GetErrors();
			}, "Why that effect's shader isn't used, as 'file:line: message' (empty when it is)", Arg("index"));

		auto camera2D = api.template Class<Camera2DRef>("Camera2D",
			"Makes the entity's Camera a 2D camera: orthographic, looking down -Z, with zoom, pixel-perfect sizing, following an "
			"entity and limits. The Camera's orthographic_size is its view's height at zoom 1");
		camera2D.Property("zoom", [](const Camera2DRef& r) { return r.Get().Zoom; },
			[](const Camera2DRef& r, float v) { r.Get().Zoom = Detail::RangeValue("A Camera2D's zoom", v, 0.01f, 100.0f, "0.01 to 100"); },
			"Above 1 is closer: the view is orthographic_size / zoom high");
		camera2D.Property("pixel_perfect", [](const Camera2DRef& r) { return r.Get().PixelPerfect; },
			[](const Camera2DRef& r, bool v) { r.Get().PixelPerfect = v; },
			"Each sprite pixel covers a whole number of screen pixels and the camera moves in whole pixels, so pixel art stays sharp");
		camera2D.Property("pixels_per_unit", [](const Camera2DRef& r) { return r.Get().PixelsPerUnit; },
			[](const Camera2DRef& r, float v) { r.Get().PixelsPerUnit = Detail::RangeValue("A Camera2D's pixels_per_unit", v, 1.0f, 10000.0f, "1 to 10000"); },
			"For pixel_perfect: the same value as the pixel-art sprites");
		camera2D.Property("follow_offset", [](const Camera2DRef& r) { return Detail::ToScriptVector(r.Get().FollowOffset); },
			[](const Camera2DRef& r, const glm::vec3& v)
			{
				RequireFiniteNumbers(v, "Camera2D.follow_offset");
				r.Get().FollowOffset = glm::vec2(v);
			}, "Added to the followed entity's position (x and y)");
		camera2D.Property("follow_smoothing", [](const Camera2DRef& r) { return r.Get().FollowSmoothing; },
			[](const Camera2DRef& r, float v) { r.Get().FollowSmoothing = Detail::RangeValue("A Camera2D's follow_smoothing", v, 0.0f, 10.0f, "0 to 10 seconds"); },
			"Seconds to close about two thirds of the gap to the followed entity; 0 sticks to it");
		camera2D.Property("use_limits", [](const Camera2DRef& r) { return r.Get().UseLimits; },
			[](const Camera2DRef& r, bool v) { r.Get().UseLimits = v; }, "Keeps the view inside limit_min to limit_max");
		camera2D.Property("limit_min", [](const Camera2DRef& r) { return Detail::ToScriptVector(r.Get().LimitMin); },
			[](const Camera2DRef& r, const glm::vec3& v)
			{
				RequireFiniteNumbers(v, "Camera2D.limit_min");
				r.Get().LimitMin = glm::vec2(v);
			}, "The limits' bottom-left corner (world x and y)");
		camera2D.Property("limit_max", [](const Camera2DRef& r) { return Detail::ToScriptVector(r.Get().LimitMax); },
			[](const Camera2DRef& r, const glm::vec3& v)
			{
				RequireFiniteNumbers(v, "Camera2D.limit_max");
				r.Get().LimitMax = glm::vec2(v);
			}, "The limits' top-right corner (world x and y)");

		auto sprite = api.template Class<SpriteRendererRef>("SpriteRenderer",
			"A 2D image in the entity's X-Y plane, in its own colors (pixel art stays exact), sorted by sorting_layer, then "
			"order_in_layer, then distance. Its size is its pixels / pixels_per_unit, scaled with the entity");
		sprite.Property("texture", [](const SpriteRendererRef& r) { return r.Get().TexturePath; },
			[](const SpriteRendererRef& r, const std::string& v) { r.Get().TexturePath = v; }, "The image (an asset path); empty draws a one-unit square of color");
		sprite.Property("color", [](const SpriteRendererRef& r) { return ColorValue { r.Get().Color }; },
			[](const SpriteRendererRef& r, const ColorValue& v)
			{
				RequireFiniteNumbers(v, "SpriteRenderer.color");
				r.Get().Color = glm::clamp(v.Value, glm::vec4(0.0f), glm::vec4(1.0f));
			}, "Multiplies the image; alpha is its opacity");
		sprite.Property("region", [](const SpriteRendererRef& r) { return Detail::ToList(r.Get().Region); },
			[](const SpriteRendererRef& r, const std::vector<float>& v)
			{
				if (v.size() != 4)
					throw ScriptValueError("A SpriteRenderer's region needs 4 numbers (x, y, width, height), but got " + std::to_string(v.size()));
				const glm::vec4 region(v[0], v[1], v[2], v[3]);
				RequireFiniteNumbers(region, "SpriteRenderer.region");
				r.Get().Region = glm::max(region, glm::vec4(0.0f));
			}, "The part of the image shown [x, y, width, height] in pixels from its top-left; a width of 0 shows it all (sprite sheets)");
		sprite.Property("pivot", [](const SpriteRendererRef& r) { return Detail::ToScriptVector(r.Get().Pivot); },
			[](const SpriteRendererRef& r, const glm::vec3& v)
			{
				RequireFiniteNumbers(v, "SpriteRenderer.pivot");
				r.Get().Pivot = glm::vec2(v);
			}, "The point at the entity's position: (0, 0) bottom-left, (0.5, 0.5) the middle, (1, 1) top-right");
		sprite.Property("pixels_per_unit", [](const SpriteRendererRef& r) { return r.Get().PixelsPerUnit; },
			[](const SpriteRendererRef& r, float v) { r.Get().PixelsPerUnit = Detail::RangeValue("A SpriteRenderer's pixels_per_unit", v, 0.01f, 10000.0f, "0.01 to 10000"); },
			"Image pixels in one world unit");
		sprite.Property("flip_x", [](const SpriteRendererRef& r) { return r.Get().FlipX; }, [](const SpriteRendererRef& r, bool v) { r.Get().FlipX = v; },
			"Mirrors it left to right (a character turning around)");
		sprite.Property("flip_y", [](const SpriteRendererRef& r) { return r.Get().FlipY; }, [](const SpriteRendererRef& r, bool v) { r.Get().FlipY = v; },
			"Mirrors it top to bottom");
		sprite.Property("filter", [](const SpriteRendererRef& r) { return std::string(TextureFilterToString(r.Get().Filter)); },
			[](const SpriteRendererRef& r, const std::string& v)
			{
				const std::optional<TextureFilter> filter = TextureFilterFromString(v);
				if (!filter)
					throw ScriptValueError("A SpriteRenderer's filter is \"Linear\" (smooth) or \"Nearest\" (pixelated), not '" + v + "'");
				r.Get().Filter = *filter;
			}, "\"Linear\" (smooth) or \"Nearest\" (sharp pixel art)");
		sprite.Property("sorting_layer", [](const SpriteRendererRef& r) { return r.Get().SortingLayer; },
			[](const SpriteRendererRef& r, int v)
			{
				if (v < -1000 || v > 1000)
					throw ScriptValueError("A SpriteRenderer's sorting_layer is from -1000 to 1000");
				r.Get().SortingLayer = v;
			}, "Higher layers are drawn over lower ones (background, world, foreground)");
		sprite.Property("order_in_layer", [](const SpriteRendererRef& r) { return r.Get().OrderInLayer; },
			[](const SpriteRendererRef& r, int v)
			{
				if (v < -32768 || v > 32767)
					throw ScriptValueError("A SpriteRenderer's order_in_layer is from -32768 to 32767");
				r.Get().OrderInLayer = v;
			}, "In one layer, higher orders are drawn over lower ones");
		sprite.Property("draw_mode", [](const SpriteRendererRef& r) { return std::string(SpriteDrawModeToString(r.Get().DrawMode)); },
			[](const SpriteRendererRef& r, const std::string& v)
			{
				const std::optional<SpriteDrawMode> mode = SpriteDrawModeFromString(v);
				if (!mode)
					throw ScriptValueError("A SpriteRenderer's draw_mode is \"Simple\" or \"Sliced\", not '" + v + "'");
				r.Get().DrawMode = *mode;
			}, "\"Simple\", or \"Sliced\": the border keeps its size and the middle stretches to size (panels, frames)");
		sprite.Property("size", [](const SpriteRendererRef& r) { return Detail::ToScriptVector(r.Get().Size); },
			[](const SpriteRendererRef& r, const glm::vec3& v)
			{
				RequireFiniteNumbers(v, "SpriteRenderer.size");
				r.Get().Size = glm::max(glm::vec2(v), glm::vec2(0.0f));
			}, "For \"Sliced\": width and height in world units");
		sprite.Property("border", [](const SpriteRendererRef& r) { return Detail::ToList(r.Get().Border); },
			[](const SpriteRendererRef& r, const std::vector<float>& v) { r.Get().Border = Detail::RequireEdges(v, "border"); },
			"For \"Sliced\": the image's edges [left, top, right, bottom] in pixels that keep their size");
		sprite.Property("visible", [](const SpriteRendererRef& r) { return r.Get().Visible; }, [](const SpriteRendererRef& r, bool v) { r.Get().Visible = v; }, "");
		sprite.Property("shader", [](const SpriteRendererRef& r) { return r.Get().Shader.ShaderPath; },
			[](const SpriteRendererRef& r, const std::string& path) { Detail::SetShaderPath(r.Get().Shader, path); },
			"The custom sprite shader (.bshader) the sprite draws with, or \"\" for none; see docs/Shaders.md");
		sprite.ReadOnly("shader_parameters", [](const SpriteRendererRef& r) { return Detail::ShaderParameterNames(r.Get().Shader); },
			"The names of the shader's settings (its uniforms), in the file's order");
		sprite.ReadOnly("shader_errors", [](const SpriteRendererRef& r) { return r.Get().Shader.GetErrors(); },
			"Why the shader isn't used, as 'file:line: message' (empty when it compiled)");
		sprite.Method("set_shader_parameter", [](const SpriteRendererRef& r, const std::string& name, const ScriptValue& value)
			{
				Detail::SetShaderParameter(r.Get().Shader, "The SpriteRenderer of '" + r.GetEntity().GetName() + "'", name, value);
			}, "Sets one of the shader's settings for this sprite: a number, true or false, a vector, Vec4 or Color, or a texture's path",
			Arg("name"), Arg("value"));
		sprite.Method("get_shader_parameter", [](const SpriteRendererRef& r, const std::string& name)
			{
				return Detail::GetShaderParameter(r.Get().Shader, "The SpriteRenderer of '" + r.GetEntity().GetName() + "'", name);
			}, "One of the shader's settings as this sprite has it, or the shader's default", Arg("name"));

		auto spriteAnimator = api.template Class<SpriteAnimatorRef>("SpriteAnimator",
			"Plays the clips of a sprite frames set (.bspriteframes) on the entity's SpriteRenderer, which then draws the clip's "
			"frame instead of its own texture and region. Clips that don't loop send 'animation finished' at their end");
		spriteAnimator.Property("frames", [](const SpriteAnimatorRef& r) { return r.Get().FramesPath; },
			[](const SpriteAnimatorRef& r, const std::string& v) { r.Get().FramesPath = Detail::RequireSpriteFramesPath(v); },
			"The sprite frames set its clips come from (a .bspriteframes asset path); changing it starts its start clip again");
		spriteAnimator.Property("start_clip", [](const SpriteAnimatorRef& r) { return r.Get().Clip; },
			[](const SpriteAnimatorRef& r, const std::string& v) { r.Get().Clip = v; },
			"The clip played (or shown) when the game starts; empty plays the set's first");
		spriteAnimator.Property("start_frame", [](const SpriteAnimatorRef& r) { return ScriptPosition { r.Get().StartFrame }; },
			[](const SpriteAnimatorRef& r, ScriptPosition v)
			{
				if (v.Value < 0 || static_cast<size_t>(v.Value) >= SpriteClip::MaxFrames)
					throw ScriptValueError("A SpriteAnimator's start_frame is from " + ShowPositions(SpriteClip::MaxFrames) + ", not " + ShowPosition(v.Value));
				r.Get().StartFrame = v.Value;
			}, "The frame the start clip starts on (the first is {first}), and the one the editor shows");
		spriteAnimator.Property("play_on_start", [](const SpriteAnimatorRef& r) { return r.Get().PlayOnStart; },
			[](const SpriteAnimatorRef& r, bool v) { r.Get().PlayOnStart = v; }, "Off: it shows the start frame, still, until a script plays a clip");
		spriteAnimator.Property("speed", [](const SpriteAnimatorRef& r) { return r.Get().Speed; },
			[](const SpriteAnimatorRef& r, float v)
			{
				if (!std::isfinite(v))
					throw ScriptValueError("SpriteAnimator.speed needs ordinary numbers, not NaN or infinity");
				if (v < -SpriteAnimatorComponent::MaxSpeed || v > SpriteAnimatorComponent::MaxSpeed)
					throw ScriptValueError("A SpriteAnimator's speed is from -10 to 10");
				r.Get().Speed = v;
			}, "Times as fast, from -10 to 10; negative plays backward");
		spriteAnimator.ReadOnly("clip", [](const SpriteAnimatorRef& r) { const SpriteClip* clip = Detail::SpriteAnimatorClip(r.Get()); return clip ? clip->Name : std::string(); },
			"The clip shown, or \"\" for none (the sprite shows its own texture)");
		spriteAnimator.Property("frame", [](const SpriteAnimatorRef& r) { return ScriptPosition { Detail::SpriteAnimatorClip(r.Get()) ? r.Get().RuntimeState.Frame : 0 }; },
			[](const SpriteAnimatorRef& r, ScriptPosition v) { Detail::SpriteAnimatorSetFrame(r, v.Value); },
			"The frame of the clip shown, from {first}; set it to jump to a frame (only while the game is playing)");
		spriteAnimator.ReadOnly("frame_count", [](const SpriteAnimatorRef& r) { const SpriteClip* clip = Detail::SpriteAnimatorClip(r.Get()); return clip ? static_cast<int>(clip->Frames.size()) : 0; },
			"The frames in the clip shown (0 for none)");
		spriteAnimator.ReadOnly("playing", [](const SpriteAnimatorRef& r) { return Detail::SpriteAnimatorClip(r.Get()) && r.Get().RuntimeState.Playing; },
			"True while the clip moves: not stopped, paused or at the end of a clip that doesn't loop");
		spriteAnimator.ReadOnly("looping", [](const SpriteAnimatorRef& r) { const SpriteClip* clip = Detail::SpriteAnimatorClip(r.Get()); return clip && clip->Loop; },
			"Whether the clip shown loops (each clip's own setting, in its sprite frames)");
		spriteAnimator.ReadOnly("length", [](const SpriteAnimatorRef& r) { const SpriteClip* clip = Detail::SpriteAnimatorClip(r.Get()); return clip ? clip->GetSeconds() : 0.0f; },
			"The clip's length in seconds at speed 1 (0 for none)");
		spriteAnimator.ReadOnly("clips", [](const SpriteAnimatorRef& r) { return Detail::SpriteAnimatorClips(r); }, "The set's clip names, in its order");
		spriteAnimator.Method("events", [](const SpriteAnimatorRef& r, const std::string& clip) { return Detail::SpriteAnimatorEvents(r, clip); },
			"A clip's frame events as [frame, name] pairs, frames counted from {first} (\"\" for the clip on show). Each is sent to scripts "
			"as an event of its name, with the entity and the clip, when its frame starts to show; they are set in the Sprite Frames editor",
			Arg("clip", std::string()));
		spriteAnimator.Method("play", [](const SpriteAnimatorRef& r, const std::string& clip) { Detail::SpriteAnimatorPlay(r, clip); },
			"Plays a clip from its first frame (its last when speed is negative). Asking for the clip that's already playing changes "
			"nothing (and resumes it if paused), so it's safe every frame; one that ended or was stopped starts over. Only while the "
			"game is playing", Arg("clip"));
		spriteAnimator.Method("stop", [](const SpriteAnimatorRef& r)
			{
				r.Get().RuntimeState.Playing = false;
				r.Get().RuntimeState.Ended = true;
			}, "Stops the clip on the frame it shows; playing it again starts it over");
		spriteAnimator.Method("pause", [](const SpriteAnimatorRef& r) { Detail::SpriteAnimatorPause(r); }, "Holds the frame; resume (or play the same clip) goes on");
		spriteAnimator.Method("resume", [](const SpriteAnimatorRef& r) { Detail::SpriteAnimatorResume(r); }, "Lets a paused clip go on (a stopped or ended one stays)");

		auto tileMap = api.template Class<TileMapRef>("TileMap",
			"A grid of tiles from a tileset (.btileset) in the entity's X-Y plane: cell (0, 0)'s bottom-left corner is at the "
			"entity, x to the right and y up. Drawn like sprites; its tileset's solid tiles collide with 2D bodies");
		tileMap.Property("tileset", [](const TileMapRef& r) { return r.Get().TileSetPath; },
			[](const TileMapRef& r, const std::string& v) { r.Get().TileSetPath = Detail::RequireTileSetPath(v); },
			"The tileset its tiles come from (a .btileset asset path)");
		tileMap.Property("cell_size", [](const TileMapRef& r) { return Detail::ToScriptVector(TileMapSystem::GetCellSize(r.Get())); },
			[](const TileMapRef& r, const glm::vec3& v)
			{
				RequireFiniteNumbers(v, "TileMap.cell_size");
				if (v.x < TileMapComponent::MinCellSize || v.y < TileMapComponent::MinCellSize
					|| v.x > TileMapComponent::MaxCellSize || v.y > TileMapComponent::MaxCellSize)
					throw ScriptValueError("A TileMap's cell_size is from 0.001 to 10000 on x and y");
				r.Get().CellSize = glm::vec2(v);
			}, "Width and height of a cell in world units, before the entity's scale");
		tileMap.Property("color", [](const TileMapRef& r) { return ColorValue { r.Get().Color }; },
			[](const TileMapRef& r, const ColorValue& v)
			{
				RequireFiniteNumbers(v, "TileMap.color");
				r.Get().Color = glm::clamp(v.Value, glm::vec4(0.0f), glm::vec4(1.0f));
			}, "Multiplies every tile; alpha is their opacity");
		tileMap.Property("sorting_layer", [](const TileMapRef& r) { return r.Get().SortingLayer; },
			[](const TileMapRef& r, int v)
			{
				if (v < -1000 || v > 1000)
					throw ScriptValueError("A TileMap's sorting_layer is from -1000 to 1000");
				r.Get().SortingLayer = v;
			}, "Like a sprite's: higher layers are drawn over lower ones");
		tileMap.Property("order_in_layer", [](const TileMapRef& r) { return r.Get().OrderInLayer; },
			[](const TileMapRef& r, int v)
			{
				if (v < -32768 || v > 32767)
					throw ScriptValueError("A TileMap's order_in_layer is from -32768 to 32767");
				r.Get().OrderInLayer = v;
			}, "In one layer, higher orders are drawn over lower ones");
		tileMap.Property("visible", [](const TileMapRef& r) { return r.Get().Visible; }, [](const TileMapRef& r, bool v) { r.Get().Visible = v; }, "");
		tileMap.Property("collision", [](const TileMapRef& r) { return r.Get().Collision; }, [](const TileMapRef& r, bool v) { r.Get().Collision = v; },
			"Its solid tiles collide with 2D bodies (as a static body, or as the entity's RigidBody2D)");
		tileMap.ReadOnly("cell_count", [](const TileMapRef& r) { return static_cast<int64_t>(r.Get().Cells.Count()); }, "How many cells have a tile");
		tileMap.Method("set_cell", [](const TileMapRef& r, int x, int y, ScriptPosition tile)
			{
				Detail::RequireCell(x, y);
				if (tile.Value < -1 || tile.Value >= TileSet::MaxTiles)
					throw ScriptValueError("A tile is a number from " + ShowPositions(static_cast<size_t>(TileSet::MaxTiles)) + ", or " + ShowPosition(-1)
						+ " for none, not " + ShowPosition(tile.Value));
				r.Get().Cells.Set({ x, y }, tile.Value);
			}, "Puts a tile (its number in the tileset, from {first}) in the cell; {none} empties it", Arg("x"), Arg("y"), Arg("tile"));
		tileMap.Method("get_cell", [](const TileMapRef& r, int x, int y) { return ScriptPosition { r.Get().Cells.Get({ x, y }) }; },
			"The cell's tile, or {none} when it's empty", Arg("x"), Arg("y"));
		tileMap.Method("erase_cell", [](const TileMapRef& r, int x, int y) { r.Get().Cells.Erase({ x, y }); }, "Empties the cell", Arg("x"), Arg("y"));
		tileMap.Method("fill", [](const TileMapRef& r, int x1, int y1, int x2, int y2, ScriptPosition tile)
			{
				Detail::RequireCell(x1, y1);
				Detail::RequireCell(x2, y2);
				if (tile.Value < -1 || tile.Value >= TileSet::MaxTiles)
					throw ScriptValueError("A tile is a number from " + ShowPositions(static_cast<size_t>(TileSet::MaxTiles)) + ", or " + ShowPosition(-1)
						+ " for none, not " + ShowPosition(tile.Value));
				if (TileMapSystem::FillCount({ x1, y1 }, { x2, y2 }) > TileMapSystem::MaxFillCells)
					throw ScriptValueError("fill covers at most 1,000,000 cells at a time");
				return static_cast<int64_t>(TileMapSystem::Fill(r.Get().Cells, { x1, y1 }, { x2, y2 }, tile.Value));
			}, "Puts a tile in every cell of the rectangle between two corner cells (both included; {none} empties them). "
			"Returns how many cells changed", Arg("x1"), Arg("y1"), Arg("x2"), Arg("y2"), Arg("tile"));
		tileMap.Method("clear", [](const TileMapRef& r) { r.Get().Cells.Clear(); }, "Empties every cell");
		tileMap.Method("paint_terrain", [](const TileMapRef& r, int x, int y, const std::string& terrain)
			{ return static_cast<int64_t>(Detail::PaintMapTerrain(r, { x, y }, { x, y }, terrain)); },
			"Paints a terrain of the map's tileset in the cell (\"\" empties it), and picks the tiles of it and its terrain "
			"neighbors so they join up. Returns how many cells changed", Arg("x"), Arg("y"), Arg("terrain"));
		tileMap.Method("fill_terrain", [](const TileMapRef& r, int x1, int y1, int x2, int y2, const std::string& terrain)
			{ return static_cast<int64_t>(Detail::PaintMapTerrain(r, { x1, y1 }, { x2, y2 }, terrain)); },
			"paint_terrain for every cell of the rectangle between two corner cells (both included)",
			Arg("x1"), Arg("y1"), Arg("x2"), Arg("y2"), Arg("terrain"));
		tileMap.Method("get_terrain", [](const TileMapRef& r, int x, int y)
			{
				const TileSet& mapTiles = Detail::RequireMapTileSet(r);
				const int terrain = TileMapSystem::GetCellTerrain(r.Get().Cells, mapTiles, { x, y });
				return terrain < 0 ? std::string() : mapTiles.GetTerrains()[static_cast<size_t>(terrain)].Name;
			}, "The terrain of the cell's tile, or \"\" for none", Arg("x"), Arg("y"));
		tileMap.ReadOnly("used_cells", [](const TileMapRef& r)
			{
				std::vector<glm::vec3> cells;
				cells.reserve(r.Get().Cells.Count());
				for (const auto& [key, tile] : r.Get().Cells)
					cells.emplace_back(static_cast<float>(key.second), static_cast<float>(key.first), 0.0f);
				return cells;
			}, "Every cell with a tile, as vectors (x, y, 0), row by row from the bottom");
		tileMap.Method("is_solid", [](const TileMapRef& r, int x, int y)
			{
				TileMapComponent& map = r.Get();
				TileMapSystem::RefreshTileSet(map);
				const int tile = map.Cells.Get({ x, y });
				return tile >= 0 && map.RuntimeTileSet && map.RuntimeTileSet->GetCollision(tile) == TileCollision::Solid;
			}, "Whether the cell has a tile its tileset marks solid", Arg("x"), Arg("y"));
		tileMap.Method("get_collision", [](const TileMapRef& r, int x, int y)
			{
				TileMapComponent& map = r.Get();
				TileMapSystem::RefreshTileSet(map);
				const int tile = map.Cells.Get({ x, y });
				return std::string(TileCollisionToString(tile >= 0 && map.RuntimeTileSet ? map.RuntimeTileSet->GetCollision(tile) : TileCollision::None));
			}, "The cell's collision: \"None\" (empty or passable), \"Solid\" or \"Platform\" (one-way)", Arg("x"), Arg("y"));
		tileMap.Method("world_to_cell", [](const TileMapRef& r, const glm::vec3& position)
			{
				RequireFiniteNumbers(position, "world_to_cell's position");
				Entity entity = r.GetEntity();
				const glm::vec3 local = glm::vec3(glm::inverse(entity.GetScene()->GetWorldTransform(entity)) * glm::vec4(position, 1.0f));
				return glm::vec3(glm::vec2(TileMapSystem::LocalToCell(r.Get(), glm::vec2(local))), 0.0f);
			}, "The cell a world position is in, as a vector (x, y, 0)", Arg("position"));
		tileMap.Method("cell_to_world", [](const TileMapRef& r, int x, int y)
			{
				Detail::RequireCell(x, y);
				Entity entity = r.GetEntity();
				const glm::vec2 center = TileMapSystem::CellCenter(r.Get(), { x, y });
				return glm::vec3(entity.GetScene()->GetWorldTransform(entity) * glm::vec4(center, 0.0f, 1.0f));
			}, "The world position of a cell's center", Arg("x"), Arg("y"));

		auto canvas = api.template Class<UICanvasRef>("UICanvas",
			"The root of a screen UI: everything under it with a UIRect is laid out on screen, over the game");
		canvas.Property("reference_size", [](const UICanvasRef& r) { return Detail::ToScriptVector(r.Get().ReferenceSize); },
			[](const UICanvasRef& r, const glm::vec3& v) { r.Get().ReferenceSize = glm::max(glm::vec2(v), glm::vec2(1.0f)); },
			"The screen size the UI is designed for, in reference pixels (x width, y height; z unused)");
		canvas.Property("scale_mode", [](const UICanvasRef& r) { return std::string(UIScaleModeToString(r.Get().ScaleMode)); },
			[](const UICanvasRef& r, const std::string& v) { r.Get().ScaleMode = Detail::RequireUIScaleMode(v); },
			"'fit_height', 'fit_width', 'expand' (the whole reference area fits) or 'constant_pixels'");
		canvas.Property("sort_order", [](const UICanvasRef& r) { return r.Get().SortOrder; }, [](const UICanvasRef& r, int v) { r.Get().SortOrder = v; },
			"Canvases with a higher sort order draw on top");
		canvas.Property("visible", [](const UICanvasRef& r) { return r.Get().Visible; }, [](const UICanvasRef& r, bool v) { r.Get().Visible = v; }, "");
		canvas.Property("modal", [](const UICanvasRef& r) { return r.Get().Modal; }, [](const UICanvasRef& r, bool v) { r.Get().Modal = v; },
			"While shown, it takes every key, button and click: the game and other UI get nothing (pause menus, dialogs)");
		canvas.Property("theme", [](const UICanvasRef& r) { return r.Get().Theme; }, [](const UICanvasRef& r, const std::string& v) { r.Get().Theme = v; },
			"The .btheme asset its UI is drawn with; \"\" uses the game's theme (ui_theme(), set_ui_theme)");
		canvas.ReadOnly("scale", [](const UICanvasRef& r)
			{
				const UICanvasComponent& c = r.Get();
				const Scene* scene = r.GetEntity().GetScene();
				const glm::vec2 screen(static_cast<float>(scene->GetViewportWidth()), static_cast<float>(scene->GetViewportHeight()));
				return ComputeUIScale(c.ReferenceSize, c.ScaleMode, screen);
			}, "Screen pixels per reference pixel at the current screen size");

		auto rect = api.template Class<UIRectRef>("UIRect",
			"Where a UI entity sits inside its parent: anchors are fractions of the parent ((0, 0) top-left, (1, 1) bottom-right), "
			"offsets are reference pixels from the anchored corners");
		rect.Property("anchor_min", [](const UIRectRef& r) { return Detail::ToScriptVector(r.Get().AnchorMin); },
			[](const UIRectRef& r, const glm::vec3& v) { r.Get().AnchorMin = glm::clamp(glm::vec2(v), 0.0f, 1.0f); },
			"The parent's point the top-left corner follows (z unused)");
		rect.Property("anchor_max", [](const UIRectRef& r) { return Detail::ToScriptVector(r.Get().AnchorMax); },
			[](const UIRectRef& r, const glm::vec3& v) { r.Get().AnchorMax = glm::clamp(glm::vec2(v), 0.0f, 1.0f); },
			"The parent's point the bottom-right corner follows; different anchors stretch with the parent (z unused)");
		rect.Property("pivot", [](const UIRectRef& r) { return Detail::ToScriptVector(r.Get().Pivot); },
			[](const UIRectRef& r, const glm::vec3& v) { r.Get().Pivot = glm::clamp(glm::vec2(v), 0.0f, 1.0f); },
			"The point of the rect that stays put when its size changes ((0, 0) top-left, (1, 1) bottom-right; z unused)");
		rect.Property("offset_min", [](const UIRectRef& r) { return Detail::ToScriptVector(r.Get().OffsetMin); },
			[](const UIRectRef& r, const glm::vec3& v) { r.Get().OffsetMin = glm::vec2(v); }, "The top-left corner's distance from anchor_min (z unused)");
		rect.Property("offset_max", [](const UIRectRef& r) { return Detail::ToScriptVector(r.Get().OffsetMax); },
			[](const UIRectRef& r, const glm::vec3& v) { r.Get().OffsetMax = glm::vec2(v); }, "The bottom-right corner's distance from anchor_max (z unused)");
		rect.Property("position", [](const UIRectRef& r) { const UIRectComponent& c = r.Get(); return Detail::ToScriptVector(GetUIRectPosition(c.Pivot, c.OffsetMin, c.OffsetMax)); },
			[](const UIRectRef& r, const glm::vec3& v) { UIRectComponent& c = r.Get(); SetUIRectPosition(c.Pivot, c.OffsetMin, c.OffsetMax, glm::vec2(v)); },
			"Where the pivot sits relative to the anchors, in reference pixels (moves both offsets; z unused)");
		rect.Property("size", [](const UIRectRef& r) { const UIRectComponent& c = r.Get(); return Detail::ToScriptVector(GetUIRectSize(c.OffsetMin, c.OffsetMax)); },
			[](const UIRectRef& r, const glm::vec3& v) { UIRectComponent& c = r.Get(); SetUIRectSize(c.Pivot, c.OffsetMin, c.OffsetMax, glm::vec2(v)); },
			"The size in reference pixels, keeping the pivot in place (with stretching anchors, the size beyond the stretched part; z unused)");
		rect.Property("visible", [](const UIRectRef& r) { return r.Get().Visible; }, [](const UIRectRef& r, bool v) { r.Get().Visible = v; },
			"Hidden rects hide everything under them too");
		rect.Property("interactable", [](const UIRectRef& r) { return r.Get().Interactable; }, [](const UIRectRef& r, bool v) { r.Get().Interactable = v; },
			"Whether the pointer and focus can reach it and everything under it");
		rect.Property("width_sizing", [](const UIRectRef& r) { return std::string(UISizingToString(r.Get().WidthSizing)); },
			[](const UIRectRef& r, const std::string& v) { r.Get().WidthSizing = Detail::RequireUISizing(v); },
			"Inside a UILayout: 'fixed' keeps its own width, 'fill' shares the space left over");
		rect.Property("height_sizing", [](const UIRectRef& r) { return std::string(UISizingToString(r.Get().HeightSizing)); },
			[](const UIRectRef& r, const std::string& v) { r.Get().HeightSizing = Detail::RequireUISizing(v); },
			"Inside a UILayout: 'fixed' keeps its own height, 'fill' shares the space left over");
		rect.Property("focusable", [](const UIRectRef& r) { return r.Get().Focusable; }, [](const UIRectRef& r, bool v) { r.Get().Focusable = v; },
			"Can take keyboard and gamepad focus (Tab, arrows, d-pad); it also stops the pointer");
		rect.Property("style_class", [](const UIRectRef& r) { return r.Get().StyleClass; }, [](const UIRectRef& r, const std::string& v) { r.Get().StyleClass = v; },
			"A named style of its canvas's theme (\"primary\", \"danger\"); \"\" for the theme's plain style");
		rect.Property("tooltip", [](const UIRectRef& r) { return r.Get().Tooltip; }, [](const UIRectRef& r, const std::string& v) { r.Get().Tooltip = v; },
			"Text shown in a small box by the pointer once it rests here (for its theme's tooltip delay); \"\" for none");
		rect.Property("accessible_name", [](const UIRectRef& r) { return r.Get().AccessibleName; }, [](const UIRectRef& r, const std::string& v) { r.Get().AccessibleName = v; },
			"What screen readers call it; \"\" uses its text (or its first child's, for a button). Name sliders and image buttons here");
		rect.ReadOnly("tooltip_shown", [](const UIRectRef& r) { Entity e = r.GetEntity(); r.Get(); return e.GetScene()->GetShownUITooltip() == e.GetUUID(); },
			"True while its tooltip is showing");
		rect.ReadOnly("hovered", [](const UIRectRef& r) { Entity e = r.GetEntity(); r.Get(); return e.GetScene()->GetUIHovered() == e; },
			"True while the pointer is over it (and it is what the pointer would use)");
		rect.ReadOnly("pressed", [](const UIRectRef& r) { Entity e = r.GetEntity(); r.Get(); return e.GetScene()->GetUIPressed() == e; },
			"True from a press on it until the button is let go");
		rect.ReadOnly("focused", [](const UIRectRef& r) { Entity e = r.GetEntity(); r.Get(); return e.GetScene()->GetUIFocused() == e; },
			"True while it has keyboard and gamepad focus");
		rect.Method("focus", [](const UIRectRef& r) { Entity e = r.GetEntity(); r.Get(); return e.GetScene()->SetUIFocus(e); },
			"Gives it focus; False when it cannot take focus (not focusable, hidden, not interactable, or behind a modal canvas)");
		rect.ReadOnly("screen_position", [](const UIRectRef& r) { return Detail::ToScriptVector(r.Get().RuntimeRect.Min); },
			"The top-left corner on screen, in pixels from the screen's top-left, as of the last frame drawn (z unused)");
		rect.ReadOnly("screen_size", [](const UIRectRef& r) { return Detail::ToScriptVector(r.Get().RuntimeRect.GetSize()); },
			"The size on screen in pixels, as of the last frame drawn (z unused)");

		auto image = api.template Class<UIImageRef>("UIImage", "A filled rectangle with optional rounded corners, border and texture, sized by the entity's UIRect");
		image.Property("texture", [](const UIImageRef& r) { return r.Get().TexturePath; }, [](const UIImageRef& r, const std::string& v) { r.Get().TexturePath = v; },
			"An image in the assets stretched over the rect; empty draws a plain color");
		image.Property("color", [](const UIImageRef& r) { return ColorValue { r.Get().Color }; }, [](const UIImageRef& r, const ColorValue& v) { r.Get().Color = v.Value; },
			"Multiplies the texture. Not drawn while theme_style is on: the theme gives the color then");
		image.Property("corner_radius", [](const UIImageRef& r) { return r.Get().CornerRadius; },
			[](const UIImageRef& r, float v) { r.Get().CornerRadius = std::max(v, 0.0f); }, "In reference pixels");
		image.Property("border_width", [](const UIImageRef& r) { return r.Get().BorderWidth; },
			[](const UIImageRef& r, float v) { r.Get().BorderWidth = std::max(v, 0.0f); }, "In reference pixels, drawn inside the rect");
		image.Property("border_color", [](const UIImageRef& r) { return ColorValue { r.Get().BorderColor }; },
			[](const UIImageRef& r, const ColorValue& v) { r.Get().BorderColor = v.Value; }, "");
		image.Property("slice_border", [](const UIImageRef& r) { return Detail::ToList(r.Get().SliceBorder); },
			[](const UIImageRef& r, const std::vector<float>& v) { r.Get().SliceBorder = Detail::RequireEdges(v, "slice_border"); },
			"9-slice: the texture's edges [left, top, right, bottom] in texture pixels keep their size and only the middle stretches; 0 stretches all");
		image.Property("theme_style", [](const UIImageRef& r) { return r.Get().ThemeStyle; }, [](const UIImageRef& r, bool v) { r.Get().ThemeStyle = v; },
			"Draws in its canvas theme's style instead of color, corner_radius and the border: its widget's (button, dropdown, "
			"text input) for its state, or the theme's panel style");
		image.Property("visible", [](const UIImageRef& r) { return r.Get().Visible; }, [](const UIImageRef& r, bool v) { r.Get().Visible = v; }, "");

		auto button = api.template Class<UIButtonRef>("UIButton",
			"Clickable: colors its UIImage by state, from its canvas's theme unless it sets its own; a click (or ui_accept while focused) raises 'clicked'");
		// Reading a color gives the one the button shows: its own, or its theme's; setting one makes it its own.
		const auto buttonColor = [](const UIButtonRef& r, UIWidgetState state)
		{
			Entity entity = r.GetEntity();
			const auto* rectComponent = entity.TryGetComponent<UIRectComponent>();
			const Ref<const UITheme> theme = entity.GetScene()->GetUIThemeFor(entity);
			return ColorValue { r.Get().GetColor(state, theme->Get(UIThemeWidget::Button, rectComponent ? rectComponent->StyleClass : std::string())) };
		};
		button.Property("normal_color", [buttonColor](const UIButtonRef& r) { return buttonColor(r, UIWidgetState::Normal); },
			[](const UIButtonRef& r, const ColorValue& v) { r.Get().NormalColor = v.Value; }, "Its own once set; otherwise its theme's");
		button.Property("hover_color", [buttonColor](const UIButtonRef& r) { return buttonColor(r, UIWidgetState::Hover); },
			[](const UIButtonRef& r, const ColorValue& v) { r.Get().HoverColor = v.Value; }, "Under the pointer");
		button.Property("pressed_color", [buttonColor](const UIButtonRef& r) { return buttonColor(r, UIWidgetState::Pressed); },
			[](const UIButtonRef& r, const ColorValue& v) { r.Get().PressedColor = v.Value; }, "Held down");
		button.Property("disabled_color", [buttonColor](const UIButtonRef& r) { return buttonColor(r, UIWidgetState::Disabled); },
			[](const UIButtonRef& r, const ColorValue& v) { r.Get().DisabledColor = v.Value; }, "When not interactable");
		button.Method("clear_colors", [](const UIButtonRef& r) { r.Get() = UIButtonComponent(); }, "Goes back to its theme's colors for every state");

		auto toggle = api.template Class<UIToggleRef>("UIToggle", "A check box; clicking flips it and raises 'changed' (on, widget)");
		toggle.Property("on", [](const UIToggleRef& r) { return r.Get().On; }, [](const UIToggleRef& r, bool v) { r.Get().On = v; }, "");

		auto slider = api.template Class<UISliderRef>("UISlider",
			"A track with a knob; dragging, clicking or ui_left/ui_right while focused raise 'changed' (value, widget)");
		slider.Property("min", [](const UISliderRef& r) { return r.Get().Min; },
			[](const UISliderRef& r, float v) { UISliderComponent& c = r.Get(); c.Min = v; c.Value = SnapUISliderValue(c.Value, c.Min, c.Max, c.Step); }, "");
		slider.Property("max", [](const UISliderRef& r) { return r.Get().Max; },
			[](const UISliderRef& r, float v) { UISliderComponent& c = r.Get(); c.Max = v; c.Value = SnapUISliderValue(c.Value, c.Min, c.Max, c.Step); }, "");
		slider.Property("step", [](const UISliderRef& r) { return r.Get().Step; },
			[](const UISliderRef& r, float v) { UISliderComponent& c = r.Get(); c.Step = std::max(v, 0.0f); c.Value = SnapUISliderValue(c.Value, c.Min, c.Max, c.Step); },
			"Values snap to steps from min; 0 for any value");
		slider.Property("value", [](const UISliderRef& r) { return r.Get().Value; },
			[](const UISliderRef& r, float v) { UISliderComponent& c = r.Get(); c.Value = SnapUISliderValue(v, c.Min, c.Max, c.Step); },
			"Kept between min and max and snapped to step");

		auto dropdown = api.template Class<UIDropdownRef>("UIDropdown",
			"A button that opens a list of options; picking one raises 'changed' (the option's number, from {first}, and the widget), "
			"and its Text shows the selection");
		dropdown.Property("options", [](const UIDropdownRef& r) { return r.Get().Options; },
			[](const UIDropdownRef& r, const std::vector<std::string>& v)
			{
				UIDropdownComponent& c = r.Get();
				c.Options = v;
				c.Selected = std::clamp(c.Selected, c.Options.empty() ? -1 : 0, static_cast<int>(c.Options.size()) - 1);
			}, "The choices, in order");
		// Like Entity.value, the number is counted the calling language's way (RequireDropdownIndex takes it back).
		dropdown.Property("selected", [](const UIDropdownRef& r) { return static_cast<int>(PositionToNumber(r.Get().Selected, GetScriptPositionBase())); },
			[](const UIDropdownRef& r, int v) { UIDropdownComponent& c = r.Get(); c.Selected = Detail::RequireDropdownIndex(c, v); },
			"The selected option's number (the first is {first}), or {none} for none");
		dropdown.ReadOnly("selected_text", [](const UIDropdownRef& r)
			{
				const UIDropdownComponent& c = r.Get();
				return c.Selected >= 0 && c.Selected < static_cast<int>(c.Options.size()) ? c.Options[static_cast<size_t>(c.Selected)] : std::string();
			}, "The selected option, or empty");

		auto textInput = api.template Class<UITextInputRef>("UITextInput",
			"A field the player types into; its text is the entity's Text. Raises 'changed' (text, widget) as it is edited and 'submitted' (text, widget) on Enter (Ctrl+Enter when multi-line)");
		textInput.Property("placeholder", [](const UITextInputRef& r) { return r.Get().Placeholder; },
			[](const UITextInputRef& r, const std::string& v) { r.Get().Placeholder = v; }, "Shown, dimmed, while the text is empty");
		textInput.Property("multi_line", [](const UITextInputRef& r) { return r.Get().MultiLine; },
			[](const UITextInputRef& r, bool v) { r.Get().MultiLine = v; }, "Enter starts a new line; Ctrl+Enter submits");
		textInput.Property("password", [](const UITextInputRef& r) { return r.Get().Password; },
			[](const UITextInputRef& r, bool v) { r.Get().Password = v; }, "Shows a bullet per character, on one line, and can't be copied");
		textInput.Property("max_length", [](const UITextInputRef& r) { return r.Get().MaxLength; },
			[](const UITextInputRef& r, int v)
			{
				if (v < 0)
					throw ScriptValueError("max_length is a number of characters (0 for no limit), not " + std::to_string(v));
				r.Get().MaxLength = v;
			}, "The most characters it takes; 0 for no limit");

		auto uiBinding = api.template Class<UIBindingRef>("UIBinding",
			"A button that rebinds an input action for the player, as in a controls screen: its Text shows the action's key or gamepad "
			"button, and clicked it waits for the next one pressed (Esc or a gamepad's Back gives up, raising 'cancelled'). Raises "
			"'rebound' (input, widget) with the new input (\"Key:W\"), and, for a reset button, 'controls reset' (widget)");
		uiBinding.Property("action", [](const UIBindingRef& r) { return r.Get().Action; },
			[](const UIBindingRef& r, const std::string& v) { r.Get().Action = v; }, "The input action it rebinds (Project Settings > Input)");
		uiBinding.Property("kind", [](const UIBindingRef& r) { return std::string(UIBindingKindToString(r.Get().Kind)); },
			[](const UIBindingRef& r, const std::string& v)
			{
				const std::optional<UIBindingKind> kind = UIBindingKindFromString(v);
				if (!kind)
					throw ScriptValueError("Unknown binding kind '" + v + "'. Kinds: keyboard (keys and mouse buttons), gamepad, reset (puts every action back)");
				r.Get().Kind = *kind;
			}, "'keyboard' (keys and mouse buttons), 'gamepad', or 'reset' (clicked, it puts every action back to the project's)");
		uiBinding.ReadOnly("listening", [](const UIBindingRef& r) { return r.Get().RuntimeListening; }, "Whether it's waiting for an input to bind");
		uiBinding.Method("listen", [](const UIBindingRef& r) { Entity e = r.GetEntity(); r.Get(); return e.GetScene()->StartUIBindingListen(e); },
			"Starts waiting for an input to bind, as a click does; False when it can't (a reset button, an unknown action, or the game isn't playing)");

		auto layout = api.template Class<UILayoutRef>("UILayout",
			"Places the entity's children that have a UIRect: one under another, side by side, or in a grid");
		layout.Property("direction", [](const UILayoutRef& r) { return std::string(UILayoutDirectionToString(r.Get().Direction)); },
			[](const UILayoutRef& r, const std::string& v) { r.Get().Direction = Detail::RequireUILayoutDirection(v); }, "'vertical', 'horizontal' or 'grid'");
		layout.Property("spacing", [](const UILayoutRef& r) { return r.Get().Spacing; }, [](const UILayoutRef& r, float v) { r.Get().Spacing = std::max(v, 0.0f); },
			"Reference pixels between children");
		layout.Property("padding", [](const UILayoutRef& r) { return Detail::ToList(r.Get().Padding); },
			[](const UILayoutRef& r, const std::vector<float>& v) { r.Get().Padding = Detail::RequireEdges(v, "padding"); },
			"Space inside the edges: [left, top, right, bottom] in reference pixels");
		layout.Property("main_alignment", [](const UILayoutRef& r) { return std::string(UIAlignmentToString(r.Get().MainAlignment)); },
			[](const UILayoutRef& r, const std::string& v) { r.Get().MainAlignment = Detail::RequireUIAlignment(v); },
			"Where the children sit along the direction when none fills: 'start', 'center' or 'end'");
		layout.Property("cross_alignment", [](const UILayoutRef& r) { return std::string(UIAlignmentToString(r.Get().CrossAlignment)); },
			[](const UILayoutRef& r, const std::string& v) { r.Get().CrossAlignment = Detail::RequireUIAlignment(v); },
			"Where a child that doesn't fill sits across the direction: 'start', 'center' or 'end'");
		layout.Property("columns", [](const UILayoutRef& r) { return r.Get().Columns; }, [](const UILayoutRef& r, int v) { r.Get().Columns = std::max(v, 1); },
			"Columns of a grid");

		auto scroll = api.template Class<UIScrollRef>("UIScroll",
			"Scrolls and clips the entity's children; the mouse wheel scrolls it, and focus scrolls hidden UI into view");
		scroll.Property("horizontal", [](const UIScrollRef& r) { return r.Get().Horizontal; }, [](const UIScrollRef& r, bool v) { r.Get().Horizontal = v; }, "");
		scroll.Property("vertical", [](const UIScrollRef& r) { return r.Get().Vertical; }, [](const UIScrollRef& r, bool v) { r.Get().Vertical = v; }, "");
		scroll.Property("scroll_position", [](const UIScrollRef& r) { return Detail::ToScriptVector(r.Get().ScrollPosition); },
			[](const UIScrollRef& r, const glm::vec3& v) { r.Get().ScrollPosition = glm::max(glm::vec2(v), glm::vec2(0.0f)); },
			"How far the content is scrolled, in reference pixels (kept in range when the UI is laid out; z unused)");
		scroll.Property("wheel_speed", [](const UIScrollRef& r) { return r.Get().WheelSpeed; },
			[](const UIScrollRef& r, float v) { r.Get().WheelSpeed = std::max(v, 0.0f); }, "Reference pixels per wheel notch");
		scroll.Property("show_scrollbars", [](const UIScrollRef& r) { return r.Get().ShowScrollbars; },
			[](const UIScrollRef& r, bool v) { r.Get().ShowScrollbars = v; }, "");
		scroll.ReadOnly("content_size", [](const UIScrollRef& r) { return Detail::ToScriptVector(r.Get().RuntimeContentSize); },
			"The size of what it holds, in reference pixels, as of the last frame drawn (z unused)");
		scroll.ReadOnly("viewport_size", [](const UIScrollRef& r) { return Detail::ToScriptVector(r.Get().RuntimeViewportSize); },
			"The size of the part in view, in reference pixels, as of the last frame drawn (z unused)");

		auto group = api.template Class<ScriptGroup>("Group",
			"A Hierarchy group: a named folder the scene's top-level entities are filed under (their children follow them). "
			"It never moves anything; find one with group(name)");

		// --- Entity -----------------------------------------------------------
		auto entity = api.template Class<ScriptEntity>("Entity", "A handle to an entity in a scene");

		// Members that name entities (a joint's, a beam's) come after the Entity class exists, so both
		// languages describe them with its script name.
		character.ReadOnly("ground_entity",
			[](const CharacterControllerRef& r) -> std::optional<ScriptEntity>
			{
				if (Entity ground = r.GetEntity().GetScene()->TryGetEntityByUUID(r.Get().RuntimeGroundEntity))
					return ScriptEntity(ground);
				return std::nullopt;
			}, "The entity it stands on, or None");
		joint.Property("connected_entity",
			[](const JointRef& r) -> std::optional<ScriptEntity>
			{
				if (Entity other = r.GetEntity().GetScene()->TryGetEntityByUUID(r.Get().ConnectedEntity))
					return ScriptEntity(other);
				return std::nullopt;
			},
			[](const JointRef& r, const std::optional<ScriptEntity>& v)
			{
				JointComponent& c = r.Get();
				if (!v)
					c.ConnectedEntity = 0;
				else
				{
					Entity other = v->Resolve();
					if (other.GetScene() != r.GetEntity().GetScene())
						throw ScriptValueError("A Joint's connected entity must be in the same scene");
					if (other == r.GetEntity())
						throw ScriptValueError("A Joint can't connect an entity to itself");
					c.ConnectedEntity = other.GetUUID();
				}
				ApplyJointSettings(r.GetEntity());
			},
			"The entity whose RigidBody it joins, or nothing for the world");
		beam.Property("target",
			[](const BeamRef& r) -> std::optional<ScriptEntity>
			{
				const BeamComponent& c = r.Get();
				if (Entity target = r.GetEntity().GetScene()->TryGetEntityByUUID(c.Target))
					return ScriptEntity(target);
				return std::nullopt;
			},
			[](const BeamRef& r, const std::optional<ScriptEntity>& v)
			{
				BeamComponent& c = r.Get();
				if (!v)
				{
					c.Target = 0;
					return;
				}
				Entity target = v->Resolve();
				if (target.GetScene() != r.GetEntity().GetScene())
					throw ScriptValueError("A Beam's target must be in the same scene as the beam");
				c.Target = target.GetUUID();
			},
			"For 'entity': the entity it reaches, or nothing");
		pathSpawner.ReadOnly("copies", [](const PathSpawnerRef& r)
			{
				std::vector<ScriptEntity> copies;
				Scene& scene = *r.GetEntity().GetScene();
				for (UUID id : r.Get().RuntimeSpawned)
				{
					if (Entity copy = scene.TryGetEntityByUUID(id))
						copies.emplace_back(copy);
				}
				return copies;
			}, "For 'prefab': the entities it placed, in order along the path (they're replaced when the path or settings change)");
		pathFollower.Property("path",
			[](const PathFollowerRef& r) -> std::optional<ScriptEntity>
			{
				if (Entity pathEntity = r.GetEntity().GetScene()->TryGetEntityByUUID(r.Get().Path))
					return ScriptEntity(pathEntity);
				return std::nullopt;
			},
			[](const PathFollowerRef& r, const std::optional<ScriptEntity>& v)
			{
				PathFollowerComponent& c = r.Get();
				if (!v)
				{
					c.Path = 0;
					return;
				}
				Entity pathEntity = v->Resolve();
				if (pathEntity.GetScene() != r.GetEntity().GetScene())
					throw ScriptValueError("A PathFollower's path must be in the same scene as the follower");
				if (!pathEntity.HasComponent<PathComponent>())
					throw ScriptValueError("A PathFollower's path must be an entity with a Path component");
				if (pathEntity == r.GetEntity() || pathEntity.IsDescendantOf(r.GetEntity()))
					throw ScriptValueError("A PathFollower can't follow a path on its own entity or under it, which would move with it");
				if (pathEntity.GetUUID() != c.Path)
				{
					c.Path = pathEntity.GetUUID();
					c.RuntimeStarted = false;
					c.RuntimeBackward = false;
				}
			},
			"The entity with the Path it follows, or nothing");
		camera2D.Property("follow",
			[](const Camera2DRef& r) -> std::optional<ScriptEntity>
			{
				if (Entity target = r.GetEntity().GetScene()->TryGetEntityByUUID(r.Get().Follow))
					return ScriptEntity(target);
				return std::nullopt;
			},
			[](const Camera2DRef& r, const std::optional<ScriptEntity>& v)
			{
				Camera2DComponent& c = r.Get();
				if (!v)
				{
					c.Follow = 0;
					return;
				}
				Entity target = v->Resolve();
				if (target.GetScene() != r.GetEntity().GetScene())
					throw ScriptValueError("A Camera2D's follow must be in the same scene as the camera");
				if (target == r.GetEntity())
					throw ScriptValueError("A Camera2D can't follow its own entity");
				c.Follow = target.GetUUID();
			},
			"The entity it moves to during play (x and y, plus follow_offset), or nothing");
		beam.ReadOnly("hit_entity", [](const BeamRef& r) -> std::optional<ScriptEntity>
			{
				const BeamComponent& c = r.Get();
				if (!c.RuntimeHit)
					return std::nullopt;
				if (Entity hit = r.GetEntity().GetScene()->TryGetEntityByUUID(c.RuntimeHitEntity))
					return ScriptEntity(hit);
				return std::nullopt;
			}, "For 'raycast': the entity it stopped on this frame, or nothing");

		entity.ReadOnly("id", [](const ScriptEntity& e) { return static_cast<uint64_t>(e.ID); }, "");
		entity.ReadOnly("valid", [](const ScriptEntity& e) { return e.IsValid(); }, "False once the entity has been destroyed");
		entity.Property("name", [](const ScriptEntity& e) { return e.Resolve().GetName(); }, [](const ScriptEntity& e, const std::string& v) { e.Resolve().SetName(v); }, "");
		entity.Property("keep_across_scenes", [](const ScriptEntity& e) { return e.Resolve().GetComponent<TagComponent>().KeepAcrossScenes; },
			[](const ScriptEntity& e, bool v) { e.Resolve().GetComponent<TagComponent>().KeepAcrossScenes = v; },
			"The entity and its children stay when load_scene changes the scene, keeping their scripts, physics and sounds");
		entity.Property("active", [](const ScriptEntity& e) { return e.Resolve().GetComponent<TagComponent>().Active; },
			[](const ScriptEntity& e, bool v) { Entity resolved = e.Resolve(); resolved.GetScene()->SetActive(resolved, v); },
			"Off: the entity and everything under it are left out of the game: nothing of theirs draws, collides, sounds or "
			"updates, and their scripts hold until it's turned on again (a script that hasn't started yet starts then)");
		entity.ReadOnly("active_in_hierarchy", [](const ScriptEntity& e) { Entity resolved = e.Resolve(); return resolved.GetScene()->IsActiveInHierarchy(resolved); },
			"False when the entity or any parent is turned off (active is only the entity's own switch)");
		entity.ReadOnly("tags", [](const ScriptEntity& e) { return e.Resolve().GetComponent<TagComponent>().Tags; },
			"The labels the entity has (\"enemy\"), in the order they were added; find them with find_tagged");
		entity.Method("add_tag", [](const ScriptEntity& e, const std::string& tag) { return Detail::AddTag(e, tag); },
			"Adds a tag, and returns false when the entity already had it. A tag is trimmed, 1 to 64 characters, and an entity has at most 32",
			Arg("tag"));
		entity.Method("remove_tag", [](const ScriptEntity& e, const std::string& tag) { return EntityTags::RemoveTag(e.Resolve().GetComponent<TagComponent>(), tag); },
			"Removes a tag, and returns false when the entity didn't have it", Arg("tag"));
		entity.Method("has_tag", [](const ScriptEntity& e, const std::string& tag) { return EntityTags::HasTag(e.Resolve().GetComponent<TagComponent>(), tag); },
			"True when the entity has the tag (letter case counts)", Arg("tag"));
		entity.Property("group",
			[](const ScriptEntity& e) -> std::optional<ScriptGroup>
			{
				Entity resolved = e.Resolve();
				Scene& scene = *resolved.GetScene();
				const SceneGroup* sceneGroup = scene.FindGroup(scene.GetEntityGroup(resolved));
				return sceneGroup ? std::optional<ScriptGroup>(Detail::MakeScriptGroup(scene, *sceneGroup)) : std::nullopt;
			},
			[](const ScriptEntity& e, const std::optional<ScriptGroup>& newGroup) { Detail::SetEntityGroup(e, newGroup); },
			"The Hierarchy group the entity is in, or None. A child is in its top-level ancestor's group; only a top-level entity can be moved to another");
		entity.Method("is_in_group", [](const ScriptEntity& e, const std::string& name)
			{
				Entity resolved = e.Resolve();
				Scene& scene = *resolved.GetScene();
				const SceneGroup* sceneGroup = scene.FindGroup(name);
				return sceneGroup && scene.GetEntityGroup(resolved) == sceneGroup->ID;
			}, "True when the entity, or its top-level ancestor, is in the group with this name (any letter case)", Arg("name"));
		entity.ReadOnly("transform", [](const ScriptEntity& e) { e.Resolve(); return TransformRef { e }; }, "");
		entity.Property("position", [](const ScriptEntity& e) { return GetWorldPosition(e); }, [](const ScriptEntity& e, const glm::vec3& v) { SetWorldPosition(e, v); }, "World-space position");
		entity.Property("local_position", [](const ScriptEntity& e) { return e.Resolve().GetComponent<TransformComponent>().Translation; },
			[](const ScriptEntity& e, const glm::vec3& v) { Entity resolved = e.Resolve(); resolved.GetComponent<TransformComponent>().Translation = v; TeleportIfSimulated(resolved); }, "");
		entity.Property("rotation", [](const ScriptEntity& e) { return glm::degrees(e.Resolve().GetComponent<TransformComponent>().GetRotationEuler()); },
			[](const ScriptEntity& e, const glm::vec3& v) { Entity resolved = e.Resolve(); resolved.GetComponent<TransformComponent>().SetRotationEuler(glm::radians(v)); TeleportIfSimulated(resolved); },
			"Local rotation as Euler angles in degrees");
		entity.Property("scale", [](const ScriptEntity& e) { return e.Resolve().GetComponent<TransformComponent>().Scale; },
			[](const ScriptEntity& e, const glm::vec3& v) { e.Resolve().GetComponent<TransformComponent>().Scale = v; }, "");
		entity.Property("text", [](const ScriptEntity& e) { return Detail::RequireUIComponent<TextComponent>(e, "text", "Text").Text; },
			[](const ScriptEntity& e, const std::string& v) { Detail::RequireUIComponent<TextComponent>(e, "text", "Text").Text = v; },
			"Its Text component's text (a label, a button's caption, world text)");
		entity.Property("visible", [](const ScriptEntity& e) { return Detail::RequireUIVisible(e); },
			[](const ScriptEntity& e, bool v) { Detail::RequireUIVisible(e) = v; },
			"Whether a UI entity (its UIRect, or its UICanvas) is shown; hiding it hides everything under it");
		entity.Property("interactable", [](const ScriptEntity& e) { return Detail::RequireUIComponent<UIRectComponent>(e, "interactable", "UIRect").Interactable; },
			[](const ScriptEntity& e, bool v) { Detail::RequireUIComponent<UIRectComponent>(e, "interactable", "UIRect").Interactable = v; },
			"Whether the pointer and focus can reach a UI entity and everything under it");
		entity.Property("value", [](const ScriptEntity& e) { return Detail::GetWidgetValue(e); },
			[](const ScriptEntity& e, const ScriptValue& v) { Detail::SetWidgetValue(e, v); },
			"A toggle's on/off (true or false), a slider's value, a dropdown's selected option (from {first}; {none} for none), or a text input's text; "
			"setting it raises no 'changed'");
		entity.Method("focus", [](const ScriptEntity& e)
			{
				Detail::RequireUIComponent<UIRectComponent>(e, "focus", "UIRect");
				Entity resolved = e.Resolve();
				return resolved.GetScene()->SetUIFocus(resolved);
			}, "Gives a UI entity keyboard and gamepad focus; False when it can't take focus (not focusable, hidden, not interactable, or behind a modal canvas)");
		entity.ReadOnly("forward", [](const ScriptEntity& e) { Entity resolved = e.Resolve(); return glm::normalize(-glm::vec3(resolved.GetScene()->GetWorldTransform(resolved)[2])); }, "");
		entity.ReadOnly("right", [](const ScriptEntity& e) { Entity resolved = e.Resolve(); return glm::normalize(glm::vec3(resolved.GetScene()->GetWorldTransform(resolved)[0])); }, "");
		entity.ReadOnly("up", [](const ScriptEntity& e) { Entity resolved = e.Resolve(); return glm::normalize(glm::vec3(resolved.GetScene()->GetWorldTransform(resolved)[1])); }, "");
		entity.Property("parent",
			[](const ScriptEntity& e) { return EntityOrNone(e.Resolve().GetParent()); },
			[](const ScriptEntity& e, const std::optional<ScriptEntity>& parent)
			{
				Entity resolved = e.Resolve();
				if (!resolved.GetScene()->SetParent(resolved, Detail::ResolveOptional(parent), true))
					throw ScriptValueError("Cannot create a cycle in the hierarchy");
			}, "");
		entity.ReadOnly("children", [](const ScriptEntity& e)
			{
				std::vector<ScriptEntity> children;
				for (Entity child : e.Resolve().GetChildren())
					children.emplace_back(child);
				return children;
			}, "");
		entity.Method("find_child", [](const ScriptEntity& e, const std::string& name)
			{
				std::function<Entity(Entity)> search = [&](Entity current) -> Entity
				{
					for (Entity child : current.GetChildren())
					{
						if (child.GetName() == name)
							return child;
						if (Entity found = search(child))
							return found;
					}
					return {};
				};
				return EntityOrNone(search(e.Resolve()));
			}, "Finds a descendant by name", Arg("name"));
		entity.Method("has_component", [](const ScriptEntity& e, const ComponentName& component) { return FindComponentInfo(component.Name).Has(e.Resolve()); }, "", Arg("component"));
		entity.Method("get_component", [](const ScriptEntity& e, const ComponentName& component) -> std::optional<ComponentHandle>
			{
				const ComponentInfo& info = FindComponentInfo(component.Name);
				if (!info.Has(e.Resolve()))
					return std::nullopt;
				return info.MakeRef(e);
			}, "Returns the component or None, e.g. entity.get_component('RigidBody')", Arg("component"));
		entity.Method("add_component", [](const ScriptEntity& e, const ComponentName& component)
			{
				const ComponentInfo& info = FindComponentInfo(component.Name);
				info.Add(e.Resolve());
				return info.MakeRef(e);
			}, "Adds the component (if missing) and returns it", Arg("component"));
		entity.Method("remove_component", [](const ScriptEntity& e, const ComponentName& component)
			{
				const ComponentInfo& info = FindComponentInfo(component.Name);
				if (std::string(info.Name) == "Transform")
					throw ScriptValueError("The Transform component cannot be removed");
				Entity resolved = e.Resolve();
				if (std::string(info.Name) == "RigidBody" && GetPhysics(resolved))
					GetPhysics(resolved)->DestroyBody(resolved);
				if (std::string(info.Name) == "RigidBody2D" && GetPhysics2D(resolved))
					GetPhysics2D(resolved)->DestroyBody(resolved);
				info.Remove(resolved);
			}, "", Arg("component"));
		entity.ReadOnly("components", [](const ScriptEntity& e)
			{
				Entity resolved = e.Resolve();
				std::vector<std::string> names;
				for (const ComponentInfo& info : GetComponentInfos())
				{
					if (info.Has(resolved))
						names.emplace_back(info.Name);
				}
				return names;
			}, "Names of the components on this entity");
		entity.Method("destroy", [](const ScriptEntity& e) { if (Entity resolved = e.TryResolve()) resolved.GetScene()->DestroyEntity(resolved); },
			"Destroys the entity (at the end of the frame during play)");
		entity.Method("look_at", [](const ScriptEntity& e, const glm::vec3& target, const glm::vec3& up) { LookAt(e, target, up); },
			"Rotates the entity so -Z faces the target", Arg("target"), Arg("up", glm::vec3(0.0f, 1.0f, 0.0f)));
		entity.Method("translate", [](const ScriptEntity& e, const glm::vec3& delta) { SetWorldPosition(e, GetWorldPosition(e) + delta); }, "", Arg("delta"));
		entity.Method("rotate", [](const ScriptEntity& e, const glm::vec3& degrees)
			{
				Entity resolved = e.Resolve();
				TransformComponent& component = resolved.GetComponent<TransformComponent>();
				component.SetRotation(component.GetRotation() * glm::quat(glm::radians(degrees)));
				TeleportIfSimulated(resolved);
			}, "Rotates by Euler angles (degrees) in local space", Arg("degrees"));

		// --- Physics ----------------------------------------------------------
		auto raycastHit = api.template Class<RaycastHit>("RaycastHit", "");
		raycastHit.ReadOnly("entity", [](const RaycastHit& hit) -> std::optional<ScriptEntity>
			{
				Scene* scene = GetContextScene();
				return scene ? EntityOrNone(scene->TryGetEntityByUUID(hit.Entity)) : std::nullopt;
			}, "");
		raycastHit.ReadOnly("point", [](const RaycastHit& hit) { return hit.Point; }, "");
		raycastHit.ReadOnly("normal", [](const RaycastHit& hit) { return hit.Normal; }, "");
		raycastHit.ReadOnly("distance", [](const RaycastHit& hit) { return hit.Distance; }, "");

		// Here, after RaycastHit, so Python names the type it returns.
		voxelClass.Method("raycast", [](const VoxelTerrainRef& r, const glm::vec3& origin, const glm::vec3& direction, float maxDistance)
			-> std::optional<RaycastHit>
			{
				const Detail::VoxelPlace place = Detail::GetVoxelPlace(r, false);
				const glm::vec3 start = place.ToGrid(origin);
				const glm::vec3 end = place.ToGrid(origin + glm::normalize(direction) * maxDistance);
				glm::ivec3 voxel(0), face(0);
				if (!(maxDistance > 0.0f) || glm::length(direction) == 0.0f
					|| !place.Data->Raycast(start, end - start, glm::length(end - start), voxel, face))
					return std::nullopt;
				// Where the ray meets the face it came in through, in the world.
				const glm::vec3 rayGrid = glm::normalize(end - start);
				float travel = 0.0f;
				for (int axis = 0; axis < 3; axis++)
				{
					if (face[axis] == 0 || rayGrid[axis] == 0.0f)
						continue;
					const float plane = static_cast<float>(voxel[axis]) + (face[axis] > 0 ? 1.0f : 0.0f);
					travel = (plane - start[axis]) / rayGrid[axis];
				}
				RaycastHit hit;
				hit.Entity = place.Owner.GetUUID();
				hit.Point = place.ToWorld(start + rayGrid * std::max(travel, 0.0f));
				hit.Normal = glm::length(glm::vec3(face)) > 0.0f
					? glm::normalize(glm::transpose(glm::inverse(glm::mat3(place.World))) * glm::vec3(face)) : -glm::normalize(direction);
				hit.Distance = glm::length(hit.Point - origin);
				return hit;
			}, "The first solid voxel along a ray from a world position: where it was hit and the face's outward direction, or None "
			"within 'max_distance' meters. Step back along the normal to build on it, or in to dig it",
			Arg("origin"), Arg("direction"), Arg("max_distance", 100.0f));

		api.Function("find_path", [](const glm::vec3& start, const glm::vec3& end) { return Detail::RequireNavMesh().FindPath(start, end); },
			"The corners of the shortest walkable path from start to end on the scene's navmesh, both ends included; an empty list when "
			"either end is off the navmesh or nothing connects them. When the end can't be reached, the path goes as close as it can",
			Arg("start"), Arg("end"));
		api.Function("nearest_navigable_point", [](const glm::vec3& point, double search) { return Detail::NearestNavigablePoint(point, search); },
			"The nearest point agents can stand on, within 'search' meters to the side, or None", Arg("point"), Arg("search", 2.0));
		api.Function("is_navigable", [](const glm::vec3& point) { return Detail::RequireNavMesh().IsNavigable(point); },
			"True when an agent can stand at the point: over the navmesh, within a step of its surface", Arg("point"));
		api.Function("bake_navigation", [](const std::optional<glm::vec3>& areaMin, const std::optional<glm::vec3>& areaMax)
			{ Detail::BakeSceneNavigation(areaMin, areaMax); },
			"Bakes the scene's navmesh again from its static colliders, terrains and NavLinks, for worlds built while the game runs. With no "
			"area it bakes the whole scene now (a big world takes a moment) and raises an error saying why when there's nothing to walk on. "
			"With an area (two opposite corners; only the sides count, not the heights) it bakes just the navmesh's 32 m squares the area "
			"touches, in the background while the game goes on: the new navmesh takes over a frame or more later and agents walk on, finding "
			"new paths. Areas asked for while one bakes are baked together after it. Ground beyond what the navmesh covers needs a whole bake",
			Arg("area_min", std::optional<glm::vec3>()), Arg("area_max", std::optional<glm::vec3>()));
		api.Function("is_navigation_baking", []() { return RequireContextScene().IsNavigationBaking(); },
			"True while an area bake_navigation is baking or waiting to");
		api.Function("raycast", [](const glm::vec3& origin, const glm::vec3& direction, float maxDistance, const std::optional<ScriptEntity>& ignore)
			-> std::optional<RaycastHit>
			{
				Scene& scene = RequireContextScene();
				if (!scene.GetPhysicsWorld())
					return std::nullopt;
				const UUID skipped = ignore ? ignore->Resolve().GetUUID() : UUID(0);
				RaycastHit hit;
				if (!scene.GetPhysicsWorld()->Raycast(origin, direction, maxDistance, hit, skipped))
					return std::nullopt;
				return hit;
			}, "Casts a ray against physics colliders (play mode); returns RaycastHit or None. 'ignore' is an entity the ray passes "
			"through, usually the caster itself: a ray that starts inside a collider hits it at distance 0",
			Arg("origin"), Arg("direction"), Arg("max_distance", 1000.0f), Arg("ignore", std::optional<ScriptEntity>()));

		// Shape casts and overlaps: one way for every shape, so each language gets its three of each.
		const auto runCast = [](const char* name, const QueryShape& shape, const glm::vec3& origin, const glm::vec3& direction, float maxDistance,
			const std::optional<ScriptEntity>& ignore, bool triggers) -> std::optional<RaycastHit>
		{
			RequireFiniteNumbers(origin, std::string(name) + " origin");
			RequireFiniteNumbers(direction, std::string(name) + " direction");
			if (!std::isfinite(maxDistance) || maxDistance < 0.0f)
				throw ScriptValueError(fmt::format("{}'s max_distance is 0 or more meters, not {}", name, maxDistance));
			Scene& scene = RequireContextScene();
			if (!scene.GetPhysicsWorld() || maxDistance == 0.0f || glm::length(direction) < 1e-6f)
				return std::nullopt;
			RaycastHit hit;
			if (!scene.GetPhysicsWorld()->ShapeCast(shape, origin, direction, maxDistance, hit, ignore ? ignore->Resolve().GetUUID() : UUID(0), triggers))
				return std::nullopt;
			return hit;
		};
		const auto runOverlap = [](const char* name, const QueryShape& shape, const glm::vec3& center, const std::optional<ScriptEntity>& ignore,
			bool triggers)
		{
			RequireFiniteNumbers(center, std::string(name) + " center");
			std::vector<ScriptEntity> result;
			Scene& scene = RequireContextScene();
			if (!scene.GetPhysicsWorld())
				return result;
			for (UUID id : scene.GetPhysicsWorld()->Overlap(shape, center, ignore ? ignore->Resolve().GetUUID() : UUID(0), triggers))
			{
				if (Entity found = scene.TryGetEntityByUUID(id))
					result.emplace_back(found);
			}
			return result;
		};
		const auto sizeCheck = [](const char* name, const char* what, float value)
		{
			if (!std::isfinite(value) || value <= 0.0f || value > 1.0e4f)
				throw ScriptValueError(fmt::format("{}'s {} is more than 0 and at most 10000 meters, not {}", name, what, value));
		};
		const auto sphereShape = [=](const char* name, float radius)
		{
			sizeCheck(name, "radius", radius);
			QueryShape shape;
			shape.Type = QueryShape::Kind::Sphere;
			shape.Radius = radius;
			return shape;
		};
		const auto boxShape = [=](const char* name, const glm::vec3& halfExtents, const glm::vec3& rotation)
		{
			sizeCheck(name, "half_extents.x", halfExtents.x);
			sizeCheck(name, "half_extents.y", halfExtents.y);
			sizeCheck(name, "half_extents.z", halfExtents.z);
			RequireFiniteNumbers(rotation, std::string(name) + " rotation");
			QueryShape shape;
			shape.Type = QueryShape::Kind::Box;
			shape.HalfExtents = halfExtents;
			shape.Rotation = glm::quat(glm::radians(rotation));
			return shape;
		};
		const auto capsuleShape = [=](const char* name, float radius, float height)
		{
			sizeCheck(name, "radius", radius);
			sizeCheck(name, "height", height);
			if (height < 2.0f * radius)
				throw ScriptValueError(fmt::format("{}'s height ({}) is the whole capsule's, at least twice its radius ({})", name, height, radius));
			QueryShape shape;
			shape.Type = QueryShape::Kind::Capsule;
			shape.Radius = radius;
			shape.HalfHeight = 0.5f * height - radius;
			return shape;
		};
		static const std::string s_CastNote = "; returns RaycastHit (its point where the shape touched, its distance how far the shape went: 0 when it starts "
			"touching) or None. Play mode only. 'ignore' is an entity it passes through, usually the caster; triggers are passed through unless "
			"'triggers' is True";
		static const std::string s_OverlapNote = "; a list, nearest first, empty when there are none. Play mode only. 'ignore' is an entity left out, usually "
			"the caller; triggers count only when 'triggers' is True";
		static const std::string s_SphereCastDoc = std::string("Sweeps a ball of 'radius' from 'origin' along 'direction' and finds the first physics collider it meets") + s_CastNote;
		api.Function("sphere_cast", [=](const glm::vec3& origin, float radius, const glm::vec3& direction, float maxDistance,
			const std::optional<ScriptEntity>& ignore, bool triggers)
			{
				return runCast("sphere_cast", sphereShape("sphere_cast", radius), origin, direction, maxDistance, ignore, triggers);
			}, s_SphereCastDoc.c_str(),
			Arg("origin"), Arg("radius"), Arg("direction"), Arg("max_distance", 1000.0f), Arg("ignore", std::optional<ScriptEntity>()), Arg("triggers", false));
		static const std::string s_BoxCastDoc = std::string("Sweeps a box (half its size each way, turned by 'rotation' in degrees) from 'origin' along 'direction' and finds the "
				"first physics collider it meets") + s_CastNote;
		api.Function("box_cast", [=](const glm::vec3& origin, const glm::vec3& halfExtents, const glm::vec3& direction, float maxDistance,
			const glm::vec3& rotation, const std::optional<ScriptEntity>& ignore, bool triggers)
			{
				return runCast("box_cast", boxShape("box_cast", halfExtents, rotation), origin, direction, maxDistance, ignore, triggers);
			}, s_BoxCastDoc.c_str(),
			Arg("origin"), Arg("half_extents"), Arg("direction"), Arg("max_distance", 1000.0f), Arg("rotation", glm::vec3(0.0f)),
			Arg("ignore", std::optional<ScriptEntity>()), Arg("triggers", false));
		static const std::string s_CapsuleCastDoc = std::string("Sweeps an upright capsule ('height' tall, its middle at 'origin', like a character's) along 'direction' and finds the "
				"first physics collider it meets") + s_CastNote;
		api.Function("capsule_cast", [=](const glm::vec3& origin, float radius, float height, const glm::vec3& direction, float maxDistance,
			const std::optional<ScriptEntity>& ignore, bool triggers)
			{
				return runCast("capsule_cast", capsuleShape("capsule_cast", radius, height), origin, direction, maxDistance, ignore, triggers);
			}, s_CapsuleCastDoc.c_str(),
			Arg("origin"), Arg("radius"), Arg("height"), Arg("direction"), Arg("max_distance", 1000.0f), Arg("ignore", std::optional<ScriptEntity>()),
			Arg("triggers", false));
		static const std::string s_OverlapSphereDoc = std::string("Every entity whose physics collider is inside or touching a ball of 'radius' at 'center'") + s_OverlapNote;
		api.Function("overlap_sphere", [=](const glm::vec3& center, float radius, const std::optional<ScriptEntity>& ignore, bool triggers)
			{
				return runOverlap("overlap_sphere", sphereShape("overlap_sphere", radius), center, ignore, triggers);
			}, s_OverlapSphereDoc.c_str(),
			Arg("center"), Arg("radius"), Arg("ignore", std::optional<ScriptEntity>()), Arg("triggers", false));
		static const std::string s_OverlapBoxDoc = std::string("Every entity whose physics collider is inside or touching a box (half its size each way, turned by 'rotation' in "
				"degrees) at 'center'") + s_OverlapNote;
		api.Function("overlap_box", [=](const glm::vec3& center, const glm::vec3& halfExtents, const glm::vec3& rotation,
			const std::optional<ScriptEntity>& ignore, bool triggers)
			{
				return runOverlap("overlap_box", boxShape("overlap_box", halfExtents, rotation), center, ignore, triggers);
			}, s_OverlapBoxDoc.c_str(),
			Arg("center"), Arg("half_extents"), Arg("rotation", glm::vec3(0.0f)), Arg("ignore", std::optional<ScriptEntity>()), Arg("triggers", false));
		static const std::string s_OverlapCapsuleDoc = std::string("Every entity whose physics collider is inside or touching an upright capsule ('height' tall, its middle at "
				"'center')") + s_OverlapNote;
		api.Function("overlap_capsule", [=](const glm::vec3& center, float radius, float height, const std::optional<ScriptEntity>& ignore,
			bool triggers)
			{
				return runOverlap("overlap_capsule", capsuleShape("overlap_capsule", radius, height), center, ignore, triggers);
			}, s_OverlapCapsuleDoc.c_str(),
			Arg("center"), Arg("radius"), Arg("height"), Arg("ignore", std::optional<ScriptEntity>()), Arg("triggers", false));

		api.Function("raycast_2d", [](const glm::vec3& origin, const glm::vec3& direction, float maxDistance, const std::optional<ScriptEntity>& ignore)
			-> std::optional<RaycastHit>
			{
				RequireFiniteNumbers(origin, "raycast_2d origin");
				RequireFiniteNumbers(direction, "raycast_2d direction");
				Scene& scene = RequireContextScene();
				if (!scene.GetPhysics2DWorld())
					return std::nullopt;
				const UUID skipped = ignore ? ignore->Resolve().GetUUID() : UUID(0);
				RaycastHit hit;
				if (!scene.GetPhysics2DWorld()->Raycast(glm::vec2(origin), glm::vec2(direction), maxDistance, hit, skipped))
					return std::nullopt;
				hit.Point.z = origin.z;
				return hit;
			}, "Casts a ray on the X-Y plane against 2D colliders (play mode); returns RaycastHit or None. 'ignore' is an entity the ray "
			"passes through, usually the caster itself",
			Arg("origin"), Arg("direction"), Arg("max_distance", 1000.0f), Arg("ignore", std::optional<ScriptEntity>()));

		api.Function("get_gravity", []() { return RequireContextScene().GetSettings().Gravity; }, "");
		api.Function("set_gravity", [](const glm::vec3& gravity) { RequireContextScene().GetSettings().Gravity = gravity; }, "", Arg("gravity"));
		api.Function("get_render_scale", []() { return RequireContextScene().GetSettings().Rendering.RenderScale; },
			"How much of the view's width and height the scene is drawn at (0.5 to 1)");
		api.Function("set_render_scale", [](float scale)
		{
			if (!std::isfinite(scale))
				throw ScriptValueError("The render scale needs an ordinary number from 0.5 to 1");
			RequireContextScene().GetSettings().Rendering.RenderScale = std::clamp(scale, 0.5f, 1.0f);
		}, "Draws the scene smaller and brings it up to full size, for speed: 1 is full size, 0.5 half the width and height; kept from 0.5 to 1",
			Arg("scale"));
		api.Function("get_sharpness", []() { return RequireContextScene().GetSettings().Rendering.Sharpness; }, "How much the picture is sharpened (0 to 1)");
		api.Function("set_sharpness", [](float sharpness)
		{
			if (!std::isfinite(sharpness))
				throw ScriptValueError("Sharpness needs an ordinary number from 0 to 1");
			RequireContextScene().GetSettings().Rendering.Sharpness = std::clamp(sharpness, 0.0f, 1.0f);
		}, "Sharpens the picture when TAA is on or the render scale is below 1; kept from 0 to 1", Arg("sharpness"));

		// --- Scene ------------------------------------------------------------
		api.Function("create_entity", [](const std::string& name, const std::optional<ScriptEntity>& parent)
			{
				Scene& scene = RequireContextScene();
				return ScriptEntity(scene.CreateChildEntity(Detail::ResolveOptional(parent), name));
			}, "Creates an entity in the active scene", Arg("name", std::string("Entity")), Arg("parent", std::optional<ScriptEntity>()));
		api.Function("destroy", [](const ScriptEntity& target) { if (Entity e = target.TryResolve()) e.GetScene()->DestroyEntity(e); }, "", Arg("entity"));

		// --- Tweens ------------------------------------------------------------
		// --- Group ------------------------------------------------------------
		// Declared above Entity, which refers to it; its members follow Entity's, which they refer to.
		group.ReadOnly("id", [](const ScriptGroup& g) { Detail::ResolveGroup(g); return static_cast<uint64_t>(g.ID); }, "");
		group.ReadOnly("valid", [](const ScriptGroup& g)
			{
				Scene* scene = Scene::GetSceneByID(g.SceneID);
				return scene && scene->FindGroup(g.ID);
			}, "False once the group has been deleted");
		group.Property("name", [](const ScriptGroup& g) { return Detail::ResolveGroup(g).second->Name; },
			[](const ScriptGroup& g, const std::string& name)
			{
				auto [scene, sceneGroup] = Detail::ResolveGroup(g);
				try
				{
					scene->RenameGroup(sceneGroup->ID, name);
				}
				catch (const std::invalid_argument& error)
				{
					throw ScriptValueError(error.what());
				}
			}, "Trimmed, 1 to 64 characters, and not used by another group of the scene in any letter case");
		group.Property("note", [](const ScriptGroup& g) { return Detail::ResolveGroup(g).second->Note; },
			[](const ScriptGroup& g, const std::string& note)
			{
				if (const std::optional<std::string> problem = SceneGroups::CheckNote(note))
					throw ScriptValueError(*problem);
				Detail::ResolveGroup(g).second->Note = note;
			}, "What the group is for, shown under its name in the Hierarchy (at most 200 characters)");
		group.Property("icon", [](const ScriptGroup& g) { return Detail::ResolveGroup(g).second->Icon; },
			[](const ScriptGroup& g, const std::string& icon) { Detail::ResolveGroup(g).second->Icon = Detail::RequireGroupIcon(icon); },
			"The icon it shows: folder, mountain, anchor, rocket, lightbulb, layout, music, camera, box, user, users, flag, star, swords, trees or house");
		group.Property("color", [](const ScriptGroup& g) { return Detail::ResolveGroup(g).second->Color; },
			[](const ScriptGroup& g, const glm::vec3& color) { Detail::ResolveGroup(g).second->Color = glm::clamp(color, glm::vec3(0.0f), glm::vec3(1.0f)); },
			"Its icon's color, red, green and blue from 0 to 1");
		group.Property("hidden_in_editor", [](const ScriptGroup& g) { return Detail::ResolveGroup(g).second->HiddenInEditor; },
			[](const ScriptGroup& g, bool hidden) { Detail::ResolveGroup(g).second->HiddenInEditor = hidden; },
			"The editor's eye: its viewport doesn't draw the group's entities. The game always shows them");
		group.Property("locked_in_editor", [](const ScriptGroup& g) { return Detail::ResolveGroup(g).second->LockedInEditor; },
			[](const ScriptGroup& g, bool locked) { Detail::ResolveGroup(g).second->LockedInEditor = locked; },
			"The editor's lock: clicking in its viewport doesn't select the group's entities. The game is unaffected");
		group.Method("entities", [](const ScriptGroup& g) { return Detail::GroupEntities(g, false); },
			"The top-level entities in the group, in Hierarchy order");
		group.Method("all_entities", [](const ScriptGroup& g) { return Detail::GroupEntities(g, true); },
			"The top-level entities in the group and everything under them, parents before their children");
		group.Method("has_entity", [](const ScriptGroup& g, const ScriptEntity& e)
			{
				auto [scene, sceneGroup] = Detail::ResolveGroup(g);
				Entity resolved = e.Resolve();
				return resolved.GetScene() == scene && scene->GetEntityGroup(resolved) == sceneGroup->ID;
			}, "True when the entity, or its top-level ancestor, is in the group", Arg("entity"));
		group.Method("add_entity", [](const ScriptGroup& g, const ScriptEntity& e)
			{
				Detail::ResolveGroup(g);
				Entity resolved = e.Resolve();
				const bool already = resolved.GetScene()->GetEntityGroup(resolved) == g.ID && !resolved.GetParent();
				Detail::SetEntityGroup(e, g);
				return !already;
			}, "Moves a top-level entity into the group from any other, and returns false when it was already in it", Arg("entity"));
		group.Method("remove_entity", [](const ScriptGroup& g, const ScriptEntity& e)
			{
				auto [scene, sceneGroup] = Detail::ResolveGroup(g);
				Entity resolved = e.Resolve();
				if (resolved.GetScene() != scene || resolved.GetParent() || resolved.GetComponent<TagComponent>().Group != sceneGroup->ID)
					return false;
				scene->SetEntityGroup(resolved, 0);
				return true;
			}, "Takes a top-level entity out of the group, into none; false when it wasn't in it", Arg("entity"));
		group.Method("delete", [](const ScriptGroup& g)
			{
				auto [scene, sceneGroup] = Detail::ResolveGroup(g);
				scene->DeleteGroup(sceneGroup->ID);
			}, "Removes the group; its entities stay where they are, in no group");

		auto tween = api.template Class<ScriptTween>("Tween",
			"A property moving smoothly over time (what tween and tween_by return); 'tween finished' is sent when it reaches its end");
		tween.ReadOnly("id", [](const ScriptTween& t) { return t.ID; }, "The ID sent with 'tween finished'");
		tween.ReadOnly("entity", [](const ScriptTween& t) { return t.Target; }, "");
		tween.ReadOnly("property", [](const ScriptTween& t) { return t.Property; }, "");
		tween.ReadOnly("running", [](const ScriptTween& t) { SceneTweens* tweens = Detail::FindTweens(t); return tweens && tweens->IsRunning(t.ID); },
			"True until it ends (paused or waiting for its delay counts as running)");
		tween.ReadOnly("finished", [](const ScriptTween& t) { SceneTweens* tweens = Detail::FindTweens(t); return tweens && tweens->HasFinished(t.ID); },
			"True once it reached its end; false when it was stopped or replaced");
		tween.ReadOnly("progress", [](const ScriptTween& t) { SceneTweens* tweens = Detail::FindTweens(t); return tweens ? tweens->GetProgress(t.ID) : 0.0; },
			"From 0 to 1 over every repeat (the current one when repeating forever)");
		tween.Property("repeat", [](const ScriptTween& t) { SceneTweens* tweens = Detail::FindTweens(t); return tweens ? tweens->GetRepeat(t.ID) : int64_t(0); },
			[](const ScriptTween& t, int64_t repeat)
			{
				if (repeat < -1 || repeat > SceneTweens::c_MaxRepeat)
					throw ScriptValueError("A tween's repeat is a whole number from -1 (forever) to 1,000,000");
				if (SceneTweens* tweens = Detail::FindTweens(t))
					tweens->SetRepeat(t.ID, repeat);
			}, "How many more times it runs after the first: 0, a count, or -1 for forever");
		tween.Property("yoyo", [](const ScriptTween& t) { SceneTweens* tweens = Detail::FindTweens(t); return tweens && tweens->GetYoyo(t.ID); },
			[](const ScriptTween& t, bool yoyo) { if (SceneTweens* tweens = Detail::FindTweens(t)) tweens->SetYoyo(t.ID, yoyo); },
			"Every other run goes back the way it came (needs repeat)");
		tween.Property("while_paused", [](const ScriptTween& t) { SceneTweens* tweens = Detail::FindTweens(t); return tweens && tweens->GetWhilePaused(t.ID); },
			[](const ScriptTween& t, bool whilePaused) { if (SceneTweens* tweens = Detail::FindTweens(t)) tweens->SetWhilePaused(t.ID, whilePaused); },
			"Keeps moving while the game is paused (set_paused), for pause menus");
		tween.Method("stop", [](const ScriptTween& t) { SceneTweens* tweens = Detail::FindTweens(t); return tweens && tweens->Stop(t.ID); },
			"Stops it where it is, sending no 'tween finished'; false when it had already ended");
		tween.Method("pause", [](const ScriptTween& t) { SceneTweens* tweens = Detail::FindTweens(t); return tweens && tweens->Pause(t.ID); }, "");
		tween.Method("resume", [](const ScriptTween& t) { SceneTweens* tweens = Detail::FindTweens(t); return tweens && tweens->Resume(t.ID); }, "");
		tween.Method("complete", [](const ScriptTween& t)
			{
				Scene* scene = Scene::GetSceneByID(t.SceneID);
				return scene && scene->GetTweens() && scene->GetTweens()->Complete(*scene, t.ID);
			}, "Jumps to the end, repeats included (the current run when repeating forever); 'tween finished' follows next frame");

		api.Function("tween", [](const ScriptEntity& target, const std::string& property, const ScriptValue& to, double seconds, const std::string& ease, double delay)
			{ return Detail::StartTween(target, property, to, seconds, ease, delay, false); },
			"Moves a property smoothly from where it is to 'to' over 'seconds': an entity's position, local_position, rotation or scale, "
			"or a component's number or vector property as \"Component.property\" (\"UIImage.color\", \"AudioSource.volume\"). "
			"A new tween of the same property replaces the running one",
			Arg("entity"), Arg("property"), Arg("to"), Arg("seconds"), Arg("ease", std::string("in out")), Arg("delay", 0.0));
		api.Function("tween_by", [](const ScriptEntity& target, const std::string& property, const ScriptValue& amount, double seconds, const std::string& ease, double delay)
			{ return Detail::StartTween(target, property, amount, seconds, ease, delay, true); },
			"Like tween, but adds 'amount' to the property; a rotation turns by the full amount, more than one turn too",
			Arg("entity"), Arg("property"), Arg("amount"), Arg("seconds"), Arg("ease", std::string("in out")), Arg("delay", 0.0));
		api.Function("stop_tweens", [](const ScriptEntity& target, const std::string& property)
			{
				Entity resolved = target.Resolve();
				SceneTweens* tweens = resolved.GetScene()->GetTweens();
				return static_cast<int64_t>(tweens ? tweens->StopAll(target.ID, property) : 0);
			}, "Stops an entity's tweens, or only those of one property, sending no 'tween finished'; returns how many it stopped",
			Arg("entity"), Arg("property", std::string()));
		// Defined after Entity, so their return type has its script name.
		api.Function("ui_focused", []() { return EntityOrNone(RequireContextScene().GetUIFocused()); },
			"The UI entity with keyboard and gamepad focus, or None");
		api.Function("ui_hovered", []() { return EntityOrNone(RequireContextScene().GetUIHovered()); },
			"The UI entity under the pointer that the pointer can use, or None");
		api.Function("find_entity", [](const std::string& name) { return EntityOrNone(RequireContextScene().FindEntityByName(name)); }, "", Arg("name"));
		api.Function("shake_camera", [](double strength, double seconds) { Detail::ShakeCamera(strength, seconds); },
			"Shakes the game camera's view, fading out over 'seconds' (at most 10): strength 1 moves it up to 0.15 m and turns it up to 1.5 degrees "
			"(at most 10). Only the picture moves, not the camera's Transform; a stronger shake replaces a weaker one, and a paused game holds it",
			Arg("strength", 0.3), Arg("seconds", 0.4));
		api.Function("show_subtitle", [](const std::string& words, float seconds, const std::string& speaker)
			{
				if (words.empty())
					throw ScriptValueError("show_subtitle needs words to show");
				if (!std::isfinite(seconds) || seconds <= 0.0f || seconds > Scene::c_MaxSubtitleSeconds)
					throw ScriptValueError("show_subtitle's seconds are more than 0 and at most 600");
				RequireContextScene().ShowSubtitle(words, seconds, speaker);
			}, "Shows a subtitle line at the bottom of the game's view for 'seconds' of game time, with 'speaker' in bold before it "
			"when given. Up to 3 show at once, the newest at the bottom. Players choose whether they show and how big (subtitles_on, "
			"subtitle_scale, subtitle_background); brackets show as written", Arg("text"), Arg("seconds", 3.0f), Arg("speaker", std::string()));
		api.Function("clear_subtitles", []() { RequireContextScene().ClearSubtitles(); }, "Takes every subtitle line off the screen");
		api.Function("find_tagged", [](const std::string& tag)
			{
				std::vector<ScriptEntity> result;
				for (Entity tagged : EntityTags::FindTagged(RequireContextScene(), tag))
					result.emplace_back(tagged);
				return result;
			}, "Every entity of the scene with the tag, parents before their children; an empty list when there are none", Arg("tag"));
		api.Function("group", [](const std::string& name) -> std::optional<ScriptGroup>
			{
				Scene& scene = RequireContextScene();
				const SceneGroup* sceneGroup = scene.FindGroup(name);
				return sceneGroup ? std::optional<ScriptGroup>(Detail::MakeScriptGroup(scene, *sceneGroup)) : std::nullopt;
			}, "The Hierarchy group with this name (any letter case), or None", Arg("name"));
		api.Function("groups", []()
			{
				Scene& scene = RequireContextScene();
				std::vector<ScriptGroup> result;
				for (const SceneGroup& sceneGroup : scene.GetGroups())
					result.push_back(Detail::MakeScriptGroup(scene, sceneGroup));
				return result;
			}, "Every Hierarchy group of the scene, in the order the Hierarchy shows them");
		api.Function("create_group", [](const std::string& name, const std::string& icon)
			{
				Scene& scene = RequireContextScene();
				const std::string checkedIcon = Detail::RequireGroupIcon(icon);
				try
				{
					SceneGroup& sceneGroup = scene.CreateGroup(name);
					sceneGroup.Icon = checkedIcon;
					return Detail::MakeScriptGroup(scene, sceneGroup);
				}
				catch (const std::invalid_argument& error)
				{
					throw ScriptValueError(error.what());
				}
			}, "Adds a Hierarchy group at the end of the list. The name is trimmed, 1 to 64 characters, and not used by another group "
				"in any letter case; a scene has at most 256 groups", Arg("name"), Arg("icon", std::string("folder")));
		api.Function("get_entity", [](uint64_t id) { return EntityOrNone(RequireContextScene().TryGetEntityByUUID(UUID(id))); }, "", Arg("id"));
		api.Function("get_entities", [](const std::optional<ComponentName>& component)
			{
				Scene& scene = RequireContextScene();
				std::vector<ScriptEntity> result;
				const ComponentInfo* info = component ? &FindComponentInfo(component->Name) : nullptr;
				for (Entity candidate : scene.GetAllEntities())
				{
					if (scene.IsPendingDestroy(candidate))
						continue;
					if (!info || info->Has(candidate))
						result.emplace_back(candidate);
				}
				return result;
			}, "All entities (optionally only those with a component), in hierarchy order", Arg("component", std::optional<ComponentName>()));
		api.Function("instantiate", [](const std::string& prefab, const std::optional<glm::vec3>& position, const std::optional<ScriptEntity>& parent)
			{
				Scene& scene = RequireContextScene();
				Entity root = SceneSerializer::InstantiatePrefab(scene, prefab, Detail::ResolveOptional(parent));
				if (!root)
					throw ScriptValueError("Prefab '" + prefab + "' could not be instantiated");
				if (position)
					root.GetComponent<TransformComponent>().Translation = *position;
				return ScriptEntity(root);
			}, "Spawns a .bprefab and returns its root entity",
			Arg("prefab"), Arg("position", std::optional<glm::vec3>()), Arg("parent", std::optional<ScriptEntity>()));
		api.Function("play_effect", [](const std::string& path, const glm::vec3& position)
			{
				std::string error;
				Entity played = EffectSystem::PlayAt(RequireContextScene(), path, position, {}, error);
				if (!played)
					throw ScriptValueError(error);
				return ScriptEntity(played);
			}, "Plays a .beffect once at a place, on an entity of its own that removes itself when the effect finishes; returns that entity",
			Arg("path"), Arg("position"));
		api.Function("play_effect_on", [](const ScriptEntity& target, const std::string& path)
			{
				Entity parent = target.Resolve();
				std::string error;
				Entity played = EffectSystem::PlayAt(*parent.GetScene(), path, glm::vec3(0.0f), parent, error);
				if (!played)
					throw ScriptValueError(error);
				return ScriptEntity(played);
			}, "Plays a .beffect once on an entity, following it (a torch's fire, a spell on a hand), on an entity of its own under it "
			"that removes itself when the effect finishes; returns that entity",
			Arg("entity"), Arg("path"));
		api.Function("primary_camera", []() { return EntityOrNone(RequireContextScene().GetPrimaryCameraEntity()); }, "");
		api.Function("screen_to_world_ray", [](const glm::vec2& screenPosition) -> std::optional<std::pair<glm::vec3, glm::vec3>>
			{
				Scene& scene = RequireContextScene();
				const glm::vec2 viewport = Detail::ScriptViewportSize(scene);
				RenderCamera view;
				if (!scene.GetPrimaryCamera(viewport.x / std::max(viewport.y, 1.0f), view))
					return std::nullopt;
				glm::vec3 origin(0.0f), direction(0.0f);
				Math::ScreenPointToRay(screenPosition, viewport, glm::inverse(view.Projection * view.View), origin, direction);
				return std::make_pair(origin, direction);
			}, "Returns (origin, direction) of a ray through a viewport pixel, or None without a camera", Arg("screen_position"));
		api.Function("world_to_screen", [](const glm::vec3& worldPosition) -> std::optional<glm::vec2>
			{
				Scene& scene = RequireContextScene();
				const glm::vec2 viewport = Detail::ScriptViewportSize(scene);
				RenderCamera view;
				glm::vec2 result(0.0f);
				if (!scene.GetPrimaryCamera(viewport.x / std::max(viewport.y, 1.0f), view)
					|| !Math::WorldToScreenPoint(worldPosition, view.Projection * view.View, viewport, result))
					return std::nullopt;
				return result;
			}, "", Arg("world_position"));
		api.Function("scene_name", []() { return RequireContextScene().GetName(); }, "");
		api.Function("is_playing", []() { Scene* scene = GetContextScene(); return scene && scene->IsRunning(); }, "");
		api.Function("load_scene", [](const std::string& path) { return RequestLoadScene(path); }, "Switches to another scene at the end of the frame", Arg("path"));
		api.Function("free_unused_assets", []() { Scene::RequestFreeUnusedAssets(); },
			"Frees the models, materials, textures and skies nothing uses any more, at the end of the next frame (by when a model "
			"just replaced has been let go); load_scene does this itself. For a game that changes models within a scene. "
			"What's still shown, or kept in a variable, stays");
		api.Function("save_screenshot", [](const std::string& path, int maxWidth) { return SaveScreenshot(path, maxWidth); },
			"Saves what the player sees as a PNG (or JPEG for .jpg) and returns its full path; \"\" names it Screenshots/<scene>-<date>-<time>.png and relative paths are inside user_folder()",
			Arg("path", std::string()), Arg("max_width", 1920));
		api.Function("log_folder", []() { return GetLogFolder().string(); },
			"user_folder()/Logs, where a game playing in its own window writes Game.log, and Game.previous.log from its last run (playing inside the editor logs to the editor's Console instead)");
		api.Function("user_folder", []() { return GetUserFolder().string(); },
			"The game's own writable folder for saves, screenshots and reports");

		// --- Saved data ---------------------------------------------------------
		api.Function("save_data", [](const std::string& name, const ScriptValue& value) { return SaveData(name, value); },
			"Saves a value (nothing, true/false, numbers, text, vectors, lists and maps) as user_folder()/Saves/<name>.json; false when it can't be written",
			Arg("name"), Arg("value"));
		api.Function("load_data", [](const std::string& name, const ScriptValue& fallback) { return LoadData(name, fallback); },
			"The value saved under the name, or default when there is none (a damaged save is kept as <name>.damaged.json)",
			Arg("name"), Arg("default", ScriptValue()));
		api.Function("load_json", [](const std::string& path) { return LoadDataJson(path); },
			"Reads a JSON data file from the Assets folder (\"Data/items.json\"): objects become maps (dicts in Python), arrays lists. "
			"Read-only game data that ships with the game, unlike save_data; read again only when the file changes",
			Arg("path"));
		api.Function("load_text", [](const std::string& path) { return LoadDataText(path); },
			"Reads a text file from the Assets folder (\"Data/intro.txt\"), read again only when it changes", Arg("path"));
		api.Function("has_data", [](const std::string& name) { return HasData(name); }, "True when a value is saved under the name", Arg("name"));
		api.Function("delete_data", [](const std::string& name) { return DeleteData(name); },
			"Deletes the value saved under the name; false when there was none", Arg("name"));
		api.Function("real_time", []() { return GetRealTime(); },
			"Real-world seconds since January 1, 1970 (UTC); keeps counting while the game is closed, unlike time()");
		api.Function("set_paused", [](bool paused) { RequireContextScene().SetGamePaused(paused); },
			"Pauses or resumes the game: physics, time() and scripts stop, except scripts marked Run While Paused; the UI still answers. A new scene starts unpaused",
			Arg("paused", true));
		api.Function("is_paused", []() { return RequireContextScene().IsGamePaused(); }, "True while the game is paused (set_paused)");
		api.Function("step_paused", [](int frames)
			{
				if (frames < 1 || frames > 10000)
					throw ScriptValueError("step_paused takes 1 to 10000 frames, not " + std::to_string(frames));
				Scene& scene = RequireContextScene();
				if (!scene.IsGamePaused())
					throw ScriptValueError("step_paused works while the game is paused (set_paused)");
				scene.StepGame(static_cast<uint32_t>(frames));
			}, "While the game is paused, runs that many frames of one physics step each, starting next frame: physics, animation, scripts and time() move, then it stays paused",
			Arg("frames", 1));
		api.Function("set_ui_theme", [](const std::string& theme, float fade)
			{
				if (!std::isfinite(fade) || fade < 0.0f || fade > 60.0f)
					throw ScriptValueError("set_ui_theme's fade is 0 to 60 seconds");
				if (!theme.empty() && (!AssetManager::Exists(theme) || AssetManager::GetAssetType(theme) != AssetType::Theme))
					throw ScriptValueError("No UI theme '" + theme + "': give a .btheme asset's path, a built-in theme (\"Builtin/MageCap.btheme\", \"Builtin/Light.btheme\", \"Builtin/Dark.btheme\" or \"Builtin/HighContrast.btheme\"), or \"\" for the built-in MageCap theme");
				Scene::SetGameUITheme(theme, fade);
			}, "Switches the game's UI theme, which every canvas without a theme of its own is drawn with, over 'fade' seconds of real time "
			"(0 switches at once). It lasts across scenes until play stops; play starts with the project's (Project Settings > Game UI)",
			Arg("theme"), Arg("fade", 0.0f));
		api.Function("ui_theme", []() { return Scene::GetGameUITheme(); },
			"The game's UI theme: what set_ui_theme last set, or the project's; \"\" is the built-in MageCap theme");
		// --- Accessibility: the player's choices, saved for them as they change --------
		const auto changeAccessibility = [](const auto& change)
		{
			AccessibilitySettings settings = Accessibility::Get();
			change(settings);
			Accessibility::Set(settings);
		};
		const auto checkScale = [](const char* name, float scale, float low, float high)
		{
			if (!std::isfinite(scale) || scale < low || scale > high)
				throw ScriptValueError(std::string(name) + " takes " + std::format("{:g}", low) + " to " + std::format("{:g}", high) + " (1 is normal size)");
		};
		api.Function("text_scale", []() { return Accessibility::Get().TextScale; },
			"How big the player wants game UI text, 0.5 to 3 (1 is normal size); layouts grow with it");
		api.Function("set_text_scale", [changeAccessibility, checkScale](float scale)
			{
				checkScale("set_text_scale", scale, AccessibilitySettings::c_MinTextScale, AccessibilitySettings::c_MaxTextScale);
				changeAccessibility([scale](AccessibilitySettings& a) { a.TextScale = scale; });
			}, "Sets how big game UI text is, 0.5 to 3 (1 is normal size), and saves it for the player", Arg("scale"));
		api.Function("color_blind_mode", []() { return std::string(ColorBlindModeToString(Accessibility::Get().ColorBlind)); },
			"The color-blind filter the screen is drawn with: \"none\", \"protanopia\" (red-weak), \"deuteranopia\" (green-weak) or "
			"\"tritanopia\" (blue-weak)");
		api.Function("color_blind_strength", []() { return Accessibility::Get().ColorBlindStrength; },
			"How strongly the color-blind filter corrects colors, 0 to 1");
		api.Function("set_color_blind_mode", [changeAccessibility](const std::string& mode, float strength)
			{
				const std::optional<ColorBlindMode> parsed = ColorBlindModeFromString(mode);
				if (!parsed)
					throw ScriptValueError("Unknown color-blind mode '" + mode + "'. Modes: none, protanopia, deuteranopia, tritanopia");
				if (!std::isfinite(strength) || strength < 0.0f || strength > 1.0f)
					throw ScriptValueError("set_color_blind_mode's strength is 0 to 1");
				changeAccessibility([&](AccessibilitySettings& a) { a.ColorBlind = *parsed; a.ColorBlindStrength = strength; });
			}, "Draws the screen with a filter that shifts colors so a player with that kind of color blindness can tell them apart, "
			"'strength' 0 to 1, and saves it for the player; \"none\" turns it off", Arg("mode"), Arg("strength", 1.0f));
		api.Function("reduce_motion", []() { return Accessibility::Get().ReduceMotion; },
			"Whether the player asked for less motion: the engine then skips UI and theme fades, stills rich text's moving letters "
			"and calms camera shake; read it to calm your own effects too");
		api.Function("set_reduce_motion", [changeAccessibility](bool on)
			{
				changeAccessibility([on](AccessibilitySettings& a) { a.ReduceMotion = on; });
			}, "Turns reduce motion on or off, and saves it for the player", Arg("on"));
		api.Function("high_contrast", []() { return Accessibility::Get().HighContrast; },
			"Whether UI that uses the game's theme is drawn with the High Contrast theme");
		api.Function("set_high_contrast", [changeAccessibility](bool on)
			{
				changeAccessibility([on](AccessibilitySettings& a) { a.HighContrast = on; });
			}, "Turns the High Contrast theme on or off for UI that uses the game's theme, and saves it for the player", Arg("on"));
		api.Function("subtitles_on", []() { return Accessibility::Get().Subtitles; }, "Whether subtitles show");
		api.Function("set_subtitles_on", [changeAccessibility](bool on)
			{
				changeAccessibility([on](AccessibilitySettings& a) { a.Subtitles = on; });
			}, "Shows or hides subtitles, and saves it for the player", Arg("on"));
		api.Function("subtitle_scale", []() { return Accessibility::Get().SubtitleScale; },
			"How big subtitles are, 0.5 to 3 (1 is normal size)");
		api.Function("set_subtitle_scale", [changeAccessibility, checkScale](float scale)
			{
				checkScale("set_subtitle_scale", scale, AccessibilitySettings::c_MinSubtitleScale, AccessibilitySettings::c_MaxSubtitleScale);
				changeAccessibility([scale](AccessibilitySettings& a) { a.SubtitleScale = scale; });
			}, "Sets how big subtitles are, 0.5 to 3 (1 is normal size), and saves it for the player", Arg("scale"));
		api.Function("subtitle_background", []() { return Accessibility::Get().SubtitleBackground; },
			"How solid the box behind subtitles is, 0 (none) to 1");
		api.Function("set_subtitle_background", [changeAccessibility](float opacity)
			{
				if (!std::isfinite(opacity) || opacity < 0.0f || opacity > 1.0f)
					throw ScriptValueError("set_subtitle_background takes 0 (no box) to 1 (solid)");
				changeAccessibility([opacity](AccessibilitySettings& a) { a.SubtitleBackground = opacity; });
			}, "Sets how solid the box behind subtitles is, 0 (none) to 1, and saves it for the player", Arg("opacity"));
		api.Function("reset_accessibility", []()
			{
				const Ref<Project> project = Project::GetActive();
				Accessibility::Set(project ? project->GetConfig().AccessibilityDefaults : AccessibilitySettings {});
			}, "Puts every accessibility setting back to the project's defaults (Project Settings > Accessibility), and saves that for the player");

		api.Function("set_time_scale", [](float scale)
			{
				if (!(scale >= Scene::c_MinTimeScale && scale <= Scene::c_MaxTimeScale))
					throw ScriptValueError("set_time_scale takes 0.05 to 32 (1 is normal speed); use set_paused to stop the game");
				RequireContextScene().SetTimeScale(scale);
			}, "Sets the game's speed: 2 runs twice as fast, 0.5 at half speed. Physics, animation, navigation, effects, tweens, delta_time() and time() follow it; the UI, sound and real_time() don't. 1 when play starts",
			Arg("scale"));
		api.Function("time_scale", []() { return RequireContextScene().GetTimeScale(); }, "The game's speed (set_time_scale); 1 is normal");
		api.Function("quit", [](int exitCode) { RequestQuit(exitCode); }, "Quits the game (stops play mode in the editor)", Arg("exit_code", 0));
		api.Function("is_fullscreen", []() { return IsFullscreen(); },
			"Whether the game fills the screen. Alt+Enter and F11 switch it too. Always false while playing in the editor's viewport");
		api.Function("set_fullscreen", [](bool fullscreen) { return RequestFullscreen(fullscreen); },
			"Fills the screen (on the monitor the window is on) or goes back to a window. Returns false where that can't happen: "
			"playing in the editor's viewport, or with no window", Arg("fullscreen"));
		api.Function("is_hdr_supported", []() { return IsHDRSupported(); },
			"Whether this screen can show HDR right now: an HDR monitor or TV, with HDR turned on in Windows (Settings > System > Display)");
		api.Function("is_hdr", []() { return IsHDR(); },
			"Whether the game is being shown in HDR now");
		api.Function("set_hdr", [](bool on) { return RequestHDR(on); },
			"Turns HDR on or off, from the next frame. Returns false where that can't happen: a screen without HDR (for on), "
			"playing in the editor (which follows Project Settings), or with no window", Arg("on"));
		api.Function("get_hdr_peak_brightness", []() { return GetHDRPeakBrightness(); },
			"With HDR on, how bright the brightest highlights get, in nits");
		api.Function("set_hdr_peak_brightness", [](float nits)
			{
				if (!std::isfinite(nits))
					throw ScriptValueError("The peak brightness needs an ordinary number of nits, from 400 to 10000");
				return RequestHDRBrightness(nits, GetHDRUIBrightness());
			}, "Sets how bright the brightest highlights get with HDR on, in nits, to match the screen (kept from 400 to 10000; "
			"the UI brightness comes down with it if it was higher). Returns false while playing in the editor", Arg("nits"));
		api.Function("get_hdr_ui_brightness", []() { return GetHDRUIBrightness(); },
			"With HDR on, how bright white is in the UI, sprites and text, in nits");
		api.Function("set_hdr_ui_brightness", [](float nits)
			{
				if (!std::isfinite(nits))
					throw ScriptValueError("The UI brightness needs an ordinary number of nits, from 80 to 500");
				return RequestHDRBrightness(GetHDRPeakBrightness(), nits);
			}, "Sets how bright white is in the UI, sprites and text with HDR on, in nits (kept from 80 to 500, and never above "
			"the peak brightness); the scene's midtones follow it. Returns false while playing in the editor", Arg("nits"));
		api.Function("started_from_editor", []() { return IsStartedFromEditor(); },
			"True while the game plays in the editor (its viewport, or a game window it started); false in an exported game");

		// --- Audio ------------------------------------------------------------
		api.Function("play_sound", [](const std::string& path, float volume, const std::string& bus)
			{
				Detail::RequireBus(bus);
				return AudioEngine::PlayOneShot(path, volume, bus);
			}, "Plays a one-shot 2D sound", Arg("path"), Arg("volume", 1.0f), Arg("bus", std::string("Effects")));
		api.Function("set_master_volume", [](float volume) { AudioEngine::SetMasterVolume(volume); }, "", Arg("volume"));
		api.Function("get_master_volume", []() { return AudioEngine::GetMasterVolume(); }, "");
		api.Function("bus_names", []() { return AudioEngine::GetBusNames(); },
			"The audio buses: Master, Music, Effects and the ones the project adds in Project Settings");
		api.Function("set_bus_volume", [](const std::string& bus, float volume)
			{
				Detail::RequireBus(bus);
				AudioEngine::SetBusVolume(bus, volume);
			}, "Sets a bus's volume (1 = normal, 0 = silent)", Arg("bus"), Arg("volume"));
		api.Function("get_bus_volume", [](const std::string& bus)
			{
				Detail::RequireBus(bus);
				return AudioEngine::GetBusVolume(bus);
			}, "", Arg("bus"));
		api.Function("set_bus_muted", [](const std::string& bus, bool muted)
			{
				Detail::RequireBus(bus);
				AudioEngine::SetBusMuted(bus, muted);
			}, "Mutes or unmutes a bus; its volume is kept", Arg("bus"), Arg("muted", true));
		api.Function("is_bus_muted", [](const std::string& bus)
			{
				Detail::RequireBus(bus);
				return AudioEngine::IsBusMuted(bus);
			}, "", Arg("bus"));
		api.Function("bus_effects", [](const std::string& bus)
			{
				Detail::RequireBus(bus);
				std::vector<std::string> names;
				for (const AudioEffectConfig& effect : AudioEngine::GetMixer().Find(bus)->Effects)
					names.push_back(AudioEffects::GetName(effect.Type));
				return names;
			}, "The effects a bus's sound runs through, in order: low_pass, high_pass, reverb, delay, compressor, limiter", Arg("bus"));
		api.Function("add_bus_effect", [](const std::string& bus, const std::string& effect)
			{
				Detail::RequireBus(bus);
				const AudioEffectType type = Detail::RequireEffectName(effect);
				const std::optional<size_t> index = AudioEngine::AddBusEffect(bus, type);
				if (!index)
					throw ScriptValueError("The '" + bus + "' bus has " + std::to_string(AudioMixerConfig::MaxEffects) + " effects, the most a bus can have");
				return ScriptPosition { static_cast<int>(*index) };
			}, "Adds an effect (low_pass, high_pass, reverb, delay, compressor or limiter) at the end of a bus's chain, with its "
			"default settings; returns its number in the chain (the first is {first})", Arg("bus"), Arg("effect"));
		api.Function("remove_bus_effect", [](const std::string& bus, ScriptPosition index)
			{
				Detail::RequireBusEffect(bus, index.Value);
				AudioEngine::RemoveBusEffect(bus, static_cast<size_t>(index.Value));
			}, "Removes the effect at that number in a bus's chain (the first is {first}); the ones after it move up", Arg("bus"), Arg("index"));
		api.Function("set_bus_effect", [](const std::string& bus, ScriptPosition index, const std::string& setting, float value)
			{
				const AudioEffectSetting& range = Detail::RequireEffectSetting(Detail::RequireBusEffect(bus, index.Value), setting);
				if (!std::isfinite(value))
					throw ScriptValueError("A " + std::string(range.Name) + " needs an ordinary number");
				AudioEngine::SetBusEffectValue(bus, static_cast<size_t>(index.Value), setting, value);
			}, "Changes one setting of a bus's effect (kept in its range), as the sound plays: a low_pass's cutoff and resonance; "
			"a reverb's room_size, damping, width, wet and dry; a delay's time, feedback, wet and dry; a compressor's threshold, ratio, "
			"attack, release and makeup; a limiter's ceiling and release", Arg("bus"), Arg("index"), Arg("setting"), Arg("value"));
		api.Function("get_bus_effect", [](const std::string& bus, ScriptPosition index, const std::string& setting)
			{
				const AudioEffectConfig& effect = Detail::RequireBusEffect(bus, index.Value);
				Detail::RequireEffectSetting(effect, setting);
				return effect.Get(setting);
			}, "One setting of a bus's effect", Arg("bus"), Arg("index"), Arg("setting"));
		api.Function("set_bus_effect_enabled", [](const std::string& bus, ScriptPosition index, bool enabled)
			{
				Detail::RequireBusEffect(bus, index.Value);
				AudioEngine::SetBusEffectEnabled(bus, static_cast<size_t>(index.Value), enabled);
			}, "Turns a bus's effect on or off, keeping it and its settings in the chain", Arg("bus"), Arg("index"), Arg("enabled", true));
		api.Function("is_bus_effect_enabled", [](const std::string& bus, ScriptPosition index)
			{
				return Detail::RequireBusEffect(bus, index.Value).Enabled;
			}, "", Arg("bus"), Arg("index"));
	}

}
