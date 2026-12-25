#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <SpatialIndex/BoundsGrid2.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 2D 균일 격자 시험이다(Docs/Design/SpatialIndex.ko.md 5.3절). 정답은 모든 대상과의 겹침 전수
// 검사다.

using namespace rocks;

namespace bounds_grid_tests_file {

using namespace rocks::spatial;

namespace {

using Box = Box2<double>;

struct GridModelItem {
    BoundsGridHandle handle;
    Box bounds;
    uint64 userValue = 0;
    uint32 hits = 0;
};

BoundsGrid2 MakeGrid(const BoundsGridConfig& config, Allocator& allocator) noexcept {
    auto made = BoundsGrid2::TryCreate(config, allocator);
    if (!made) {
        platform::Fatal("BoundsGrid2 test configuration was rejected");
    }

    return Move(made.Value());
}

// [0, 1) 난수다.
double Unit(RandomStream& random) noexcept {
    return static_cast<double>(random.NextUInt32()) / 4294967296.0;
}

Box RandomBox(RandomStream& random, double span, double size) noexcept {
    const Vector2<double> at{(Unit(random) - 0.5) * span, (Unit(random) - 0.5) * span};
    return {at, at + Vector2<double>{Unit(random) * size, Unit(random) * size}};
}

// 격자의 질의 결과가 전수 검사와 같은지다(빠짐·겹쳐 내기·남의 값 없음).
bool QueryMatches(const BoundsGrid2& grid, Array<GridModelItem>& model, const Box& area) noexcept {
    for (GridModelItem& item : model) {
        item.hits = 0;
    }

    uint32 unknown = 0;
    auto queried = grid.Query(area, [&](const BoundsGridHit& hit) noexcept {
        bool known = false;
        for (GridModelItem& item : model) {
            if (item.handle == hit.handle) {
                known = item.userValue == hit.userValue && item.bounds == hit.bounds;
                ++item.hits;
            }
        }

        unknown += known ? 0 : 1;
        return QueryControl::Continue;
    });
    if (!queried || unknown != 0 || queried.Value().stopped) {
        return false;
    }

    uint32 expected = 0;
    for (const GridModelItem& item : model) {
        const uint32 hits = item.bounds.Overlaps(area) ? 1 : 0;
        expected += hits;
        if (item.hits != hits) {
            return false;
        }
    }

    return queried.Value().visited == expected;
}

} // namespace

TEST(BoundsGrid2_RejectsBadConfigAndInput) {
    SystemAllocator allocator;
    constexpr double Infinity = NumericLimits<double>::Max() * 2.0;
    const BoundsGridConfig bad[] = {
        {.cellSize = 0.0}, {.cellSize = -1.0}, {.cellSize = Infinity}, {.maxCellsPerItem = 0}};
    for (const BoundsGridConfig& config : bad) {
        CHECK(BoundsGrid2::TryCreate(config, allocator).Error() == ErrorCode::InvalidArgument);
    }

    BoundsGrid2 grid = MakeGrid({}, allocator);
    const Box flipped({1.0, 0.0}, {0.0, 1.0});
    const Box unbounded({0.0, 0.0}, {Infinity, 1.0});
    const Box plain({0.0, 0.0}, {1.0, 1.0});
    CHECK(grid.TryAdd(flipped, 1).Error() == ErrorCode::InvalidArgument);
    CHECK(grid.TryAdd(unbounded, 1).Error() == ErrorCode::InvalidArgument);
    auto handle = grid.TryAdd(plain, 1);
    REQUIRE(handle);
    CHECK(grid.TryUpdateBounds(handle.Value(), flipped).Error() == ErrorCode::InvalidArgument);
    CHECK(grid.Find(handle.Value())->bounds == plain);
    const auto ignore = [](const BoundsGridHit&) noexcept { return QueryControl::Continue; };
    CHECK(grid.Query(flipped, ignore).Error() == ErrorCode::InvalidArgument);

    CHECK(grid.TryRemove({}).Error() == ErrorCode::InvalidArgument);
    CHECK(grid.TryUpdateBounds({}, plain).Error() == ErrorCode::InvalidArgument);
    REQUIRE(grid.TryRemove(handle.Value()));
    CHECK(grid.TryRemove(handle.Value()).Error() == ErrorCode::StaleHandle);
    CHECK(grid.TryUpdateBounds(handle.Value(), plain).Error() == ErrorCode::StaleHandle);
    CHECK(!grid.IsValid(handle.Value()) && !grid.Find(handle.Value()));
    CHECK(grid.ItemCount() == 0 && grid.IsConsistent());
}

// 경계 접촉은 겹침이고, 셀 경계에 놓인 대상과 크기 0인 대상·질의도 찾는다.
TEST(BoundsGrid2_TouchingAndPoints) {
    SystemAllocator allocator;
    BoundsGrid2 grid = MakeGrid({.cellSize = 10.0}, allocator);
    Array<GridModelItem> model(allocator);
    const Box boxes[] = {Box({0.0, 0.0}, {10.0, 10.0}), Box({10.0, 10.0}, {20.0, 20.0}),
                         Box({-10.0, -10.0}, {0.0, 0.0}), Box({5.0, 5.0}, {5.0, 5.0}),
                         Box({-0.5, 9.5}, {30.5, 10.5})};
    for (const Box& box : boxes) {
        auto handle = grid.TryAdd(box, model.Size() + 100);
        REQUIRE(handle);
        REQUIRE(model.TryPushBack({handle.Value(), box, model.Size() + 100}));
    }

    const Box areas[] = {Box({10.0, 10.0}, {10.0, 10.0}),   Box({0.0, 0.0}, {0.0, 0.0}),
                         Box({5.0, 5.0}, {5.0, 5.0}),       Box({20.0, 20.0}, {25.0, 25.0}),
                         Box({20.01, 20.01}, {25.0, 25.0}), Box({-100.0, -100.0}, {100.0, 100.0})};
    for (const Box& area : areas) {
        CHECK(QueryMatches(grid, model, area));
    }

    CHECK(grid.IsConsistent());
}

// 무작위 추가·이동·삭제 뒤에도 질의가 전수 검사와 같다. 큰 대상과 넓은 질의가 섞인다.
TEST(BoundsGrid2_RandomSequenceMatchesBruteForce) {
    SystemAllocator allocator;
    BoundsGrid2 grid = MakeGrid({.cellSize = 100.0, .maxCellsPerItem = 9}, allocator);
    Array<GridModelItem> model(allocator);
    RandomStream random(0x6D1DD1E5);
    constexpr double Span = 4000.0;
    for (uint32 step = 0; step < 3000; ++step) {
        const uint32 action = random.NextUInt32() % 10;
        // 열에 하나는 여러 셀을 덮는 큰 상자다.
        const Box box = RandomBox(random, Span, random.NextUInt32() % 10 == 0 ? 900.0 : 120.0);
        if (model.IsEmpty() || (action < 4 && model.Size() < 200)) {
            auto handle = grid.TryAdd(box, step);
            REQUIRE(handle);
            REQUIRE(model.TryPushBack({handle.Value(), box, step}));
        } else {
            GridModelItem& item = model[random.NextUInt32() % model.Size()];
            if (action < 8) {
                REQUIRE(grid.TryUpdateBounds(item.handle, box));
                item.bounds = box;
            } else {
                REQUIRE(grid.TryRemove(item.handle));
                item = model[model.Size() - 1];
                REQUIRE(model.TryRemoveAt(model.Size() - 1));
            }
        }

        const double reach = step % 7 == 0 ? Span * 2.0 : 300.0;
        CHECK(QueryMatches(grid, model, RandomBox(random, Span, reach)));
        if (step % 50 == 0) {
            REQUIRE(grid.IsConsistent());
        }
    }

    CHECK(grid.IsConsistent());
    CHECK(grid.Stats().items == model.Size());
    CHECK(grid.Stats().largeItems > 0 && grid.Stats().largeItems < model.Size());
    while (!model.IsEmpty()) {
        REQUIRE(grid.TryRemove(model[model.Size() - 1].handle));
        REQUIRE(model.TryRemoveAt(model.Size() - 1));
    }

    const BoundsGridStats empty = grid.Stats();
    CHECK(empty.items == 0 && empty.largeItems == 0 && empty.cells == 0 && empty.memberships == 0);
    CHECK(grid.IsConsistent());
}

// 덮는 셀이 그대로면 짝을 다시 만들지 않는다. 보통 대상과 큰 대상 사이를 오간다.
TEST(BoundsGrid2_UpdateMovesBetweenCellsAndLargeList) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    BoundsGrid2 grid = MakeGrid({.cellSize = 10.0, .maxCellsPerItem = 4}, allocator);
    auto handle = grid.TryAdd(Box({1.0, 1.0}, {2.0, 2.0}), 7);
    auto other = grid.TryAdd(Box({3.0, 3.0}, {4.0, 4.0}), 8);
    REQUIRE(handle && other);
    CHECK(grid.Stats().cells == 1 && grid.Stats().memberships == 2);

    // 같은 셀 안의 이동은 할당하지 않는다.
    allocator.FailFromAttempt(1);
    REQUIRE(grid.TryUpdateBounds(handle.Value(), Box({5.0, 5.0}, {9.0, 9.0})));
    CHECK(allocator.Attempts() == 0);
    allocator.DisableFailure();

    REQUIRE(grid.TryUpdateBounds(handle.Value(), Box({5.0, 5.0}, {15.0, 15.0})));
    CHECK(grid.Stats().cells == 4 && grid.Stats().memberships == 5 && grid.IsConsistent());
    REQUIRE(grid.TryUpdateBounds(handle.Value(), Box({0.0, 0.0}, {50.0, 50.0})));
    CHECK(grid.Stats().largeItems == 1 && grid.Stats().memberships == 1 && grid.IsConsistent());
    REQUIRE(grid.TryUpdateBounds(handle.Value(), Box({0.0, 0.0}, {60.0, 60.0})));
    CHECK(grid.Stats().largeItems == 1 && grid.IsConsistent());
    REQUIRE(grid.TryUpdateBounds(handle.Value(), Box({31.0, 31.0}, {32.0, 32.0})));
    CHECK(grid.Stats().largeItems == 0 && grid.Stats().cells == 2 && grid.IsConsistent());
    CHECK(grid.Find(handle.Value())->userValue == 7);
}

// 셀 좌표가 int32를 벗어나는 대상도 찾고, 아주 넓은 질의도 끝난다.
TEST(BoundsGrid2_ExtremeCoordinates) {
    SystemAllocator allocator;
    BoundsGrid2 grid = MakeGrid({.cellSize = 1.0}, allocator);
    Array<GridModelItem> model(allocator);
    constexpr double Far = 1.0e300;
    constexpr double Edge = NumericLimits<int32>::Max();
    const Box boxes[] = {Box({Far, Far}, {Far, Far}),
                         Box({-Far, -Far}, {-Far, -Far}),
                         Box({Edge, Edge}, {Edge + 0.5, Edge + 0.5}),
                         Box({-Edge - 1.0, 0.0}, {-Edge - 0.5, 0.5}),
                         Box({-Far, 0.0}, {Far, 1.0}),
                         Box({0.0, 0.0}, {0.5, 0.5})};
    for (const Box& box : boxes) {
        auto handle = grid.TryAdd(box, model.Size());
        REQUIRE(handle);
        REQUIRE(model.TryPushBack({handle.Value(), box, model.Size()}));
    }

    CHECK(grid.IsConsistent() && grid.Stats().largeItems == 3);
    const Box areas[] = {Box({-Far, -Far}, {Far, Far}), Box({Edge, Edge}, {Edge, Edge}),
                         Box({Far, Far}, {Far, Far}),   Box({-Edge - 1.0, 0.0}, {-Edge, 0.0}),
                         Box({0.0, 0.0}, {0.0, 0.0}),   Box({2.0, 2.0}, {3.0, 3.0})};
    for (const Box& area : areas) {
        CHECK(QueryMatches(grid, model, area));
    }
}

// Stop은 바로 끝내고, visitor 안에서 다시 물을 수 있다. 셀을 훑을 때와 전부 훑을 때가 같다.
TEST(BoundsGrid2_VisitorStopsAndNests) {
    SystemAllocator allocator;
    BoundsGrid2 grid = MakeGrid({.cellSize = 10.0}, allocator);
    for (uint32 index = 0; index < 40; ++index) {
        const double at = index * 10.0;
        REQUIRE(grid.TryAdd(Box({at, 0.0}, {at + 1.0, 1.0}), index));
    }

    const Box areas[] = {Box({0.0, 0.0}, {55.0, 5.0}), Box({0.0, 0.0}, {5000.0, 5000.0})};
    for (const Box& area : areas) {
        uint32 seen = 0;
        uint32 nested = 0;
        auto queried = grid.Query(area, [&](const BoundsGridHit& hit) noexcept {
            auto inner = grid.Query(hit.bounds, [&](const BoundsGridHit& found) noexcept {
                nested += found.handle == hit.handle ? 1 : 0;
                return QueryControl::Continue;
            });
            return inner && ++seen < 3 ? QueryControl::Continue : QueryControl::Stop;
        });
        REQUIRE(queried);
        CHECK(queried.Value().stopped && queried.Value().visited == 3);
        CHECK(seen == 3 && nested == 3);
    }
}

// 어느 할당이 실패해도 옛 상태가 남고, 다시 하면 된다.
TEST(BoundsGrid2_AllocationFailureKeepsState) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    BoundsGrid2 grid = MakeGrid({.cellSize = 10.0, .maxCellsPerItem = 16}, allocator);
    SystemAllocator modelAllocator;
    Array<GridModelItem> model(modelAllocator);
    RandomStream random(0xFA11);
    uint32 failures = 0;
    for (uint32 step = 0; step < 200; ++step) {
        const bool add = model.IsEmpty() || step % 3 != 0;
        const Box box = RandomBox(random, 400.0, step % 11 == 0 ? 80.0 : 25.0);
        const usize at = add ? 0 : random.NextUInt32() % model.Size();
        for (uint64 attempt = 1;; ++attempt) {
            allocator.FailFromAttempt(attempt);
            BoundsGridHandle added;
            Result<void> done = Result<void>::Success();
            if (add) {
                auto handle = grid.TryAdd(box, step);
                done = handle ? Result<void>::Success() : Result<void>::Failure(handle.Error());
                added = handle ? handle.Value() : BoundsGridHandle{};
            } else {
                done = grid.TryUpdateBounds(model[at].handle, box);
            }

            allocator.DisableFailure();
            if (done) {
                if (add) {
                    REQUIRE(model.TryPushBack({added, box, step}));
                } else {
                    model[at].bounds = box;
                }

                break;
            }

            ++failures;
            REQUIRE(done.Error() == ErrorCode::OutOfMemory);
            REQUIRE(grid.IsConsistent());
            REQUIRE(QueryMatches(grid, model, Box({-1000.0, -1000.0}, {1000.0, 1000.0})));
        }

        REQUIRE(grid.IsConsistent());
    }

    CHECK(failures > 0);
    CHECK(QueryMatches(grid, model, Box({-100.0, -100.0}, {50.0, 50.0})));
}

// 이동하면 handle이 대상에서 유효하고, Clear한 뒤의 handle은 낡았다.
TEST(BoundsGrid2_MoveAndClear) {
    SystemAllocator allocator;
    BoundsGrid2 source = MakeGrid({.cellSize = 10.0}, allocator);
    REQUIRE(source.TryReserve(8));
    auto handle = source.TryAdd(Box({1.0, 1.0}, {25.0, 2.0}), 5);
    REQUIRE(handle);
    BoundsGrid2 moved = Move(source);
    CHECK(moved.IsValid(handle.Value()) && moved.IsConsistent());
    CHECK(moved.Find(handle.Value())->userValue == 5);
    BoundsGrid2 assigned = MakeGrid({.cellSize = 3.0}, allocator);
    REQUIRE(assigned.TryAdd(Box({0.0, 0.0}, {1.0, 1.0}), 6));
    assigned = Move(moved);
    CHECK(assigned.ItemCount() == 1 && assigned.IsConsistent());
    CHECK(assigned.Find(handle.Value())->userValue == 5);

    assigned.Clear();
    CHECK(assigned.ItemCount() == 0 && assigned.IsConsistent());
    CHECK(assigned.TryRemove(handle.Value()).Error() == ErrorCode::StaleHandle);
    REQUIRE(assigned.TryAdd(Box({0.0, 0.0}, {1.0, 1.0}), 9));
    CHECK(assigned.Stats().cells == 1);
}

} // namespace bounds_grid_tests_file
