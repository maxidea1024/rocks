#pragma once

// 저장한 표면에서 좌표 하나를 다시 짓는 입력이다(Docs/Design/Navigation 14.5절). 여러 레벨이 같은
// 좌표를 덮으면 위 레벨의 표면부터 지어 처음으로 비지 않은 tile을 쓴다.
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Navigation/NavMeshBuilder.h>
#include <Navigation/NavTileCoord.h>
#include <Navigation/NavTileData.h>
#include <Navigation/NavigationAllocator.h>

#include "NavTileSurface.h"

namespace rocks::navigation {

// 좌표 쌓기의 항목 번호가 없음이다(쌓기가 없는 좌표, 모두 빈 결과).
inline constexpr usize NavNoLayer = IndexNone;

// 좌표를 무엇으로 다시 짓는지다.
enum class NavTileSource : uint8 {
    // 지금 World의 형상과 modifier로 짓는다.
    Geometry,
    // 저장한 표면과 지금 modifier로 짓는다.
    Surfaces,
    // 지을 표면이 없다. 지금 tile을 그대로 둔다.
    Keep,
};

// 좌표 하나의 표면이다. 표면을 공유로 쥐므로 worker가 짓는 동안 레벨이 내려가도 된다.
struct NavTileLayers {
    struct Entry {
        SharedPtr<const NavTileSurface> surface;
        // 좌표 쌓기의 항목 번호다. 쌓기가 없으면 NavNoLayer다.
        usize layer = NavNoLayer;
    };

    NavTileLayers() noexcept : entries(NavigationAllocator()) {
    }

    // 위에서 아래 차례다.
    Array<Entry> entries;
    // entries가 모두 비면 쓰는 항목이다. 표면 없이 tile만 있다. 없으면 NavNoLayer다.
    usize stored = NavNoLayer;
};

// 지은 결과다.
struct NavLayerTile {
    NavTileData tile;
    // tile을 낸 항목이다. 모두 비었으면 NavNoLayer다.
    usize layer = NavNoLayer;
    // layers.stored의 tile을 쓴다(tile은 비어 있다).
    bool stored = false;
};

// 위 표면부터 지어 처음으로 비지 않은 tile을 낸다. Source는 NavMesh나 NavTileBuildContext다.
// 실패하면 failed에 그 표면의 항목 번호를 넣는다. 오류: BuildTileFromSurface의 것.
template <class Source>
Result<NavLayerTile> BuildTopLayer(const Source& source, NavTileCoord coord,
                                   const NavTileLayers& layers, const NavGeometry& inputs,
                                   usize& failed) noexcept {
    NavLayerTile result;
    failed = NavNoLayer;
    for (const NavTileLayers::Entry& entry : layers.entries) {
        Result<NavTileData> built =
            NavMeshBuilder::BuildTileFromSurface(source, coord, *entry.surface, inputs);
        if (!built) {
            failed = entry.layer;
            return Result<NavLayerTile>::Failure(built.Error());
        }

        result.tile = Move(built.Value());
        if (!result.tile.IsEmpty()) {
            result.layer = entry.layer;
            return Result<NavLayerTile>::Success(Move(result));
        }
    }

    result.layer = layers.stored;
    result.stored = layers.stored != NavNoLayer;
    return Result<NavLayerTile>::Success(Move(result));
}

} // namespace rocks::navigation
