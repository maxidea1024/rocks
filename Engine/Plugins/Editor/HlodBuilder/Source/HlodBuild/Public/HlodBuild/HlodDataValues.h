#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <LevelAssets/HlodActorRecord.h>
#include <LevelAssets/HlodCellRecord.h>
#include <LevelAssets/HlodGridRecord.h>
#include <Object/AssetId.h>

namespace rocks {

// 확정할 굽기 결과다. 칸의 뜻과 표의 규칙은 LevelHlodData의 같은 이름과 같다. 모두 비었으면 굽지
// 않은 것이다.
struct HlodDataValues {
    explicit HlodDataValues(Allocator& allocator) noexcept
        : grids(allocator), cells(allocator), actors(allocator) {
    }

    Guid publishId;
    AssetId hlodLevel;
    Array<HlodGridRecord> grids;
    Array<HlodCellRecord> cells;
    Array<HlodActorRecord> actors;
};

} // namespace rocks
