#include "PrefabExpandTestScene.h"

#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/NFailAllocator.h>
#include <World/PrefabOrigins.h>
#include <World/SceneComponent.generated.h>
#include <World/WorldCreationPermit.h>
#include <World/WorldSaveSource.h>

// 원형의 일부만 만드는 spawn과 원형에서 정하는 배치 번호 시험이다(Docs/Design/GameNetworking
// 6.59절). 여러 그래프로 나뉜 원형은 PrefabPartialGraphTests.cpp가 본다.
using namespace rocks;
using world_fixture::PrefabLinkActor;

namespace prefab_partial_spawn_tests_file {

using namespace rocks::prefab_expand_test_support;

namespace {

// 노드마다 정한 NodeGuid다.
constexpr Guid ExtraNode{0x50415254ull, 1};
constexpr Guid LastNode{0x50415254ull, 2};
constexpr Guid SomeInstance{0x50415254ull, 3};
constexpr Guid OtherInstance{0x50415254ull, 4};
constexpr Guid SomeLevelInstance{0x50415254ull, 5};
constexpr double RootHeight = 30.0;
constexpr double ExtraHeight = 7.0;
constexpr double Tolerance = 1.0e-6;
// 펼친 원형의 루트 Actor다. 앞의 둘이 본문, 뒤의 둘이 중첩이다.
constexpr usize RootCount = 4;
// 포탑의 선언 component는 root, part, logic이고 그 뒤에 더한 둘이 있다.
constexpr usize TurretComponents = 5;
constexpr uint32 MaxReclaimFrames = 8;

struct NodeNames {
    static Result<Guid> Lookup(ObjectHandle node, void* user) noexcept {
        const auto& self = *static_cast<const NodeNames*>(user);
        return Result<Guid>::Success(node == self.extra  ? ExtraNode
                                     : node == self.last ? LastNode
                                                         : Guid{});
    }

    ObjectHandle extra;
    ObjectHandle last;
};

// 차 한 대다. Outer 본문은 차체(SaveActor)와 연결(PrefabLinkActor)이고, 회전해 옮긴 중첩 하나에
// 포탑(SubobjectActor와 더한 component 둘)과 사수(SaveActor)가 있다. 차체와 사수의 SoftEntityId는
// 포탑을 가리키고, 연결은 차체를 강한 참조로, 포탑의 자리에 있는 것은 가리키지 않는다.
struct VehicleScene {
    explicit VehicleScene(uint64 context) noexcept : scene(context) {
    }

    bool Build() noexcept {
        if (!scene.Ready()) {
            return false;
        }

        World& world = *scene.source;
        const ObjectHandle turretActor = scene.Author<SubobjectActor>();
        auto extra = world.AddComponent<SaveComponent>(turretActor);
        auto last = world.AddComponent<SaveComponent>(turretActor);
        const ObjectHandle gunnerActor = scene.Scored(MiddleScore);
        if (!extra || !last) {
            return false;
        }

        Transform raised;
        raised.translation = Vec3d(0.0, 0.0, RootHeight);
        Transform small;
        small.translation = Vec3d(0.0, 0.0, ExtraHeight);
        turret = scene.NodeOf(turretActor);
        gunner = scene.NodeOf(gunnerActor);
        auto root = world.With<Actor>(turretActor,
                                      [](Actor& value) noexcept { return value.RootComponent(); });
        if (!root ||
            !world.With<SceneComponent>(root.Value(),
                                        [&](SceneComponent& value) noexcept {
                                            return value.SetRelativeTransform(raised);
                                        }) ||
            !world.With<SceneComponent>(extra.Value(),
                                        [&](SceneComponent& value) noexcept -> Result<void> {
                                            if (auto joined = value.AttachTo(root.Value());
                                                !joined) {
                                                return joined;
                                            }

                                            return value.SetRelativeTransform(small);
                                        }) ||
            !world.With<SaveActor>(
                gunnerActor, [&](SaveActor& value) noexcept { value.target.entity = turret; })) {
            return false;
        }

        const ObjectHandle chassisActor = scene.Scored(OuterScore);
        const ObjectHandle linkActor = scene.Author<PrefabLinkActor>();
        chassis = scene.NodeOf(chassisActor);
        link = scene.NodeOf(linkActor);
        if (!world.With<Actor>(chassisActor, [&](Actor& value) noexcept {
                value.SetSavesWithWorld(chassisSaves);
            })) {
            return false;
        }

        const Guid nestedTurret = DerivePrefabEntityId(NestedFirst, turret);
        if (!world.With<SaveActor>(
                chassisActor,
                [&](SaveActor& value) noexcept { value.target.entity = nestedTurret; }) ||
            !world.With<PrefabLinkActor>(linkActor, [&](PrefabLinkActor& value) noexcept {
                auto set = world.Objects().SetReference(world.Access(), linkActor, value.strong,
                                                        chassisActor);
                return set && value.weakList.TryPushBack(WeakObjectRef<Object>(chassisActor))
                           ? Result<void>::Success()
                           : Result<void>::Failure(ErrorCode::OutOfMemory);
            })) {
            return false;
        }

        NodeNames names{extra.Value(), last.Value()};
        const ObjectHandle innerRoots[] = {turretActor, gunnerActor};
        const ObjectHandle bodyRoots[] = {chassisActor, linkActor};
        PrefabNestedTargets nestedTargets(scene.allocator);
        if (!nestedTargets.AddEntity(nestedTurret)) {
            return false;
        }

        auto outerInput = scene.PlainInput(bodyRoots, OuterAsset, {}, &nestedTargets);
        if (outerInput.Get() == nullptr) {
            return false;
        }

        PrefabPlacement nested = scene.Nested(NestedFirst, InnerAsset, NestedOffset);
        nested.transform.rotation = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.5).Value();
        if (!outerInput->nested.TryPushBack(Move(nested))) {
            return false;
        }

        InputBuilder builder(scene, OuterAsset);
        builder.Add(Move(outerInput));
        builder.Add(
            scene.PlainInput(innerRoots, InnerAsset, PrefabNodeGuids{&NodeNames::Lookup, &names}));
        PrefabResolveOutput out(scene.allocator);
        AssetDiagnostic failure;
        if (!Resolve(scene, builder, out, failure) || out.root->Roots().Size() != RootCount) {
            return false;
        }

        archetype = out.root;
        return true;
    }

    // 노드의 원형 번호다.
    uint32 Node(Guid nested, Guid node) noexcept {
        auto found = nested == Guid{} ? archetype->FindNode(node)
                                      : archetype->FindNode(Span<const Guid>(&nested, 1), node);
        CHECK(found);
        return found ? found.Value() : 0;
    }

    // 그 노드가 속한 루트 Actor의 번호다.
    uint32 RootOf(Guid nested, Guid node) noexcept {
        return archetype->NodeRoot(Node(nested, node));
    }

    // 포탑의 component인 그 노드의 배치 번호다.
    uint16 NumberOf(Guid node) noexcept {
        const uint32 index = Node(NestedFirst, node);
        const Span<const uint32> parts = archetype->RootComponents(archetype->NodeRoot(index));
        for (usize at = 0; at < parts.Size(); ++at) {
            if (parts[at] == index) {
                return static_cast<uint16>(at + 1);
            }
        }

        CHECK(false);
        return 0;
    }

    SpawnPrefabParams Params(const Guid& instance = SomeInstance) noexcept {
        SpawnPrefabParams params;
        params.level = scene.target->PersistentLevel();
        params.instanceGuid = instance;
        return params;
    }

    Result<PrefabSpawnResult> Spawn(const SpawnPrefabParams& params,
                                    Span<ObjectHandle> nodes = {}) noexcept {
        return SpawnPrefabArchetype(*scene.prefabs, archetype, params, nodes);
    }

    // 루트 하나만 만든다. 실패하면 null이다.
    ObjectHandle SpawnRoot(uint32 root, PrefabPartialSpawn partial, SpawnPrefabParams params,
                           Span<ObjectHandle> nodes = {}) noexcept {
        partial.roots = Span<const uint32>(&root, 1);
        params.partial = &partial;
        auto spawned = Spawn(params, nodes);
        CHECK(spawned && spawned.Value().actors.Size() == 1);
        return spawned ? spawned.Value().actors[0] : ObjectHandle{};
    }

    ObjectHandle RootComponentOf(ObjectHandle actor) noexcept {
        auto root = scene.target->With<Actor>(
            actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    Transform RelativeOf(ObjectHandle component) noexcept {
        auto relative = scene.target->With<SceneComponent>(
            component, [](SceneComponent& value) noexcept { return value.RelativeTransform(); });
        CHECK(relative);
        return relative ? relative.Value() : Transform::Identity();
    }

    void DestroyAll(Span<const ObjectHandle> actors) noexcept {
        for (const ObjectHandle actor : actors) {
            CHECK(scene.target->DestroyActor(actor));
        }

        CHECK(scene.target->Settle());
    }

    ExpandScene scene;
    // Build 앞에 정한다. 차체를 World와 함께 저장한다.
    bool chassisSaves = false;
    Guid chassis;
    Guid link;
    Guid turret;
    Guid gunner;
    SharedPtr<const PrefabArchetype> archetype;
};

bool Near(const Transform& left, const Transform& right) noexcept {
    const auto small = [](double value) noexcept {
        return value < Tolerance && value > -Tolerance;
    };
    const Vec3d move = left.translation - right.translation;
    const Vec3d scale = left.scale - right.scale;
    const double dot = left.rotation.x * right.rotation.x + left.rotation.y * right.rotation.y +
                       left.rotation.z * right.rotation.z + left.rotation.w * right.rotation.w;
    return small(move.x) && small(move.y) && small(move.z) && small(scale.x) && small(scale.y) &&
           small(scale.z) && small(1.0 - (dot < 0 ? -dot : dot));
}

// 객체 하나의 저장되는 값 전부다. 참조는 노드 번호로 적는다.
struct NodeValues {
    static Result<uint32> Number(ObjectHandle target, bool, void* user) noexcept {
        const auto& nodes = *static_cast<const Span<ObjectHandle>*>(user);
        for (usize index = 0; index < nodes.Size(); ++index) {
            if (nodes[index] == target) {
                return Result<uint32>::Success(static_cast<uint32>(index + 1));
            }
        }

        return Result<uint32>::Failure(ErrorCode::NotFound);
    }

    static Array<uint8> Of(VehicleScene& vehicle, Span<ObjectHandle> nodes, uint32 node) noexcept {
        World& world = *vehicle.scene.target;
        ObjectRecordReferences references{&NodeValues::Number, &nodes};
        ObjectAccessScope scope(world.Access());
        auto record = EncodeObjectRecord(vehicle.scene.allocator, world.Objects(), world.Access(),
                                         nodes[node], references);
        CHECK(record);
        return record ? Move(record.Value()) : Array<uint8>(vehicle.scene.allocator);
    }
};

bool SameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// prefab을 만들었다는 알림만 세는 저장 접점이다.
class CountingSaveSource final : public WorldSaveSource {
public:
    Result<void> OnMainLevelPreparing(World&, AssetId) noexcept override {
        return Result<void>::Success();
    }

    bool HasSavedValues() const noexcept override {
        return false;
    }

    bool IsRespawning() const noexcept override {
        return false;
    }

    Result<void> ApplySavedValues(ConstructionContext&,
                                  Span<const StagedSavedActor>) noexcept override {
        return Result<void>::Success();
    }

    SavedActorArrival OnActorArriving(World&, ObjectHandle, const Guid&) noexcept override {
        return {};
    }

    void OnLevelReady(World&, ObjectHandle) noexcept override {
    }

    void OnPrefabSpawned(World&, const SpawnedPrefabInstance&) noexcept override {
        ++spawned;
    }

    void OnActorDestroyed(World&, ObjectHandle, const Guid&, bool) noexcept override {
    }

    Result<void> ApplySavedChildValues(ConstructionContext&,
                                       const SavedChildActor&) noexcept override {
        return Result<void>::Success();
    }

    void OnChildActorArriving(World&, const SavedChildActor&) noexcept override {
    }

    void OnChildActorEnded(const Guid&, bool) noexcept override {
    }

    uint32 spawned = 0;
};

// 루트마다 하나씩, 모두 만드는 부분 spawn이다.
struct EveryRoot {
    EveryRoot() noexcept {
        for (uint32 index = 0; index < RootCount; ++index) {
            roots[index] = index;
        }
    }

    uint32 roots[RootCount];
};

} // namespace

// 원형의 표다. component는 노드 순서이고 다른 루트의 것이 섞이지 않는다.
TEST(PrefabPartial_ArchetypeTables) {
    VehicleScene vehicle(1200);
    REQUIRE(vehicle.Build());
    const PrefabArchetype& archetype = *vehicle.archetype;
    usize components = 0;
    for (uint32 root = 0; root < RootCount; ++root) {
        CHECK(archetype.NodeRoot(archetype.Roots()[root]) == root);
        uint32 before = 0;
        for (const uint32 node : archetype.RootComponents(root)) {
            CHECK(archetype.NodeRoot(node) == root && node > before);
            before = node;
            ++components;
        }
    }

    const uint32 turret = vehicle.RootOf(NestedFirst, vehicle.turret);
    const Span<const uint32> parts = archetype.RootComponents(turret);
    REQUIRE(parts.Size() == TurretComponents);
    CHECK(parts[vehicle.NumberOf(ExtraNode) - 1] == vehicle.Node(NestedFirst, ExtraNode));
    CHECK(parts[vehicle.NumberOf(LastNode) - 1] == vehicle.Node(NestedFirst, LastNode));
    // 나머지 노드는 Actor뿐이다.
    CHECK(components + RootCount == archetype.NodeCount());

    // 같은 구조면 해시가 같고, 값은 해시에 들지 않는다. component 하나가 더 있으면 다르다.
    ExpandScene& scene = vehicle.scene;
    const auto layoutOf = [&](int32 score, usize actors) noexcept {
        const ObjectHandle roots[] = {scene.Scored(score), scene.Scored(score)};
        InputBuilder builder(scene, AssetA);
        builder.Add(scene.PlainInput(Span<const ObjectHandle>(roots, actors), AssetA));
        PrefabResolveOutput out(scene.allocator);
        AssetDiagnostic failure;
        CHECK(Resolve(scene, builder, out, failure));
        return out.root.Get() != nullptr ? out.root->NetLayout() : 0;
    };
    CHECK(layoutOf(1, 1) == layoutOf(2, 1));
    CHECK(layoutOf(1, 1) != layoutOf(1, 2));
    CHECK(layoutOf(1, 1) != 0 && layoutOf(1, 1) != archetype.NetLayout());
}

// 루트 하나씩 나눠 만든 것의 값이 한 번에 만든 것과 같다. 어느 차례로 만들어도 같다. 보통의
// spawn과는 배치를 곱한 루트 component만 다르다.
TEST(PrefabPartial_OneByOneEqualsWhole) {
    VehicleScene vehicle(1201);
    REQUIRE(vehicle.Build());
    const PrefabArchetype& archetype = *vehicle.archetype;
    World& world = *vehicle.scene.target;
    const uint32 count = archetype.NodeCount();
    const uint32 linkRoot = vehicle.RootOf(Guid{}, vehicle.link);
    Array<ObjectHandle> whole(vehicle.scene.allocator);
    Array<ObjectHandle> apart(vehicle.scene.allocator);
    REQUIRE(whole.TryResize(count) && apart.TryResize(count));
    world.SetKeepsPrefabOrigins(true);
    SpawnPrefabParams params = vehicle.Params();
    PrefabPartialSpawn everything;
    params.partial = &everything;
    auto made = vehicle.Spawn(params, whole.View());
    REQUIRE(made && made.Value().actors.Size() == RootCount);
    Array<Array<uint8>> values(vehicle.scene.allocator);
    Array<Guid> entities(vehicle.scene.allocator);
    Array<uint16> numbers(vehicle.scene.allocator);
    for (uint32 node = 0; node < count; ++node) {
        REQUIRE(values.TryPushBack(NodeValues::Of(vehicle, whole.View(), node)));
        REQUIRE(entities.TryPushBack(world.GetEntityId(whole[node])));
        REQUIRE(numbers.TryPushBack(world.GetPlacedIndex(whole[node])));
    }

    vehicle.DestroyAll(made.Value().actors.View());
    params.partial = nullptr;
    auto plain = vehicle.Spawn(params, apart.View());
    REQUIRE(plain);
    for (uint32 node = 0; node < count; ++node) {
        CHECK(world.GetEntityId(apart[node]) == entities[node]);
        CHECK(world.GetPlacedIndex(apart[node]) == numbers[node]);
        const ObjectHandle actor = apart[archetype.Roots()[archetype.NodeRoot(node)]];
        if (vehicle.RootComponentOf(actor) != apart[node]) {
            CHECK(SameBytes(NodeValues::Of(vehicle, apart.View(), node), values[node]));
        }
    }

    vehicle.DestroyAll(plain.Value().actors.View());
    for (const bool backwards : {false, true}) {
        ObjectHandle actors[RootCount];
        for (uint32 step = 0; step < RootCount; ++step) {
            const uint32 root = backwards ? static_cast<uint32>(RootCount) - 1 - step : step;
            Array<ObjectHandle> nodes(vehicle.scene.allocator);
            REQUIRE(nodes.TryResize(count));
            actors[root] = vehicle.SpawnRoot(root, {}, params, nodes.View());
            REQUIRE(!actors[root].IsNull());
            for (uint32 node = 0; node < count; ++node) {
                // 고르지 않은 루트의 것은 만들지 않는다.
                CHECK(nodes[node].IsNull() == (archetype.NodeRoot(node) != root));
                if (!nodes[node].IsNull()) {
                    apart[node] = nodes[node];
                }
            }
        }

        CHECK(vehicle.scene.SpawnedCount() == RootCount);
        for (uint32 node = 0; node < count; ++node) {
            CHECK(world.GetEntityId(apart[node]) == entities[node]);
            CHECK(world.GetPlacedIndex(apart[node]) == numbers[node]);
            if (archetype.NodeRoot(node) != linkRoot) {
                CHECK(SameBytes(NodeValues::Of(vehicle, apart.View(), node), values[node]));
            }
        }

        // 시작할 때 자기를 기다리던 자리를 채운다.
        for (const ObjectHandle actor : actors) {
            REQUIRE(world.FinishSpawning(actor));
        }

        // 고르지 않은 Actor를 가리키던 강한 참조는 비었다. 약한 참조와 SoftEntityId는 뒤에 온 것도
        // 찾는다(PrefabPartialLinkTests.cpp).
        const ObjectHandle chassis = actors[vehicle.RootOf(Guid{}, vehicle.chassis)];
        auto cut = world.With<PrefabLinkActor>(actors[linkRoot], [&](PrefabLinkActor& value) {
            return value.strong.Handle().IsNull() && value.weakList.Size() == 1 &&
                   value.weakList[0].Handle() == chassis;
        });
        CHECK(cut && cut.Value());
        const ObjectHandle turret = actors[vehicle.RootOf(NestedFirst, vehicle.turret)];
        for (const uint32 from : {vehicle.RootOf(Guid{}, vehicle.chassis),
                                  vehicle.RootOf(NestedFirst, vehicle.gunner)}) {
            CHECK(world.FindActorByEntityId(vehicle.scene.TargetOf(actors[from])) == turret);
        }

        vehicle.DestroyAll(actors);
    }

    // 전부 고른 것은 고르지 않은 것과 같다.
    EveryRoot every;
    PrefabPartialSpawn partial;
    partial.roots = Span<const uint32>(every.roots, RootCount);
    params.partial = &partial;
    auto again = vehicle.Spawn(params, apart.View());
    REQUIRE(again && again.Value().actors.Size() == RootCount);
    for (uint32 node = 0; node < count; ++node) {
        CHECK(SameBytes(NodeValues::Of(vehicle, apart.View(), node), values[node]));
    }

    vehicle.DestroyAll(again.Value().actors.View());
}

// 이웃한 둘만 고르면 둘 사이의 참조는 이어진다.
TEST(PrefabPartial_ChosenRootsKeepTheirReferences) {
    VehicleScene vehicle(1202);
    REQUIRE(vehicle.Build());
    const uint32 chassis = vehicle.RootOf(Guid{}, vehicle.chassis);
    const uint32 link = vehicle.RootOf(Guid{}, vehicle.link);
    const uint32 roots[] = {chassis < link ? chassis : link, chassis < link ? link : chassis};
    PrefabPartialSpawn partial;
    partial.roots = roots;
    SpawnPrefabParams params = vehicle.Params();
    params.partial = &partial;
    auto spawned = vehicle.Spawn(params);
    REQUIRE(spawned && spawned.Value().actors.Size() == 2);
    const ObjectHandle target = spawned.Value().actors[chassis < link ? 0 : 1];
    const ObjectHandle holder = spawned.Value().actors[chassis < link ? 1 : 0];
    auto kept = vehicle.scene.target->With<PrefabLinkActor>(holder, [&](PrefabLinkActor& value) {
        return value.strong.Handle() == target && value.weakList[0].Handle() == target;
    });
    CHECK(kept && kept.Value());
    // 없는 포탑은 만들면 갖게 될 ID로 가리킨다.
    CHECK(vehicle.scene.TargetOf(target) ==
          DerivePrefabEntityId(SomeInstance, DerivePrefabEntityId(NestedFirst, vehicle.turret)));
}

// 미룬 것은 원형의 상대 배치를 그대로 갖는다. 중첩의 배치를 곱하지 않는다. FinishSpawning이 hook을
// 돌린다.
TEST(PrefabPartial_KeepsTheTemplatePlacement) {
    VehicleScene vehicle(1203);
    REQUIRE(vehicle.Build());
    World& world = *vehicle.scene.target;
    REQUIRE(world.BeginPlay());
    const uint32 turret = vehicle.RootOf(NestedFirst, vehicle.turret);
    PrefabPartialSpawn partial;
    Array<ObjectHandle> nodes(vehicle.scene.allocator);
    REQUIRE(nodes.TryResize(vehicle.archetype->NodeCount()));
    const ObjectHandle actor = vehicle.SpawnRoot(turret, partial, vehicle.Params(), nodes.View());
    REQUIRE(!actor.IsNull());
    CHECK(world.GetActorState(actor).Value() == ActorState::Constructed);
    Transform raised;
    raised.translation = Vec3d(0.0, 0.0, RootHeight);
    CHECK(Near(vehicle.RelativeOf(vehicle.RootComponentOf(actor)), raised));
    const ObjectHandle extra = nodes[vehicle.Node(NestedFirst, ExtraNode)];
    CHECK(vehicle.RelativeOf(extra).translation.z == ExtraHeight);
    auto attached = world.With<SceneComponent>(
        extra, [](SceneComponent& value) noexcept { return value.Parent(); });
    CHECK(attached && attached.Value() == vehicle.RootComponentOf(actor));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(world.GetActorState(actor).Value() == ActorState::Constructed);
    REQUIRE(world.FinishSpawning(actor));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(world.GetActorState(actor).Value() == ActorState::Playing);
    CHECK(Near(vehicle.RelativeOf(vehicle.RootComponentOf(actor)), raised));

    // 끝내지 않고 없애면 장부에도 남지 않는다.
    const ObjectHandle dropped = vehicle.SpawnRoot(turret, partial, vehicle.Params(OtherInstance));
    REQUIRE(!dropped.IsNull());
    CHECK(vehicle.scene.prefabs->LiveActors(OuterAsset) == 2);
    vehicle.DestroyAll(Span<const ObjectHandle>(&dropped, 1));
    CHECK(vehicle.scene.prefabs->LiveActors(OuterAsset) == 1);
    vehicle.DestroyAll(Span<const ObjectHandle>(&actor, 1));
    CHECK(vehicle.scene.prefabs->UsageCount() == 0);
}

// 다른 루트에 붙어 저장된 Actor는 혼자 만들면 붙지 않고 상대 배치만 갖는다. 함께 만들면 붙는다.
TEST(PrefabPartial_RootsAttachedToAnotherRoot) {
    ExpandScene scene(1212);
    REQUIRE(scene.Ready());
    World& source = *scene.source;
    World& world = *scene.target;
    const ObjectHandle base = scene.Author<SubobjectActor>();
    const ObjectHandle rider = scene.Author<SubobjectActor>();
    const auto rootOf = [](World& where, ObjectHandle actor) noexcept {
        auto root =
            where.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    };
    Transform raised;
    raised.translation = Vec3d(0.0, 0.0, RootHeight);
    REQUIRE(source.With<SceneComponent>(
        rootOf(source, rider), [&](SceneComponent& value) noexcept -> Result<void> {
            if (auto joined = value.AttachTo(rootOf(source, base)); !joined) {
                return joined;
            }

            return value.SetRelativeTransform(raised);
        }));
    const Guid riderNode = scene.NodeOf(rider);
    const ObjectHandle authored[] = {base, rider};
    InputBuilder builder(scene, AssetA);
    builder.Add(scene.PlainInput(authored, AssetA));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const uint32 riderRoot = out.root->NodeRoot(out.root->FindNode(riderNode).Value());
    const uint32 baseRoot = 1 - riderRoot;
    const auto parentOf = [&](ObjectHandle actor) noexcept {
        auto parent = world.With<SceneComponent>(
            rootOf(world, actor), [](SceneComponent& value) noexcept { return value.Parent(); });
        CHECK(parent);
        return parent ? parent.Value() : ObjectHandle{};
    };
    REQUIRE(world.BeginPlay());
    for (const bool together : {false, true}) {
        PrefabPartialSpawn partial;
        SpawnPrefabParams params;
        params.level = world.PersistentLevel();
        params.instanceGuid = SomeInstance;
        params.partial = &partial;
        ObjectHandle actors[2];
        for (const uint32 root : {riderRoot, baseRoot}) {
            partial.roots = together ? Span<const uint32>() : Span<const uint32>(&root, 1);
            auto spawned = SpawnPrefabArchetype(*scene.prefabs, out.root, params);
            REQUIRE(spawned);
            if (together) {
                actors[0] = spawned.Value().actors[0];
                actors[1] = spawned.Value().actors[1];
                break;
            }

            actors[root] = spawned.Value().actors[0];
        }

        const ObjectHandle expected = together ? rootOf(world, actors[baseRoot]) : ObjectHandle{};
        CHECK(parentOf(actors[riderRoot]) == expected);
        auto relative = world.With<SceneComponent>(
            rootOf(world, actors[riderRoot]),
            [](SceneComponent& value) noexcept { return value.RelativeTransform(); });
        CHECK(relative && Near(relative.Value(), raised));
        // 붙은 쪽을 먼저 끝내도 된다.
        REQUIRE(world.FinishSpawning(actors[riderRoot]));
        REQUIRE(world.FinishSpawning(actors[baseRoot]));
        REQUIRE(world.Tick(1.0 / 60.0));
        CHECK(world.GetActorState(actors[riderRoot]).Value() == ActorState::Playing);
        CHECK(world.GetActorState(actors[baseRoot]).Value() == ActorState::Playing);
        CHECK(parentOf(actors[riderRoot]) == expected);
        // 붙은 부모는 배치가 정한다. 참조로 잇지 않는다.
        CHECK(world.EntityLinkCount() == 0);
        for (const ObjectHandle actor : actors) {
            REQUIRE(world.DestroyActor(actor));
        }

        REQUIRE(world.Settle());
    }
}

// 인스턴스에서 지운 루트를 가리키는 SoftEntityId는 비운다. override로 지운 인스턴스와 같다.
TEST(PrefabPartial_ClearsRemovedRoots) {
    VehicleScene vehicle(1204);
    REQUIRE(vehicle.Build());
    ExpandScene& scene = vehicle.scene;
    World& world = *scene.target;
    world.SetKeepsPrefabOrigins(true);
    const uint32 turret = vehicle.RootOf(NestedFirst, vehicle.turret);
    const Guid path[] = {NestedFirst};
    SetBuilder set(scene.allocator);
    REQUIRE(set.set.removed.TryPushBack(set.ArchetypeAt(path, vehicle.turret)));
    set.Sort();
    SpawnPrefabParams params = vehicle.Params();
    params.overrides = &set.set;
    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(vehicle.archetype->NodeCount()));
    auto whole = vehicle.Spawn(params, nodes.View());
    REQUIRE(whole && whole.Value().actors.Size() == RootCount - 1);
    const PrefabActorOrigin* origin = world.FindPrefabOrigin(whole.Value().actors[0]);
    REQUIRE(origin != nullptr);
    Array<uint32> removed(scene.allocator);
    REQUIRE(removed.TryAppend(origin->instance->removedRoots.View()));
    REQUIRE(removed.Size() == 1);
    CHECK(removed[0] == turret && origin->instance->rootCount == RootCount);
    const uint32 holders[] = {vehicle.RootOf(Guid{}, vehicle.chassis),
                              vehicle.RootOf(NestedFirst, vehicle.gunner)};
    for (const uint32 holder : holders) {
        CHECK(scene.TargetOf(nodes[vehicle.archetype->Roots()[holder]]) == Guid{});
    }

    vehicle.DestroyAll(whole.Value().actors.View());
    for (const uint32 holder : holders) {
        PrefabPartialSpawn partial;
        partial.removedRoots = removed.View();
        const ObjectHandle actor = vehicle.SpawnRoot(holder, partial, vehicle.Params());
        REQUIRE(!actor.IsNull());
        CHECK(scene.TargetOf(actor) == Guid{});
        const PrefabActorOrigin* apart = world.FindPrefabOrigin(actor);
        REQUIRE(apart != nullptr);
        REQUIRE(apart->instance->removedRoots.Size() == 1);
        CHECK(apart->instance->removedRoots[0] == turret);
        vehicle.DestroyAll(Span<const ObjectHandle>(&actor, 1));
        // 지우지 않은 인스턴스에서는 고르지 않은 것이 지운 것이 아니다.
        const ObjectHandle kept = vehicle.SpawnRoot(holder, {}, vehicle.Params());
        REQUIRE(!kept.IsNull());
        CHECK(scene.TargetOf(kept) != Guid{});
        CHECK(world.FindPrefabOrigin(kept)->instance->removedRoots.IsEmpty());
        vehicle.DestroyAll(Span<const ObjectHandle>(&kept, 1));
    }
}

// 부분은 저장 접점에 알리지 않는다. 저장은 prefab 전체로만 되살린다.
TEST(PrefabPartial_IsNotSavedAsAWholePrefab) {
    VehicleScene vehicle(1213);
    vehicle.chassisSaves = true;
    REQUIRE(vehicle.Build());
    CountingSaveSource saves;
    World& world = *vehicle.scene.target;
    REQUIRE(world.SetSaveSource(&saves));
    const uint32 chassis = vehicle.RootOf(Guid{}, vehicle.chassis);
    REQUIRE(!vehicle.SpawnRoot(chassis, {}, vehicle.Params()).IsNull());
    CHECK(saves.spawned == 0);
    auto whole = vehicle.Spawn(vehicle.Params(OtherInstance));
    CHECK(whole);
    CHECK(saves.spawned == 1);
    REQUIRE(world.SetSaveSource(nullptr));
}

// 출처를 적지 않는 World에서는 받은 것만 번호를 원형에서 얻는다. 나머지는 장부로 가린다.
TEST(PrefabPartial_NumbersOnlyWhereTheyAreUsed) {
    VehicleScene vehicle(1214);
    REQUIRE(vehicle.Build());
    World& world = *vehicle.scene.target;
    auto whole = vehicle.Spawn(vehicle.Params());
    REQUIRE(whole);
    for (const ObjectHandle actor : whole.Value().actors) {
        CHECK(!world.UsesPlacedIndices(actor) && world.FindPrefabOrigin(actor) == nullptr);
        CHECK(world.GetActorLedgerEntry(actor) != 0);
    }

    const ObjectHandle part = vehicle.SpawnRoot(0, {}, vehicle.Params(OtherInstance));
    REQUIRE(!part.IsNull());
    CHECK(world.UsesPlacedIndices(part) && world.FindPrefabOrigin(part) == nullptr);
}

// 뺀 component는 만들지 않고 번호는 비워 둔다. 뒤의 번호는 그대로다.
TEST(PrefabPartial_OmitsComponents) {
    VehicleScene vehicle(1205);
    REQUIRE(vehicle.Build());
    World& world = *vehicle.scene.target;
    world.SetKeepsPrefabOrigins(true);
    const uint32 turret = vehicle.RootOf(NestedFirst, vehicle.turret);
    const uint16 extraNumber = vehicle.NumberOf(ExtraNode);
    const uint16 lastNumber = vehicle.NumberOf(LastNode);
    PrefabPartialSpawn partial;
    partial.omitted = Span<const uint16>(&extraNumber, 1);
    Array<ObjectHandle> nodes(vehicle.scene.allocator);
    REQUIRE(nodes.TryResize(vehicle.archetype->NodeCount()));
    const ObjectHandle actor = vehicle.SpawnRoot(turret, partial, vehicle.Params(), nodes.View());
    REQUIRE(!actor.IsNull());
    CHECK(nodes[vehicle.Node(NestedFirst, ExtraNode)].IsNull());
    const ObjectHandle last = nodes[vehicle.Node(NestedFirst, LastNode)];
    REQUIRE(!last.IsNull());
    CHECK(world.GetPlacedIndex(last) == lastNumber);
    CHECK(world.FindPlacedComponent(actor, extraNumber).IsNull());
    auto size =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.Components().Size(); });
    CHECK(size && size.Value() == TurretComponents - 1);
    const PrefabActorOrigin* origin = world.FindPrefabOrigin(actor);
    REQUIRE(origin != nullptr);
    CHECK(origin->root == turret && origin->componentCount == TurretComponents);
    REQUIRE(origin->removed.Size() == 1);
    CHECK(origin->removed[0] == extraNumber);

    // 루트가 하나뿐인 원형은 roots를 주지 않아도 뺄 수 있다.
    ExpandScene& scene = vehicle.scene;
    const ObjectHandle single = scene.Author<SubobjectActor>();
    auto only = scene.source->AddComponent<SaveComponent>(single);
    REQUIRE(only);
    NodeNames names{only.Value(), {}};
    InputBuilder builder(scene, AssetA);
    builder.Add(scene.PlainInput(Span<const ObjectHandle>(&single, 1), AssetA,
                                 PrefabNodeGuids{&NodeNames::Lookup, &names}));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const uint32 onlyNode = out.root->FindNode(ExtraNode).Value();
    uint16 onlyNumber = 1;
    for (const uint32 node : out.root->RootComponents(0)) {
        if (node == onlyNode) {
            break;
        }

        ++onlyNumber;
    }

    partial.omitted = Span<const uint16>(&onlyNumber, 1);
    SpawnPrefabParams params = vehicle.Params(OtherInstance);
    params.partial = &partial;
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, out.root, params);
    REQUIRE(spawned);
    const PrefabActorOrigin* alone = world.FindPrefabOrigin(spawned.Value().actors[0]);
    REQUIRE(alone != nullptr);
    CHECK(alone->root == 0 && alone->removed.Size() == 1);
}

// 루트 component와, 자식이 붙은 component도 뺄 수 있다. override가 지운 인스턴스와 같아진다.
TEST(PrefabPartial_OmitsTheRootComponentLikeAnOverride) {
    ExpandScene scene(1215);
    REQUIRE(scene.Ready());
    World& source = *scene.source;
    World& world = *scene.target;
    // SaveActor는 선언 component가 없으므로 더한 것이 루트 component가 된다.
    const ObjectHandle author = scene.Scored(BaseScore);
    auto root = source.AddComponent<SceneComponent>(author);
    auto child = source.AddComponent<SceneComponent>(author);
    REQUIRE(root && child);
    REQUIRE(source.With<Actor>(
        author, [&](Actor& value) noexcept { return value.SetRootComponent(root.Value()); }));
    REQUIRE(source.With<SceneComponent>(child.Value(), [&](SceneComponent& value) noexcept {
        return value.AttachTo(root.Value());
    }));
    NodeNames names{root.Value(), child.Value()};
    InputBuilder builder(scene, AssetA);
    builder.Add(scene.PlainInput(Span<const ObjectHandle>(&author, 1), AssetA,
                                 PrefabNodeGuids{&NodeNames::Lookup, &names}));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const PrefabArchetype& archetype = *out.root;
    const uint32 rootNode = archetype.FindNode(ExtraNode).Value();
    const uint32 childNode = archetype.FindNode(LastNode).Value();
    uint16 number = 0;
    for (const uint32 node : archetype.RootComponents(0)) {
        ++number;
        if (node == rootNode) {
            break;
        }
    }

    SetBuilder set(scene.allocator);
    REQUIRE(set.set.removed.TryPushBack(set.Archetype(ExtraNode)));
    set.Sort();
    Array<Array<uint8>> records(scene.allocator);
    for (const bool overridden : {true, false}) {
        PrefabPartialSpawn partial;
        partial.omitted = Span<const uint16>(&number, 1);
        SpawnPrefabParams params;
        params.level = world.PersistentLevel();
        params.instanceGuid = SomeInstance;
        params.overrides = overridden ? &set.set : nullptr;
        params.partial = overridden ? nullptr : &partial;
        Array<ObjectHandle> nodes(scene.allocator);
        REQUIRE(nodes.TryResize(archetype.NodeCount()));
        auto spawned = SpawnPrefabArchetype(*scene.prefabs, out.root, params, nodes.View());
        REQUIRE(spawned);
        const ObjectHandle actor = spawned.Value().actors[0];
        CHECK(nodes[rootNode].IsNull() && !nodes[childNode].IsNull());
        auto empty = world.With<Actor>(
            actor, [](Actor& value) noexcept { return value.RootComponent().IsNull(); });
        CHECK(empty && empty.Value());
        auto loose = world.With<SceneComponent>(
            nodes[childNode], [](SceneComponent& value) noexcept { return value.Parent(); });
        CHECK(loose && loose.Value().IsNull());
        Span<ObjectHandle> view = nodes.View();
        ObjectRecordReferences references{&NodeValues::Number, &view};
        {
            ObjectAccessScope scope(world.Access());
            for (const uint32 node : {archetype.Roots()[0], childNode}) {
                auto record = EncodeObjectRecord(scene.allocator, world.Objects(), world.Access(),
                                                 nodes[node], references);
                REQUIRE(record && records.TryPushBack(Move(record.Value())));
            }
        }

        REQUIRE(world.DestroyActor(actor) && world.Settle());
    }

    REQUIRE(records.Size() == 4);
    CHECK(SameBytes(records[0], records[2]) && SameBytes(records[1], records[3]));
}

// 자기 ID를 새로 받은 것은 같은 인스턴스를 몇 번 만들어도 겹치지 않는다. 가리키는 값은 인스턴스에서
// 유도한다.
TEST(PrefabPartial_OwnEntityIds) {
    VehicleScene vehicle(1206);
    REQUIRE(vehicle.Build());
    World& world = *vehicle.scene.target;
    const uint32 gunner = vehicle.RootOf(NestedFirst, vehicle.gunner);
    const Guid derived =
        DerivePrefabEntityId(SomeInstance, DerivePrefabEntityId(NestedFirst, vehicle.gunner));
    const Guid target =
        DerivePrefabEntityId(SomeInstance, DerivePrefabEntityId(NestedFirst, vehicle.turret));
    PrefabPartialSpawn partial;
    partial.ownEntityId = true;
    const ObjectHandle first = vehicle.SpawnRoot(gunner, partial, vehicle.Params());
    const ObjectHandle second = vehicle.SpawnRoot(gunner, partial, vehicle.Params());
    REQUIRE(!first.IsNull() && !second.IsNull());
    CHECK(world.GetEntityId(first) != Guid{} && world.GetEntityId(first) != derived);
    CHECK(world.GetEntityId(first) != world.GetEntityId(second));
    CHECK(world.FindActorByEntityId(derived).IsNull());
    CHECK(vehicle.scene.TargetOf(first) == target && vehicle.scene.TargetOf(second) == target);
    auto stored =
        world.With<Actor>(first, [](Actor& value) noexcept { return value.GetEntityGuid(); });
    CHECK(stored && stored.Value() == world.GetEntityId(first));

    // 유도한 ID는 아직 비어 있다. 두 번째는 겹친다.
    partial.ownEntityId = false;
    REQUIRE(!vehicle.SpawnRoot(gunner, partial, vehicle.Params()).IsNull());
    partial.roots = Span<const uint32>(&gunner, 1);
    SpawnPrefabParams params = vehicle.Params();
    params.partial = &partial;
    CHECK(vehicle.Spawn(params).Error() == ErrorCode::AlreadyExists);
    CHECK(vehicle.scene.SpawnedCount() == 3);

    // 함께 만든 것을 가리키는 값은 그것의 새 ID를 따른다.
    const uint32 turret = vehicle.RootOf(NestedFirst, vehicle.turret);
    const uint32 both[] = {turret < gunner ? turret : gunner, turret < gunner ? gunner : turret};
    partial.ownEntityId = true;
    partial.roots = both;
    auto pair = vehicle.Spawn(params);
    REQUIRE(pair && pair.Value().actors.Size() == 2);
    const ObjectHandle turretActor = pair.Value().actors[turret < gunner ? 0 : 1];
    const ObjectHandle gunnerActor = pair.Value().actors[turret < gunner ? 1 : 0];
    CHECK(world.GetEntityId(turretActor) != target);
    CHECK(vehicle.scene.TargetOf(gunnerActor) == world.GetEntityId(turretActor));
}

// 레벨 인스턴스인 Level과 levelInstanceGuid는 같은 ID를 낸다. 출처에도 적는다.
TEST(PrefabPartial_LevelInstanceEntities) {
    VehicleScene vehicle(1207);
    REQUIRE(vehicle.Build());
    ExpandScene& scene = vehicle.scene;
    World& world = *scene.target;
    world.SetKeepsPrefabOrigins(true);
    auto host = world.CreateLevel("PartialHost");
    REQUIRE(host);
    auto bytes = SaveObjectGraph(scene.allocator, world.Objects(), world.Access(), host.Value());
    REQUIRE(bytes);
    ObjectHandle level;
    {
        auto permit = world.BeginExternalCreation();
        REQUIRE(permit);
        ObjectGraphLoadOptions load;
        load.worldOnlyCreationKey = permit.Value().CreationKey();
        auto loaded = LoadObjectGraph(scene.allocator, world.Objects(), scene.types, world.Access(),
                                      bytes.Value().View(), load);
        REQUIRE(loaded);
        LevelAdoptOptions options;
        options.levelInstanceGuid = SomeLevelInstance;
        auto adopted = world.AdoptLevel(Move(loaded.Value()), Move(options));
        REQUIRE(adopted);
        level = adopted.Value().level;
    }

    const uint32 gunner = vehicle.RootOf(NestedFirst, vehicle.gunner);
    const auto wrapped = [&](const Guid& node) noexcept {
        return DeriveGuid(
            World::LevelInstanceEntityDomain, SomeLevelInstance,
            DerivePrefabEntityId(SomeInstance, DerivePrefabEntityId(NestedFirst, node)));
    };
    for (const bool insideLevel : {true, false}) {
        SpawnPrefabParams params = vehicle.Params();
        if (insideLevel) {
            params.level = level;
        } else {
            params.levelInstanceGuid = SomeLevelInstance;
        }

        const ObjectHandle actor = vehicle.SpawnRoot(gunner, {}, params);
        REQUIRE(!actor.IsNull());
        CHECK(world.GetEntityId(actor) == wrapped(vehicle.gunner));

        const Guid target = scene.TargetOf(actor);
        // 레벨 인스턴스인 Level 안에서는 저장 값이 Level 지역 값이고 World가 풀 때 감싼다.
        CHECK(target ==
              (insideLevel ? DerivePrefabEntityId(SomeInstance,
                                                  DerivePrefabEntityId(NestedFirst, vehicle.turret))
                           : wrapped(vehicle.turret)));
        const PrefabActorOrigin* origin = world.FindPrefabOrigin(actor);
        REQUIRE(origin != nullptr);
        CHECK(origin->instance->instance == SomeInstance);
        CHECK(origin->instance->levelInstance == SomeLevelInstance);
        vehicle.DestroyAll(Span<const ObjectHandle>(&actor, 1));
    }

    // 저장된 값이 Level 안의 ID라 새 ID를 적을 수 없다.
    PrefabPartialSpawn own;
    own.roots = Span<const uint32>(&gunner, 1);
    own.ownEntityId = true;
    SpawnPrefabParams params = vehicle.Params();
    params.level = level;
    params.partial = &own;
    CHECK(vehicle.Spawn(params).Error() == ErrorCode::InvalidArgument);
}

// spawn이 World에 넘기는 출처다. override가 지운 것, 더한 component, 더한 루트를 가른다.
TEST(PrefabPartial_OriginsWithOverrides) {
    VehicleScene vehicle(1208);
    REQUIRE(vehicle.Build());
    ExpandScene& scene = vehicle.scene;
    World& world = *scene.target;
    world.SetKeepsPrefabOrigins(true);
    const Guid path[] = {NestedFirst};
    SetBuilder set(scene.allocator);
    const uint32 turret = set.ArchetypeAt(path, vehicle.turret);
    const uint32 extra = set.ArchetypeAt(path, ExtraNode);
    REQUIRE(set.set.removed.TryPushBack(extra));
    REQUIRE(set.Add(PrefabAddedNodeKind::Object, turret, GeneratedType<SaveComponent>::Id(),
                    scene.Intern("Added"), AddedComponent,
                    GeneratedType<SaveComponent>::Schema().version) != 0);
    REQUIRE(set.Add(PrefabAddedNodeKind::Object, 0, GeneratedType<SaveActor>::Id(), Name{},
                    AddedActor, GeneratedType<SaveActor>::Schema().version) != 0);
    set.Sort();
    SpawnPrefabParams params = vehicle.Params();
    params.overrides = &set.set;
    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(vehicle.archetype->NodeCount()));
    Array<PrefabSpawnedNode> added(scene.allocator);
    auto spawned =
        SpawnPrefabArchetype(*scene.prefabs, vehicle.archetype, params, nodes.View(), &added);
    REQUIRE(spawned && spawned.Value().actors.Size() == RootCount + 1 && added.Size() == 2);
    const PrefabInstanceOrigin* instance = nullptr;
    usize withoutRoot = 0;
    for (const ObjectHandle actor : spawned.Value().actors) {
        const PrefabActorOrigin* origin = world.FindPrefabOrigin(actor);
        REQUIRE(origin != nullptr);
        CHECK(instance == nullptr || instance == origin->instance);
        instance = origin->instance;
        if (origin->root == NoPrefabRoot) {
            ++withoutRoot;
            CHECK(actor == added[0].handle || actor == added[1].handle);
            continue;
        }

        CHECK(nodes[vehicle.archetype->Roots()[origin->root]] == actor);
        const bool cut = origin->root == vehicle.RootOf(NestedFirst, vehicle.turret);
        CHECK(origin->removed.Size() == (cut ? 1u : 0u));
        CHECK(origin->componentCount == vehicle.archetype->RootComponents(origin->root).Size());
        CHECK(origin->companion);
    }

    CHECK(withoutRoot == 1);
    REQUIRE(instance != nullptr);
    CHECK(instance->prefab == OuterAsset && instance->rootCount == RootCount);
    CHECK(instance->layout == vehicle.archetype->NetLayout());
    CHECK(instance->instance == SomeInstance && !instance->customFrame);
    CHECK(instance->actors.Size() == RootCount + 1 && instance->removedRoots.IsEmpty());
    for (const PrefabSpawnedNode& node : added) {
        CHECK(world.GetPlacedIndex(node.handle) == 0);
    }

    CHECK(world.GetPlacedIndex(nodes[vehicle.Node(NestedFirst, LastNode)]) ==
          vehicle.NumberOf(LastNode));
    const Span<const uint32> parts =
        vehicle.archetype->RootComponents(vehicle.RootOf(NestedFirst, vehicle.turret));
    for (usize index = 0; index < parts.Size(); ++index) {
        const ObjectHandle part = nodes[parts[index]];
        CHECK(world.GetPlacedIndex(part) == (part.IsNull() ? 0 : static_cast<uint16>(index + 1)));
    }
}

// 원형에 노드가 없는 선언 component는 노드의 수 다음 번호다. 원형을 저장한 뒤 클래스에 더한 것과
// 같은 모양을, 저장하기 앞에 없앤 것으로 만든다.
TEST(PrefabPartial_ComponentsMissingFromTheTemplate) {
    ExpandScene scene(1211);
    REQUIRE(scene.Ready());
    const ObjectHandle source = scene.Author<SubobjectActor>();
    auto logic = scene.source->With<SubobjectActor>(
        source, [](SubobjectActor& value) noexcept { return value.Logic(); });
    REQUIRE(logic && scene.source->DestroyComponent(logic.Value()) && scene.source->Settle());
    InputBuilder builder(scene, AssetA);
    builder.Add(scene.PlainInput(Span<const ObjectHandle>(&source, 1), AssetA));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    REQUIRE(out.root->RootComponents(0).Size() == 2);
    World& world = *scene.target;
    world.SetKeepsPrefabOrigins(true);
    auto spawned = scene.Spawn(out.root, {});
    REQUIRE(spawned);
    const ObjectHandle actor = spawned.Value().actors[0];
    auto made =
        world.With<SubobjectActor>(actor, [](SubobjectActor& value) { return value.Logic(); });
    REQUIRE(made && !made.Value().IsNull());
    CHECK(world.GetPlacedIndex(made.Value()) == 3);
    const PrefabActorOrigin* origin = world.FindPrefabOrigin(actor);
    REQUIRE(origin != nullptr);
    CHECK(origin->componentCount == 3 && origin->removed.IsEmpty());
}

// 맞지 않는 인자는 거절하고 아무것도 만들지 않는다.
TEST(PrefabPartial_RejectsBadArguments) {
    VehicleScene vehicle(1209);
    REQUIRE(vehicle.Build());
    ExpandScene& scene = vehicle.scene;
    const uint32 turret = vehicle.RootOf(NestedFirst, vehicle.turret);
    PrefabOverrideSet empty(scene.allocator);
    auto holder = scene.target->SpawnActor<SubobjectActor>();
    REQUIRE(holder);
    const usize before = scene.SpawnedCount();
    const auto refuse = [&](PrefabPartialSpawn partial, SpawnPrefabParams params) noexcept {
        params.partial = &partial;
        CHECK(vehicle.Spawn(params).Error() == ErrorCode::InvalidArgument);
        CHECK(scene.SpawnedCount() == before && scene.prefabs->UsageCount() == 0);
    };
    const auto roots = [](Span<const uint32> chosen) noexcept {
        PrefabPartialSpawn partial;
        partial.roots = chosen;
        return partial;
    };
    const uint32 chosen[] = {turret};
    const uint32 outside[] = {RootCount};
    const uint32 twice[] = {1, 1};
    const uint32 backwards[] = {2, 1};
    refuse(roots(outside), vehicle.Params());
    refuse(roots(twice), vehicle.Params());
    refuse(roots(backwards), vehicle.Params());

    const uint16 fits[] = {vehicle.NumberOf(LastNode)};
    const uint16 zero[] = {0};
    uint16 declared[] = {1};
    while (declared[0] == vehicle.NumberOf(ExtraNode) || declared[0] == fits[0]) {
        ++declared[0];
    }

    const uint16 beyond[] = {TurretComponents + 1};
    const uint16 repeated[] = {fits[0], fits[0]};
    for (const Span<const uint16> omitted :
         {Span<const uint16>(zero), Span<const uint16>(declared), Span<const uint16>(beyond),
          Span<const uint16>(repeated)}) {
        PrefabPartialSpawn partial = roots(chosen);
        partial.omitted = omitted;
        refuse(partial, vehicle.Params());
    }

    // 지운 루트의 번호도 커지는 순서이고 고른 것일 수 없다.
    for (const Span<const uint32> removed :
         {Span<const uint32>(outside), Span<const uint32>(twice), Span<const uint32>(backwards),
          Span<const uint32>(chosen)}) {
        PrefabPartialSpawn partial = roots(chosen);
        partial.removedRoots = removed;
        refuse(partial, vehicle.Params());
    }

    // 루트를 하나만 골라야 뺄 수 있다.
    PrefabPartialSpawn many;
    many.omitted = fits;
    refuse(many, vehicle.Params());

    SpawnPrefabParams tracked = vehicle.Params();
    tracked.tracked = true;
    refuse(roots(chosen), tracked);
    SpawnPrefabParams placed = vehicle.Params();
    placed.fromLevel = true;
    refuse(roots(chosen), placed);
    SpawnPrefabParams overridden = vehicle.Params();
    overridden.overrides = &empty;
    refuse(roots(chosen), overridden);
    const Guid frame[] = {OtherInstance, SomeInstance};
    SpawnPrefabParams framed = vehicle.Params();
    framed.entityFrame = frame;
    refuse(roots(chosen), framed);

    const PrefabPartialSpawn plain = roots(chosen);
    SpawnPrefabParams moved = vehicle.Params();
    moved.transform.translation.x = 1.0;
    refuse(plain, moved);
    SpawnPrefabParams turned = vehicle.Params();
    turned.transform.rotation = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.5).Value();
    refuse(plain, turned);
    SpawnPrefabParams scaled = vehicle.Params();
    scaled.transform.scale = Vec3d(2.0, 2.0, 2.0);
    refuse(plain, scaled);
    SpawnPrefabParams attached = vehicle.Params();
    attached.attachParent = vehicle.RootComponentOf(holder.Value());
    refuse(plain, attached);
}

// 어느 할당이 실패해도 남는 것이 없고, 다시 하면 된다.
TEST(PrefabPartial_EveryAllocationFailure) {
    VehicleScene vehicle(1210);
    REQUIRE(vehicle.Build());
    ExpandScene& scene = vehicle.scene;
    test::NFailAllocator failing(scene.allocator);
    WorldDesc desc;
    desc.name = "PartialFailures";
    desc.context = {ExpandContextKind, 990001};
    desc.objects.names = &scene.names;
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    auto world = UniquePtr<World>::TryMake(scene.allocator, failing, scene.types, desc);
    REQUIRE(world && world.Value()->Initialize());
    World& target = *world.Value();
    target.SetKeepsPrefabOrigins(true);
    PrefabWorldDesc prefabDesc;
    prefabDesc.world = &target;
    prefabDesc.cache = &scene.cache;
    prefabDesc.configuration = scene.configuration;
    auto prefabs = PrefabWorld::Create(failing, prefabDesc);
    REQUIRE(prefabs);
    const uint32 turret = vehicle.RootOf(NestedFirst, vehicle.turret);
    const uint16 extraNumber = vehicle.NumberOf(ExtraNode);
    const WorldStats before = target.Stats();
    const uint32 removedRoot = vehicle.RootOf(Guid{}, vehicle.link);
    for (const bool received : {false, true}) {
        PrefabPartialSpawn partial;
        partial.roots = Span<const uint32>(&turret, 1);
        partial.omitted = Span<const uint16>(&extraNumber, 1);
        partial.removedRoots = Span<const uint32>(&removedRoot, 1);
        partial.ownEntityId = received;
        partial.received = received;
        SpawnPrefabParams params;
        params.level = target.PersistentLevel();
        params.instanceGuid = SomeInstance;
        params.partial = &partial;
        bool succeeded = false;
        uint64 failures = 0;
        for (uint64 attempt = 1; attempt < 4000 && !succeeded; ++attempt) {
            failing.FailOnAttempt(attempt);
            auto spawned = SpawnPrefabArchetype(*prefabs.Value(), vehicle.archetype, params);
            const bool reached = failing.Attempts() >= attempt;
            failing.DisableFailure();
            if (!spawned) {
                ++failures;
                CHECK(spawned.Error() == ErrorCode::OutOfMemory);
                const WorldStats after = target.Stats();
                CHECK(after.actors == before.actors && after.components == before.components);
                CHECK(prefabs.Value()->UsageCount() == 0);
                continue;
            }

            const ObjectHandle actor = spawned.Value().actors[0];
            const PrefabActorOrigin* origin = target.FindPrefabOrigin(actor);
            REQUIRE(origin != nullptr);
            CHECK(origin->removed.Size() == 1 && origin->root == turret);
            CHECK(origin->instance->removedRoots.Size() == 1);
            succeeded = !reached;
            REQUIRE(target.DestroyActor(actor));
            REQUIRE(target.Settle());
        }

        CHECK(succeeded && failures > 10);
    }

    for (uint32 frame = 0; frame < MaxReclaimFrames; ++frame) {
        REQUIRE(target.Tick(1.0 / 60.0));
    }

    prefabs.Value().Reset();
    REQUIRE(target.Shutdown());
}

} // namespace prefab_partial_spawn_tests_file
