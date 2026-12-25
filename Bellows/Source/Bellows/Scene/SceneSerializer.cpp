#include "bwpch.h"
#include "Bellows/Scene/SceneSerializer.h"

#include "Bellows/Asset/AssetDatabase.h"
#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/ShaderParameterFiles.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Navigation/SceneNavigation.h"
#include "Bellows/Scene/EntityTags.h"
#include "Bellows/Scene/BeamSystem.h"
#include "Bellows/Scene/SceneLightProbes.h"
#include "Bellows/Scene/EffectShapeSystem.h"
#include "Bellows/Scene/EffectSystem.h"
#include "Bellows/Scene/ParticleSystem.h"
#include "Bellows/Scene/PrefabInstances.h"
#include "Bellows/Scene/SpriteSystem.h"
#include "Bellows/Scene/TileMapSystem.h"
#include "Bellows/Scene/PathSpawner.h"
#include "Bellows/Scene/PathSystem.h"
#include "Bellows/Scene/TrailSystem.h"

namespace Bellows {

	namespace {

		// Curves are lists of [time, value] keys and gradients lists of [time, r, g, b, a]; a malformed
		// key is skipped, and the component's Clamp holds the rest to their ranges.
		void ReadCurve(const Json& json, const char* key, std::vector<ParticleCurveKey>& out)
		{
			const auto it = json.find(key);
			if (it == json.end() || !it->is_array())
				return;
			for (const Json& item : *it)
			{
				if (out.size() < ParticleEmitterComponent::MaxCurveKeys && item.is_array() && item.size() == 2 && item[0].is_number() && item[1].is_number())
					out.push_back({ item[0].get<float>(), item[1].get<float>() });
			}
		}

		void ReadGradient(const Json& json, const char* key, std::vector<ParticleColorKey>& out)
		{
			const auto it = json.find(key);
			if (it == json.end() || !it->is_array())
				return;
			for (const Json& item : *it)
			{
				if (out.size() >= ParticleEmitterComponent::MaxCurveKeys || !item.is_array() || item.size() != 5)
					continue;
				if (std::all_of(item.begin(), item.end(), [](const Json& value) { return value.is_number(); }))
					out.push_back({ item[0].get<float>(), glm::vec4(item[1].get<float>(), item[2].get<float>(), item[3].get<float>(), item[4].get<float>()) });
			}
		}

		// Written only when there are keys, so files without curves stay as they were.
		void WriteCurve(Json& json, const char* key, const std::vector<ParticleCurveKey>& keys)
		{
			if (keys.empty())
				return;
			Json& curve = json[key] = Json::array();
			for (const ParticleCurveKey& item : keys)
				curve.push_back(Json::array({ item.Time, item.Value }));
		}

		void WriteGradient(Json& json, const char* key, const std::vector<ParticleColorKey>& keys)
		{
			if (keys.empty())
				return;
			Json& gradient = json[key] = Json::array();
			for (const ParticleColorKey& item : keys)
				gradient.push_back(Json::array({ item.Time, item.Color.r, item.Color.g, item.Color.b, item.Color.a }));
		}

		Json SerializeScriptField(const ScriptFieldValue& value)
		{
			Json json;
			json["Type"] = ScriptFieldTypeToString(GetScriptFieldType(value));
			std::visit([&json](const auto& v)
			{
				if constexpr (std::is_same_v<std::decay_t<decltype(v)>, ScriptFieldEntity>)
					json["Value"] = static_cast<uint64_t>(v.ID);
				else
					json["Value"] = v;
			}, value);
			return json;
		}

		bool DeserializeScriptField(const Json& json, ScriptFieldValue& outValue)
		{
			if (!json.is_object() || !json.contains("Type") || !json.contains("Value") || !json["Type"].is_string())
				return false;
			const std::string& type = json["Type"].get_ref<const std::string&>();
			const Json& value = json["Value"];
			try
			{
				if (type == "bool") outValue = value.get<bool>();
				else if (type == "int") outValue = value.get<int64_t>();
				else if (type == "float") outValue = value.get<double>();
				else if (type == "str") outValue = value.get<std::string>();
				else if (type == "Vec2") outValue = value.get<glm::vec2>();
				else if (type == "Vec3") outValue = value.get<glm::vec3>();
				else if (type == "Vec4") outValue = value.get<glm::vec4>();
				else if (type == "Entity") outValue = ScriptFieldEntity { UUID(value.get<uint64_t>()) };
				else return false;
			}
			catch (const Json::exception&)
			{
				return false;
			}
			return true;
		}

		// Finds the dotted path of keys from 'root' down to 'target', an object or array inside it.
		bool FindJsonPath(const Json& root, const Json* target, std::string& path, int depth = 0)
		{
			if (&root == target)
				return true;
			if (depth >= 16 || !root.is_structured())
				return false;
			for (auto it = root.begin(); it != root.end(); ++it)
			{
				std::string step = root.is_object() ? it.key() : "[" + std::to_string(std::distance(root.begin(), it)) + "]";
				std::string inner;
				if (FindJsonPath(*it, target, inner, depth + 1))
				{
					path = inner.empty() ? step : (inner.front() == '[' ? step + inner : step + "." + inner);
					return true;
				}
			}
			return false;
		}

		// Names every value JsonRead could not use under 'root' in one Console warning, so a NaN saved
		// as null (or a hand-edited typo) is never dropped without a word.
		void WarnUnreadValues(const JsonReadIssues& issues, const Json& root, const std::string& owner)
		{
			if (issues.IsEmpty())
				return;
			std::string fields;
			for (const JsonReadIssues::Issue& issue : issues.GetIssues())
			{
				std::string path;
				FindJsonPath(root, issue.Object, path);
				if (!fields.empty())
					fields += ", ";
				fields += path.empty() ? issue.Key : path + "." + issue.Key;
			}
			BW_CORE_WARN("{}: {} could not be read (empty, the wrong kind of value, or not a finite number), so the default was kept",
				owner, fields);
		}

		// A material a script made lives only in memory ("Runtime/Material_3"). Saved in a file it can't
		// load again, so loading one that isn't held now clears it (the mesh draws its own materials)
		// and says so once, instead of a missing-file error on every open.
		void DropLostScriptMaterial(Entity entity, std::string& materialPath)
		{
			if (!AssetManager::IsScriptMaterialPath(materialPath) || AssetManager::HasMaterial(materialPath))
				return;
			BW_CORE_WARN("'{}' used a material a script made ({}), which isn't saved in files, so it draws the mesh's own "
				"materials now. To keep a material a script makes, save it with material.save(\"Materials/Name.bmat\") and use that path",
				entity.GetName(), materialPath);
			materialPath.clear();
		}

		// Says which entities a file is about to lose a script-made material for, when it is written.
		void WarnAboutScriptMaterials(const Json& entities, const char* kind, const std::filesystem::path& path)
		{
			if (!entities.is_array())
				return;
			for (const Json& entity : entities)
			{
				for (const char* component : { "MeshRenderer", "MeshInstances" })
				{
					const auto it = entity.find(component);
					if (it == entity.end() || !it->contains("Material") || !(*it)["Material"].is_string())
						continue;
					const std::string material = (*it)["Material"].get<std::string>();
					if (!AssetManager::IsScriptMaterialPath(material))
						continue;
					BW_CORE_WARN("The {} '{}' is saved, but '{}' uses a material a script made ({}), which only lasts until "
						"Bellows closes. To keep it, save the material with material.save(\"Materials/Name.bmat\") and use that path",
						kind, path.filename().string(), entity.value("Name", std::string("an entity")), material);
				}
			}
		}

		Json SerializeGroups(const std::vector<SceneGroup>& groups)
		{
			Json json = Json::array();
			for (const SceneGroup& group : groups)
			{
				Json& entry = json.emplace_back();
				entry["ID"] = static_cast<uint64_t>(group.ID);
				entry["Name"] = group.Name;
				entry["Icon"] = group.Icon;
				entry["Color"] = group.Color;
				if (!group.Note.empty())
					entry["Note"] = group.Note;
				if (group.HiddenInEditor)
					entry["HiddenInEditor"] = true;
				if (group.LockedInEditor)
					entry["LockedInEditor"] = true;
			}
			return json;
		}

		Json SerializeGuides(const SceneGuides& guides)
		{
			Json json = Json::object();
			if (!guides.Vertical.empty())
				json["Vertical"] = guides.Vertical;
			if (!guides.Horizontal.empty())
				json["Horizontal"] = guides.Horizontal;
			return json;
		}

		// The 2D view's guides of a scene file: finite numbers, at most MaxPerAxis on each axis.
		SceneGuides DeserializeGuides(const Json& json)
		{
			SceneGuides guides;
			if (!json.is_object())
			{
				BW_CORE_WARN("Scene guides: 'Guides' is not an object, so the scene has none");
				return guides;
			}
			bool skipped = false;
			const auto read = [&](const char* key, std::vector<float>& out)
			{
				auto it = json.find(key);
				if (it == json.end())
					return;
				if (!it->is_array())
				{
					skipped = true;
					return;
				}
				for (const Json& value : *it)
				{
					if (!value.is_number() || !std::isfinite(value.get<double>()) || std::abs(value.get<double>()) > 1.0e9
						|| out.size() >= SceneGuides::MaxPerAxis)
					{
						skipped = true;
						continue;
					}
					out.push_back(value.get<float>());
				}
			};
			read("Vertical", guides.Vertical);
			read("Horizontal", guides.Horizontal);
			if (skipped)
				BW_CORE_WARN("Scene guides: some guides were left out (not finite numbers, or past {} on an axis)", SceneGuides::MaxPerAxis);
			return guides;
		}

		// The groups of a scene file, as the scene's own rules would leave them: a group without a usable
		// name, a repeated name or ID, or one past MaxGroups is left out (with a warning); an unknown icon
		// becomes the default, a color is kept between 0 and 1, and a note is cut to MaxNoteLength.
		std::vector<SceneGroup> DeserializeGroups(const Json& json)
		{
			std::vector<SceneGroup> groups;
			if (!json.is_array())
			{
				BW_CORE_WARN("Scene groups: 'Groups' is not a list, so the scene has none");
				return groups;
			}
			for (const Json& entry : json)
			{
				JsonReadIssues issues;
				SceneGroup group;
				uint64_t id = 0;
				JsonRead(entry, "ID", id);
				std::string name;
				JsonRead(entry, "Name", name);
				name = SceneGroups::Trim(name);
				JsonRead(entry, "Icon", group.Icon);
				JsonRead(entry, "Color", group.Color);
				JsonRead(entry, "Note", group.Note);
				JsonRead(entry, "HiddenInEditor", group.HiddenInEditor);
				JsonRead(entry, "LockedInEditor", group.LockedInEditor);
				WarnUnreadValues(issues, entry, "Group '" + name + "'");

				const bool repeated = std::any_of(groups.begin(), groups.end(), [&](const SceneGroup& other)
				{
					return other.ID == UUID(id) || SceneGroups::NamesMatch(other.Name, name);
				});
				if (id == 0 || repeated || SceneGroups::CheckName(name) || groups.size() >= SceneGroups::MaxGroups)
				{
					BW_CORE_WARN("Scene groups: the group '{}' was left out (no ID, an unusable or repeated name, or past {} groups); its entities are in no group",
						name, SceneGroups::MaxGroups);
					continue;
				}
				group.ID = UUID(id);
				group.Name = std::move(name);
				if (!SceneGroups::IsIcon(group.Icon))
					group.Icon = std::string(SceneGroups::GetIcons().front());
				group.Color = glm::clamp(group.Color, glm::vec3(0.0f), glm::vec3(1.0f));
				while (SceneGroups::CheckNote(group.Note))
					group.Note.pop_back();
				groups.push_back(std::move(group));
			}
			return groups;
		}

		void DeserializeComponents(Entity entity, const Json& json)
		{
			TagComponent& tag = entity.GetComponent<TagComponent>();
			JsonRead(json, "KeepAcrossScenes", tag.KeepAcrossScenes);
			JsonRead(json, "Pinned", tag.Pinned);
			JsonRead(json, "Active", tag.Active);	// Files from before 0.8 have none: active
			uint64_t group = 0;
			JsonRead(json, "Group", group);
			tag.Group = UUID(group);
			std::vector<std::string> tags;
			JsonRead(json, "Tags", tags);
			std::vector<std::string> dropped;
			tag.Tags = EntityTags::Clean(tags, dropped);
			for (const std::string& unused : dropped)
				BW_CORE_WARN("Entity '{}': the tag '{}' was left out (empty, too long, a repeat, or past {} tags)", tag.Tag, unused, EntityTags::MaxTagsPerEntity);
			if (auto it = json.find("Transform"); it != json.end())
			{
				TransformComponent& transform = entity.GetComponent<TransformComponent>();
				JsonRead(*it, "Translation", transform.Translation);
				JsonRead(*it, "Scale", transform.Scale);
				glm::vec3 euler = transform.GetRotationEuler();
				glm::quat rotation = transform.GetRotation();
				if (it->contains("RotationEuler"))
				{
					JsonRead(*it, "RotationEuler", euler);
					transform.SetRotationEuler(euler);
				}
				else if (it->contains("Rotation"))
				{
					JsonRead(*it, "Rotation", rotation);
					transform.SetRotation(rotation);
				}
			}

			if (auto it = json.find("MeshRenderer"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<MeshRendererComponent>();
				JsonRead(*it, "Mesh", component.MeshPath);
				JsonRead(*it, "Material", component.MaterialPath);
				DropLostScriptMaterial(entity, component.MaterialPath);
				JsonRead(*it, "CastShadows", component.CastShadows);
				JsonRead(*it, "Visible", component.Visible);
				if (auto color = it->find("OverrideColor"); color != it->end() && color->is_array() && color->size() == 4
					&& std::all_of(color->begin(), color->end(), [](const Json& channel) { return channel.is_number(); }))
					component.OverrideColor = color->get<glm::vec4>();
				// A material named twice keeps its first color; entries without a name are skipped.
				if (auto colors = it->find("MaterialColors"); colors != it->end() && colors->is_array())
				{
					for (const Json& entry : *colors)
					{
						if (!entry.is_object())
							continue;
						MeshMaterialColor color;
						JsonRead(entry, "Material", color.Material);
						if (color.Material.empty() || component.FindMaterialColor(color.Material) || component.MaterialColors.size() >= MeshRendererComponent::MaxMaterialColors)
							continue;
						JsonRead(entry, "Color", color.Color);
						component.MaterialColors.push_back(color);
					}
				}
				// A piece named twice is kept once; entries that aren't names are skipped.
				if (auto parts = it->find("HiddenParts"); parts != it->end() && parts->is_array())
				{
					for (const Json& entry : *parts)
					{
						if (!entry.is_string() || component.HiddenParts.size() >= MeshRendererComponent::MaxHiddenParts)
							continue;
						const std::string part = entry.get<std::string>();
						if (!part.empty() && !component.IsPartHidden(part))
							component.HiddenParts.push_back(part);
					}
				}
			}

			if (auto it = json.find("MeshInstances"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<MeshInstancesComponent>();
				JsonRead(*it, "Mesh", component.MeshPath);
				JsonRead(*it, "Material", component.MaterialPath);
				DropLostScriptMaterial(entity, component.MaterialPath);
				JsonRead(*it, "CastShadows", component.CastShadows);
				JsonRead(*it, "Visible", component.Visible);
				// Each copy is nine numbers: position, rotation (radians) and scale. Anything else is skipped.
				if (auto instances = it->find("Instances"); instances != it->end() && instances->is_array())
				{
					component.Instances.reserve(std::min(instances->size(), MeshInstancesComponent::MaxInstances));
					for (const Json& entry : *instances)
					{
						if (component.Instances.size() >= MeshInstancesComponent::MaxInstances)
							break;
						if (!entry.is_array() || entry.size() != 9
							|| !std::all_of(entry.begin(), entry.end(), [](const Json& value) { return value.is_number(); }))
							continue;
						float v[9];
						for (int i = 0; i < 9; i++)
							v[i] = entry[static_cast<size_t>(i)].get<float>();
						component.Instances.push_back({ { v[0], v[1], v[2] }, { v[3], v[4], v[5] }, { v[6], v[7], v[8] } });
					}
				}
			}

			if (auto it = json.find("Terrain"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<TerrainComponent>();
				JsonRead(*it, "Path", component.TerrainPath);
				JsonRead(*it, "Size", component.Size);
				component.Size = std::clamp(component.Size, TerrainComponent::MinSize, TerrainComponent::MaxSize);
				JsonRead(*it, "CastShadows", component.CastShadows);
				JsonRead(*it, "Visible", component.Visible);
				JsonRead(*it, "Collision", component.Collision);
				if (auto layers = it->find("Layers"); layers != it->end() && layers->is_array())
				{
					component.Layers.clear();
					for (const Json& entry : *layers)
					{
						if (component.Layers.size() >= TerrainComponent::MaxLayers)
							break;
						if (!entry.is_object())
							continue;
						TerrainLayer layer;
						JsonRead(entry, "Albedo", layer.AlbedoPath);
						JsonRead(entry, "Normal", layer.NormalPath);
						JsonRead(entry, "Tint", layer.Tint);
						JsonRead(entry, "TileSize", layer.TileSize);
						JsonRead(entry, "Roughness", layer.Roughness);
						JsonRead(entry, "Metallic", layer.Metallic);
						JsonRead(entry, "NormalStrength", layer.NormalStrength);
						layer.TileSize = std::max(layer.TileSize, 0.01f);
						component.Layers.push_back(std::move(layer));
					}
				}
			}

			if (auto it = json.find("VoxelTerrain"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<VoxelTerrainComponent>();
				JsonRead(*it, "Path", component.VoxelPath);
				glm::vec3 size = glm::vec3(component.Size);
				JsonRead(*it, "Size", size);
				component.Size = glm::clamp(glm::ivec3(glm::round(size)), glm::ivec3(1), VoxelData::c_MaxSize);
				JsonRead(*it, "VoxelSize", component.VoxelSize);
				component.VoxelSize = std::clamp(component.VoxelSize, VoxelTerrainComponent::MinVoxelSize, VoxelTerrainComponent::MaxVoxelSize);
				std::string style = "Blocky";
				JsonRead(*it, "Style", style);
				component.Style = style == "Smooth" ? VoxelStyle::Smooth : VoxelStyle::Blocky;
				JsonRead(*it, "CastShadows", component.CastShadows);
				JsonRead(*it, "Visible", component.Visible);
				JsonRead(*it, "Collision", component.Collision);
				JsonRead(*it, "NavRebuild", component.NavRebuild);
				JsonRead(*it, "DebrisAmount", component.DebrisAmount);
				JsonRead(*it, "DebrisSize", component.DebrisSize);
				JsonRead(*it, "DebrisLifetime", component.DebrisLifetime);
				component.DebrisAmount = std::isfinite(component.DebrisAmount)
					? std::clamp(component.DebrisAmount, 0.0f, VoxelTerrainComponent::MaxDebrisAmount) : 0.0f;
				component.DebrisSize = std::isfinite(component.DebrisSize)
					? std::clamp(component.DebrisSize, VoxelTerrainComponent::MinDebrisSize, VoxelTerrainComponent::MaxDebrisSize) : 0.25f;
				component.DebrisLifetime = std::isfinite(component.DebrisLifetime)
					? std::clamp(component.DebrisLifetime, VoxelTerrainComponent::MinDebrisLifetime, VoxelTerrainComponent::MaxDebrisLifetime) : 4.0f;
				if (auto materials = it->find("Materials"); materials != it->end() && materials->is_array())
				{
					component.Materials.clear();
					for (const Json& entry : *materials)
					{
						if (component.Materials.size() >= VoxelMaterial::MaxMaterials)
							break;
						if (!entry.is_object())
							continue;
						VoxelMaterial material;
						JsonRead(entry, "Name", material.Name);
						JsonRead(entry, "Color", material.Color);
						JsonRead(entry, "Top", material.TopTexture);
						JsonRead(entry, "Side", material.SideTexture);
						JsonRead(entry, "Bottom", material.BottomTexture);
						JsonRead(entry, "Roughness", material.Roughness);
						JsonRead(entry, "Hits", material.Hits);
						JsonRead(entry, "Debris", material.DebrisMesh);
						material.Roughness = std::clamp(material.Roughness, 0.0f, 1.0f);
						material.Hits = std::clamp(material.Hits, 1, VoxelMaterial::MaxHits);
						component.Materials.push_back(std::move(material));
					}
				}
			}

			if (auto it = json.find("Camera"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<CameraComponent>();
				std::string projection = "Perspective";
				JsonRead(*it, "Projection", projection);
				component.Projection = projection == "Orthographic" ? ProjectionType::Orthographic : ProjectionType::Perspective;
				float fovDegrees = glm::degrees(component.FieldOfView);
				JsonRead(*it, "FieldOfView", fovDegrees);
				component.FieldOfView = glm::radians(fovDegrees);
				JsonRead(*it, "OrthographicSize", component.OrthographicSize);
				JsonRead(*it, "NearClip", component.NearClip);
				JsonRead(*it, "FarClip", component.FarClip);
				JsonRead(*it, "TargetTexture", component.TargetTexture);
				JsonRead(*it, "Primary", component.Primary);
			}

			if (auto it = json.find("ScreenEffects"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<ScreenEffectsComponent>();
				component.Effects.clear();
				if (auto effects = it->find("Effects"); effects != it->end() && effects->is_array())
				{
					for (const Json& e : *effects)
					{
						if (!e.is_object())
							continue;
						if (component.Effects.size() >= ScreenEffectsComponent::MaxEffects)
						{
							BW_CORE_WARN("The Screen Effects of '{}' list more than {} effects; the rest were left out", entity.GetName(),
								ScreenEffectsComponent::MaxEffects);
							break;
						}
						ScreenEffect& effect = component.Effects.emplace_back();
						JsonRead(e, "Enabled", effect.Enabled);
						ShaderParameterFiles::Read(e, effect.Parameters, "The Screen Effects of '" + entity.GetName() + "'");
					}
				}
			}

			if (auto it = json.find("Camera2D"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<Camera2DComponent>();
				JsonRead(*it, "Zoom", component.Zoom);
				JsonRead(*it, "PixelPerfect", component.PixelPerfect);
				JsonRead(*it, "PixelsPerUnit", component.PixelsPerUnit);
				uint64_t follow = 0;
				JsonRead(*it, "Follow", follow);
				component.Follow = UUID(follow);
				JsonRead(*it, "FollowOffset", component.FollowOffset);
				JsonRead(*it, "FollowSmoothing", component.FollowSmoothing);
				JsonRead(*it, "UseLimits", component.UseLimits);
				JsonRead(*it, "LimitMin", component.LimitMin);
				JsonRead(*it, "LimitMax", component.LimitMax);
				// A 2D camera rides on a Camera; a file with only the 2D part still gets one.
				if (!entity.HasComponent<CameraComponent>())
					entity.AddComponent<CameraComponent>();
			}

			if (auto it = json.find("SpriteRenderer"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<SpriteRendererComponent>();
				JsonRead(*it, "Texture", component.TexturePath);
				JsonRead(*it, "Color", component.Color);
				JsonRead(*it, "Region", component.Region);
				JsonRead(*it, "Pivot", component.Pivot);
				JsonRead(*it, "PixelsPerUnit", component.PixelsPerUnit);
				JsonRead(*it, "FlipX", component.FlipX);
				JsonRead(*it, "FlipY", component.FlipY);
				std::string filter = TextureFilterToString(component.Filter);
				JsonRead(*it, "Filter", filter);
				component.Filter = TextureFilterFromString(filter).value_or(component.Filter);
				JsonRead(*it, "SortingLayer", component.SortingLayer);
				JsonRead(*it, "OrderInLayer", component.OrderInLayer);
				std::string drawMode = SpriteDrawModeToString(component.DrawMode);
				JsonRead(*it, "DrawMode", drawMode);
				component.DrawMode = SpriteDrawModeFromString(drawMode).value_or(component.DrawMode);
				JsonRead(*it, "Size", component.Size);
				JsonRead(*it, "Border", component.Border);
				JsonRead(*it, "Visible", component.Visible);
				ShaderParameterFiles::Read(*it, component.Shader, "The sprite of '" + entity.GetName() + "'");
			}

			if (auto it = json.find("SpriteAnimator"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<SpriteAnimatorComponent>();
				JsonRead(*it, "Frames", component.FramesPath);
				JsonRead(*it, "Clip", component.Clip);
				JsonRead(*it, "StartFrame", component.StartFrame);
				JsonRead(*it, "PlayOnStart", component.PlayOnStart);
				JsonRead(*it, "Speed", component.Speed);
				component.StartFrame = std::clamp(component.StartFrame, 0, static_cast<int>(SpriteClip::MaxFrames) - 1);
				component.Speed = std::isfinite(component.Speed)
					? std::clamp(component.Speed, -SpriteAnimatorComponent::MaxSpeed, SpriteAnimatorComponent::MaxSpeed) : 1.0f;
			}

			if (auto it = json.find("Timeline"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<TimelineComponent>();
				JsonRead(*it, "Timeline", component.TimelinePath);
				JsonRead(*it, "PlayOnStart", component.PlayOnStart);
				JsonRead(*it, "Speed", component.Speed);
				component.Speed = std::isfinite(component.Speed) ? std::clamp(component.Speed, 0.0f, TimelineComponent::MaxSpeed) : 1.0f;
			}

			if (auto it = json.find("TileMap"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<TileMapComponent>();
				JsonRead(*it, "TileSet", component.TileSetPath);
				JsonRead(*it, "CellSize", component.CellSize);
				JsonRead(*it, "Color", component.Color);
				JsonRead(*it, "SortingLayer", component.SortingLayer);
				JsonRead(*it, "OrderInLayer", component.OrderInLayer);
				JsonRead(*it, "Visible", component.Visible);
				JsonRead(*it, "Collision", component.Collision);
				component.CellSize = TileMapSystem::GetCellSize(component);
				std::vector<std::string> cells;
				JsonRead(*it, "Cells", cells);
				for (const std::string& run : cells)
				{
					if (!TileMapSystem::LoadCellRun(run, component.Cells))
						JsonReadIssues::Report(*it, "Cells");
				}
			}

			if (auto it = json.find("DirectionalLight"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<DirectionalLightComponent>();
				JsonRead(*it, "Color", component.Color);
				JsonRead(*it, "Intensity", component.Intensity);
				JsonRead(*it, "CastShadows", component.CastShadows);
			}

			if (auto it = json.find("PointLight"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<PointLightComponent>();
				JsonRead(*it, "Color", component.Color);
				JsonRead(*it, "Intensity", component.Intensity);
				JsonRead(*it, "Range", component.Range);
			}

			if (auto it = json.find("SpotLight"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<SpotLightComponent>();
				JsonRead(*it, "Color", component.Color);
				JsonRead(*it, "Intensity", component.Intensity);
				JsonRead(*it, "Range", component.Range);
				float inner = glm::degrees(component.InnerAngle);
				float outer = glm::degrees(component.OuterAngle);
				JsonRead(*it, "InnerAngle", inner);
				JsonRead(*it, "OuterAngle", outer);
				component.InnerAngle = glm::radians(inner);
				component.OuterAngle = glm::radians(outer);
			}

			if (auto it = json.find("AreaLight"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<AreaLightComponent>();
				std::string shape = AreaLightShapeName(component.Shape);
				JsonRead(*it, "Shape", shape);
				component.Shape = AreaLightShapeFromName(shape).value_or(AreaLightShape::Rectangle);
				JsonRead(*it, "Color", component.Color);
				JsonRead(*it, "Intensity", component.Intensity);
				JsonRead(*it, "Range", component.Range);
				JsonRead(*it, "Width", component.Width);
				JsonRead(*it, "Height", component.Height);
				JsonRead(*it, "Radius", component.Radius);
				JsonRead(*it, "Length", component.Length);
				JsonRead(*it, "TwoSided", component.TwoSided);
				JsonRead(*it, "CastShadows", component.CastShadows);
				const auto size = [](float value, float fallback) { return std::isfinite(value) ? std::clamp(value, 0.001f, 1000.0f) : fallback; };
				component.Intensity = std::isfinite(component.Intensity) ? std::max(component.Intensity, 0.0f) : 10.0f;
				component.Range = size(component.Range, 10.0f);
				component.Width = size(component.Width, 1.0f);
				component.Height = size(component.Height, 0.5f);
				component.Radius = size(component.Radius, 0.25f);
				component.Length = std::isfinite(component.Length) ? std::clamp(component.Length, 0.0f, 1000.0f) : 1.0f;
			}

			if (auto it = json.find("GIVolume"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<GIVolumeComponent>();
				JsonRead(*it, "Size", component.Size);
				JsonRead(*it, "ProbeSpacing", component.ProbeSpacing);
				JsonRead(*it, "Bounces", component.Bounces);
				JsonRead(*it, "Intensity", component.Intensity);
				JsonRead(*it, "Fade", component.Fade);
				for (int axis = 0; axis < 3; axis++)
					component.Size[axis] = std::isfinite(component.Size[axis]) ? std::clamp(component.Size[axis], 0.1f, 10000.0f) : 10.0f;
				component.ProbeSpacing = std::isfinite(component.ProbeSpacing) ? std::clamp(component.ProbeSpacing, 0.1f, 100.0f) : 1.5f;
				component.Bounces = std::clamp(component.Bounces, 1u, GIVolumeComponent::c_MaxBounces);
				component.Intensity = std::isfinite(component.Intensity) ? std::clamp(component.Intensity, 0.0f, 100.0f) : 1.0f;
				component.Fade = std::isfinite(component.Fade) ? std::clamp(component.Fade, 0.0f, 100.0f) : 0.5f;
			}

			if (auto it = json.find("ReflectionProbe"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<ReflectionProbeComponent>();
				JsonRead(*it, "Size", component.Size);
				JsonRead(*it, "BoxProjection", component.BoxProjection);
				JsonRead(*it, "Intensity", component.Intensity);
				JsonRead(*it, "Fade", component.Fade);
				for (int axis = 0; axis < 3; axis++)
					component.Size[axis] = std::isfinite(component.Size[axis]) ? std::clamp(component.Size[axis], 0.1f, 10000.0f) : 10.0f;
				component.Intensity = std::isfinite(component.Intensity) ? std::clamp(component.Intensity, 0.0f, 100.0f) : 1.0f;
				component.Fade = std::isfinite(component.Fade) ? std::clamp(component.Fade, 0.0f, 100.0f) : 0.5f;
			}

			if (auto it = json.find("SkyLight"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<SkyLightComponent>();
				JsonRead(*it, "Environment", component.EnvironmentPath);
				JsonRead(*it, "Intensity", component.Intensity);
				float rotationDegrees = glm::degrees(component.Rotation);
				JsonRead(*it, "Rotation", rotationDegrees);
				component.Rotation = glm::radians(rotationDegrees);
				JsonRead(*it, "SkyboxBlur", component.SkyboxBlur);
				if (auto sky = it->find("ProceduralSky"); sky != it->end())
				{
					JsonRead(*sky, "ZenithColor", component.Sky.ZenithColor);
					JsonRead(*sky, "HorizonColor", component.Sky.HorizonColor);
					JsonRead(*sky, "GroundColor", component.Sky.GroundColor);
					JsonRead(*sky, "SunIntensity", component.Sky.SunIntensity);
					JsonRead(*sky, "SunAngularRadius", component.Sky.SunAngularRadius);
				}
			}

			if (auto it = json.find("RigidBody"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<RigidBodyComponent>();
				std::string type = "Dynamic";
				JsonRead(*it, "Type", type);
				component.Type = RigidBodyTypeFromString(type);
				JsonRead(*it, "Mass", component.Mass);
				JsonRead(*it, "LinearDamping", component.LinearDamping);
				JsonRead(*it, "AngularDamping", component.AngularDamping);
				JsonRead(*it, "GravityScale", component.GravityScale);
				JsonRead(*it, "Friction", component.Friction);
				JsonRead(*it, "Restitution", component.Restitution);
				JsonRead(*it, "IsTrigger", component.IsTrigger);
				JsonRead(*it, "LockRotationX", component.LockRotationX);
				JsonRead(*it, "LockRotationY", component.LockRotationY);
				JsonRead(*it, "LockRotationZ", component.LockRotationZ);
				JsonRead(*it, "ContinuousCollision", component.ContinuousCollision);
			}

			if (auto it = json.find("BoxCollider"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<BoxColliderComponent>();
				JsonRead(*it, "HalfExtents", component.HalfExtents);
				JsonRead(*it, "Offset", component.Offset);
			}

			if (auto it = json.find("SphereCollider"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<SphereColliderComponent>();
				JsonRead(*it, "Radius", component.Radius);
				JsonRead(*it, "Offset", component.Offset);
			}

			if (auto it = json.find("CapsuleCollider"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<CapsuleColliderComponent>();
				JsonRead(*it, "Radius", component.Radius);
				JsonRead(*it, "HalfHeight", component.HalfHeight);
				JsonRead(*it, "Offset", component.Offset);
			}

			if (auto it = json.find("MeshCollider"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<MeshColliderComponent>();
				JsonRead(*it, "UseMeshRenderer", component.UseMeshRenderer);
			}

			if (auto it = json.find("Joint"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<JointComponent>();
				std::string type = JointTypeToString(component.Type), motor = JointMotorToString(component.Motor);
				uint64_t connected = 0;
				JsonRead(*it, "Type", type);
				if (const std::optional<JointType> parsed = JointTypeFromString(type))
					component.Type = *parsed;
				else
					JsonReadIssues::Report(*it, "Type");
				JsonRead(*it, "ConnectedEntity", connected);
				component.ConnectedEntity = connected;
				JsonRead(*it, "Anchor", component.Anchor);
				JsonRead(*it, "Axis", component.Axis);
				JsonRead(*it, "ConnectedAnchor", component.ConnectedAnchor);
				JsonRead(*it, "CollideConnected", component.CollideConnected);
				JsonRead(*it, "UseLimits", component.UseLimits);
				JsonRead(*it, "MinAngle", component.MinAngle);
				JsonRead(*it, "MaxAngle", component.MaxAngle);
				JsonRead(*it, "MinPosition", component.MinPosition);
				JsonRead(*it, "MaxPosition", component.MaxPosition);
				JsonRead(*it, "SwingLimit", component.SwingLimit);
				JsonRead(*it, "TwistLimit", component.TwistLimit);
				JsonRead(*it, "AutoLength", component.AutoLength);
				JsonRead(*it, "Length", component.Length);
				JsonRead(*it, "SpringFrequency", component.SpringFrequency);
				JsonRead(*it, "SpringDamping", component.SpringDamping);
				JsonRead(*it, "Motor", motor);
				if (const std::optional<JointMotor> parsed = JointMotorFromString(motor))
					component.Motor = *parsed;
				else
					JsonReadIssues::Report(*it, "Motor");
				JsonRead(*it, "MotorTarget", component.MotorTarget);
				JsonRead(*it, "MotorMaxForce", component.MotorMaxForce);
				JsonRead(*it, "BreakForce", component.BreakForce);
				JsonRead(*it, "BreakTorque", component.BreakTorque);
				// A damaged file keeps numbers in range.
				const JointComponent defaults;
				const auto keep = [](float& value, float fallback, float low, float high) { value = std::isfinite(value) ? std::clamp(value, low, high) : fallback; };
				const auto keepVector = [](glm::vec3& value, const glm::vec3& fallback)
				{
					if (!std::isfinite(value.x) || !std::isfinite(value.y) || !std::isfinite(value.z))
						value = fallback;
				};
				keepVector(component.Anchor, defaults.Anchor);
				keepVector(component.Axis, defaults.Axis);
				keepVector(component.ConnectedAnchor, defaults.ConnectedAnchor);
				keep(component.MinAngle, defaults.MinAngle, -180.0f, 0.0f);
				keep(component.MaxAngle, defaults.MaxAngle, 0.0f, 180.0f);
				keep(component.MinPosition, defaults.MinPosition, -1.0e4f, 0.0f);
				keep(component.MaxPosition, defaults.MaxPosition, 0.0f, 1.0e4f);
				keep(component.SwingLimit, defaults.SwingLimit, 0.0f, 180.0f);
				keep(component.TwistLimit, defaults.TwistLimit, 0.0f, 180.0f);
				keep(component.Length, defaults.Length, 0.001f, 1.0e4f);
				keep(component.SpringFrequency, defaults.SpringFrequency, 0.1f, 100.0f);
				keep(component.SpringDamping, defaults.SpringDamping, 0.0f, 10.0f);
				keep(component.MotorTarget, defaults.MotorTarget, -1.0e6f, 1.0e6f);
				keep(component.MotorMaxForce, defaults.MotorMaxForce, 0.0f, JointComponent::MaxForce);
				keep(component.BreakForce, defaults.BreakForce, 0.0f, JointComponent::MaxForce);
				keep(component.BreakTorque, defaults.BreakTorque, 0.0f, JointComponent::MaxForce);
			}

			if (auto it = json.find("CharacterController"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<CharacterControllerComponent>();
				JsonRead(*it, "Radius", component.Radius);
				JsonRead(*it, "Height", component.Height);
				JsonRead(*it, "Offset", component.Offset);
				JsonRead(*it, "MaxSlope", component.MaxSlope);
				JsonRead(*it, "StepHeight", component.StepHeight);
				JsonRead(*it, "GravityScale", component.GravityScale);
				JsonRead(*it, "Mass", component.Mass);
				JsonRead(*it, "PushStrength", component.PushStrength);
				// A damaged file keeps numbers in range.
				const CharacterControllerComponent defaults;
				const auto keep = [](float& value, float fallback, float low, float high) { value = std::isfinite(value) ? std::clamp(value, low, high) : fallback; };
				keep(component.Radius, defaults.Radius, 0.01f, 100.0f);
				keep(component.Height, defaults.Height, 0.02f, 1000.0f);
				component.Height = std::max(component.Height, 2.0f * component.Radius);
				if (!std::isfinite(component.Offset.x) || !std::isfinite(component.Offset.y) || !std::isfinite(component.Offset.z))
					component.Offset = defaults.Offset;
				keep(component.MaxSlope, defaults.MaxSlope, 0.0f, 89.0f);
				keep(component.StepHeight, defaults.StepHeight, 0.0f, 10.0f);
				keep(component.GravityScale, defaults.GravityScale, -100.0f, 100.0f);
				keep(component.Mass, defaults.Mass, 0.1f, 1.0e5f);
				keep(component.PushStrength, defaults.PushStrength, 0.0f, 1.0e6f);
			}

			if (auto it = json.find("Ragdoll"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<RagdollComponent>();
				JsonRead(*it, "Active", component.Active);
				JsonRead(*it, "Mass", component.Mass);
				JsonRead(*it, "BlendTime", component.BlendTime);
				JsonRead(*it, "Friction", component.Friction);
				JsonRead(*it, "LinearDamping", component.LinearDamping);
				JsonRead(*it, "AngularDamping", component.AngularDamping);
				JsonRead(*it, "BodiesCollide", component.BodiesCollide);
				const RagdollComponent defaults;
				const auto keep = [](float& value, float fallback, float low, float high) { value = std::isfinite(value) ? std::clamp(value, low, high) : fallback; };
				keep(component.Mass, defaults.Mass, 0.1f, 100000.0f);
				keep(component.BlendTime, defaults.BlendTime, 0.0f, 10.0f);
				keep(component.Friction, defaults.Friction, 0.0f, 10.0f);
				keep(component.LinearDamping, defaults.LinearDamping, 0.0f, 100.0f);
				keep(component.AngularDamping, defaults.AngularDamping, 0.0f, 100.0f);
				if (auto bones = it->find("Bones"); bones != it->end() && bones->is_array())
				{
					for (const Json& entry : *bones)
					{
						if (component.Bones.size() >= RagdollBone::MaxBones)
						{
							JsonReadIssues::Report(*it, "Bones");
							break;
						}
						if (!entry.is_object())
						{
							JsonReadIssues::Report(*it, "Bones");
							continue;
						}
						RagdollBone bone;
						std::string joint = RagdollJointToString(bone.Joint);
						JsonRead(entry, "Bone", bone.Bone);
						JsonRead(entry, "EndBone", bone.EndBone);
						JsonRead(entry, "Length", bone.Length);
						JsonRead(entry, "Radius", bone.Radius);
						JsonRead(entry, "MassShare", bone.MassShare);
						JsonRead(entry, "Joint", joint);
						if (const std::optional<RagdollJoint> parsed = RagdollJointFromString(joint))
							bone.Joint = *parsed;
						else
							JsonReadIssues::Report(entry, "Joint");
						JsonRead(entry, "SwingLimit", bone.SwingLimit);
						JsonRead(entry, "TwistLimit", bone.TwistLimit);
						JsonRead(entry, "MinAngle", bone.MinAngle);
						JsonRead(entry, "MaxAngle", bone.MaxAngle);
						const RagdollBone fallback;
						keep(bone.Radius, fallback.Radius, 0.001f, 1000.0f);
						keep(bone.Length, fallback.Length, 0.0f, 1000.0f);
						keep(bone.MassShare, fallback.MassShare, 0.0f, 100000.0f);
						keep(bone.SwingLimit, fallback.SwingLimit, 0.0f, 180.0f);
						keep(bone.TwistLimit, fallback.TwistLimit, 0.0f, 180.0f);
						keep(bone.MinAngle, fallback.MinAngle, -180.0f, 0.0f);
						keep(bone.MaxAngle, fallback.MaxAngle, 0.0f, 180.0f);
						component.Bones.push_back(std::move(bone));
					}
				}
				else if (it->contains("Bones"))
					JsonReadIssues::Report(*it, "Bones");
			}

			if (auto it = json.find("RigidBody2D"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<RigidBody2DComponent>();
				std::string type = RigidBodyTypeToString(component.Type);
				JsonRead(*it, "Type", type);
				component.Type = RigidBodyTypeFromString(type);
				JsonRead(*it, "Mass", component.Mass);
				JsonRead(*it, "LinearDamping", component.LinearDamping);
				JsonRead(*it, "AngularDamping", component.AngularDamping);
				JsonRead(*it, "GravityScale", component.GravityScale);
				JsonRead(*it, "Friction", component.Friction);
				JsonRead(*it, "Restitution", component.Restitution);
				JsonRead(*it, "IsTrigger", component.IsTrigger);
				JsonRead(*it, "FixedRotation", component.FixedRotation);
				JsonRead(*it, "ContinuousCollision", component.ContinuousCollision);
				JsonRead(*it, "OneWay", component.OneWay);
			}

			if (auto it = json.find("BoxCollider2D"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<BoxCollider2DComponent>();
				JsonRead(*it, "HalfExtents", component.HalfExtents);
				JsonRead(*it, "Offset", component.Offset);
			}

			if (auto it = json.find("CircleCollider2D"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<CircleCollider2DComponent>();
				JsonRead(*it, "Radius", component.Radius);
				JsonRead(*it, "Offset", component.Offset);
			}

			if (auto it = json.find("CapsuleCollider2D"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<CapsuleCollider2DComponent>();
				JsonRead(*it, "Radius", component.Radius);
				JsonRead(*it, "HalfHeight", component.HalfHeight);
				JsonRead(*it, "Offset", component.Offset);
			}

			if (auto it = json.find("Script"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<ScriptComponent>();
				JsonRead(*it, "Script", component.ScriptPath);
				JsonRead(*it, "Class", component.ClassName);
				JsonRead(*it, "RunWhilePaused", component.RunWhilePaused);
				if (auto fields = it->find("Fields"); fields != it->end() && fields->is_object())
				{
					for (auto field = fields->begin(); field != fields->end(); ++field)
					{
						ScriptFieldValue value;
						if (DeserializeScriptField(field.value(), value))
							component.Fields[field.key()] = value;
					}
				}
			}

			if (auto it = json.find("Animator"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<AnimatorComponent>();
				JsonRead(*it, "Clip", component.Clip);
				JsonRead(*it, "PlayOnStart", component.PlayOnStart);
				JsonRead(*it, "Loop", component.Loop);
				JsonRead(*it, "Speed", component.Speed);
				component.Speed = std::isfinite(component.Speed) ? std::clamp(component.Speed, -AnimationPlayer::MaxSpeed, AnimationPlayer::MaxSpeed) : 1.0f;
				if (auto layers = it->find("Layers"); layers != it->end() && layers->is_array())
				{
					for (const Json& entry : *layers)
					{
						if (component.Layers.size() >= AnimationLayer::MaxLayers || !entry.is_object())
						{
							JsonReadIssues::Report(*it, "Layers");
							continue;
						}
						AnimationLayer layer;
						JsonRead(entry, "Name", layer.Name);
						JsonRead(entry, "Clip", layer.Clip);
						JsonRead(entry, "Weight", layer.Weight);
						JsonRead(entry, "Loop", layer.Loop);
						JsonRead(entry, "Speed", layer.Speed);
						std::string blend = AnimationLayerBlendToString(layer.Blend);
						JsonRead(entry, "Blend", blend);
						if (const std::optional<AnimationLayerBlend> parsed = AnimationLayerBlendFromString(blend))
							layer.Blend = *parsed;
						else
							JsonReadIssues::Report(entry, "Blend");
						if (auto mask = entry.find("Mask"); mask != entry.end() && mask->is_array())
						{
							for (const Json& bone : *mask)
							{
								if (bone.is_string() && !bone.get_ref<const std::string&>().empty() && layer.Mask.size() < AnimationLayer::MaxMaskBones)
									layer.Mask.push_back(bone.get<std::string>());
								else
									JsonReadIssues::Report(entry, "Mask");
							}
						}
						if (layer.Name.empty() || layer.Name.size() > AnimationLayer::MaxNameLength || component.FindLayer(layer.Name))
						{
							JsonReadIssues::Report(*it, "Layers");
							continue;
						}
						layer.Weight = std::isfinite(layer.Weight) ? std::clamp(layer.Weight, 0.0f, 1.0f) : 1.0f;
						layer.Speed = std::isfinite(layer.Speed) ? std::clamp(layer.Speed, -AnimationPlayer::MaxSpeed, AnimationPlayer::MaxSpeed) : 1.0f;
						component.Layers.push_back(std::move(layer));
					}
				}
				else if (layers != it->end())
					JsonReadIssues::Report(*it, "Layers");

				if (auto parameters = it->find("Parameters"); parameters != it->end() && parameters->is_array())
				{
					for (const Json& entry : *parameters)
					{
						AnimatorParameter parameter;
						if (entry.is_object())
						{
							JsonRead(entry, "Name", parameter.Name);
							JsonRead(entry, "Value", parameter.Value);
							std::string type = AnimatorParameterTypeToString(parameter.Type);
							JsonRead(entry, "Type", type);
							if (const std::optional<AnimatorParameterType> parsed = AnimatorParameterTypeFromString(type))
								parameter.Type = *parsed;
							else
								JsonReadIssues::Report(entry, "Type");
						}
						if (!entry.is_object() || parameter.Name.empty() || parameter.Name.size() > AnimatorParameter::MaxNameLength
							|| component.FindParameter(parameter.Name) >= 0 || component.Parameters.size() >= AnimatorParameter::MaxParameters)
						{
							JsonReadIssues::Report(*it, "Parameters");
							continue;
						}
						if (!std::isfinite(parameter.Value))
							parameter.Value = 0.0f;
						if (parameter.Type != AnimatorParameterType::Number)
							parameter.Value = parameter.Type == AnimatorParameterType::Flag && parameter.Value != 0.0f ? 1.0f : 0.0f;
						component.Parameters.push_back(std::move(parameter));
					}
				}
				else if (parameters != it->end())
					JsonReadIssues::Report(*it, "Parameters");

				if (auto spaces = it->find("BlendSpaces"); spaces != it->end() && spaces->is_array())
				{
					for (const Json& entry : *spaces)
					{
						BlendSpace space;
						if (entry.is_object())
						{
							JsonRead(entry, "Name", space.Name);
							JsonRead(entry, "TwoD", space.TwoD);
							JsonRead(entry, "ParameterX", space.ParameterX);
							JsonRead(entry, "ParameterY", space.ParameterY);
							if (auto points = entry.find("Points"); points != entry.end() && points->is_array())
							{
								for (const Json& item : *points)
								{
									BlendSpacePoint point;
									if (item.is_object())
									{
										JsonRead(item, "Clip", point.Clip);
										JsonRead(item, "X", point.Position.x);
										JsonRead(item, "Y", point.Position.y);
									}
									if (!item.is_object() || point.Clip.empty() || !std::isfinite(point.Position.x) || !std::isfinite(point.Position.y)
										|| space.Points.size() >= BlendSpace::MaxPoints)
									{
										JsonReadIssues::Report(entry, "Points");
										continue;
									}
									space.Points.push_back(std::move(point));
								}
							}
						}
						const bool nameTaken = std::any_of(component.BlendSpaces.begin(), component.BlendSpaces.end(),
							[&](const BlendSpace& other) { return other.Name == space.Name; });
						if (!entry.is_object() || space.Name.empty() || space.Name.size() > BlendSpace::MaxNameLength || nameTaken
							|| component.BlendSpaces.size() >= BlendSpace::MaxSpaces)
						{
							JsonReadIssues::Report(*it, "BlendSpaces");
							continue;
						}
						component.BlendSpaces.push_back(std::move(space));
					}
				}
				else if (spaces != it->end())
					JsonReadIssues::Report(*it, "BlendSpaces");

				if (auto states = it->find("States"); states != it->end() && states->is_array())
				{
					for (const Json& entry : *states)
					{
						AnimationState state;
						if (entry.is_object())
						{
							JsonRead(entry, "Name", state.Name);
							JsonRead(entry, "Motion", state.Motion);
							JsonRead(entry, "Speed", state.Speed);
							JsonRead(entry, "Loop", state.Loop);
							JsonRead(entry, "Position", state.Position);
						}
						if (!entry.is_object() || state.Name.empty() || state.Name.size() > AnimationState::MaxNameLength || component.FindState(state.Name) >= 0
							|| component.States.size() >= AnimationState::MaxStates)
						{
							JsonReadIssues::Report(*it, "States");
							continue;
						}
						state.Speed = std::isfinite(state.Speed) ? std::clamp(state.Speed, -AnimationPlayer::MaxSpeed, AnimationPlayer::MaxSpeed) : 1.0f;
						if (!std::isfinite(state.Position.x) || !std::isfinite(state.Position.y))
							state.Position = glm::vec2(0.0f);
						state.Position = glm::clamp(state.Position, glm::vec2(-1e6f), glm::vec2(1e6f));
						component.States.push_back(std::move(state));
					}
				}
				else if (states != it->end())
					JsonReadIssues::Report(*it, "States");
				JsonRead(*it, "StartState", component.StartState);
				JsonRead(*it, "RootMotion", component.RootMotion);
				JsonRead(*it, "RootBone", component.RootBone);
				JsonRead(*it, "RootMotionY", component.RootMotionY);
				JsonRead(*it, "IKLowerHips", component.IKLowerHips);
				if (auto sources = it->find("ClipSources"); sources != it->end() && sources->is_array())
				{
					for (const Json& source : *sources)
					{
						if (source.is_string() && !source.get_ref<const std::string&>().empty() && component.ClipSources.size() < AnimatorComponent::MaxClipSources)
							component.ClipSources.push_back(source.get<std::string>());
						else
							JsonReadIssues::Report(*it, "ClipSources");
					}
				}
				else if (sources != it->end())
					JsonReadIssues::Report(*it, "ClipSources");
				if (auto map = it->find("BoneMap"); map != it->end() && map->is_array())
				{
					for (const Json& entry : *map)
					{
						BoneMapping mapping;
						if (entry.is_object())
						{
							JsonRead(entry, "Source", mapping.Source);
							JsonRead(entry, "Target", mapping.Target);
						}
						if (mapping.Source.empty() || mapping.Target.empty() || component.BoneMap.size() >= BoneMapping::MaxMappings)
							JsonReadIssues::Report(*it, "BoneMap");
						else
							component.BoneMap.push_back(std::move(mapping));
					}
				}
				else if (map != it->end())
					JsonReadIssues::Report(*it, "BoneMap");
				if (auto chains = it->find("IK"); chains != it->end() && chains->is_array())
				{
					for (const Json& entry : *chains)
					{
						if (component.IK.size() >= IKChain::MaxChains || !entry.is_object())
						{
							JsonReadIssues::Report(*it, "IK");
							continue;
						}
						IKChain chain;
						JsonRead(entry, "Name", chain.Name);
						JsonRead(entry, "Active", chain.Active);
						JsonRead(entry, "Bone", chain.Bone);
						uint64_t target = 0, pole = 0;
						JsonRead(entry, "Target", target);
						JsonRead(entry, "Pole", pole);
						chain.Target = target;
						chain.Pole = pole;
						JsonRead(entry, "TargetPosition", chain.TargetPosition);
						JsonRead(entry, "Weight", chain.Weight);
						JsonRead(entry, "Ground", chain.Ground);
						JsonRead(entry, "AutoGroundRange", chain.AutoGroundRange);
						JsonRead(entry, "GroundRange", chain.GroundRange);
						JsonRead(entry, "AlignToGround", chain.AlignToGround);
						JsonRead(entry, "MaxAngle", chain.MaxAngle);
						std::string type = IKTypeToString(chain.Type), forward = IKAxisToString(chain.Forward), bend = IKBendToString(chain.Bend);
						JsonRead(entry, "Type", type);
						JsonRead(entry, "Forward", forward);
						JsonRead(entry, "Bend", bend);
						if (const std::optional<IKType> parsed = IKTypeFromString(type))
							chain.Type = *parsed;
						else
							JsonReadIssues::Report(entry, "Type");
						if (const std::optional<IKAxis> parsed = IKAxisFromString(forward))
							chain.Forward = *parsed;
						else
							JsonReadIssues::Report(entry, "Forward");
						if (const std::optional<IKBend> parsed = IKBendFromString(bend))
							chain.Bend = *parsed;
						else
							JsonReadIssues::Report(entry, "Bend");
						if (chain.Name.empty() || chain.Name.size() > IKChain::MaxNameLength || component.FindIK(chain.Name))
						{
							JsonReadIssues::Report(*it, "IK");
							continue;
						}
						const glm::vec3& at = chain.TargetPosition;
						if (!std::isfinite(at.x) || !std::isfinite(at.y) || !std::isfinite(at.z))
						{
							JsonReadIssues::Report(entry, "TargetPosition");
							chain.TargetPosition = glm::vec3(0.0f);
						}
						chain.Weight = std::isfinite(chain.Weight) ? std::clamp(chain.Weight, 0.0f, 1.0f) : 1.0f;
						chain.GroundRange = std::isfinite(chain.GroundRange) ? std::clamp(chain.GroundRange, 0.0f, IKChain::MaxGroundRange) : 0.5f;
						chain.MaxAngle = std::isfinite(chain.MaxAngle) ? std::clamp(chain.MaxAngle, 0.0f, 180.0f) : 90.0f;
						component.IK.push_back(std::move(chain));
					}
				}
				else if (chains != it->end())
					JsonReadIssues::Report(*it, "IK");

				if (auto transitions = it->find("Transitions"); transitions != it->end() && transitions->is_array())
				{
					for (const Json& entry : *transitions)
					{
						AnimationTransition transition;
						bool usable = entry.is_object();
						if (usable)
						{
							JsonRead(entry, "From", transition.From);
							JsonRead(entry, "To", transition.To);
							JsonRead(entry, "Fade", transition.Fade);
							JsonRead(entry, "HasExitTime", transition.HasExitTime);
							JsonRead(entry, "ExitTime", transition.ExitTime);
							if (auto conditions = entry.find("Conditions"); conditions != entry.end() && conditions->is_array())
							{
								for (const Json& item : *conditions)
								{
									TransitionCondition condition;
									std::string test = TransitionTestToString(condition.Test);
									if (item.is_object())
									{
										JsonRead(item, "Parameter", condition.Parameter);
										JsonRead(item, "Test", test);
										JsonRead(item, "Value", condition.Value);
									}
									const std::optional<TransitionTest> parsed = TransitionTestFromString(test);
									if (!item.is_object() || condition.Parameter.empty() || !parsed || !std::isfinite(condition.Value)
										|| transition.Conditions.size() >= TransitionCondition::MaxConditions)
									{
										JsonReadIssues::Report(entry, "Conditions");
										continue;
									}
									condition.Test = *parsed;
									transition.Conditions.push_back(std::move(condition));
								}
							}
						}
						if (!usable || transition.To.empty() || component.Transitions.size() >= AnimationTransition::MaxTransitions)
						{
							JsonReadIssues::Report(*it, "Transitions");
							continue;
						}
						transition.Fade = std::isfinite(transition.Fade) ? std::clamp(transition.Fade, 0.0f, AnimationPlayer::MaxFadeSeconds) : 0.2f;
						transition.ExitTime = std::isfinite(transition.ExitTime) ? std::clamp(transition.ExitTime, 0.0f, 100.0f) : 1.0f;
						component.Transitions.push_back(std::move(transition));
					}
				}
				else if (transitions != it->end())
					JsonReadIssues::Report(*it, "Transitions");
			}

			if (auto it = json.find("NavAgent"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<NavAgentComponent>();
				JsonRead(*it, "Speed", component.Speed);
				JsonRead(*it, "Acceleration", component.Acceleration);
				JsonRead(*it, "Radius", component.Radius);
				JsonRead(*it, "Height", component.Height);
				JsonRead(*it, "BaseOffset", component.BaseOffset);
				JsonRead(*it, "StoppingDistance", component.StoppingDistance);
				JsonRead(*it, "TurnSpeed", component.TurnSpeed);
				JsonRead(*it, "AvoidOthers", component.AvoidOthers);
				component.Clamp();
			}

			if (auto it = json.find("NavLink"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<NavLinkComponent>();
				JsonRead(*it, "End", component.End);
				JsonRead(*it, "TwoWay", component.TwoWay);
				std::string kind = "Jump";
				JsonRead(*it, "Kind", kind);
				component.Kind = kind == "Climb" ? NavLinkKind::Climb : NavLinkKind::Jump;
				component.Clamp();
			}

			if (auto it = json.find("BoneAttachment"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<BoneAttachmentComponent>();
				JsonRead(*it, "Bone", component.Bone);
			}

			if (auto it = json.find("AudioSource"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<AudioSourceComponent>();
				JsonRead(*it, "Clip", component.ClipPath);
				JsonRead(*it, "Volume", component.Volume);
				JsonRead(*it, "Pitch", component.Pitch);
				JsonRead(*it, "Loop", component.Loop);
				JsonRead(*it, "PlayOnStart", component.PlayOnStart);
				JsonRead(*it, "Spatial", component.Spatial);
				JsonRead(*it, "MinDistance", component.MinDistance);
				JsonRead(*it, "MaxDistance", component.MaxDistance);
				JsonRead(*it, "Bus", component.Bus);
			}

			if (auto it = json.find("AudioListener"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<AudioListenerComponent>();
				JsonRead(*it, "Active", component.Active);
			}

			if (auto it = json.find("Decal"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<DecalComponent>();
				JsonRead(*it, "Texture", component.TexturePath);
				JsonRead(*it, "Color", component.Color);
				JsonRead(*it, "Size", component.Size);
				JsonRead(*it, "MaxAngle", component.MaxAngle);
				JsonRead(*it, "SortOrder", component.SortOrder);
				component.Clamp();
			}

			if (auto it = json.find("ParticleEmitter"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<ParticleEmitterComponent>();
				if (auto shader = it->find("DrawShader"); shader != it->end() && shader->is_object())
					ShaderParameterFiles::Read(*shader, component.DrawShader, "The Particle Emitter of '" + entity.GetName() + "'");
				if (auto shader = it->find("MotionShader"); shader != it->end() && shader->is_object())
					ShaderParameterFiles::Read(*shader, component.MotionShader, "The Particle Emitter of '" + entity.GetName() + "'");
				JsonRead(*it, "PlayOnStart", component.PlayOnStart);
				JsonRead(*it, "Looping", component.Looping);
				JsonRead(*it, "Duration", component.Duration);
				JsonRead(*it, "Rate", component.Rate);
				JsonRead(*it, "Burst", component.Burst);
				JsonRead(*it, "MaxParticles", component.MaxParticles);
				JsonRead(*it, "Lifetime", component.Lifetime);
				JsonRead(*it, "LifetimeVariation", component.LifetimeVariation);
				JsonRead(*it, "Speed", component.Speed);
				JsonRead(*it, "SpeedVariation", component.SpeedVariation);
				JsonRead(*it, "SpreadAngle", component.SpreadAngle);
				std::string shape = ParticleShapeToString(component.Shape);
				JsonRead(*it, "Shape", shape);
				component.Shape = ParticleShapeFromString(shape).value_or(component.Shape);
				JsonRead(*it, "ShapeSize", component.ShapeSize);
				JsonRead(*it, "GravityScale", component.GravityScale);
				JsonRead(*it, "Drag", component.Drag);
				JsonRead(*it, "StartSize", component.StartSize);
				JsonRead(*it, "EndSize", component.EndSize);
				JsonRead(*it, "StartColor", component.StartColor);
				JsonRead(*it, "EndColor", component.EndColor);
				JsonRead(*it, "Intensity", component.Intensity);
				std::string blend = ParticleBlendToString(component.Blend);
				JsonRead(*it, "Blend", blend);
				component.Blend = ParticleBlendFromString(blend).value_or(component.Blend);
				JsonRead(*it, "Texture", component.TexturePath);
				JsonRead(*it, "WorldSpace", component.WorldSpace);
				JsonRead(*it, "SimulateOnGpu", component.SimulateOnGpu);
				JsonRead(*it, "Outward", component.Outward);
				JsonRead(*it, "NoiseStrength", component.NoiseStrength);
				JsonRead(*it, "NoiseFrequency", component.NoiseFrequency);
				JsonRead(*it, "NoiseSpeed", component.NoiseSpeed);
				JsonRead(*it, "FlipbookColumns", component.FlipbookColumns);
				JsonRead(*it, "FlipbookRows", component.FlipbookRows);
				JsonRead(*it, "FlipbookFps", component.FlipbookFps);
				JsonRead(*it, "FlipbookRandomStart", component.FlipbookRandomStart);
				std::string facing = ParticleFacingToString(component.Facing);
				JsonRead(*it, "Facing", facing);
				component.Facing = ParticleFacingFromString(facing).value_or(component.Facing);
				JsonRead(*it, "StretchAmount", component.StretchAmount);
				JsonRead(*it, "StartRotation", component.StartRotation);
				JsonRead(*it, "RotationVariation", component.RotationVariation);
				JsonRead(*it, "SpinSpeed", component.SpinSpeed);
				JsonRead(*it, "SpinVariation", component.SpinVariation);
				ReadCurve(*it, "SizeCurve", component.SizeCurve);
				ReadGradient(*it, "ColorGradient", component.ColorGradient);
				std::string look = ParticleLookToString(component.Look);
				JsonRead(*it, "Look", look);
				component.Look = ParticleLookFromString(look).value_or(component.Look);
				JsonRead(*it, "Meshes", component.Meshes);
				JsonRead(*it, "MeshParts", component.MeshParts);
				JsonRead(*it, "MeshMaterial", component.MeshMaterialPath);
				std::string collision = ParticleCollisionToString(component.Collision);
				JsonRead(*it, "Collision", collision);
				component.Collision = ParticleCollisionFromString(collision).value_or(component.Collision);
				JsonRead(*it, "Bounce", component.Bounce);
				JsonRead(*it, "Friction", component.Friction);
				JsonRead(*it, "MinImpactSpeed", component.MinImpactSpeed);
				JsonRead(*it, "Dust", component.Dust);
				JsonRead(*it, "DustColor", component.DustColor);
				JsonRead(*it, "DustSize", component.DustSize);
				JsonRead(*it, "LandingSound", component.LandingSound);
				JsonRead(*it, "LandingVolume", component.LandingVolume);
				JsonRead(*it, "LandingPitchVariation", component.LandingPitchVariation);
				component.Clamp();
			}

			if (auto it = json.find("Beam"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<BeamComponent>();
				ShaderParameterFiles::Read(*it, component.Shader, "The Beam of '" + entity.GetName() + "'");
				JsonRead(*it, "Active", component.Active);
				std::string endMode = BeamEndModeToString(component.EndMode);
				JsonRead(*it, "EndMode", endMode);
				component.EndMode = BeamEndModeFromString(endMode).value_or(component.EndMode);
				JsonRead(*it, "EndPoint", component.EndPoint);
				uint64_t target = 0;
				JsonRead(*it, "Target", target);
				component.Target = UUID(target);
				JsonRead(*it, "Length", component.Length);
				JsonRead(*it, "StartWidth", component.StartWidth);
				JsonRead(*it, "EndWidth", component.EndWidth);
				JsonRead(*it, "StartColor", component.StartColor);
				JsonRead(*it, "EndColor", component.EndColor);
				JsonRead(*it, "Intensity", component.Intensity);
				std::string blend = ParticleBlendToString(component.Blend);
				JsonRead(*it, "Blend", blend);
				component.Blend = ParticleBlendFromString(blend).value_or(component.Blend);
				JsonRead(*it, "Texture", component.TexturePath);
				JsonRead(*it, "TileLength", component.TileLength);
				JsonRead(*it, "ScrollSpeed", component.ScrollSpeed);
				JsonRead(*it, "Segments", component.Segments);
				JsonRead(*it, "NoiseAmplitude", component.NoiseAmplitude);
				JsonRead(*it, "NoiseFrequency", component.NoiseFrequency);
				JsonRead(*it, "NoiseSpeed", component.NoiseSpeed);
				component.Clamp();
			}

			if (auto it = json.find("Path"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<PathComponent>();
				if (auto points = it->find("Points"); points != it->end() && points->is_array())
				{
					component.Points.clear();
					for (const Json& p : *points)
					{
						if (component.Points.size() >= PathComponent::MaxPoints)
							break;
						if (!p.is_object())
							continue;
						PathPoint point;
						JsonRead(p, "Position", point.Position);
						std::string mode = "smooth";
						JsonRead(p, "Mode", mode);
						point.Mode = mode == "bezier" ? PathPointMode::Bezier : PathPointMode::Smooth;
						JsonRead(p, "In", point.InHandle);
						JsonRead(p, "Out", point.OutHandle);
						component.Points.push_back(point);
					}
				}
				JsonRead(*it, "Closed", component.Closed);
			}

			if (auto it = json.find("PathMesh"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<PathMeshComponent>();
				std::string mode = PathMeshModeToString(component.Mode);
				JsonRead(*it, "Mode", mode);
				component.Mode = PathMeshModeFromString(mode).value_or(component.Mode);
				std::string shape = PathMeshShapeToString(component.Shape);
				JsonRead(*it, "Shape", shape);
				component.Shape = PathMeshShapeFromString(shape).value_or(component.Shape);
				JsonRead(*it, "Width", component.Width);
				JsonRead(*it, "Depth", component.Depth);
				JsonRead(*it, "Radius", component.Radius);
				JsonRead(*it, "Sides", component.Sides);
				if (auto custom = it->find("CustomShape"); custom != it->end() && custom->is_array())
				{
					component.CustomShape.clear();
					for (const Json& point : *custom)
					{
						if (component.CustomShape.size() >= PathMeshSettings::MaxCustomPoints)
							break;
						if (point.is_array() && point.size() == 2 && point[0].is_number() && point[1].is_number())
							component.CustomShape.emplace_back(point[0].get<float>(), point[1].get<float>());
					}
				}
				JsonRead(*it, "Offset", component.Offset);
				JsonRead(*it, "Spacing", component.Spacing);
				JsonRead(*it, "Mesh", component.MeshPath);
				JsonRead(*it, "Material", component.MaterialPath);
				JsonRead(*it, "TileLength", component.TileLength);
				JsonRead(*it, "CastShadows", component.CastShadows);
				JsonRead(*it, "Visible", component.Visible);
				JsonRead(*it, "Collider", component.Collider);
				component.Clamp();
			}

			if (auto it = json.find("PathSpawner"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<PathSpawnerComponent>();
				std::string item = PathSpawnItemToString(component.Item);
				JsonRead(*it, "Item", item);
				component.Item = PathSpawnItemFromString(item).value_or(component.Item);
				JsonRead(*it, "Mesh", component.MeshPath);
				JsonRead(*it, "Material", component.MaterialPath);
				JsonRead(*it, "Prefab", component.PrefabPath);
				JsonRead(*it, "Spacing", component.Spacing);
				JsonRead(*it, "StartOffset", component.StartOffset);
				std::string side = PathSpawnSideToString(component.Side);
				JsonRead(*it, "Side", side);
				component.Side = PathSpawnSideFromString(side).value_or(component.Side);
				JsonRead(*it, "SideDistance", component.SideDistance);
				JsonRead(*it, "FacePath", component.FacePath);
				JsonRead(*it, "RotationJitter", component.RotationJitter);
				JsonRead(*it, "ScaleJitter", component.ScaleJitter);
				JsonRead(*it, "PositionJitter", component.PositionJitter);
				JsonRead(*it, "Seed", component.Seed);
				JsonRead(*it, "CastShadows", component.CastShadows);
				JsonRead(*it, "Visible", component.Visible);
				component.Clamp();
			}

			if (auto it = json.find("PathFollower"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<PathFollowerComponent>();
				uint64_t path = 0;
				JsonRead(*it, "Path", path);
				component.Path = UUID(path);
				JsonRead(*it, "Speed", component.Speed);
				std::string endMode = PathEndModeToString(component.EndMode);
				JsonRead(*it, "EndMode", endMode);
				component.EndMode = PathEndModeFromString(endMode).value_or(component.EndMode);
				std::string facing = PathFacingToString(component.Facing);
				JsonRead(*it, "Facing", facing);
				component.Facing = PathFacingFromString(facing).value_or(component.Facing);
				JsonRead(*it, "StartDistance", component.StartDistance);
				JsonRead(*it, "Playing", component.Playing);
				component.Clamp();
			}

			if (auto it = json.find("Trail"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<TrailComponent>();
				ShaderParameterFiles::Read(*it, component.Shader, "The Trail of '" + entity.GetName() + "'");
				JsonRead(*it, "Emitting", component.Emitting);
				JsonRead(*it, "Lifetime", component.Lifetime);
				std::string facing = TrailFacingToString(component.Facing);
				JsonRead(*it, "Facing", facing);
				component.Facing = TrailFacingFromString(facing).value_or(component.Facing);
				JsonRead(*it, "MinDistance", component.MinDistance);
				JsonRead(*it, "MaxPoints", component.MaxPoints);
				JsonRead(*it, "StartWidth", component.StartWidth);
				JsonRead(*it, "EndWidth", component.EndWidth);
				ReadCurve(*it, "WidthCurve", component.WidthCurve);
				JsonRead(*it, "StartColor", component.StartColor);
				JsonRead(*it, "EndColor", component.EndColor);
				ReadGradient(*it, "ColorGradient", component.ColorGradient);
				JsonRead(*it, "Intensity", component.Intensity);
				std::string blend = ParticleBlendToString(component.Blend);
				JsonRead(*it, "Blend", blend);
				component.Blend = ParticleBlendFromString(blend).value_or(component.Blend);
				JsonRead(*it, "Texture", component.TexturePath);
				std::string textureMode = TrailTextureModeToString(component.TextureMode);
				JsonRead(*it, "TextureMode", textureMode);
				component.TextureMode = TrailTextureModeFromString(textureMode).value_or(component.TextureMode);
				JsonRead(*it, "TileLength", component.TileLength);
				component.Clamp();
			}

			if (auto it = json.find("Effect"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<EffectComponent>();
				JsonRead(*it, "Effect", component.EffectPath);
				JsonRead(*it, "PlayOnStart", component.PlayOnStart);
				JsonRead(*it, "Looping", component.Looping);
			}

			if (auto it = json.find("EffectLayer"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<EffectLayerComponent>();
				JsonRead(*it, "Start", component.Start);
				JsonRead(*it, "Duration", component.Duration);
				ReadCurve(*it, "Fade", component.Fade);
				JsonRead(*it, "ShakeStrength", component.ShakeStrength);
				JsonRead(*it, "ShakeLength", component.ShakeLength);
				JsonRead(*it, "ShakeRadius", component.ShakeRadius);
				EffectSystem::Clamp(component);
			}

			if (auto it = json.find("EffectShape"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<EffectShapeComponent>();
				std::string shape = EffectShapeTypeToString(component.Shape);
				JsonRead(*it, "Shape", shape);
				component.Shape = EffectShapeTypeFromString(shape).value_or(component.Shape);
				JsonRead(*it, "Radius", component.Radius);
				JsonRead(*it, "InnerRadius", component.InnerRadius);
				JsonRead(*it, "TopRadius", component.TopRadius);
				JsonRead(*it, "Height", component.Height);
				JsonRead(*it, "Arc", component.Arc);
				JsonRead(*it, "Segments", component.Segments);
				JsonRead(*it, "Playing", component.Playing);
				JsonRead(*it, "Loop", component.Loop);
				JsonRead(*it, "Duration", component.Duration);
				ReadCurve(*it, "SizeCurve", component.SizeCurve);
				ReadGradient(*it, "ColorGradient", component.ColorGradient);
				ReadCurve(*it, "DissolveCurve", component.DissolveCurve);
				JsonRead(*it, "SpinSpeed", component.SpinSpeed);
				JsonRead(*it, "Color", component.Color);
				JsonRead(*it, "Intensity", component.Intensity);
				std::string blend = ParticleBlendToString(component.Blend);
				JsonRead(*it, "Blend", blend);
				component.Blend = ParticleBlendFromString(blend).value_or(component.Blend);
				JsonRead(*it, "Texture", component.TexturePath);
				JsonRead(*it, "Tiling", component.Tiling);
				JsonRead(*it, "Scroll", component.Scroll);
				JsonRead(*it, "EdgeFade", component.EdgeFade);
				JsonRead(*it, "Rim", component.Rim);
				JsonRead(*it, "Dissolve", component.Dissolve);
				JsonRead(*it, "DissolveEdgeWidth", component.DissolveEdgeWidth);
				JsonRead(*it, "DissolveEdgeColor", component.DissolveEdgeColor);
				JsonRead(*it, "DissolveScale", component.DissolveScale);
				JsonRead(*it, "Distortion", component.Distortion);
				JsonRead(*it, "DistortionScale", component.DistortionScale);
				JsonRead(*it, "DistortionSpeed", component.DistortionSpeed);
				component.Clamp();
			}

			if (auto it = json.find("Text"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<TextComponent>();
				JsonRead(*it, "Text", component.Text);
				JsonRead(*it, "Font", component.FontPath);
				JsonRead(*it, "Size", component.Size);
				JsonRead(*it, "Rich", component.Rich);
				JsonRead(*it, "BoldFont", component.BoldFontPath);
				JsonRead(*it, "ItalicFont", component.ItalicFontPath);
				JsonRead(*it, "BoldItalicFont", component.BoldItalicFontPath);
				JsonRead(*it, "VisibleCharacters", component.VisibleCharacters);
				component.VisibleCharacters = std::max(component.VisibleCharacters, -1);
				JsonRead(*it, "TypingSpeed", component.TypingSpeed);
				component.TypingSpeed = std::isfinite(component.TypingSpeed) ? std::clamp(component.TypingSpeed, 0.0f, 10000.0f) : 0.0f;
				JsonRead(*it, "Color", component.Color);
				std::string alignment = TextAlignmentToString(component.Alignment);
				JsonRead(*it, "Alignment", alignment);
				component.Alignment = TextAlignmentFromString(alignment);
				std::string verticalAlignment = TextVerticalAlignmentToString(component.VerticalAlignment);
				JsonRead(*it, "VerticalAlignment", verticalAlignment);
				component.VerticalAlignment = TextVerticalAlignmentFromString(verticalAlignment);
				JsonRead(*it, "BoxSize", component.BoxSize);
				JsonRead(*it, "Wrap", component.Wrap);
				std::string overflow = TextOverflowToString(component.Overflow);
				JsonRead(*it, "Overflow", overflow);
				component.Overflow = TextOverflowFromString(overflow);
				JsonRead(*it, "LineSpacing", component.LineSpacing);
				JsonRead(*it, "OutlineWidth", component.OutlineWidth);
				JsonRead(*it, "OutlineColor", component.OutlineColor);
				JsonRead(*it, "FaceCamera", component.FaceCamera);
				JsonRead(*it, "ThemeColor", component.ThemeColor);
				std::string textStyle;
				JsonRead(*it, "Style", textStyle);
				component.Style = textStyle.empty() ? UITextStyleKind::None : UITextStyleKindFromString(textStyle).value_or(UITextStyleKind::None);
				JsonRead(*it, "Visible", component.Visible);
			}

			if (auto it = json.find("UICanvas"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<UICanvasComponent>();
				JsonRead(*it, "ReferenceSize", component.ReferenceSize);
				std::string scaleMode = UIScaleModeToString(component.ScaleMode);
				JsonRead(*it, "ScaleMode", scaleMode);
				component.ScaleMode = UIScaleModeFromString(scaleMode);
				JsonRead(*it, "SortOrder", component.SortOrder);
				JsonRead(*it, "Visible", component.Visible);
				JsonRead(*it, "Modal", component.Modal);
				JsonRead(*it, "Theme", component.Theme);
			}

			if (auto it = json.find("UIRect"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<UIRectComponent>();
				JsonRead(*it, "AnchorMin", component.AnchorMin);
				JsonRead(*it, "AnchorMax", component.AnchorMax);
				JsonRead(*it, "Pivot", component.Pivot);
				JsonRead(*it, "OffsetMin", component.OffsetMin);
				JsonRead(*it, "OffsetMax", component.OffsetMax);
				JsonRead(*it, "Visible", component.Visible);
				JsonRead(*it, "Interactable", component.Interactable);
				JsonRead(*it, "Focusable", component.Focusable);
				JsonRead(*it, "StyleClass", component.StyleClass);
				JsonRead(*it, "Tooltip", component.Tooltip);
				JsonRead(*it, "AccessibleName", component.AccessibleName);
				std::string widthSizing = UISizingToString(component.WidthSizing), heightSizing = UISizingToString(component.HeightSizing);
				JsonRead(*it, "WidthSizing", widthSizing);
				JsonRead(*it, "HeightSizing", heightSizing);
				component.WidthSizing = UISizingFromString(widthSizing);
				component.HeightSizing = UISizingFromString(heightSizing);
			}

			if (auto it = json.find("UIImage"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<UIImageComponent>();
				JsonRead(*it, "Texture", component.TexturePath);
				JsonRead(*it, "Color", component.Color);
				JsonRead(*it, "CornerRadius", component.CornerRadius);
				JsonRead(*it, "BorderWidth", component.BorderWidth);
				JsonRead(*it, "BorderColor", component.BorderColor);
				JsonRead(*it, "SliceBorder", component.SliceBorder);
				JsonRead(*it, "ThemeStyle", component.ThemeStyle);
				JsonRead(*it, "Visible", component.Visible);
			}

			if (auto it = json.find("UILayout"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<UILayoutComponent>();
				std::string direction = UILayoutDirectionToString(component.Direction);
				std::string mainAlignment = UIAlignmentToString(component.MainAlignment), crossAlignment = UIAlignmentToString(component.CrossAlignment);
				JsonRead(*it, "Direction", direction);
				JsonRead(*it, "Spacing", component.Spacing);
				JsonRead(*it, "Padding", component.Padding);
				JsonRead(*it, "MainAlignment", mainAlignment);
				JsonRead(*it, "CrossAlignment", crossAlignment);
				JsonRead(*it, "Columns", component.Columns);
				component.Direction = UILayoutDirectionFromString(direction);
				component.MainAlignment = UIAlignmentFromString(mainAlignment);
				component.CrossAlignment = UIAlignmentFromString(crossAlignment);
			}

			if (auto it = json.find("UIScroll"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<UIScrollComponent>();
				JsonRead(*it, "Horizontal", component.Horizontal);
				JsonRead(*it, "Vertical", component.Vertical);
				JsonRead(*it, "ScrollPosition", component.ScrollPosition);
				JsonRead(*it, "WheelSpeed", component.WheelSpeed);
				JsonRead(*it, "ShowScrollbars", component.ShowScrollbars);
			}

			if (auto it = json.find("UIButton"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<UIButtonComponent>();
				// Only the colors a button sets are saved; the others come from the theme.
				const auto readColor = [&](const char* key, std::optional<glm::vec4>& color)
				{
					if (auto value = it->find(key); value != it->end() && value->is_array() && value->size() == 4
						&& std::all_of(value->begin(), value->end(), [](const Json& channel) { return channel.is_number(); }))
						color = value->get<glm::vec4>();
				};
				readColor("NormalColor", component.NormalColor);
				readColor("HoverColor", component.HoverColor);
				readColor("PressedColor", component.PressedColor);
				readColor("DisabledColor", component.DisabledColor);
			}

			if (auto it = json.find("UIToggle"); it != json.end())
				JsonRead(*it, "On", entity.AddOrReplaceComponent<UIToggleComponent>().On);

			if (auto it = json.find("UISlider"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<UISliderComponent>();
				JsonRead(*it, "Min", component.Min);
				JsonRead(*it, "Max", component.Max);
				JsonRead(*it, "Step", component.Step);
				JsonRead(*it, "Value", component.Value);
			}

			if (auto it = json.find("UIDropdown"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<UIDropdownComponent>();
				JsonRead(*it, "Options", component.Options);
				JsonRead(*it, "Selected", component.Selected);
			}

			if (auto it = json.find("UITextInput"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<UITextInputComponent>();
				JsonRead(*it, "Placeholder", component.Placeholder);
				JsonRead(*it, "MultiLine", component.MultiLine);
				JsonRead(*it, "Password", component.Password);
				JsonRead(*it, "MaxLength", component.MaxLength);
				component.MaxLength = std::max(component.MaxLength, 0);
			}

			// Files from before 0.11 have none.
			if (auto it = json.find("UIBinding"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<UIBindingComponent>();
				JsonRead(*it, "Action", component.Action);
				std::string kind = UIBindingKindToString(component.Kind);
				JsonRead(*it, "Kind", kind);
				if (const std::optional<UIBindingKind> parsed = UIBindingKindFromString(kind))
					component.Kind = *parsed;
			}

			if (auto it = json.find("Prefab"); it != json.end())
			{
				auto& component = entity.AddOrReplaceComponent<PrefabComponent>();
				JsonRead(*it, "Prefab", component.PrefabPath);
				JsonRead(*it, "Linked", component.Linked);
				if (auto kept = it->find("Kept"); kept != it->end() && kept->is_array() && !kept->empty())
					component.KeptOverrides = kept->dump();
				if (auto unexpanded = it->find("Unexpanded"); unexpanded != it->end() && unexpanded->is_object())
					component.Unexpanded = unexpanded->dump();
			}
		}

	}

	Json SceneSerializer::SerializeEntity(Entity entity)
	{
		Json json;
		json["ID"] = static_cast<uint64_t>(entity.GetUUID());
		json["Name"] = entity.GetName();
		json["Parent"] = static_cast<uint64_t>(entity.GetComponent<RelationshipComponent>().Parent);
		if (entity.GetComponent<TagComponent>().KeepAcrossScenes)
			json["KeepAcrossScenes"] = true;
		if (entity.GetComponent<TagComponent>().Pinned)
			json["Pinned"] = true;
		if (!entity.GetComponent<TagComponent>().Active)
			json["Active"] = false;
		if (const std::vector<std::string>& tags = entity.GetComponent<TagComponent>().Tags; !tags.empty())
			json["Tags"] = tags;
		// Only a top-level entity is filed under a group, and only one the scene has.
		if (const UUID group = entity.GetComponent<TagComponent>().Group; group.IsValid() && !entity.GetParent() && entity.GetScene()->FindGroup(group))
			json["Group"] = static_cast<uint64_t>(group);

		{
			const TransformComponent& transform = entity.GetComponent<TransformComponent>();
			Json& t = json["Transform"];
			t["Translation"] = transform.Translation;
			t["RotationEuler"] = transform.GetRotationEuler();
			t["Scale"] = transform.Scale;
		}

		if (const auto* c = entity.TryGetComponent<MeshRendererComponent>())
		{
			Json& j = json["MeshRenderer"];
			j["Mesh"] = c->MeshPath;
			j["Material"] = c->MaterialPath;
			j["CastShadows"] = c->CastShadows;
			j["Visible"] = c->Visible;
			if (c->OverrideColor)
				j["OverrideColor"] = *c->OverrideColor;
			if (!c->MaterialColors.empty())
			{
				Json colors = Json::array();
				for (const MeshMaterialColor& color : c->MaterialColors)
					colors.push_back({ { "Material", color.Material }, { "Color", color.Color } });
				j["MaterialColors"] = colors;
			}
			if (!c->HiddenParts.empty())
				j["HiddenParts"] = c->HiddenParts;
		}

		if (const auto* c = entity.TryGetComponent<MeshInstancesComponent>())
		{
			Json& j = json["MeshInstances"];
			j["Mesh"] = c->MeshPath;
			j["Material"] = c->MaterialPath;
			j["CastShadows"] = c->CastShadows;
			j["Visible"] = c->Visible;
			Json instances = Json::array();
			for (const MeshInstance& instance : c->Instances)
			{
				instances.push_back({ instance.Position.x, instance.Position.y, instance.Position.z, instance.Rotation.x, instance.Rotation.y,
					instance.Rotation.z, instance.Scale.x, instance.Scale.y, instance.Scale.z });
			}
			j["Instances"] = std::move(instances);
		}

		if (const auto* c = entity.TryGetComponent<TerrainComponent>())
		{
			Json& j = json["Terrain"];
			j["Path"] = c->TerrainPath;
			j["Size"] = c->Size;
			j["CastShadows"] = c->CastShadows;
			j["Visible"] = c->Visible;
			j["Collision"] = c->Collision;
			Json layers = Json::array();
			for (const TerrainLayer& layer : c->Layers)
			{
				Json entry;
				entry["Albedo"] = layer.AlbedoPath;
				entry["Normal"] = layer.NormalPath;
				entry["Tint"] = layer.Tint;
				entry["TileSize"] = layer.TileSize;
				entry["Roughness"] = layer.Roughness;
				entry["Metallic"] = layer.Metallic;
				entry["NormalStrength"] = layer.NormalStrength;
				layers.push_back(std::move(entry));
			}
			j["Layers"] = std::move(layers);
		}

		if (const auto* c = entity.TryGetComponent<VoxelTerrainComponent>())
		{
			Json& j = json["VoxelTerrain"];
			j["Path"] = c->VoxelPath;
			j["Size"] = glm::vec3(c->Size);
			j["VoxelSize"] = c->VoxelSize;
			j["Style"] = c->Style == VoxelStyle::Smooth ? "Smooth" : "Blocky";
			j["CastShadows"] = c->CastShadows;
			j["Visible"] = c->Visible;
			j["Collision"] = c->Collision;
			j["NavRebuild"] = c->NavRebuild;
			j["DebrisAmount"] = c->DebrisAmount;
			j["DebrisSize"] = c->DebrisSize;
			j["DebrisLifetime"] = c->DebrisLifetime;
			Json materials = Json::array();
			for (const VoxelMaterial& material : c->Materials)
			{
				Json entry;
				entry["Name"] = material.Name;
				entry["Color"] = material.Color;
				entry["Top"] = material.TopTexture;
				entry["Side"] = material.SideTexture;
				entry["Bottom"] = material.BottomTexture;
				entry["Roughness"] = material.Roughness;
				entry["Hits"] = material.Hits;
				entry["Debris"] = material.DebrisMesh;
				materials.push_back(std::move(entry));
			}
			j["Materials"] = std::move(materials);
		}

		if (const auto* c = entity.TryGetComponent<CameraComponent>())
		{
			Json& j = json["Camera"];
			j["Projection"] = c->Projection == ProjectionType::Orthographic ? "Orthographic" : "Perspective";
			j["FieldOfView"] = glm::degrees(c->FieldOfView);
			j["OrthographicSize"] = c->OrthographicSize;
			j["NearClip"] = c->NearClip;
			j["FarClip"] = c->FarClip;
			j["Primary"] = c->Primary;
			if (!c->TargetTexture.empty())
				j["TargetTexture"] = c->TargetTexture;
		}

		if (const auto* c = entity.TryGetComponent<ScreenEffectsComponent>())
		{
			Json effects = Json::array();
			for (const ScreenEffect& effect : c->Effects)
			{
				Json e;
				e["Enabled"] = effect.Enabled;
				ShaderParameterFiles::Write(effect.Parameters, e);
				effects.push_back(std::move(e));
			}
			json["ScreenEffects"]["Effects"] = std::move(effects);
		}

		if (const auto* c = entity.TryGetComponent<Camera2DComponent>())
		{
			Json& j = json["Camera2D"];
			j["Zoom"] = c->Zoom;
			j["PixelPerfect"] = c->PixelPerfect;
			j["PixelsPerUnit"] = c->PixelsPerUnit;
			j["Follow"] = static_cast<uint64_t>(c->Follow);
			j["FollowOffset"] = c->FollowOffset;
			j["FollowSmoothing"] = c->FollowSmoothing;
			j["UseLimits"] = c->UseLimits;
			j["LimitMin"] = c->LimitMin;
			j["LimitMax"] = c->LimitMax;
		}

		if (const auto* c = entity.TryGetComponent<SpriteRendererComponent>())
		{
			Json& j = json["SpriteRenderer"];
			j["Texture"] = c->TexturePath;
			j["Color"] = c->Color;
			j["Region"] = c->Region;
			j["Pivot"] = c->Pivot;
			j["PixelsPerUnit"] = c->PixelsPerUnit;
			j["FlipX"] = c->FlipX;
			j["FlipY"] = c->FlipY;
			j["Filter"] = TextureFilterToString(c->Filter);
			j["SortingLayer"] = c->SortingLayer;
			j["OrderInLayer"] = c->OrderInLayer;
			j["DrawMode"] = SpriteDrawModeToString(c->DrawMode);
			j["Size"] = c->Size;
			j["Border"] = c->Border;
			j["Visible"] = c->Visible;
			ShaderParameterFiles::Write(c->Shader, j);
		}

		if (const auto* c = entity.TryGetComponent<SpriteAnimatorComponent>())
		{
			Json& j = json["SpriteAnimator"];
			j["Frames"] = c->FramesPath;
			j["Clip"] = c->Clip;
			j["StartFrame"] = c->StartFrame;
			j["PlayOnStart"] = c->PlayOnStart;
			j["Speed"] = c->Speed;
		}

		if (const auto* c = entity.TryGetComponent<TimelineComponent>())
		{
			Json& j = json["Timeline"];
			j["Timeline"] = c->TimelinePath;
			j["PlayOnStart"] = c->PlayOnStart;
			j["Speed"] = c->Speed;
		}

		if (const auto* c = entity.TryGetComponent<TileMapComponent>())
		{
			Json& j = json["TileMap"];
			j["TileSet"] = c->TileSetPath;
			j["CellSize"] = c->CellSize;
			j["Color"] = c->Color;
			j["SortingLayer"] = c->SortingLayer;
			j["OrderInLayer"] = c->OrderInLayer;
			j["Visible"] = c->Visible;
			j["Collision"] = c->Collision;
			j["Cells"] = TileMapSystem::SaveCells(c->Cells);
		}

		if (const auto* c = entity.TryGetComponent<DirectionalLightComponent>())
		{
			Json& j = json["DirectionalLight"];
			j["Color"] = c->Color;
			j["Intensity"] = c->Intensity;
			j["CastShadows"] = c->CastShadows;
		}

		if (const auto* c = entity.TryGetComponent<PointLightComponent>())
		{
			Json& j = json["PointLight"];
			j["Color"] = c->Color;
			j["Intensity"] = c->Intensity;
			j["Range"] = c->Range;
		}

		if (const auto* c = entity.TryGetComponent<SpotLightComponent>())
		{
			Json& j = json["SpotLight"];
			j["Color"] = c->Color;
			j["Intensity"] = c->Intensity;
			j["Range"] = c->Range;
			j["InnerAngle"] = glm::degrees(c->InnerAngle);
			j["OuterAngle"] = glm::degrees(c->OuterAngle);
		}

		if (const auto* c = entity.TryGetComponent<AreaLightComponent>())
		{
			Json& j = json["AreaLight"];
			j["Shape"] = AreaLightShapeName(c->Shape);
			j["Color"] = c->Color;
			j["Intensity"] = c->Intensity;
			j["Range"] = c->Range;
			j["Width"] = c->Width;
			j["Height"] = c->Height;
			j["Radius"] = c->Radius;
			j["Length"] = c->Length;
			j["TwoSided"] = c->TwoSided;
			j["CastShadows"] = c->CastShadows;
		}

		if (const auto* c = entity.TryGetComponent<GIVolumeComponent>())
		{
			Json& j = json["GIVolume"];
			j["Size"] = c->Size;
			j["ProbeSpacing"] = c->ProbeSpacing;
			j["Bounces"] = c->Bounces;
			j["Intensity"] = c->Intensity;
			j["Fade"] = c->Fade;
		}

		if (const auto* c = entity.TryGetComponent<ReflectionProbeComponent>())
		{
			Json& j = json["ReflectionProbe"];
			j["Size"] = c->Size;
			j["BoxProjection"] = c->BoxProjection;
			j["Intensity"] = c->Intensity;
			j["Fade"] = c->Fade;
		}

		if (const auto* c = entity.TryGetComponent<SkyLightComponent>())
		{
			Json& j = json["SkyLight"];
			j["Environment"] = c->EnvironmentPath;
			j["Intensity"] = c->Intensity;
			j["Rotation"] = glm::degrees(c->Rotation);
			j["SkyboxBlur"] = c->SkyboxBlur;
			Json& sky = j["ProceduralSky"];
			sky["ZenithColor"] = c->Sky.ZenithColor;
			sky["HorizonColor"] = c->Sky.HorizonColor;
			sky["GroundColor"] = c->Sky.GroundColor;
			sky["SunIntensity"] = c->Sky.SunIntensity;
			sky["SunAngularRadius"] = c->Sky.SunAngularRadius;
		}

		if (const auto* c = entity.TryGetComponent<RigidBodyComponent>())
		{
			Json& j = json["RigidBody"];
			j["Type"] = RigidBodyTypeToString(c->Type);
			j["Mass"] = c->Mass;
			j["LinearDamping"] = c->LinearDamping;
			j["AngularDamping"] = c->AngularDamping;
			j["GravityScale"] = c->GravityScale;
			j["Friction"] = c->Friction;
			j["Restitution"] = c->Restitution;
			j["IsTrigger"] = c->IsTrigger;
			j["LockRotationX"] = c->LockRotationX;
			j["LockRotationY"] = c->LockRotationY;
			j["LockRotationZ"] = c->LockRotationZ;
			j["ContinuousCollision"] = c->ContinuousCollision;
		}

		if (const auto* c = entity.TryGetComponent<BoxColliderComponent>())
		{
			Json& j = json["BoxCollider"];
			j["HalfExtents"] = c->HalfExtents;
			j["Offset"] = c->Offset;
		}

		if (const auto* c = entity.TryGetComponent<SphereColliderComponent>())
		{
			Json& j = json["SphereCollider"];
			j["Radius"] = c->Radius;
			j["Offset"] = c->Offset;
		}

		if (const auto* c = entity.TryGetComponent<CapsuleColliderComponent>())
		{
			Json& j = json["CapsuleCollider"];
			j["Radius"] = c->Radius;
			j["HalfHeight"] = c->HalfHeight;
			j["Offset"] = c->Offset;
		}

		if (const auto* c = entity.TryGetComponent<MeshColliderComponent>())
		{
			Json& j = json["MeshCollider"];
			j["UseMeshRenderer"] = c->UseMeshRenderer;
		}

		if (const auto* c = entity.TryGetComponent<CharacterControllerComponent>())
		{
			Json& j = json["CharacterController"];
			j["Radius"] = c->Radius;
			j["Height"] = c->Height;
			j["Offset"] = c->Offset;
			j["MaxSlope"] = c->MaxSlope;
			j["StepHeight"] = c->StepHeight;
			j["GravityScale"] = c->GravityScale;
			j["Mass"] = c->Mass;
			j["PushStrength"] = c->PushStrength;
		}

		if (const auto* c = entity.TryGetComponent<JointComponent>())
		{
			Json& j = json["Joint"];
			j["Type"] = JointTypeToString(c->Type);
			j["ConnectedEntity"] = static_cast<uint64_t>(c->ConnectedEntity);
			j["Anchor"] = c->Anchor;
			j["Axis"] = c->Axis;
			j["ConnectedAnchor"] = c->ConnectedAnchor;
			j["CollideConnected"] = c->CollideConnected;
			j["UseLimits"] = c->UseLimits;
			j["MinAngle"] = c->MinAngle;
			j["MaxAngle"] = c->MaxAngle;
			j["MinPosition"] = c->MinPosition;
			j["MaxPosition"] = c->MaxPosition;
			j["SwingLimit"] = c->SwingLimit;
			j["TwistLimit"] = c->TwistLimit;
			j["AutoLength"] = c->AutoLength;
			j["Length"] = c->Length;
			j["SpringFrequency"] = c->SpringFrequency;
			j["SpringDamping"] = c->SpringDamping;
			j["Motor"] = JointMotorToString(c->Motor);
			j["MotorTarget"] = c->MotorTarget;
			j["MotorMaxForce"] = c->MotorMaxForce;
			j["BreakForce"] = c->BreakForce;
			j["BreakTorque"] = c->BreakTorque;
		}

		if (const auto* c = entity.TryGetComponent<RagdollComponent>())
		{
			Json& j = json["Ragdoll"];
			j["Active"] = c->Active;
			j["Mass"] = c->Mass;
			j["BlendTime"] = c->BlendTime;
			j["Friction"] = c->Friction;
			j["LinearDamping"] = c->LinearDamping;
			j["AngularDamping"] = c->AngularDamping;
			j["BodiesCollide"] = c->BodiesCollide;
			Json bones = Json::array();
			for (const RagdollBone& bone : c->Bones)
			{
				bones.push_back({ { "Bone", bone.Bone }, { "EndBone", bone.EndBone }, { "Length", bone.Length }, { "Radius", bone.Radius }, { "MassShare", bone.MassShare },
					{ "Joint", RagdollJointToString(bone.Joint) }, { "SwingLimit", bone.SwingLimit }, { "TwistLimit", bone.TwistLimit },
					{ "MinAngle", bone.MinAngle }, { "MaxAngle", bone.MaxAngle } });
			}
			j["Bones"] = std::move(bones);
		}

		if (const auto* c = entity.TryGetComponent<RigidBody2DComponent>())
		{
			Json& j = json["RigidBody2D"];
			j["Type"] = RigidBodyTypeToString(c->Type);
			j["Mass"] = c->Mass;
			j["LinearDamping"] = c->LinearDamping;
			j["AngularDamping"] = c->AngularDamping;
			j["GravityScale"] = c->GravityScale;
			j["Friction"] = c->Friction;
			j["Restitution"] = c->Restitution;
			j["IsTrigger"] = c->IsTrigger;
			j["FixedRotation"] = c->FixedRotation;
			j["ContinuousCollision"] = c->ContinuousCollision;
			j["OneWay"] = c->OneWay;
		}

		if (const auto* c = entity.TryGetComponent<BoxCollider2DComponent>())
		{
			Json& j = json["BoxCollider2D"];
			j["HalfExtents"] = c->HalfExtents;
			j["Offset"] = c->Offset;
		}

		if (const auto* c = entity.TryGetComponent<CircleCollider2DComponent>())
		{
			Json& j = json["CircleCollider2D"];
			j["Radius"] = c->Radius;
			j["Offset"] = c->Offset;
		}

		if (const auto* c = entity.TryGetComponent<CapsuleCollider2DComponent>())
		{
			Json& j = json["CapsuleCollider2D"];
			j["Radius"] = c->Radius;
			j["HalfHeight"] = c->HalfHeight;
			j["Offset"] = c->Offset;
		}

		if (const auto* c = entity.TryGetComponent<ScriptComponent>())
		{
			Json& j = json["Script"];
			j["Script"] = c->ScriptPath;
			j["Class"] = c->ClassName;
			j["RunWhilePaused"] = c->RunWhilePaused;
			Json fields = Json::object();
			for (const auto& [name, value] : c->Fields)
				fields[name] = SerializeScriptField(value);
			j["Fields"] = fields;
		}

		if (const auto* c = entity.TryGetComponent<AnimatorComponent>())
		{
			Json& j = json["Animator"];
			j["Clip"] = c->Clip;
			j["PlayOnStart"] = c->PlayOnStart;
			j["Loop"] = c->Loop;
			j["Speed"] = c->Speed;
			if (!c->Layers.empty())
			{
				Json layers = Json::array();
				for (const AnimationLayer& layer : c->Layers)
				{
					layers.push_back({ { "Name", layer.Name }, { "Clip", layer.Clip }, { "Mask", layer.Mask },
						{ "Blend", AnimationLayerBlendToString(layer.Blend) }, { "Weight", layer.Weight }, { "Loop", layer.Loop }, { "Speed", layer.Speed } });
				}
				j["Layers"] = std::move(layers);
			}
			if (!c->Parameters.empty())
			{
				Json parameters = Json::array();
				for (const AnimatorParameter& parameter : c->Parameters)
					parameters.push_back({ { "Name", parameter.Name }, { "Value", parameter.Value }, { "Type", AnimatorParameterTypeToString(parameter.Type) } });
				j["Parameters"] = std::move(parameters);
			}
			if (!c->BlendSpaces.empty())
			{
				Json spaces = Json::array();
				for (const BlendSpace& space : c->BlendSpaces)
				{
					Json points = Json::array();
					for (const BlendSpacePoint& point : space.Points)
						points.push_back({ { "Clip", point.Clip }, { "X", point.Position.x }, { "Y", point.Position.y } });
					spaces.push_back({ { "Name", space.Name }, { "TwoD", space.TwoD }, { "ParameterX", space.ParameterX },
						{ "ParameterY", space.ParameterY }, { "Points", std::move(points) } });
				}
				j["BlendSpaces"] = std::move(spaces);
			}
			if (!c->States.empty())
			{
				Json states = Json::array();
				for (const AnimationState& state : c->States)
				{
					states.push_back({ { "Name", state.Name }, { "Motion", state.Motion }, { "Speed", state.Speed }, { "Loop", state.Loop },
						{ "Position", Json::array({ state.Position.x, state.Position.y }) } });
				}
				j["States"] = std::move(states);
				j["StartState"] = c->StartState;
			}
			if (!c->Transitions.empty())
			{
				Json transitions = Json::array();
				for (const AnimationTransition& transition : c->Transitions)
				{
					Json conditions = Json::array();
					for (const TransitionCondition& condition : transition.Conditions)
						conditions.push_back({ { "Parameter", condition.Parameter }, { "Test", TransitionTestToString(condition.Test) }, { "Value", condition.Value } });
					transitions.push_back({ { "From", transition.From }, { "To", transition.To }, { "Fade", transition.Fade },
						{ "HasExitTime", transition.HasExitTime }, { "ExitTime", transition.ExitTime }, { "Conditions", std::move(conditions) } });
				}
				j["Transitions"] = std::move(transitions);
			}
			if (!c->ClipSources.empty())
				j["ClipSources"] = c->ClipSources;
			if (!c->BoneMap.empty())
			{
				Json map = Json::array();
				for (const BoneMapping& mapping : c->BoneMap)
					map.push_back({ { "Source", mapping.Source }, { "Target", mapping.Target } });
				j["BoneMap"] = std::move(map);
			}
			if (!c->IK.empty() || c->IKLowerHips)
			{
				Json chains = Json::array();
				for (const IKChain& chain : c->IK)
				{
					chains.push_back({ { "Name", chain.Name }, { "Type", IKTypeToString(chain.Type) }, { "Active", chain.Active }, { "Bone", chain.Bone },
						{ "Target", static_cast<uint64_t>(chain.Target) }, { "TargetPosition", { chain.TargetPosition.x, chain.TargetPosition.y, chain.TargetPosition.z } },
						{ "Weight", chain.Weight }, { "Pole", static_cast<uint64_t>(chain.Pole) }, { "Bend", IKBendToString(chain.Bend) }, { "Ground", chain.Ground }, { "AutoGroundRange", chain.AutoGroundRange }, { "GroundRange", chain.GroundRange },
						{ "AlignToGround", chain.AlignToGround }, { "Forward", IKAxisToString(chain.Forward) }, { "MaxAngle", chain.MaxAngle } });
				}
				j["IK"] = std::move(chains);
				j["IKLowerHips"] = c->IKLowerHips;
			}
			if (c->RootMotion || !c->RootBone.empty() || c->RootMotionY)
			{
				j["RootMotion"] = c->RootMotion;
				j["RootBone"] = c->RootBone;
				j["RootMotionY"] = c->RootMotionY;
			}
		}

		if (const auto* c = entity.TryGetComponent<NavAgentComponent>())
		{
			Json& j = json["NavAgent"];
			j["Speed"] = c->Speed;
			j["Acceleration"] = c->Acceleration;
			j["Radius"] = c->Radius;
			j["Height"] = c->Height;
			j["BaseOffset"] = c->BaseOffset;
			j["StoppingDistance"] = c->StoppingDistance;
			j["TurnSpeed"] = c->TurnSpeed;
			j["AvoidOthers"] = c->AvoidOthers;
		}

		if (const auto* c = entity.TryGetComponent<NavLinkComponent>())
		{
			Json& j = json["NavLink"];
			j["End"] = c->End;
			j["TwoWay"] = c->TwoWay;
			j["Kind"] = c->Kind == NavLinkKind::Climb ? "Climb" : "Jump";
		}

		if (const auto* c = entity.TryGetComponent<BoneAttachmentComponent>())
			json["BoneAttachment"]["Bone"] = c->Bone;

		if (const auto* c = entity.TryGetComponent<AudioSourceComponent>())
		{
			Json& j = json["AudioSource"];
			j["Clip"] = c->ClipPath;
			j["Volume"] = c->Volume;
			j["Pitch"] = c->Pitch;
			j["Loop"] = c->Loop;
			j["PlayOnStart"] = c->PlayOnStart;
			j["Spatial"] = c->Spatial;
			j["MinDistance"] = c->MinDistance;
			j["MaxDistance"] = c->MaxDistance;
			j["Bus"] = c->Bus;
		}

		if (const auto* c = entity.TryGetComponent<AudioListenerComponent>())
			json["AudioListener"]["Active"] = c->Active;

		if (const auto* c = entity.TryGetComponent<DecalComponent>())
		{
			Json& j = json["Decal"];
			j["Texture"] = c->TexturePath;
			j["Color"] = c->Color;
			j["Size"] = c->Size;
			j["MaxAngle"] = c->MaxAngle;
			j["SortOrder"] = c->SortOrder;
		}

		if (const auto* c = entity.TryGetComponent<ParticleEmitterComponent>())
		{
			Json& j = json["ParticleEmitter"];
			if (!c->DrawShader.ShaderPath.empty())
				ShaderParameterFiles::Write(c->DrawShader, j["DrawShader"]);
			if (!c->MotionShader.ShaderPath.empty())
				ShaderParameterFiles::Write(c->MotionShader, j["MotionShader"]);
			j["PlayOnStart"] = c->PlayOnStart;
			j["Looping"] = c->Looping;
			j["Duration"] = c->Duration;
			j["Rate"] = c->Rate;
			j["Burst"] = c->Burst;
			j["MaxParticles"] = c->MaxParticles;
			j["Lifetime"] = c->Lifetime;
			j["LifetimeVariation"] = c->LifetimeVariation;
			j["Speed"] = c->Speed;
			j["SpeedVariation"] = c->SpeedVariation;
			j["SpreadAngle"] = c->SpreadAngle;
			j["Shape"] = ParticleShapeToString(c->Shape);
			j["ShapeSize"] = c->ShapeSize;
			j["GravityScale"] = c->GravityScale;
			j["Drag"] = c->Drag;
			j["StartSize"] = c->StartSize;
			j["EndSize"] = c->EndSize;
			j["StartColor"] = c->StartColor;
			j["EndColor"] = c->EndColor;
			j["Intensity"] = c->Intensity;
			j["Blend"] = ParticleBlendToString(c->Blend);
			j["Texture"] = c->TexturePath;
			j["WorldSpace"] = c->WorldSpace;
			j["SimulateOnGpu"] = c->SimulateOnGpu;
			j["Outward"] = c->Outward;
			j["NoiseStrength"] = c->NoiseStrength;
			j["NoiseFrequency"] = c->NoiseFrequency;
			j["NoiseSpeed"] = c->NoiseSpeed;
			j["FlipbookColumns"] = c->FlipbookColumns;
			j["FlipbookRows"] = c->FlipbookRows;
			j["FlipbookFps"] = c->FlipbookFps;
			j["FlipbookRandomStart"] = c->FlipbookRandomStart;
			j["Facing"] = ParticleFacingToString(c->Facing);
			j["StretchAmount"] = c->StretchAmount;
			j["StartRotation"] = c->StartRotation;
			j["RotationVariation"] = c->RotationVariation;
			j["SpinSpeed"] = c->SpinSpeed;
			j["SpinVariation"] = c->SpinVariation;
			WriteCurve(j, "SizeCurve", c->SizeCurve);
			WriteGradient(j, "ColorGradient", c->ColorGradient);
			// Debris settings are written only for mesh emitters, keeping sprite emitters' entries as they were.
			if (c->Look == ParticleLook::Mesh)
			{
				j["Look"] = ParticleLookToString(c->Look);
				j["Meshes"] = c->Meshes;
				j["MeshParts"] = c->MeshParts;
				j["MeshMaterial"] = c->MeshMaterialPath;
				j["Collision"] = ParticleCollisionToString(c->Collision);
				j["Bounce"] = c->Bounce;
				j["Friction"] = c->Friction;
				j["MinImpactSpeed"] = c->MinImpactSpeed;
				j["Dust"] = c->Dust;
				j["DustColor"] = c->DustColor;
				j["DustSize"] = c->DustSize;
				j["LandingSound"] = c->LandingSound;
				j["LandingVolume"] = c->LandingVolume;
				j["LandingPitchVariation"] = c->LandingPitchVariation;
			}
		}

		if (const auto* c = entity.TryGetComponent<BeamComponent>())
		{
			Json& j = json["Beam"];
			ShaderParameterFiles::Write(c->Shader, j);
			j["Active"] = c->Active;
			j["EndMode"] = BeamEndModeToString(c->EndMode);
			j["EndPoint"] = c->EndPoint;
			j["Target"] = static_cast<uint64_t>(c->Target);
			j["Length"] = c->Length;
			j["StartWidth"] = c->StartWidth;
			j["EndWidth"] = c->EndWidth;
			j["StartColor"] = c->StartColor;
			j["EndColor"] = c->EndColor;
			j["Intensity"] = c->Intensity;
			j["Blend"] = ParticleBlendToString(c->Blend);
			j["Texture"] = c->TexturePath;
			j["TileLength"] = c->TileLength;
			j["ScrollSpeed"] = c->ScrollSpeed;
			j["Segments"] = c->Segments;
			j["NoiseAmplitude"] = c->NoiseAmplitude;
			j["NoiseFrequency"] = c->NoiseFrequency;
			j["NoiseSpeed"] = c->NoiseSpeed;
		}

		if (const auto* c = entity.TryGetComponent<PathComponent>())
		{
			Json& j = json["Path"];
			Json points = Json::array();
			for (const PathPoint& point : c->Points)
			{
				Json p;
				p["Position"] = point.Position;
				p["Mode"] = point.Mode == PathPointMode::Bezier ? "bezier" : "smooth";
				// A smooth point's handles come from its neighbors, so only a Bezier point keeps its own.
				if (point.Mode == PathPointMode::Bezier)
				{
					p["In"] = point.InHandle;
					p["Out"] = point.OutHandle;
				}
				points.push_back(std::move(p));
			}
			j["Points"] = std::move(points);
			j["Closed"] = c->Closed;
		}

		if (const auto* c = entity.TryGetComponent<PathMeshComponent>())
		{
			Json& j = json["PathMesh"];
			j["Mode"] = PathMeshModeToString(c->Mode);
			j["Shape"] = PathMeshShapeToString(c->Shape);
			j["Width"] = c->Width;
			j["Depth"] = c->Depth;
			j["Radius"] = c->Radius;
			j["Sides"] = c->Sides;
			Json custom = Json::array();
			for (const glm::vec2& point : c->CustomShape)
				custom.push_back({ point.x, point.y });
			j["CustomShape"] = std::move(custom);
			j["Offset"] = c->Offset;
			j["Spacing"] = c->Spacing;
			j["Mesh"] = c->MeshPath;
			j["Material"] = c->MaterialPath;
			j["TileLength"] = c->TileLength;
			j["CastShadows"] = c->CastShadows;
			j["Visible"] = c->Visible;
			j["Collider"] = c->Collider;
		}

		if (const auto* c = entity.TryGetComponent<PathSpawnerComponent>())
		{
			Json& j = json["PathSpawner"];
			j["Item"] = PathSpawnItemToString(c->Item);
			j["Mesh"] = c->MeshPath;
			j["Material"] = c->MaterialPath;
			j["Prefab"] = c->PrefabPath;
			j["Spacing"] = c->Spacing;
			j["StartOffset"] = c->StartOffset;
			j["Side"] = PathSpawnSideToString(c->Side);
			j["SideDistance"] = c->SideDistance;
			j["FacePath"] = c->FacePath;
			j["RotationJitter"] = c->RotationJitter;
			j["ScaleJitter"] = c->ScaleJitter;
			j["PositionJitter"] = c->PositionJitter;
			j["Seed"] = c->Seed;
			j["CastShadows"] = c->CastShadows;
			j["Visible"] = c->Visible;
		}

		if (const auto* c = entity.TryGetComponent<PathFollowerComponent>())
		{
			Json& j = json["PathFollower"];
			j["Path"] = static_cast<uint64_t>(c->Path);
			j["Speed"] = c->Speed;
			j["EndMode"] = PathEndModeToString(c->EndMode);
			j["Facing"] = PathFacingToString(c->Facing);
			j["StartDistance"] = c->StartDistance;
			j["Playing"] = c->Playing;
		}

		if (const auto* c = entity.TryGetComponent<EffectComponent>())
		{
			Json& j = json["Effect"];
			j["Effect"] = c->EffectPath;
			j["PlayOnStart"] = c->PlayOnStart;
			j["Looping"] = c->Looping;
		}

		if (const auto* c = entity.TryGetComponent<EffectLayerComponent>())
		{
			Json& j = json["EffectLayer"];
			j["Start"] = c->Start;
			j["Duration"] = c->Duration;
			WriteCurve(j, "Fade", c->Fade);
			j["ShakeStrength"] = c->ShakeStrength;
			j["ShakeLength"] = c->ShakeLength;
			j["ShakeRadius"] = c->ShakeRadius;
		}

		if (const auto* c = entity.TryGetComponent<EffectShapeComponent>())
		{
			Json& j = json["EffectShape"];
			j["Shape"] = EffectShapeTypeToString(c->Shape);
			j["Radius"] = c->Radius;
			j["InnerRadius"] = c->InnerRadius;
			j["TopRadius"] = c->TopRadius;
			j["Height"] = c->Height;
			j["Arc"] = c->Arc;
			j["Segments"] = c->Segments;
			j["Playing"] = c->Playing;
			j["Loop"] = c->Loop;
			j["Duration"] = c->Duration;
			WriteCurve(j, "SizeCurve", c->SizeCurve);
			WriteGradient(j, "ColorGradient", c->ColorGradient);
			WriteCurve(j, "DissolveCurve", c->DissolveCurve);
			j["SpinSpeed"] = c->SpinSpeed;
			j["Color"] = c->Color;
			j["Intensity"] = c->Intensity;
			j["Blend"] = ParticleBlendToString(c->Blend);
			j["Texture"] = c->TexturePath;
			j["Tiling"] = c->Tiling;
			j["Scroll"] = c->Scroll;
			j["EdgeFade"] = c->EdgeFade;
			j["Rim"] = c->Rim;
			j["Dissolve"] = c->Dissolve;
			j["DissolveEdgeWidth"] = c->DissolveEdgeWidth;
			j["DissolveEdgeColor"] = c->DissolveEdgeColor;
			j["DissolveScale"] = c->DissolveScale;
			j["Distortion"] = c->Distortion;
			j["DistortionScale"] = c->DistortionScale;
			j["DistortionSpeed"] = c->DistortionSpeed;
		}

		if (const auto* c = entity.TryGetComponent<TrailComponent>())
		{
			Json& j = json["Trail"];
			ShaderParameterFiles::Write(c->Shader, j);
			j["Emitting"] = c->Emitting;
			j["Lifetime"] = c->Lifetime;
			j["Facing"] = TrailFacingToString(c->Facing);
			j["MinDistance"] = c->MinDistance;
			j["MaxPoints"] = c->MaxPoints;
			j["StartWidth"] = c->StartWidth;
			j["EndWidth"] = c->EndWidth;
			WriteCurve(j, "WidthCurve", c->WidthCurve);
			j["StartColor"] = c->StartColor;
			j["EndColor"] = c->EndColor;
			WriteGradient(j, "ColorGradient", c->ColorGradient);
			j["Intensity"] = c->Intensity;
			j["Blend"] = ParticleBlendToString(c->Blend);
			j["Texture"] = c->TexturePath;
			j["TextureMode"] = TrailTextureModeToString(c->TextureMode);
			j["TileLength"] = c->TileLength;
		}

		if (const auto* c = entity.TryGetComponent<TextComponent>())
		{
			Json& j = json["Text"];
			j["Text"] = c->Text;
			j["Font"] = c->FontPath;
			j["Size"] = c->Size;
			j["Color"] = c->Color;
			j["Alignment"] = TextAlignmentToString(c->Alignment);
			j["VerticalAlignment"] = TextVerticalAlignmentToString(c->VerticalAlignment);
			j["BoxSize"] = c->BoxSize;
			j["Wrap"] = c->Wrap;
			j["Overflow"] = TextOverflowToString(c->Overflow);
			j["LineSpacing"] = c->LineSpacing;
			j["OutlineWidth"] = c->OutlineWidth;
			j["OutlineColor"] = c->OutlineColor;
			j["FaceCamera"] = c->FaceCamera;
			if (c->ThemeColor)
				j["ThemeColor"] = true;
			if (c->Style != UITextStyleKind::None)
				j["Style"] = UITextStyleKindToString(c->Style);
			// Rich text's settings are written only when used, so older scenes and plain text stay as they were.
			if (c->Rich)
				j["Rich"] = true;
			if (!c->BoldFontPath.empty())
				j["BoldFont"] = c->BoldFontPath;
			if (!c->ItalicFontPath.empty())
				j["ItalicFont"] = c->ItalicFontPath;
			if (!c->BoldItalicFontPath.empty())
				j["BoldItalicFont"] = c->BoldItalicFontPath;
			if (c->VisibleCharacters >= 0)
				j["VisibleCharacters"] = c->VisibleCharacters;
			if (c->TypingSpeed > 0.0f)
				j["TypingSpeed"] = c->TypingSpeed;
			j["Visible"] = c->Visible;
		}

		if (const auto* c = entity.TryGetComponent<UICanvasComponent>())
		{
			Json& j = json["UICanvas"];
			j["ReferenceSize"] = c->ReferenceSize;
			j["ScaleMode"] = UIScaleModeToString(c->ScaleMode);
			j["SortOrder"] = c->SortOrder;
			j["Visible"] = c->Visible;
			j["Modal"] = c->Modal;
			if (!c->Theme.empty())
				j["Theme"] = c->Theme;
		}

		if (const auto* c = entity.TryGetComponent<UIRectComponent>())
		{
			Json& j = json["UIRect"];
			j["AnchorMin"] = c->AnchorMin;
			j["AnchorMax"] = c->AnchorMax;
			j["Pivot"] = c->Pivot;
			j["OffsetMin"] = c->OffsetMin;
			j["OffsetMax"] = c->OffsetMax;
			j["Visible"] = c->Visible;
			j["Interactable"] = c->Interactable;
			j["Focusable"] = c->Focusable;
			if (!c->StyleClass.empty())
				j["StyleClass"] = c->StyleClass;
			if (!c->Tooltip.empty())
				j["Tooltip"] = c->Tooltip;
			if (!c->AccessibleName.empty())
				j["AccessibleName"] = c->AccessibleName;
			j["WidthSizing"] = UISizingToString(c->WidthSizing);
			j["HeightSizing"] = UISizingToString(c->HeightSizing);
		}

		if (const auto* c = entity.TryGetComponent<UIImageComponent>())
		{
			Json& j = json["UIImage"];
			j["Texture"] = c->TexturePath;
			j["Color"] = c->Color;
			j["CornerRadius"] = c->CornerRadius;
			j["BorderWidth"] = c->BorderWidth;
			j["BorderColor"] = c->BorderColor;
			j["SliceBorder"] = c->SliceBorder;
			if (c->ThemeStyle)
				j["ThemeStyle"] = true;
			j["Visible"] = c->Visible;
		}

		if (const auto* c = entity.TryGetComponent<UILayoutComponent>())
		{
			Json& j = json["UILayout"];
			j["Direction"] = UILayoutDirectionToString(c->Direction);
			j["Spacing"] = c->Spacing;
			j["Padding"] = c->Padding;
			j["MainAlignment"] = UIAlignmentToString(c->MainAlignment);
			j["CrossAlignment"] = UIAlignmentToString(c->CrossAlignment);
			j["Columns"] = c->Columns;
		}

		if (const auto* c = entity.TryGetComponent<UIScrollComponent>())
		{
			Json& j = json["UIScroll"];
			j["Horizontal"] = c->Horizontal;
			j["Vertical"] = c->Vertical;
			j["ScrollPosition"] = c->ScrollPosition;
			j["WheelSpeed"] = c->WheelSpeed;
			j["ShowScrollbars"] = c->ShowScrollbars;
		}

		if (const auto* c = entity.TryGetComponent<UIButtonComponent>())
		{
			Json& j = json["UIButton"];
			j = Json::object();
			const auto writeColor = [&](const char* key, const std::optional<glm::vec4>& color)
			{
				if (color)
					j[key] = *color;
			};
			writeColor("NormalColor", c->NormalColor);
			writeColor("HoverColor", c->HoverColor);
			writeColor("PressedColor", c->PressedColor);
			writeColor("DisabledColor", c->DisabledColor);
		}

		if (const auto* c = entity.TryGetComponent<UIToggleComponent>())
			json["UIToggle"]["On"] = c->On;

		if (const auto* c = entity.TryGetComponent<UISliderComponent>())
		{
			Json& j = json["UISlider"];
			j["Min"] = c->Min;
			j["Max"] = c->Max;
			j["Step"] = c->Step;
			j["Value"] = c->Value;
		}

		if (const auto* c = entity.TryGetComponent<UIDropdownComponent>())
		{
			Json& j = json["UIDropdown"];
			j["Options"] = c->Options;
			j["Selected"] = c->Selected;
		}

		if (const auto* c = entity.TryGetComponent<UITextInputComponent>())
		{
			Json& j = json["UITextInput"];
			j["Placeholder"] = c->Placeholder;
			j["MultiLine"] = c->MultiLine;
			j["Password"] = c->Password;
			j["MaxLength"] = c->MaxLength;
		}

		if (const auto* c = entity.TryGetComponent<UIBindingComponent>())
		{
			Json& j = json["UIBinding"];
			j["Action"] = c->Action;
			j["Kind"] = UIBindingKindToString(c->Kind);
		}

		if (const auto* c = entity.TryGetComponent<PrefabComponent>())
		{
			Json& j = json["Prefab"];
			j["Prefab"] = c->PrefabPath;
			if (c->Linked)
				j["Linked"] = true;
			if (const Json kept = c->KeptOverrides.empty() ? Json() : ParseJson(c->KeptOverrides); kept.is_array())
				j["Kept"] = kept;
			if (const Json unexpanded = c->Unexpanded.empty() ? Json() : ParseJson(c->Unexpanded); unexpanded.is_object())
				j["Unexpanded"] = unexpanded;
		}

		return json;
	}

	Json SceneSerializer::SerializeEntityTree(Entity root)
	{
		Json entities = Json::array();
		std::function<void(Entity)> visit = [&](Entity entity)
		{
			// A Path Spawner's copies are made again from its path, never saved.
			if (entity.HasComponent<GeneratedComponent>())
				return;
			if (PrefabInstances::IsLinkedRoot(entity))
			{
				if (std::optional<Json> entry = PrefabInstances::Collapse(entity))
				{
					entities.push_back(std::move(*entry));
					// A stand-in for a prefab that can't be read has no parts: what's under it is saved too.
					if (!entity.GetComponent<PrefabComponent>().Unexpanded.empty())
					{
						for (Entity child : entity.GetChildren())
							visit(child);
					}
					return;
				}
			}
			entities.push_back(SerializeEntity(entity));
			for (Entity child : entity.GetChildren())
				visit(child);
		};
		visit(root);
		return entities;
	}

	void SceneSerializer::DeserializeEntity(Entity entity, const Json& json)
	{
		DeserializeComponents(entity, json);
	}

	// A new component that holds an entity's ID goes here, and in PrefabInstances.cpp's HoldsReferences.
	void SceneSerializer::RemapEntityReferences(const std::vector<Entity>& entities, const std::function<std::optional<UUID>(uint64_t)>& lookup)
	{
		auto remap = [&](UUID& reference)
		{
			if (reference == 0)
				return;
			if (std::optional<UUID> to = lookup(static_cast<uint64_t>(reference)))
				reference = *to;
		};
		for (Entity entity : entities)
		{
			if (BeamComponent* beam = entity.TryGetComponent<BeamComponent>())
				remap(beam->Target);
			if (PathFollowerComponent* follower = entity.TryGetComponent<PathFollowerComponent>())
				remap(follower->Path);
			if (Camera2DComponent* camera = entity.TryGetComponent<Camera2DComponent>())
				remap(camera->Follow);
			if (AnimatorComponent* animator = entity.TryGetComponent<AnimatorComponent>())
			{
				for (IKChain& chain : animator->IK)
				{
					remap(chain.Target);
					remap(chain.Pole);
				}
			}
			if (JointComponent* joint = entity.TryGetComponent<JointComponent>())
				remap(joint->ConnectedEntity);
			if (ScriptComponent* script = entity.TryGetComponent<ScriptComponent>())
			{
				for (auto& [name, value] : script->Fields)
				{
					if (ScriptFieldEntity* reference = std::get_if<ScriptFieldEntity>(&value))
						remap(reference->ID);
				}
			}
		}
	}

	Entity SceneSerializer::DeserializeEntityTree(Scene& scene, const Json& source, bool generateNewUUIDs, Entity parent)
	{
		// Linked prefab copies become their prefab's entities first.
		PrefabInstances::Expansion expansion;
		const bool expanded = PrefabInstances::HasInstances(source);
		if (expanded)
		{
			PrefabInstances::Context context;
			expansion = PrefabInstances::Expand(source, context);
		}
		const Json& entities = expanded ? expansion.Entities : source;
		if (!entities.is_array() || entities.empty())
			return {};

		// New IDs: a part of a linked copy gets its ID from the copy's new ID and its path, so the copy
		// stays linked; everything else gets a fresh one.
		std::unordered_map<uint64_t, UUID> fresh;
		auto newID = [&](uint64_t id) -> UUID
		{
			if (auto it = fresh.find(id); it != fresh.end())
				return it->second;
			UUID uuid;
			if (auto part = expansion.Parts.find(id); part != expansion.Parts.end() && !part->second.Path.empty())
			{
				const UUID root = fresh.contains(part->second.RootID) ? fresh[part->second.RootID] : (fresh[part->second.RootID] = UUID());
				uuid = UUID(PrefabInstances::PartID(root, part->second.Path));
			}
			fresh[id] = uuid;
			return uuid;
		};

		std::unordered_map<uint64_t, UUID> remap;
		std::vector<std::pair<Entity, uint64_t>> created;
		created.reserve(entities.size());

		for (const Json& entityJson : entities)
		{
			JsonReadIssues issues;
			uint64_t id = 0;
			std::string name = "Entity";
			JsonRead(entityJson, "ID", id);
			JsonRead(entityJson, "Name", name);

			UUID uuid = id == 0 ? UUID() : generateNewUUIDs ? newID(id) : UUID(id);
			if (scene.TryGetEntityByUUID(uuid))
			{
				if (!generateNewUUIDs)
					BW_CORE_WARN("Duplicate entity ID {} while loading; assigning a new ID", id);
				uuid = UUID();
			}
			remap[id] = uuid;

			Entity entity = scene.CreateEntityWithUUID(uuid, name);
			DeserializeComponents(entity, entityJson);

			uint64_t parentID = 0;
			JsonRead(entityJson, "Parent", parentID);
			created.emplace_back(entity, parentID);
			WarnUnreadValues(issues, entityJson, "Entity '" + name + "'");
		}

		// Rebuild the hierarchy in file order (keeps sibling order). The first entity is the tree root.
		Entity root = created.front().first;
		for (size_t i = 0; i < created.size(); i++)
		{
			auto& [entity, parentID] = created[i];
			Entity newParent;
			if (i == 0)
			{
				newParent = parent;
				if (!newParent && parentID != 0 && !generateNewUUIDs)
					newParent = scene.TryGetEntityByUUID(remap.contains(parentID) ? remap[parentID] : UUID(parentID));
			}
			else if (auto it = remap.find(parentID); it != remap.end())
			{
				newParent = scene.TryGetEntityByUUID(it->second);
			}
			else if (parentID != 0)
			{
				newParent = scene.TryGetEntityByUUID(UUID(parentID));
			}

			if (newParent)
				scene.SetParent(entity, newParent, false);
		}
		// A beam aimed at (or a 2D camera following, an IK chain reaching for, a joint joined to, or a script
		// field holding) an entity of the same tree does so under its new ID.
		std::vector<Entity> made;
		made.reserve(created.size());
		for (const auto& entry : created)
			made.push_back(entry.first);
		RemapEntityReferences(made, [&](uint64_t id) -> std::optional<UUID>
		{
			if (auto it = remap.find(id); it != remap.end())
				return it->second;
			return std::nullopt;
		});
		// Each linked copy remembers the prefab it was expanded from, which saving compares it with.
		for (const PrefabInstances::Expansion::Root& copy : expansion.Roots)
		{
			auto it = remap.find(copy.ID);
			Entity entity = it != remap.end() ? scene.TryGetEntityByUUID(it->second) : Entity();
			if (PrefabComponent* prefab = entity ? entity.TryGetComponent<PrefabComponent>() : nullptr)
				prefab->RuntimeBase = copy.Base;
		}
		// The tree's top entity keeps its group when the scene has it (a prefab placed in the scene it was
		// made in, a paste); otherwise it goes in none. SetParent cleared the children's.
		if (TagComponent& tag = root.GetComponent<TagComponent>(); root.GetParent() || !scene.FindGroup(tag.Group))
			tag.Group = 0;
		return root;
	}

	Json SceneSerializer::SerializeSettings(const SceneSettings& settings)
	{
		Json json;
		json["Gravity"] = settings.Gravity;
		json["FixedTimestep"] = settings.FixedTimestep;
		json["PhysicsInterpolation"] = settings.PhysicsInterpolation;
		json["AmbientColor"] = settings.AmbientColor;

		const SceneRendererSettings& r = settings.Rendering;
		Json& rendering = json["Rendering"];
		rendering["ShadowsEnabled"] = r.ShadowsEnabled;
		rendering["ShadowMapSize"] = r.ShadowMapSize;
		rendering["AreaShadowMapSize"] = r.AreaShadowMapSize;
		rendering["CascadeCount"] = r.CascadeCount;
		rendering["ShadowDistance"] = r.ShadowDistance;
		rendering["ShadowSoftness"] = r.ShadowSoftness;
		rendering["FogEnabled"] = r.FogEnabled;
		rendering["FogColor"] = r.FogColor;
		rendering["FogDensity"] = r.FogDensity;
		rendering["FogStart"] = r.FogStart;
		rendering["FogHeight"] = r.FogHeight;
		rendering["FogHeightFalloff"] = r.FogHeightFalloff;
		rendering["FogSunScatter"] = r.FogSunScatter;
		rendering["FogMaxOpacity"] = r.FogMaxOpacity;
		rendering["FogSky"] = r.FogSky;
		rendering["ContactShadowsEnabled"] = r.ContactShadowsEnabled;
		rendering["ContactShadowLength"] = r.ContactShadowLength;
		rendering["ContactShadowThickness"] = r.ContactShadowThickness;
		rendering["ContactShadowStrength"] = r.ContactShadowStrength;
		rendering["ContactShadowSteps"] = r.ContactShadowSteps;
		rendering["SSAOEnabled"] = r.SSAOEnabled;
		rendering["SSAORadius"] = r.SSAORadius;
		rendering["SSAOStrength"] = r.SSAOStrength;
		rendering["BloomEnabled"] = r.BloomEnabled;
		rendering["BloomIntensity"] = r.BloomIntensity;
		rendering["BloomThreshold"] = r.BloomThreshold;
		rendering["Exposure"] = r.Exposure;
		rendering["Tonemapper"] = TonemapperToString(r.ToneMapper);
		rendering["Vignette"] = r.Vignette;
		rendering["FXAAEnabled"] = r.FXAAEnabled;
		rendering["TAAEnabled"] = r.TAAEnabled;
		rendering["RenderScale"] = r.RenderScale;
		rendering["Sharpness"] = r.Sharpness;
		rendering["SSREnabled"] = r.SSREnabled;
		rendering["SSRMaxRoughness"] = r.SSRMaxRoughness;
		rendering["SSRMaxDistance"] = r.SSRMaxDistance;
		rendering["SSRThickness"] = r.SSRThickness;
		rendering["SSRSteps"] = r.SSRSteps;
		rendering["SSRStrength"] = r.SSRStrength;
		rendering["OcclusionCulling"] = r.OcclusionCulling;

		Json& navigation = json["Navigation"];
		navigation["AgentRadius"] = settings.Navigation.AgentRadius;
		navigation["AgentHeight"] = settings.Navigation.AgentHeight;
		navigation["MaxClimb"] = settings.Navigation.MaxClimb;
		navigation["MaxSlope"] = settings.Navigation.MaxSlope;
		return json;
	}

	void SceneSerializer::DeserializeSettings(const Json& json, SceneSettings& settings)
	{
		JsonRead(json, "Gravity", settings.Gravity);
		JsonRead(json, "FixedTimestep", settings.FixedTimestep);
		JsonRead(json, "PhysicsInterpolation", settings.PhysicsInterpolation);	// Files from before 0.8 have none: on
		JsonRead(json, "AmbientColor", settings.AmbientColor);

		if (auto it = json.find("Rendering"); it != json.end())
		{
			SceneRendererSettings& r = settings.Rendering;
			JsonRead(*it, "ShadowsEnabled", r.ShadowsEnabled);
			JsonRead(*it, "ShadowMapSize", r.ShadowMapSize);
			JsonRead(*it, "AreaShadowMapSize", r.AreaShadowMapSize);
			r.AreaShadowMapSize = std::clamp(r.AreaShadowMapSize, 128u, 2048u);
			JsonRead(*it, "CascadeCount", r.CascadeCount);
			JsonRead(*it, "ShadowDistance", r.ShadowDistance);
			JsonRead(*it, "ShadowSoftness", r.ShadowSoftness);
			JsonRead(*it, "FogEnabled", r.FogEnabled);
			JsonRead(*it, "FogColor", r.FogColor);
			JsonRead(*it, "FogDensity", r.FogDensity);
			JsonRead(*it, "FogStart", r.FogStart);
			JsonRead(*it, "FogHeight", r.FogHeight);
			JsonRead(*it, "FogHeightFalloff", r.FogHeightFalloff);
			JsonRead(*it, "FogSunScatter", r.FogSunScatter);
			JsonRead(*it, "FogMaxOpacity", r.FogMaxOpacity);
			JsonRead(*it, "FogSky", r.FogSky);
			const SceneRendererSettings fogDefaults;
			const auto fogValue = [](float value, float low, float high, float fallback) { return std::isfinite(value) ? std::clamp(value, low, high) : fallback; };
			r.FogColor = std::isfinite(r.FogColor.x) && std::isfinite(r.FogColor.y) && std::isfinite(r.FogColor.z) ? glm::max(r.FogColor, glm::vec3(0.0f)) : fogDefaults.FogColor;
			r.FogDensity = fogValue(r.FogDensity, 0.0f, 10.0f, fogDefaults.FogDensity);
			r.FogStart = fogValue(r.FogStart, 0.0f, 1e6f, fogDefaults.FogStart);
			r.FogHeight = fogValue(r.FogHeight, -1e6f, 1e6f, fogDefaults.FogHeight);
			r.FogHeightFalloff = fogValue(r.FogHeightFalloff, 0.0f, 10.0f, fogDefaults.FogHeightFalloff);
			r.FogSunScatter = fogValue(r.FogSunScatter, 0.0f, 10.0f, fogDefaults.FogSunScatter);
			r.FogMaxOpacity = fogValue(r.FogMaxOpacity, 0.0f, 1.0f, fogDefaults.FogMaxOpacity);
			r.FogSky = fogValue(r.FogSky, 0.0f, 1.0f, fogDefaults.FogSky);
			JsonRead(*it, "ContactShadowsEnabled", r.ContactShadowsEnabled);
			JsonRead(*it, "ContactShadowLength", r.ContactShadowLength);
			JsonRead(*it, "ContactShadowThickness", r.ContactShadowThickness);
			JsonRead(*it, "ContactShadowStrength", r.ContactShadowStrength);
			JsonRead(*it, "ContactShadowSteps", r.ContactShadowSteps);
			r.ContactShadowLength = std::isfinite(r.ContactShadowLength) ? std::clamp(r.ContactShadowLength, 0.01f, 10.0f) : 0.5f;
			r.ContactShadowThickness = std::isfinite(r.ContactShadowThickness) ? std::clamp(r.ContactShadowThickness, 0.001f, 10.0f) : 0.1f;
			r.ContactShadowStrength = std::isfinite(r.ContactShadowStrength) ? std::clamp(r.ContactShadowStrength, 0.0f, 1.0f) : 1.0f;
			r.ContactShadowSteps = std::clamp(r.ContactShadowSteps, 4u, 64u);
			JsonRead(*it, "SSAOEnabled", r.SSAOEnabled);
			JsonRead(*it, "SSAORadius", r.SSAORadius);
			JsonRead(*it, "SSAOStrength", r.SSAOStrength);
			JsonRead(*it, "BloomEnabled", r.BloomEnabled);
			JsonRead(*it, "BloomIntensity", r.BloomIntensity);
			JsonRead(*it, "BloomThreshold", r.BloomThreshold);
			JsonRead(*it, "Exposure", r.Exposure);
			std::string tonemapper = TonemapperToString(r.ToneMapper);
			JsonRead(*it, "Tonemapper", tonemapper);
			r.ToneMapper = TonemapperFromString(tonemapper);
			JsonRead(*it, "Vignette", r.Vignette);
			JsonRead(*it, "FXAAEnabled", r.FXAAEnabled);
			JsonRead(*it, "TAAEnabled", r.TAAEnabled);
			JsonRead(*it, "RenderScale", r.RenderScale);
			JsonRead(*it, "Sharpness", r.Sharpness);
			r.RenderScale = std::isfinite(r.RenderScale) ? std::clamp(r.RenderScale, 0.5f, 1.0f) : 1.0f;
			r.Sharpness = std::isfinite(r.Sharpness) ? std::clamp(r.Sharpness, 0.0f, 1.0f) : 0.25f;
			JsonRead(*it, "SSREnabled", r.SSREnabled);
			JsonRead(*it, "SSRMaxRoughness", r.SSRMaxRoughness);
			JsonRead(*it, "SSRMaxDistance", r.SSRMaxDistance);
			JsonRead(*it, "SSRThickness", r.SSRThickness);
			JsonRead(*it, "SSRSteps", r.SSRSteps);
			JsonRead(*it, "SSRStrength", r.SSRStrength);
			const auto clampOr = [](float value, float low, float high, float fallback) { return std::isfinite(value) ? std::clamp(value, low, high) : fallback; };
			r.SSRMaxRoughness = clampOr(r.SSRMaxRoughness, 0.0f, 1.0f, 0.5f);
			r.SSRMaxDistance = clampOr(r.SSRMaxDistance, 0.1f, 10000.0f, 50.0f);
			r.SSRThickness = clampOr(r.SSRThickness, 0.001f, 100.0f, 0.5f);
			r.SSRSteps = std::clamp(r.SSRSteps, 8u, 256u);
			r.SSRStrength = clampOr(r.SSRStrength, 0.0f, 1.0f, 1.0f);
			JsonRead(*it, "OcclusionCulling", r.OcclusionCulling);
		}
		if (auto it = json.find("Navigation"); it != json.end())
		{
			NavMeshSettings& navigation = settings.Navigation;
			JsonRead(*it, "AgentRadius", navigation.AgentRadius);
			JsonRead(*it, "AgentHeight", navigation.AgentHeight);
			JsonRead(*it, "MaxClimb", navigation.MaxClimb);
			JsonRead(*it, "MaxSlope", navigation.MaxSlope);
			navigation = navigation.Clamped();
		}
	}

	Json SceneSerializer::SerializeToJson(Scene& scene)
	{
		Json json;
		json["Scene"] = scene.GetName();
		json["Version"] = SceneFormatVersion;
		json["Settings"] = SerializeSettings(scene.GetSettings());
		if (!scene.GetGroups().empty())
			json["Groups"] = SerializeGroups(scene.GetGroups());
		if (!scene.GetGuides().IsEmpty())
			json["Guides"] = SerializeGuides(scene.GetGuides());

		Json entities = Json::array();
		for (Entity root : scene.GetRootEntities())
		{
			for (Json& entity : SerializeEntityTree(root))
				entities.push_back(std::move(entity));
		}
		json["Entities"] = std::move(entities);
		return json;
	}

	bool SceneSerializer::DeserializeFromJson(Scene& scene, const Json& json, bool skipExistingTrees)
	{
		if (!json.is_object() || !json.contains("Entities"))
		{
			BW_CORE_ERROR("Scene data is missing the 'Entities' list");
			return false;
		}

		int version = SceneFormatVersion;
		JsonRead(json, "Version", version);
		if (version > SceneFormatVersion)
			BW_CORE_WARN("Scene was saved by a newer version of MageCap Bellows (format {})", version);

		std::string name = scene.GetName();
		JsonRead(json, "Scene", name);
		scene.SetName(name);
		if (auto it = json.find("Settings"); it != json.end())
		{
			JsonReadIssues issues;
			DeserializeSettings(*it, scene.GetSettings());
			WarnUnreadValues(issues, *it, "Scene settings");
		}

		const Json& entities = json["Entities"];
		if (!entities.is_array())
			return false;
		scene.GetGuides() = json.contains("Guides") ? DeserializeGuides(json["Guides"]) : SceneGuides();

		// The file's groups. On a scene change (skipExistingTrees), groups the kept entities are in stay;
		// a file group with a kept group's name is that group, so its entities join it.
		std::unordered_map<uint64_t, UUID> groupRemap;
		{
			std::vector<SceneGroup> groups = json.contains("Groups") ? DeserializeGroups(json["Groups"]) : std::vector<SceneGroup>();
			if (skipExistingTrees)
			{
				std::vector<SceneGroup> merged;
				for (Entity root : scene.GetRootEntities())
				{
					const SceneGroup* kept = scene.FindGroup(root.GetComponent<TagComponent>().Group);
					if (kept && std::none_of(merged.begin(), merged.end(), [&](const SceneGroup& g) { return g.ID == kept->ID; }))
						merged.push_back(*kept);
				}
				for (SceneGroup& group : groups)
				{
					auto same = std::find_if(merged.begin(), merged.end(), [&](const SceneGroup& g) { return g.ID == group.ID || SceneGroups::NamesMatch(g.Name, group.Name); });
					if (same != merged.end())
						groupRemap[static_cast<uint64_t>(group.ID)] = same->ID;
					else if (merged.size() < SceneGroups::MaxGroups)
						merged.push_back(std::move(group));
				}
				groups = std::move(merged);
			}
			scene.SetGroups(std::move(groups));
		}

		// Entities the scene already has (kept across a scene change) win over the file's copies, at
		// any depth: a kept player is left out of the file wherever it is there, under "Level" or at
		// the top, with the copy's children. Parents come before their children in the file.
		std::unordered_set<uint64_t> existing, skipped;
		if (skipExistingTrees)
		{
			for (const auto& [id, handle] : scene.m_EntityMap)
				existing.insert(static_cast<uint64_t>(id));
		}

		// Entities are stored as consecutive depth-first trees; split them at every root.
		Json tree = Json::array();
		auto flush = [&]()
		{
			if (!tree.empty())
				DeserializeEntityTree(scene, tree, false);
			tree = Json::array();
		};
		for (const Json& entity : entities)
		{
			uint64_t id = 0, parentID = 0;
			JsonRead(entity, "ID", id);
			JsonRead(entity, "Parent", parentID);
			if (skipExistingTrees && ((id != 0 && existing.contains(id)) || (parentID != 0 && skipped.contains(parentID))))
			{
				skipped.insert(id);
				continue;
			}
			if (parentID == 0)
				flush();
			tree.push_back(entity);
			if (!groupRemap.empty())
			{
				uint64_t group = 0;
				JsonRead(entity, "Group", group);
				if (auto it = groupRemap.find(group); it != groupRemap.end())
					tree.back()["Group"] = static_cast<uint64_t>(it->second);
			}
		}
		flush();
		return true;
	}

	bool SceneSerializer::Serialize(Scene& scene, const std::filesystem::path& path)
	{
		Json json = SerializeToJson(scene);
		WarnAboutScriptMaterials(json["Entities"], "scene", path);
		AssetDatabase::AddAssetIDs(json);
		if (!FileSystem::WriteTextFile(path, json.dump(1, '\t')))
		{
			BW_CORE_ERROR("Failed to write scene '{}'", path.string());
			return false;
		}
		return true;
	}

	std::optional<Json> SceneSerializer::ReadSceneFile(const std::filesystem::path& path)
	{
		const std::optional<std::string> text = FileSystem::ReadTextFile(path);
		if (!text)
		{
			BW_CORE_ERROR("Scene file '{}' could not be read", path.string());
			return std::nullopt;
		}
		Json json = ParseJson(*text);
		if (json.is_discarded())
		{
			BW_CORE_ERROR("Scene file '{}' is not valid JSON", path.string());
			return std::nullopt;
		}
		AssetDatabase::ResolveMovedAssets(json, path.filename().string());
		return json;
	}

	bool SceneSerializer::Deserialize(Scene& scene, const std::filesystem::path& path)
	{
		const std::optional<Json> json = ReadSceneFile(path);
		if (!json || !DeserializeFromJson(scene, *json))
			return false;
		scene.SetNavMesh(LoadSceneNavMesh(path));
		scene.SetLightProbes(LoadSceneLightProbes(path));
		return true;
	}

	namespace {

		bool WritePrefabFile(Json& json, const std::filesystem::path& path)
		{
			AssetDatabase::AddAssetIDs(json);
			if (!FileSystem::WriteTextFile(path, json.dump(1, '\t')))
			{
				BW_CORE_ERROR("Failed to write prefab '{}'", path.string());
				return false;
			}
			return true;
		}

	}

	bool SceneSerializer::SavePrefab(Entity root, const std::filesystem::path& path)
	{
		if (!root)
			return false;
		// The root is saved whole (a linked copy saved as a prefab of its own); copies under it are saved
		// linked, as nested prefabs.
		Json entities = Json::array();
		entities.push_back(SerializeEntity(root));
		entities[0]["Parent"] = 0;
		entities[0].erase("Prefab");
		for (Entity child : root.GetChildren())
		{
			for (Json& entity : SerializeEntityTree(child))
				entities.push_back(std::move(entity));
		}
		const std::string assetPath = AssetManager::GetAssetPath(path);
		if (std::optional<std::string> loop = PrefabInstances::FindLoop(entities, assetPath))
		{
			BW_CORE_ERROR("Prefab '{}' wasn't saved: it would contain itself ({})", assetPath, *loop);
			return false;
		}
		WarnAboutScriptMaterials(entities, "prefab", path);

		Json json;
		json["Prefab"] = root.GetName();
		json["Version"] = SceneFormatVersion;
		json["Entities"] = std::move(entities);
		return WritePrefabFile(json, path);
	}

	bool SceneSerializer::SavePrefabVariant(Entity root, const std::filesystem::path& path)
	{
		if (!PrefabInstances::IsLinkedRoot(root))
		{
			BW_CORE_ERROR("A variant can only be saved from a linked prefab copy");
			return false;
		}
		std::optional<Json> variant = PrefabInstances::CollapseAsVariant(root);
		if (!variant)
		{
			BW_CORE_ERROR("Prefab variant '{}' wasn't saved: its base '{}' can't be read", path.string(), root.GetComponent<PrefabComponent>().PrefabPath);
			return false;
		}
		const std::string assetPath = AssetManager::GetAssetPath(path);
		// The loop check expands it as a copy of its base with its changes.
		Json spec = *variant;
		spec["Prefab"] = spec["Base"];
		spec.erase("Base");
		const Json probe = Json::array({ Json{ { "ID", 1 }, { "Instance", std::move(spec) } } });
		if (std::optional<std::string> loop = PrefabInstances::FindLoop(probe, assetPath))
		{
			BW_CORE_ERROR("Prefab variant '{}' wasn't saved: it would contain itself ({})", assetPath, *loop);
			return false;
		}

		Json json;
		json["Prefab"] = root.GetName();
		json["Version"] = SceneFormatVersion;
		for (auto& [key, value] : variant->items())
			json[key] = std::move(value);
		return WritePrefabFile(json, path);
	}

	Entity SceneSerializer::InstantiatePrefab(Scene& scene, const std::string& prefabAssetPath, Entity parent)
	{
		{
			// Checked first, so a prefab that can't be read places nothing rather than a stand-in.
			PrefabInstances::Context context;
			if (!PrefabInstances::LoadPrefab(prefabAssetPath, context))
				return {};
		}
		Json entry = Json::object();
		entry["ID"] = static_cast<uint64_t>(UUID());
		entry["Parent"] = parent ? static_cast<uint64_t>(parent.GetUUID()) : 0;
		entry["Instance"] = Json{ { "Prefab", prefabAssetPath } };
		return DeserializeEntityTree(scene, Json::array({ std::move(entry) }), false, parent);
	}

}
