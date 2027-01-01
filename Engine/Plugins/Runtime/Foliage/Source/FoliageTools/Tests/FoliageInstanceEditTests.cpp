// 고른 식생 고치기의 시험이다(Docs/Design/Foliage 11.5절, 11.14절 FL3a2): 옮기기, 복사, 지우기, 칸
// 넘기, 바닥에 붙이기, 실패.
#include "FoliageEditTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA
#include <FoliageTools/Placement/FoliagePlacementRules.h>

namespace rocks::test::foliage_instance_edit_tests_file {

namespace {

using namespace rocks::test::foliage_edit;

// 칸 하나 안에서 칠하는 자리다. 원점은 칸 넷의 모서리다.
constexpr double Inside = 1000.0;
constexpr float Slope = 0.2f;

// 둘레의 모든 면에서 법선을 섞는다.
void FillAveraged(FoliageTypeStaticMesh& type) noexcept {
    FillGrass(type);
    type.averageNormal = true;
    type.averageNormalSingleComponent = false;
}

void FillRaised(FoliageTypeStaticMesh& type) noexcept {
    FillGrass(type);
    type.zOffset = Interval<float>(3.0f, 4.0f);
}

// 넓은 판에 풀을 칠해 둔 World다.
struct EditBench {
    explicit EditBench(double place = Inside, SurfaceBench::EditGrass edit = &FillGrass,
                       float slope = 0.0f) noexcept
        : bench(edit) {
        plate = bench.surface.AddPlate(0.0, 0.0, 3000.0, {}, slope);
        REQUIRE(bench.PaintOnce(place, place) > 0 && bench.surface.rig.Settle());
        keys = AllKeys(bench);
        before = bench.CopyAll();
        recorded = bench.sink.recorded;
    }

    World& Current() noexcept {
        return bench.Current();
    }

    int32 Recorded() noexcept {
        return bench.sink.recorded - recorded;
    }

    FoliageInstanceEdit Begin() noexcept {
        return BeginEdit(bench, keys.View());
    }

    // 고른 것을 모두 바닥에 붙이고 끝낸다.
    FoliageSnapOutcome Snap(Span<const FoliageInstanceKey> chosen) noexcept {
        const FoliagePaintType* const types[] = {&*bench.grass};
        FoliageInstanceEdit edit = BeginEdit(bench, chosen);
        auto snapped = edit.SnapToGround(Span<const FoliagePaintType* const>(types));
        CHECK(snapped && edit.Finish(changes));
        return snapped ? snapped.Value() : FoliageSnapOutcome{};
    }

    StrokeBench bench;
    ObjectHandle plate;
    Array<FoliageInstanceKey> keys{FoliageAllocator()};
    Array<FoliageInstance> before{FoliageAllocator()};
    Array<FoliageKeyChange> changes{FoliageAllocator()};
    int32 recorded = 0;
};

bool IsSameTurn(const Quaternion<float>& left, const Quaternion<float>& right) noexcept {
    const Vector3<float> front(1.0f, 0.0f, 0.0f);
    const Vector3<float> up(0.0f, 0.0f, 1.0f);
    return (left.RotateVector(front) - right.RotateVector(front)).Length() < 1.0e-3f &&
           (left.RotateVector(up) - right.RotateVector(up)).Length() < 1.0e-3f;
}

Quatd Turn(const Vec3d& axis, double radians) noexcept {
    auto made = Quatd::TryFromAxisAngle(axis, radians);
    CHECK(made);
    return made ? made.Value() : Quatd::Identity();
}

} // namespace

// 여러 번 옮겨도 처음 자리에서 센다. 띄운 높이는 0이 되고 바닥은 그대로다.
TEST(FoliageTools_EditMovesFromTheStart) {
    EditBench rig(Inside, &FillRaised);
    Array<Vec3d> places(FoliageAllocator());
    for (const FoliageInstanceKey& key : rig.keys) {
        REQUIRE(places.TryPushBack(PlaceOf(rig.Current(), key)));
        CHECK(ValueOf(rig.Current(), key).zOffset > 2.9f);
    }

    FoliageInstanceEdit edit = rig.Begin();
    CHECK(edit.Count() == rig.keys.Size() && edit.RefusedByLevel() == 0);
    CHECK(edit.Move(Shift(30.0, 0.0, 5.0)) && edit.Move(Shift(-7.0, 12.0, 2.0)));
    CHECK(rig.Recorded() == 0);
    auto finished = edit.Finish(rig.changes);
    CHECK(finished && finished.Value() && rig.Recorded() == 1 && rig.changes.IsEmpty());
    for (usize index = 0; index < rig.keys.Size(); ++index) {
        const FoliageInstance value = ValueOf(rig.Current(), rig.keys[index]);
        const Vec3d expected = places[index] + Vec3d(-7.0, 12.0, 2.0);
        CHECK((PlaceOf(rig.Current(), rig.keys[index]) - expected).Length() < Tolerance);
        CHECK(value.zOffset == 0.0f && value.base == rig.before[index].base);
        CHECK(value.rotation == rig.before[index].rotation);
    }

    CHECK(Replay(rig.Current(), rig.bench.sink.changes, true));
    CHECK(IsSame(rig.bench.CopyAll(), rig.before));
    CHECK(edit.Move({}).Error() == ErrorCode::WrongContext && edit.Count() == 0);
}

// 제자리로 돌아오면 기록이 없다. 틀린 값은 아무것도 바꾸지 않는다.
TEST(FoliageTools_EditWithoutChangeRecordsNothing) {
    EditBench rig;
    FoliageInstanceEdit edit = rig.Begin();
    REQUIRE(edit.Move(Shift(30.0, 0.0, 0.0)) && edit.Move({}));
    CHECK(IsSame(rig.bench.CopyAll(), rig.before));
    FoliageEditDelta flat;
    flat.scale = Vec3d(1.0, 0.0, 1.0);
    CHECK(edit.Move(flat).Error() == ErrorCode::InvalidArgument);
    FoliageEditDelta endless;
    endless.translation = Vec3d(platform::PlatformMath::Infinity<double>(), 0.0, 0.0);
    CHECK(edit.Move(endless).Error() == ErrorCode::InvalidArgument);
    CHECK(IsSame(rig.bench.CopyAll(), rig.before));
    auto finished = edit.Finish(rig.changes);
    CHECK(finished && !finished.Value() && rig.Recorded() == 0);
}

// 회전과 크기는 식생마다 제자리에서 준다. 돌린 뒤 바닥에 붙여도 손으로 돌린 것이 남는다.
TEST(FoliageTools_EditTurnsInPlaceAndSurvivesSnapping) {
    EditBench rig(0.0, &FillGrass, Slope);
    FoliageEditDelta delta;
    delta.rotation = Turn(Vec3d(0.0, 0.0, 1.0), math::HalfPi<double>);
    delta.scale = Vec3d(2.0, 1.0, 0.5);
    {
        FoliageInstanceEdit edit = rig.Begin();
        CHECK(edit.Move(delta) && edit.Finish(rig.changes) && rig.changes.IsEmpty());
    }

    const Array<FoliageInstance> turned = rig.bench.CopyAll();
    REQUIRE(turned.Size() == rig.before.Size());
    for (usize index = 0; index < turned.Size(); ++index) {
        const FoliageInstance& was = rig.before[index];
        const FoliageInstance& now = turned[index];
        CHECK(now.position == was.position);
        CHECK((now.flags & FoliageInstance::AlignToNormal) != 0);
        CHECK(IsSameTurn(now.rotation, Quaternion<float>(delta.rotation * Quatd(was.rotation))));
        CHECK(math::Abs(now.scale.x - was.scale.x * 2.0f) < 1.0e-4f);
        CHECK(math::Abs(now.scale.z - was.scale.z * 0.5f) < 1.0e-4f);
    }

    const FoliageSnapOutcome snapped = rig.Snap(rig.keys.View());
    CHECK(snapped.snapped == rig.keys.Size() && snapped.missed == 0);
    const Array<FoliageInstance> again = rig.bench.CopyAll();
    for (usize index = 0; index < again.Size(); ++index) {
        CHECK(IsSameTurn(again[index].rotation, turned[index].rotation));
        CHECK(!IsSameTurn(again[index].rotation, rig.before[index].rotation));
    }
}

// 다른 칸으로 옮긴 식생은 그 칸의 새 번호를 받는다. 바닥은 저장된 변환까지 같다.
TEST(FoliageTools_EditCrossesCells) {
    EditBench rig(0.0);
    REQUIRE(rig.bench.CountCells() == 4);
    Array<Vec3d> places(FoliageAllocator());
    for (const FoliageInstanceKey& key : rig.keys) {
        REQUIRE(places.TryPushBack(PlaceOf(rig.Current(), key)));
    }

    FoliageInstanceEdit edit = rig.Begin();
    REQUIRE(edit.Move(Shift(300.0, 0.0, 0.0)));
    auto finished = edit.Finish(rig.changes);
    CHECK(finished && finished.Value() && rig.Recorded() == 1);
    usize crossed = 0;
    for (usize index = 0; index < rig.keys.Size(); ++index) {
        const FoliageInstanceKey& was = rig.keys[index];
        const FoliageInstanceKey now = Follow(rig.changes, was);
        const Vec3d expected = places[index] + Vec3d(300.0, 0.0, 0.0);
        CHECK((PlaceOf(rig.Current(), now) - expected).Length() < Tolerance);
        CHECK(ValueOf(rig.Current(), now).base != FoliageInstance::NoBase);
        CHECK((places[index].x < 0.0) == !(now == was));
        if (!(now == was)) {
            ++crossed;
            CHECK(ValueOf(rig.Current(), was).id == 0 && now.cell != was.cell);
        }
    }

    CHECK(crossed == rig.changes.Size() && crossed != 0 && crossed != rig.keys.Size());
    CHECK(rig.bench.CountCells() == 4 && rig.bench.CountAll() == rig.keys.Size());
    const Array<FoliageInstance> after = rig.bench.CopyAll();
    CHECK(Replay(rig.Current(), rig.bench.sink.changes, true));
    CHECK(IsSame(rig.bench.CopyAll(), rig.before));
    CHECK(Replay(rig.Current(), rig.bench.sink.changes, false));
    CHECK(IsSame(rig.bench.CopyAll(), after));
}

// 칸이 없으면 만들고, 실패하면 만든 칸까지 없앤다.
TEST(FoliageTools_FailedEditPutsEverythingBack) {
    EditBench rig;
    const usize cells = rig.bench.CountCells();
    rig.bench.sink.canPrepare = false;
    {
        FoliageInstanceEdit edit = rig.Begin();
        REQUIRE(edit.Move(Shift(20000.0, 0.0, 0.0)));
        CHECK(edit.Finish(rig.changes).Error() == ErrorCode::OutOfMemory);
        CHECK(rig.changes.IsEmpty() && edit.Count() == 0);
    }

    CHECK(IsSame(rig.bench.CopyAll(), rig.before) && rig.bench.CountCells() == cells);
    rig.bench.sink.canPrepare = true;
    {
        // 기록이 닫히면 고치던 것을 되돌리고 끝난다.
        FoliageInstanceEdit edit = rig.Begin();
        REQUIRE(edit.Move(Shift(20.0, 0.0, 0.0)));
        rig.bench.sink.isOpen = false;
        CHECK(edit.Move(Shift(30.0, 0.0, 0.0)).Error() == ErrorCode::Cancelled);
        CHECK(edit.Move({}).Error() == ErrorCode::WrongContext);
        CHECK(!FoliageInstanceEdit::Begin(rig.Current(), rig.bench.sink, rig.keys.View()));
        rig.bench.sink.isOpen = true;
    }

    CHECK(IsSame(rig.bench.CopyAll(), rig.before) && rig.Recorded() == 0);
    FoliageInstanceEdit edit = rig.Begin();
    REQUIRE(edit.Move(Shift(20000.0, 0.0, 0.0)));
    CHECK(edit.Finish(rig.changes) && rig.changes.Size() == rig.keys.Size());
    CHECK(rig.bench.CountCells() == cells + 1);
}

TEST(FoliageTools_EditWithoutANewCellPutsEverythingBack) {
    EditBench rig;
    rig.bench.sink.canSpawnCells = false;
    FoliageInstanceEdit edit = rig.Begin();
    REQUIRE(edit.Move(Shift(20000.0, 0.0, 0.0)));
    CHECK(edit.Finish(rig.changes).Error() == ErrorCode::OutOfMemory && rig.changes.IsEmpty());
    CHECK(IsSame(rig.bench.CopyAll(), rig.before) && rig.Recorded() == 0);
}

// 고칠 수 없는 레벨의 것, 없는 것, 겹친 것은 뺀다.
TEST(FoliageTools_EditSkipsWhatItCannotChange) {
    EditBench rig;
    FoliageInstanceKey gone = rig.keys[0];
    gone.id = 9999;
    const FoliageInstanceKey chosen[] = {rig.keys[1], gone, rig.keys[0], rig.keys[1],
                                         FoliageInstanceKey{}};
    {
        FoliageInstanceEdit edit = BeginEdit(rig.bench, Span<const FoliageInstanceKey>(chosen));
        CHECK(edit.Count() == 2);
    }

    rig.bench.sink.canEdit = false;
    FoliageInstanceEdit edit = rig.Begin();
    CHECK(edit.Count() == 0 && edit.RefusedByLevel() == rig.keys.Size());
    CHECK(edit.Move(Shift(5.0, 0.0, 0.0)));
    auto finished = edit.Finish(rig.changes);
    CHECK(finished && !finished.Value() && IsSame(rig.bench.CopyAll(), rig.before));
}

// 사본만 옮겨지고, 옮기지 않은 사본은 남지 않는다.
TEST(FoliageTools_EditDuplicates) {
    EditBench rig;
    {
        FoliageInstanceEdit edit = rig.Begin();
        CHECK(edit.Duplicate() && rig.bench.CountAll() == rig.keys.Size() * 2);
        auto finished = edit.Finish(rig.changes);
        CHECK(finished && !finished.Value() && rig.changes.IsEmpty() && rig.Recorded() == 0);
    }

    CHECK(IsSame(rig.bench.CopyAll(), rig.before));
    FoliageInstanceEdit edit = rig.Begin();
    // 먼저 옮긴 것은 처음 자리로 돌아간다.
    CHECK(edit.Move(Shift(0.0, 50.0, 0.0)) && edit.Duplicate());
    CHECK(edit.Duplicate().Error() == ErrorCode::InvalidArgument);
    CHECK(edit.Move(Shift(400.0, 0.0, 0.0)) && edit.Finish(rig.changes));
    CHECK(rig.changes.Size() == rig.keys.Size() && rig.Recorded() == 1);
    for (usize index = 0; index < rig.keys.Size(); ++index) {
        const FoliageInstanceKey copy = Follow(rig.changes, rig.keys[index]);
        CHECK(ValueOf(rig.Current(), rig.keys[index]) == rig.before[index]);
        CHECK((PlaceOf(rig.Current(), copy) - PlaceOf(rig.Current(), rig.keys[index]) -
               Vec3d(400.0, 0.0, 0.0))
                  .Length() < Tolerance);
    }

    CHECK(Replay(rig.Current(), rig.bench.sink.changes, true));
    CHECK(IsSame(rig.bench.CopyAll(), rig.before));
}

// 손으로 복제한 것은 볼륨의 것이 아니다. 원본은 그대로다.
TEST(FoliageTools_DuplicatesAreNotOwnedByAVolume) {
    EditBench rig;
    const Guid volume{7, 7};
    REQUIRE(OwnAll(rig.Current(), rig.keys, volume));
    FoliageInstanceEdit edit = rig.Begin();
    CHECK(edit.Duplicate() && edit.Move(Shift(400.0, 0.0, 0.0)) && edit.Finish(rig.changes));
    REQUIRE(rig.changes.Size() == rig.keys.Size());
    for (const FoliageInstanceKey& key : rig.keys) {
        CHECK(VolumeOf(rig.Current(), key) == volume);
        CHECK(ValueOf(rig.Current(), Follow(rig.changes, key)).volume == FoliageInstance::NoVolume);
    }
}

TEST(FoliageTools_EditRemoves) {
    EditBench rig;
    FoliageInstanceEdit edit = BeginEdit(rig.bench, rig.keys.View().Slice(0, 3));
    // 지운 뒤의 제자리 옮기기가 지운 것을 되살리지 않는다.
    CHECK(edit.Remove() && edit.Count() == 0 && edit.Move({}));
    auto finished = edit.Finish(rig.changes);
    CHECK(finished && finished.Value() && rig.changes.IsEmpty() && rig.Recorded() == 1);
    CHECK(rig.bench.CountAll() == rig.keys.Size() - 3);
    CHECK(Replay(rig.Current(), rig.bench.sink.changes, true));
    CHECK(IsSame(rig.bench.CopyAll(), rig.before));
}

// 칸을 넘어도 같은 Actor다. 지우고 다시 만들지 않는다.
TEST(FoliageTools_ActorsCrossCellsWithTheirPlants) {
    ActorBench rig;
    REQUIRE(rig.PaintOnce() == BrushCount);
    const Array<FoliageInstanceKey> keys = AllKeys(rig.bench);
    Array<ObjectHandle> actors(FoliageAllocator());
    for (const FoliageInstanceKey& key : keys) {
        REQUIRE(actors.TryPushBack(rig.ActorOf(key)));
    }

    const auto areSame = [&](const Array<FoliageKeyChange>& changes) noexcept {
        for (usize index = 0; index < keys.Size(); ++index) {
            if (rig.ActorOf(Follow(changes, keys[index])) != actors[index]) {
                return false;
            }
        }

        return true;
    };
    Array<FoliageKeyChange> changes(FoliageAllocator());
    FoliageInstanceEdit edit = BeginEdit(rig.bench, keys.View());
    CHECK(edit.Move(Shift(300.0, 0.0, 0.0)) && rig.IsWhole());
    CHECK(edit.Finish(changes) && !changes.IsEmpty());
    CHECK(rig.bench.sink.actorSpawns == 1 && rig.bench.sink.actorDestroys == 0);
    CHECK(rig.IsWhole() && areSame(changes));
    REQUIRE(rig.bench.surface.rig.Tick());
    CHECK(!rig.IsListed(actors[0]));
    const Array<FoliageKeyChange> none(FoliageAllocator());
    CHECK(Replay(rig.Current(), rig.bench.sink.changes, true));
    CHECK(rig.IsWhole() && areSame(none));
    CHECK(Replay(rig.Current(), rig.bench.sink.changes, false));
    CHECK(rig.IsWhole() && areSame(changes));
}

// 이미 지워진 Actor가 있어도 옮겨진다. 옮기는 일이 그 Actor를 되살리지는 않는다.
TEST(FoliageTools_PlantsWithoutTheirActorCrossCells) {
    ActorBench rig;
    REQUIRE(rig.PaintOnce() == BrushCount);
    const Array<FoliageInstanceKey> keys = AllKeys(rig.bench);
    usize lost = keys.Size();
    for (usize index = 0; index < keys.Size() && lost == keys.Size(); ++index) {
        lost = PlaceOf(rig.Current(), keys[index]).x < 0.0 ? index : lost;
    }

    REQUIRE(lost < keys.Size() && rig.Current().DestroyActor(rig.ActorOf(keys[lost])));
    REQUIRE(rig.bench.surface.rig.Tick() && rig.ActorOf(keys[lost]).IsNull());
    Array<FoliageKeyChange> changes(FoliageAllocator());
    {
        // 그 식생 하나만 옮긴다. 지울 Actor가 하나도 없는 길이다.
        FoliageInstanceEdit edit =
            BeginEdit(rig.bench, Span<const FoliageInstanceKey>(&keys[lost], 1));
        CHECK(edit.Move(Shift(300.0, 0.0, 0.0)) && edit.Finish(changes) && changes.Size() == 1);
        CHECK(Replay(rig.Current(), rig.bench.sink.changes, true));
    }

    FoliageInstanceEdit edit = BeginEdit(rig.bench, keys.View());
    CHECK(edit.Move(Shift(300.0, 0.0, 0.0)) && edit.Finish(changes));
    CHECK(rig.bench.sink.actorSpawns == 1 && rig.bench.sink.actorDestroys == 0);
    CHECK(rig.CountActors() == BrushCount - 1 && rig.CountActors(true) == 0);
    for (usize index = 0; index < keys.Size(); ++index) {
        CHECK(rig.ActorOf(Follow(changes, keys[index])).IsNull() == (index == lost));
    }
}

// 옮긴 뒤 지우면 Actor를 처음 자리로 돌려놓고 지운다. 되돌리기가 그 자리에 되살린다.
TEST(FoliageTools_RemovedActorsAreRecordedWhereTheyWere) {
    ActorBench rig;
    REQUIRE(rig.PaintOnce() == BrushCount);
    const Array<FoliageInstanceKey> keys = AllKeys(rig.bench);
    Array<Vec3d> places(FoliageAllocator());
    for (const FoliageInstanceKey& key : keys) {
        REQUIRE(places.TryPushBack(PlaceOf(rig.Current(), key)));
    }

    Array<FoliageKeyChange> changes(FoliageAllocator());
    FoliageInstanceEdit edit = BeginEdit(rig.bench, keys.View());
    CHECK(edit.Move(Shift(40.0, 0.0, 0.0)) && edit.Remove() && edit.Finish(changes));
    CHECK(rig.CountActors() == 0 && rig.bench.sink.destroyedAt.Size() == keys.Size());
    for (const Vec3d& place : places) {
        bool isFound = false;
        for (const Vec3d& at : rig.bench.sink.destroyedAt) {
            isFound = isFound || (at - place).Length() < Tolerance;
        }

        CHECK(isFound);
    }
}

// 사본의 Actor는 끝날 때 만든다. 그동안의 미리보기는 사본을 따라다닌다.
TEST(FoliageTools_DuplicatedActorsAreNew) {
    ActorBench rig;
    REQUIRE(rig.PaintOnce() == BrushCount);
    const Array<FoliageInstanceKey> keys = AllKeys(rig.bench);
    Array<FoliageKeyChange> changes(FoliageAllocator());
    {
        FoliageInstanceEdit edit = BeginEdit(rig.bench, keys.View());
        CHECK(edit.Duplicate() && edit.Move(Shift(300.0, 0.0, 0.0)));
        CHECK(rig.CountActors(true) == BrushCount && rig.CountActors() == BrushCount);
        usize moved = 0;
        World& world = rig.Current();
        world.ForEachActorWithPreviews([&](ObjectHandle actor) noexcept {
            moved += world.IsEditorPreviewActor(actor) && rig.PlaceOf(actor).x > 150.0 ? 1 : 0;
        });
        CHECK(moved == BrushCount);
        edit.Cancel();
    }

    CHECK(rig.IsWhole() && rig.bench.CountAll() == BrushCount);
    rig.bench.sink.canSpawnActors = false;
    {
        FoliageInstanceEdit edit = BeginEdit(rig.bench, keys.View());
        CHECK(edit.Duplicate() && edit.Move(Shift(300.0, 0.0, 0.0)));
        CHECK(edit.Finish(changes).Error() == ErrorCode::OutOfMemory && changes.IsEmpty());
    }

    CHECK(rig.IsWhole() && rig.bench.CountAll() == BrushCount);
    rig.bench.sink.canSpawnActors = true;
    rig.bench.sink.actorSpawns = 1;
    FoliageInstanceEdit edit = BeginEdit(rig.bench, keys.View());
    CHECK(edit.Duplicate() && edit.Move(Shift(300.0, 0.0, 0.0)) && edit.Finish(changes));
    CHECK(rig.bench.sink.actorSpawns == 2 && rig.bench.sink.actorDestroys == 0);
    CHECK(rig.IsWhole() && rig.CountActors() == BrushCount * 2);
    for (const FoliageInstanceKey& key : keys) {
        CHECK(rig.ActorOf(key) != rig.ActorOf(Follow(changes, key)));
    }
}

// 띄운 풀이 바닥으로 돌아온다. 아래에 아무것도 없으면 그대로고 기록도 없다.
TEST(FoliageTools_SnapFindsTheGround) {
    EditBench rig;
    {
        FoliageInstanceEdit edit = rig.Begin();
        CHECK(edit.Move(Shift(0.0, 0.0, 250.0)) && edit.Finish(rig.changes));
    }

    REQUIRE(rig.bench.surface.rig.Tick());
    // 다른 레벨의 판은 지나간다.
    auto level = rig.Current().CreateLevel("Other");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    (void)rig.bench.surface.AddPlate(100.0, 0.0, 3000.0, rig.bench.surface.AddActor(params));
    const FoliageSnapOutcome snapped = rig.Snap(rig.keys.View());
    CHECK(snapped.snapped == rig.keys.Size() && snapped.missed == 0);
    for (const FoliageInstanceKey& key : rig.keys) {
        CHECK(IsNear(PlaceOf(rig.Current(), key).z, 0.0));
        CHECK(ValueOf(rig.Current(), key).base != FoliageInstance::NoBase);
    }

    {
        FoliageInstanceEdit edit = rig.Begin();
        CHECK(edit.Move(Shift(0.0, 0.0, -50.0)) && edit.Finish(rig.changes));
    }

    const int32 recorded = rig.Recorded();
    const FoliageSnapOutcome missed = rig.Snap(rig.keys.View());
    CHECK(missed.snapped == 0 && missed.missed == rig.keys.Size() && rig.Recorded() == recorded);

    // 종류의 규칙을 주지 않으면 그대로 둔다.
    FoliageInstanceEdit edit = rig.Begin();
    auto waiting = edit.SnapToGround({});
    CHECK(waiting && waiting.Value().waitingForType == rig.keys.Size());
}

// 다른 레벨의 기운 판은 섞는 법선에도 들지 않는다.
TEST(FoliageTools_SnapAveragesOnlyItsOwnLevel) {
    EditBench rig(Inside, &FillAveraged);
    {
        FoliageInstanceEdit edit = rig.Begin();
        CHECK(edit.Move(Shift(0.0, 0.0, 250.0)) && edit.Finish(rig.changes));
    }

    REQUIRE(rig.bench.surface.rig.Tick());
    auto level = rig.Current().CreateLevel("Other");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    (void)rig.bench.surface.AddPlate(100.0, Inside, 3000.0, rig.bench.surface.AddActor(params),
                                     Slope);
    CHECK(rig.Snap(rig.keys.View()).snapped == rig.keys.Size());
    for (usize index = 0; index < rig.keys.Size(); ++index) {
        const FoliageInstance value = ValueOf(rig.Current(), rig.keys[index]);
        CHECK(IsNear(PlaceOf(rig.Current(), rig.keys[index]).z, 0.0));
        CHECK(IsSameTurn(value.rotation, rig.before[index].rotation));
    }
}

// 겹쳐 선 나무 둘을 함께 붙이면 서로를 보지 않는다. 하나만 붙이면 아래 나무 위에 선다.
TEST(FoliageTools_SnapIgnoresTheOtherSelectedPlants) {
    for (const bool both : {true, false}) {
        StrokeBench bench;
        const ObjectHandle plate = bench.surface.AddPlate(0.0);
        const ObjectHandle low = bench.surface.AddTree(Vec3d(0.0, 0.0, 0.0), plate, 1);
        const ObjectHandle high = bench.surface.AddTree(Vec3d(0.0, 0.0, 100.0), plate, 2);
        FoliageTypeStaticMesh source(FoliageAllocator());
        SoftObjectRef<FoliageType> type(FoliageAllocator());
        REQUIRE(type.TryAssign(asset_test::FixedId(TreeType), StringView()));
        auto tree = FoliagePaintType::Capture(bench.Current(), type, source);
        REQUIRE(tree);
        const FoliagePaintType* const types[] = {&tree.Value()};
        const FoliageInstanceKey keys[] = {FoliageInstanceKey{high, 0, 1},
                                           FoliageInstanceKey{low, 0, 1}};
        FoliageInstanceEdit edit =
            BeginEdit(bench, Span<const FoliageInstanceKey>(keys, both ? 2 : 1));
        auto snapped = edit.SnapToGround(Span<const FoliagePaintType* const>(types));
        CHECK(snapped && snapped.Value().snapped == (both ? 2u : 1u));
        Array<FoliageKeyChange> changes(FoliageAllocator());
        CHECK(edit.Finish(changes) && changes.IsEmpty());
        CHECK(IsNear(PlaceOf(bench.Current(), keys[0]).z, both ? 0.0 : 20.0));
        CHECK(IsNear(PlaceOf(bench.Current(), keys[1]).z, 0.0));
        CHECK(ValueOf(bench.Current(), keys[0]).base != FoliageInstance::NoBase);
    }
}

} // namespace rocks::test::foliage_instance_edit_tests_file
#endif
