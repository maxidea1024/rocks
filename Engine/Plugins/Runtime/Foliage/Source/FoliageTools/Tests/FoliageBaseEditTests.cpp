// 바닥을 따라가는 편집의 시험이다(Docs/Design/Foliage 12.4절, 12.5절, 12.7절, 12.9절 FL4b, FL4d):
// 옮기기, 칸 넘기, 지우기, 줄이 여럿인 바닥, 복사, 실패.
#include "FoliageBaseTestSupport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Diagnostics/Log.h>
#include <Foliage/Cells/FoliageCellGrid.h>
#include <FoliageTools/Cells/FoliageCellLookup.h>
#include <Platform/Clock.h>

namespace rocks::test::foliage_base_edit_tests_file {

namespace {

using namespace rocks::test::foliage_base;

constexpr LogCategory LogFoliageBaseTest{"FoliageBaseTest"};

void FillRaised(FoliageTypeStaticMesh& type) noexcept {
    FillGrass(type);
    type.zOffset = Interval<float>(3.0f, 4.0f);
}

// 판 하나에 풀을 칠해 둔 World다. 판은 원점에 있다.
struct BaseBench {
    explicit BaseBench(double place = 1000.0, SurfaceBench::EditGrass edit = &FillGrass) noexcept
        : bench(edit) {
        plate = bench.surface.AddPlate(0.0, 0.0, 3000.0);
        REQUIRE(bench.PaintOnce(place, place) > 0 && bench.surface.rig.Settle());
        keys = AllKeys(bench);
        before = bench.CopyAll();
        feet = FeetOf(Current(), keys);
        rows = RowsOf(Current(), plate);
        recorded = bench.sink.recorded;
        REQUIRE(!rows.IsEmpty());
    }

    World& Current() noexcept {
        return bench.Current();
    }

    FoliageBaseEdit Begin() noexcept {
        auto edit = FoliageBaseEdit::Begin(Current(), bench.sink);
        if (!edit) {
            platform::Fatal("The foliage base edit did not start");
        }

        return Move(edit.Value());
    }

    // 판의 모든 줄이 after로 갔다.
    Array<FoliageBaseMove> MovesTo(const Transform& after, bool keepsPlants = false) noexcept {
        Array<FoliageBaseMove> moves(FoliageAllocator());
        for (const FoliageRowKey& row : rows) {
            CHECK(moves.TryPushBack(FoliageBaseMove{row, after, keepsPlants}));
        }

        return moves;
    }

    // 판이 after로 간 것을 따라가고 끝낸다. 바뀐 것이 있었는지를 준다.
    bool Follow(const Transform& after, bool keepsPlants = false) noexcept {
        FoliageBaseEdit edit = Begin();
        const Array<FoliageBaseMove> moves = MovesTo(after, keepsPlants);
        CHECK(edit.Move(moves.View()));
        auto finished = edit.Finish(changes);
        CHECK(finished);
        return finished && finished.Value();
    }

    // 처음의 모든 식생이 바닥과 함께 after로 갔는지다. 판은 원점에서 떠났다.
    bool HasFollowed(const Transform& after) noexcept {
        for (usize index = 0; index < keys.Size(); ++index) {
            const Vec3d foot = FootOf(Current(), foliage_edit::Follow(changes, keys[index]));
            if (!((foot - after.TransformPoint(feet[index])).Length() < Tolerance)) {
                return false;
            }
        }

        return bench.CountAll() == keys.Size();
    }

    // 판의 식생을 component로 복사하고 끝낸다. 바뀐 것이 있었는지를 준다.
    bool CopyTo(ObjectHandle component) noexcept {
        Array<FoliageBaseCopy> copies(FoliageAllocator());
        for (const FoliageRowKey& row : rows) {
            CHECK(copies.TryPushBack(FoliageBaseCopy{row, component}));
        }

        FoliageBaseEdit edit = Begin();
        CHECK(edit.Copy(copies.View()));
        auto finished = edit.Finish(changes);
        CHECK(finished);
        return finished && finished.Value();
    }

    // 처음의 식생은 그대로이고, 그 하나하나의 사본이 after를 거친 자리에 크기와 띄운 높이가 같게
    // 있는지다.
    bool HasCopies(const Transform& after) noexcept {
        const Array<FoliageInstanceKey> now = AllKeys(bench);
        const Array<Vec3d> places = FeetOf(Current(), now);
        for (usize index = 0; index < keys.Size(); ++index) {
            const Vec3d wanted = after.TransformPoint(feet[index]);
            bool isKept = false;
            usize copies = 0;
            for (usize at = 0; at < now.Size(); ++at) {
                const FoliageInstance value = ValueOf(Current(), now[at]);
                isKept = isKept || (now[at] == keys[index] && value == before[index]);
                copies += (places[at] - wanted).Length() < Tolerance &&
                                  value.scale == before[index].scale &&
                                  value.zOffset == before[index].zOffset
                              ? 1
                              : 0;
            }

            if (!isKept || copies != 1) {
                return false;
            }
        }

        return now.Size() == keys.Size() * 2;
    }

    // 모든 식생이 자리에 맞는 칸에 있는지다. eastern에 원점보다 동쪽 칸의 수를 적는다.
    bool AreInTheirCells(usize& eastern) noexcept {
        eastern = 0;
        const Array<FoliageInstanceKey> now = AllKeys(bench);
        for (const FoliageInstanceKey& key : now) {
            const FoliageInstance value = ValueOf(Current(), key);
            Vec3d place{};
            ObjectHandle owner;
            CHECK(Current().With<FoliageCellComponent>(
                key.cell, [&](const FoliageCellComponent& cell) noexcept {
                    place = cell.WorldTransformOrComponents().TransformPoint(Vec3d(value.position));
                    owner = cell.GetOwner();
                }));
            bool isHome = false;
            CHECK(Current().With<FoliageCellActor>(
                owner, [&](const FoliageCellActor& actor) noexcept {
                    const auto number = FoliageCellGrid::CellAt(place, actor.gridSize);
                    isHome = number && number.Value() == actor.cell;
                    eastern += actor.cell.x >= 0 ? 1 : 0;
                }));
            if (!isHome) {
                return false;
            }
        }

        return true;
    }

    // 마지막 기록을 되돌리거나 다시 한다.
    bool ReplayAll(bool toBefore) noexcept {
        for (const FoliageBaseChange& change : bench.sink.rows.bases) {
            if (!ApplyFoliageBaseChange(Current(), change, toBefore)) {
                return false;
            }
        }

        return Replay(Current(), bench.sink.changes, toBefore);
    }

    bool AreRowsAt(const Vec3d& place) noexcept {
        for (const FoliageRowKey& row : rows) {
            if (!((StoredPlace(Current(), row).translation - place).Length() < Tolerance)) {
                return false;
            }
        }

        return true;
    }

    StrokeBench bench;
    ObjectHandle plate;
    Array<FoliageInstanceKey> keys{FoliageAllocator()};
    Array<FoliageInstance> before{FoliageAllocator()};
    Array<Vec3d> feet{FoliageAllocator()};
    Array<FoliageRowKey> rows{FoliageAllocator()};
    Array<FoliageKeyChange> changes{FoliageAllocator()};
    int32 recorded = 0;
};

} // namespace

// 옮기고 돌리고 키운 만큼 따라간다. 식생의 크기와 띄운 높이는 그대로다. 되돌리면 처음과 같다.
TEST(FoliageTools_PlantsFollowTheirBase) {
    BaseBench rig(1000.0, &FillRaised);
    const Transform after(Turned(Vec3d(0.0, 0.0, 1.0), 0.7) * Turned(Vec3d(1.0, 0.0, 0.0), 0.2),
                          Vec3d(40.0, -25.0, 60.0), Vec3d(1.5, 1.5, 1.5));
    CHECK(rig.Follow(after) && rig.HasFollowed(after));
    CHECK(rig.bench.sink.recorded == rig.recorded + 1 && rig.AreRowsAt(after.translation));
    for (usize index = 0; index < rig.keys.Size(); ++index) {
        const FoliageInstance now =
            ValueOf(rig.Current(), foliage_edit::Follow(rig.changes, rig.keys[index]));
        CHECK(now.scale == rig.before[index].scale && now.zOffset == rig.before[index].zOffset);
    }

    const Array<FoliageInstance> moved = rig.bench.CopyAll();
    CHECK(rig.ReplayAll(true));
    CHECK(IsSame(rig.bench.CopyAll(), rig.before) && rig.AreRowsAt(Vec3d::Zero()));
    CHECK(rig.ReplayAll(false));
    CHECK(IsSame(rig.bench.CopyAll(), moved) && rig.AreRowsAt(after.translation));
}

// 이웃 칸이 같은 바닥을 써도 한 번만 움직인다. 두 번째 이동도 거기서부터 센다.
TEST(FoliageTools_BaseAcrossCellsMovesPlantsOnce) {
    BaseBench rig(0.0);
    REQUIRE(rig.rows.Size() == 4 && rig.bench.CountCells() == 4);
    CHECK(rig.Follow(Shifted(60.0, 0.0, 0.0)) && !rig.changes.IsEmpty());
    CHECK(rig.HasFollowed(Shifted(60.0, 0.0, 0.0)) && rig.AreRowsAt(Vec3d(60.0, 0.0, 0.0)));

    // 넘어간 식생은 옮긴 뒤의 줄을 쓴다. 옛 변환의 줄이 생기면 다음에 두 번 움직인다.
    CHECK(RowsOf(rig.Current(), rig.plate).Size() == rig.rows.Size());
    Array<FoliageInstanceKey> now(FoliageAllocator());
    for (const FoliageInstanceKey& key : rig.keys) {
        REQUIRE(now.TryPushBack(foliage_edit::Follow(rig.changes, key)));
    }

    rig.keys = Move(now);
    CHECK(rig.Follow(Shifted(60.0, 90.0, 5.0)) && rig.HasFollowed(Shifted(60.0, 90.0, 5.0)));
}

// 기록 없이 고칠 때는 자리가 칸 밖이어도 그 칸과 번호에 남는다.
TEST(FoliageTools_PlantsCanBeKeptInTheirCells) {
    BaseBench rig(0.0);
    FoliageBaseEdit edit = rig.Begin();
    edit.KeepInCells();
    const Array<FoliageBaseMove> moves = rig.MovesTo(Shifted(60.0, 0.0, 0.0));
    CHECK(edit.Move(moves.View()));
    auto finished = edit.Finish(rig.changes);
    CHECK(finished && finished.Value() && rig.changes.IsEmpty());
    CHECK(rig.HasFollowed(Shifted(60.0, 0.0, 0.0)));
}

// 칸도 함께 옮겨졌으면 식생은 이미 따라왔다. 저장된 변환만 고친다.
TEST(FoliageTools_BaseMovedWithItsCell) {
    BaseBench rig;
    CHECK(rig.Follow(Shifted(60.0, 0.0, 0.0), true) && rig.changes.IsEmpty());
    CHECK(IsSame(rig.bench.CopyAll(), rig.before) && rig.AreRowsAt(Vec3d(60.0, 0.0, 0.0)));
    CHECK(rig.bench.sink.changes.IsEmpty() && !rig.bench.sink.rows.bases.IsEmpty());
}

// 배율이 0이면 식생도 줄도 그대로다. 돌아오면 처음부터의 차이로 맞는다.
TEST(FoliageTools_FlattenedBaseIsLeftAlone) {
    BaseBench rig;
    Transform flat = Shifted(10.0, 0.0, 0.0);
    flat.scale = Vec3d(1.0, 1.0, 0.0);
    CHECK(!rig.Follow(flat) && rig.bench.sink.recorded == rig.recorded);
    CHECK(IsSame(rig.bench.CopyAll(), rig.before) && rig.AreRowsAt(Vec3d::Zero()));
    CHECK(rig.Follow(Shifted(10.0, 0.0, 0.0)) && rig.HasFollowed(Shifted(10.0, 0.0, 0.0)));
}

// 한 컴포넌트의 줄이 둘이면 줄마다 자기 차이만큼 옮긴다.
TEST(FoliageTools_BaseWithTwoRowsMovesEachByItsOwn) {
    BaseBench rig;
    // 기록 없이 판이 움직인 뒤에 더 칠했다.
    REQUIRE(rig.Current().With<ProceduralMeshComponent>(
        rig.plate, [](ProceduralMeshComponent& plate) noexcept {
            return plate.SetRelativeLocation(Vec3d(0.0, 0.0, 20.0));
        }));
    REQUIRE(rig.bench.surface.rig.Tick() && rig.bench.PaintOnce(1500.0, 1000.0) > 0);
    const Array<FoliageRowKey> rows = RowsOf(rig.Current(), rig.plate);
    REQUIRE(rows.Size() == rig.rows.Size() + 1);
    const Array<FoliageInstanceKey> keys = AllKeys(rig.bench);
    const Array<Vec3d> feet = FeetOf(rig.Current(), keys);

    rig.rows = RowsOf(rig.Current(), rig.plate);
    CHECK(rig.Follow(Shifted(0.0, 0.0, 50.0)) && rig.changes.IsEmpty());
    usize late = 0;
    for (usize index = 0; index < keys.Size(); ++index) {
        const bool isLate = feet[index].z > 10.0;
        const double raised = FootOf(rig.Current(), keys[index]).z - feet[index].z;
        CHECK(IsNear(raised, isLate ? 30.0 : 50.0));
        late += isLate ? 1 : 0;
    }

    CHECK(late > 0 && late < keys.Size());
}

// 지워진 바닥의 식생만 없어지고 줄이 빈다. 되돌리면 둘 다 돌아온다.
TEST(FoliageTools_PlantsGoWithTheirBase) {
    BaseBench rig;
    const ObjectHandle other = rig.bench.surface.AddPlate(0.0, 9000.0, 300.0);
    const usize kept = rig.bench.PaintOnce(9000.0, 0.0);
    REQUIRE(kept > 0 && !RowsOf(rig.Current(), other).IsEmpty());
    const Array<FoliageInstance> all = rig.bench.CopyAll();
    FoliageBaseEdit edit = rig.Begin();
    CHECK(edit.Remove(rig.rows.View()));
    auto finished = edit.Finish(rig.changes);
    CHECK(finished && finished.Value() && rig.bench.CountAll() == kept);
    for (const FoliageRowKey& row : rig.rows) {
        bool isEmpty = false;
        (void)StoredPlace(rig.Current(), row, &isEmpty);
        CHECK(isEmpty);
    }

    CHECK(rig.ReplayAll(true) && IsSame(rig.bench.CopyAll(), all));
    CHECK(RowsOf(rig.Current(), rig.plate).Size() == rig.rows.Size());
    CHECK(rig.ReplayAll(false) && rig.bench.CountAll() == kept);
}

// 지형 전체를 옮긴 것과 같다. 칸 100개의 식생 10만 그루가 한 번에 움직이고 칸을 넘는다. 걸린 시간은
// 로그에 남긴다.
TEST(FoliageTools_ManyPlantsFollowTheirBase) {
    constexpr int32 Side = 10;
    constexpr usize PerCell = 1000;
    constexpr double Spacing = 12.0;
    BaseBench rig;
    World& world = rig.Current();
    FoliageBaseRef ground(FoliageAllocator());
    REQUIRE(world.With<FoliageCellComponent>(
        rig.rows[0].cell, [&](const FoliageCellComponent& cell) noexcept {
            return cell.Bases()[rig.rows[0].row].CopyTo(ground);
        }));
    for (int32 index = 0; index < Side * Side; ++index) {
        FoliageCellKey key;
        key.level = world.PersistentLevel();
        key.cell = IntVec2(10 + index % Side, 10 + index / Side);
        auto actor = FindOrCreateFoliageCell(world, key);
        REQUIRE(actor);
        ObjectHandle component;
        REQUIRE(world.With<FoliageCellActor>(actor.Value(), [&](FoliageCellActor& cell) noexcept {
            component = cell.FoliageHandle();
        }));
        REQUIRE(world.With<FoliageCellComponent>(
            component, [&](FoliageCellComponent& cell) noexcept -> Result<void> {
                auto block = cell.FindOrAddType(rig.bench.type);
                auto base = cell.FindOrAddBase(ground);
                if (!block || !base) {
                    return Result<void>::Failure(ErrorCode::DependencyFailed);
                }

                Array<FoliageInstance> plants(FoliageAllocator());
                Array<uint32> ids(FoliageAllocator());
                for (usize plant = 0; plant < PerCell; ++plant) {
                    FoliageInstance each;
                    each.base = base.Value();
                    each.position.x =
                        static_cast<float>((static_cast<double>(plant) - 500.0) * Spacing);
                    if (auto pushed = plants.TryPushBack(each); !pushed) {
                        return pushed;
                    }
                }

                return cell.AddInstances(block.Value(), plants.View(), ids);
            }));
    }

    rig.rows = RowsOf(world, rig.plate);
    REQUIRE(rig.rows.Size() == static_cast<usize>(Side * Side) + 1);
    const uint64 started = platform::MonotonicNanoseconds();
    CHECK(rig.Follow(Shifted(1000.0, 0.0, 5.0)));
    const uint64 took = (platform::MonotonicNanoseconds() - started) / 1'000'000;
    Log::Info(LogFoliageBaseTest, "{Count} plants followed their base in {Milliseconds} ms",
              rig.keys.Size() + PerCell * static_cast<usize>(Side * Side), took);

    // 칸마다 오른쪽 끝의 식생이 다음 칸으로 간다. 줄은 늘지 않는다.
    usize count = 0;
    usize rows = 0;
    for (const FoliageRowKey& row : RowsOf(world, rig.plate)) {
        ++rows;
        CHECK(IsNear(StoredPlace(world, row).translation.x, 1000.0));
        CHECK(world.With<FoliageCellComponent>(
            row.cell, [&](const FoliageCellComponent& cell) noexcept {
                for (const FoliageEditBlock& block : cell.Blocks()) {
                    count += block.instances.Size();
                }
            }));
    }

    CHECK(count == rig.keys.Size() + PerCell * static_cast<usize>(Side * Side));
    CHECK(rows == rig.rows.Size() + static_cast<usize>(Side));
    CHECK(rig.changes.Size() >= static_cast<usize>(Side * Side) * 40);
}

// 바위를 복제하면 식생도 복사된다. 사본은 새 바닥을 따라간다. 되돌리면 사본만 없어진다.
TEST(FoliageTools_PlantsAreCopiedWithTheirBase) {
    BaseBench rig(1000.0, &FillRaised);
    const Transform after(Turned(Vec3d(0.0, 0.0, 1.0), 0.7) * Turned(Vec3d(1.0, 0.0, 0.0), 0.2),
                          Vec3d(40.0, -25.0, 60.0), Vec3d(1.5, 1.5, 1.5));
    const ObjectHandle copy = rig.bench.surface.AddPlate(0.0);
    REQUIRE(rig.Current().With<ProceduralMeshComponent>(
        copy, [&after](ProceduralMeshComponent& plate) noexcept {
            return plate.SetRelativeTransform(after);
        }));
    REQUIRE(rig.bench.surface.rig.Tick());
    CHECK(rig.CopyTo(copy) && rig.HasCopies(after) && rig.changes.IsEmpty());
    CHECK(rig.bench.sink.recorded == rig.recorded + 1 && rig.AreRowsAt(Vec3d::Zero()));
    const Array<FoliageRowKey> rows = RowsOf(rig.Current(), copy);
    REQUIRE(!rows.IsEmpty());
    for (const FoliageRowKey& row : rows) {
        CHECK((StoredPlace(rig.Current(), row).translation - after.translation).Length() <
              Tolerance);
    }

    const Array<FoliageInstance> all = rig.bench.CopyAll();
    CHECK(rig.ReplayAll(true) && IsSame(rig.bench.CopyAll(), rig.before));
    CHECK(rig.ReplayAll(false) && IsSame(rig.bench.CopyAll(), all));

    // 원본의 바닥을 지워도 사본은 남는다.
    FoliageBaseEdit edit = rig.Begin();
    CHECK(edit.Remove(rig.rows.View()) && edit.Finish(rig.changes));
    CHECK(rig.bench.CountAll() == rig.keys.Size());
}

// 볼륨이 심은 식생은 바닥을 따라 칸을 넘어도, 바닥과 함께 복제돼도 그 볼륨의 것이다. 지운 볼륨의
// 것은 칸을 넘을 때 손으로 놓은 것이 된다.
TEST(FoliageTools_FollowingPlantsKeepTheirVolume) {
    BaseBench rig(0.0);
    World& world = rig.Current();
    const Guid volume{7, 7};
    REQUIRE(OwnAll(world, rig.keys, volume));
    CHECK(rig.Follow(Shifted(60.0, 0.0, 0.0)) && !rig.changes.IsEmpty());
    for (const FoliageInstanceKey& key : rig.keys) {
        CHECK(VolumeOf(world, foliage_edit::Follow(rig.changes, key)) == volume);
    }

    const usize before = CountOwned(world, AllKeys(rig.bench), volume);
    REQUIRE(before == rig.keys.Size());
    const ObjectHandle copy = rig.bench.surface.AddPlate(5.0, 120.0);
    REQUIRE(rig.bench.surface.rig.Tick());
    CHECK(rig.CopyTo(copy));
    CHECK(CountOwned(world, AllKeys(rig.bench), volume) == before * 2);
}

// 지운 볼륨의 식생만 없어지고 줄이 빈다. 취소하면 그대로다.
TEST(FoliageTools_PlantsOfARemovedVolumeAreRemoved) {
    BaseBench rig(0.0);
    World& world = rig.Current();
    REQUIRE(rig.keys.Size() > 1);
    Array<FoliageInstanceKey> owned(FoliageAllocator());
    for (usize index = 1; index < rig.keys.Size(); ++index) {
        REQUIRE(owned.TryPushBack(rig.keys[index]));
    }

    const Guid volume{7, 7};
    REQUIRE(OwnAll(world, owned, volume));
    Array<FoliageRowKey> rows(FoliageAllocator());
    for (const FoliageInstanceKey& key : owned) {
        const FoliageRowKey row{key.cell, ValueOf(world, key).volume};
        REQUIRE(rows.Contains(row) || rows.TryPushBack(row));
    }

    {
        FoliageBaseEdit edit = rig.Begin();
        CHECK(edit.RemoveVolumes(rows.View()) && rig.bench.CountAll() == 1);
    }

    CHECK(rig.bench.CountAll() == rig.keys.Size());
    CHECK(CountOwned(world, AllKeys(rig.bench), volume) == owned.Size());
    // 끝내다가 실패해도 그대로고, 고칠 수 없는 칸은 건드리지 않는다.
    rig.bench.sink.canPrepare = false;
    {
        FoliageBaseEdit edit = rig.Begin();
        CHECK(edit.RemoveVolumes(rows.View()));
        CHECK(edit.Finish(rig.changes).Error() == ErrorCode::OutOfMemory);
    }

    CHECK(CountOwned(world, AllKeys(rig.bench), volume) == owned.Size());
    rig.bench.sink.canPrepare = true;
    rig.bench.sink.canEdit = false;
    {
        FoliageBaseEdit edit = rig.Begin();
        CHECK(edit.RemoveVolumes(rows.View()) && rig.bench.CountAll() == rig.keys.Size());
    }

    CHECK(CountOwned(world, AllKeys(rig.bench), volume) == owned.Size());
    rig.bench.sink.canEdit = true;

    FoliageBaseEdit edit = rig.Begin();
    // 표 밖의 줄은 지나간다.
    REQUIRE(rows.TryPushBack(FoliageRowKey{rig.keys[0].cell, 99}));
    REQUIRE(edit.RemoveVolumes(rows.View()));
    auto finished = edit.Finish(rig.changes);
    REQUIRE(finished && finished.Value());
    const Array<FoliageInstanceKey> left = AllKeys(rig.bench);
    REQUIRE(left.Size() == 1);
    CHECK(left[0] == rig.keys[0] && ValueOf(world, left[0]) == rig.before[0]);
    CHECK(world.With<FoliageCellComponent>(rows[0].cell,
                                           [&](const FoliageCellComponent& cell) noexcept {
                                               CHECK(cell.Volumes()[rows[0].row].IsNull());
                                           }));
}

TEST(FoliageTools_PlantsOfARemovedVolumeCrossAsPainted) {
    BaseBench rig(0.0);
    World& world = rig.Current();
    REQUIRE(OwnAll(world, rig.keys, Guid{7, 7}));
    for (const FoliageInstanceKey& key : rig.keys) {
        REQUIRE(world.With<FoliageCellComponent>(key.cell, [](FoliageCellComponent& cell) noexcept {
            return cell.SetVolume(0, SoftEntityId(FoliageAllocator()));
        }));
    }

    CHECK(rig.Follow(Shifted(60.0, 0.0, 0.0)) && !rig.changes.IsEmpty());
    for (const FoliageKeyChange& change : rig.changes) {
        CHECK(ValueOf(world, change.after).volume == FoliageInstance::NoVolume);
    }
}

// 칸을 넘은 사본은 그 칸으로 간다. 누가 고른 적이 없으므로 바뀐 번호로 알리지 않는다.
TEST(FoliageTools_CopiedPlantsCrossCells) {
    BaseBench rig(0.0);
    usize eastern = 0;
    CHECK(rig.AreInTheirCells(eastern));
    const usize easternBefore = eastern;
    const ObjectHandle copy = rig.bench.surface.AddPlate(5.0, 60.0);
    REQUIRE(rig.bench.surface.rig.Tick());
    CHECK(rig.CopyTo(copy) && rig.HasCopies(Shifted(60.0, 0.0, 5.0)) && rig.changes.IsEmpty());
    // 원본의 칸에 남았으면 두 배다.
    CHECK(rig.AreInTheirCells(eastern) && eastern > easternBefore * 2);
    CHECK(rig.ReplayAll(true) && IsSame(rig.bench.CopyAll(), rig.before));
}

// 없는 사본, 찌그러진 사본, 고칠 수 없는 레벨은 지나간다. 실패하면 식생이 그대로다.
TEST(FoliageTools_FailedBaseCopyLeavesNothing) {
    BaseBench rig;
    const ObjectHandle copy = rig.bench.surface.AddPlate(5.0, 60.0);
    REQUIRE(rig.bench.surface.rig.Tick());
    CHECK(!rig.CopyTo({}) && rig.bench.sink.recorded == rig.recorded);
    rig.bench.sink.canPrepare = false;
    {
        FoliageBaseEdit edit = rig.Begin();
        const FoliageBaseCopy one{rig.rows[0], copy};
        CHECK(edit.Copy(Span<const FoliageBaseCopy>(&one, 1)));
        CHECK(rig.bench.CountAll() > rig.keys.Size());
        CHECK(edit.Finish(rig.changes).Error() == ErrorCode::OutOfMemory);
        CHECK(edit.Copy(Span<const FoliageBaseCopy>(&one, 1)).Error() == ErrorCode::WrongContext);
    }

    CHECK(IsSame(rig.bench.CopyAll(), rig.before));
    rig.bench.sink.canPrepare = true;
    rig.bench.sink.canEdit = false;
    CHECK(!rig.CopyTo(copy));
    rig.bench.sink.canEdit = true;
    REQUIRE(rig.Current().With<ProceduralMeshComponent>(
        copy, [](ProceduralMeshComponent& plate) noexcept {
            return plate.SetRelativeTransform(
                Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d(1.0, 1.0, 0.0)));
        }));
    REQUIRE(rig.bench.surface.rig.Tick());
    CHECK(!rig.CopyTo(copy) && IsSame(rig.bench.CopyAll(), rig.before));
}

// 실패하거나 끝내지 않으면 식생도 줄도 처음과 같다. 고칠 수 없는 레벨은 건드리지 않는다.
TEST(FoliageTools_FailedBaseEditPutsEverythingBack) {
    BaseBench rig(0.0);
    const usize cells = rig.bench.CountCells();
    const Array<FoliageBaseMove> moves = rig.MovesTo(Shifted(60.0, 0.0, 9.0));
    {
        FoliageBaseEdit edit = rig.Begin();
        CHECK(edit.Move(moves.View()) && !IsSame(rig.bench.CopyAll(), rig.before));
    }

    CHECK(IsSame(rig.bench.CopyAll(), rig.before) && rig.AreRowsAt(Vec3d::Zero()));
    rig.bench.sink.canPrepare = false;
    {
        FoliageBaseEdit edit = rig.Begin();
        CHECK(edit.Move(moves.View()));
        CHECK(edit.Finish(rig.changes).Error() == ErrorCode::OutOfMemory);
        CHECK(edit.Move(moves.View()).Error() == ErrorCode::WrongContext);
    }

    CHECK(IsSame(rig.bench.CopyAll(), rig.before) && rig.AreRowsAt(Vec3d::Zero()));
    CHECK(rig.bench.CountCells() == cells && rig.changes.IsEmpty());
    rig.bench.sink.canPrepare = true;
    rig.bench.sink.canEdit = false;
    CHECK(!rig.Follow(Shifted(60.0, 0.0, 9.0)) && rig.bench.sink.recorded == rig.recorded);
    CHECK(IsSame(rig.bench.CopyAll(), rig.before));
}

} // namespace rocks::test::foliage_base_edit_tests_file
#endif
