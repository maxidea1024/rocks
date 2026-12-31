#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Navigation/NavigationAllocator.h>
#include <Object/ObjectHandle.h>
#include <World/Navigation/LevelNavigationData.h>

namespace rocks::navigation {

// 충돌 형상을 기다리는 컴포넌트 하나다(Docs/Design/Navigation 15.4절).
struct NavWaitingGeometry {
    ObjectHandle owner;
    // 연 레벨과 함께 들어왔다. 저장한 navmesh가 이 형상을 이미 담고 있다.
    bool adopted = false;
    // 형상이 이번 프레임에 왔다. 다음 갱신이 뺀다. 메시 하나의 도착이 통지를 여러 번 낸다(기본
    // 충돌, 형상).
    bool arrived = false;
};

// 편집 World만 갖는 상태다(Docs/Design/Navigation 15장 — Initialize가 만든다).
struct NavEditorState {
    NavEditorState() noexcept
        : waiting(NavigationAllocator()), rekeyedLinks(NavigationAllocator()),
          refreshActors(NavigationAllocator()) {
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
};

} // namespace rocks::navigation

#endif // ROCKS_WITH_EDITOR_DATA
