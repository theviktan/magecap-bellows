#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Renderer/LightProbes.h"
#include "Bellows/Scene/Entity.h"

#include <glm/glm.hpp>

#include <string>
#include <vector>

namespace Bellows {

	class Scene;
	class SceneRenderer;

	// A GI Volume's box in the world: its Size along the entity's axes, through its world transform (scale
	// included). The box runs from -0.5 to 0.5 on each axis.
	glm::mat4 GetGIVolumeBox(Scene& scene, Entity entity);

	// The surfaces of a scene's meshes, for telling probes in the open from probes inside walls and floors,
	// which see mostly the backs of surfaces around them. Meshes are as last loaded (render the scene once
	// first); ones without CPU data (none, as made) are left out.
	class BakeGeometry
	{
	public:
		explicit BakeGeometry(Scene& scene);
		~BakeGeometry();

		BakeGeometry(const BakeGeometry&) = delete;
		BakeGeometry& operator=(const BakeGeometry&) = delete;

		// Of rays from 'point' spread evenly over every direction and reaching 'distance', the share whose
		// first hit is the back of a surface.
		float BackfaceShare(const glm::vec3& point, float distance) const;
		size_t GetMeshCount() const;
	private:
		struct Data;
		Scope<Data> m_Data;
	};

	// Bakes every GI Volume of a scene. Each gets a grid of probes filling its box; probes inside walls
	// are found first and left out. Then, once for each bounce, every other probe looks around in six
	// 90-degree views of the scene lit by its lights, its sky where it's seen and the last bounce's
	// probes, and keeps what it saw as spherical harmonics (LightProbes.h). The scene itself isn't
	// changed: it's drawn from a copy, and the result is taken at the end.
	//
	// Step does a few probes at a time, so the editor can show progress and stay responsive.
	class GIBake
	{
	public:
		static constexpr uint32_t c_CaptureSize = 32;			// Pixels across each of a probe's six views
		static constexpr float c_InvalidBackfaceShare = 0.25f;	// A probe seeing more backs than this is inside something

		// Null, with the reason in 'error', when the scene has no GI Volume.
		static Scope<GIBake> Start(const Ref<Scene>& scene, std::string& error);
		~GIBake();

		GIBake(const GIBake&) = delete;
		GIBake& operator=(const GIBake&) = delete;

		// Captures up to 'probes' more probes; true once every bounce of every volume is done.
		bool Step(uint32_t probes);
		bool IsDone() const;
		// 0 to 1, across every bounce.
		float GetProgress() const;
		// For the editor: "Bounce 2 of 3: probe 120 of 480", or "Done".
		std::string GetStatus() const;
		uint32_t GetProbeCount() const;		// Of every volume, valid or not
		uint32_t GetValidProbeCount() const;
		// The baked probes, once done (null before).
		Ref<LightProbeData> GetResult() const;
	private:
		GIBake() = default;
		void CaptureProbe(LightProbeGrid& target, size_t index, const glm::vec3& position);
		void FinishBounce();
	private:
		Ref<Scene> m_Scene;							// The copy the bake draws
		Scope<SceneRenderer> m_Renderer;
		Ref<LightProbeData> m_Lit;					// The last bounce's probes, which light the scene being drawn
		Scope<LightProbeData> m_Next;				// This bounce's, filling in
		Ref<LightProbeData> m_Result;
		std::vector<uint32_t> m_Bounces;			// Per grid
		uint32_t m_MaxBounces = 1;
		uint32_t m_Bounce = 0;
		size_t m_Grid = 0;
		size_t m_Probe = 0;
		uint64_t m_CapturesDone = 0;
		uint64_t m_CapturesTotal = 0;
	};

}
