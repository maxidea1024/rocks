//
// ROCKS: added file (not in upstream recastnavigation 1.6.0).
// Shared crowd boundary after the Unreal Engine dtSharedBoundary rules (Docs/Design/Navigation 7.6, NV7a4).
//

#include <string.h>
#include "DetourSharedBoundary.h"
#include "DetourAlloc.h"
#include "DetourCommon.h"

static const float DT_SHARED_BOUNDARY_RADIUS_SCALE = 1.5f;		///< Collection radius per collision query range.
static const float DT_SHARED_BOUNDARY_CENTER_FRACTION = 0.5f;	///< Reuse when the center is within this radius fraction.
static const float DT_SHARED_BOUNDARY_RADIUS_TOLERANCE = 50.0f;	///< Reuse when the radius differs by less than this.
static const float DT_SHARED_BOUNDARY_MAX_LIFE_TIME = 2.0f;		///< Seconds unused data is kept.
static const int DT_SHARED_BOUNDARY_MIN_CAPACITY = 8;

bool dtSharedBoundaryData::containsPoly(dtPolyRef ref) const
{
	for (int i = 0; i < npolys; ++i)
	{
		if (polys[i] == ref)
			return true;
	}

	return false;
}

dtSharedBoundary::dtSharedBoundary() :
	m_data(0),
	m_capacity(0),
	m_currentTime(0.0f),
	m_nextClearTime(0.0f)
{
}

dtSharedBoundary::~dtSharedBoundary()
{
	dtFree(m_data);
}

void dtSharedBoundary::clear()
{
	dtFree(m_data);
	m_data = 0;
	m_capacity = 0;
	m_currentTime = 0.0f;
	m_nextClearTime = 0.0f;
}

void dtSharedBoundary::tick(const float dt)
{
	m_currentTime += dt;
	if (m_currentTime > m_nextClearTime)
	{
		m_nextClearTime = m_currentTime + DT_SHARED_BOUNDARY_MAX_LIFE_TIME;
		for (int i = 0; i < m_capacity; ++i)
		{
			if (m_data[i].used && m_currentTime - m_data[i].accessTime >= DT_SHARED_BOUNDARY_MAX_LIFE_TIME)
				m_data[i].used = false;
		}
	}
}

int dtSharedBoundary::cacheData(const float* center, const float range, dtPolyRef centerPoly,
								const dtNavMeshQuery* navquery, const dtQueryFilter* filter)
{
	return cache(center, range, centerPoly, navquery, filter, false, 0, filter);
}

int dtSharedBoundary::cacheSingleAreaData(const float* center, const float range, dtPolyRef centerPoly,
										  const dtNavMeshQuery* navquery, unsigned char area,
										  const dtQueryFilter* areaFilter)
{
	return cache(center, range, centerPoly, navquery, 0, true, area, areaFilter);
}

void dtSharedBoundary::forgetFilter(const dtQueryFilter* filter)
{
	for (int i = 0; i < m_capacity; ++i)
	{
		if (m_data[i].used && !m_data[i].singleArea && m_data[i].filter == filter)
			m_data[i].used = false;
	}
}

bool dtSharedBoundary::hasSample(const int idx) const
{
	return idx >= 0 && idx < m_capacity && m_data[idx].used;
}

int dtSharedBoundary::findData(const float* center, const float radius, dtPolyRef centerPoly,
							   const dtQueryFilter* filter, const bool singleArea, const unsigned char area) const
{
	// Only cached data is searched, and filter and single area keys never match each other (Unreal Engine walks
	// the sparse array up to its element count and lets a single area 0 request match filter data).
	const float distThrSqr = dtSqr(radius * DT_SHARED_BOUNDARY_CENTER_FRACTION);
	for (int i = 0; i < m_capacity; ++i)
	{
		const dtSharedBoundaryData& data = m_data[i];
		if (!data.used || data.singleArea != singleArea)
			continue;
		if (singleArea ? data.singleAreaId != area : data.filter != filter)
			continue;
		if (dtVdistSqr(center, data.center) <= distThrSqr &&
			dtMathFabsf(data.radius - radius) < DT_SHARED_BOUNDARY_RADIUS_TOLERANCE &&
			data.containsPoly(centerPoly))
		{
			return i;
		}
	}

	return -1;
}

bool dtSharedBoundary::isValid(const int idx, const dtNavMeshQuery* navquery, const dtQueryFilter* filter) const
{
	const dtSharedBoundaryData& data = m_data[idx];
	for (int i = 0; i < data.npolys; ++i)
	{
		if (!navquery->isValidPolyRef(data.polys[i], filter))
			return false;
	}

	return true;
}

int dtSharedBoundary::addData()
{
	for (int i = 0; i < m_capacity; ++i)
	{
		if (!m_data[i].used)
			return i;
	}

	const int capacity = m_capacity > 0 ? m_capacity * 2 : DT_SHARED_BOUNDARY_MIN_CAPACITY;
	dtSharedBoundaryData* data =
		(dtSharedBoundaryData*)dtAlloc(sizeof(dtSharedBoundaryData) * capacity, DT_ALLOC_PERM);
	if (!data)
		return -1;
	if (m_capacity > 0)
		memcpy(data, m_data, sizeof(dtSharedBoundaryData) * m_capacity);
	for (int i = m_capacity; i < capacity; ++i)
		data[i].used = false;
	dtFree(m_data);
	m_data = data;
	const int idx = m_capacity;
	m_capacity = capacity;
	return idx;
}

int dtSharedBoundary::cache(const float* center, const float range, dtPolyRef centerPoly,
							const dtNavMeshQuery* navquery, const dtQueryFilter* keyFilter, const bool singleArea,
							const unsigned char area, const dtQueryFilter* filter)
{
	// Bail if the requested polygon is not valid (e.g. a rebuild in progress).
	if (!center || !navquery || !filter || !navquery->isValidPolyRef(centerPoly, filter))
		return -1;

	const float radius = range * DT_SHARED_BOUNDARY_RADIUS_SCALE;
	int idx = findData(center, radius, centerPoly, keyFilter, singleArea, area);
	if (idx >= 0 && !isValid(idx, navquery, filter))
	{
		// Unreal Engine keeps invalid data until the next clear and, while it is found first, collects new data
		// around the current center every time; Rocks frees it now and reuses the new data within half the
		// radius, so walls at the edge of the radius can differ until that clear.
		m_data[idx].used = false;
		idx = -1;
	}

	if (idx < 0)
	{
		idx = addData();
		if (idx < 0)
			return -1;

		dtSharedBoundaryData& data = m_data[idx];
		dtVcopy(data.center, center);
		data.radius = radius;
		data.filter = keyFilter;
		data.singleAreaId = singleArea ? area : 0;
		data.singleArea = singleArea;
		data.nedges = 0;
		data.npolys = 0;

		// At most 64 walls and polygons, like Unreal Engine (the rest is left out).
		float walls[DT_SHARED_BOUNDARY_MAX_EDGES * 6];
		dtPolyRef wallRefs[DT_SHARED_BOUNDARY_MAX_EDGES * 2];
		int nwalls = 0;
		navquery->findWallsInNeighbourhood(centerPoly, data.center, data.radius, filter,
										   data.polys, &data.npolys, DT_SHARED_BOUNDARY_MAX_POLYS,
										   walls, wallRefs, &nwalls, DT_SHARED_BOUNDARY_MAX_EDGES);
		for (int i = 0; i < nwalls; ++i)
		{
			dtSharedBoundaryEdge& edge = data.edges[i];
			dtVcopy(edge.v0, &walls[i * 6]);
			dtVcopy(edge.v1, &walls[i * 6 + 3]);
			edge.p0 = wallRefs[i * 2];
			edge.p1 = wallRefs[i * 2 + 1];
		}

		data.nedges = nwalls;
		data.used = true;
	}

	m_data[idx].accessTime = m_currentTime;
	return idx;
}
