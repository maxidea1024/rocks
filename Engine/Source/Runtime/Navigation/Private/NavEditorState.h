#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Math/MathUtility.h>
#include <Core/Result.h>
#include <Navigation/NavMesh.h>
#include <Navigation/NavigationAllocator.h>
#include <Object/ObjectHandle.h>
#include <World/Navigation/LevelNavigationData.h>

namespace rocks::navigation {

// 충돌 형상을 기다리는 컴포넌트 하나다(Docs/Design/Navigation 15.4절).
struct NavWaitingGeometry {
    ObjectHandle owner;
    // 연 레벨과 함께 들어왔다. 저장한 navmesh가 이 형상을 이미 담고 있다.
    bool adopted = false;
    // 형상이 왔다. 다음 갱신이 뺀다. 메시 하나의 도착이 통지를 여러 번 낸다(기본 충돌, 형상).
    bool arrived = false;
};

// agent 하나를 편집기가 짓는 상태다(15.5절).
struct NavEditorAgentBuild {
    NavEditorAgentBuild() noexcept : tiles(NavigationAllocator()), refresh(NavigationAllocator()) {
    }

    // 원점이나 tile 자리가 바뀌어 옆에 짓는 navmesh다(atSide). 다 지으면 지금 것과 바꾼다. tile을
    // 갱신하는 동안에는 둘이 자리를 바꿔 지금 것이 여기 있다.
    NavMesh side;
    bool atSide = false;
    // 도는 전체 짓기가 넣었고 아직 짓지 않은 좌표다. 값은 편집도 그 좌표를 바꿨는지다. 그런 좌표는
    // 짓기를 취소해도 남긴다.
    HashMap<uint64, bool> tiles;
    // 저장본에 들지 않은 Actor의 자리다. 자동 갱신을 꺼도 짓고, 남은 일로 세지 않는다.
    HashSet<uint64> refresh;
};

// 편집 World만 갖는 상태다(Docs/Design/Navigation 15장 — Initialize가 만든다).
struct NavEditorState {
    NavEditorState() noexcept
        : waiting(NavigationAllocator()), rekeyedLinks(NavigationAllocator()),
          refreshActors(NavigationAllocator()), agents(NavigationAllocator()) {
    }

    // 오류: OutOfMemory.
    Result<void> Initialize(usize agentCount) noexcept {
        if (!agents.TryReserve(agentCount)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize i = 0; i < agentCount; ++i) {
            (void)agents.TryPushBack(NavEditorAgentBuild());
        }

        return Result<void>::Success();
    }

    void SetTileCollectLimit(double milliseconds) noexcept {
        // 한 시간보다 긴 값은 한도가 없는 것과 같다.
        tileCollectNanoseconds =
            static_cast<uint64>(math::Min(milliseconds, 3'600'000.0) * 1'000'000.0);
    }

    // 도는 전체 짓기를 그만둔다. 옆에 짓던 navmesh를 버린다. 대기 좌표는 부르는 쪽이 정리한다.
    // 요청한 짓기는 다시 시작해야 한다.
    void DropBuild() noexcept {
        startRequested = startRequested || (building && buildRequested);
        building = false;
        for (NavEditorAgentBuild& agent : agents) {
            agent.side = NavMesh();
            agent.atSide = false;
            agent.tiles.Clear();
        }
    }

    // 짓기와 관련한 것을 모두 잊는다(navigation을 끈 맵).
    void ForgetBuild() noexcept {
        DropBuild();
        buildRequested = false;
        startRequested = false;
        incomplete = false;
        failed = false;
        cancelled = false;
        staleSettings = false;
        for (NavEditorAgentBuild& agent : agents) {
            agent.refresh.Clear();
        }
    }

    // 여는 일과 기다리는 것을 잊는다. 낡음 표시는 그대로다.
    void Forget() noexcept {
        stored.Release();
        storedLevel = ObjectHandle{};
        waiting.Clear();
        adoptedWaiting = 0;
        opening = false;
        rekeyedLinks.Clear();
        refreshActors.Clear();
    }

    // 편입하는 주 Level의 저장본이다(OnLevelAdopting부터 OnLevelAdopted까지).
    LevelNavigationData stored;
    ObjectHandle storedLevel;
    // 형상을 기다리는 컴포넌트다. 막 등록한 것은 메시 요청이 통지 뒤에 나가므로 우선 넣고, 다음
    // 갱신이 기다리지 않는 것을 뺀다.
    HashMap<ObjectHandle, NavWaitingGeometry> waiting;
    // waiting에서 편입했고 아직 오지 않은 것의 수다.
    usize adoptedWaiting = 0;
    // 여는 창이 열려 있다. tile을 내지 않고 저장본을 내보내지 않는다.
    bool opening = false;
    // 창이 닫힐 때 link 표를 채우지 못했다. 전체 짓기가 채운다. 그 앞에는 link가 있는 tile을 다시
    // 지어 저장할 수 없다.
    bool linksMissing = false;
    // navigation을 끈 맵으로 열었다. 켜면 그때 처음 상태를 정한다.
    bool openedOff = false;
    // id가 겹쳐 새 id를 받은 smart link다. 저장한 tile은 옛 id를 담고 있다.
    Array<ObjectHandle> rekeyedLinks;
    // 저장본에 들지 않은 Actor다(RefreshStoredActors).
    Array<ObjectHandle> refreshActors;
    // 전체 짓기가 켜진 agent 모두에서 끝나야 풀리는 표시다(NavigationBuildStatus).
    bool neverBuilt = false;
    bool unusable = false;
    bool storedOutdated = false;
    // 전체 짓기를 그만두었다. 그 뒤 전체 짓기가 끝나야 풀린다.
    bool cancelled = false;
    // 마지막 전체 짓기가 켜진 agent를 다 짓지 못했다(입력 오류). 저절로 되풀이하지 않는다.
    bool failed = false;

    // agent 번호마다 하나다.
    Array<NavEditorAgentBuild> agents;
    // 전체 짓기가 도는 중이다. 편집 때문에 저절로 시작한 것과 요청한 것이 같은 길을 쓴다.
    bool building = false;
    // 도는 짓기에서 짓지 못한 agent가 있다(입력 오류).
    bool incomplete = false;
    // RequestBuild로 요청했고 아직 끝나지 않았다.
    bool buildRequested = false;
    // 요청한 짓기를 (다시) 시작해야 한다.
    bool startRequested = false;
    // 지금 navmesh는 앞의 맵 설정으로 지은 것이다. 저장하지 않는다.
    bool staleSettings = false;
    // 편집을 따라 tile을 짓는다(SetAutoUpdate).
    bool autoUpdate = true;
    // tile을 새로 내지 않는다(SetBuildPaused).
    bool paused = false;
    // FinishBuild가 도는 중이다. 한 프레임의 시간 한도를 두지 않는다.
    bool finishing = false;
    // 이번 프레임에 보이는 navmesh가 바뀌었다. 한 번 더 그리게 한다.
    bool redraw = false;
    // 한 프레임에 tile 형상을 모으는 시간의 상한(ns)이다.
    uint64 tileCollectNanoseconds = 0;
};

} // namespace rocks::navigation

#endif // ROCKS_WITH_EDITOR_DATA
