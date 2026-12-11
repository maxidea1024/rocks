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

#ifndef DETOURPATHQUEUE_H
#define DETOURPATHQUEUE_H

#include "DetourNavMesh.h"
#include "DetourNavMeshQuery.h"

static const unsigned int DT_PATHQ_INVALID = 0;

typedef unsigned int dtPathQueueRef;

class dtPathQueue
{
	struct PathQuery
	{
		dtPathQueueRef ref;
		/// Path find start and end location.
		float startPos[3], endPos[3];
		dtPolyRef startRef, endRef;
		/// Result.
		dtPolyRef* path;
		int npath;
		/// State.
		dtStatus status;
		int keepAlive;
		const dtQueryFilter* filter; ///< TODO: This is potentially dangerous!
		float heuristicScale; ///< ROCKS: search heuristic scale
		float costLimit; ///< ROCKS: search cost limit
	};
	
	static const int MAX_QUEUE = 8;
	PathQuery m_queue[MAX_QUEUE];
	dtPathQueueRef m_nextHandle;
	int m_maxPathSize;
	int m_maxSearchNodeCount; ///< ROCKS: node count of the query, kept for rebind
	int m_queueHead;
	dtNavMeshQuery* m_navquery;
	
	void purge();
	
public:
	dtPathQueue();
	~dtPathQueue();
	
	bool init(const int maxPathSize, const int maxSearchNodeCount, dtNavMesh* nav);
	
	void update(const int maxIters);
	
	/// ROCKS: the search uses the caller heuristic scale and cost limit (dtNavMeshQuery::initSlicedFindPath,
	/// Docs/Design/Navigation decision ND43; Unreal Engine changed the same function).
	dtPathQueueRef request(dtPolyRef startRef, dtPolyRef endRef,
						   const float* startPos, const float* endPos, 
						   const float heuristicScale, const float costLimit,
						   const dtQueryFilter* filter);
	
	dtStatus getRequestStatus(dtPathQueueRef ref) const;
	
	dtStatus getPathResult(dtPathQueueRef ref, dtPolyRef* path, int* pathSize, const int maxPath);
	
	/// ROCKS: Drops the request so the queue no longer reads its filter; dtCrowd cancels a request it abandons
	/// (Docs/Design/Navigation 7.6). An unknown or invalid reference is ignored.
	void cancel(dtPathQueueRef ref);

	/// ROCKS: Drops every request and points the search query at @p nav, a navmesh with the same polygon
	/// references (a grown tile pool; Docs/Design/Navigation 7.6, NV7b2b2). Request handles keep counting so a
	/// dropped reference never names a later request.
	/// @return False if the query cannot be initialized for @p nav.
	bool rebind(dtNavMesh* nav);
	
	inline const dtNavMeshQuery* getNavQuery() const { return m_navquery; }

private:
	// Explicitly disabled copy constructor and copy assignment operator.
	dtPathQueue(const dtPathQueue&);
	dtPathQueue& operator=(const dtPathQueue&);
};

#endif // DETOURPATHQUEUE_H
