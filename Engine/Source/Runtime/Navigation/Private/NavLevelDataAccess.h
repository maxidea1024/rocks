#pragma once

// 레벨 navigation 데이터를 붙이는 두 파일(NavigationLevelData.cpp, NavigationStreamedData.cpp)이
// 함께 쓰는 조회다.
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Navigation/NavLevelData.h>
#include <Navigation/NavTileCoord.h>
#include <Object/AssetId.h>
#include <World/LevelTransform.h>
#include <World/World.h>
#include <string.h>

#include "NavMeshState.h"

namespace rocks::navigation {

// 로그에 쓰는 레벨 패키지 AssetId다(패키지 없는 레벨은 빈 값).
inline AssetId LevelAssetOf(World& world, ObjectHandle level) noexcept {
    Result<AssetId> asset = world.GetLevelAsset(level);
    return asset ? asset.Value() : AssetId{};
}

// level의 셀 번호다. 셀이 아니면 NoStreamingCell이다.
inline int32 CellIndexOf(World& world, ObjectHandle level) noexcept {
    Result<int32> cell = world.GetLevelStreamingCell(level);
    return cell ? cell.Value() : NoStreamingCell;
}

// 스트리밍 셀로 편입한 Level인지다.
inline bool IsCellLevel(World& world, ObjectHandle level) noexcept {
    return CellIndexOf(world, level) != NoStreamingCell;
}

// 레벨 Transform으로 옮겨 놓은 Level인지다(Docs/Design/Prefab 16.42절 T6). 저장한 tile은 레벨
// 좌표의 축 정렬 격자라 옮긴 레벨에는 붙일 수 없다.
inline bool IsMovedLevel(World& world, ObjectHandle level) noexcept {
    Result<Transform> transform = world.GetLevelTransform(level);
    return transform && !IsIdentityLevelTransform(transform.Value());
}

// 걷는 영역 없음 표지인지다. 모든 agent의 상자가 0이다(5.4절 — 경계 volume 없는 레벨).
inline bool HasNoArea(Span<const NavLevelAgent> agents) noexcept {
    for (const NavLevelAgent& agent : agents) {
        if (!agent.boxes.IsEmpty()) {
            return false;
        }
    }

    return !agents.IsEmpty();
}

// agent 이름 글자를 use(StringView)에 넘긴다. names는 이름을 담은 pool이다
// (NavigationWorldSubsystem::agentNames_). 빈 Name은 빈 글자다(기본 agent). 실패: NotReady(이름
// pool 없음), 이름 pool의 오류.
template <class Use>
Result<void> WithAgentName(NamePool* names, const Name& name, Use&& use) noexcept {
    if (name.IsNone()) {
        use(StringView());
        return Result<void>::Success();
    }

    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Result<NameLease> lease = names->Acquire(name);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    use(lease.Value().View());
    return Result<void>::Success();
}

// agent 이름이 text와 같은지다(WithAgentName과 같은 pool).
inline Result<bool> AgentNamed(NamePool* names, const Name& name, StringView text) noexcept {
    bool same = false;
    Result<void> read = WithAgentName(names, name, [&](StringView own) noexcept {
        same = own.ByteCount() == text.ByteCount() &&
               memcmp(own.Data(), text.Data(), own.ByteCount()) == 0;
    });
    if (!read) {
        return Result<bool>::Failure(read.Error());
    }

    return Result<bool>::Success(same);
}

inline bool HasTileAt(const NavMesh& navMesh, NavTileCoord coord) noexcept {
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    return state != nullptr && state->mesh != nullptr &&
           state->mesh->getTileRefAt(coord.x, coord.y, 0) != 0;
}

} // namespace rocks::navigation
