#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/VirtualTexturePageMap.h>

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
                const rocks::uint32 shift = edit.page.level - mip;
                const rocks::uint32 left = edit.page.x << shift;
                const rocks::uint32 top = edit.page.y << shift;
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
                    rocks::render::VirtualTexturePage found;
                    const rocks::uint32 tile = pages.FindNearest({mip, x, y}, found);
                    const rocks::uint32 expected =
                        tile == rocks::render::VirtualTexturePageMap::NoTile
                            ? 0
                            : rocks::render::EncodeVirtualTextureEntry(
                                  tile % poolColumns, tile / poolColumns, found.level);
                    if (Cell(mip, x, y) != expected) {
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

} // namespace virtual_texture_test
