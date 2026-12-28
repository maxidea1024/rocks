#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/LcgFractionStream.h>
#include <Renderer/VirtualTexturePage.h>
#include <Renderer/VirtualTexturePageMap.h>
#include <TestSupport/Test.h>

#include "VirtualTextureTestTable.h"

// 가상 텍스처의 값 배치와 페이지 맵 시험이다(Docs/Design/VirtualTexture 10.2절).
using namespace rocks;
using namespace rocks::render;
using virtual_texture_test::PageTable;

namespace virtual_texture_page_map_tests_file {

constexpr uint32 PoolColumns = 8;

uint32 RandomBelow(LcgFractionStream& random, uint32 count) noexcept {
    return math::Min(static_cast<uint32>(random.NextFraction() * static_cast<float>(count)),
                     count - 1);
}

TEST(VirtualTextureRequestRoundTrips) {
    const uint32 last = VirtualTextureMaxTableSide - 1;
    const VirtualTextureRequest requests[] = {
        {0, {0, 0, 0}},
        {0, {0, last, last}},
        {VirtualTextureSpaceCount - 1, {0, last, 0}},
        {VirtualTextureSpaceCount - 1, {VirtualTextureMaxTableMip, 0, 0}},
        {7, {5, 100, 27}},
        {7, {0, 100, 27}, 1},
        {7, {0, 100, 27}, VirtualTextureRequestLevelBias},
    };
    for (const VirtualTextureRequest& request : requests) {
        const uint32 value = EncodeVirtualTextureRequest(request);
        CHECK(value != VirtualTextureRequestNone);
        CHECK((DecodeVirtualTextureRequest(value) == request));
    }
}

TEST(VirtualTextureRequestBelowMipZeroCountsMissingLevels) {
    // 셰이더는 있는 것보다 자세한 level을 mip 0보다 작은 값으로 적는다.
    for (uint32 stored = 0; stored < VirtualTextureRequestLevelBias; ++stored) {
        const uint32 value = 3u | (4u << VirtualTextureRequestCoordinateBits) |
                             (stored << VirtualTextureRequestLevelShift) |
                             (2u << VirtualTextureRequestSpaceShift);
        const VirtualTextureRequest expected{2, {0, 3, 4}, VirtualTextureRequestLevelBias - stored};
        CHECK((DecodeVirtualTextureRequest(value) == expected));
    }
}

TEST(VirtualTexturePageKeyRoundTripsAndOrdersByLevel) {
    const uint32 last = VirtualTextureMaxPagesPerAxis - 1;
    const VirtualTexturePage finest{0, last, last};
    const VirtualTexturePage coarser{1, 0, 0};
    const VirtualTexturePage coarsest{VirtualTextureMaxLevel, 0, 0};
    CHECK((VirtualTexturePage::FromKey(finest.Key()) == finest));
    CHECK((VirtualTexturePage::FromKey(coarser.Key()) == coarser));
    CHECK((VirtualTexturePage::FromKey(coarsest.Key()) == coarsest));
    CHECK(finest.Key() < coarser.Key());
    CHECK(coarser.Key() < coarsest.Key());
    const VirtualTexturePage ancestor{3, last >> 3, last >> 3};
    CHECK((finest.AncestorAt(3) == ancestor));
    CHECK((finest.AncestorAt(0) == finest));
}

TEST(VirtualTexturePageMapFindsNearestAncestor) {
    SystemAllocator allocator;
    VirtualTexturePageMap pages(allocator, 3);
    VirtualTexturePage found{9, 9, 9};
    CHECK(pages.FindNearest({0, 5, 6}, found) == VirtualTexturePageMap::NoTile);
    // 찾지 못하면 found를 바꾸지 않는다.
    CHECK(found.level == 9);

    REQUIRE(pages.Map({3, 0, 0}, 1).IsOk());
    REQUIRE(pages.Map({1, 2, 3}, 2).IsOk());
    CHECK(pages.FindNearest({0, 5, 6}, found) == 2);
    const VirtualTexturePage level1{1, 2, 3};
    CHECK((found == level1));
    CHECK(pages.FindNearest({0, 0, 0}, found) == 1);
    CHECK(found.level == 3);
    CHECK(pages.Map({1, 2, 3}, 4).Error() == ErrorCode::InvalidArgument);
    CHECK(pages.Find({1, 2, 3}) == 2);
    CHECK(pages.Count() == 2);
}

TEST(VirtualTexturePageMapFirstEditsClearTheTable) {
    SystemAllocator allocator;
    VirtualTexturePageMap pages(allocator, 2);
    PageTable table(allocator, 4, 4, 2);
    VirtualTexturePageTableEdits edits(allocator);
    REQUIRE(table.IsReady());
    CHECK(pages.HasChanges());
    REQUIRE(pages.BuildEdits(PoolColumns, edits).IsOk());
    CHECK(edits.clear);
    table.Apply(edits);
    CHECK(table.Matches(pages, PoolColumns));
    pages.ClearChanges();
    CHECK(!pages.HasChanges());
    REQUIRE(pages.BuildEdits(PoolColumns, edits).IsOk());
    CHECK(!edits.clear);
    CHECK(edits.edits.IsEmpty());
}

TEST(VirtualTexturePageMapHandlesParentAndChildLeavingTogether) {
    SystemAllocator allocator;
    VirtualTexturePageMap pages(allocator, 3);
    PageTable table(allocator, 8, 8, 3);
    VirtualTexturePageTableEdits edits(allocator);
    REQUIRE(table.IsReady());
    REQUIRE(pages.Map({3, 0, 0}, 1).IsOk());
    REQUIRE(pages.Map({2, 1, 1}, 2).IsOk());
    REQUIRE(pages.Map({1, 2, 2}, 3).IsOk());
    REQUIRE(pages.Map({0, 4, 4}, 4).IsOk());
    REQUIRE(pages.BuildEdits(PoolColumns, edits).IsOk());
    table.Apply(edits);
    pages.ClearChanges();
    REQUIRE(table.Matches(pages, PoolColumns));

    // 자식을 먼저 풀면 그때의 조상은 곧 빠질 타일이다. 순서와 상관없이 마지막 상태가 남아야 한다.
    pages.Unmap({1, 2, 2});
    pages.Unmap({2, 1, 1});
    REQUIRE(pages.BuildEdits(PoolColumns, edits).IsOk());
    CHECK(!edits.clear);
    table.Apply(edits);
    CHECK(table.Matches(pages, PoolColumns));
    // 덮인 자리의 자식 {0, 4, 4}도 다시 그린다.
    CHECK(edits.edits.Size() == 3);
}

TEST(VirtualTexturePageMapEditsReachTheLargestPages) {
    SystemAllocator allocator;
    VirtualTexturePageMap pages(allocator, VirtualTextureMaxTableMip);
    VirtualTexturePageTableEdits edits(allocator);
    const uint32 last = VirtualTextureMaxTableSide - 1;
    REQUIRE(pages.Map({VirtualTextureMaxTableMip, 0, 0}, 1).IsOk());
    REQUIRE(pages.Map({0, last, last}, 9).IsOk());
    REQUIRE(pages.BuildEdits(PoolColumns, edits).IsOk());
    REQUIRE(edits.edits.Size() == 2);
    CHECK(edits.edits[0].place.mip == VirtualTextureMaxTableMip);
    CHECK(edits.edits[0].entry == EncodeVirtualTextureEntry(1, 0, VirtualTextureMaxTableMip));
    CHECK(edits.edits[1].place.x == last);
    CHECK(edits.edits[1].entry == EncodeVirtualTextureEntry(1, 1, 0));
    CHECK(edits.CountForMip(0) == 2);
    CHECK(edits.CountForMip(1) == 1);
    CHECK(edits.CountForMip(VirtualTextureMaxTableMip) == 1);
}

TEST(VirtualTexturePageMapEditsMatchARebuiltTable) {
    SystemAllocator allocator;
    // 정사각형, 한쪽으로 긴 것, 가장 거친 level에 페이지가 여럿인 것이다.
    const uint32 shapes[][3] = {{16, 16, 4}, {32, 4, 5}, {2, 16, 4}, {16, 8, 2}, {1, 1, 0}};
    LcgFractionStream random(71);
    VirtualTexturePageTableEdits edits(allocator);
    for (const auto& shape : shapes) {
        VirtualTexturePageMap pages(allocator, shape[2]);
        PageTable table(allocator, shape[0], shape[1], shape[2]);
        REQUIRE(table.IsReady());
        uint32 nextTile = 1;
        for (uint32 frame = 0; frame < 200; ++frame) {
            const uint32 changes = RandomBelow(random, 6);
            for (uint32 change = 0; change < changes; ++change) {
                const uint32 level = RandomBelow(random, shape[2] + 1);
                const VirtualTexturePage page{level, RandomBelow(random, table.Width(level)),
                                              RandomBelow(random, table.Height(level))};
                if (pages.Find(page) != VirtualTexturePageMap::NoTile) {
                    pages.Unmap(page);
                } else {
                    REQUIRE(pages.Map(page, nextTile).IsOk());
                    nextTile = nextTile % 63 + 1;
                }
            }

            REQUIRE(pages.BuildEdits(PoolColumns, edits).IsOk());
            // 일곱 번에 한 번은 그래프가 실패해서 목록이 GPU에 닿지 않는다.
            if (frame % 7 == 3) {
                pages.RequestRebuild();
                continue;
            }

            table.Apply(edits);
            pages.ClearChanges();
            REQUIRE(table.Matches(pages, PoolColumns));
        }
    }
}

TEST(VirtualTexturePageMapClearForgetsEveryPage) {
    SystemAllocator allocator;
    VirtualTexturePageMap pages(allocator, 2);
    VirtualTexturePageTableEdits edits(allocator);
    REQUIRE(pages.Map({2, 0, 0}, 5).IsOk());
    REQUIRE(pages.Map({1, 1, 0}, 6).IsOk());
    REQUIRE(pages.BuildEdits(PoolColumns, edits).IsOk());
    pages.Clear();
    // 앞에서 만든 목록이 끝나도 지운 것이 남는다.
    pages.ClearChanges();
    CHECK(pages.HasChanges());
    CHECK(pages.Count() == 0);
    CHECK(pages.Find({1, 1, 0}) == VirtualTexturePageMap::NoTile);
    REQUIRE(pages.BuildEdits(PoolColumns, edits).IsOk());
    CHECK(edits.clear);
    CHECK(edits.edits.IsEmpty());
    // 같은 페이지를 다시 잇는다.
    CHECK(pages.Map({1, 1, 0}, 3).IsOk());
}

} // namespace virtual_texture_page_map_tests_file
