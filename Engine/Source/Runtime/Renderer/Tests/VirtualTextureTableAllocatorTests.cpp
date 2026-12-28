#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/LcgFractionStream.h>
#include <Renderer/VirtualTextureTableAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 페이지 테이블을 나누는 할당기 시험이다(Docs/Design/VirtualTexture 11.3절).
using namespace rocks;
using namespace rocks::render;

namespace virtual_texture_table_allocator_tests_file {

using Block = VirtualTextureTableBlock;

bool Overlap(const Block& left, const Block& right) noexcept {
    const uint32 leftSide = 1u << left.sizeLog2;
    const uint32 rightSide = 1u << right.sizeLog2;
    return left.x < right.x + rightSide && right.x < left.x + leftSide &&
           left.y < right.y + rightSide && right.y < left.y + leftSide;
}

TEST(VirtualTextureTableAllocator_FirstBlocksSitSideBySide) {
    SystemAllocator allocator;
    VirtualTextureTableAllocator table(allocator);
    REQUIRE(table.Reset(10).IsOk());
    const Block expected[] = {{0, 0, 6}, {64, 0, 6}, {0, 64, 6}, {64, 64, 6}, {128, 0, 6}};
    for (const Block& block : expected) {
        auto allocated = table.Allocate(6);
        REQUIRE(allocated.IsOk());
        CHECK((allocated.Value() == block));
    }

    CHECK(table.UsedTexels() == 5u * 64 * 64);
    CHECK(table.Texels() == 1024u * 1024);
    // 큰 것은 남은 큰 자리에서 가장 앞이다.
    auto large = table.Allocate(8);
    REQUIRE(large.IsOk());
    const Block second{256, 0, 8};
    CHECK((large.Value() == second));
}

TEST(VirtualTextureTableAllocator_PrefersTheSmallestHole) {
    SystemAllocator allocator;
    VirtualTextureTableAllocator table(allocator);
    REQUIRE(table.Reset(4).IsOk());
    auto a = table.Allocate(2);
    auto b = table.Allocate(2);
    REQUIRE(a.IsOk() && b.IsOk());
    auto small = table.Allocate(1);
    REQUIRE(small.IsOk());
    table.Free(a.Value());
    // 앞에 큰 빈 자리가 생겨도 이미 나눈 자리를 먼저 쓴다.
    auto next = table.Allocate(1);
    REQUIRE(next.IsOk());
    CHECK(next.Value().y == small.Value().y && next.Value().x == small.Value().x + 2);
}

TEST(VirtualTextureTableAllocator_FullTableRefusesAndMergesBack) {
    SystemAllocator allocator;
    VirtualTextureTableAllocator table(allocator);
    REQUIRE(table.Reset(3).IsOk());
    CHECK(table.Allocate(4).Error() == ErrorCode::CapacityExceeded);
    Array<Block> blocks(allocator);
    for (uint32 index = 0; index < 64; ++index) {
        auto block = table.Allocate(0);
        REQUIRE(block.IsOk());
        REQUIRE(blocks.TryPushBack(block.Value()).IsOk());
    }

    CHECK(table.UsedTexels() == table.Texels());
    CHECK(table.Allocate(0).Error() == ErrorCode::CapacityExceeded);
    // 순서를 섞어 돌려줘도 하나로 합쳐진다.
    for (uint32 index = 0; index < 64; ++index) {
        table.Free(blocks[index * 29 % 64]);
    }

    CHECK(table.UsedTexels() == 0);
    auto whole = table.Allocate(3);
    REQUIRE(whole.IsOk());
    const Block expected{0, 0, 3};
    CHECK((whole.Value() == expected));
}

TEST(VirtualTextureTableAllocator_RandomBlocksNeverOverlapAndRepeat) {
    SystemAllocator allocator;
    VirtualTextureTableAllocator first(allocator);
    VirtualTextureTableAllocator second(allocator);
    REQUIRE(first.Reset(7).IsOk() && second.Reset(7).IsOk());
    LcgFractionStream random(5);
    const auto below = [&random](usize count) noexcept {
        return math::Min(static_cast<usize>(random.NextFraction() * static_cast<float>(count)),
                         count - 1);
    };
    Array<Block> blocks(allocator);
    uint64 used = 0;
    for (uint32 step = 0; step < 2000; ++step) {
        if (!blocks.IsEmpty() && below(100) < 45) {
            const usize index = below(blocks.Size());
            const Block block = blocks[index];
            first.Free(block);
            second.Free(block);
            used -= uint64{1} << (2 * block.sizeLog2);
            REQUIRE(blocks.TryRemoveAtSwap(index).IsOk());
            continue;
        }

        const uint32 size = static_cast<uint32>(below(6));
        auto left = first.Allocate(size);
        auto right = second.Allocate(size);
        REQUIRE(left.IsOk() == right.IsOk());
        if (!left) {
            CHECK(left.Error() == ErrorCode::CapacityExceeded);
            continue;
        }

        const Block block = left.Value();
        REQUIRE((block == right.Value()));
        REQUIRE(block.sizeLog2 == size);
        REQUIRE(block.x % (1u << size) == 0 && block.y % (1u << size) == 0);
        REQUIRE(block.x + (1u << size) <= 128 && block.y + (1u << size) <= 128);
        for (const Block& other : blocks) {
            REQUIRE(!Overlap(block, other));
        }

        used += uint64{1} << (2 * size);
        REQUIRE(blocks.TryPushBack(block).IsOk());
        REQUIRE(first.UsedTexels() == used);
    }

    for (const Block& block : blocks) {
        first.Free(block);
    }

    CHECK(first.Allocate(7).IsOk());
}

// 둘레가 비면 제 자리를 내놓고 그 자리로 커질 수 있다.
TEST(VirtualTextureTableAllocator_ExpandsWhereTheSiblingsAreFree) {
    SystemAllocator allocator;
    VirtualTextureTableAllocator table(allocator);
    REQUIRE(table.Reset(4).IsOk());
    // 8 × 8 넷 가운데 셋을 쓰고, 나머지 하나에 1 × 1 하나를 둔다.
    for (uint32 index = 0; index < 3; ++index) {
        REQUIRE(table.Allocate(3).IsOk());
    }

    auto small = table.Allocate(0);
    REQUIRE(small.IsOk());
    REQUIRE(table.Allocate(3).Error() == ErrorCode::CapacityExceeded);
    Block place;
    const Block corner{8, 8, 3};
    REQUIRE(table.CanExpand(small.Value(), 3, place));
    CHECK((place == corner));
    CHECK(!table.CanExpand(small.Value(), 4, place));
    CHECK(!table.CanExpand(small.Value(), 5, place));
    // 옆에 하나가 더 있으면 그보다 넓어지지 못한다.
    auto other = table.Allocate(1);
    REQUIRE(other.IsOk());
    CHECK(table.CanExpand(small.Value(), 1, place));
    CHECK(!table.CanExpand(small.Value(), 2, place));
    table.Free(other.Value());
    table.Free(small.Value());
    auto grown = table.Allocate(3);
    REQUIRE(grown.IsOk());
    CHECK((grown.Value() == corner));
}

TEST(VirtualTextureTableAllocator_FailedAllocationChangesNothing) {
    SystemAllocator allocator;
    for (usize attempt = 1; attempt < 32; ++attempt) {
        test::NFailAllocator failing(allocator);
        VirtualTextureTableAllocator table(failing);
        REQUIRE(table.Reset(6).IsOk());
        failing.FailOnAttempt(attempt);
        auto block = table.Allocate(0);
        failing.DisableFailure();
        if (block) {
            CHECK(attempt > 1);
            return;
        }

        CHECK(block.Error() == ErrorCode::OutOfMemory);
        CHECK(table.UsedTexels() == 0);
        auto whole = table.Allocate(6);
        REQUIRE(whole.IsOk());
        table.Free(whole.Value());
    }

    CHECK(false);
}

} // namespace virtual_texture_table_allocator_tests_file
