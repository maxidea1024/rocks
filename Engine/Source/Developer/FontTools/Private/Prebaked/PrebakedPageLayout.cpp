#include "PrebakedGlyphCells.h"
#include "PrebakedPageLayout.h"

#include <Core/Math/MathUtility.h>

namespace rocks::prebaked_font {

Result<void> LayOutPages(Span<const CellSize> cells, const PageLimits& limits, PageLayout& out,
                         usize& tooLarge) noexcept {
    out.places.Clear();
    out.pages.Clear();
    if (auto sized = out.places.TryResize(cells.Size()); !sized) {
        return sized;
    }

    // 지금 줄에서 다음 칸이 놓일 자리와 줄의 높이다. 새 페이지와 새 줄은 0에서 다시 시작하지 않고
    // 그 줄에 놓인 칸으로만 정해진다.
    int32 x = limits.paddingX;
    int32 y = limits.paddingY;
    int32 rowHeight = 0;
    int64 pixels = 0;
    for (usize index = 0; index < cells.Size(); ++index) {
        const CellSize& cell = cells[index];
        if (cell.width == 0 || cell.height == 0) {
            continue;
        }

        if (cell.width > limits.width - 2 * limits.paddingX ||
            cell.height > limits.maxHeight - 2 * limits.paddingY) {
            tooLarge = index;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (x + cell.width + limits.paddingX > limits.width) {
            x = limits.paddingX;
            y += rowHeight + limits.paddingY;
            rowHeight = 0;
        }

        if (out.pages.IsEmpty() || y + cell.height + limits.paddingY > limits.maxHeight) {
            if (out.pages.Size() == MaxPages) {
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }

            if (auto added = out.pages.TryPushBack({limits.width, 0}); !added) {
                return added;
            }

            x = limits.paddingX;
            y = limits.paddingY;
            rowHeight = 0;
        }

        out.places[index] = {static_cast<int32>(out.pages.Size() - 1), x, y};
        x += cell.width + limits.paddingX;
        rowHeight = math::Max(rowHeight, cell.height);

        CellSize& page = out.pages.Last();
        const int32 used = (y + rowHeight + limits.paddingY + 3) & ~3;
        const int32 grown = math::Max(page.height, used);
        pixels += int64{grown - page.height} * page.width;
        page.height = grown;
        if (pixels > MaxPagePixels) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::prebaked_font
