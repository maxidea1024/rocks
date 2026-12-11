//
// Copyright (c) 2009-2010 Mikko Mononen memon@inside.org
//
// This software is provided 'as-is', without any express or implied
// warranty.  In no event will the authors be held liable for any damages
// arising from the use of this software.
// Permission is granted to anyone to use this software for any purpose,
// including commercial applications, and to alter it and redistribute it
// freely, subject to the following restrictions:
// 1. The origin of this software must not be misrepresented; you must not
//    claim that you wrote the original software. If you use this software
//    in a product, an acknowledgment in the product documentation would be
//    appreciated but is not required.
// 2. Altered source versions must be plainly marked as such, and must not be
//    misrepresented as being the original software.
// 3. This notice may not be removed or altered from any source distribution.
//

#include <string.h>
#include <float.h>
#include <stdlib.h>
#include <new>
#include "DetourCrowd.h"
#include "DetourNavMesh.h"
#include "DetourNavMeshQuery.h"
#include "DetourObstacleAvoidance.h"
#include "DetourCommon.h"
#include "DetourMath.h"
#include "DetourAssert.h"
#include "DetourAlloc.h"


dtCrowd* dtAllocCrowd()
{
	void* mem = dtAlloc(sizeof(dtCrowd), DT_ALLOC_PERM);
	if (!mem) return 0;
	return new(mem) dtCrowd;
}

void dtFreeCrowd(dtCrowd* ptr)
{
	if (!ptr) return;
	ptr->~dtCrowd();
	dtFree(ptr);
}


static const int MAX_ITERS_PER_UPDATE = 100;

static const int MAX_PATHQUEUE_NODES = 4096;
static const int MAX_COMMON_NODES = 512;

inline float tween(const float t, const float t0, const float t1)
{
	return dtClamp((t-t0) / (t1-t0), 0.0f, 1.0f);
}

// ROCKS: Unreal Engine corner and off-mesh constants (Docs/Design/Navigation 7.6).
static const float EARLY_REACH_RADII = 4.0f;           // early reach distance in agent radii
static const float OFFMESH_END_DISTANCE = 5.0f;        // 2D distance to the end point that ends an off-mesh move
static const float OFFMESH_LINK_DEVIATION_RADII = 2.0f; // off the link line farther than this heads for the end

// ROCKS: squared 3D distance from a point to a segment (Unreal Engine dtDistancePtSegSqr).
static float distancePtSegSqr(const float* pt, const float* p, const float* q)
{
	float pq[3], d[3];
	dtVsub(pq, q, p);
	dtVsub(d, pt, p);
	const float lenSqr = dtVlenSqr(pq);
	float t = lenSqr > 0.0f ? dtVdot(pq, d) / lenSqr : 0.0f;
	t = dtClamp(t, 0.0f, 1.0f);
	float closest[3];
	dtVmad(closest, p, pq, t);
	return dtVdistSqr(pt, closest);
}

bool dtCrowdSingleAreaFilter::passFilter(const dtPolyRef ref, const dtMeshTile* tile, const dtPoly* poly) const
{
	return poly->getArea() == m_area && dtQueryFilter::passFilter(ref, tile, poly);
}

// ROCKS: agent parameters the crowd divides by or indexes with (Unreal Engine does not check them).
static bool agentParamsValid(const dtCrowdAgentParams* params)
{
	return params && params->avoidanceQueryMultiplier > 0.0f &&
		params->obstacleAvoidanceType < DT_CROWD_MAX_OBSTAVOIDANCE_PARAMS;
}

static void integrate(dtCrowdAgent* ag, const float dt)
{
	// Fake dynamic constraint.
	const float maxDelta = ag->params.maxAcceleration * dt;
	float dv[3];
	dtVsub(dv, ag->nvel, ag->vel);
	float ds = dtVlen(dv);
	if (ds > maxDelta)
		dtVscale(dv, dv, maxDelta/ds);
	dtVadd(ag->vel, ag->vel, dv);
	
	// Integrate
	if (dtVlen(ag->vel) > 0.0001f)
		dtVmad(ag->npos, ag->npos, ag->vel, dt);
	else
		dtVset(ag->vel,0,0,0);
}

static bool overOffmeshConnection(const dtCrowdAgent* ag, const float radius)
{
	if (!ag->ncorners)
		return false;
	
	const bool offMeshConnection = (ag->cornerFlags[ag->ncorners-1] & DT_STRAIGHTPATH_OFFMESH_CONNECTION) ? true : false;
	if (offMeshConnection)
	{
		const float distSq = dtVdist2DSqr(ag->npos, &ag->cornerVerts[(ag->ncorners-1)*3]);
		if (distSq < radius*radius)
			return true;
	}
	
	return false;
}

static float getDistanceToGoal(const dtCrowdAgent* ag, const float range)
{
	if (!ag->ncorners)
		return range;
	
	const bool endOfPath = (ag->cornerFlags[ag->ncorners-1] & DT_STRAIGHTPATH_END) ? true : false;
	if (endOfPath)
		return dtMin(dtVdist2D(ag->npos, &ag->cornerVerts[(ag->ncorners-1)*3]), range);
	
	return range;
}

static void calcSmoothSteerDirection(const dtCrowdAgent* ag, float* dir)
{
	if (!ag->ncorners)
	{
		dtVset(dir, 0,0,0);
		return;
	}
	
	const int ip0 = 0;
	const int ip1 = dtMin(1, ag->ncorners-1);
	const float* p0 = &ag->cornerVerts[ip0*3];
	const float* p1 = &ag->cornerVerts[ip1*3];
	
	float dir0[3], dir1[3];
	dtVsub(dir0, p0, ag->npos);
	dtVsub(dir1, p1, ag->npos);
	dir0[1] = 0;
	dir1[1] = 0;
	
	float len0 = dtVlen(dir0);
	float len1 = dtVlen(dir1);
	if (len1 > 0.001f)
		dtVscale(dir1,dir1,1.0f/len1);
	
	dir[0] = dir0[0] - dir1[0]*len0*0.5f;
	dir[1] = 0;
	dir[2] = dir0[2] - dir1[2]*len0*0.5f;
	
	dtVnormalize(dir);
}

static void calcStraightSteerDirection(const dtCrowdAgent* ag, float* dir)
{
	if (!ag->ncorners)
	{
		dtVset(dir, 0,0,0);
		return;
	}
	dtVsub(dir, &ag->cornerVerts[0], ag->npos);
	dir[1] = 0;
	dtVnormalize(dir);
}

static int addNeighbour(const int idx, const float dist,
						dtCrowdNeighbour* neis, const int nneis, const int maxNeis)
{
	// Insert neighbour based on the distance.
	dtCrowdNeighbour* nei = 0;
	if (!nneis)
	{
		nei = &neis[nneis];
	}
	else if (dist >= neis[nneis-1].dist)
	{
		if (nneis >= maxNeis)
			return nneis;
		nei = &neis[nneis];
	}
	else
	{
		int i;
		for (i = 0; i < nneis; ++i)
			if (dist <= neis[i].dist)
				break;
		
		const int tgt = i+1;
		const int n = dtMin(nneis-i, maxNeis-tgt);
		
		dtAssert(tgt+n <= maxNeis);
		
		if (n > 0)
			memmove(&neis[tgt], &neis[i], sizeof(dtCrowdNeighbour)*n);
		nei = &neis[i];
	}
	
	memset(nei, 0, sizeof(dtCrowdNeighbour));
	
	nei->idx = idx;
	nei->dist = dist;
	
	return dtMin(nneis+1, maxNeis);
}

static int getNeighbours(const float* pos, const float height, const float range,
						 const dtCrowdAgent* skip, dtCrowdNeighbour* result, const int maxResult,
						 dtCrowdAgent** agents, const int /*nagents*/, dtProximityGrid* grid)
{
	int n = 0;
	
	static const int MAX_NEIS = 32;
	unsigned short ids[MAX_NEIS];
	int nids = grid->queryItems(pos[0]-range, pos[2]-range,
								pos[0]+range, pos[2]+range,
								ids, MAX_NEIS);
	
	for (int i = 0; i < nids; ++i)
	{
		const dtCrowdAgent* ag = agents[ids[i]];
		
		if (ag == skip) continue;

		// ROCKS: only neighbours the agent groups let it avoid (Unreal Engine; ignoring wins).
		if ((skip->params.groupsToIgnore & ag->params.avoidanceGroup) || !(skip->params.groupsToAvoid & ag->params.avoidanceGroup))
			continue;
		
		// Check for overlap.
		float diff[3];
		dtVsub(diff, pos, ag->npos);
		if (dtMathFabsf(diff[1]) >= (height+ag->params.height)/2.0f)
			continue;
		diff[1] = 0;
		const float distSqr = dtVlenSqr(diff);
		if (distSqr > dtSqr(range))
			continue;
		
		n = addNeighbour(ids[i], distSqr, result, n, maxResult);
	}
	return n;
}

static int addToOptQueue(dtCrowdAgent* newag, dtCrowdAgent** agents, const int nagents, const int maxAgents)
{
	// Insert neighbour based on greatest time.
	int slot = 0;
	if (!nagents)
	{
		slot = nagents;
	}
	else if (newag->topologyOptTime <= agents[nagents-1]->topologyOptTime)
	{
		if (nagents >= maxAgents)
			return nagents;
		slot = nagents;
	}
	else
	{
		int i;
		for (i = 0; i < nagents; ++i)
			if (newag->topologyOptTime >= agents[i]->topologyOptTime)
				break;
		
		const int tgt = i+1;
		const int n = dtMin(nagents-i, maxAgents-tgt);
		
		dtAssert(tgt+n <= maxAgents);
		
		if (n > 0)
			memmove(&agents[tgt], &agents[i], sizeof(dtCrowdAgent*)*n);
		slot = i;
	}
	
	agents[slot] = newag;
	
	return dtMin(nagents+1, maxAgents);
}

static int addToPathQueue(dtCrowdAgent* newag, dtCrowdAgent** agents, const int nagents, const int maxAgents)
{
	// Insert neighbour based on greatest time.
	int slot = 0;
	if (!nagents)
	{
		slot = nagents;
	}
	else if (newag->targetReplanTime <= agents[nagents-1]->targetReplanTime)
	{
		if (nagents >= maxAgents)
			return nagents;
		slot = nagents;
	}
	else
	{
		int i;
		for (i = 0; i < nagents; ++i)
			if (newag->targetReplanTime >= agents[i]->targetReplanTime)
				break;
		
		const int tgt = i+1;
		const int n = dtMin(nagents-i, maxAgents-tgt);
		
		dtAssert(tgt+n <= maxAgents);
		
		if (n > 0)
			memmove(&agents[tgt], &agents[i], sizeof(dtCrowdAgent*)*n);
		slot = i;
	}
	
	agents[slot] = newag;
	
	return dtMin(nagents+1, maxAgents);
}


/**
@class dtCrowd
@par

This is the core class of the @ref crowd module.  See the @ref crowd documentation for a summary
of the crowd features.

A common method for setting up the crowd is as follows:

-# Allocate the crowd using #dtAllocCrowd.
-# Initialize the crowd using #init().
-# Set the avoidance configurations using #setObstacleAvoidanceParams().
-# Add agents using #addAgent() and make an initial movement request using #requestMoveTarget().

A common process for managing the crowd is as follows:

-# Call #update() to allow the crowd to manage its agents.
-# Retrieve agent information using #getActiveAgents().
-# Make movement requests using #requestMoveTarget() when movement goal changes.
-# Repeat every frame.

Some agent configuration settings can be updated using #updateAgentParameters().  But the crowd owns the
agent position.  So it is not possible to update an active agent's position.  If agent position
must be fed back into the crowd, the agent must be removed and re-added.

Notes: 

- Path related information is available for newly added agents only after an #update() has been
  performed.
- Agent objects are kept in a pool and re-used.  So it is important when using agent objects to check the value of
  #dtCrowdAgent::active to determine if the agent is actually in use or not.
- This class is meant to provide 'local' movement. There is a limit of 256 polygons in the path corridor.  
  So it is not meant to provide automatic pathfinding services over long distances.

@see dtAllocCrowd(), dtFreeCrowd(), init(), dtCrowdAgent

*/

dtCrowd::dtCrowd() :
	m_maxAgents(0),
	m_numActiveAgents(0), // ROCKS: active agent cache
	m_agents(0),
	m_activeAgents(0),
	m_agentAnims(0),
	m_obstacleQuery(0),
	m_grid(0),
	m_pathResult(0),
	m_maxPathResult(0),
	m_agentStateCheckInterval(1.0f), // ROCKS: Unreal Engine check interval
	m_maxAgentRadius(0),
	m_velocitySampleCount(0),
	m_navquery(0),
	m_pathOffsetRadiusMultiplier(1.0f), // ROCKS: Unreal Engine crowd options
	m_separationDirFilter(-1.0f),
	m_raycastSingleArea(false),
	m_keepOffmeshConnections(false),
	m_earlyReachTest(false)
{
	// ROCKS: filter slots start empty.
	for (int i = 0; i < DT_CROWD_MAX_QUERY_FILTER_TYPE; ++i)
	{
		m_filters[i] = 0;
		m_filterHeuristicScales[i] = 0.0f;
	}
}

dtCrowd::~dtCrowd()
{
	purge();
}

void dtCrowd::purge()
{
	for (int i = 0; i < m_maxAgents; ++i)
		m_agents[i].~dtCrowdAgent();
	dtFree(m_agents);
	m_agents = 0;
	m_maxAgents = 0;
	
	dtFree(m_activeAgents);
	m_activeAgents = 0;

	dtFree(m_agentAnims);
	m_agentAnims = 0;
	
	dtFree(m_pathResult);
	m_pathResult = 0;
	
	dtFreeProximityGrid(m_grid);
	m_grid = 0;

	m_sharedBoundary.clear(); // ROCKS: Unreal Engine shared boundary (NV7a4)

	dtFreeObstacleAvoidanceQuery(m_obstacleQuery);
	m_obstacleQuery = 0;
	
	dtFreeNavMeshQuery(m_navquery);
	m_navquery = 0;
}

/// @par
///
/// May be called more than once to purge and re-initialize the crowd.
bool dtCrowd::init(const int maxAgents, const float maxAgentRadius, dtNavMesh* nav)
{
	purge();
	
	m_maxAgents = maxAgents;
	m_maxAgentRadius = maxAgentRadius;
	m_numActiveAgents = 0; // ROCKS: agents cached by cacheActiveAgents
	// ROCKS: filter slots start empty.
	for (int i = 0; i < DT_CROWD_MAX_QUERY_FILTER_TYPE; ++i)
	{
		m_filters[i] = 0;
		m_filterHeuristicScales[i] = 0.0f;
	}

	// Larger than agent radius because it is also used for agent recovery.
	dtVset(m_agentPlacementHalfExtents, m_maxAgentRadius*2.0f, m_maxAgentRadius*1.5f, m_maxAgentRadius*2.0f);
	
	m_grid = dtAllocProximityGrid();
	if (!m_grid)
		return false;
	if (!m_grid->init(m_maxAgents*4, maxAgentRadius*3))
		return false;
	
	// ROCKS: the avoidance query has its own init (Unreal Engine); these are the upstream sizes.
	static const int DEFAULT_AVOIDED_NEIGHBOURS = 6;
	static const int DEFAULT_AVOIDED_WALLS = 8;
	static const int DEFAULT_CUSTOM_PATTERNS = 1;
	if (!initAvoidance(DEFAULT_AVOIDED_NEIGHBOURS, DEFAULT_AVOIDED_WALLS, DEFAULT_CUSTOM_PATTERNS))
		return false;
	
	// Allocate temp buffer for merging paths.
	m_maxPathResult = 256;
	m_pathResult = (dtPolyRef*)dtAlloc(sizeof(dtPolyRef)*m_maxPathResult, DT_ALLOC_PERM);
	if (!m_pathResult)
		return false;
	
	if (!m_pathq.init(m_maxPathResult, MAX_PATHQUEUE_NODES, nav))
		return false;
	
	m_agents = (dtCrowdAgent*)dtAlloc(sizeof(dtCrowdAgent)*m_maxAgents, DT_ALLOC_PERM);
	if (!m_agents)
		return false;
	
	m_activeAgents = (dtCrowdAgent**)dtAlloc(sizeof(dtCrowdAgent*)*m_maxAgents, DT_ALLOC_PERM);
	if (!m_activeAgents)
		return false;

	m_agentAnims = (dtCrowdAgentAnimation*)dtAlloc(sizeof(dtCrowdAgentAnimation)*m_maxAgents, DT_ALLOC_PERM);
	if (!m_agentAnims)
		return false;
	
	for (int i = 0; i < m_maxAgents; ++i)
	{
		new(&m_agents[i]) dtCrowdAgent();
		m_agents[i].active = false;
		if (!m_agents[i].corridor.init(m_maxPathResult))
			return false;
	}

	for (int i = 0; i < m_maxAgents; ++i)
	{
		m_agentAnims[i].active = false;
	}

	// The navquery is mostly used for local searches, no need for large node pool.
	m_navquery = dtAllocNavMeshQuery();
	if (!m_navquery)
		return false;
	if (dtStatusFailed(m_navquery->init(nav, MAX_COMMON_NODES)))
		return false;
	
	return true;
}

// ROCKS: Unreal Engine initAvoidance. The new query replaces the previous one only when it is ready, so a failure
// keeps the crowd as it was (Unreal Engine leaks the previous query).
bool dtCrowd::initAvoidance(const int maxNeighbors, const int maxWalls, const int maxCustomPatterns)
{
	if (maxNeighbors < 0 || maxWalls < 0 || maxCustomPatterns < 1)
		return false;

	dtObstacleAvoidanceQuery* query = dtAllocObstacleAvoidanceQuery();
	if (!query)
		return false;
	if (!query->init(maxNeighbors, maxWalls, maxCustomPatterns))
	{
		dtFreeObstacleAvoidanceQuery(query);
		return false;
	}

	dtFreeObstacleAvoidanceQuery(m_obstacleQuery);
	m_obstacleQuery = query;

	// Init obstacle query params (Unreal Engine defaults).
	memset(m_obstacleQueryParams, 0, sizeof(m_obstacleQueryParams));
	for (int i = 0; i < DT_CROWD_MAX_OBSTAVOIDANCE_PARAMS; ++i)
	{
		dtObstacleAvoidanceParams* params = &m_obstacleQueryParams[i];
		params->velBias = 0.4f;
		params->weightDesVel = 2.0f;
		params->weightCurVel = 0.75f;
		params->weightSide = 0.75f;
		params->weightToi = 2.5f;
		params->horizTime = 2.5f;
		params->sideBiasThreshold = 0.01f;
		params->weightRightBias = 0.0f;
		params->patternIdx = DT_ADAPTIVE_SAMPLING_PATTERN;
		params->adaptiveDivs = 7;
		params->adaptiveRings = 2;
		params->adaptiveDepth = 5;
	}

	return true;
}

bool dtCrowd::setObstacleAvoidanceParams(const int idx, const dtObstacleAvoidanceParams* params)
{
	if (idx < 0 || idx >= DT_CROWD_MAX_OBSTAVOIDANCE_PARAMS || !params || !m_obstacleQuery)
		return false;
	// ROCKS: a custom pattern index must name a slot.
	if (params->patternIdx != DT_ADAPTIVE_SAMPLING_PATTERN && params->patternIdx >= m_obstacleQuery->getCustomPatternCount())
		return false;

	memcpy(&m_obstacleQueryParams[idx], params, sizeof(dtObstacleAvoidanceParams));
	return true;
}

// ROCKS: Unreal Engine custom sampling patterns.
bool dtCrowd::setObstacleAvoidancePattern(const int idx, const float* angles, const float* radii, const int nsamples)
{
	return m_obstacleQuery && m_obstacleQuery->setCustomSamplingPattern(idx, angles, radii, nsamples);
}

bool dtCrowd::getObstacleAvoidancePattern(const int idx, float* angles, float* radii, int* nsamples) const
{
	return m_obstacleQuery && m_obstacleQuery->getCustomSamplingPattern(idx, angles, radii, nsamples);
}

const dtObstacleAvoidanceParams* dtCrowd::getObstacleAvoidanceParams(const int idx) const
{
	if (idx >= 0 && idx < DT_CROWD_MAX_OBSTAVOIDANCE_PARAMS)
		return &m_obstacleQueryParams[idx];
	return 0;
}

int dtCrowd::getAgentCount() const
{
	return m_maxAgents;
}

/// @par
/// 
/// Agents in the pool may not be in use.  Check #dtCrowdAgent.active before using the returned object.
const dtCrowdAgent* dtCrowd::getAgent(const int idx)
{
	if (idx < 0 || idx >= m_maxAgents)
		return 0;
	return &m_agents[idx];
}

/// 
/// Agents in the pool may not be in use.  Check #dtCrowdAgent.active before using the returned object.
dtCrowdAgent* dtCrowd::getEditableAgent(const int idx)
{
	if (idx < 0 || idx >= m_maxAgents)
		return 0;
	return &m_agents[idx];
}

bool dtCrowd::updateAgentParameters(const int idx, const dtCrowdAgentParams* params)
{
	// ROCKS: invalid parameters are rejected (agentParamsValid).
	if (idx < 0 || idx >= m_maxAgents || !agentParamsValid(params))
		return false;
	// ROCKS: the filter slot belongs to the crowd (updateAgentFilter); the copy keeps it.
	const unsigned char queryFilterType = m_agents[idx].params.queryFilterType;
	memcpy(&m_agents[idx].params, params, sizeof(dtCrowdAgentParams));
	m_agents[idx].params.queryFilterType = queryFilterType;
	return true;
}

// ROCKS: the agent filter slot (Unreal Engine updateAgentFilter).
bool dtCrowd::updateAgentFilter(const int idx, const dtQueryFilter* filter, const float heuristicScale)
{
	if (idx < 0 || idx >= m_maxAgents || !filter || !(heuristicScale > 0.0f))
		return false;

	dtCrowdAgent* ag = &m_agents[idx];
	const bool searching = ag->active && ag->targetState == DT_CROWDAGENT_TARGET_WAITING_FOR_PATH;
	const dtQueryFilter* previousFilter = searching ? agentFilter(ag) : 0;
	const float previousScale = searching ? agentHeuristicScale(ag) : 0.0f;
	int slot = -1;

	// Reuse the slot holding the same filter.
	for (int i = 0; i < DT_CROWD_MAX_QUERY_FILTER_TYPE; ++i)
	{
		if (m_filters[i] == filter && m_filterHeuristicScales[i] == heuristicScale)
		{
			slot = i;
			break;
		}
	}

	// Otherwise take the first slot no other active agent uses.
	if (slot < 0)
	{
		bool used[DT_CROWD_MAX_QUERY_FILTER_TYPE] = { false };
		for (int i = 0; i < m_maxAgents; ++i)
		{
			if (m_agents[i].active && i != idx)
				used[m_agents[i].params.queryFilterType] = true;
		}

		for (int i = 0; i < DT_CROWD_MAX_QUERY_FILTER_TYPE; ++i)
		{
			if (!used[i])
			{
				slot = i;
				// ROCKS: shared boundary data keyed by the previous or the new filter pointer is stale (NV7a4).
				m_sharedBoundary.forgetFilter(m_filters[i]);
				m_sharedBoundary.forgetFilter(filter);
				m_filters[i] = filter;
				m_filterHeuristicScales[i] = heuristicScale;
				break;
			}
		}

		if (slot < 0)
			return false;
	}

	ag->params.queryFilterType = (unsigned char)slot;
	// A queued search with the previous filter starts again with this one: the caller may free the previous filter.
	if (searching && (previousFilter != filter || previousScale != heuristicScale))
	{
		cancelPathRequest(ag);
		ag->targetState = DT_CROWDAGENT_TARGET_WAITING_FOR_QUEUE;
	}

	return true;
}

// ROCKS: an empty filter slot (Docs/Design/Navigation 7.6, NV7b2b1).
void dtCrowd::releaseFilter(const int i)
{
	if (i < 0 || i >= DT_CROWD_MAX_QUERY_FILTER_TYPE)
		return;

	m_sharedBoundary.forgetFilter(m_filters[i]);
	m_filters[i] = 0;
	m_filterHeuristicScales[i] = 0.0f;
}

// ROCKS: a grown tile pool keeps the polygon references (Docs/Design/Navigation 7.6, NV7b2b2).
bool dtCrowd::rebindNavMesh(dtNavMesh* nav)
{
	if (!m_navquery || !nav)
		return false;
	if (dtStatusFailed(m_navquery->init(nav, MAX_COMMON_NODES)))
		return false;
	if (!m_pathq.rebind(nav))
		return false;

	for (int i = 0; i < m_maxAgents; ++i)
	{
		dtCrowdAgent* ag = &m_agents[i];
		if (ag->active && ag->targetState == DT_CROWDAGENT_TARGET_WAITING_FOR_PATH)
		{
			ag->targetPathqRef = DT_PATHQ_INVALID;
			ag->targetState = DT_CROWDAGENT_TARGET_WAITING_FOR_QUEUE;
		}
	}

	return true;
}

/// @par
///
/// The agent's position will be constrained to the surface of the navigation mesh.
int dtCrowd::addAgent(const float* pos, const dtCrowdAgentParams* params,
					  const dtQueryFilter* filter, const float heuristicScale) // ROCKS: agent filter slot
{
	// Find empty slot.
	int idx = -1;
	for (int i = 0; i < m_maxAgents; ++i)
	{
		if (!m_agents[i].active)
		{
			idx = i;
			break;
		}
	}
	if (idx == -1)
		return -1;
	
	dtCrowdAgent* ag = &m_agents[idx];		

	// ROCKS: invalid parameters are not added (agentParamsValid).
	if (!agentParamsValid(params))
		return -1;

	// ROCKS: the agent takes a filter slot first and is not added without one (Unreal Engine).
	if (!updateAgentFilter(idx, filter, heuristicScale))
		return -1;

	(void)updateAgentParameters(idx, params);
	
	// Find nearest position on navmesh and place the agent there.
	float nearest[3];
	dtPolyRef ref = 0;
	dtVcopy(nearest, pos);
	dtStatus status = m_navquery->findNearestPoly(pos, m_agentPlacementHalfExtents, agentFilter(ag), &ref, nearest);
	if (dtStatusFailed(status))
	{
		dtVcopy(nearest, pos);
		ref = 0;
	}
	
	ag->corridor.reset(ref, nearest);
	ag->corridor.setEarlyReachTest(false); // ROCKS: not inherited from the slot's previous agent (Unreal Engine keeps it)
	ag->boundary.reset();
	ag->partial = false;

	ag->topologyOptTime = 0;
	ag->targetReplanTime = 0;
	ag->nneis = 0;
	ag->ncorners = 0; // ROCKS: the boundary update reads the corners (Unreal Engine)
	
	dtVset(ag->dvel, 0,0,0);
	dtVset(ag->nvel, 0,0,0);
	dtVset(ag->vel, 0,0,0);
	dtVcopy(ag->npos, nearest);
	
	ag->desiredSpeed = 0;

	if (ref)
		ag->state = DT_CROWDAGENT_STATE_WALKING;
	else
		ag->state = DT_CROWDAGENT_STATE_INVALID;
	
	ag->targetState = DT_CROWDAGENT_TARGET_NONE;
	
	ag->active = true;

	return idx;
}

/// @par
///
/// The agent is deactivated and will no longer be processed.  Its #dtCrowdAgent object
/// is not removed from the pool.  It is marked as inactive so that it is available for reuse.
void dtCrowd::removeAgent(const int idx)
{
	if (idx >= 0 && idx < m_maxAgents)
	{
		// ROCKS: the queued search stops before the caller can free the filter.
		cancelPathRequest(&m_agents[idx]);
		m_agents[idx].active = false;
	}
}

void dtCrowd::cancelPathRequest(dtCrowdAgent* ag)
{
	m_pathq.cancel(ag->targetPathqRef);
	ag->targetPathqRef = DT_PATHQ_INVALID;
}

// ROCKS: Unreal Engine updateAgentState.
bool dtCrowd::updateAgentState(const int idx, const bool repath)
{
	if (idx < 0 || idx >= m_maxAgents)
		return false;

	dtCrowdAgent* ag = &m_agents[idx];
	dtCrowdAgentAnimation* anim = &m_agentAnims[idx];
	// An off-mesh move in progress ends; a kept connection leaves the corridor when the agent is nearer its end
	// (Unreal Engine).
	if (anim->active)
	{
		anim->active = false;
		if (m_keepOffmeshConnections && dtVdistSqr(ag->npos, anim->endPos) < dtVdistSqr(ag->npos, anim->startPos))
			ag->corridor.pruneOffmeshConnection(anim->polyRef);
	}

	if (ag->active)
	{
		if (repath)
		{
			// Placed back on the navmesh at the next path validity check.
			ag->state = DT_CROWDAGENT_STATE_INVALID;
			ag->targetReplanTime = m_agentStateCheckInterval;
		}
		else
		{
			ag->state = DT_CROWDAGENT_STATE_WALKING;
		}
	}

	return true;
}

// ROCKS: Unreal Engine setAgentWaiting.
bool dtCrowd::setAgentWaiting(const int idx)
{
	if (idx < 0 || idx >= m_maxAgents)
		return false;

	m_agents[idx].state = DT_CROWDAGENT_STATE_WAITING;
	return true;
}

// ROCKS: Unreal Engine setAgentBackOnLink.
bool dtCrowd::setAgentBackOnLink(const int idx)
{
	if (idx < 0 || idx >= m_maxAgents)
		return false;

	if (!m_agentAnims[idx].active)
		return false;

	m_agents[idx].state = DT_CROWDAGENT_STATE_OFFMESH;
	return true;
}

// ROCKS: Unreal Engine resetAgentVelocity.
bool dtCrowd::resetAgentVelocity(const int idx)
{
	if (idx < 0 || idx >= m_maxAgents)
		return false;

	dtCrowdAgent* ag = &m_agents[idx];
	dtVset(ag->nvel, 0, 0, 0);
	dtVset(ag->vel, 0, 0, 0);
	dtVset(ag->dvel, 0, 0, 0);
	return true;
}

bool dtCrowd::requestMoveTargetReplan(const int idx, dtPolyRef ref, const float* pos)
{
	if (idx < 0 || idx >= m_maxAgents)
		return false;
	
	dtCrowdAgent* ag = &m_agents[idx];
	
	// Initialize request.
	ag->targetRef = ref;
	dtVcopy(ag->targetPos, pos);
	cancelPathRequest(ag); // ROCKS: the queue drops the abandoned request
	ag->targetReplan = true;
	if (ag->targetRef)
		ag->targetState = DT_CROWDAGENT_TARGET_REQUESTING;
	else
		ag->targetState = DT_CROWDAGENT_TARGET_FAILED;
	
	return true;
}

/// @par
/// 
/// This method is used when a new target is set.
/// 
/// The position will be constrained to the surface of the navigation mesh.
///
/// The request will be processed during the next #update().
bool dtCrowd::requestMoveTarget(const int idx, dtPolyRef ref, const float* pos)
{
	if (idx < 0 || idx >= m_maxAgents)
		return false;
	if (!ref)
		return false;

	dtCrowdAgent* ag = &m_agents[idx];
	
	// Initialize request.
	ag->targetRef = ref;
	dtVcopy(ag->targetPos, pos);
	cancelPathRequest(ag); // ROCKS: the queue drops the abandoned request
	ag->targetReplan = false;
	if (ag->targetRef)
		ag->targetState = DT_CROWDAGENT_TARGET_REQUESTING;
	else
		ag->targetState = DT_CROWDAGENT_TARGET_FAILED;

	return true;
}

bool dtCrowd::requestMoveVelocity(const int idx, const float* vel)
{
	if (idx < 0 || idx >= m_maxAgents)
		return false;
	
	dtCrowdAgent* ag = &m_agents[idx];
	
	// Initialize request.
	ag->targetRef = 0;
	dtVcopy(ag->targetPos, vel);
	cancelPathRequest(ag); // ROCKS: the queue drops the abandoned request
	ag->targetReplan = false;
	ag->targetState = DT_CROWDAGENT_TARGET_VELOCITY;
	
	return true;
}

bool dtCrowd::resetMoveTarget(const int idx)
{
	if (idx < 0 || idx >= m_maxAgents)
		return false;
	
	dtCrowdAgent* ag = &m_agents[idx];
	
	// Initialize request.
	ag->targetRef = 0;
	dtVset(ag->targetPos, 0,0,0);
	dtVset(ag->dvel, 0,0,0);
	cancelPathRequest(ag); // ROCKS: the queue drops the abandoned request
	ag->targetReplan = false;
	ag->targetState = DT_CROWDAGENT_TARGET_NONE;
	
	return true;
}

int dtCrowd::getActiveAgents(dtCrowdAgent** agents, const int maxAgents)
{
	int n = 0;
	for (int i = 0; i < m_maxAgents; ++i)
	{
		if (!m_agents[i].active) continue;
		if (n < maxAgents)
			agents[n++] = &m_agents[i];
	}
	return n;
}

// ROCKS: the active agent cache the update steps share (Unreal Engine).
int dtCrowd::cacheActiveAgents()
{
	m_numActiveAgents = getActiveAgents(m_activeAgents, m_maxAgents);
	return m_numActiveAgents;
}


void dtCrowd::updateMoveRequest(const float /*dt*/)
{
	const int PATH_MAX_AGENTS = 8;
	dtCrowdAgent* queue[PATH_MAX_AGENTS];
	int nqueue = 0;
	
	// Fire off new requests.
	for (int i = 0; i < m_maxAgents; ++i)
	{
		dtCrowdAgent* ag = &m_agents[i];
		if (!ag->active)
			continue;
		if (ag->state == DT_CROWDAGENT_STATE_INVALID)
			continue;
		if (ag->targetState == DT_CROWDAGENT_TARGET_NONE || ag->targetState == DT_CROWDAGENT_TARGET_VELOCITY)
			continue;

		if (ag->targetState == DT_CROWDAGENT_TARGET_REQUESTING)
		{
			const dtPolyRef* path = ag->corridor.getPath();
			const int npath = ag->corridor.getPathCount();
			dtAssert(npath);

			static const int MAX_RES = 32;
			float reqPos[3];
			dtPolyRef reqPath[MAX_RES];	// The path to the request location
			int reqPathCount = 0;

			// Quick search towards the goal.
			static const int MAX_ITER = 20;
			// ROCKS: the filter heuristic scale and no cost limit (Unreal Engine DT_REAL_MAX).
			m_navquery->initSlicedFindPath(path[0], ag->targetRef, ag->npos, ag->targetPos,
										 agentHeuristicScale(ag), FLT_MAX, agentFilter(ag));
			m_navquery->updateSlicedFindPath(MAX_ITER, 0);
			dtStatus status = 0;
			if (ag->targetReplan) // && npath > 10)
			{
				// Try to use existing steady path during replan if possible.
				status = m_navquery->finalizeSlicedFindPathPartial(path, npath, reqPath, &reqPathCount, MAX_RES);
			}
			else
			{
				// Try to move towards target when goal changes.
				status = m_navquery->finalizeSlicedFindPath(reqPath, &reqPathCount, MAX_RES);
			}

			if (!dtStatusFailed(status) && reqPathCount > 0)
			{
				// In progress or succeed.
				if (reqPath[reqPathCount-1] != ag->targetRef)
				{
					// Partial path, constrain target position inside the last polygon.
					status = m_navquery->closestPointOnPoly(reqPath[reqPathCount-1], ag->targetPos, reqPos, 0);
					if (dtStatusFailed(status))
						reqPathCount = 0;
				}
				else
				{
					dtVcopy(reqPos, ag->targetPos);
				}
			}
			else
			{
				reqPathCount = 0;
			}
				
			if (!reqPathCount)
			{
				// Could not find path, start the request from current location.
				dtVcopy(reqPos, ag->npos);
				reqPath[0] = path[0];
				reqPathCount = 1;
			}

			ag->corridor.setCorridor(reqPos, reqPath, reqPathCount);
			ag->boundary.reset();
			ag->partial = false;

			if (reqPath[reqPathCount-1] == ag->targetRef)
			{
				ag->targetState = DT_CROWDAGENT_TARGET_VALID;
				ag->targetReplanTime = 0.0;
			}
			else
			{
				// The path is longer or potentially unreachable, full plan.
				ag->targetState = DT_CROWDAGENT_TARGET_WAITING_FOR_QUEUE;
			}
		}
		
		if (ag->targetState == DT_CROWDAGENT_TARGET_WAITING_FOR_QUEUE)
		{
			nqueue = addToPathQueue(ag, queue, nqueue, PATH_MAX_AGENTS);
		}
	}

	for (int i = 0; i < nqueue; ++i)
	{
		dtCrowdAgent* ag = queue[i];
		ag->targetPathqRef = m_pathq.request(ag->corridor.getLastPoly(), ag->targetRef,
											 ag->corridor.getTarget(), ag->targetPos,
											 agentHeuristicScale(ag), FLT_MAX, agentFilter(ag)); // ROCKS: scale, no limit
		if (ag->targetPathqRef != DT_PATHQ_INVALID)
			ag->targetState = DT_CROWDAGENT_TARGET_WAITING_FOR_PATH;
	}

	
	// Update requests.
	m_pathq.update(MAX_ITERS_PER_UPDATE);

	dtStatus status;

	// Process path results.
	for (int i = 0; i < m_maxAgents; ++i)
	{
		dtCrowdAgent* ag = &m_agents[i];
		if (!ag->active)
			continue;
		if (ag->targetState == DT_CROWDAGENT_TARGET_NONE || ag->targetState == DT_CROWDAGENT_TARGET_VELOCITY)
			continue;
		
		if (ag->targetState == DT_CROWDAGENT_TARGET_WAITING_FOR_PATH)
		{
			// Poll path queue.
			status = m_pathq.getRequestStatus(ag->targetPathqRef);
			if (dtStatusFailed(status))
			{
				// Path find failed, retry if the target location is still valid.
				ag->targetPathqRef = DT_PATHQ_INVALID;
				if (ag->targetRef)
					ag->targetState = DT_CROWDAGENT_TARGET_REQUESTING;
				else
					ag->targetState = DT_CROWDAGENT_TARGET_FAILED;
				ag->targetReplanTime = 0.0;
			}
			else if (dtStatusSucceed(status))
			{
				const dtPolyRef* path = ag->corridor.getPath();
				const int npath = ag->corridor.getPathCount();
				dtAssert(npath);
				
				// Apply results.
				float targetPos[3];
				dtVcopy(targetPos, ag->targetPos);
				
				dtPolyRef* res = m_pathResult;
				bool valid = true;
				int nres = 0;
				status = m_pathq.getPathResult(ag->targetPathqRef, res, &nres, m_maxPathResult);
				if (dtStatusFailed(status) || !nres)
					valid = false;

				if (dtStatusDetail(status, DT_PARTIAL_RESULT))
					ag->partial = true;
				else
					ag->partial = false;

				// Merge result and existing path.
				// The agent might have moved whilst the request is
				// being processed, so the path may have changed.
				// We assume that the end of the path is at the same location
				// where the request was issued.
				
				// The last ref in the old path should be the same as
				// the location where the request was issued..
				if (valid && path[npath-1] != res[0])
					valid = false;
				
				if (valid)
				{
					// Put the old path infront of the old path.
					if (npath > 1)
					{
						// Make space for the old path.
						if ((npath-1)+nres > m_maxPathResult)
							nres = m_maxPathResult - (npath-1);
						
						memmove(res+npath-1, res, sizeof(dtPolyRef)*nres);
						// Copy old path in the beginning.
						memcpy(res, path, sizeof(dtPolyRef)*(npath-1));
						nres += npath-1;
						
						// Remove trackbacks
						for (int j = 0; j < nres; ++j)
						{
							if (j-1 >= 0 && j+1 < nres)
							{
								if (res[j-1] == res[j+1])
								{
									memmove(res+(j-1), res+(j+1), sizeof(dtPolyRef)*(nres-(j+1)));
									nres -= 2;
									j -= 2;
								}
							}
						}
						
					}
					
					// Check for partial path.
					if (res[nres-1] != ag->targetRef)
					{
						// Partial path, constrain target position inside the last polygon.
						float nearest[3];
						status = m_navquery->closestPointOnPoly(res[nres-1], targetPos, nearest, 0);
						if (dtStatusSucceed(status))
							dtVcopy(targetPos, nearest);
						else
							valid = false;
					}
				}
				
				if (valid)
				{
					// Set current corridor.
					ag->corridor.setCorridor(targetPos, res, nres);
					// Force to update boundary.
					ag->boundary.reset();
					ag->targetState = DT_CROWDAGENT_TARGET_VALID;
				}
				else
				{
					// Something went wrong.
					ag->targetState = DT_CROWDAGENT_TARGET_FAILED;
				}

				ag->targetReplanTime = 0.0;
			}
		}
	}
	
}


void dtCrowd::updateTopologyOptimization(dtCrowdAgent** agents, const int nagents, const float dt)
{
	if (!nagents)
		return;
	
	const float OPT_TIME_THR = 0.5f; // seconds
	const int OPT_MAX_AGENTS = 1;
	dtCrowdAgent* queue[OPT_MAX_AGENTS];
	int nqueue = 0;
	
	for (int i = 0; i < nagents; ++i)
	{
		dtCrowdAgent* ag = agents[i];
		if (ag->state != DT_CROWDAGENT_STATE_WALKING)
			continue;
		if (ag->targetState == DT_CROWDAGENT_TARGET_NONE || ag->targetState == DT_CROWDAGENT_TARGET_VELOCITY)
			continue;
		if ((ag->params.updateFlags & DT_CROWD_OPTIMIZE_TOPO) == 0)
			continue;
		ag->topologyOptTime += dt;
		if (ag->topologyOptTime >= OPT_TIME_THR)
			nqueue = addToOptQueue(ag, queue, nqueue, OPT_MAX_AGENTS);
	}

	for (int i = 0; i < nqueue; ++i)
	{
		dtCrowdAgent* ag = queue[i];
		ag->corridor.optimizePathTopology(m_navquery, agentFilter(ag), agentHeuristicScale(ag)); // ROCKS: filter scale
		ag->topologyOptTime = 0;
	}

}

void dtCrowd::checkPathValidity(dtCrowdAgent** agents, const int nagents, const float dt)
{
	static const int CHECK_LOOKAHEAD = 10;
	static const float TARGET_REPLAN_DELAY = 1.0; // seconds
	
	for (int i = 0; i < nagents; ++i)
	{
		dtCrowdAgent* ag = agents[i];
		bool replan = false;

		// ROCKS: an agent off the navmesh is placed back after the check interval (Unreal Engine).
		if (ag->state == DT_CROWDAGENT_STATE_INVALID)
		{
			ag->targetReplanTime += dt;
			if (ag->targetReplanTime > m_agentStateCheckInterval)
			{
				float nearest[3];
				dtVcopy(nearest, ag->npos);
				dtPolyRef ref = 0;
				m_navquery->findNearestPoly(ag->npos, m_agentPlacementHalfExtents, agentFilter(ag), &ref, nearest);
				if (ref)
				{
					ag->state = DT_CROWDAGENT_STATE_WALKING;
					ag->targetReplanTime = 0;
					ag->corridor.reset(ref, nearest);
					ag->partial = false;
					ag->boundary.reset();
					replan = true;
				}
			}
		}
		
		if (ag->state != DT_CROWDAGENT_STATE_WALKING)
			continue;

		// ROCKS: without a move target or with a velocity request the location check is skipped too (Unreal Engine
		// checks the request first).
		if (ag->targetState == DT_CROWDAGENT_TARGET_NONE || ag->targetState == DT_CROWDAGENT_TARGET_VELOCITY)
			continue;
			
		ag->targetReplanTime += dt;

		// First check that the current location is valid.
		const int idx = getAgentIndex(ag);
		float agentPos[3];
		dtPolyRef agentRef = ag->corridor.getFirstPoly();
		dtVcopy(agentPos, ag->npos);
		if (!m_navquery->isValidPolyRef(agentRef, agentFilter(ag)))
		{
			// Current location is not valid, try to reposition.
			// TODO: this can snap agents, how to handle that?
			float nearest[3];
			dtVcopy(nearest, agentPos);
			agentRef = 0;
			m_navquery->findNearestPoly(ag->npos, m_agentPlacementHalfExtents, agentFilter(ag), &agentRef, nearest);
			dtVcopy(agentPos, nearest);

			if (!agentRef)
			{
				// Could not find location in navmesh, set state to invalid.
				ag->corridor.reset(0, agentPos);
				ag->partial = false;
				ag->boundary.reset();
				ag->state = DT_CROWDAGENT_STATE_INVALID;
				// ROCKS: the replan timer now counts toward placing the agent back (Unreal Engine).
				ag->targetReplanTime = 0;
				continue;
			}

			// Make sure the first polygon is valid, but leave other valid
			// polygons in the path so that replanner can adjust the path better.
			ag->corridor.fixPathStart(agentRef, agentPos);
//			ag->corridor.trimInvalidPath(agentRef, agentPos, m_navquery, &m_filter);
			ag->boundary.reset();
			dtVcopy(ag->npos, agentPos);

			replan = true;
		}

		// Try to recover move request position.
		if (ag->targetState != DT_CROWDAGENT_TARGET_NONE && ag->targetState != DT_CROWDAGENT_TARGET_FAILED)
		{
			if (!m_navquery->isValidPolyRef(ag->targetRef, agentFilter(ag)))
			{
				// Current target is not valid, try to reposition.
				float nearest[3];
				dtVcopy(nearest, ag->targetPos);
				ag->targetRef = 0;
				m_navquery->findNearestPoly(ag->targetPos, m_agentPlacementHalfExtents, agentFilter(ag), &ag->targetRef, nearest);
				dtVcopy(ag->targetPos, nearest);
				replan = true;
			}
			if (!ag->targetRef)
			{
				// Failed to reposition target, fail moverequest.
				ag->corridor.reset(agentRef, agentPos);
				ag->partial = false;
				ag->targetState = DT_CROWDAGENT_TARGET_NONE;
			}
		}

		// If nearby corridor is not valid, replan.
		if (!ag->corridor.isValid(CHECK_LOOKAHEAD, m_navquery, agentFilter(ag)))
		{
			// Fix current path.
//			ag->corridor.trimInvalidPath(agentRef, agentPos, m_navquery, &m_filter);
//			ag->boundary.reset();
			replan = true;
		}
		
		// If the end of the path is near and it is not the requested location, replan.
		if (ag->targetState == DT_CROWDAGENT_TARGET_VALID)
		{
			if (ag->targetReplanTime > TARGET_REPLAN_DELAY &&
				ag->corridor.getPathCount() < CHECK_LOOKAHEAD &&
				ag->corridor.getLastPoly() != ag->targetRef)
				replan = true;
		}

		// Try to replan path to goal.
		if (replan)
		{
			if (ag->targetState != DT_CROWDAGENT_TARGET_NONE)
			{
				requestMoveTargetReplan(idx, ag->targetRef, ag->targetPos);
			}
		}
	}
}
	
void dtCrowd::update(const float dt, dtCrowdAgentDebugInfo* debug)
{
	// ROCKS: the steps in the upstream order; a crowd manager may call them in its own order (Unreal Engine skips
	// everything without active agents).
	if (cacheActiveAgents() == 0)
		return;

	updateStepPaths(dt, debug);
	updateStepProximityData(dt, debug);
	updateStepNextMovePoint(dt, debug);
	updateStepSteering(dt, debug);
	updateStepAvoidance(dt, debug);
	updateStepMove(dt, debug);
	updateStepCorridor(dt, debug);
	updateStepOffMeshAnim(dt, debug);
}

// ROCKS: a step of update, callable in the crowd manager order (Unreal Engine).
void dtCrowd::updateStepPaths(const float dt, dtCrowdAgentDebugInfo* /*debug*/)
{
	// Check that all agents still have valid paths.
	checkPathValidity(m_activeAgents, m_numActiveAgents, dt);
	
	// Update async move request and path finder.
	updateMoveRequest(dt);

	// Optimize path topology.
	updateTopologyOptimization(m_activeAgents, m_numActiveAgents, dt);
}

// ROCKS: a step of update, callable in the crowd manager order (Unreal Engine).
void dtCrowd::updateStepProximityData(const float dt, dtCrowdAgentDebugInfo* /*debug*/)
{
	// Register agents to proximity grid.
	m_grid->clear();
	for (int i = 0; i < m_numActiveAgents; ++i)
	{
		dtCrowdAgent* ag = m_activeAgents[i];
		const float* p = ag->npos;
		const float r = ag->params.radius;
		m_grid->addItem((unsigned short)i, p[0]-r, p[2]-r, p[0]+r, p[2]+r);
	}

	m_sharedBoundary.tick(dt); // ROCKS: Unreal Engine shared boundary (NV7a4)
	
	// Get nearby navmesh segments and agents to collide with.
	for (int i = 0; i < m_numActiveAgents; ++i)
	{
		dtCrowdAgent* ag = m_activeAgents[i];
		if (ag->state != DT_CROWDAGENT_STATE_WALKING)
			continue;

		// ROCKS: Unreal Engine shared boundary (NV7a4): the walls come from data cached around nearby agents, keyed
		// by the first polygon area with single area visibility or else by the agent filter.
		int sharedIdx = -1;
		if (m_raycastSingleArea)
		{
			unsigned char area = 0;
			if (dtStatusSucceed(m_navquery->getAttachedNavMesh()->getPolyArea(ag->corridor.getFirstPoly(), &area)))
			{
				m_raycastFilter.setArea(area);
				sharedIdx = m_sharedBoundary.cacheSingleAreaData(ag->npos, ag->params.collisionQueryRange,
																ag->corridor.getFirstPoly(), m_navquery, area,
																&m_raycastFilter);
			}
		}
		else
		{
			sharedIdx = m_sharedBoundary.cacheData(ag->npos, ag->params.collisionQueryRange,
												   ag->corridor.getFirstPoly(), m_navquery, agentFilter(ag));
		}

		// ROCKS: the boundary is chosen again every update. Unreal Engine keeps the distance and validity test, but
		// its shared update never records the center, so the test always passes.
		{
			// ROCKS: Unreal Engine segment flags near the path end and ordering by the move direction.
			const bool ignoreAtEnd = ag->ncorners > 0 &&
				(ag->cornerFlags[ag->ncorners - 1] & (DT_STRAIGHTPATH_OFFMESH_CONNECTION | DT_STRAIGHTPATH_END)) != 0;
			const float* endPos = ag->ncorners > 0 ? &ag->cornerVerts[(ag->ncorners - 1) * 3] : ag->npos;
			float moveDir[3];
			if (ag->ncorners > 0)
				dtVsub(moveDir, &ag->cornerVerts[0], ag->npos);
			else
				dtVcopy(moveDir, ag->vel);
			ag->boundary.update(&m_sharedBoundary, sharedIdx, ag->npos, ag->params.collisionQueryRange,
								ignoreAtEnd, endPos, ag->corridor.getPath(),
								m_raycastSingleArea ? ag->corridor.getPathCount() : 0, moveDir);
		}
		// Query neighbour agents
		ag->nneis = getNeighbours(ag->npos, ag->params.height, ag->params.collisionQueryRange,
								  ag, ag->neis, DT_CROWDAGENT_MAX_NEIGHBOURS,
								  m_activeAgents, m_numActiveAgents, m_grid);
		for (int j = 0; j < ag->nneis; j++)
			ag->neis[j].idx = getAgentIndex(m_activeAgents[ag->neis[j].idx]);
	}
}

// ROCKS: a step of update, callable in the crowd manager order (Unreal Engine).
void dtCrowd::updateStepNextMovePoint(const float /*dt*/, dtCrowdAgentDebugInfo* debug)
{
	const int debugIdx = debug ? debug->idx : -1;

	// Find next corner to steer to.
	for (int i = 0; i < m_numActiveAgents; ++i)
	{
		dtCrowdAgent* ag = m_activeAgents[i];
		
		if (ag->state != DT_CROWDAGENT_STATE_WALKING)
			continue;
		if (ag->targetState == DT_CROWDAGENT_TARGET_NONE || ag->targetState == DT_CROWDAGENT_TARGET_VELOCITY)
			continue;
		
		// Find corners for steering
		// ROCKS: Unreal Engine corner offset and early reach (allowed without boundary segments).
		const bool allowEarlyReach = ag->boundary.getSegmentCount() == 0;
		ag->ncorners = ag->corridor.findCorners(ag->cornerVerts, ag->cornerFlags, ag->cornerPolys,
												DT_CROWDAGENT_MAX_CORNERS, m_navquery, agentFilter(ag),
												ag->params.radius * m_pathOffsetRadiusMultiplier,
												ag->params.radius * EARLY_REACH_RADII, allowEarlyReach);
		
		if (debugIdx == getAgentIndex(ag)) // ROCKS: by agent index (Unreal Engine)
		{
			dtVset(debug->optStart, 0,0,0);
			dtVset(debug->optEnd, 0,0,0);
		}

		// ROCKS: Unreal Engine visibility optimization: with more than one corner, from the last corner (down to the
		// second with DT_CROWD_OPTIMIZE_VIS_MULTI) until the corridor is shortened, through the area of the corridor
		// start only with the single area option.
		if ((ag->params.updateFlags & DT_CROWD_OPTIMIZE_VIS) && ag->ncorners > 1)
		{
			const dtQueryFilter* visibilityFilter = agentFilter(ag);
			if (m_raycastSingleArea)
			{
				unsigned char area = 0;
				if (dtStatusFailed(m_navquery->getAttachedNavMesh()->getPolyArea(ag->corridor.getFirstPoly(), &area)))
					continue;
				m_raycastFilter.setArea(area);
				visibilityFilter = &m_raycastFilter;
			}

			const int firstCheckedIdx = ag->ncorners - 1;
			const int lastCheckedIdx = (ag->params.updateFlags & DT_CROWD_OPTIMIZE_VIS_MULTI) ? 1 : firstCheckedIdx;
			for (int cornerIdx = firstCheckedIdx; cornerIdx >= lastCheckedIdx; --cornerIdx)
			{
				const float* target = &ag->cornerVerts[cornerIdx * 3];
				if (ag->corridor.optimizePathVisibility(target, ag->params.pathOptimizationRange, m_navquery,
														visibilityFilter))
				{
					// Copy data for debug purposes.
					if (debugIdx == getAgentIndex(ag))
					{
						dtVcopy(debug->optStart, ag->corridor.getPos());
						dtVcopy(debug->optEnd, target);
					}

					break;
				}
			}
		}
	}
	
	// Trigger off-mesh connections (depends on corners).
	for (int i = 0; i < m_numActiveAgents; ++i)
	{
		dtCrowdAgent* ag = m_activeAgents[i];
		
		if (ag->state != DT_CROWDAGENT_STATE_WALKING)
			continue;
		if (ag->targetState == DT_CROWDAGENT_TARGET_NONE || ag->targetState == DT_CROWDAGENT_TARGET_VELOCITY)
			continue;
		
		// Check 
		const float triggerRadius = ag->params.radius*2.25f;
		if (overOffmeshConnection(ag, triggerRadius))
		{
			// Prepare to off-mesh connection.
			const int idx = (int)(ag - m_agents);
			dtCrowdAgentAnimation* anim = &m_agentAnims[idx];
			
			// Adjust the path over the off-mesh connection.
			dtPolyRef refs[2];
			// ROCKS: a kept connection stays in the corridor until the move over it ends (Unreal Engine).
			const bool canStart = m_keepOffmeshConnections ?
				ag->corridor.canMoveOverOffmeshConnection(ag->cornerPolys[ag->ncorners-1], refs,
														  anim->startPos, anim->endPos, m_navquery) :
				ag->corridor.moveOverOffmeshConnection(ag->cornerPolys[ag->ncorners-1], refs,
													   anim->startPos, anim->endPos, m_navquery);
			if (canStart)
			{
				dtVcopy(anim->initPos, ag->npos);
				anim->polyRef = refs[1];
				anim->active = true;
				anim->t = 0.0f;
				anim->tmax = (dtVdist2D(anim->startPos, anim->endPos) / ag->params.maxSpeed) * 0.5f;
				
				ag->state = DT_CROWDAGENT_STATE_OFFMESH;
				ag->ncorners = 0;
				ag->nneis = 0;
				continue;
			}
			else
			{
				// Path validity check will ensure that bad/blocked connections will be replanned.
			}
		}
	}
}

// ROCKS: a step of update, callable in the crowd manager order (Unreal Engine).
void dtCrowd::updateStepSteering(const float /*dt*/, dtCrowdAgentDebugInfo* /*debug*/)
{
	// Calculate steering.
	for (int i = 0; i < m_numActiveAgents; ++i)
	{
		dtCrowdAgent* ag = m_activeAgents[i];

		if (ag->state != DT_CROWDAGENT_STATE_WALKING)
			continue;
		if (ag->targetState == DT_CROWDAGENT_TARGET_NONE)
			continue;
		
		float dvel[3] = {0,0,0};

		if (ag->targetState == DT_CROWDAGENT_TARGET_VELOCITY)
		{
			dtVcopy(dvel, ag->targetPos);
			ag->desiredSpeed = dtVlen(ag->targetPos);
		}
		else
		{
			// Calculate steering direction.
			if (ag->params.updateFlags & DT_CROWD_ANTICIPATE_TURNS)
				calcSmoothSteerDirection(ag, dvel);
			else
				calcStraightSteerDirection(ag, dvel);
			
			// Calculate speed scale, which tells the agent to slowdown at the end of the path.
			// ROCKS: only with DT_CROWD_SLOWDOWN_AT_GOAL (Unreal Engine).
			float speedScale = 1.0f;
			if (ag->params.updateFlags & DT_CROWD_SLOWDOWN_AT_GOAL)
			{
				const float slowDownRadius = ag->params.radius*2;	// TODO: make less hacky.
				speedScale = getDistanceToGoal(ag, slowDownRadius) / slowDownRadius;
			}
				
			ag->desiredSpeed = ag->params.maxSpeed;
			dtVscale(dvel, dvel, ag->desiredSpeed * speedScale);
		}

		// Separation
		if (ag->params.updateFlags & DT_CROWD_SEPARATION)
		{
			const float separationDist = ag->params.collisionQueryRange; 
			const float invSeparationDist = 1.0f / separationDist; 
			const float separationWeight = ag->params.separationWeight;
			
			float w = 0;
			float disp[3] = {0,0,0};
			
			for (int j = 0; j < ag->nneis; ++j)
			{
				const dtCrowdAgent* nei = &m_agents[ag->neis[j].idx];
				
				float diff[3];
				dtVsub(diff, ag->npos, nei->npos);
				diff[1] = 0;
				
				const float distSqr = dtVlenSqr(diff);
				if (distSqr < 0.00001f)
					continue;
				if (distSqr > dtSqr(separationDist))
					continue;
				const float dist = dtMathSqrtf(distSqr);
				const float weight = separationWeight * (1.0f - dtSqr(dist*invSeparationDist));

				// ROCKS: Unreal Engine separation filter: below the filter (unnormalized dot) the offset turns
				// perpendicular to the desired velocity, away from the neighbour's side. A zero desired velocity
				// has no perpendicular (Unreal Engine makes NaN).
				if (dtVdot(diff, dvel) < m_separationDirFilter && dtVlenSqr(dvel) > 0.0f)
				{
					float side[3];
					dtVcross(side, dvel, diff);
					const bool rightSide = side[1] > 0.0f;
					const float up[3] = {0.0f, 1.0f, 0.0f};
					dtVcross(diff, up, dvel);
					dtVnormalize(diff);
					dtVscale(diff, diff, rightSide ? dist : -dist);
				}
				
				dtVmad(disp, disp, diff, weight/dist);
				w += 1.0f;
			}
			
			if (w > 0.0001f)
			{
				// Adjust desired velocity.
				dtVmad(dvel, dvel, disp, 1.0f/w);
				// Clamp desired velocity to desired speed.
				const float speedSqr = dtVlenSqr(dvel);
				const float desiredSqr = dtSqr(ag->desiredSpeed);
				if (speedSqr > desiredSqr)
					dtVscale(dvel, dvel, desiredSqr/speedSqr);
			}
		}
		
		// Set the desired velocity.
		dtVcopy(ag->dvel, dvel);
	}
}

// ROCKS: a step of update, callable in the crowd manager order (Unreal Engine).
void dtCrowd::updateStepAvoidance(const float /*dt*/, dtCrowdAgentDebugInfo* debug)
{
	// ROCKS: the sample count restarts in the avoidance step (Unreal Engine).
	m_velocitySampleCount = 0;
	const int debugIdx = debug ? debug->idx : -1;

	// Velocity planning.	
	for (int i = 0; i < m_numActiveAgents; ++i)
	{
		dtCrowdAgent* ag = m_activeAgents[i];
		
		if (ag->state != DT_CROWDAGENT_STATE_WALKING)
			continue;
		
		if (ag->params.updateFlags & DT_CROWD_OBSTACLE_AVOIDANCE)
		{
			m_obstacleQuery->reset();
			
			// Add neighbours as obstacles.
			for (int j = 0; j < ag->nneis; ++j)
			{
				const dtCrowdAgent* nei = &m_agents[ag->neis[j].idx];
				m_obstacleQuery->addCircle(nei->npos, nei->params.radius, nei->vel, nei->dvel);
			}

			// Append neighbour segments as obstacles.
			for (int j = 0; j < ag->boundary.getSegmentCount(); ++j)
			{
				const float* s = ag->boundary.getSegment(j);
				if (dtTriArea2D(ag->npos, s, s+3) < 0.0f)
					continue;
				m_obstacleQuery->addSegment(s, s+3, ag->boundary.getSegmentFlags(j)); // ROCKS: segment flags
			}

			dtObstacleAvoidanceDebugData* vod = 0;
			if (debugIdx == getAgentIndex(ag)) // ROCKS: by agent index (Unreal Engine)
				vod = debug->vod;
			
			// Sample new safe velocity.
			// ROCKS: adaptive or custom sampling with the range multiplier (Unreal Engine).
			const dtObstacleAvoidanceParams* params = &m_obstacleQueryParams[ag->params.obstacleAvoidanceType];
			const int ns = m_obstacleQuery->sampleVelocity(ag->npos, ag->params.radius, ag->desiredSpeed,
														   ag->params.avoidanceQueryMultiplier,
														   ag->vel, ag->dvel, ag->nvel, params, vod);
			m_velocitySampleCount += ns;
		}
		else
		{
			// If not using velocity planning, new velocity is directly the desired velocity.
			dtVcopy(ag->nvel, ag->dvel);
		}
	}
}

// ROCKS: a step of update, callable in the crowd manager order (Unreal Engine).
void dtCrowd::updateStepMove(const float dt, dtCrowdAgentDebugInfo* /*debug*/)
{
	// Integrate.
	for (int i = 0; i < m_numActiveAgents; ++i)
	{
		dtCrowdAgent* ag = m_activeAgents[i];
		if (ag->state != DT_CROWDAGENT_STATE_WALKING)
			continue;
		integrate(ag, dt);
	}
	
	// Handle collisions.
	static const float COLLISION_RESOLVE_FACTOR = 0.7f;
	
	for (int iter = 0; iter < 4; ++iter)
	{
		for (int i = 0; i < m_numActiveAgents; ++i)
		{
			dtCrowdAgent* ag = m_activeAgents[i];
			const int idx0 = getAgentIndex(ag);
			
			if (ag->state != DT_CROWDAGENT_STATE_WALKING)
				continue;

			dtVset(ag->disp, 0,0,0);
			
			float w = 0;

			for (int j = 0; j < ag->nneis; ++j)
			{
				const dtCrowdAgent* nei = &m_agents[ag->neis[j].idx];
				const int idx1 = getAgentIndex(nei);

				float diff[3];
				dtVsub(diff, ag->npos, nei->npos);
				diff[1] = 0;
				
				float dist = dtVlenSqr(diff);
				if (dist > dtSqr(ag->params.radius + nei->params.radius))
					continue;
				dist = dtMathSqrtf(dist);
				float pen = (ag->params.radius + nei->params.radius) - dist;
				if (dist < 0.0001f)
				{
					// Agents on top of each other, try to choose diverging separation directions.
					if (idx0 > idx1)
						dtVset(diff, -ag->dvel[2],0,ag->dvel[0]);
					else
						dtVset(diff, ag->dvel[2],0,-ag->dvel[0]);
					pen = 0.01f;
				}
				else
				{
					pen = (1.0f/dist) * (pen*0.5f) * COLLISION_RESOLVE_FACTOR;
				}
				
				dtVmad(ag->disp, ag->disp, diff, pen);			
				
				w += 1.0f;
			}
			
			if (w > 0.0001f)
			{
				const float iw = 1.0f / w;
				dtVscale(ag->disp, ag->disp, iw);
			}
		}
		
		for (int i = 0; i < m_numActiveAgents; ++i)
		{
			dtCrowdAgent* ag = m_activeAgents[i];
			if (ag->state != DT_CROWDAGENT_STATE_WALKING)
				continue;
			
			dtVadd(ag->npos, ag->npos, ag->disp);
		}
	}
}

// ROCKS: a step of update, callable in the crowd manager order (Unreal Engine).
void dtCrowd::updateStepCorridor(const float /*dt*/, dtCrowdAgentDebugInfo* /*debug*/)
{
	for (int i = 0; i < m_numActiveAgents; ++i)
	{
		dtCrowdAgent* ag = m_activeAgents[i];
		if (ag->state != DT_CROWDAGENT_STATE_WALKING)
			continue;
		
		// Move along navmesh.
		// ROCKS: a failed move keeps the agent position (Unreal Engine).
		if (ag->corridor.movePosition(ag->npos, m_navquery, agentFilter(ag)))
		{
			// Get valid constrained position back.
			dtVcopy(ag->npos, ag->corridor.getPos());
		}

		// If not using path, truncate the corridor to just one poly.
		if (ag->targetState == DT_CROWDAGENT_TARGET_NONE || ag->targetState == DT_CROWDAGENT_TARGET_VELOCITY)
		{
			ag->corridor.reset(ag->corridor.getFirstPoly(), ag->npos);
			ag->partial = false;
		}

	}
}

// ROCKS: a step of update, callable in the crowd manager order (Unreal Engine).
void dtCrowd::updateStepOffMeshAnim(const float dt, dtCrowdAgentDebugInfo* /*debug*/)
{
	// Update agents using off-mesh connection.
	for (int i = 0; i < m_numActiveAgents; ++i)
	{
		dtCrowdAgent* ag = m_activeAgents[i];
		const int idx = (int)(ag - m_agents);
		dtCrowdAgentAnimation* anim = &m_agentAnims[idx];
		if (!anim->active)
			continue;
		

		anim->t += dt;
		if (anim->t > anim->tmax)
		{
			// Reset animation
			anim->active = false;
			// Prepare agent for walking.
			ag->state = DT_CROWDAGENT_STATE_WALKING;
			// ROCKS: a kept connection leaves the corridor now (Unreal Engine).
			if (m_keepOffmeshConnections)
				ag->corridor.pruneOffmeshConnection(anim->polyRef);
			continue;
		}
		
		// Update position
		const float ta = anim->tmax*0.15f;
		const float tb = anim->tmax;
		if (anim->t < ta)
		{
			const float u = tween(anim->t, 0.0, ta);
			dtVlerp(ag->npos, anim->initPos, anim->startPos, u);
		}
		else
		{
			const float u = tween(anim->t, ta, tb);
			dtVlerp(ag->npos, anim->startPos, anim->endPos, u);
		}
			
		// Update velocity.
		dtVset(ag->vel, 0,0,0);
		dtVset(ag->dvel, 0,0,0);
	}
}

// ROCKS: Unreal Engine off-mesh velocity (Docs/Design/Navigation 7.6).
void dtCrowd::updateStepOffMeshVelocity(const float dt, dtCrowdAgentDebugInfo* /*debug*/)
{
	for (int i = 0; i < m_numActiveAgents; ++i)
	{
		dtCrowdAgent* ag = m_activeAgents[i];
		dtCrowdAgentAnimation* anim = &m_agentAnims[getAgentIndex(ag)];
		if (!anim->active)
			continue;

		anim->t += dt;

		// Near the end point (2D) or past it, within half the agent height, the move ends.
		float linkDir[3], toEnd[3];
		dtVsub(linkDir, anim->endPos, anim->startPos);
		dtVsub(toEnd, anim->endPos, ag->npos);
		const float dirDot = dtVdot2D(linkDir, toEnd);
		const float distSqr = dtVdist2DSqr(ag->npos, anim->endPos);
		const float heightDiff = dtMathFabsf(ag->npos[1] - anim->endPos[1]);
		if ((distSqr < dtSqr(OFFMESH_END_DISTANCE) || dirDot < 0.0f) && heightDiff < ag->params.height * 0.5f)
		{
			anim->active = false;
			ag->state = DT_CROWDAGENT_STATE_WALKING;
			if (m_keepOffmeshConnections)
				ag->corridor.pruneOffmeshConnection(anim->polyRef);
		}

		// Along the line from the start position to the end point, or straight to the end point when off it.
		float moveDir[3];
		dtVsub(moveDir, anim->endPos, anim->initPos);
		if (distancePtSegSqr(ag->npos, anim->initPos, anim->endPos) > dtSqr(ag->params.radius * OFFMESH_LINK_DEVIATION_RADII))
			dtVsub(moveDir, anim->endPos, ag->npos);

		if (ag->state == DT_CROWDAGENT_STATE_OFFMESH)
		{
			moveDir[1] = 0.0f;
			// A vertical move has no horizontal direction (Unreal Engine makes NaN).
			if (dtVlenSqr(moveDir) > 0.0f)
			{
				dtVnormalize(moveDir);
				dtVscale(ag->nvel, moveDir, ag->params.maxSpeed);
			}
			else
			{
				dtVset(ag->nvel, 0, 0, 0);
			}
			dtVcopy(ag->vel, ag->nvel);
			dtVset(ag->dvel, 0, 0, 0);
		}
	}
}


// ROCKS: Unreal Engine setAgentCorridor, rejecting a corridor over the path capacity.
bool dtCrowd::setAgentCorridor(const int idx, const dtPolyRef* path, const int npath)
{
	// The corridor holds fewer than m_maxPathResult polygons (dtPathCorridor::setCorridor).
	if (idx < 0 || idx >= m_maxAgents || !path || npath <= 0 || npath >= m_maxPathResult)
		return false;

	dtCrowdAgent* ag = &m_agents[idx];
	if (ag->targetState != DT_CROWDAGENT_TARGET_REQUESTING || ag->targetRef != path[npath - 1])
		return false;

	ag->corridor.setCorridor(ag->targetPos, path, npath);
	ag->corridor.setEarlyReachTest(m_earlyReachTest); // ROCKS: only corridors set here (Unreal Engine)
	ag->boundary.reset();
	ag->partial = false;
	ag->targetState = DT_CROWDAGENT_TARGET_VALID;
	ag->targetReplanTime = 0.0f;
	return true;
}

// ROCKS: Unreal Engine isOutsideCorridor.
bool dtCrowd::isOutsideCorridor(const int idx) const
{
	if (idx < 0 || idx >= m_maxAgents)
		return false;

	const dtCrowdAgent* ag = &m_agents[idx];
	if (ag->state != DT_CROWDAGENT_STATE_WALKING)
		return false;

	float nearest[3];
	dtPolyRef polyRef = 0;
	const dtStatus status = m_navquery->findNearestPoly(ag->npos, m_agentPlacementHalfExtents, agentFilter(ag), &polyRef, nearest);
	if (dtStatusSucceed(status))
	{
		const dtPolyRef* path = ag->corridor.getPath();
		for (int i = 0; i < ag->corridor.getPathCount(); ++i)
		{
			if (path[i] == polyRef)
				return false;
		}
	}

	return true;
}

// ROCKS: Unreal Engine setAgentCheckInterval.
void dtCrowd::setAgentCheckInterval(const float t)
{
	m_agentStateCheckInterval = t;
}

// ROCKS: Unreal Engine crowd options.
bool dtCrowd::setSeparationFilter(const float filter)
{
	if (!dtMathIsfinite(filter))
		return false;
	m_separationDirFilter = filter;
	return true;
}

bool dtCrowd::setPathOffsetRadiusMultiplier(const float multiplier)
{
	if (!dtMathIsfinite(multiplier) || multiplier < 0.0f)
		return false;
	m_pathOffsetRadiusMultiplier = multiplier;
	return true;
}

void dtCrowd::setEarlyReachTestOptimization(const bool enable)
{
	m_earlyReachTest = enable;
}

void dtCrowd::setSingleAreaVisibilityOptimization(const bool enable)
{
	m_raycastSingleArea = enable;
}

void dtCrowd::setPruneStartedOffmeshConnections(const bool removeFromCorridor)
{
	m_keepOffmeshConnections = !removeFromCorridor;
}
