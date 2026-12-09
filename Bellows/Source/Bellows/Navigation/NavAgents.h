#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Core/UUID.h"
#include "Bellows/Navigation/NavMesh.h"

#include <glm/glm.hpp>

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class dtCrowd;

namespace Bellows {

	class NavMesh;
	class Scene;
	struct NavAgentComponent;

	// An agent that stopped at the end of its path in an update.
	struct NavAgentArrival
	{
		UUID Entity = 0;
		bool Reached = true;	// False: the destination can't be reached, and it stopped as close as it could
	};

	// An agent that started or finished crossing a navigation link in an update.
	struct NavLinkCrossing
	{
		UUID Agent = 0;
		UUID Link = 0;			// The NavLink's entity
		bool Finished = false;	// False: it set off
	};

	// Moves a running scene's NavAgent entities with Detour's crowd: each follows its path, slows down
	// to arrive, and steers around walls and other agents. At a navigation link on its path an agent
	// leaves the crowd, crosses the link (a jump's arc, or a ladder's climb) and rejoins on the far side.
	// It's play-time state only, built for the scene's navmesh and rebuilt when that changes (a bake
	// while the game runs, a scene change); an agent in the middle of a link finishes crossing it.
	class SceneNavAgents
	{
	public:
		static constexpr int MaxAgents = 1024;
		static constexpr float MaxStep = 1.0f / 20.0f;	// Seconds per crowd step; a slow frame takes several
		static constexpr int MaxStepsPerUpdate = 4;
		static constexpr float PlacementDistance = 2.0f;	// An agent this far from the navmesh (sideways) is put on it

		SceneNavAgents() = default;
		~SceneNavAgents();
		SceneNavAgents(const SceneNavAgents&) = delete;
		SceneNavAgents& operator=(const SceneNavAgents&) = delete;

		// Moves every agent on by 'seconds' and writes where each got to into its transform (and its
		// RuntimeVelocity). Destinations set since the last update are used first; an agent that
		// arrives (or, when its destination can't be reached, gets as close as it can) loses its
		// destination and stands. Returns those agents, in the scene's order, and adds the links agents
		// set off over or finished crossing to 'crossings'.
		std::vector<NavAgentArrival> Update(Scene& scene, float seconds, std::vector<NavLinkCrossing>& crossings);

		// True while the agent is crossing a link.
		bool IsCrossingLink(UUID entity) const;

		// Agents on the navmesh being moved.
		int GetAgentCount() const { return static_cast<int>(m_Agents.size()); }
	private:
		// A link being crossed: from where the agent left the crowd to the link's start, then over it.
		struct Crossing
		{
			bool Active = false;
			glm::vec3 From { 0.0f }, Start { 0.0f }, End { 0.0f };	// Feet positions
			NavLinkKind Kind = NavLinkKind::Jump;
			UUID Link = 0;
			float Time = 0.0f;			// Seconds since it left the crowd
			float Approach = 0.0f;		// Seconds to the link's start
			float Duration = 0.0f;		// Seconds over the link
			float Climb = 0.0f;			// For a climb: seconds of the first of its two legs
		};

		struct Agent
		{
			int Index = -1;					// In the crowd; -1 while it crosses a link
			glm::vec3 LastPosition { 0.0f };	// The world position the last update wrote
			bool NearGoal = false;			// Within its slowing-down distance of its destination
			Crossing Link;
		};

		void Reset(const Ref<NavMesh>& navMesh);
		// Takes the agent out of the crowd to cross the link it's reached, if it has: just before Detour
		// would start it over the link (which Detour does in a straight line at once), using the corners
		// of the last update. A crowd agent already over a link (Detour started it after all) is taken out
		// too, and crosses from where it is.
		bool TryStartCrossing(Agent& state, const NavAgentComponent& component, float step);
		// Where a crossing has the agent's feet 'time' seconds after it left the crowd.
		static glm::vec3 GetCrossingPosition(const Crossing& crossing, float time);
		void Remove(UUID entity);
		void WarnOnce(UUID entity, const char* message, const std::string& name);
	private:
		Ref<NavMesh> m_NavMesh;
		dtCrowd* m_Crowd = nullptr;
		std::unordered_map<UUID, Agent> m_Agents;
		std::unordered_set<UUID> m_Warned;			// Entities already warned about, so the log isn't flooded
		bool m_WarnedNoNavMesh = false;
	};

}
