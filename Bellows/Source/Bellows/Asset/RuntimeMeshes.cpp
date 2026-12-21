#include "bwpch.h"
#include "Bellows/Asset/RuntimeMeshes.h"

#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Serialization/JsonUtils.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>

namespace Bellows {

	namespace {

		constexpr std::string_view c_Extension = ".glb";
		constexpr size_t c_MaxNameLength = 64;

		std::map<std::string, Ref<RuntimeMesh>, std::less<>>& GetRegistry()
		{
			static std::map<std::string, Ref<RuntimeMesh>, std::less<>> s_Meshes;
			return s_Meshes;
		}

		// A name from a name or a path: "Wave" from "Runtime/Meshes/Wave.glb".
		std::string_view NameOf(std::string_view nameOrPath)
		{
			if (RuntimeMeshes::IsPath(nameOrPath))
			{
				nameOrPath.remove_prefix(RuntimeMeshes::PathPrefix.size());
				nameOrPath.remove_suffix(c_Extension.size());
			}
			return nameOrPath;
		}

		bool AllFinite(const std::vector<glm::vec3>& values)
		{
			return std::all_of(values.begin(), values.end(), [](const glm::vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); });
		}

		bool AllFinite(const std::vector<glm::vec2>& values)
		{
			return std::all_of(values.begin(), values.end(), [](const glm::vec2& v) { return std::isfinite(v.x) && std::isfinite(v.y); });
		}

		bool AllFinite(const std::vector<glm::vec4>& values)
		{
			return std::all_of(values.begin(), values.end(), [](const glm::vec4& v) { return std::isfinite(v.x + v.y + v.z + v.w); });
		}

		std::string CountError(const char* what, size_t count, size_t points)
		{
			return std::string("A mesh needs one ") + what + " per point: " + std::to_string(points) + " points, but "
				+ std::to_string(count) + " " + what + "s";
		}

		// Appends bytes to a .glb's binary chunk, at a multiple of 4 as glTF asks.
		size_t AppendAligned(std::vector<uint8_t>& binary, const void* data, size_t size)
		{
			binary.resize((binary.size() + 3) & ~size_t(3), 0);
			const size_t offset = binary.size();
			binary.resize(offset + size);
			std::memcpy(binary.data() + offset, data, size);
			return offset;
		}

	}

	RuntimeMesh::RuntimeMesh(std::string name)
		: m_Name(std::move(name)), m_Path(RuntimeMeshes::PathFor(m_Name))
	{
		m_Mesh = CreateRef<Mesh>(m_Name, std::vector<Vertex>(), std::vector<uint32_t>(), std::vector<Submesh>(), std::vector<Ref<Material>>());
	}

	std::string RuntimeMesh::Set(std::vector<glm::vec3> points, std::vector<uint32_t> triangles,
		std::vector<glm::vec3> normals, std::vector<glm::vec2> uvs, std::vector<glm::vec4> colors)
	{
		if (points.size() > MaxPoints)
			return "A mesh has at most " + std::to_string(MaxPoints) + " points, not " + std::to_string(points.size());
		if (triangles.size() % 3 != 0)
			return "A mesh's triangles are three point numbers each, but " + std::to_string(triangles.size()) + " numbers isn't a whole number of triangles";
		if (triangles.size() / 3 > MaxTriangles)
			return "A mesh has at most " + std::to_string(MaxTriangles) + " triangles, not " + std::to_string(triangles.size() / 3);
		for (uint32_t index : triangles)
		{
			if (index >= points.size())
				return "A triangle uses point " + std::to_string(index) + ", but there are only " + std::to_string(points.size())
					+ " points (numbered from 0)";
		}
		if (!normals.empty() && normals.size() != points.size())
			return CountError("normal", normals.size(), points.size());
		if (!uvs.empty() && uvs.size() != points.size())
			return CountError("UV", uvs.size(), points.size());
		if (!colors.empty() && colors.size() != points.size())
			return CountError("color", colors.size(), points.size());
		if (!AllFinite(points) || !AllFinite(normals) || !AllFinite(uvs) || !AllFinite(colors))
			return "A mesh's points, normals, UVs and colors need ordinary numbers (not infinity or NaN)";

		m_Points = std::move(points);
		m_Triangles = std::move(triangles);
		m_AutoNormals = normals.empty();
		m_Normals = std::move(normals);
		m_UVs = uvs.empty() ? std::vector<glm::vec2>(m_Points.size(), glm::vec2(0.0f)) : std::move(uvs);
		m_Colors = std::move(colors);
		Rebuild();
		return {};
	}

	std::string RuntimeMesh::SetPoints(std::vector<glm::vec3> points)
	{
		if (points.size() != m_Points.size())
			return "Setting a mesh's points keeps how many there are (" + std::to_string(m_Points.size()) + ", not "
				+ std::to_string(points.size()) + "). build() makes it with another number";
		if (!AllFinite(points))
			return "A mesh's points need ordinary numbers (not infinity or NaN)";
		m_Points = std::move(points);
		Rebuild();
		return {};
	}

	std::string RuntimeMesh::SetNormals(std::vector<glm::vec3> normals)
	{
		if (normals.size() != m_Points.size())
			return CountError("normal", normals.size(), m_Points.size());
		if (!AllFinite(normals))
			return "A mesh's normals need ordinary numbers (not infinity or NaN)";
		m_Normals = std::move(normals);
		m_AutoNormals = false;
		Rebuild();
		return {};
	}

	std::string RuntimeMesh::SetUVs(std::vector<glm::vec2> uvs)
	{
		if (uvs.size() != m_Points.size())
			return CountError("UV", uvs.size(), m_Points.size());
		if (!AllFinite(uvs))
			return "A mesh's UVs need ordinary numbers (not infinity or NaN)";
		m_UVs = std::move(uvs);
		Rebuild();
		return {};
	}

	std::string RuntimeMesh::SetColors(std::vector<glm::vec4> colors)
	{
		if (!colors.empty() && colors.size() != m_Points.size())
			return CountError("color", colors.size(), m_Points.size());
		if (!AllFinite(colors))
			return "A mesh's colors need ordinary numbers (not infinity or NaN)";
		m_Colors = std::move(colors);
		Rebuild();
		return {};
	}

	void RuntimeMesh::Clear()
	{
		m_Points.clear();
		m_Normals.clear();
		m_UVs.clear();
		m_Colors.clear();
		m_Triangles.clear();
		m_AutoNormals = true;
		Rebuild();
	}

	std::vector<glm::vec3> RuntimeMesh::ComputeNormals(const std::vector<glm::vec3>& points, const std::vector<uint32_t>& triangles)
	{
		std::vector<glm::vec3> normals(points.size(), glm::vec3(0.0f));
		for (size_t i = 0; i + 2 < triangles.size(); i += 3)
		{
			const uint32_t a = triangles[i], b = triangles[i + 1], c = triangles[i + 2];
			// The cross product's length is twice the triangle's area, so bigger triangles count more.
			const glm::vec3 faceNormal = glm::cross(points[b] - points[a], points[c] - points[a]);
			normals[a] += faceNormal;
			normals[b] += faceNormal;
			normals[c] += faceNormal;
		}
		for (glm::vec3& normal : normals)
		{
			const float length = glm::length(normal);
			normal = length > 1e-20f ? normal / length : glm::vec3(0.0f, 1.0f, 0.0f);
		}
		return normals;
	}

	void RuntimeMesh::Rebuild()
	{
		if (m_AutoNormals)
			m_Normals = ComputeNormals(m_Points, m_Triangles);
		std::vector<Vertex> vertices(m_Points.size());
		for (size_t i = 0; i < vertices.size(); i++)
		{
			vertices[i].Position = m_Points[i];
			const float length = glm::length(m_Normals[i]);
			vertices[i].Normal = length > 1e-20f ? m_Normals[i] / length : glm::vec3(0.0f, 1.0f, 0.0f);
			vertices[i].TexCoord = m_UVs[i];
		}
		Mesh::GenerateTangents(vertices, m_Triangles);
		m_Mesh->SetGeometry(std::move(vertices), m_Triangles, m_Colors);
	}

	std::string RuntimeMesh::SaveGLB(const std::filesystem::path& file) const
	{
		if (m_Points.empty() || m_Triangles.empty())
			return "The mesh '" + m_Name + "' has no triangles to save";

		const std::vector<Vertex>& vertices = m_Mesh->GetVertices();
		std::vector<glm::vec3> positions(vertices.size()), normals(vertices.size());
		std::vector<glm::vec2> uvs(vertices.size());
		glm::vec3 minimum(std::numeric_limits<float>::max()), maximum(std::numeric_limits<float>::lowest());
		for (size_t i = 0; i < vertices.size(); i++)
		{
			positions[i] = vertices[i].Position;
			normals[i] = vertices[i].Normal;
			uvs[i] = vertices[i].TexCoord;
			minimum = glm::min(minimum, positions[i]);
			maximum = glm::max(maximum, positions[i]);
		}

		std::vector<uint8_t> binary;
		const size_t positionOffset = AppendAligned(binary, positions.data(), positions.size() * sizeof(glm::vec3));
		const size_t normalOffset = AppendAligned(binary, normals.data(), normals.size() * sizeof(glm::vec3));
		const size_t uvOffset = AppendAligned(binary, uvs.data(), uvs.size() * sizeof(glm::vec2));
		const size_t indexOffset = AppendAligned(binary, m_Triangles.data(), m_Triangles.size() * sizeof(uint32_t));
		const size_t colorOffset = m_Colors.empty() ? 0 : AppendAligned(binary, m_Colors.data(), m_Colors.size() * sizeof(glm::vec4));
		binary.resize((binary.size() + 3) & ~size_t(3), 0);

		constexpr int c_Float = 5126, c_UnsignedInt = 5125, c_ArrayBuffer = 34962, c_ElementArrayBuffer = 34963;
		const size_t count = vertices.size();
		Json json;
		json["asset"] = { { "version", "2.0" }, { "generator", "MageCap Bellows" } };
		json["scene"] = 0;
		json["scenes"] = Json::array({ { { "nodes", Json::array({ 0 }) } } });
		json["nodes"] = Json::array({ { { "name", m_Name }, { "mesh", 0 } } });
		json["materials"] = Json::array({ { { "name", m_Name },
			{ "pbrMetallicRoughness", { { "baseColorFactor", { 1.0, 1.0, 1.0, 1.0 } }, { "metallicFactor", 0.0 }, { "roughnessFactor", 0.5 } } } } });
		json["meshes"] = Json::array({ { { "name", m_Name }, { "primitives", Json::array({ {
			{ "attributes", { { "POSITION", 0 }, { "NORMAL", 1 }, { "TEXCOORD_0", 2 } } }, { "indices", 3 }, { "material", 0 } } }) } } });
		json["buffers"] = Json::array({ { { "byteLength", binary.size() } } });
		json["bufferViews"] = Json::array({
			{ { "buffer", 0 }, { "byteOffset", positionOffset }, { "byteLength", count * sizeof(glm::vec3) }, { "target", c_ArrayBuffer } },
			{ { "buffer", 0 }, { "byteOffset", normalOffset }, { "byteLength", count * sizeof(glm::vec3) }, { "target", c_ArrayBuffer } },
			{ { "buffer", 0 }, { "byteOffset", uvOffset }, { "byteLength", count * sizeof(glm::vec2) }, { "target", c_ArrayBuffer } },
			{ { "buffer", 0 }, { "byteOffset", indexOffset }, { "byteLength", m_Triangles.size() * sizeof(uint32_t) }, { "target", c_ElementArrayBuffer } } });
		json["accessors"] = Json::array({
			{ { "bufferView", 0 }, { "componentType", c_Float }, { "count", count }, { "type", "VEC3" },
				{ "min", { minimum.x, minimum.y, minimum.z } }, { "max", { maximum.x, maximum.y, maximum.z } } },
			{ { "bufferView", 1 }, { "componentType", c_Float }, { "count", count }, { "type", "VEC3" } },
			{ { "bufferView", 2 }, { "componentType", c_Float }, { "count", count }, { "type", "VEC2" } },
			{ { "bufferView", 3 }, { "componentType", c_UnsignedInt }, { "count", m_Triangles.size() }, { "type", "SCALAR" } } });
		if (!m_Colors.empty())
		{
			json["meshes"][0]["primitives"][0]["attributes"]["COLOR_0"] = 4;
			json["bufferViews"].push_back({ { "buffer", 0 }, { "byteOffset", colorOffset }, { "byteLength", count * sizeof(glm::vec4) },
				{ "target", c_ArrayBuffer } });
			json["accessors"].push_back({ { "bufferView", 4 }, { "componentType", c_Float }, { "count", count }, { "type", "VEC4" } });
		}

		std::string text = json.dump();
		text.resize((text.size() + 3) & ~size_t(3), ' ');

		auto writeWord = [](std::ofstream& out, uint32_t value) { out.write(reinterpret_cast<const char*>(&value), sizeof(value)); };
		std::error_code error;
		if (file.has_parent_path())
			std::filesystem::create_directories(file.parent_path(), error);
		std::ofstream out(file, std::ios::binary | std::ios::trunc);
		if (!out)
			return "Could not write '" + file.generic_string() + "'";
		writeWord(out, 0x46546C67);	// "glTF"
		writeWord(out, 2);
		writeWord(out, static_cast<uint32_t>(12 + 8 + text.size() + 8 + binary.size()));
		writeWord(out, static_cast<uint32_t>(text.size()));
		writeWord(out, 0x4E4F534A);	// "JSON"
		out.write(text.data(), static_cast<std::streamsize>(text.size()));
		writeWord(out, static_cast<uint32_t>(binary.size()));
		writeWord(out, 0x004E4942);	// "BIN"
		out.write(reinterpret_cast<const char*>(binary.data()), static_cast<std::streamsize>(binary.size()));
		if (!out)
			return "Could not write '" + file.generic_string() + "'";
		return {};
	}

	namespace RuntimeMeshes {

		bool IsPath(std::string_view assetPath)
		{
			return assetPath.starts_with(PathPrefix) && assetPath.ends_with(c_Extension)
				&& assetPath.size() > PathPrefix.size() + c_Extension.size();
		}

		std::string PathFor(std::string_view name)
		{
			return std::string(PathPrefix) + std::string(name) + std::string(c_Extension);
		}

		std::string CheckName(std::string_view name)
		{
			if (name.empty())
				return "A mesh needs a name";
			if (name.size() > c_MaxNameLength)
				return "A mesh's name is 64 characters at most";
			if (name.find_first_of("/\\:*?\"<>|") != std::string_view::npos)
				return "A mesh's name can't have / \\ : * ? \" < > or | in it";
			if (name.front() == ' ' || name.back() == ' ' || name.front() == '.' || name.back() == '.')
				return "A mesh's name can't start or end with a space or a dot";
			return {};
		}

		Ref<RuntimeMesh> Create(const std::string& name, std::string& outError)
		{
			outError = CheckName(name);
			if (!outError.empty())
				return nullptr;
			auto& registry = GetRegistry();
			if (auto it = registry.find(name); it != registry.end())
			{
				it->second->Clear();
				return it->second;
			}
			Ref<RuntimeMesh> mesh = CreateRef<RuntimeMesh>(name);
			registry.emplace(name, mesh);
			return mesh;
		}

		Ref<RuntimeMesh> Find(std::string_view nameOrPath)
		{
			auto& registry = GetRegistry();
			const auto it = registry.find(NameOf(nameOrPath));
			return it != registry.end() ? it->second : nullptr;
		}

		bool Remove(std::string_view nameOrPath)
		{
			auto& registry = GetRegistry();
			const auto it = registry.find(NameOf(nameOrPath));
			if (it == registry.end())
				return false;
			registry.erase(it);
			return true;
		}

		std::vector<std::string> GetNames()
		{
			std::vector<std::string> names;
			for (const auto& [name, mesh] : GetRegistry())
				names.push_back(name);
			return names;
		}

		void UploadChanged()
		{
			if (!Renderer::IsInitialized())
				return;
			for (const auto& [name, mesh] : GetRegistry())
				mesh->GetMesh()->UploadChanges();
		}

		void Clear()
		{
			GetRegistry().clear();
		}

	}

}
