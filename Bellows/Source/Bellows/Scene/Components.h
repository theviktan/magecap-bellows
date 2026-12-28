#pragma once

#include "Bellows/Animation/AnimationLayer.h"
#include "Bellows/Animation/AnimationPlayer.h"
#include "Bellows/Animation/AnimationStateMachine.h"
#include "Bellows/Animation/InverseKinematics.h"
#include "Bellows/Animation/Ragdoll.h"
#include "Bellows/Animation/Retargeting.h"
#include "Bellows/Animation/Timeline.h"
#include "Bellows/Core/UUID.h"
#include "Bellows/Navigation/NavMesh.h"
#include "Bellows/Renderer/AreaLights.h"
#include "Bellows/Renderer/Environment.h"
#include "Bellows/Renderer/Material.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Renderer/ShaderParameters.h"
#include "Bellows/Scene/Effect.h"
#include "Bellows/Scene/PathCurve.h"
#include "Bellows/Scene/ScriptField.h"
#include "Bellows/Scene/SpriteFrames.h"
#include "Bellows/Scene/TerrainData.h"
#include "Bellows/Scene/TileCells.h"
#include "Bellows/Scene/TileSet.h"
#include "Bellows/Scene/VoxelData.h"
#include "Bellows/Scene/VoxelMesher.h"
#include "Bellows/Text/Font.h"
#include "Bellows/Text/RichText.h"
#include "Bellows/Text/TextLayout.h"
#include "Bellows/UI/UILayout.h"
#include "Bellows/UI/UIStyle.h"
#include "Bellows/UI/UITextEdit.h"
#include "Bellows/UI/UITheme.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	class GpuParticleEmitter;

	// -------------------------------------------------------------------------
	// Core components (every entity has ID, Tag, Transform and Relationship)
	// -------------------------------------------------------------------------

	struct IDComponent
	{
		UUID ID;
	};

	struct TagComponent
	{
		std::string Tag;				// The entity's name
		bool KeepAcrossScenes = false;	// The entity and its children stay when load_scene changes the scene
		std::vector<std::string> Tags;	// Labels it has ("enemy"); see Scene/EntityTags.h for the rules
		// The Hierarchy group a top-level entity is filed under (Scene/SceneGroups.h), 0 for none. A
		// child's is always 0: it follows its top-level ancestor (Scene::GetEntityGroup).
		UUID Group = 0;
		bool Pinned = false;			// Editor-only: listed at the top of the Hierarchy
		// Off: the entity and everything under it are left out, in the editor's view and in the game:
		// nothing of theirs draws, simulates, sounds or runs scripts (Scene::SetActive).
		bool Active = true;
	};

	// Kept by the scene, never saved or copied: on each entity that is inactive itself or under an
	// inactive parent, so systems skip them with a view's exclude (Scene::GetActiveEntitiesWith).
	struct InactiveComponent
	{
	};

	// Local transform relative to the parent entity (or the world for root entities).
	struct TransformComponent
	{
		glm::vec3 Translation { 0.0f };
		glm::vec3 Scale { 1.0f };

		TransformComponent() = default;
		explicit TransformComponent(const glm::vec3& translation)
			: Translation(translation) {}

		glm::mat4 GetTransform() const;
		void SetTransform(const glm::mat4& transform);

		const glm::quat& GetRotation() const { return m_Rotation; }
		void SetRotation(const glm::quat& rotation);

		// Euler angles in radians (XYZ order). The Euler values are kept alongside the quaternion
		// so editing them never flips between equivalent representations.
		const glm::vec3& GetRotationEuler() const { return m_RotationEuler; }
		void SetRotationEuler(const glm::vec3& euler);

		glm::vec3 GetForward() const { return m_Rotation * glm::vec3(0.0f, 0.0f, -1.0f); }
		glm::vec3 GetRight() const { return m_Rotation * glm::vec3(1.0f, 0.0f, 0.0f); }
		glm::vec3 GetUp() const { return m_Rotation * glm::vec3(0.0f, 1.0f, 0.0f); }
	private:
		glm::quat m_Rotation { 1.0f, 0.0f, 0.0f, 0.0f };
		glm::vec3 m_RotationEuler { 0.0f };
	};

	struct RelationshipComponent
	{
		UUID Parent = 0;
		std::vector<UUID> Children;
	};

	// -------------------------------------------------------------------------
	// Rendering
	// -------------------------------------------------------------------------

	// Mesh paths are project-relative ("Models/Ship.glb") or built-in ("Builtin/Cube").
	// A color given to one of a mesh's own materials, by its name, for one entity.
	struct MeshMaterialColor
	{
		std::string Material;				// The material's name in the mesh ("Skin")
		glm::vec4 Color { 1.0f };			// Replaces its base color (still multiplied by its texture)
	};

	// An entity's own copies of the mesh materials it colors. A copied component (a duplicate, the play
	// copy of the scene) starts without them and makes its own, so changing one entity's color never
	// changes another's.
	struct MeshMaterialCopies
	{
		std::vector<Ref<Material>> Materials;	// Per mesh material: the copy, or null
		Ref<Mesh> ForMesh;						// The mesh they were made for
		Ref<Material> Override;					// The material override in OverrideColor, or null
		Ref<Material> OverrideFor;				// The material override it was copied from

		MeshMaterialCopies() = default;
		MeshMaterialCopies(const MeshMaterialCopies&) {}
		MeshMaterialCopies(MeshMaterialCopies&&) = default;
		MeshMaterialCopies& operator=(const MeshMaterialCopies& other)
		{
			if (this != &other)
			{
				Materials.clear();
				ForMesh.reset();
				Override.reset();
				OverrideFor.reset();
			}
			return *this;
		}
		MeshMaterialCopies& operator=(MeshMaterialCopies&&) = default;
	};

	struct MeshRendererComponent
	{
		std::string MeshPath = "Builtin/Cube";
		std::string MaterialPath;	// Optional .bmat override for every submesh; empty = the mesh's own materials
		bool CastShadows = true;
		bool Visible = true;
		// Colors for some of the mesh's own materials, for this entity only (a goblin's skin): the mesh's
		// other materials, and other entities with the mesh, keep theirs. Unused while MaterialPath is set.
		std::vector<MeshMaterialColor> MaterialColors;
		static constexpr size_t MaxMaterialColors = 256;
		// This entity's color for its MaterialPath material (still multiplied by its texture); other
		// entities with that material keep theirs. Unused while MaterialPath is empty.
		std::optional<glm::vec4> OverrideColor;
		// Pieces of the model not drawn, for this entity only, by their names in the mesh (a glTF node's:
		// "Sword", "Helmet"); Mesh::GetPartName names each submesh. A name the mesh doesn't have is kept, so a
		// model edited later still hides its piece.
		std::vector<std::string> HiddenParts;
		static constexpr size_t MaxHiddenParts = 1024;

		// Runtime cache (not serialized)
		Ref<Mesh> RuntimeMesh;
		Ref<Material> RuntimeMaterial;
		std::string LoadedMeshPath;
		std::string LoadedMaterialPath;
		MeshMaterialCopies RuntimeMeshMaterials;
		// One per submesh, 1 for one HiddenParts hides; empty when nothing is hidden. Brought up to date as the
		// scene is drawn (Scene::UpdateHiddenParts).
		std::vector<uint8_t> RuntimeHiddenSubmeshes;
		std::vector<std::string> RuntimeHiddenPartsUsed;
		Ref<Mesh> RuntimeHiddenPartsMesh;

		bool IsPartHidden(std::string_view part) const
		{
			return std::find(HiddenParts.begin(), HiddenParts.end(), part) != HiddenParts.end();
		}

		// The color for a mesh material, if this entity gives it one.
		const glm::vec4* FindMaterialColor(std::string_view material) const
		{
			for (const MeshMaterialColor& entry : MaterialColors)
			{
				if (entry.Material == material)
					return &entry.Color;
			}
			return nullptr;
		}
	};

	// One copy a MeshInstancesComponent draws, placed relative to its entity.
	struct MeshInstance
	{
		glm::vec3 Position { 0.0f };
		glm::vec3 Rotation { 0.0f };	// Euler angles in radians (XYZ order), as TransformComponent's
		glm::vec3 Scale { 1.0f };

		glm::mat4 GetTransform() const;
		bool operator==(const MeshInstance&) const = default;
	};

	// Many copies of one mesh drawn by one entity: props, trees, a city's buildings. Each copy has its
	// own place; they share the mesh and material, and are culled one by one and drawn in instanced
	// batches. Copies are only drawn: they have no colliders and are picked as the entity.
	struct MeshInstancesComponent
	{
		std::string MeshPath = "Builtin/Cube";
		std::string MaterialPath;	// Optional .bmat for every copy; empty = the mesh's own materials
		bool CastShadows = true;
		bool Visible = true;
		std::vector<MeshInstance> Instances;
		static constexpr size_t MaxInstances = 1000000;

		// Runtime cache (not serialized)
		Ref<Mesh> RuntimeMesh;
		Ref<Material> RuntimeMaterial;
		std::string LoadedMeshPath;
		std::string LoadedMaterialPath;
	};

	class TerrainRenderData;

	// One of a terrain's texture layers (grass, rock, sand), painted on with the terrain's weights.
	struct TerrainLayer
	{
		std::string AlbedoPath;			// Optional image; without one the layer is its tint
		std::string NormalPath;			// Optional normal map
		glm::vec3 Tint { 1.0f };
		float TileSize = 4.0f;			// Meters one repeat of the textures covers
		float Roughness = 0.9f;
		float Metallic = 0.0f;
		float NormalStrength = 1.0f;

		bool operator==(const TerrainLayer&) const = default;
	};

	// A heightmap terrain: a square of ground 'Size' meters across, centered on the entity, its shape,
	// painted layers and holes in a .bterrain file (TerrainData). It draws in chunks, casts and takes
	// shadows, and collides as a static height field without a RigidBody.
	struct TerrainComponent
	{
		std::string TerrainPath;		// The .bterrain file; empty = a flat terrain that lives only while it runs
		float Size = 256.0f;			// Meters along each side
		std::vector<TerrainLayer> Layers { TerrainLayer { {}, {}, { 0.32f, 0.42f, 0.2f } } };
		bool CastShadows = true;
		bool Visible = true;
		bool Collision = true;
		static constexpr size_t MaxLayers = 8;
		static constexpr float MinSize = 1.0f;
		static constexpr float MaxSize = 100000.0f;

		// Meters between two height samples.
		float GetCellSize(uint32_t resolution) const { return Size / static_cast<float>(resolution); }

		// Runtime cache (not serialized). The data is the shared asset until a playing scene changes it;
		// that scene then works on its own copy (RuntimeDataOwner), so play never changes what the edited
		// scene shows or saves.
		Ref<TerrainData> RuntimeData;
		std::string LoadedTerrainPath;
		const void* RuntimeDataOwner = nullptr;
		Ref<TerrainRenderData> RuntimeRender;
	};

	class VoxelRenderData;

	// One of a voxel terrain's materials (grass, dirt, stone). A voxel's material number is its place in the
	// terrain's list counting from 1; 0 is air.
	struct VoxelMaterial
	{
		static constexpr size_t MaxMaterials = 255;
		static constexpr int MaxHits = 255;

		std::string Name;
		glm::vec3 Color { 1.0f };			// Tints the textures, or is the color without one
		std::string TopTexture;				// Optional image on surfaces facing up
		std::string SideTexture;			// On the sides; empty: the top's
		std::string BottomTexture;			// Underneath; empty: the sides'
		float Roughness = 0.9f;
		int Hits = 1;						// How many hits of damage break a voxel of it
		std::string DebrisMesh;				// Optional model its debris chunks are; empty: small cubes of its look

		bool operator==(const VoxelMaterial&) const = default;
	};

	// A voxel terrain: a box of voxels, each a material (or air) and how full it is, centered on the entity
	// across x and z with its bottom at the entity, VoxelSize meters a voxel. Its voxels are in a .bvoxel file
	// (VoxelData); without one it starts as a floor a quarter of its height deep, of the first material.
	// Drawn blocky (cubes) or smooth, in chunks rebuilt only where voxels change, and collides as static
	// triangles without a RigidBody. Scripts dig, fill and damage it.
	struct VoxelTerrainComponent
	{
		static constexpr float MinVoxelSize = 0.05f;
		static constexpr float MaxVoxelSize = 100.0f;
		static constexpr float MaxDebrisAmount = 16.0f;
		static constexpr float MinDebrisSize = 0.01f, MaxDebrisSize = 10.0f;
		static constexpr float MinDebrisLifetime = 0.1f, MaxDebrisLifetime = 60.0f;

		std::string VoxelPath;					// The .bvoxel file; empty = a grid that lives only while it runs
		glm::ivec3 Size = VoxelData::c_DefaultSize;	// Voxels along x, y and z without a file (a file has its own)
		float VoxelSize = 1.0f;					// Meters along each side of a voxel
		VoxelStyle Style = VoxelStyle::Blocky;
		std::vector<VoxelMaterial> Materials {
			VoxelMaterial { "Grass", { 0.36f, 0.55f, 0.24f }, {}, {}, {}, 0.9f, 1 },
			VoxelMaterial { "Dirt", { 0.45f, 0.32f, 0.2f }, {}, {}, {}, 0.95f, 1 },
			VoxelMaterial { "Stone", { 0.5f, 0.5f, 0.52f }, {}, {}, {}, 0.8f, 3 },
		};
		bool CastShadows = true;
		bool Visible = true;
		bool Collision = true;
		// While the game runs, the navmesh tiles under changed chunks bake again once digging pauses (in a
		// scene that has a navmesh). Off for a game whose agents don't walk on it.
		bool NavRebuild = true;
		// Debris while the game runs, when scripts dig voxels out: chunks for each voxel dug (0: none), how big
		// each is (meters across) and how long it lasts.
		float DebrisAmount = 0.0f;
		float DebrisSize = 0.25f;
		float DebrisLifetime = 4.0f;

		// The material behind a voxel material number, or null for air or a number past the list.
		const VoxelMaterial* GetMaterial(uint8_t number) const
		{
			return number >= 1 && number <= Materials.size() ? &Materials[number - 1] : nullptr;
		}
		// Where the grid's corner (0, 0, 0) is in the entity's space.
		glm::vec3 GetGridOrigin(glm::ivec3 size) const
		{
			return glm::vec3(-0.5f * static_cast<float>(size.x), 0.0f, -0.5f * static_cast<float>(size.z)) * VoxelSize;
		}

		// Runtime cache (not serialized). The data is the shared asset until a playing scene changes it;
		// that scene then works on its own copy (RuntimeDataOwner), so play never changes what the edited
		// scene shows or saves.
		Ref<VoxelData> RuntimeData;
		std::string LoadedVoxelPath;
		glm::ivec3 LoadedSize { 0 };
		const void* RuntimeDataOwner = nullptr;
		Ref<VoxelRenderData> RuntimeRender;
		std::vector<uint64_t> RuntimeNavVersions;	// Each chunk's voxel version the navmesh last caught up with
		std::vector<UUID> RuntimeDebrisEmitters;	// By material number: the emitter its debris comes from
		float RuntimeDebrisCarry = 0.0f;			// The part of a chunk the last dig's amount left over
	};

	enum class AnimatorParameterType : uint8_t
	{
		Number = 0,		// Any number (speed, direction)
		Flag,			// On or off (grounded)
		Trigger			// Set by a script, used up by the transition that takes it (jump)
	};

	const char* AnimatorParameterTypeToString(AnimatorParameterType type);
	std::optional<AnimatorParameterType> AnimatorParameterTypeFromString(std::string_view text);

	// A value an Animator's blend spaces and state machine read (speed, grounded, jump), set by scripts
	// while the game runs.
	struct AnimatorParameter
	{
		static constexpr size_t MaxParameters = 32;	// An Animator's
		static constexpr size_t MaxNameLength = 64;

		std::string Name;
		float Value = 0.0f;			// Its value when the game starts (and in the editor's preview); a flag: 0 or 1
		AnimatorParameterType Type = AnimatorParameterType::Number;

		bool operator==(const AnimatorParameter&) const = default;
	};

	// Plays the animation clips of the entity's skinned MeshRenderer mesh.
	struct AnimatorComponent
	{
		std::string Clip;			// The clip or blend space played when the game starts; empty = the mesh's first clip
		bool PlayOnStart = true;
		bool Loop = true;
		float Speed = 1.0f;			// Times as fast; -10 to 10, negative plays backward
		std::vector<AnimationLayer> Layers;	// Clips over the Animator's own, in order (at most AnimationLayer::MaxLayers)
		std::vector<AnimatorParameter> Parameters;
		std::vector<BlendSpace> BlendSpaces;
		// The state machine: with states, the Animator plays the start state and moves between states
		// by the transitions; Clip, Loop and Speed are then the states' (Speed still scales them all).
		std::vector<AnimationState> States;
		std::string StartState;		// Empty = the first state
		std::vector<AnimationTransition> Transitions;
		// Root motion: the root bone's movement in the clips moves (and turns) the entity instead of the
		// model, so feet don't slide. The model plays in place.
		bool RootMotion = false;
		std::string RootBone;			// Empty = the skeleton's first root bone
		bool RootMotionY = false;		// Up and down too (a jump that rises); otherwise only along the ground
		// Retargeting: other models whose clips also play on this one's skeleton (an animation pack made
		// for another character), their bones matched by name, or by BoneMap where names differ.
		static constexpr size_t MaxClipSources = 16;
		std::vector<std::string> ClipSources;	// Model asset paths
		std::vector<BoneMapping> BoneMap;
		// Inverse kinematics on the pose after the clips and layers: reaching, looking, feet on the ground.
		std::vector<IKChain> IK;
		// Foot placement lowers the hips (the skeleton's first root bone) as far as the lowest foot needs,
		// so a foot can reach ground below the one it stands on.
		bool IKLowerHips = false;

		// The state's place in States, or -1.
		int FindState(std::string_view name) const
		{
			for (size_t i = 0; i < States.size(); i++)
			{
				if (States[i].Name == name)
					return static_cast<int>(i);
			}
			return -1;
		}

		// The layer with this name, or null.
		AnimationLayer* FindLayer(std::string_view name)
		{
			for (AnimationLayer& layer : Layers)
			{
				if (layer.Name == name)
					return &layer;
			}
			return nullptr;
		}

		// The IK chain with this name, or null.
		IKChain* FindIK(std::string_view name)
		{
			for (IKChain& chain : IK)
			{
				if (chain.Name == name)
					return &chain;
			}
			return nullptr;
		}

		// Runtime state (not serialized)
		AnimationPlayer RuntimePlayer;
		Ref<Mesh> RuntimeMesh;						// The mesh RuntimePlayer's clips come from
		std::vector<glm::mat4> RuntimeSkinMatrices;	// The pose drawn; empty = the rest pose
		std::vector<JointPose> RuntimePose;			// Working space for the pose with its layers
		std::vector<glm::mat4> RuntimeModelMatrices;
		bool RuntimePreview = false;				// The editor plays it while the game isn't running
		// The clips it can play: the mesh's own, then those retargeted from ClipSources, and what they
		// were made from (AnimatorSystem::GetClips keeps them up to date).
		std::vector<Ref<AnimationClip>> RuntimeClips;
		uint64_t RuntimeClipsSkin = 0;				// The skin's MeshSkin::ID, 0 for none
		std::vector<std::string> RuntimeClipSourcesUsed;
		std::vector<BoneMapping> RuntimeBoneMapUsed;
		std::vector<Ref<Mesh>> RuntimeSourceMeshes;
		std::vector<float> RuntimeParameters;		// The parameters' values now, in Parameters' order
		int RuntimeState = -1;						// The state the machine is in, or -1 (none: a script played a clip)
		std::vector<Ref<const BlendSpaceMotion>> RuntimeBlendSpaces;	// BlendSpaces with their clips found (null: none)
		std::vector<BlendSpace> RuntimeBlendSpaceDefinitions;		// The BlendSpaces they were made from
		uint64_t RuntimeBlendSpacesSkin = 0;						// The MeshSkin::ID they were found in, 0 for none

		// The parameter's place in Parameters, or -1.
		int FindParameter(std::string_view name) const
		{
			for (size_t i = 0; i < Parameters.size(); i++)
			{
				if (Parameters[i].Name == name)
					return static_cast<int>(i);
			}
			return -1;
		}
	};

	// Walks the entity over the scene's navmesh to a destination, steering around walls and other
	// agents. It moves the entity's transform, so it suits an entity with no rigid body or a kinematic
	// one; physics would fight it on a dynamic body, so an agent there stands still (with a warning).
	struct NavAgentComponent
	{
		float Speed = 3.5f;				// Top speed, m/s
		float Acceleration = 8.0f;		// m/s²
		float Radius = 0.4f;			// Meters it keeps from other agents
		float Height = 1.8f;			// Meters
		float BaseOffset = 0.0f;		// The entity's origin above the ground, meters (half a capsule's height, say)
		float StoppingDistance = 0.1f;	// It arrives this close to its destination, meters
		float TurnSpeed = 720.0f;		// Degrees per second it turns to face where it walks; 0 = it doesn't turn
		bool AvoidOthers = true;		// Steers around other agents

		static constexpr float MaxSpeed = 100.0f;
		static constexpr float MinAcceleration = 0.1f, MaxAcceleration = 1000.0f;
		static constexpr float MinRadius = 0.05f, MaxRadius = 5.0f;
		static constexpr float MinHeight = 0.1f, MaxHeight = 20.0f;
		static constexpr float MaxBaseOffset = 20.0f;	// Either way
		static constexpr float MinStoppingDistance = 0.01f, MaxStoppingDistance = 100.0f;
		static constexpr float MaxTurnSpeed = 10000.0f;

		// Holds every value to its range (and a NaN to its default), as a loaded or edited agent needs.
		void Clamp();

		// Runtime state (not serialized)
		std::optional<glm::vec3> RuntimeDestination;	// Where it's walking; none = it stands
		bool RuntimeDestinationChanged = false;			// Not yet handed to the navigation update
		glm::vec3 RuntimeVelocity { 0.0f };				// m/s, as of the last navigation update
	};

	// A jump, drop or ladder agents may take between two places on the navmesh that aren't walkably
	// connected. It starts at the entity's position and ends at End; both ends go on the ground, each
	// within half a meter (past the agents' radius) of the navmesh's edge. It's baked into the navmesh,
	// so a change shows after the next bake.
	struct NavLinkComponent
	{
		glm::vec3 End { 0.0f, 0.0f, -2.0f };	// In the entity's own space
		bool TwoWay = true;						// Agents also cross from End to the start
		NavLinkKind Kind = NavLinkKind::Jump;

		static constexpr float MaxLength = NavMesh::TileSize;	// Meters, start to end in the world

		// Holds End to MaxLength from the start (and a NaN to the default), as a loaded or edited link needs.
		void Clamp();
	};

	// Puts the entity on one of its parent's bones: its parent's skinned model (a Mesh Renderer, posed by an
	// Animator if it has one) carries it, and the entity's own Transform is its place on the bone, so a sword
	// set once in the editor stays in the hand through every clip. Without a skinned parent, or with a bone
	// the model doesn't have, the entity sits under its parent as if it had no attachment.
	struct BoneAttachmentComponent
	{
		std::string Bone;	// The bone's name in the parent's model ("RightHand")
	};

	enum class ProjectionType : uint8_t
	{
		Perspective = 0,
		Orthographic,
	};

	struct CameraComponent
	{
		ProjectionType Projection = ProjectionType::Perspective;
		float FieldOfView = glm::radians(60.0f);	// Vertical, radians
		float OrthographicSize = 10.0f;				// Vertical extent in world units
		float NearClip = 0.1f;
		float FarClip = 1000.0f;
		bool Primary = true;
		// A texture a script made (its name or "Runtime/Textures/<name>.png"): during play the camera draws
		// its view into it every frame (a minimap, a security screen, a mirror) and never into the game's
		// view, so it's never the primary camera. Empty: an ordinary camera.
		std::string TargetTexture;

		glm::mat4 GetProjection(float aspectRatio) const;
	};

	// One full-screen effect: a screen shader (a .bshader with shader_type screen) and the values it gives
	// the shader's settings. Without a shader that compiled, it does nothing.
	struct ScreenEffect
	{
		bool Enabled = true;
		ShaderParameters Parameters { CustomShaderKind::Screen };
	};

	// On a camera: effects that run in order over what the camera draws (the game's view, or the texture it
	// draws into), after the world's sprites and text and before the editor's overlays and the game's UI.
	// The editor's scene view runs the primary camera's too, unless its Screen Effects toggle hides them.
	struct ScreenEffectsComponent
	{
		static constexpr size_t MaxEffects = 16;
		std::vector<ScreenEffect> Effects;
	};

	// Makes the entity's Camera a 2D camera (it's added with one): always orthographic, looking down -Z,
	// with zoom, pixel-perfect sizing, following an entity and staying inside limits. The Camera's
	// OrthographicSize is the view's height at zoom 1. Scene::GetPrimaryCamera works out its view.
	struct Camera2DComponent
	{
		float Zoom = 1.0f;					// Above 1 is closer: the view is OrthographicSize / Zoom high
		// Pixel perfect: each sprite pixel (at PixelsPerUnit) is drawn as a whole number of screen pixels,
		// as large as fits the view's height, and the camera moves in whole screen pixels, so pixel art
		// stays sharp and doesn't shimmer. Use it with Nearest sprites of the same PixelsPerUnit.
		bool PixelPerfect = false;
		float PixelsPerUnit = 100.0f;
		// Follow: during play the camera moves to the entity's position (plus FollowOffset) on X and Y.
		// FollowSmoothing is a time in seconds: after it, about two thirds of the gap is closed; 0 sticks to it.
		UUID Follow = 0;
		glm::vec2 FollowOffset { 0.0f };
		float FollowSmoothing = 0.0f;
		// Limits: the view stays inside this rectangle (world X and Y), centered when it's larger.
		bool UseLimits = false;
		glm::vec2 LimitMin { -10.0f, -10.0f };
		glm::vec2 LimitMax { 10.0f, 10.0f };
	};

	// How a sprite fills its size.
	enum class SpriteDrawMode : uint8_t
	{
		Simple = 0,		// The image (or its region) at PixelsPerUnit, scaled with the entity
		Sliced,			// Nine-slice: the corners (Border) keep their size and the middle stretches to Size
	};

	// A 2D image in the entity's X-Y plane (facing +Z), drawn after the 3D scene's lighting and tone
	// mapping, so its colors are exactly the image's (pixel art stays exact), and sorted by
	// SortingLayer, then OrderInLayer, then distance. Its size is its pixels / PixelsPerUnit.
	struct SpriteRendererComponent
	{
		std::string TexturePath;			// An image in the assets; empty = a one-unit square of Color
		glm::vec4 Color { 1.0f };			// sRGB with alpha; multiplies the image
		// The part of the image shown, in pixels from its top-left: x, y, width, height. A width or
		// height of 0 shows the whole image (a sprite sheet's cell, or an atlas region, otherwise).
		glm::vec4 Region { 0.0f };
		glm::vec2 Pivot { 0.5f, 0.5f };		// The point of the sprite at the entity's position: 0,0 bottom-left
		float PixelsPerUnit = 100.0f;		// Image pixels in one world unit
		bool FlipX = false;
		bool FlipY = false;
		TextureFilter Filter = TextureFilter::Linear;	// Nearest keeps pixel art sharp
		int SortingLayer = 0;				// Higher layers draw over lower ones
		int OrderInLayer = 0;				// Within a layer, higher draws over lower
		SpriteDrawMode DrawMode = SpriteDrawMode::Simple;
		glm::vec2 Size { 1.0f };			// Sliced: the size in world units
		glm::vec4 Border { 0.0f };			// Sliced: the corners' size in image pixels: left, top, right, bottom
		bool Visible = true;
		// A custom sprite shader (.bshader, shader_type sprite) and its settings' values: its vertex() moves
		// the corners, its fragment() changes the color. Saved with the scene (docs/Shaders.md).
		ShaderParameters Shader { CustomShaderKind::Sprite };

		// Runtime cache (not serialized)
		Ref<Texture2D> RuntimeTexture;
		std::string LoadedTexturePath;
	};

	// Plays the clips of a sprite frames set (.bspriteframes) on the entity's SpriteRenderer: while it
	// has a frame to show, the sprite draws that frame's image (or sheet cell) instead of its own Texture
	// and Region; its color, pivot, pixels per unit, flips and sorting still apply. It plays while the
	// game runs, and in the editor while Preview is on; otherwise the editor shows its start frame.
	struct SpriteAnimatorComponent
	{
		static constexpr float MaxSpeed = 10.0f;

		std::string FramesPath;
		std::string Clip;			// Played (or shown) when the game starts; empty = the set's first clip
		int StartFrame = 0;			// The frame it starts on, and the one the editor shows
		bool PlayOnStart = true;	// Off: it shows the start frame, still, until a script plays a clip
		float Speed = 1.0f;			// Times as fast, -10 to 10; negative plays backward

		// Runtime state (not serialized)
		Ref<SpriteFrames> RuntimeFrames;
		std::string LoadedFramesPath;
		uint64_t RuntimeFramesVersion = 0;
		int RuntimeClip = -1;						// The clip shown, in RuntimeFrames' list, or -1
		std::string RuntimeClipName;				// Its name, to find it again when the set is edited
		SpriteAnimation::PlayState RuntimeState;
		bool RuntimeStarted = false;				// The game's start (or the preview) chose its clip
		bool RuntimePreview = false;				// The editor plays it while the game isn't running
		Ref<Texture2D> RuntimeTexture;				// The shown frame's image
		std::string RuntimeTexturePath;
	};

	struct TweenProperty;		// Scene/Tweens.h

	// Plays a keyframed animation (.btimeline) on its entity and the entities under it: each track names
	// its entity by a path of child names from this one. In the game only; the editor's Animation
	// workspace previews it.
	struct TimelineComponent
	{
		static constexpr float MaxSpeed = 10.0f;

		std::string TimelinePath;
		bool PlayOnStart = true;	// Off: it waits, at its start, for a script to play it
		float Speed = 1.0f;			// Times as fast, 0 to 10

		// Runtime state (not serialized)
		Ref<Timeline> RuntimeTimeline;
		std::string LoadedTimelinePath;
		float RuntimeTime = 0.0f;			// Seconds into the timeline
		bool RuntimePlaying = false;
		bool RuntimeStarted = false;		// The game's start has played it (when PlayOnStart) or not
		bool RuntimeFromKeyTime = false;	// Keys at RuntimeTime itself fire on the next step (it started or jumped there)
		bool RuntimeApplyOnce = false;		// Its values go out on the next step even when it isn't playing (it jumped)
		uint64_t RuntimeVersion = 0;		// RuntimeTimeline's version the caches below were made for
		std::vector<const TweenProperty*> RuntimeProperties;	// Each track's property, or null
		std::vector<uint8_t> RuntimeWarned;	// Each track whose problem was logged, so it's logged once
	};

	struct TileMapDrawCache;	// Scene/TileMapSystem.h

	// A grid of tiles from a tileset (.btileset) in the entity's X-Y plane: cell (0, 0)'s bottom-left
	// corner is at the entity's position, with x to the right and y up. It's drawn with the sprites, as
	// one batch, and its tileset's solid tiles collide with 2D bodies. Each layer of a level is its own
	// TileMap (sorted like sprites); they can share a tileset.
	struct TileMapComponent
	{
		static constexpr float MinCellSize = 0.001f, MaxCellSize = 10000.0f;

		std::string TileSetPath;
		glm::vec2 CellSize { 1.0f };		// World units per cell, before the entity's scale
		glm::vec4 Color { 1.0f };			// sRGB with alpha; multiplies every tile
		int SortingLayer = 0;				// Like a sprite's: higher layers draw over lower ones
		int OrderInLayer = 0;
		bool Visible = true;
		// Its solid tiles collide with 2D bodies: as a static body, or as the entity's RigidBody2D when it
		// has one (for friction, bounce, a trigger, or a moving platform).
		bool Collision = true;
		TileCells Cells;

		// Runtime cache (not serialized)
		Ref<TileSet> RuntimeTileSet;
		std::string LoadedTileSetPath;
		Ref<Texture2D> RuntimeTexture;
		std::string LoadedTexturePath;
		ComponentCache<TileMapDrawCache> RuntimeDrawCache;
	};

	// Shines along the entity's forward direction (-Z).
	struct DirectionalLightComponent
	{
		glm::vec3 Color { 1.0f };
		float Intensity = 3.0f;
		bool CastShadows = true;
	};

	struct PointLightComponent
	{
		glm::vec3 Color { 1.0f };
		float Intensity = 10.0f;
		float Range = 10.0f;
	};

	// Shines along the entity's forward direction (-Z).
	struct SpotLightComponent
	{
		glm::vec3 Color { 1.0f };
		float Intensity = 10.0f;
		float Range = 10.0f;
		float InnerAngle = glm::radians(20.0f);
		float OuterAngle = glm::radians(30.0f);
	};

	// Light from a shape with a size: soft light, and highlights in its shape. Rectangles and disks shine
	// along the entity's forward (-Z), both ways when TwoSided; spheres and tubes shine all round. Sizes
	// are in meters and lie along the entity's X (width, a tube's length) and Y (height); its scale
	// doesn't change them.
	struct AreaLightComponent
	{
		AreaLightShape Shape = AreaLightShape::Rectangle;
		glm::vec3 Color { 1.0f };
		float Intensity = 10.0f;	// From far away, as bright straight in front as a point light of this intensity
		float Range = 10.0f;
		float Width = 1.0f;			// Rectangle
		float Height = 0.5f;		// Rectangle
		float Radius = 0.25f;		// Disk, sphere, tube
		float Length = 1.0f;		// Tube: its straight part
		bool TwoSided = false;		// Rectangle, disk
		bool CastShadows = true;
	};

	// Baked global illumination: a box filled with light probes that, once baked, light everything inside
	// it with the light bouncing off the surfaces around (and the sky, where it's seen). The box is Size
	// along the entity's axes, times its scale. The bake (GIBake.h) keeps the probes in the scene's .bgi
	// file; moving or resizing the box after baking leaves them where they were baked until the next bake.
	struct GIVolumeComponent
	{
		static constexpr uint32_t c_MaxBounces = 4;

		glm::vec3 Size { 10.0f, 4.0f, 10.0f };	// Meters
		float ProbeSpacing = 1.5f;				// Meters between probes (further apart in a big box: 64 at most per axis)
		uint32_t Bounces = 3;					// Times light bounces off surfaces, 1 to c_MaxBounces
		float Intensity = 1.0f;
		float Fade = 0.5f;						// Meters outside the box over which it blends into the sky's light
	};

	// A box whose surfaces reflect what Bake GI saw from the entity's position (the box's middle), in
	// place of the sky: a room's shiny floor shows the room. Baked with the GI Volumes, after their light.
	struct ReflectionProbeComponent
	{
		static constexpr uint32_t c_Resolution = 128;	// Texels across each face of the baked view

		glm::vec3 Size { 10.0f, 4.0f, 10.0f };	// Meters
		bool BoxProjection = true;				// Reflections line up with the box's walls (for a room), not as if far away
		float Intensity = 1.0f;
		float Fade = 0.5f;						// Meters outside the box over which it blends into the reflections around it
	};

	// Environment lighting and background. An empty EnvironmentPath uses the procedural sky.
	struct SkyLightComponent
	{
		std::string EnvironmentPath;	// Equirectangular .hdr, e.g. from polyhaven.com
		float Intensity = 1.0f;
		float Rotation = 0.0f;			// Radians around +Y
		float SkyboxBlur = 0.0f;
		ProceduralSkySettings Sky;

		// Runtime cache (not serialized)
		Ref<Environment> RuntimeEnvironment;
		std::string LoadedEnvironmentPath;
		ProceduralSkySettings LoadedSky;
	};

	// -------------------------------------------------------------------------
	// Physics
	// -------------------------------------------------------------------------

	enum class RigidBodyType : uint8_t
	{
		Static = 0,
		Dynamic,
		Kinematic,
	};

	struct RigidBodyComponent
	{
		RigidBodyType Type = RigidBodyType::Dynamic;
		float Mass = 1.0f;
		float LinearDamping = 0.05f;
		float AngularDamping = 0.05f;
		float GravityScale = 1.0f;
		float Friction = 0.5f;
		float Restitution = 0.0f;
		bool IsTrigger = false;		// Detects overlaps without colliding
		bool LockRotationX = false;
		bool LockRotationY = false;
		bool LockRotationZ = false;
		bool ContinuousCollision = false;

		// Runtime (not serialized)
		uint32_t RuntimeBodyID = 0xFFFFFFFF;
	};

	struct BoxColliderComponent
	{
		glm::vec3 HalfExtents { 0.5f };
		glm::vec3 Offset { 0.0f };
	};

	struct SphereColliderComponent
	{
		float Radius = 0.5f;
		glm::vec3 Offset { 0.0f };
	};

	// Capsule along the local Y axis. Total height = 2 * (HalfHeight + Radius).
	struct CapsuleColliderComponent
	{
		float Radius = 0.5f;
		float HalfHeight = 0.5f;
		glm::vec3 Offset { 0.0f };
	};

	// Triangle-mesh collider built from the entity's MeshRenderer. Static bodies only.
	struct MeshColliderComponent
	{
		bool UseMeshRenderer = true;
	};

	enum class JointType : uint8_t
	{
		Fixed = 0,	// Holds the two bodies together as they started
		Hinge,		// Turns about Axis (a door, a wheel, a lever), optionally between two angles
		Ball,		// Turns any way about Anchor (a shoulder, a chain link), optionally within a cone
		Slider,		// Slides along Axis (a drawer, a piston), optionally between two positions
		Distance,	// Keeps the anchors exactly Length apart (a rod)
		Spring,		// Pulls the anchors back toward Length apart, springing
		Rope		// Keeps the anchors at most Length apart, slack when closer
	};

	enum class JointMotor : uint8_t
	{
		Off = 0,
		Velocity,	// Hinge: turns at MotorTarget degrees a second. Slider: moves at MotorTarget m/s
		Position	// Hinge: turns to MotorTarget degrees. Slider: moves to MotorTarget meters
	};

	// Joins this entity's RigidBody to another entity's (ConnectedEntity), or to the world when there is
	// none. The joint is made when play starts, from where the bodies are then: angles and slider
	// positions count from that pose. Hinge, Ball and Slider joints turn or slide about Anchor; Distance,
	// Spring and Rope joints join Anchor to ConnectedAnchor.
	struct JointComponent
	{
		static constexpr float MaxForce = 1.0e9f;	// Newtons or newton-meters, for motors and breaking

		JointType Type = JointType::Hinge;
		UUID ConnectedEntity = 0;			// The other body; 0 or gone: the world
		glm::vec3 Anchor { 0.0f };			// In this entity's local space
		glm::vec3 Axis { 0.0f, 1.0f, 0.0f };	// In this entity's local space: Hinge's turning axis, Slider's direction, Ball's twist axis
		glm::vec3 ConnectedAnchor { 0.0f };	// Distance, Spring, Rope: in ConnectedEntity's local space, or the world's when there is none
		bool CollideConnected = false;		// Whether the two joined bodies still collide with each other

		bool UseLimits = false;
		float MinAngle = -90.0f;			// Hinge, degrees from the starting pose, -180 to 0
		float MaxAngle = 90.0f;				// Hinge, 0 to 180
		float MinPosition = -1.0f;			// Slider, meters from the starting pose, 0 or less
		float MaxPosition = 1.0f;			// Slider, 0 or more
		float SwingLimit = 45.0f;			// Ball, degrees the twist axis may lean from where it started, 0 to 180
		float TwistLimit = 45.0f;			// Ball, degrees it may turn about the twist axis either way, 0 to 180

		bool AutoLength = true;				// Distance, Spring, Rope: Length is the anchors' distance when play starts
		float Length = 1.0f;				// Meters
		float SpringFrequency = 2.0f;		// Spring: how fast it springs back, in hertz (0.1 to 100)
		float SpringDamping = 0.2f;			// Spring: 0 bounces on, 1 settles without bouncing

		JointMotor Motor = JointMotor::Off;	// Hinge and Slider
		float MotorTarget = 0.0f;			// Degrees (a second) or meters (a second), as Motor says
		float MotorMaxForce = 1000.0f;		// Newton-meters (Hinge) or newtons (Slider) the motor may use

		float BreakForce = 0.0f;			// Newtons that break the joint; 0: it never breaks
		float BreakTorque = 0.0f;			// Newton-meters that break it; 0: never

		// Runtime (not serialized)
		bool RuntimeBroken = false;			// It broke this play
	};

	// A capsule that walks through the 3D world without tipping over: a player or an NPC. Scripts set its
	// velocity (how fast and which way it walks, and up for a jump); each physics step it falls with
	// gravity, slides along walls, steps up stairs and curbs up to StepHeight, walks slopes up to
	// MaxSlope (and slides down steeper ones), keeps to the ground walking down them, and rides what it
	// stands on. It pushes dynamic bodies, triggers notice it and raycasts hit it. The capsule is sized by
	// the entity's scale and never turns: the entity's rotation stays the scripts'. A RigidBody and
	// colliders on the same entity are ignored while it has one.
	struct CharacterControllerComponent
	{
		float Radius = 0.3f;					// Meters
		float Height = 1.8f;					// Meters, of the whole capsule; at least twice Radius
		glm::vec3 Offset { 0.0f, 0.9f, 0.0f };	// The capsule's middle from the entity's origin: feet at the origin
		float MaxSlope = 45.0f;					// Degrees: steeper ground can't be walked up, and it slides down
		float StepHeight = 0.3f;				// Meters it steps up onto and down from without leaving the ground
		float GravityScale = 1.0f;
		float Mass = 70.0f;						// Kilograms: how hard it presses on what it stands on
		float PushStrength = 100.0f;			// Newtons it pushes dynamic bodies with; 0 pushes nothing

		// Runtime (not serialized)
		glm::vec3 RuntimeVelocity { 0.0f };		// What scripts set, not counting what it stands on; physics adds gravity
		glm::vec3 RuntimeActualVelocity { 0.0f };	// How it really moved in the last physics step
		bool RuntimeGrounded = false;			// On ground it can walk on
		bool RuntimeOnSteepSlope = false;		// On ground too steep to walk on, sliding down
		glm::vec3 RuntimeGroundNormal { 0.0f, 1.0f, 0.0f };
		UUID RuntimeGroundEntity = 0;
	};

	// Physics moves a skinned model's skeleton: each part in Bones is a body (a capsule or a sphere)
	// joined to the part above it, and bones without a part move with the part above them. Needs a
	// skinned MeshRenderer and an Animator on the same entity. Turned on in the game (Active), the parts
	// start from the pose shown, moving as it was; turned off, the model blends back to its animation.
	// The entity itself stays where it is.
	struct RagdollComponent
	{
		std::vector<RagdollBone> Bones;		// At most RagdollBone::MaxBones
		bool Active = false;				// Physics moves the skeleton (in the game)
		float Mass = 70.0f;					// Kilograms, shared by the parts' MassShare
		float BlendTime = 0.3f;				// Seconds back to the animation when it's turned off
		float Friction = 0.6f;
		float LinearDamping = 0.05f;
		float AngularDamping = 0.4f;
		bool BodiesCollide = false;			// Whether the parts collide with the entity's own RigidBody

		// Runtime (not serialized)
		bool RuntimeRagdoll = false;		// Its bodies are in the physics world
		float RuntimeBlend = 0.0f;			// Seconds of blending back left
		std::vector<glm::mat4> RuntimeBlendFrom;	// The joints' model matrices when it was turned off
		std::vector<glm::mat4> RuntimePartOffsets;	// Each part's bone in its body's space
		std::vector<std::pair<int, glm::vec3>> RuntimeImpulses;	// Pushes given before the bodies were made (part, or -1: all)
		std::vector<glm::mat4> RuntimeLastModel;	// The pose shown last frame and where, to start parts moving
		glm::mat4 RuntimeLastWorld { 1.0f };
		float RuntimeLastSeconds = 0.0f;
	};

	const char* JointTypeToString(JointType type);
	std::optional<JointType> JointTypeFromString(std::string_view text);
	const char* JointMotorToString(JointMotor motor);
	std::optional<JointMotor> JointMotorFromString(std::string_view text);

	// 2D physics (Box2D): bodies move on the X-Y plane and turn around Z; the entity's Z, X and Y
	// rotation and its scale are kept. A body needs a 2D collider on the same entity. 2D and 3D bodies
	// live in separate worlds and don't touch each other; gravity is the scene's Gravity on X and Y.
	struct RigidBody2DComponent
	{
		RigidBodyType Type = RigidBodyType::Dynamic;
		float Mass = 1.0f;					// Kilograms, for dynamic bodies
		float LinearDamping = 0.0f;
		float AngularDamping = 0.05f;
		float GravityScale = 1.0f;
		float Friction = 0.6f;
		float Restitution = 0.0f;			// Bounciness: 0 stops dead, 1 bounces back as fast
		bool IsTrigger = false;				// Detects overlaps without colliding
		bool FixedRotation = false;			// Never turns (platformer characters)
		bool ContinuousCollision = false;	// For fast, small bodies that could pass through thin ones
		// Its colliders (or tiles) are one-way platforms: other bodies land on top (the entity's up, +Y)
		// and pass through them from below and the sides.
		bool OneWay = false;
	};

	// The 2D colliders: their sizes are in the entity's own units (scaled with it on X and Y), and
	// Offset moves them from the entity's position, also in its own units.
	struct BoxCollider2DComponent
	{
		glm::vec2 HalfExtents { 0.5f };
		glm::vec2 Offset { 0.0f };
	};

	struct CircleCollider2DComponent
	{
		float Radius = 0.5f;
		glm::vec2 Offset { 0.0f };
	};

	// Upright along Y: 2 * (HalfHeight + Radius) tall.
	struct CapsuleCollider2DComponent
	{
		float Radius = 0.25f;
		float HalfHeight = 0.25f;
		glm::vec2 Offset { 0.0f };
	};

	// -------------------------------------------------------------------------
	// Scripting and audio
	// -------------------------------------------------------------------------

	// A Python class (subclass of bellows.Script) attached to the entity.
	struct ScriptComponent
	{
		std::string ScriptPath;		// Project-relative .py file, e.g. "Scripts/Player.py"
		std::string ClassName;		// Class inside the module; empty = first bellows.Script subclass
		std::map<std::string, ScriptFieldValue> Fields;	// Overrides of the class's exposed fields
		bool RunWhilePaused = false;	// Keeps updating while the game is paused (pause menus, their animations)
	};

	struct AudioSourceComponent
	{
		std::string ClipPath;		// .wav / .mp3 / .flac / .ogg
		float Volume = 1.0f;
		float Pitch = 1.0f;
		bool Loop = false;
		bool PlayOnStart = false;
		bool Spatial = true;
		float MinDistance = 1.0f;
		float MaxDistance = 50.0f;
		std::string Bus = "Effects";	// "Master", "Music" or "Effects" (see AudioEngine)
	};

	struct AudioListenerComponent
	{
		bool Active = true;
	};

	// Text drawn with a font's distance-field atlas, crisp at any size. In the world, the text's box is
	// centered on the entity, lies in its XY plane (readable from +Z) and follows its transform, or
	// turns to face the camera. Inside a UI canvas it is screen text: Size is in reference pixels and the
	// box is the entity's UI rectangle (BoxSize and FaceCamera are not used).
	struct TextComponent
	{
		// A good starting size for screen text, in reference pixels (the editor uses it for new labels).
		static constexpr float DefaultScreenSize = 32.0f;

		std::string Text = "Text";
		std::string FontPath;			// A .ttf or .otf in the assets; empty = the built-in Inter
		float Size = 0.5f;				// One em, in meters (the height of a line is about 1.2 em)
		glm::vec4 Color { 1.0f };		// sRGB, with alpha
		TextAlignment Alignment = TextAlignment::Center;
		TextVerticalAlignment VerticalAlignment = TextVerticalAlignment::Middle;
		glm::vec2 BoxSize { 0.0f };		// Meters; 0 = sized to the text (no wrapping in that direction)
		bool Wrap = true;
		TextOverflow Overflow = TextOverflow::Visible;
		float LineSpacing = 1.0f;		// A multiple of the font's line height
		float OutlineWidth = 0.0f;		// Ems, up to 0.1
		glm::vec4 OutlineColor { 0.0f, 0.0f, 0.0f, 1.0f };
		bool FaceCamera = false;		// Always turned toward the camera (a label over a character's head)
		// Screen text only: take the color from the canvas's theme (its widget's state, or the theme's text
		// color) instead of Color. The editor's UI templates turn it on.
		bool ThemeColor = false;
		// Screen text only: the theme's text style (Title, Heading, Body, Caption) gives its size and font
		// (and, with ThemeColor, its color, outside a widget) in place of Size and FontPath. None: its own.
		UITextStyleKind Style = UITextStyleKind::None;
		bool Visible = true;
		// Godot-style tags ([b], [color=red], [url], [wave]...) shape the text; off, brackets show as typed.
		bool Rich = false;
		// Rich text's bold and italic faces of FontPath's family. Empty: a file beside it named like it
		// (Lato-Regular.ttf's Lato-Bold.ttf), Inter's for the built-in font, or FontPath itself.
		std::string BoldFontPath;
		std::string ItalicFontPath;
		std::string BoldItalicFontPath;
		int VisibleCharacters = -1;		// Characters shown from the start (a typewriter); -1 for all
		float TypingSpeed = 0.0f;		// Characters a second VisibleCharacters grows by while the game runs; 0 for none

		// The size and font it's drawn with: its theme style's on a canvas, otherwise its own.
		float GetDrawnSize() const { return RuntimeStyleSize > 0.0f ? RuntimeStyleSize : Size; }
		const std::string& GetDrawnFontPath() const { return RuntimeStyleSize > 0.0f ? RuntimeStyleFont : FontPath; }

		// Runtime cache (not serialized)
		Ref<Font> RuntimeFont;
		std::string LoadedFontPath;
		float RuntimeStyleSize = 0.0f;			// From the canvas's theme at the last UI layout; 0 when not styled
		std::string RuntimeStyleFont;
		glm::vec4 RuntimeStyleColor { 1.0f };
		TextLayout RuntimeLayout;
		uint64_t RuntimeLayoutKey = 0;
		// Rich text (and plain text shown a character at a time) is drawn from these.
		RichText RuntimeRich;
		RichTextLayout RuntimeRichLayout;
		uint64_t RuntimeRichKey = 0;
		std::vector<Ref<Font>> RuntimeRichFonts;	// (family + 1) * 4 + face; family -1 is its own
		uint64_t RuntimeRichFontsKey = 0;
		std::vector<Ref<Texture2D>> RuntimeRichImages;	// One per RuntimeRich.Images, loaded once per text (a missing one stays empty)
		uint64_t RuntimeRichImagesKey = 0;
		// Screen text: how much bigger the player's text size makes it, in reference pixels, for the last two
		// widths it was measured at (a layout and the text's own placement can ask at different widths).
		glm::vec2 RuntimeTextGrowth[2] {};
		uint64_t RuntimeTextGrowthKey[2] {};
		float RuntimeTyped = 0.0f;					// Characters typed so far, with the part of the next one
		glm::mat4 RuntimeWorldTransform { 1.0f };	// World text: layout to world, as last drawn (for clicking links)

		// Whether it's drawn through the rich text path.
		bool UsesRichLayout() const { return Rich || VisibleCharacters >= 0; }
	};

	enum class ParticleShape : uint8_t
	{
		Point = 0,	// Every particle starts at the entity
		Sphere,		// Anywhere inside a sphere of radius ShapeSize.x
		Box,		// Anywhere inside a box of half extents ShapeSize
		Ring,		// On a circle of radius ShapeSize.x around the entity's +Y (a portal's rim, a shockwave)
		Line,		// Anywhere on a line ShapeSize.x long along the entity's X (a slash, a beam's length)
	};

	// Which way a particle's quad faces.
	enum class ParticleFacing : uint8_t
	{
		Camera = 0,	// Toward the camera, turned by its rotation (sparks, smoke, glows)
		Stretched,	// Stretched along the way it moves, longer the faster it goes (streaks, rain, sparks that trail)
		Flat,		// Lying flat across the emitter's +Y, turned by its rotation (ground rings, shockwaves, ripples)
	};

	// A key on a curve over a particle's life: at 'Time' (0 when born, 1 when it dies), 'Value'.
	struct ParticleCurveKey
	{
		float Time = 0.0f;
		float Value = 1.0f;

		bool operator==(const ParticleCurveKey&) const = default;
	};

	// A key on a color gradient over a particle's life.
	struct ParticleColorKey
	{
		float Time = 0.0f;
		glm::vec4 Color { 1.0f };

		bool operator==(const ParticleColorKey&) const = default;
	};

	enum class ParticleBlend : uint8_t
	{
		Additive = 0,	// Adds light: fire, sparks, magic. Order doesn't matter and it blooms.
		Alpha,			// Covers what's behind: smoke, dust, leaves
	};

	// One live particle. Position and velocity are in world space, or in the emitter's local space
	// when it isn't WorldSpace.
	struct Particle
	{
		glm::vec3 Position { 0.0f };
		glm::vec3 Velocity { 0.0f };	// m/s
		float Age = 0.0f;				// Seconds since it was born
		float Lifetime = 1.0f;			// Seconds it lives
		float Rotation = 0.0f;			// Radians, around the way the quad faces
		float Spin = 0.0f;				// Radians per second
		float Random = 0.0f;			// 0-1, its own: picks its flipbook start frame
		uint32_t Serial = 0;			// Its number in birth order: a particle_draw shader's INDEX
		// Mesh particles (debris)
		glm::vec3 PreviousPosition { 0.0f };	// Where it was before the last step: collisions sweep from there
		glm::quat Orientation { 1.0f, 0.0f, 0.0f, 0.0f };
		glm::vec3 AngularVelocity { 0.0f };		// Radians per second about each world axis
		uint16_t Mesh = 0;				// Which of the emitter's Meshes, or which part of a model's parts
		bool Resting = false;			// Came to rest on something: stays put until it dies
		bool Landed = false;			// Has hit something hard enough for its landing effects (once)
		// Light collisions: where a resting chunk touches, and how it turns to lie on its flattest side.
		glm::vec3 RestPoint { 0.0f };
		glm::vec3 RestNormal { 0.0f, 1.0f, 0.0f };
		glm::quat RestOrientation { 1.0f, 0.0f, 0.0f, 0.0f };
		uint64_t Body = 0;				// Full collision: its rigid body (0: none yet)
	};

	// How an emitter's particles look.
	enum class ParticleLook : uint8_t
	{
		Sprite = 0,	// Flat pictures (Facing, Texture): fire, smoke, sparks
		Mesh,		// 3D models that tumble (Meshes): rock chunks, splinters, shell casings
	};

	// How mesh particles meet the scene's colliders (while the game plays).
	enum class ParticleCollision : uint8_t
	{
		None = 0,	// They pass through everything
		Light,		// They bounce off colliders and come to rest, but push nothing (hundreds at once)
		Full,		// Each is a rigid body: they pile up and push light bodies (up to MaxRigidChunks)
	};

	// Sends out particles from the entity (see ParticleSystem). New particles leave in a cone around
	// the entity's local +Y, or away from its center (Outward).
	struct ParticleEmitterComponent
	{
		bool PlayOnStart = true;
		bool Looping = true;
		float Duration = 5.0f;			// Seconds one cycle lasts (a burst starts each)
		float Rate = 20.0f;				// Particles per second while playing
		uint32_t Burst = 0;				// Particles sent at once when a cycle starts
		uint32_t MaxParticles = 1000;	// Alive at once; more aren't born

		float Lifetime = 2.0f;			// Seconds
		float LifetimeVariation = 0.25f;	// 0-1: each particle's lifetime varies this share either way
		float Speed = 2.0f;				// m/s
		float SpeedVariation = 0.25f;	// 0-1, like LifetimeVariation
		float SpreadAngle = 25.0f;		// Degrees from +Y: 0 a straight line, 180 every way
		bool Outward = false;			// Leave away from the entity's center instead (bursts, rings that expand); SpreadAngle tilts it

		ParticleShape Shape = ParticleShape::Point;
		glm::vec3 ShapeSize { 0.5f };	// Sphere: x is the radius; Box: half extents (meters)

		float GravityScale = 0.0f;		// How much the scene's gravity pulls them (0 none, 1 full)
		float Drag = 0.0f;				// Slows them by this share per second (air resistance)
		float NoiseStrength = 0.0f;		// m/s² of swirling push (magic wisps, embers, smoke that curls)
		float NoiseFrequency = 1.0f;	// How tight the swirls are: swirls per meter
		float NoiseSpeed = 0.5f;		// How fast the swirls change over time

		float StartSize = 0.25f;		// Meters across, when born
		float EndSize = 0.05f;			// Meters across, when it dies
		// Size over life, multiplying StartSize. Empty: from StartSize to EndSize in a straight line.
		std::vector<ParticleCurveKey> SizeCurve;
		glm::vec4 StartColor { 1.0f, 0.6f, 0.2f, 1.0f };
		glm::vec4 EndColor { 1.0f, 0.2f, 0.05f, 0.0f };
		// Color and alpha over life. Empty: from StartColor to EndColor in a straight line.
		std::vector<ParticleColorKey> ColorGradient;
		float Intensity = 1.0f;			// Brightness; above 1 glows (blooms)
		ParticleBlend Blend = ParticleBlend::Additive;
		std::string TexturePath;		// Empty: a soft round dot
		// A particle_draw shader that changes how the particles look (docs/Shaders.md); none: the built-in look.
		ShaderParameters DrawShader { CustomShaderKind::ParticleDraw };
		// A particles shader that moves them (start() and process(), docs/Shaders.md); GPU particles only.
		ShaderParameters MotionShader { CustomShaderKind::Particles };
		// A flipbook: the texture is a grid of frames, left to right then top to bottom.
		uint32_t FlipbookColumns = 1;
		uint32_t FlipbookRows = 1;
		float FlipbookFps = 0.0f;		// Frames per second; 0 plays the whole sheet once over each particle's life
		bool FlipbookRandomStart = false;	// Each particle starts on a random frame (fire, varied smoke puffs)

		ParticleFacing Facing = ParticleFacing::Camera;
		float StretchAmount = 0.1f;		// Stretched: seconds of motion its length shows (length = speed × this + size)
		float StartRotation = 0.0f;		// Degrees
		float RotationVariation = 0.0f;	// Degrees either way, 0-180 (180: any angle)
		float SpinSpeed = 0.0f;			// Degrees per second
		float SpinVariation = 0.0f;		// Degrees per second either way
		bool WorldSpace = true;			// Born particles stay where they are when the entity moves
		// Moved and drawn by the GPU: up to MaxGpuParticles alive, but scripts can't see the particles
		// themselves, and their count is a few frames late.
		bool SimulateOnGpu = false;

		// Debris: 3D models as particles. Size (StartSize, EndSize, SizeCurve) scales the model: 1 is its own size.
		ParticleLook Look = ParticleLook::Sprite;
		std::vector<std::string> Meshes;		// Each particle one of these models, picked at random
		bool MeshParts = false;					// Instead: the first model's parts fly apart, one particle each, from where they are
		std::string MeshMaterialPath;			// Optional .bmat for every model; empty: their own materials
		ParticleCollision Collision = ParticleCollision::None;
		float Bounce = 0.3f;					// 0-1: how much speed a chunk keeps bouncing off something
		float Friction = 0.5f;					// 0-1: how much a chunk slows sliding along something
		float MinImpactSpeed = 1.0f;			// m/s: a first hit at least this hard is a landing (dust, sound, event)
		bool Dust = false;						// A puff of dust where a chunk lands
		glm::vec4 DustColor { 0.62f, 0.57f, 0.5f, 0.6f };
		float DustSize = 0.6f;					// Meters across a dust puff grows to
		std::string LandingSound;				// Played where a chunk lands; empty: none
		float LandingVolume = 1.0f;
		float LandingPitchVariation = 0.15f;	// 0-1: each landing's pitch varies this share either way

		static constexpr size_t MaxMeshes = 16;
		static constexpr uint32_t MaxRigidChunks = 200;	// Full collision: MaxParticles is held to this many bodies at once
		static constexpr float MaxImpactSpeed = 1000.0f;
		static constexpr uint32_t DustPerLanding = 5;
		static constexpr float DustLifetime = 0.9f;

		static constexpr uint32_t MaxMaxParticles = 10000;
		static constexpr uint32_t MaxBurst = 10000;
		static constexpr float MaxRate = 10000.0f;
		static constexpr uint32_t MaxGpuParticles = 1000000;	// MaxParticles, Burst and Rate on the GPU
		// What MaxParticles, Burst, an emit() and Rate may be: more on the GPU.
		uint32_t GetParticleLimit() const { return SimulateOnGpu ? MaxGpuParticles : MaxMaxParticles; }
		float GetRateLimit() const { return SimulateOnGpu ? static_cast<float>(MaxGpuParticles) : MaxRate; }
		static constexpr float MinDuration = 0.05f, MaxDuration = 3600.0f;
		static constexpr float MinLifetime = 0.01f, MaxLifetime = 600.0f;
		static constexpr float MaxSpeed = 1000.0f;
		static constexpr float MaxShapeSize = 1000.0f;
		static constexpr float MaxGravityScale = 100.0f;
		static constexpr float MaxDrag = 100.0f;
		static constexpr float MaxSize = 1000.0f;
		static constexpr float MaxIntensity = 1000.0f;
		static constexpr size_t MaxCurveKeys = 8;
		static constexpr uint32_t MaxFlipbookFrames = 16;	// Columns and rows each
		static constexpr float MaxFlipbookFps = 240.0f;
		static constexpr float MaxStretch = 10.0f;
		static constexpr float MaxSpin = 7200.0f;
		static constexpr float MaxNoise = 1000.0f;
		static constexpr float MaxNoiseFrequency = 100.0f;
		static constexpr float MaxNoiseSpeed = 100.0f;

		// Holds every value to its range (and a NaN to its default), as a loaded or edited emitter needs.
		void Clamp();

		// Runtime state (not serialized)
		std::vector<Particle> RuntimeParticles;
		bool RuntimeStarted = false;		// PlayOnStart has been applied
		bool RuntimePlaying = false;
		float RuntimeTime = 0.0f;			// Seconds into the current cycle
		float RuntimeEmitCarry = 0.0f;		// The part of a particle owed by Rate
		uint32_t RuntimePending = 0;		// Asked for (bursts, emit()) but not yet born
		uint32_t RuntimeSerial = 0;			// The next particle's Serial
		uint32_t RuntimeRandom = 0;			// Random state; 0 = not yet seeded
		uint64_t RuntimeSeed = 0;			// What RuntimeRandom was seeded from (the entity's UUID)
		float RuntimeClock = 0.0f;			// Where the swirls are in time (NoiseSpeed)
		Ref<GpuParticleEmitter> RuntimeGpu;	// SimulateOnGpu: the particles' storage on the GPU
		uint32_t RuntimeGpuSend = 0;		// SimulateOnGpu: particles to send at the next GPU step
		uint32_t RuntimeGpuSerial = 0;		// SimulateOnGpu: how many it has sent (each one's random numbers)
		bool RuntimeGpuClear = false;		// SimulateOnGpu: the next GPU step clears the live particles first
		float RuntimeGpuStep = 0.0f;		// SimulateOnGpu: seconds the next GPU step moves them
		Ref<Texture2D> RuntimeTexture;
		std::string LoadedTexturePath;
		std::vector<Ref<Mesh>> RuntimeMeshes;		// Mesh look: Meshes loaded (null where one isn't)
		std::vector<std::string> LoadedMeshes;
		bool LoadedMeshParts = false;
		Ref<Material> RuntimeMeshMaterial;
		std::string LoadedMeshMaterialPath;
		// Each chunk's shape in its model's space: the models', or with MeshParts the first model's parts'.
		std::vector<glm::vec3> RuntimeChunkCenters;
		std::vector<glm::vec3> RuntimeChunkHalfSizes;
		std::vector<std::vector<uint8_t>> RuntimePartHidden;	// MeshParts: per part, the submeshes left out to draw it
		uint32_t RuntimeNextPart = 0;				// MeshParts: the part the next particle is
		std::vector<Particle> RuntimeDust;			// Dust puffs where chunks landed, in world space
	};

	// How a trail's texture lies along it.
	enum class TrailTextureMode : uint8_t
	{
		Stretch = 0,	// Once along the whole trail, head to tail
		Tile,			// Repeated every TileLength meters (chains, footprints, dashes)
	};

	// Which way a trail's ribbon faces.
	enum class TrailFacing : uint8_t
	{
		Camera = 0,	// Turned to the camera all along (comet tails, spell streaks)
		Entity,		// Spread along the entity's up (Y) as it was at each point (a sword's swipe)
		Ground,		// Flat, facing up (tire tracks, footprints, a snail's path)
	};

	// One recorded point of a trail.
	struct TrailPoint
	{
		glm::vec3 Position { 0.0f };	// World space
		glm::vec3 Up { 0.0f, 1.0f, 0.0f };	// The entity's up (Y) there, in world space, for TrailFacing::Entity
		float Age = 0.0f;				// Seconds since it was left
	};

	// A ribbon that follows the entity, left behind where it has been and fading out (sword slashes,
	// comet tails, spell streaks, tire marks). It faces the way Facing says and is drawn with the
	// particles (see TrailSystem).
	struct TrailComponent
	{
		bool Emitting = true;			// Leaves new points while it moves; off, the trail shrinks away
		float Lifetime = 0.5f;			// Seconds a point lasts: how long the trail is in time
		TrailFacing Facing = TrailFacing::Camera;
		float MinDistance = 0.05f;		// Meters it moves before it leaves another point
		uint32_t MaxPoints = 256;		// The oldest points go first past this

		float StartWidth = 0.2f;		// Meters across at the entity
		float EndWidth = 0.0f;			// Meters across at its tail
		// Width along the trail (0 at the entity, 1 at the tail), multiplying StartWidth. Empty: a
		// straight line from StartWidth to EndWidth.
		std::vector<ParticleCurveKey> WidthCurve;
		glm::vec4 StartColor { 1.0f, 1.0f, 1.0f, 1.0f };
		glm::vec4 EndColor { 1.0f, 1.0f, 1.0f, 0.0f };
		std::vector<ParticleColorKey> ColorGradient;	// Along the trail; empty: StartColor to EndColor
		float Intensity = 1.0f;			// Brightness; above 1 it glows
		ParticleBlend Blend = ParticleBlend::Additive;
		std::string TexturePath;		// Empty: soft toward its edges
		// A particle_draw shader that changes how it looks (docs/Shaders.md); none: the built-in look.
		ShaderParameters Shader { CustomShaderKind::ParticleDraw };
		TrailTextureMode TextureMode = TrailTextureMode::Stretch;
		float TileLength = 1.0f;		// Tile: meters one copy of the texture covers

		static constexpr uint32_t MaxMaxPoints = 4096;
		static constexpr float MinLifetime = 0.01f, MaxLifetime = 60.0f;
		static constexpr float MinMinDistance = 0.001f, MaxMinDistance = 100.0f;
		static constexpr float MaxWidth = 1000.0f;
		static constexpr float MinTileLength = 0.01f, MaxTileLength = 1000.0f;

		void Clamp();

		// Runtime state (not serialized)
		std::vector<TrailPoint> RuntimePoints;	// Oldest first
		Ref<Texture2D> RuntimeTexture;
		std::string LoadedTexturePath;
	};

	// Where a beam ends.
	enum class BeamEndMode : uint8_t
	{
		Point = 0,	// At EndPoint, in the entity's own space (it turns and moves with the entity)
		Entity,		// At another entity (Target): a tether, a healing ray, a chain of lightning
		Raycast,	// Along the entity's forward (-Z) until it hits something, at most Length (a laser)
	};

	// A curve through points that entities follow and meshes are laid along: a patrol route, a rail,
	// a road, a camera track. Its points are in the entity's own space, so moving, turning or scaling
	// the entity moves the whole path. In a 2D scene it is edited flat, in the 2D view.
	struct PathComponent
	{
		std::vector<PathPoint> Points { PathPoint { { -2.0f, 0.0f, 0.0f } }, PathPoint { { 2.0f, 0.0f, 0.0f } } };
		bool Closed = false;			// The last point joins back to the first: a loop

		static constexpr size_t MaxPoints = PathCurve::c_MaxPoints;

		// Runtime cache (not serialized): the curve, built again when the points change.
		PathCurve RuntimeCurve;
		std::vector<PathPoint> RuntimeBuiltPoints;
		bool RuntimeBuiltClosed = false;
		bool RuntimeBuilt = false;
	};

	// How a Path Mesh makes its shape.
	enum class PathMeshMode : uint8_t
	{
		Extrude = 0,	// A cross-section swept along the path: roads, rivers, pipes, curbs
		Bend,			// A model repeated end to end and bent along the path: road pieces, rails, fences
	};

	// The cross-section an extruded Path Mesh sweeps.
	enum class PathMeshShape : uint8_t
	{
		Strip = 0,		// A flat ribbon Width across, facing up: roads, paths, river surfaces
		Tube,			// A round pipe of Radius with Sides sides: pipes, cables, vines
		Channel,		// A floor Width across with sides Depth high, facing in: river beds, gutters, half-pipes
		Custom,			// CustomShape's points, joined left to right, each piece facing its left side's normal
	};

	// What a Path Mesh is built from; the mesh is built again when any of it (or the path) changes.
	struct PathMeshSettings
	{
		PathMeshMode Mode = PathMeshMode::Extrude;
		PathMeshShape Shape = PathMeshShape::Strip;
		float Width = 2.0f;					// Strip and Channel: meters across
		float Depth = 0.5f;					// Channel: meters its sides rise
		float Radius = 0.25f;				// Tube
		uint32_t Sides = 12;				// Tube
		// Custom: points across (x, + to the path's right) and up (y), in meters, joined in order. Going
		// left to right, each piece faces up; going right to left, down.
		std::vector<glm::vec2> CustomShape { { -1.0f, 0.0f }, { -0.8f, 0.15f }, { 0.8f, 0.15f }, { 1.0f, 0.0f } };
		glm::vec2 Offset { 0.0f, 0.02f };	// The cross-section moved across and up from the path, so a road clears snapped ground
		float Spacing = 0.25f;				// Extrude: the most meters between cross-sections along the path
		std::string MeshPath;				// Bend: the model, its forward (-Z) along the path, X across, Y up
		std::string MaterialPath;			// Optional .bmat; empty = the default material (Extrude) or the model's own (Bend)
		float TileLength = 2.0f;			// Meters along the path one copy of the texture covers (Extrude)
		bool CastShadows = true;
		bool Visible = true;
		bool Collider = true;				// A static collider of its triangles, without a Rigid Body

		static constexpr float MinSize = 0.001f, MaxSize = 10000.0f;
		static constexpr uint32_t MinSides = 3, MaxSides = 128;
		static constexpr size_t MaxCustomPoints = 256;
		static constexpr float MinSpacing = 0.01f, MaxSpacing = 1000.0f;
		static constexpr float MinTileLength = 0.01f, MaxTileLength = 10000.0f;
		static constexpr size_t MaxVertices = 4000000;	// Past this the mesh isn't built, and the log says why

		void Clamp();
		bool operator==(const PathMeshSettings&) const = default;
	};

	// A mesh made from the Path on the same entity: a cross-section swept along it, or a model bent
	// along it. Drawn like a Mesh Renderer, and with Collider on it collides as a static body.
	struct PathMeshComponent : PathMeshSettings
	{
		// Runtime cache (not serialized)
		Ref<Mesh> RuntimeMesh;					// Null until built, or when there's nothing to build
		Ref<Mesh> RuntimeSourceMesh;			// Bend: the model
		std::string LoadedMeshPath;
		Ref<Material> RuntimeMaterial;
		std::string LoadedMaterialPath;
		PathMeshSettings RuntimeBuiltSettings;	// What RuntimeMesh was built from
		std::vector<PathPoint> RuntimeBuiltPoints;
		bool RuntimeBuiltClosed = false;
		uint64_t RuntimeBuiltSource = 0;		// The bent mesh's Mesh::GetID, 0 for none
		bool RuntimeBuilt = false;
		uint64_t RuntimeVersion = 0;			// Counts the builds, so physics knows when to rebuild the collider
		std::string RuntimeError;				// Why the last build made nothing, for the Inspector
	};

	// What a Path Spawner places along its path.
	enum class PathSpawnItem : uint8_t
	{
		Model = 0,	// A model drawn at every place, in instanced batches: fence posts, trees, lamps with no light
		Prefab,		// A prefab copied as a child entity at every place, with its colliders, lights and scripts
	};

	// Where across the path a Path Spawner places copies.
	enum class PathSpawnSide : uint8_t
	{
		Center = 0,
		Left,		// SideDistance to the path's left
		Right,		// SideDistance to its right
		Both,		// A copy on each side at every place
	};

	// What a Path Spawner's copies are made from; they're made again when any of it (or the path) changes.
	struct PathSpawnerSettings
	{
		PathSpawnItem Item = PathSpawnItem::Model;
		std::string MeshPath = "Builtin/Cube";	// Model
		std::string MaterialPath;				// Model: optional .bmat; empty = the model's own materials
		std::string PrefabPath;					// Prefab
		float Spacing = 2.0f;					// Meters along the path between copies
		float StartOffset = 0.0f;				// Meters along the path to the first copy
		PathSpawnSide Side = PathSpawnSide::Center;
		float SideDistance = 1.0f;				// Meters across the path for Left, Right and Both
		bool FacePath = true;					// Each copy's forward (-Z) along the path; off, they keep the path's turn
		float RotationJitter = 0.0f;			// Degrees, up to this much either way, turned about the copy's up
		float ScaleJitter = 0.0f;				// Up to this fraction bigger or smaller (0 to 0.9)
		float PositionJitter = 0.0f;			// Meters, up to this much either way across the path
		uint32_t Seed = 1;						// The same seed always places the same way
		bool CastShadows = true;				// Model
		bool Visible = true;					// Model

		static constexpr float MinSpacing = 0.05f, MaxSpacing = 10000.0f;
		static constexpr float MaxDistance = 10000.0f;
		static constexpr float MaxRotationJitter = 180.0f, MaxScaleJitter = 0.9f;
		static constexpr size_t MaxCopies = 10000;		// Past this the rest aren't placed, and the log says so

		void Clamp();
		bool operator==(const PathSpawnerSettings&) const = default;
	};

	// Places copies of a model or prefab along the Path on the same entity, every Spacing meters, kept in
	// step with the path. The copies are generated: never saved, and not edited one by one (a prefab's
	// copies are child entities hidden from the Hierarchy).
	struct PathSpawnerComponent : PathSpawnerSettings
	{
		// Runtime state (not serialized)
		std::vector<glm::mat4> RuntimePlacements;	// Model: each copy's transform in the path's space
		Ref<Mesh> RuntimeMesh;
		std::string LoadedMeshPath;
		Ref<Material> RuntimeMaterial;
		std::string LoadedMaterialPath;
		std::vector<UUID> RuntimeSpawned;			// Prefab: the child entities made
		PathSpawnerSettings RuntimeBuiltSettings;
		std::vector<PathPoint> RuntimeBuiltPoints;
		bool RuntimeBuiltClosed = false;
		bool RuntimeBuilt = false;
		std::string RuntimeError;					// Why the last build placed nothing, for the Inspector
	};

	// Marks the root of entities a component on another entity made: a Path Spawner's prefab copy, or
	// an Effect's layers. Never saved, duplicated, listed in the Hierarchy or picked: the owner makes
	// them again.
	struct GeneratedComponent
	{
		UUID Owner = 0;
	};

	// What a follower does when it reaches an end of its path.
	enum class PathEndMode : uint8_t
	{
		Loop = 0,	// Starts again from the other end (round and round a closed path)
		PingPong,	// Turns around and goes back
		Stop,		// Stays at the end and stops playing
	};

	// How a follower turns as it moves.
	enum class PathFacing : uint8_t
	{
		None = 0,	// Keeps its own rotation
		Forward3D,	// Its forward (-Z) points along the path, its up toward the world's up
		Forward2D,	// Turns around Z so its right (+X) points along the path: sprites in a 2D scene
	};

	// Moves its entity along a Path entity's curve, during play: moving platforms, patrols, rails,
	// camera tracks. The entity's world position is set to the path's point each frame, so it is
	// best on an entity without a dynamic body (a kinematic body is moved with it).
	struct PathFollowerComponent
	{
		UUID Path = 0;					// Entity: the Path it follows; 0 or gone, it stays where it is
		float Speed = 2.0f;				// Meters a second along the path; negative goes backward
		PathEndMode EndMode = PathEndMode::Loop;
		PathFacing Facing = PathFacing::Forward3D;
		float StartDistance = 0.0f;		// Meters along the path where it starts
		bool Playing = true;			// Off, it stays where it is on the path

		static constexpr float MaxSpeed = 100000.0f;
		static constexpr float MaxDistance = 1.0e7f;

		void Clamp();

		// Runtime state (not serialized)
		float RuntimeDistance = 0.0f;	// Meters along the path now
		bool RuntimeStarted = false;	// RuntimeDistance has been set from StartDistance
		bool RuntimeBackward = false;	// Ping-pong: on its way back
	};

	// A glowing strip from the entity to an end point, another entity or whatever it hits: lasers,
	// lightning, tethers, tractor beams. It faces the camera along its length, can scroll its texture
	// and wobble, and is drawn with the particles (see BeamSystem).
	struct BeamComponent
	{
		bool Active = true;				// Off, it isn't drawn and doesn't cast
		BeamEndMode EndMode = BeamEndMode::Point;
		glm::vec3 EndPoint { 0.0f, 0.0f, -5.0f };	// Point: the end, in the entity's space
		UUID Target = 0;				// Entity: the entity it reaches; 0 or gone, it isn't drawn
		float Length = 20.0f;			// Raycast: the farthest it reaches (meters)

		float StartWidth = 0.15f;		// Meters across at the entity
		float EndWidth = 0.15f;			// Meters across at its end
		glm::vec4 StartColor { 0.6f, 0.85f, 1.0f, 1.0f };
		glm::vec4 EndColor { 0.6f, 0.85f, 1.0f, 1.0f };
		float Intensity = 3.0f;			// Brightness; above 1 it glows
		ParticleBlend Blend = ParticleBlend::Additive;
		std::string TexturePath;		// Repeated along it; empty is soft toward its edges
		// A particle_draw shader that changes how it looks (docs/Shaders.md); none: the built-in look.
		ShaderParameters Shader { CustomShaderKind::ParticleDraw };
		float TileLength = 1.0f;		// Meters one copy of the texture covers
		float ScrollSpeed = 0.0f;		// Texture copies per second it scrolls from the entity outward (below 0, inward)

		uint32_t Segments = 24;			// Pieces it's drawn in: more is smoother when it wobbles
		float NoiseAmplitude = 0.0f;	// Meters it wobbles sideways at its middle (its ends stay put); lightning, energy
		float NoiseFrequency = 1.0f;	// Wobbles per meter along it
		float NoiseSpeed = 4.0f;		// How fast the wobble changes

		static constexpr float MaxLength = 10000.0f;
		static constexpr float MaxWidth = 1000.0f;
		static constexpr float MinTileLength = 0.01f, MaxTileLength = 1000.0f;
		static constexpr float MaxScrollSpeed = 1000.0f;
		static constexpr uint32_t MinSegments = 1, MaxSegments = 256;
		static constexpr float MaxNoiseAmplitude = 100.0f, MaxNoiseFrequency = 100.0f, MaxNoiseSpeed = 1000.0f;

		void Clamp();

		// Runtime state (not serialized): where it ran this frame, set by the scene's update.
		bool RuntimeValid = false;		// Has a start and an end (Active, and its Target exists)
		glm::vec3 RuntimeStart { 0.0f };
		glm::vec3 RuntimeEnd { 0.0f };
		bool RuntimeHit = false;		// Raycast: it stopped on something
		UUID RuntimeHitEntity = 0;
		glm::vec3 RuntimeHitNormal { 0.0f };
		float RuntimeTime = 0.0f;		// Seconds it has run: scrolls and wobbles
		Ref<Texture2D> RuntimeTexture;
		std::string LoadedTexturePath;
	};

	// The surface an effect shape draws, centered on its entity, around its Y axis.
	enum class EffectShapeType : uint8_t
	{
		Ring = 0,	// A flat band on the entity's XZ plane from InnerRadius to Radius (0 inside: a disc)
		Cylinder,	// An open tube Height tall, Radius at the bottom and TopRadius at the top
		Cone,		// From Radius at the bottom to a point Height above
		Sphere,		// A ball of Radius
		Dome,		// The top half of a ball of Radius
	};

	// A glowing or textured surface for effects: shockwave rings, magic circles, shields, light
	// pillars, portals, auras. It plays a cycle (its size, color and dissolve change over Duration),
	// can spin, scroll its texture, fade at its edges and rim, and dissolve away. It is unlit and
	// drawn with the particles (see EffectShapeSystem).
	// Plays a visual effect (.beffect) at its entity: its layers are made as entities under it (not saved:
	// the component makes them again) and each starts and ends at its time. It plays in the editor too,
	// so the effect shows while you edit. bellows.play_effect makes one that removes itself when done.
	struct EffectComponent
	{
		std::string EffectPath;
		bool PlayOnStart = true;	// Off: it waits for a script to play it
		bool Looping = false;		// Plays again from the start each time it reaches its end

		// Runtime state (not serialized)
		Ref<Effect> RuntimeEffect;
		std::string LoadedEffectPath;
		uint64_t RuntimeBuiltVersion = 0;	// RuntimeEffect's version its layers were made from (0: not made)
		UUID RuntimeRoot = 0;				// The layers' root, under the entity
		float RuntimeTime = 0.0f;			// Seconds into the effect
		bool RuntimePlaying = false;
		bool RuntimeFinishing = false;		// Reached its end; finished once its last particle has died
		bool RuntimeStarted = false;		// PlayOnStart has started it (or a script played or stopped it)
		bool RuntimeAutoDestroy = false;	// Made by play_effect: its entity goes when the effect finishes
		std::string RuntimeError;			// Why it plays nothing, for the Inspector
	};

	// One layer of an effect, on the entity that is the layer: when it starts and how long it lasts on the
	// effect's timeline, how a light's brightness fades over it, and an optional camera shake at its
	// start. Before its start the layer is off; at its start its particle emitter, trail, beam, effect
	// shape, light and sound come on (an emitter plays, a sound plays); at its end an emitter stops
	// sending (its particles live out their lives) and the rest go off.
	struct EffectLayerComponent
	{
		static constexpr float MaxTime = 600.0f;
		static constexpr size_t MaxFadeKeys = 8;

		float Start = 0.0f;				// Seconds into the effect
		float Duration = 0.0f;			// Seconds it lasts; 0: to the effect's end
		std::vector<ParticleCurveKey> Fade;	// A light's brightness over the layer, 0 (start) to 1 (end); empty: steady
		float ShakeStrength = 0.0f;		// A camera shake at its start, 0 to CameraShake::MaxStrength (0: none)
		float ShakeLength = 0.4f;		// Seconds the shake lasts
		float ShakeRadius = 0.0f;		// Meters from the layer where the shake fades to nothing; 0: everywhere

		// Runtime state (not serialized)
		bool RuntimeStarted = false;
		bool RuntimeEnded = false;
		float RuntimeFade = 1.0f;		// What the light's brightness is multiplied by now
	};

	struct EffectShapeComponent
	{
		EffectShapeType Shape = EffectShapeType::Ring;
		float Radius = 1.0f;			// Meters
		float InnerRadius = 0.8f;		// Ring: the hole's radius
		float TopRadius = 1.0f;			// Cylinder: the radius at its top
		float Height = 1.0f;			// Cylinder and Cone: meters tall, upward from the entity
		float Arc = 360.0f;				// Degrees of the shape drawn around its axis (a slice below 360)
		uint32_t Segments = 48;			// Pieces around: more is rounder

		bool Playing = true;			// The cycle runs; off, it holds where it is
		bool Loop = true;				// Off, it plays once and hides at the end
		float Duration = 1.0f;			// Seconds per cycle
		// Over a cycle (0 at its start, 1 at its end). Empty curve: size 1; empty gradient: white;
		// empty dissolve curve: Dissolve throughout.
		std::vector<ParticleCurveKey> SizeCurve;
		std::vector<ParticleColorKey> ColorGradient;
		std::vector<ParticleCurveKey> DissolveCurve;
		float SpinSpeed = 0.0f;			// Degrees per second around its axis

		glm::vec4 Color { 0.5f, 0.8f, 1.0f, 1.0f };
		float Intensity = 2.0f;			// Brightness; above 1 it glows
		ParticleBlend Blend = ParticleBlend::Additive;
		std::string TexturePath;		// Empty: plain color
		glm::vec2 Tiling { 1.0f, 1.0f };	// Copies of the texture around (U) and across (V)
		glm::vec2 Scroll { 0.0f, 0.0f };	// Texture copies per second it scrolls, around and across
		float EdgeFade = 0.25f;			// How much of each edge (across, 0 to 0.5) fades out softly
		float Rim = 0.0f;				// Fades the faces turned toward the camera (a shield's glow at its rim); 0 is off
		float Dissolve = 0.0f;			// 0 whole to 1 gone, in a noisy pattern
		float DissolveEdgeWidth = 0.05f;	// How wide the glowing edge of the dissolve is
		glm::vec4 DissolveEdgeColor { 1.0f, 0.55f, 0.2f, 1.0f };
		float DissolveScale = 4.0f;		// Noise blobs per meter
		// Bends what's behind it like heat haze or a shockwave's ripple: 0 off, 1 the strongest (5% of the
		// screen). With Intensity 0 it's only the distortion.
		float Distortion = 0.0f;
		float DistortionScale = 2.0f;	// Waves per meter
		float DistortionSpeed = 0.5f;	// How fast the waves drift (cycles per second)

		static constexpr float MaxSize = 1000.0f;
		static constexpr float MinArc = 1.0f, MaxArc = 360.0f;
		static constexpr uint32_t MinSegments = 3, MaxSegments = 256;
		static constexpr float MinDuration = 0.01f, MaxDuration = 3600.0f;
		static constexpr float MaxSpinSpeed = 36000.0f;
		static constexpr float MaxTiling = 1000.0f, MaxScroll = 1000.0f;
		static constexpr float MaxRim = 16.0f;
		static constexpr float MinDissolveScale = 0.01f, MaxDissolveScale = 1000.0f;
		static constexpr float MinDistortionScale = 0.01f, MaxDistortionScale = 100.0f;
		static constexpr float MaxDistortionSpeed = 100.0f;
		static constexpr float DistortionScreenFraction = 0.05f;	// How far a Distortion of 1 bends the scene

		void Clamp();

		// Runtime state (not serialized)
		float RuntimeTime = 0.0f;		// Seconds into the cycle
		float RuntimeSpin = 0.0f;		// Degrees turned
		glm::vec2 RuntimeOffset { 0.0f };	// The texture's scroll, wrapped to one copy
		float RuntimeDistortionPhase = 0.0f;	// Where the distortion's waves are, 0 to 1 (wrapping)
		bool RuntimeFinished = false;	// Played once without looping, or stopped: hidden until played
		Ref<Texture2D> RuntimeTexture;
		std::string LoadedTexturePath;
	};

	// Projects an image (or a plain color) onto the opaque surfaces inside its box: down the entity's
	// -Y, with the image's top toward its -Z. It changes the surfaces' color before lighting, so
	// it's lit and shadowed like them (a footprint, a crack, a poster, a puddle, graffiti).
	struct DecalComponent
	{
		std::string TexturePath;		// Empty: a plain rectangle of Color
		glm::vec4 Color { 1.0f };		// Tint; alpha is its opacity
		glm::vec3 Size { 1.0f };		// Meters: x the image's width, y how deep it reaches, z the image's height
		float MaxAngle = 60.0f;			// Degrees a surface may turn from the decal's up before it fades out
		int SortOrder = 0;				// Higher ones are drawn on top of lower ones

		static constexpr float MinSize = 0.001f, MaxSize = 1000.0f;
		static constexpr float MinMaxAngle = 1.0f, MaxMaxAngle = 89.0f;
		static constexpr int MaxSortOrder = 1000;	// Either way

		// Holds every value to its range (and a NaN to its default), as a loaded or edited decal needs.
		void Clamp();

		// Runtime cache (not serialized)
		Ref<Texture2D> RuntimeTexture;
		std::string LoadedTexturePath;
	};

	// -------------------------------------------------------------------------
	// Game UI
	// -------------------------------------------------------------------------

	// The root of a screen UI, drawn over the game at the screen's resolution. It covers the whole screen
	// whatever its own parent is; its descendants with a UIRectComponent are laid out inside it, and a
	// TextComponent among them is screen text. Canvases with a higher SortOrder draw on top.
	struct UICanvasComponent
	{
		glm::vec2 ReferenceSize { 1920.0f, 1080.0f };	// The screen size the UI is designed for, in reference pixels
		UIScaleMode ScaleMode = UIScaleMode::Expand;
		int SortOrder = 0;
		bool Visible = true;
		// While a modal canvas is shown, every key, gamepad button and pointer press goes to it: the game
		// and the UI under it get nothing (a pause menu, a dialog).
		bool Modal = false;
		// The .btheme asset its UI is drawn with; empty is the built-in "Builtin/MageCap.btheme".
		std::string Theme;
	};

	// Where a UI entity sits inside its parent's rectangle (the canvas's screen for the top level).
	// Anchors are fractions of the parent ((0, 0) its top-left, (1, 1) its bottom-right); offsets are
	// in reference pixels from the anchored corners. Hidden rects hide their descendants too.
	struct UIRectComponent
	{
		glm::vec2 AnchorMin { 0.5f };
		glm::vec2 AnchorMax { 0.5f };
		glm::vec2 Pivot { 0.5f };					// The point that stays put when the size changes
		glm::vec2 OffsetMin { -100.0f, -25.0f };
		glm::vec2 OffsetMax { 100.0f, 25.0f };
		bool Visible = true;
		bool Interactable = true;				// Off: the pointer and focus pass it by, and everything under it
		bool Focusable = false;					// Can take keyboard and gamepad focus (widgets are by default)
		std::string StyleClass;					// A named style of the canvas's theme ("primary"); empty for the plain one
		std::string Tooltip;					// Words shown in a small box when the pointer rests on it; empty for none
		// What a screen reader calls it; empty uses its text (or its first child's, for a button). Name a
		// slider, an image button or anything else without words here.
		std::string AccessibleName;
		// Inside a UILayoutComponent: keep the size from the offsets, or share the space left over. The
		// layout places the rect and ignores its anchors and offsets otherwise.
		UISizing WidthSizing = UISizing::Fixed;
		UISizing HeightSizing = UISizing::Fixed;

		// Runtime (not serialized): the rectangle on screen in pixels, from the last layout.
		UIRectangle RuntimeRect;
	};

	// A filled rectangle with optional rounded corners, border and texture, sized by the entity's
	// UIRectComponent (or filling its parent's rectangle without one).
	struct UIImageComponent
	{
		std::string TexturePath;					// An image in the assets; empty = plain color
		glm::vec4 Color { 1.0f };					// sRGB with alpha; multiplies the texture
		float CornerRadius = 0.0f;					// Reference pixels
		float BorderWidth = 0.0f;					// Reference pixels, drawn inside the rectangle
		glm::vec4 BorderColor { 0.0f, 0.0f, 0.0f, 1.0f };
		// 9-slice: the texture's edges (left, top, right, bottom, in texture pixels) keep their size at any
		// rect size (one texture pixel per reference pixel), and only the middle stretches. 0 stretches all.
		glm::vec4 SliceBorder { 0.0f };
		bool Visible = true;
		// Draws in its canvas theme's style instead of Color, CornerRadius and the border: the style of the
		// widget on the same entity (Button, Dropdown or TextInput) for its state, or the Panel style.
		bool ThemeStyle = false;

		// Runtime cache (not serialized)
		Ref<Texture2D> RuntimeTexture;
		std::string LoadedTexturePath;
	};

	// Arranges the entity's children that have a UIRectComponent (and are shown): one under another,
	// side by side, or in a grid, inside the entity's rect.
	struct UILayoutComponent
	{
		UILayoutDirection Direction = UILayoutDirection::Vertical;
		float Spacing = 8.0f;						// Reference pixels between children
		glm::vec4 Padding { 0.0f };					// Left, top, right, bottom, reference pixels
		UIAlignment MainAlignment = UIAlignment::Start;
		UIAlignment CrossAlignment = UIAlignment::Start;
		int Columns = 2;							// Grid only
	};

	// Scrolls and clips the entity's children: they are laid out in its rect (or by its UILayout) and
	// moved by the scroll position, and nothing under it shows outside its rect. The mouse wheel
	// scrolls it, and focus moving to something hidden inside scrolls it into view.
	struct UIScrollComponent
	{
		bool Horizontal = false;
		bool Vertical = true;
		glm::vec2 ScrollPosition { 0.0f };			// Reference pixels from the content's top-left; kept in range
		float WheelSpeed = 60.0f;					// Reference pixels per wheel notch
		bool ShowScrollbars = true;					// Thin bars along the edges when the content doesn't fit

		// Runtime (not serialized), from the last layout, in reference pixels.
		glm::vec2 RuntimeContentSize { 0.0f };
		glm::vec2 RuntimeViewportSize { 0.0f };
	};

	// --- Widgets. Each one can take focus and stops the pointer; clicking it (or ui_accept while it has
	// focus) raises 'clicked'. A widget whose value changes raises 'changed' (value, widget). ---------

	// Colors its UIImage by state: normal, under the pointer, held down, or not interactable. A color it
	// doesn't set comes from its canvas's theme (the Button style's background for that state).
	struct UIButtonComponent
	{
		std::optional<glm::vec4> NormalColor;
		std::optional<glm::vec4> HoverColor;
		std::optional<glm::vec4> PressedColor;
		std::optional<glm::vec4> DisabledColor;

		// The color it shows in 'state' with 'style' (its theme's Button style); focus looks like normal
		// unless the theme says otherwise.
		glm::vec4 GetColor(UIWidgetState state, const UIWidgetStyle& style) const
		{
			const glm::vec4& themed = style.Get(state).Background;
			switch (state)
			{
				case UIWidgetState::Hover:		return HoverColor.value_or(themed);
				case UIWidgetState::Pressed:	return PressedColor.value_or(themed);
				case UIWidgetState::Disabled:	return DisabledColor.value_or(themed);
				case UIWidgetState::Focused:	return NormalColor.value_or(themed);
				case UIWidgetState::Normal:		break;
			}
			return NormalColor.value_or(themed);
		}
	};

	// A check box on the left of its rect (the rest is for its label, a Text on the same entity).
	// Clicking flips On and raises 'changed' (on, widget).
	struct UIToggleComponent
	{
		bool On = false;
	};

	// A horizontal track with a knob. Dragging, clicking the track, or ui_left / ui_right while it has
	// focus change Value (snapped to Step, kept between Min and Max) and raise 'changed' (value, widget).
	struct UISliderComponent
	{
		float Min = 0.0f;
		float Max = 1.0f;
		float Step = 0.0f;					// 0: any value; arrow keys then move a twentieth of the range
		float Value = 0.0f;
	};

	// A button that opens a list of options. Its Text shows the selected option. Picking one raises
	// 'changed' (index, widget).
	struct UIDropdownComponent
	{
		std::vector<std::string> Options;
		int Selected = 0;					// Index into Options; -1 shows nothing
	};

	// A field the player types into. Its text is the entity's TextComponent's (which also sets the font,
	// size and color); the field draws the caret, the selection and the placeholder.
	struct UITextInputComponent
	{
		std::string Placeholder;			// Shown, dimmed, while the text is empty
		bool MultiLine = false;				// Enter starts a new line (Ctrl+Enter submits)
		bool Password = false;				// Shows a bullet per character; copying is off
		int MaxLength = 0;					// In characters; 0 for no limit

		UITextSelection RuntimeSelection;	// Kept inside the text when it changes from elsewhere
		glm::vec2 RuntimeScroll { 0.0f };	// Screen pixels the text is moved to keep the caret in view

		// The text as shown, its rows (wrapped when multi-line) and their layout, kept between frames and
		// made again only when the text, size, width or font changes: a long text isn't wrapped every frame.
		struct ViewCache
		{
			std::string Display;							// The text as shown (bullets for a password)
			float Size = 0.0f;
			float WrapWidth = 0.0f;
			Ref<Font> TextFont;
			bool MultiLine = false;
			bool Valid = false;
			TextLayout Layout;								// The rows joined by line breaks
			std::vector<std::pair<size_t, size_t>> Rows;	// Each row's byte range in Display
			std::vector<size_t> RowFirstCharacter;			// Each row's first character index in Display
		};
		ViewCache RuntimeView;
	};

	// What a UIBinding button does: rebind its action's keyboard side (keys and mouse buttons) or gamepad
	// side, or put every action back to the project's.
	enum class UIBindingKind : uint8_t { Keyboard = 0, Gamepad, ResetAll };
	const char* UIBindingKindToString(UIBindingKind kind);					// "keyboard", "gamepad", "reset"
	std::optional<UIBindingKind> UIBindingKindFromString(std::string_view text);

	// A button that rebinds an input action for the player, as in a controls screen: its Text shows the
	// action's key or gamepad button, and once clicked it waits for the next one pressed (Esc, or a
	// gamepad's Back, gives up). The player's choice is saved for them (PlayerControls).
	struct UIBindingComponent
	{
		std::string Action;					// An input action (Project Settings > Input)
		UIBindingKind Kind = UIBindingKind::Keyboard;

		bool RuntimeListening = false;		// Waiting for the input to bind
	};

	struct PrefabBase;

	// Marks an entity placed from a prefab file. A linked copy (every copy placed since 0.10) stays tied
	// to its file: it's saved as the prefab plus what differs, and shows the file's changes when loaded.
	// A copy from an older scene isn't linked: it's saved whole, as it always was.
	struct PrefabComponent
	{
		std::string PrefabPath;
		bool Linked = false;
		// Overrides whose part or component the prefab no longer has, kept as JSON text so they're saved
		// again (and apply if the part comes back).
		std::string KeptOverrides;
		// The copy's whole "Instance" entry as JSON text when its prefab couldn't be expanded (the file
		// is missing, or it would contain itself): saved back unchanged, so nothing is lost.
		std::string Unexpanded;
		// The prefab as this copy was expanded from it, in the prefab's own IDs; what saving compares the
		// copy with. Not saved.
		std::shared_ptr<const PrefabBase> RuntimeBase;
	};

	// Lists every component type the scene copies, serializes and exposes to scripts.
	template<typename... Components>
	struct ComponentGroup
	{
	};

	using AllComponents = ComponentGroup<TransformComponent, RelationshipComponent, MeshRendererComponent, MeshInstancesComponent, TerrainComponent, VoxelTerrainComponent, AnimatorComponent, NavAgentComponent, NavLinkComponent, BoneAttachmentComponent, CameraComponent, Camera2DComponent, ScreenEffectsComponent,
		SpriteRendererComponent, SpriteAnimatorComponent, TimelineComponent, TileMapComponent, DirectionalLightComponent, PointLightComponent, SpotLightComponent, AreaLightComponent, GIVolumeComponent, ReflectionProbeComponent, SkyLightComponent,
		RigidBodyComponent, BoxColliderComponent, SphereColliderComponent, CapsuleColliderComponent, MeshColliderComponent, JointComponent, RagdollComponent, CharacterControllerComponent,
		RigidBody2DComponent, BoxCollider2DComponent, CircleCollider2DComponent, CapsuleCollider2DComponent,
		ScriptComponent, AudioSourceComponent, AudioListenerComponent, TextComponent, ParticleEmitterComponent, TrailComponent, BeamComponent, PathComponent, PathFollowerComponent, PathMeshComponent, PathSpawnerComponent, GeneratedComponent, EffectComponent, EffectLayerComponent, EffectShapeComponent, DecalComponent,
		UICanvasComponent, UIRectComponent, UIImageComponent, UILayoutComponent, UIScrollComponent,
		UIButtonComponent, UIToggleComponent, UISliderComponent, UIDropdownComponent, UITextInputComponent, UIBindingComponent, PrefabComponent>;

	const char* RigidBodyTypeToString(RigidBodyType type);
	RigidBodyType RigidBodyTypeFromString(std::string_view text);

}
