#include "bwpch.h"
#include "Bellows/Scene/VoxelMesher.h"

#include <algorithm>
#include <map>
#include <tuple>
#include <unordered_map>

namespace Bellows::VoxelMesher {

	namespace {

		constexpr int c_Size = VoxelData::c_ChunkSize;

		// Gathers triangles into parts by material and face, sharing vertices within a part by a key.
		class PartBuilder
		{
		public:
			uint32_t Part(uint8_t material, VoxelFace face)
			{
				const auto key = std::make_pair(material, face);
				const auto it = m_PartIndex.find(key);
				if (it != m_PartIndex.end())
					return it->second;
				const uint32_t index = static_cast<uint32_t>(m_Parts.size());
				m_Parts.push_back({ material, face, {}, {} });
				m_PartIndex.emplace(key, index);
				return index;
			}

			VoxelMeshPart& Get(uint32_t part) { return m_Parts[part]; }

			std::vector<VoxelMeshPart> Finish()
			{
				for (VoxelMeshPart& part : m_Parts)
					Mesh::GenerateTangents(part.Vertices, part.Indices);
				std::sort(m_Parts.begin(), m_Parts.end(), [](const VoxelMeshPart& a, const VoxelMeshPart& b)
				{
					return std::tie(a.Material, a.Face) < std::tie(b.Material, b.Face);
				});
				return std::move(m_Parts);
			}
		private:
			std::vector<VoxelMeshPart> m_Parts;
			std::map<std::pair<uint8_t, VoxelFace>, uint32_t> m_PartIndex;
		};

		// The UV of a point on a surface facing along 'axis' (0 x, 1 y, 2 z), in voxels.
		glm::vec2 FaceUV(glm::vec3 grid, int axis, float sign)
		{
			switch (axis)
			{
				case 1: return { grid.x, sign > 0.0f ? grid.z : -grid.z };
				case 0: return { sign > 0.0f ? -grid.z : grid.z, -grid.y };
				default: return { sign > 0.0f ? grid.x : -grid.x, -grid.y };
			}
		}

		void BuildBlocky(const VoxelData& data, glm::ivec3 first, glm::ivec3 last, float voxelSize, glm::vec3 origin, PartBuilder& parts)
		{
			// The six faces of a cube: the axis, which way, and its corners (offsets from the voxel's low
			// corner), counter-clockwise seen from outside.
			struct FaceInfo
			{
				int Axis;
				int Sign;
				glm::ivec3 Corners[4];
			};
			static const FaceInfo c_Faces[6] = {
				{ 0, +1, { { 1, 0, 1 }, { 1, 0, 0 }, { 1, 1, 0 }, { 1, 1, 1 } } },
				{ 0, -1, { { 0, 0, 0 }, { 0, 0, 1 }, { 0, 1, 1 }, { 0, 1, 0 } } },
				{ 1, +1, { { 0, 1, 1 }, { 1, 1, 1 }, { 1, 1, 0 }, { 0, 1, 0 } } },
				{ 1, -1, { { 0, 0, 0 }, { 1, 0, 0 }, { 1, 0, 1 }, { 0, 0, 1 } } },
				{ 2, +1, { { 0, 0, 1 }, { 1, 0, 1 }, { 1, 1, 1 }, { 0, 1, 1 } } },
				{ 2, -1, { { 1, 0, 0 }, { 0, 0, 0 }, { 0, 1, 0 }, { 1, 1, 0 } } },
			};
			for (int z = first.z; z <= last.z; z++)
				for (int y = first.y; y <= last.y; y++)
					for (int x = first.x; x <= last.x; x++)
					{
						const glm::ivec3 voxel(x, y, z);
						const Voxel here = data.Get(voxel);
						if (!here.IsSolid())
							continue;
						for (const FaceInfo& face : c_Faces)
						{
							glm::ivec3 neighbor = voxel;
							neighbor[face.Axis] += face.Sign;
							if (data.Get(neighbor).IsSolid())
								continue;
							glm::vec3 normal(0.0f);
							normal[face.Axis] = static_cast<float>(face.Sign);
							const VoxelFace kind = face.Axis == 1 ? (face.Sign > 0 ? VoxelFace::Top : VoxelFace::Bottom) : VoxelFace::Side;
							VoxelMeshPart& part = parts.Get(parts.Part(here.Material, kind));
							const uint32_t base = static_cast<uint32_t>(part.Vertices.size());
							for (const glm::ivec3& corner : face.Corners)
							{
								const glm::vec3 grid = glm::vec3(voxel + corner);
								Vertex vertex {};
								vertex.Position = origin + grid * voxelSize;
								vertex.Normal = normal;
								vertex.TexCoord = FaceUV(grid, face.Axis, static_cast<float>(face.Sign));
								part.Vertices.push_back(vertex);
							}
							part.Indices.insert(part.Indices.end(), { base, base + 1, base + 2, base, base + 2, base + 3 });
						}
					}
		}

		// Surface Nets: a voxel's density is how far its fill is past half (above 0 inside), sampled at the
		// voxel's middle. Each cell between eight voxel middles that the surface crosses gets one vertex, at
		// the average of where the surface crosses its edges; each edge between two voxel middles that the
		// surface crosses gets a quad joining the four cells around it.
		class SmoothBuilder
		{
		public:
			SmoothBuilder(const VoxelData& data, float voxelSize, glm::vec3 origin, PartBuilder& parts)
				: m_Data(data), m_VoxelSize(voxelSize), m_Origin(origin), m_Parts(parts) {}

			void Build(glm::ivec3 first, glm::ivec3 last)
			{
				// An edge belongs to the chunk of its lower voxel; edges from outside the grid's low side (-1)
				// to the first voxels belong to the first chunk along that axis.
				for (int axis = 0; axis < 3; axis++)
				{
					glm::ivec3 low = first;
					if (low[axis] == 0)
						low[axis] = -1;
					for (int z = low.z; z <= last.z; z++)
						for (int y = low.y; y <= last.y; y++)
							for (int x = low.x; x <= last.x; x++)
								AddEdge({ x, y, z }, axis);
				}
			}
		private:
			float Density(glm::ivec3 voxel) const
			{
				return static_cast<float>(m_Data.Get(voxel).Fill) / 255.0f - 0.5f;
			}

			glm::vec3 Gradient(glm::ivec3 voxel) const
			{
				return glm::vec3(
					Density(voxel + glm::ivec3(1, 0, 0)) - Density(voxel - glm::ivec3(1, 0, 0)),
					Density(voxel + glm::ivec3(0, 1, 0)) - Density(voxel - glm::ivec3(0, 1, 0)),
					Density(voxel + glm::ivec3(0, 0, 1)) - Density(voxel - glm::ivec3(0, 0, 1)));
			}

			// The cell's vertex, in grid units, and its outward normal.
			std::pair<glm::vec3, glm::vec3> CellVertex(glm::ivec3 cell) const
			{
				float density[8];
				for (int i = 0; i < 8; i++)
					density[i] = Density(cell + glm::ivec3(i & 1, (i >> 1) & 1, (i >> 2) & 1));
				glm::vec3 sum(0.0f);
				int crossings = 0;
				for (int a = 0; a < 8; a++)
					for (int bit = 1; bit < 8; bit <<= 1)
					{
						const int b = a | bit;
						if (b == a || (density[a] > 0.0f) == (density[b] > 0.0f))
							continue;
						const float t = density[a] / (density[a] - density[b]);
						const glm::vec3 pa(a & 1, (a >> 1) & 1, (a >> 2) & 1);
						const glm::vec3 pb(b & 1, (b >> 1) & 1, (b >> 2) & 1);
						sum += pa + (pb - pa) * t;
						crossings++;
					}
				const glm::vec3 inside = crossings > 0 ? sum / static_cast<float>(crossings) : glm::vec3(0.5f);
				// Normals from the density's slope at the eight corners, blended to the vertex.
				glm::vec3 gradient(0.0f);
				for (int i = 0; i < 8; i++)
				{
					const glm::vec3 weight(
						(i & 1) ? inside.x : 1.0f - inside.x,
						((i >> 1) & 1) ? inside.y : 1.0f - inside.y,
						((i >> 2) & 1) ? inside.z : 1.0f - inside.z);
					gradient += Gradient(cell + glm::ivec3(i & 1, (i >> 1) & 1, (i >> 2) & 1)) * (weight.x * weight.y * weight.z);
				}
				const glm::vec3 position = glm::vec3(cell) + 0.5f + inside;
				return { position, -gradient };
			}

			uint32_t VertexIndex(uint32_t partIndex, glm::ivec3 cell, glm::vec3 faceNormal)
			{
				const auto key = std::make_tuple(partIndex, cell.x, cell.y, cell.z);
				const auto it = m_Vertices.find(key);
				if (it != m_Vertices.end())
					return it->second;
				auto [position, normal] = CellVertex(cell);
				const float length = glm::length(normal);
				normal = length > 1e-6f ? normal / length : faceNormal;
				VoxelMeshPart& part = m_Parts.Get(partIndex);
				Vertex vertex {};
				vertex.Position = m_Origin + position * m_VoxelSize;
				vertex.Normal = normal;
				const VoxelFace face = part.Face;
				const int axis = face == VoxelFace::Side ? (std::abs(faceNormal.x) > std::abs(faceNormal.z) ? 0 : 2) : 1;
				vertex.TexCoord = FaceUV(position, axis, faceNormal[axis] >= 0.0f ? 1.0f : -1.0f);
				const uint32_t index = static_cast<uint32_t>(part.Vertices.size());
				part.Vertices.push_back(vertex);
				m_Vertices.emplace(key, index);
				return index;
			}

			void AddEdge(glm::ivec3 voxel, int axis)
			{
				glm::ivec3 next = voxel;
				next[axis]++;
				const Voxel a = m_Data.Get(voxel), b = m_Data.Get(next);
				const bool insideA = Density(voxel) > 0.0f, insideB = Density(next) > 0.0f;
				if (insideA == insideB)
					return;
				const int u = (axis + 1) % 3, w = (axis + 2) % 3;
				glm::ivec3 cells[4];
				const int offsets[4][2] = { { -1, -1 }, { 0, -1 }, { 0, 0 }, { -1, 0 } };
				for (int i = 0; i < 4; i++)
				{
					cells[i] = voxel;
					cells[i][u] += offsets[i][0];
					cells[i][w] += offsets[i][1];
				}
				// Counter-clockwise seen from outside: from the side of the empty voxel.
				if (!insideA)
					std::swap(cells[1], cells[3]);

				glm::vec3 positions[4];
				for (int i = 0; i < 4; i++)
					positions[i] = CellVertex(cells[i]).first;
				glm::vec3 faceNormal = glm::cross(positions[1] - positions[0], positions[2] - positions[0])
					+ glm::cross(positions[2] - positions[0], positions[3] - positions[0]);
				const float length = glm::length(faceNormal);
				if (length > 1e-8f)
					faceNormal /= length;
				else
				{
					faceNormal = glm::vec3(0.0f);
					faceNormal[axis] = insideA ? 1.0f : -1.0f;
				}

				const uint8_t material = insideA ? a.Material : b.Material;
				const uint32_t partIndex = m_Parts.Part(material, FaceOf(faceNormal));
				uint32_t indices[4];
				for (int i = 0; i < 4; i++)
					indices[i] = VertexIndex(partIndex, cells[i], faceNormal);
				// The quad's shorter diagonal splits it, so a bend reads as a crease, not a fold.
				VoxelMeshPart& part = m_Parts.Get(partIndex);
				if (glm::length(positions[0] - positions[2]) <= glm::length(positions[1] - positions[3]))
					part.Indices.insert(part.Indices.end(), { indices[0], indices[1], indices[2], indices[0], indices[2], indices[3] });
				else
					part.Indices.insert(part.Indices.end(), { indices[0], indices[1], indices[3], indices[1], indices[2], indices[3] });
			}
		private:
			const VoxelData& m_Data;
			float m_VoxelSize;
			glm::vec3 m_Origin;
			PartBuilder& m_Parts;
			std::map<std::tuple<uint32_t, int, int, int>, uint32_t> m_Vertices;
		};

	}

	VoxelFace FaceOf(glm::vec3 normal)
	{
		if (normal.y > 0.7f)
			return VoxelFace::Top;
		if (normal.y < -0.7f)
			return VoxelFace::Bottom;
		return VoxelFace::Side;
	}

	std::vector<VoxelMeshPart> BuildChunk(const VoxelData& data, glm::ivec3 chunk, VoxelStyle style, float voxelSize, glm::vec3 origin)
	{
		PartBuilder parts;
		const glm::ivec3 first = chunk * c_Size;
		const glm::ivec3 last = glm::min(first + c_Size - 1, data.GetSize() - 1);
		if (glm::any(glm::greaterThan(first, last)))
			return {};
		if (style == VoxelStyle::Blocky)
			BuildBlocky(data, first, last, voxelSize, origin, parts);
		else
			SmoothBuilder(data, voxelSize, origin, parts).Build(first, last);
		return parts.Finish();
	}

}
