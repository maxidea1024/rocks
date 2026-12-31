// 셀로 나눈 맵의 DynamicModifiersOnly 갱신 규칙이다(Docs/Design/Navigation 8.7절 NV9c — 통지 판정,
// 바뀐 좌표). 바뀐 좌표는 저장한 tile과 지금 World가 다를 수 있는 좌표다. 셀이 오르내려도 그 밖의
// tile은 저장한 그대로 쓴다.
#include <Navigation/NavigationWorldSubsystem.h>

#include "NavBoundsTiles.h"
#include "NavDynamicState.h"
#include "NavLevelDataAccess.h"
#include "NavLevelDataState.h"
#include "NavMeshState.h"
#include "NavNoticeOrigin.h"

#include <Core/Algorithms.h>
#include <Navigation/NavMeshBuilder.h>
#include <Navigation/NavigationAllocator.h>
#include <World/Component.h>

namespace rocks {

bool NavigationWorldSubsystem::StreamsCells(usize agent) const noexcept {
    return levelData_ && agent < levelData_->agents.Size() &&
           !levelData_->agents[agent].streamed.level.IsNull();
}

bool NavigationWorldSubsystem::AnyAgentStreamsCells() const noexcept {
    for (usize agent = 0; levelData_ && agent < levelData_->agents.Size(); ++agent) {
        if (StreamsCells(agent)) {
            return true;
        }
    }

    return false;
}

bool NavigationWorldSubsystem::IsTileChanged(usize agent, NavTileCoord coord) const noexcept {
    return StreamsCells(agent) &&
           levelData_->agents[agent].streamed.changed.Contains(navigation::TileKeyOf(coord));
}

bool NavigationWorldSubsystem::IsStoredLevel(ObjectHandle level) const noexcept {
    if (level.IsNull() || world_ == nullptr) {
        return false;
    }

    // 내려가는 앞 맵의 요소는 새 맵에 바뀜으로 적지 않는다.
    if (level == world_->MainLevel() || IsRetiredLevel(level)) {
        return true;
    }

    return navigation::IsCellLevel(*world_, level) && !LeavesGeometryOut(level);
}

bool NavigationWorldSubsystem::IsRetiredLevel(ObjectHandle level) const noexcept {
    return levelData_ && levelData_->retiredLevels.Contains(level);
}

const HashSet<ObjectHandle>* NavigationWorldSubsystem::RetiredLevels() const noexcept {
    return levelData_ && !levelData_->retiredLevels.IsEmpty() ? &levelData_->retiredLevels
                                                              : nullptr;
}

bool NavigationWorldSubsystem::LeavesGeometryOut(ObjectHandle level) const noexcept {
    if (world_ == nullptr) {
        return false;
    }

    Result<bool> base = world_->IsLevelBaseNavigation(level);
    return base && !base.Value();
}

ObjectHandle NavigationWorldSubsystem::LevelOfComponent(const Component& component) const noexcept {
    if (world_ == nullptr) {
        return ObjectHandle{};
    }

    Result<ObjectHandle> level = world_->GetActorLevel(component.GetOwner());
    return level ? level.Value() : ObjectHandle{};
}

navigation::NavNoticeOrigin
NavigationWorldSubsystem::ChangeOrigin(const Component& component) const noexcept {
    const bool anyRetired = levelData_ && !levelData_->retiredLevels.IsEmpty();
    if (!dynamic_ || (dynamic_->adoptingLevels.IsEmpty() && !anyRetired)) {
        return {};
    }

    const ObjectHandle level = LevelOfComponent(component);
    if (anyRetired && IsRetiredLevel(level)) {
        return navigation::NavNoticeOrigin{ObjectHandle{}, true};
    }

    // 편입 창 레벨의 등록·값 바뀜·이동이다(배치 펼침과 그 프레임의 설정 포함).
    if (level.IsNull() || !dynamic_->adoptingLevels.Contains(level)) {
        return {};
    }

    return navigation::NavNoticeOrigin{level, IsStoredLevel(level)};
}

navigation::NavNoticeOrigin
NavigationWorldSubsystem::RemovalOrigin(const Component& component) const noexcept {
    if (!AnyAgentStreamsCells()) {
        return {};
    }

    const ObjectHandle level = LevelOfComponent(component);
    if (IsRetiredLevel(level)) {
        return navigation::NavNoticeOrigin{ObjectHandle{}, true};
    }

    // 게임이 먼저 파괴한 것은 같은 프레임에 셀이 내려가도 실행 중 바뀜이다. 파괴 이유는 먼저 정한
    // 것이 남는다.
    if (level.IsNull() || component.GetEndReason() == EndPlayReason::Destroyed) {
        return {};
    }

    Result<bool> leaving = world_->IsLevelPendingDestroy(level);
    return navigation::NavNoticeOrigin{ObjectHandle{},
                                       leaving && leaving.Value() && IsStoredLevel(level)};
}

Result<void>
NavigationWorldSubsystem::ListStreamedDirtyTiles(usize agent,
                                                 Array<NavTileCoord>& coords) noexcept {
    navigation::NavStreamedAgent& streamed = levelData_->agents[agent].streamed;
    const NavMesh& navMesh = navMeshes_[agent];
    // 실행 중 바뀜을 먼저 모두 적는다. 같은 Tick에 온 스트리밍 통지와의 순서에 결과가 달라지지
    // 않는다(규칙 3).
    for (const navigation::NavDirtyArea& area : dynamic_->dirtyAreas) {
        if (area.origin.streaming) {
            continue;
        }

        if (Result<void> listed = AppendAreaTiles(navMesh, area, coords); !listed) {
            return listed;
        }
    }

    for (const NavTileCoord coord : coords) {
        if (!streamed.changed.Add(navigation::TileKeyOf(coord))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 스트리밍 통지는 바뀐 좌표만 쌓는다(규칙 2).
    if (streamed.changed.IsEmpty()) {
        return Result<void>::Success();
    }

    for (const navigation::NavDirtyArea& area : dynamic_->dirtyAreas) {
        if (!area.origin.streaming) {
            continue;
        }

        const usize first = coords.Size();
        if (Result<void> listed = AppendAreaTiles(navMesh, area, coords); !listed) {
            return listed;
        }

        usize kept = first;
        for (usize i = first; i < coords.Size(); ++i) {
            const uint64 key = navigation::TileKeyOf(coords[i]);
            // 내려간 셀의 바닥 때문에 목록의 tile을 다시 지으면 구멍만 난다(규칙 6).
            if (streamed.changed.Contains(key) &&
                (area.frozen != navigation::NavDirtyFrozen::Removed ||
                 !streamed.coords.Contains(key))) {
                coords[kept++] = coords[i];
            }
        }

        (void)coords.TryResize(kept);
    }

    return Result<void>::Success();
}

Result<void> NavigationWorldSubsystem::ListChangedTiles(usize agent,
                                                        Array<NavTileCoord>& coords) noexcept {
    // 어느 좌표의 통지를 잃었는지 모르므로 레벨 tile이 붙은 좌표를 모두 바뀐 것으로 본다(규칙 8).
    navigation::NavAgentLevelState& state = levelData_->agents[agent];
    if (!state.streamed.changed.Reserve(state.streamed.changed.Count() + state.stacks.Count())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    state.stacks.ForEach([&](const uint64& key, const Array<navigation::NavTileLayer>&) noexcept {
        (void)state.streamed.changed.Add(key);
    });
    if (!coords.TryReserve(coords.Size() + state.streamed.changed.Count())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 올라오지 않은 좌표는 셀이 붙을 때 쌓는다(규칙 4).
    state.streamed.changed.ForEach([&](uint64 key) noexcept {
        const NavTileCoord coord = navigation::TileOfKey(key);
        if (TileLive(agent, coord)) {
            (void)coords.TryPushBack(coord);
        }
    });
    algo::Sort(coords.View(), &navigation::TileCoordBefore);
    return Result<void>::Success();
}

Result<void> NavigationWorldSubsystem::AppendAreaTiles(const NavMesh& navMesh,
                                                       const navigation::NavDirtyArea& area,
                                                       Array<NavTileCoord>& coords) noexcept {
    Result<void> listed = NavMeshBuilder::AppendDirtyTiles(
        navMesh, area.bounds, coords, (area.flags & navigation::NavDirtyUseAgentHeight) != 0);
    if (!listed && listed.Error() == ErrorCode::OutOfMemory) {
        return listed;
    }

    // 쓸 수 없는 영역은 닿는 좌표가 없는 것과 같다.
    return Result<void>::Success();
}

void NavigationWorldSubsystem::PushFrozenDirty(const Box<double>& bounds,
                                               const navigation::NavNoticeOrigin& origin,
                                               navigation::NavDirtyFrozen frozen) noexcept {
    navigation::NavDirtyArea area;
    area.bounds = bounds;
    area.flags = navigation::NavDirtyGeometry;
    area.origin = origin;
    area.frozen = frozen;
    if (!dynamic_->dirtyAreas.TryPushBack(area)) {
        RequestFullRebuild("dirty area", ErrorCode::OutOfMemory);
    }
}

} // namespace rocks
