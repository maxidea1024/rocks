#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/LcgFractionStream.h>
#include <Renderer/VirtualTextureCells.h>
#include <Renderer/VirtualTexturePageMap.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "VirtualTextureTestTable.h"

// 페이지 테이블을 칸으로 나누는 가상 텍스처의 시험이다(Docs/Design/VirtualTexture 11장).
using namespace rocks;
using namespace rocks::render;
using virtual_texture_test::CellTableMatches;
using virtual_texture_test::PageTable;

namespace virtual_texture_cells_tests_file {

constexpr uint32 PoolColumns = 8;
constexpr uint32 Threshold = 15;
// 한 축이 2^14 페이지다: 테이블 1024, 칸 64 × 64개, 칸마다 level 8개.
constexpr uint32 Pages = 1u << 14;

// 자리에서 셰이더가 적는 요청이다.
VirtualTextureRequest RequestAt(const VirtualTextureTablePlace& place, uint32 finer = 0) noexcept {
    return VirtualTextureRequest{0, {place.mip, place.x, place.y}, finer};
}

struct Fixture {
    explicit Fixture(uint32 columns = Pages, uint32 rows = Pages, uint32 maxCells = 1024) noexcept
        : cells(allocator) {
        CHECK(cells.Reset(columns, rows, maxCells).IsOk());
    }

    VirtualTextureCellChange Grow(uint32 cell, uint32 size) noexcept {
        auto changed = cells.Grow(cell, size, Threshold, frame);
        CHECK(changed.IsOk());
        return changed ? changed.Value() : VirtualTextureCellChange::Refused;
    }

    VirtualTextureCellRequest Request(const VirtualTextureTablePlace& place, uint32 finer,
                                      uint64 boardFrame, uint64 count = 1) noexcept {
        auto request = cells.AddRequest(RequestAt(place, finer), count, boardFrame, 0);
        CHECK(request.IsOk());
        return request ? request.Value() : VirtualTextureCellRequest{};
    }

    uint32 Apply(uint32 budget = 64) noexcept {
        auto used = cells.ApplyRequests(budget, Threshold, frame);
        CHECK(used.IsOk());
        return used ? used.Value() : 0;
    }

    uint32 SizeOf(uint32 cell) const noexcept {
        const VirtualTextureCells::Cell* found = cells.Find(cell);
        return found != nullptr ? found->block.sizeLog2 : 0;
    }

    SystemAllocator allocator;
    VirtualTextureCells cells;
    uint64 frame = 100;
};
// 테이블 텍스처의 크기다. 칸으로 나누면 전체의 크기가 아니라 긴 축이 정한 정사각형이다.
TEST(VirtualTextureTableExtent_PlainAndAdaptive) {
    const VirtualTextureTableExtent plain = MakeVirtualTextureTableExtent(64, 16, 6, true);
    CHECK(plain.width == 64 && plain.height == 16 && plain.mips == 7);
    // 64×16, 32×8, 16×4, 8×2, 4×1, 2×1, 1×1이다.
    CHECK(plain.ByteCount() == (1024 + 256 + 64 + 16 + 4 + 2 + 1) * 4);
    const VirtualTextureTableExtent off =
        MakeVirtualTextureTableExtent(1u << 14, 1u << 14, 14, false);
    CHECK(off.width == 1u << 14 && off.height == 1u << 14 && off.mips == 15);

    const VirtualTextureTableExtent small =
        MakeVirtualTextureTableExtent(1u << 14, 1u << 9, 14, true);
    CHECK(small.width == 1024 && small.height == 1024 && small.mips == 9);
    const VirtualTextureTableExtent middle =
        MakeVirtualTextureTableExtent(1u << 15, 1u << 17, 17, true);
    CHECK(middle.width == 2048 && middle.height == 2048 && middle.mips == 10);
    const VirtualTextureTableExtent large =
        MakeVirtualTextureTableExtent(1u << 20, 1u << 20, 20, true);
    CHECK(large.width == 4096 && large.height == 4096 && large.mips == 11);
}

TEST(VirtualTextureCells_LayoutFollowsTheLongAxis) {
    struct Expected {
        uint32 pagesLog2;
        uint32 sideLog2;
        uint32 gridLog2;
        uint32 cellLevels;
    };
    const Expected rows[] = {{11, 10, 3, 8}, {12, 10, 4, 8},  {14, 10, 6, 8},  {15, 11, 6, 9},
                             {17, 11, 8, 9}, {18, 12, 8, 10}, {20, 12, 10, 10}};
    for (const Expected& row : rows) {
        const VirtualTextureTableLayout layout =
            MakeVirtualTextureTableLayout(1u << row.pagesLog2, 1u << row.pagesLog2);
        CHECK(layout.sideLog2 == row.sideLog2);
        CHECK(layout.gridLog2 == row.gridLog2);
        CHECK(layout.cellLevels == row.cellLevels);
        CHECK(layout.cellColumns == 1u << row.gridLog2 && layout.cellRows == 1u << row.gridLog2);
    }

    CHECK(!UsesVirtualTextureCells(1u << 10, 1u << 10));
    CHECK(UsesVirtualTextureCells(1u << 11, 1));
    // 짧은 축이 칸보다 짧으면 칸 하나의 한쪽만 쓴다.
    const VirtualTextureTableLayout wide = MakeVirtualTextureTableLayout(1u << 14, 1u << 7);
    CHECK(wide.cellColumns == 64 && wide.cellRows == 1);
    CHECK(wide.MaxMip(8) == 8 && wide.MaxMip(14) == 8);
    CHECK(MakeVirtualTextureTableLayout(1u << 20, 1u << 20).MaxMip(20) == 10);
}

TEST(VirtualTextureCells_PlacesRoundTripThroughRequests) {
    Fixture test;
    const uint32 cell = test.cells.CellOf({8, 5, 9});
    CHECK(cell == 9 * 64 + 5);
    CHECK(test.Grow(cell, 3) == VirtualTextureCellChange::Grown);
    CHECK(test.Grow(cell, 2) == VirtualTextureCellChange::None);
    // 칸 안의 페이지마다 자리로 갔다가 돌아온다.
    for (uint32 level = 5; level < 8; ++level) {
        const uint32 depth = 8 - level;
        for (uint32 index = 0; index < 1u << (2 * depth); ++index) {
            const VirtualTexturePage page{level, (5u << depth) + index % (1u << depth),
                                          (9u << depth) + (index >> depth)};
            VirtualTextureTablePlace place;
            REQUIRE(test.cells.FindPlace(page, place));
            const VirtualTextureCellRequest back = test.Request(place, 0, test.frame);
            REQUIRE(back.isValid && !back.isWaiting);
            REQUIRE((back.page == page));
        }
    }

    // 칸보다 자세한 페이지와 칸이 없는 곳에는 자리가 없다.
    VirtualTextureTablePlace place;
    CHECK(!test.cells.FindPlace({4, 5u << 4, 9u << 4}, place));
    CHECK(!test.cells.FindPlace({7, 0, 0}, place));
    // 거친 쪽은 테이블의 왼쪽 위다.
    REQUIRE(test.cells.FindPlace({10, 3, 2}, place));
    const VirtualTextureTablePlace coarse{2, 3, 2};
    CHECK((place == coarse));
    const VirtualTextureCellRequest back = test.Request(place, 0, 1);
    const VirtualTexturePage page{10, 3, 2};
    CHECK(back.isValid && !back.isWaiting && back.page == page);
}

TEST(VirtualTextureCells_IndirectionNamesTheBlock) {
    Fixture test;
    const uint32 cell = test.cells.CellOf({8, 63, 63});
    CHECK(test.cells.IndirectionOf(cell) == 0);
    const VirtualTextureTablePlace expected{0, 127, 63};
    CHECK((test.cells.IndirectionPlaceOf(cell) == expected));
    CHECK(test.Grow(cell, 4) == VirtualTextureCellChange::Grown);
    const VirtualTextureTableBlock& block = test.cells.Find(cell)->block;
    CHECK(test.cells.IndirectionOf(cell) == EncodeVirtualTextureCell(block.x, block.y, 4));
}

TEST(VirtualTextureCells_FinerRequestsGrowBusyCellsFirst) {
    Fixture test;
    // 칸이 없는 곳은 거친 쪽의 mip 0에서 모자란 만큼을 적는다.
    const VirtualTextureCellRequest coarse = test.Request({0, 1, 0}, 2, 100, 5);
    const VirtualTexturePage root{8, 1, 0};
    CHECK(coarse.isValid && coarse.isWaiting && coarse.page == root);
    (void)test.Request({0, 2, 0}, 3, 100, 9);
    (void)test.Request({0, 3, 0}, 1, 100, 5);
    CHECK(test.Apply(2) == 2);
    CHECK(test.SizeOf(2) == 3 && test.SizeOf(1) == 2 && test.SizeOf(3) == 0);
    // 고르지 못한 것은 남지 않는다.
    CHECK(test.Apply(2) == 0);

    // 칸의 mip 0에서 모자란 것은 지금 크기에 더한다. 여러 판에서는 가장 큰 것을 쓴다.
    ++test.frame;
    VirtualTextureTablePlace place;
    REQUIRE(test.cells.FindPlace({6, 4, 0}, place));
    REQUIRE(place.mip == 0);
    const VirtualTextureCellRequest finer = test.Request(place, 1, 101);
    const VirtualTexturePage finest{6, 4, 0};
    CHECK(finer.isValid && finer.isWaiting && finer.page == finest);
    (void)test.Request(place, 3, 101);
    CHECK(test.Apply() == 1);
    CHECK(test.SizeOf(1) == 5);
}

TEST(VirtualTextureCells_OldBoardsNeitherGrowNorResolve) {
    Fixture test;
    (void)test.Request({0, 1, 0}, 3, 99);
    CHECK(test.Apply() == 1);
    REQUIRE(test.SizeOf(1) == 3);
    // 자리가 생기기 전에 적은 거친 쪽의 판이 더 와도 키우지 않는다.
    for (uint64 board = 97; board <= 100; ++board) {
        const VirtualTextureCellRequest late = test.Request({0, 1, 0}, 3, board);
        CHECK(late.isValid && late.isWaiting);
    }

    CHECK(test.Apply() == 0);
    CHECK(test.SizeOf(1) == 3);

    // 칸을 옮긴 뒤에는 옛 자리의 판을 버린다. 그 자리를 다른 칸이 이어받아도 그렇다.
    VirtualTextureTablePlace old;
    REQUIRE(test.cells.FindPlace({5, 8, 0}, old));
    test.frame = 110;
    CHECK(test.Grow(1, 5) == VirtualTextureCellChange::Grown);
    CHECK(!test.Request(old, 0, 109).isValid);
    CHECK(test.Grow(2, 3) == VirtualTextureCellChange::Grown);
    VirtualTextureTablePlace reused;
    REQUIRE(test.cells.FindPlace({5, 16, 0}, reused));
    REQUIRE((reused == old));
    const VirtualTextureCellRequest stale = test.Request(old, 3, 109);
    CHECK(!stale.isValid && stale.isWaiting);
    const VirtualTextureCellRequest fresh = test.Request(old, 0, 110);
    const VirtualTexturePage page{5, 16, 0};
    CHECK(fresh.isValid && !fresh.isWaiting && fresh.page == page);
}

TEST(VirtualTextureCells_FullTableShrinksWhatIsNoLongerUsed) {
    Fixture test;
    // 가장 큰 칸 열다섯이면 1/16 하나만 남고, 거기에 거친 쪽과 간접 값이 있다.
    for (uint32 cell = 0; cell < 15; ++cell) {
        CHECK(test.Grow(cell, 8) == VirtualTextureCellChange::Grown);
        REQUIRE(test.SizeOf(cell) == 8);
    }

    // 3은 멀어져서 깊이 2만, 7은 아무것도 쓰지 않는다. 나머지는 모두 끝까지 쓴다.
    test.frame = 130;
    for (uint32 cell = 0; cell < 15; ++cell) {
        const uint32 depth = cell == 3 ? 2 : 8;
        VirtualTextureTablePlace place;
        REQUIRE(test.cells.FindPlace({8 - depth, cell << depth, 0}, place));
        if (cell != 7) {
            CHECK(test.Request(place, 0, 128).isValid);
        }
    }

    // 깊이 8을 쓴 지 똑같이 오래됐으면 번호가 앞선 것부터 줄인다. 하나로 되면 거기서 멈춘다.
    (void)test.cells.BeginFrame(test.frame);
    CHECK(test.Grow(20, 8) == VirtualTextureCellChange::Grown);
    CHECK(test.SizeOf(20) == 8 && test.SizeOf(3) == 2 && test.SizeOf(7) == 8);
    CHECK(test.cells.FrameCounters().shrunk == 1);
    // 다음은 아무것도 쓰지 않는 칸이 없어진다.
    CHECK(test.Grow(21, 8) == VirtualTextureCellChange::Grown);
    CHECK(test.SizeOf(21) == 8 && test.SizeOf(7) == 0);

    // 줄일 것이 없으면 들어가는 만큼만 키우고, 그다음은 거절한다.
    CHECK(test.Grow(22, 8) == VirtualTextureCellChange::Grown);
    CHECK(test.SizeOf(22) == 7);
    CHECK(test.Grow(22, 8) == VirtualTextureCellChange::Refused);
    CHECK(test.SizeOf(22) == 7);
    CHECK(test.cells.FrameCounters().refused == 1);
}

// 자리가 하나뿐이어도 제 둘레가 비었으면 거기서 커진다.
TEST(VirtualTextureCells_GrowsWhereItIs) {
    Fixture test;
    for (uint32 cell = 0; cell < 14; ++cell) {
        CHECK(test.Grow(cell, 8) == VirtualTextureCellChange::Grown);
    }

    // 거친 쪽과 간접 값이 든 1/16의 나머지를 채운다.
    for (uint32 cell = 14; cell < 19; ++cell) {
        CHECK(test.Grow(cell, cell < 17 ? 7 : 6) == VirtualTextureCellChange::Grown);
    }

    for (uint32 size : {3u, 6u, 8u}) {
        CHECK(test.Grow(19, size) == VirtualTextureCellChange::Grown);
        CHECK(test.SizeOf(19) == size);
    }

    CHECK(test.cells.Table().UsedTexels() == test.cells.Table().Texels());
    CHECK(test.cells.FrameCounters().refused == 0 && test.cells.FrameCounters().shrunk == 0);
    CHECK(test.Grow(20, 1) == VirtualTextureCellChange::Refused);
}

TEST(VirtualTextureCells_RefusedCellSettlesAfterTheThreshold) {
    Fixture test;
    for (uint32 cell = 0; cell < 15; ++cell) {
        CHECK(test.Grow(cell, 8) == VirtualTextureCellChange::Grown);
    }

    CHECK(test.Grow(20, 8) == VirtualTextureCellChange::Grown);
    REQUIRE(test.SizeOf(20) == 7);
    VirtualTextureTablePlace place;
    REQUIRE(test.cells.FindPlace({1, 20u << 7, 0}, place));
    for (; test.frame <= 100 + 2 * Threshold; ++test.frame) {
        for (uint32 cell = 0; cell < 15; ++cell) {
            VirtualTextureTablePlace full;
            REQUIRE(test.cells.FindPlace({0, cell << 8, 0}, full));
            (void)test.Request(full, 0, test.frame);
        }

        const VirtualTextureCellRequest request = test.Request(place, 1, test.frame);
        // 다른 칸의 깊이가 쓰이지 않게 될 만큼 기다린 뒤에야 더 나아지지 않는다고 본다.
        CHECK(request.isWaiting == (test.frame <= 100 + Threshold));
        CHECK(test.Apply() == 0);
        CHECK(test.SizeOf(20) == 7);
    }

    // 자리가 나면 다시 큰다.
    test.frame += 2 * Threshold;
    (void)test.Request(place, 1, test.frame);
    CHECK(test.Apply() == 1);
    CHECK(test.SizeOf(20) == 8);
}

// 거절된 칸이 예산을 다 써서 다른 칸을 막지 않는다. 거절된 칸끼리는 돌아가며 다시 해 본다.
TEST(VirtualTextureCells_RefusedCellsTakeTurns) {
    Fixture test(Pages, Pages, 2);
    CHECK(test.Grow(0, 1) == VirtualTextureCellChange::Grown);
    CHECK(test.Grow(1, 1) == VirtualTextureCellChange::Grown);
    const auto want = [&](uint32 cell, uint64 count) noexcept {
        (void)test.Request({0, cell, 0}, 1, test.frame, count);
    };
    const auto refusals = [&]() noexcept {
        (void)test.cells.BeginFrame(test.frame);
        const uint32 grown = test.Apply(1);
        CHECK(grown + test.cells.FrameCounters().refused == 1);
        return test.cells.FrameCounters().refused;
    };
    // 수가 큰 칸 5가 먼저 거절된다.
    want(5, 100);
    want(6, 1);
    CHECK(refusals() == 1);
    // 다음 프레임에는 수가 작아도 아직 해 보지 않은 칸 1이 먼저 커진다.
    ++test.frame;
    want(5, 100);
    VirtualTextureTablePlace place;
    REQUIRE(test.cells.FindPlace({7, 2, 0}, place));
    (void)test.Request(place, 1, test.frame);
    CHECK(refusals() == 0);
    CHECK(test.SizeOf(1) == 2);
    // 칸 6이 거절된 뒤에는 더 오래전에 거절된 칸 5의 차례다.
    ++test.frame;
    want(5, 100);
    want(6, 1);
    CHECK(refusals() == 1);
    test.frame += Threshold + 1;
    want(5, 1);
    want(6, 100);
    CHECK(refusals() == 0);
    CHECK(test.SizeOf(5) == 1 && test.SizeOf(6) == 0);
}

TEST(VirtualTextureCells_CellCountIsLimited) {
    Fixture test(Pages, Pages, 3);
    for (uint32 cell = 0; cell < 3; ++cell) {
        CHECK(test.Grow(cell, 1) == VirtualTextureCellChange::Grown);
    }

    CHECK(test.Grow(3, 1) == VirtualTextureCellChange::Refused);
    // 있는 칸은 커진다.
    CHECK(test.Grow(2, 2) == VirtualTextureCellChange::Grown);
    test.frame += Threshold + 1;
    CHECK(test.Grow(3, 1) == VirtualTextureCellChange::Grown);
    CHECK(test.cells.Count() == 3 && test.SizeOf(0) == 0);
}

TEST(VirtualTextureCells_CellLimitDoesNotShrinkInVain) {
    Fixture test(Pages, Pages, 2);
    CHECK(test.Grow(0, 3) == VirtualTextureCellChange::Grown);
    CHECK(test.Grow(1, 3) == VirtualTextureCellChange::Grown);
    // 둘 다 깊이 1만 쓴다. 작게 만들어도 칸의 수는 그대로다.
    test.frame += 2 * Threshold;
    for (uint32 cell = 0; cell < 2; ++cell) {
        VirtualTextureTablePlace place;
        REQUIRE(test.cells.FindPlace({7, cell << 1, 0}, place));
        CHECK(test.Request(place, 0, test.frame - 1).isValid);
    }

    (void)test.cells.BeginFrame(test.frame);
    CHECK(test.Grow(2, 1) == VirtualTextureCellChange::Refused);
    CHECK(test.SizeOf(0) == 3 && test.SizeOf(1) == 3);
    CHECK(test.cells.FrameCounters().shrunk == 0);
}

// 칸의 수와 테이블이 함께 모자라면 하나를 없애고도 다른 칸을 줄여 자리를 만든다.
TEST(VirtualTextureCells_CellLimitAndFullTable) {
    Fixture test(Pages, Pages, 20);
    // 칸 0이 가장 오래되었다.
    CHECK(test.Grow(0, 8) == VirtualTextureCellChange::Grown);
    ++test.frame;
    for (uint32 cell = 1; cell < 20; ++cell) {
        CHECK(test.Grow(cell, cell < 15   ? 8
                              : cell < 18 ? 7
                                          : 6) == VirtualTextureCellChange::Grown);
    }

    REQUIRE(test.cells.Table().UsedTexels() == test.cells.Table().Texels());
    test.frame += 2 * Threshold;
    // 칸 0은 깊이 2만 쓰고 칸 19는 쓰지 않는다.
    test.cells.Touch(0, 8, 1);
    VirtualTextureTablePlace place;
    REQUIRE(test.cells.FindPlace({6, 0, 0}, place));
    CHECK(test.Request(place, 0, test.frame).isValid);
    for (uint32 cell = 1; cell < 19; ++cell) {
        test.cells.Touch(cell, 8, test.frame);
    }

    CHECK(test.Grow(30, 8) == VirtualTextureCellChange::Grown);
    CHECK(test.SizeOf(30) == 8 && test.SizeOf(0) == 2 && test.SizeOf(19) == 0);
}

TEST(VirtualTextureCells_GrowingWithoutPageChangesEditsTheTable) {
    Fixture test;
    VirtualTexturePageMap pages(test.allocator, 14);
    VirtualTexturePageTableEdits edits(test.allocator);
    REQUIRE(pages.Map({14, 0, 0}, 1).IsOk());
    REQUIRE(pages.Map({7, 2, 0}, 2).IsOk());
    REQUIRE(pages.Map({3, 1u << 5, 0}, 3).IsOk());
    REQUIRE(pages.BuildEdits(PoolColumns, edits, &test.cells).IsOk());
    // 칸이 없으므로 자세한 페이지는 적지 않는다.
    CHECK(edits.clear && edits.edits.Size() == 1);
    pages.ClearChanges();
    test.cells.ClearChanges();
    REQUIRE(!pages.HasChanges() && !test.cells.HasChanges());

    CHECK(test.Grow(1, 2) == VirtualTextureCellChange::Grown);
    CHECK(!pages.HasChanges() && test.cells.HasChanges());
    REQUIRE(pages.BuildEdits(PoolColumns, edits, &test.cells).IsOk());
    // 칸 전체, 간접 값, 칸에 드는 페이지 하나다. 너무 자세한 페이지는 빠진다.
    CHECK(!edits.clear && edits.edits.Size() == 3);
    CHECK(edits.edits[0].place.mip == 2);
    CHECK(edits.edits[0].entry == EncodeVirtualTextureEntry(1, 0, 14));
    // 만든 뒤에 또 바뀌면 지우지 않는다.
    CHECK(test.Grow(1, 3) == VirtualTextureCellChange::Grown);
    test.cells.ClearChanges();
    CHECK(test.cells.HasChanges());
}

TEST(VirtualTextureCells_EditsMatchARebuiltTable) {
    struct Shape {
        uint32 columnsLog2;
        uint32 rowsLog2;
        uint32 maxLevel;
    };
    // 정사각형, 짧은 축이 칸보다 짧은 것, 아주 긴 것, 가장 거친 level이 칸의 뿌리인 것이다.
    const Shape shapes[] = {{12, 12, 12}, {12, 5, 11}, {1, 11, 11}, {11, 11, 8}};
    LcgFractionStream random(311);
    const auto below = [&random](uint32 count) noexcept {
        return math::Min(static_cast<uint32>(random.NextFraction() * static_cast<float>(count)),
                         count - 1);
    };
    for (const Shape& shape : shapes) {
        const uint32 columns = 1u << shape.columnsLog2;
        const uint32 rows = 1u << shape.rowsLog2;
        Fixture test(columns, rows, 5);
        const VirtualTextureTableLayout& layout = test.cells.Layout();
        VirtualTexturePageMap pages(test.allocator, shape.maxLevel);
        VirtualTexturePageTableEdits edits(test.allocator);
        const uint32 side = 1u << layout.sideLog2;
        PageTable table(test.allocator, side, side, layout.MaxMip(shape.maxLevel));
        REQUIRE(table.IsReady());
        const auto pageCount = [](uint32 count, uint32 level) noexcept {
            return math::Max(count >> level, 1u);
        };
        const uint32 cellCount = layout.cellColumns * layout.cellRows;
        uint32 nextTile = 1;
        // 가장 거친 페이지는 늘 있다.
        for (uint32 y = 0; y < pageCount(rows, shape.maxLevel); ++y) {
            for (uint32 x = 0; x < pageCount(columns, shape.maxLevel); ++x) {
                REQUIRE(pages.Map({shape.maxLevel, x, y}, nextTile).IsOk());
                nextTile = nextTile % 63 + 1;
            }
        }

        for (uint32 step = 0; step < 60; ++step) {
            ++test.frame;
            for (uint32 change = below(8); change > 0; --change) {
                // 칸 몇 개에 몰아서 페이지와 칸이 자주 만나게 한다.
                const uint32 level = below(shape.maxLevel + 1);
                const VirtualTexturePage page{level,
                                              below(math::Min(pageCount(columns, level), 24u)),
                                              below(math::Min(pageCount(rows, level), 24u))};
                if (pages.Find(page) != VirtualTexturePageMap::NoTile) {
                    pages.Unmap(page);
                } else {
                    REQUIRE(pages.Map(page, nextTile).IsOk());
                    nextTile = nextTile % 63 + 1;
                }
            }

            for (uint32 change = below(3); change > 0; --change) {
                (void)test.Grow(below(math::Min(cellCount, 6u)), 1 + below(6));
            }

            if (step % 20 == 19) {
                // 오래 쉬면 쓰지 않은 칸이 자리를 내준다.
                test.frame += 2 * Threshold;
                (void)test.Grow(below(cellCount), 1 + below(8));
            }

            REQUIRE(pages.BuildEdits(PoolColumns, edits, &test.cells).IsOk());
            // 일곱 번에 한 번은 그래프가 실패해서 목록이 GPU에 닿지 않는다.
            if (step % 7 == 3) {
                pages.RequestRebuild();
                continue;
            }

            table.Apply(edits);
            pages.ClearChanges();
            test.cells.ClearChanges();
            REQUIRE(CellTableMatches(table, pages, test.cells, columns, rows, PoolColumns));
        }
    }
}

TEST(VirtualTextureCells_FailedAllocationKeepsTheTableConsistent) {
    SystemAllocator allocator;
    // 몇 번째 할당이 실패하든 배치와 테이블의 답이 같아야 한다.
    for (usize attempt = 1; attempt <= 40; ++attempt) {
        test::NFailAllocator failing(allocator);
        VirtualTextureCells cells(failing);
        VirtualTexturePageMap pages(allocator, 12);
        VirtualTexturePageTableEdits edits(allocator);
        REQUIRE(cells.Reset(1u << 12, 1u << 12, 64).IsOk());
        REQUIRE(pages.Map({12, 0, 0}, 1).IsOk());
        REQUIRE(pages.Map({6, 5, 1}, 2).IsOk());
        PageTable table(allocator, 1024, 1024, cells.Layout().MaxMip(12));
        REQUIRE(table.IsReady());
        failing.FailOnAttempt(attempt);
        for (uint32 cell = 0; cell < 18; ++cell) {
            // 뒤의 것은 앞의 것이 자리를 내줘야 들어간다.
            (void)cells.Grow(cell, 8, 0, 100 + 2 * uint64{cell});
        }

        failing.DisableFailure();
        REQUIRE(pages.BuildEdits(PoolColumns, edits, &cells).IsOk());
        table.Apply(edits);
        REQUIRE(CellTableMatches(table, pages, cells, 1u << 12, 1u << 12, PoolColumns));
        cells.Clear(64);
        CHECK(cells.Count() == 0);
        // 거친 쪽과 간접 값만 남는다.
        CHECK(cells.Table().UsedTexels() == 2u * 16 * 16);
    }
}

} // namespace virtual_texture_cells_tests_file
