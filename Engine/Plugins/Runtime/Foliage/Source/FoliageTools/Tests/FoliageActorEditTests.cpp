// 액터 식생과 그 Actor를 맞추는 명령의 시험이다(Docs/Design/Foliage 9.9절, 9.11절 FL2e): 다시
// 만들기, 빼기, 넣기, 모양 재기.
#include "FoliageActorStrokeTestSupport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <FoliageTools/Actors/FoliageActorEdits.h>
#include <FoliageTools/Actors/FoliageActorTraits.h>
#include <FoliageTools/Actors/FoliageActorProbe.h>
#include <World/Primitives/TriggerSphere.generated.h>
#include <World/Primitives/TriggerSphere.h>

namespace rocks::test::foliage_actor_edit_tests_file {

namespace {

using namespace rocks::test::foliage_actor_stroke;

// 칠한 액터 식생이 있는 World다.
struct EditBench : ActorBench {
    EditBench() noexcept {
        REQUIRE(PaintOnce() == BrushCount);
        placed = bench.Find(Vec3d::Zero(), 1000.0);
        recorded = bench.sink.recorded;
    }

    Result<usize> Respawn() noexcept {
        return RespawnFoliageActors(Current(), bench.type, FoliageActorTraits::Of(source),
                                    bench.sink);
    }

    // 다시 만들어야 하는 수다.
    usize Stale() noexcept {
        const auto stale =
            CountStaleFoliageActors(Current(), bench.type, FoliageActorTraits::Of(source));
        CHECK(stale);
        return stale ? stale.Value() : NumericLimits<usize>::Max();
    }

    Result<usize> Include(Span<const ObjectHandle> actors) noexcept {
        return IncludeFoliageActors(Current(), actors, bench.type, FoliageActorTraits::Of(source),
                                    bench.sink);
    }

    // 식생이 아닌 Actor를 놓는다.
    template <class Class>
    ObjectHandle SpawnLoose(const Vec3d& place) noexcept {
        Transform at;
        at.translation = place;
        const SpawnParams params = SpawnParams::At(at);
        auto actor = Current().SpawnActor<Class>(params);
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    // 이번 명령이 기록한 수다.
    int32 Recorded() noexcept {
        return bench.sink.recorded - recorded;
    }

    Array<FoliageFoundInstance> placed{FoliageAllocator()};
    int32 recorded = 0;
};

} // namespace

TEST(FoliageTools_RespawnMakesMissingActors) {
    EditBench rig;
    auto none = rig.Respawn();
    CHECK(none && none.Value() == 0 && rig.Recorded() == 0);

    REQUIRE(rig.Current().DestroyActor(rig.ActorOf(rig.placed[3].key)));
    auto one = rig.Respawn();
    CHECK(one && one.Value() == 1 && rig.Recorded() == 1);
    CHECK(rig.IsWhole() && rig.bench.CountAll() == BrushCount);
}

// 클래스를 바꾸면 모두 다시 만든다. 실패하면 옛 Actor가 그대로 있다.
TEST(FoliageTools_RespawnFollowsTheClass) {
    EditBench rig;
    rig.source.actorClass = ClassRef<Actor>::Of<TriggerSphere>();
    rig.bench.sink.canDestroyActors = false;
    CHECK(rig.Respawn().Error() == ErrorCode::OutOfMemory);
    CHECK(rig.IsWhole() && rig.Recorded() == 0);

    rig.bench.sink.canDestroyActors = true;
    auto renewed = rig.Respawn();
    CHECK(renewed && renewed.Value() == BrushCount && rig.Recorded() == 1);
    CHECK(rig.CountActors() == 0);
    for (const FoliageFoundInstance& found : rig.placed) {
        const ObjectHandle actor = rig.ActorOf(found.key);
        CHECK(rig.Current().With<TriggerSphere>(actor, [](TriggerSphere&) noexcept {}));
        CHECK((rig.PlaceOf(actor) - found.position).Length() < Tolerance);
    }

    rig.source.actorClass = {};
    CHECK(rig.Respawn().Error() == ErrorCode::InvalidArgument);
}

TEST(FoliageTools_RespawnForgetsBasesOfDetachedTypes) {
    EditBench rig;
    rig.source.attachToBase = false;
    rig.bench.sink.canEdit = false;
    auto refused = rig.Respawn();
    CHECK(refused && refused.Value() == 0);
    rig.bench.sink.canEdit = true;
    auto freed = rig.Respawn();
    CHECK(freed && freed.Value() == BrushCount && rig.IsWhole());
    CHECK(rig.bench.sink.actorSpawns == 1 && rig.bench.sink.actorDestroys == 0);
    for (const FoliageInstance& instance : rig.bench.CopyAll()) {
        CHECK(instance.base == FoliageInstance::NoBase);
    }
}

// 세는 것은 다시 만들 때와 같은 수고, 아무것도 바꾸지 않는다. 고칠 수 없는 레벨의 것도 센다.
TEST(FoliageTools_StaleActorsAreCounted) {
    EditBench rig;
    CHECK(rig.Stale() == 0);
    REQUIRE(rig.Current().DestroyActor(rig.ActorOf(rig.placed[3].key)));
    CHECK(rig.Stale() == 1);
    rig.source.actorClass = ClassRef<Actor>::Of<TriggerSphere>();
    rig.bench.sink.canEdit = false;
    CHECK(rig.Stale() == BrushCount && rig.Recorded() == 0);
    rig.bench.sink.canEdit = true;
    auto renewed = rig.Respawn();
    CHECK(renewed && renewed.Value() == BrushCount && rig.Stale() == 0);
    rig.source.attachToBase = false;
    // 바탕을 놓을 것과 Actor를 다시 만들 것이 겹치면 한 번 센다.
    REQUIRE(rig.Current().DestroyActor(rig.ActorOf(rig.placed[2].key)));
    CHECK(rig.Stale() == BrushCount);
    rig.source.staticMeshOnly = true;
    CHECK(rig.Stale() == BrushCount);
    rig.source.actorClass = {};
    CHECK(CountStaleFoliageActors(rig.Current(), rig.bench.type, FoliageActorTraits::Of(rig.source))
              .Error() == ErrorCode::InvalidArgument);
}

// 뺀 Actor는 보통 Actor로 남고, 다시 넣으면 같은 Actor가 같은 자리의 식생이 된다.
TEST(FoliageTools_ActorsLeaveAndRejoinFoliage) {
    EditBench rig;
    const FoliageInstanceKey keys[] = {rig.placed[4].key, rig.placed[1].key, rig.placed[4].key};
    const ObjectHandle actors[] = {rig.ActorOf(keys[0]), rig.ActorOf(keys[1]),
                                   rig.ActorOf(keys[0])};
    const Vec3d place = rig.PlaceOf(actors[0]);
    auto excluded =
        ExcludeFoliageActors(rig.Current(), Span<const FoliageInstanceKey>(keys), rig.bench.sink);
    CHECK(excluded && excluded.Value() == 2 && rig.Recorded() == 1);
    REQUIRE(rig.bench.surface.rig.Tick());
    CHECK(rig.bench.CountAll() == BrushCount - 2 && rig.CountActors() == BrushCount);
    CHECK(rig.IsListed(actors[0]) && rig.IsListed(actors[1]));

    auto included = rig.Include(Span<const ObjectHandle>(actors));
    CHECK(included && included.Value() == 2 && rig.Recorded() == 2);
    CHECK(rig.IsWhole() && (rig.PlaceOf(actors[0]) - place).Length() < Tolerance);
    CHECK(rig.bench.sink.actorSpawns == 1 && rig.bench.sink.actorDestroys == 0);
    for (const FoliageInstance& instance : rig.bench.CopyAll()) {
        CHECK(instance.base != FoliageInstance::NoBase);
    }

    // 이미 식생이면 Tick이 돌기 전에도 다시 넣지 않는다.
    auto again = rig.Include(Span<const ObjectHandle>(actors));
    CHECK(again && again.Value() == 0 && rig.Recorded() == 2);
    REQUIRE(rig.bench.surface.rig.Tick());
    CHECK(!rig.IsListed(actors[0]));
}

// 다른 클래스는 넣지 않는다. 칸이 없는 자리면 만들고, 실패하면 그 칸도 지운다.
TEST(FoliageTools_IncludePicksExactClassAndMakesCells) {
    EditBench rig;
    const Vec3d farAway(100000.0, 0.0, 500.0);
    const ObjectHandle actors[] = {rig.SpawnLoose<TriggerSphere>(farAway),
                                   rig.SpawnLoose<TriggerBox>(farAway)};
    const usize cells = rig.bench.CountCells();
    rig.bench.sink.canPrepare = false;
    CHECK(rig.Include(Span<const ObjectHandle>(actors)).Error() == ErrorCode::OutOfMemory);
    CHECK(rig.bench.CountCells() == cells && rig.Recorded() == 0);

    rig.bench.sink.canPrepare = true;
    auto included = rig.Include(Span<const ObjectHandle>(actors));
    CHECK(included && included.Value() == 1 && rig.Recorded() == 1);
    CHECK(rig.bench.CountCells() == cells + 1);
    const Array<FoliageFoundInstance> found = rig.bench.Find(farAway, 10.0);
    REQUIRE(found.Size() == 1);
    CHECK(rig.ActorOf(found[0].key) == actors[1]);

    // 지운 Actor는 World가 정리하기 전에도 넣지 않는다.
    const ObjectHandle gone = rig.SpawnLoose<TriggerBox>(farAway);
    REQUIRE(rig.Current().DestroyActor(gone));
    auto none = rig.Include(Span<const ObjectHandle>(&gone, 1));
    CHECK(none && none.Value() == 0 && rig.Recorded() == 1);

    CHECK(IncludeFoliageActors(rig.Current(), {}, rig.bench.type,
                               FoliageActorTraits::Of(rig.source), rig.bench.sink, 0)
              .Error() == ErrorCode::InvalidArgument);
}

// 게임에서 숨기는 상자는 빼고, 보이는 판만 잰다.
TEST(FoliageTools_ProbeMeasuresVisibleParts) {
    ActorBench rig;
    CHECK(FoliageActorProbe::Begin(rig.Current(), {}).Error() == ErrorCode::InvalidArgument);
    {
        auto probe = FoliageActorProbe::Begin(rig.Current(), rig.source.actorClass);
        REQUIRE(probe && rig.bench.surface.rig.Settle());
        CHECK(rig.CountActors(true) == 1 && rig.CountActors() == 0);
        auto empty = probe.Value().Measure();
        CHECK(empty && empty.Value().bounds.boxExtent == Vec3d::Zero());
        CHECK(empty && empty.Value().footprint.radius == 0.0);

        ObjectHandle actor;
        World& world = rig.Current();
        world.ForEachActorWithPreviews([&](ObjectHandle each) noexcept {
            actor = world.IsEditorPreviewActor(each) ? each : actor;
        });
        CHECK(world.IsActorTemporarilyHiddenInEditor(actor));
        (void)rig.bench.surface.AddPlate(10.0, 30.0, 50.0, actor);
        REQUIRE(rig.bench.surface.rig.Settle());
        auto measured = probe.Value().Measure();
        REQUIRE(measured);
        CHECK(IsNear(measured.Value().bounds.origin.x, 30.0));
        CHECK(IsNear(measured.Value().bounds.boxExtent.x, 50.0));
        CHECK(IsNear(measured.Value().footprint.center.x, 30.0));
        CHECK(IsNear(measured.Value().footprint.radius, Vec3d(50.0, 50.0, 0.0).Length()));
    }

    CHECK(rig.CountActors(true) == 0);
}

} // namespace rocks::test::foliage_actor_edit_tests_file
#endif
