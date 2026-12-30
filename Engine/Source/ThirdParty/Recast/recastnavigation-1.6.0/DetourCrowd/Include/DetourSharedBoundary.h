//
// ROCKS: added file (not in upstream recastnavigation 1.6.0).
// Shared crowd boundary after the Unreal Engine dtSharedBoundary rules (Docs/Design/Navigation 7.6, NV7a4), written
// for Rocks: agents close to each other reuse the walls collected around a cached center instead of collecting their
// own every update.
//

#ifndef DETOURSHAREDBOUNDARY_H
#define DETOURSHAREDBOUNDARY_H

#include "DetourNavMeshQuery.h"

static const int DT_SHARED_BOUNDARY_MAX_EDGES = 64;	///< Walls collected per cached data (Unreal Engine).
static const int DT_SHARED_BOUNDARY_MAX_POLYS = 64;	///< Polygons collected per cached data (Unreal Engine).

/// A wall of the shared boundary: its end points and the polygons on both sides (0 for no neighbour).
struct dtSharedBoundaryEdge
{
	float v0[3];
	float v1[3];
	dtPolyRef p0;
	dtPolyRef p1;
};

/// Walls and polygons collected around a center. The key is the filter pointer, or the area for single area data.
struct dtSharedBoundaryData
{
	float center[3];
	float radius;
	float accessTime;
	const dtQueryFilter* filter;	///< The key of filter data (null for single area data).
	unsigned char singleAreaId;		///< The key of single area data.
	bool singleArea;
	bool used;
	int nedges;
	int npolys;
	dtSharedBoundaryEdge edges[DT_SHARED_BOUNDARY_MAX_EDGES];
	dtPolyRef polys[DT_SHARED_BOUNDARY_MAX_POLYS];

	/// True when @p ref is one of the collected polygons.
	bool containsPoly(dtPolyRef ref) const;
};

/// The walls cached for a crowd. Data stays at its index until it is cleared, unused for 2 seconds (#tick) or found
/// invalid.
class dtSharedBoundary
{
public:
	dtSharedBoundary();
	~dtSharedBoundary();

	/// Frees the data and resets the clock.
	void clear();

	/// Advances the clock by @p dt seconds. When the clock passes the next clear time, the next clear time moves
	/// 2 seconds ahead and data unused for 2 seconds or more is removed.
	void tick(const float dt);

	/// Returns the index of data around @p center for agents using @p filter, collecting it when no valid data is
	/// cached: data matches when it has the same filter, its center is within half the radius (3D), its radius is
	/// within 50 of range * 1.5 and it contains @p centerPoly; it is valid when all its polygons pass @p filter. -1
	/// when @p centerPoly does not pass @p filter or the data cannot be stored.
	int cacheData(const float* center, const float range, dtPolyRef centerPoly, const dtNavMeshQuery* navquery,
				  const dtQueryFilter* filter);

	/// Like #cacheData for single area visibility: the key is @p area and the walls are collected with
	/// @p areaFilter, which must pass only polygons of @p area.
	int cacheSingleAreaData(const float* center, const float range, dtPolyRef centerPoly,
							const dtNavMeshQuery* navquery, unsigned char area, const dtQueryFilter* areaFilter);

	/// Removes the data keyed by @p filter. The crowd calls it when a filter slot takes a filter, so data of a
	/// freed filter is never matched by a new filter at the same address.
	void forgetFilter(const dtQueryFilter* filter);

	/// True when @p idx names cached data.
	bool hasSample(const int idx) const;

	/// The cached data at @p idx; @p idx must satisfy #hasSample.
	const dtSharedBoundaryData& getData(const int idx) const { return m_data[idx]; }

	/// The number of data slots (cached or free); indices are below it.
	int getCapacity() const { return m_capacity; }

	float getCurrentTime() const { return m_currentTime; }

private:
	int findData(const float* center, const float radius, dtPolyRef centerPoly, const dtQueryFilter* filter,
				 const bool singleArea, const unsigned char area) const;
	bool isValid(const int idx, const dtNavMeshQuery* navquery, const dtQueryFilter* filter) const;
	int cache(const float* center, const float range, dtPolyRef centerPoly, const dtNavMeshQuery* navquery,
			  const dtQueryFilter* keyFilter, const bool singleArea, const unsigned char area,
			  const dtQueryFilter* filter);
	int addData();

	dtSharedBoundaryData* m_data;
	int m_capacity;
	float m_currentTime;
	float m_nextClearTime;

	// Explicitly disabled copy constructor and copy assignment operator.
	dtSharedBoundary(const dtSharedBoundary&);
	dtSharedBoundary& operator=(const dtSharedBoundary&);
};

#endif // DETOURSHAREDBOUNDARY_H
