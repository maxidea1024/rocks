#pragma once

#include "MountainSample.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>

namespace sandbox::mountain {

// 화면 하나를 격자로 나눠 본 지형이다(행 우선, 첫 행이 위).
struct MountainViewSamples {
    // 칸의 크기(픽셀)다. 칸의 가운데 픽셀을 본다.
    static constexpr rocks::int32 CellPixels = 3;

    explicit MountainViewSamples(rocks::Allocator& allocator) noexcept : cells(allocator) {
    }

    rocks::Array<MountainSample> cells;
    rocks::int32 columns = 0;
    rocks::int32 rows = 0;

    const MountainSample& At(rocks::int32 column, rocks::int32 row) const noexcept {
        return cells[static_cast<rocks::usize>(row) * static_cast<rocks::usize>(columns) +
                     static_cast<rocks::usize>(column)];
    }
};

} // namespace sandbox::mountain
