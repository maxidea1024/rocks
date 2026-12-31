#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Renderer/VirtualTextureTableAllocator.h>

namespace rocks::render {

namespace {

// 자리 하나를 나눈 수다.
constexpr uint32 ChildCount = 4;

// 12 bit의 bit 사이마다 빈 bit를 하나씩 넣는다.
constexpr uint32 SpreadBits(uint32 value) noexcept {
    value = (value | (value << 8)) & 0x00FF00FFu;
    value = (value | (value << 4)) & 0x0F0F0F0Fu;
    value = (value | (value << 2)) & 0x33333333u;
    return (value | (value << 1)) & 0x55555555u;
}

constexpr uint32 GatherBits(uint32 value) noexcept {
    value &= 0x55555555u;
    value = (value | (value >> 1)) & 0x33333333u;
    value = (value | (value >> 2)) & 0x0F0F0F0Fu;
    value = (value | (value >> 4)) & 0x00FF00FFu;
    return (value | (value >> 8)) & 0x0000FFFFu;
}

uint32 IndexOf(const VirtualTextureTableBlock& block) noexcept {
    return SpreadBits(block.x >> block.sizeLog2) | (SpreadBits(block.y >> block.sizeLog2) << 1);
}

VirtualTextureTableBlock BlockAt(uint32 index, uint32 sizeLog2) noexcept {
    return VirtualTextureTableBlock{GatherBits(index) << sizeLog2,
                                    GatherBits(index >> 1) << sizeLog2, sizeLog2};
}

} // namespace

VirtualTextureTableAllocator::VirtualTextureTableAllocator(Allocator& allocator) noexcept
    : levels_(allocator), allocator_(&allocator) {
}

Result<void> VirtualTextureTableAllocator::Reset(uint32 sideLog2) noexcept {
    ROCKS_ASSERT(sideLog2 <= MaxSideLog2);
    levels_.Clear();
    used_ = 0;
    sideLog2_ = sideLog2;
    if (auto reserved = levels_.TryReserve(usize{sideLog2} + 1); !reserved) {
        return reserved;
    }

    for (uint32 level = 0; level <= sideLog2; ++level) {
        (void)levels_.TryPushBack(Level(*allocator_));
    }

    Level& whole = levels_[sideLog2];
    if (auto pushed = whole.free.TryPushBack(0u); !pushed) {
        levels_.Clear();
        return pushed;
    }

    whole.nodes = 1;
    return Result<void>::Success();
}

Result<VirtualTextureTableBlock> VirtualTextureTableAllocator::Allocate(uint32 sizeLog2) noexcept {
    using Out = Result<VirtualTextureTableBlock>;
    usize source = sizeLog2;
    while (source < levels_.Size() && levels_[source].free.IsEmpty()) {
        ++source;
    }

    if (source >= levels_.Size()) {
        return Out::Failure(ErrorCode::CapacityExceeded);
    }

    // 나누기 전에 새로 생길 자리의 몫을 모두 잡는다.
    for (usize level = sizeLog2; level < source; ++level) {
        Level& entry = levels_[level];
        if (auto reserved = entry.free.TryEnsureCapacity(entry.nodes + ChildCount); !reserved) {
            return Out::Failure(reserved.Error());
        }
    }

    uint32 index = levels_[source].free[0];
    (void)levels_[source].free.TryRemoveAt(0);
    for (usize level = source; level > sizeLog2; --level) {
        Level& children = levels_[level - 1];
        index *= ChildCount;
        children.nodes += ChildCount;
        // 첫째를 더 나누거나 준다. 이 크기에는 빈 자리가 없었으므로 뒤에 붙이면 정렬이 맞는다.
        for (uint32 child = 1; child < ChildCount; ++child) {
            (void)children.free.TryPushBack(index + child);
        }
    }

    used_ += uint64{1} << (2 * sizeLog2);
    return Out::Success(BlockAt(index, sizeLog2));
}

void VirtualTextureTableAllocator::Free(const VirtualTextureTableBlock& block) noexcept {
    ROCKS_ASSERT(block.sizeLog2 < levels_.Size());
    used_ -= uint64{1} << (2 * block.sizeLog2);
    uint32 index = IndexOf(block);
    for (usize level = block.sizeLog2;; ++level) {
        Array<uint32>& free = levels_[level].free;
        const usize at = algo::LowerBound(free.View(), index);
        ROCKS_ASSERT(at == free.Size() || free[at] != index);
        const uint32 first = index - index % ChildCount;
        const usize firstAt = at - math::Min(at, usize{index % ChildCount});
        // 목록은 정렬되어 있고 index가 없으므로, 셋이 이 범위에 들면 모두 형제다.
        const bool merges = level + 1 < levels_.Size() && firstAt + ChildCount - 1 <= free.Size() &&
                            free[firstAt] >= first &&
                            free[firstAt + ChildCount - 2] < first + ChildCount;
        if (!merges) {
            (void)free.TryInsert(index, at);
            return;
        }

        (void)free.TryRemoveAt(firstAt, ChildCount - 1);
        levels_[level].nodes -= ChildCount;
        index /= ChildCount;
    }
}

bool VirtualTextureTableAllocator::CanExpand(const VirtualTextureTableBlock& block, uint32 sizeLog2,
                                             VirtualTextureTableBlock& expanded) const noexcept {
    ROCKS_ASSERT(sizeLog2 > block.sizeLog2);
    if (sizeLog2 >= levels_.Size()) {
        return false;
    }

    uint32 index = IndexOf(block);
    for (usize level = block.sizeLog2; level < sizeLog2; ++level) {
        const Span<const uint32> free = levels_[level].free.View();
        const uint32 first = index - index % ChildCount;
        const usize at = algo::LowerBound(free, first);
        // 형제 셋이 모두 비었으면 이어져 있다. 자기는 비어 있지 않다.
        if (at + ChildCount - 1 > free.Size() || free[at + ChildCount - 2] >= first + ChildCount) {
            return false;
        }

        index /= ChildCount;
    }

    expanded = BlockAt(index, sizeLog2);
    return true;
}

} // namespace rocks::render
