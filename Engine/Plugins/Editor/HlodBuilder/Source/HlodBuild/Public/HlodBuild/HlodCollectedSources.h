#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <HlodBuild/HlodCellSources.h>
#include <HlodBuild/HlodMissingSource.h>
#include <HlodBuild/HlodUnsupportedType.h>

namespace rocks {

// 레벨 하나에서 모은 소스와, 빠진 것의 보고다(CollectHlodSources).
struct HlodCollectedSources {
    explicit HlodCollectedSources(Allocator& allocator) noexcept
        : cells(allocator), missing(allocator), unsupported(allocator) {
    }

    // 셀 번호, 층 에셋 순이다. 소스가 없는 셀은 없다.
    Array<HlodCellSources> cells;
    Array<HlodMissingSource> missing;
    // 처음 만난 차례다.
    Array<HlodUnsupportedType> unsupported;
    // Movable이라 빠진 Component 수다.
    uint32 movable = 0;
    // 층이 없어 빠진 Component 수다.
    uint32 withoutLayer = 0;
};

} // namespace rocks
