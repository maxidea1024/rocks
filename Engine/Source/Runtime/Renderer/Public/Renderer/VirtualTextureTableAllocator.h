#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::render {

// 페이지 테이블 안의 정사각형 자리다. 한 변이 1 << sizeLog2이고 x와 y는 그 배수다.
struct VirtualTextureTableBlock {
    uint32 x = 0;
    uint32 y = 0;
    uint32 sizeLog2 = 0;

    bool operator==(const VirtualTextureTableBlock&) const noexcept = default;
};

// 한 변이 2의 거듭제곱인 페이지 테이블을 정사각형 자리로 나눈다(buddy 방식 —
// Docs/Design/VirtualTexture 11.3절). 자리를 줄 수 있는 가장 작은 빈 자리를 넷으로 나눠 가고,
// 크기가 같으면 번호(x가 낮은 bit인 Morton 순서)가 작은 것을 고른다. 그래서 같은 순서로 부르면 늘
// 같은 자리를 낸다. 돌려받은 자리의 형제 셋이 비었으면 다시 합친다.
//
// 사용 예:
//   VirtualTextureTableAllocator table(allocator);
//   (void)table.Reset(10);                    // 1024 × 1024
//   auto block = table.Allocate(8);           // 256 × 256
//   if (block) {
//       table.Free(block.Value());
//   }
class ROCKS_RENDERER_API VirtualTextureTableAllocator {
public:
    static constexpr uint32 MaxSideLog2 = 12;

    explicit VirtualTextureTableAllocator(Allocator& allocator) noexcept;

    // 모두 비우고 한 변을 1 << sideLog2로 정한다. sideLog2는 MaxSideLog2까지다. 오류: 할당 실패(빈
    // 자리가 없는 상태가 된다).
    Result<void> Reset(uint32 sideLog2) noexcept;

    // 한 변이 1 << sizeLog2인 자리를 준다. 오류: 자리가 없으면 CapacityExceeded, 할당 실패.
    // 실패하면 바뀌지 않는다.
    Result<VirtualTextureTableBlock> Allocate(uint32 sizeLog2) noexcept;

    // Allocate가 준 자리를 돌려받는다. 메모리를 잡지 않으므로 실패하지 않는다.
    void Free(const VirtualTextureTableBlock& block) noexcept;

    // Allocate가 준 block을 돌려주면 그 둘레가 한 변이 1 << sizeLog2인 빈 자리가 되는지다. 그러면
    // expanded가 그 자리다. sizeLog2는 block보다 커야 한다. 그 크기의 빈 자리가 없을 때 block을
    // 돌려주고 바로 Allocate(sizeLog2)를 부르면 expanded를 주고 실패하지 않는다.
    bool CanExpand(const VirtualTextureTableBlock& block, uint32 sizeLog2,
                   VirtualTextureTableBlock& expanded) const noexcept;

    uint32 SideLog2() const noexcept {
        return sideLog2_;
    }

    // 준 자리의 texel 수다.
    uint64 UsedTexels() const noexcept {
        return used_;
    }

    uint64 Texels() const noexcept {
        return uint64{1} << (2 * sideLog2_);
    }

private:
    // 크기마다의 빈 자리다.
    struct Level {
        explicit Level(Allocator& allocator) noexcept : free(allocator) {
        }

        // 빈 자리의 번호이고 작은 것부터다. 용량은 늘 nodes 이상이다. 그래서 Free가 실패하지
        // 않는다.
        Array<uint32> free;
        // 나눠서 생긴 이 크기의 자리 수다(빈 것, 준 것, 더 나눈 것).
        usize nodes = 0;
    };

    Array<Level> levels_;
    Allocator* allocator_;
    uint64 used_ = 0;
    uint32 sideLog2_ = 0;
};

} // namespace rocks::render
