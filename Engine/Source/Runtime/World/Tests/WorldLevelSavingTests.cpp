#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Object/ConstructionContext.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <WorldTestFixtures/LevelSavingFixture.generated.h>
#include <WorldTestFixtures/LevelSavingFixture.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

#if ROCKS_WITH_EDITOR_DATA

// 저장 앞의 Component 알림이다(Docs/Design/LevelPackage 6.3절 — World::NotifyLevelSaving).
namespace rocks::test {

namespace world_level_saving_tests_file {

namespace {

using world_fixture::LevelSavingAct;
using world_fixture::LevelSavingActor;
using world_fixture::LevelSavingComponent;

struct SavingWorld {
    SavingWorld() noexcept : types(allocator), modules(types, allocator) {
        WorldDesc desc;
        desc.name = "LevelSaving";
        desc.context = {0x4c5356ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Editor;
        if (!RegisterWorldTypes(modules) ||
            !generated::WorldTestFixtures::RegisterModuleTypes(modules)) {
            return;
        }

        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (made && made.Value()->Initialize()) {
            world = Move(made.Value());
            auto created = world->CreateLevel("Saved");
            level = created ? created.Value() : ObjectHandle{};
        }
    }

    ~SavingWorld() {
        if (world) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    ObjectHandle Put(LevelSavingAct act, ObjectHandle where) noexcept {
        SpawnParams params;
        params.level = where;
        auto actor = world->SpawnActor<LevelSavingActor>(params);
        if (!actor || !world->With<LevelSavingComponent>(
                          ComponentOf(actor.Value()),
                          [act](LevelSavingComponent& value) noexcept { value.act = act; })) {
            return {};
        }

        return actor.Value();
    }

    // prefab을 펼친 것처럼 Level의 실행 중 생성 목록에 Actor를 넣는다.
    ObjectHandle Expand() noexcept {
        auto permit = world->BeginExternalCreation();
        if (!permit) {
            return {};
        }

        auto context = permit.Value().CreateContext(allocator);
        if (!context) {
            return {};
        }

        auto actor = context.Value()->Create<Actor>(ObjectTypeIdOf<LevelSavingActor>());
        ObjectHandle subobjects[MaxClassSubobjects];
        if (!actor || !context.Value()->CreateDeclaredSubobjects(
                          actor.Value(), Span<ObjectHandle>(subobjects, MaxClassSubobjects))) {
            return {};
        }

        RootRef<Object> held[1];
        const ObjectHandle roots[] = {actor.Value()};
        if (!context.Value()->Commit(Span<const ObjectHandle>(roots),
                                     Span<RootRef<Object>>(held))) {
            return {};
        }

        const Guid ids[] = {Guid{0x4c5356, 9}};
        ActorAdoptGroup groups[1];
        groups[0].actorCount = 1;
        ActorAdoptOptions options;
        options.level = level;
        options.entityIds = ids;
        options.groups = groups;
        return world->AdoptActors(held, options) ? roots[0] : ObjectHandle{};
    }

    ObjectHandle ComponentOf(ObjectHandle actor) noexcept {
        auto component = world->With<LevelSavingActor>(
            actor, [](LevelSavingActor& value) noexcept { return value.Saving(); });
        return component ? component.Value() : ObjectHandle{};
    }

    // 없으면 -1이다.
    int32 Notices(ObjectHandle actor) noexcept {
        auto count = world->With<LevelSavingComponent>(
            ComponentOf(actor), [](LevelSavingComponent& value) noexcept { return value.notices; });
        return count ? count.Value() : -1;
    }

    ErrorCode Notify(ObjectHandle where) noexcept {
        const auto notified = world->NotifyLevelSaving(where);
        return notified ? ErrorCode::None : notified.Error();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    ObjectHandle level;
};

} // namespace

TEST(LevelSaving_NotifiesComponentsOfTheLevel) {
    SavingWorld scene;
    REQUIRE(!scene.level.IsNull());
    const ObjectHandle placed = scene.Put(LevelSavingAct::Count, scene.level);
    const ObjectHandle expanded = scene.Expand();
    const ObjectHandle elsewhere = scene.Put(LevelSavingAct::Count, {});
    REQUIRE(!placed.IsNull() && !expanded.IsNull() && !elsewhere.IsNull());
    CHECK(scene.Notify(scene.level) == ErrorCode::None);
    CHECK(scene.Notices(placed) == 1 && scene.Notices(expanded) == 1);
    CHECK(scene.Notices(elsewhere) == 0);
    CHECK(scene.Notify(placed) == ErrorCode::TypeMismatch);
    CHECK(scene.Notify({}) != ErrorCode::None);
    CHECK(scene.Notices(placed) == 1);
}

// 첫 오류에서 멈춘다. 정리하지 않은 World와, 알림 안에서 없앤 것은 Busy다.
TEST(LevelSaving_ErrorsStopTheSave) {
    SavingWorld scene;
    REQUIRE(!scene.level.IsNull());
    const ObjectHandle first = scene.Put(LevelSavingAct::Fail, scene.level);
    const ObjectHandle second = scene.Put(LevelSavingAct::Count, scene.level);
    CHECK(scene.Notify(scene.level) == ErrorCode::NotReady);
    CHECK(scene.Notices(first) == 1 && scene.Notices(second) == 0);

    REQUIRE(scene.world->DestroyActor(first));
    CHECK(scene.Notify(scene.level) == ErrorCode::Busy && scene.Notices(second) == 0);
    REQUIRE(scene.world->Settle());
    CHECK(scene.Notify(scene.level) == ErrorCode::None && scene.Notices(second) == 1);

    const ObjectHandle leaving = scene.Put(LevelSavingAct::DestroyOwner, scene.level);
    REQUIRE(!leaving.IsNull());
    CHECK(scene.Notify(scene.level) == ErrorCode::Busy);
    REQUIRE(scene.world->Settle());
    CHECK(scene.Notify(scene.level) == ErrorCode::None && scene.Notices(second) == 3);
}

// Actor나 Component를 만든 것도 구조를 바꾼 것이다. 만든 것은 남는다.
TEST(LevelSaving_AddingObjectsStopsTheSave) {
    for (const LevelSavingAct act : {LevelSavingAct::Spawn, LevelSavingAct::AddComponent}) {
        SavingWorld scene;
        REQUIRE(scene.level != ObjectHandle{});
        const ObjectHandle adding = scene.Put(act, scene.level);
        REQUIRE(!adding.IsNull() && scene.world->IsSettled());
        CHECK(scene.Notify(scene.level) == ErrorCode::Busy && scene.world->IsSettled());
        REQUIRE(scene.world->With<LevelSavingComponent>(
            scene.ComponentOf(adding),
            [](LevelSavingComponent& value) noexcept { value.act = LevelSavingAct::Count; }));
        CHECK(scene.Notify(scene.level) == ErrorCode::None && scene.Notices(adding) == 2);
    }
}

} // namespace world_level_saving_tests_file

} // namespace rocks::test

#endif
