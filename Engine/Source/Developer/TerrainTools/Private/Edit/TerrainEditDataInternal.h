#pragma once

// 편집 데이터 접점 파일들이 함께 쓰는 내부 helper다(Docs/Design/Terrain 5.5절 TN1e 세부).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <TerrainTools/Edit/TerrainEditData.h>

namespace rocks {

// 음수 쪽으로 내리는 나눗셈이다(sectionBase는 음수일 수 있다).
inline int64 TerrainEditFloorDiv(int64 value, int64 divisor) noexcept {
    const int64 quotient = value / divisor;
    return (value % divisor != 0 && value < 0) ? quotient - 1 : quotient;
}

inline bool TerrainEditIsAllZero(Span<const uint8> plane) noexcept {
    for (const uint8 value : plane) {
        if (value != 0) {
            return false;
        }
    }

    return true;
}

// 걸친 칸 범위가 component 수보다 작으면 칸마다 찾고(칸 수 · log N), 아니면 모든 component를
// 본다(N). 어느 쪽이든 행 우선 sectionBase 순서(또는 그 반대)다.
template <typename Visit>
void TerrainEditData::ForEachTouched(const TerrainVertexRect& rect, TouchOrder order,
                                     Visit&& visit) const noexcept {
    const int64 size = componentSizeQuads_;
    // 칸 c의 정점 범위 [c · CSQ, c · CSQ + CSQ]가 [min, max]와 겹치는 c다.
    const int64 firstX = TerrainEditFloorDiv(static_cast<int64>(rect.min.x) - 1, size);
    const int64 lastX = TerrainEditFloorDiv(rect.max.x, size);
    const int64 firstY = TerrainEditFloorDiv(static_cast<int64>(rect.min.y) - 1, size);
    const int64 lastY = TerrainEditFloorDiv(rect.max.y, size);
    const uint64 columns = static_cast<uint64>(lastX - firstX + 1);
    const uint64 rows = static_cast<uint64>(lastY - firstY + 1);
    const Span<const int32> rowMajor = grid_.RowMajorOrder();
    const uint64 componentCount = rowMajor.Size();
    const bool reverse = order == TouchOrder::ReverseRowMajor;
    auto consider = [&](int32 componentIndex) noexcept {
        LocalRect local;
        if (Overlap(componentIndex, rect, local)) {
            visit(componentIndex, local);
        }
    };

    if (columns <= componentCount && rows <= componentCount / columns) {
        const uint64 cells = columns * rows;
        for (uint64 step = 0; step < cells; ++step) {
            const uint64 cell = reverse ? cells - 1 - step : step;
            const int32 componentIndex = grid_.Find(firstX + static_cast<int64>(cell % columns),
                                                    firstY + static_cast<int64>(cell / columns));
            if (componentIndex >= 0) {
                consider(componentIndex);
            }
        }

        return;
    }

    for (usize step = 0; step < rowMajor.Size(); ++step) {
        consider(rowMajor[reverse ? rowMajor.Size() - 1 - step : step]);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
