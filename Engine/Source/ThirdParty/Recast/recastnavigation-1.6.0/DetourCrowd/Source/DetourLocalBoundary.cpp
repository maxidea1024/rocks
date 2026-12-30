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

#include <float.h>
#include <string.h>
#include "DetourLocalBoundary.h"
#include "DetourNavMeshQuery.h"
#include "DetourCommon.h"
#include "DetourAssert.h"
#include "DetourObstacleAvoidance.h" // ROCKS: CrowdBoundaryFlags
#include "DetourSharedBoundary.h" // ROCKS: Unreal Engine shared boundary (NV7a4)


dtLocalBoundary::dtLocalBoundary() :
	m_nsegs(0),
	m_npolys(0)
{
	dtVset(m_center, FLT_MAX,FLT_MAX,FLT_MAX);
}

dtLocalBoundary::~dtLocalBoundary()
{
}

void dtLocalBoundary::reset()
{
	dtVset(m_center, FLT_MAX,FLT_MAX,FLT_MAX);
	m_npolys = 0;
	m_nsegs = 0;
}

void dtLocalBoundary::addSegment(const float dist, const float* s, const int flags)
{
	// Insert neighbour based on the distance.
	Segment* seg = 0;
	if (!m_nsegs)
	{
		// First, trivial accept.
		seg = &m_segs[0];
	}
	else if (dist >= m_segs[m_nsegs-1].d)
	{
		// Further than the last segment, skip.
		if (m_nsegs >= MAX_LOCAL_SEGS)
			return;
		// Last, trivial accept.
		seg = &m_segs[m_nsegs];
	}
	else
	{
		// Insert inbetween.
		int i;
		for (i = 0; i < m_nsegs; ++i)
			if (dist <= m_segs[i].d)
				break;
		const int tgt = i+1;
		const int n = dtMin(m_nsegs-i, MAX_LOCAL_SEGS-tgt);
		dtAssert(tgt+n <= MAX_LOCAL_SEGS);
		if (n > 0)
			memmove(&m_segs[tgt], &m_segs[i], sizeof(Segment)*n);
		seg = &m_segs[i];
	}
	
	seg->d = dist;
	seg->flags = flags; // ROCKS: Unreal Engine
	memcpy(seg->s, s, sizeof(float)*6);
	
	if (m_nsegs < MAX_LOCAL_SEGS)
		m_nsegs++;
}

// ROCKS: Unreal Engine segment rules (LocalBoundaryHelpers).
static const float DT_BOUNDARY_MAX_HEIGHT_DIFF = 50.0f;
static const float DT_BOUNDARY_IGNORE_RANGE_FRACTION = 0.25f;

static bool dtBoundaryOutsideHeightLimit(const float* pos, const float* p, const float* q, const float tseg)
{
	const float closestPtHeight = p[1] + (q[1] - p[1]) * tseg;
	return dtMathFabsf(closestPtHeight - pos[1]) > DT_BOUNDARY_MAX_HEIGHT_DIFF;
}

static int dtBoundarySegmentFlags(const float* endPos, const float* p, const float* q, const float range)
{
	float tseg = 0.0f;
	const float distEndSqr = dtDistancePtSegSqr2D(endPos, p, q, tseg);
	return distEndSqr < dtSqr(range * DT_BOUNDARY_IGNORE_RANGE_FRACTION) ? DT_CROWD_BOUNDARY_IGNORE : 0;
}

// A zero vector stays zero (Unreal Engine dtVnormalize makes NaN, which breaks the segment order).
static void dtBoundaryNormalize(float* v)
{
	const float lenSqr = dtVlenSqr(v);
	if (lenSqr > 0.0f)
		dtVscale(v, v, 1.0f / dtMathSqrtf(lenSqr));
}

void dtLocalBoundary::update(dtPolyRef ref, const float* pos, const float collisionQueryRange,
							 const bool ignoreAtEnd, const float* endPos, const float* moveDir,
							 dtNavMeshQuery* navquery, const dtQueryFilter* filter)
{
	static const int MAX_SEGS_PER_POLY = DT_VERTS_PER_POLYGON*3;
	
	if (!ref)
	{
		dtVset(m_center, FLT_MAX,FLT_MAX,FLT_MAX);
		m_nsegs = 0;
		m_npolys = 0;
		return;
	}
	
	dtVcopy(m_center, pos);
	
	// First query non-overlapping polygons.
	navquery->findLocalNeighbourhood(ref, pos, collisionQueryRange,
									 filter, m_polys, 0, &m_npolys, MAX_LOCAL_POLYS);
	
	float dir[3];
	dtVcopy(dir, moveDir);
	dtBoundaryNormalize(dir);

	// Secondly, store all polygon edges.
	m_nsegs = 0;
	float segs[MAX_SEGS_PER_POLY*6];
	int nsegs = 0;
	for (int j = 0; j < m_npolys; ++j)
	{
		navquery->getPolyWallSegments(m_polys[j], filter, segs, 0, &nsegs, MAX_SEGS_PER_POLY);
		for (int k = 0; k < nsegs; ++k)
		{
			const float* s = &segs[k*6];
			// Skip too distant segments.
			float tseg = 0.0f;
			const float distSqr = dtDistancePtSegSqr2D(pos, s, s+3, tseg);
			if (distSqr > dtSqr(collisionQueryRange))
				continue;

			// ROCKS: Unreal Engine: too far above or below, ignored near the path end, walls ahead first.
			if (dtBoundaryOutsideHeightLimit(pos, s, s + 3, tseg))
				continue;

			const int segFlags = ignoreAtEnd ? dtBoundarySegmentFlags(endPos, s, s + 3, collisionQueryRange) : 0;
			float closestPt[3];
			float dirToSeg[3];
			dtVlerp(closestPt, s, s + 3, tseg);
			dtVsub(dirToSeg, closestPt, pos);
			dtBoundaryNormalize(dirToSeg);
			const float dseg = dtVdot2D(dirToSeg, dir);
			addSegment(distSqr * ((1.0f - dseg) * 0.5f), s, segFlags);
		}
	}
}

// ROCKS: Unreal Engine shared boundary update (NV7a4).
static bool dtBoundaryOnPath(const dtPolyRef* path, const int npath, const dtPolyRef ref)
{
	for (int i = 0; i < npath; ++i)
	{
		if (path[i] == ref)
			return true;
	}

	return false;
}

void dtLocalBoundary::update(const dtSharedBoundary* shared, const int sharedIdx, const float* pos,
							 const float collisionQueryRange, const bool ignoreAtEnd, const float* endPos,
							 const dtPolyRef* path, const int npath, const float* moveDir)
{
	if (!shared || !shared->hasSample(sharedIdx))
		return;

	const dtSharedBoundaryData& data = shared->getData(sharedIdx);
	dtVcopy(m_center, pos);
	m_npolys = dtMin(data.npolys, MAX_LOCAL_POLYS);
	memcpy(m_polys, data.polys, sizeof(dtPolyRef) * m_npolys);

	float dir[3];
	dtVcopy(dir, moveDir);
	dtBoundaryNormalize(dir);

	m_nsegs = 0;
	for (int i = 0; i < data.nedges; ++i)
	{
		const dtSharedBoundaryEdge& edge = data.edges[i];
		float tseg = 0.0f;
		const float distSqr = dtDistancePtSegSqr2D(pos, edge.v0, edge.v1, tseg);
		if (distSqr > dtSqr(collisionQueryRange))
			continue;
		if (dtBoundaryOutsideHeightLimit(pos, edge.v0, edge.v1, tseg))
			continue;
		// Both sides on the path (single area visibility): not a wall for this agent.
		if (dtBoundaryOnPath(path, npath, edge.p0) && dtBoundaryOnPath(path, npath, edge.p1))
			continue;

		const int segFlags = ignoreAtEnd ? dtBoundarySegmentFlags(endPos, edge.v0, edge.v1, collisionQueryRange) : 0;
		float s[6];
		dtVcopy(s, edge.v0);
		dtVcopy(s + 3, edge.v1);
		float closestPt[3];
		float dirToSeg[3];
		dtVlerp(closestPt, s, s + 3, tseg);
		dtVsub(dirToSeg, closestPt, pos);
		dtBoundaryNormalize(dirToSeg);
		const float dseg = dtVdot2D(dirToSeg, dir);
		addSegment(distSqr * ((1.0f - dseg) * 0.5f), s, segFlags);
	}
}

bool dtLocalBoundary::isValid(dtNavMeshQuery* navquery, const dtQueryFilter* filter)
{
	if (!m_npolys)
		return false;
	
	// Check that all polygons still pass query filter.
	for (int i = 0; i < m_npolys; ++i)
	{
		if (!navquery->isValidPolyRef(m_polys[i], filter))
			return false;
	}
	
	return true;
}

