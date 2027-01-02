#include "WorldSaveRestoreTestSupport.h"

#include <Base/InitializerList.h>
#include <World/ActorRegeneration.h>
#include <World/ChildActorComponent.generated.h>
#include <World/EntityRef.h>
#include <World/SoftEntityId.h>
#include <WorldSave/Private/SavedWorldFormat.h>
#include <WorldTestFixtures/WorldSaveChildFixture.generated.h>

// 자식 Actor의 저장과 되살리기다(Docs/Design/EngineRuntime 47.14절).
namespace rocks::world_save_child_actor_tests_file {

using namespace world_save_test;
using world_fixture::WorldSaveGun;
using world_fixture::WorldSaveMounted;
using world_fixture::WorldSaveOtherGun;
using world_fixture::WorldSaveSight;
using world_fixture::WorldSaveTank;

namespace {

constexpr int32 ChangedCharge = 7;
constexpr int32 SightCoins = 21;

// 범위를 벗어나면 hook을 되돌린다.
struct HookScope {
    HookScope(WorldSaveMounted::AwakeHook hook, void* user = nullptr) noexcept {
        WorldSaveMounted::SetAwakeHook(hook, user);
    }

    ~HookScope() {
        WorldSaveMounted::SetAwakeHook(nullptr, nullptr);
    }
};

struct MountedView {
    int32 coins = -1;
    int32 coinsAtAwake = -1;
    int32 charge = -1;
};

MountedView View(World& world, ObjectHandle actor) noexcept {
    MountedView view;
    ObjectHandle battery;
    (void)world.With<WorldSaveMounted>(actor, [&](WorldSaveMounted& value) noexcept {
        view.coins = value.coins;
        view.coinsAtAwake = value.coinsAtAwake;
        battery = value.Battery();
    });
    (void)world.With<WorldSaveBattery>(
        battery, [&](WorldSaveBattery& value) noexcept { view.charge = value.charge; });
    return view;
}

ObjectHandle MountOf(World& world, ObjectHandle actor) noexcept {
    auto mount = world.With<WorldSaveMounted>(
        actor, [](WorldSaveMounted& value) noexcept { return value.Mount(); });
    return mount ? mount.Value() : ObjectHandle{};
}

ObjectHandle ChildOf(World& world, ObjectHandle actor) noexcept {
    return world.ChildActorOf(MountOf(world, actor));
}

ObjectHandle ChildOf(World& world, const Guid& entity) noexcept {
    return ChildOf(world, world.FindActorByEntityId(entity));
}

template <class T>
bool Is(World& world, ObjectHandle actor) noexcept {
    return world.With<T>(actor, [](T&) noexcept {}).IsOk();
}

bool Change(World& world, ObjectHandle actor, int32 coins, int32 charge) noexcept {
    ObjectHandle battery;
    return world.With<WorldSaveMounted>(actor, [&](WorldSaveMounted& value) noexcept {
        value.coins = coins;
        battery = value.Battery();
    }) && world.With<WorldSaveBattery>(battery, [&](WorldSaveBattery& value) noexcept {
        value.charge = charge;
    });
}

template <class T>
bool SetChild(World& world, ObjectHandle actor) noexcept {
    return world
        .With<ChildActorComponent>(MountOf(world, actor),
                                   [](ChildActorComponent& value) noexcept {
                                       return value.SetChildActorClass(
                                           ClassRef<Actor>(ObjectTypeIdOf<T>()));
                                   })
        .IsOk();
}

bool MakeAgain(World& world, ObjectHandle actor) noexcept {
    return world
        .With<ChildActorComponent>(
            MountOf(world, actor),
            [](ChildActorComponent& value) noexcept { return value.CreateChildActor(); })
        .IsOk();
}

// 총을 자식으로 둔 탱크 하나가 있는 맵이다.
bool AuthorTank(World& world, ObjectHandle level) noexcept {
    const ObjectHandle tank = SpawnAs<WorldSaveTank>(world, level, FirstEntity);
    return !tank.IsNull() && SetChild<WorldSaveGun>(world, tank);
}

// 탱크는 총을, 총은 조준경을 자식으로 둔다.
Result<void> MountAll(WorldSaveMounted& actor, void*) noexcept {
    World& world = actor.GetWorld();
    const ObjectHandle handle = actor.Handle();
    bool made = true;
    if (Is<WorldSaveTank>(world, handle)) {
        made = SetChild<WorldSaveGun>(world, handle);
    } else if (Is<WorldSaveGun>(world, handle)) {
        made = SetChild<WorldSaveSight>(world, handle);
    }

    return made ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

// world를 담아 닫고, 담은 것을 되돌린 새 World를 연다.
World* Reopen(RestoreScene& scene, World* world, PlainSave& save) noexcept {
    return RestoreScene::Save(*world).Capture(*world, save) && scene.Close(world) &&
                   scene.Restore(save)
               ? scene.Open()
               : nullptr;
}

// 담은 상태의 자식 기록 수다. 읽지 못하면 IndexNone이다.
usize SavedChildCount(RestoreScene& scene, const PlainSave& save) noexcept {
    Array<uint8> bytes(scene.allocator);
    if (!save.ReadWorldState(MapAsset.value, bytes)) {
        return IndexNone;
    }

    auto read = world_save::ReadSavedWorld(scene.allocator, bytes.View());
    return read ? read.Value().children.Count() : IndexNone;
}

LevelAdoptOptions AssetLevel() noexcept {
    LevelAdoptOptions options;
    options.levelAsset = MapAsset;
    return options;
}

} // namespace

// 레벨이 준 부모의 자식은 값과 ID가 돌아온다. 다음 World는 템플릿의 값에서 시작한다.
TEST(WorldSave_ChildOfLevelActorReturns) {
    RestoreScene scene(140, &AuthorTank);
    REQUIRE(scene.ready);
    World* world = scene.Open();
    REQUIRE(world != nullptr);
    const ObjectHandle gun = ChildOf(*world, FirstEntity);
    REQUIRE(Is<WorldSaveGun>(*world, gun));
    const Guid entity = world->GetEntityId(gun);
    REQUIRE(Change(*world, gun, ChangedCoins, ChangedCharge));
    PlainSave save(scene.allocator);
    LogProbe position("position is not saved");
    REQUIRE(position.started);
    world = Reopen(scene, world, save);
    REQUIRE(world != nullptr);
    CHECK(SavedChildCount(scene, save) == 1);
    const ObjectHandle back = ChildOf(*world, FirstEntity);
    const MountedView view = View(*world, back);
    CHECK(view.coins == ChangedCoins && view.coinsAtAwake == ChangedCoins);
    CHECK(view.charge == ChangedCharge);
    CHECK(world->GetEntityId(back) == entity && world->FindActorByEntityId(entity) == back);
    CHECK(position.Count() == 0);
    // 레벨이 준 부모의 자식은 다음에도 약한 ID로 찾는다.
    auto ref = world->MakeEntityRef(scene.allocator, back, world->MainLevel());
    REQUIRE(ref);
    SoftEntityId soft(scene.allocator);
    REQUIRE(soft.Assign(ref.Value()));
    CHECK(soft.entity == entity);
    auto value = soft.ToRef(scene.allocator);
    REQUIRE(value);
    CHECK(world->Resolve(value.Value(), world->MainLevel()) == back);
    REQUIRE(scene.Close(world));

    world = scene.Open();
    REQUIRE(world != nullptr);
    CHECK(View(*world, ChildOf(*world, FirstEntity)).coins == 0);
    REQUIRE(scene.Close(world));
}

// 게임이 만든 부모의 자식과 그 자식도 돌아온다. 부모를 저장하지 않으면 자식도 담지 않는다.
TEST(WorldSave_ChildrenOfSpawnedActorReturn) {
    for (const bool saves : {true, false}) {
        RestoreScene scene(saves ? 141 : 142);
        REQUIRE(scene.ready);
        const HookScope hook(&MountAll);
        World* world = scene.Open();
        REQUIRE(world != nullptr);
        const ObjectHandle tank = SpawnAs<WorldSaveTank>(*world, {}, DropEntity);
        REQUIRE(world->With<Actor>(
            tank, [saves](Actor& value) noexcept { value.SetSavesWithWorld(saves); }));
        const ObjectHandle gun = ChildOf(*world, tank);
        const ObjectHandle sight = ChildOf(*world, gun);
        REQUIRE(Is<WorldSaveSight>(*world, sight));
        // 총은 그대로 두고 조준경만 바꾼다.
        REQUIRE(Change(*world, sight, SightCoins, ChangedCharge));
        PlainSave save(scene.allocator);
        world = Reopen(scene, world, save);
        REQUIRE(world != nullptr);
        CHECK(SavedChildCount(scene, save) == (saves ? 2u : 0u));
        const ObjectHandle back = world->FindActorByEntityId(DropEntity);
        CHECK(back.IsNull() != saves);
        if (saves) {
            const ObjectHandle backGun = ChildOf(*world, back);
            CHECK(View(*world, backGun).coins == 0);
            const MountedView view = View(*world, ChildOf(*world, backGun));
            CHECK(view.coins == SightCoins && view.coinsAtAwake == SightCoins);
            CHECK(view.charge == ChangedCharge);
        }

        REQUIRE(scene.Close(world));
    }
}

namespace {

// 탱크가 깨어날 때 자식의 클래스를 바꾼다. 앞서 온 총이 본 값을 남긴다.
struct Swap {
    int32 gunCoins = -1;
    // 있으면 첫 총이 깨어날 때 여기에 담는다.
    PlainSave* capture = nullptr;
    bool captured = false;
};

Result<void> SwapGun(WorldSaveMounted& actor, void* user) noexcept {
    Swap& swap = *static_cast<Swap*>(user);
    World& world = actor.GetWorld();
    const ObjectHandle handle = actor.Handle();
    if (Is<WorldSaveGun>(world, handle)) {
        swap.gunCoins = actor.coins;
        if (swap.capture != nullptr) {
            swap.captured = RestoreScene::Save(world).Capture(world, *swap.capture).IsOk();
        }
    } else if (Is<WorldSaveTank>(world, handle) && !SetChild<WorldSaveOtherGun>(world, handle)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

} // namespace

// 부모의 OnAwake가 클래스를 바꾸면 그 클래스의 자식이 값을 받는다. 이름이 같은 앞 클래스는 받지
// 않는다. 앞 자식의 hook에서 담아도 기다리는 값이 남는다.
TEST(WorldSave_ChildWaitsForItsClass) {
    RestoreScene scene(143, &AuthorTank);
    REQUIRE(scene.ready);
    Swap swap;
    const HookScope hook(&SwapGun, &swap);
    World* world = scene.Open();
    REQUIRE(world != nullptr);
    REQUIRE(Is<WorldSaveOtherGun>(*world, ChildOf(*world, FirstEntity)));
    REQUIRE(Change(*world, ChildOf(*world, FirstEntity), ChangedCoins, ChangedCharge));
    PlainSave save(scene.allocator);
    PlainSave early(scene.allocator);
    swap.capture = &early;
    world = Reopen(scene, world, save);
    REQUIRE(world != nullptr && swap.captured);
    CHECK(swap.gunCoins == 0);
    CHECK(View(*world, ChildOf(*world, FirstEntity)).coins == ChangedCoins);
    REQUIRE(scene.Close(world));

    swap.capture = nullptr;
    REQUIRE(scene.Restore(early));
    world = scene.Open();
    REQUIRE(world != nullptr);
    const MountedView view = View(*world, ChildOf(*world, FirstEntity));
    CHECK(view.coins == ChangedCoins && view.charge == ChangedCharge);
    REQUIRE(scene.Close(world));
}

// 시작한 뒤에 클래스를 정해도 값을 받는다. 다른 클래스를 골라 시작했으면 옛 기록은 버린다.
TEST(WorldSave_LateChildTakesItsValues) {
    RestoreScene scene(144, [](World& world, ObjectHandle level) noexcept {
        return !SpawnAs<WorldSaveTank>(world, level, FirstEntity).IsNull();
    });
    REQUIRE(scene.ready);
    World* world = scene.Open();
    REQUIRE(world != nullptr);
    REQUIRE(SetChild<WorldSaveGun>(*world, world->FindActorByEntityId(FirstEntity)));
    REQUIRE(Change(*world, ChildOf(*world, FirstEntity), ChangedCoins, ChangedCharge));
    PlainSave save(scene.allocator);
    world = Reopen(scene, world, save);
    REQUIRE(world != nullptr && scene.engine->RunFrame());
    // 아직 만들지 않은 자식의 기록은 다시 담아도 남는다.
    PlainSave again(scene.allocator);
    REQUIRE(RestoreScene::Save(*world).Capture(*world, again));
    CHECK(SavedChildCount(scene, again) == 1);
    REQUIRE(SetChild<WorldSaveGun>(*world, world->FindActorByEntityId(FirstEntity)));
    CHECK(View(*world, ChildOf(*world, FirstEntity)).coins == ChangedCoins);
    REQUIRE(scene.Close(world) && scene.Restore(again));

    world = scene.Open();
    REQUIRE(world != nullptr);
    REQUIRE(SetChild<WorldSaveOtherGun>(*world, world->FindActorByEntityId(FirstEntity)));
    CHECK(View(*world, ChildOf(*world, FirstEntity)).coins == 0);
    REQUIRE(scene.engine->RunFrame());
    REQUIRE(RestoreScene::Save(*world).Capture(*world, again));
    CHECK(SavedChildCount(scene, again) == 0);
    REQUIRE(scene.Close(world));
}

// 다시 만든 자식과 게임이 없앤 자식은 템플릿의 값에서 시작한다. 여러 번 담아도 같다.
TEST(WorldSave_RemadeChildStartsFresh) {
    RestoreScene scene(145, &AuthorTank);
    REQUIRE(scene.ready);
    World* world = scene.Open();
    REQUIRE(world != nullptr);
    REQUIRE(Change(*world, ChildOf(*world, FirstEntity), ChangedCoins, ChangedCharge));
    PlainSave save(scene.allocator);
    world = Reopen(scene, world, save);
    REQUIRE(world != nullptr);
    const ObjectHandle tank = world->FindActorByEntityId(FirstEntity);
    const ObjectHandle first = ChildOf(*world, tank);
    const Guid entity = world->GetEntityId(first);
    REQUIRE(MakeAgain(*world, tank));
    const ObjectHandle second = ChildOf(*world, tank);
    CHECK(second != first && world->GetEntityId(second) == entity);
    CHECK(View(*world, second).coins == 0 && View(*world, second).coinsAtAwake == 0);

    REQUIRE(world->DestroyActor(second));
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(RestoreScene::Save(*world).Capture(*world, save));
        CHECK(SavedChildCount(scene, save) == 0);
    }

    world = Reopen(scene, world, save);
    REQUIRE(world != nullptr);
    CHECK(View(*world, ChildOf(*world, FirstEntity)).coins == 0);
    REQUIRE(scene.Close(world));
}

// 스크립트 단계 안에서 자식을 바꾸면 옛 자식이 아직 있어도 새 자식이 ID를 받고, 뒤늦은 파괴가 새
// 자식의 기록을 지우지 않는다.
TEST(WorldSave_ChildReplacedInScriptKeepsItsIdentity) {
    RestoreScene scene(146, &AuthorTank);
    REQUIRE(scene.ready);
    const HookScope hook(&MountAll);
    World* world = scene.Open();
    REQUIRE(world != nullptr);
    const ObjectHandle tank = world->FindActorByEntityId(FirstEntity);
    const ObjectHandle first = ChildOf(*world, tank);
    const Guid entity = world->GetEntityId(first);
    const Guid sightEntity = world->GetEntityId(ChildOf(*world, first));
    REQUIRE(Change(*world, first, 1, 1));
    LogProbe taken("already uses its entity ID");
    REQUIRE(taken.started);
    world->BeginScriptEntry();
    const bool made = MakeAgain(*world, tank);
    const ObjectHandle second = ChildOf(*world, tank);
    const bool replaced = second != first && !world->IsPendingDestroy(first) &&
                          world->FindActorByEntityId(entity) == second &&
                          !ChildOf(*world, second).IsNull() &&
                          world->FindActorByEntityId(sightEntity) == ChildOf(*world, second);
    world->EndScriptEntry();
    REQUIRE(made && replaced);
    CHECK(world->IsPendingDestroy(first) && taken.Count() == 0);
    CHECK(world->FindActorByEntityId(entity) == second);
    REQUIRE(scene.engine->RunFrame());
    REQUIRE(Change(*world, second, ChangedCoins, ChangedCharge));
    REQUIRE(Change(*world, ChildOf(*world, second), SightCoins, ChangedCharge));
    PlainSave save(scene.allocator);
    world = Reopen(scene, world, save);
    REQUIRE(world != nullptr);
    const ObjectHandle gun = ChildOf(*world, FirstEntity);
    CHECK(View(*world, gun).coins == ChangedCoins);
    CHECK(View(*world, ChildOf(*world, gun)).coins == SightCoins);
    REQUIRE(scene.Close(world));
}

// 스크립트 단계가 끝나기를 기다리는 파괴도 담을 때는 이미 없앤 것이다. 부모면 자손의 것까지 없다.
TEST(WorldSave_RequestedDestroysDropChildren) {
    for (const bool parent : {true, false}) {
        RestoreScene scene(parent ? 147 : 148, &AuthorTank);
        REQUIRE(scene.ready);
        const HookScope hook(&MountAll);
        World* world = scene.Open();
        REQUIRE(world != nullptr);
        const ObjectHandle tank = world->FindActorByEntityId(FirstEntity);
        const ObjectHandle gun = ChildOf(*world, tank);
        REQUIRE(Change(*world, gun, ChangedCoins, ChangedCharge));
        REQUIRE(Change(*world, ChildOf(*world, gun), SightCoins, ChangedCharge));
        PlainSave save(scene.allocator);
        REQUIRE(RestoreScene::Save(*world).Capture(*world, save));
        CHECK(SavedChildCount(scene, save) == 2);
        world->BeginScriptEntry();
        const bool requested = world->DestroyActor(parent ? tank : gun).IsOk();
        const bool captured = RestoreScene::Save(*world).Capture(*world, save).IsOk();
        world->EndScriptEntry();
        REQUIRE(requested && captured);
        CHECK(SavedChildCount(scene, save) == 0);
        REQUIRE(scene.Close(world));
    }
}

// 게임이 부모를 없애면 아직 만들지 않은 자식의 기록까지 없어진다.
TEST(WorldSave_DestroyedParentDropsWaitingChildren) {
    RestoreScene scene(149, [](World& world, ObjectHandle level) noexcept {
        return !SpawnAs<WorldSaveTank>(world, level, FirstEntity).IsNull();
    });
    REQUIRE(scene.ready);
    World* world = scene.Open();
    REQUIRE(world != nullptr);
    REQUIRE(SetChild<WorldSaveGun>(*world, world->FindActorByEntityId(FirstEntity)));
    REQUIRE(Change(*world, ChildOf(*world, FirstEntity), ChangedCoins, ChangedCharge));
    PlainSave save(scene.allocator);
    world = Reopen(scene, world, save);
    REQUIRE(world != nullptr);
    REQUIRE(world->DestroyActor(world->FindActorByEntityId(FirstEntity)));
    REQUIRE(RestoreScene::Save(*world).Capture(*world, save));
    CHECK(SavedChildCount(scene, save) == 0);
    REQUIRE(scene.Close(world));
}

// 게임이 실행 중에 붙인 컴포넌트의 자식은 다시 찾을 수 없어 담지 않는다. 그 자손도 같다.
TEST(WorldSave_ChildOfRuntimeComponentIsNotSaved) {
    RestoreScene scene(150);
    REQUIRE(scene.ready);
    const HookScope hook(&MountAll);
    World* world = scene.Open();
    REQUIRE(world != nullptr);
    auto mount = world->AddComponent<ChildActorComponent>(world->FindActorByEntityId(FirstEntity));
    REQUIRE(mount);
    REQUIRE(
        world->With<ChildActorComponent>(mount.Value(), [](ChildActorComponent& value) noexcept {
            return value.SetChildActorClass(ClassRef<Actor>(ObjectTypeIdOf<WorldSaveGun>()));
        }));
    const ObjectHandle gun = world->ChildActorOf(mount.Value());
    REQUIRE(Change(*world, gun, ChangedCoins, ChangedCharge));
    REQUIRE(Change(*world, ChildOf(*world, gun), SightCoins, ChangedCharge));
    PlainSave save(scene.allocator);
    REQUIRE(RestoreScene::Save(*world).Capture(*world, save));
    CHECK(SavedChildCount(scene, save) == 0);
    REQUIRE(scene.Close(world));
}

// 레벨을 내렸다 올려도 자식의 값이 남는다. 여러 번 해도 같다.
TEST(WorldSave_ChildReturnsWithItsLevel) {
    SaveScene scene(151);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(scene.Author(body, &AuthorTank));
    World& world = *scene.world;
    ObjectHandle level = scene.Load(body, AssetLevel());
    REQUIRE(!level.IsNull());
    REQUIRE(Change(world, ChildOf(world, FirstEntity), ChangedCoins, ChangedCharge));
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(scene.Frame() && scene.Unload(level));
        level = scene.Load(body, AssetLevel());
        REQUIRE(!level.IsNull());
        const MountedView view = View(world, ChildOf(world, FirstEntity));
        CHECK(view.coins == ChangedCoins && view.coinsAtAwake == ChangedCoins);
        CHECK(view.charge == ChangedCharge);
    }

    // 없앤 자식은 다음에 템플릿의 값으로 온다.
    REQUIRE(world.DestroyActor(ChildOf(world, FirstEntity)));
    REQUIRE(scene.Frame() && scene.Unload(level));
    REQUIRE(!scene.Load(body, AssetLevel()).IsNull());
    CHECK(View(world, ChildOf(world, FirstEntity)).coins == 0);
}

// 되살아나는 자식의 hook이 레벨을 내려도 아직 쓰지 않은 값과 막 쓴 값이 모두 남는다.
TEST(WorldSave_ChildValuesSurviveUnloadInItsHook) {
    struct Leaving {
        bool armed = false;
        bool asked = false;
    };

    SaveScene scene(159);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(scene.Author(body, &AuthorTank));
    World& world = *scene.world;
    Leaving leaving;
    const HookScope hook(
        [](WorldSaveMounted& actor, void* user) noexcept -> Result<void> {
            Leaving& state = *static_cast<Leaving*>(user);
            World& owner = actor.GetWorld();
            if (Is<WorldSaveGun>(owner, actor.Handle())) {
                // 총이 내리고 그 뒤에 조준경을 만들려 한다.
                if (state.armed) {
                    state.armed = false;
                    state.asked = owner.DestroyLevel(actor.GetLevel()).IsOk();
                    return Result<void>::Success();
                }

                return SetChild<WorldSaveSight>(owner, actor.Handle())
                           ? Result<void>::Success()
                           : Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            return Result<void>::Success();
        },
        &leaving);
    ObjectHandle level = scene.Load(body, AssetLevel());
    REQUIRE(!level.IsNull());
    const ObjectHandle gun = ChildOf(world, FirstEntity);
    REQUIRE(Change(world, gun, ChangedCoins, ChangedCharge));
    REQUIRE(Change(world, ChildOf(world, gun), SightCoins, ChangedCharge));
    REQUIRE(scene.Frame() && scene.Unload(level));

    leaving.armed = true;
    (void)scene.Load(body, AssetLevel());
    REQUIRE(leaving.asked);
    REQUIRE(scene.Frame());
    CHECK(scene.Find(FirstEntity).IsNull());

    REQUIRE(!scene.Load(body, AssetLevel()).IsNull());
    const ObjectHandle back = ChildOf(world, FirstEntity);
    CHECK(View(world, back).coins == ChangedCoins);
    CHECK(View(world, ChildOf(world, back)).coins == SightCoins);
}

// 담는 동안 어느 할당이 실패해도 자식의 값은 이번 것이거나 앞에 담은 것이고, 다음에 담으면 모두
// 이번 값이다.
TEST(WorldSave_ChildCaptureSurvivesAllocationFailure) {
    bool finished = false;
    for (uint64 attempt = 1; !finished && attempt < 4000; ++attempt) {
        SaveScene scene(160);
        REQUIRE(scene.ready && scene.save != nullptr);
        LevelBodyEncodeResult body(scene.allocator);
        REQUIRE(scene.Author(body, &AuthorTank));
        World& world = *scene.world;
        ObjectHandle level = scene.Load(body, AssetLevel());
        REQUIRE(!level.IsNull());
        REQUIRE(Change(world, ChildOf(world, FirstEntity), SightCoins, ChangedCharge));
        PlainSave save(scene.allocator);
        REQUIRE(scene.save->Capture(world, save));
        REQUIRE(Change(world, ChildOf(world, FirstEntity), ChangedCoins, ChangedCharge));

        scene.failing.FailOnAttempt(attempt);
        (void)scene.save->Capture(world, save);
        finished = scene.failing.Attempts() < attempt;
        scene.failing.DisableFailure();
        CHECK(scene.save->SavedChildCount() == 1);
        REQUIRE(scene.save->Capture(world, save));
        REQUIRE(scene.Frame() && scene.Unload(level));
        level = scene.Load(body, AssetLevel());
        REQUIRE(!level.IsNull());
        const MountedView view = View(world, ChildOf(world, FirstEntity));
        CHECK(view.coins == ChangedCoins && view.charge == ChangedCharge);
    }

    CHECK(finished);
}

// 저장하지 않는 게임 Actor는 레벨과 함께 사라진다. 그 자식의 기록도 남기지 않는다. 저장하는 것의
// 자식은 기다린다.
TEST(WorldSave_ChildRecordsLeaveWithTheirParent) {
    for (const bool saves : {true, false}) {
        SaveScene scene(saves ? 157 : 158);
        REQUIRE(scene.ready && scene.save != nullptr);
        LevelBodyEncodeResult body(scene.allocator);
        REQUIRE(scene.Author(body, [](World&, ObjectHandle) noexcept { return true; }));
        World& world = *scene.world;
        const ObjectHandle level = scene.Load(body, AssetLevel());
        REQUIRE(!level.IsNull());
        const HookScope hook(&MountAll);
        const ObjectHandle tank = SpawnAs<WorldSaveTank>(world, level, DropEntity);
        REQUIRE(world.With<Actor>(
            tank, [saves](Actor& value) noexcept { value.SetSavesWithWorld(saves); }));
        REQUIRE(Change(world, ChildOf(world, tank), ChangedCoins, ChangedCharge));
        REQUIRE(scene.Frame() && scene.Unload(level));
        CHECK((scene.save->SavedChildCount() != 0) == saves);
    }
}

// 부모를 되살리지 못하면 자식의 기록은 다음을 위해 남는다.
TEST(WorldSave_FailedParentKeepsChildValues) {
    SaveScene scene(152);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(scene.Author(body, [](World&, ObjectHandle) noexcept { return true; }));
    World& world = *scene.world;
    ObjectHandle level = scene.Load(body, AssetLevel());
    REQUIRE(!level.IsNull());
    {
        const HookScope hook(&MountAll);
        const ObjectHandle tank = SpawnAs<WorldSaveTank>(world, level, DropEntity);
        REQUIRE(
            world.With<Actor>(tank, [](Actor& value) noexcept { value.SetSavesWithWorld(true); }));
        REQUIRE(Change(world, ChildOf(world, tank), ChangedCoins, ChangedCharge));
        REQUIRE(scene.Frame() && scene.Unload(level));
    }

    {
        // 자식을 만든 뒤에 실패한다.
        const HookScope hook([](WorldSaveMounted& actor, void* user) noexcept {
            auto mounted = MountAll(actor, user);
            return mounted && Is<WorldSaveTank>(actor.GetWorld(), actor.Handle())
                       ? Result<void>::Failure(ErrorCode::InvalidArgument)
                       : Move(mounted);
        });
        level = scene.Load(body, AssetLevel());
        REQUIRE(!level.IsNull());
        CHECK(scene.Find(DropEntity).IsNull() && scene.save->SavedSpawnCount() == 1);
        REQUIRE(scene.Frame() && scene.Unload(level));
    }

    const HookScope hook(&MountAll);
    REQUIRE(!scene.Load(body, AssetLevel()).IsNull());
    CHECK(View(world, ChildOf(world, DropEntity)).coins == ChangedCoins);
}

// 자식을 재생성해도 되돌린 값을 다시 쓰지 않고, 그 뒤의 값을 계속 담는다.
TEST(WorldSave_RegeneratedChildIsStillSaved) {
    SaveScene scene(153);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(scene.Author(body, &AuthorTank));
    World& world = *scene.world;
    ObjectHandle level = scene.Load(body, AssetLevel());
    REQUIRE(!level.IsNull());
    REQUIRE(Change(world, ChildOf(world, FirstEntity), ChangedCoins, ChangedCharge));
    REQUIRE(scene.Frame() && scene.Unload(level));
    level = scene.Load(body, AssetLevel());
    REQUIRE(!level.IsNull() && scene.Frame());
    const ObjectHandle gun = ChildOf(world, FirstEntity);
    const Guid entity = world.GetEntityId(gun);
    REQUIRE(View(world, gun).coins == ChangedCoins);

    ActorRegenerationRecord record(scene.allocator);
    REQUIRE(world.CaptureActorRegeneration(gun, record));
    REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(&gun, 1)));
    auto fresh = world.SpawnActorForRegeneration(record.type, record);
    REQUIRE(fresh);
    CHECK(View(world, fresh.Value()).coins == 0);
    CHECK(world.GetEntityId(fresh.Value()) == entity);
    REQUIRE(world.FinishSpawning(fresh.Value()));
    world.ReleaseRegenerationSlot(gun);
    REQUIRE(Change(world, fresh.Value(), SightCoins, ChangedCharge));
    REQUIRE(scene.Frame() && scene.Unload(level));
    REQUIRE(!scene.Load(body, AssetLevel()).IsNull());
    CHECK(View(world, ChildOf(world, FirstEntity)).coins == SightCoins);
}

// 레벨이 준 부모가 깨어나지 못해도 자식의 값은 다음을 위해 남는다.
TEST(WorldSave_FailedLevelParentKeepsChildValues) {
    SaveScene scene(154);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(scene.Author(body, &AuthorTank));
    World& world = *scene.world;
    ObjectHandle level = scene.Load(body, AssetLevel());
    REQUIRE(!level.IsNull());
    REQUIRE(Change(world, ChildOf(world, FirstEntity), ChangedCoins, ChangedCharge));
    REQUIRE(scene.Frame() && scene.Unload(level));
    {
        const HookScope hook([](WorldSaveMounted& actor, void*) noexcept {
            return Is<WorldSaveTank>(actor.GetWorld(), actor.Handle())
                       ? Result<void>::Failure(ErrorCode::InvalidArgument)
                       : Result<void>::Success();
        });
        level = scene.Load(body, AssetLevel());
        REQUIRE(!level.IsNull());
        CHECK(scene.Find(FirstEntity).IsNull());
        REQUIRE(scene.Frame() && scene.Unload(level));
    }

    REQUIRE(!scene.Load(body, AssetLevel()).IsNull());
    const MountedView view = View(world, ChildOf(world, FirstEntity));
    CHECK(view.coins == ChangedCoins && view.charge == ChangedCharge);
}

// 되살리는 hook이 자식을 다시 만들면 둘째는 템플릿의 값에서 시작하고, 그 값을 담는다.
TEST(WorldSave_ChildRemadeWhileRestoringStartsFresh) {
    RestoreScene scene(155, &AuthorTank);
    REQUIRE(scene.ready);
    World* world = scene.Open();
    REQUIRE(world != nullptr);
    REQUIRE(Change(*world, ChildOf(*world, FirstEntity), ChangedCoins, ChangedCharge));
    PlainSave save(scene.allocator);
    int32 firstCoins = -1;
    const HookScope hook(
        [](WorldSaveMounted& actor, void* user) noexcept {
            World& owner = actor.GetWorld();
            if (!Is<WorldSaveTank>(owner, actor.Handle())) {
                return Result<void>::Success();
            }

            *static_cast<int32*>(user) = View(owner, ChildOf(owner, actor.Handle())).coins;
            return MakeAgain(owner, actor.Handle())
                       ? Result<void>::Success()
                       : Result<void>::Failure(ErrorCode::InvalidArgument);
        },
        &firstCoins);
    world = Reopen(scene, world, save);
    REQUIRE(world != nullptr);
    CHECK(firstCoins == ChangedCoins);
    CHECK(View(*world, ChildOf(*world, FirstEntity)).coins == 0);
    REQUIRE(RestoreScene::Save(*world).Capture(*world, save));
    CHECK(SavedChildCount(scene, save) == 0);
    REQUIRE(scene.Close(world));
}

// 기다리던 클래스가 아닌 꺼진 자식도 부모가 시작했으면 부모가 고른 것이다.
TEST(WorldSave_DisabledChildReplacesTheWaitingValues) {
    RestoreScene scene(156, [](World& world, ObjectHandle level) noexcept {
        return !SpawnAs<WorldSaveTank>(world, level, FirstEntity).IsNull();
    });
    REQUIRE(scene.ready);
    World* world = scene.Open();
    REQUIRE(world != nullptr);
    REQUIRE(SetChild<WorldSaveGun>(*world, world->FindActorByEntityId(FirstEntity)));
    REQUIRE(Change(*world, ChildOf(*world, FirstEntity), ChangedCoins, ChangedCharge));
    PlainSave save(scene.allocator);
    world = Reopen(scene, world, save);
    REQUIRE(world != nullptr && scene.engine->RunFrame());
    {
        const HookScope hook(
            [](WorldSaveMounted& actor, void*) noexcept { return actor.SetEnabled(false); });
        REQUIRE(SetChild<WorldSaveOtherGun>(*world, world->FindActorByEntityId(FirstEntity)));
    }

    REQUIRE(Change(*world, ChildOf(*world, FirstEntity), SightCoins, ChangedCharge));
    REQUIRE(RestoreScene::Save(*world).Capture(*world, save));
    REQUIRE(scene.Close(world) && scene.Restore(save));
    world = scene.Open();
    REQUIRE(world != nullptr);
    REQUIRE(SetChild<WorldSaveOtherGun>(*world, world->FindActorByEntityId(FirstEntity)));
    CHECK(View(*world, ChildOf(*world, FirstEntity)).coins == SightCoins);
    REQUIRE(scene.Close(world));
}

} // namespace rocks::world_save_child_actor_tests_file
