#include "PlacedPrefabTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/SimulationChanges.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/CommandFixture.generated.h>
#include <WorldTestFixtures/CommandShapeFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 도는 게임의 값을 편집 World로 옮기는 시험이다(Docs/Design/RocksStrata 54.7절): 값·struct·배열,
// 상대 변환과 월드 자리, 참조의 짝, 짝 없는 Actor와 참조, 고칠 수 없는 필드, undo 하나.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace simulation_changes_tests_file {

using editor::HasSimulationChanges;
using editor::KeepSimulationChanges;
using editor::SimulationChanges;
using editor::TransactionHistory;
using editor::WorldDocument;
using world_fixture::CommandProbeComponent;
using world_fixture::CommandShapeProbeComponent;

namespace {

constexpr double SimulationTestFrameSeconds = 1.0 / 60.0;
constexpr double SimulationTestNear = 1.0e-6;

class SimulatedActor final : public Actor {
    ROCKS_NATIVE_TYPE(SimulatedActor, Actor, 0x5b1d47e09ac3426full, 0x8d20f6b3714ae95cull)

public:
    explicit SimulatedActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// World 하나와 자기 타입 등록이다(편집기와 Tryout Engine은 TypeRegistry가 다르다).
struct SimulationSide {
    SimulationSide(WorldKind kind, uint64 context) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        auto token = RegisterNativeClass<SimulatedActor>(types);
        registered = registered && token.IsOk();
        if (token) {
            actorToken = token.Value();
            hasToken = true;
        }

        WorldDesc desc;
        desc.name = "SimulationChanges";
        desc.context = {context, 1};
        desc.timeStep = {SimulationTestFrameSeconds, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~SimulationSide() {
        world.Reset();
        if (hasToken) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    ObjectHandle Spawn(uint64 entity) noexcept {
        SpawnParams params;
        params.entityGuid = Guid{0x53494d4348414e47ull, entity};
        auto spawned = world->SpawnActor<SimulatedActor>(params);
        return spawned ? spawned.Value() : ObjectHandle();
    }

    template <class T>
    ObjectHandle Add(ObjectHandle actor) noexcept {
        auto added = world->AddComponent<T>(actor);
        return added ? added.Value() : ObjectHandle();
    }

    template <class Function>
    bool Change(ObjectHandle probe, Function&& function) noexcept {
        return world->With<CommandProbeComponent>(probe, function).IsOk();
    }

    int32 CountOf(ObjectHandle probe) noexcept {
        auto count = world->With<CommandProbeComponent>(
            probe, [](CommandProbeComponent& value) noexcept { return value.count; });
        return count ? count.Value() : -1;
    }

    Vec3d LocationOf(ObjectHandle component) noexcept {
        // 편집과 undo가 미룬 변환 전파를 먼저 끝낸다.
        world->FlushDeferredEditEffects();
        auto at = world->With<SceneComponent>(
            component, [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
        return at ? at.Value() : Vec3d();
    }

    bool SetRoot(ObjectHandle actor, ObjectHandle component) noexcept {
        return world
            ->With<Actor>(
                actor,
                [component](Actor& value) noexcept { return value.SetRootComponent(component); })
            .IsOk();
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        auto root =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken;
    bool hasToken = false;
    bool registered = false;
    UniquePtr<World> world;
};

struct SimulationScene {
    SimulationScene() noexcept
        : edit(WorldKind::Editor, 0x53494d45ull), game(WorldKind::Tryout, 0x53494d47ull) {
    }

    ~SimulationScene() {
        document.Reset();
    }

    bool Start() noexcept {
        if (!edit.registered || !game.registered || !edit.world || !game.world ||
            !edit.world->Initialize() || !game.world->Initialize()) {
            return false;
        }

        auto made = UniquePtr<WorldDocument>::TryMake(edit.allocator, edit.allocator, *edit.world);
        if (!made) {
            return false;
        }

        document = Move(made.Value());
        return document->Start().IsOk();
    }

    Result<SimulationChanges> Keep(Span<const ObjectHandle> actors) noexcept {
        return KeepSimulationChanges(edit.allocator, *document, *game.world, actors);
    }

    bool Has(Span<const ObjectHandle> actors) noexcept {
        return HasSimulationChanges(edit.allocator, *document, *game.world, actors);
    }

    SimulationSide edit;
    SimulationSide game;
    UniquePtr<WorldDocument> document;
};

} // namespace

// 다른 값만 옮기고 undo 하나가 모두 돌린다. Inspector에서 고칠 수 없는 필드는 두고, 옮긴 뒤에는
// 옮길 것이 없다.
TEST(SimulationChanges_CopiesChangedValuesInOneUndo) {
    SimulationScene scene;
    REQUIRE(scene.Start());
    ObjectHandle editActors[2];
    ObjectHandle gameActors[2];
    ObjectHandle editProbes[2];
    ObjectHandle gameProbes[2];
    for (uint64 index = 0; index < 2; ++index) {
        editActors[index] = scene.edit.Spawn(index + 1);
        gameActors[index] = scene.game.Spawn(index + 1);
        editProbes[index] = scene.edit.Add<CommandProbeComponent>(editActors[index]);
        gameProbes[index] = scene.game.Add<CommandProbeComponent>(gameActors[index]);
        REQUIRE(!editProbes[index].IsNull() && !gameProbes[index].IsNull());
    }

    CHECK(!scene.Has(gameActors));
    TransactionHistory& history = scene.document->History();
    auto none = scene.Keep(gameActors);
    REQUIRE(none);
    CHECK(none.Value().actors == 0 && none.Value().properties == 0 &&
          none.Value().firstActor.IsNull());
    CHECK(history.UndoCount() == 0);

    // 조건이 꺼진 limit도 조건과 함께 옮긴다. 저장되지만 고칠 수 없는 넷은 두고 온다.
    REQUIRE(scene.game.Change(gameProbes[0], [](CommandProbeComponent& probe) noexcept {
        probe.count = 12;
        probe.useLimit = true;
        probe.limit = 77;
        probe.settings.shown = 5;
        probe.hidden = 1;
        probe.shownOnly = 1;
        probe.fixed = 1;
        probe.archetypeOnly = 1;
        return probe.values.TryPushBack(3);
    }));
    REQUIRE(scene.game.Change(gameProbes[1], [](CommandProbeComponent& probe) noexcept {
        probe.count = 4;
        return Result<void>::Success();
    }));

    // 컴포넌트를 골라도 그 Actor로 보고, 같은 Actor는 한 번만 센다.
    const ObjectHandle picked[] = {gameActors[0], gameProbes[0], gameActors[1]};
    CHECK(scene.Has(picked));
    auto kept = scene.Keep(picked);
    REQUIRE(kept);
    CHECK(kept.Value().actors == 2);
    CHECK(kept.Value().properties == 6);
    CHECK(kept.Value().skipped == 0);
    CHECK(kept.Value().firstActor == editActors[0]);
    CHECK(history.UndoCount() == 1);
    CHECK(history.NextUndoTitle() == editor::KeepSimulationChangesTitle);
    REQUIRE(scene.edit.Change(editProbes[0], [](CommandProbeComponent& probe) noexcept {
        CHECK(probe.count == 12 && probe.useLimit && probe.limit == 77);
        CHECK(probe.settings.shown == 5);
        CHECK(probe.values.Size() == 1 && probe.values[0] == 3);
        CHECK(probe.hidden == 0 && probe.shownOnly == 0 && probe.fixed == 0 &&
              probe.archetypeOnly == 0);
        return Result<void>::Success();
    }));
    CHECK(scene.edit.CountOf(editProbes[1]) == 4);
    CHECK(!scene.Has(picked));

    REQUIRE(history.Undo());
    CHECK(scene.edit.CountOf(editProbes[0]) == 0 && scene.edit.CountOf(editProbes[1]) == 0);
    REQUIRE(history.Redo());
    CHECK(scene.edit.CountOf(editProbes[0]) == 12 && scene.edit.CountOf(editProbes[1]) == 4);
}

// struct의 고칠 수 없는 멤버도 필드와 함께 옮긴다(UE도 속성 하나를 통째로 옮긴다). 편집 World에서
// 고칠 수 없게 한 객체는 그대로다.
TEST(SimulationChanges_LeavesLockedObjects) {
    SimulationScene scene;
    REQUIRE(scene.Start());
    const ObjectHandle editActor = scene.edit.Spawn(1);
    const ObjectHandle gameActor = scene.game.Spawn(1);
    const ObjectHandle editProbe = scene.edit.Add<CommandProbeComponent>(editActor);
    const ObjectHandle gameProbe = scene.game.Add<CommandProbeComponent>(gameActor);
    REQUIRE(scene.edit.Change(editProbe, [](CommandProbeComponent& probe) noexcept {
        probe.locked = true;
        return Result<void>::Success();
    }));
    REQUIRE(scene.game.Change(gameProbe, [](CommandProbeComponent& probe) noexcept {
        probe.count = 12;
        probe.settings.hidden = 9;
        return Result<void>::Success();
    }));
    const ObjectHandle picked[] = {gameActor};
    CHECK(!scene.Has(picked));
    auto kept = scene.Keep(picked);
    REQUIRE(kept);
    CHECK(kept.Value().properties == 0 && scene.document->History().UndoCount() == 0);

    REQUIRE(scene.edit.Change(editProbe, [](CommandProbeComponent& probe) noexcept {
        probe.locked = false;
        return Result<void>::Success();
    }));
    kept = scene.Keep(picked);
    REQUIRE(kept);
    CHECK(kept.Value().properties == 2 && kept.Value().actors == 1);
    REQUIRE(scene.edit.Change(editProbe, [](CommandProbeComponent& probe) noexcept {
        CHECK(probe.count == 12 && probe.settings.hidden == 9);
        return Result<void>::Success();
    }));
}

// 레벨에 놓은 prefab 인스턴스의 것은 옮기지 않고 수만 센다(Docs/Design/Prefab 16.45.16절).
TEST(SimulationChanges_LeavesPlacedPrefabs) {
    SimulationScene scene;
    REQUIRE(scene.Start());
    ObjectHandle editActors[2];
    ObjectHandle gameActors[2];
    ObjectHandle editProbes[2];
    ObjectHandle gameProbes[2];
    for (uint64 index = 0; index < 2; ++index) {
        editActors[index] = scene.edit.Spawn(index + 1);
        gameActors[index] = scene.game.Spawn(index + 1);
        editProbes[index] = scene.edit.Add<CommandProbeComponent>(editActors[index]);
        gameProbes[index] = scene.game.Add<CommandProbeComponent>(gameActors[index]);
        REQUIRE(!editProbes[index].IsNull() && !gameProbes[index].IsNull());
        REQUIRE(scene.game.Change(gameProbes[index], [](CommandProbeComponent& probe) noexcept {
            probe.count = 12;
            return Result<void>::Success();
        }));
    }

    placed_prefab_test::PlacedPrefabMark mark(*scene.edit.world);
    REQUIRE(mark.Place(editActors[0]));
    scene.document->SetPlacedPrefabsLocked(true);

    // 인스턴스만 고르면 옮길 것이 없다. 같은 Actor를 두 번 골라도 한 번만 센다.
    const ObjectHandle placedOnly[] = {gameActors[0], gameProbes[0]};
    CHECK(!scene.Has(placedOnly));
    auto none = scene.Keep(placedOnly);
    REQUIRE(none);
    CHECK(none.Value().placedPrefabs == 1 && none.Value().actors == 0);
    CHECK(scene.document->History().UndoCount() == 0);

    // 섞어 고르면 나머지는 옮긴다.
    CHECK(scene.Has(gameActors));
    auto kept = scene.Keep(gameActors);
    REQUIRE(kept);
    CHECK(kept.Value().placedPrefabs == 1 && kept.Value().actors == 1);
    CHECK(kept.Value().firstActor == editActors[1]);
    CHECK(scene.edit.CountOf(editProbes[0]) == 0 && scene.edit.CountOf(editProbes[1]) == 12);
    scene.document->SetPlacedPrefabsLocked(false);
}

// 같은 부모 아래면 상대 변환을, 부모가 다르면 월드 자리를 옮긴다. 붙이기는 옮기지 않는다.
TEST(SimulationChanges_CopiesPlacement) {
    SimulationScene scene;
    REQUIRE(scene.Start());
    ObjectHandle editRoots[3];
    ObjectHandle gameActors[3];
    ObjectHandle gameRoots[3];
    for (uint64 index = 0; index < 3; ++index) {
        const Vec3d at(100.0 * static_cast<double>(index), 0.0, 0.0);
        const ObjectHandle editActor = scene.edit.Spawn(index + 1);
        gameActors[index] = scene.game.Spawn(index + 1);
        editRoots[index] = scene.edit.Add<SceneComponent>(editActor);
        gameRoots[index] = scene.game.Add<SceneComponent>(gameActors[index]);
        REQUIRE(scene.edit.SetRoot(editActor, editRoots[index]) &&
                scene.game.SetRoot(gameActors[index], gameRoots[index]));
        const auto place = [&at](SceneComponent& root) noexcept {
            return root.SetRelativeLocation(at);
        };
        REQUIRE(scene.edit.RootOf(editActor) == editRoots[index]);
        REQUIRE(scene.edit.world->With<SceneComponent>(editRoots[index], place));
        REQUIRE(scene.game.world->With<SceneComponent>(
            gameRoots[index], [&place](SceneComponent& root) noexcept {
                root.SetMobility(ComponentMobility::Movable);
                return place(root);
            }));
    }

    // 편집에서는 2가 1에 붙어 있고 게임에서는 떨어져 나갔다.
    const auto attach = [](SimulationSide& side, ObjectHandle child, ObjectHandle parent) noexcept {
        return side.world->With<SceneComponent>(
            child, [parent](SceneComponent& value) noexcept { return value.AttachTo(parent); });
    };
    REQUIRE(attach(scene.edit, editRoots[2], editRoots[1]));
    const Vec3d attachedAt = scene.edit.LocationOf(editRoots[2]);
    CHECK(!scene.Has(Span<const ObjectHandle>(gameActors, 2)));

    REQUIRE(scene.game.world->With<SceneComponent>(gameRoots[0], [](SceneComponent& root) noexcept {
        return root.SetRelativeLocation(Vec3d(0.0, 0.0, 40.0));
    }));
    REQUIRE(scene.game.world->With<SceneComponent>(gameRoots[2], [](SceneComponent& root) noexcept {
        return root.SetRelativeLocation(Vec3d(500.0, 20.0, 0.0));
    }));
    auto kept = scene.Keep(gameActors);
    REQUIRE(kept);
    CHECK(kept.Value().actors == 2 && kept.Value().properties == 2);
    CHECK(scene.edit.LocationOf(editRoots[0]).Equals(Vec3d(0.0, 0.0, 40.0), SimulationTestNear));
    CHECK(scene.edit.LocationOf(editRoots[2]).Equals(Vec3d(500.0, 20.0, 0.0), SimulationTestNear));
    auto parent = scene.edit.world->With<SceneComponent>(
        editRoots[2], [](SceneComponent& value) noexcept { return value.Parent(); });
    CHECK(parent && parent.Value() == editRoots[1]);
    CHECK(!scene.Has(gameActors));

    REQUIRE(scene.document->History().Undo());
    CHECK(scene.edit.LocationOf(editRoots[2]).Equals(attachedAt, SimulationTestNear));
}

// 부모와 떨어져 나간 자식을 함께 골라도, 어느 것을 먼저 골라도 자식은 게임의 월드 자리에 온다.
TEST(SimulationChanges_PlacesChildrenAfterParents) {
    const bool orders[] = {false, true};
    for (const bool childFirst : orders) {
        SimulationScene scene;
        REQUIRE(scene.Start());
        const auto put = [](SimulationSide& side, ObjectHandle root, const Vec3d& at) noexcept {
            return side.world->With<SceneComponent>(root, [&at](SceneComponent& value) noexcept {
                value.SetMobility(ComponentMobility::Movable);
                return value.SetRelativeLocation(at);
            });
        };
        const ObjectHandle editParent = scene.edit.Spawn(1);
        const ObjectHandle editChild = scene.edit.Spawn(2);
        const ObjectHandle gameParent = scene.game.Spawn(1);
        const ObjectHandle gameChild = scene.game.Spawn(2);
        const ObjectHandle editParentRoot = scene.edit.Add<SceneComponent>(editParent);
        const ObjectHandle editChildRoot = scene.edit.Add<SceneComponent>(editChild);
        const ObjectHandle gameParentRoot = scene.game.Add<SceneComponent>(gameParent);
        const ObjectHandle gameChildRoot = scene.game.Add<SceneComponent>(gameChild);
        REQUIRE(put(scene.edit, editParentRoot, Vec3d(100.0, 0.0, 0.0)));
        REQUIRE(put(scene.game, gameParentRoot, Vec3d(100.0, 0.0, 30.0)));
        REQUIRE(put(scene.game, gameChildRoot, Vec3d(7.0, 8.0, 9.0)));
        REQUIRE(scene.edit.world->With<SceneComponent>(
            editChildRoot, [editParentRoot](SceneComponent& value) noexcept {
                return value.AttachTo(editParentRoot);
            }));
        // 월드 자리를 한 번 읽어 옛 행렬이 남게 한다.
        (void)scene.edit.LocationOf(editChildRoot);

        const ObjectHandle picked[] = {childFirst ? gameChild : gameParent,
                                       childFirst ? gameParent : gameChild};
        auto kept = scene.Keep(picked);
        REQUIRE(kept);
        CHECK(kept.Value().actors == 2 && kept.Value().properties >= 2);
        CHECK(scene.edit.LocationOf(editParentRoot)
                  .Equals(Vec3d(100.0, 0.0, 30.0), SimulationTestNear));
        CHECK(
            scene.edit.LocationOf(editChildRoot).Equals(Vec3d(7.0, 8.0, 9.0), SimulationTestNear));
        CHECK(!scene.Has(picked));
    }
}

// 프리팹 인스턴스의 루트는 편집 World에서 앵커를 갖고 게임 World에서는 갖지 않을 수 있다. 움직이지
// 않았으면 다른 것이 없고, 움직였으면 앵커를 둔 채 월드 자리가 맞는다.
TEST(SimulationChanges_KeepsAnchoredRoots) {
    SimulationScene scene;
    REQUIRE(scene.Start());
    const ObjectHandle editActor = scene.edit.Spawn(1);
    const ObjectHandle gameActor = scene.game.Spawn(1);
    const ObjectHandle editRoot = scene.edit.Add<SceneComponent>(editActor);
    const ObjectHandle gameRoot = scene.game.Add<SceneComponent>(gameActor);
    Transform anchor;
    anchor.translation = Vec3d(200.0, 0.0, 0.0);
    REQUIRE(scene.edit.world->SetComponentAnchor(editRoot, anchor));
    const auto move = [&scene, gameRoot](const Vec3d& at) noexcept {
        return scene.game.world->With<SceneComponent>(
            gameRoot, [&at](SceneComponent& value) noexcept {
                value.SetMobility(ComponentMobility::Movable);
                return value.SetRelativeLocation(at);
            });
    };
    REQUIRE(scene.edit.world->With<SceneComponent>(editRoot, [](SceneComponent& value) noexcept {
        value.SetMobility(ComponentMobility::Movable);
        return Result<void>::Success();
    }));
    REQUIRE(move(Vec3d(200.0, 0.0, 0.0)));
    const ObjectHandle picked[] = {gameActor};
    CHECK(!scene.Has(picked));

    REQUIRE(move(Vec3d(200.0, 50.0, 0.0)));
    auto kept = scene.Keep(picked);
    REQUIRE(kept);
    CHECK(kept.Value().properties == 1);
    CHECK(scene.edit.LocationOf(editRoot).Equals(Vec3d(200.0, 50.0, 0.0), SimulationTestNear));
    CHECK(scene.edit.world->GetComponentAnchor(editRoot));
    CHECK(!scene.Has(picked));
}

// 읽기 전용 문서와 열린 기록에는 옮기지 않는다.
TEST(SimulationChanges_RefusesClosedDocuments) {
    SimulationScene scene;
    REQUIRE(scene.Start());
    const ObjectHandle editActor = scene.edit.Spawn(1);
    const ObjectHandle gameActor = scene.game.Spawn(1);
    const ObjectHandle editProbe = scene.edit.Add<CommandProbeComponent>(editActor);
    const ObjectHandle gameProbe = scene.game.Add<CommandProbeComponent>(gameActor);
    REQUIRE(scene.game.Change(gameProbe, [](CommandProbeComponent& probe) noexcept {
        probe.count = 12;
        return Result<void>::Success();
    }));
    const ObjectHandle picked[] = {gameActor};
    scene.document->SetReadOnly(true);
    CHECK(!scene.Has(picked));
    auto kept = scene.Keep(picked);
    CHECK(!kept && kept.Error() == ErrorCode::PermissionDenied);

    scene.document->SetReadOnly(false);
    auto open = scene.document->History().Begin("Other");
    REQUIRE(open);
    CHECK(!scene.Has(picked));
    kept = scene.Keep(picked);
    CHECK(!kept && kept.Error() == ErrorCode::Busy);
    REQUIRE(scene.document->History().Cancel(open.Value()));
    CHECK(scene.Has(picked) && scene.edit.CountOf(editProbe) == 0);
}

// 다른 Actor와 컴포넌트를 가리키는 참조는 편집 World의 짝이 된다. 게임에만 있는 것을 가리키면 그
// 필드만 두고 온다. 게임에만 있는 Actor는 옮기지 않는다.
TEST(SimulationChanges_MapsReferences) {
    SimulationScene scene;
    REQUIRE(scene.Start());
    const ObjectHandle editActor = scene.edit.Spawn(1);
    const ObjectHandle editOther = scene.edit.Spawn(2);
    const ObjectHandle editShape = scene.edit.Add<CommandShapeProbeComponent>(editActor);
    const ObjectHandle editPart = scene.edit.Add<CommandProbeComponent>(editOther);
    const ObjectHandle gameActor = scene.game.Spawn(1);
    const ObjectHandle gameOther = scene.game.Spawn(2);
    const ObjectHandle spawned = scene.game.Spawn(3);
    const ObjectHandle gameShape = scene.game.Add<CommandShapeProbeComponent>(gameActor);
    const ObjectHandle gamePart = scene.game.Add<CommandProbeComponent>(gameOther);
    const ObjectHandle spawnedPart = scene.game.Add<CommandProbeComponent>(spawned);
    REQUIRE(!editShape.IsNull() && !editPart.IsNull() && !gameShape.IsNull() &&
            !gamePart.IsNull() && !spawnedPart.IsNull());

    const auto link = [&scene, gameShape](ObjectHandle target, ObjectHandle part) noexcept {
        World& world = *scene.game.world;
        return world.With<CommandShapeProbeComponent>(
            gameShape, [&](CommandShapeProbeComponent& shape) noexcept {
                shape.part = WeakObjectRef<Component>(part);
                return world.Objects().SetReference(world.Access(), gameShape, shape.target,
                                                    target);
            });
    };
    REQUIRE(link(gameOther, gamePart));
    const ObjectHandle picked[] = {gameActor, spawned};
    auto kept = scene.Keep(picked);
    REQUIRE(kept);
    CHECK(kept.Value().actors == 1 && kept.Value().properties == 2 && kept.Value().skipped == 0);
    const auto linkedTo = [&scene, editShape](ObjectHandle target, ObjectHandle part) noexcept {
        auto same = scene.edit.world->With<CommandShapeProbeComponent>(
            editShape, [target, part](CommandShapeProbeComponent& shape) noexcept {
                return shape.target.Handle() == target && shape.part.Handle() == part;
            });
        return same && same.Value();
    };
    CHECK(linkedTo(editOther, editPart));

    REQUIRE(link(spawned, spawnedPart));
    CHECK(!scene.Has(picked));
    kept = scene.Keep(picked);
    REQUIRE(kept);
    CHECK(kept.Value().properties == 0 && kept.Value().skipped == 2);
    CHECK(linkedTo(editOther, editPart));
    CHECK(scene.document->History().UndoCount() == 1);

    REQUIRE(scene.document->History().Undo());
    CHECK(linkedTo(ObjectHandle(), ObjectHandle()));
}

} // namespace simulation_changes_tests_file

#endif
