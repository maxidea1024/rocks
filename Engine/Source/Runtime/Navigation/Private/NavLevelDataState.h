#pragma once

// 레벨 navigation 데이터 붙이기 상태다(Docs/Design/Navigation 5.5절 NV5a2 — 좌표마다 쌓기, 레벨마다
// 붙인 tile·상자 — 미상주 좌표는 NavMesh 상태가 갖는다). subsystem이 Static Game·Tryout World에서
// Initialize 때 만든다.
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Navigation/NavLevelData.h>
#include <Navigation/NavTileCoord.h>
#include <Navigation/NavTileData.h>
#include <Navigation/NavigationAllocator.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

#include "NavBoundsTiles.h"
#include "NavTileSurface.h"

namespace rocks::navigation {

// 좌표 쌓기의 한 항목이다. owner가 null이면 형상 빌드 tile이다. 쌓기에서는 tile이 비지 않은 맨 위
// 항목 하나가 보인다(shown). 보이는 항목의 tile은 navmesh에 있어 여기서는 비어 있고, 나머지는 떼어
// 둔 tile byte다(5.2절 ND21, 14.5절 ND118). 모두 비었으면 보이는 항목이 없다.
struct NavTileLayer {
    ObjectHandle owner;
    NavTileData tile;
    // 그 레벨을 편입한 차례다(NavLevelAgentPart::order — 형상 빌드 tile은 0). 아래에서 위로 커진다.
    uint64 order = 0;
    // 데이터로 온 표면이다(없으면 null). 형상 빌드 tile의 표면은 navmesh 상태가 쥔다.
    SharedPtr<const NavTileSurface> surface;
    bool shown = false;
};

// 보이는 항목의 번호다. 없으면 layers의 크기다.
inline usize ShownLayerOf(const Array<NavTileLayer>& layers) noexcept {
    for (usize i = 0; i < layers.Size(); ++i) {
        if (layers[i].shown) {
            return i;
        }
    }

    return layers.Size();
}

// 레벨 하나가 agent 하나에 붙인 몫이다.
struct NavLevelAgentPart {
    NavLevelAgentPart() noexcept : tiles(NavigationAllocator()), boxes(NavigationAllocator()) {
    }

    usize agent = 0;
    // 그 레벨을 편입한 차례다(NavLedgerLevel::order). 나눠 붙는 tile도 이 차례로 쌓는다.
    uint64 order = 0;
    // 붙인 좌표 열쇠다(쌓기에 기록된 것만 — 자리 상한을 넘어 버린 tile은 없다).
    Array<uint64> tiles;
    // 그 레벨 경계 volume 상자(World cm)와 navmesh 원점 기준 높이 범위(재배치한 값)다.
    Array<Box<double>> boxes;
    float minHeight = 0.0f;
    float maxHeight = 0.0f;
};

// 데이터가 붙은(셀이면 붙이는 중인) 레벨이다.
struct NavAttachedLevel {
    NavAttachedLevel() noexcept : parts(NavigationAllocator()) {
    }

    // agent의 몫이다. 없으면 nullptr이다.
    NavLevelAgentPart* Part(usize agent) noexcept {
        for (NavLevelAgentPart& part : parts) {
            if (part.agent == agent) {
                return &part;
            }
        }

        return nullptr;
    }

    // 끈 agent의 몫은 뺀다. 몫이 하나도 남지 않아도 레벨은 기록에 남는다(12.7.6절).
    Array<NavLevelAgentPart> parts;
    // 로그에 쓰는 레벨 패키지와 셀 번호다. 셀의 떼기는 Level이 World에서 사라진 뒤에도 이어진다.
    AssetId asset;
    int32 cellIndex = 0;
    // 스트리밍 셀의 데이터다(NavLevelDataKind::Cell — 상자가 없다).
    bool cell = false;
    // 표면을 담지 않은 데이터의 agent bit와, 그것을 알렸는지다(14.5절).
    uint32 surfacelessAgents = 0;
    bool surfacelessWarned = false;
    // 손상된 표면을 알렸다.
    bool corruptSurfaceWarned = false;
};

// 셀에서 붙일 agent 하나의 몫이다.
struct NavCellSource {
    usize agent = 0;
    // 데이터(NavLevelData::Agents)의 몇 번째인지다.
    usize data = 0;
};

// 여러 Tick에 나눠 하는 셀 하나의 붙이기나 떼기다(8.6.1절 NV9e). 붙인 tile은 붙이기면
// NavLevelDataState::levels의 기록에, 떼기면 여기 record에 있다.
struct NavCellWork {
    NavCellWork() noexcept : sources(NavigationAllocator()) {
    }

    ObjectHandle level;
    // 참이면 떼기다.
    bool detach = false;
    // 붙일 데이터의 보기다(붙이기만). byte는 장부(NavLedgerLevel::bytes)가 쥔다. 기록의 몫은
    // 번호가 아니라 agent로 찾는다. 줄에 있는 동안 agent를 끄고 켜면 몫이 바뀌기 때문이다.
    NavLevelData data;
    Array<NavCellSource> sources;
    // 뗄 기록이다(떼기만).
    NavAttachedLevel record;
    // 다음에 할 agent 몫(붙이기는 sources, 떼기는 record.parts의 번호)과 그 안의 tile이다.
    usize part = 0;
    usize tile = 0;
    // 지금 agent 몫에서 아래 tile을 되돌리지 못한 것이 있다(떼기만).
    bool restoreFailed = false;
};

// 셀로 나눈 맵의 주 데이터 가운데 agent 하나의 몫이다(8.6절).
struct NavStreamedAgent {
    NavStreamedAgent() noexcept : coords(NavigationAllocator()), changed(NavigationAllocator()) {
    }

    // 주 데이터를 붙인 주 Level이다. null이면 셀 데이터를 붙일 수 없다.
    ObjectHandle level;
    // 셀 데이터가 같아야 하는 값이다(데이터에 적힌 그대로).
    ContentHash fingerprint{};
    Vec3d origin{};
    float tileWidth = 0.0f;
    // 셀들에 든 모든 tile의 좌표 열쇠다(navmesh 원점 기준).
    HashSet<uint64> coords;
    // 저장한 tile과 지금 World가 다를 수 있는 좌표의 열쇠다(8.7절 바뀐 좌표). 셀이 내려가도 남고
    // 주 데이터와 함께 비워진다.
    HashSet<uint64> changed;
};

// agent 하나의 붙이기 상태다.
struct NavAgentLevelState {
    NavAgentLevelState() noexcept
        : stacks(NavigationAllocator()), baseBounds(NavigationAllocator()) {
    }

    // 레벨 항목이 있는 좌표의 쌓기다(뒤가 맨 위).
    HashMap<uint64, Array<NavTileLayer>> stacks;
    // 처음 붙일 때 navmesh가 가진 형상 빌드 경계·높이다(데이터만 있는 navmesh는 없음). 경계는 이
    // 값과 붙은 레벨 상자의 합이다.
    Array<Box<double>> baseBounds;
    float baseMinHeight = 0.0f;
    float baseMaxHeight = 0.0f;
    bool hasBase = false;
    // base를 떴다(그 navmesh에 처음 붙였다).
    bool captured = false;
    NavStreamedAgent streamed;
};

// 레벨 데이터 붙이기 상태 전체다.
struct NavLevelDataState {
    NavLevelDataState() noexcept
        : levels(NavigationAllocator()), agents(NavigationAllocator()),
          retiredLevels(NavigationAllocator()), cellWork(NavigationAllocator()) {
    }

    // 데이터가 붙은 레벨이다(붙인 agent 몫이 하나도 없는 레벨은 넣지 않는다. 붙인 agent를 모두
    // 끈 레벨은 남는다). 셀은 붙이기를 줄에
    // 넣을 때 넣고, 떼기를 줄에 넣을 때 뺀다.
    HashMap<ObjectHandle, NavAttachedLevel> levels;
    Array<NavAgentLevelState> agents;
    // 새 주 데이터가 붙을 때 이미 내려가던 레벨과 앞 맵의 셀이다. 그 뒤에 오는 이 레벨들의 통지는
    // 새 맵의 바뀜이 아니다(8.7.1절). 모두 World에서 사라지면 비운다.
    HashSet<ObjectHandle> retiredLevels;
    // 셀의 붙이기와 떼기를 들어온 순서대로 쌓은 줄이다(앞이 먼저 — 8.6.1절).
    Array<NavCellWork> cellWork;
};

} // namespace rocks::navigation
