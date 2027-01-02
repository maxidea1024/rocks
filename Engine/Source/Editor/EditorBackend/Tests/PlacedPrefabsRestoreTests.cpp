#include "PlacedPrefabEditTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/Transactions/ReversalPlan.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/PlacedPrefabs.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Object/NativeClass.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Component.generated.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>

// 지운 prefab 인스턴스를 undo로 되살리는 시험이다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.17절
// PF10b4): 들어오는 참조, 섞인 목록, 한 Transaction의 놓기와 지우기, 서로 가리키는 루트, 코드가
// 먼저 없앤 Actor, 등록 hook의 실패, 펼치지 못한 배치, 고른 거래만 되돌리기.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace placed_prefabs_restore_tests_file {

using namespace rocks::placed_prefab_edit_test;
using editor::DestroyActorsRecorded;
using editor::FindPlacedPrefab;
using editor::ListPlacedPrefabs;
using editor::PlacePrefabsRecorded;
using editor::RemovePlacedPrefabsRecorded;
using editor::ReversalPlan;
using editor::TransactionScope;
using world_fixture::PrefabEventComponent;

namespace {

// 켠 동안 등록에 실패한다.
bool g_refuseRegister = false;

class StubbornComponent final : public Component {
    ROCKS_NATIVE_TYPE(StubbornComponent, Component, 0x58c1f7e2906bd34aull, 0xb27d4e0f9a6315c8ull)

public:
    explicit StubbornComponent(Allocator& allocator) noexcept : Component(allocator) {
    }

    Result<void> OnRegister() noexcept override {
        // 컴포넌트의 실패만으로는 그 컴포넌트만 빠진다. Actor를 없애야 인스턴스가 실패한다.
        return g_refuseRegister ? GetWorld().DestroyActor(GetOwner()) : Result<void>::Success();
    }
};

// 장면보다 오래 사는 타입 등록이다. 부모 타입(Component)은 장면이 시작하며 등록하므로 그 뒤에
// Register를 부른다.
struct StubbornType {
    explicit StubbornType(TypeRegistry& registry) noexcept : types(registry) {
    }

    ~StubbornType() {
        g_refuseRegister = false;
        if (registered) {
            CHECK(types.Unregister(token));
        }
    }

    StubbornType(const StubbornType&) = delete;
    StubbornType& operator=(const StubbornType&) = delete;

    bool Register() noexcept {
        auto made = RegisterNativeClass<StubbornComponent>(types);
        registered = made.IsOk();
        if (registered) {
            token = made.Value();
        }

        return registered;
    }

    TypeRegistry& types;
    TypeRegistrationToken token;
    bool registered = false;
};

} // namespace

// 밖의 강한 참조는 끊었다가 되돌리고, 인스턴스는 같은 handle·Entity ID·자리로 돌아온다. 코드가 더한
// Component도 함께 돌아온다.
TEST(PlacedPrefabRestore_OutsideReferenceRoundTrip) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    const ObjectHandle placed = scene.expanded.Expanded();
    const PlacedPrefab before = FindPlacedPrefab(world, placed);
    const Guid entity = world.GetEntityId(placed);
    auto keeper = world.SpawnActor<SubobjectActor>();
    REQUIRE(keeper);
    const ObjectHandle probe = scene.AddProbe(keeper.Value(), placed);
    const ObjectHandle inner = scene.AddProbe(placed, placed);
    REQUIRE(!probe.IsNull() && !inner.IsNull());
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle doomed[] = {placed};
        REQUIRE(DestroyActorsRecorded(history, world, doomed));
    }

    for (uint32 round = 0; round < 2; ++round) {
        CHECK(!scene.IsAlive(placed) && scene.PlacedCount() == 0);
        CHECK(scene.Pointed(probe).IsNull());
        CHECK(history.SnapshotBytes() > 0);
        REQUIRE(history.Undo());
        CHECK(scene.IsAlive(placed) && scene.IsAlive(inner) && scene.PlacedCount() == 1);
        CHECK(scene.Pointed(probe) == placed && scene.Pointed(inner) == placed);
        const PlacedPrefab after = FindPlacedPrefab(world, placed);
        CHECK(after.key == before.key && after.prefab == before.prefab);
        CHECK(after.transform.translation == before.transform.translation);
        CHECK(world.GetEntityId(placed) == entity);
        CHECK(world.Objects().Stats().heldSlots == 0);
        REQUIRE(history.Redo());
    }

    REQUIRE(history.Undo());
    CHECK(scene.Pointed(probe) == placed);
}

// 보통 Actor와 인스턴스를 함께 지우면 undo 한 번에 모두 돌아온다.
TEST(PlacedPrefabRestore_MixedSelection) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    const ObjectHandle placed = scene.expanded.Expanded();
    auto plain = world.SpawnActor<SubobjectActor>();
    REQUIRE(plain);
    const ObjectHandle probe = scene.AddProbe(plain.Value(), placed);
    REQUIRE(!probe.IsNull());
    {
        TransactionScope scope(history, "Delete Both");
        const ObjectHandle doomed[] = {placed, plain.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, doomed));
    }

    CHECK(history.UndoCount() == 1);
    for (uint32 round = 0; round < 2; ++round) {
        CHECK(!scene.IsAlive(placed) && !scene.IsAlive(plain.Value()));
        REQUIRE(history.Undo());
        CHECK(scene.IsAlive(placed) && scene.IsAlive(plain.Value()));
        CHECK(scene.Pointed(probe) == placed);
        CHECK(world.Objects().Stats().heldSlots == 0);
        REQUIRE(history.Redo());
    }
}

// 인스턴스가 먼저 되살아나도, 함께 지운 보통 Actor로 가는 이벤트 연결은 남는다.
TEST(PlacedPrefabRestore_MixedSelectionKeepsEvents) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    const ObjectHandle placed = scene.expanded.Expanded();
    auto plain = world.SpawnActor<SubobjectActor>();
    REQUIRE(plain);
    auto publisher = world.AddComponent<PrefabEventComponent>(placed);
    auto listener = world.AddComponent<PrefabEventComponent>(plain.Value());
    auto function =
        world.Objects().Types().FindFunctionByName(ObjectTypeIdOf<PrefabEventComponent>(), "Add");
    REQUIRE(publisher && listener && function);
    const Guid id = function.Value().Schema().id;
    auto bound = world.With<PrefabEventComponent>(
        publisher.Value(), [&](PrefabEventComponent& value) noexcept {
            return value.fired.TryBind(world.Objects(), world.Access(), listener.Value(), id)
                .IsOk();
        });
    REQUIRE(bound && bound.Value());
    {
        TransactionScope scope(history, "Delete Both");
        const ObjectHandle doomed[] = {placed, plain.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, doomed));
    }

    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        auto count = world.With<PrefabEventComponent>(
            publisher.Value(),
            [](PrefabEventComponent& value) noexcept { return value.fired.BindingCount(); });
        CHECK(count && count.Value() == 1);
        REQUIRE(history.Redo());
    }
}

// 한 Transaction에서 놓고 지운다. undo의 첫 적용 전에는 놓은 인스턴스가 없다.
TEST(PlacedPrefabRestore_PlaceAndDeleteTogether) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    Guid key;
    {
        TransactionScope scope(history, "Place And Delete");
        const PrefabPlace place[] = {PlaceAt(GroupPrefabId, 0.0)};
        REQUIRE(PlacePrefabsRecorded(history, world, scene.Level(), place, Span<Guid>(&key, 1)));
        REQUIRE(RemovePlacedPrefabsRecorded(history, world, Span<const Guid>(&key, 1)));
    }

    for (uint32 round = 0; round < 2; ++round) {
        CHECK(scene.PlacedCount() == 1);
        auto undone = history.Undo();
        REQUIRE(undone);
        CHECK(undone.Value().structuralApplied == 2 && undone.Value().structuralFailed == 0);
        CHECK(scene.PlacedCount() == 1);
        auto redone = history.Redo();
        REQUIRE(redone);
        CHECK(redone.Value().structuralApplied == 2 && redone.Value().structuralFailed == 0);
    }
}

// 루트 둘이 서로를 강하게 가리킨다. 그 참조는 끊지 않고 그래프 하나로 함께 돌아온다. 코드가 루트
// 하나를 먼저 없앴으면 남은 것만 돌아온다.
TEST(PlacedPrefabRestore_RootsPointAtEachOther) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.Start() && scene.AuthorPair());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    Guid key;
    const PrefabPlace place[] = {PlaceAt(PairPrefabId, 0.0)};
    REQUIRE(PlacePrefabsRecorded(history, world, scene.Level(), place, Span<Guid>(&key, 1)));
    const Array<ObjectHandle> roots = scene.ActorsOf(key);
    REQUIRE(roots.Size() == 2);
    const auto probeOf = [&](ObjectHandle actor) noexcept {
        ObjectHandle found;
        (void)world.With<Actor>(actor, [&](Actor& value) noexcept {
            for (const ObjectHandle component : value.Components()) {
                if (world.With<ReferenceProbeComponent>(component,
                                                        [](ReferenceProbeComponent&) noexcept {})) {
                    found = component;
                }
            }
        });
        return found;
    };
    const ObjectHandle left = probeOf(roots[0]);
    const ObjectHandle right = probeOf(roots[1]);
    REQUIRE(!left.IsNull() && !right.IsNull());
    {
        TransactionScope scope(history, "Delete Pair");
        // 루트 하나만 골라도 전체다.
        const ObjectHandle doomed[] = {roots[1]};
        REQUIRE(DestroyActorsRecorded(history, world, doomed));
    }

    CHECK(!scene.IsAlive(roots[0]) && !scene.IsAlive(roots[1]));
    REQUIRE(history.Undo());
    CHECK(scene.Pointed(left) == roots[1] && scene.Pointed(right) == roots[0]);

    // 코드가 참조를 비우고 루트 하나를 없앤다.
    REQUIRE(EditScene::Point(world, left, ObjectHandle{}));
    REQUIRE(world.DestroyActor(roots[1]));
    REQUIRE(world.Settle());
    {
        TransactionScope scope(history, "Delete Rest");
        REQUIRE(RemovePlacedPrefabsRecorded(history, world, Span<const Guid>(&key, 1)));
    }

    REQUIRE(history.Undo());
    const Array<ObjectHandle> rest = scene.ActorsOf(key);
    CHECK(rest.Size() == 1 && rest[0] == roots[0]);
    CHECK(!scene.IsAlive(roots[1]));
}

// 등록 hook이 Actor를 없애면 인스턴스는 없는 채로 남고, 다음 undo가 같은 handle로 되살린다.
TEST(PlacedPrefabRestore_RetriesAfterHookFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StubbornType type(env.types);
    EditScene scene(env);
    REQUIRE(scene.Start());
    REQUIRE(type.Register());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    const ObjectHandle placed = scene.expanded.Expanded();
    auto stubborn = world.AddComponent<StubbornComponent>(placed);
    REQUIRE(stubborn);
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle doomed[] = {placed};
        REQUIRE(DestroyActorsRecorded(history, world, doomed));
    }

    g_refuseRegister = true;
    CHECK(!history.Undo());
    CHECK(!scene.IsAlive(placed) && scene.PlacedCount() == 0);
    CHECK(history.UndoCount() == 1);
    g_refuseRegister = false;
    REQUIRE(history.Undo());
    CHECK(scene.IsAlive(placed) && scene.IsAlive(stubborn.Value()));
    CHECK(scene.PlacedCount() == 1 && world.Objects().Stats().heldSlots == 0);
}

// 펼치지 못한 배치는 Actor가 없어도 목록에 있고, 지우면 보관에서 빠졌다가 undo로 돌아온다.
TEST(PlacedPrefabRestore_UnexpandedPlacement) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    PrefabLevelPlacements& placements = *world.GetSubsystem<PrefabSubsystem>()->Placements();
    PrefabPlacement broken(env.allocator);
    broken.instanceGuid = Guid{0x42524f4bull, 1};
    broken.transform.translation = Vec3d(40.0, 0.0, 0.0);
    REQUIRE(broken.prefab.TryAssign(FixedId(UnknownAssetId), StringView()));
    // 손상된 레벨은 같은 Guid를 둘 가질 수 있다. 하나씩 지운다.
    REQUIRE(placements.KeepPlacement(scene.Level(), broken));
    REQUIRE(placements.KeepPlacement(scene.Level(), broken));

    Array<PlacedPrefab> listed(env.allocator);
    REQUIRE(ListPlacedPrefabs(world, scene.Level(), listed));
    REQUIRE(listed.Size() == 3);
    const PlacedPrefab kept = listed[1];
    CHECK(listed[0].expanded && !kept.expanded && !listed[2].expanded);
    CHECK(kept.prefab == FixedId(UnknownAssetId));
    CHECK(kept.transform.translation == Vec3d(40.0, 0.0, 0.0));
    CHECK(scene.ActorsOf(kept.key).IsEmpty());
    uint64 removals[2] = {};
    for (uint64& removal : removals) {
        TransactionScope scope(history, "Delete Unexpanded");
        REQUIRE(RemovePlacedPrefabsRecorded(history, world, Span<const Guid>(&kept.key, 1)));
        removal = history.OpenId();
    }

    CHECK(placements.FailedCount(scene.Level()) == 0 && history.UndoCount() == 2);
    REQUIRE(history.Undo());
    CHECK(placements.FailedCount(scene.Level()) == 1);
    REQUIRE(history.Undo());
    CHECK(placements.FailedCount(scene.Level()) == 2);
    REQUIRE(history.Redo());
    CHECK(placements.FailedCount(scene.Level()) == 1 && scene.PlacedCount() == 2);

    // 객체가 없는 배치의 지우기도 골라서 되돌린다.
    auto reversed = history.Reverse(Span<const uint64>(removals, 1), {}, "Reverse");
    REQUIRE(reversed);
    CHECK(reversed.Value().kept == 0);
    CHECK(placements.FailedCount(scene.Level()) == 2 && scene.PlacedCount() == 3);
}

// 고른 거래만 되돌린다. 인스턴스의 단계는 그 인스턴스하고만 부딪히고 같은 레벨의 다른 편집과는
// 부딪히지 않는다.
TEST(PlacedPrefabRestore_ReversesChosenTransactions) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    const auto place = [&](double x, Guid& key) noexcept {
        TransactionScope scope(history, "Place");
        const PrefabPlace places[] = {PlaceAt(GroupPrefabId, x)};
        return PlacePrefabsRecorded(history, world, scene.Level(), places, Span<Guid>(&key, 1))
                   ? history.OpenId()
                   : 0;
    };
    const auto remove = [&](const Guid& key) noexcept {
        TransactionScope scope(history, "Delete");
        return RemovePlacedPrefabsRecorded(history, world, Span<const Guid>(&key, 1))
                   ? history.OpenId()
                   : 0;
    };

    Guid first;
    Guid second;
    const uint64 placed = place(100.0, first);
    REQUIRE(placed != 0 && place(200.0, second) != 0);
    REQUIRE(scene.PlacedCount() == 3);

    // 뒤에 다른 인스턴스를 놓았어도 앞의 것을 되돌린다.
    const uint64 chosen[] = {placed};
    auto reversed = history.Reverse(chosen, {}, "Reverse");
    REQUIRE(reversed);
    CHECK(reversed.Value().kept == 0);
    CHECK(scene.PlacedCount() == 2);
    CHECK(scene.ActorsOf(first).IsEmpty() && scene.ActorsOf(second).Size() == 1);
    REQUIRE(history.Undo());
    CHECK(scene.PlacedCount() == 3 && scene.ActorsOf(first).Size() == 1);

    // 뒤에 그 인스턴스를 지웠으면 놓기를 되돌리지 않는다.
    const uint64 removal[] = {remove(first)};
    REQUIRE(removal[0] != 0);
    ReversalPlan plan(env.allocator);
    REQUIRE(history.PlanReversal(chosen, {}, plan));
    CHECK(plan.reversible == 0 && !plan.items.IsEmpty());

    // 지우기만 고르면 같은 인스턴스가 돌아온다.
    REQUIRE(history.Reverse(removal, {}, "Reverse"));
    CHECK(scene.PlacedCount() == 3 && scene.ActorsOf(first).Size() == 1);
}

} // namespace placed_prefabs_restore_tests_file

#endif
