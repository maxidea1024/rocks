#include "PlacedPrefabEditTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/ActorDuplicate.h>
#include <EditorBackend/WorldEditing/ActorDuplicatePlan.h>
#include <EditorBackend/WorldEditing/PlacedPrefabListing.h>
#include <EditorBackend/WorldEditing/PlacedPrefabs.h>
#include <Object/Event.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/ChildActorComponent.generated.h>
#include <World/ChildActorComponent.h>
#include <World/Level.generated.h>
#include <World/Primitives/TriggerBox.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/WorldCreationPermit.h>
#include <WorldTestFixtures/EntityReferenceFixture.generated.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/TransientSceneFixture.generated.h>

// 놓은 prefab 인스턴스의 복제 시험이다(Docs/Design/Prefab/41-Pf10dDuplicate.ko.md 16.45.20절):
// 하나와 여럿, 보통 Actor와 섞인 참조와 부착, undo와 redo, 거부의 까닭.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace placed_prefab_duplicate_tests_file {

using namespace rocks::placed_prefab_edit_test;
using editor::ActorDuplicatePlan;
using editor::ActorDuplicateRefusal;
using editor::DuplicateActorsRecorded;
using editor::FindPlacedPrefab;
using editor::PlacedPrefabRefusal;
using editor::PlacePrefabsRecorded;
using editor::PlanActorDuplicate;
using editor::ReadPlacedPrefabLabel;
using editor::SetPlacedPrefabLabelRecorded;
using editor::TransactionScope;
using world_fixture::EntityReferenceProbeComponent;
using world_fixture::PrefabEventComponent;
using world_fixture::TransientSceneComponent;

namespace {

constexpr double CopyOffset = 250.0;

struct DuplicateScene : EditScene {
    using EditScene::EditScene;

    Result<void> Duplicate(Span<const ObjectHandle> sources, Span<ObjectHandle> copies) noexcept {
        TransactionScope scope(History(), "Duplicate");
        return DuplicateActorsRecorded(History(), GetWorld(), sources,
                                       {.offset = Vec3d(CopyOffset, 0.0, 0.0)}, copies);
    }

    ObjectHandle SpawnPlain() noexcept {
        SpawnParams params;
        params.level = Level();
        auto spawned = GetWorld().SpawnActor<SubobjectActor>(params);
        return spawned ? spawned.Value() : ObjectHandle{};
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        auto root = GetWorld().With<Actor>(
            actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    ObjectHandle ParentOf(ObjectHandle component) noexcept {
        auto parent = GetWorld().With<SceneComponent>(
            component, [](SceneComponent& value) noexcept { return value.Parent(); });
        return parent ? parent.Value() : ObjectHandle{};
    }

    Vec3d PlaceOf(ObjectHandle actor) noexcept {
        auto place = GetWorld().With<SceneComponent>(
            RootOf(actor), [](SceneComponent& value) noexcept { return value.WorldLocation(); });
        return place ? place.Value() : Vec3d::Zero();
    }

    bool Attach(ObjectHandle child, ObjectHandle parent) noexcept {
        return GetWorld()
            .With<SceneComponent>(RootOf(child),
                                  [&](SceneComponent& value) noexcept {
                                      return value.AttachTo(RootOf(parent),
                                                            AttachmentRules::KeepWorldTransform());
                                  })
            .IsOk();
    }

    template <class T>
    ObjectHandle PartOf(ObjectHandle actor) noexcept {
        ObjectHandle found{};
        (void)GetWorld().With<Actor>(actor, [&](Actor& value) noexcept {
            for (const ObjectHandle component : value.Components()) {
                if (found.IsNull() && GetWorld().With<T>(component, [](T&) noexcept {})) {
                    found = component;
                }
            }
        });
        return found;
    }

    // actor에 Entity 참조 하나를 가진 Component를 더한다.
    bool AddEntityProbe(ObjectHandle actor, ObjectHandle target) noexcept {
        auto probe = GetWorld().AddComponent<EntityReferenceProbeComponent>(actor);
        return probe && GetWorld()
                            .With<EntityReferenceProbeComponent>(
                                probe.Value(),
                                [&](EntityReferenceProbeComponent& value) noexcept {
                                    value.target.entity = GetWorld().GetEntityId(target);
                                })
                            .IsOk();
    }

    Guid EntityTarget(ObjectHandle actor) noexcept {
        auto read = GetWorld().With<EntityReferenceProbeComponent>(
            PartOf<EntityReferenceProbeComponent>(actor),
            [](EntityReferenceProbeComponent& value) noexcept { return value.target.entity; });
        return read ? read.Value() : Guid{};
    }

    // actor 하나를 골랐을 때 거부하는 까닭이다.
    PlacedPrefabRefusal Refusal(ObjectHandle actor) noexcept {
        ActorDuplicatePlan plan(env.allocator);
        const ObjectHandle one[] = {actor};
        CHECK(PlanActorDuplicate(GetWorld(), one, plan));
        CHECK(plan.actors.IsEmpty() && !plan.hasInstances && plan.refused.Size() == 1);
        return plan.refused.Size() == 1 &&
                       plan.refused[0].reason == ActorDuplicateRefusal::PrefabInstance
                   ? plan.refused[0].placed
                   : PlacedPrefabRefusal::None;
    }
};

} // namespace

// 사본은 새 인스턴스이고 override와 더한 컴포넌트가 같다. undo와 redo가 같은 handle을 준다.
TEST(PlacedPrefabDuplicate_CopiesOneInstance) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DuplicateScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    const ObjectHandle source = scene.expanded.Expanded();
    REQUIRE(scene.AddEntityProbe(source, source));
    const Guid key = FindPlacedPrefab(world, source).key;
    {
        TransactionScope scope(history, "Name");
        REQUIRE(SetPlacedPrefabLabelRecorded(history, world, key, "Lamp"));
    }

    const usize steps = history.UndoCount();
    const ObjectHandle sources[] = {source};
    ActorDuplicatePlan plan(env.allocator);
    REQUIRE(PlanActorDuplicate(world, sources, plan));
    CHECK(plan.actors.Size() == 1 && plan.refused.IsEmpty() && plan.hasInstances);
    ObjectHandle copies[1];
    REQUIRE(scene.Duplicate(sources, copies));
    CHECK(history.UndoCount() == steps + 1);
    CHECK(scene.PlacedCount() == 2);
    const PlacedPrefab copied = FindPlacedPrefab(world, copies[0]);
    CHECK(!(copied.key == Guid{}) && !(copied.key == key));
    CHECK(copied.prefab == FixedId(GroupPrefabId));
    CHECK(scene.PlaceOf(copies[0]) == scene.PlaceOf(source) + Vec3d(CopyOffset, 0.0, 0.0));
    // 자기를 가리키던 값은 사본을 가리킨다.
    const Guid entity = world.GetEntityId(copies[0]);
    CHECK(!(entity == world.GetEntityId(source)));
    CHECK(scene.EntityTarget(copies[0]) == entity);
    CHECK(scene.EntityTarget(source) == world.GetEntityId(source));
    String label(env.allocator);
    REQUIRE(ReadPlacedPrefabLabel(world, copied.key, label));
    CHECK(label.View() == "Lamp2");

    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(scene.PlacedCount() == 1);
        CHECK(!scene.IsAlive(copies[0]) && scene.IsAlive(source));
        REQUIRE(history.Redo());
        CHECK(scene.PlacedCount() == 2);
        CHECK(FindPlacedPrefab(world, copies[0]).key == copied.key);
        CHECK(world.GetEntityId(copies[0]) == entity);
        CHECK(scene.EntityTarget(copies[0]) == entity);
    }
}

// 한 인스턴스의 Actor 둘을 고르면 사본은 하나이고 copies가 저마다의 짝을 준다.
TEST(PlacedPrefabDuplicate_TwoActorsOfOneInstance) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DuplicateScene scene(env);
    REQUIRE(scene.Start() && scene.AuthorPair());
    World& world = scene.GetWorld();
    const PrefabPlace places[] = {PlaceAt(PairPrefabId, 300.0)};
    Guid keys[1];
    {
        TransactionScope scope(scene.History(), "Place");
        REQUIRE(PlacePrefabsRecorded(scene.History(), world, scene.Level(), places, keys));
    }

    const Array<ObjectHandle> pair = scene.ActorsOf(keys[0]);
    REQUIRE(pair.Size() == 2);
    const ObjectHandle sources[] = {pair[1], pair[0]};
    ObjectHandle copies[2];
    REQUIRE(scene.Duplicate(sources, copies));
    CHECK(scene.PlacedCount() == 3);
    const Guid copied = FindPlacedPrefab(world, copies[0]).key;
    CHECK(!(copied == keys[0]) && copied == FindPlacedPrefab(world, copies[1]).key);
    for (usize index = 0; index < 2; ++index) {
        // 서로를 가리키던 참조는 사본 안에서 서로를 가리킨다.
        CHECK(scene.Pointed(scene.PartOf<ReferenceProbeComponent>(copies[index])) ==
              copies[1 - index]);
    }

    const ObjectHandle twice[] = {pair[0], pair[0]};
    CHECK(ErrorOf(scene.Duplicate(twice, copies)) == ErrorCode::InvalidArgument);
    CHECK(copies[0].IsNull() && copies[1].IsNull() && scene.PlacedCount() == 3);
}

// 보통 Actor와 인스턴스를 함께 복제하면 서로의 사본을 가리킨다. 밖을 가리키는 값은 그대로다.
TEST(PlacedPrefabDuplicate_MixedReferencesFollowCopies) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DuplicateScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    const ObjectHandle instance = scene.expanded.Expanded();
    const ObjectHandle plain = scene.SpawnPlain();
    const ObjectHandle other = scene.SpawnPlain();
    const ObjectHandle outside = scene.SpawnPlain();
    REQUIRE(!plain.IsNull() && !other.IsNull() && !outside.IsNull());
    REQUIRE(!scene.AddProbe(plain, instance).IsNull() && !scene.AddProbe(other, outside).IsNull());
    REQUIRE(scene.AddEntityProbe(plain, instance) && scene.AddEntityProbe(instance, plain) &&
            scene.AddEntityProbe(other, outside));
    const ObjectHandle sources[] = {plain, instance, other};
    ObjectHandle copies[3];
    REQUIRE(scene.Duplicate(sources, copies));
    const auto linked = [&]() noexcept {
        return scene.Pointed(scene.PartOf<ReferenceProbeComponent>(copies[0])) == copies[1] &&
               scene.Pointed(scene.PartOf<ReferenceProbeComponent>(copies[2])) == outside &&
               scene.EntityTarget(copies[0]) == world.GetEntityId(copies[1]) &&
               scene.EntityTarget(copies[1]) == world.GetEntityId(copies[0]) &&
               scene.EntityTarget(copies[2]) == world.GetEntityId(outside);
    };
    CHECK(linked());
    // 원본은 그대로다.
    CHECK(scene.Pointed(scene.PartOf<ReferenceProbeComponent>(plain)) == instance);
    CHECK(scene.EntityTarget(instance) == world.GetEntityId(plain));

    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(!scene.IsAlive(copies[0]) && !scene.IsAlive(copies[1]) && !scene.IsAlive(copies[2]));
        CHECK(scene.PlacedCount() == 1);
        REQUIRE(history.Redo());
        CHECK(linked());
    }

    // 인스턴스를 빼면 사본도 원래 인스턴스를 가리킨다.
    const ObjectHandle alone[] = {plain};
    ObjectHandle one[1];
    REQUIRE(scene.Duplicate(alone, one));
    CHECK(scene.Pointed(scene.PartOf<ReferenceProbeComponent>(one[0])) == instance);
    CHECK(scene.EntityTarget(one[0]) == world.GetEntityId(instance));
}

// 인스턴스에 붙은 보통 Actor는 부모의 사본에 붙고 한 번만 옮겨진다.
TEST(PlacedPrefabDuplicate_AttachedActorMovesOnce) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DuplicateScene scene(env);
    REQUIRE(scene.Start());
    TransactionHistory& history = scene.History();
    const ObjectHandle instance = scene.expanded.Expanded();
    const ObjectHandle plain = scene.SpawnPlain();
    REQUIRE(!plain.IsNull() && scene.Attach(plain, instance));
    const Vec3d before = scene.PlaceOf(plain);
    const ObjectHandle sources[] = {plain, instance};
    ObjectHandle copies[2];
    REQUIRE(scene.Duplicate(sources, copies));
    const auto placed = [&]() noexcept {
        return scene.ParentOf(scene.RootOf(copies[0])) == scene.RootOf(copies[1]) &&
               scene.PlaceOf(copies[0]) == before + Vec3d(CopyOffset, 0.0, 0.0);
    };
    CHECK(placed());
    REQUIRE(history.Undo());
    CHECK(scene.ParentOf(scene.RootOf(plain)) == scene.RootOf(instance));
    REQUIRE(history.Redo());
    CHECK(placed());

    // 혼자 복제하면 같은 부모에 붙고 스스로 옮겨진다.
    const ObjectHandle alone[] = {plain};
    ObjectHandle one[1];
    REQUIRE(scene.Duplicate(alone, one));
    CHECK(scene.ParentOf(scene.RootOf(one[0])) == scene.RootOf(instance));
    CHECK(scene.PlaceOf(one[0]) == before + Vec3d(CopyOffset, 0.0, 0.0));
}

// 저장하지 않는 객체는 사본에 없다. 그것을 가리키던 참조는 비고, 거기 붙은 Actor는 그 위의 부모에
// 붙으며 World 자리를 지킨다.
TEST(PlacedPrefabDuplicate_UnsavedPartsAreDropped) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DuplicateScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    const ObjectHandle instance = scene.expanded.Expanded();
    const ObjectHandle plain = scene.SpawnPlain();
    REQUIRE(!plain.IsNull());
    auto dropped = world.AddComponent<TransientSceneComponent>(instance);
    REQUIRE(dropped);
    REQUIRE(world.With<SceneComponent>(dropped.Value(), [&](SceneComponent& value) noexcept {
        return value.AttachTo(scene.RootOf(instance), AttachmentRules::KeepWorldTransform());
    }));
    REQUIRE(world.With<SceneComponent>(scene.RootOf(plain), [&](SceneComponent& value) noexcept {
        return value.AttachTo(dropped.Value(), AttachmentRules::KeepWorldTransform());
    }));
    REQUIRE(!scene.AddProbe(plain, dropped.Value()).IsNull());
    const Vec3d before = scene.PlaceOf(plain);
    const ObjectHandle sources[] = {plain, instance};
    ObjectHandle copies[2];
    REQUIRE(scene.Duplicate(sources, copies));
    CHECK(scene.PartOf<TransientSceneComponent>(copies[1]).IsNull());
    CHECK(scene.Pointed(scene.PartOf<ReferenceProbeComponent>(copies[0])).IsNull());
    CHECK(scene.ParentOf(scene.RootOf(copies[0])) == scene.RootOf(copies[1]));
    CHECK(scene.PlaceOf(copies[0]) == before + Vec3d(CopyOffset, 0.0, 0.0));
}

// 인스턴스의 ChildActorComponent가 만든 자식에 붙은 보통 Actor는 사본 인스턴스의 같은 컴포넌트에
// 붙고, 자식을 가리키던 참조는 빈다.
TEST(PlacedPrefabDuplicate_ChildActorsStayOut) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DuplicateScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    const ObjectHandle instance = scene.expanded.Expanded();
    const ObjectHandle plain = scene.SpawnPlain();
    auto mount = world.AddComponent<ChildActorComponent>(instance);
    REQUIRE(!plain.IsNull() && mount);
    REQUIRE(world.With<SceneComponent>(mount.Value(), [&](SceneComponent& value) noexcept {
        return value.AttachTo(scene.RootOf(instance), AttachmentRules::KeepWorldTransform());
    }));
    REQUIRE(world.With<ChildActorComponent>(mount.Value(), [](ChildActorComponent& value) noexcept {
        return value.SetChildActorClass(ClassRef<Actor>(ObjectTypeIdOf<TriggerBox>()));
    }));
    const ObjectHandle child = world.ChildActorOf(mount.Value());
    REQUIRE(!child.IsNull() && scene.Attach(plain, child));
    REQUIRE(!scene.AddProbe(plain, child).IsNull());
    const Vec3d before = scene.PlaceOf(plain);
    const ObjectHandle sources[] = {plain, instance};
    ObjectHandle copies[2];
    REQUIRE(scene.Duplicate(sources, copies));
    const auto placed = [&]() noexcept {
        const ObjectHandle copied = scene.PartOf<ChildActorComponent>(copies[1]);
        const ObjectHandle made = world.ChildActorOf(copied);
        return !made.IsNull() && !(made == child) &&
               scene.ParentOf(scene.RootOf(copies[0])) == copied &&
               scene.Pointed(scene.PartOf<ReferenceProbeComponent>(copies[0])).IsNull() &&
               (scene.PlaceOf(copies[0]) - before - Vec3d(CopyOffset, 0.0, 0.0)).Length() < 1.0e-6;
    };
    CHECK(placed());
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(scene.PlacedCount() == 1);
        REQUIRE(history.Redo());
        CHECK(placed());
    }
}

// 그대로 저장하지 못하는 인스턴스는 까닭과 함께 거부하고, 함께 고른 것도 만들지 않는다.
TEST(PlacedPrefabDuplicate_RefusesWhatCannotBeStored) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DuplicateScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    const ObjectHandle instance = scene.expanded.Expanded();
    const ObjectHandle plain = scene.SpawnPlain();
    REQUIRE(!plain.IsNull());
    const ObjectHandle sources[] = {plain, instance};
    const auto refuses = [&]() noexcept {
        ObjectHandle copies[2] = {plain, plain};
        const usize steps = history.UndoCount();
        return ErrorOf(scene.Duplicate(sources, copies)) == ErrorCode::Unsupported &&
               copies[0].IsNull() && copies[1].IsNull() && scene.PlacedCount() == 1 &&
               history.UndoCount() == steps;
    };

    const ObjectHandle probe = scene.AddProbe(instance, plain);
    REQUIRE(!probe.IsNull());
    CHECK(scene.Refusal(instance) == PlacedPrefabRefusal::OutsideReference);
    CHECK(refuses());
    REQUIRE(EditScene::Point(world, probe, ObjectHandle{}));

    REQUIRE(scene.Attach(instance, plain));
    CHECK(scene.Refusal(instance) == PlacedPrefabRefusal::Attachment);
    CHECK(refuses());
    REQUIRE(world.With<SceneComponent>(scene.RootOf(instance), [](SceneComponent& value) noexcept {
        return value.Detach(AttachmentRule::KeepWorld);
    }));

    auto component = world.AddComponent<PrefabEventComponent>(instance);
    REQUIRE(component);
    auto function =
        world.Objects().Types().FindFunctionByName(ObjectTypeIdOf<PrefabEventComponent>(), "Add");
    REQUIRE(function);
    const Guid id = function.Value().Schema().id;
    auto bound = world.With<PrefabEventComponent>(
        component.Value(), [&](PrefabEventComponent& value) noexcept {
            return value.fired.TryBind(world.Objects(), world.Access(), component.Value(), id)
                .IsOk();
        });
    REQUIRE(bound && bound.Value());
    CHECK(scene.Refusal(instance) == PlacedPrefabRefusal::NotSaveable);
    CHECK(refuses());

    // 나머지만 복제할 수 있게 나눈다.
    ActorDuplicatePlan plan(env.allocator);
    REQUIRE(PlanActorDuplicate(world, sources, plan));
    CHECK(plan.actors.Size() == 1 && plan.actors[0] == plain && plan.refused.Size() == 1);
    CHECK(!plan.hasInstances);
}

// 레벨이 다른 인스턴스를 함께 복제하면 사본은 저마다 원본의 레벨에 생기고 서로를 가리킨다.
TEST(PlacedPrefabDuplicate_LevelsStayApart) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DuplicateScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    auto other = world.CreateLevel("Other");
    REQUIRE(other);
    const PrefabPlace places[] = {PlaceAt(GroupPrefabId, 300.0)};
    Guid keys[1];
    {
        TransactionScope scope(history, "Place");
        REQUIRE(PlacePrefabsRecorded(history, world, other.Value(), places, keys));
    }

    const ObjectHandle near_ = scene.expanded.Expanded();
    const Array<ObjectHandle> placed = scene.ActorsOf(keys[0]);
    REQUIRE(placed.Size() == 1);
    const ObjectHandle far_ = placed[0];
    REQUIRE(scene.AddEntityProbe(near_, far_) && scene.AddEntityProbe(far_, near_));
    const ObjectHandle sources[] = {far_, near_};
    ObjectHandle copies[2];
    REQUIRE(scene.Duplicate(sources, copies));
    CHECK(world.GetActorLevel(copies[0]).Value() == other.Value());
    CHECK(world.GetActorLevel(copies[1]).Value() == scene.Level());
    CHECK(scene.EntityTarget(copies[0]) == world.GetEntityId(copies[1]));
    CHECK(scene.EntityTarget(copies[1]) == world.GetEntityId(copies[0]));
    REQUIRE(history.Undo());
    CHECK(!scene.IsAlive(copies[0]) && !scene.IsAlive(copies[1]));
    REQUIRE(history.Redo());
    CHECK(scene.EntityTarget(copies[0]) == world.GetEntityId(copies[1]));
}

// 같은 레벨을 두 번 연 레벨 인스턴스에서도 서로 섞이지 않는다.
TEST(PlacedPrefabDuplicate_LevelInstancesStayApart) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DuplicateScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    auto level = world.CreateLevel("Template");
    REQUIRE(level);
    auto bytes = SaveObjectGraph(env.allocator, world.Objects(), world.Access(), level.Value());
    REQUIRE(bytes);
    const Guid instances[] = {Guid{1, 11}, Guid{1, 12}};
    // 레벨마다 서로를 가리키는 인스턴스 둘이다.
    ObjectHandle sources[4];
    ObjectHandle levels[2];
    for (usize index = 0; index < 2; ++index) {
        auto permit = world.BeginExternalCreation();
        REQUIRE(permit);
        ObjectGraphLoadOptions load;
        load.worldOnlyCreationKey = permit.Value().CreationKey();
        auto root = LoadObjectGraph(env.allocator, world.Objects(), env.types, world.Access(),
                                    bytes.Value().View(), load);
        REQUIRE(root);
        permit.Value().Release();
        LevelAdoptOptions options;
        options.levelInstanceGuid = instances[index];
        auto adopted = world.AdoptLevel(Move(root.Value()), Move(options));
        REQUIRE(adopted);
        levels[index] = adopted.Value().level;
        const PrefabPlace places[] = {PlaceAt(GroupPrefabId, 300.0), PlaceAt(GroupPrefabId, 500.0)};
        Guid keys[2];
        TransactionScope scope(history, "Place");
        REQUIRE(PlacePrefabsRecorded(history, world, levels[index], places, keys));
        for (usize at = 0; at < 2; ++at) {
            const Array<ObjectHandle> placed = scene.ActorsOf(keys[at]);
            REQUIRE(placed.Size() == 1);
            sources[index * 2 + at] = placed[0];
        }
    }

    for (usize index = 0; index < 4; ++index) {
        REQUIRE(scene.AddEntityProbe(sources[index], sources[index ^ 1]));
    }

    ObjectHandle copies[4];
    REQUIRE(scene.Duplicate(sources, copies));
    for (usize index = 0; index < 4; ++index) {
        const ObjectHandle owner = levels[index / 2];
        CHECK(world.GetActorLevel(copies[index]).Value() == owner);
        EntityRef ref(env.allocator);
        ref.entity = scene.EntityTarget(copies[index]);
        CHECK(world.Resolve(ref, owner) == copies[index ^ 1]);
    }
}

// 어느 할당이 실패해도 사본과 기록이 하나도 남지 않고 원본은 그대로다.
TEST(PlacedPrefabDuplicate_AnyFailedAllocationLeavesNothing) {
    // failing이 env보다 오래 산다. 레벨 세션이 둘 다 쓴다.
    SystemAllocator system;
    test::NFailAllocator failing(system);
    AssetEnv env;
    REQUIRE(env.Ready());
    DuplicateScene scene(env);
    REQUIRE(scene.Start(&failing));
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    const ObjectHandle instance = scene.expanded.Expanded();
    const ObjectHandle plain = scene.SpawnPlain();
    REQUIRE(!plain.IsNull() && !scene.AddProbe(plain, instance).IsNull());
    REQUIRE(scene.AddEntityProbe(instance, plain));
    const ObjectHandle sources[] = {plain, instance};
    const auto actorCount = [&]() noexcept {
        usize count = 0;
        world.ForEachActor([&](ObjectHandle) noexcept { ++count; });
        return count;
    };
    const usize actors = actorCount();
    const usize steps = history.UndoCount();
    usize failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        ObjectHandle copies[2] = {plain, plain};
        bool made = false;
        {
            TransactionScope scope(history, "Duplicate");
            failing.FailOnAttempt(attempt);
            made = DuplicateActorsRecorded(history, world, sources,
                                           {.offset = Vec3d(CopyOffset, 0.0, 0.0)}, copies)
                       .IsOk();
            // FailOnAttempt가 세는 것은 이 호출의 할당뿐이다.
            if (failing.Attempts() < attempt) {
                failing.DisableFailure();
                CHECK(made);
                break;
            }

            failing.DisableFailure();
        }

        if (made) {
            // 없어도 되는 할당이었다. 사본은 온전하다.
            REQUIRE(history.Undo());
        } else {
            ++failures;
            CHECK(copies[0].IsNull() && copies[1].IsNull());
            CHECK(history.UndoCount() == steps);
        }

        REQUIRE(world.Settle());
        REQUIRE(scene.PlacedCount() == 1 && actorCount() == actors);
        REQUIRE(scene.EntityTarget(instance) == world.GetEntityId(plain));
    }

    CHECK(failures > 0);
    CHECK(scene.PlacedCount() == 2 && actorCount() == actors + 2);
}

} // namespace placed_prefab_duplicate_tests_file

#endif
