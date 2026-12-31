#pragma once

// 편입한 레벨마다 무엇을 가졌는지 적는 장부다(Docs/Design/Navigation 12.7.5절 NV12b1). agent를
// 나중에 켤 때 어느 레벨에서 무엇을 붙일지, 무엇이 빠졌는지 안다. 갱신 방식의
// 상태(NavLevelDataState) 밖에 두어 갱신 방식을 바꿔도 잃지 않는다. Game·Tryout World만 적는다.
#include <Core/Containers/Array.h>
#include <Navigation/NavigationAllocator.h>
#include <Object/ObjectHandle.h>
#include <World/Navigation/LevelNavigationData.h>

namespace rocks::navigation {

// 레벨이 가진 데이터의 종류다.
enum class NavLedgerData : uint8 {
    // 데이터가 없거나 쓸 수 없다(옮긴 레벨 포함).
    None,
    // 걷는 영역 없음 표지다(경계 volume 없는 레벨).
    NoArea,
    // 한 덩어리 데이터다.
    Whole,
    // 셀로 나눈 맵의 주 데이터다.
    Main,
    // 스트리밍 셀의 데이터다.
    Cell,
};

// 편입한 레벨 하나다.
struct NavLedgerLevel {
    ObjectHandle level;
    // 편입한 차례다(tile 쌓기의 NavLevelAgentPart::order). 나중에 붙여도 이 값을 쓴다.
    uint64 order = 0;
    NavLedgerData data = NavLedgerData::None;
    // 데이터에 든 지원 agent다(bit i가 agent i). 붙이지 못한 agent는 뺀다.
    uint32 agents = 0;
    // 켠 agent가 쓸 데이터가 없는데 아직 알리지 않았다.
    bool waiting = false;
    // 붙이지 않은 몫을 붙일 때 쓰는 byte다. 비어 있으면 놓았다.
    LevelNavigationData bytes;

    // 자기 영역의 경계를 정하는 데이터가 있는지다(셀은 주 데이터가 대신한다).
    bool HasArea() const noexcept {
        return data == NavLedgerData::Whole || data == NavLedgerData::Main;
    }
};

struct NavLevelLedger {
    NavLevelLedger() noexcept : levels(NavigationAllocator()) {
    }

    NavLedgerLevel* Find(ObjectHandle level) noexcept {
        for (NavLedgerLevel& entry : levels) {
            if (entry.level == level) {
                return &entry;
            }
        }

        return nullptr;
    }

    void Erase(ObjectHandle level) noexcept {
        for (usize i = 0; i < levels.Size(); ++i) {
            if (levels[i].level == level) {
                (void)levels.TryRemoveAt(i);
                return;
            }
        }
    }

    // 편입한 차례대로다.
    Array<NavLedgerLevel> levels;
    uint64 nextOrder = 1;
};

} // namespace rocks::navigation
