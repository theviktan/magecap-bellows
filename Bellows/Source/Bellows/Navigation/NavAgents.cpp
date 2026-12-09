#include "bwpch.h"
#include "Bellows/Navigation/NavAgents.h"

#include "Bellows/Math/Math.h"
#include "Bellows/Navigation/NavMesh.h"
#include "Bellows/Physics/PhysicsWorld.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"

#include <DetourCrowd.h>
#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace Bellows {

	namespace {

		// A teleport: a script or the editor moved the entity further than this since the last update.
		constexpr float c_TeleportDistance = 0.001f;
		// Slower than this (m/s, sideways), an agent keeps facing where it faces.
		constexpr float c_TurnMinSpeed = 0.05f;
		// Detour starts an agent over a link within this many radii of its start (dtCrowd::update).
		constexpr float c_LinkTriggerRadii = 2.25f;
		// The slowest a link is crossed, m/s, so an agent with no speed still gets over one it's on.
		constexpr float c_MinCrossingSpeed = 0.5f;
		// How much slower than walking a ladder is climbed.
		constexpr float c_ClimbSlowdown = 0.5f;

		bool IsFinite(const glm::vec3& value)
		{
			return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
		}

		// 'nearGoal': within its slowing-down distance of where it's going. Separation pushes agents
		// apart over their whole query range, while the pull toward a goal fades as an agent slows to
		// arrive, so near the goal a bystander could hold it short forever; there only avoidance steers.
		dtCrowdAgentParams MakeParams(const NavAgentComponent& agent, bool nearGoal)
		{
			dtCrowdAgentParams params {};
			params.radius = agent.Radius;
			params.height = agent.Height;
			params.maxAcceleration = agent.Acceleration;
			params.maxSpeed = agent.Speed;
			// Detour's own sample uses these multiples of the radius: far enough to see what's coming,
			// near enough to stay cheap in a crowd.
			params.collisionQueryRange = agent.Radius * 12.0f;
			params.pathOptimizationRange = agent.Radius * 30.0f;
			params.updateFlags = DT_CROWD_ANTICIPATE_TURNS | DT_CROWD_OPTIMIZE_VIS | DT_CROWD_OPTIMIZE_TOPO;
			if (agent.AvoidOthers)
			{
				params.updateFlags |= DT_CROWD_OBSTACLE_AVOIDANCE;
				if (!nearGoal)
				{
					params.updateFlags |= DT_CROWD_SEPARATION;
					params.separationWeight = 2.0f;
				}
			}
			params.obstacleAvoidanceType = 0;
			params.queryFilterType = 0;
			return params;
		}

		// Turns 'rotation' about world up, at most 'maxRadians', so its forward (-Z) heads along 'velocity'.
		glm::quat TurnToward(const glm::quat& rotation, const glm::vec3& velocity, float maxRadians)
		{
			const glm::vec3 forward = rotation * glm::vec3(0.0f, 0.0f, -1.0f);
			if (forward.x * forward.x + forward.z * forward.z < 1e-8f)
				return rotation;	// Facing straight up or down: no heading to turn
			const float current = std::atan2(-forward.x, -forward.z);
			const float target = std::atan2(-velocity.x, -velocity.z);
			float delta = std::remainder(target - current, glm::two_pi<float>());
			delta = std::clamp(delta, -maxRadians, maxRadians);
			return glm::angleAxis(delta, glm::vec3(0.0f, 1.0f, 0.0f)) * rotation;
		}

	}

	SceneNavAgents::~SceneNavAgents()
	{
		dtFreeCrowd(m_Crowd);
	}

	void SceneNavAgents::Reset(const Ref<NavMesh>& navMesh)
	{
		dtFreeCrowd(m_Crowd);
		m_Crowd = nullptr;
		// Agents over a link finish crossing it (it no longer needs the navmesh), then join the new crowd;
		// with no navmesh at all they stand where they are, as every agent does then.
		std::erase_if(m_Agents, [&navMesh](const auto& entry) { return !navMesh || !entry.second.Link.Active; });
		m_NavMesh = navMesh;
		if (!navMesh)
			return;

		m_Crowd = dtAllocCrowd();
		if (!m_Crowd || !m_Crowd->init(MaxAgents, NavAgentComponent::MaxRadius, navMesh->GetDetourNavMesh()))
		{
			BW_CORE_ERROR("Navigation: couldn't start moving agents on the navmesh (out of memory)");
			dtFreeCrowd(m_Crowd);
			m_Crowd = nullptr;
			return;
		}
		m_Crowd->getEditableFilter(0)->setIncludeFlags(NavMesh::WalkableFlag);
	}

	void SceneNavAgents::Remove(UUID entity)
	{
		auto it = m_Agents.find(entity);
		if (it == m_Agents.end())
			return;
		if (m_Crowd && it->second.Index >= 0)
			m_Crowd->removeAgent(it->second.Index);
		m_Agents.erase(it);
	}

	bool SceneNavAgents::IsCrossingLink(UUID entity) const
	{
		const auto it = m_Agents.find(entity);
		return it != m_Agents.end() && it->second.Link.Active;
	}

	glm::vec3 SceneNavAgents::GetCrossingPosition(const Crossing& crossing, float time)
	{
		if (time < crossing.Approach)
			return glm::mix(crossing.From, crossing.Start, time / crossing.Approach);
		const float u = std::clamp((time - crossing.Approach) / crossing.Duration, 0.0f, 1.0f);
		if (crossing.Kind == NavLinkKind::Jump)
		{
			// An arc over the straight line, highest halfway, higher for a longer jump.
			const float across = glm::length(glm::vec2(crossing.End.x - crossing.Start.x, crossing.End.z - crossing.Start.z));
			const float peak = 0.35f + 0.25f * across;
			return glm::mix(crossing.Start, crossing.End, u) + glm::vec3(0.0f, 4.0f * peak * u * (1.0f - u), 0.0f);
		}
		// A climb goes straight up or down at the lower end's spot, and across at the upper end's height:
		// up the ladder then onto the top, or over the edge then down the ladder.
		const bool up = crossing.End.y >= crossing.Start.y;
		const glm::vec3 lower = up ? crossing.Start : crossing.End;
		const glm::vec3 corner(lower.x, up ? crossing.End.y : crossing.Start.y, lower.z);
		const float first = crossing.Climb / crossing.Duration;
		if (u < first)
			return glm::mix(crossing.Start, corner, u / first);
		return first < 1.0f ? glm::mix(corner, crossing.End, (u - first) / (1.0f - first)) : crossing.End;
	}

	bool SceneNavAgents::TryStartCrossing(Agent& state, const NavAgentComponent& component, float step)
	{
		const dtCrowdAgent* agent = m_Crowd->getAgent(state.Index);
		const dtNavMesh* navMesh = m_NavMesh->GetDetourNavMesh();
		const glm::vec3 feet(agent->npos[0], agent->npos[1], agent->npos[2]);
		glm::vec3 start(0.0f), end(0.0f);
		dtPolyRef link = 0;

		if (agent->state == DT_CROWDAGENT_STATE_WALKING && agent->ncorners > 0
			&& (agent->cornerFlags[agent->ncorners - 1] & DT_STRAIGHTPATH_OFFMESH_CONNECTION))
		{
			// About to reach the link: within Detour's trigger distance, plus as far as it could walk in two steps.
			const float* corner = &agent->cornerVerts[(agent->ncorners - 1) * 3];
			const float reach = agent->params.radius * c_LinkTriggerRadii + agent->params.maxSpeed * step * 2.0f + 0.05f;
			if (glm::length(glm::vec2(corner[0] - feet.x, corner[2] - feet.z)) > reach)
				return false;
			// Which way it's crossed: from the polygon before the link on the agent's path.
			link = agent->cornerPolys[agent->ncorners - 1];
			const dtPolyRef* path = agent->corridor.getPath();
			const int pathCount = agent->corridor.getPathCount();
			dtPolyRef before = 0;
			for (int i = 1; i < pathCount && !before; i++)
				before = path[i] == link ? path[i - 1] : 0;
			if (!before || dtStatusFailed(navMesh->getOffMeshConnectionPolyEndPoints(before, link, &start.x, &end.x)))
				return false;
		}
		else if (agent->state == DT_CROWDAGENT_STATE_OFFMESH)
		{
			// Detour set off over a link first: the link's end nearest the agent is where it started.
			float nearest = std::numeric_limits<float>::max();
			for (int t = 0; t < navMesh->getMaxTiles(); t++)
			{
				const dtMeshTile* tile = navMesh->getTile(t);
				if (!tile || !tile->header)
					continue;
				for (int c = 0; c < tile->header->offMeshConCount; c++)
				{
					// Its ends as Detour joined them to the navmesh: the link polygon's two corners.
					const dtOffMeshConnection& connection = tile->offMeshCons[c];
					const dtPoly& poly = tile->polys[connection.poly];
					const float* ends[2] = { &tile->verts[poly.verts[0] * 3], &tile->verts[poly.verts[1] * 3] };
					for (int side = 0; side < 2; side++)
					{
						if (side == 1 && !(connection.flags & DT_OFFMESH_CON_BIDIR))
							continue;
						const glm::vec3 from(ends[side][0], ends[side][1], ends[side][2]);
						const float distance = glm::distance(from, feet);
						if (distance < nearest)
						{
							nearest = distance;
							start = from;
							end = glm::vec3(ends[1 - side][0], ends[1 - side][1], ends[1 - side][2]);
							link = navMesh->getPolyRefBase(tile) | static_cast<dtPolyRef>(connection.poly);
						}
					}
				}
			}
			if (!link)
				return false;
		}
		else
			return false;

		const dtOffMeshConnection* connection = navMesh->getOffMeshConnectionByRef(link);
		const NavMeshLinkInfo* info = connection ? m_NavMesh->GetLinkInfo(connection->userId) : nullptr;
		Crossing& crossing = state.Link;
		crossing = Crossing();
		crossing.Active = true;
		crossing.From = feet;
		crossing.Start = start;
		crossing.End = end;
		crossing.Kind = info ? info->Kind : NavLinkKind::Jump;
		crossing.Link = info ? info->Entity : UUID(0);
		const float speed = std::max(component.Speed, c_MinCrossingSpeed);
		crossing.Approach = glm::distance(feet, start) / speed;
		const float across = glm::length(glm::vec2(end.x - start.x, end.z - start.z));
		const float rise = std::abs(end.y - start.y);
		if (crossing.Kind == NavLinkKind::Jump)
		{
			crossing.Duration = std::max(0.4f, std::max(across, rise) / speed);
		}
		else
		{
			const float vertical = std::max(rise / (speed * c_ClimbSlowdown), 0.05f);
			const float horizontal = std::max(across / speed, 0.05f);
			const bool up = end.y >= start.y;
			crossing.Duration = vertical + horizontal;
			crossing.Climb = up ? vertical : horizontal;
		}
		m_Crowd->removeAgent(state.Index);
		state.Index = -1;
		return true;
	}

	void SceneNavAgents::WarnOnce(UUID entity, const char* message, const std::string& name)
	{
		if (m_Warned.insert(entity).second)
			BW_CORE_WARN("Navigation: '{}' {}", name, message);
	}

	std::vector<NavAgentArrival> SceneNavAgents::Update(Scene& scene, float seconds, std::vector<NavLinkCrossing>& crossings)
	{
		std::vector<NavAgentArrival> arrivals;

		// A new navmesh (baked while the game runs, or a new scene's) gets a new crowd. The agents join
		// it below, and walk on toward the destinations they had.
		if (scene.GetNavMesh() != m_NavMesh)
		{
			Reset(scene.GetNavMesh());
			for (entt::entity handle : scene.GetAllEntitiesWith<NavAgentComponent>())
			{
				NavAgentComponent& agent = scene.GetRegistry().get<NavAgentComponent>(handle);
				if (!IsCrossingLink(Entity(handle, &scene).GetUUID()))
					agent.RuntimeDestinationChanged = agent.RuntimeDestination.has_value();
			}
		}

		// Agents whose entity, or whose NavAgent, is gone, and those turned off: they rejoin when turned on,
		// still heading where they were going.
		std::vector<UUID> gone;
		for (const auto& [uuid, agent] : m_Agents)
		{
			Entity entity = scene.TryGetEntityByUUID(uuid);
			if (!entity || !entity.HasComponent<NavAgentComponent>() || scene.IsPendingDestroy(entity))
				gone.push_back(uuid);
			else if (!scene.IsActiveInHierarchy(entity))
			{
				gone.push_back(uuid);
				NavAgentComponent& component = entity.GetComponent<NavAgentComponent>();
				component.RuntimeDestinationChanged |= component.RuntimeDestination.has_value();
				component.RuntimeVelocity = glm::vec3(0.0f);
			}
		}
		for (UUID uuid : gone)
			Remove(uuid);

		auto view = scene.GetActiveEntitiesWith<NavAgentComponent>();
		if (!m_Crowd)
		{
			if (view.begin() != view.end() && !m_WarnedNoNavMesh)
			{
				BW_CORE_WARN("Navigation: this scene has NavAgents but no navmesh to walk on: bake one in Scene Settings > Navigation");
				m_WarnedNoNavMesh = true;
			}
			for (entt::entity handle : view)
				view.get<NavAgentComponent>(handle).RuntimeVelocity = glm::vec3(0.0f);
			return arrivals;
		}

		const dtNavMeshQuery* query = m_Crowd->getNavMeshQuery();
		const dtQueryFilter* filter = m_Crowd->getFilter(0);
		auto findNearest = [&](const glm::vec3& point, float height, dtPolyRef& outRef, glm::vec3& outPoint)
		{
			const float extents[3] = { PlacementDistance, std::max(PlacementDistance, height), PlacementDistance };
			outRef = 0;
			return dtStatusSucceed(query->findNearestPoly(&point.x, extents, filter, &outRef, &outPoint.x)) && outRef != 0;
		};
		// Hands the crowd the agent's new destination, or stops it when it has none it can stand at.
		auto sendToDestination = [&](NavAgentComponent& agent, const Agent& state)
		{
			agent.RuntimeDestinationChanged = false;
			dtPolyRef ref = 0;
			glm::vec3 target(0.0f);
			if (agent.RuntimeDestination && IsFinite(*agent.RuntimeDestination) && findNearest(*agent.RuntimeDestination, agent.Height, ref, target))
			{
				m_Crowd->requestMoveTarget(state.Index, ref, &target.x);
			}
			else
			{
				// Stopped, or sent somewhere no agent can stand: it stands where it is.
				agent.RuntimeDestination.reset();
				m_Crowd->resetMoveTarget(state.Index);
			}
		};

		// Join, follow teleports, take new settings and destinations.
		std::vector<Entity> moving;
		std::vector<Entity> crossing;
		for (entt::entity handle : view)
		{
			Entity entity(handle, &scene);
			if (scene.IsPendingDestroy(entity))
				continue;
			NavAgentComponent& agent = view.get<NavAgentComponent>(handle);
			agent.Clamp();
			agent.RuntimeVelocity = glm::vec3(0.0f);
			const UUID uuid = entity.GetUUID();

			const RigidBodyComponent* body = entity.TryGetComponent<RigidBodyComponent>();
			if (body && body->Type == RigidBodyType::Dynamic)
			{
				Remove(uuid);
				WarnOnce(uuid, "has a NavAgent on a dynamic rigid body, so it stands still: make the body Kinematic (or remove it) to let the agent walk", entity.GetName());
				continue;
			}

			const glm::vec3 position = scene.GetWorldPosition(entity);
			if (!IsFinite(position))
			{
				Remove(uuid);
				continue;
			}
			const glm::vec3 feet = position - glm::vec3(0.0f, agent.BaseOffset, 0.0f);

			auto it = m_Agents.find(uuid);
			if (it != m_Agents.end() && glm::distance(position, it->second.LastPosition) > c_TeleportDistance)
			{
				// Moved by something else: it rejoins where it was put (off any link it was crossing), still
				// heading where it was going.
				Remove(uuid);
				it = m_Agents.end();
				agent.RuntimeDestinationChanged |= agent.RuntimeDestination.has_value();
			}
			if (it != m_Agents.end() && it->second.Link.Active)
			{
				crossing.push_back(entity);
				continue;
			}
			if (it == m_Agents.end())
			{
				dtPolyRef ref = 0;
				glm::vec3 start(0.0f);
				if (!findNearest(feet, agent.Height, ref, start))
				{
					WarnOnce(uuid, "is too far from the navmesh to walk on it", entity.GetName());
					continue;
				}
				const dtCrowdAgentParams params = MakeParams(agent, false);
				const int index = m_Crowd->addAgent(&start.x, &params);
				if (index < 0)
				{
					WarnOnce(uuid, "can't walk: the scene already has the most NavAgents (1024) moving", entity.GetName());
					continue;
				}
				m_Warned.erase(uuid);
				it = m_Agents.emplace(uuid, Agent { index, position }).first;
				agent.RuntimeDestinationChanged |= agent.RuntimeDestination.has_value();
			}
			else
			{
				const dtCrowdAgentParams params = MakeParams(agent, it->second.NearGoal && agent.RuntimeDestination.has_value());
				m_Crowd->updateAgentParameters(it->second.Index, &params);
			}

			if (agent.RuntimeDestinationChanged)
				sendToDestination(agent, it->second);
			moving.push_back(entity);
		}

		// Agents that reach a link leave the crowd to cross it. Checked before each step and after the last,
		// so Detour never gets to start one over a link itself.
		auto startCrossings = [&](float step)
		{
			for (Entity entity : moving)
			{
				Agent& state = m_Agents.at(entity.GetUUID());
				if (state.Index >= 0 && TryStartCrossing(state, entity.GetComponent<NavAgentComponent>(), step))
					crossings.push_back({ entity.GetUUID(), state.Link.Link, false });
			}
		};

		// Small steps, so a slow frame doesn't send agents through walls.
		if (std::isfinite(seconds) && seconds > 0.0f)
		{
			const int steps = std::min(MaxStepsPerUpdate, static_cast<int>(std::ceil(seconds / MaxStep)));
			const float step = std::min(seconds / static_cast<float>(steps), MaxStep);
			for (int i = 0; i < steps; i++)
			{
				startCrossings(step);
				m_Crowd->update(step, nullptr);
			}
			startCrossings(step);
		}

		// Where each got to. The navmesh keeps heights in whole cells, so it lies up to a cell above the
		// colliders it was baked from (and its detail up to another cell off): the ground found there is
		// where the agent stands.
		PhysicsWorld* physics = scene.GetPhysicsWorld();
		const float cell = m_NavMesh->GetCellHeight();
		for (Entity entity : moving)
		{
			NavAgentComponent& agent = entity.GetComponent<NavAgentComponent>();
			Agent& state = m_Agents.at(entity.GetUUID());
			if (state.Index < 0)
			{
				// It set off over a link this update: it stands where it left the crowd until the next.
				state.LastPosition = scene.GetWorldPosition(entity);
				continue;
			}
			const dtCrowdAgent* crowdAgent = m_Crowd->getAgent(state.Index);
			const glm::vec3 feet(crowdAgent->npos[0], crowdAgent->npos[1], crowdAgent->npos[2]);
			const glm::vec3 velocity(crowdAgent->vel[0], crowdAgent->vel[1], crowdAgent->vel[2]);
			if (!IsFinite(feet) || !IsFinite(velocity))
				continue;
			agent.RuntimeVelocity = velocity;

			glm::vec3 translation(0.0f), scale(1.0f);
			glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
			if (Math::DecomposeTransform(scene.GetWorldTransform(entity), translation, rotation, scale))
			{
				const float sidewaysSpeed = std::sqrt(velocity.x * velocity.x + velocity.z * velocity.z);
				if (agent.TurnSpeed > 0.0f && sidewaysSpeed > c_TurnMinSpeed && std::isfinite(seconds) && seconds > 0.0f)
					rotation = TurnToward(rotation, velocity, glm::radians(agent.TurnSpeed) * seconds);
				glm::vec3 ground = feet;
				RaycastHit hit;
				if (physics && physics->RaycastStatic(feet + glm::vec3(0.0f, cell, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), cell * 3.0f, hit, entity.GetUUID()))
					ground.y = hit.Point.y;
				translation = ground + glm::vec3(0.0f, agent.BaseOffset, 0.0f);
				scene.SetWorldTransform(entity, glm::translate(glm::mat4(1.0f), translation) * glm::mat4_cast(rotation) * glm::scale(glm::mat4(1.0f), scale));
			}
			state.LastPosition = scene.GetWorldPosition(entity);

			// Arrived: at the end of a path that's found, within the stopping distance (sideways, and
			// within its height up or down). Detour keeps replanning a path that can't reach its goal,
			// so a replan doesn't stop an arrival: the path's end stays where the agent is going.
			state.NearGoal = false;
			if (agent.RuntimeDestination && crowdAgent->targetState == DT_CROWDAGENT_TARGET_VALID)
			{
				const float* end = crowdAgent->corridor.getTarget();
				const glm::vec2 offset(end[0] - feet.x, end[2] - feet.z);
				state.NearGoal = glm::length(offset) <= agent.Radius * 2.0f + agent.StoppingDistance;
				if (glm::length(offset) <= agent.StoppingDistance && std::abs(end[1] - feet.y) <= agent.Height)
				{
					arrivals.push_back({ entity.GetUUID(), !crowdAgent->partial });
					agent.RuntimeDestination.reset();
					m_Crowd->resetMoveTarget(state.Index);
				}
			}
			else if (agent.RuntimeDestination && crowdAgent->targetState == DT_CROWDAGENT_TARGET_FAILED)
			{
				// No path at all: it stays where it is, as close as it can get, and scripts waiting hear so.
				arrivals.push_back({ entity.GetUUID(), false });
				agent.RuntimeDestination.reset();
				m_Crowd->resetMoveTarget(state.Index);
			}
		}

		// Agents over links: along the jump's arc or the ladder, then back into the crowd at the far end.
		for (Entity entity : crossing)
		{
			NavAgentComponent& agent = entity.GetComponent<NavAgentComponent>();
			Agent& state = m_Agents.at(entity.GetUUID());
			Crossing& link = state.Link;
			const float elapsed = std::isfinite(seconds) && seconds > 0.0f ? seconds : 0.0f;
			const glm::vec3 before = GetCrossingPosition(link, link.Time);
			link.Time += elapsed;
			const bool done = link.Time >= link.Approach + link.Duration;
			const glm::vec3 feet = done ? link.End : GetCrossingPosition(link, link.Time);
			agent.RuntimeVelocity = elapsed > 0.0f ? (feet - before) / elapsed : glm::vec3(0.0f);

			glm::vec3 translation(0.0f), scale(1.0f);
			glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
			if (Math::DecomposeTransform(scene.GetWorldTransform(entity), translation, rotation, scale))
			{
				const glm::vec3 heading = link.Time < link.Approach ? link.Start - link.From : link.End - link.Start;
				if (agent.TurnSpeed > 0.0f && elapsed > 0.0f && heading.x * heading.x + heading.z * heading.z > 1e-6f)
					rotation = TurnToward(rotation, heading, glm::radians(agent.TurnSpeed) * elapsed);
				translation = feet + glm::vec3(0.0f, agent.BaseOffset, 0.0f);
				scene.SetWorldTransform(entity, glm::translate(glm::mat4(1.0f), translation) * glm::mat4_cast(rotation) * glm::scale(glm::mat4(1.0f), scale));
			}
			state.LastPosition = scene.GetWorldPosition(entity);
			if (!done)
				continue;

			crossings.push_back({ entity.GetUUID(), link.Link, true });
			link = Crossing();
			dtPolyRef ref = 0;
			glm::vec3 landing(0.0f);
			const dtCrowdAgentParams params = MakeParams(agent, false);
			const int index = findNearest(feet, agent.Height, ref, landing) ? m_Crowd->addAgent(&landing.x, &params) : -1;
			if (index < 0)
			{
				// It rejoins in a later update, where it landed, as any agent would.
				m_Agents.erase(entity.GetUUID());
				agent.RuntimeDestinationChanged |= agent.RuntimeDestination.has_value();
				continue;
			}
			state.Index = index;
			sendToDestination(agent, state);
		}
		return arrivals;
	}

}
