#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/LcgFractionStream.h>
#include <Renderer/VirtualTextureProducer.h>
#include <Renderer/VirtualTextureSystem.h>
#include <TestSupport/NFailAllocator.h>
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

// 준비되지 않은 페이지를 정할 수 있는 생산자다. 시스템 시험은 그리지 않는다.
struct GatedProducer final : public VirtualTextureProducer {
    bool Prepare(const VirtualTexturePage& page) noexcept override {
        ++asked;
        return page.level < firstBlockedLevel && !(page == blocked);
    }

    Result<void> Produce(const VirtualTextureProduceContext&,
                         Span<const VirtualTexturePageTarget>) noexcept override {
        return Result<void>::Success();
    }

    // 이 level부터는 준비되지 않았다.
    uint32 firstBlockedLevel = VirtualTextureMaxLevel + 1;
    VirtualTexturePage blocked{VirtualTextureMaxLevel + 1, 0, 0};
    uint32 asked = 0;
};

// 시험마다 쓰는 시스템과 프레임이다.
struct Fixture {
    explicit Fixture(uint32 poolColumns = 8, uint32 poolRows = 8) noexcept
        : failing(allocator), system(failing), targets(allocator), cells(allocator) {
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
    // 시스템의 할당만 실패시킬 수 있다.
    test::NFailAllocator failing;
    VirtualTextureSystem system;
    VirtualTexturePoolId pool;
    VirtualTextureBudget budget;
    Array<VirtualTexturePageTarget> targets;
    Array<uint32> cells;
    uint64 frame = 100;
};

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
    CHECK(test.system.Add(DescOf(test.pool, 4, 4, 0), test.frame).Error() ==
          ErrorCode::InvalidArgument);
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

// 더 넓히는 비율은 축마다 그 level의 페이지 크기로 잰다.
TEST(VirtualTextureSystemWidensTheRegionByThePageMargin) {
    Fixture test;
    test.budget.pages = 16;
    const VirtualTextureId id = test.AddReady(DescOf(test.pool, 4, 4, 2));
    for (uint32 index = 0; index < 16; ++index) {
        test.Request(id, {0, index % 4, index / 4});
    }

    test.Submit();
    test.Step();
    REQUIRE(test.targets.Size() == 16);
    VirtualTextureRegion region = RegionOf(0.3f, 0.3f, 0.4f, 0.4f);
    region.pageMargin = Vec2(0.3f, 0.5f);
    test.system.Invalidate(id, region, VirtualTextureDirty::Normal, test.frame);
    test.Step();
    // 왼쪽 한 칸, 위와 아래 한 칸이 더 든다.
    CHECK(test.targets.Size() == 7);
    CHECK(test.Targets(id, {0, 0, 0}) && test.Targets(id, {0, 1, 0}));
    CHECK(test.Targets(id, {0, 0, 1}) && test.Targets(id, {0, 1, 1}));
    CHECK(test.Targets(id, {0, 0, 2}) && test.Targets(id, {0, 1, 2}));
    CHECK(test.Targets(id, {2, 0, 0}));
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

// 늘 갱신하는 타일을 다시 그리다 실패하면 반쯤 그린 내용일 수 있다. 차례를 기다리지 않고 다시
// 그린다.
TEST(VirtualTextureSystemRedrawsAFailedContinuousUpdate) {
    Fixture test;
    test.budget.continuousUpdates = 1;
    VirtualTextureDesc desc = DescOf(test.pool, 4, 4, 2);
    desc.continuousUpdate = true;
    const VirtualTextureId id = test.AddReady(desc);
    test.Select();
    REQUIRE((test.targets.Size() == 1 && test.system.Statistics().continuous == 1));
    test.system.Complete(SceneA, false);
    const VirtualTextureTile& root = test.system.Pool(test.pool)->Tile(test.Tile(id, {2, 0, 0}));
    CHECK((root.dirty == VirtualTextureDirty::Normal && root.dirtyFrame == test.frame));
    test.Step();
    CHECK((test.targets.Size() == 1 && test.system.Statistics().redrawn == 1));
    CHECK(root.dirty == VirtualTextureDirty::None);
}

// 덜 그린 페이지의 미리 부르기는 끝나지 않는다. 그래서 보이지 않아도 다시 그릴 때까지 남는다.
TEST(VirtualTextureSystemKeepsIncompletePagesOfAPreload) {
    Fixture test;
    test.budget.pages = 4;
    test.budget.dirtyKeepFrames = 2;
    const VirtualTextureId id = test.AddReady(DescOf(test.pool, 4, 4, 2));
    const auto preload = test.system.Preload(id, RegionOf(0.05f, 0.05f, 0.06f, 0.06f), 0);
    REQUIRE(preload.IsOk());
    const VirtualTexturePage page{0, 0, 0};
    test.Step();
    REQUIRE(test.Targets(id, page));
    test.system.SetIncomplete(id, page, true);
    for (uint32 step = 0; step < 20; ++step) {
        test.Step();
    }

    CHECK(test.system.IsPreloading(preload.Value()));
    // 물린 다시 그리기는 덜 그린 채로 되돌린다.
    test.system.InvalidatePage(id, page, VirtualTextureDirty::Normal, test.frame);
    test.Select();
    REQUIRE(test.Targets(id, page));
    test.system.SetIncomplete(id, page, false);
    test.system.Complete(SceneA, false);
    CHECK(test.system.Pool(test.pool)->Tile(test.Tile(id, page)).isIncomplete);

    test.Select();
    REQUIRE(test.Targets(id, page));
    test.system.SetIncomplete(id, page, false);
    test.system.Complete(SceneA, true);
    test.Step();
    CHECK(!test.system.IsPreloading(preload.Value()) && test.Tile(id, page) != NoTile);
    // 없는 페이지에는 아무 일도 없다.
    test.system.SetIncomplete(id, {0, 3, 3}, true);
    test.system.SetIncomplete(VirtualTextureId{}, page, true);
    CHECK(!test.system.Pool(test.pool)->Tile(test.Tile(id, page)).isIncomplete);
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
    CHECK(test.system.BuildEdits(id, edits).IsOk());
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

// 장면을 하나씩 끝까지 그리는 순서다. 뒤의 장면이 앞 장면의 오래된 타일을 가져가면, 앞 장면의
// 테이블은 이미 이 프레임의 것을 만들었으므로 다음 프레임에 그 페이지를 뺀다.
TEST(VirtualTextureSystemFixesTheTableOfAnEarlierSceneNextFrame) {
    // 쓸 타일 네 개다. 장면마다 하나는 잠근다.
    Fixture test(5, 1);
    test.budget.pages = 4;
    const VirtualTextureDesc desc = DescOf(test.pool, 4, 4, 2, SceneA);
    const VirtualTextureId a = test.AddReady(desc);
    const VirtualTextureId b = test.AddReady(DescOf(test.pool, 4, 4, 2, SceneB));
    test.Request(a, {1, 0, 0});
    test.Request(a, {1, 1, 0});
    test.Submit(SceneA);
    test.Step(SceneA);
    REQUIRE(test.system.Pool(test.pool)->UsedCount() == 4);

    PageTable table(test.allocator, desc.columns, desc.rows, desc.maxLevel);
    REQUIRE(table.IsReady());
    VirtualTexturePageTableEdits edits(test.allocator);
    test.system.RequestTableRebuild(a);
    REQUIRE(test.system.BuildEdits(a, edits).IsOk());
    table.Apply(edits);
    CHECK(table.Matches(*test.system.Pages(a), 5));
    for (uint32 step = 0; step < test.budget.pageFreeThreshold + 1; ++step) {
        test.Step(SceneA);
    }

    // 한 그래프다. A의 테이블을 만든 뒤에 B가 타일을 고른다.
    test.Request(b, {1, 0, 0});
    test.Request(b, {1, 1, 1});
    test.Submit(SceneB);
    test.Select(SceneA);
    CHECK(test.targets.IsEmpty() && !test.system.Pages(a)->HasChanges());
    CHECK(test.system.Update(SceneB, test.budget, test.frame, test.targets).IsOk());
    CHECK(test.targets.Size() == 2);
    CHECK(test.Tile(a, {1, 0, 0}) == NoTile && test.Tile(a, {1, 1, 0}) == NoTile);
    CHECK(!table.Matches(*test.system.Pages(a), 5));
    test.system.Complete(SceneA, true);
    test.system.Complete(SceneB, true);

    test.Select(SceneA);
    CHECK(test.system.Pages(a)->HasChanges());
    REQUIRE(test.system.BuildEdits(a, edits).IsOk());
    table.Apply(edits);
    CHECK(table.Matches(*test.system.Pages(a), 5));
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

// 실패한 프레임의 페이지는 세지 않는다.
TEST(VirtualTextureSystemCountsDrawnPages) {
    Fixture test;
    CHECK(test.system.DrawnPageCount(SceneA) == 0);
    const VirtualTextureId id = test.Add(DescOf(test.pool, 4, 4, 2));
    test.Step();
    const uint64 locked = test.system.DrawnPageCount(SceneA);
    CHECK(locked == test.targets.Size() && locked != 0);
    test.Step();
    CHECK(test.system.DrawnPageCount(SceneA) == locked);

    test.system.Invalidate(id, VirtualTextureRegion{}, VirtualTextureDirty::Normal, test.frame);
    test.Select();
    test.system.Complete(SceneA, false);
    CHECK(test.system.DrawnPageCount(SceneA) == locked);
    test.Step();
    CHECK(test.system.DrawnPageCount(SceneA) == 2 * locked);
    CHECK(test.system.DrawnPageCount(SceneB) == 0);
}

TEST(VirtualTextureSystemFinishesLocksAndPreloadsTogether) {
    // 미리 부르기가 풀을 거의 채운 뒤에 잠글 페이지가 많은 가상 텍스처를 더한다. 둘이 서로 자리를
    // 붙잡으면 어느 쪽도 끝나지 않는다.
    Fixture test;
    const VirtualTextureId first = test.AddReady(DescOf(test.pool, 8, 8, 3));
    auto preload = test.system.Preload(first, RegionOf(0.0f, 0.0f, 1.0f, 0.8f), 0);
    REQUIRE(preload.IsOk());
    for (uint32 step = 0; step < 20; ++step) {
        test.Step();
    }

    CHECK(test.system.Pool(test.pool)->UsedCount() == 41);
    const VirtualTextureId second = test.Add(DescOf(test.pool, 8, 4, 0));
    uint32 frames = 0;
    while ((test.system.IsPreloading(preload.Value()) || !test.system.IsReady(second)) &&
           frames < 200) {
        test.Step();
        ++frames;
    }

    CHECK(test.system.IsReady(second));
    CHECK(!test.system.IsPreloading(preload.Value()));
}

TEST(VirtualTextureSystemLocksPagesInABusyPool) {
    // 쓸 타일 7개를 모두 프레임마다 쓴다.
    Fixture test(8, 1);
    test.budget.pages = 8;
    const VirtualTextureId id = test.AddReady(DescOf(test.pool, 4, 4, 2));
    const auto touch = [&test, id]() noexcept {
        for (uint32 x = 0; x < 6; ++x) {
            test.Request(id, {0, x % 4, x / 4});
        }

        test.Submit();
    };
    touch();
    test.Step();
    REQUIRE(test.system.Pool(test.pool)->UsedCount() == 7);
    const VirtualTextureId added = test.Add(DescOf(test.pool, 1, 1, 0));
    touch();
    test.Step();
    CHECK(test.system.IsReady(added));
    // 다른 페이지는 최근에 쓴 타일을 빼앗지 못한다.
    CHECK(test.system.Statistics().rejected == 1);
}

TEST(VirtualTextureSystemPreloadsExactlyTheCoveredPages) {
    Fixture test;
    test.budget.pages = 64;
    const VirtualTextureId id = test.AddReady(DescOf(test.pool, 8, 8, 3));
    // 끝이 경계에 딱 맞으면 다음 열은 넣지 않는다.
    REQUIRE(test.system.Preload(id, RegionOf(0.0f, 0.0f, 0.5f, 0.25f), 0).IsOk());
    test.Step();
    CHECK(test.targets.Size() == 8);
    // 넓이가 없어도 놓인 페이지 하나를 부른다.
    REQUIRE(test.system.Preload(id, RegionOf(0.75f, 0.75f, 0.75f, 0.75f), 0).IsOk());
    test.Step();
    CHECK(test.targets.Size() == 1);
    CHECK(test.Targets(id, {0, 6, 6}));
    // 밖이다.
    CHECK(test.system.Preload(id, RegionOf(1.5f, 0.0f, 2.0f, 1.0f), 0).Error() ==
          ErrorCode::InvalidArgument);
    // 가장 거친 level은 이미 잠겨 있다.
    auto locked = test.system.Preload(id, VirtualTextureRegion{}, 3);
    REQUIRE(locked.IsOk());
    test.Step();
    CHECK(test.targets.IsEmpty());
    CHECK(!test.system.IsPreloading(locked.Value()));
}

TEST(VirtualTextureSystemRedrawsUnseenPagesOfAWaitingPreload) {
    Fixture test;
    test.budget.pages = 1;
    const VirtualTextureId id = test.AddReady(DescOf(test.pool, 8, 8, 3));
    REQUIRE(test.system.Preload(id, RegionOf(0.0f, 0.0f, 1.0f, 0.5f), 0).IsOk());
    for (uint32 step = 0; step < 15; ++step) {
        test.Step();
    }

    // 첫 페이지는 오래 쓰지 않았지만 미리 부르기가 아직 기다린다.
    REQUIRE(test.Tile(id, {0, 0, 0}) != NoTile);
    test.system.Invalidate(id, RegionOf(0.05f, 0.05f, 0.06f, 0.06f), VirtualTextureDirty::High,
                           test.frame);
    test.Step();
    test.Step();
    CHECK(test.Tile(id, {0, 0, 0}) != NoTile);
    CHECK(test.system.Pool(test.pool)->DirtyCount() == 0);
}

TEST(VirtualTextureSystemGivesUnusedBudgetBackToRedraws) {
    // 쓸 타일 7개가 모두 최근에 쓰여 새 페이지의 자리가 없다.
    Fixture test(8, 1);
    test.budget.pages = 8;
    const VirtualTextureId id = test.AddReady(DescOf(test.pool, 4, 4, 2));
    for (uint32 x = 0; x < 6; ++x) {
        test.Request(id, {0, x % 4, x / 4});
    }

    test.Submit();
    test.Step();
    test.budget.pages = 2;
    test.system.Invalidate(id, VirtualTextureRegion{}, VirtualTextureDirty::Normal, test.frame);
    for (uint32 x = 0; x < 4; ++x) {
        test.Request(id, {0, x, 3});
    }

    test.Submit();
    test.Step();
    CHECK(test.system.Statistics().rejected == 4);
    CHECK(test.system.Statistics().redrawn == 2);
    CHECK(test.system.Statistics().dirty == 5);
}

TEST(VirtualTextureSystemWithOnePageBudgetRedrawsFirst) {
    Fixture test;
    const VirtualTextureId id = test.AddReady(DescOf(test.pool, 4, 4, 2));
    test.budget.pages = 1;
    test.system.Invalidate(id, VirtualTextureRegion{}, VirtualTextureDirty::Normal, test.frame);
    test.Request(id, {0, 1, 1});
    test.Submit();
    test.Step();
    REQUIRE(test.targets.Size() == 1);
    CHECK(test.Targets(id, {2, 0, 0}));
}

TEST(VirtualTextureSystemRedrawsTheLongestWaitingFirst) {
    Fixture test;
    test.budget.pages = 8;
    const VirtualTextureId id = test.AddReady(DescOf(test.pool, 4, 4, 0));
    test.Step();
    test.Step();
    test.budget.pages = 1;
    // 뒤쪽 타일이 먼저 기다렸다.
    test.system.Invalidate(id, RegionOf(0.9f, 0.9f, 0.95f, 0.95f), VirtualTextureDirty::Normal, 10);
    test.system.Invalidate(id, RegionOf(0.1f, 0.1f, 0.15f, 0.15f), VirtualTextureDirty::Normal, 11);
    test.Step();
    CHECK(test.Targets(id, {0, 3, 3}));
    test.Step();
    CHECK(test.Targets(id, {0, 0, 0}));
}

TEST(VirtualTextureSystemKeepsDirtyPagesForExactlyTheConfiguredFrames) {
    Fixture test;
    const VirtualTextureId id = test.AddReady(DescOf(test.pool, 4, 4, 2));
    test.Request(id, {0, 1, 1});
    test.Submit();
    test.Step();
    const uint64 used = test.frame;
    while (test.frame + 1 < used + test.budget.dirtyKeepFrames) {
        test.Step();
    }

    // 딱 8프레임째에는 아직 다시 그린다.
    test.system.Invalidate(id, VirtualTextureRegion{}, VirtualTextureDirty::Normal, test.frame);
    test.Step();
    CHECK(test.Targets(id, {0, 1, 1}));
    test.system.Invalidate(id, VirtualTextureRegion{}, VirtualTextureDirty::Normal, test.frame);
    test.Step();
    CHECK(test.Tile(id, {0, 1, 1}) == NoTile);
}

TEST(VirtualTextureSystemCountsCleanFeedbackAgainAfterLosingAPage) {
    Fixture test;
    const VirtualTextureId id = test.AddReady(DescOf(test.pool, 4, 4, 2));
    test.Request(id, {0, 1, 1});
    test.Submit();
    test.Step();
    for (uint32 step = 0; step < 10; ++step) {
        test.Submit();
        test.Step();
    }

    CHECK(test.system.IsSettled(SceneA, 10));
    // 드물게 적히는 페이지가 풀렸다. 다시 물어봐야 안다.
    test.system.Invalidate(id, VirtualTextureRegion{}, VirtualTextureDirty::Normal, test.frame);
    test.Step();
    CHECK(test.system.Statistics().dropped == 1);
    CHECK(test.system.CleanFeedbackCount(SceneA) == 0);
    // 카메라를 옮긴 뒤에는 그 전에 그린 판을 세지 않는다.
    test.Submit();
    CHECK(test.system.CleanFeedbackCount(SceneA) == 1);
    test.system.RestartCleanFeedback(SceneA, test.frame + 1);
    CHECK(test.system.CleanFeedbackCount(SceneA) == 0);
    test.Submit();
    CHECK(test.system.CleanFeedbackCount(SceneA) == 0);
    test.Step();
    test.Submit();
    CHECK(test.system.CleanFeedbackCount(SceneA) == 1);
}

TEST(VirtualTextureSystemKeepsChangesMadeAfterTheEditsWereBuilt) {
    Fixture test;
    const VirtualTextureId id = test.Add(DescOf(test.pool, 4, 4, 2));
    VirtualTexturePageTableEdits edits(test.allocator);
    test.Select();
    REQUIRE(test.system.BuildEdits(id, edits).IsOk());
    // 테이블 텍스처를 그 사이에 새로 만들었다.
    test.system.RequestTableRebuild(id);
    test.system.Complete(SceneA, true);
    CHECK(test.system.Pages(id)->HasChanges());
    test.Select();
    REQUIRE(test.system.BuildEdits(id, edits).IsOk());
    CHECK(edits.clear);
    test.system.Complete(SceneA, true);
    CHECK(!test.system.Pages(id)->HasChanges());
    CHECK(test.system.BuildEdits(VirtualTextureId{}, edits).Error() == ErrorCode::StaleHandle);
}

TEST(VirtualTextureSystemWaitsForLockedPagesToBeReady) {
    Fixture test;
    GatedProducer producer;
    producer.blocked = {1, 2, 1};
    VirtualTextureDesc desc = DescOf(test.pool, 8, 8, 1);
    desc.producer = &producer;
    test.budget.lockedPages = 16;
    const VirtualTextureId id = test.Add(desc);
    test.Step();
    // 준비된 것은 모두 만들고 하나를 기다린다.
    CHECK(test.targets.Size() == 15);
    CHECK(test.system.Statistics().pending == 1);
    CHECK(!test.system.IsReady(id));
    CHECK(test.Tile(id, {1, 2, 1}) == NoTile);
    CHECK(!test.system.IsSettled(SceneA, 0));
    producer.blocked = {VirtualTextureMaxLevel + 1, 0, 0};
    test.Step();
    CHECK(test.targets.Size() == 1);
    CHECK(test.Targets(id, {1, 2, 1}));
    CHECK(test.system.IsReady(id));
}

TEST(VirtualTextureSystemPendingLockedPagesLeaveTheBudgetToOthers) {
    Fixture test;
    GatedProducer producer;
    producer.blocked = {1, 0, 0};
    VirtualTextureDesc desc = DescOf(test.pool, 4, 4, 1);
    desc.producer = &producer;
    test.budget.lockedPages = 1;
    const VirtualTextureId id = test.Add(desc);
    test.Step();
    // 첫 페이지가 준비되지 않아도 하나를 만든다.
    CHECK(test.targets.Size() == 1);
    CHECK(test.Targets(id, {1, 1, 0}));
}

TEST(VirtualTextureSystemPendingPagesKeepTilesAndBudget) {
    Fixture test(4, 4);
    GatedProducer producer;
    test.budget.pages = 1;
    test.budget.pageFreeThreshold = 0;
    VirtualTextureDesc desc = DescOf(test.pool, 8, 8, 3);
    desc.producer = &producer;
    const VirtualTextureId id = test.AddReady(desc);
    // 풀을 가득 채운다: 쓸 타일 열다섯 가운데 하나는 잠겼다.
    for (uint32 index = 0; index < 14; ++index) {
        test.Request(id, {1, index % 4, index / 4});
        test.Submit();
        test.Step();
        REQUIRE((test.Tile(id, {1, index % 4, index / 4}) != NoTile));
    }

    REQUIRE(test.system.Pool(test.pool)->UsedCount() == 15);
    producer.blocked = {1, 2, 3};
    test.Request(id, {1, 2, 3}, 9);
    test.Submit();
    test.Step();
    // 자리를 내주려고 뺀 타일이 없다.
    CHECK(test.targets.IsEmpty());
    CHECK(test.system.Statistics().pending == 1);
    CHECK(test.system.Statistics().evicted == 0);
    CHECK(test.system.Statistics().missing == 1);
    CHECK(test.system.Pool(test.pool)->UsedCount() == 15);
    CHECK(test.system.CleanFeedbackCount(SceneA) == 0);
    // 많이 원한 것이 준비되지 않았으면 다음 것이 예산을 쓴다.
    test.Request(id, {1, 2, 3}, 9);
    test.Request(id, {1, 3, 3}, 1);
    test.Submit();
    test.Step();
    CHECK(test.targets.Size() == 1);
    CHECK(test.Targets(id, {1, 3, 3}));
}

TEST(VirtualTextureSystemPendingRedrawsKeepTheOldContent) {
    Fixture test;
    GatedProducer producer;
    test.budget.pages = 4;
    VirtualTextureDesc desc = DescOf(test.pool, 8, 8, 3);
    desc.producer = &producer;
    const VirtualTextureId id = test.AddReady(desc);
    const auto touch = [&]() noexcept {
        test.Request(id, {1, 0, 0});
        test.Request(id, {1, 1, 0});
        test.Submit();
        test.Step();
    };
    touch();
    const uint32 tile = test.Tile(id, {1, 0, 0});
    REQUIRE(tile != NoTile);
    producer.blocked = {1, 0, 0};
    test.system.Invalidate(id, RegionOf(0.0f, 0.0f, 0.5f, 0.2f), VirtualTextureDirty::Normal,
                           test.frame);
    // 보존 프레임보다 오래 기다려도, 보이는 동안에는 옛 타일을 둔다.
    for (uint32 step = 0; step < test.budget.dirtyKeepFrames + 4; ++step) {
        touch();
        CHECK(!test.Targets(id, {1, 0, 0}));
        CHECK(test.system.Statistics().pending == 1);
        CHECK(test.Tile(id, {1, 0, 0}) == tile);
    }

    CHECK(test.system.Pool(test.pool)->Tile(tile).dirty == VirtualTextureDirty::Normal);
    producer.blocked = {VirtualTextureMaxLevel + 1, 0, 0};
    touch();
    CHECK(test.Targets(id, {1, 0, 0}));
    CHECK(test.system.Pool(test.pool)->Tile(tile).dirty == VirtualTextureDirty::None);
}

TEST(VirtualTextureSystemContinuousUpdatesSkipPendingPages) {
    Fixture test;
    GatedProducer producer;
    test.budget.pages = 2;
    test.budget.continuousUpdates = 1;
    VirtualTextureDesc desc = DescOf(test.pool, 2, 2, 0);
    desc.producer = &producer;
    desc.continuousUpdate = true;
    const VirtualTextureId id = test.AddReady(desc);
    producer.blocked = {0, 0, 0};
    uint32 others = 0;
    for (uint32 step = 0; step < 6; ++step) {
        test.Request(id, {0, 0, 0});
        test.Request(id, {0, 1, 0});
        test.Submit();
        test.Step();
        CHECK(!test.Targets(id, {0, 0, 0}));
        others += static_cast<uint32>(test.targets.Size());
    }

    CHECK(others == 6);
}

TEST(VirtualTextureSystemPreloadsWaitForTheProducer) {
    Fixture test;
    GatedProducer producer;
    test.budget.pages = 8;
    VirtualTextureDesc desc = DescOf(test.pool, 8, 8, 3);
    desc.producer = &producer;
    const VirtualTextureId id = test.AddReady(desc);
    producer.blocked = {1, 1, 1};
    const auto preload = test.system.Preload(id, RegionOf(0.0f, 0.0f, 0.5f, 0.5f), 1);
    REQUIRE(preload.IsOk());
    test.Step();
    CHECK(test.targets.Size() == 3);
    test.Step();
    CHECK(test.system.IsPreloading(preload.Value()));
    producer.blocked = {VirtualTextureMaxLevel + 1, 0, 0};
    test.Step();
    CHECK(test.Targets(id, {1, 1, 1}));
    // 만든 것은 다음 프레임에 있음으로 보인다.
    test.Step();
    CHECK(!test.system.IsPreloading(preload.Value()));
}

TEST(VirtualTextureSystemResetPoolStartsOver) {
    Fixture test;
    test.budget.pages = 8;
    const VirtualTextureId id = test.AddReady(DescOf(test.pool, 8, 8, 3));
    auto otherPool = test.system.AddPool(8, 8);
    REQUIRE(otherPool.IsOk());
    const VirtualTextureId other = test.AddReady(DescOf(otherPool.Value(), 8, 8, 3));
    test.Request(id, {1, 2, 3});
    test.Submit();
    test.Step();
    test.Submit();
    REQUIRE(test.system.CleanFeedbackCount(SceneA) == 1);
    REQUIRE(test.system.Pages(id)->Count() == 2);

    REQUIRE(test.system.ResetPool(test.pool, 4, 6).IsOk());
    CHECK(test.system.Pool(test.pool)->Capacity() == 23);
    CHECK(test.system.Pool(test.pool)->UsedCount() == 0);
    CHECK(test.system.Pages(id)->Count() == 0);
    CHECK(test.system.Pages(id)->HasChanges());
    CHECK(!test.system.IsReady(id));
    CHECK(test.system.CleanFeedbackCount(SceneA) == 0);
    // 다른 풀은 그대로다.
    CHECK(test.system.IsReady(other));
    CHECK(test.system.Pages(other)->Count() == 1);

    test.Select();
    CHECK(test.Targets(id, {3, 0, 0}));
    VirtualTexturePageTableEdits edits(test.allocator);
    REQUIRE(test.system.BuildEdits(id, edits).IsOk());
    CHECK(edits.clear);
    CHECK(edits.edits.Size() == 1);
    test.system.Complete(SceneA, true);
    CHECK(test.system.IsReady(id));
}

TEST(VirtualTextureSystemRefusedResetPoolChangesNothing) {
    Fixture test;
    // level 1에 4 × 4 페이지를 잠근다.
    const VirtualTextureId id = test.AddReady(DescOf(test.pool, 8, 8, 1));
    CHECK(test.system.ResetPool(VirtualTexturePoolId{}, 4, 4).Error() == ErrorCode::StaleHandle);
    CHECK(test.system.ResetPool(test.pool, 0, 4).Error() == ErrorCode::InvalidArgument);
    // 잠글 페이지 열여섯이 쓸 타일 열다섯에 들어가지 않는다.
    CHECK(test.system.ResetPool(test.pool, 4, 4).Error() == ErrorCode::InvalidArgument);
    test.Request(id, {0, 1, 1});
    test.Submit();
    test.Select();
    REQUIRE(!test.targets.IsEmpty());
    CHECK(test.system.ResetPool(test.pool, 8, 8).Error() == ErrorCode::Busy);
    test.system.Complete(SceneA, true);
    test.failing.FailOnAttempt(1);
    CHECK(test.system.ResetPool(test.pool, 9, 9).Error() == ErrorCode::OutOfMemory);
    test.failing.DisableFailure();
    CHECK(test.system.IsReady(id));
    CHECK(test.system.Pages(id)->Count() == 17);
    CHECK(test.system.Pool(test.pool)->Capacity() == 63);
}

struct LoadTexture {
    VirtualTextureDesc desc;
    VirtualTextureId id;
    PageTable table;
};

// 타일에 실제로 그려진 것이다. 그래프가 성공할 때만 바뀐다.
struct TileContent {
    VirtualTextureId texture;
    VirtualTexturePage page;
};

// 두 장면이 작은 풀 하나를 나눠 쓰는 임의의 부하다. 서로의 타일을 빼앗고, 두 장면을 한 그래프에서
// 그리기도 하고, 그래프가 때때로 실패하고, 가상 텍스처가 없어졌다가 다시 생긴다. failAttempt가 0이
// 아니면 시스템의 그 번째 할당이 실패한다. 실패한 할당이 있었는지를 돌려준다.
bool RunLoad(uint32 seed, uint32 steps, uint64 failAttempt, uint32& evicted) noexcept {
    constexpr uint32 PoolColumns = 6;
    constexpr uint32 TextureCount = 3;
    Fixture test(PoolColumns, 4);
    test.budget.pageFreeThreshold = 2;
    test.budget.dirtyKeepFrames = 3;
    test.budget.pages = 4;
    test.budget.lockedPages = 2;
    LcgFractionStream random(seed);
    const auto below = [&random](uint32 count) noexcept {
        return math::Min(static_cast<uint32>(random.NextFraction() * static_cast<float>(count)),
                         count - 1);
    };
    SystemAllocator& allocator = test.allocator;
    VirtualTextureDesc descs[TextureCount] = {DescOf(test.pool, 16, 16, 4, SceneA),
                                              DescOf(test.pool, 16, 4, 3, SceneA),
                                              DescOf(test.pool, 8, 8, 3, SceneB)};
    descs[2].continuousUpdate = true;
    Array<LoadTexture> textures(allocator);
    for (const VirtualTextureDesc& desc : descs) {
        const auto added = textures.TryEmplaceBack(
            LoadTexture{desc, VirtualTextureId{},
                        PageTable(allocator, desc.columns, desc.rows, desc.maxLevel)});
        CHECK(added.IsOk());
    }

    TileContent contents[PoolColumns * 4];
    Array<VirtualTexturePageTarget> drawn(allocator);
    VirtualTexturePageTableEdits edits(allocator);
    evicted = 0;
    if (failAttempt != 0) {
        test.failing.FailOnAttempt(failAttempt);
    }

    for (uint32 step = 0; step < steps; ++step) {
        ++test.frame;
        const uint32 kind = step % 4;
        const bool draws[2] = {kind != 2, kind >= 2};
        const RenderSceneId scenes[2] = {SceneA, SceneB};
        if (step % 97 == 96) {
            LoadTexture& entry = textures[below(TextureCount)];
            test.system.Remove(entry.id);
            entry.id = VirtualTextureId{};
        }

        for (LoadTexture& entry : textures) {
            if (test.system.Contains(entry.id)) {
                continue;
            }

            // 앞에서 할당이 실패했으면 다시 더한다.
            if (auto added = test.system.Add(entry.desc, test.frame); added) {
                entry.id = added.Value();
                entry.table =
                    PageTable(allocator, entry.desc.columns, entry.desc.rows, entry.desc.maxLevel);
            }
        }

        bool succeeded = below(8) != 0;
        drawn.Clear();
        for (uint32 scene = 0; scene < 2; ++scene) {
            if (!draws[scene]) {
                continue;
            }

            for (LoadTexture& entry : textures) {
                if (entry.desc.scene != scenes[scene] || !test.system.Contains(entry.id)) {
                    continue;
                }

                for (uint32 index = 0; index < 5; ++index) {
                    const uint32 level = below(entry.desc.maxLevel + 1);
                    test.Request(entry.id, {level, below(entry.table.Width(level)),
                                            below(entry.table.Height(level))});
                }

                const float x = random.NextFraction();
                const float y = random.NextFraction();
                if (below(4) == 0) {
                    test.system.Invalidate(entry.id, RegionOf(x, y, x + 0.1f, y + 0.1f),
                                           VirtualTextureDirty::Normal, test.frame);
                }

                if (below(30) == 0) {
                    (void)test.system.Preload(entry.id, RegionOf(x, y, x + 0.2f, y + 0.2f), 1);
                }
            }

            (void)test.system.AddFeedback(scenes[scene], test.cells.View(), test.frame);
            test.cells.Clear();
            // 실패해도 아래의 테이블 고치기와 Complete는 그대로 한다.
            const bool updated =
                test.system.Update(scenes[scene], test.budget, test.frame, test.targets).IsOk();
            CHECK(updated || test.targets.IsEmpty());
            evicted += test.system.Statistics().evicted;
            CHECK(drawn.TryAppend(test.targets.View()).IsOk());
        }

        for (uint32 pass = 0; pass < 2; ++pass) {
            for (LoadTexture& entry : textures) {
                const bool isB = entry.desc.scene == SceneB;
                if (!draws[isB ? 1 : 0] || !test.system.Contains(entry.id)) {
                    continue;
                }

                // 모두 만들어진 뒤에야 그래프가 돈다.
                if (pass == 0) {
                    succeeded = test.system.BuildEdits(entry.id, edits).IsOk() && succeeded;
                } else if (succeeded) {
                    CHECK(test.system.BuildEdits(entry.id, edits).IsOk());
                    entry.table.Apply(edits);
                }
            }
        }

        if (succeeded) {
            bool written[PoolColumns * 4] = {};
            for (const VirtualTexturePageTarget& target : drawn) {
                CHECK(!written[target.tile]);
                written[target.tile] = true;
                contents[target.tile] = TileContent{target.texture, target.page};
            }
        }

        // 이은 페이지와 쓰는 타일이 하나씩 맞고, 그린 장면의 테이블이 자기 내용이 든 타일만
        // 가리킨다.
        const VirtualTexturePool& pool = *test.system.Pool(test.pool);
        usize mapped = 0;
        for (LoadTexture& entry : textures) {
            if (!test.system.Contains(entry.id)) {
                continue;
            }

            const VirtualTexturePageMap& pages = *test.system.Pages(entry.id);
            const bool checked = succeeded && draws[entry.desc.scene == SceneB ? 1 : 0];
            mapped += pages.Count();
            bool consistent = true;
            pages.ForEach([&](const VirtualTexturePage& page, uint32 tile) noexcept {
                consistent = consistent && tile != 0 && pool.Tile(tile).owner == entry.id &&
                             pool.Tile(tile).page == page &&
                             pool.Tile(tile).locked == (page.level == entry.desc.maxLevel);
                consistent = consistent && (!checked || (contents[tile].texture == entry.id &&
                                                         contents[tile].page == page));
            });
            CHECK(consistent);
            CHECK(!checked || entry.table.Matches(pages, PoolColumns));
            if (test.system.IsReady(entry.id)) {
                VirtualTexturePage found;
                CHECK(pages.FindNearest({0, entry.desc.columns - 1, entry.desc.rows - 1}, found) !=
                      NoTile);
            }
        }

        CHECK(mapped == pool.UsedCount());
        for (uint32 scene = 0; scene < 2; ++scene) {
            if (draws[scene]) {
                test.system.Complete(scenes[scene], succeeded);
            }
        }
    }

    const bool failed = failAttempt != 0 && test.failing.Attempts() >= failAttempt;
    test.failing.DisableFailure();
    // 실패가 지나간 뒤에는 모두 준비된다.
    for (const LoadTexture& entry : textures) {
        CHECK(test.system.IsReady(entry.id));
    }

    return failed;
}

TEST(VirtualTextureSystemTablesStayCorrectUnderRandomLoad) {
    uint32 evicted = 0;
    CHECK(!RunLoad(2027, 800, 0, evicted));
    CHECK(evicted > 100);
}

TEST(VirtualTextureSystemSurvivesEveryAllocationFailure) {
    // 할당 하나씩을 차례로 실패시킨다. 처음 몇 프레임에 작업 자리가 다 자라므로 짧은 부하면 된다.
    uint64 attempt = 1;
    uint32 evicted = 0;
    while (attempt < 2000 && RunLoad(7, 60, attempt, evicted)) {
        ++attempt;
    }

    // 실패할 할당이 더 없을 때까지 돌았다.
    CHECK(attempt > 20);
    CHECK(attempt < 2000);
}

// 이웃과 다른 level은 그대로 두고 그 페이지만 다시 그린다.
TEST(VirtualTextureSystemInvalidatesASinglePage) {
    Fixture fixture;
    const VirtualTextureId texture = fixture.AddReady(DescOf(fixture.pool, 4, 4, 0));
    const VirtualTexturePage page{0, 2, 1};
    fixture.system.InvalidatePage(texture, page, VirtualTextureDirty::None, fixture.frame);
    fixture.system.InvalidatePage(texture, VirtualTexturePage{0, 7, 7}, VirtualTextureDirty::Normal,
                                  fixture.frame);
    fixture.system.InvalidatePage(VirtualTextureId{SlotHandle{9, 1}}, page,
                                  VirtualTextureDirty::Normal, fixture.frame);
    fixture.Step();
    CHECK(fixture.targets.IsEmpty());
    fixture.system.InvalidatePage(texture, page, VirtualTextureDirty::Normal, fixture.frame);
    CHECK(!fixture.system.IsSettled(SceneA, 0));
    fixture.Step();
    CHECK(fixture.targets.Size() == 1 && fixture.Targets(texture, page));
}

} // namespace virtual_texture_system_tests_file
