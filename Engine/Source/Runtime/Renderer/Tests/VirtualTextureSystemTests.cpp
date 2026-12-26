#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/LcgFractionStream.h>
#include <Renderer/VirtualTextureSystem.h>
#include <TestSupport/Test.h>

#include "VirtualTextureTestTable.h"

// 가상 텍스처 페이지 관리 시험이다(Docs/Design/VirtualTexture 3장, 10.2절).
using namespace rocks;
using namespace rocks::render;
using virtual_texture_test::PageTable;

namespace virtual_texture_system_tests_file {

constexpr RenderSceneId SceneA{1, 1, 0};
constexpr RenderSceneId SceneB{1, 1, 1};
constexpr uint32 NoTile = VirtualTexturePageMap::NoTile;

VirtualTextureDesc DescOf(VirtualTexturePoolId pool, uint32 columns, uint32 rows, uint32 maxLevel,
                          const RenderSceneId& scene = SceneA) noexcept {
    VirtualTextureDesc desc;
    desc.scene = scene;
    desc.pool = pool;
    desc.columns = columns;
    desc.rows = rows;
    desc.maxLevel = maxLevel;
    return desc;
}

VirtualTextureRegion RegionOf(float minX, float minY, float maxX, float maxY) noexcept {
    VirtualTextureRegion region;
    region.min = Vec2{minX, minY};
    region.max = Vec2{maxX, maxY};
    return region;
}

// 시험마다 쓰는 시스템과 프레임이다.
struct Fixture {
    explicit Fixture(uint32 poolColumns = 8, uint32 poolRows = 8) noexcept
        : system(allocator), targets(allocator), cells(allocator) {
        auto added = system.AddPool(poolColumns, poolRows);
        CHECK(added.IsOk());
        if (added) {
            pool = added.Value();
        }
    }

    VirtualTextureId Add(const VirtualTextureDesc& desc) noexcept {
        auto added = system.Add(desc, frame);
        CHECK(added.IsOk());
        return added ? added.Value() : VirtualTextureId{};
    }

    // 가장 거친 페이지가 그려져 준비될 때까지 돌린다.
    VirtualTextureId AddReady(const VirtualTextureDesc& desc) noexcept {
        const VirtualTextureId id = Add(desc);
        Step(desc.scene);
        CHECK(system.IsReady(id));
        return id;
    }

    void Request(VirtualTextureId texture, const VirtualTexturePage& page,
                 uint32 count = 1) noexcept {
        const uint32 value =
            EncodeVirtualTextureRequest(VirtualTextureRequest{system.Space(texture), page});
        for (uint32 index = 0; index < count; ++index) {
            CHECK(cells.TryPushBack(value).IsOk());
        }
    }

    // 모은 칸을 이 프레임의 판으로 넣는다.
    void Submit(const RenderSceneId& scene = SceneA) noexcept {
        CHECK(system.AddFeedback(scene, cells.View(), frame).IsOk());
        cells.Clear();
    }

    void Select(const RenderSceneId& scene = SceneA) noexcept {
        ++frame;
        CHECK(system.Update(scene, budget, frame, targets).IsOk());
    }

    void Step(const RenderSceneId& scene = SceneA) noexcept {
        Select(scene);
        system.Complete(scene, true);
    }

    bool Targets(VirtualTextureId texture, const VirtualTexturePage& page) const noexcept {
        for (const VirtualTexturePageTarget& target : targets) {
            if (target.texture == texture && target.page == page) {
                return true;
            }
        }

        return false;
    }

    uint32 Tile(VirtualTextureId texture, const VirtualTexturePage& page) const noexcept {
        return system.Pages(texture)->Find(page);
    }

    SystemAllocator allocator;
    VirtualTextureSystem system;
    VirtualTexturePoolId pool;
    VirtualTextureBudget budget;
    Array<VirtualTexturePageTarget> targets;
    Array<uint32> cells;
    uint64 frame = 100;
};

} // namespace virtual_texture_system_tests_file

using namespace virtual_texture_system_tests_file;

TEST(VirtualTextureSystemRejectsBadShapes) {
    Fixture test;
    const auto errorOf = [&test](const VirtualTextureDesc& desc) noexcept {
        auto added = test.system.Add(desc, test.frame);
        return added ? ErrorCode::None : added.Error();
    };
    CHECK(errorOf(DescOf(test.pool, 3, 4, 0)) == ErrorCode::InvalidArgument);
    CHECK(errorOf(DescOf(test.pool, 0, 4, 0)) == ErrorCode::InvalidArgument);
    CHECK(errorOf(DescOf(test.pool, 8, 8, 4)) == ErrorCode::InvalidArgument);
    CHECK(errorOf(DescOf(test.pool, VirtualTextureMaxPagesPerAxis * 2, 1, 12)) ==
          ErrorCode::InvalidArgument);
    CHECK(errorOf(DescOf(VirtualTexturePoolId{}, 8, 8, 3)) == ErrorCode::StaleHandle);
    VirtualTextureDesc negative = DescOf(test.pool, 8, 8, 3);
    negative.border = -0.1f;
    CHECK(errorOf(negative) == ErrorCode::InvalidArgument);
    // 실패한 Add는 장면을 남기지 않는다.
    CHECK(test.system.IsSettled(SceneA, 1));
}

TEST(VirtualTextureSystemRefusesLocksThatDoNotFit) {
    // 쓸 타일 63개의 0.65는 40.95다.
    Fixture test;
    CHECK(!test.system.LockedPagesFit(DescOf(test.pool, 8, 8, 0)));
    CHECK(test.system.LockedPagesFit(DescOf(test.pool, 8, 4, 0)));
    const VirtualTextureId first = test.Add(DescOf(test.pool, 8, 4, 0));
    // 앞의 것이 아직 하나도 만들지 않았어도 그 몫을 센다.
    CHECK(!test.system.LockedPagesFit(DescOf(test.pool, 4, 4, 0)));
    CHECK(test.system.LockedPagesFit(DescOf(test.pool, 4, 2, 0)));
    test.system.Remove(first);
    CHECK(test.system.LockedPagesFit(DescOf(test.pool, 4, 4, 0)));
}

TEST(VirtualTextureSystemGivesEachSceneSixteenSpaces) {
    Fixture test;
    VirtualTextureId last;
    for (uint32 index = 0; index < VirtualTextureSpaceCount; ++index) {
        last = test.Add(DescOf(test.pool, 1, 1, 0));
        CHECK(test.system.Space(last) == index);
    }

    CHECK(test.system.Add(DescOf(test.pool, 1, 1, 0), 1).Error() == ErrorCode::CapacityExceeded);
    const VirtualTextureId other = test.Add(DescOf(test.pool, 1, 1, 0, SceneB));
    CHECK(test.system.Space(other) == 0);
    test.system.Remove(last);
    CHECK(!test.system.Contains(last));
    CHECK(test.system.Space(test.Add(DescOf(test.pool, 1, 1, 0))) == VirtualTextureSpaceCount - 1);
    CHECK(test.system.RemovePool(test.pool).Error() == ErrorCode::Busy);
}

TEST(VirtualTextureSystemDrawsLockedPagesWithTheirOwnBudget) {
    Fixture test;
    test.budget.pages = 1;
    test.budget.lockedPages = 6;
    // level 1에 4 × 4 페이지를 잠근다.
    const VirtualTextureId id = test.Add(DescOf(test.pool, 8, 8, 1));
    test.Step();
    CHECK(test.targets.Size() == 6);
    CHECK(!test.system.IsReady(id));
    test.Step();
    CHECK(!test.system.IsReady(id));
    test.Step();
    CHECK(test.targets.Size() == 4);
    CHECK(test.system.IsReady(id));
    CHECK(test.system.Pool(test.pool)->LockedCount() == 16);
    test.Step();
    CHECK(test.targets.IsEmpty());
}

TEST(VirtualTextureSystemIgnoresStaleAndForeignFeedback) {
    Fixture test;
    const VirtualTextureId first = test.AddReady(DescOf(test.pool, 8, 8, 3));
    test.Request(first, {0, 1, 1});
    const uint64 oldFrame = test.frame;
    test.system.Remove(first);
    test.frame += 5;
    const VirtualTextureId second = test.AddReady(DescOf(test.pool, 8, 8, 3));
    REQUIRE(test.system.Space(second) == 0);
    // 같은 공간 번호지만 앞 주인의 판이다.
    CHECK(test.system.AddFeedback(SceneA, test.cells.View(), oldFrame).IsOk());
    CHECK(test.system.CleanFeedbackCount(SceneA) == 0);
    test.cells.Clear();
    // 없는 공간과 밖의 페이지다.
    CHECK(test.cells.TryPushBack(EncodeVirtualTextureRequest(VirtualTextureRequest{5, {0, 0, 0}}))
              .IsOk());
    test.Request(second, {0, 8, 0});
    test.Request(second, {4, 0, 0});
    test.Submit();
    // 없는 장면이다.
    test.Request(second, {0, 1, 1});
    test.Submit(SceneB);
    test.Step();
    CHECK(test.targets.IsEmpty());
    CHECK(test.system.Statistics().requested == 0);
}

TEST(VirtualTextureSystemPrefetchesBetweenTheAncestorAndTheRequest) {
    Fixture test;
    test.budget.pages = 8;
    const VirtualTextureId id = test.AddReady(DescOf(test.pool, 64, 64, 6));
    test.Request(id, {0, 40, 17});
    test.Submit();
    test.Step();
    // level 6만 있으므로 level 4도 함께 부른다.
    CHECK(test.targets.Size() == 2);
    CHECK(test.Targets(id, {0, 40, 17}));
    CHECK(test.Targets(id, {4, 2, 1}));
    // level 2의 조상은 가까우므로 더 부르지 않는다.
    test.Request(id, {2, 9, 5});
    test.Submit();
    test.Step();
    CHECK(test.targets.Size() == 1);
    CHECK(test.Targets(id, {2, 9, 5}));
}

TEST(VirtualTextureSystemOrdersByPriorityThenCoarseWeightedCount) {
    Fixture test;
    test.budget.pages = 3;
    VirtualTextureDesc high = DescOf(test.pool, 4, 4, 2);
    high.priority = 1;
    const VirtualTextureId low = test.AddReady(DescOf(test.pool, 4, 4, 2));
    const VirtualTextureId important = test.AddReady(high);
    test.Request(low, {0, 0, 0}, 5);
    test.Request(low, {0, 1, 0}, 3);
    // 3 × (1 + 1)이 5 × (1 + 0)보다 크다.
    test.Request(low, {1, 1, 1}, 3);
    test.Request(important, {0, 3, 3}, 1);
    test.Submit();
    test.Step();
    REQUIRE(test.targets.Size() == 3);
    CHECK(test.targets[0].texture == important);
    const VirtualTexturePage second{1, 1, 1};
    const VirtualTexturePage third{0, 0, 0};
    CHECK((test.targets[1].page == second));
    CHECK((test.targets[2].page == third));
}

TEST(VirtualTextureSystemMergesEveryBoardDeterministically) {
    Fixture forward;
    Fixture backward;
    const VirtualTexturePage pages[] = {{0, 0, 0}, {0, 7, 7}, {1, 2, 3}, {2, 1, 0}, {0, 5, 1}};
    const VirtualTextureId a = forward.AddReady(DescOf(forward.pool, 8, 8, 3));
    const VirtualTextureId b = backward.AddReady(DescOf(backward.pool, 8, 8, 3));
    // 같은 요청을 판 하나에, 그리고 거꾸로 판 여럿에 나눠 넣는다.
    for (uint32 index = 0; index < 5; ++index) {
        forward.Request(a, pages[index]);
    }

    forward.Submit();
    for (uint32 index = 5; index > 0; --index) {
        backward.Request(b, pages[index - 1]);
        backward.Submit();
    }

    for (uint32 step = 0; step < 3; ++step) {
        forward.Step();
        backward.Step();
        REQUIRE(forward.targets.Size() == backward.targets.Size());
        for (usize index = 0; index < forward.targets.Size(); ++index) {
            CHECK(forward.targets[index] == backward.targets[index]);
        }
    }
}

TEST(VirtualTextureSystemKeepsTouchedPagesAndEvictsTheRest) {
    // 쓸 타일 7개다.
    Fixture test(8, 1);
    test.budget.pages = 8;
    const VirtualTextureId id = test.AddReady(DescOf(test.pool, 8, 8, 3));
    for (uint32 x = 0; x < 6; ++x) {
        test.Request(id, {1, x % 4, x / 4});
    }

    test.Submit();
    test.Step();
    CHECK(test.targets.Size() == 6);
    // 모두 방금 썼으므로 새 페이지의 자리가 없다.
    test.Request(id, {1, 3, 3});
    test.Submit();
    test.Step();
    CHECK(test.targets.IsEmpty());
    CHECK(test.system.Statistics().rejected == 1);
    // {1, 0, 0}만 계속 쓴다.
    for (uint32 step = 0; step < test.budget.pageFreeThreshold + 1; ++step) {
        test.Request(id, {1, 0, 0});
        test.Submit();
        test.Step();
    }

    for (uint32 x = 0; x < 6; ++x) {
        test.Request(id, {0, x, 7});
    }

    test.Submit();
    test.Step();
    CHECK(test.targets.Size() == 5);
    CHECK(test.system.Statistics().evicted == 5);
    CHECK(test.Tile(id, {1, 0, 0}) != NoTile);
    CHECK(test.Tile(id, {3, 0, 0}) != NoTile);
}

TEST(VirtualTextureSystemRedrawsOnlyTouchedPages) {
    Fixture test;
    test.budget.pages = 16;
    VirtualTextureDesc desc = DescOf(test.pool, 4, 4, 2);
    desc.border = 0.05f;
    const VirtualTextureId id = test.AddReady(desc);
    for (uint32 index = 0; index < 16; ++index) {
        test.Request(id, {0, index % 4, index / 4});
    }

    test.Submit();
    test.Step();
    CHECK(test.targets.Size() == 16);
    // 경계 0.25에서 테두리 안쪽이므로 이웃 열까지 닿는다. 거친 페이지도 다시 그린다.
    test.system.Invalidate(id, RegionOf(0.26f, 0.6f, 0.3f, 0.7f), VirtualTextureDirty::Normal,
                           test.frame);
    test.Step();
    CHECK(test.targets.Size() == 3);
    CHECK(test.Targets(id, {0, 0, 2}));
    CHECK(test.Targets(id, {0, 1, 2}));
    CHECK(test.Targets(id, {2, 0, 0}));
    // 뒤집힌 사각형과 None은 아무것도 하지 않는다.
    test.system.Invalidate(id, RegionOf(0.6f, 0.0f, 0.4f, 1.0f), VirtualTextureDirty::High,
                           test.frame);
    test.system.Invalidate(id, VirtualTextureRegion{}, VirtualTextureDirty::None, test.frame);
    test.system.Invalidate(id, RegionOf(1.5f, 0.0f, 2.0f, 1.0f), VirtualTextureDirty::High,
                           test.frame);
    test.Step();
    CHECK(test.targets.IsEmpty());
}

TEST(VirtualTextureSystemInvalidatesNonSquarePagesByTheirRealSpan) {
    Fixture test;
    // level 2에서 짧은 축의 페이지는 UV 0–2를 덮는다.
    const VirtualTextureId id = test.AddReady(DescOf(test.pool, 8, 2, 2));
    CHECK(test.system.Pool(test.pool)->LockedCount() == 2);
    test.system.Invalidate(id, RegionOf(0.6f, 0.9f, 0.7f, 0.95f), VirtualTextureDirty::Normal,
                           test.frame);
    test.Step();
    CHECK(test.targets.Size() == 1);
    CHECK(test.Targets(id, {2, 1, 0}));
}

TEST(VirtualTextureSystemDrawsHighDirtyFirstAndLeavesRoomForNewPages) {
    Fixture test;
    test.budget.pages = 8;
    const VirtualTextureId id = test.AddReady(DescOf(test.pool, 4, 4, 2));
    for (uint32 x = 0; x < 4; ++x) {
        test.Request(id, {0, x, 0});
    }

    test.Submit();
    test.Step();
    test.budget.pages = 2;
    test.system.Invalidate(id, RegionOf(0.05f, 0.05f, 0.1f, 0.1f), VirtualTextureDirty::Normal,
                           test.frame);
    test.system.Invalidate(id, RegionOf(0.8f, 0.05f, 0.9f, 0.1f), VirtualTextureDirty::High,
                           test.frame + 1);
    test.Request(id, {0, 2, 2});
    test.Submit();
    test.Step();
    // 하나는 새 페이지의 몫이다. 거친 페이지는 두 사각형에 다 닿으므로 High와 먼저 기다린 프레임을
    // 갖는다.
    REQUIRE(test.targets.Size() == 2);
    const VirtualTexturePage root{2, 0, 0};
    CHECK((test.targets[0].page == root));
    CHECK(test.Targets(id, {0, 2, 2}));
    CHECK(test.system.Statistics().dirty == 2);
    test.Step();
    REQUIRE(test.targets.Size() == 2);
    const VirtualTexturePage high{0, 3, 0};
    const VirtualTexturePage normal{0, 0, 0};
    CHECK((test.targets[0].page == high));
    CHECK((test.targets[1].page == normal));
}

TEST(VirtualTextureSystemDropsUnseenDirtyPagesButKeepsLockedOnes) {
    Fixture test;
    const VirtualTextureId id = test.AddReady(DescOf(test.pool, 4, 4, 2));
    test.Request(id, {0, 1, 1});
    test.Submit();
    test.Step();
    REQUIRE(test.Tile(id, {0, 1, 1}) != NoTile);
    for (uint32 step = 0; step < test.budget.dirtyKeepFrames; ++step) {
        test.Step();
    }

    test.system.Invalidate(id, VirtualTextureRegion{}, VirtualTextureDirty::Normal, test.frame);
    test.Step();
    CHECK(test.Tile(id, {0, 1, 1}) == NoTile);
    CHECK(test.system.Statistics().dropped == 1);
    CHECK(test.targets.Size() == 1);
    CHECK(test.Targets(id, {2, 0, 0}));
}

TEST(VirtualTextureSystemUsesLeftoverBudgetForContinuousUpdates) {
    Fixture test;
    test.budget.pages = 4;
    test.budget.continuousUpdates = 2;
    VirtualTextureDesc desc = DescOf(test.pool, 4, 4, 2);
    desc.continuousUpdate = true;
    const VirtualTextureId id = test.AddReady(desc);
    const auto touch = [&test, id]() noexcept {
        for (uint32 x = 0; x < 3; ++x) {
            test.Request(id, {0, x, 0});
        }

        test.Submit();
    };
    touch();
    test.Step();
    CHECK(test.system.Statistics().produced == 3);
    // 오래전에 그린 것부터 돈다. 잠근 페이지가 가장 오래되었다.
    touch();
    test.Step();
    REQUIRE(test.targets.Size() == 2);
    CHECK(test.Targets(id, {2, 0, 0}));
    touch();
    test.Step();
    CHECK(test.targets.Size() == 2);
    CHECK(!test.Targets(id, {2, 0, 0}));
    CHECK(test.system.Statistics().continuous == 2);
    // 예산을 다 쓰면 하지 않는다.
    test.budget.pages = 1;
    test.Request(id, {0, 3, 3});
    test.Submit();
    test.Step();
    CHECK(test.targets.Size() == 1);
    CHECK(test.Targets(id, {0, 3, 3}));
}

TEST(VirtualTextureSystemRedoesTheWorkOfAFailedGraph) {
    Fixture test;
    const VirtualTextureId id = test.Add(DescOf(test.pool, 4, 4, 2));
    test.Select();
    CHECK(test.targets.Size() == 1);
    test.system.Complete(SceneA, false);
    CHECK(!test.system.IsReady(id));
    CHECK(test.system.Pool(test.pool)->UsedCount() == 0);
    test.Step();
    CHECK(test.system.IsReady(id));

    test.Request(id, {0, 1, 1});
    test.Submit();
    test.system.Invalidate(id, VirtualTextureRegion{}, VirtualTextureDirty::High, 42);
    test.Select();
    CHECK(test.targets.Size() == 2);
    test.system.Complete(SceneA, false);
    // 새 페이지는 물리고 다시 그리기는 원래대로 기다린다.
    CHECK(test.Tile(id, {0, 1, 1}) == NoTile);
    const VirtualTextureTile& root = test.system.Pool(test.pool)->Tile(test.Tile(id, {2, 0, 0}));
    CHECK(root.dirty == VirtualTextureDirty::High);
    CHECK(root.dirtyFrame == 42);
    CHECK(test.system.IsReady(id));
    VirtualTexturePageTableEdits edits(test.allocator);
    CHECK(test.system.Pages(id)->BuildEdits(8, edits).IsOk());
    CHECK(edits.clear);
    test.Step();
    CHECK(test.Targets(id, {2, 0, 0}));
}

TEST(VirtualTextureSystemAllowsRemoveBeforeComplete) {
    Fixture test;
    const VirtualTextureId kept = test.Add(DescOf(test.pool, 4, 4, 2));
    const VirtualTextureId removed = test.Add(DescOf(test.pool, 4, 4, 2));
    test.Select();
    CHECK(test.targets.Size() == 2);
    test.system.Remove(removed);
    test.system.Complete(SceneA, false);
    CHECK(test.system.Pool(test.pool)->UsedCount() == 0);
    test.Step();
    CHECK(test.system.IsReady(kept));
    CHECK(test.system.Pool(test.pool)->UsedCount() == 1);
}

TEST(VirtualTextureSystemKeepsScenesApartInOneGraph) {
    Fixture test;
    const VirtualTextureId a = test.Add(DescOf(test.pool, 4, 4, 2, SceneA));
    const VirtualTextureId b = test.Add(DescOf(test.pool, 4, 4, 2, SceneB));
    test.Select(SceneA);
    CHECK(test.targets.Size() == 1);
    CHECK(test.Targets(a, {2, 0, 0}));
    CHECK(test.system.Update(SceneB, test.budget, test.frame, test.targets).IsOk());
    CHECK(test.targets.Size() == 1);
    CHECK(test.Targets(b, {2, 0, 0}));
    // 장면마다 결과를 따로 알린다.
    test.system.Complete(SceneA, true);
    CHECK(test.system.IsReady(a));
    CHECK(!test.system.IsReady(b));
    test.system.Complete(SceneB, false);
    CHECK(!test.system.IsReady(b));
    CHECK(test.Tile(a, {2, 0, 0}) != NoTile);
    CHECK(test.Tile(b, {2, 0, 0}) == NoTile);
    CHECK(test.system.Pool(test.pool)->UsedCount() == 1);
}

TEST(VirtualTextureSystemPreloadsUntilEveryPageIsThere) {
    Fixture test;
    const VirtualTextureId id = test.Add(DescOf(test.pool, 8, 8, 3));
    auto preload = test.system.Preload(id, RegionOf(0.0f, 0.0f, 0.4f, 0.2f), 0);
    REQUIRE(preload.IsOk());
    // 4 × 2 페이지다. 예산이 둘이므로 준비한 뒤 네 프레임이 걸린다.
    uint32 frames = 0;
    while (test.system.IsPreloading(preload.Value()) && frames < 20) {
        test.Step();
        ++frames;
    }

    CHECK(frames == 6);
    for (uint32 index = 0; index < 8; ++index) {
        CHECK(test.Tile(id, {0, index % 4, index / 4}) != NoTile);
    }

    CHECK(test.Tile(id, {0, 4, 0}) == NoTile);
    CHECK(test.system.Pages(id)->Count() == 9);
}

TEST(VirtualTextureSystemRefusesPreloadsThatCannotFinish) {
    // 쓸 타일 63개에서 잠근 하나를 뺀 62개다.
    Fixture test;
    const VirtualTextureId id = test.AddReady(DescOf(test.pool, 8, 8, 3));
    CHECK(test.system.Preload(id, VirtualTextureRegion{}, 0).Error() ==
          ErrorCode::CapacityExceeded);
    auto half = test.system.Preload(id, RegionOf(0.0f, 0.0f, 1.0f, 0.49f), 0);
    REQUIRE(half.IsOk());
    CHECK(test.system.Preload(id, RegionOf(0.0f, 0.51f, 1.0f, 1.0f), 0).Error() ==
          ErrorCode::CapacityExceeded);
    test.system.CancelPreload(half.Value());
    CHECK(!test.system.IsPreloading(half.Value()));
    CHECK(test.system.Preload(id, RegionOf(0.0f, 0.51f, 1.0f, 1.0f), 0).IsOk());
    CHECK(test.system.Preload(id, VirtualTextureRegion{}, 4).Error() == ErrorCode::InvalidArgument);
    CHECK(test.system.Preload(id, RegionOf(0.9f, 0.0f, 0.1f, 1.0f), 1).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(test.system.Preload(VirtualTextureId{}, VirtualTextureRegion{}, 1).Error() ==
          ErrorCode::StaleHandle);
}

TEST(VirtualTextureSystemSettlesAfterCleanFeedback) {
    Fixture test;
    CHECK(test.system.IsSettled(SceneA, 3));
    const VirtualTextureId id = test.Add(DescOf(test.pool, 4, 4, 2));
    CHECK(!test.system.IsSettled(SceneA, 0));
    test.Step();
    CHECK(test.system.IsSettled(SceneA, 0));
    CHECK(!test.system.IsSettled(SceneA, 1));
    test.Request(id, {0, 1, 1});
    test.Submit();
    CHECK(test.system.CleanFeedbackCount(SceneA) == 0);
    test.Step();
    test.Request(id, {0, 1, 1});
    test.Submit();
    test.Submit();
    CHECK(test.system.IsSettled(SceneA, 2));
    CHECK(!test.system.IsSettled(SceneA, 3));
    test.system.Invalidate(id, VirtualTextureRegion{}, VirtualTextureDirty::Normal, test.frame);
    CHECK(!test.system.IsSettled(SceneA, 2));
    test.Step();
    CHECK(test.system.IsSettled(SceneA, 2));
    auto preload = test.system.Preload(id, VirtualTextureRegion{}, 1);
    CHECK(preload.IsOk());
    CHECK(!test.system.IsSettled(SceneA, 2));
}

TEST(VirtualTextureSystemTablesStayCorrectUnderRandomLoad) {
    // 두 장면이 작은 풀 하나를 나눠 쓴다. 서로의 타일을 빼앗고, 그래프가 때때로 실패하고, 가상
    // 텍스처가 없어졌다가 다시 생긴다.
    struct Entry {
        VirtualTextureDesc desc;
        VirtualTextureId id;
        PageTable table;
    };
    Fixture test(6, 4);
    test.budget.pageFreeThreshold = 2;
    test.budget.dirtyKeepFrames = 3;
    test.budget.pages = 4;
    test.budget.lockedPages = 2;
    LcgFractionStream random(2027);
    const auto below = [&random](uint32 count) noexcept {
        return math::Min(static_cast<uint32>(random.NextFraction() * static_cast<float>(count)),
                         count - 1);
    };
    Array<Entry> entries(test.allocator);
    const auto add = [&test, &entries](const VirtualTextureDesc& desc) noexcept {
        const VirtualTextureId id = test.Add(desc);
        CHECK(entries
                  .TryEmplaceBack(Entry{
                      desc, id, PageTable(test.allocator, desc.columns, desc.rows, desc.maxLevel)})
                  .IsOk());
    };
    add(DescOf(test.pool, 16, 16, 4, SceneA));
    add(DescOf(test.pool, 16, 4, 3, SceneA));
    add(DescOf(test.pool, 8, 8, 3, SceneB));
    entries[2].desc.continuousUpdate = true;
    VirtualTexturePageTableEdits edits(test.allocator);
    uint32 evicted = 0;
    for (uint32 step = 0; step < 600; ++step) {
        const RenderSceneId scene = step % 3 == 2 ? SceneB : SceneA;
        if (step % 97 == 96) {
            Entry& entry = entries[below(3)];
            test.system.Remove(entry.id);
            entry.id = test.Add(entry.desc);
            entry.table =
                PageTable(test.allocator, entry.desc.columns, entry.desc.rows, entry.desc.maxLevel);
        }

        for (Entry& entry : entries) {
            if (entry.desc.scene != scene) {
                continue;
            }

            for (uint32 index = 0; index < 5; ++index) {
                const uint32 level = below(entry.desc.maxLevel + 1);
                test.Request(entry.id, {level, below(entry.table.Width(level)),
                                        below(entry.table.Height(level))});
            }

            if (below(4) == 0) {
                const float x = random.NextFraction();
                const float y = random.NextFraction();
                test.system.Invalidate(entry.id, RegionOf(x, y, x + 0.1f, y + 0.1f),
                                       VirtualTextureDirty::Normal, test.frame);
            }
        }

        test.Submit(scene);
        test.Select(scene);
        evicted += test.system.Statistics().evicted;
        const bool succeeded = below(8) != 0;
        for (Entry& entry : entries) {
            if (entry.desc.scene != scene) {
                continue;
            }

            const VirtualTexturePageMap& pages = *test.system.Pages(entry.id);
            REQUIRE(pages.BuildEdits(6, edits).IsOk());
            if (succeeded) {
                entry.table.Apply(edits);
                REQUIRE(entry.table.Matches(pages, 6));
            }
        }

        test.system.Complete(scene, succeeded);
        // 이은 페이지와 쓰는 타일이 하나씩 맞고, 준비된 것의 잠근 페이지는 늘 있다.
        const VirtualTexturePool& pool = *test.system.Pool(test.pool);
        usize mapped = 0;
        for (const Entry& entry : entries) {
            const VirtualTexturePageMap& pages = *test.system.Pages(entry.id);
            mapped += pages.Count();
            bool consistent = true;
            pages.ForEach([&](const VirtualTexturePage& page, uint32 tile) noexcept {
                consistent = consistent && tile != 0 && pool.Tile(tile).owner == entry.id &&
                             pool.Tile(tile).page == page &&
                             pool.Tile(tile).locked == (page.level == entry.desc.maxLevel);
            });
            CHECK(consistent);
            if (test.system.IsReady(entry.id)) {
                VirtualTexturePage found;
                CHECK(pages.FindNearest({0, entry.desc.columns - 1, entry.desc.rows - 1}, found) !=
                      NoTile);
            }
        }

        CHECK(mapped == pool.UsedCount());
    }

    CHECK(evicted > 100);
}
