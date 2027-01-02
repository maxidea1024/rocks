#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabSpawn.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldSaveSource.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 프리팹 실행 중 생성 시험이다(Docs/Design/Prefab/09-Pf3Spawn.ko.md 12.9절 PF3c — lease 없는 길
// SpawnPrefabArchetype): 그래프 일치·내부 참조·인스턴스 분리, 실행 중 생성 목록, Transform 구움·
// shear·바깥 부착, 구간 hook 실패, 장부, Level 클러스터, 복제 제외 필드, 파생 Entity ID·원형 안
// SoftEntityId, 구성 불일치·인자 거부, hook 안 spawn, PrefabWorld 수명. lease 길(SpawnPrefab·
// SpawnPrefabBatch)은 PrefabEditor 시험(PrefabSpawnLeaseTests)이다.
using namespace rocks;
using world_fixture::EditorMarkerComponent;
using world_fixture::PrefabCacheActor;
using world_fixture::PrefabHookActor;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;
using world_fixture::SubobjectActor;

namespace prefab_spawn_tests_file {

namespace {

constexpr uint64 SpawnContextKind = 0x505350ull;
// 원형 자산 id다(장부 항목 키).
constexpr AssetId SpawnAsset{Guid{0x5053504e, 1}};
constexpr AssetId InnerAsset{Guid{0x5053504e, 2}};
// SubobjectActor의 선언 subobject 수다(root·part·logic).
constexpr usize ActorSubobjects = 3;
// 시험이 원형에 넣는 값이다(생성자 값과 다르다).
constexpr int32 CachedValue = 5;
constexpr int32 KeptValue = 6;
// 회수 확인 전 전체 수집을 돌리는 프레임 수다.
constexpr uint32 ReclaimFrames = 8;
// Transform 비교 허용 오차(cm)다.
constexpr double TransformTolerance = 1.0e-6;
// 모든 시험 World의 난수 seed다.
constexpr uint64 WorldSeed = 7;

// 저장된 Actor를 되살리는 중이라고 답하는 저장 상태 접점이다.
class RespawningSource final : public WorldSaveSource {
public:
    Result<void> OnMainLevelPreparing(World&, AssetId) noexcept override {
        return Result<void>::Success();
    }

    bool HasSavedValues() const noexcept override {
        return false;
    }

    bool IsRespawning() const noexcept override {
        return true;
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
};

// 노드 handle마다 정한 NodeGuid를 돌려주는 콜백 표다(AddComponent한 Component 노드).
struct GuidTable {
    static constexpr usize Capacity = 8;
    ObjectHandle handles[Capacity];
    Guid guids[Capacity];
    usize count = 0;

    void Add(ObjectHandle handle, Guid guid) noexcept {
        REQUIRE(count < Capacity);
        handles[count] = handle;
        guids[count] = guid;
        ++count;
    }

    static Result<Guid> Lookup(ObjectHandle node, void* user) noexcept {
        auto* table = static_cast<GuidTable*>(user);
        for (usize index = 0; index < table->count; ++index) {
            if (table->handles[index] == node) {
                return Result<Guid>::Success(table->guids[index]);
            }
        }

        return Result<Guid>::Success(Guid{});
    }

    PrefabNodeGuids Guids() noexcept {
        return PrefabNodeGuids{&GuidTable::Lookup, this};
    }
};

// 원형을 만드는 World(source)와 spawn 대상 World(target), 편집기 형태 PrefabWorld다.
struct SpawnScene {
    // sourceKind는 원형을 만드는 World의 종류다(EditorOnly Component는 편집 World에서만 더한다).
    explicit SpawnScene(uint64 context, WorldKind sourceKind = WorldKind::Game) noexcept
        : types(allocator), modules(types, allocator), cache(allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && RegisterPrefabTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        source = MakeWorld("PrefabSource", context * 2, sourceKind);
        target = MakeWorld("PrefabTarget", context * 2 + 1, WorldKind::Game);
    }

    ~SpawnScene() {
        PrefabHookActor::SetAwakeHook(nullptr, nullptr);
        prefabs.Reset();
        if (target.Get() != nullptr && targetReady) {
            CHECK(target->Shutdown());
        }

        if (source.Get() != nullptr && sourceReady) {
            CHECK(source->Shutdown());
        }

        target.Reset();
        source.Reset();
        cache.Clear();
        CHECK(modules.Unregister().IsOk());
    }

    UniquePtr<World> MakeWorld(const char* name, uint64 context, WorldKind kind) noexcept {
        WorldDesc desc;
        desc.name = name;
        desc.kind = kind;
        desc.context = {SpawnContextKind, context};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.seed = WorldSeed;
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        return made ? Move(made.Value()) : UniquePtr<World>();
    }

    bool Ready(ClassDefaultsConfiguration configuration = ClassDefaultsConfiguration::Editor) {
        if (!registered || source.Get() == nullptr || target.Get() == nullptr) {
            return false;
        }

        sourceReady = source->Initialize().IsOk();
        targetReady = target->Initialize().IsOk();
        auto level = sourceReady ? source->CreateLevel("Source")
                                 : Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
        if (!targetReady || !level) {
            return false;
        }

        sourceLevel = level.Value();
        PrefabWorldDesc desc;
        desc.world = target.Get();
        desc.cache = &cache;
        desc.configuration = configuration;
        auto made = PrefabWorld::Create(allocator, desc);
        if (!made) {
            return false;
        }

        prefabs = Move(made.Value());
        return true;
    }

    template <class T>
    ObjectHandle Author(const Guid& entity = Guid{}) noexcept {
        SpawnParams params;
        params.level = sourceLevel;
        params.entityGuid = entity;
        auto actor = source->SpawnActor<T>(params);
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    Guid EntityOf(World& world, ObjectHandle actor) noexcept {
        auto guid =
            world.With<Actor>(actor, [](Actor& value) noexcept { return value.GetEntityGuid(); });
        return guid ? guid.Value() : Guid{};
    }

    ObjectHandle RootOf(World& world, ObjectHandle actor) noexcept {
        auto root =
            world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    // roots의 원형을 Editor 구성으로 해석한다(asset id로).
    SharedPtr<const PrefabArchetype> Make(Span<const ObjectHandle> roots, AssetId asset,
                                          const PrefabNodeGuids& guids = {}) noexcept {
        PrefabBodyEncodeResult encoded(allocator);
        if (!EncodePrefabBody(allocator, source->Objects(), types, source->Access(), roots, guids,
                              encoded)) {
            return {};
        }

        PrefabArchetypeInput input(allocator);
        input.asset = asset;
        input.contentRevision =
            ComputePrefabContentRevision(encoded.bytes.View(), encoded.nodeInfo.View());
        input.objectCount = encoded.description.objectCount;
        if (!input.body.TryAppend(encoded.bytes.View()) ||
            !input.nodeInfo.TryAppend(encoded.nodeInfo.View()) ||
            !input.bodyTypes.TryAppend(encoded.description.types.View()) ||
            !input.bodySubobjects.TryAppend(encoded.description.subobjects.View())) {
            return {};
        }

        auto key = ComputePrefabResolvedRevision(
            allocator, types, ClassDefaultsConfiguration::Editor,
            PrefabResolveKeyInput{input.contentRevision, input.objectCount, input.bodyTypes.View(),
                                  input.bodySubobjects.View()});
        if (!key) {
            return {};
        }

        input.resolvedRevision = key.Value();
        auto made = ResolvePrefabArchetype(allocator, types, ClassDefaultsConfiguration::Editor,
                                           Move(input));
        return made ? Move(made.Value()) : SharedPtr<const PrefabArchetype>();
    }

    SpawnPrefabParams Params() noexcept {
        SpawnPrefabParams params;
        params.level = target->PersistentLevel();
        return params;
    }

    bool Frame() noexcept {
        return target->Tick(1.0 / 60.0).IsOk();
    }

    usize SpawnedCount() noexcept {
        auto size = target->With<Level>(target->PersistentLevel(), [](Level& value) noexcept {
            return value.SpawnedActors().Size();
        });
        return size ? size.Value() : 0;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    PrefabArchetypeCache cache;
    bool registered = false;
    bool sourceReady = false;
    bool targetReady = false;
    UniquePtr<World> source;
    UniquePtr<World> target;
    UniquePtr<PrefabWorld> prefabs;
    ObjectHandle sourceLevel;
};

bool Near(const Transform& left, const Transform& right) noexcept {
    const Vec3d move = left.translation - right.translation;
    const Vec3d scale = left.scale - right.scale;
    const double dot = left.rotation.x * right.rotation.x + left.rotation.y * right.rotation.y +
                       left.rotation.z * right.rotation.z + left.rotation.w * right.rotation.w;
    const double alignment = dot < 0 ? -dot : dot;
    auto small = [](double value) noexcept {
        return value < TransformTolerance && value > -TransformTolerance;
    };
    return small(move.x) && small(move.y) && small(move.z) && small(scale.x) && small(scale.y) &&
           small(scale.z) && small(1.0 - alignment);
}

// SubobjectActor 하나와 그 root 아래 SaveComponent 둘(앞 것이 뒤 것을 sibling으로 가리킨다)의
// 원형이다. guids가 Component NodeGuid를 정한다.
struct LinkedSource {
    ObjectHandle actor;
    ObjectHandle first;
    ObjectHandle second;
    Guid firstNode{0x4c4e4b, 1};
    Guid secondNode{0x4c4e4b, 2};
    GuidTable guids;
};

bool AuthorLinked(SpawnScene& scene, LinkedSource& out) noexcept {
    out.actor = scene.Author<SubobjectActor>();
    auto first = scene.source->AddComponent<SaveComponent>(out.actor);
    auto second = scene.source->AddComponent<SaveComponent>(out.actor);
    if (!first || !second) {
        return false;
    }

    out.first = first.Value();
    out.second = second.Value();
    out.guids.Add(out.first, out.firstNode);
    out.guids.Add(out.second, out.secondNode);
    World& world = *scene.source;
    auto linked = world.With<SaveComponent>(out.first, [&](SaveComponent& value) noexcept {
        return world.Objects().SetReference(world.Access(), out.first, value.sibling, out.second);
    });
    return linked.IsOk();
}

} // namespace

// 그래프 일치: spawn한 노드 수·생성 출처(선언 subobject는 ClassSubobject, 그 밖은
// PrefabNode)·Outer가 원형과 같고, 내부 참조는 새 객체를 가리킨다.
TEST(SpawnPrefab_GraphMatchesArchetype) {
    SpawnScene scene(1);
    REQUIRE(scene.Ready());
    LinkedSource linked;
    REQUIRE(AuthorLinked(scene, linked));
    const ObjectHandle roots[] = {linked.actor};
    auto archetype = scene.Make(roots, SpawnAsset, linked.guids.Guids());
    REQUIRE(archetype);
    const usize nodeCount = archetype->NodeInfo().Size();
    REQUIRE(nodeCount == 1 + ActorSubobjects + 2);
    ObjectHandle nodes[1 + ActorSubobjects + 2];
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Params(),
                                        Span<ObjectHandle>(nodes, nodeCount));
    REQUIRE(spawned);
    REQUIRE(spawned.Value().actors.Size() == 1);
    World& world = *scene.target;
    const ObjectHandle actor = spawned.Value().actors[0];
    usize classSubobjects = 0;
    for (const ObjectHandle node : nodes) {
        auto origin = world.Objects().GetOrigin(world.Access(), node);
        REQUIRE(origin);
        if (origin.Value() == ObjectOrigin::ClassSubobject) {
            ++classSubobjects;
        } else {
            CHECK(origin.Value() == ObjectOrigin::PrefabNode);
        }

        if (node != actor) {
            auto outermost = world.Objects().GetOutermost(world.Access(), node);
            CHECK(outermost && outermost.Value() == actor);
        }
    }

    CHECK(classSubobjects == ActorSubobjects);
    const ObjectHandle first = nodes[archetype->FindNode(linked.firstNode).Value()];
    const ObjectHandle second = nodes[archetype->FindNode(linked.secondNode).Value()];
    auto sibling = world.With<SaveComponent>(
        first, [](SaveComponent& value) noexcept { return value.sibling.Handle(); });
    REQUIRE(sibling);
    CHECK(sibling.Value() == second);
    CHECK(world.GetActorState(actor).Value() == ActorState::Initialized);
}

// 인스턴스 둘은 객체를 나누지 않고 이름이 겹치지 않는다(같은 원형 두 번).
TEST(SpawnPrefab_TwoInstancesShareNoObjects) {
    SpawnScene scene(2);
    REQUIRE(scene.Ready());
    LinkedSource linked;
    REQUIRE(AuthorLinked(scene, linked));
    const ObjectHandle roots[] = {linked.actor};
    auto archetype = scene.Make(roots, SpawnAsset, linked.guids.Guids());
    REQUIRE(archetype);
    constexpr usize Nodes = 1 + ActorSubobjects + 2;
    ObjectHandle first[Nodes];
    ObjectHandle second[Nodes];
    REQUIRE(SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Params(), first));
    REQUIRE(SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Params(), second));
    for (const ObjectHandle left : first) {
        for (const ObjectHandle right : second) {
            CHECK(left != right);
        }
    }

    CHECK(scene.prefabs->LiveActors(SpawnAsset) == 2);
}

// 실행 중 생성 목록: 펼친 Actor는 Level의 영속 actors가 아니라 Transient spawnedActors에 있다.
TEST(SpawnPrefab_ExpandedActorsInTransientList) {
    SpawnScene scene(3);
    REQUIRE(scene.Ready());
    const ObjectHandle roots[] = {scene.Author<SaveActor>()};
    auto archetype = scene.Make(roots, SpawnAsset);
    REQUIRE(archetype);
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Params());
    REQUIRE(spawned);
    const ObjectHandle actor = spawned.Value().actors[0];
    auto lists = scene.target->With<Level>(scene.target->PersistentLevel(), [&](Level& value) {
        bool persistent = false;
        for (const ObjectHandle handle : value.Actors()) {
            persistent = persistent || handle == actor;
        }

        return !persistent && value.SpawnedActors().Size() == 1 &&
               value.SpawnedActors()[0] == actor;
    });
    REQUIRE(lists);
    CHECK(lists.Value());
}

// 구움: 원형 최상위 root의 relative에 인스턴스 Transform을 곱한다(UE Child * Parent).
TEST(SpawnPrefab_BakedRootTransformChildTimesParent) {
    SpawnScene scene(4);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<SubobjectActor>();
    Transform relative;
    relative.translation = Vec3d(10.0, 0.0, 0.0);
    REQUIRE(scene.source->With<SceneComponent>(
        scene.RootOf(*scene.source, actor),
        [&](SceneComponent& value) noexcept { return value.SetRelativeTransform(relative); }));
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots, SpawnAsset);
    REQUIRE(archetype);
    SpawnPrefabParams params = scene.Params();
    params.transform.rotation = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), 1.0).Value();
    params.transform.translation = Vec3d(100.0, 0.0, 0.0);
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params);
    REQUIRE(spawned);
    auto baked = scene.target->With<SceneComponent>(
        scene.RootOf(*scene.target, spawned.Value().actors[0]),
        [](SceneComponent& value) noexcept { return value.RelativeTransform(); });
    REQUIRE(baked);
    auto expected = Transform::TryMultiply(relative, params.transform);
    REQUIRE(expected);
    CHECK(Near(baked.Value(), expected.Value()));
}

// shear: 합성이 Transform으로 나타낼 수 없으면 Unsupported·PrefabTransformShear이고 아무것도
// 남기지 않는다(장부 항목·목록·World 장부·노드 대응표).
TEST(SpawnPrefab_ShearFailsWithoutLeftovers) {
    SpawnScene scene(5);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<SubobjectActor>();
    Transform tilted;
    tilted.rotation = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.7).Value();
    REQUIRE(scene.source->With<SceneComponent>(
        scene.RootOf(*scene.source, actor),
        [&](SceneComponent& value) noexcept { return value.SetRelativeTransform(tilted); }));
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots, SpawnAsset);
    REQUIRE(archetype);
    SpawnPrefabParams params = scene.Params();
    params.transform.scale = Vec3d(2.0, 1.0, 1.0);
    constexpr usize Nodes = 1 + ActorSubobjects;
    ObjectHandle nodes[Nodes];
    const WorldStats before = scene.target->Stats();
    AssetDiagnostic failure;
    auto spawned =
        SpawnPrefabArchetype(*scene.prefabs, archetype, params, nodes, nullptr, &failure);
    CHECK(spawned.Error() == ErrorCode::Unsupported);
    CHECK(failure.code == AssetDiagnosticCode::PrefabTransformShear);
    CHECK(scene.SpawnedCount() == 0);
    CHECK(scene.prefabs->UsageCount() == 0);
    const WorldStats after = scene.target->Stats();
    CHECK(after.actors == before.actors && after.components == before.components);
    // 노드 대응표는 편입이 성공한 뒤에만 쓴다(파괴된 handle을 남기지 않는다). 만든 객체의 회수는
    // World_DiscardUnadoptedReleasesSubtree가 본다.
    for (const ObjectHandle node : nodes) {
        CHECK(node.IsNull());
    }

    scene.target->RequestFullCollection();
    for (uint32 frame = 0; frame < ReclaimFrames; ++frame) {
        REQUIRE(scene.Frame());
    }
}

// 바깥 부착: 최상위 root를 attachParent에 붙이고 relative는 합성값(부모 기준)이다.
TEST(SpawnPrefab_AttachParentComposition) {
    SpawnScene scene(6);
    REQUIRE(scene.Ready());
    const ObjectHandle roots[] = {scene.Author<SubobjectActor>()};
    auto archetype = scene.Make(roots, SpawnAsset);
    REQUIRE(archetype);
    auto holder = scene.target->SpawnActor<SubobjectActor>();
    REQUIRE(holder);
    const ObjectHandle parent = scene.RootOf(*scene.target, holder.Value());
    SpawnPrefabParams params = scene.Params();
    params.attachParent = parent;
    params.transform.translation = Vec3d(0.0, 0.0, 50.0);
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params);
    REQUIRE(spawned);
    auto attached = scene.target->With<SceneComponent>(
        scene.RootOf(*scene.target, spawned.Value().actors[0]), [&](SceneComponent& value) {
            return value.Parent() == parent && Near(value.RelativeTransform(), params.transform);
        });
    REQUIRE(attached);
    CHECK(attached.Value());
}

// 구간 hook 실패: 인스턴스 Actor 하나의 OnAwake가 실패하면 인스턴스 전체가 파괴되고
// InvalidArgument다. 레코드가 지워지면 장부 항목도 없어진다.
TEST(SpawnPrefab_AwakeFailureDestroysWholeBatch) {
    SpawnScene scene(7);
    REQUIRE(scene.Ready());
    const ObjectHandle good = scene.Author<PrefabHookActor>();
    const ObjectHandle bad = scene.Author<PrefabHookActor>();
    REQUIRE(scene.source->With<PrefabHookActor>(
        bad, [](PrefabHookActor& value) noexcept { value.failAwake = true; }));
    const ObjectHandle roots[] = {good, bad};
    auto archetype = scene.Make(roots, SpawnAsset);
    REQUIRE(archetype);
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Params());
    CHECK(spawned.Error() == ErrorCode::InvalidArgument);
    REQUIRE(scene.Frame());
    CHECK(scene.SpawnedCount() == 0);
    CHECK(scene.prefabs->UsageCount() == 0);
}

// 추적하지 않는 spawn은 장부 항목 하나와 Actor 칸만 남긴다: 살아 있는 Actor 수를 세고 마지막
// Actor가 사라지면 항목을 지운다.
TEST(SpawnPrefab_UntrackedLeavesNoInstanceRecord) {
    SpawnScene scene(8);
    REQUIRE(scene.Ready());
    const ObjectHandle roots[] = {scene.Author<SaveActor>(), scene.Author<SaveActor>()};
    auto archetype = scene.Make(roots, SpawnAsset);
    REQUIRE(archetype);
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Params());
    REQUIRE(spawned);
    REQUIRE(spawned.Value().actors.Size() == 2);
    CHECK(scene.prefabs->UsageCount() == 1);
    CHECK(scene.prefabs->LiveActors(SpawnAsset) == 2);
    CHECK(!scene.prefabs->HoldsLease(SpawnAsset));
    CHECK(scene.target->GetActorLedgerEntry(spawned.Value().actors[0]) != 0);
    REQUIRE(scene.target->DestroyActor(spawned.Value().actors[0]));
    REQUIRE(scene.Frame());
    CHECK(scene.prefabs->LiveActors(SpawnAsset) == 1);
    REQUIRE(scene.target->DestroyActor(spawned.Value().actors[1]));
    REQUIRE(scene.Frame());
    CHECK(scene.prefabs->UsageCount() == 0);
    CHECK(scene.prefabs->LiveActors(SpawnAsset) == 0);
}

// Level 클러스터: spawn한 Actor와 그 선언 subobject는 Level 클러스터 소속이다.
TEST(SpawnPrefab_JoinsLevelCluster) {
    SpawnScene scene(9);
    REQUIRE(scene.Ready());
    const ObjectHandle roots[] = {scene.Author<SubobjectActor>()};
    auto archetype = scene.Make(roots, SpawnAsset);
    REQUIRE(archetype);
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Params());
    REQUIRE(spawned);
    const ObjectHandle actor = spawned.Value().actors[0];
    World& world = *scene.target;
    auto member = world.Objects().InspectClusterMembership(world.Access(), actor);
    CHECK(member && member.Value());
    auto root =
        world.Objects().InspectClusterMembership(world.Access(), scene.RootOf(world, actor));
    CHECK(root && root.Value());
}

// 복제 제외 필드(DuplicateTransient)는 원형 값이 아니라 생성자 값이다.
TEST(SpawnPrefab_DuplicateTransientFieldsKeepConstructorValues) {
    SpawnScene scene(10);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<PrefabCacheActor>();
    REQUIRE(scene.source->With<PrefabCacheActor>(actor, [](PrefabCacheActor& value) noexcept {
        value.cached = CachedValue;
        value.kept = KeptValue;
    }));
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots, SpawnAsset);
    REQUIRE(archetype);
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Params());
    REQUIRE(spawned);
    auto values = scene.target->With<PrefabCacheActor>(
        spawned.Value().actors[0], [](PrefabCacheActor& value) noexcept {
            return value.cached == 0 && value.kept == KeptValue;
        });
    REQUIRE(values);
    CHECK(values.Value());
}

// 파생 Entity ID: 인스턴스 Guid와 NodeGuid의 결정적 값이고(저장 값 entityGuid도 같다) 같은 Guid로
// 다시 spawn하면 AlreadyExists이며 아무것도 남기지 않는다.
TEST(SpawnPrefab_DerivedEntityIdsAreDeterministic) {
    SpawnScene scene(11);
    REQUIRE(scene.Ready());
    const ObjectHandle authored = scene.Author<SaveActor>();
    const Guid node = scene.EntityOf(*scene.source, authored);
    const ObjectHandle roots[] = {authored};
    auto archetype = scene.Make(roots, SpawnAsset);
    REQUIRE(archetype);
    SpawnPrefabParams params = scene.Params();
    params.instanceGuid = Guid{0x494e5354, 7};
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params);
    REQUIRE(spawned);
    CHECK(spawned.Value().instanceGuid == params.instanceGuid);
    const Guid expected = DerivePrefabEntityId(params.instanceGuid, node);
    CHECK(expected == DerivePrefabEntityId(params.instanceGuid, node));
    CHECK(expected != DerivePrefabEntityId(Guid{0x494e5354, 8}, node));
    const ObjectHandle actor = spawned.Value().actors[0];
    CHECK(scene.EntityOf(*scene.target, actor) == expected);
    CHECK(scene.target->FindActorByEntityId(expected) == actor);

    auto again = SpawnPrefabArchetype(*scene.prefabs, archetype, params);
    CHECK(again.Error() == ErrorCode::AlreadyExists);
    CHECK(scene.SpawnedCount() == 1);
    CHECK(scene.prefabs->LiveActors(SpawnAsset) == 1);

    // 비운 인스턴스 Guid는 새로 발급한다.
    auto fresh = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Params());
    REQUIRE(fresh);
    CHECK(fresh.Value().instanceGuid != Guid{});
    CHECK(fresh.Value().instanceGuid != params.instanceGuid);
}

// 원형 안 SoftEntityId는 같은 인스턴스의 새 Actor를 가리키고 MakeEntityRef 왕복이 된다.
TEST(SpawnPrefab_InternalSoftEntityIdResolves) {
    SpawnScene scene(12);
    REQUIRE(scene.Ready());
    const ObjectHandle pointer = scene.Author<SaveActor>();
    const ObjectHandle pointee = scene.Author<SaveActor>();
    const Guid pointeeNode = scene.EntityOf(*scene.source, pointee);
    REQUIRE(scene.source->With<SaveActor>(
        pointer, [&](SaveActor& value) noexcept { value.target.entity = pointeeNode; }));
    const ObjectHandle roots[] = {pointer, pointee};
    auto archetype = scene.Make(roots, SpawnAsset);
    REQUIRE(archetype);
    CHECK(archetype->HoldsSoftEntityIds());
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Params());
    REQUIRE(spawned);
    World& world = *scene.target;
    const Guid expected = DerivePrefabEntityId(spawned.Value().instanceGuid, pointeeNode);
    const ObjectHandle newPointee = world.FindActorByEntityId(expected);
    REQUIRE(!newPointee.IsNull());
    usize pointers = 0;
    for (const ObjectHandle actor : spawned.Value().actors) {
        auto target = world.With<SaveActor>(
            actor, [](SaveActor& value) noexcept { return value.target.entity; });
        REQUIRE(target);
        if (target.Value() != Guid{}) {
            CHECK(target.Value() == expected);
            ++pointers;
        }
    }

    CHECK(pointers == 1);
    auto ref = world.MakeEntityRef(scene.allocator, newPointee, world.PersistentLevel());
    REQUIRE(ref);
    CHECK(world.Resolve(ref.Value(), world.PersistentLevel()) == newPointee);
}

// 인스턴스 Guid를 주지 않은 spawn은 Entity ID가 실행마다 달라도 같은 World seed면 같은 난수 seed를
// 받는다. 저장에서 되살린 인스턴스도 그렇다. 게임이 Guid를 정한 인스턴스는 Entity ID를 따른다.
TEST(SpawnPrefab_RandomSeedRepeatsWithTheWorldSeed) {
    constexpr uint32 RunCount = 2;
    constexpr uint32 SeedCount = 4;
    constexpr Guid Chosen{0x53454544, 1};
    uint64 seeds[RunCount][SeedCount] = {};
    Guid fresh[RunCount];
    for (uint32 run = 0; run < RunCount; ++run) {
        SpawnScene scene(40 + run);
        REQUIRE(scene.Ready());
        // 인스턴스의 Entity ID는 원형 Actor의 ID에서 파생한다. 에셋처럼 실행마다 같게 둔다.
        const ObjectHandle roots[] = {scene.Author<SaveActor>(Guid{0x524f4f54, 1})};
        auto archetype = scene.Make(roots, SpawnAsset);
        REQUIRE(archetype);
        World& world = *scene.target;
        auto spawn = [&](const Guid& instance) noexcept {
            SpawnPrefabParams params = scene.Params();
            params.instanceGuid = instance;
            auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params);
            return spawned && spawned.Value().actors.Size() == 1 ? spawned.Value().actors[0]
                                                                 : ObjectHandle{};
        };
        const ObjectHandle first = spawn(Guid{});
        const ObjectHandle second = spawn(Guid{});
        const ObjectHandle chosen = spawn(Chosen);
        RespawningSource source;
        REQUIRE(world.SetSaveSource(&source));
        // 저장된 Guid는 그 저장을 만든 실행이 새로 낸 값이다.
        const ObjectHandle respawned = spawn(Guid{0x52455350, run + 1});
        REQUIRE(world.SetSaveSource(nullptr));
        REQUIRE(!first.IsNull() && !second.IsNull() && !chosen.IsNull() && !respawned.IsNull());
        fresh[run] = scene.EntityOf(world, first);
        const ObjectHandle actors[SeedCount] = {first, second, chosen, respawned};
        for (uint32 at = 0; at < SeedCount; ++at) {
            seeds[run][at] = world.RandomSeedOf(actors[at]);
            for (uint32 other = 0; other < at; ++other) {
                CHECK(seeds[run][at] != seeds[run][other]);
            }
        }
    }

    CHECK(fresh[0] != fresh[1]);
    for (uint32 at = 0; at < SeedCount; ++at) {
        CHECK(seeds[0][at] == seeds[1][at]);
    }
}

// 원형 구성이 PrefabWorld 구성과 다르면 InvalidArgument다(판정이 구성에 묶인다).
TEST(SpawnPrefab_ConfigurationMismatchRejected) {
    SpawnScene scene(13);
    REQUIRE(scene.Ready(ClassDefaultsConfiguration::Cooked));
    const ObjectHandle roots[] = {scene.Author<SaveActor>()};
    auto archetype = scene.Make(roots, SpawnAsset);
    REQUIRE(archetype);
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Params());
    CHECK(spawned.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.prefabs->UsageCount() == 0);
}

// 인자 거부: 무효 Transform·빈 원형·nodes 길이 InvalidArgument, 편집기 형태의 lease spawn
// Unsupported(추적 spawn은 PrefabInstanceTests). PrefabWorld는 World마다 하나다(override 거부는
// PrefabOverrideSpawnTests).
TEST(SpawnPrefab_RejectsInvalidParams) {
    SpawnScene scene(14);
    REQUIRE(scene.Ready());
    const ObjectHandle roots[] = {scene.Author<SaveActor>()};
    auto archetype = scene.Make(roots, SpawnAsset);
    REQUIRE(archetype);
    SpawnPrefabParams invalid = scene.Params();
    invalid.transform.rotation = Quatd(0.0, 0.0, 0.0, 0.0);
    CHECK(SpawnPrefabArchetype(*scene.prefabs, archetype, invalid).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(SpawnPrefabArchetype(*scene.prefabs, {}, scene.Params()).Error() ==
          ErrorCode::InvalidArgument);
    ObjectHandle wrong[4];
    CHECK(SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Params(), wrong).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(SpawnPrefab(*scene.prefabs, AssetLease(), scene.Params()).Error() ==
          ErrorCode::Unsupported);
    CHECK(scene.SpawnedCount() == 0);

    PrefabWorldDesc desc;
    desc.world = scene.target.Get();
    desc.cache = &scene.cache;
    CHECK(PrefabWorld::Create(scene.allocator, desc).Error() == ErrorCode::AlreadyExists);
    desc.cache = nullptr;
    CHECK(PrefabWorld::Create(scene.allocator, desc).Error() == ErrorCode::InvalidArgument);
}

namespace {

// hook 안 spawn 시험 상태다.
struct NestedSpawn {
    SpawnScene* scene = nullptr;
    SharedPtr<const PrefabArchetype> archetype;
    Guid instanceGuid;
    ErrorCode result = ErrorCode::None;
    usize calls = 0;
    usize liveDuringHook = 0;
};

void SpawnInsideHook(PrefabHookActor&, void* user) noexcept {
    auto* nested = static_cast<NestedSpawn*>(user);
    // 한 번만(안쪽 spawn이 같은 원형이면 그 Actor의 hook이 다시 부른다).
    PrefabHookActor::SetAwakeHook(nullptr, nullptr);
    ++nested->calls;
    SpawnPrefabParams params = nested->scene->Params();
    params.instanceGuid = nested->instanceGuid;
    auto spawned = SpawnPrefabArchetype(*nested->scene->prefabs, nested->archetype, params);
    nested->result = spawned ? ErrorCode::None : spawned.Error();
    nested->liveDuringHook = nested->scene->prefabs->UsageCount();
}

} // namespace

// hook 안 spawn: 원형 Actor의 OnAwake 안에서 다른 원형을 spawn할 수 있다.
TEST(SpawnPrefab_InsideHook) {
    SpawnScene scene(15);
    REQUIRE(scene.Ready());
    const ObjectHandle outerRoots[] = {scene.Author<PrefabHookActor>()};
    const ObjectHandle innerRoots[] = {scene.Author<SaveActor>()};
    auto outer = scene.Make(outerRoots, SpawnAsset);
    auto inner = scene.Make(innerRoots, InnerAsset);
    REQUIRE(outer && inner);
    NestedSpawn nested;
    nested.scene = &scene;
    nested.archetype = inner;
    PrefabHookActor::SetAwakeHook(&SpawnInsideHook, &nested);
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, outer, scene.Params());
    REQUIRE(spawned);
    CHECK(nested.calls == 1);
    CHECK(nested.result == ErrorCode::None);
    CHECK(scene.SpawnedCount() == 2);
    CHECK(scene.prefabs->UsageCount() == 2);
    CHECK(scene.prefabs->LiveActors(SpawnAsset) == 1);
    CHECK(scene.prefabs->LiveActors(InnerAsset) == 1);
}

// hook 안에서 같은 원형의 spawn이 실패해도(같은 인스턴스 Guid — AlreadyExists) 바깥 spawn이 미리
// 올린 장부 항목은 지워지지 않는다.
TEST(SpawnPrefab_NestedSameArchetypeFailureKeepsLedger) {
    SpawnScene scene(16);
    REQUIRE(scene.Ready());
    const ObjectHandle roots[] = {scene.Author<PrefabHookActor>()};
    auto archetype = scene.Make(roots, SpawnAsset);
    REQUIRE(archetype);
    NestedSpawn nested;
    nested.scene = &scene;
    nested.archetype = archetype;
    nested.instanceGuid = Guid{0x4e455354, 1};
    PrefabHookActor::SetAwakeHook(&SpawnInsideHook, &nested);
    SpawnPrefabParams params = scene.Params();
    params.instanceGuid = nested.instanceGuid;
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params);
    REQUIRE(spawned);
    CHECK(nested.calls == 1);
    CHECK(nested.result == ErrorCode::AlreadyExists);
    CHECK(nested.liveDuringHook == 1);
    CHECK(scene.prefabs->UsageCount() == 1);
    CHECK(scene.prefabs->LiveActors(SpawnAsset) == 1);
    REQUIRE(scene.target->DestroyActor(spawned.Value().actors[0]));
    REQUIRE(scene.Frame());
    CHECK(scene.prefabs->UsageCount() == 0);
}

// PrefabWorld를 Actor보다 먼저 없애면 장부가 풀려(칸이 0) 뒤 레코드 제거에 통지가 없다. 다시 만든
// PrefabWorld는 옛 Actor를 세지 않는다.
TEST(PrefabWorld_DestroyedBeforeActorsReleasesLedger) {
    SpawnScene scene(17);
    REQUIRE(scene.Ready());
    const ObjectHandle roots[] = {scene.Author<SaveActor>()};
    auto archetype = scene.Make(roots, SpawnAsset);
    REQUIRE(archetype);
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Params());
    REQUIRE(spawned);
    const ObjectHandle actor = spawned.Value().actors[0];
    scene.prefabs.Reset();
    CHECK(scene.target->GetActorLedgerEntry(actor) == 0);
    PrefabWorldDesc desc;
    desc.world = scene.target.Get();
    desc.cache = &scene.cache;
    desc.configuration = ClassDefaultsConfiguration::Editor;
    auto again = PrefabWorld::Create(scene.allocator, desc);
    REQUIRE(again);
    scene.prefabs = Move(again.Value());
    REQUIRE(scene.target->DestroyActor(actor));
    REQUIRE(scene.Frame());
    CHECK(scene.prefabs->UsageCount() == 0);
}

// Subsystem 소유 수명: PrefabWorld를 World Shutdown 뒤에 없애도 된다(Deinitialize에서 없애는
// WorldSubsystem과 같은 순서 — Shutdown이 남은 Actor를 지우며 장부를 내리고, 없앨 때 장부 풀기는
// Shutdown 뒤에도 된다).
TEST(PrefabWorld_DestroyedAfterWorldShutdown) {
    SpawnScene scene(18);
    REQUIRE(scene.Ready());
    const ObjectHandle roots[] = {scene.Author<SaveActor>()};
    auto archetype = scene.Make(roots, SpawnAsset);
    REQUIRE(archetype);
    REQUIRE(SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Params()));
    CHECK(scene.prefabs->UsageCount() == 1);
    REQUIRE(scene.target->Shutdown());
    CHECK(scene.prefabs->UsageCount() == 0);
    scene.prefabs.Reset();
}

// shear 진단은 편입의 구움 실패에서만이다: 같은 Unsupported인 EditorOnly Component 거부(게임
// World)는 PrefabTransformShear가 아니고 아무것도 남기지 않는다.
TEST(SpawnPrefab_EditorOnlyRejectionIsNotShear) {
    SpawnScene scene(19, WorldKind::Editor);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<SaveActor>();
    auto marker = scene.source->AddComponent<EditorMarkerComponent>(actor);
    REQUIRE(marker);
    GuidTable guids;
    guids.Add(marker.Value(), Guid{0x45444f4e, 1});
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots, SpawnAsset, guids.Guids());
    REQUIRE(archetype);
    AssetDiagnostic failure;
    auto spawned =
        SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Params(), {}, nullptr, &failure);
    CHECK(spawned.Error() == ErrorCode::Unsupported);
    CHECK(failure.code != AssetDiagnosticCode::PrefabTransformShear);
    CHECK(scene.SpawnedCount() == 0);
    CHECK(scene.prefabs->UsageCount() == 0);
}

} // namespace prefab_spawn_tests_file
