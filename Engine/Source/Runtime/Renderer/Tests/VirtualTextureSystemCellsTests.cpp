#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/VirtualTextureSystem.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "VirtualTextureTestTable.h"

// 칸으로 나누는 가상 텍스처를 페이지 관리와 함께 돌리는
// 시험이다(Docs/Design/VirtualTexture 11.5·11.6절).
using namespace rocks;
using namespace rocks::render;
using virtual_texture_test::CellTableMatches;
using virtual_texture_test::PageTable;

namespace virtual_texture_system_cells_tests_file {

constexpr RenderSceneId SceneA{1, 1, 0};
constexpr RenderSceneId SceneB{1, 1, 1};
constexpr uint32 PoolColumns = 16;
// 한 축이 2^12 페이지다: 칸 16 × 16개, 칸마다 level 8개.
constexpr uint32 Pages = 1u << 12;
constexpr uint32 PagesLog2 = 12;

struct Fixture {
    Fixture() noexcept : failing(allocator), system(failing), targets(allocator), cells(allocator) {
        auto added = system.AddPool(PoolColumns, 16);
        CHECK(added.IsOk());
        if (added) {
            pool = added.Value();
        }

        budget.pages = 8;
    }

    VirtualTextureDesc Desc(const RenderSceneId& scene = SceneA) const noexcept {
        VirtualTextureDesc desc;
        desc.scene = scene;
        desc.pool = pool;
        desc.columns = Pages;
        desc.rows = Pages;
        desc.maxLevel = PagesLog2;
        desc.isAdaptive = true;
        return desc;
    }

    VirtualTextureId AddReady(const VirtualTextureDesc& desc) noexcept {
        auto added = system.Add(desc, frame);
        CHECK(added.IsOk());
        const VirtualTextureId id = added ? added.Value() : VirtualTextureId{};
        Step(desc.scene);
        CHECK(system.IsReady(id));
        return id;
    }

    // 셰이더가 하는 대로 page를 원하는 요청을 적는다. 자리가 없으면 있는 가장 자세한 곳에 모자란
    // 만큼을 적는다.
    void Request(VirtualTextureId texture, const VirtualTexturePage& page) noexcept {
        const VirtualTextureCells& layout = *system.Cells(texture);
        VirtualTexturePage at = page;
        VirtualTextureTablePlace place;
        while (!layout.FindPlace(at, place)) {
            at = at.AncestorAt(at.level + 1);
        }

        const uint32 missing = math::Min(at.level - page.level, VirtualTextureRequestLevelBias);
        const VirtualTextureRequest request{
            system.Space(texture), {place.mip, place.x, place.y}, missing};
        CHECK(cells.TryPushBack(EncodeVirtualTextureRequest(request)).IsOk());
    }

    void Submit(const RenderSceneId& scene = SceneA) noexcept {
        CHECK(system.AddFeedback(scene, cells.View(), frame).IsOk());
        cells.Clear();
    }

    void Step(const RenderSceneId& scene = SceneA, bool succeeded = true) noexcept {
        ++frame;
        CHECK(system.Update(scene, budget, frame, targets).IsOk());
        system.Complete(scene, succeeded);
    }

    // page가 풀에 올 때까지 화면이 그것만 읽는다. 걸린 프레임 수이고, 오지 않으면 0이다.
    uint32 Look(VirtualTextureId texture, const VirtualTexturePage& page,
                const RenderSceneId& scene = SceneA) noexcept {
        for (uint32 round = 1; round <= 16; ++round) {
            Request(texture, page);
            Submit(scene);
            Step(scene);
            if (system.Pages(texture)->Find(page) != VirtualTexturePageMap::NoTile) {
                return round;
            }
        }

        return 0;
    }

    SystemAllocator allocator;
    test::NFailAllocator failing;
    VirtualTextureSystem system;
    VirtualTexturePoolId pool;
    VirtualTextureBudget budget;
    Array<VirtualTexturePageTarget> targets;
    Array<uint32> cells;
    uint64 frame = 10;
};

TEST(VirtualTextureSystemCells_AddChecksTheShape) {
    Fixture test;
    VirtualTextureDesc desc = test.Desc();
    // 칸의 뿌리보다 자세한 level에서 멈추면 거친 쪽이 없다.
    desc.maxLevel = 7;
    CHECK(test.system.Add(desc, 1).Error() == ErrorCode::InvalidArgument);
    desc.maxLevel = PagesLog2;
    desc.isAdaptive = false;
    auto plain = test.system.Add(desc, 1);
    REQUIRE(plain.IsOk());
    CHECK(test.system.Cells(plain.Value()) == nullptr);
    desc.columns = VirtualTextureMaxTableSide * 2;
    desc.maxLevel = 13;
    CHECK(test.system.Add(desc, 1).Error() == ErrorCode::InvalidArgument);
    desc.isAdaptive = true;
    auto large = test.system.Add(desc, 1);
    REQUIRE(large.IsOk());
    REQUIRE(test.system.Cells(large.Value()) != nullptr);
    CHECK(test.system.Cells(large.Value())->Layout().cellRows == 16);
    desc.columns = VirtualTextureMaxPagesPerAxis;
    desc.rows = 1;
    desc.maxLevel = VirtualTextureMaxLevel;
    CHECK(test.system.Add(desc, 1).IsOk());
    desc.columns = VirtualTextureMaxPagesPerAxis * 2;
    CHECK(test.system.Add(desc, 1).Error() == ErrorCode::InvalidArgument);
    // 작으면 켜도 보통의 테이블이다.
    desc.columns = 1u << 10;
    desc.maxLevel = 10;
    auto small = test.system.Add(desc, 1);
    REQUIRE(small.IsOk());
    CHECK(test.system.Cells(small.Value()) == nullptr);
}

TEST(VirtualTextureSystemCells_LookingCloserGrowsTheCell) {
    Fixture test;
    const VirtualTextureId id = test.AddReady(test.Desc());
    const VirtualTexturePage finest{0, 5u << 8 | 77, 3u << 8 | 130};
    // 한 번에 level 셋씩 다가간다: 3, 6, 8, 그리고 그 자리에서 요청한다.
    CHECK(test.Look(id, finest) == 4);
    const VirtualTextureCells& cells = *test.system.Cells(id);
    REQUIRE(cells.Count() == 1);
    CHECK(cells.Find(cells.CellOf(finest))->block.sizeLog2 == 8);
    // 없는 페이지가 없으면 자리 잡는다.
    for (uint32 board = 0; board < 3; ++board) {
        CHECK(!test.system.IsSettled(SceneA, 3));
        test.Request(id, finest);
        test.Submit();
    }

    CHECK(test.system.IsSettled(SceneA, 3));
}

TEST(VirtualTextureSystemCells_GrowingCellsAreNotSettled) {
    Fixture test;
    const VirtualTextureId id = test.AddReady(test.Desc());
    const VirtualTexturePage root{8, 5, 3};
    REQUIRE(test.Look(id, root) != 0);
    // 읽는 페이지는 있지만 더 자세한 것을 원한다.
    for (uint32 board = 0; board < 4; ++board) {
        test.Request(id, {7, 10, 6});
        test.Submit();
    }

    CHECK(test.system.CleanFeedbackCount(SceneA) == 0);
    test.Step();
    CHECK(test.system.Statistics().cellsGrown == 1 && test.system.Statistics().cells == 1);
    // 배치가 바뀌기 전의 판은 세지 않는다.
    test.Request(id, root);
    CHECK(test.system.AddFeedback(SceneA, test.cells.View(), test.frame - 1).IsOk());
    CHECK(test.system.CleanFeedbackCount(SceneA) == 0);
}

TEST(VirtualTextureSystemCells_TableFollowsPagesAndCells) {
    Fixture test;
    const VirtualTextureId id = test.AddReady(test.Desc());
    VirtualTexturePageTableEdits edits(test.allocator);
    const VirtualTextureCells& cells = *test.system.Cells(id);
    PageTable table(test.allocator, 1024, 1024, cells.Layout().MaxMip(PagesLog2));
    REQUIRE(table.IsReady());
    const VirtualTexturePage targets[] = {{0, 100, 100}, {3, 40, 7}, {0, 4095, 4095}, {6, 1, 60}};
    for (uint32 step = 0; step < 24; ++step) {
        test.Request(id, targets[step / 6]);
        test.Submit();
        ++test.frame;
        REQUIRE(test.system.Update(SceneA, test.budget, test.frame, test.targets).IsOk());
        REQUIRE(test.system.BuildEdits(id, edits).IsOk());
        const bool succeeded = step % 5 != 2;
        if (succeeded) {
            table.Apply(edits);
        }

        test.system.Complete(SceneA, succeeded);
        CHECK(test.system.HasTableChanges(id) == !succeeded);
        if (succeeded) {
            REQUIRE(
                CellTableMatches(table, *test.system.Pages(id), cells, Pages, Pages, PoolColumns));
        }
    }

    CHECK(cells.Count() >= 3);
}

TEST(VirtualTextureSystemCells_PreloadGrowsTheCellsItCovers) {
    Fixture test;
    const VirtualTextureId id = test.AddReady(test.Desc());
    // 칸 (1, 0)과 (2, 0)에 걸친 level 6의 페이지 넷이다.
    VirtualTextureRegion region;
    region.min = Vec2d(6.0 / 64.0, 0.0);
    region.max = Vec2d(10.0 / 64.0, 1.0 / 64.0);
    auto preload = test.system.Preload(id, region, 6);
    REQUIRE(preload.IsOk());
    const VirtualTextureCells& cells = *test.system.Cells(id);
    test.Step();
    CHECK(cells.Count() == 2);
    CHECK(cells.Find(1)->block.sizeLog2 == 2 && cells.Find(2)->block.sizeLog2 == 2);
    test.Step();
    CHECK(!test.system.IsPreloading(preload.Value()));
    for (uint32 x = 6; x < 10; ++x) {
        CHECK(test.system.Pages(id)->Find({6, x, 0}) != VirtualTexturePageMap::NoTile);
    }

    // 거친 쪽의 것은 칸을 만들지 않는다.
    auto coarse = test.system.Preload(id, region, 8);
    REQUIRE(coarse.IsOk());
    test.Step();
    CHECK(cells.Count() == 2);
}

// 테이블이 찼을 때 미리 부르기가 자기가 덮는 다른 칸을 없애지 않는다.
TEST(VirtualTextureSystemCells_PreloadsKeepEachOther) {
    Fixture test;
    test.budget.cellChanges = 32;
    const VirtualTextureId id = test.AddReady(test.Desc());
    const VirtualTextureCells& cells = *test.system.Cells(id);
    const auto pagesOf = [](double first, double end) noexcept {
        VirtualTextureRegion region;
        region.min = Vec2d(first / Pages, 0.0);
        region.max = Vec2d(end / Pages, 1.0 / Pages);
        return region;
    };
    for (uint32 cell = 1; cell < 16; ++cell) {
        REQUIRE(test.system.Preload(id, pagesOf(cell * 256.0, cell * 256.0 + 1.0), 0).IsOk());
    }

    test.Step();
    REQUIRE(cells.Count() == 15);
    // 칸 1만 쉰다.
    for (uint32 frame = 0; frame < 20; ++frame) {
        for (uint32 cell = 2; cell < 16; ++cell) {
            test.Request(id, {0, cell << 8, 0});
        }

        test.Submit();
        test.Step();
    }

    // 칸 0과 1에 걸친다.
    auto preload = test.system.Preload(id, pagesOf(255.0, 257.0), 0);
    REQUIRE(preload.IsOk());
    test.Step();
    REQUIRE(cells.Find(0) != nullptr && cells.Find(1) != nullptr);
    CHECK(cells.Find(1)->block.sizeLog2 == 8);
    // 남은 자리에 들어가는 만큼이다.
    CHECK(cells.Find(0)->block.sizeLog2 == 7);
    test.Step();
    CHECK(!test.system.IsPreloading(preload.Value()));
}

// 칸을 바꾼 프레임의 테이블 고치기가 실패하면 그 프레임의 판은 옛 배치로 적은 것이다.
TEST(VirtualTextureSystemCells_BoardsOfAFailedFrameAreDropped) {
    Fixture test;
    const VirtualTextureId id = test.AddReady(test.Desc());
    const VirtualTexturePage finest{0, 300, 300};
    const VirtualTextureCells& cells = *test.system.Cells(id);
    const auto size = [&]() noexcept { return cells.Find(cells.CellOf(finest))->block.sizeLog2; };
    test.Request(id, finest);
    test.Submit();
    test.Step(SceneA, false);
    REQUIRE(cells.Count() == 1 && size() == 3);
    test.Request(id, finest);
    test.Submit();
    test.Step();
    CHECK(size() == 3);
    CHECK(test.system.CleanFeedbackCount(SceneA) == 0);
    // 다시 적은 뒤의 판은 받는다.
    test.Request(id, finest);
    test.Submit();
    test.Step();
    CHECK(size() == 6);
}

// 테이블이 가득 차서 더 자세해질 수 없는 화면도 자리 잡는다.
TEST(VirtualTextureSystemCells_FullTableSettles) {
    Fixture test;
    const VirtualTextureId id = test.AddReady(test.Desc());
    const VirtualTextureCells& cells = *test.system.Cells(id);
    constexpr uint32 Boards = 8;
    VirtualTexturePageTableEdits edits(test.allocator);
    uint32 settledAt = 0;
    for (uint32 frame = 1; frame <= 120 && settledAt == 0; ++frame) {
        for (uint32 cell = 0; cell < 16; ++cell) {
            test.Request(id, {0, cell << 8, 0});
        }

        test.Submit();
        ++test.frame;
        REQUIRE(test.system.Update(SceneA, test.budget, test.frame, test.targets).IsOk());
        // 배치가 GPU에 닿은 프레임이다.
        REQUIRE(test.system.BuildEdits(id, edits).IsOk());
        test.system.Complete(SceneA, true);
        settledAt = test.system.IsSettled(SceneA, Boards) ? frame : 0;
    }

    CHECK(settledAt > test.budget.pageFreeThreshold);
    uint32 full = 0;
    for (uint32 cell = 0; cell < 16; ++cell) {
        REQUIRE(cells.Find(cell) != nullptr);
        full += cells.Find(cell)->block.sizeLog2 == 8 ? 1 : 0;
    }

    CHECK(full == 15);
}

TEST(VirtualTextureSystemCells_ResetPoolStartsOver) {
    Fixture test;
    const VirtualTextureId id = test.AddReady(test.Desc());
    REQUIRE(test.Look(id, {4, 9, 9}) != 0);
    REQUIRE(test.system.Cells(id)->Count() == 1);
    REQUIRE(test.system.ResetPool(test.pool, 8, 8).IsOk());
    CHECK(test.system.Cells(id)->Count() == 0 && test.system.HasTableChanges(id));
    CHECK(!test.system.IsReady(id));
    test.Step();
    CHECK(test.system.IsReady(id));
    CHECK(test.Look(id, {4, 9, 9}) != 0);
}

TEST(VirtualTextureSystemCells_ScenesKeepTheirOwnCells) {
    Fixture test;
    const VirtualTextureId a = test.AddReady(test.Desc(SceneA));
    const VirtualTextureId b = test.AddReady(test.Desc(SceneB));
    REQUIRE(test.Look(a, {5, 0, 0}, SceneA) != 0);
    CHECK(test.system.Cells(a)->Count() == 1 && test.system.Cells(b)->Count() == 0);
    REQUIRE(test.Look(b, {5, 127, 127}, SceneB) != 0);
    CHECK(test.system.Cells(a)->Count() == 1 && test.system.Cells(b)->Count() == 1);
}

TEST(VirtualTextureSystemCells_InvalidateReachesTheBorderOfHugeTextures) {
    Fixture test;
    VirtualTextureDesc desc = test.Desc();
    desc.columns = VirtualTextureMaxPagesPerAxis;
    desc.maxLevel = VirtualTextureMaxLevel;
    desc.border = 4.0f / 256.0f;
    const VirtualTextureId id = test.AddReady(desc);
    const VirtualTexturePage page{0, VirtualTextureMaxPagesPerAxis - 3, 0};
    REQUIRE(test.Look(id, page) != 0);
    const uint32 tile = test.system.Pages(id)->Find(page);
    // 옆 페이지의 가장자리에서 테두리의 절반만큼 떨어진 곳이다. float의 UV로는 가릴 수 없다.
    const double width = 1.0 / VirtualTextureMaxPagesPerAxis;
    const auto invalidate = [&](double texels) noexcept {
        VirtualTextureRegion region;
        region.min = Vec2d((page.x + 1 + texels / 256.0) * width, 0.0);
        region.max = region.min;
        test.system.Invalidate(id, region, VirtualTextureDirty::Normal, test.frame);
        return test.system.Pool(test.pool)->Tile(tile).dirty != VirtualTextureDirty::None;
    };
    CHECK(!invalidate(6.0));
    CHECK(invalidate(2.0));
}

TEST(VirtualTextureSystemCells_AllocationFailuresAreRecoverable) {
    for (usize attempt = 1; attempt <= 24; ++attempt) {
        Fixture test;
        const VirtualTextureId id = test.AddReady(test.Desc());
        VirtualTexturePageTableEdits edits(test.allocator);
        const VirtualTextureCells& cells = *test.system.Cells(id);
        PageTable table(test.allocator, 1024, 1024, cells.Layout().MaxMip(PagesLog2));
        REQUIRE(table.IsReady());
        test.failing.FailOnAttempt(attempt);
        for (uint32 step = 0; step < 6; ++step) {
            test.Request(id, {2, 300, 300});
            // 실패한 판과 프레임은 다음 판과 프레임이 다시 한다.
            (void)test.system.AddFeedback(SceneA, test.cells.View(), test.frame);
            test.cells.Clear();
            ++test.frame;
            (void)test.system.Update(SceneA, test.budget, test.frame, test.targets);
            const bool built = test.system.BuildEdits(id, edits).IsOk();
            if (built) {
                table.Apply(edits);
                REQUIRE(CellTableMatches(table, *test.system.Pages(id), cells, Pages, Pages,
                                         PoolColumns));
            }

            test.system.Complete(SceneA, built);
        }

        test.failing.DisableFailure();
        CHECK(test.Look(id, {2, 300, 300}) != 0);
    }
}

} // namespace virtual_texture_system_cells_tests_file
