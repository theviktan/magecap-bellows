#pragma once

#include "Bellows/Animation/AnimationClip.h"
#include "Bellows/Animation/Skeleton.h"
#include "Bellows/Core/Base.h"
#include "Bellows/Math/AABB.h"
#include "Bellows/Renderer/Material.h"

#include <glm/glm.hpp>
#include <glm/gtc/type_precision.hpp>
#include <nvrhi/nvrhi.h>

#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	struct Vertex
	{
		glm::vec3 Position { 0.0f };
		glm::vec3 Normal { 0.0f, 1.0f, 0.0f };
		glm::vec4 Tangent { 0.0f };		// xyz = tangent, w = bitangent sign (0 = no tangent data)
		glm::vec2 TexCoord { 0.0f };
	};
	static_assert(sizeof(Vertex) == 48, "Vertex layout must match Mesh.vert");

	// A skinned vertex's joints and how much each moves it (the weights add up to 1). Kept in a second
	// stream so static meshes keep their 48-byte vertex.
	struct SkinVertex
	{
		glm::u8vec4 Joints { 0 };
		glm::vec4 Weights { 1.0f, 0.0f, 0.0f, 0.0f };
	};
	static_assert(sizeof(SkinVertex) == 20, "SkinVertex layout must match the skinned vertex shaders");

	// A number no other mesh or skin made while the program runs has, so code that remembers which one it
	// built something from compares numbers, not addresses (a freed mesh's address can come back).
	uint64_t NextMeshObjectID();

	// What makes a mesh animatable: its skeleton, a SkinVertex for every vertex of the mesh (those of
	// submeshes that aren't skinned are never read), and the clips that came with it.
	struct MeshSkin
	{
		uint64_t ID = NextMeshObjectID();
		Ref<Skeleton> Rig;
		std::vector<SkinVertex> Vertices;
		std::vector<Ref<AnimationClip>> Clips;

		// Filled by Mesh::SetSkin. The skin matrices of the rest pose (drawn when nothing animates the
		// mesh), and per joint the box around every skinned vertex it moves, in the model's space: moved
		// by their joints' skin matrices, these boxes hold the posed mesh, whatever the pose.
		std::vector<glm::mat4> RestSkinMatrices;
		std::vector<AABB> JointBounds;

		// The clip with that name, or null.
		Ref<AnimationClip> FindClip(std::string_view name) const;
	};

	// A simpler version of a submesh for drawing it far away: its own triangles over the same vertices.
	struct SubmeshLod
	{
		uint32_t BaseIndex = 0;
		uint32_t IndexCount = 0;
		float Error = 0.0f;		// How far (in the submesh's own units) its surface strays from the full detail
	};

	// A draw range inside a mesh's shared vertex/index buffers.
	struct Submesh
	{
		uint32_t BaseVertex = 0;
		uint32_t BaseIndex = 0;
		uint32_t IndexCount = 0;
		uint32_t VertexCount = 0;
		uint32_t MaterialIndex = 0;
		glm::mat4 Transform { 1.0f };	// Node transform relative to the mesh origin
		AABB BoundingBox;				// Local bounds (before Transform)
		std::string Name;
		bool Skinned = false;			// Moved by the mesh's skeleton; Transform is then only the model's turn (its rest pose)
		std::vector<SubmeshLod> Lods;	// Simpler and simpler versions, made at import (MeshLods); empty for few triangles
	};

	// Geometry with its default materials. CPU data is kept for physics and picking.
	class Mesh
	{
	public:
		Mesh(std::string name, std::vector<Vertex> vertices, std::vector<uint32_t> indices,
			std::vector<Submesh> submeshes, std::vector<Ref<Material>> materials);
		~Mesh();
		Mesh(const Mesh&) = delete;
		Mesh& operator=(const Mesh&) = delete;

		// Meshes whose buffers the GPU couldn't make (ReportBufferFailure) are tried again for a few frames
		// after something is freed: AssetManager::ReleaseUnused calls NoteMemoryFreed, and the scene calls
		// RetryFailedUploads at the start of drawing. Main thread only (buffer failures happen there: loading
		// jobs defer their GPU work to it).
		static void NoteMemoryFreed();
		static void RetryFailedUploads();
		// Tests: buffers bigger than 'bytes' are refused as if the GPU had no room for them (0, the default:
		// no limit), so the failure and retry paths can be checked without filling a real graphics card.
		static void SetMaxBufferBytes(uint64_t bytes);

		const std::string& GetName() const { return m_Name; }
		// A submesh's piece name, as an entity hides it (MeshRendererComponent::HiddenParts): its node's name,
		// or "Part <n>" (counting from 1) for one with no name. Submeshes of one node share their name.
		std::string GetPartName(size_t submesh) const;
		// Each piece name once, in submesh order.
		std::vector<std::string> GetPartNames() const;
		const std::vector<Vertex>& GetVertices() const { return m_Vertices; }
		const std::vector<uint32_t>& GetIndices() const { return m_Indices; }
		const std::vector<Submesh>& GetSubmeshes() const { return m_Submeshes; }
		const std::vector<Ref<Material>>& GetMaterials() const { return m_Materials; }
		// The materials its submeshes draw with, in material order; an importer's unused fallback is left out.
		std::vector<Ref<Material>> GetUsedMaterials() const;
		const AABB& GetBoundingBox() const { return m_BoundingBox; }

		// The skeleton, weights and clips of a skinned model, or null for a static mesh.
		const MeshSkin* GetSkin() const { return m_Skin ? m_Skin.get() : nullptr; }
		void SetSkin(MeshSkin skin);
		// The skin's SkinVertex stream on the GPU (null without a skin or a renderer).
		nvrhi::IBuffer* GetSkinVertexBuffer() const { return m_SkinVertexBuffer; }

		// UV maps: every vertex's first is Vertex::TexCoord; a model can have up to MaxUVMaps in all. The
		// ones after the first are kept vertex by vertex: GetExtraUVMaps()[vertex * (count - 1) + map - 1].
		static constexpr uint32_t MaxUVMaps = 8;
		uint32_t GetUVMapCount() const { return m_UVMapCount; }
		const std::vector<glm::vec2>& GetExtraUVMaps() const { return m_ExtraUVMaps; }
		// Sets the maps after the first: (count - 1) per vertex, vertex by vertex. Count is held to 1 to
		// MaxUVMaps, and a list of the wrong size leaves the mesh with its first map only.
		void SetUVMaps(uint32_t count, std::vector<glm::vec2> extraMaps);
		// Point colors, one per vertex (linear RGBA), which multiply the material's color, as glTF's COLOR_0
		// does; empty for none (white). A list of the wrong size leaves the mesh without colors.
		const std::vector<glm::vec4>& GetColors() const { return m_Colors; }
		void SetColors(std::vector<glm::vec4> colors);
		// Set 3 of the mesh passes: the maps after the first and the point colors, for the vertex shaders
		// (MeshUVMaps.glsl). A mesh with one map and no colors shares the renderer's empty set.
		nvrhi::IBindingSet* GetUVMapsBindingSet() const;

		// Replaces the geometry with one submesh of these vertices and triangles, and their colors (empty for
		// none), for a mesh a script builds. The CPU copy, bounds and GetVersion change at once; the GPU gets
		// them at the next UploadChanges, so a mesh changed many times in a frame is sent once. Not for skinned
		// meshes, or ones with more UV maps.
		void SetGeometry(std::vector<Vertex> vertices, std::vector<uint32_t> indices, std::vector<glm::vec4> colors = {});
		// Sends what SetGeometry changed to the GPU, reusing the buffers while the new geometry fits in them.
		void UploadChanges();
		// Counts the SetGeometry calls, so a collider built from the mesh knows when it's out of date.
		uint64_t GetVersion() const { return m_Version; }
		// Its own number (NextMeshObjectID), never another mesh's.
		uint64_t GetID() const { return m_ID; }

		nvrhi::IBuffer* GetVertexBuffer() const { return m_VertexBuffer; }
		nvrhi::IBuffer* GetIndexBuffer() const { return m_IndexBuffer; }

		// Computes per-vertex tangents for triangles that lack them.
		static void GenerateTangents(std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices);
	private:
		void Upload();
		void UploadSkin();
		void UploadUVMaps();
		// The GPU couldn't make one of its buffers (most often its memory is full); 'result' says how it's drawn now.
		void ReportBufferFailure(const char* what, uint64_t bytes, const char* result);
		// Makes the buffers a failure left out.
		void RetryUpload();
	private:
		std::string m_Name;
		std::vector<Vertex> m_Vertices;
		std::vector<uint32_t> m_Indices;
		std::vector<Submesh> m_Submeshes;
		std::vector<Ref<Material>> m_Materials;
		AABB m_BoundingBox;
		Scope<MeshSkin> m_Skin;

		nvrhi::BufferHandle m_VertexBuffer;
		nvrhi::BufferHandle m_SkinVertexBuffer;
		nvrhi::BufferHandle m_IndexBuffer;

		uint64_t m_ID = NextMeshObjectID();
		uint64_t m_Version = 0;
		bool m_GeometryChanged = false;		// SetGeometry ran since the GPU last got the geometry
		bool m_BufferFailureReported = false;	// The log said once that the GPU couldn't make a buffer
		bool m_AwaitingRetry = false;			// In the list RetryFailedUploads tries again

		uint32_t m_UVMapCount = 1;
		std::vector<glm::vec2> m_ExtraUVMaps;
		std::vector<glm::vec4> m_Colors;
		nvrhi::BufferHandle m_UVMapsBuffer;
		mutable nvrhi::BindingSetHandle m_UVMapsSet;	// Made on first draw
	};

	enum class PrimitiveMesh : uint8_t
	{
		Cube = 0,
		Sphere,
		Plane,
		Capsule,
		Cylinder,
		Cone,
		Quad,
	};

	const char* PrimitiveMeshToString(PrimitiveMesh primitive);

	// Procedural meshes, each centered at the origin and one unit in size (1x1x1 bounds).
	class MeshFactory
	{
	public:
		static Ref<Mesh> CreatePrimitive(PrimitiveMesh primitive);

		static Ref<Mesh> CreateCube();
		static Ref<Mesh> CreateSphere(uint32_t segments = 48, uint32_t rings = 24);
		static Ref<Mesh> CreatePlane(uint32_t subdivisions = 1);
		static Ref<Mesh> CreateCapsule(uint32_t segments = 32, uint32_t rings = 8);
		static Ref<Mesh> CreateCylinder(uint32_t segments = 48);
		static Ref<Mesh> CreateCone(uint32_t segments = 48);
		static Ref<Mesh> CreateQuad();
	};

}
