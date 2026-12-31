#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

// 편집 World의 navmesh가 지금 어떤 상태인지다(NavigationSystem::BuildStatus —
// Docs/Design/Navigation 15.3절). 여러 값이 함께 참일 수 있다. 편집기의 알림과 저장이 쓴다.
//
// 사용 예:
//   const NavigationBuildStatus status = navigation->BuildStatus();
//   if (status.IsOutdated() && !status.building) { ShowRebuildNotice(); }
struct NavigationBuildStatus {
    // 아직 짓지 않은 tile 수다. 아직 tile로 바뀌지 않은 편집은 세지 않으므로, 남은 일이 있는지는
    // pending으로 본다.
    uint32 remainingTiles = 0;
    // 경계 volume은 있는데 지은 navmesh도 저장한 데이터도 없다.
    bool neverBuilt = false;
    // 저장한 데이터를 쓸 수 없다(판이나 agent 설정이 다르거나 읽지 못했다).
    bool unusable = false;
    // 저장한 데이터가 레벨보다 낡은 것으로 적혀 있다.
    bool storedOutdated = false;
    // 전체 짓기를 그만두었다.
    bool cancelled = false;
    // 바뀌었는데 아직 짓지 않은 것이 있다.
    bool pending = false;
    // 충돌 형상이 아직 오지 않은 컴포넌트가 있다.
    bool waitingForGeometry = false;
    // 마지막 전체 짓기가 일부 agent의 navmesh를 짓지 못했다(경계가 너무 높은 등 — 까닭은 로그에
    // 있다). 그 agent는 앞의 navmesh를 쓴다.
    bool incomplete = false;
    // RequestBuild로 요청한 짓기가 돌고 있다.
    bool building = false;

    // 전체를 다시 지어야 풀리는 상태인지다. 일부 tile만 새로 지어서는 풀리지 않는다.
    bool NeedsFullBuild() const noexcept {
        return neverBuilt || unusable || storedOutdated || cancelled || incomplete;
    }

    // navmesh가 지금 레벨과 다를 수 있는지다.
    bool IsOutdated() const noexcept {
        return NeedsFullBuild() || pending || waitingForGeometry;
    }
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
