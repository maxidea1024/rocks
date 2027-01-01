#pragma once

// 실행 중 navmesh 갱신 상태다(Docs/Design/Navigation 4.10절 NV4a3a — 색인·dirty 영역·agent별 대기
// tile).
#include "NavDebugCollection.h"
#include "NavElementIndex.h"
#include "NavNoticeOrigin.h"
#include "NavPendingInstances.h"
#include "NavTileJob.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/UniquePtr.h>
#include <Navigation/NavGeometry.h>
#include <Navigation/NavInvokerSettings.h>
#include <Navigation/NavTileBuildContext.h>
#include <Navigation/NavTileCoord.h>
#include <Navigation/NavigationAllocator.h>
#include <Object/ObjectHandle.h>

namespace rocks::navigation {

// dirty 영역 표지다(UE ENavigationDirtyFlag — UseAgentHeight는 agent 높이 포함 modifier를 낸
// 요소다, Docs/Design/Navigation 2.7.2절).
inline constexpr uint8 NavDirtyGeometry = 1u << 0;
inline constexpr uint8 NavDirtyDynamicModifier = 1u << 1;
inline constexpr uint8 NavDirtyNavigationBounds = 1u << 2;
inline constexpr uint8 NavDirtyUseAgentHeight = 1u << 3;

// 고정 형상이 바뀐 영역인지다(Docs/Design/Navigation 8.7.2절 규칙 6 — 셀로 나눈 맵만).
enum class NavDirtyFrozen : uint8 {
    None,
    // 올라온 저장 셀의 형상을 더했다. 그 형상 없이 다시 지은 tile을 고친다.
    Added,
    // 내려간 셀의 형상을 뺐다. 주 데이터의 목록에 없는 좌표만 다시 짓는다.
    Removed,
};

// 한 Tick에 쌓인 바뀐 영역이다(월드 AABB, 표지).
struct NavDirtyArea {
    Box<double> bounds;
    uint8 flags = 0;
    // 편입 통지면 그 레벨이 쌓기 맨 위인 좌표는 빼고 쌓는다(5.5절 NV5d). 셀로 나눈 맵의 agent는
    // 8.7.2절 규칙 1·2를 따른다.
    NavNoticeOrigin origin;
    NavDirtyFrozen frozen = NavDirtyFrozen::None;
    // 셀로 나눈 맵의 주 데이터를 가진 agent만 본다(8.7.2절 규칙 9로 쌓은 영역).
    bool streamedAgentsOnly = false;
};

// 대기 tile 하나다(도착 번호 — seed 정렬에서 거리가 같으면 들어온 차례, 4.10절 NV4b).
struct NavPendingTile {
    NavTileCoord coord{};
    uint64 sequence = 0;
};

// tile 좌표의 대기 집합 열쇠다.
inline uint64 PendingTileKey(NavTileCoord coord) noexcept {
    return (static_cast<uint64>(static_cast<uint32>(coord.x)) << 32) |
           static_cast<uint64>(static_cast<uint32>(coord.y));
}

// tile 좌표 열쇠를 좌표로 되돌린다.
inline NavTileCoord PendingTileCoord(uint64 key) noexcept {
    return NavTileCoord{static_cast<int32>(static_cast<uint32>(key >> 32)),
                        static_cast<int32>(static_cast<uint32>(key))};
}

// agent 하나의 대기 tile이다(좌표 하나에 한 항목 — queued가 좌표 열쇠). building은 짓는 중 job의
// 좌표 열쇠다(4.10절 NV4b — 그 좌표는 끝날 때까지 다시 내지 않는다). context는 문맥 사본
// 캐시다(전체 빌드·경계 바꾸기 때 버린다).
struct NavPendingTiles {
    NavPendingTiles() noexcept
        : queue(NavigationAllocator()), queued(NavigationAllocator()),
          building(NavigationAllocator()), active(NavigationAllocator()),
          rebuiltUntil(NavigationAllocator()) {
    }

    // 대기를 비운다(짓는 중 집합·문맥은 그대로).
    void Clear() noexcept {
        queue.Clear();
        queued.Clear();
        needsSort = false;
    }

    // 좌표를 대기에 넣는다(이미 있으면 그대로 — 새로 넣으면 다음 정렬 대상). 할당 실패면 거짓.
    bool Enqueue(NavTileCoord coord) noexcept {
        const uint64 key = PendingTileKey(coord);
        if (queued.Contains(key)) {
            return true;
        }

        if (!queued.Add(key)) {
            return false;
        }

        if (!queue.TryPushBack(NavPendingTile{coord, nextSequence++})) {
            (void)queued.Erase(key);
            return false;
        }

        needsSort = true;
        return true;
    }

    // queued에서 빠진 좌표를 queue에서 지운다(차례는 지킨다).
    void DropUnqueued() noexcept {
        usize kept = 0;
        for (usize i = 0; i < queue.Size(); ++i) {
            if (queued.Contains(PendingTileKey(queue[i].coord))) {
                queue[kept++] = queue[i];
            }
        }

        (void)queue.TryResize(kept);
    }

    Array<NavPendingTile> queue;
    HashSet<uint64> queued;
    HashSet<uint64> building;
    // 활성 tile 좌표 열쇠다(4.10절 NV4c — 활성 tile 모드에서만 쓴다, UE ActiveTileSet).
    HashSet<uint64> active;
    // 막 붙은 좌표와 붉게 두는 끝 시각이다(displayTime 기준, 9.6절 ND79). 디버그 표시가 켜져 있을
    // 때만 적는다. 가장 늦은 끝이 지나면 비운다.
    HashMap<uint64, double> rebuiltUntil;
    double lastRebuiltUntil = 0.0;
    uint64 nextSequence = 0;
    // 붙이기 세대다(5.5절 NV5d — 레벨 데이터 붙이기·떼기 때 올린다, job이 낼 때 담는다).
    uint64 attachStamp = 0;
    // 새 좌표가 들어와 이번 Tick에 정렬한다.
    bool needsSort = false;
    NavTileBuildContext context;
};

// invoker 하나의 마지막 갱신 값이다(4.10절 NV4c — 위치·입력 값).
struct NavInvokerSample {
    Vec3d location{};
    NavInvokerSettings settings;
};

// 고정 형상 요소 하나의 범위다(frozenGeometry의 indices [firstIndex, indexEnd)와 heightfields
// [firstHeightfield, heightfieldEnd), instancedSurfaces [firstInstanced, instancedEnd)).
struct NavFrozenRange {
    usize firstIndex = 0;
    usize indexEnd = 0;
    usize firstHeightfield = 0;
    usize heightfieldEnd = 0;
    usize firstInstanced = 0;
    usize instancedEnd = 0;
};

// Static이 아닌 World의 갱신 상태다(subsystem이 Initialize에서 만든다).
struct NavDynamicState {
    NavDynamicState() noexcept
        : dirtyAreas(NavigationAllocator()), pending(NavigationAllocator()),
          frozenRanges(NavigationAllocator()), frozenByLevel(NavigationAllocator()),
          adoptingLevels(NavigationAllocator()), relevantPending(NavigationAllocator()),
          instancePending(NavigationAllocator()), jobs(NavigationAllocator()),
          seeds(NavigationAllocator()), invokerSamples(NavigationAllocator()) {
    }

    // 실행 중 따라가는 요소다(Dynamic은 None이 아닌 모든 종류, DynamicModifiersOnly는 형상 밖).
    NavElementIndex index;
    Array<NavDirtyArea> dirtyAreas;
    // agent 번호마다 하나다.
    Array<NavPendingTiles> pending;
    // DynamicModifiersOnly가 전체 빌드 때 고정한 형상이다(UE game-static navmesh가 형상 층을 두고
    // modifier만 다시 칠함 — 4.10절 NV4a3a 리뷰 M2). index에 없는 handle만 이 형상을 쓴다.
    NavElementIndex frozenIndex;
    NavGeometry frozenGeometry;
    HashMap<ObjectHandle, NavFrozenRange> frozenRanges;
    // 고정 요소의 소유 레벨 → 요소 목록이다(5.5절 NV5d — 레벨을 내리면 바로 뺀다).
    HashMap<ObjectHandle, Array<ObjectHandle>> frozenByLevel;
    // 고정 형상에서 버린 삼각형 index·heightfield·인스턴스 표면 수다(어느 하나라도 살아 있는
    // 수보다 많아지면 다시 채운다).
    usize frozenGarbage = 0;
    usize frozenHeightfieldGarbage = 0;
    usize frozenInstancedGarbage = 0;

    // range를 버린 것으로 센다.
    void DiscardFrozen(const NavFrozenRange& range) noexcept {
        frozenGarbage += range.indexEnd - range.firstIndex;
        frozenHeightfieldGarbage += range.heightfieldEnd - range.firstHeightfield;
        frozenInstancedGarbage += range.instancedEnd - range.firstInstanced;
    }

    // 레벨 데이터 모드에서 아직 형상을 고정하지 않았다(첫 다시 짓기 앞에 고정한다 — NV5d).
    bool geometryPending = false;
    // 편입 창 레벨이다(OnLevelAdopting부터 다음 Tick 처음까지 — NV5d 통지 소속 판정).
    HashSet<ObjectHandle> adoptingLevels;
    // 다음 Tick 처음에 다시 모을 nav 관여 컴포넌트와 그 통지다(2.7.1절 ND57 — 한 프레임 바뀜 합침).
    HashMap<ObjectHandle, NavNoticeOrigin> relevantPending;
    // 표면을 다시 만들 인스턴스 메시다. 색인을 읽거나 채우는 쪽이 먼저 처리한다(13.3절).
    HashMap<ObjectHandle, NavPendingInstances> instancePending;
    // 경계 volume 바뀜이 쌓였다(다음 Tick이 경계를 다시 모아 바꾼다 — 4.10절 NV4a3b).
    bool boundsChanged = false;
    // 고정 범위를 넘은 경계의 지연 전체 다시 짓기를 세는 중이다(남은 초).
    bool boundsRebuildScheduled = false;
    double boundsRebuildRemaining = 0.0;
    // 짓는 중 worker job이다(낸 차례 — 4.10절 NV4b).
    Array<UniquePtr<NavTileJob>> jobs;
    // 대기 tile 정렬 seed다(SetNavigationSeedLocations — 비면 경계 합 중심).
    Array<Vec3d> seeds;
    // 마지막 갱신의 invoker 위치다(정렬 seed·활성 tile — 4.10절 NV4c).
    Array<NavInvokerSample> invokerSamples;
    // World 시간(Tick deltaSeconds 합)과 다음 invoker 갱신 시각이다(첫 갱신은 0 — UE
    // NextInvokersUpdateTime).
    double worldTime = 0.0;
    double nextInvokerUpdate = 0.0;
    // 시간 배율을 따르지 않는 시간이다(디버그 표시). World가 멈추면 Tick이 없어 함께 멈춘다.
    double displayTime = 0.0;
    // 디버그 표시가 모아 둔 입력 형상이다(9.6절 ND80).
    NavDebugCollection debugCollection;
    // 내기를 시작하는 agent다(Tick마다 돈다 — 한 agent의 독점 방지).
    usize nextAgent = 0;
    // Submit 역압력(CapacityExceeded)이 짓는 중 job 없이 이어진 Tick 수와 그 Warning을 남겼는지다.
    uint32 submitStallTicks = 0;
    bool submitStallWarned = false;
    // 역압력 아닌 Submit 실패 Warning을 남겼는지다(성공하면 다시 거짓).
    bool submitFailureWarned = false;
};

} // namespace rocks::navigation
