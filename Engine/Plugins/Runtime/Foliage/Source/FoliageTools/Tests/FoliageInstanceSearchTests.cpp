// 자리 검색의 시험이다(Docs/Design/Foliage 9.6절, 9.11절 FL2c): 전체를 훑은 답과 견준다.
#include "FoliageStrokeTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/HashSet.h>
#include <Core/Math/RandomStream.h>
#include <FoliageTools/Search/FoliageInstanceGrid.h>

namespace rocks::test::foliage_instance_search_tests_file {

namespace {

using namespace rocks::test::foliage_stroke;

constexpr usize PlantsPerCell = 300;

Vector3<float> RandomPlace(RandomStream& random) noexcept {
    return Vector3<float>(random.NextFloatInRange(-900.0f, 900.0f),
                          random.NextFloatInRange(-900.0f, 900.0f),
                          random.NextFloatInRange(-50.0f, 50.0f));
}

// 구 안의 것을 칸을 모두 훑어 센다. except의 것은 뺀다.
usize CountSlowly(StrokeBench& bench, Span<const ObjectHandle> cells, const Vec3d& center,
                  double radius, const HashSet<FoliageInstanceKey>& except) noexcept {
    usize count = 0;
    for (const ObjectHandle cell : cells) {
        CHECK(bench.Current().With<FoliageCellComponent>(
            cell, [&](const FoliageCellComponent& component) noexcept {
                const Mat4d world = component.WorldMatrix();
                for (const FoliageInstance& instance : component.Blocks()[0].instances) {
                    const Vec3d at = world.TransformPoint(Vec3d(instance.position));
                    count += (at - center).LengthSquared() <= radius * radius &&
                                     !except.Contains(FoliageInstanceKey{cell, 0, instance.id})
                                 ? 1
                                 : 0;
                }
            }));
    }

    return count;
}

} // namespace

TEST(FoliageTools_InstanceGridAddsAndRemoves) {
    FoliageInstanceGrid grid;
    RandomStream random(3);
    Vector3<float> places[500];
    for (uint32 id = 0; id < 500; ++id) {
        places[id] = RandomPlace(random);
        REQUIRE(grid.Add(id, places[id]));
    }

    for (uint32 id = 0; id < 500; id += 2) {
        CHECK(grid.Remove(id, places[id]));
        CHECK(!grid.Remove(id, places[id]));
    }

    CHECK(grid.Count() == 250);
    usize seen = 0;
    CHECK(grid.VisitInBox(Vec3d(-1e30, -1e30, -1e30), Vec3d(1e30, 1e30, 1e30),
                          [&](uint32 id, const Vector3<float>& place) noexcept {
                              CHECK(id % 2 == 1 && place == places[id]);
                              ++seen;
                              return true;
                          }));
    CHECK(seen == 250);
    CHECK(!grid.VisitInBox(Vec3d(-1e30, -1e30, -1e30), Vec3d(1e30, 1e30, 1e30),
                           [](uint32, const Vector3<float>&) noexcept { return false; }));
    // 비운 자리를 다시 쓴다.
    REQUIRE(grid.Add(7000, places[0]));
    const Vec3d at(places[0]);
    seen = 0;
    (void)grid.VisitInBox(at, at, [&](uint32 id, const Vector3<float>&) noexcept {
        seen += id == 7000 ? 1 : 0;
        return true;
    });
    CHECK(seen == 1);
    grid.Clear();
    CHECK(grid.Count() == 0);
}

// 돌리고 크기를 축마다 바꾼 칸에서도 전체를 훑은 답과 같다. 알린 변경과 알리지 않은 변경을 섞는다.
TEST(FoliageTools_InstanceSearchMatchesAFullScan) {
    StrokeBench bench;
    World& world = bench.Current();
    RandomStream random(5);
    const Transform places[] = {Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d::One()),
                                Transform(Quatd(0.0, 0.0, 0.38268343236508977, 0.92387953251128676),
                                          Vec3d(700.0, 200.0, 30.0), Vec3d(2.0, 0.5, 3.0)),
                                Transform(Quatd(0.70710678118654752, 0.0, 0.0, 0.70710678118654752),
                                          Vec3d(-300.0, 0.0, 0.0), Vec3d(-1.0, 1.0, 0.25))};
    ObjectHandle cells[3];
    for (usize index = 0; index < 3; ++index) {
        cells[index] = bench.surface.rig.AddCell(IntVec2(static_cast<int32>(index), 0));
        REQUIRE(world.With<FoliageCellComponent>(
            cells[index], [&](FoliageCellComponent& cell) noexcept -> Result<void> {
                cell.SetMobility(ComponentMobility::Movable);
                if (auto moved = cell.SetRelativeTransform(places[index]); !moved) {
                    return moved;
                }

                auto block = cell.FindOrAddType(bench.type);
                return block ? Result<void>::Success() : Result<void>::Failure(block.Error());
            }));
    }

    for (int32 round = 0; round < 40; ++round) {
        const usize at = random.NextUInt32Below(3);
        Array<FoliageInstance> added(FoliageAllocator());
        REQUIRE(added.TryResize(PlantsPerCell / 10));
        for (FoliageInstance& instance : added) {
            instance.position = RandomPlace(random);
        }

        Array<FoliageInstance> removed(FoliageAllocator());
        uint64 before = 0;
        uint64 after = 0;
        REQUIRE(world.With<FoliageCellComponent>(
            cells[at], [&](FoliageCellComponent& cell) noexcept -> Result<void> {
                before = cell.BlockRevision(0);
                Array<uint32> doomed(FoliageAllocator());
                for (const FoliageInstance& instance : cell.Blocks()[0].instances) {
                    if (random.NextUInt32Below(5) == 0) {
                        CHECK(doomed.TryPushBack(instance.id) && removed.TryPushBack(instance));
                    }
                }

                if (auto erased = cell.RemoveInstances(0, doomed.View()); !erased) {
                    return erased;
                }

                Array<uint32> ids(FoliageAllocator());
                auto grown = cell.AddInstances(0, added.View(), ids);
                for (usize index = 0; index < ids.Size(); ++index) {
                    added[index].id = ids[index];
                }

                after = cell.BlockRevision(0);
                return grown;
            }));
        // 셋에 하나는 알리지 않는다. 다음 Focus가 스스로 안다.
        if (round % 3 != 0) {
            bench.search.NoteChange(cells[at], 0, before, after, removed.View(), added.View());
        }

        const Vec3d center = Vec3d(RandomPlace(random));
        const double radius = random.NextDouble01() * 500.0;
        HashSet<FoliageInstanceKey> except(FoliageAllocator());
        const usize expected =
            CountSlowly(bench, Span<const ObjectHandle>(cells), center, radius, except);
        const Array<FoliageFoundInstance> found = bench.Find(center, radius);
        CHECK(found.Size() == expected);
        CHECK(bench.search.HasAny(center, radius) == (expected != 0));
        for (const FoliageFoundInstance& instance : found) {
            CHECK(except.Add(instance.key));
        }

        CHECK(except.Count() == found.Size() && !bench.search.HasAny(center, radius, &except));
    }
}

// 지웠다 되살린 묶음도 옛 묶음으로 잘못 보지 않는다. 판 번호가 칸끼리 겹치지 않기 때문이다.
TEST(FoliageTools_BlockRevisionsNeverRepeat) {
    StrokeBench bench;
    World& world = bench.Current();
    HashSet<uint64> seen(FoliageAllocator());
    for (int32 index = 0; index < 3; ++index) {
        const ObjectHandle cell = bench.surface.rig.AddCell(IntVec2(index, 0));
        for (int32 step = 0; step < 3; ++step) {
            (void)bench.surface.rig.AddPlants(cell, GrassType, 1);
            CHECK(world.With<FoliageCellComponent>(
                cell, [&](const FoliageCellComponent& value) noexcept {
                    CHECK(!seen.Contains(value.BlockRevision(0)) &&
                          seen.Add(value.BlockRevision(0)));
                }));
        }
    }
}

} // namespace rocks::test::foliage_instance_search_tests_file
#endif
