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
	// A Reflection Probe's box in the world, the same way.
	glm::mat4 GetReflectionProbeBox(Scene& scene, Entity entity);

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

	// Bakes every GI Volume and Reflection Probe of a scene. Each volume gets a grid of probes filling its
	// box; probes inside walls are found first and left out. Then, once for each bounce, every other probe
	// looks around in six 90-degree views of the scene lit by its lights, its sky where it's seen and the
	// last bounce's probes, and keeps what it saw as spherical harmonics (LightProbes.h). Last, each
	// Reflection Probe looks around the same way, lit by the finished probes, and keeps its six views. The
	// scene itself isn't changed: it's drawn from a copy, and the result is taken at the end.
	//
	// Step does a few probes at a time, so the editor can show progress and stay responsive.
	class GIBake
	{
	public:
		static constexpr uint32_t c_CaptureSize = 32;			// Pixels across each of a probe's six views
		static constexpr float c_InvalidBackfaceShare = 0.25f;	// A probe seeing more backs than this is inside something

		// Null, with the reason in 'error', when the scene has no GI Volume or Reflection Probe.
		static Scope<GIBake> Start(const Ref<Scene>& scene, std::string& error);
		~GIBake();

		GIBake(const GIBake&) = delete;
		GIBake& operator=(const GIBake&) = delete;

		// Captures up to 'probes' more probes (a Reflection Probe counts as c_ReflectionProbeCost); true once
		// every bounce of every volume, and every Reflection Probe, is done.
		bool Step(uint32_t probes);
		bool IsDone() const;
		// 0 to 1, across every bounce and the Reflection Probes.
		float GetProgress() const;
		// For the editor: "Bounce 2 of 3: probe 120 of 480", "Reflections: probe 1 of 2", or "Done".
		std::string GetStatus() const;
		uint32_t GetProbeCount() const;		// Of every volume, valid or not
		uint32_t GetValidProbeCount() const;
		uint32_t GetReflectionProbeCount() const;
		// A Reflection Probe's six views have 16 times the pixels of a GI probe's: it counts as this many.
		static constexpr uint32_t c_ReflectionProbeCost = 16;
		// The baked probes, once done (null before).
		Ref<LightProbeData> GetResult() const;
	private:
		GIBake() = default;
		void CaptureProbe(LightProbeGrid& target, size_t index, const glm::vec3& position);
		void CaptureReflectionProbe(ReflectionProbeCapture& capture);
		void FinishBounce();
	private:
		Ref<Scene> m_Scene;							// The copy the bake draws
		Scope<SceneRenderer> m_Renderer;
		Scope<SceneRenderer> m_ReflectionRenderer;	// Made when the first Reflection Probe is captured
		Ref<LightProbeData> m_Lit;					// The last bounce's probes, which light the scene being drawn
		Scope<LightProbeData> m_Next;				// This bounce's, filling in
		Ref<LightProbeData> m_Result;
		std::vector<uint32_t> m_Bounces;			// Per grid
		uint32_t m_MaxBounces = 1;
		uint32_t m_Bounce = 0;
		size_t m_Grid = 0;
		size_t m_Probe = 0;
		uint64_t m_CapturesDone = 0;
		uint64_t m_CapturesTotal = 0;		// GI probes' captures
		std::vector<ReflectionProbeCapture> m_Reflections;	// Placed when started, captured after the bounces
		size_t m_Reflection = 0;
		bool m_Reflecting = false;
	};

}
