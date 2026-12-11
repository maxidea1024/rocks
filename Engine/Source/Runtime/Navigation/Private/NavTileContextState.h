#pragma once

// tile 빌드 문맥 사본의 내용이다(Docs/Design/Navigation 4.10절 NV4b — NavTileBuildContext가 공유
// 소유로 쥔다). 잡은 뒤에는 바뀌지 않는다.
#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Navigation/NavAgentSettings.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavMeshGenerationSettings.h>
#include <Navigation/NavigationAllocator.h>

#include "NavBuildPlan.h"

namespace rocks::navigation {

struct NavTileContextState {
    NavTileContextState() noexcept : bounds(NavigationAllocator()) {
    }

    NavBuildPlan plan;
    Vec3d origin{};
    NavAgentSettings agent;
    NavMeshGenerationSettings generation;
    NavAreaTable areas;
    Array<Box<double>> bounds;
    uint64 buildSerial = 0;
    uint32 agentIndex = 0;
};

} // namespace rocks::navigation
