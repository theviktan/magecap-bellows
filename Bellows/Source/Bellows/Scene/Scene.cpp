#include "bwpch.h"
#include "Bellows/Scene/Scene.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/RuntimeMeshes.h"
#include "Bellows/Asset/RuntimeTextures.h"
#include "Bellows/Scene/VoxelRenderData.h"
#include "Bellows/Audio/AudioEngine.h"
#include "Bellows/Core/JobSystem.h"
#include "Bellows/Core/Profiler.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Navigation/NavAgents.h"
#include "Bellows/Navigation/SceneNavigation.h"
#include "Bellows/Physics/Physics2DWorld.h"
#include "Bellows/Physics/PhysicsWorld.h"
#include "Bellows/Renderer/ColorBlindFilter.h"
#include "Bellows/Renderer/GpuParticles.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/TerrainRenderData.h"
#include "Bellows/Scene/AnimatorSystem.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/SceneLightProbes.h"
#include "Bellows/Scene/DebrisSystem.h"
#include "Bellows/Scene/EffectSystem.h"
#include "Bellows/Scene/ParticleSystem.h"
#include "Bellows/Scene/BeamSystem.h"
#include "Bellows/Scene/EffectShapeSystem.h"
#include "Bellows/Scene/PathMeshBuilder.h"
#include "Bellows/Scene/PathSpawner.h"
#include "Bellows/Scene/PathSystem.h"
#include "Bellows/Scene/TrailSystem.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scene/SpriteSystem.h"
#include "Bellows/Scene/TileMapSystem.h"
#include "Bellows/Scene/TimelineSystem.h"
#include "Bellows/Scene/Tweens.h"
#include "Bellows/Scripting/ScriptApi.h"
#include "Bellows/Scripting/ScriptEngine.h"
#include "Bellows/UI/Accessibility.h"

#include <glm/gtc/matrix_transform.hpp>

namespace Bellows {

	Scene* Scene::s_ActiveScene = nullptr;
	int Scene::s_FreeAssetsCountdown = 0;
	bool Scene::s_FreeAssetsAgain = false;

	namespace {

		// A trail's or beam's RANDOM for its particle_draw shader: 0 to 1, the same every frame and every run,
		// from its entity's ID (a splitmix64 step).
		float ShaderRandom(uint64_t id)
		{
			uint64_t z = id + 0x9E3779B97F4A7C15ull;
			z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
			z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
			z ^= z >> 31;
			return static_cast<float>(z >> 40) * (1.0f / 16777216.0f);
		}

		// Gives the entity its own copy of each material it colors (each mesh material in MaterialColors,
		// or its material override in OverrideColor), made once and kept, so a color that changes every
		// frame (a tween) only changes the copy's color.
		void UpdateMeshMaterialColors(MeshRendererComponent& meshRenderer)
		{
			MeshMaterialCopies& copies = meshRenderer.RuntimeMeshMaterials;
			if (meshRenderer.RuntimeMaterial && meshRenderer.OverrideColor)
			{
				if (copies.OverrideFor != meshRenderer.RuntimeMaterial)
				{
					copies.Override = CreateRef<Material>();
					copies.OverrideFor = meshRenderer.RuntimeMaterial;
				}
				// Kept in step with the shared material, so editing it in the Inspector shows on this entity too.
				copies.Override->MatchExceptAlbedo(*meshRenderer.RuntimeMaterial, *meshRenderer.OverrideColor);
			}
			else
			{
				copies.Override.reset();
				copies.OverrideFor.reset();
			}

			if (meshRenderer.MaterialColors.empty() || !meshRenderer.RuntimeMesh)
			{
				copies.Materials.clear();
				copies.ForMesh.reset();
				return;
			}
			const auto& materials = meshRenderer.RuntimeMesh->GetMaterials();
			if (copies.ForMesh != meshRenderer.RuntimeMesh)
			{
				copies.Materials.assign(materials.size(), nullptr);
				copies.ForMesh = meshRenderer.RuntimeMesh;
			}
			for (size_t index = 0; index < materials.size(); index++)
			{
				Ref<Material>& copy = copies.Materials[index];
				const glm::vec4* color = materials[index] ? meshRenderer.FindMaterialColor(materials[index]->GetName()) : nullptr;
				if (!color)
				{
					copy.reset();
					continue;
				}
				if (!copy)
					copy = materials[index]->Clone();
				if (copy->GetProperties().AlbedoColor != *color)
					copy->EditProperties().AlbedoColor = *color;
			}
		}

		std::unordered_map<uint64_t, Scene*>& GetSceneRegistry()
		{
			static std::unordered_map<uint64_t, Scene*> s_Scenes;
			return s_Scenes;
		}

		uint64_t s_NextSceneID = 1;

		template<typename... Component>
		void CopyComponents(ComponentGroup<Component...>, entt::registry& destination, const entt::registry& source,
			const std::unordered_map<UUID, entt::entity>& destinationMap)
		{
			([&]()
			{
				auto view = source.view<Component>();
				for (entt::entity sourceEntity : view)
				{
					const UUID uuid = source.get<IDComponent>(sourceEntity).ID;
					auto it = destinationMap.find(uuid);
					if (it == destinationMap.end())
						continue;
					destination.emplace_or_replace<Component>(it->second, source.get<Component>(sourceEntity));
				}
			}(), ...);
		}

		template<typename... Component>
		void CopyEntityComponents(ComponentGroup<Component...>, Entity destination, Entity source)
		{
			([&]()
			{
				if constexpr (!std::is_same_v<Component, RelationshipComponent>)
				{
					if (source.HasComponent<Component>())
						destination.AddOrReplaceComponent<Component>(source.GetComponent<Component>());
				}
			}(), ...);
		}

	}

	// -------------------------------------------------------------------------
	// Entity helpers (defined here because they need the full Scene)
	// -------------------------------------------------------------------------

	Entity Entity::GetParent() const
	{
		const UUID parent = GetComponent<RelationshipComponent>().Parent;
		return parent.IsValid() ? m_Scene->TryGetEntityByUUID(parent) : Entity();
	}

	std::vector<Entity> Entity::GetChildren() const
	{
		std::vector<Entity> children;
		for (UUID child : GetComponent<RelationshipComponent>().Children)
		{
			if (Entity entity = m_Scene->TryGetEntityByUUID(child))
				children.push_back(entity);
		}
		return children;
	}

	bool Entity::IsDescendantOf(Entity ancestor) const
	{
		Entity current = GetParent();
		while (current)
		{
			if (current == ancestor)
				return true;
			current = current.GetParent();
		}
		return false;
	}

	// -------------------------------------------------------------------------
	// Scene
	// -------------------------------------------------------------------------

	Scene::Scene(std::string name)
		: m_SceneID(s_NextSceneID++), m_Name(std::move(name))
	{
		GetSceneRegistry()[m_SceneID] = this;
	}

	// An area bake on a worker: what it reads is its own (a copy of the geometry, the navmesh it starts
	// from, kept alive here), and what it makes waits in Result until the main thread takes it.
	struct Scene::NavMeshBake
	{
		JobHandle Job;
		Ref<NavMesh> Base;			// The navmesh it rebakes; null for a whole-scene bake
		Ref<NavMesh> Result;
		std::string Error;
	};

	Scene::~Scene()
	{
		// An area bake still running reads what this scene keeps alive for it.
		if (m_NavMeshBake)
		{
			try
			{
				JobSystem::Wait(m_NavMeshBake->Job);
			}
			catch (const std::exception&)
			{
				// The scene is going: what the bake made or threw goes with it.
			}
		}
		if (m_IsRunning)
			OnRuntimeStop();
		if (s_ActiveScene == this)
			s_ActiveScene = nullptr;
		GetSceneRegistry().erase(m_SceneID);
	}

	Scene* Scene::GetSceneByID(uint64_t id)
	{
		auto it = GetSceneRegistry().find(id);
		return it != GetSceneRegistry().end() ? it->second : nullptr;
	}

	namespace {

		template<typename T>
		void KeepTexturePaths(const entt::registry& registry, std::unordered_set<std::string>& keep)
		{
			auto view = registry.view<T>();
			for (entt::entity entity : view)
			{
				if (const std::string& path = view.template get<T>(entity).TexturePath; !path.empty())
					keep.insert(path);
			}
		}

		template<typename T>
		void KeepMeshPaths(const entt::registry& registry, std::unordered_set<std::string>& keep)
		{
			auto view = registry.view<T>();
			for (entt::entity entity : view)
			{
				const T& component = view.template get<T>(entity);
				if (!component.MeshPath.empty())
					keep.insert(component.MeshPath);
				if (!component.MaterialPath.empty())
					keep.insert(component.MaterialPath);
			}
		}

	}

	size_t Scene::FreeUnusedAssets()
	{
		// What a live scene names, loaded or about to be, stays: a hidden UI image is preloaded but only
		// taken up when it shows, and a sprite animation holds only the frame it shows now.
		std::unordered_set<std::string> keep;
		for (const auto& [id, scene] : GetSceneRegistry())
		{
			const entt::registry& registry = scene->m_Registry;
			KeepMeshPaths<MeshRendererComponent>(registry, keep);
			KeepMeshPaths<MeshInstancesComponent>(registry, keep);
			KeepMeshPaths<PathSpawnerComponent>(registry, keep);
			KeepTexturePaths<SpriteRendererComponent>(registry, keep);
			KeepTexturePaths<UIImageComponent>(registry, keep);
			KeepTexturePaths<ParticleEmitterComponent>(registry, keep);
			KeepTexturePaths<TrailComponent>(registry, keep);
			KeepTexturePaths<BeamComponent>(registry, keep);
			KeepTexturePaths<EffectShapeComponent>(registry, keep);
			KeepTexturePaths<DecalComponent>(registry, keep);
			auto animators = registry.view<SpriteAnimatorComponent>();
			for (entt::entity entity : animators)
			{
				const SpriteAnimatorComponent& animator = animators.get<SpriteAnimatorComponent>(entity);
				if (!animator.RuntimeFrames)
					continue;
				for (const SpriteClip& clip : animator.RuntimeFrames->GetClips())
				{
					if (!clip.Texture.empty())
						keep.insert(clip.Texture);
					for (const SpriteFrame& frame : clip.Frames)
					{
						if (!frame.Texture.empty())
							keep.insert(frame.Texture);
					}
				}
			}
		}
		return AssetManager::ReleaseUnused(keep);
	}

	void Scene::RequestFreeUnusedAssets()
	{
		// This frame's end, then the next frame's: the free runs after that frame's update and drawing.
		// A request while one waits doesn't put it off (a script asking every frame would put it off for
		// ever); it asks for one more after it, for what this frame's changes let go.
		if (s_FreeAssetsCountdown == 0)
			s_FreeAssetsCountdown = 2;
		else
			s_FreeAssetsAgain = true;
	}

	void Scene::OnEndOfFrame()
	{
		if (s_FreeAssetsCountdown > 0 && --s_FreeAssetsCountdown == 0)
		{
			FreeUnusedAssets();
			if (s_FreeAssetsAgain)
			{
				s_FreeAssetsAgain = false;
				s_FreeAssetsCountdown = 2;
			}
		}
		AssetManager::AdvanceFrame();
	}

	Ref<Scene> Scene::Copy(const Ref<Scene>& source)
	{
		Ref<Scene> scene = CreateRef<Scene>(source->m_Name);
		scene->m_Settings = source->m_Settings;
		scene->m_Groups = source->m_Groups;
		scene->m_Guides = source->m_Guides;
		scene->m_NavMesh = source->m_NavMesh;
		scene->m_LightProbes = source->m_LightProbes;
		scene->m_ViewportWidth = source->m_ViewportWidth;
		scene->m_ViewportHeight = source->m_ViewportHeight;

		auto view = source->m_Registry.view<IDComponent>();
		for (entt::entity entity : view)
		{
			const UUID uuid = source->m_Registry.get<IDComponent>(entity).ID;
			const TagComponent& tag = source->m_Registry.get<TagComponent>(entity);
			scene->CreateEntityWithUUID(uuid, tag.Tag).GetComponent<TagComponent>() = tag;
		}
		CopyComponents(AllComponents {}, scene->m_Registry, source->m_Registry, scene->m_EntityMap);
		scene->m_RootEntities = source->m_RootEntities;
		return scene;
	}

	Entity Scene::CreateEntity(const std::string& name)
	{
		return CreateEntityWithUUID(UUID(), name);
	}

	Entity Scene::CreateEntityWithUUID(UUID uuid, const std::string& name)
	{
		BW_CORE_ASSERT(!m_EntityMap.contains(uuid), "Duplicate entity UUID {}", static_cast<uint64_t>(uuid));

		Entity entity(m_Registry.create(), this);
		entity.AddComponent<IDComponent>(uuid);
		entity.AddComponent<TagComponent>(name.empty() ? std::string("Entity") : name);
		entity.AddComponent<TransformComponent>();
		entity.AddComponent<RelationshipComponent>();
		m_EntityMap[uuid] = entity;
		m_RootEntities.push_back(uuid);
		m_ActiveStatesDirty = true;
		return entity;
	}

	Entity Scene::CreateChildEntity(Entity parent, const std::string& name)
	{
		Entity entity = CreateEntity(name);
		if (parent)
			SetParent(entity, parent, false);
		return entity;
	}

	void Scene::DestroyEntity(Entity entity)
	{
		if (!entity || entity.GetScene() != this)
			return;

		if (m_IsRunning)
		{
			const UUID uuid = entity.GetUUID();
			if (std::find(m_PendingDestroy.begin(), m_PendingDestroy.end(), uuid) == m_PendingDestroy.end())
				m_PendingDestroy.push_back(uuid);
			for (Entity child : entity.GetChildren())
				DestroyEntity(child);
			return;
		}
		DestroyEntityImmediate(entity);
	}

	bool Scene::IsPendingDestroy(Entity entity) const
	{
		return entity && std::find(m_PendingDestroy.begin(), m_PendingDestroy.end(), entity.GetUUID()) != m_PendingDestroy.end();
	}

	void Scene::DestroyEntityImmediate(Entity entity)
	{
		if (!entity)
			return;

		for (Entity child : entity.GetChildren())
			DestroyEntityImmediate(child);

		if (m_IsRunning)
		{
			ScriptEngine::OnEntityDestroyed(entity);
			if (m_PhysicsWorld)
				m_PhysicsWorld->DestroyBody(entity);
			if (m_Physics2DWorld)
				m_Physics2DWorld->DestroyBody(entity);
			if (m_Audio)
				m_Audio->OnEntityDestroyed(entity);
		}

		RemoveFromParentList(entity);
		const UUID uuid = entity.GetUUID();
		m_EntityMap.erase(uuid);
		m_Registry.destroy(entity);
	}

	void Scene::FlushPendingDestroys()
	{
		// Destroy callbacks may queue more entities; keep going until the queue is empty.
		for (int iteration = 0; iteration < 16 && !m_PendingDestroy.empty(); iteration++)
		{
			std::vector<UUID> pending;
			pending.swap(m_PendingDestroy);
			for (UUID uuid : pending)
			{
				if (Entity entity = TryGetEntityByUUID(uuid))
					DestroyEntityImmediate(entity);
			}
		}
		m_PendingDestroy.clear();
	}

	void Scene::RemoveFromParentList(Entity entity)
	{
		const UUID uuid = entity.GetUUID();
		RelationshipComponent& relationship = entity.GetComponent<RelationshipComponent>();
		if (relationship.Parent.IsValid())
		{
			if (Entity parent = TryGetEntityByUUID(relationship.Parent))
				std::erase(parent.GetComponent<RelationshipComponent>().Children, uuid);
		}
		else
		{
			std::erase(m_RootEntities, uuid);
		}
		relationship.Parent = 0;
	}

	Entity Scene::DuplicateEntity(Entity entity)
	{
		if (!entity)
			return {};

		std::unordered_map<UUID, UUID> copies;		// Original to copy, for references inside the tree
		std::vector<Entity> created;
		std::function<Entity(Entity, Entity)> duplicate = [&](Entity source, Entity parent) -> Entity
		{
			Entity copy = CreateEntity(source.GetName());
			copy.GetComponent<TagComponent>() = source.GetComponent<TagComponent>();
			CopyEntityComponents(AllComponents {}, copy, source);
			// A spawner's copies are its own: the duplicate places its own.
			if (PathSpawnerComponent* spawner = copy.TryGetComponent<PathSpawnerComponent>())
			{
				spawner->RuntimeSpawned.clear();
				spawner->RuntimeBuilt = false;
			}
			copies[source.GetUUID()] = copy.GetUUID();
			created.push_back(copy);
			if (parent)
				SetParent(copy, parent, false);
			for (Entity child : source.GetChildren())
			{
				if (!child.HasComponent<GeneratedComponent>())
					duplicate(child, copy);
			}
			return copy;
		};

		Entity copy = duplicate(entity, entity.GetParent());
		{
			Entity parent = entity.GetParent();
			std::vector<std::string> siblings;
			for (UUID uuid : parent ? parent.GetComponent<RelationshipComponent>().Children : m_RootEntities)
			{
				if (Entity sibling = TryGetEntityByUUID(uuid); sibling && sibling != copy)
					siblings.push_back(sibling.GetName());
			}
			copy.SetName(NextDuplicateName(entity.GetName(), siblings));
		}
		// A beam aimed at (or a path follower on, a 2D camera following, an IK chain reaching for, a joint joined to, or a script
		// field holding) an entity inside the copied tree does so to its copy.
		for (Entity made : created)
		{
			if (BeamComponent* beam = made.TryGetComponent<BeamComponent>())
			{
				if (auto it = copies.find(beam->Target); it != copies.end())
					beam->Target = it->second;
			}
			if (PathFollowerComponent* follower = made.TryGetComponent<PathFollowerComponent>())
			{
				if (auto it = copies.find(follower->Path); it != copies.end())
					follower->Path = it->second;
			}
			if (Camera2DComponent* camera = made.TryGetComponent<Camera2DComponent>())
			{
				if (auto it = copies.find(camera->Follow); it != copies.end())
					camera->Follow = it->second;
			}
			if (AnimatorComponent* animator = made.TryGetComponent<AnimatorComponent>())
			{
				for (IKChain& chain : animator->IK)
				{
					for (UUID* reference : { &chain.Target, &chain.Pole })
					{
						if (auto it = copies.find(*reference); it != copies.end())
							*reference = it->second;
					}
				}
			}
			if (JointComponent* joint = made.TryGetComponent<JointComponent>())
			{
				if (auto it = copies.find(joint->ConnectedEntity); it != copies.end())
					joint->ConnectedEntity = it->second;
			}
			if (ScriptComponent* script = made.TryGetComponent<ScriptComponent>())
			{
				for (auto& [name, value] : script->Fields)
				{
					if (ScriptFieldEntity* reference = std::get_if<ScriptFieldEntity>(&value))
					{
						if (auto it = copies.find(reference->ID); it != copies.end())
							reference->ID = it->second;
					}
				}
			}
		}

		// Place the copy right after the original among its siblings.
		Entity parent = entity.GetParent();
		const std::vector<UUID>& siblings = parent ? parent.GetComponent<RelationshipComponent>().Children : m_RootEntities;
		auto it = std::find(siblings.begin(), siblings.end(), entity.GetUUID());
		if (it != siblings.end())
			SetSiblingIndex(copy, static_cast<size_t>(std::distance(siblings.begin(), it)) + 1);
		return copy;
	}

	std::string Scene::NextDuplicateName(std::string_view name, const std::vector<std::string>& siblings)
	{
		// "Stone 12" is "Stone " and 12; a name without a number counts as number 1, with a space before
		// the one its copies get.
		auto split = [](std::string_view text, std::string_view& outStem, std::string_view& outDigits)
		{
			size_t start = text.size();
			while (start > 0 && std::isdigit(static_cast<unsigned char>(text[start - 1])))
				start--;
			outStem = text.substr(0, start);
			outDigits = text.substr(start);
		};
		auto number = [](std::string_view digits)
		{
			uint64_t value = 0;
			for (char c : digits.substr(0, 18))	// Long digit runs (IDs) count by their first 18
				value = value * 10 + static_cast<uint64_t>(c - '0');
			return value;
		};

		std::string_view stem, digits;
		split(name, stem, digits);
		std::string prefix(stem);
		size_t width = digits.size();
		uint64_t highest = digits.empty() ? 1 : number(digits);
		if (digits.empty())
		{
			prefix = std::string(name) + " ";
			width = 1;
		}
		for (const std::string& sibling : siblings)
		{
			std::string_view siblingStem, siblingDigits;
			split(sibling, siblingStem, siblingDigits);
			if (!siblingDigits.empty() && siblingStem == prefix)
				highest = std::max(highest, number(siblingDigits));
		}
		std::string next = std::to_string(highest + 1);
		if (next.size() < width)
			next.insert(0, width - next.size(), '0');
		return prefix + next;
	}

	Entity Scene::FindEntityByName(std::string_view name)
	{
		auto view = m_Registry.view<TagComponent>();
		for (entt::entity entity : view)
		{
			if (view.get<TagComponent>(entity).Tag == name && !IsPendingDestroy(Entity(entity, this)))
				return Entity(entity, this);
		}
		return {};
	}

	Entity Scene::TryGetEntityByUUID(UUID uuid)
	{
		auto it = m_EntityMap.find(uuid);
		return it != m_EntityMap.end() ? Entity(it->second, this) : Entity();
	}

	Entity Scene::GetEntityByRenderID(uint32_t renderID)
	{
		if (renderID == 0)
			return {};
		const auto handle = static_cast<entt::entity>(renderID - 1);
		return m_Registry.valid(handle) ? Entity(handle, this) : Entity();
	}

	std::vector<Entity> Scene::GetRootEntities()
	{
		std::vector<Entity> roots;
		roots.reserve(m_RootEntities.size());
		for (UUID uuid : m_RootEntities)
		{
			if (Entity entity = TryGetEntityByUUID(uuid))
				roots.push_back(entity);
		}
		return roots;
	}

	std::vector<Entity> Scene::GetAllEntities()
	{
		std::vector<Entity> entities;
		std::function<void(Entity)> visit = [&](Entity entity)
		{
			entities.push_back(entity);
			for (Entity child : entity.GetChildren())
				visit(child);
		};
		for (Entity root : GetRootEntities())
			visit(root);
		return entities;
	}

	bool Scene::SetParent(Entity child, Entity parent, bool keepWorldTransform)
	{
		if (!child || child == parent)
			return false;
		if (parent && parent.IsDescendantOf(child))
		{
			BW_CORE_WARN("Cannot parent '{}' to its own descendant '{}'", child.GetName(), parent.GetName());
			return false;
		}

		const glm::mat4 worldTransform = GetWorldTransform(child);
		// A child follows its top-level ancestor's group; one that becomes top-level stays in the group
		// it was in, so it doesn't jump to another place in the Hierarchy.
		const UUID group = GetEntityGroup(child);
		RemoveFromParentList(child);

		RelationshipComponent& relationship = child.GetComponent<RelationshipComponent>();
		if (parent)
		{
			relationship.Parent = parent.GetUUID();
			parent.GetComponent<RelationshipComponent>().Children.push_back(child.GetUUID());
		}
		else
		{
			m_RootEntities.push_back(child.GetUUID());
		}
		child.GetComponent<TagComponent>().Group = parent ? UUID(0) : group;
		m_ActiveStatesDirty = true;

		if (keepWorldTransform)
			SetWorldTransform(child, worldTransform);
		return true;
	}

	void Scene::Unparent(Entity child, bool keepWorldTransform)
	{
		SetParent(child, Entity(), keepWorldTransform);
	}

	void Scene::SetActive(Entity entity, bool active)
	{
		if (!entity)
			return;
		TagComponent& tag = entity.GetComponent<TagComponent>();
		if (tag.Active == active)
			return;
		tag.Active = active;
		m_ActiveStatesDirty = true;
	}

	bool Scene::IsActiveInHierarchy(Entity entity)
	{
		RefreshActiveStates();
		return entity && !m_Registry.all_of<InactiveComponent>(entity);
	}

	void Scene::RefreshActiveStates()
	{
		if (!m_ActiveStatesDirty)
			return;
		m_ActiveStatesDirty = false;
		m_Registry.clear<InactiveComponent>();
		std::vector<entt::entity> stack;
		for (entt::entity handle : m_Registry.view<TagComponent>())
		{
			if (!m_Registry.get<TagComponent>(handle).Active)
				stack.push_back(handle);
		}
		while (!stack.empty())
		{
			const entt::entity handle = stack.back();
			stack.pop_back();
			if (m_Registry.all_of<InactiveComponent>(handle))
				continue;
			m_Registry.emplace<InactiveComponent>(handle);
			for (UUID child : m_Registry.get<RelationshipComponent>(handle).Children)
			{
				if (auto it = m_EntityMap.find(child); it != m_EntityMap.end())
					stack.push_back(it->second);
			}
		}
	}

	void Scene::SetSiblingIndex(Entity entity, size_t index)
	{
		if (!entity)
			return;
		Entity parent = entity.GetParent();
		std::vector<UUID>& siblings = parent ? parent.GetComponent<RelationshipComponent>().Children : m_RootEntities;
		const UUID uuid = entity.GetUUID();
		auto it = std::find(siblings.begin(), siblings.end(), uuid);
		if (it == siblings.end())
			return;
		siblings.erase(it);
		index = std::min(index, siblings.size());
		siblings.insert(siblings.begin() + static_cast<std::ptrdiff_t>(index), uuid);
	}

	SceneGroup* Scene::FindGroup(UUID id)
	{
		if (!id.IsValid())
			return nullptr;
		auto it = std::find_if(m_Groups.begin(), m_Groups.end(), [&](const SceneGroup& group) { return group.ID == id; });
		return it != m_Groups.end() ? &*it : nullptr;
	}

	SceneGroup* Scene::FindGroup(std::string_view name)
	{
		const std::string trimmed = SceneGroups::Trim(name);
		auto it = std::find_if(m_Groups.begin(), m_Groups.end(), [&](const SceneGroup& group) { return SceneGroups::NamesMatch(group.Name, trimmed); });
		return it != m_Groups.end() ? &*it : nullptr;
	}

	SceneGroup& Scene::CreateGroup(std::string_view name)
	{
		const std::string trimmed = SceneGroups::Trim(name);
		if (const std::optional<std::string> problem = SceneGroups::CheckName(trimmed))
			throw std::invalid_argument(*problem);
		if (const SceneGroup* existing = FindGroup(trimmed))
			throw std::invalid_argument("The scene already has a group named '" + existing->Name + "'");
		if (m_Groups.size() >= SceneGroups::MaxGroups)
			throw std::invalid_argument("A scene can have at most " + std::to_string(SceneGroups::MaxGroups) + " groups");
		SceneGroup& group = m_Groups.emplace_back();
		group.Name = trimmed;
		return group;
	}

	void Scene::RenameGroup(UUID id, std::string_view name)
	{
		SceneGroup* group = FindGroup(id);
		if (!group)
			throw std::invalid_argument("The group no longer exists");
		const std::string trimmed = SceneGroups::Trim(name);
		if (const std::optional<std::string> problem = SceneGroups::CheckName(trimmed))
			throw std::invalid_argument(*problem);
		if (const SceneGroup* existing = FindGroup(trimmed); existing && existing != group)
			throw std::invalid_argument("The scene already has a group named '" + existing->Name + "'");
		group->Name = trimmed;
	}

	bool Scene::DeleteGroup(UUID id)
	{
		auto it = std::find_if(m_Groups.begin(), m_Groups.end(), [&](const SceneGroup& group) { return group.ID == id; });
		if (it == m_Groups.end())
			return false;
		m_Groups.erase(it);
		for (entt::entity handle : m_Registry.view<TagComponent>())
		{
			TagComponent& tag = m_Registry.get<TagComponent>(handle);
			if (tag.Group == id)
				tag.Group = 0;
		}
		return true;
	}

	void Scene::MoveGroup(UUID id, size_t index)
	{
		auto it = std::find_if(m_Groups.begin(), m_Groups.end(), [&](const SceneGroup& group) { return group.ID == id; });
		if (it == m_Groups.end())
			return;
		SceneGroup group = std::move(*it);
		m_Groups.erase(it);
		index = std::min(index, m_Groups.size());
		m_Groups.insert(m_Groups.begin() + static_cast<std::ptrdiff_t>(index), std::move(group));
	}

	UUID Scene::GetEntityGroup(Entity entity)
	{
		if (!entity)
			return 0;
		Entity root = entity;
		while (Entity parent = root.GetParent())
			root = parent;
		const UUID group = root.GetComponent<TagComponent>().Group;
		return FindGroup(group) ? group : UUID(0);
	}

	bool Scene::SetEntityGroup(Entity entity, UUID group)
	{
		if (!entity || entity.GetParent() || (group.IsValid() && !FindGroup(group)))
			return false;
		entity.GetComponent<TagComponent>().Group = group;
		return true;
	}

	std::vector<Entity> Scene::GetGroupEntities(UUID group, bool withDescendants)
	{
		std::vector<Entity> entities;
		if (!FindGroup(group))
			return entities;
		std::function<void(Entity)> visit = [&](Entity entity)
		{
			if (IsPendingDestroy(entity))
				return;
			entities.push_back(entity);
			if (withDescendants)
			{
				for (Entity child : entity.GetChildren())
				{
					if (child)
						visit(child);
				}
			}
		};
		for (Entity root : GetRootEntities())
		{
			if (root.GetComponent<TagComponent>().Group == group)
				visit(root);
		}
		return entities;
	}

	void Scene::SetGroups(std::vector<SceneGroup> groups)
	{
		m_Groups = std::move(groups);
		for (entt::entity handle : m_Registry.view<TagComponent>())
		{
			TagComponent& tag = m_Registry.get<TagComponent>(handle);
			if (tag.Group.IsValid() && !FindGroup(tag.Group))
				tag.Group = 0;
		}
	}

	bool Scene::IsHiddenInEditor(Entity entity)
	{
		const SceneGroup* group = FindGroup(GetEntityGroup(entity));
		return group && group->HiddenInEditor;
	}

	bool Scene::IsLockedInEditor(Entity entity)
	{
		const SceneGroup* group = FindGroup(GetEntityGroup(entity));
		return group && group->LockedInEditor;
	}

	glm::mat4 Scene::GetWorldTransform(Entity entity)
	{
		return GetParentSpace(entity) * entity.GetComponent<TransformComponent>().GetTransform();
	}

	glm::mat4 Scene::GetParentSpace(Entity entity)
	{
		Entity parent = entity.GetParent();
		if (!parent)
			return glm::mat4(1.0f);
		glm::mat4 space = GetWorldTransform(parent);
		if (const BoneAttachmentComponent* attachment = entity.TryGetComponent<BoneAttachmentComponent>(); attachment && !attachment->Bone.empty())
		{
			if (const std::optional<glm::mat4> bone = GetBoneSpace(parent, attachment->Bone))
				space = space * *bone;
		}
		return space;
	}

	std::optional<glm::mat4> Scene::GetBoneSpace(Entity entity, std::string_view bone)
	{
		const MeshRendererComponent* meshRenderer = entity.TryGetComponent<MeshRendererComponent>();
		if (!meshRenderer || !meshRenderer->RuntimeMesh || !meshRenderer->RuntimeMesh->GetSkin())
			return std::nullopt;
		const Mesh& mesh = *meshRenderer->RuntimeMesh;
		const Skeleton& skeleton = *mesh.GetSkin()->Rig;
		const int32_t joint = skeleton.FindJoint(bone);
		if (joint < 0)
			return std::nullopt;
		// The pose drawn: the Animator's this frame (a ragdoll's included), or the rest pose without one.
		glm::mat4 model = glm::inverse(skeleton.GetJoints()[static_cast<size_t>(joint)].InverseBind);
		if (const AnimatorComponent* animator = entity.TryGetComponent<AnimatorComponent>();
			animator && animator->RuntimeMesh == meshRenderer->RuntimeMesh && animator->RuntimeModelMatrices.size() == skeleton.GetJointCount())
			model = animator->RuntimeModelMatrices[static_cast<size_t>(joint)];
		return AnimatorSystem::SkinnedPartTransform(mesh) * model;
	}

	void Scene::SetWorldTransform(Entity entity, const glm::mat4& worldTransform)
	{
		const glm::mat4 local = entity.GetParent() ? glm::inverse(GetParentSpace(entity)) * worldTransform : worldTransform;
		entity.GetComponent<TransformComponent>().SetTransform(local);
	}

	void Scene::UpdateHiddenParts()
	{
		for (auto [handle, meshRenderer] : m_Registry.view<MeshRendererComponent>().each())
		{
			if (meshRenderer.HiddenParts.empty() || !meshRenderer.RuntimeMesh)
			{
				meshRenderer.RuntimeHiddenSubmeshes.clear();
				meshRenderer.RuntimeHiddenPartsMesh = nullptr;
				continue;
			}
			if (meshRenderer.RuntimeHiddenPartsMesh == meshRenderer.RuntimeMesh && meshRenderer.RuntimeHiddenPartsUsed == meshRenderer.HiddenParts)
				continue;
			const Mesh& mesh = *meshRenderer.RuntimeMesh;
			meshRenderer.RuntimeHiddenSubmeshes.assign(mesh.GetSubmeshes().size(), 0);
			for (size_t submesh = 0; submesh < mesh.GetSubmeshes().size(); submesh++)
				meshRenderer.RuntimeHiddenSubmeshes[submesh] = meshRenderer.IsPartHidden(mesh.GetPartName(submesh)) ? 1 : 0;
			meshRenderer.RuntimeHiddenPartsMesh = meshRenderer.RuntimeMesh;
			meshRenderer.RuntimeHiddenPartsUsed = meshRenderer.HiddenParts;
		}
	}

	glm::vec3 Scene::GetWorldPosition(Entity entity)
	{
		return glm::vec3(GetWorldTransform(entity)[3]);
	}

	void Scene::OnRuntimeStart()
	{
		if (m_IsRunning)
			return;

		m_IsRunning = true;
		m_IsPaused = false;
		m_GamePaused = false;
		m_GameStepping = false;
		m_GameStepFrames = 0;
		m_TimeScale = 1.0f;
		m_Time = 0.0f;
		m_FrameCount = 0;
		m_PhysicsAccumulator = 0.0f;
		s_ActiveScene = this;
		ResetUIInput();

		RefreshActiveStates();
		UpdateRuntimeCaches();
		// The edited scene's copy may carry the editor's preview: every Effect plays afresh (Play On Start
		// again), and every Animator starts afresh.
		for (entt::entity handle : m_Registry.view<EffectComponent>())
		{
			EffectComponent& effect = m_Registry.get<EffectComponent>(handle);
			effect.RuntimeStarted = false;
			effect.RuntimePlaying = false;
			effect.RuntimeFinishing = false;
		}
		for (entt::entity handle : m_Registry.view<AnimatorComponent>())
		{
			AnimatorComponent& animator = m_Registry.get<AnimatorComponent>(handle);
			animator.RuntimePlayer.Reset();
			for (AnimationLayer& layer : animator.Layers)
				layer.Reset();
			animator.RuntimeMesh = nullptr;
			animator.RuntimeSkinMatrices.clear();
			animator.RuntimePreview = false;
		}
		UpdateAnimators(0.0f);
		for (entt::entity handle : m_Registry.view<SpriteAnimatorComponent>())
		{
			SpriteAnimatorComponent& animator = m_Registry.get<SpriteAnimatorComponent>(handle);
			animator.RuntimeStarted = false;
			animator.RuntimePreview = false;
		}
		UpdateSpriteAnimators(0.0f);
		// Likewise every emitter: the editor's preview particles don't carry into play.
		for (entt::entity handle : m_Registry.view<ParticleEmitterComponent>())
			ParticleSystem::Reset(m_Registry.get<ParticleEmitterComponent>(handle), Entity(handle, this).GetUUID());
		for (entt::entity handle : m_Registry.view<TrailComponent>())
			TrailSystem::Clear(m_Registry.get<TrailComponent>(handle));
		for (entt::entity handle : m_Registry.view<EffectShapeComponent>())
		{
			// Every shape starts its cycle with play; one stopped by a script in the editor shows again.
			EffectShapeComponent& shape = m_Registry.get<EffectShapeComponent>(handle);
			shape.RuntimeTime = 0.0f;
			shape.RuntimeSpin = 0.0f;
			shape.RuntimeOffset = glm::vec2(0.0f);
			shape.RuntimeDistortionPhase = 0.0f;
			shape.RuntimeFinished = false;
		}
		for (entt::entity handle : m_Registry.view<BeamComponent>())
		{
			BeamComponent& beam = m_Registry.get<BeamComponent>(handle);
			beam.RuntimeValid = false;
			beam.RuntimeHit = false;
			beam.RuntimeHitEntity = 0;
			beam.RuntimeTime = 0.0f;
		}
		for (entt::entity handle : m_Registry.view<NavAgentComponent>())
		{
			NavAgentComponent& agent = m_Registry.get<NavAgentComponent>(handle);
			agent.RuntimeDestination.reset();
			agent.RuntimeDestinationChanged = false;
			agent.RuntimeVelocity = glm::vec3(0.0f);
		}

		m_PhysicsWorld = CreateScope<PhysicsWorld>(*this);
		m_Physics2DWorld = CreateScope<Physics2DWorld>(*this);
		m_NavAgents = CreateScope<SceneNavAgents>();
		m_PhysicsWorld->SyncBodies();
		m_Physics2DWorld->SyncBodies();
		m_Tweens = CreateScope<SceneTweens>();
		m_CameraShake.Clear();

		if (AudioEngine::IsInitialized())
			m_Audio = CreateScope<SceneAudio>(*this);

		if (ScriptEngine::IsInitialized())
			ScriptEngine::OnRuntimeStart(*this);

		if (m_Audio)
			m_Audio->OnRuntimeStart();
	}

	void Scene::OnRuntimeStop()
	{
		if (!m_IsRunning)
			return;

		if (ScriptEngine::IsInitialized())
			ScriptEngine::OnRuntimeStop(*this);

		m_PendingDestroy.clear();
		m_CameraTextureRenderers.clear();
		m_MissingCameraTextures.clear();
		Scripting::ClearQueuedScriptEvents();
		// After the scripts stopped, so a tween started in on_destroy goes too.
		m_Tweens.reset();
		m_CameraShake.Clear();
		m_Subtitles.clear();
		m_Audio.reset();
		m_NavAgents.reset();
		m_PhysicsWorld.reset();
		m_Physics2DWorld.reset();
		m_IsRunning = false;
		ResetUIInput();
		if (s_ActiveScene == this)
			s_ActiveScene = nullptr;
	}

	bool Scene::ChangeScene(const Json& json, const std::string& path)
	{
		if (!m_IsRunning || !json.is_object() || !json.contains("Entities") || !json["Entities"].is_array())
			return false;

		// On disk now, so a crash while it loads still leaves the lines before it.
		BW_CORE_INFO("Loading scene '{}'", path);
		Log::Flush();
		FlushPendingDestroys();

		// The kept entities: those marked, with everything under them. A marked entity under one that
		// goes moves to the top first, where it stays put in the world.
		std::unordered_set<UUID> kept;
		std::vector<Entity> marked;
		for (entt::entity handle : m_Registry.view<TagComponent>())
		{
			if (m_Registry.get<TagComponent>(handle).KeepAcrossScenes)
				marked.emplace_back(handle, this);
		}
		std::function<void(Entity)> keep = [&](Entity entity)
		{
			kept.insert(entity.GetUUID());
			for (Entity child : entity.GetChildren())
				keep(child);
		};
		for (Entity entity : marked)
			keep(entity);
		for (Entity entity : marked)
		{
			const UUID parent = entity.GetComponent<RelationshipComponent>().Parent;
			if (parent.IsValid() && !kept.contains(parent))
				Unparent(entity, true);
		}

		// on_destroy handlers may create entities; those go too, so only the kept ones reach the new scene.
		for (int pass = 0;; pass++)
		{
			std::vector<Entity> roots;
			for (entt::entity handle : m_Registry.view<RelationshipComponent>())
			{
				Entity entity(handle, this);
				if (!entity.GetComponent<RelationshipComponent>().Parent.IsValid() && !kept.contains(entity.GetUUID()))
					roots.push_back(entity);
			}
			if (roots.empty())
				break;
			if (pass == 16)
			{
				BW_CORE_WARN("load_scene: on_destroy handlers keep creating entities; {} of them come along to the new scene", roots.size());
				break;
			}
			for (Entity entity : roots)
			{
				if (m_Registry.valid(entity))
					DestroyEntityImmediate(entity);
			}
			FlushPendingDestroys();
		}

		// The new scene's settings and name, as a new scene would have them; a file may leave either out.
		m_Settings = SceneSettings {};
		m_Name = "Untitled";
		SceneSerializer::DeserializeFromJson(*this, json, true);
		m_NavMesh = LoadSceneNavMesh(AssetManager::GetAssetDirectory() / path);
		m_LightProbes = LoadSceneLightProbes(AssetManager::GetAssetDirectory() / path);

		std::vector<Entity> loaded;
		for (entt::entity handle : m_Registry.view<IDComponent>())
		{
			if (!kept.contains(m_Registry.get<IDComponent>(handle).ID))
				loaded.emplace_back(handle, this);
		}

		m_GamePaused = false;
		m_GameStepFrames = 0;
		ResetUIInput();
		UpdateRuntimeCaches();
		if (m_PhysicsWorld)
			m_PhysicsWorld->SyncBodies();
		if (m_Physics2DWorld)
			m_Physics2DWorld->SyncBodies();
		if (ScriptEngine::IsInitialized())
			ScriptEngine::InstantiatePendingScripts(*this);
		if (m_Audio)
			m_Audio->OnEntitiesLoaded(loaded);
		if (ScriptEngine::IsInitialized())
			Scripting::EmitSceneLoaded(m_Name, path);
		// The old scene's models, materials and textures that the new one (and its scene loaded
		// handlers) didn't take up again; a game that keeps changing scenes would otherwise keep them all.
		RequestFreeUnusedAssets();
		Log::Flush();
		return true;
	}

	void Scene::OnUpdateRuntime(Timestep timestep)
	{
		if (!m_IsRunning)
			return;
		RefreshActiveStates();

		BW_PROFILE_SCOPE("Scene Update");
		UpdateRuntimeCaches();
		// A fade into a new UI theme goes on in real time, even while the game is paused (a pause menu's theme).
		AdvanceGameUITheme(timestep.GetSeconds());

		// A step of the editor's pause, or of the game's (step_paused), is one physics step of game time
		// whatever the game's speed; otherwise game time is real time times the speed (set_time_scale).
		// While the game is paused, what still runs (the UI, Run While Paused scripts and tweens) gets
		// real time.
		bool step = false;
		if (m_IsPaused)
		{
			if (m_StepFrames == 0)
				return;
			m_StepFrames--;
			step = true;
		}
		m_GameStepping = m_GamePaused && m_GameStepFrames > 0;
		if (m_GameStepping)
		{
			m_GameStepFrames--;
			step = true;
		}

		s_ActiveScene = this;
		const float deltaTime = step ? m_Settings.FixedTimestep : IsGamePaused() ? timestep.GetSeconds() : timestep.GetSeconds() * m_TimeScale;

		// The UI goes first, so scripts see this frame's UI events and only the input it left the game.
		{
			BW_PROFILE_SCOPE("Game UI");
			UpdateUIInput();
		}

		// A camera shake and animations run in game time, so a paused game holds them.
		if (!IsGamePaused())
		{
			BW_PROFILE_SCOPE("Animation");
			m_CameraShake.Update(deltaTime);
			// Timelines first: the clips their keys play start this frame.
			UpdateTimelines(deltaTime);
			UpdateAnimators(deltaTime);
			UpdateSpriteAnimators(deltaTime);
		}

		// Tweens next, so scripts see this frame's values; while the game is paused only those marked
		// to run while paused move.
		{
			BW_PROFILE_SCOPE("Tweens");
			for (const FinishedTween& finished : m_Tweens->Update(*this, deltaTime, IsGamePaused()))
			{
				Scripting::ScriptEntity entity;
				entity.SceneID = m_SceneID;
				entity.ID = finished.Entity;
				Scripting::EmitScriptEvent("tween finished", { entity, finished.Property, static_cast<double>(finished.ID) });
			}
		}

		{
			BW_PROFILE_SCOPE("Scripts");
			if (ScriptEngine::IsInitialized())
			{
				ScriptEngine::InstantiatePendingScripts(*this);
				ScriptEngine::OnUpdate(*this, deltaTime);
			}
			// Events queued while scripts ran ('field changed'), now that none is in the middle of a line.
			Scripting::FlushQueuedScriptEvents();
		}

		// An area bake that finished takes over before agents walk, so they walk on the newest navmesh.
		UpdateNavigationBakes();
		// Agents walk after scripts, so a destination set this frame is used, and before physics, so
		// a kinematic body goes where its agent went.
		if (!IsGamePaused() && m_NavAgents)
		{
			BW_PROFILE_SCOPE("Navigation");
			// In steps of at most a 30th of a second, so a sped-up game's agents still steer and stop
			// where they would at normal speed.
			const int navSteps = std::max(1, static_cast<int>(std::ceil(deltaTime * 30.0f - 1e-4f)));
			for (int navStep = 0; navStep < navSteps; navStep++)
			{
				std::vector<NavLinkCrossing> crossings;
				const std::vector<NavAgentArrival> arrivals = m_NavAgents->Update(*this, deltaTime / static_cast<float>(navSteps), crossings);
				for (const NavLinkCrossing& crossing : crossings)
				{
					Scripting::ScriptEntity entity;
					entity.SceneID = m_SceneID;
					entity.ID = crossing.Agent;
					Scripting::ScriptEntity link;
					link.SceneID = m_SceneID;
					link.ID = crossing.Link;
					Scripting::EmitScriptEventAbout(entity, crossing.Finished ? "link crossed" : "link reached", { entity, link });
				}
				for (const NavAgentArrival& arrival : arrivals)
				{
					Scripting::ScriptEntity entity;
					entity.SceneID = m_SceneID;
					entity.ID = arrival.Entity;
					Scripting::EmitScriptEventAbout(entity, "destination reached", { entity, arrival.Reached });
				}
			}
		}

		// Path followers after agents and before physics, so a kinematic body goes where its path went.
		if (!IsGamePaused())
		{
			BW_PROFILE_SCOPE("Path Followers");
			UpdatePathFollowers(deltaTime);
		}
		// Path meshes and spawners whose points scripts moved this frame, so physics steps with their new
		// colliders.
		{
			BW_PROFILE_SCOPE("Path Meshes");
			UpdatePathMeshes();
			UpdatePathSpawners();
			UpdateScriptMeshes();
			UpdateVoxelTerrains();
			UpdateVoxelNavigation(deltaTime);
		}

		// Fixed-step physics. At most a few steps per frame (more when the game runs faster) so a slow
		// frame cannot spiral: past that, game time falls behind instead. The game's pause holds it (and
		// fixed updates) where it is.
		const float fixedTimestep = std::clamp(m_Settings.FixedTimestep, 1.0f / 480.0f, 1.0f / 15.0f);
		if (!IsGamePaused())
			m_PhysicsAccumulator = std::min(m_PhysicsAccumulator + deltaTime, fixedTimestep * 5.0f * std::max(1.0f, m_TimeScale));
		// Bodies shown between steps go back to physics' own pose for the steps, fixed updates and contacts.
		const bool interpolate = m_Settings.PhysicsInterpolation;
		if (interpolate)
		{
			m_PhysicsWorld->RestoreSimulatedPoses();
			m_Physics2DWorld->RestoreSimulatedPoses();
		}
		while (!IsGamePaused() && m_PhysicsAccumulator >= fixedTimestep)
		{
			BW_PROFILE_SCOPE("Physics");
			m_PhysicsWorld->SetGravity(m_Settings.Gravity);
			m_PhysicsWorld->SyncBodies();
			m_Physics2DWorld->SetGravity(glm::vec2(m_Settings.Gravity));
			m_Physics2DWorld->SyncBodies();
			if (ScriptEngine::IsInitialized())
			{
				BW_PROFILE_SCOPE("Fixed Update Scripts");
				ScriptEngine::OnFixedUpdate(*this, fixedTimestep);
			}
			{
				BW_PROFILE_SCOPE("Physics Step");
				m_PhysicsWorld->Step(fixedTimestep);
			}
			{
				BW_PROFILE_SCOPE("Physics 2D Step");
				m_Physics2DWorld->Step(fixedTimestep);
			}
			if (ScriptEngine::IsInitialized())
			{
				BW_PROFILE_SCOPE("Contact Scripts");
				for (const ContactEvent& event : m_PhysicsWorld->GetContactEvents())
					ScriptEngine::OnContactEvent(*this, event);
				for (const ContactEvent& event : m_Physics2DWorld->GetContactEvents())
					ScriptEngine::OnContactEvent(*this, event);
			}
			Scripting::FlushQueuedScriptEvents();
			m_PhysicsAccumulator -= fixedTimestep;
		}
		// What's left of the step decides how far between their last two steps moving bodies are shown.
		if (interpolate)
		{
			m_PhysicsWorld->InterpolatePoses(m_PhysicsAccumulator / fixedTimestep);
			m_Physics2DWorld->InterpolatePoses(m_PhysicsAccumulator / fixedTimestep);
		}
		{
			BW_PROFILE_SCOPE("Ragdolls");
			UpdateRagdolls(IsGamePaused() ? 0.0f : deltaTime);
		}

		// Particles and trails after physics, so they leave from where their entity ended up this frame;
		// 2D cameras too, so they follow where their target is shown.
		if (!IsGamePaused())
		{
			UpdateCameras2D(deltaTime);
			{
				BW_PROFILE_SCOPE("Effects");
				EffectSystem::Update(*this, deltaTime);
			}
			UpdateParticles(deltaTime);
			UpdateTrails(deltaTime);
			UpdateBeams(deltaTime);
			UpdateEffectShapes(deltaTime);
			UpdateTypingTexts(deltaTime);
			UpdateSubtitles(deltaTime);
		}

		if (m_Audio)
		{
			BW_PROFILE_SCOPE("Audio");
			m_Audio->OnUpdate();
		}

		Scripting::FlushQueuedScriptEvents();
		FlushPendingDestroys();

		// time() is game time, so it stops while the game is paused; real_time() keeps going.
		if (!IsGamePaused())
		{
			m_Time += deltaTime;
			m_TileClock += deltaTime;
		}
		m_FrameCount++;
		m_GameStepping = false;
	}

	namespace {

		// Loads (or reloads) the text's font; false when no font can be loaded.
		bool EnsureTextFont(TextComponent& text)
		{
			const std::string& path = text.GetDrawnFontPath();
			if (!text.RuntimeFont || text.LoadedFontPath != path)
			{
				text.RuntimeFont = AssetManager::GetFont(path);
				text.LoadedFontPath = path;
				text.RuntimeLayoutKey = 0;
			}
			return text.RuntimeFont != nullptr;
		}

		TextLayoutSettings MakeTextLayoutSettings(const TextComponent& text, float size, const glm::vec2& boxSize)
		{
			TextLayoutSettings settings;
			settings.Size = std::max(size, 0.0f);
			settings.LineSpacing = text.LineSpacing;
			settings.BoxSize = glm::max(boxSize, glm::vec2(0.0f));
			settings.Wrap = text.Wrap;
			settings.Alignment = text.Alignment;
			settings.VerticalAlignment = text.VerticalAlignment;
			settings.Overflow = text.Overflow;
			return settings;
		}

	}

	const TextLayout* Scene::UpdateTextLayout(TextComponent& text)
	{
		return LayoutTextComponent(text, text.GetDrawnSize(), text.BoxSize);
	}

	glm::vec2 Scene::MeasureTextSize(TextComponent& text)
	{
		if (text.UsesRichLayout())
			return MeasureRichTextComponent(text, MakeTextLayoutSettings(text, text.GetDrawnSize(), glm::vec2(text.BoxSize.x, 0.0f)));
		if (!EnsureTextFont(text))
			return glm::vec2(0.0f);
		return MeasureText(*text.RuntimeFont, text.Text, MakeTextLayoutSettings(text, text.GetDrawnSize(), glm::vec2(text.BoxSize.x, 0.0f)));
	}

	float Scene::GetUITextScale()
	{
		return Accessibility::Get().TextScale;
	}

	glm::vec2 Scene::MeasureUITextGrowth(TextComponent& text, float width)
	{
		const float scale = GetUITextScale();
		if (scale == 1.0f || text.Text.empty())
			return glm::vec2(0.0f);
		// Measured once per change of what shapes it, not every frame.
		uint64_t key = std::hash<std::string>()(text.Text);
		const auto combine = [&key](uint64_t value) { key ^= value + 0x9E3779B97F4A7C15ull + (key << 6) + (key >> 2); };
		for (float value : { scale, width, text.GetDrawnSize(), text.LineSpacing })
			combine(std::hash<float>()(value));
		combine(std::hash<std::string>()(text.GetDrawnFontPath()));
		combine((text.Rich ? 0x10u : 0u) | (text.Wrap ? 0x100u : 0u));
		key |= 1u;
		for (int slot = 0; slot < 2; slot++)
		{
			if (key == text.RuntimeTextGrowthKey[slot])
				return text.RuntimeTextGrowth[slot];
		}

		const auto measure = [&](float size, float boxWidth)
		{
			const TextLayoutSettings settings = MakeTextLayoutSettings(text, size, glm::vec2(boxWidth, 0.0f));
			if (text.Rich)
				return MeasureRichTextComponent(text, settings);
			return EnsureTextFont(text) ? MeasureText(*text.RuntimeFont, text.Text, settings) : glm::vec2(0.0f);
		};
		const float size = text.GetDrawnSize();
		glm::vec2 growth(0.0f);
		if (text.Wrap && width > 0.0f)
		{
			// Wrapped text keeps its width and grows down, unless its longest word no longer fits on a line
			// (a button's one-word label): then it grows wide enough for that word, rather than breaking it.
			float longest = 0.0f;
			if (EnsureTextFont(text))
			{
				const std::string words = text.Rich ? StripRichText(text.Text) : text.Text;
				TextLayoutSettings single = MakeTextLayoutSettings(text, size * scale, glm::vec2(0.0f));
				single.Wrap = false;
				size_t start = 0;
				while (start < words.size())
				{
					const size_t end = std::min(words.find_first_of(" \t\n", start), words.size());
					if (end > start)
						longest = std::max(longest, MeasureText(*text.RuntimeFont, words.substr(start, end - start), single).x);
					start = end + 1;
				}
			}
			growth.x = std::max(longest - width, 0.0f);
			growth.y = std::max(measure(size * scale, width + growth.x).y - measure(size, width).y, 0.0f);
		}
		else
		{
			growth = glm::max(measure(size * scale, 0.0f) - measure(size, 0.0f), glm::vec2(0.0f));
		}
		// The newer measurement goes first; the older one stays for the other width.
		text.RuntimeTextGrowth[1] = text.RuntimeTextGrowth[0];
		text.RuntimeTextGrowthKey[1] = text.RuntimeTextGrowthKey[0];
		text.RuntimeTextGrowth[0] = growth;
		text.RuntimeTextGrowthKey[0] = key;
		return growth;
	}

	const TextLayout* Scene::LayoutTextComponent(TextComponent& text, float size, const glm::vec2& boxSize)
	{
		if (text.UsesRichLayout())
			return LayoutRichTextComponent(text, MakeTextLayoutSettings(text, size, boxSize)) ? &text.RuntimeLayout : nullptr;
		if (!EnsureTextFont(text))
			return nullptr;

		// Lay the text out again only when something that shapes it changed.
		uint64_t key = std::hash<std::string>()(text.Text);
		const auto combine = [&key](uint64_t value) { key ^= value + 0x9E3779B97F4A7C15ull + (key << 6) + (key >> 2); };
		combine(std::hash<const void*>()(text.RuntimeFont.get()));
		for (float value : { size, boxSize.x, boxSize.y, text.LineSpacing })
			combine(std::hash<float>()(value));
		combine((static_cast<uint64_t>(text.Alignment) << 24) | (static_cast<uint64_t>(text.VerticalAlignment) << 16)
			| (static_cast<uint64_t>(text.Overflow) << 8) | (text.Wrap ? 1u : 0u));
		key |= 1;	// 0 means "not laid out yet"
		if (key != text.RuntimeLayoutKey)
		{
			text.RuntimeLayout = LayoutText(*text.RuntimeFont, text.Text, MakeTextLayoutSettings(text, size, boxSize));
			text.RuntimeLayoutKey = key;
		}
		return &text.RuntimeLayout;
	}

	bool Scene::BakeNavigation(std::string& error)
	{
		// Mesh colliders bake from their meshes, which may not have been loaded yet (an entity made this frame).
		UpdateRuntimeCaches();
		Scope<NavMesh> navMesh = NavMesh::Build(CollectNavigationGeometry(*this), m_Settings.Navigation, error);
		if (!navMesh)
			return false;
		m_NavMesh = Ref<NavMesh>(std::move(navMesh));
		return true;
	}

	bool Scene::BakeNavigationArea(const AABB& area, std::string& error)
	{
		const auto finite = [](const glm::vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
		if (!area.IsValid() || !finite(area.Min) || !finite(area.Max))
		{
			error = "the area must be a box with its lowest corner below its highest";
			return false;
		}
		if (m_NavMeshBakeQueued)
		{
			m_NavMeshBakeQueued->Expand(area.Min);
			m_NavMeshBakeQueued->Expand(area.Max);
		}
		else
			m_NavMeshBakeQueued = area;
		UpdateNavigationBakes();
		return true;
	}

	bool Scene::IsNavigationBaking() const
	{
		return m_NavMeshBake != nullptr || m_NavMeshBakeQueued.has_value();
	}

	void Scene::FinishNavigationBakes()
	{
		while (IsNavigationBaking())
		{
			if (m_NavMeshBake)
			{
				try
				{
					JobSystem::Wait(m_NavMeshBake->Job);
				}
				catch (const std::exception&)
				{
					// UpdateNavigationBakes reports it.
				}
			}
			UpdateNavigationBakes();
		}
	}

	void Scene::UpdateNavigationBakes()
	{
		if (m_NavMeshBake)
		{
			if (!m_NavMeshBake->Job.IsDone())
				return;
			Scope<NavMeshBake> finished = std::move(m_NavMeshBake);
			// Waiting on a finished job only hands over what it threw.
			try
			{
				JobSystem::Wait(finished->Job);
			}
			catch (const std::exception& exception)
			{
				finished->Error = exception.what();
			}
			if (!finished->Result)
				BW_CORE_WARN("Navigation: the area couldn't be baked: {}", finished->Error);
			else if (finished->Base == m_NavMesh)
				m_NavMesh = std::move(finished->Result);
			// Otherwise a whole bake (or a scene's navmesh) replaced what it started from: it's left out,
			// as the newer navmesh already covers the scene as it was then.
		}
		if (!m_NavMeshBakeQueued)
			return;

		// Mesh colliders bake from their meshes, which may not have been loaded yet (an entity made this frame).
		UpdateRuntimeCaches();
		const AABB area = *m_NavMeshBakeQueued;
		m_NavMeshBakeQueued.reset();
		auto bake = CreateScope<NavMeshBake>();
		bake->Base = m_NavMesh;
		Ref<NavMeshGeometry> geometry;
		if (m_NavMesh)
		{
			const AABB bounds = m_NavMesh->GetRebakeBounds(area);
			if (!bounds.IsValid())
			{
				BW_CORE_WARN("Navigation: the area to bake is outside the navmesh; bake the whole scene to cover more ground");
				return;
			}
			geometry = CreateRef<NavMeshGeometry>(CollectNavigationGeometry(*this, &bounds));
		}
		else
			geometry = CreateRef<NavMeshGeometry>(CollectNavigationGeometry(*this));
		NavMeshBake* state = bake.get();
		const NavMeshSettings settings = m_Settings.Navigation;
		bake->Job = JobSystem::Run([state, geometry, area, settings]()
		{
			Scope<NavMesh> navMesh = state->Base ? NavMesh::Rebake(*state->Base, *geometry, area, state->Error)
				: NavMesh::Build(*geometry, settings, state->Error);
			if (navMesh)
				state->Result = Ref<NavMesh>(std::move(navMesh));
		});
		m_NavMeshBake = std::move(bake);
	}

	void Scene::OnUpdateEditor(Timestep timestep)
	{
		RefreshActiveStates();
		UpdateRuntimeCaches();
		UpdateAnimators(timestep.GetSeconds());
		UpdateSpriteAnimators(timestep.GetSeconds());
		EffectSystem::Update(*this, timestep.GetSeconds());
		UpdateParticles(timestep.GetSeconds());
		m_TileClock += timestep.GetSeconds();
		UpdateTrails(timestep.GetSeconds());
		UpdateBeams(timestep.GetSeconds());
		UpdateEffectShapes(timestep.GetSeconds());
		UpdateNavigationBakes();
	}

	void Scene::UpdateEffectShapes(float seconds)
	{
		BW_PROFILE_SCOPE("EffectShapes");
		auto shapes = m_Registry.view<EffectShapeComponent>(entt::exclude<InactiveComponent>);
		for (entt::entity handle : shapes)
			EffectShapeSystem::Update(shapes.get<EffectShapeComponent>(handle), seconds);
	}

	void Scene::UpdateBeams(float seconds)
	{
		BW_PROFILE_SCOPE("Beams");
		seconds = std::isfinite(seconds) ? std::max(seconds, 0.0f) : 0.0f;
		auto beams = m_Registry.view<BeamComponent>(entt::exclude<InactiveComponent>);
		for (entt::entity handle : beams)
		{
			BeamComponent& beam = beams.get<BeamComponent>(handle);
			Entity entity(handle, this);
			beam.RuntimeValid = false;
			beam.RuntimeHit = false;
			beam.RuntimeHitEntity = 0;
			// A long run's clock wraps, so its sines stay precise.
			beam.RuntimeTime = std::fmod(beam.RuntimeTime + seconds, 10000.0f);
			if (!beam.Active)
				continue;
			const glm::mat4 world = GetWorldTransform(entity);
			beam.RuntimeStart = glm::vec3(world[3]);
			switch (beam.EndMode)
			{
				case BeamEndMode::Point:
					beam.RuntimeEnd = glm::vec3(world * glm::vec4(beam.EndPoint, 1.0f));
					beam.RuntimeValid = true;
					break;
				case BeamEndMode::Entity:
					if (Entity target = TryGetEntityByUUID(beam.Target); target && target != entity)
					{
						beam.RuntimeEnd = glm::vec3(GetWorldTransform(target)[3]);
						beam.RuntimeValid = true;
					}
					break;
				case BeamEndMode::Raycast:
				{
					const glm::vec3 forward = -glm::vec3(world[2]);
					const float forwardLength = glm::length(forward);
					if (!(forwardLength > 1e-6f))
						break;
					const glm::vec3 direction = forward / forwardLength;
					beam.RuntimeEnd = beam.RuntimeStart + direction * beam.Length;
					RaycastHit hit;
					if (m_PhysicsWorld && m_PhysicsWorld->Raycast(beam.RuntimeStart, direction, beam.Length, hit, entity.GetUUID()))
					{
						beam.RuntimeEnd = hit.Point;
						beam.RuntimeHit = true;
						beam.RuntimeHitEntity = hit.Entity;
						beam.RuntimeHitNormal = hit.Normal;
					}
					beam.RuntimeValid = true;
					break;
				}
			}
		}
	}

	void Scene::UpdatePathMeshes()
	{
		auto view = m_Registry.view<PathMeshComponent, PathComponent>();
		for (const entt::entity handle : view)
		{
			PathMeshComponent& pathMesh = view.get<PathMeshComponent>(handle);
			PathComponent& path = view.get<PathComponent>(handle);
			pathMesh.Clamp();
			if (Renderer::IsInitialized())
			{
				if (pathMesh.Mode == PathMeshMode::Bend && pathMesh.LoadedMeshPath != pathMesh.MeshPath)
				{
					pathMesh.RuntimeSourceMesh = pathMesh.MeshPath.empty() ? nullptr : AssetManager::GetMesh(pathMesh.MeshPath);
					pathMesh.LoadedMeshPath = pathMesh.MeshPath;
				}
				if (pathMesh.LoadedMaterialPath != pathMesh.MaterialPath)
				{
					pathMesh.RuntimeMaterial = pathMesh.MaterialPath.empty() ? nullptr : AssetManager::GetMaterial(pathMesh.MaterialPath);
					pathMesh.LoadedMaterialPath = pathMesh.MaterialPath;
				}
			}
			const Mesh* source = pathMesh.Mode == PathMeshMode::Bend ? pathMesh.RuntimeSourceMesh.get() : nullptr;
			const PathMeshSettings& settings = pathMesh;
			if (pathMesh.RuntimeBuilt && pathMesh.RuntimeBuiltSettings == settings && pathMesh.RuntimeBuiltClosed == path.Closed
				&& pathMesh.RuntimeBuiltSource == (source ? source->GetID() : 0) && pathMesh.RuntimeBuiltPoints == path.Points)
				continue;

			PathMeshData data = PathMeshBuilder::Build(PathSystem::GetCurve(path), settings, source);
			if (!data.Error.empty())
			{
				// Said once per change, not every frame: it's built again only when something changes.
				BW_CORE_WARN("Path Mesh on '{}': {}", Entity(handle, this).GetName(), data.Error);
				pathMesh.RuntimeMesh = nullptr;
				pathMesh.RuntimeError = std::move(data.Error);
			}
			else
			{
				pathMesh.RuntimeError.clear();
				std::vector<Ref<Material>> materials;
				if (source)
					materials = source->GetMaterials();
				pathMesh.RuntimeMesh = CreateRef<Mesh>("Path Mesh", std::move(data.Vertices), std::move(data.Indices),
					std::move(data.Submeshes), std::move(materials));
			}
			pathMesh.RuntimeBuiltSettings = settings;
			pathMesh.RuntimeBuiltPoints = path.Points;
			pathMesh.RuntimeBuiltClosed = path.Closed;
			pathMesh.RuntimeBuiltSource = source ? source->GetID() : 0;
			pathMesh.RuntimeBuilt = true;
			pathMesh.RuntimeVersion++;
		}
	}

	void Scene::UpdateScriptMeshes()
	{
		// Looked up every time, as a scene file's meshes aren't: a script may make the mesh after the
		// renderer first asked for it, or remove it and make another. Without a GPU too, for colliders.
		for (entt::entity handle : m_Registry.view<MeshRendererComponent>())
		{
			MeshRendererComponent& meshRenderer = m_Registry.get<MeshRendererComponent>(handle);
			if (RuntimeMeshes::IsPath(meshRenderer.MeshPath))
			{
				meshRenderer.RuntimeMesh = AssetManager::GetMesh(meshRenderer.MeshPath);
				meshRenderer.LoadedMeshPath = meshRenderer.MeshPath;
			}
		}
		for (entt::entity handle : m_Registry.view<MeshInstancesComponent>())
		{
			MeshInstancesComponent& instances = m_Registry.get<MeshInstancesComponent>(handle);
			if (RuntimeMeshes::IsPath(instances.MeshPath))
			{
				instances.RuntimeMesh = AssetManager::GetMesh(instances.MeshPath);
				instances.LoadedMeshPath = instances.MeshPath;
			}
		}
	}

	Entity Scene::GetGeneratedOwner(Entity entity)
	{
		for (Entity at = entity; at; at = at.GetParent())
		{
			if (const GeneratedComponent* spawned = at.TryGetComponent<GeneratedComponent>())
				return TryGetEntityByUUID(spawned->Owner);
		}
		return {};
	}

	void Scene::UpdatePathSpawners()
	{
		// Collected first: placing prefabs adds entities, which mustn't happen while walking the view.
		std::vector<Entity> spawners;
		for (const entt::entity handle : m_Registry.view<PathSpawnerComponent, PathComponent>())
			spawners.emplace_back(handle, this);

		for (Entity entity : spawners)
		{
			PathSpawnerComponent& spawner = entity.GetComponent<PathSpawnerComponent>();
			const PathComponent& path = entity.GetComponent<PathComponent>();
			spawner.Clamp();
			if (Renderer::IsInitialized() && spawner.Item == PathSpawnItem::Model)
			{
				if (spawner.LoadedMeshPath != spawner.MeshPath)
				{
					spawner.RuntimeMesh = spawner.MeshPath.empty() ? nullptr : AssetManager::GetMesh(spawner.MeshPath);
					spawner.LoadedMeshPath = spawner.MeshPath;
				}
				if (spawner.LoadedMaterialPath != spawner.MaterialPath)
				{
					spawner.RuntimeMaterial = spawner.MaterialPath.empty() ? nullptr : AssetManager::GetMaterial(spawner.MaterialPath);
					spawner.LoadedMaterialPath = spawner.MaterialPath;
				}
			}
			const PathSpawnerSettings& settings = spawner;
			if (spawner.RuntimeBuilt && spawner.RuntimeBuiltSettings == settings && spawner.RuntimeBuiltClosed == path.Closed
				&& spawner.RuntimeBuiltPoints == path.Points)
				continue;

			// The copies made last time go, whatever is made now.
			for (UUID spawned : spawner.RuntimeSpawned)
			{
				if (Entity old = TryGetEntityByUUID(spawned))
					DestroyEntity(old);
			}
			spawner.RuntimeSpawned.clear();
			spawner.RuntimePlacements.clear();
			spawner.RuntimeError.clear();
			spawner.RuntimeBuiltSettings = settings;
			spawner.RuntimeBuiltPoints = path.Points;
			spawner.RuntimeBuiltClosed = path.Closed;
			spawner.RuntimeBuilt = true;

			bool truncated = false;
			std::vector<glm::mat4> placements = PathSpawner::Placements(PathSystem::GetCurve(entity.GetComponent<PathComponent>()), settings, &truncated);
			if (truncated)
				BW_CORE_WARN("Path Spawner on '{}': only the first {} copies are placed; make Spacing larger", entity.GetName(), PathSpawnerSettings::MaxCopies);
			if (spawner.Item == PathSpawnItem::Model)
			{
				spawner.RuntimePlacements = std::move(placements);
				continue;
			}

			if (spawner.PrefabPath.empty())
			{
				spawner.RuntimeError = "Choose a prefab to place";
				continue;
			}
			// A spawner inside a copy another spawner made doesn't place prefabs, so a prefab that places
			// itself can't multiply without end.
			if (GetGeneratedOwner(entity))
			{
				spawner.RuntimeError = "A spawner inside a copy another spawner placed doesn't place prefabs";
				continue;
			}
			for (const glm::mat4& placement : placements)
			{
				Entity copy = SceneSerializer::InstantiatePrefab(*this, spawner.PrefabPath, entity);
				if (!copy)
				{
					spawner.RuntimeError = "The prefab '" + spawner.PrefabPath + "' couldn't be placed";
					BW_CORE_WARN("Path Spawner on '{}': {}", entity.GetName(), spawner.RuntimeError);
					break;
				}
				// The prefab's own placing of its root (raised, turned, scaled) is kept, on top of the path's.
				TransformComponent& transform = copy.GetTransform();
				transform.SetTransform(placement * transform.GetTransform());
				copy.AddOrReplaceComponent<GeneratedComponent>().Owner = entity.GetUUID();
				spawner.RuntimeSpawned.push_back(copy.GetUUID());
			}
		}
	}

	void Scene::UpdatePathFollowers(float seconds)
	{
		struct Reached { UUID Follower; UUID Path; };
		std::vector<Reached> reached;
		auto followers = GetActiveEntitiesWith<PathFollowerComponent>();
		for (const entt::entity handle : followers)
		{
			PathFollowerComponent& follower = followers.get<PathFollowerComponent>(handle);
			Entity pathEntity = follower.Path != 0 ? TryGetEntityByUUID(follower.Path) : Entity();
			// A path on the follower or under it would move with it, so it would chase its own track.
			const Entity self(handle, this);
			if (!pathEntity || !pathEntity.HasComponent<PathComponent>() || pathEntity == self || pathEntity.IsDescendantOf(self))
				continue;

			// The follower moves in world meters, so scaling the path doesn't change its speed.
			const PathCurve& curve = PathSystem::GetCurve(pathEntity.GetComponent<PathComponent>());
			const float pathScale = PathSystem::GetWorldScale(GetWorldTransform(pathEntity));
			if (PathSystem::Step(follower, curve.GetLength() * pathScale, seconds))
				reached.push_back({ self.GetUUID(), follower.Path });
			PlacePathFollower(self);
		}

		for (const Reached& end : reached)
		{
			Scripting::ScriptEntity entity;
			entity.SceneID = m_SceneID;
			entity.ID = end.Follower;
			Scripting::ScriptEntity path;
			path.SceneID = m_SceneID;
			path.ID = end.Path;
			Scripting::EmitScriptEventAbout(entity, "path ended", { entity, path });
		}
	}

	void Scene::PlacePathFollower(Entity entity)
	{
		if (!entity || !entity.HasComponent<PathFollowerComponent>())
			return;
		PathFollowerComponent& follower = entity.GetComponent<PathFollowerComponent>();
		Entity pathEntity = follower.Path != 0 ? TryGetEntityByUUID(follower.Path) : Entity();
		if (!pathEntity || !pathEntity.HasComponent<PathComponent>() || pathEntity == entity || pathEntity.IsDescendantOf(entity))
			return;

		const PathCurve& curve = PathSystem::GetCurve(pathEntity.GetComponent<PathComponent>());
		const glm::mat4 pathWorld = GetWorldTransform(pathEntity);
		const float pathScale = PathSystem::GetWorldScale(pathWorld);
		const float distance = follower.RuntimeStarted ? follower.RuntimeDistance
			: std::clamp(follower.StartDistance, 0.0f, curve.GetLength() * pathScale);
		const bool backward = follower.RuntimeBackward != (follower.Speed < 0.0f);
		const PathSystem::Placement placement = PathSystem::Place(curve.SampleAtDistance(distance / pathScale),
			pathWorld, follower.Facing, backward);

		glm::vec3 translation, scale;
		glm::quat rotation;
		if (!Math::DecomposeTransform(GetWorldTransform(entity), translation, rotation, scale))
			return;
		if (placement.Rotation)
			rotation = *placement.Rotation;
		SetWorldTransform(entity, glm::translate(glm::mat4(1.0f), placement.Position) * glm::mat4_cast(rotation) * glm::scale(glm::mat4(1.0f), scale));
	}

	void Scene::UpdateTrails(float seconds)
	{
		BW_PROFILE_SCOPE("Trails");
		auto trails = m_Registry.view<TrailComponent>(entt::exclude<InactiveComponent>);
		for (entt::entity handle : trails)
		{
			const glm::mat4 world = GetWorldTransform(Entity(handle, this));
			TrailSystem::Update(trails.get<TrailComponent>(handle), glm::vec3(world[3]), seconds, glm::vec3(world[1]));
		}
	}

	void Scene::UpdateParticles(float seconds)
	{
		BW_PROFILE_SCOPE("Particles");
		std::vector<DebrisLanded> landed;
		// Full-collision chunks' touches in the physics steps since the last frame, by body.
		std::unordered_map<uint64_t, DebrisImpact> impacts;
		if (m_PhysicsWorld)
			for (const DebrisImpact& impact : m_PhysicsWorld->TakeDebrisImpacts())
				impacts[impact.Body] = impact;
		std::unordered_set<UUID> rigidOwners;
		auto emitters = m_Registry.view<ParticleEmitterComponent>(entt::exclude<InactiveComponent>);
		for (entt::entity handle : emitters)
		{
			Entity entity(handle, this);
			ParticleEmitterComponent& emitter = emitters.get<ParticleEmitterComponent>(handle);
			// A new emitter, or a copy of another (a duplicate), gets its own entity's random sequence
			// the first time it updates, keeping whatever a script already asked of it.
			const UUID id = entity.GetUUID();
			if (emitter.RuntimeRandom == 0 || emitter.RuntimeSeed != static_cast<uint64_t>(id))
			{
				// A copy's GPU particles stay with the emitter it was copied from.
				if (emitter.RuntimeSeed != static_cast<uint64_t>(id))
					emitter.RuntimeGpu = nullptr;
				ParticleSystem::Seed(emitter, id);
			}
			if (emitter.Look == ParticleLook::Mesh)
				LoadDebrisMeshes(emitter);
			const glm::mat4 transform = GetWorldTransform(entity);
			ParticleSystem::Update(emitter, transform, m_Settings.Gravity, seconds);
			StepGpuParticles(emitter, transform);
			if (emitter.Look == ParticleLook::Mesh)
			{
				CollideDebris(entity, emitter, seconds, landed);
				if (m_PhysicsWorld && emitter.Collision == ParticleCollision::Full)
				{
					SyncDebrisBodies(entity, emitter, impacts, landed);
					rigidOwners.insert(entity.GetUUID());
				}
			}
			DebrisSystem::UpdateDust(emitter, seconds);
		}
		// Bodies of chunks whose emitter went (removed, turned off, or no longer Full) go with it.
		if (m_PhysicsWorld)
		{
			for (UUID owner : m_PhysicsWorld->GetDebrisOwners())
				if (!rigidOwners.contains(owner))
					m_PhysicsWorld->KeepDebrisBodies(owner, {});
		}

		// Scripts hear of landings once every emitter has moved, so one that adds or removes an
		// emitter can't disturb the walk above.
		for (const DebrisLanded& landing : landed)
		{
			Scripting::ScriptEntity source;
			source.SceneID = m_SceneID;
			source.ID = landing.Emitter;
			Scripting::EmitScriptEventAbout(source, "debris landed", { source, landing.Position, static_cast<double>(landing.Speed) });
		}
	}

	float Scene::GetEffectFade(Entity entity)
	{
		// An effect's light is the layer itself or under it.
		for (Entity at = entity; at; at = at.GetParent())
		{
			if (const auto* layer = at.TryGetComponent<EffectLayerComponent>())
				return layer->RuntimeFade;
		}
		return 1.0f;
	}

	void Scene::SubmitDebris(SceneRenderer& renderer, const ParticleEmitterComponent& emitter, const glm::mat4& entityToWorld, uint32_t renderID) const
	{
		if (emitter.MeshParts)
		{
			const Ref<Mesh> model = emitter.RuntimeMeshes.empty() ? nullptr : emitter.RuntimeMeshes.front();
			if (!model)
				return;
			for (const Particle& particle : emitter.RuntimeParticles)
			{
				if (particle.Mesh >= emitter.RuntimePartHidden.size())
					continue;
				renderer.SubmitMesh(model, DebrisSystem::GetChunkTransform(emitter, particle, entityToWorld), renderID,
					emitter.RuntimeMeshMaterial, true, nullptr, nullptr, &emitter.RuntimePartHidden[particle.Mesh]);
			}
			return;
		}
		// Each model's chunks as one instanced batch.
		std::vector<glm::mat4> transforms;
		for (size_t index = 0; index < emitter.RuntimeMeshes.size(); index++)
		{
			const Ref<Mesh>& model = emitter.RuntimeMeshes[index];
			if (!model)
				continue;
			transforms.clear();
			for (const Particle& particle : emitter.RuntimeParticles)
				if (particle.Mesh == index && ParticleSystem::GetSize(emitter, particle) > 0.0f)
					transforms.push_back(DebrisSystem::GetChunkTransform(emitter, particle, entityToWorld));
			if (!transforms.empty())
				renderer.SubmitMeshInstances(model, transforms, renderID, emitter.RuntimeMeshMaterial);
		}
	}

	void Scene::SyncDebrisBodies(Entity entity, ParticleEmitterComponent& emitter, const std::unordered_map<uint64_t, DebrisImpact>& impacts,
		std::vector<DebrisLanded>& outLanded)
	{
		const UUID owner = entity.GetUUID();
		std::vector<uint64_t> live;
		live.reserve(emitter.RuntimeParticles.size());
		std::vector<DebrisSystem::Landing> landings;
		for (Particle& particle : emitter.RuntimeParticles)
		{
			DebrisState state;
			if (particle.Body != 0 && !m_PhysicsWorld->GetDebrisBody(particle.Body, state))
				particle.Body = 0;	// Its body went (the emitter was turned off a while): make it again
			if (particle.Body == 0)
			{
				// A new chunk (or one back from light collisions) becomes a body where it is, as it moves.
				DebrisChunk chunk;
				chunk.HalfExtents = DebrisSystem::GetChunkHalfSize(emitter, particle) * ParticleSystem::GetSize(emitter, particle);
				chunk.Position = particle.Position;
				chunk.Rotation = particle.Orientation;
				chunk.Velocity = particle.Velocity;
				chunk.AngularVelocity = particle.AngularVelocity;
				chunk.Friction = emitter.Friction;
				chunk.Bounce = emitter.Bounce;
				particle.Body = m_PhysicsWorld->AddDebrisBody(owner, chunk);
				particle.Resting = false;
				if (particle.Body != 0)
					live.push_back(particle.Body);
				continue;
			}
			live.push_back(particle.Body);
			particle.PreviousPosition = particle.Position;
			particle.Position = state.Position;
			particle.Orientation = state.Rotation;
			particle.Velocity = state.Velocity;
			particle.AngularVelocity = state.AngularVelocity;
			particle.Resting = state.Asleep;
			auto impact = impacts.find(particle.Body);
			if (impact != impacts.end() && !particle.Landed && impact->second.Speed >= emitter.MinImpactSpeed)
			{
				particle.Landed = true;
				landings.push_back({ impact->second.Point, impact->second.Normal, impact->second.Speed });
			}
		}
		// Chunks that died since the last frame take their bodies with them.
		m_PhysicsWorld->KeepDebrisBodies(owner, live);
		AddDebrisLandings(emitter, owner, landings, outLanded);
	}

	void Scene::AddDebrisLandings(ParticleEmitterComponent& emitter, UUID owner, std::vector<DebrisSystem::Landing>& landings,
		std::vector<DebrisLanded>& outLanded)
	{
		if (landings.empty())
			return;
		std::stable_sort(landings.begin(), landings.end(), [](const DebrisSystem::Landing& a, const DebrisSystem::Landing& b) { return a.Speed > b.Speed; });
		size_t sounds = 0;
		for (const DebrisSystem::Landing& landing : landings)
		{
			DebrisSystem::AddDust(emitter, landing);
			if (!emitter.LandingSound.empty() && AudioEngine::IsInitialized() && sounds < DebrisSystem::c_MaxLandingSounds)
			{
				AudioEngine::PlayOneShotAt(emitter.LandingSound, landing.Position, emitter.LandingVolume, DebrisSystem::NextLandingPitch(emitter));
				sounds++;
			}
			outLanded.push_back({ owner, landing.Position, landing.Speed });
		}
	}

	void Scene::LoadDebrisMeshes(ParticleEmitterComponent& emitter)
	{
		if (emitter.LoadedMeshMaterialPath != emitter.MeshMaterialPath)
		{
			emitter.RuntimeMeshMaterial = emitter.MeshMaterialPath.empty() ? nullptr : AssetManager::GetMaterial(emitter.MeshMaterialPath);
			emitter.LoadedMeshMaterialPath = emitter.MeshMaterialPath;
		}
		if (emitter.LoadedMeshes == emitter.Meshes && emitter.LoadedMeshParts == emitter.MeshParts)
			return;
		emitter.RuntimeMeshes.clear();
		for (const std::string& path : emitter.Meshes)
			emitter.RuntimeMeshes.push_back(path.empty() ? nullptr : AssetManager::GetMesh(path));
		emitter.LoadedMeshes = emitter.Meshes;
		emitter.LoadedMeshParts = emitter.MeshParts;
		DebrisSystem::SetShapes(emitter, emitter.RuntimeMeshes);
		emitter.RuntimeNextPart = 0;
	}

	void Scene::CollideDebris(Entity entity, ParticleEmitterComponent& emitter, float seconds, std::vector<DebrisLanded>& outLanded)
	{
		// Colliders are there only while the game plays.
		if (!m_PhysicsWorld || emitter.Collision != ParticleCollision::Light)
			return;
		const UUID self = entity.GetUUID();
		const PhysicsWorld& physics = *m_PhysicsWorld;
		const DebrisSystem::SweepFunction sweep = [&physics, self](const glm::vec3& origin, const glm::vec3& direction, float distance,
			float radius, glm::vec3& outPoint, glm::vec3& outNormal, float& outDistance)
		{
			QueryShape ball;
			ball.Type = QueryShape::Kind::Sphere;
			ball.Radius = radius;
			RaycastHit hit;
			if (!physics.ShapeCast(ball, origin, direction, distance, hit, self))
				return false;
			outPoint = hit.Point;
			outNormal = hit.Normal;
			outDistance = hit.Distance;
			return true;
		};
		std::vector<DebrisSystem::Landing> landings;
		DebrisSystem::Collide(emitter, sweep, seconds, landings);
		if (landings.empty())
			return;

		AddDebrisLandings(emitter, self, landings, outLanded);
	}

	void Scene::StepGpuParticles(ParticleEmitterComponent& emitter, const glm::mat4& transform)
	{
		// Without a GPU (dedicated servers, unit tests) a GPU emitter sends nothing.
		if (!emitter.SimulateOnGpu || !Renderer::IsInitialized())
		{
			emitter.RuntimeGpu = nullptr;
			emitter.RuntimeGpuSend = 0;
			emitter.RuntimeGpuStep = 0.0f;
			return;
		}
		const uint32_t capacity = std::max(emitter.MaxParticles, 1u);
		if (!emitter.RuntimeGpu || emitter.RuntimeGpu->GetCapacity() != capacity)
			emitter.RuntimeGpu = CreateRef<GpuParticleEmitter>(capacity);
		emitter.RuntimeGpu->Step(ParticleSystem::GetGpuData(emitter, transform, m_Settings.Gravity), emitter.RuntimeGpuClear, &emitter.MotionShader);
		emitter.RuntimeGpuSerial += emitter.RuntimeGpuSend;
		emitter.RuntimeGpuSend = 0;
		emitter.RuntimeGpuClear = false;
		emitter.RuntimeGpuStep = 0.0f;
	}

	namespace {

		// The clip an Animator starts with: its Clip, or the mesh's first. Null for an unknown name.
		// What the Animator plays when it starts: its clip or blend space, or the mesh's first clip.
		AnimationMotion FindStartMotion(AnimatorComponent& animator, const MeshSkin& skin)
		{
			if (animator.Clip.empty())
			{
				const std::vector<Ref<AnimationClip>>& clips = AnimatorSystem::GetClips(animator, skin);
				return { clips.empty() ? nullptr : clips.front(), nullptr };
			}
			return AnimatorSystem::FindMotion(animator, skin, animator.Clip);
		}

		// The editor's preview follows an edit: a new start clip, or (with states) a new motion for the
		// state it's in, or that state gone.
		bool PreviewOutOfDate(AnimatorComponent& animator, const MeshSkin& skin)
		{
			if (animator.States.empty())
				return animator.RuntimeState >= 0 || animator.RuntimePlayer.GetMotion() != FindStartMotion(animator, skin);
			if (animator.RuntimeState < 0 || static_cast<size_t>(animator.RuntimeState) >= animator.States.size())
				return true;
			const AnimationState& state = animator.States[static_cast<size_t>(animator.RuntimeState)];
			return animator.RuntimePlayer.GetMotion() != AnimatorSystem::FindMotion(animator, skin, state.Motion);
		}

		// The editor's preview shows each layer's start clip; a change of one starts the preview over.
		bool LayerClipsChanged(AnimatorComponent& animator, const MeshSkin& skin)
		{
			for (const AnimationLayer& layer : animator.Layers)
			{
				if (layer.RuntimePlayer.GetMotion() != AnimatorSystem::FindMotion(animator, skin, layer.Clip))
					return true;
			}
			return false;
		}

	}

	void Scene::StartAnimator(Entity entity, AnimatorComponent& animator, const Ref<Mesh>& mesh, bool warnUnknownClip)
	{
		animator.RuntimeMesh = mesh;
		animator.RuntimePlayer.Reset();
		for (AnimationLayer& layer : animator.Layers)
			layer.Reset();
		AnimatorSystem::ResetParameters(animator);
		animator.RuntimeSkinMatrices.clear();
		const MeshSkin* skin = mesh ? mesh->GetSkin() : nullptr;
		if (!skin)
			return;
		const bool start = animator.PlayOnStart || !m_IsRunning;
		animator.RuntimeState = -1;
		if (!animator.States.empty())
		{
			// The state machine starts in its start state (the first, unless one is chosen).
			const int startState = animator.StartState.empty() ? 0 : animator.FindState(animator.StartState);
			if (startState < 0 && warnUnknownClip)
				BW_CORE_WARN("Animator on '{}': its start state '{}' isn't one of its states", entity.GetName(), animator.StartState);
			if (start)
				AnimatorSystem::EnterState(animator, *skin, std::max(startState, 0), 0.0f);
		}
		else
		{
			const AnimationMotion startMotion = FindStartMotion(animator, *skin);
			if (!startMotion && !animator.Clip.empty() && warnUnknownClip)
				BW_CORE_WARN("Animator on '{}': the mesh has no clip '{}', and the Animator no blend space of that name with clips", entity.GetName(), animator.Clip);
			if (startMotion && start)
				animator.RuntimePlayer.Play(startMotion, 0.0f, animator.Speed);
		}
		for (AnimationLayer& layer : animator.Layers)
		{
			if (layer.Clip.empty())
				continue;
			const AnimationMotion layerMotion = AnimatorSystem::FindMotion(animator, *skin, layer.Clip);
			if (!layerMotion && warnUnknownClip)
				BW_CORE_WARN("Animator on '{}': layer '{}' plays '{}', which is neither a clip of the mesh nor a blend space with clips", entity.GetName(), layer.Name, layer.Clip);
			if (layerMotion && start)
				layer.Play(layerMotion, 0.0f);
		}
	}

	void Scene::ApplyRootMotion(Entity entity, const AnimatorComponent& animator, const Mesh& mesh, float seconds)
	{
		const RootMotionDelta& delta = animator.RuntimePlayer.GetRootMotion();
		glm::vec3 moved = delta.Translation;
		if (!animator.RootMotionY)
			moved.y = 0.0f;
		// A dynamic body takes its velocity even from a still frame, so it stops when the clip does.
		const RigidBodyComponent* body = entity.TryGetComponent<RigidBodyComponent>();
		const bool moveByVelocity = body && body->Type == RigidBodyType::Dynamic && m_PhysicsWorld && m_PhysicsWorld->HasBody(entity);
		// A character controller walks by its velocity too, so walls and steps still stop it.
		CharacterControllerComponent* character = m_PhysicsWorld && m_PhysicsWorld->HasCharacter(entity)
			? entity.TryGetComponent<CharacterControllerComponent>() : nullptr;
		if (!moveByVelocity && !character && moved == glm::vec3(0.0f) && delta.Yaw == 0.0f)
			return;

		// The skeleton is in the model's own space; the skinned parts' transform (a model turned to face
		// forward) places it in the entity's.
		const glm::mat4 turn = AnimatorSystem::SkinnedPartTransform(mesh);
		const glm::mat4 world = GetWorldTransform(entity);
		const glm::mat4 model = world * turn;
		const glm::mat4 movedModel = model * glm::translate(glm::mat4(1.0f), moved) * glm::rotate(glm::mat4(1.0f), delta.Yaw, glm::vec3(0.0f, 1.0f, 0.0f));
		const glm::mat4 movedWorld = movedModel * glm::inverse(turn);

		if (character)
		{
			if (seconds <= 0.0f)
				return;
			const glm::vec3 step = glm::vec3(movedWorld[3]) - glm::vec3(world[3]);
			character->RuntimeVelocity.x = step.x / seconds;
			character->RuntimeVelocity.z = step.z / seconds;
			if (animator.RootMotionY)
				character->RuntimeVelocity.y = step.y / seconds;
			// The turn is placed: a character's rotation is the entity's own.
			glm::mat4 turned = movedWorld;
			turned[3] = world[3];
			SetWorldTransform(entity, turned);
			return;
		}

		// A dynamic body is moved by its velocity, so it still collides and falls; anything else is placed.
		if (moveByVelocity)
		{
			if (seconds <= 0.0f)
				return;
			const glm::vec3 step = glm::vec3(movedWorld[3]) - glm::vec3(world[3]);
			glm::vec3 velocity = m_PhysicsWorld->GetLinearVelocity(entity);
			velocity.x = step.x / seconds;
			velocity.z = step.z / seconds;
			if (animator.RootMotionY)
				velocity.y = step.y / seconds;
			m_PhysicsWorld->SetLinearVelocity(entity, velocity);
			// Only the turn about up is the clip's; a tumble the body is in keeps going.
			glm::vec3 spin = m_PhysicsWorld->GetAngularVelocity(entity);
			spin.y = delta.Yaw / seconds;
			m_PhysicsWorld->SetAngularVelocity(entity, spin);
			return;
		}
		SetWorldTransform(entity, movedWorld);
		TeleportSimulatedBody(entity);
	}

	bool Scene::ComposeAnimatorPose(Entity entity, AnimatorComponent& animator, const Mesh& mesh, const Skeleton& skeleton, std::vector<JointPose>& pose)
	{
		bool posed = AnimationLayers::ComposePose(skeleton, animator.RuntimePlayer, animator.Layers, pose);
		// IK poses a model that plays nothing, from its rest pose.
		const bool ik = AnimatorSystem::HasActiveIK(animator);
		if (!posed && ik)
		{
			pose = skeleton.GetRestPose();
			posed = true;
		}
		if (!posed)
			return false;
		AnimatorSystem::StripRootMotion(animator, skeleton, pose);
		if (ik)
			ApplyIK(entity, animator, mesh, skeleton, pose);
		return true;
	}

	void Scene::ApplyIK(Entity entity, AnimatorComponent& animator, const Mesh& mesh, const Skeleton& skeleton, std::vector<JointPose>& pose)
	{
		if (pose.size() != skeleton.GetJointCount())
			return;
		const glm::mat4 toWorld = GetWorldTransform(entity) * AnimatorSystem::SkinnedPartTransform(mesh);
		const glm::mat4 toModel = glm::inverse(toWorld);
		const auto modelPoint = [&](const glm::vec3& world) { return glm::vec3(toModel * glm::vec4(world, 1.0f)); };
		const auto worldPoint = [&](const glm::vec3& model) { return glm::vec3(toWorld * glm::vec4(model, 1.0f)); };
		const auto modelDirection = [&](const glm::vec3& world)
		{
			const glm::vec3 direction = glm::mat3(toModel) * world;
			const float length = glm::length(direction);
			return length > 1e-8f ? direction / length : glm::vec3(0.0f, 1.0f, 0.0f);
		};
		glm::vec3 up = glm::mat3(toWorld) * glm::vec3(0.0f, 1.0f, 0.0f);
		up = glm::length(up) > 1e-8f ? glm::normalize(up) : glm::vec3(0.0f, 1.0f, 0.0f);
		const glm::vec3 base = glm::vec3(toWorld[3]);

		// Foot placement: the ground under each foot as the clip places it, found from the foot's own
		// height above the entity's base, so a foot that lifts in the clip still lifts.
		struct Foothold
		{
			glm::vec3 Target { 0.0f };		// Model space
			glm::vec3 Normal { 0.0f, 1.0f, 0.0f };
		};
		std::vector<std::optional<Foothold>> footholds(animator.IK.size());
		std::vector<glm::mat4> model;
		skeleton.ComputeModelMatrices(pose, model);
		float hipsDrop = 0.0f;
		for (size_t i = 0; i < animator.IK.size(); i++)
		{
			IKChain& chain = animator.IK[i];
			chain.RuntimeGrounded = false;
			if (!chain.Active || chain.Weight <= 0.0f || chain.Type != IKType::TwoBone || !chain.Ground || !m_IsRunning || !m_PhysicsWorld)
				continue;
			const int32_t joint = skeleton.FindJoint(chain.Bone);
			if (joint < 0)
				continue;
			const glm::vec3 foot = worldPoint(glm::vec3(model[static_cast<size_t>(joint)][3]));
			const float height = glm::dot(foot - base, up);
			float range = chain.GroundRange;
			if (chain.AutoGroundRange)
			{
				// The leg's length in the world (the entity's scale included), from the joints as posed.
				const std::vector<Joint>& joints = skeleton.GetJoints();
				const int32_t knee = joints[static_cast<size_t>(joint)].Parent;
				const int32_t hip = knee >= 0 ? joints[static_cast<size_t>(knee)].Parent : -1;
				if (hip < 0)
					continue;
				const auto place = [&](int32_t j) { return worldPoint(glm::vec3(model[static_cast<size_t>(j)][3])); };
				range = IKChain::AutoGroundRangeShare * (glm::distance(foot, place(knee)) + glm::distance(place(knee), place(hip)));
			}
			range = std::clamp(range, 0.0f, IKChain::MaxGroundRange);
			const glm::vec3 sole = foot - up * height;
			RaycastHit hit;
			if (range <= 0.0f || !m_PhysicsWorld->Raycast(sole + up * range, -up, 2.0f * range, hit, entity.GetUUID()))
				continue;
			chain.RuntimeGrounded = true;
			const glm::vec3 target = hit.Point + up * height;
			// A ray that starts inside the ground (ground higher than the range) hits where it starts, and
			// the normal there is the nearest face's, often a side: the foot stays level instead.
			const glm::vec3 normal = hit.Distance <= 1e-4f ? up : hit.Normal;
			footholds[i] = Foothold { modelPoint(target), modelDirection(normal) };
			hipsDrop = std::max(hipsDrop, std::min(glm::dot(foot - target, up), range));
		}

		// The hips come down as far as the lowest foot needs, so it can reach.
		if (animator.IKLowerHips && hipsDrop > 0.0f)
		{
			const std::vector<Joint>& joints = skeleton.GetJoints();
			for (size_t joint = 0; joint < joints.size(); joint++)
			{
				if (joints[joint].Parent >= 0)
					continue;
				const glm::mat3 parent(joints[joint].ParentTransform);
				if (std::abs(glm::determinant(parent)) > 1e-12f)
					pose[joint].Translation += glm::inverse(parent) * (glm::mat3(toModel) * (-up * hipsDrop));
				break;
			}
		}

		// Each chain on the pose the ones before it left.
		const glm::vec3 upModel = modelDirection(up);
		// The entity's forward in the skeleton's space: +Z for a model that was turned at import.
		const glm::vec3 frontModel = modelDirection(glm::mat3(GetWorldTransform(entity)) * glm::vec3(0.0f, 0.0f, -1.0f));
		for (size_t i = 0; i < animator.IK.size(); i++)
		{
			const IKChain& chain = animator.IK[i];
			if (!chain.Active || chain.Weight <= 0.0f)
				continue;
			const int32_t joint = skeleton.FindJoint(chain.Bone);
			if (joint < 0)
				continue;
			const float weight = std::clamp(chain.Weight, 0.0f, 1.0f);
			glm::vec3 target;
			if (chain.Type == IKType::TwoBone && chain.Ground)
			{
				if (!footholds[i])
					continue;
				target = footholds[i]->Target;
			}
			else if (Entity aim = chain.Target ? TryGetEntityByUUID(chain.Target) : Entity())
				target = modelPoint(glm::vec3(GetWorldTransform(aim)[3]));
			else
				target = modelPoint(chain.TargetPosition);

			if (chain.Type == IKType::TwoBone)
			{
				std::optional<glm::vec3> pole;
				if (Entity poleEntity = chain.Pole ? TryGetEntityByUUID(chain.Pole) : Entity())
					pole = modelPoint(glm::vec3(GetWorldTransform(poleEntity)[3]));
				InverseKinematics::SolveTwoBone(skeleton, pose, static_cast<uint32_t>(joint), target, pole ? &*pole : nullptr, weight, chain.Bend, frontModel);
				if (chain.Ground && chain.AlignToGround)
					InverseKinematics::TiltJoint(skeleton, pose, static_cast<uint32_t>(joint), upModel, footholds[i]->Normal, weight);
			}
			else
			{
				InverseKinematics::SolveLookAt(skeleton, pose, static_cast<uint32_t>(joint), IKAxisVector(chain.Forward), target,
					glm::radians(std::clamp(chain.MaxAngle, 0.0f, 180.0f)), weight);
			}
		}
	}

	void Scene::UpdateAnimators(float seconds)
	{
		// The clips' events played past and the clips that reached their end, told to scripts in that
		// order once every Animator has moved (a handler may add or remove Animators). Each is
		// (entity, event name, clip).
		struct Told
		{
			UUID Entity;
			std::string Event;
			std::string Clip;
		};
		std::vector<Told> told;
		// The state machines' moves: (entity, state entered, state left), told before the clips' events.
		std::vector<Told> stateChanges;
		std::vector<const AnimationEvent*> events;
		// The animators to pose once every one has moved: posing (the heavy part) runs on the job system.
		struct ToPose
		{
			entt::entity Handle;
			AnimatorComponent* Animator;
			const Mesh* PosedMesh;
			const MeshSkin* Skin;
		};
		std::vector<ToPose> toPose;
		auto animators = m_Registry.view<AnimatorComponent, MeshRendererComponent>(entt::exclude<InactiveComponent>);
		for (entt::entity handle : animators)
		{
			AnimatorComponent& animator = animators.get<AnimatorComponent>(handle);
			const Ref<Mesh>& mesh = animators.get<MeshRendererComponent>(handle).RuntimeMesh;
			const MeshSkin* skin = mesh ? mesh->GetSkin() : nullptr;
			const bool active = m_IsRunning || animator.RuntimePreview;
			if (!active || !skin)
			{
				if (animator.RuntimeMesh || !animator.RuntimeSkinMatrices.empty())
				{
					animator.RuntimePlayer.Reset();
					for (AnimationLayer& layer : animator.Layers)
						layer.Reset();
					animator.RuntimeMesh = nullptr;
					animator.RuntimeSkinMatrices.clear();
				}
				continue;
			}

			// A new mesh (or the game's start) begins with the Animator's clip; the editor's preview
			// always plays it, and follows a change of clip.
			const bool newMesh = animator.RuntimeMesh != mesh;
			const bool clipChanged = !m_IsRunning && (PreviewOutOfDate(animator, *skin) || LayerClipsChanged(animator, *skin));
			if (newMesh || clipChanged)
				StartAnimator(Entity(handle, this), animator, mesh, newMesh);
			// In the editor, the parameters hold their Inspector values; in the game, scripts set them.
			if (!m_IsRunning)
				AnimatorSystem::ResetParameters(animator, true);

			// The state machine moves first, so the state it enters plays from this frame.
			const int left = AnimatorSystem::StepStateMachine(animator, *skin);
			if (left != -2 && m_IsRunning)
				stateChanges.push_back({ m_Registry.get<IDComponent>(handle).ID, animator.States[static_cast<size_t>(animator.RuntimeState)].Name,
					left >= 0 ? animator.States[static_cast<size_t>(left)].Name : std::string() });
			AnimatorSystem::UpdateBlendInputs(animator);

			// Root motion is measured on the Animator's own clip.
			const RootMotionJoint root = AnimatorSystem::FindRootMotionJoint(animator, *skin->Rig);
			animator.RuntimePlayer.SetRootMotionJoint(root);

			// The Animator's own clip, then each layer's. The editor's preview plays without scripts, so it
			// collects nothing.
			const auto advance = [&](AnimationPlayer& player, float speed, bool loop)
			{
				events.clear();
				const bool finished = player.Update(seconds, speed, loop, m_IsRunning ? &events : nullptr);
				if (m_IsRunning && (finished || !events.empty()))
				{
					const UUID id = m_Registry.get<IDComponent>(handle).ID;
					// An event names the clip it belongs to; 'animation finished', the clip or blend space. One named
					// like the engine's own events (a file edited by hand) isn't sent.
					for (const AnimationEvent* event : events)
					{
						if (!Scripting::IsEngineEventName(event->Name))
							told.push_back({ id, event->Name, player.GetEventClip()->GetName() });
					}
					if (finished)
						told.push_back({ id, "animation finished", player.GetMotionName() });
				}
			};
			advance(animator.RuntimePlayer, AnimatorSystem::GetPlaySpeed(animator), AnimatorSystem::GetPlayLoop(animator));
			for (AnimationLayer& layer : animator.Layers)
			{
				if (layer.RuntimePlayer.HasMotion())
					advance(layer.RuntimePlayer, layer.Speed, layer.Loop);
				layer.UpdateFade(seconds);
			}

			if (root.Joint >= 0 && m_IsRunning)
				ApplyRootMotion(Entity(handle, this), animator, *mesh, seconds);
			toPose.push_back({ handle, &animator, mesh.get(), skin });
		}

		// Each animator's pose touches only its own component, so they're posed side by side. IK casts
		// physics rays and reads other entities' places: those animators pose on this thread, after.
		const auto pose = [this](const ToPose& item)
		{
			AnimatorComponent& animator = *item.Animator;
			if (ComposeAnimatorPose(Entity(item.Handle, this), animator, *item.PosedMesh, *item.Skin->Rig, animator.RuntimePose))
			{
				item.Skin->Rig->ComputeModelMatrices(animator.RuntimePose, animator.RuntimeModelMatrices);
				item.Skin->Rig->ComputeSkinMatrices(animator.RuntimeModelMatrices, animator.RuntimeSkinMatrices);
			}
			else
			{
				// Nothing animates it: the rest pose is drawn, and nothing left over (a ragdoll's last pose) is.
				animator.RuntimeSkinMatrices.clear();
				animator.RuntimeModelMatrices.clear();
			}
		};
		std::vector<const ToPose*> withIK;
		std::vector<const ToPose*> withoutIK;
		for (const ToPose& item : toPose)
			(AnimatorSystem::HasActiveIK(*item.Animator) ? withIK : withoutIK).push_back(&item);
		JobSystem::ParallelFor(withoutIK.size(), 4, [&](size_t begin, size_t end)
		{
			for (size_t i = begin; i < end; i++)
				pose(*withoutIK[i]);
		});
		for (const ToPose* item : withIK)
			pose(*item);

		for (const Told& change : stateChanges)
		{
			Scripting::ScriptEntity entity;
			entity.SceneID = m_SceneID;
			entity.ID = change.Entity;
			Scripting::EmitScriptEvent("animation state changed", { entity, change.Event, change.Clip });
		}
		for (const Told& item : told)
		{
			Scripting::ScriptEntity entity;
			entity.SceneID = m_SceneID;
			entity.ID = item.Entity;
			Scripting::EmitScriptEvent(item.Event, { entity, item.Clip });
		}
	}

	void Scene::UpdateRagdolls(float seconds)
	{
		if (!m_PhysicsWorld)
			return;
		// Ragdolls whose entity was turned off, or lost its Ragdoll, leave the physics world.
		for (UUID owner : m_PhysicsWorld->GetRagdollOwners())
		{
			Entity entity = TryGetEntityByUUID(owner);
			if (entity && (!entity.HasComponent<RagdollComponent>() || !IsActiveInHierarchy(entity)))
			{
				m_PhysicsWorld->DestroyRagdoll(entity);
				if (RagdollComponent* ragdoll = entity.TryGetComponent<RagdollComponent>())
					ragdoll->RuntimeRagdoll = false;
			}
		}

		auto view = m_Registry.view<RagdollComponent, AnimatorComponent, MeshRendererComponent>(entt::exclude<InactiveComponent>);
		for (entt::entity handle : view)
		{
			Entity entity(handle, this);
			RagdollComponent& ragdoll = view.get<RagdollComponent>(handle);
			AnimatorComponent& animator = view.get<AnimatorComponent>(handle);
			const Ref<Mesh>& mesh = view.get<MeshRendererComponent>(handle).RuntimeMesh;
			const MeshSkin* skin = mesh ? mesh->GetSkin() : nullptr;
			if (!skin)
				continue;
			const Skeleton& skeleton = *skin->Rig;
			const std::vector<Joint>& joints = skeleton.GetJoints();
			// The skeleton is in the model's own space; the skinned parts' transform turns it to the entity.
			const glm::mat4 world = GetWorldTransform(entity) * AnimatorSystem::SkinnedPartTransform(*mesh);
			const glm::mat4 toModel = glm::inverse(world);
			// The pose the animation shows: the rest pose when nothing animates the model.
			std::vector<glm::mat4> animated = animator.RuntimeModelMatrices;
			if (animated.size() != joints.size())
				skeleton.ComputeModelMatrices(skeleton.GetRestPose(), animated);
			const std::vector<int32_t> partJoints = Ragdoll::FindJoints(skeleton, ragdoll.Bones);
			std::vector<int> partOf(joints.size(), -1);
			for (size_t part = 0; part < partJoints.size(); part++)
			{
				if (partJoints[part] >= 0 && partOf[static_cast<size_t>(partJoints[part])] < 0)
					partOf[static_cast<size_t>(partJoints[part])] = static_cast<int>(part);
			}
			// The pose with the parts' bones where 'bones' (world) has them, the others following their parent as
			// animated.
			const auto poseFrom = [&](const std::vector<glm::mat4>& bones)
			{
				std::vector<glm::mat4> model = animated;
				for (size_t j = 0; j < joints.size(); j++)
				{
					if (partOf[j] >= 0)
						model[j] = toModel * bones[static_cast<size_t>(partOf[j])];
					else if (joints[j].Parent >= 0)
					{
						const size_t parent = static_cast<size_t>(joints[j].Parent);
						model[j] = model[parent] * (glm::inverse(animated[parent]) * animated[j]);
					}
				}
				return model;
			};
			const auto partBones = [&](std::vector<glm::mat4>& out)
			{
				std::vector<RagdollPose> poses;
				if (!m_PhysicsWorld->GetRagdollPoses(entity, poses) || poses.size() != ragdoll.RuntimePartOffsets.size())
					return false;
				out.resize(poses.size());
				for (size_t part = 0; part < poses.size(); part++)
					out[part] = glm::translate(glm::mat4(1.0f), poses[part].Position) * glm::mat4_cast(poses[part].Rotation) * ragdoll.RuntimePartOffsets[part];
				return true;
			};

			// A copy of an entity made while it was a ragdoll (duplicated by a script) has no bodies of its own yet.
			if (ragdoll.RuntimeRagdoll && !m_PhysicsWorld->HasRagdoll(entity))
				ragdoll.RuntimeRagdoll = false;
			if (ragdoll.Active && m_IsRunning && !ragdoll.RuntimeRagdoll)
			{
				ragdoll.RuntimeRagdoll = MakeRagdoll(entity, ragdoll, skeleton, animated, world);
				ragdoll.RuntimeBlend = 0.0f;
			}
			else if (!ragdoll.Active && ragdoll.RuntimeRagdoll)
			{
				std::vector<glm::mat4> bones;
				ragdoll.RuntimeBlendFrom = partBones(bones) ? poseFrom(bones) : animated;
				m_PhysicsWorld->DestroyRagdoll(entity);
				ragdoll.RuntimeRagdoll = false;
				ragdoll.RuntimeBlend = std::max(ragdoll.BlendTime, 0.0f);
			}
			// Pushes a script gave as it turned the ragdoll on, now that its bodies are there.
			if (ragdoll.RuntimeRagdoll)
			{
				for (const auto& [part, impulse] : ragdoll.RuntimeImpulses)
					m_PhysicsWorld->AddRagdollImpulse(entity, part, impulse);
			}
			if (!ragdoll.Active || ragdoll.RuntimeRagdoll)
				ragdoll.RuntimeImpulses.clear();

			std::vector<glm::mat4> shown;
			if (ragdoll.RuntimeRagdoll)
			{
				std::vector<glm::mat4> bones;
				if (partBones(bones))
					shown = poseFrom(bones);
			}
			else if (ragdoll.RuntimeBlend > 0.0f && ragdoll.RuntimeBlendFrom.size() == animated.size())
			{
				// From where the ragdoll left it to the animation, each joint's place and turn in the model.
				const float t = ragdoll.BlendTime > 0.0f ? std::clamp(1.0f - ragdoll.RuntimeBlend / ragdoll.BlendTime, 0.0f, 1.0f) : 1.0f;
				shown.resize(animated.size());
				for (size_t j = 0; j < animated.size(); j++)
				{
					glm::vec3 fromPlace(0.0f), toPlace(0.0f), fromScale(1.0f), toScale(1.0f);
					glm::quat fromTurn(1.0f, 0.0f, 0.0f, 0.0f), toTurn(1.0f, 0.0f, 0.0f, 0.0f);
					Math::DecomposeTransform(ragdoll.RuntimeBlendFrom[j], fromPlace, fromTurn, fromScale);
					Math::DecomposeTransform(animated[j], toPlace, toTurn, toScale);
					shown[j] = Math::ComposeTransform(glm::mix(fromPlace, toPlace, t), glm::slerp(fromTurn, toTurn, t), glm::mix(fromScale, toScale, t));
				}
				ragdoll.RuntimeBlend -= seconds;
				if (ragdoll.RuntimeBlend <= 0.0f)
					ragdoll.RuntimeBlendFrom.clear();
			}
			if (!shown.empty())
			{
				animator.RuntimeModelMatrices = shown;
				skeleton.ComputeSkinMatrices(animator.RuntimeModelMatrices, animator.RuntimeSkinMatrices);
			}
			// What was shown, and where, so a ragdoll turned on next frame starts moving as the model was.
			ragdoll.RuntimeLastModel = shown.empty() ? animated : shown;
			ragdoll.RuntimeLastWorld = world;
			ragdoll.RuntimeLastSeconds = seconds;
		}
	}

	bool Scene::MakeRagdoll(Entity entity, RagdollComponent& ragdoll, const Skeleton& skeleton, const std::vector<glm::mat4>& model, const glm::mat4& world)
	{
		if (ragdoll.Bones.empty() || ragdoll.Bones.size() > RagdollBone::MaxBones)
		{
			BW_CORE_WARN("Ragdoll: '{}' has {} parts; it needs 1 to {} (Create from Skeleton makes them)", entity.GetName(), ragdoll.Bones.size(), RagdollBone::MaxBones);
			ragdoll.Active = false;
			return false;
		}
		const std::vector<int32_t> partJoints = Ragdoll::FindJoints(skeleton, ragdoll.Bones);
		for (size_t part = 0; part < partJoints.size(); part++)
		{
			if (partJoints[part] < 0)
			{
				BW_CORE_WARN("Ragdoll: '{}' has no bone '{}'", entity.GetName(), ragdoll.Bones[part].Bone);
				ragdoll.Active = false;
				return false;
			}
		}
		const std::vector<int> parents = Ragdoll::FindParentParts(skeleton, partJoints);
		std::vector<glm::mat4> rest;
		skeleton.ComputeModelMatrices(skeleton.GetRestPose(), rest);
		// The entity's forward in the world: where a model faces, whichever way it was made.
		glm::vec3 front = glm::mat3(GetWorldTransform(entity)) * glm::vec3(0.0f, 0.0f, -1.0f);
		front = glm::length(front) > 1e-6f ? glm::normalize(front) : glm::vec3(0.0f, 0.0f, -1.0f);
		float shares = 0.0f;
		for (const RagdollBone& bone : ragdoll.Bones)
			shares += std::max(bone.MassShare, 0.0f);
		const bool moving = ragdoll.RuntimeLastSeconds > 0.0f && ragdoll.RuntimeLastModel.size() == model.size();

		const auto square = [](const glm::vec3& v, const glm::vec3& axis)
		{
			glm::vec3 out = v - glm::dot(v, axis) * axis;
			if (glm::length(out) < 1e-5f)
			{
				const glm::vec3 other = std::abs(axis.x) < 0.9f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
				out = glm::cross(axis, other);
			}
			return glm::normalize(out);
		};
		std::vector<RagdollShape> shapes;
		for (const RagdollBone& bone : ragdoll.Bones)
			shapes.push_back(Ragdoll::ComputeShape(skeleton, model, world, bone));

		std::vector<RagdollPart> parts(ragdoll.Bones.size());
		ragdoll.RuntimePartOffsets.resize(parts.size());
		for (size_t i = 0; i < parts.size(); i++)
		{
			const RagdollBone& bone = ragdoll.Bones[i];
			const RagdollShape& shape = shapes[i];
			RagdollPart& part = parts[i];
			part.Center = shape.Center;
			part.Rotation = shape.Rotation;
			part.Radius = shape.Radius;
			part.HalfHeight = shape.HalfHeight;
			part.Mass = std::max(ragdoll.Mass, 0.1f) * (shares > 0.0f ? std::max(bone.MassShare, 0.0f) / shares : 1.0f / static_cast<float>(parts.size()));
			part.Parent = parents[i];
			part.Joint = bone.Joint;
			part.Anchor = shape.Start;
			part.SwingLimit = bone.SwingLimit;
			part.TwistLimit = bone.TwistLimit;
			part.MinAngle = bone.MinAngle;
			part.MaxAngle = bone.MaxAngle;
			const size_t joint = static_cast<size_t>(partJoints[i]);
			const glm::mat4 body = glm::translate(glm::mat4(1.0f), shape.Center) * glm::mat4_cast(shape.Rotation);
			ragdoll.RuntimePartOffsets[i] = glm::inverse(body) * (world * model[joint]);

			if (part.Parent >= 0)
			{
				const size_t parentPart = static_cast<size_t>(part.Parent);
				const size_t parentJoint = static_cast<size_t>(partJoints[parentPart]);
				if (bone.Joint == RagdollJoint::Ball)
				{
					// Neutral is how the part sits on its parent in the rest pose.
					const RagdollShape restShape = Ragdoll::ComputeShape(skeleton, rest, glm::mat4(1.0f), bone);
					const glm::mat3 restToParent = glm::mat3(glm::inverse(rest[parentJoint]));
					const glm::mat3 parentNow = glm::mat3(world * model[parentJoint]);
					part.RestTwistAxis = glm::normalize(parentNow * (restToParent * restShape.Direction));
					part.RestPlaneAxis = square(parentNow * (restToParent * (restShape.Rotation * glm::vec3(1.0f, 0.0f, 0.0f))), part.RestTwistAxis);
					part.TwistAxis = shape.Direction;
					part.PlaneAxis = square(shape.Rotation * glm::vec3(1.0f, 0.0f, 0.0f), part.TwistAxis);
				}
				else
				{
					// A hinge bends the far end backward (a knee) or forward (an elbow), about the axis square to
					// the parent part and the front; its angle is how far it's bent from straight.
					const glm::vec3 above = shapes[parentPart].Direction;
					const glm::vec3 below = shape.Direction;
					const auto axisFor = [&](const glm::vec3& along)
					{
						return bone.Joint == RagdollJoint::HingeBack ? glm::cross(front, along) : glm::cross(along, front);
					};
					glm::vec3 axis = axisFor(above);
					if (glm::length(axis) < 0.2f)
						axis = axisFor(below);
					axis = glm::length(axis) > 1e-5f ? glm::normalize(axis) : square(glm::vec3(1.0f, 0.0f, 0.0f), above);
					part.HingeAxis = axis;
					part.ParentNormal = square(above, axis);
					part.Normal = square(below, axis);
				}
			}

			// Moving as the model was: how its center and turn changed since the last frame shown.
			if (moving)
			{
				const RagdollShape before = Ragdoll::ComputeShape(skeleton, ragdoll.RuntimeLastModel, ragdoll.RuntimeLastWorld, bone);
				part.Velocity = (shape.Center - before.Center) / ragdoll.RuntimeLastSeconds;
				const glm::quat turn = shape.Rotation * glm::inverse(before.Rotation);
				const float angle = 2.0f * std::acos(std::clamp(std::abs(turn.w), 0.0f, 1.0f));
				if (angle > 1e-5f)
				{
					const glm::vec3 axis = glm::normalize(glm::vec3(turn.x, turn.y, turn.z) * (turn.w < 0.0f ? -1.0f : 1.0f));
					part.AngularVelocity = axis * (angle / ragdoll.RuntimeLastSeconds);
				}
			}
		}

		RagdollMaterial material;
		material.Friction = ragdoll.Friction;
		material.LinearDamping = ragdoll.LinearDamping;
		material.AngularDamping = ragdoll.AngularDamping;
		material.CollideWithOwnBody = ragdoll.BodiesCollide;
		if (!m_PhysicsWorld->CreateRagdoll(entity, parts, material))
		{
			ragdoll.Active = false;
			return false;
		}
		return true;
	}

	void Scene::UpdateTimelines(float seconds)
	{
		// The events keys passed and the timelines that reached their end, sent to scripts once every
		// timeline has moved (a handler may add or remove timelines). Each is (entity, event, timeline).
		std::vector<std::tuple<UUID, std::string, std::string>> told;
		std::vector<size_t> passed;
		struct Span
		{
			float From = 0.0f, To = 0.0f;
			bool FromIncluded = false;
		};
		std::vector<Span> spans;
		auto timelines = m_Registry.view<TimelineComponent>(entt::exclude<InactiveComponent>);
		for (entt::entity handle : timelines)
		{
			Entity entity(handle, this);
			TimelineComponent& player = timelines.get<TimelineComponent>(handle);
			TimelineSystem::Refresh(player);
			if (!player.RuntimeTimeline || !m_IsRunning)
				continue;
			const Timeline& timeline = *player.RuntimeTimeline;
			if (!player.RuntimeStarted)
			{
				player.RuntimeStarted = true;
				if (player.PlayOnStart)
					TimelineSystem::Play(player);
			}
			if (!player.RuntimePlaying && !player.RuntimeApplyOnce)
				continue;

			// The stretches of the timeline this step passes: up to the end, and on from the start when it loops.
			spans.clear();
			bool finished = false;
			const float length = timeline.GetLength();
			if (player.RuntimePlaying)
			{
				const float from = player.RuntimeTime;
				const float to = from + std::max(seconds, 0.0f) * std::clamp(player.Speed, 0.0f, TimelineComponent::MaxSpeed);
				if (to < length)
				{
					spans.push_back({ from, to, player.RuntimeFromKeyTime });
					player.RuntimeTime = to;
				}
				else if (!timeline.IsLooping())
				{
					spans.push_back({ from, length, player.RuntimeFromKeyTime });
					player.RuntimeTime = length;
					player.RuntimePlaying = false;
					finished = true;
				}
				else
				{
					spans.push_back({ from, length, player.RuntimeFromKeyTime });
					float rest = to - length;
					// A step longer than the whole timeline (a hitch, a short loop) passes it whole at most twice more.
					for (int lap = 0; lap < 2 && rest >= length; lap++)
					{
						spans.push_back({ 0.0f, length, true });
						rest -= length;
					}
					rest = std::fmod(rest, length);
					spans.push_back({ 0.0f, rest, true });
					player.RuntimeTime = rest;
				}
				player.RuntimeFromKeyTime = false;
			}
			player.RuntimeApplyOnce = false;

			const std::vector<TimelineTrack>& tracks = timeline.GetTracks();
			const auto warnOnce = [&](size_t track, const std::string& message)
			{
				if (track < player.RuntimeWarned.size() && !player.RuntimeWarned[track])
				{
					player.RuntimeWarned[track] = 1;
					BW_CORE_WARN("Timeline '{}' on '{}', track {}: {}", player.TimelinePath, entity.GetName(), track + 1, message);
				}
			};
			for (size_t index = 0; index < tracks.size(); index++)
			{
				const TimelineTrack& track = tracks[index];
				if (track.Muted)
					continue;
				Entity target = TimelineSystem::FindTarget(entity, track.Target);
				if (!target)
				{
					warnOnce(index, "no entity '" + track.Target + "' under it");
					continue;
				}
				switch (track.Type)
				{
					case TimelineTrackType::Property:
					{
						const TweenProperty* property = index < player.RuntimeProperties.size() ? player.RuntimeProperties[index] : nullptr;
						if (!property)
						{
							warnOnce(index, "no property '" + track.Property + "' to animate");
							break;
						}
						if (track.Keys.empty())
							break;
						try
						{
							property->Set(target, Timeline::Sample(track, player.RuntimeTime));
						}
						catch (const std::exception& error)
						{
							warnOnce(index, "'" + target.GetName() + "' can't take '" + track.Property + "': " + error.what());
						}
						break;
					}
					case TimelineTrackType::Event:
						for (const Span& span : spans)
						{
							passed.clear();
							Timeline::KeysPassed(track, span.From, span.To, span.FromIncluded, passed);
							for (size_t key : passed)
							{
								const std::string& name = track.Keys[key].Text;
								if (name.empty() || Scripting::IsEngineEventName(name))
									warnOnce(index, "an event can't be named '" + name + "' (empty, or one of the engine's own events)");
								else
									told.emplace_back(entity.GetUUID(), name, player.TimelinePath);
							}
						}
						break;
					case TimelineTrackType::Clip:
					{
						AnimatorComponent* animator = target.TryGetComponent<AnimatorComponent>();
						const MeshRendererComponent* renderer = target.TryGetComponent<MeshRendererComponent>();
						const MeshSkin* skin = renderer && renderer->RuntimeMesh ? renderer->RuntimeMesh->GetSkin() : nullptr;
						for (const Span& span : spans)
						{
							passed.clear();
							Timeline::KeysPassed(track, span.From, span.To, span.FromIncluded, passed);
							for (size_t key : passed)
							{
								if (!animator || !skin)
									warnOnce(index, "'" + target.GetName() + "' needs an Animator and a rigged model to play clips");
								else if (!AnimatorSystem::PlayNamed(*animator, *skin, track.Keys[key].Text, track.Keys[key].Fade))
									warnOnce(index, "'" + target.GetName() + "' has no clip, blend space or state '" + track.Keys[key].Text + "'");
							}
						}
						break;
					}
				}
			}
			if (finished)
				told.emplace_back(entity.GetUUID(), "timeline finished", player.TimelinePath);
		}

		for (const auto& [uuid, name, path] : told)
		{
			Scripting::ScriptEntity source;
			source.SceneID = m_SceneID;
			source.ID = uuid;
			Scripting::EmitScriptEvent(name, { source, path });
		}
	}

	void Scene::UpdateSpriteAnimators(float seconds)
	{
		// The frames' events and the clips that reached their end, told to scripts in that order once
		// every animator has moved (a handler may add or remove animators). Each is (entity, event, clip).
		std::vector<std::tuple<UUID, std::string, std::string>> told;
		std::vector<int> shown;
		auto animators = m_Registry.view<SpriteAnimatorComponent>(entt::exclude<InactiveComponent>);
		for (entt::entity handle : animators)
		{
			SpriteAnimatorComponent& animator = animators.get<SpriteAnimatorComponent>(handle);
			// The set follows its path, and an edit saved in the editor (the cache then holds the new set).
			if (animator.LoadedFramesPath != animator.FramesPath)
			{
				animator.RuntimeFrames = animator.FramesPath.empty() ? nullptr : AssetManager::GetSpriteFrames(animator.FramesPath);
				animator.LoadedFramesPath = animator.FramesPath;
				animator.RuntimeStarted = false;
			}
			else if (Ref<SpriteFrames> loaded = AssetManager::FindLoadedSpriteFrames(animator.FramesPath); loaded && loaded != animator.RuntimeFrames)
				animator.RuntimeFrames = loaded;
			if (!animator.RuntimeFrames)
			{
				animator.RuntimeClip = -1;
				animator.RuntimeStarted = false;
				continue;
			}
			const SpriteFrames& frames = *animator.RuntimeFrames;
			const std::vector<SpriteClip>& clips = frames.GetClips();
			const auto startClip = [&]() { return animator.Clip.empty() ? (clips.empty() ? -1 : 0) : frames.FindClip(animator.Clip); };

			const bool active = m_IsRunning || animator.RuntimePreview;
			if (!active)
			{
				// The editor shows the start frame, still.
				animator.RuntimeClip = startClip();
				animator.RuntimeClipName = animator.RuntimeClip >= 0 ? clips[animator.RuntimeClip].Name : std::string();
				animator.RuntimeState = SpriteAnimation::PlayState();
				if (animator.RuntimeClip >= 0)
					animator.RuntimeState.Frame = std::clamp(animator.StartFrame, 0, std::max(static_cast<int>(clips[animator.RuntimeClip].Frames.size()) - 1, 0));
				animator.RuntimeFramesVersion = frames.GetVersion();
				animator.RuntimeStarted = false;
				continue;
			}

			if (!animator.RuntimeStarted)
			{
				animator.RuntimeClip = startClip();
				animator.RuntimeClipName = animator.RuntimeClip >= 0 ? clips[animator.RuntimeClip].Name : std::string();
				animator.RuntimeState = SpriteAnimation::PlayState();
				if (animator.RuntimeClip >= 0)
				{
					SpriteAnimation::Start(clips[animator.RuntimeClip], animator.RuntimeState, std::max(animator.StartFrame, 0), animator.Speed);
					if (m_IsRunning && !animator.PlayOnStart)
						animator.RuntimeState.Playing = false;
				}
				animator.RuntimeFramesVersion = frames.GetVersion();
				animator.RuntimeStarted = true;
			}
			else if (animator.RuntimeFramesVersion != frames.GetVersion())
			{
				// The set was edited: the clip is found again by name (its frame is kept inside it).
				animator.RuntimeClip = animator.RuntimeClipName.empty() ? -1 : frames.FindClip(animator.RuntimeClipName);
				animator.RuntimeFramesVersion = frames.GetVersion();
			}
			if (animator.RuntimeClip < 0)
				continue;

			const SpriteClip& clip = clips[animator.RuntimeClip];
			shown.clear();
			const bool finished = SpriteAnimation::Advance(clip, animator.RuntimeState, seconds, animator.Speed, m_IsRunning ? &shown : nullptr);
			if (m_IsRunning)
			{
				const UUID id = m_Registry.get<IDComponent>(handle).ID;
				for (const int frame : shown)
				{
					if (!clip.Frames[static_cast<size_t>(frame)].Event.empty() && !Scripting::IsEngineEventName(clip.Frames[static_cast<size_t>(frame)].Event))
						told.emplace_back(id, clip.Frames[static_cast<size_t>(frame)].Event, clip.Name);
				}
				if (finished)
					told.emplace_back(id, "animation finished", clip.Name);
			}
			else if (finished)
				SpriteAnimation::Start(clip, animator.RuntimeState, animator.Speed < 0.0f ? -1 : 0, animator.Speed);	// The preview goes round
		}

		for (const auto& [id, event, clip] : told)
		{
			Scripting::ScriptEntity entity;
			entity.SceneID = m_SceneID;
			entity.ID = id;
			Scripting::EmitScriptEvent(event, { entity, clip });
		}
	}

	TerrainData* Scene::GetTerrainData(Entity entity)
	{
		TerrainComponent* terrain = entity ? entity.TryGetComponent<TerrainComponent>() : nullptr;
		if (!terrain)
			return nullptr;
		if (!terrain->RuntimeData || terrain->LoadedTerrainPath != terrain->TerrainPath)
		{
			terrain->RuntimeData = terrain->TerrainPath.empty() ? nullptr : AssetManager::GetTerrain(terrain->TerrainPath);
			terrain->RuntimeDataOwner = nullptr;
			if (!terrain->RuntimeData)
			{
				// No file (or one that can't be read, already logged): a flat terrain of this scene's own.
				terrain->RuntimeData = CreateRef<TerrainData>();
				terrain->RuntimeDataOwner = this;
			}
			terrain->LoadedTerrainPath = terrain->TerrainPath;
		}
		return terrain->RuntimeData.get();
	}

	TerrainData* Scene::GetEditableTerrainData(Entity entity)
	{
		TerrainData* data = GetTerrainData(entity);
		if (!data)
			return nullptr;
		TerrainComponent& terrain = entity.GetComponent<TerrainComponent>();
		if (m_IsRunning && terrain.RuntimeDataOwner != this)
		{
			terrain.RuntimeData = data->Clone();
			terrain.RuntimeDataOwner = this;
			// The renderer's chunks belong to the shared data (and maybe the edited scene); start afresh.
			terrain.RuntimeRender = nullptr;
		}
		return terrain.RuntimeData.get();
	}

	VoxelData* Scene::GetVoxelData(Entity entity)
	{
		VoxelTerrainComponent* terrain = entity ? entity.TryGetComponent<VoxelTerrainComponent>() : nullptr;
		if (!terrain)
			return nullptr;
		// A grid of the scene's own follows the component's Size; one from a file keeps the file's.
		const bool ownGrid = terrain->VoxelPath.empty();
		if (!terrain->RuntimeData || terrain->LoadedVoxelPath != terrain->VoxelPath
			|| (ownGrid && terrain->RuntimeDataOwner == this && terrain->LoadedSize != terrain->Size && !m_IsRunning))
		{
			terrain->RuntimeData = ownGrid ? nullptr : AssetManager::GetVoxels(terrain->VoxelPath);
			terrain->RuntimeDataOwner = nullptr;
			if (!terrain->RuntimeData)
			{
				Ref<VoxelData> floor = CreateRef<VoxelData>(terrain->Size);
				const glm::ivec3 size = floor->GetSize();
				floor->SetBox(glm::vec3(0.0f), glm::vec3(size.x, std::max(1, size.y / 4), size.z) - 0.5f, 1, false);
				terrain->RuntimeData = floor;
				terrain->RuntimeDataOwner = this;
			}
			terrain->LoadedVoxelPath = terrain->VoxelPath;
			terrain->LoadedSize = terrain->Size;
		}
		return terrain->RuntimeData.get();
	}

	VoxelData* Scene::GetEditableVoxelData(Entity entity)
	{
		VoxelData* data = GetVoxelData(entity);
		if (!data)
			return nullptr;
		VoxelTerrainComponent& terrain = entity.GetComponent<VoxelTerrainComponent>();
		if (m_IsRunning && terrain.RuntimeDataOwner != this)
		{
			terrain.RuntimeData = data->Clone();
			terrain.RuntimeDataOwner = this;
			// The chunk meshes belong to the shared data (and maybe the edited scene); start afresh.
			terrain.RuntimeRender = nullptr;
		}
		return terrain.RuntimeData.get();
	}

	glm::mat4 Scene::GetVoxelGridTransform(Entity entity)
	{
		const VoxelTerrainComponent& terrain = entity.GetComponent<VoxelTerrainComponent>();
		const VoxelData* data = GetVoxelData(entity);
		return GetWorldTransform(entity) * glm::translate(glm::mat4(1.0f), terrain.GetGridOrigin(data->GetSize()))
			* glm::scale(glm::mat4(1.0f), glm::vec3(terrain.VoxelSize));
	}

	namespace {

		// How long voxel terrains must go unchanged before the navmesh under them bakes again, so digging
		// bakes once it pauses instead of every frame.
		constexpr float c_VoxelNavPause = 0.3f;
		// Most debris chunks one dig sends.
		constexpr uint32_t c_MaxDebrisPerDig = 300;
		constexpr uint32_t c_MaxDebrisAlive = 1500;		// Per material's emitter

		// The world box of grid box [min, max) under 'grid' (a Voxel Terrain's grid transform).
		AABB GridBoxToWorld(const glm::mat4& grid, const glm::vec3& min, const glm::vec3& max)
		{
			AABB box;
			for (int corner = 0; corner < 8; corner++)
			{
				const glm::vec3 point((corner & 1) ? max.x : min.x, (corner & 2) ? max.y : min.y, (corner & 4) ? max.z : min.z);
				box.Expand(glm::vec3(grid * glm::vec4(point, 1.0f)));
			}
			return box;
		}

	}

	void Scene::UpdateVoxelNavigation(float seconds)
	{
		BW_PROFILE_SCOPE("Voxel Navigation");
		bool changed = false;
		for (entt::entity handle : GetActiveEntitiesWith<VoxelTerrainComponent>())
		{
			Entity entity(handle, this);
			VoxelTerrainComponent& terrain = entity.GetComponent<VoxelTerrainComponent>();
			const VoxelData* data = GetVoxelData(entity);
			const glm::ivec3 chunks = data->GetChunkCount();
			const size_t count = static_cast<size_t>(chunks.x) * chunks.y * chunks.z;
			// Chunk versions survive play's copy of the voxels; the first time a terrain is seen, its chunks
			// are what the navmesh was baked from.
			if (terrain.RuntimeNavVersions.size() != count)
			{
				terrain.RuntimeNavVersions.resize(count);
				for (int z = 0; z < chunks.z; z++)
					for (int y = 0; y < chunks.y; y++)
						for (int x = 0; x < chunks.x; x++)
							terrain.RuntimeNavVersions[data->ChunkIndex({ x, y, z })] = data->GetChunkVersion({ x, y, z });
				continue;
			}
			const glm::mat4 grid = GetVoxelGridTransform(entity);
			for (int z = 0; z < chunks.z; z++)
				for (int y = 0; y < chunks.y; y++)
					for (int x = 0; x < chunks.x; x++)
					{
						const glm::ivec3 at(x, y, z);
						const uint64_t version = data->GetChunkVersion(at);
						uint64_t& seen = terrain.RuntimeNavVersions[data->ChunkIndex(at)];
						if (seen == version)
							continue;
						seen = version;
						if (!terrain.NavRebuild || !terrain.Collision || !m_NavMesh)
							continue;
						changed = true;
						// The chunk's voxels and the two beside them its surface reaches.
						const glm::vec3 low = glm::vec3(at * VoxelData::c_ChunkSize) - 2.0f;
						const glm::vec3 high = glm::vec3((at + 1) * VoxelData::c_ChunkSize) + 2.0f;
						const AABB box = GridBoxToWorld(grid, low, high);
						const glm::ivec2 first(glm::floor(glm::vec2(box.Min.x, box.Min.z) / NavMesh::TileSize));
						const glm::ivec2 last(glm::floor(glm::vec2(box.Max.x, box.Max.z) / NavMesh::TileSize));
						for (int tz = first.y; tz <= last.y; tz++)
							for (int tx = first.x; tx <= last.x; tx++)
								m_VoxelNavDirty.insert({ tx, tz });
					}
		}
		if (changed || m_VoxelNavDirty.empty())
		{
			m_VoxelNavQuiet = 0.0f;
			return;
		}
		m_VoxelNavQuiet += std::max(seconds, 0.0f);
		// One tile a bake, on the workers: each waits for the last, so steady digging never bakes much at once.
		if (m_VoxelNavQuiet < c_VoxelNavPause || IsNavigationBaking())
			return;
		// Tiles past the navmesh's edge (the chunks' reach can go there) have nothing to bake.
		AABB area;
		while (!m_VoxelNavDirty.empty() && !area.IsValid())
		{
			const auto [x, z] = *m_VoxelNavDirty.begin();
			m_VoxelNavDirty.erase(m_VoxelNavDirty.begin());
			AABB tile;
			tile.Min = glm::vec3(static_cast<float>(x) * NavMesh::TileSize, -1e6f, static_cast<float>(z) * NavMesh::TileSize);
			tile.Max = tile.Min + glm::vec3(NavMesh::TileSize, 2e6f, NavMesh::TileSize);
			if (m_NavMesh && m_NavMesh->GetRebakeBounds(tile).IsValid())
				area = tile;
		}
		if (!area.IsValid())
			return;
		std::string error;
		if (!BakeNavigationArea(area, error))
			BW_CORE_WARN("Navigation: the ground a voxel terrain changed couldn't be baked again: {}", error);
	}

	bool Scene::RebuildVoxelNavigation(Entity entity, const std::optional<AABB>& area, std::string& error)
	{
		if (area)
			return BakeNavigationArea(*area, error);
		const VoxelData* data = GetVoxelData(entity);
		return BakeNavigationArea(GridBoxToWorld(GetVoxelGridTransform(entity), glm::vec3(0.0f), glm::vec3(data->GetSize())), error);
	}

	void Scene::SpawnVoxelDebris(Entity entity, const std::vector<std::pair<glm::ivec3, uint8_t>>& removed, std::optional<float> amount)
	{
		if (!m_IsRunning || removed.empty())
			return;
		VoxelTerrainComponent& terrain = entity.GetComponent<VoxelTerrainComponent>();
		const float each = std::clamp(amount.value_or(terrain.DebrisAmount), 0.0f, VoxelTerrainComponent::MaxDebrisAmount);
		if (!(each > 0.0f))
			return;
		const glm::mat4 grid = GetVoxelGridTransform(entity);
		const float metersPerVoxel = std::max(glm::length(glm::vec3(grid[0])), 1e-4f);
		// The voxels dug, by material.
		std::map<uint8_t, std::vector<glm::ivec3>> byMaterial;
		for (const auto& [voxel, material] : removed)
			if (terrain.GetMaterial(material))
				byMaterial[material].push_back(voxel);
		if (terrain.RuntimeDebrisEmitters.size() < terrain.Materials.size() + 1)
			terrain.RuntimeDebrisEmitters.resize(terrain.Materials.size() + 1, UUID(0));
		uint32_t budget = c_MaxDebrisPerDig;
		for (const auto& [material, voxels] : byMaterial)
		{
			// Whole chunks only; what's left of one carries over to the next dig.
			const float wanted = static_cast<float>(voxels.size()) * each + terrain.RuntimeDebrisCarry;
			const uint32_t count = std::min(static_cast<uint32_t>(wanted), budget);
			terrain.RuntimeDebrisCarry = wanted - std::floor(wanted);
			if (count == 0)
				continue;
			budget -= count;
			const VoxelMaterial& kind = *terrain.GetMaterial(material);
			// Each material's chunks come from an emitter of their own under the terrain, made the first time.
			Entity emitterEntity = TryGetEntityByUUID(terrain.RuntimeDebrisEmitters[material]);
			if (!emitterEntity || !emitterEntity.HasComponent<ParticleEmitterComponent>())
			{
				emitterEntity = CreateChildEntity(entity, "Debris: " + kind.Name);
				emitterEntity.AddComponent<GeneratedComponent>().Owner = entity.GetUUID();
				ParticleEmitterComponent& made = emitterEntity.AddComponent<ParticleEmitterComponent>();
				made.PlayOnStart = false;
				made.Looping = false;
				made.Rate = 0.0f;
				made.Burst = 0;
				made.Look = ParticleLook::Mesh;
				made.Collision = ParticleCollision::Light;
				made.WorldSpace = true;
				made.Shape = ParticleShape::Sphere;
				made.GravityScale = 1.0f;
				made.SpreadAngle = 55.0f;
				made.Speed = 2.5f;
				made.SpeedVariation = 0.5f;
				made.LifetimeVariation = 0.25f;
				made.SpinSpeed = 200.0f;
				made.SpinVariation = 150.0f;
				ParticleSystem::Seed(made, static_cast<uint64_t>(emitterEntity.GetUUID()));
				terrain.RuntimeDebrisEmitters[material] = emitterEntity.GetUUID();
				// Updates have run for this frame: not taking it for a fresh start, it doesn't play on its own.
				made.RuntimeStarted = true;
			}
			ParticleEmitterComponent& emitter = emitterEntity.GetComponent<ParticleEmitterComponent>();
			// The terrain's settings now, so changing them while playing shows on the next dig.
			const std::string mesh = kind.DebrisMesh.empty() ? std::string("Builtin/Cube") : kind.DebrisMesh;
			if (emitter.Meshes.size() != 1 || emitter.Meshes.front() != mesh)
				emitter.Meshes = { mesh };
			LoadDebrisMeshes(emitter);
			// The default cubes take the material's own look; a debris model keeps its materials.
			emitter.RuntimeMeshMaterial = kind.DebrisMesh.empty() && terrain.RuntimeRender ? terrain.RuntimeRender->GetMaterial(material, VoxelFace::Side)
				: nullptr;
			// Sizes are meters across: a model is scaled so its largest side is that long.
			float largest = 1.0f;
			if (!emitter.RuntimeMeshes.empty() && emitter.RuntimeMeshes.front())
			{
				const AABB& bounds = emitter.RuntimeMeshes.front()->GetBoundingBox();
				const glm::vec3 extent = bounds.Max - bounds.Min;
				largest = std::max({ extent.x, extent.y, extent.z, 1e-4f });
			}
			emitter.StartSize = emitter.EndSize = terrain.DebrisSize / largest;
			emitter.Lifetime = terrain.DebrisLifetime;
			emitter.MaxParticles = c_MaxDebrisAlive;
			emitter.ShapeSize = glm::vec3(0.4f * metersPerVoxel);
			for (uint32_t i = 0; i < count; i++)
			{
				const glm::vec3 center = glm::vec3(grid * glm::vec4(glm::vec3(voxels[i % voxels.size()]) + 0.5f, 1.0f));
				ParticleSystem::SpawnAt(emitter, glm::translate(glm::mat4(1.0f), center), 1);
			}
		}
	}

	void Scene::UpdateVoxelTerrains()
	{
		for (entt::entity handle : m_Registry.view<VoxelTerrainComponent>())
		{
			Entity entity(handle, this);
			VoxelTerrainComponent& terrain = entity.GetComponent<VoxelTerrainComponent>();
			const VoxelData* data = GetVoxelData(entity);
			if (!terrain.RuntimeRender)
				terrain.RuntimeRender = CreateRef<VoxelRenderData>();
			terrain.RuntimeRender->Update(*data, terrain);
		}
	}

	namespace {

		// The textures of one kind of component about to load: what that kind's system will ask for.
		template<typename T>
		void AddTexturesToPreload(entt::registry& registry, TextureColorSpace colorSpace, AssetPreloadList& assets)
		{
			auto view = registry.view<T>();
			for (entt::entity entity : view)
			{
				const T& component = view.template get<T>(entity);
				if (component.LoadedTexturePath != component.TexturePath)
					assets.Textures.emplace_back(component.TexturePath, colorSpace);
			}
		}

		// The same, for effects' pictures: imported (compressed, with mips; TextureImport.h's Effect use).
		template<typename T>
		void AddEffectTexturesToPreload(entt::registry& registry, AssetPreloadList& assets)
		{
			auto view = registry.view<T>();
			for (entt::entity entity : view)
			{
				const T& component = view.template get<T>(entity);
				if (component.LoadedTexturePath != component.TexturePath)
					assets.MaterialTextures.emplace_back(component.TexturePath, MaterialTextureUse::Effect);
			}
		}

	}

	void Scene::PreloadAssets()
	{
		// Only what is about to load: opening a scene (or adding many entities) loads its files together.
		AssetPreloadList assets;
		auto meshes = m_Registry.view<MeshRendererComponent>();
		for (entt::entity entity : meshes)
		{
			const MeshRendererComponent& meshRenderer = meshes.get<MeshRendererComponent>(entity);
			if (meshRenderer.LoadedMeshPath != meshRenderer.MeshPath)
				assets.Meshes.push_back(meshRenderer.MeshPath);
			if (meshRenderer.LoadedMaterialPath != meshRenderer.MaterialPath)
				assets.Materials.push_back(meshRenderer.MaterialPath);
		}
		auto instanced = m_Registry.view<MeshInstancesComponent>();
		for (entt::entity entity : instanced)
		{
			const MeshInstancesComponent& instances = instanced.get<MeshInstancesComponent>(entity);
			if (instances.LoadedMeshPath != instances.MeshPath)
				assets.Meshes.push_back(instances.MeshPath);
			if (instances.LoadedMaterialPath != instances.MaterialPath)
				assets.Materials.push_back(instances.MaterialPath);
		}
		auto animators = m_Registry.view<AnimatorComponent>();
		for (entt::entity entity : animators)
		{
			const AnimatorComponent& animator = animators.get<AnimatorComponent>(entity);
			if (animator.RuntimeClipSourcesUsed != animator.ClipSources)
				assets.Meshes.insert(assets.Meshes.end(), animator.ClipSources.begin(), animator.ClipSources.end());
		}
		// Sprites and UI images are used raw; effects' pictures are imported, as material textures are.
		AddTexturesToPreload<SpriteRendererComponent>(m_Registry, TextureColorSpace::Linear, assets);
		AddTexturesToPreload<UIImageComponent>(m_Registry, TextureColorSpace::Linear, assets);
		AddEffectTexturesToPreload<ParticleEmitterComponent>(m_Registry, assets);
		AddEffectTexturesToPreload<TrailComponent>(m_Registry, assets);
		AddEffectTexturesToPreload<BeamComponent>(m_Registry, assets);
		AddEffectTexturesToPreload<EffectShapeComponent>(m_Registry, assets);
		AddEffectTexturesToPreload<DecalComponent>(m_Registry, assets);
		AssetManager::Preload(assets);
	}

	void Scene::ReloadEffectTexture(const std::string& texturePath)
	{
		const auto forget = [&]<typename T>()
		{
			auto view = m_Registry.view<T>();
			for (entt::entity entity : view)
			{
				T& component = view.template get<T>(entity);
				if (component.TexturePath == texturePath)
					component.LoadedTexturePath.clear();
			}
		};
		forget.template operator()<ParticleEmitterComponent>();
		forget.template operator()<TrailComponent>();
		forget.template operator()<BeamComponent>();
		forget.template operator()<EffectShapeComponent>();
		forget.template operator()<DecalComponent>();
	}

	void Scene::UpdateRuntimeCaches()
	{
		// Path meshes and spawners first: an extruded mesh and a prefab's copies need no GPU, and their
		// colliders are wanted on a server too.
		UpdatePathMeshes();
		UpdatePathSpawners();
		UpdateScriptMeshes();
		UpdateVoxelTerrains();
		// Without a GPU (dedicated servers, unit tests) there is nothing to load.
		if (!Renderer::IsInitialized())
			return;
		PreloadAssets();

		auto meshes = m_Registry.view<MeshRendererComponent>();
		for (entt::entity entity : meshes)
		{
			MeshRendererComponent& meshRenderer = meshes.get<MeshRendererComponent>(entity);
			if (meshRenderer.LoadedMeshPath != meshRenderer.MeshPath)
			{
				meshRenderer.RuntimeMesh = AssetManager::GetMesh(meshRenderer.MeshPath);
				meshRenderer.LoadedMeshPath = meshRenderer.MeshPath;
			}
			if (meshRenderer.LoadedMaterialPath != meshRenderer.MaterialPath)
			{
				meshRenderer.RuntimeMaterial = AssetManager::GetMaterial(meshRenderer.MaterialPath);
				meshRenderer.LoadedMaterialPath = meshRenderer.MaterialPath;
			}
			UpdateMeshMaterialColors(meshRenderer);
		}

		auto instanced = m_Registry.view<MeshInstancesComponent>();
		for (entt::entity entity : instanced)
		{
			MeshInstancesComponent& instances = instanced.get<MeshInstancesComponent>(entity);
			if (instances.LoadedMeshPath != instances.MeshPath)
			{
				instances.RuntimeMesh = AssetManager::GetMesh(instances.MeshPath);
				instances.LoadedMeshPath = instances.MeshPath;
			}
			if (instances.LoadedMaterialPath != instances.MaterialPath)
			{
				instances.RuntimeMaterial = AssetManager::GetMaterial(instances.MaterialPath);
				instances.LoadedMaterialPath = instances.MaterialPath;
			}
		}

		// The procedural sky follows the scene's sun.
		glm::vec3 sunDirection(0.0f);
		bool hasSun = false;
		auto directionalLights = m_Registry.view<DirectionalLightComponent>();
		for (entt::entity entity : directionalLights)
		{
			// The light travels along -Z, so +Z points towards the sun.
			sunDirection = glm::normalize(glm::vec3(GetWorldTransform(Entity(entity, this))[2]));
			hasSun = true;
			break;
		}

		auto skies = m_Registry.view<SkyLightComponent>();
		for (entt::entity entity : skies)
		{
			SkyLightComponent& sky = skies.get<SkyLightComponent>(entity);
			if (sky.EnvironmentPath.empty())
			{
				if (hasSun && glm::length(sunDirection) > 0.5f)
					sky.Sky.SunDirection = glm::normalize(sunDirection);

				const bool changed = !sky.RuntimeEnvironment || !sky.LoadedEnvironmentPath.empty() || !(sky.LoadedSky == sky.Sky);
				if (changed)
				{
					EnvironmentQuality quality;
					quality.CubeSize = 256;
					quality.PrefilteredSize = 128;
					quality.PrefilterSamples = 128;
					sky.RuntimeEnvironment = Environment::CreateProcedural(sky.Sky, quality);
					sky.LoadedSky = sky.Sky;
					sky.LoadedEnvironmentPath.clear();
				}
			}
			else if (sky.LoadedEnvironmentPath != sky.EnvironmentPath)
			{
				sky.RuntimeEnvironment = AssetManager::GetEnvironment(sky.EnvironmentPath);
				sky.LoadedEnvironmentPath = sky.EnvironmentPath;
			}
		}
	}

	Entity Scene::GetPrimaryCameraEntity()
	{
		// An inactive camera (or one under an inactive parent) can't be the one the game sees through.
		RefreshActiveStates();
		auto view = m_Registry.view<CameraComponent>(entt::exclude<InactiveComponent>);
		Entity fallback;
		for (entt::entity entity : view)
		{
			// A camera drawing into a texture never draws the game's view.
			if (!view.get<CameraComponent>(entity).TargetTexture.empty())
				continue;
			if (view.get<CameraComponent>(entity).Primary)
				return Entity(entity, this);
			if (!fallback)
				fallback = Entity(entity, this);
		}
		return fallback;
	}

	bool Scene::GetPrimaryCamera(float aspectRatio, RenderCamera& outCamera, bool withShake)
	{
		Entity cameraEntity = GetPrimaryCameraEntity();
		if (!cameraEntity)
			return false;

		// The scene's viewport height in pixels (pixel-perfect 2D cameras need it), at the aspect asked for.
		const float height = static_cast<float>(m_ViewportHeight);
		GetCameraView(cameraEntity, glm::vec2(height * aspectRatio, height), outCamera);
		// A shake doesn't show while the game is paused (a pause menu over a tilted view would look broken);
		// it goes on when the game does.
		if (withShake && m_IsRunning && !m_GamePaused && m_CameraShake.IsShaking())
		{
			const glm::mat4 cameraTransform = glm::inverse(outCamera.View) * m_CameraShake.GetOffset(Accessibility::Get().ReduceMotion ? CameraShake::c_ReducedMotionScale : 1.0f);
			outCamera.View = glm::inverse(cameraTransform);
			outCamera.Position = glm::vec3(cameraTransform[3]);
		}
		return true;
	}

	void Scene::RenderCameraTextures(const SceneRendererSettings& viewSettings)
	{
		BW_PROFILE_SCOPE("Camera Textures");
		RefreshActiveStates();
		std::unordered_set<UUID> drawn;
		auto view = m_Registry.view<CameraComponent>(entt::exclude<InactiveComponent>);
		for (entt::entity handle : view)
		{
			const std::string& target = view.get<CameraComponent>(handle).TargetTexture;
			if (target.empty())
				continue;
			Entity cameraEntity(handle, this);
			const Ref<RuntimeTexture> texture = RuntimeTextures::Find(target);
			if (!texture)
			{
				// Said once: a script usually makes the texture in its first frame.
				if (m_MissingCameraTextures.insert(cameraEntity.GetUUID()).second)
					BW_CORE_WARN("The camera '{}' draws into the texture '{}', which no script has made (Texture(\"{}\", width, height) "
						"makes it), so it draws nothing", cameraEntity.GetName(), target, target);
				continue;
			}
			m_MissingCameraTextures.erase(cameraEntity.GetUUID());

			Scope<SceneRenderer>& renderer = m_CameraTextureRenderers[cameraEntity.GetUUID()];
			if (!renderer)
				renderer = CreateScope<SceneRenderer>();
			// Drawn as the game's view is, at the texture's size, without the editor's grid or outlines, and
			// without the game's UI, which goes over the game's view only.
			renderer->GetSettings() = viewSettings;
			renderer->GetSettings().ShowGrid = false;
			renderer->GetSettings().ShowSelectionOutline = false;
			renderer->GetSettings().ShowSelectionGlow = false;
			renderer->GetSettings().ShowUI = false;
			renderer->GetSettings().ShowScreenEffects = true;
			renderer->SetViewportSize(texture->GetWidth(), texture->GetHeight());
			RenderCamera camera;
			if (!GetCameraView(cameraEntity, glm::vec2(static_cast<float>(texture->GetWidth()), static_cast<float>(texture->GetHeight())), camera))
				continue;
			m_RenderingCameraTextures = true;
			m_CameraTextureEntity = handle;
			OnRender(*renderer, camera);
			m_CameraTextureEntity = entt::null;
			m_RenderingCameraTextures = false;
			texture->DrawFrom(renderer->GetFinalImage());
			drawn.insert(cameraEntity.GetUUID());
		}
		// Cameras that stopped drawing into a texture let their renderers go.
		std::erase_if(m_CameraTextureRenderers, [&](const auto& entry) { return !drawn.contains(entry.first); });
	}

	bool Scene::GetCameraView(Entity cameraEntity, glm::vec2 viewportSize, RenderCamera& outCamera)
	{
		const CameraComponent* camera = cameraEntity ? cameraEntity.TryGetComponent<CameraComponent>() : nullptr;
		if (!camera)
			return false;

		const glm::mat4 world = GetWorldTransform(cameraEntity);
		glm::vec3 translation(0.0f), scale(1.0f);
		glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
		Math::DecomposeTransform(world, translation, rotation, scale);
		viewportSize = glm::max(viewportSize, glm::vec2(1.0f));

		if (const auto* camera2D = cameraEntity.TryGetComponent<Camera2DComponent>())
		{
			// Looks straight down -Z (its rotation is left out, so limits and pixel snapping line up with the
			// world's axes) and sees half of FarClip in front of and behind its Z, so sprites at the camera's
			// own Z show too: the eye sits that far back, with a short near plane.
			const SpriteSystem::CameraView view = SpriteSystem::ComputeView(*camera, *camera2D, glm::vec2(translation), viewportSize);
			const float depth = std::isfinite(camera->FarClip) ? std::max(camera->FarClip, 0.2f) : 1000.0f;
			const glm::vec3 eye(view.Center, translation.z + depth * 0.5f);
			outCamera.View = glm::translate(glm::mat4(1.0f), -eye);
			outCamera.Position = eye;
			outCamera.NearClip = 0.01f;
			outCamera.FarClip = depth;
			outCamera.Projection = Math::OrthographicProjection(-view.HalfSize.x, view.HalfSize.x, -view.HalfSize.y, view.HalfSize.y,
				outCamera.NearClip, outCamera.FarClip);
			return true;
		}

		// The view ignores scale so scaled camera parents do not distort the image.
		const glm::mat4 cameraTransform = glm::translate(glm::mat4(1.0f), translation) * glm::mat4_cast(rotation);
		outCamera.View = glm::inverse(cameraTransform);
		outCamera.Position = translation;
		outCamera.NearClip = camera->NearClip;
		outCamera.FarClip = camera->FarClip;
		outCamera.Projection = camera->GetProjection(viewportSize.x / viewportSize.y);
		return true;
	}

	void Scene::UpdateCameras2D(float seconds)
	{
		BW_PROFILE_SCOPE("2D Cameras");
		auto view = m_Registry.view<Camera2DComponent, TransformComponent>(entt::exclude<InactiveComponent>);
		for (entt::entity handle : view)
		{
			const Camera2DComponent& camera2D = view.get<Camera2DComponent>(handle);
			if (!camera2D.Follow)
				continue;
			Entity camera(handle, this);
			Entity target = TryGetEntityByUUID(camera2D.Follow);
			if (!target || target == camera)
				continue;
			const glm::mat4 cameraWorld = GetWorldTransform(camera);
			const glm::vec2 goal = glm::vec2(GetWorldTransform(target)[3]) + camera2D.FollowOffset;
			const glm::vec2 position = SpriteSystem::Follow(glm::vec2(cameraWorld[3]), goal, camera2D.FollowSmoothing, seconds);
			glm::mat4 moved = cameraWorld;
			moved[3] = glm::vec4(position, cameraWorld[3].z, 1.0f);
			SetWorldTransform(camera, moved);
		}
	}

	void Scene::TeleportSimulatedBody(Entity entity, bool kinematicToo)
	{
		const auto* body3D = entity.TryGetComponent<RigidBodyComponent>();
		const bool character = m_PhysicsWorld && m_PhysicsWorld->HasCharacter(entity);
		if (m_PhysicsWorld && (character || (m_PhysicsWorld->HasBody(entity) && (kinematicToo || !body3D || body3D->Type != RigidBodyType::Kinematic))))
			m_PhysicsWorld->TeleportToEntity(entity);
		const auto* body2D = entity.TryGetComponent<RigidBody2DComponent>();
		if (m_Physics2DWorld && m_Physics2DWorld->HasBody(entity) && (kinematicToo || !body2D || body2D->Type != RigidBodyType::Kinematic))
			m_Physics2DWorld->TeleportToEntity(entity);
	}

	void Scene::OnViewportResize(uint32_t width, uint32_t height)
	{
		m_ViewportWidth = std::max(width, 1u);
		m_ViewportHeight = std::max(height, 1u);
	}

	void Scene::OnRender(SceneRenderer& renderer, const RenderCamera& camera, const std::function<void(SceneRenderer&)>& submitExtras, bool editorView)
	{
		BW_PROFILE_SCOPE("Scene Render");
		// Script-made textures changed since the last frame reach the GPU before anything draws them, and
		// cameras that draw into textures draw before the view that may show them.
		RuntimeTextures::UploadChanged();
		RuntimeMeshes::UploadChanged();
		Mesh::RetryFailedUploads();
		if (m_IsRunning && !editorView && !m_RenderingCameraTextures)
			RenderCameraTextures(renderer.GetSettings());
		// The player's color-blind filter, over the game's view only: the editor's scene view stays true, and
		// cameras drawing into textures do too, as the view that shows them is corrected as a whole.
		const AccessibilitySettings& accessibility = Accessibility::Get();
		renderer.SetColorFilter(m_IsRunning && !editorView && !m_RenderingCameraTextures ? ColorBlindFilter::GetCorrection(accessibility.ColorBlind, accessibility.ColorBlindStrength)
			: glm::mat3(1.0f));
		RefreshActiveStates();
		UpdateRuntimeCaches();
		UpdateHiddenParts();

		// The screen effects of the camera the view is drawn through: a camera drawing into its texture, or the
		// game's primary camera, which the editor's scene view shows too (SceneRendererSettings::ShowScreenEffects
		// lets it hide them).
		{
			std::vector<ShaderParameters> effects;
			Entity effectCamera = m_RenderingCameraTextures ? Entity(m_CameraTextureEntity, this) : GetPrimaryCameraEntity();
			if (effectCamera && !m_Registry.all_of<InactiveComponent>(effectCamera))
			{
				if (const auto* screenEffects = effectCamera.TryGetComponent<ScreenEffectsComponent>())
				{
					for (const ScreenEffect& effect : screenEffects->Effects)
					{
						if (effect.Enabled && effect.Parameters.HasReadyShader())
							effects.push_back(effect.Parameters);
					}
				}
			}
			renderer.SetScreenEffects(std::move(effects));
		}

		// Entities of groups hidden in the editor, with everything under them (editor view only).
		std::unordered_set<entt::entity> hidden;
		if (editorView && std::any_of(m_Groups.begin(), m_Groups.end(), [](const SceneGroup& group) { return group.HiddenInEditor; }))
		{
			for (const SceneGroup& group : m_Groups)
			{
				if (!group.HiddenInEditor)
					continue;
				for (Entity entity : GetGroupEntities(group.ID, true))
					hidden.insert(entity);
			}
		}
		// Left out of the view: hidden groups (editor only), and inactive entities with everything under them.
		auto skip = [this, &hidden](entt::entity handle) { return hidden.contains(handle) || m_Registry.all_of<InactiveComponent>(handle); };

		// Scene-level render settings (editor overlay switches stay with the renderer).
		SceneRendererSettings& settings = renderer.GetSettings();
		const bool showGrid = settings.ShowGrid;
		const bool gridOnXY = settings.GridOnXY;
		const bool showOutline = settings.ShowSelectionOutline;
		const bool showGlow = settings.ShowSelectionGlow;
		const bool showUI = settings.ShowUI;
		const bool showScreenEffects = settings.ShowScreenEffects;
		const float gridCellSize = settings.GridCellSize;
		const int gridMajorEvery = settings.GridMajorEvery;
		const glm::vec4 outlineColor = settings.OutlineColor;
		settings = m_Settings.Rendering;
		settings.ShowGrid = showGrid;
		settings.GridOnXY = gridOnXY;
		settings.ShowSelectionOutline = showOutline;
		settings.ShowSelectionGlow = showGlow;
		settings.ShowUI = showUI;
		settings.ShowScreenEffects = showScreenEffects;
		settings.GridCellSize = gridCellSize;
		settings.GridMajorEvery = gridMajorEvery;
		settings.OutlineColor = outlineColor;

		UpdateUILayout(glm::vec2(static_cast<float>(renderer.GetViewportWidth()), static_cast<float>(renderer.GetViewportHeight())));
		renderer.BeginScene(camera);

		EnvironmentSettings environment;
		environment.AmbientColor = m_Settings.AmbientColor;
		auto skies = m_Registry.view<SkyLightComponent>();
		for (entt::entity entity : skies)
		{
			if (skip(entity))
				continue;
			const SkyLightComponent& sky = skies.get<SkyLightComponent>(entity);
			environment.EnvironmentMap = sky.RuntimeEnvironment;
			environment.Intensity = sky.Intensity;
			environment.Rotation = sky.Rotation;
			environment.SkyboxBlur = sky.SkyboxBlur;
			break;
		}
		renderer.SetEnvironment(environment);

		auto directionalLights = m_Registry.view<DirectionalLightComponent>();
		for (entt::entity entity : directionalLights)
		{
			if (skip(entity))
				continue;
			const DirectionalLightComponent& light = directionalLights.get<DirectionalLightComponent>(entity);
			const glm::mat4 world = GetWorldTransform(Entity(entity, this));
			DirectionalLightData data;
			data.Direction = -glm::normalize(glm::vec3(world[2]));
			data.Color = light.Color;
			data.Intensity = light.Intensity;
			data.CastShadows = light.CastShadows;
			renderer.SubmitDirectionalLight(data);
			break;
		}

		auto pointLights = m_Registry.view<PointLightComponent>();
		for (entt::entity entity : pointLights)
		{
			if (skip(entity))
				continue;
			const PointLightComponent& light = pointLights.get<PointLightComponent>(entity);
			PointLightData data;
			data.Position = GetWorldPosition(Entity(entity, this));
			data.Color = light.Color;
			data.Intensity = light.Intensity * GetEffectFade(Entity(entity, this));
			data.Range = light.Range;
			renderer.SubmitPointLight(data);
		}

		auto spotLights = m_Registry.view<SpotLightComponent>();
		for (entt::entity entity : spotLights)
		{
			if (skip(entity))
				continue;
			const SpotLightComponent& light = spotLights.get<SpotLightComponent>(entity);
			const glm::mat4 world = GetWorldTransform(Entity(entity, this));
			SpotLightData data;
			data.Position = glm::vec3(world[3]);
			data.Direction = -glm::normalize(glm::vec3(world[2]));
			data.Color = light.Color;
			data.Intensity = light.Intensity * GetEffectFade(Entity(entity, this));
			data.Range = light.Range;
			data.InnerAngle = light.InnerAngle;
			data.OuterAngle = light.OuterAngle;
			renderer.SubmitSpotLight(data);
		}

		auto areaLights = m_Registry.view<AreaLightComponent>();
		for (entt::entity entity : areaLights)
		{
			if (skip(entity))
				continue;
			const AreaLightComponent& light = areaLights.get<AreaLightComponent>(entity);
			const glm::mat4 world = GetWorldTransform(Entity(entity, this));
			// The entity's X and Y, made square to each other: its scale and any shear don't change the light.
			const glm::vec3 right = glm::length(glm::vec3(world[0])) > 1e-8f ? glm::normalize(glm::vec3(world[0])) : glm::vec3(1.0f, 0.0f, 0.0f);
			glm::vec3 up = glm::vec3(world[1]) - right * glm::dot(right, glm::vec3(world[1]));
			up = glm::length(up) > 1e-8f ? glm::normalize(up) : glm::vec3(0.0f, 1.0f, 0.0f);
			AreaLightData data;
			data.Geometry.Shape = light.Shape;
			data.Geometry.Center = glm::vec3(world[3]);
			data.Geometry.Right = right;
			data.Geometry.Up = up;
			data.Geometry.Width = light.Width;
			data.Geometry.Height = light.Height;
			data.Geometry.Radius = light.Radius;
			data.Geometry.Length = light.Length;
			data.Geometry.TwoSided = light.TwoSided;
			data.Color = light.Color;
			data.Intensity = light.Intensity;
			data.Range = light.Range;
			data.CastShadows = light.CastShadows;
			renderer.SubmitAreaLight(data);
		}

		// GI Volumes light their surroundings with their baked probes, where the box was when baked.
		if (m_LightProbes)
		{
			auto giVolumes = m_Registry.view<GIVolumeComponent, IDComponent>();
			for (entt::entity entity : giVolumes)
			{
				if (skip(entity))
					continue;
				const LightProbeGrid* grid = m_LightProbes->Find(giVolumes.get<IDComponent>(entity).ID);
				if (!grid)
					continue;
				const GIVolumeComponent& volume = giVolumes.get<GIVolumeComponent>(entity);
				renderer.SubmitGIVolume(m_LightProbes, *grid, volume.Intensity, volume.Fade);
			}

			// Reflection Probes reflect what they saw from where they were when baked.
			auto reflectionProbes = m_Registry.view<ReflectionProbeComponent, IDComponent>();
			for (entt::entity entity : reflectionProbes)
			{
				if (skip(entity))
					continue;
				const ReflectionProbeCapture* capture = m_LightProbes->FindReflectionProbe(reflectionProbes.get<IDComponent>(entity).ID);
				if (!capture)
					continue;
				const ReflectionProbeComponent& probe = reflectionProbes.get<ReflectionProbeComponent>(entity);
				renderer.SubmitReflectionProbe(m_LightProbes, *capture, probe.Intensity, probe.Fade, probe.BoxProjection);
			}
		}

		auto meshes = m_Registry.view<MeshRendererComponent>();
		for (entt::entity handle : meshes)
		{
			const MeshRendererComponent& meshRenderer = meshes.get<MeshRendererComponent>(handle);
			if (!meshRenderer.Visible || !meshRenderer.RuntimeMesh || skip(handle))
				continue;
			Entity entity(handle, this);
			const AnimatorComponent* animator = m_Registry.try_get<AnimatorComponent>(handle);
			const bool posed = animator && animator->RuntimeMesh == meshRenderer.RuntimeMesh && !animator->RuntimeSkinMatrices.empty();
			renderer.SubmitMesh(meshRenderer.RuntimeMesh, GetWorldTransform(entity), entity.GetRenderID(),
				meshRenderer.RuntimeMeshMaterials.Override ? meshRenderer.RuntimeMeshMaterials.Override : meshRenderer.RuntimeMaterial,
				meshRenderer.CastShadows, posed ? &animator->RuntimeSkinMatrices : nullptr,
				meshRenderer.RuntimeMeshMaterials.Materials.empty() ? nullptr : &meshRenderer.RuntimeMeshMaterials.Materials,
				meshRenderer.RuntimeHiddenSubmeshes.empty() ? nullptr : &meshRenderer.RuntimeHiddenSubmeshes);
		}

		// Path spawners' models, drawn in instanced batches under their path's transform.
		auto spawners = m_Registry.view<PathSpawnerComponent>();
		std::vector<glm::mat4> spawnTransforms;
		for (entt::entity handle : spawners)
		{
			const PathSpawnerComponent& spawner = spawners.get<PathSpawnerComponent>(handle);
			if (spawner.Item != PathSpawnItem::Model || !spawner.Visible || !spawner.RuntimeMesh || spawner.RuntimePlacements.empty() || skip(handle))
				continue;
			Entity entity(handle, this);
			const glm::mat4 world = GetWorldTransform(entity);
			spawnTransforms.resize(spawner.RuntimePlacements.size());
			for (size_t i = 0; i < spawner.RuntimePlacements.size(); i++)
				spawnTransforms[i] = world * spawner.RuntimePlacements[i];
			renderer.SubmitMeshInstances(spawner.RuntimeMesh, spawnTransforms, entity.GetRenderID(), spawner.RuntimeMaterial, spawner.CastShadows);
		}

		// Path meshes, drawn like Mesh Renderers.
		auto pathMeshes = m_Registry.view<PathMeshComponent>();
		for (entt::entity handle : pathMeshes)
		{
			const PathMeshComponent& pathMesh = pathMeshes.get<PathMeshComponent>(handle);
			if (!pathMesh.Visible || !pathMesh.RuntimeMesh || skip(handle))
				continue;
			Entity entity(handle, this);
			renderer.SubmitMesh(pathMesh.RuntimeMesh, GetWorldTransform(entity), entity.GetRenderID(), pathMesh.RuntimeMaterial, pathMesh.CastShadows);
		}

		// Terrains, brought up to date with what changed in their data since the last frame.
		for (entt::entity handle : m_Registry.view<TerrainComponent>())
		{
			Entity entity(handle, this);
			TerrainComponent& terrain = entity.GetComponent<TerrainComponent>();
			if (!terrain.Visible || skip(handle))
				continue;
			TerrainData* data = GetTerrainData(entity);
			if (!terrain.RuntimeRender)
				terrain.RuntimeRender = CreateRef<TerrainRenderData>();
			terrain.RuntimeRender->Update(*data, terrain);
			renderer.SubmitTerrain(terrain.RuntimeRender, GetWorldTransform(entity), entity.GetRenderID(), terrain.CastShadows);
		}

		// Voxel terrains, a mesh per chunk with anything to draw (built in UpdateVoxelTerrains).
		for (entt::entity handle : m_Registry.view<VoxelTerrainComponent>())
		{
			Entity entity(handle, this);
			const VoxelTerrainComponent& terrain = entity.GetComponent<VoxelTerrainComponent>();
			if (!terrain.Visible || !terrain.RuntimeRender || skip(handle))
				continue;
			const glm::mat4 world = GetWorldTransform(entity);
			for (size_t chunk = 0; chunk < terrain.RuntimeRender->GetChunkCount(); chunk++)
			{
				if (const Ref<Mesh>& mesh = terrain.RuntimeRender->GetChunkMesh(static_cast<int>(chunk)))
					renderer.SubmitMesh(mesh, world, entity.GetRenderID(), nullptr, terrain.CastShadows);
			}
		}

		// Mesh Instances: every copy placed under its entity's transform, drawn in instanced batches.
		auto instanced = m_Registry.view<MeshInstancesComponent>();
		std::vector<glm::mat4> instanceTransforms;
		for (entt::entity handle : instanced)
		{
			const MeshInstancesComponent& instances = instanced.get<MeshInstancesComponent>(handle);
			if (!instances.Visible || !instances.RuntimeMesh || instances.Instances.empty() || skip(handle))
				continue;
			Entity entity(handle, this);
			const glm::mat4 world = GetWorldTransform(entity);
			instanceTransforms.resize(instances.Instances.size());
			JobSystem::ParallelFor(instances.Instances.size(), 4096, [&](size_t begin, size_t end)
			{
				for (size_t i = begin; i < end; i++)
					instanceTransforms[i] = world * instances.Instances[i].GetTransform();
			});
			renderer.SubmitMeshInstances(instances.RuntimeMesh, instanceTransforms, entity.GetRenderID(), instances.RuntimeMaterial, instances.CastShadows);
		}

		// Decals, each filling its box scaled by its size.
		auto decals = m_Registry.view<DecalComponent>();
		for (entt::entity handle : decals)
		{
			DecalComponent& decal = decals.get<DecalComponent>(handle);
			if (decal.LoadedTexturePath != decal.TexturePath)
			{
				decal.RuntimeTexture = decal.TexturePath.empty() ? nullptr : AssetManager::GetMaterialTexture(decal.TexturePath, MaterialTextureUse::Effect);
				decal.LoadedTexturePath = decal.TexturePath;
			}
			if (skip(handle))
				continue;
			const glm::mat4 box = GetWorldTransform(Entity(handle, this)) * glm::scale(glm::mat4(1.0f), decal.Size);
			renderer.SubmitDecal(box, decal.Color, decal.RuntimeTexture, decal.MaxAngle, decal.SortOrder);
		}

		// Sprites. Their images load as raw bytes (not converted from sRGB), as the pass draws after tone
		// mapping onto an image that holds sRGB values: the screen shows the image's own colors.
		std::vector<SpriteVertex> spriteVertices;
		SpriteRendererComponent animatedSprite;
		auto sprites = m_Registry.view<SpriteRendererComponent>();
		for (entt::entity handle : sprites)
		{
			SpriteRendererComponent& sprite = sprites.get<SpriteRendererComponent>(handle);
			if (!sprite.Visible || m_UIEntities.contains(handle) || skip(handle))
				continue;
			Ref<Texture2D> texture;
			const SpriteRendererComponent& drawn = SpriteSystem::ResolveDrawn(sprite, m_Registry.try_get<SpriteAnimatorComponent>(handle),
				animatedSprite, texture);
			const glm::vec2 imageSize = texture
				? glm::vec2(static_cast<float>(texture->GetWidth()), static_cast<float>(texture->GetHeight()))
				: glm::vec2(0.0f);
			Entity entity(handle, this);
			spriteVertices.clear();
			const glm::mat4 world = GetWorldTransform(entity);
			SpriteSystem::BuildVertices(drawn, imageSize, world, entity.GetRenderID(), spriteVertices);
			// The sprite's own shader, also while an animator shows another frame.
			renderer.SubmitSprites(spriteVertices.data(), spriteVertices.size(), texture, drawn.Filter,
				drawn.SortingLayer, drawn.OrderInLayer, sprite.Shader.GetShader() ? &sprite.Shader : nullptr, &world);
		}

		// Tilemaps: each one batch of its tileset's image, sorted with the sprites.
		auto tileMaps = m_Registry.view<TileMapComponent>();
		for (entt::entity handle : tileMaps)
		{
			TileMapComponent& map = tileMaps.get<TileMapComponent>(handle);
			if (!map.Visible || map.Cells.IsEmpty() || skip(handle))
				continue;
			TileMapSystem::Refresh(map);
			if (!map.RuntimeTileSet || !map.RuntimeTexture)
				continue;
			Entity entity(handle, this);
			const glm::mat4 world = GetWorldTransform(entity);
			const uint32_t renderID = entity.GetRenderID();
			const std::vector<SpriteVertex>& tiles = TileMapSystem::GetVertices(map, world, renderID, m_TileClock);
			if (!tiles.empty())
				renderer.SubmitSprites(tiles.data(), tiles.size(), map.RuntimeTexture, map.RuntimeTileSet->GetFilter(),
					map.SortingLayer, map.OrderInLayer);
		}

		// World text: centered on its entity in the entity's XY plane, or turned toward the camera.
		const glm::mat3 cameraRotation = glm::mat3(glm::inverse(camera.View));
		auto texts = m_Registry.view<TextComponent>();
		for (entt::entity handle : texts)
		{
			TextComponent& text = texts.get<TextComponent>(handle);
			if (!text.Visible || text.Text.empty() || m_UIEntities.contains(handle) || skip(handle))
				continue;
			const TextLayout* layout = UpdateTextLayout(text);
			if (!layout)
				continue;

			Entity entity(handle, this);
			glm::mat4 world = GetWorldTransform(entity);
			if (text.FaceCamera)
			{
				const glm::vec3 scale(glm::length(glm::vec3(world[0])), glm::length(glm::vec3(world[1])), glm::length(glm::vec3(world[2])));
				glm::mat4 facing = glm::mat4(cameraRotation);
				facing[3] = world[3];
				world = glm::scale(facing, scale);
			}
			// The layout's box (y down) becomes a box centered on the entity with y up.
			const glm::vec2 box(text.BoxSize.x > 0.0f ? text.BoxSize.x : layout->Size.x, text.BoxSize.y > 0.0f ? text.BoxSize.y : layout->Size.y);
			const glm::mat4 boxToLocal = glm::scale(glm::mat4(1.0f), glm::vec3(1.0f, -1.0f, 1.0f))
				* glm::translate(glm::mat4(1.0f), glm::vec3(-box.x * 0.5f, -box.y * 0.5f, 0.0f));

			const glm::vec4 clip(0.0f, 0.0f, box.x, box.y);
			const bool clipped = text.Overflow == TextOverflow::Clip && text.BoxSize.x > 0.0f && text.BoxSize.y > 0.0f;
			text.RuntimeWorldTransform = world * boxToLocal;
			if (text.UsesRichLayout())
			{
				SubmitRichTextWorld(renderer, text, world * boxToLocal, entity.GetRenderID(), clipped ? &clip : nullptr);
				continue;
			}
			TextStyle style;
			style.Color = text.Color;
			style.OutlineColor = text.OutlineColor;
			style.OutlineWidth = text.OutlineWidth;
			renderer.SubmitText(text.RuntimeFont, *layout, world * boxToLocal, style, entity.GetRenderID(), clipped ? &clip : nullptr);
		}

		// Particles, each emitter as one batch.
		std::vector<ParticleQuad> quads;
		auto emitters = m_Registry.view<ParticleEmitterComponent>();
		for (entt::entity handle : emitters)
		{
			ParticleEmitterComponent& emitter = emitters.get<ParticleEmitterComponent>(handle);
			if (emitter.LoadedTexturePath != emitter.TexturePath)
			{
				emitter.RuntimeTexture = emitter.TexturePath.empty() ? nullptr : AssetManager::GetMaterialTexture(emitter.TexturePath, MaterialTextureUse::Effect);
				emitter.LoadedTexturePath = emitter.TexturePath;
			}
			if (skip(handle))
				continue;
			if (emitter.SimulateOnGpu)
			{
				const glm::vec3 center(GetWorldTransform(Entity(handle, this))[3]);
				renderer.SubmitGpuParticles(emitter.RuntimeGpu, emitter.Blend == ParticleBlend::Additive, emitter.RuntimeTexture, center, &emitter.DrawShader);
				continue;
			}
			if (!emitter.RuntimeDust.empty())
			{
				quads.clear();
				for (const Particle& dust : emitter.RuntimeDust)
				{
					ParticleQuad quad;
					quad.Position = dust.Position;
					quad.Size = DebrisSystem::GetDustSize(emitter, dust);
					quad.Color = DebrisSystem::GetDustColor(emitter, dust);
					quad.Rotation = dust.Rotation;
					quads.push_back(quad);
				}
				renderer.SubmitParticles(quads.data(), quads.size(), false);
			}
			if (emitter.RuntimeParticles.empty())
				continue;

			const glm::mat4 entityToWorld = GetWorldTransform(Entity(handle, this));
			if (emitter.Look == ParticleLook::Mesh)
			{
				SubmitDebris(renderer, emitter, entityToWorld, Entity(handle, this).GetRenderID());
				continue;
			}
			const glm::mat4 toWorld = emitter.WorldSpace ? glm::mat4(1.0f) : entityToWorld;
			const glm::mat3 turnToWorld(toWorld);
			// Flat particles lie across the emitter's +Y, wherever their own space is.
			const glm::vec3 flatNormal = glm::mat3(entityToWorld) * glm::vec3(0.0f, 1.0f, 0.0f);
			const ParticleQuad::FacingMode facing = emitter.Facing == ParticleFacing::Stretched ? ParticleQuad::FacingMode::Stretched
				: emitter.Facing == ParticleFacing::Flat ? ParticleQuad::FacingMode::Flat : ParticleQuad::FacingMode::Camera;
			quads.clear();
			quads.reserve(emitter.RuntimeParticles.size());
			for (const Particle& particle : emitter.RuntimeParticles)
			{
				ParticleQuad quad;
				quad.Life = particle.Lifetime > 0.0f ? std::clamp(particle.Age / particle.Lifetime, 0.0f, 1.0f) : 1.0f;
				quad.Age = particle.Age;
				quad.Random = particle.Random;
				quad.Index = particle.Serial;
				quad.Position = emitter.WorldSpace ? particle.Position : glm::vec3(toWorld * glm::vec4(particle.Position, 1.0f));
				quad.Size = ParticleSystem::GetSize(emitter, particle);
				quad.Color = ParticleSystem::GetColor(emitter, particle);
				quad.TexRect = ParticleSystem::GetFrameRect(emitter, particle);
				quad.Rotation = particle.Rotation;
				quad.Facing = facing;
				if (facing == ParticleQuad::FacingMode::Stretched)
				{
					const glm::vec3 velocity = emitter.WorldSpace ? particle.Velocity : turnToWorld * particle.Velocity;
					quad.Axis = velocity;
					quad.Length = glm::length(velocity) * emitter.StretchAmount;
				}
				else if (facing == ParticleQuad::FacingMode::Flat)
				{
					quad.Axis = flatNormal;
				}
				quads.push_back(quad);
			}
			renderer.SubmitParticles(quads.data(), quads.size(), emitter.Blend == ParticleBlend::Additive, emitter.RuntimeTexture, &emitter.DrawShader);
		}

		// Effect shapes, each as one surface at its point in its cycle.
		std::vector<EffectVertex> surface;
		auto effectShapes = m_Registry.view<EffectShapeComponent>();
		for (entt::entity handle : effectShapes)
		{
			EffectShapeComponent& shape = effectShapes.get<EffectShapeComponent>(handle);
			if (shape.LoadedTexturePath != shape.TexturePath)
			{
				shape.RuntimeTexture = shape.TexturePath.empty() ? nullptr : AssetManager::GetMaterialTexture(shape.TexturePath, MaterialTextureUse::Effect);
				shape.LoadedTexturePath = shape.TexturePath;
			}
			if (shape.RuntimeFinished || skip(handle))
				continue;
			const glm::mat4 world = GetWorldTransform(Entity(handle, this));
			EffectShapeSystem::BuildMesh(shape, world, surface);
			EffectMaterial material = EffectShapeSystem::BuildMaterial(shape, world);
			material.Texture = shape.RuntimeTexture;
			renderer.SubmitEffectMesh(surface.data(), surface.size(), material);
		}

		// Beams, each as one strip from its entity to where it ends.
		std::vector<StripPoint> strip;
		auto beams = m_Registry.view<BeamComponent>();
		for (entt::entity handle : beams)
		{
			BeamComponent& beam = beams.get<BeamComponent>(handle);
			if (beam.LoadedTexturePath != beam.TexturePath)
			{
				beam.RuntimeTexture = beam.TexturePath.empty() ? nullptr : AssetManager::GetMaterialTexture(beam.TexturePath, MaterialTextureUse::Effect);
				beam.LoadedTexturePath = beam.TexturePath;
			}
			if (!beam.RuntimeValid || skip(handle))
				continue;
			BeamSystem::BuildStrip(beam, strip);
			renderer.SubmitStrip(strip.data(), strip.size(), beam.Blend == ParticleBlend::Additive, beam.RuntimeTexture, true, &beam.Shader,
				ShaderRandom(Entity(handle, this).GetUUID()));
		}

		// Trails, each as one strip from its entity back along where it has been.
		auto trails = m_Registry.view<TrailComponent>();
		for (entt::entity handle : trails)
		{
			TrailComponent& trail = trails.get<TrailComponent>(handle);
			if (trail.LoadedTexturePath != trail.TexturePath)
			{
				trail.RuntimeTexture = trail.TexturePath.empty() ? nullptr : AssetManager::GetMaterialTexture(trail.TexturePath, MaterialTextureUse::Effect);
				trail.LoadedTexturePath = trail.TexturePath;
			}
			if (trail.RuntimePoints.empty() || skip(handle))
				continue;
			const glm::mat4 world = GetWorldTransform(Entity(handle, this));
			TrailSystem::BuildStrip(trail, glm::vec3(world[3]), strip, glm::vec3(world[1]));
			renderer.SubmitStrip(strip.data(), strip.size(), trail.Blend == ParticleBlend::Additive, trail.RuntimeTexture,
				trail.TextureMode == TrailTextureMode::Tile, &trail.Shader, ShaderRandom(Entity(handle, this).GetUUID()));
		}

		SubmitUI(renderer);
		SubmitSubtitles(renderer);

		if (submitExtras)
			submitExtras(renderer);
		renderer.EndScene();
	}

}
