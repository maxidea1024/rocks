#pragma once

#include <Base/Types.h>
#include <Navigation/NavRuntimeGeneration.h>

namespace rocks {

class DebugTextBatch;
class NavMesh;

} // namespace rocks

namespace rocks::navigation {

// 화면 요약에서 navmesh가 모르는 값이다(Docs/Design/Navigation 9.7절).
struct NavDebugInformation {
    usize agent = 0;
    NavRuntimeGeneration generation = NavRuntimeGeneration::Static;
    // 전체 다시 짓기를 기다린다.
    bool needsRebuild = false;
    // invoker 둘레만 짓는다.
    bool activeTilesOnly = false;
    usize activeTiles = 0;
    usize invokers = 0;
    usize runningTiles = 0;
    usize waitingTiles = 0;
    usize smartLinks = 0;
    // 지은 시간의 통계도 낸다.
    bool buildTimes = false;
};

// navMesh의 요약을 화면 줄로 넣고 빈 줄로 끝낸다. 시험이 부르려고 내보낸다.
ROCKS_NAVIGATION_API void AddNavMeshInformation(const NavMesh& navMesh,
                                                const NavDebugInformation& information,
                                                DebugTextBatch& out) noexcept;

} // namespace rocks::navigation
