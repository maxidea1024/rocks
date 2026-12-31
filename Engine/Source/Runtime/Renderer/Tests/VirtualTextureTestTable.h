#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/VirtualTextureCells.h>
#include <Renderer/VirtualTexturePageMap.h>

// page를 덮는 가장 가까운 이은 페이지의 항목 값이다. 없으면 0이다.
inline rocks::uint32 NearestEntry(const rocks::render::VirtualTexturePageMap& pages,
                                  const rocks::render::VirtualTexturePage& page,
                                  rocks::uint32 poolColumns) noexcept {
    rocks::render::VirtualTexturePage found;
    const rocks::uint32 tile = pages.FindNearest(page, found);
    return tile == rocks::render::VirtualTexturePageMap::NoTile
               ? 0
               : rocks::render::EncodeVirtualTextureEntry(tile % poolColumns, tile / poolColumns,
                                                          found.level);
}

// 페이지 테이블 텍스처를 CPU에서 흉내 낸다. Apply는 GPU가 고치기 목록을 그리는 방법과 같고,
// Matches는 맵에서 처음부터 만든 값과 비교한다.
namespace virtual_texture_test {

class PageTable {
public:
    PageTable(rocks::Allocator& allocator, rocks::uint32 columns, rocks::uint32 rows,
              rocks::uint32 maxLevel) noexcept
        : cells_(allocator), columns_(columns), rows_(rows), maxLevel_(maxLevel) {
        rocks::usize total = 0;
        for (rocks::uint32 mip = 0; mip <= maxLevel; ++mip) {
            total += rocks::usize{Width(mip)} * Height(mip);
        }

        // 지우지 않은 채 읽으면 드러나도록 쓰레기 값으로 채운다.
        ready_ = cells_.TryResize(total).IsOk();
        for (rocks::uint32& cell : cells_) {
            cell = 0xDEADBEEF;
        }
    }

    bool IsReady() const noexcept {
        return ready_;
    }

    rocks::uint32 Width(rocks::uint32 mip) const noexcept {
        return rocks::math::Max(columns_ >> mip, 1u);
    }

    rocks::uint32 Height(rocks::uint32 mip) const noexcept {
        return rocks::math::Max(rows_ >> mip, 1u);
    }

    rocks::uint32& Cell(rocks::uint32 mip, rocks::uint32 x, rocks::uint32 y) noexcept {
        rocks::usize offset = 0;
        for (rocks::uint32 finer = 0; finer < mip; ++finer) {
            offset += rocks::usize{Width(finer)} * Height(finer);
        }

        return cells_[offset + rocks::usize{y} * Width(mip) + x];
    }

    void Apply(const rocks::render::VirtualTexturePageTableEdits& edits) noexcept {
        if (edits.clear) {
            for (rocks::uint32& cell : cells_) {
                cell = 0;
            }
        }

        for (rocks::uint32 mip = 0; mip <= maxLevel_; ++mip) {
            const rocks::uint32 count = edits.CountForMip(mip);
            for (rocks::uint32 index = 0; index < count; ++index) {
                const rocks::render::VirtualTexturePageTableEdit& edit = edits.edits[index];
                const rocks::uint32 shift = edit.place.mip - mip;
                const rocks::uint32 left = edit.place.x << shift;
                const rocks::uint32 top = edit.place.y << shift;
                const rocks::uint32 right = rocks::math::Min(left + (1u << shift), Width(mip));
                const rocks::uint32 bottom = rocks::math::Min(top + (1u << shift), Height(mip));
                for (rocks::uint32 y = top; y < bottom; ++y) {
                    for (rocks::uint32 x = left; x < right; ++x) {
                        Cell(mip, x, y) = edit.entry;
                    }
                }
            }
        }
    }

    // 모든 칸이 그 자리에서 가장 가까운 이은 페이지를 가리키는지다.
    bool Matches(const rocks::render::VirtualTexturePageMap& pages,
                 rocks::uint32 poolColumns) noexcept {
        for (rocks::uint32 mip = 0; mip <= maxLevel_; ++mip) {
            for (rocks::uint32 y = 0; y < Height(mip); ++y) {
                for (rocks::uint32 x = 0; x < Width(mip); ++x) {
                    if (Cell(mip, x, y) != NearestEntry(pages, {mip, x, y}, poolColumns)) {
                        return false;
                    }
                }
            }
        }

        return true;
    }

private:
    rocks::Array<rocks::uint32> cells_;
    rocks::uint32 columns_ = 1;
    rocks::uint32 rows_ = 1;
    rocks::uint32 maxLevel_ = 0;
    bool ready_ = false;
};

// 칸으로 나눈 테이블을 셰이더가 읽는 차례로 읽는다. 거친 쪽의 모든 페이지와 칸의 간접 값, 자리가
// 있는 칸의 모든 페이지가 가장 가까운 이은 페이지를 가리키는지다. columns와 rows는 level 0의 페이지
// 수다.
inline bool CellTableMatches(PageTable& table, const rocks::render::VirtualTexturePageMap& pages,
                             const rocks::render::VirtualTextureCells& cells, rocks::uint32 columns,
                             rocks::uint32 rows, rocks::uint32 poolColumns) noexcept {
    using rocks::uint32;
    const rocks::render::VirtualTextureTableLayout& layout = cells.Layout();
    const auto count = [](uint32 total, uint32 level) noexcept {
        return rocks::math::Max(total >> level, 1u);
    };
    for (uint32 level = layout.cellLevels; level <= pages.MaxLevel(); ++level) {
        for (uint32 y = 0; y < count(rows, level); ++y) {
            for (uint32 x = 0; x < count(columns, level); ++x) {
                if (table.Cell(level - layout.cellLevels, x, y) !=
                    NearestEntry(pages, {level, x, y}, poolColumns)) {
                    return false;
                }
            }
        }
    }

    for (uint32 cell = 0; cell < layout.cellColumns * layout.cellRows; ++cell) {
        const uint32 cellX = cell % layout.cellColumns;
        const uint32 cellY = cell / layout.cellColumns;
        const uint32 value = table.Cell(0, (1u << layout.gridLog2) + cellX, cellY);
        if (value != cells.IndirectionOf(cell)) {
            return false;
        }

        if (value == 0) {
            continue;
        }

        const uint32 blockX = value & rocks::render::VirtualTextureCellCoordinateMask;
        const uint32 blockY = (value >> rocks::render::VirtualTextureCellCoordinateBits) &
                              rocks::render::VirtualTextureCellCoordinateMask;
        const uint32 size = (value >> rocks::render::VirtualTextureCellSizeShift) &
                            rocks::render::VirtualTextureCellSizeMask;
        for (uint32 mip = 0; mip <= size; ++mip) {
            const uint32 depth = size - mip;
            const uint32 level = layout.cellLevels - depth;
            for (uint32 index = 0; index < 1u << (2 * depth); ++index) {
                const uint32 x = index & ((1u << depth) - 1);
                const uint32 y = index >> depth;
                const rocks::render::VirtualTexturePage page{level, (cellX << depth) + x,
                                                             (cellY << depth) + y};
                // 짧은 축에서는 칸의 한쪽에만 페이지가 있다.
                if (page.x < count(columns, level) && page.y < count(rows, level) &&
                    table.Cell(mip, (blockX >> mip) + x, (blockY >> mip) + y) !=
                        NearestEntry(pages, page, poolColumns)) {
                    return false;
                }
            }
        }
    }

    return true;
}

} // namespace virtual_texture_test
