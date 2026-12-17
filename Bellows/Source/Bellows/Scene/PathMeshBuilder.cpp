#include "bwpch.h"
#include "Bellows/Scene/PathMeshBuilder.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace Bellows {

	namespace PathMeshBuilder {

		namespace {

			// Adds a piece of cross-section from a to b with its own two points (a hard edge), facing the
			// left side of a-to-b: up when it runs left to right.
			void AddHardSegment(PathProfile& profile, const glm::vec2& a, const glm::vec2& b)
			{
				const glm::vec2 along = b - a;
				const float length = glm::length(along);
				if (!(length > 1e-6f))
					return;
				const glm::vec2 normal(-along.y / length, along.x / length);
				const uint32_t first = static_cast<uint32_t>(profile.Vertices.size());
				profile.Vertices.push_back({ a, normal, 0.0f });
				profile.Vertices.push_back({ b, normal, 0.0f });
				profile.Segments.emplace_back(first, first + 1);
			}

			// U runs around the cross-section from 0 to 1 by distance.
			void AssignU(PathProfile& profile)
			{
				float total = 0.0f;
				for (const auto& [a, b] : profile.Segments)
					total += glm::length(profile.Vertices[b].Position - profile.Vertices[a].Position);
				float travelled = 0.0f;
				for (const auto& [a, b] : profile.Segments)
				{
					profile.Vertices[a].U = total > 0.0f ? travelled / total : 0.0f;
					travelled += glm::length(profile.Vertices[b].Position - profile.Vertices[a].Position);
					profile.Vertices[b].U = total > 0.0f ? travelled / total : 0.0f;
				}
			}

		}

		PathFrame FrameAt(const PathCurve& curve, float distance)
		{
			const PathSample sample = curve.SampleAtDistance(distance);
			PathFrame frame;
			frame.Position = sample.Position;
			frame.Forward = sample.Direction;
			glm::vec3 right = glm::cross(frame.Forward, glm::vec3(0.0f, 1.0f, 0.0f));
			// Straight up or down there's no level way across: take one that doesn't depend on the up.
			if (glm::length(right) < 1e-4f)
				right = glm::cross(frame.Forward, glm::vec3(0.0f, 0.0f, -1.0f));
			frame.Right = glm::normalize(right);
			frame.Up = glm::normalize(glm::cross(frame.Right, frame.Forward));
			return frame;
		}

		std::vector<float> SampleDistances(const PathCurve& curve, float spacing)
		{
			const float length = curve.GetLength();
			std::vector<float> distances;
			if (!(length > 0.0f))
				return distances;
			spacing = std::max(spacing, PathMeshSettings::MinSpacing);
			const size_t steps = static_cast<size_t>(std::ceil(length / spacing));
			distances.reserve(steps + curve.GetSegmentCount() + 1);
			for (size_t i = 0; i <= steps; i++)
				distances.push_back(length * static_cast<float>(i) / static_cast<float>(steps));
			for (size_t i = 0; i <= curve.GetSegmentCount(); i++)
				distances.push_back(curve.GetPointDistance(i));
			std::sort(distances.begin(), distances.end());
			distances.erase(std::unique(distances.begin(), distances.end(), [](float a, float b) { return std::abs(a - b) < 1e-4f; }), distances.end());
			distances.back() = length;
			return distances;
		}

		PathProfile MakeProfile(const PathMeshSettings& settings)
		{
			PathProfile profile;
			const float half = settings.Width * 0.5f;
			switch (settings.Shape)
			{
				case PathMeshShape::Strip:
					AddHardSegment(profile, { -half, 0.0f }, { half, 0.0f });
					break;
				case PathMeshShape::Channel:
					AddHardSegment(profile, { -half, settings.Depth }, { -half, 0.0f });
					AddHardSegment(profile, { -half, 0.0f }, { half, 0.0f });
					AddHardSegment(profile, { half, 0.0f }, { half, settings.Depth });
					break;
				case PathMeshShape::Custom:
					for (size_t i = 1; i < settings.CustomShape.size(); i++)
						AddHardSegment(profile, settings.CustomShape[i - 1], settings.CustomShape[i]);
					break;
				case PathMeshShape::Tube:
				{
					// Clockwise from the top (x right, y up), so each piece's left side is outside; one more
					// point than sides, where the texture's seam meets.
					const uint32_t sides = std::clamp(settings.Sides, PathMeshSettings::MinSides, PathMeshSettings::MaxSides);
					for (uint32_t k = 0; k <= sides; k++)
					{
						const float angle = glm::half_pi<float>() - glm::two_pi<float>() * static_cast<float>(k) / static_cast<float>(sides);
						const glm::vec2 out(std::cos(angle), std::sin(angle));
						profile.Vertices.push_back({ out * settings.Radius + glm::vec2(0.0f, settings.Radius), out, 0.0f });
						if (k > 0)
							profile.Segments.emplace_back(k - 1, k);
					}
					break;
				}
			}
			for (PathProfileVertex& vertex : profile.Vertices)
				vertex.Position += settings.Offset;
			AssignU(profile);
			return profile;
		}

		PathMeshData Extrude(const PathCurve& curve, const PathMeshSettings& settings)
		{
			PathMeshData data;
			const PathProfile profile = MakeProfile(settings);
			if (profile.Segments.empty())
			{
				data.Error = "The cross-section has no pieces: give it at least two different points";
				return data;
			}
			const std::vector<float> distances = SampleDistances(curve, settings.Spacing);
			if (distances.size() < 2)
			{
				data.Error = "The path has no length: give it at least two points apart";
				return data;
			}
			const size_t ringSize = profile.Vertices.size();
			if (distances.size() * ringSize > PathMeshSettings::MaxVertices)
			{
				data.Error = "The mesh would have more than 4,000,000 vertices: make Spacing larger or the path shorter";
				return data;
			}

			const float tileLength = std::max(settings.TileLength, PathMeshSettings::MinTileLength);
			data.Vertices.reserve(distances.size() * ringSize);
			for (float distance : distances)
			{
				const PathFrame frame = FrameAt(curve, distance);
				for (const PathProfileVertex& point : profile.Vertices)
				{
					Vertex vertex;
					vertex.Position = frame.Position + frame.Right * point.Position.x + frame.Up * point.Position.y;
					vertex.Normal = glm::normalize(frame.Right * point.Normal.x + frame.Up * point.Normal.y);
					vertex.TexCoord = { point.U, distance / tileLength };
					data.Vertices.push_back(vertex);
				}
			}

			data.Indices.reserve((distances.size() - 1) * profile.Segments.size() * 6);
			for (size_t ring = 0; ring + 1 < distances.size(); ring++)
			{
				const uint32_t here = static_cast<uint32_t>(ring * ringSize);
				const uint32_t next = static_cast<uint32_t>((ring + 1) * ringSize);
				for (const auto& [a, b] : profile.Segments)
				{
					// Counter-clockwise seen from the side each piece faces.
					data.Indices.insert(data.Indices.end(), { here + a, here + b, next + b, here + a, next + b, next + a });
				}
			}
			Mesh::GenerateTangents(data.Vertices, data.Indices);

			Submesh submesh;
			submesh.IndexCount = static_cast<uint32_t>(data.Indices.size());
			submesh.VertexCount = static_cast<uint32_t>(data.Vertices.size());
			submesh.Name = "Path";
			data.Submeshes.push_back(submesh);
			return data;
		}

		PathMeshData Bend(const PathCurve& curve, const PathMeshSettings& settings, const Mesh& model)
		{
			PathMeshData data;
			const float length = curve.GetLength();
			if (!(length > 0.0f))
			{
				data.Error = "The path has no length: give it at least two points apart";
				return data;
			}

			// The model's vertices as its nodes place them, and how long it is along Z.
			struct ModelPart { std::vector<Vertex> Vertices; std::vector<uint32_t> Indices; uint32_t MaterialIndex; std::string Name; };
			std::vector<ModelPart> parts;
			float minZ = std::numeric_limits<float>::max(), maxZ = std::numeric_limits<float>::lowest();
			size_t vertexCount = 0;
			for (const Submesh& submesh : model.GetSubmeshes())
			{
				ModelPart part;
				part.MaterialIndex = submesh.MaterialIndex;
				part.Name = submesh.Name;
				const glm::mat3 normalMatrix = glm::transpose(glm::inverse(glm::mat3(submesh.Transform)));
				for (uint32_t i = 0; i < submesh.VertexCount && submesh.BaseVertex + i < model.GetVertices().size(); i++)
				{
					Vertex vertex = model.GetVertices()[submesh.BaseVertex + i];
					vertex.Position = glm::vec3(submesh.Transform * glm::vec4(vertex.Position, 1.0f));
					const glm::vec3 normal = normalMatrix * vertex.Normal;
					vertex.Normal = glm::length(normal) > 1e-6f ? glm::normalize(normal) : glm::vec3(0.0f, 1.0f, 0.0f);
					minZ = std::min(minZ, vertex.Position.z);
					maxZ = std::max(maxZ, vertex.Position.z);
					part.Vertices.push_back(vertex);
				}
				for (uint32_t i = 0; i < submesh.IndexCount && submesh.BaseIndex + i < model.GetIndices().size(); i++)
				{
					const uint32_t index = model.GetIndices()[submesh.BaseIndex + i];
					if (index >= part.Vertices.size())
					{
						part.Indices.clear();
						break;
					}
					part.Indices.push_back(index);
				}
				part.Indices.resize(part.Indices.size() - part.Indices.size() % 3);
				vertexCount += part.Vertices.size();
				parts.push_back(std::move(part));
			}
			const float modelLength = maxZ - minZ;
			if (vertexCount == 0 || !(modelLength > 1e-4f))
			{
				data.Error = "The model has no length along its Z axis to bend along the path";
				return data;
			}

			const size_t copies = std::max<size_t>(1, static_cast<size_t>(std::lround(length / modelLength)));
			if (copies * vertexCount > PathMeshSettings::MaxVertices)
			{
				data.Error = "The mesh would have more than 4,000,000 vertices: use a smaller model or a shorter path";
				return data;
			}
			const float stretch = length / (static_cast<float>(copies) * modelLength);

			for (const ModelPart& part : parts)
			{
				Submesh submesh;
				submesh.BaseVertex = static_cast<uint32_t>(data.Vertices.size());
				submesh.BaseIndex = static_cast<uint32_t>(data.Indices.size());
				submesh.MaterialIndex = part.MaterialIndex;
				submesh.Name = part.Name;
				for (size_t copy = 0; copy < copies; copy++)
				{
					const uint32_t base = static_cast<uint32_t>(copy * part.Vertices.size());
					for (const Vertex& source : part.Vertices)
					{
						// The model's forward (-Z) runs along the path: its far end (most +Z) comes first.
						const float along = (static_cast<float>(copy) * modelLength + (maxZ - source.Position.z)) * stretch;
						const PathFrame frame = FrameAt(curve, std::clamp(along, 0.0f, length));
						Vertex vertex = source;
						vertex.Position = frame.Position + frame.Right * source.Position.x + frame.Up * source.Position.y;
						const glm::vec3 normal = frame.Right * source.Normal.x + frame.Up * source.Normal.y - frame.Forward * source.Normal.z;
						vertex.Normal = glm::length(normal) > 1e-6f ? glm::normalize(normal) : frame.Up;
						vertex.Tangent = glm::vec4(0.0f);
						data.Vertices.push_back(vertex);
					}
					for (uint32_t index : part.Indices)
						data.Indices.push_back(base + index);
				}
				submesh.VertexCount = static_cast<uint32_t>(data.Vertices.size()) - submesh.BaseVertex;
				submesh.IndexCount = static_cast<uint32_t>(data.Indices.size()) - submesh.BaseIndex;
				if (submesh.IndexCount > 0)
					data.Submeshes.push_back(submesh);
			}
			// Tangents per submesh: GenerateTangents reads indices as offsets into the vertices it's given.
			for (const Submesh& submesh : data.Submeshes)
			{
				std::vector<Vertex> vertices(data.Vertices.begin() + submesh.BaseVertex, data.Vertices.begin() + submesh.BaseVertex + submesh.VertexCount);
				const std::vector<uint32_t> indices(data.Indices.begin() + submesh.BaseIndex, data.Indices.begin() + submesh.BaseIndex + submesh.IndexCount);
				Mesh::GenerateTangents(vertices, indices);
				std::copy(vertices.begin(), vertices.end(), data.Vertices.begin() + submesh.BaseVertex);
			}
			if (data.Submeshes.empty())
			{
				data.Vertices.clear();
				data.Indices.clear();
				data.Error = "The model has no triangles to bend along the path";
			}
			return data;
		}

		PathMeshData Build(const PathCurve& curve, const PathMeshSettings& settings, const Mesh* model)
		{
			if (settings.Mode == PathMeshMode::Extrude)
				return Extrude(curve, settings);
			if (!model)
			{
				PathMeshData data;
				data.Error = settings.MeshPath.empty() ? "Bend needs a model: choose one in Mesh" : "The model '" + settings.MeshPath + "' isn't loaded";
				return data;
			}
			return Bend(curve, settings, *model);
		}

	}

}
