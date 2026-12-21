#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Renderer/Mesh.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	// A mesh a script builds from points and triangles, and may change every frame. What the script gave is
	// kept as it was given (points, triangles, and optionally normals, UVs and colors); the Mesh drawn and collided
	// with is made from it at every change. Anything that takes a mesh path takes its path
	// ("Runtime/Meshes/<name>.glb"): a Mesh Renderer, Mesh Instances, a Path Spawner.
	class RuntimeMesh
	{
	public:
		static constexpr size_t MaxPoints = 1000000;
		static constexpr size_t MaxTriangles = 2000000;

		explicit RuntimeMesh(std::string name);

		const std::string& GetName() const { return m_Name; }
		const std::string& GetPath() const { return m_Path; }
		// The mesh to draw. The same object for the RuntimeMesh's whole life, its geometry replaced at each change.
		const Ref<Mesh>& GetMesh() const { return m_Mesh; }

		const std::vector<glm::vec3>& GetPoints() const { return m_Points; }
		const std::vector<glm::vec3>& GetNormals() const { return m_Normals; }
		const std::vector<glm::vec2>& GetUVs() const { return m_UVs; }
		const std::vector<uint32_t>& GetTriangles() const { return m_Triangles; }
		// Empty when it has no point colors (drawn white, so just the material's color).
		const std::vector<glm::vec4>& GetColors() const { return m_Colors; }
		// True when the normals are worked out from the triangles (none were given), again at every change.
		bool HasAutoNormals() const { return m_AutoNormals; }

		// Builds it anew: three triangle indices per triangle, counter-clockwise seen from the front. Empty
		// normals are worked out from the triangles (smooth where triangles share a point); empty UVs are 0;
		// colors (linear RGBA, multiplying the material's color) are none when empty. Returns why it can't,
		// with nothing changed, or an empty string.
		std::string Set(std::vector<glm::vec3> points, std::vector<uint32_t> triangles,
			std::vector<glm::vec3> normals, std::vector<glm::vec2> uvs, std::vector<glm::vec4> colors = {});
		// Moves the points, as many as before (the triangles stay). Worked-out normals are worked out again.
		std::string SetPoints(std::vector<glm::vec3> points);
		// Normals of its own, one per point; from then on they aren't worked out until the next Set.
		std::string SetNormals(std::vector<glm::vec3> normals);
		std::string SetUVs(std::vector<glm::vec2> uvs);
		// One color per point, or none (an empty list).
		std::string SetColors(std::vector<glm::vec4> colors);
		// Empties it: nothing is drawn or collided with until it's built again.
		void Clear();

		// Writes it as a binary glTF (.glb): one mesh with its points, normals, UVs, colors and triangles, and a
		// plain white material. Returns why it couldn't, or an empty string.
		std::string SaveGLB(const std::filesystem::path& file) const;

		// Smooth normals for these triangles: each point's is the sum of its triangles' (bigger triangles
		// count more), normalized. A point on no triangle faces up.
		static std::vector<glm::vec3> ComputeNormals(const std::vector<glm::vec3>& points, const std::vector<uint32_t>& triangles);
	private:
		void Rebuild();
	private:
		std::string m_Name;
		std::string m_Path;
		std::vector<glm::vec3> m_Points;
		std::vector<glm::vec3> m_Normals;
		std::vector<glm::vec2> m_UVs;
		std::vector<glm::vec4> m_Colors;
		std::vector<uint32_t> m_Triangles;
		bool m_AutoNormals = true;
		Ref<Mesh> m_Mesh;
	};

	// The meshes scripts made, by name. They last until the project closes (AssetManager::ClearCache), so
	// they carry over from one scene to the next, as script-made textures do.
	namespace RuntimeMeshes {

		constexpr std::string_view PathPrefix = "Runtime/Meshes/";

		bool IsPath(std::string_view assetPath);
		// "Runtime/Meshes/<name>.glb".
		std::string PathFor(std::string_view name);
		// Why a name can't be used, or nothing when it can: 1 to 64 characters, none of / \ : * ? " < > |.
		std::string CheckName(std::string_view name);

		// A new, empty mesh, or the one with that name already, emptied (so a game that builds its meshes on
		// start can be played again in the editor). Null with 'outError' set for a bad name.
		Ref<RuntimeMesh> Create(const std::string& name, std::string& outError);
		// By name or by path; null when there's none.
		Ref<RuntimeMesh> Find(std::string_view nameOrPath);
		// Forgets it. Whatever still holds its Mesh (a Mesh Renderer) keeps its last geometry.
		bool Remove(std::string_view nameOrPath);
		std::vector<std::string> GetNames();

		// Sends every changed mesh's geometry to the GPU. Called before a scene is drawn.
		void UploadChanged();
		void Clear();

	}

}
