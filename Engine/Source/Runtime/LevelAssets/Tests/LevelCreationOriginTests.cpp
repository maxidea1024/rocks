#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelBody.h>
#include <Object/ConstructionContext.h>
#include <TestSupport/Test.h>
#include <World/LevelSaveChecks.h>
#include <World/World.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/LevelExpandedReference.generated.h>
#include <World/WorldTypes.generated.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 생성 출처 Runtime 시험이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.4절 PF5b): 게임 World에서
// hook 안·BeginPlay 뒤 SpawnActor·AddComponent는 Runtime이고, Runtime Actor는 Level의 실행 중 생성
// 목록(spawnedActors)에 들어가 레벨 본문에서 부분 트리째 빠진다(그것을 가리키는 참조는 null). 그
// 밖(Initialized 상태 바깥 코드)은 Default다. 편집 World는 hook을 부르지 않고 Runtime 객체를
// 만들지 않는다.
using namespace rocks;
using world_fixture::PrefabHookActor;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;
namespace level_creation_origin_tests_file {

namespace {

struct OriginWorld {
    explicit OriginWorld(WorldKind kind) noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "CreationOrigin";
        desc.context = {0x4f5247ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~OriginWorld() {
        PrefabHookActor::SetAwakeHook(nullptr, nullptr);
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    ObjectOrigin OriginOf(ObjectHandle handle) noexcept {
        auto origin = world->Objects().GetOrigin(world->Access(), handle);
        return origin ? origin.Value() : ObjectOrigin::ClassSubobject;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
};

// 깨우기 hook이 그 Actor에 SaveComponent를 더하고 Actor 하나를 spawn한다(hook 안 생성).
struct HookAdd {
    World* world = nullptr;
    ObjectHandle level;
    ObjectHandle added;
    ObjectHandle spawned;
    uint32 calls = 0;
};

void AddInsideAwake(PrefabHookActor& actor, void* user) noexcept {
    HookAdd& state = *static_cast<HookAdd*>(user);
    ++state.calls;
    auto added = state.world->AddComponent<SaveComponent>(actor.Handle());
    if (added) {
        state.added = added.Value();
    }

    SpawnParams params;
    params.level = state.level;
    auto spawned = state.world->SpawnActor<SaveActor>(params);
    if (spawned) {
        state.spawned = spawned.Value();
    }
}

bool Contains(Span<const ObjectHandle> list, ObjectHandle handle) noexcept {
    for (const ObjectHandle item : list) {
        if (item == handle) {
            return true;
        }
    }

    return false;
}

} // namespace

// 게임 World: Initialized 상태 바깥 생성은 Default, hook 안 AddComponent·SpawnActor와 BeginPlay 뒤
// SpawnActor·AddComponent는 Runtime이다. Runtime Actor는 actors가 아니라 spawnedActors에 들고 레벨
// 본문은 그 Actor와 그 아래 component를 담지 않으며 그것을 가리키는 참조는 null로 다시 읽힌다.
TEST(CreationOrigin_RuntimeComponentsNotSaved) {
    OriginWorld fixture(WorldKind::Game);
    REQUIRE(fixture.registered && fixture.world.Get() != nullptr);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Origins");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();

    auto kept = world.SpawnActor<SaveActor>(params);
    REQUIRE(kept);
    auto keptComponent = world.AddComponent<SaveComponent>(kept.Value());
    REQUIRE(keptComponent);
    CHECK(fixture.OriginOf(kept.Value()) == ObjectOrigin::Default);
    CHECK(fixture.OriginOf(keptComponent.Value()) == ObjectOrigin::Default);

    // hook 안 생성: 배치 Actor의 Runtime component는 레벨 저장 대상이 아니므로(소유 목록 한계 —
    // 14.4절) 확인 뒤 지운다.
    HookAdd hook;
    hook.world = &world;
    hook.level = level.Value();
    PrefabHookActor::SetAwakeHook(&AddInsideAwake, &hook);
    auto hooked = world.SpawnActor<PrefabHookActor>(params);
    PrefabHookActor::SetAwakeHook(nullptr, nullptr);
    REQUIRE(hooked);
    REQUIRE(hook.calls == 1 && !hook.added.IsNull() && !hook.spawned.IsNull());
    CHECK(fixture.OriginOf(hooked.Value()) == ObjectOrigin::Default);
    CHECK(fixture.OriginOf(hook.added) == ObjectOrigin::Runtime);
    CHECK(fixture.OriginOf(hook.spawned) == ObjectOrigin::Runtime);
    REQUIRE(world.DestroyComponent(hook.added));
    REQUIRE(world.Settle());

    REQUIRE(world.BeginPlay());
    auto running = world.SpawnActor<SaveActor>(params);
    REQUIRE(running);
    auto runningPart = world.AddComponent<SaveComponent>(running.Value());
    REQUIRE(runningPart);
    CHECK(fixture.OriginOf(running.Value()) == ObjectOrigin::Runtime);
    CHECK(fixture.OriginOf(runningPart.Value()) == ObjectOrigin::Runtime);
    auto lists = world.With<Level>(level.Value(), [&](Level& value) noexcept {
        return !Contains(value.Actors(), running.Value()) &&
               Contains(value.SpawnedActors(), running.Value()) &&
               Contains(value.SpawnedActors(), hook.spawned) &&
               Contains(value.Actors(), kept.Value());
    });
    CHECK(lists && lists.Value());

    // 저장되는 component가 Runtime component를 가리킨다 — 본문에는 null로 남는다.
    REQUIRE(
        world.With<SaveComponent>(keptComponent.Value(), [&](SaveComponent& component) noexcept {
            return world.Objects().SetReference(world.Access(), keptComponent.Value(),
                                                component.sibling, runningPart.Value());
        }));

    // 편입한 Level에 spawnedActors(Runtime Actor)가 있으므로 저장 경로대로 저장 검증이 만든 펼친
    // 노드 참조 행을 넘긴다(Prefab 14.8절 — 행 없이 인코딩하면 계약 위반 InvalidArgument). Runtime
    // Actor는 펼친 노드가 아니라 행이 없다.
    LevelBodyEncodeResult body(fixture.allocator);
    CHECK(EncodeLevelBody(fixture.allocator, world.Objects(), fixture.types, world.Access(),
                          level.Value(), LevelSaveConfig::Editor, body)
              .Error() == ErrorCode::InvalidArgument);
    Array<LevelDiagnostic> found(fixture.allocator);
    Array<LevelExpandedReference> rows(fixture.allocator);
    // 게임 World의 CreateLevel에는 WorldSettings가 없어(Docs/Design/WorldSettings 2.3절) 저장 검증
    // 위반은 그 하나다(행은 그대로 만든다).
    CHECK(ValidateLevelForSave(world.Objects(), fixture.types, world.Access(), level.Value(),
                               LevelCheckPoint::EditorSave, found, &rows)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(found.Size() == 1 && found[0].code == LevelDiagnosticCode::MissingWorldSettings &&
          rows.IsEmpty());
    REQUIRE(EncodeLevelBody(fixture.allocator, world.Objects(), fixture.types, world.Access(),
                            level.Value(), LevelSaveConfig::Editor, body, {}, &rows));
    CHECK(body.actorCount == 2);

    ObjectRegistry target(fixture.allocator, fixture.types, {0x4f5247ull, 2});
    {
        WorldBodyLoadOptions options;
        options.configuration = ClassDefaultsConfiguration::Editor;
        auto stage = BeginLevelBody(
            fixture.allocator, target, fixture.types, target.OwnerAccess(), body.bytes.View(),
            WorldBodyTables{body.description.types.View(), body.description.subobjects.View()},
            options);
        REQUIRE(stage);
        REQUIRE(ValidateWorldBody(*stage.Value()));
        ConstructionContext transaction(target, target.OwnerAccess());
        auto root = CommitLevelBody(*stage.Value(), transaction, {});
        REQUIRE(root);
        auto loaded = target.Resolve<Level>(target.OwnerAccess(), root.Value().Handle());
        REQUIRE(loaded);
        const Level& value = *loaded.Value().Get().Value();
        // kept·hooked만 남는다(hook 안·BeginPlay 뒤 spawn은 Runtime Actor).
        CHECK(value.Actors().Size() == 2);
        usize saveComponents = 0;
        for (const ObjectHandle actor : value.Actors()) {
            auto owner = target.Resolve<Actor>(target.OwnerAccess(), actor);
            REQUIRE(owner);
            for (const ObjectHandle component : owner.Value().Get().Value()->Components()) {
                auto save = target.Resolve<SaveComponent>(target.OwnerAccess(), component);
                if (save) {
                    ++saveComponents;
                    CHECK(save.Value().Get().Value()->sibling.Handle().IsNull());
                }
            }
        }

        // SaveComponent는 keptComponent 하나다.
        CHECK(saveComponents == 1);
    }

    CHECK(target.Shutdown(target.OwnerAccess()));
    REQUIRE(world.Shutdown());
}

// 편집 World: 게임 hook을 부르지 않으므로 hook 안 생성이 없고, SpawnActor·AddComponent는 Default다
// (BeginPlay도 거부한다 — Runtime 출처가 생기지 않는 것이 정상, 14.4절).
TEST(CreationOrigin_EditorWorldNeverRuntime) {
    OriginWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world.Get() != nullptr);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("EditorOrigins");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();

    HookAdd hook;
    hook.world = &world;
    hook.level = level.Value();
    PrefabHookActor::SetAwakeHook(&AddInsideAwake, &hook);
    auto hooked = world.SpawnActor<PrefabHookActor>(params);
    PrefabHookActor::SetAwakeHook(nullptr, nullptr);
    REQUIRE(hooked);
    CHECK(hook.calls == 0);
    auto added = world.AddComponent<SaveComponent>(hooked.Value());
    REQUIRE(added);
    CHECK(fixture.OriginOf(hooked.Value()) == ObjectOrigin::Default);
    CHECK(fixture.OriginOf(added.Value()) == ObjectOrigin::Default);
    CHECK(!world.BeginPlay());
    REQUIRE(world.Shutdown());
}

} // namespace level_creation_origin_tests_file
