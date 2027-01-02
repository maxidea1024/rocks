// 액터 식생의 획 시험이다(Docs/Design/Foliage 9.9절, 9.11절 FL2e): 미리보기, 한 번에 만들고 지우기,
// 취소, 실패, 따라 옮기기.
#include "FoliageActorStrokeTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA
#include <FoliageTools/Stroke/FoliageBlockChange.h>

namespace rocks::test::foliage_actor_stroke_tests_file {

namespace {

using namespace rocks::test::foliage_actor_stroke;

} // namespace

// 획 동안에는 저장하지 않는 미리보기만 있다. 미리보기도 자리를 차지하므로 더 놓이지 않는다.
TEST(FoliageTools_ActorStrokeSpawnsOnceAtTheEnd) {
    ActorBench rig;
    const Optional<FoliagePaintType> bush = rig.Bush();
    REQUIRE(bush);
    FoliageStroke stroke = rig.bench.Begin();
    auto painted = stroke.Paint(*bush, StrokeBench::BrushAt(0.0, 0.0));
    REQUIRE(painted);
    CHECK(painted.Value().added == BrushCount);
    CHECK(rig.CountActors(true) == BrushCount && rig.CountActors() == 0);
    auto again = stroke.Paint(*bush, StrokeBench::BrushAt(0.0, 0.0));
    CHECK(again && again.Value().added == 0);

    auto finished = stroke.Finish();
    CHECK(finished && finished.Value());
    CHECK(rig.bench.sink.actorSpawns == 1 && rig.bench.sink.actorDestroys == 0);
    CHECK(rig.CountActors() == BrushCount && rig.IsWhole());
    REQUIRE(rig.bench.surface.rig.Tick());
    for (const FoliageFoundInstance& found : rig.bench.Find(Vec3d::Zero(), 1000.0)) {
        CHECK(!rig.IsListed(rig.ActorOf(found.key)));
    }
}

TEST(FoliageTools_CancelledActorStrokeLeavesNothing) {
    ActorBench rig;
    const Optional<FoliagePaintType> bush = rig.Bush();
    REQUIRE(bush);
    {
        FoliageStroke stroke = rig.bench.Begin();
        REQUIRE(stroke.Paint(*bush, StrokeBench::BrushAt(0.0, 0.0)));
        stroke.Cancel();
    }

    CHECK(rig.CountActors() == 0 && rig.CountActors(true) == 0);
    CHECK(rig.bench.CountAll() == 0 && rig.bench.CountCells() == 0);
    CHECK(rig.bench.sink.actorSpawns == 0 && rig.bench.sink.recorded == 0);
}

// 지운 식생의 Actor는 숨기기만 하고 끝날 때 지운다. 그동안 Outliner에도 나오지 않는다.
TEST(FoliageTools_ActorStrokeHidesErasedActors) {
    ActorBench rig;
    REQUIRE(rig.PaintOnce() == BrushCount);
    const Optional<FoliagePaintType> bush = rig.Bush();
    REQUIRE(bush);
    const Array<FoliageFoundInstance> before = rig.bench.Find(Vec3d::Zero(), 1000.0);
    const ObjectHandle hiddenByUser = rig.ActorOf(before[0].key);
    const ObjectHandle other = rig.ActorOf(before[1].key);
    CHECK(rig.Current().With<Actor>(
        hiddenByUser, [](Actor& actor) noexcept { actor.SetTemporarilyHiddenInEditor(true); }));
    {
        FoliageStroke stroke = rig.bench.Begin();
        auto erased = stroke.Erase(*bush, StrokeBench::BrushAt(0.0, 0.0));
        CHECK(erased && erased.Value().removed == BrushCount);
        REQUIRE(rig.bench.surface.rig.Tick());
        CHECK(rig.CountActors() == BrushCount);
        CHECK(rig.Current().IsActorTemporarilyHiddenInEditor(other) && !rig.IsListed(other));
        stroke.Cancel();
    }

    // 사용자가 숨긴 것은 숨은 채다.
    CHECK(rig.Current().IsActorTemporarilyHiddenInEditor(hiddenByUser));
    CHECK(!rig.Current().IsActorTemporarilyHiddenInEditor(other));
    CHECK(rig.ActorOf(before[1].key) == other && rig.bench.CountAll() == BrushCount);
    REQUIRE(rig.bench.surface.rig.Tick());
    CHECK(!rig.IsListed(other));

    FoliageStroke stroke = rig.bench.Begin({}, 8);
    REQUIRE(stroke.Erase(*bush, StrokeBench::BrushAt(0.0, 0.0)));
    CHECK(stroke.Finish() && rig.bench.sink.actorDestroys == 1);
    CHECK(rig.CountActors() == 0 && rig.bench.CountAll() == 0);
}

// 만들거나 지우다 실패하면 획 전의 상태다.
TEST(FoliageTools_FailedActorStrokePutsEverythingBack) {
    ActorBench rig;
    REQUIRE(rig.PaintOnce() == BrushCount);
    const Optional<FoliagePaintType> bush = rig.Bush();
    REQUIRE(bush);
    const Array<FoliageInstance> before = rig.bench.CopyAll();
    const int32 recorded = rig.bench.sink.recorded;
    const auto paintAndErase = [&]() noexcept {
        FoliageStroke stroke = rig.bench.Begin({}, 9);
        CHECK(stroke.Erase(*bush, StrokeBench::BrushAt(0.0, 0.0)));
        CHECK(stroke.Paint(*bush, StrokeBench::BrushAt(60.0, 0.0)));
        CHECK(stroke.Finish().Error() == ErrorCode::OutOfMemory);
    };
    rig.bench.sink.canSpawnActors = false;
    paintAndErase();
    CHECK(rig.IsWhole() && IsSame(rig.bench.CopyAll(), before));

    // 만든 뒤 지우다 실패하면 만든 것도 지운다.
    rig.bench.sink.canSpawnActors = true;
    rig.bench.sink.canDestroyActors = false;
    paintAndErase();
    CHECK(rig.IsWhole() && IsSame(rig.bench.CopyAll(), before));
    CHECK(rig.bench.sink.recorded == recorded);
}

// 다시 적용한 식생의 Actor가 따라 옮겨지고, 기록을 되돌리면 돌아온다.
TEST(FoliageTools_ActorsFollowReappliedFoliage) {
    ActorBench rig;
    REQUIRE(rig.PaintOnce() == BrushCount);
    const Array<FoliageInstance> before = rig.bench.CopyAll();
    rig.source.reapplyZOffset = true;
    rig.source.zOffset = Interval<float>(20.0f, 30.0f);
    const Optional<FoliagePaintType> bush = rig.Bush();
    REQUIRE(bush);
    FoliageStroke stroke = rig.bench.Begin({}, 10);
    auto applied = stroke.Reapply(*bush, StrokeBench::BrushAt(0.0, 0.0));
    CHECK(applied && applied.Value().changed == BrushCount && applied.Value().removed == 0);
    CHECK(rig.IsWhole() && stroke.Finish() && rig.IsWhole());
    CHECK(rig.bench.sink.actorSpawns == 1 && rig.bench.sink.actorDestroys == 0);
    for (const FoliageBlockChange& change : rig.bench.sink.changes) {
        CHECK(change.actorsBefore.IsEmpty() && change.actorsAfter.IsEmpty());
        CHECK(ApplyFoliageChange(rig.Current(), change, true));
    }

    CHECK(IsSame(rig.bench.CopyAll(), before) && rig.IsWhole());
}

// 기록에는 Actor의 줄이 함께 있다. 되돌리면 표에서 빠지고 다시 하면 같은 번호로 돌아온다.
TEST(FoliageTools_ActorRowsAreRecordedWithInstances) {
    ActorBench rig;
    REQUIRE(rig.PaintOnce() == BrushCount);
    const Array<FoliageFoundInstance> placed = rig.bench.Find(Vec3d::Zero(), 1000.0);
    Array<ObjectHandle> actors(FoliageAllocator());
    for (const FoliageFoundInstance& found : placed) {
        REQUIRE(actors.TryPushBack(rig.ActorOf(found.key)));
    }

    for (const bool toBefore : {true, true, false}) {
        for (const FoliageBlockChange& change : rig.bench.sink.changes) {
            CHECK(change.actorsAfter.Size() == change.after.Size());
            CHECK(ApplyFoliageChange(rig.Current(), change, toBefore));
        }

        for (usize index = 0; index < placed.Size(); ++index) {
            CHECK(rig.ActorOf(placed[index].key) == (toBefore ? ObjectHandle{} : actors[index]));
        }
    }

    CHECK(rig.IsWhole());
}

// attachToBase를 끄면 바닥을 기억하지 않는다.
TEST(FoliageTools_DetachedActorsHaveNoBase) {
    for (const bool attaches : {true, false}) {
        ActorBench rig;
        rig.source.attachToBase = attaches;
        REQUIRE(rig.PaintOnce() == BrushCount);
        for (const FoliageInstance& instance : rig.bench.CopyAll()) {
            CHECK((instance.base == FoliageInstance::NoBase) != attaches);
        }
    }
}

} // namespace rocks::test::foliage_actor_stroke_tests_file
#endif
