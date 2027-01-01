#include "bwpch.h"
#include "Bellows/Renderer/Mesh.h"

#include "Bellows/Renderer/DeferredGpuWork.h"
#include "Bellows/Renderer/Renderer.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <unordered_set>

namespace Bellows {

	uint64_t NextMeshObjectID()
	{
		static std::atomic<uint64_t> s_Next { 1 };
		return s_Next.fetch_add(1, std::memory_order_relaxed);
	}

	namespace {

		// Meshes to try again. Never destroyed: meshes the asset cache still holds at exit are destroyed
		// after statics made later than it, and each takes itself out of this.
		std::unordered_set<Mesh*>& FailedMeshes()
		{
			static auto* s_Failed = new std::unordered_set<Mesh*>();
			return *s_Failed;
		}

		// Frames left to try the failed meshes again. A freed buffer goes only once the GPU has finished the
		// frames that drew with it (RenderDevice keeps up to 3 in flight, collected at each Present), so the
		// tries go on for a few frames after something is freed.
		constexpr uint32_t c_RetryFrames = 4;
		uint32_t s_RetryFramesLeft = 0;
		uint64_t s_MaxBufferBytes = 0;

		// Every buffer a mesh makes: one bigger than the test limit (SetMaxBufferBytes) is refused as the GPU
		// refuses one it has no room for.
		nvrhi::BufferHandle CreateMeshBuffer(nvrhi::IDevice* device, const nvrhi::BufferDesc& desc)
		{
			if (s_MaxBufferBytes != 0 && desc.byteSize > s_MaxBufferBytes)
				return nullptr;
			return device->createBuffer(desc);
		}

	}

	Mesh::~Mesh()
	{
		// Only a mesh that failed is in the list; others (made and dropped on loading jobs too) never touch it.
		if (m_AwaitingRetry)
			FailedMeshes().erase(this);
	}

	void Mesh::SetMaxBufferBytes(uint64_t bytes)
	{
		s_MaxBufferBytes = bytes;
	}

	void Mesh::NoteMemoryFreed()
	{
		s_RetryFramesLeft = c_RetryFrames;
	}

	void Mesh::RetryFailedUploads()
	{
		// The frames count down whether or not a mesh waits yet: after a scene change, the new scene's models
		// can fail a frame or two after the free, while the GPU still holds the old ones.
		if (s_RetryFramesLeft == 0)
			return;
		s_RetryFramesLeft--;
		if (FailedMeshes().empty())
			return;
		// A mesh that fails again puts itself back in the list.
		const std::vector<Mesh*> meshes(FailedMeshes().begin(), FailedMeshes().end());
		FailedMeshes().clear();
		for (Mesh* mesh : meshes)
			mesh->RetryUpload();
	}

	void Mesh::RetryUpload()
	{
		m_AwaitingRetry = false;
		// The skin and the UV maps need the vertex buffer, so a failed vertex buffer left them out too.
		if (!m_VertexBuffer)
			Upload();
		if (m_VertexBuffer)
		{
			if (m_Skin && !m_SkinVertexBuffer)
				UploadSkin();
			if (!m_UVMapsBuffer)
				UploadUVMaps();
		}
		if (!m_AwaitingRetry)
			BW_CORE_INFO("The model '{}' has all its GPU buffers now", m_Name);
	}

	void Mesh::ReportBufferFailure(const char* what, uint64_t bytes, const char* result)
	{
		FailedMeshes().insert(this);
		m_AwaitingRetry = true;
		// Once a mesh: a script mesh changed every frame would otherwise say it every frame.
		if (m_BufferFailureReported)
			return;
		m_BufferFailureReported = true;
		BW_CORE_ERROR("Couldn't make the {} buffer of the model '{}' ({:.1f} MB), so it's {} until there's room. The graphics card may be out of "
			"memory: free models the game no longer shows (bellows.free_unused_assets), and it's tried again, or use fewer at once",
			what, m_Name, static_cast<double>(bytes) / (1024.0 * 1024.0), result);
	}

	Ref<AnimationClip> MeshSkin::FindClip(std::string_view name) const
	{
		for (const Ref<AnimationClip>& clip : Clips)
		{
			if (clip->GetName() == name)
				return clip;
		}
		return nullptr;
	}

	std::vector<Ref<Material>> Mesh::GetUsedMaterials() const
	{
		std::vector<Ref<Material>> used;
		for (size_t index = 0; index < m_Materials.size(); index++)
		{
			const bool drawn = std::any_of(m_Submeshes.begin(), m_Submeshes.end(), [index](const Submesh& submesh) { return submesh.MaterialIndex == index; });
			if (drawn && m_Materials[index])
				used.push_back(m_Materials[index]);
		}
		return used;
	}

	void Mesh::SetSkin(MeshSkin skin)
	{
		BW_CORE_ASSERT(skin.Rig && skin.Vertices.size() == m_Vertices.size(), "A skin needs a skeleton and a SkinVertex per vertex");
		const Skeleton& skeleton = *skin.Rig;
		std::vector<glm::mat4> rest;
		skeleton.ComputeModelMatrices(skeleton.GetRestPose(), rest);
		skeleton.ComputeSkinMatrices(rest, skin.RestSkinMatrices);

		skin.JointBounds.assign(skeleton.GetJointCount(), AABB());
		for (const Submesh& submesh : m_Submeshes)
		{
			if (!submesh.Skinned)
				continue;
			for (uint32_t v = submesh.BaseVertex; v < submesh.BaseVertex + submesh.VertexCount; v++)
			{
				const SkinVertex& vertex = skin.Vertices[v];
				for (int k = 0; k < 4; k++)
				{
					if (vertex.Weights[k] > 0.0f && vertex.Joints[k] < skin.JointBounds.size())
						skin.JointBounds[vertex.Joints[k]].Expand(m_Vertices[v].Position);
				}
			}
		}
		m_Skin = CreateScope<MeshSkin>(std::move(skin));
		// Loading on a job system thread: the main thread makes the buffer, after the mesh's own.
		if (DeferredGpuWork::Defer([this] { UploadSkin(); }))
			return;
		UploadSkin();
	}

	void Mesh::UploadSkin()
	{
		if (!m_VertexBuffer || !m_Skin)
			return;
		nvrhi::BufferDesc desc;
		desc.byteSize = m_Skin->Vertices.size() * sizeof(SkinVertex);
		desc.isVertexBuffer = true;
		desc.debugName = m_Name + "_SkinVertices";
		desc.initialState = nvrhi::ResourceStates::VertexBuffer;
		desc.keepInitialState = true;
		m_SkinVertexBuffer = CreateMeshBuffer(Renderer::GetDevice(), desc);
		if (!m_SkinVertexBuffer)
		{
			ReportBufferFailure("skin", desc.byteSize, "drawn in its rest pose");
			return;
		}
		Renderer::ExecuteImmediate([this](nvrhi::ICommandList* commandList)
		{
			commandList->writeBuffer(m_SkinVertexBuffer, m_Skin->Vertices.data(), m_Skin->Vertices.size() * sizeof(SkinVertex));
		});
	}

	std::string Mesh::GetPartName(size_t submesh) const
	{
		if (submesh >= m_Submeshes.size())
			return {};
		return m_Submeshes[submesh].Name.empty() ? "Part " + std::to_string(submesh + 1) : m_Submeshes[submesh].Name;
	}

	std::vector<std::string> Mesh::GetPartNames() const
	{
		std::vector<std::string> names;
		for (size_t submesh = 0; submesh < m_Submeshes.size(); submesh++)
		{
			std::string name = GetPartName(submesh);
			if (std::find(names.begin(), names.end(), name) == names.end())
				names.push_back(std::move(name));
		}
		return names;
	}

	void Mesh::SetUVMaps(uint32_t count, std::vector<glm::vec2> extraMaps)
	{
		count = std::clamp(count, 1u, MaxUVMaps);
		if (count == 1 || extraMaps.size() != m_Vertices.size() * (count - 1))
		{
			m_UVMapCount = 1;
			m_ExtraUVMaps.clear();
		}
		else
		{
			m_UVMapCount = count;
			m_ExtraUVMaps = std::move(extraMaps);
		}
		m_UVMapsSet = nullptr;
		m_UVMapsBuffer = nullptr;
		if (m_UVMapCount == 1 && m_Colors.empty())
			return;
		// Loading on a job system thread: the main thread makes the buffer, after the mesh's own.
		if (DeferredGpuWork::Defer([this] { UploadUVMaps(); }))
			return;
		UploadUVMaps();
	}

	void Mesh::SetColors(std::vector<glm::vec4> colors)
	{
		m_Colors = colors.size() == m_Vertices.size() ? std::move(colors) : std::vector<glm::vec4>();
		// Loading on a job system thread: the main thread makes the buffer, after the mesh's own.
		if (DeferredGpuWork::Defer([this] { UploadUVMaps(); }))
			return;
		UploadUVMaps();
	}

	void Mesh::UploadUVMaps()
	{
		if (!m_VertexBuffer || (m_UVMapCount == 1 && m_Colors.empty()))
		{
			m_UVMapsSet = nullptr;
			m_UVMapsBuffer = nullptr;
			return;
		}
		// A header (how many maps follow the first, and 1 + where the colors start, or 0, as the first vec2's
		// bits), then the maps, then the colors, two vec2s each.
		std::vector<glm::vec2> data(1 + m_ExtraUVMaps.size() + m_Colors.size() * 2);
		const uint32_t header[2] = { m_UVMapCount - 1, m_Colors.empty() ? 0u : static_cast<uint32_t>(m_ExtraUVMaps.size()) + 1u };
		std::memcpy(&data[0], header, sizeof(header));
		std::copy(m_ExtraUVMaps.begin(), m_ExtraUVMaps.end(), data.begin() + 1);
		if (!m_Colors.empty())
			std::memcpy(&data[1 + m_ExtraUVMaps.size()], m_Colors.data(), m_Colors.size() * sizeof(glm::vec4));
		// A buffer big enough is written again (a script's mesh whose colors change every frame); frames still
		// drawing with it come first on the queue.
		const uint64_t bytes = data.size() * sizeof(glm::vec2);
		if (!m_UVMapsBuffer || m_UVMapsBuffer->getDesc().byteSize < bytes)
		{
			nvrhi::IDevice* device = Renderer::GetDevice();
			m_UVMapsBuffer = CreateMeshBuffer(device, nvrhi::BufferDesc().setByteSize(bytes + bytes / 2).setStructStride(sizeof(glm::vec2))
				.setInitialState(nvrhi::ResourceStates::ShaderResource).setKeepInitialState(true).setDebugName(m_Name + "_UVMaps"));
			m_UVMapsSet = nullptr;
			if (!m_UVMapsBuffer)
			{
				ReportBufferFailure("UV map", bytes + bytes / 2, "drawn with its first UV map only and no point colors");
				return;
			}
		}
		Renderer::ExecuteImmediate([&](nvrhi::ICommandList* commandList)
		{
			commandList->writeBuffer(m_UVMapsBuffer, data.data(), bytes);
		});
	}

	nvrhi::IBindingSet* Mesh::GetUVMapsBindingSet() const
	{
		if (!m_UVMapsBuffer)
			return Renderer::GetNoUVMapsBindingSet();
		if (!m_UVMapsSet)
		{
			m_UVMapsSet = Renderer::GetDevice()->createBindingSet(
				nvrhi::BindingSetDesc().addItem(nvrhi::BindingSetItem::StructuredBuffer_SRV(0, m_UVMapsBuffer)), Renderer::GetMeshUVMapsBindingLayout());
		}
		return m_UVMapsSet ? m_UVMapsSet.Get() : Renderer::GetNoUVMapsBindingSet();
	}

	Mesh::Mesh(std::string name, std::vector<Vertex> vertices, std::vector<uint32_t> indices,
		std::vector<Submesh> submeshes, std::vector<Ref<Material>> materials)
		: m_Name(std::move(name)), m_Vertices(std::move(vertices)), m_Indices(std::move(indices)),
		  m_Submeshes(std::move(submeshes)), m_Materials(std::move(materials))
	{
		if (m_Materials.empty())
			m_Materials.push_back(CreateRef<Material>("Default"));

		if (m_Submeshes.empty())
		{
			Submesh submesh;
			submesh.IndexCount = static_cast<uint32_t>(m_Indices.size());
			submesh.VertexCount = static_cast<uint32_t>(m_Vertices.size());
			submesh.Name = m_Name;
			m_Submeshes.push_back(submesh);
		}

		for (Submesh& submesh : m_Submeshes)
		{
			BW_CORE_ASSERT(submesh.BaseIndex + submesh.IndexCount <= m_Indices.size(), "Submesh index range is out of bounds");
			submesh.MaterialIndex = std::min<uint32_t>(submesh.MaterialIndex, static_cast<uint32_t>(m_Materials.size() - 1));
			if (!submesh.BoundingBox.IsValid())
			{
				for (uint32_t i = 0; i < submesh.IndexCount; i++)
					submesh.BoundingBox.Expand(m_Vertices[submesh.BaseVertex + m_Indices[submesh.BaseIndex + i]].Position);
			}
			m_BoundingBox.Expand(submesh.BoundingBox.Transformed(submesh.Transform));
		}

		Upload();
	}

	void Mesh::Upload()
	{
		if (m_Vertices.empty() || m_Indices.empty() || !Renderer::IsInitialized())
			return;
		if (DeferredGpuWork::Defer([this] { Upload(); }))
			return;

		nvrhi::IDevice* device = Renderer::GetDevice();

		nvrhi::BufferDesc vertexDesc;
		vertexDesc.byteSize = m_Vertices.size() * sizeof(Vertex);
		vertexDesc.isVertexBuffer = true;
		vertexDesc.debugName = m_Name + "_Vertices";
		vertexDesc.initialState = nvrhi::ResourceStates::VertexBuffer;
		vertexDesc.keepInitialState = true;
		m_VertexBuffer = CreateMeshBuffer(device, vertexDesc);

		nvrhi::BufferDesc indexDesc;
		indexDesc.byteSize = m_Indices.size() * sizeof(uint32_t);
		indexDesc.isIndexBuffer = true;
		indexDesc.debugName = m_Name + "_Indices";
		indexDesc.initialState = nvrhi::ResourceStates::IndexBuffer;
		indexDesc.keepInitialState = true;
		m_IndexBuffer = CreateMeshBuffer(device, indexDesc);
		if (!m_VertexBuffer || !m_IndexBuffer)
		{
			ReportBufferFailure(m_VertexBuffer ? "index" : "vertex", m_VertexBuffer ? indexDesc.byteSize : vertexDesc.byteSize, "not drawn");
			m_VertexBuffer = nullptr;
			m_IndexBuffer = nullptr;
			return;
		}

		Renderer::ExecuteImmediate([this](nvrhi::ICommandList* commandList)
		{
			commandList->writeBuffer(m_VertexBuffer, m_Vertices.data(), m_Vertices.size() * sizeof(Vertex));
			commandList->writeBuffer(m_IndexBuffer, m_Indices.data(), m_Indices.size() * sizeof(uint32_t));
		});
	}

	void Mesh::SetGeometry(std::vector<Vertex> vertices, std::vector<uint32_t> indices, std::vector<glm::vec4> colors)
	{
		BW_CORE_ASSERT(!m_Skin && m_UVMapCount == 1, "SetGeometry is for meshes with no skin and one UV map");
		m_Vertices = std::move(vertices);
		m_Indices = std::move(indices);
		m_Colors = colors.size() == m_Vertices.size() ? std::move(colors) : std::vector<glm::vec4>();
		Submesh submesh;
		submesh.IndexCount = static_cast<uint32_t>(m_Indices.size());
		submesh.VertexCount = static_cast<uint32_t>(m_Vertices.size());
		submesh.Name = m_Name;
		for (uint32_t index : m_Indices)
			submesh.BoundingBox.Expand(m_Vertices[index].Position);
		m_Submeshes = { submesh };
		m_BoundingBox = submesh.BoundingBox;
		m_Version++;
		m_GeometryChanged = true;
	}

	void Mesh::UploadChanges()
	{
		if (!m_GeometryChanged || !Renderer::IsInitialized())
			return;
		m_GeometryChanged = false;
		// Nothing to draw: no buffers, so the renderer skips it.
		if (m_Vertices.empty() || m_Indices.empty())
		{
			m_VertexBuffer = nullptr;
			m_IndexBuffer = nullptr;
			UploadUVMaps();
			return;
		}

		// A buffer too small is made again, with room to grow, so a mesh that grows a little each frame
		// isn't made anew every frame. Frames still drawing with the old buffer keep it until they finish.
		nvrhi::IDevice* device = Renderer::GetDevice();
		const uint64_t vertexBytes = m_Vertices.size() * sizeof(Vertex);
		const uint64_t indexBytes = m_Indices.size() * sizeof(uint32_t);
		if (!m_VertexBuffer || m_VertexBuffer->getDesc().byteSize < vertexBytes)
		{
			nvrhi::BufferDesc desc;
			desc.byteSize = vertexBytes + vertexBytes / 2;
			desc.isVertexBuffer = true;
			desc.debugName = m_Name + "_Vertices";
			desc.initialState = nvrhi::ResourceStates::VertexBuffer;
			desc.keepInitialState = true;
			m_VertexBuffer = CreateMeshBuffer(device, desc);
		}
		if (!m_IndexBuffer || m_IndexBuffer->getDesc().byteSize < indexBytes)
		{
			nvrhi::BufferDesc desc;
			desc.byteSize = indexBytes + indexBytes / 2;
			desc.isIndexBuffer = true;
			desc.debugName = m_Name + "_Indices";
			desc.initialState = nvrhi::ResourceStates::IndexBuffer;
			desc.keepInitialState = true;
			m_IndexBuffer = CreateMeshBuffer(device, desc);
		}
		if (!m_VertexBuffer || !m_IndexBuffer)
		{
			ReportBufferFailure(m_VertexBuffer ? "index" : "vertex", (m_VertexBuffer ? indexBytes : vertexBytes) * 3 / 2, "not drawn");
			m_VertexBuffer = nullptr;
			m_IndexBuffer = nullptr;
			return;
		}
		// A later submission on the same queue: its barriers wait for the frames that read the old geometry.
		Renderer::ExecuteImmediate([&](nvrhi::ICommandList* commandList)
		{
			commandList->writeBuffer(m_VertexBuffer, m_Vertices.data(), vertexBytes);
			commandList->writeBuffer(m_IndexBuffer, m_Indices.data(), indexBytes);
		});
		UploadUVMaps();
	}

	void Mesh::GenerateTangents(std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices)
	{
		std::vector<glm::vec3> tangents(vertices.size(), glm::vec3(0.0f));
		std::vector<glm::vec3> bitangents(vertices.size(), glm::vec3(0.0f));

		for (size_t i = 0; i + 2 < indices.size(); i += 3)
		{
			const uint32_t i0 = indices[i], i1 = indices[i + 1], i2 = indices[i + 2];
			if (i0 >= vertices.size() || i1 >= vertices.size() || i2 >= vertices.size())
				continue;

			const Vertex& v0 = vertices[i0];
			const Vertex& v1 = vertices[i1];
			const Vertex& v2 = vertices[i2];

			const glm::vec3 edge1 = v1.Position - v0.Position;
			const glm::vec3 edge2 = v2.Position - v0.Position;
			const glm::vec2 deltaUV1 = v1.TexCoord - v0.TexCoord;
			const glm::vec2 deltaUV2 = v2.TexCoord - v0.TexCoord;

			const float determinant = deltaUV1.x * deltaUV2.y - deltaUV2.x * deltaUV1.y;
			if (std::abs(determinant) < 1e-12f)
				continue;
			const float inverse = 1.0f / determinant;

			const glm::vec3 tangent = (edge1 * deltaUV2.y - edge2 * deltaUV1.y) * inverse;
			const glm::vec3 bitangent = (edge2 * deltaUV1.x - edge1 * deltaUV2.x) * inverse;
			for (uint32_t index : { i0, i1, i2 })
			{
				tangents[index] += tangent;
				bitangents[index] += bitangent;
			}
		}

		for (size_t i = 0; i < vertices.size(); i++)
		{
			const glm::vec3& normal = vertices[i].Normal;
			glm::vec3 tangent = tangents[i] - normal * glm::dot(normal, tangents[i]);
			if (glm::dot(tangent, tangent) < 1e-12f)
			{
				// Degenerate UVs: pick any vector perpendicular to the normal.
				tangent = std::abs(normal.x) < 0.9f ? glm::cross(normal, glm::vec3(1, 0, 0)) : glm::cross(normal, glm::vec3(0, 1, 0));
			}
			tangent = glm::normalize(tangent);
			const float handedness = glm::dot(glm::cross(normal, tangent), bitangents[i]) < 0.0f ? -1.0f : 1.0f;
			vertices[i].Tangent = glm::vec4(tangent, handedness);
		}
	}

	const char* PrimitiveMeshToString(PrimitiveMesh primitive)
	{
		switch (primitive)
		{
			case PrimitiveMesh::Cube:		return "Cube";
			case PrimitiveMesh::Sphere:		return "Sphere";
			case PrimitiveMesh::Plane:		return "Plane";
			case PrimitiveMesh::Capsule:	return "Capsule";
			case PrimitiveMesh::Cylinder:	return "Cylinder";
			case PrimitiveMesh::Cone:		return "Cone";
			case PrimitiveMesh::Quad:		return "Quad";
		}
		return "Cube";
	}

	Ref<Mesh> MeshFactory::CreatePrimitive(PrimitiveMesh primitive)
	{
		switch (primitive)
		{
			case PrimitiveMesh::Cube:		return CreateCube();
			case PrimitiveMesh::Sphere:		return CreateSphere();
			case PrimitiveMesh::Plane:		return CreatePlane();
			case PrimitiveMesh::Capsule:	return CreateCapsule();
			case PrimitiveMesh::Cylinder:	return CreateCylinder();
			case PrimitiveMesh::Cone:		return CreateCone();
			case PrimitiveMesh::Quad:		return CreateQuad();
		}
		return CreateCube();
	}

	namespace {

		// Appends a quad (two CCW triangles) with corners a, b, c, d in counter-clockwise order seen from the front.
		void AddQuad(std::vector<Vertex>& vertices, std::vector<uint32_t>& indices,
			const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d, const glm::vec3& normal)
		{
			const uint32_t base = static_cast<uint32_t>(vertices.size());
			vertices.push_back({ a, normal, glm::vec4(0.0f), { 0.0f, 1.0f } });
			vertices.push_back({ b, normal, glm::vec4(0.0f), { 1.0f, 1.0f } });
			vertices.push_back({ c, normal, glm::vec4(0.0f), { 1.0f, 0.0f } });
			vertices.push_back({ d, normal, glm::vec4(0.0f), { 0.0f, 0.0f } });
			indices.insert(indices.end(), { base, base + 1, base + 2, base, base + 2, base + 3 });
		}

		Ref<Mesh> FinalizeMesh(const std::string& name, std::vector<Vertex> vertices, std::vector<uint32_t> indices)
		{
			Mesh::GenerateTangents(vertices, indices);
			return CreateRef<Mesh>(name, std::move(vertices), std::move(indices), std::vector<Submesh> {}, std::vector<Ref<Material>> {});
		}

	}

	Ref<Mesh> MeshFactory::CreateCube()
	{
		std::vector<Vertex> vertices;
		std::vector<uint32_t> indices;
		const float h = 0.5f;

		AddQuad(vertices, indices, { -h, -h,  h }, {  h, -h,  h }, {  h,  h,  h }, { -h,  h,  h }, {  0,  0,  1 });	// +Z
		AddQuad(vertices, indices, {  h, -h, -h }, { -h, -h, -h }, { -h,  h, -h }, {  h,  h, -h }, {  0,  0, -1 });	// -Z
		AddQuad(vertices, indices, {  h, -h,  h }, {  h, -h, -h }, {  h,  h, -h }, {  h,  h,  h }, {  1,  0,  0 });	// +X
		AddQuad(vertices, indices, { -h, -h, -h }, { -h, -h,  h }, { -h,  h,  h }, { -h,  h, -h }, { -1,  0,  0 });	// -X
		AddQuad(vertices, indices, { -h,  h,  h }, {  h,  h,  h }, {  h,  h, -h }, { -h,  h, -h }, {  0,  1,  0 });	// +Y
		AddQuad(vertices, indices, { -h, -h, -h }, {  h, -h, -h }, {  h, -h,  h }, { -h, -h,  h }, {  0, -1,  0 });	// -Y

		return FinalizeMesh("Cube", std::move(vertices), std::move(indices));
	}

	Ref<Mesh> MeshFactory::CreateSphere(uint32_t segments, uint32_t rings)
	{
		segments = std::max(segments, 3u);
		rings = std::max(rings, 2u);
		const float radius = 0.5f;

		std::vector<Vertex> vertices;
		std::vector<uint32_t> indices;
		for (uint32_t ring = 0; ring <= rings; ring++)
		{
			const float v = static_cast<float>(ring) / static_cast<float>(rings);
			const float theta = v * glm::pi<float>();
			for (uint32_t segment = 0; segment <= segments; segment++)
			{
				const float u = static_cast<float>(segment) / static_cast<float>(segments);
				const float phi = u * glm::two_pi<float>();
				const glm::vec3 normal(std::sin(theta) * std::cos(phi), std::cos(theta), -std::sin(theta) * std::sin(phi));
				vertices.push_back({ normal * radius, normal, glm::vec4(0.0f), { u, v } });
			}
		}

		const uint32_t stride = segments + 1;
		for (uint32_t ring = 0; ring < rings; ring++)
		{
			for (uint32_t segment = 0; segment < segments; segment++)
			{
				const uint32_t a = ring * stride + segment;
				const uint32_t b = a + stride;
				indices.insert(indices.end(), { a, b, a + 1, a + 1, b, b + 1 });
			}
		}
		return FinalizeMesh("Sphere", std::move(vertices), std::move(indices));
	}

	Ref<Mesh> MeshFactory::CreatePlane(uint32_t subdivisions)
	{
		subdivisions = std::max(subdivisions, 1u);
		std::vector<Vertex> vertices;
		std::vector<uint32_t> indices;

		for (uint32_t z = 0; z <= subdivisions; z++)
		{
			for (uint32_t x = 0; x <= subdivisions; x++)
			{
				const float u = static_cast<float>(x) / static_cast<float>(subdivisions);
				const float v = static_cast<float>(z) / static_cast<float>(subdivisions);
				vertices.push_back({ { u - 0.5f, 0.0f, v - 0.5f }, { 0.0f, 1.0f, 0.0f }, glm::vec4(0.0f), { u, v } });
			}
		}

		const uint32_t stride = subdivisions + 1;
		for (uint32_t z = 0; z < subdivisions; z++)
		{
			for (uint32_t x = 0; x < subdivisions; x++)
			{
				const uint32_t a = z * stride + x;
				const uint32_t b = a + stride;
				indices.insert(indices.end(), { a, b, a + 1, a + 1, b, b + 1 });
			}
		}
		return FinalizeMesh("Plane", std::move(vertices), std::move(indices));
	}

	Ref<Mesh> MeshFactory::CreateCapsule(uint32_t segments, uint32_t rings)
	{
		// Radius 0.5, total height 2 (cylinder section of height 1).
		segments = std::max(segments, 3u);
		rings = std::max(rings, 2u);
		const float radius = 0.5f;
		const float halfCylinder = 0.5f;

		std::vector<Vertex> vertices;
		std::vector<uint32_t> indices;

		// Latitude rings: top hemisphere, then bottom hemisphere, sharing the cylinder seam.
		const uint32_t totalRings = rings * 2 + 1;
		for (uint32_t ring = 0; ring <= totalRings; ring++)
		{
			float theta;
			float yOffset;
			if (ring <= rings)
			{
				theta = (static_cast<float>(ring) / static_cast<float>(rings)) * glm::half_pi<float>();
				yOffset = halfCylinder;
			}
			else
			{
				theta = glm::half_pi<float>() + (static_cast<float>(ring - rings - 1) / static_cast<float>(rings)) * glm::half_pi<float>();
				yOffset = -halfCylinder;
			}

			const float v = static_cast<float>(ring) / static_cast<float>(totalRings);
			for (uint32_t segment = 0; segment <= segments; segment++)
			{
				const float u = static_cast<float>(segment) / static_cast<float>(segments);
				const float phi = u * glm::two_pi<float>();
				const glm::vec3 normal(std::sin(theta) * std::cos(phi), std::cos(theta), -std::sin(theta) * std::sin(phi));
				const glm::vec3 position = normal * radius + glm::vec3(0.0f, yOffset, 0.0f);
				vertices.push_back({ position, normal, glm::vec4(0.0f), { u, v } });
			}
		}

		const uint32_t stride = segments + 1;
		for (uint32_t ring = 0; ring < totalRings; ring++)
		{
			for (uint32_t segment = 0; segment < segments; segment++)
			{
				const uint32_t a = ring * stride + segment;
				const uint32_t b = a + stride;
				indices.insert(indices.end(), { a, b, a + 1, a + 1, b, b + 1 });
			}
		}
		return FinalizeMesh("Capsule", std::move(vertices), std::move(indices));
	}

	Ref<Mesh> MeshFactory::CreateCylinder(uint32_t segments)
	{
		// Radius 0.5, height 1.
		segments = std::max(segments, 3u);
		const float radius = 0.5f;
		const float halfHeight = 0.5f;

		std::vector<Vertex> vertices;
		std::vector<uint32_t> indices;

		// Side
		for (uint32_t segment = 0; segment <= segments; segment++)
		{
			const float u = static_cast<float>(segment) / static_cast<float>(segments);
			const float phi = u * glm::two_pi<float>();
			const glm::vec3 normal(std::cos(phi), 0.0f, -std::sin(phi));
			vertices.push_back({ normal * radius + glm::vec3(0.0f, halfHeight, 0.0f), normal, glm::vec4(0.0f), { u, 0.0f } });
			vertices.push_back({ normal * radius - glm::vec3(0.0f, halfHeight, 0.0f), normal, glm::vec4(0.0f), { u, 1.0f } });
		}
		for (uint32_t segment = 0; segment < segments; segment++)
		{
			const uint32_t top = segment * 2;
			const uint32_t bottom = top + 1;
			indices.insert(indices.end(), { top, bottom, top + 2, top + 2, bottom, bottom + 2 });
		}

		// Caps
		for (int side = 0; side < 2; side++)
		{
			const float y = side == 0 ? halfHeight : -halfHeight;
			const glm::vec3 normal(0.0f, side == 0 ? 1.0f : -1.0f, 0.0f);
			const uint32_t center = static_cast<uint32_t>(vertices.size());
			vertices.push_back({ { 0.0f, y, 0.0f }, normal, glm::vec4(0.0f), { 0.5f, 0.5f } });
			for (uint32_t segment = 0; segment <= segments; segment++)
			{
				const float phi = static_cast<float>(segment) / static_cast<float>(segments) * glm::two_pi<float>();
				const glm::vec3 position(std::cos(phi) * radius, y, -std::sin(phi) * radius);
				vertices.push_back({ position, normal, glm::vec4(0.0f), { std::cos(phi) * 0.5f + 0.5f, std::sin(phi) * 0.5f + 0.5f } });
			}
			for (uint32_t segment = 0; segment < segments; segment++)
			{
				const uint32_t a = center + 1 + segment;
				if (side == 0)
					indices.insert(indices.end(), { center, a, a + 1 });
				else
					indices.insert(indices.end(), { center, a + 1, a });
			}
		}
		return FinalizeMesh("Cylinder", std::move(vertices), std::move(indices));
	}

	Ref<Mesh> MeshFactory::CreateCone(uint32_t segments)
	{
		// Base radius 0.5 at y = -0.5, apex at y = +0.5.
		segments = std::max(segments, 3u);
		const float radius = 0.5f;
		const float halfHeight = 0.5f;
		const float slope = radius / (2.0f * halfHeight);

		std::vector<Vertex> vertices;
		std::vector<uint32_t> indices;

		for (uint32_t segment = 0; segment <= segments; segment++)
		{
			const float u = static_cast<float>(segment) / static_cast<float>(segments);
			const float phi = u * glm::two_pi<float>();
			const glm::vec3 radial(std::cos(phi), 0.0f, -std::sin(phi));
			const glm::vec3 normal = glm::normalize(radial + glm::vec3(0.0f, slope, 0.0f));
			vertices.push_back({ { 0.0f, halfHeight, 0.0f }, normal, glm::vec4(0.0f), { u, 0.0f } });
			vertices.push_back({ radial * radius - glm::vec3(0.0f, halfHeight, 0.0f), normal, glm::vec4(0.0f), { u, 1.0f } });
		}
		for (uint32_t segment = 0; segment < segments; segment++)
		{
			const uint32_t apex = segment * 2;
			const uint32_t base = apex + 1;
			indices.insert(indices.end(), { apex, base, base + 2 });
		}

		const uint32_t center = static_cast<uint32_t>(vertices.size());
		vertices.push_back({ { 0.0f, -halfHeight, 0.0f }, { 0.0f, -1.0f, 0.0f }, glm::vec4(0.0f), { 0.5f, 0.5f } });
		for (uint32_t segment = 0; segment <= segments; segment++)
		{
			const float phi = static_cast<float>(segment) / static_cast<float>(segments) * glm::two_pi<float>();
			const glm::vec3 position(std::cos(phi) * radius, -halfHeight, -std::sin(phi) * radius);
			vertices.push_back({ position, { 0.0f, -1.0f, 0.0f }, glm::vec4(0.0f), { std::cos(phi) * 0.5f + 0.5f, std::sin(phi) * 0.5f + 0.5f } });
		}
		for (uint32_t segment = 0; segment < segments; segment++)
		{
			const uint32_t a = center + 1 + segment;
			indices.insert(indices.end(), { center, a + 1, a });
		}
		return FinalizeMesh("Cone", std::move(vertices), std::move(indices));
	}

	Ref<Mesh> MeshFactory::CreateQuad()
	{
		// 1x1 quad in the XY plane facing +Z.
		std::vector<Vertex> vertices;
		std::vector<uint32_t> indices;
		AddQuad(vertices, indices, { -0.5f, -0.5f, 0.0f }, { 0.5f, -0.5f, 0.0f }, { 0.5f, 0.5f, 0.0f }, { -0.5f, 0.5f, 0.0f }, { 0.0f, 0.0f, 1.0f });
		return FinalizeMesh("Quad", std::move(vertices), std::move(indices));
	}

}
