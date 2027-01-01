#include "../../../Runtime/AssetRuntime/Tests/ManagerTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <string.h>

#include <Core/Memory/UniquePtr.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabCookFlatten.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabResolve.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabSpawn.h>
#include <Serialization/Record.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 프리팹 spawn의 게임 형태(lease 길) 시험이다(Docs/Design/Prefab/09-Pf3Spawn.ko.md 12.5·12.9절
// PF3c): 장부가 원형 lease를 쥐어 상주가 spawn한 Actor 수명을 따르고, 캐시는 lease를 쥐지 않고
// Discard 통지로 항목을 버린다. 일괄 spawn은 인스턴스마다 결과를 채우고 hook 구간 실패는 그
// 인스턴스의 빈 결과다. 프리팹 쿠킹은 평탄화(PF8) 전까지 Unsupported라 시험이 PrefabAsset 쿠킹
// 패키지를 직접 쓴다(LoaderNode.cookedPackage).
using namespace rocks;
using world_fixture::PrefabHookActor;
using world_fixture::ReferenceProbeComponent;
using world_fixture::SaveActor;
using world_fixture::SubobjectActor;

namespace prefab_spawn_lease_tests_file {

using namespace rocks::asset_test;

namespace {

constexpr uint64 LeaseWorldContextKind = 0x50534c57ull;
constexpr uint64 LeasePackageContextHigh = 0x50534c50ull;
// 장면 id다: 프리팹 패키지와 프리팹 아닌 시험 에셋.
constexpr uint64 PrefabId = 1;
constexpr uint64 PlainId = 2;
// 프리팹을 중첩 하나로 둔 중첩만 prefab id·그 중첩 instanceGuid·고정 contentRevision 표지다.
constexpr uint64 HolderId = 3;
constexpr Guid HolderInstance{0x484f4c44ull, 1};
constexpr Guid HolderSecond{0x484f4c44ull, 2};
constexpr uint8 HolderRevisionMark = 0x48;
// holder까지 받은 lease 수다(프리팹·시험 에셋·holder).
constexpr usize HolderLeaseCount = 3;
// 원형 body bulk id다.
constexpr uint32 BodyBulkId = 1;
// 일괄 spawn 인스턴스 수와 hook으로 실패시킬 인스턴스(깨우기 순서 번호)다.
constexpr usize BatchCount = 3;
constexpr usize FailingInstance = 1;
// 일괄 결과의 인스턴스 x 간격(cm)이다.
constexpr double BatchSpacing = 100.0;
// 넓은 원형(노드 MaxPrefabNodes개)의 묶음 하나 인스턴스 수와, 묶음 둘로 나뉘는 인스턴스 수다.
constexpr usize WidePerChunk = MaxPrefabInstanceNodes / MaxPrefabNodes;
constexpr usize WideInstances = WidePerChunk + 1;
// 넓은 원형 Component NodeGuid의 상위 값이다.
constexpr uint64 WideNodeGuidHigh = 0x57494445ull;
// 넓은 원형 인스턴스에 더하는 추가 루트의 NodeGuid다(WideNodeGuidHigh 순번과 겹치지 않는다).
constexpr Guid AddedRootNode{0x41444452ull, 1};

// 원형 Actor 종류다(Subobject는 root가 있는 SubobjectActor, Wide는 PrefabHookActor 하나와
// Component로 노드 MaxPrefabNodes개를 채운 원형).
enum class Authored : uint8 {
    Save,
    Hook,
    Subobject,
    Wide
};

// 넓은 원형의 Component NodeGuid를 순번으로 준다(노드마다 한 번 불린다).
Result<Guid> NextNodeGuid(ObjectHandle, void* user) noexcept {
    auto* next = static_cast<uint64*>(user);
    return Result<Guid>::Success(Guid{WideNodeGuidHigh, ++*next});
}

// env 타입으로 원형 World(source)·대상 World를 띄우고, 원형 하나의 PrefabAsset 쿠킹 패키지를 써서
// AssetManager에 올린다(편집기 구성 — 시험 실행 파일은 EditorOnly 필드가 있다).
struct LeaseScene {
    explicit LeaseScene(AssetEnv& sceneEnv) noexcept
        : env(sceneEnv), rig(sceneEnv), encoded(sceneEnv.allocator), package(sceneEnv.allocator),
          ready(sceneEnv.allocator) {
    }

    ~LeaseScene() {
        PrefabHookActor::SetAwakeHook(nullptr, nullptr);
        prefabs.Reset();
        ready.leases.Clear();
        if (target.Get() != nullptr) {
            CHECK(target->Shutdown());
        }

        if (source.Get() != nullptr) {
            CHECK(source->Shutdown());
        }

        target.Reset();
        source.Reset();
        if (cache.Get() != nullptr) {
            cache->Clear();
        }

        cache.Reset();
    }

    UniquePtr<World> MakeWorld(const char* name, uint64 context,
                               WorldKind kind = WorldKind::Game) noexcept {
        WorldDesc desc;
        desc.name = name;
        desc.kind = kind;
        desc.context = {LeaseWorldContextKind, context};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return UniquePtr<World>();
        }

        return Move(made.Value());
    }

    // 원형(roots Actor actorCount개)을 인코딩하고 쿠킹 패키지를 쓴다.
    bool Encode(Authored kind, usize actorCount) noexcept {
        source = MakeWorld("PrefabLeaseSource", 1);
        if (source.Get() == nullptr) {
            return false;
        }

        auto level = source->CreateLevel("Prefab");
        if (!level) {
            return false;
        }

        ObjectHandle roots[BatchCount];
        if (actorCount > BatchCount) {
            return false;
        }

        for (usize index = 0; index < actorCount; ++index) {
            SpawnParams params;
            params.level = level.Value();
            const bool hook = kind == Authored::Hook || kind == Authored::Wide;
            auto actor = hook                          ? source->SpawnActor<PrefabHookActor>(params)
                         : kind == Authored::Subobject ? source->SpawnActor<SubobjectActor>(params)
                                                       : source->SpawnActor<SaveActor>(params);
            if (!actor) {
                return false;
            }

            if (kind == Authored::Wide) {
                for (uint32 node = 1; node < MaxPrefabNodes; ++node) {
                    if (!source->AddComponent<ReferenceProbeComponent>(actor.Value())) {
                        return false;
                    }
                }
            }

            roots[index] = actor.Value();
        }

        uint64 nextNode = 0;
        const PrefabNodeGuids guids{&NextNodeGuid, &nextNode};
        if (!EncodePrefabBody(env.allocator, source->Objects(), env.types, source->Access(),
                              Span<const ObjectHandle>(roots, actorCount), guids, encoded)) {
            return false;
        }

        return WritePackage();
    }

    // 편집기 원형(encoded — Editor 구성)의 해석 입력이다.
    UniquePtr<PrefabArchetypeInput> EditorInput() noexcept {
        auto made = UniquePtr<PrefabArchetypeInput>::TryMake(env.allocator, env.allocator);
        if (!made) {
            return {};
        }

        PrefabArchetypeInput& input = *made.Value();
        input.asset = FixedId(PrefabId);
        input.contentRevision =
            ComputePrefabContentRevision(encoded.bytes.View(), encoded.nodeInfo.View());
        input.objectCount = encoded.description.objectCount;
        if (!input.body.TryAppend(encoded.bytes.View()) ||
            !input.nodeInfo.TryAppend(encoded.nodeInfo.View()) ||
            !input.bodyTypes.TryAppend(encoded.description.types.View()) ||
            !input.bodySubobjects.TryAppend(encoded.description.subobjects.View())) {
            return {};
        }

        auto key = ComputePrefabResolvedRevision(env.allocator, env.types,
                                                 ClassDefaultsConfiguration::Editor,
                                                 MakePrefabResolveKeyInputOf(input));
        if (!key) {
            return {};
        }

        input.resolvedRevision = key.Value();
        return Move(made.Value());
    }

    static PrefabResolveKeyInput
    MakePrefabResolveKeyInputOf(const PrefabArchetypeInput& input) noexcept {
        return PrefabResolveKeyInput{input.contentRevision, input.objectCount,
                                     input.bodyTypes.View(), input.bodySubobjects.View()};
    }

    // 편집기 입력(entries[0]이 뿌리)을 Editor 구성으로 펼치고 쿠커와 같은 길(CookPrefabArchetype —
    // Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C5)로 평탄화한다. 쿠킹 키는 편집기 뿌리 키로
    // 만든다(시험 — 쿠커는 Cooked 구성 걷기 키를 쓴다).
    SharedPtr<const PrefabArchetype> Flatten(PrefabResolveInput&& input) noexcept {
        if (input.entries.IsEmpty()) {
            return {};
        }

        const ContentHash revision =
            MakePrefabCookedRevision(input.entries[0].key, PrefabCookFlattenVersion);
        PrefabResolveOutput resolved(env.allocator);
        AssetDiagnostic failure;
        if (!ResolvePrefabResolveInput(env.allocator, env.types, ClassDefaultsConfiguration::Editor,
                                       Move(input), resolved, &failure)) {
            return {};
        }

        PrefabCookedArchetype cooked(env.allocator);
        if (!CookPrefabArchetype(env.allocator, env.types, &env.names, *resolved.root, revision,
                                 cooked, &failure)) {
            return {};
        }

        return Move(cooked.archetype);
    }

    // 쿠킹 원형 archetype으로 id의 PrefabAsset 쿠킹 패키지 byte를 out에 쓴다(쿠커와 같은 칸 —
    // MakePrefabCookedFields, 본문은 패키지 안 bulk).
    bool WriteCooked(uint64 id, const PrefabArchetype& archetype, Array<uint8>& out) noexcept {
        RegistryOptions options;
        options.names = &env.names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto registry =
            UniquePtr<ObjectRegistry>::TryMake(env.allocator, env.allocator, env.types,
                                               ContextId{LeasePackageContextHigh, id}, options);
        if (!registry) {
            return false;
        }

        ObjectRegistry& objects = *registry.Value();
        auto made = NewPackage(objects, objects.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!made) {
            return false;
        }

        const ObjectHandle asset =
            Make<PrefabAsset>(objects, GeneratedType<PrefabAsset>::Id(), made.Value().Handle(), "");
        PrefabAsset* prefab = Pointer<PrefabAsset>(objects, asset);
        PrefabCookedFields fields(env.allocator);
        if (prefab == nullptr || !MakePrefabCookedFields(archetype, fields)) {
            return false;
        }

        // 본문은 부분 그래프 byte를 이은 것이다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md
        // 16.38.1절 E6).
        TestBulkSource bulk;
        if (!fields.body.IsEmpty()) {
            prefab->body = bulk.Add(BodyBulkId, fields.body.View(), PackageBulkPlacement::Package);
        }

        prefab->objectCount = fields.objectCount;
        prefab->nodeInfo = Move(fields.nodeInfo);
        prefab->bodyTypes = Move(fields.bodyTypes);
        prefab->bodySubobjects = Move(fields.bodySubobjects);
        prefab->cookedRevision = fields.cookedRevision;
        prefab->cookedPaths = Move(fields.cookedPaths);
        prefab->cookedNodePaths = Move(fields.cookedNodePaths);
        prefab->cookedAliases = Move(fields.cookedAliases);
        prefab->cookedPathAliases = Move(fields.cookedPathAliases);
        prefab->cookedGraphs = Move(fields.cookedGraphs);
        PackageWriteOptions write = CookedOptions();
        write.bulkSource = &bulk;
        Array<uint8> bytes = Write(env.allocator, objects, made.Value().Handle(), write);
        return !bytes.IsEmpty() && out.TryAppend(bytes.View());
    }

    // encoded를 쿠커와 같은 길로 평탄화해 PrefabAsset 쿠킹 패키지 byte를 쓴다(따로 만든 Registry —
    // 장면 source Registry에는 같은 id의 시험 에셋 패키지가 생긴다).
    bool WritePackage() noexcept {
        PrefabResolveInput input(env.allocator);
        input.root = FixedId(PrefabId);
        input.names = &env.names;
        auto entry = EditorInput();
        if (entry.Get() == nullptr) {
            return false;
        }

        PrefabResolveEntry made;
        made.asset = entry->asset;
        made.key = entry->resolvedRevision;
        made.input = Move(entry);
        if (!input.entries.TryPushBack(Move(made))) {
            return false;
        }

        cooked = Flatten(Move(input));
        return cooked.Get() != nullptr && WriteCooked(PrefabId, *cooked, package);
    }

    // 본문 없이 프리팹(PrefabId)을 중첩 하나(HolderInstance)로 둔 holder를 쿠커와 같은 길로
    // 평탄화해 쿠킹 패키지 byte를 쓴다(게임은 사슬을 걷지 않는다 — 16.37.2절 C3).
    bool WriteHolderPackage() noexcept {
        auto holder = UniquePtr<PrefabArchetypeInput>::TryMake(env.allocator, env.allocator);
        auto inner = EditorInput();
        if (!holder || inner.Get() == nullptr) {
            return false;
        }

        PrefabArchetypeInput& outer = *holder.Value();
        outer.asset = FixedId(HolderId);
        // 저장을 흉내 낸 고정 contentRevision·키다(내용과 대조하지 않는다).
        outer.contentRevision.bytes[0] = HolderRevisionMark;
        outer.resolvedRevision.bytes[0] = HolderRevisionMark;
        PrefabPlacement placement(env.allocator);
        placement.instanceGuid = HolderInstance;
        placement.transform = holderTransform;
        if (!placement.prefab.TryAssign(FixedId(PrefabId), StringView()) ||
            !outer.nested.TryPushBack(Move(placement))) {
            return false;
        }

        if (holderPair) {
            // 둘째 중첩은 항등 transform이다(root마다 frame이 다르다 — 15.27절 PF6d2).
            PrefabPlacement second(env.allocator);
            second.instanceGuid = HolderSecond;
            if (!second.prefab.TryAssign(FixedId(PrefabId), StringView()) ||
                !outer.nested.TryPushBack(Move(second))) {
                return false;
            }
        }

        PrefabResolveInput input(env.allocator);
        input.root = FixedId(HolderId);
        input.names = &env.names;
        PrefabResolveEntry first;
        first.asset = outer.asset;
        first.key = outer.resolvedRevision;
        first.input = Move(holder.Value());
        PrefabResolveEntry second;
        second.asset = inner->asset;
        second.key = inner->resolvedRevision;
        second.input = Move(inner);
        if (!input.entries.TryPushBack(Move(first)) || !input.entries.TryPushBack(Move(second))) {
            return false;
        }

        SharedPtr<const PrefabArchetype> flattened = Flatten(Move(input));
        return flattened.Get() != nullptr && WriteCooked(HolderId, *flattened, holderPackage);
    }

    // 장면을 쿠킹·시작하고 에셋 lease를 받아(ready.leases 0 프리팹, 1 시험 에셋, holder면 2 중첩
    // holder) PrefabWorld를 만든다(캐시 Discard 통지를 건다).
    bool Start(Authored kind = Authored::Save, usize actorCount = 1, bool holder = false) noexcept {
        registered = RegisterWorldTypes(env.modules).IsOk() &&
                     RegisterPrefabTypes(env.modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(env.modules).IsOk();
        if (!registered || !Encode(kind, actorCount) || (holder && !WriteHolderPackage())) {
            return false;
        }

        rig.scene.Add(PrefabId).cookedPackage = package.View();
        rig.scene.Add(PlainId);
        if (holder) {
            rig.scene.Add(HolderId).cookedPackage = holderPackage.View();
        }

        if (!rig.Cook() || !rig.Start()) {
            return false;
        }

        LoadTicket prefabTicket = rig.Request(PrefabId);
        if (!rig.manager->OnReady(prefabTicket, TaskLane::Game,
                                  RecordReady(env.allocator, ready))) {
            return false;
        }

        if (!rig.Settle()) {
            return false;
        }

        LoadTicket plainTicket = rig.Request(PlainId);
        if (!rig.manager->OnReady(plainTicket, TaskLane::Game, RecordReady(env.allocator, ready)) ||
            !rig.Settle() || ready.leases.Size() != 2) {
            return false;
        }

        if (holder) {
            LoadTicket holderTicket = rig.Request(HolderId);
            if (!rig.manager->OnReady(holderTicket, TaskLane::Game,
                                      RecordReady(env.allocator, ready)) ||
                !rig.Settle() || ready.leases.Size() != HolderLeaseCount) {
                return false;
            }
        }

        auto made = UniquePtr<PrefabArchetypeCache>::TryMake(env.allocator, env.allocator);
        if (!made || !made.Value()->AttachDiscardObserver(*rig.manager)) {
            return false;
        }

        cache = Move(made.Value());
        target = MakeWorld("PrefabLeaseTarget", 2, targetKind);
        if (target.Get() == nullptr) {
            return false;
        }

        PrefabWorldDesc desc;
        desc.world = target.Get();
        desc.cache = cache.Get();
        desc.assets = rig.manager.Get();
        // 쿠킹 패키지는 Cooked 구성으로만 해석한다(16.37.2절 C2).
        desc.configuration = ClassDefaultsConfiguration::Cooked;
        auto world = PrefabWorld::Create(env.allocator, desc);
        if (!world) {
            return false;
        }

        prefabs = Move(world.Value());
        return true;
    }

    // 쿠킹 패키지에 쓴 원형(lease 없이 — 같은 AssetId·같은 키라 장부 항목을 함께 쓴다)이다.
    SharedPtr<const PrefabArchetype> Resolve() noexcept {
        return cooked;
    }

    const AssetLease& PrefabLease() const noexcept {
        return ready.leases[0];
    }

    SpawnPrefabParams Params() noexcept {
        SpawnPrefabParams params;
        params.level = target->PersistentLevel();
        return params;
    }

    bool Frame() noexcept {
        return target->Tick(1.0 / 60.0).IsOk();
    }

    AssetEnv& env;
    ManagerRig rig;
    PrefabBodyEncodeResult encoded;
    // 쿠커와 같은 길로 평탄화한 프리팹 원형이다(쿠킹 패키지 칸의 원천).
    SharedPtr<const PrefabArchetype> cooked;
    Array<uint8> package;
    Array<uint8> holderPackage{env.allocator};
    // holder 중첩 HolderInstance의 transform과 둘째 중첩(HolderSecond, 항등) 여부다(Start 전에
    // 둔다).
    Transform holderTransform;
    bool holderPair = false;
    // 대상 World 종류다(Start 전에 둔다 — 추적 항목 떼기는 편집 World가 필요하다).
    WorldKind targetKind = WorldKind::Game;
    ReadyRecord ready;
    bool registered = false;
    UniquePtr<World> source;
    UniquePtr<World> target;
    UniquePtr<PrefabArchetypeCache> cache;
    UniquePtr<PrefabWorld> prefabs;
};

} // namespace

// 장부 lease: spawn한 Actor가 살아 있는 동안 장부가 원형 lease를 쥐어 호출자 lease를 놓아도 단위가
// 남는다. 캐시는 lease를 쥐지 않는다. 마지막 Actor가 레코드에서 지워지면 장부가 lease를 반납하고
// 다음 Pump가 단위를 Discard하며 통지가 캐시 항목을 버린다.
TEST(SpawnPrefab_LeaseReleasedWhenLastActorDies) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LeaseScene scene(env);
    REQUIRE(scene.Start());
    auto first = SpawnPrefab(*scene.prefabs, scene.PrefabLease(), scene.Params());
    auto second = SpawnPrefab(*scene.prefabs, scene.PrefabLease(), scene.Params());
    REQUIRE(first && second);
    CHECK(scene.prefabs->HoldsLease(FixedId(PrefabId)));
    CHECK(scene.prefabs->LiveActors(FixedId(PrefabId)) == 2);
    CHECK(scene.cache->Size() == 1);

    // 호출자 lease를 놓아도 장부 lease가 단위를 붙잡는다.
    scene.ready.leases.Clear();
    REQUIRE(scene.rig.Pump());
    REQUIRE(scene.rig.UnitOf(PrefabId).found);
    CHECK(scene.cache->Size() == 1);

    REQUIRE(scene.target->DestroyActor(first.Value().actors[0]));
    REQUIRE(scene.Frame());
    REQUIRE(scene.rig.Pump());
    REQUIRE(scene.rig.UnitOf(PrefabId).found);
    CHECK(scene.prefabs->LiveActors(FixedId(PrefabId)) == 1);

    REQUIRE(scene.target->DestroyActor(second.Value().actors[0]));
    REQUIRE(scene.Frame());
    CHECK(scene.prefabs->UsageCount() == 0);
    CHECK(!scene.prefabs->HoldsLease(FixedId(PrefabId)));
    REQUIRE(scene.rig.Pump());
    CHECK(!scene.rig.UnitOf(PrefabId).found);
    CHECK(scene.cache->Size() == 0);
}

// PrefabWorld를 Actor보다 먼저 없애면 장부가 쥔 lease를 반납한다(단위가 Discard된다).
TEST(PrefabWorld_DestroyedBeforeActorsReleasesLeases) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LeaseScene scene(env);
    REQUIRE(scene.Start());
    auto spawned = SpawnPrefab(*scene.prefabs, scene.PrefabLease(), scene.Params());
    REQUIRE(spawned);
    scene.ready.leases.Clear();
    REQUIRE(scene.rig.Pump());
    REQUIRE(scene.rig.UnitOf(PrefabId).found);
    scene.prefabs.Reset();
    CHECK(scene.target->GetActorLedgerEntry(spawned.Value().actors[0]) == 0);
    REQUIRE(scene.rig.Pump());
    CHECK(!scene.rig.UnitOf(PrefabId).found);
    CHECK(scene.target->GetActorState(spawned.Value().actors[0]).IsOk());
}

// 대표 에셋이 PrefabAsset이 아닌 lease는 TypeMismatch이고 아무것도 남기지 않는다.
TEST(SpawnPrefab_NonPrefabLeaseTypeMismatch) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LeaseScene scene(env);
    REQUIRE(scene.Start());
    AssetDiagnostic failure;
    auto spawned = SpawnPrefab(*scene.prefabs, scene.ready.leases[1], scene.Params(), &failure);
    CHECK(spawned.Error() == ErrorCode::TypeMismatch);
    CHECK(failure.error == ErrorCode::TypeMismatch);
    CHECK(failure.asset == FixedId(PlainId));
    CHECK(scene.prefabs->UsageCount() == 0);
    CHECK(scene.cache->Size() == 0);

    Array<PrefabSpawnResult> out(env.allocator);
    const SpawnPrefabParams params[] = {scene.Params()};
    CHECK(SpawnPrefabBatch(*scene.prefabs, scene.ready.leases[1], params, out).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(out.IsEmpty());
}

// 일괄 spawn: 인스턴스마다 결과(그 Transform·서로 다른 인스턴스 Guid)를 인스턴스 순서로 채운다.
// instanceGuid가 겹치면 아무것도 만들지 않고 InvalidArgument, 빈 인자는 성공·빈 out이다.
TEST(SpawnPrefabBatch_SpawnsEachInstance) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LeaseScene scene(env);
    REQUIRE(scene.Start(Authored::Subobject));
    SpawnPrefabParams params[BatchCount];
    for (usize index = 0; index < BatchCount; ++index) {
        params[index] = scene.Params();
        params[index].transform.translation =
            Vec3d(BatchSpacing * static_cast<double>(index), 0.0, 0.0);
    }

    Array<PrefabSpawnResult> out(env.allocator);
    REQUIRE(SpawnPrefabBatch(*scene.prefabs, scene.PrefabLease(), params, out));
    REQUIRE(out.Size() == BatchCount);
    for (usize index = 0; index < BatchCount; ++index) {
        REQUIRE(out[index].actors.Size() == 1);
        CHECK(out[index].instanceGuid != Guid{});
        for (usize other = 0; other < index; ++other) {
            CHECK(out[index].instanceGuid != out[other].instanceGuid);
        }

        auto root = scene.target->With<Actor>(
            out[index].actors[0], [](Actor& actor) noexcept { return actor.RootComponent(); });
        REQUIRE(root);
        auto location =
            scene.target->With<SceneComponent>(root.Value(), [&](SceneComponent& value) {
                auto world = value.TryWorldTransform();
                return world && world.Value().translation == params[index].transform.translation;
            });
        REQUIRE(location);
        CHECK(location.Value());
    }

    CHECK(scene.prefabs->LiveActors(FixedId(PrefabId)) == BatchCount);
    CHECK(scene.prefabs->UsageCount() == 1);

    SpawnPrefabParams twins[2] = {scene.Params(), scene.Params()};
    twins[0].instanceGuid = Guid{0x5457494e, 1};
    twins[1].instanceGuid = twins[0].instanceGuid;
    CHECK(SpawnPrefabBatch(*scene.prefabs, scene.PrefabLease(), twins, out).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(out.IsEmpty());
    CHECK(SpawnPrefabBatch(*scene.prefabs, scene.PrefabLease(), {}, out));
    CHECK(out.IsEmpty());
    CHECK(scene.prefabs->LiveActors(FixedId(PrefabId)) == BatchCount);
}

namespace {

// override 일괄 시험 값이다(SaveActor score).
constexpr int64 SharedScore = 7;
constexpr int64 OtherScore = 9;
constexpr uint32 OverrideI64Wire = static_cast<uint32>(WireType::I64);
constexpr uint32 OverrideRecordWire = static_cast<uint32>(WireType::Record);

// 실효 이름(도구 이름, 없으면 C++ 이름)이 name인 필드 ID다(없으면 시험 실패).
Guid SaveFieldOf(Span<const FieldSchema> fields, StringView name) noexcept {
    for (const FieldSchema& field : fields) {
        const Span<const char> effective = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(effective.Data(), effective.Size()) == name) {
            return field.id;
        }
    }

    CHECK(false);
    return Guid{};
}

// archetype 원형 노드 주소를 두고 SaveActor 노드에 값 항목 하나를 둔 집합을 만든다(field·wire·
// payload). 원형 노드는 SaveActor 하나다.
bool MakeSaveOverride(const PrefabArchetype& archetype, Guid field, uint32 wire, int64 score,
                      PrefabOverrideSet& out) noexcept {
    for (const PrefabNodeInfo& info : archetype.NodeInfo()) {
        PrefabNodeAddress address(out.addresses.GetAllocator());
        address.node = info.node;
        if (!out.addresses.TryPushBack(Move(address))) {
            return false;
        }
    }

    out.archetypeNodes = static_cast<uint32>(out.addresses.Size());
    PrefabValueOverride value(out.values.GetAllocator());
    value.address = 1;
    value.wireType = wire;
    const uint64 bits = static_cast<uint64>(score);
    for (uint32 shift = 0; shift < 64 && wire == OverrideI64Wire; shift += 8) {
        if (!value.payload.TryPushBack(static_cast<uint8>(bits >> shift))) {
            return false;
        }
    }

    const PrefabTypeVersion version{GeneratedType<SaveActor>::Id(),
                                    GeneratedType<SaveActor>::Schema().version};
    return value.path.TryPushBack(field) && out.values.TryPushBack(Move(value)) &&
           out.typeVersions.TryPushBack(version);
}

} // namespace

// 일괄 spawn의 인스턴스마다 자기 override 집합을 쓴다(같은 포인터는 대응 하나를 나눈다 — 13.6절
// 1). 규칙 위반 집합이 하나라도 있으면 그 묶음이 실패하고(PathInvalid) 아무것도 남지 않는다.
TEST(PrefabOverride_BatchPerInstanceSets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LeaseScene scene(env);
    REQUIRE(scene.Start(Authored::Save));
    auto archetype = scene.Resolve();
    REQUIRE(archetype);
    REQUIRE(archetype->NodeInfo().Size() == 1);
    const Span<const FieldSchema> saveFields = GeneratedType<SaveActor>::Schema().fields;
    const Guid score = SaveFieldOf(saveFields, "score");
    PrefabOverrideSet shared(env.allocator);
    PrefabOverrideSet other(env.allocator);
    PrefabOverrideSet invalid(env.allocator);
    REQUIRE(MakeSaveOverride(*archetype, score, OverrideI64Wire, SharedScore, shared));
    REQUIRE(MakeSaveOverride(*archetype, score, OverrideI64Wire, OtherScore, other));
    REQUIRE(MakeSaveOverride(*archetype,
                             SaveFieldOf(GeneratedType<Actor>::Schema().fields, "entityGuid"),
                             OverrideRecordWire, 0, invalid));
    Array<PrefabOverrideIssue> issues[BatchCount] = {Array<PrefabOverrideIssue>(env.allocator),
                                                     Array<PrefabOverrideIssue>(env.allocator),
                                                     Array<PrefabOverrideIssue>(env.allocator)};
    SpawnPrefabParams params[BatchCount];
    const PrefabOverrideSet* const sets[BatchCount] = {&shared, &shared, &other};
    const int64 expected[BatchCount] = {SharedScore, SharedScore, OtherScore};
    for (usize index = 0; index < BatchCount; ++index) {
        params[index] = scene.Params();
        params[index].overrides = sets[index];
        params[index].issues = &issues[index];
    }

    Array<PrefabSpawnResult> out(env.allocator);
    REQUIRE(SpawnPrefabBatch(*scene.prefabs, scene.PrefabLease(), params, out));
    REQUIRE(out.Size() == BatchCount);
    for (usize index = 0; index < BatchCount; ++index) {
        REQUIRE(out[index].actors.Size() == 1);
        CHECK(issues[index].IsEmpty());
        auto read = scene.target->With<SaveActor>(
            out[index].actors[0], [](SaveActor& value) noexcept { return value.score; });
        CHECK(read && read.Value() == expected[index]);
    }

    // 둘째 인스턴스의 집합이 규칙 위반이다 — 묶음 전체가 실패하고 장부·목록은 그대로다.
    const usize live = scene.prefabs->LiveActors(FixedId(PrefabId));
    params[1].overrides = &invalid;
    AssetDiagnostic failure;
    auto failed = SpawnPrefabBatch(*scene.prefabs, scene.PrefabLease(), params, out, &failure);
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::PrefabOverridePathInvalid);
    CHECK(out.IsEmpty());
    CHECK(scene.prefabs->LiveActors(FixedId(PrefabId)) == live);
}

namespace {

// 원형에 없는 노드의 NodeGuid다(고아 값 항목 대상).
constexpr Guid VanishedBatchNode{0x42415443ull, 1};

// set 원형 부분 끝에 원형에 없는 주소를 넣고 그 주소에 score 값 항목을 더한다(고아).
bool AddOrphanScore(PrefabOverrideSet& set, Guid score) noexcept {
    PrefabNodeAddress address(set.addresses.GetAllocator());
    address.node = VanishedBatchNode;
    if (!set.addresses.TryPushBack(Move(address))) {
        return false;
    }

    set.archetypeNodes = static_cast<uint32>(set.addresses.Size());
    PrefabValueOverride value(set.values.GetAllocator());
    value.address = set.archetypeNodes;
    value.wireType = OverrideI64Wire;
    return value.path.TryPushBack(score) && value.payload.TryAppend(set.values[0].payload.View()) &&
           set.values.TryPushBack(Move(value));
}

} // namespace

// lease 묶음 spawn은 쿠킹 패키지라 Cooked 구성뿐이다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절
// C2): 검토·고아 항목이 있는 인스턴스가 하나라도 있으면 묶음 전체가 그 진단으로 실패하고
// 장부·목록은 그대로다. 깨끗한 집합만이면 추적 인스턴스마다 unapplied 표가 빈다(unapplied 추적은
// Editor 구성의 SpawnPrefabArchetype 몫 — 16.6절 PF7a1).
TEST(PrefabRebase_CookedBatchRejectsUnapplied) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LeaseScene scene(env);
    REQUIRE(scene.Start(Authored::Save));
    auto archetype = scene.Resolve();
    REQUIRE(archetype);
    const Guid score = SaveFieldOf(GeneratedType<SaveActor>::Schema().fields, "score");
    PrefabOverrideSet clean(env.allocator);
    PrefabOverrideSet review(env.allocator);
    PrefabOverrideSet orphan(env.allocator);
    REQUIRE(MakeSaveOverride(*archetype, score, OverrideI64Wire, SharedScore, clean));
    REQUIRE(MakeSaveOverride(*archetype, score, OverrideI64Wire, OtherScore, review));
    REQUIRE(MakeSaveOverride(*archetype, score, OverrideI64Wire, SharedScore, orphan));
    ++review.typeVersions[0].version;
    REQUIRE(AddOrphanScore(orphan, score));
    REQUIRE(ValidatePrefabOverrideSet(env.allocator, orphan, PrefabOverrideSource::Caller));
    SpawnPrefabParams params[BatchCount];
    for (usize index = 0; index < BatchCount; ++index) {
        params[index] = scene.Params();
        params[index].overrides = &clean;
        params[index].tracked = true;
        params[index].instanceGuid = Guid{0x42415449ull, index + 1};
    }

    Array<PrefabSpawnResult> out(env.allocator);
    const usize live = scene.prefabs->LiveActors(FixedId(PrefabId));
    const PrefabOverrideSet* const rejected[] = {&review, &orphan};
    const AssetDiagnosticCode codes[] = {AssetDiagnosticCode::PrefabOverrideNeedsReview,
                                         AssetDiagnosticCode::PrefabOverrideOrphaned};
    for (usize index = 0; index < 2; ++index) {
        params[1].overrides = rejected[index];
        AssetDiagnostic failure;
        auto failed = SpawnPrefabBatch(*scene.prefabs, scene.PrefabLease(), params, out, &failure);
        CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.code == codes[index]);
        CHECK(out.IsEmpty());
        CHECK(scene.prefabs->LiveActors(FixedId(PrefabId)) == live);
    }

    // 낡은 항목을 받겠다고 한 인스턴스는 그 항목만 빼고 진단과 함께 만든다(16.45.16절 Tryout).
    for (usize index = 0; index < 2; ++index) {
        SpawnPrefabParams accepting = scene.Params();
        Array<PrefabOverrideIssue> issues(env.allocator);
        accepting.overrides = rejected[index];
        accepting.issues = &issues;
        accepting.acceptStaleOverrides = true;
        REQUIRE(SpawnPrefab(*scene.prefabs, scene.PrefabLease(), accepting));
        REQUIRE(!issues.IsEmpty());
        CHECK(issues[0].code == codes[index]);
    }

    params[1].overrides = &clean;
    REQUIRE(SpawnPrefabBatch(*scene.prefabs, scene.PrefabLease(), params, out));
    REQUIRE(out.Size() == BatchCount);
    for (usize index = 0; index < BatchCount; ++index) {
        const PrefabInstanceRecord* record = scene.prefabs->FindInstance(out[index].instance);
        REQUIRE(record != nullptr);
        CHECK(record->unapplied.IsEmpty());
    }
}

namespace {

// 깨우기 순서 번호가 failing인 Actor만 실패시킨다.
struct FailOne {
    usize calls = 0;
    usize failing = 0;
};

void FailOneAwake(PrefabHookActor& actor, void* user) noexcept {
    auto* state = static_cast<FailOne*>(user);
    if (state->calls++ == state->failing) {
        actor.failAwake = true;
    }
}

} // namespace

// 일괄 spawn에서 한 인스턴스의 hook 구간이 실패하면 그 결과만 빈 actors이고(오류 아님) 나머지
// 인스턴스는 남는다. 실패한 인스턴스의 Actor는 레코드 제거 통지로 장부 계수에서 빠진다.
TEST(SpawnPrefabBatch_HookFailureEmptiesThatInstance) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LeaseScene scene(env);
    REQUIRE(scene.Start(Authored::Hook));
    FailOne state;
    state.failing = FailingInstance;
    PrefabHookActor::SetAwakeHook(&FailOneAwake, &state);
    const SpawnPrefabParams params[BatchCount] = {scene.Params(), scene.Params(), scene.Params()};
    Array<PrefabSpawnResult> out(env.allocator);
    REQUIRE(SpawnPrefabBatch(*scene.prefabs, scene.PrefabLease(), params, out));
    PrefabHookActor::SetAwakeHook(nullptr, nullptr);
    CHECK(state.calls == BatchCount);
    REQUIRE(out.Size() == BatchCount);
    for (usize index = 0; index < BatchCount; ++index) {
        CHECK(out[index].actors.Size() == (index == FailingInstance ? 0u : 1u));
    }

    REQUIRE(scene.Frame());
    CHECK(scene.prefabs->LiveActors(FixedId(PrefabId)) == BatchCount - 1);
}

// 일괄 spawn의 추적·비추적 섞임(Docs/Design/Prefab 14.5절): 추적 인스턴스만 항목을 남기고, hook
// 구간이 실패한 추적 인스턴스는 결과 id가 무효이며 Actor 정리가 항목을 지운다.
TEST(PrefabInstance_BatchTrackedAndHookFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LeaseScene scene(env);
    REQUIRE(scene.Start(Authored::Hook));
    FailOne state;
    state.failing = FailingInstance;
    PrefabHookActor::SetAwakeHook(&FailOneAwake, &state);
    SpawnPrefabParams params[BatchCount] = {scene.Params(), scene.Params(), scene.Params()};
    for (usize index = 1; index < BatchCount; ++index) {
        params[index].tracked = true;
    }

    Array<PrefabSpawnResult> out(env.allocator);
    REQUIRE(SpawnPrefabBatch(*scene.prefabs, scene.PrefabLease(), params, out));
    PrefabHookActor::SetAwakeHook(nullptr, nullptr);
    REQUIRE(out.Size() == BatchCount);
    CHECK(!out[0].instance.IsValid());
    CHECK(!out[FailingInstance].instance.IsValid());
    const PrefabInstanceId kept = out[BatchCount - 1].instance;
    CHECK(kept.IsValid());
    REQUIRE(scene.Frame());
    CHECK(scene.prefabs->InstanceCount() == 1);
    CHECK(!scene.prefabs->FindInstanceByGuid(out[FailingInstance].instanceGuid).IsValid());
    CHECK(!scene.prefabs->FindInstanceByGuid(out[0].instanceGuid).IsValid());
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(kept);
    REQUIRE(record != nullptr);
    CHECK(record->instanceGuid == out[BatchCount - 1].instanceGuid);
    CHECK(record->liveActors == 1);
    REQUIRE(record->actors.Size() == 1);
    CHECK(record->actors[0] == out[BatchCount - 1].actors[0]);
    CHECK(scene.prefabs->InstanceOf(out[BatchCount - 1].actors[0]) == kept);
    CHECK(!scene.prefabs->InstanceOf(out[0].actors[0]).IsValid());
}

namespace {

// archetype의 원형 루트 중 removed(Roots() 위치)를 지우는 삭제만 있는 집합이다.
bool MakeRemovalSet(const PrefabArchetype& archetype, Span<const usize> removed,
                    PrefabOverrideSet& out) noexcept {
    for (const PrefabNodeInfo& info : archetype.NodeInfo()) {
        PrefabNodeAddress address(out.addresses.GetAllocator());
        address.node = info.node;
        if (!out.addresses.TryPushBack(Move(address))) {
            return false;
        }
    }

    out.archetypeNodes = static_cast<uint32>(out.addresses.Size());
    for (const usize root : removed) {
        if (!out.removed.TryPushBack(archetype.Roots()[root] + 1)) {
            return false;
        }
    }

    out.removed.Sort([](uint32 left, uint32 right) noexcept { return left < right; });
    return true;
}

} // namespace

// 일괄 spawn의 인스턴스마다 삭제 집합이 달라 실효 루트 수가 다르다(13.6.2절 — 2·1·3개). 둘째
// 인스턴스의 hook 구간이 실패해도 결과·Entity ID·장부 계수는 인스턴스마다 자기 루트로 센다.
TEST(PrefabOverride_BatchPerInstanceRemovals) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LeaseScene scene(env);
    REQUIRE(scene.Start(Authored::Hook, BatchCount));
    auto archetype = scene.Resolve();
    REQUIRE(archetype);
    REQUIRE(archetype->Roots().Size() == BatchCount);
    const usize firstRemoved[] = {0};
    const usize twoRemoved[] = {1, 2};
    PrefabOverrideSet first(env.allocator);
    PrefabOverrideSet second(env.allocator);
    REQUIRE(MakeRemovalSet(*archetype, firstRemoved, first));
    REQUIRE(MakeRemovalSet(*archetype, twoRemoved, second));
    const PrefabOverrideSet* const sets[BatchCount] = {&first, &second, nullptr};
    const usize expected[BatchCount] = {BatchCount - 1, 0, BatchCount};
    SpawnPrefabParams params[BatchCount];
    for (usize index = 0; index < BatchCount; ++index) {
        params[index] = scene.Params();
        params[index].overrides = sets[index];
    }

    // 깨우기 순서는 인스턴스 순서다 — 첫 인스턴스의 Actor 둘 다음이 둘째 인스턴스의 Actor다.
    FailOne state;
    state.failing = BatchCount - 1;
    PrefabHookActor::SetAwakeHook(&FailOneAwake, &state);
    Array<PrefabSpawnResult> out(env.allocator);
    const bool spawned = SpawnPrefabBatch(*scene.prefabs, scene.PrefabLease(), params, out).IsOk();
    PrefabHookActor::SetAwakeHook(nullptr, nullptr);
    REQUIRE(spawned);
    REQUIRE(out.Size() == BatchCount);
    for (usize index = 0; index < BatchCount; ++index) {
        REQUIRE(out[index].actors.Size() == expected[index]);
        usize position = 0;
        for (usize root = 0; root < BatchCount && expected[index] != 0; ++root) {
            if (index == 0 && root == 0) {
                continue;
            }

            const Guid node = archetype->NodeInfo()[archetype->Roots()[root]].node;
            CHECK(scene.target->GetEntityId(out[index].actors[position]) ==
                  DerivePrefabEntityId(out[index].instanceGuid, node));
            ++position;
        }
    }

    REQUIRE(scene.Frame());
    CHECK(scene.prefabs->LiveActors(FixedId(PrefabId)) == BatchCount - 1 + BatchCount);
}

namespace {

// 넓은 원형 일괄 spawn의 hook 관찰이다: 첫 묶음·둘째 묶음의 첫 깨우기에서 장부 계수를 적고,
// destroyAt번째(1부터) 깨우기에서 owner를 파괴 요청한다(0이면 안 한다).
struct ChunkWatch {
    PrefabWorld* prefabs = nullptr;
    ObjectHandle owner;
    usize calls = 0;
    usize destroyAt = 0;
    uint32 liveAtFirst = 0;
    uint32 liveAtSecondChunk = 0;
};

void WatchChunks(PrefabHookActor&, void* user) noexcept {
    auto* watch = static_cast<ChunkWatch*>(user);
    ++watch->calls;
    const uint32 live = watch->prefabs->LiveActors(FixedId(PrefabId));
    if (watch->calls == 1) {
        watch->liveAtFirst = live;
    } else if (watch->calls == WidePerChunk + 1) {
        watch->liveAtSecondChunk = live;
    }

    if (watch->calls == watch->destroyAt) {
        CHECK(watch->prefabs->GetWorld().DestroyActor(watch->owner));
    }
}

} // namespace

// 묶음 나누기는 인스턴스 노드 수(원형 노드 + 추가 노드 — 13.6.3절)로 센다: 넓은 원형(노드 상한)
// 인스턴스마다 추가 루트 하나를 더하면 한 묶음에 WidePerChunk − 1개만 들어간다(첫 깨우기의 장부
// 계수 = 첫 묶음의 실효 루트 수). 생성 출처(14.4절): 추가 루트는 InstanceAdded, 원형 루트는 같은
// 트랜잭션에서 앞 인스턴스의 추가 노드 뒤에 만들어도 PrefabNode다.
TEST(PrefabOverride_BatchChunksCountAddedNodes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LeaseScene scene(env);
    REQUIRE(scene.Start(Authored::Wide));
    auto archetype = scene.Resolve();
    REQUIRE(archetype);
    PrefabOverrideSet set(env.allocator);
    for (const PrefabNodeInfo& info : archetype->NodeInfo()) {
        PrefabNodeAddress address(env.allocator);
        address.node = info.node;
        REQUIRE(set.addresses.TryPushBack(Move(address)));
    }

    set.archetypeNodes = static_cast<uint32>(set.addresses.Size());
    PrefabNodeAddress addedAddress(env.allocator);
    addedAddress.node = AddedRootNode;
    REQUIRE(set.addresses.TryPushBack(Move(addedAddress)));
    PrefabAddedNode added(env.allocator);
    added.type = GeneratedType<PrefabHookActor>::Id();
    REQUIRE(set.added.TryPushBack(Move(added)));
    Array<SpawnPrefabParams> params(env.allocator);
    for (usize index = 0; index < WidePerChunk; ++index) {
        SpawnPrefabParams param = scene.Params();
        param.overrides = &set;
        REQUIRE(params.TryPushBack(param));
    }

    ChunkWatch watch;
    watch.prefabs = scene.prefabs.Get();
    PrefabHookActor::SetAwakeHook(&WatchChunks, &watch);
    Array<PrefabSpawnResult> out(env.allocator);
    const bool spawned =
        SpawnPrefabBatch(*scene.prefabs, scene.PrefabLease(), params.View(), out).IsOk();
    PrefabHookActor::SetAwakeHook(nullptr, nullptr);
    REQUIRE(spawned);
    REQUIRE(out.Size() == WidePerChunk);
    CHECK(watch.calls == WidePerChunk * 2);
    CHECK(watch.liveAtFirst == (WidePerChunk - 1) * 2);
    World& world = scene.prefabs->GetWorld();
    auto origin = [&](ObjectHandle handle) noexcept {
        auto read = world.Objects().GetOrigin(world.Access(), handle);
        CHECK(read);
        return read ? read.Value() : ObjectOrigin::Default;
    };
    for (const PrefabSpawnResult& result : out) {
        REQUIRE(result.actors.Size() == 2);
        CHECK(origin(result.actors[0]) == ObjectOrigin::PrefabNode);
        CHECK(origin(result.actors[1]) == ObjectOrigin::InstanceAdded);
    }
}

// 묶음 나누기: 노드 합이 MaxPrefabInstanceNodes를 넘으면 묶음을 나눠 묶음마다 해석·Commit·편입한다
// (장부 계수는 묶음 전체를 편입 전에 올리므로 첫 깨우기에서 첫 묶음 크기만큼, 둘째 묶음 첫
// 깨우기에서 앞 묶음 + 둘째 묶음만큼이다). 첫 묶음 마지막 hook이 owner를 파괴하면 둘째 묶음의
// 편입이 실패해 앞 묶음 결과를 out에 둔 채 그 오류를 돌려준다(부분 성공).
TEST(SpawnPrefabBatch_HookInvalidatesLaterChunk) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LeaseScene scene(env);
    REQUIRE(scene.Start(Authored::Wide));
    auto owner = scene.target->SpawnActor<SaveActor>();
    REQUIRE(owner);
    Array<SpawnPrefabParams> params(env.allocator);
    for (usize index = 0; index < WideInstances; ++index) {
        SpawnPrefabParams param = scene.Params();
        param.owner = owner.Value();
        REQUIRE(params.TryPushBack(param));
    }

    ChunkWatch watch;
    watch.prefabs = scene.prefabs.Get();
    watch.owner = owner.Value();
    PrefabHookActor::SetAwakeHook(&WatchChunks, &watch);
    Array<PrefabSpawnResult> out(env.allocator);
    REQUIRE(SpawnPrefabBatch(*scene.prefabs, scene.PrefabLease(), params.View(), out));
    CHECK(watch.calls == WideInstances);
    CHECK(watch.liveAtFirst == WidePerChunk);
    CHECK(watch.liveAtSecondChunk == WideInstances);
    CHECK(out.Size() == WideInstances);
    for (const PrefabSpawnResult& result : out) {
        REQUIRE(result.actors.Size() == 1);
        REQUIRE(scene.target->DestroyActor(result.actors[0]));
    }

    REQUIRE(scene.Frame());
    CHECK(scene.prefabs->UsageCount() == 0);

    watch = ChunkWatch{};
    watch.prefabs = scene.prefabs.Get();
    watch.owner = owner.Value();
    watch.destroyAt = WidePerChunk;
    AssetDiagnostic failure;
    auto made = SpawnPrefabBatch(*scene.prefabs, scene.PrefabLease(), params.View(), out, &failure);
    PrefabHookActor::SetAwakeHook(nullptr, nullptr);
    CHECK(made.Error() == ErrorCode::Destroyed || made.Error() == ErrorCode::StaleHandle);
    CHECK(failure.error == made.Error());
    CHECK(watch.calls == WidePerChunk);
    REQUIRE(out.Size() == WidePerChunk);
    for (const PrefabSpawnResult& result : out) {
        CHECK(result.actors.Size() == 1);
    }

    REQUIRE(scene.Frame());
    CHECK(scene.prefabs->LiveActors(FixedId(PrefabId)) == WidePerChunk);
}

// lease 없는 spawn(SpawnPrefabArchetype)이 먼저 만든 장부 항목에 lease spawn이 오면 그 lease 사본을
// 채운다: 호출자 lease를 놓아도 상주가 남고, 두 길로 spawn한 Actor가 모두 사라지면 반납한다.
TEST(SpawnPrefab_FillsLeaseOfArchetypeEntry) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LeaseScene scene(env);
    REQUIRE(scene.Start());
    SharedPtr<const PrefabArchetype> archetype = scene.Resolve();
    REQUIRE(archetype);
    auto bare = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Params());
    REQUIRE(bare);
    CHECK(!scene.prefabs->HoldsLease(FixedId(PrefabId)));
    auto leased = SpawnPrefab(*scene.prefabs, scene.PrefabLease(), scene.Params());
    REQUIRE(leased);
    CHECK(scene.prefabs->HoldsLease(FixedId(PrefabId)));
    CHECK(scene.prefabs->LiveActors(FixedId(PrefabId)) == 2);

    scene.ready.leases.Clear();
    REQUIRE(scene.target->DestroyActor(leased.Value().actors[0]));
    REQUIRE(scene.Frame());
    REQUIRE(scene.rig.Pump());
    REQUIRE(scene.rig.UnitOf(PrefabId).found);
    REQUIRE(scene.target->DestroyActor(bare.Value().actors[0]));
    REQUIRE(scene.Frame());
    CHECK(scene.prefabs->UsageCount() == 0);
    REQUIRE(scene.rig.Pump());
    CHECK(!scene.rig.UnitOf(PrefabId).found);
}

namespace {

constexpr Guid DetachLeaseFirst{0x504C4454, 1};
constexpr Guid DetachLeaseBare{0x504C4454, 2};
constexpr Guid DetachLeaseLate{0x504C4454, 3};

SpawnPrefabParams TrackedLeaseParams(LeaseScene& scene, Guid instance) noexcept {
    SpawnPrefabParams params = scene.Params();
    params.tracked = true;
    params.instanceGuid = instance;
    return params;
}

} // namespace

// 추적 항목 떼기의 lease 사본(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.4절): 자리가 lease를
// 쥐면 계수와 무관하게 사본을 떠 다시 넣기가 같은 상주를 얻는다. lease 없는 자리에 다시 넣으면
// 사본을 채우고, 다시 떼면 사본을 돌려받는다(다른 인스턴스가 사라져 자리가 lease를 반납해도
// 남는다). 다시 넣기가 Acquire 뒤 실패하면 채운 lease를 비우고 사본은 detached에 남는다.
TEST(PrefabWorld_DetachKeepsLeaseCopy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LeaseScene scene(env);
    scene.targetKind = WorldKind::Editor;
    REQUIRE(scene.Start());
    PrefabWorld& prefabs = *scene.prefabs;
    const AssetId asset = FixedId(PrefabId);
    auto first =
        SpawnPrefab(prefabs, scene.PrefabLease(), TrackedLeaseParams(scene, DetachLeaseFirst));
    REQUIRE(first);
    REQUIRE(first.Value().instance.IsValid());
    CHECK(prefabs.HoldsLease(asset));

    // 마지막 인스턴스를 떼면 자리가 비고 사본이 detached에 남는다.
    auto detached = prefabs.DetachInstance(first.Value().instance);
    REQUIRE(detached);
    PrefabDetachedInstance state = Move(detached.Value());
    CHECK(state.lease.IsValid());
    CHECK(prefabs.UsageCount() == 0);
    CHECK(!prefabs.HoldsLease(asset));

    // lease 없는 자리에 다시 넣으면 사본을 채운다.
    SharedPtr<const PrefabArchetype> archetype = scene.Resolve();
    REQUIRE(archetype);
    auto bare =
        SpawnPrefabArchetype(prefabs, archetype, TrackedLeaseParams(scene, DetachLeaseBare));
    REQUIRE(bare);
    CHECK(!prefabs.HoldsLease(asset));
    auto attached = prefabs.AttachInstance(state);
    REQUIRE(attached);
    CHECK(prefabs.HoldsLease(asset));
    CHECK(!state.lease.IsValid());
    CHECK(prefabs.LiveActors(asset) == 2);

    // 다른 인스턴스가 남아도 다시 떼면 사본을 돌려받는다 — 그 인스턴스가 사라져 자리가 lease를
    // 반납해도 다시 넣기가 상주를 얻는다.
    auto again = prefabs.DetachInstance(attached.Value());
    REQUIRE(again);
    state = Move(again.Value());
    CHECK(state.lease.IsValid());
    CHECK(prefabs.HoldsLease(asset));
    REQUIRE(scene.target->DestroyActor(bare.Value().actors[0]));
    REQUIRE(scene.Frame());
    CHECK(prefabs.UsageCount() == 0);
    scene.ready.leases.Clear();
    REQUIRE(scene.rig.Pump());
    REQUIRE(scene.rig.UnitOf(PrefabId).found);
    auto back = prefabs.AttachInstance(state);
    REQUIRE(back);
    CHECK(prefabs.HoldsLease(asset));
    CHECK(prefabs.LiveActors(asset) == 1);

    // Acquire 뒤 실패(파괴 대기 Actor): 채운 lease를 비우고 사본은 detached에 남는다.
    auto late = prefabs.DetachInstance(back.Value());
    REQUIRE(late);
    state = Move(late.Value());
    REQUIRE(state.lease.IsValid());
    auto other =
        SpawnPrefabArchetype(prefabs, archetype, TrackedLeaseParams(scene, DetachLeaseLate));
    REQUIRE(other);
    CHECK(!prefabs.HoldsLease(asset));
    REQUIRE(scene.target->DestroyActor(state.record->actors[0]));
    CHECK(prefabs.AttachInstance(state).Error() == ErrorCode::Destroyed);
    CHECK(!prefabs.HoldsLease(asset));
    CHECK(state.lease.IsValid());
    CHECK(prefabs.LiveActors(asset) == 1);
    REQUIRE(scene.Frame());
}

namespace {

// 공급 계약 위반 공급이다(원형은 프리팹, lease는 다른 에셋 — SpawnPrefabPlacement가 거부한다).
// other가 null이면 lease 없이 원형만 준다.
struct MismatchSupply {
    PrefabWorld* prefabs = nullptr;
    const AssetLease* prefab = nullptr;
    const AssetLease* other = nullptr;
};

Result<PrefabPlacementSource> ResolveMismatch(AssetId, AssetDiagnostic* failure,
                                              void* user) noexcept {
    const MismatchSupply& supply = *static_cast<const MismatchSupply*>(user);
    auto archetype = GetLeasedPrefabArchetype(*supply.prefabs, *supply.prefab, failure);
    if (!archetype) {
        return Result<PrefabPlacementSource>::Failure(ErrorCode::InvalidArgument);
    }

    PrefabPlacementSource source;
    source.archetype = Move(archetype.Value());
    if (supply.other != nullptr) {
        auto lease = supply.prefabs->Assets()->DuplicateLease(*supply.other);
        if (!lease) {
            return Result<PrefabPlacementSource>::Failure(ErrorCode::InvalidArgument);
        }

        source.lease = Move(lease.Value());
    }

    return Result<PrefabPlacementSource>::Success(Move(source));
}

// 배치 기록 하나다(기본은 프리팹 PrefabId).
bool MakePlacement(Guid instance, PrefabPlacement& out, uint64 prefab = PrefabId) noexcept {
    out.instanceGuid = instance;
    return out.prefab.TryAssign(FixedId(prefab), StringView()).IsOk();
}

constexpr Guid LeasedInstance{0x4c534550ull, 1};
constexpr Guid LateInstance{0x4c534550ull, 2};

} // namespace

// 게임 형태 배치 원형 공급(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 PF5e3): 상주 lease로
// 원형을 공급하면 배치 spawn의 장부가 lease 사본을 쥐어 호출자 lease를 놓아도 단위가 남고, 인스턴스
// Actor가 모두 사라지면 다음 Pump가 Discard한다. 상주가 아닌 prefab은 NotReady 실패이고, 편집기
// 형태 PrefabWorld는 Unsupported, 공급 lease나 원형(lease 없음)이 배치 에셋과 다르면
// InvalidArgument다.
TEST(PrefabPlacement_GameSupplyHoldsLease) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LeaseScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle level = scene.target->PersistentLevel();

    // lease 원형 조회 오류: 프리팹 아닌 lease TypeMismatch, 빈 lease StaleHandle.
    AssetDiagnostic diagnostic;
    CHECK(GetLeasedPrefabArchetype(*scene.prefabs, scene.ready.leases[1], &diagnostic).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(GetLeasedPrefabArchetype(*scene.prefabs, AssetLease()).Error() == ErrorCode::StaleHandle);
    auto leased = GetLeasedPrefabArchetype(*scene.prefabs, scene.PrefabLease());
    REQUIRE(leased);

    // 편집기 형태 PrefabWorld(AssetManager 없음)는 게임 공급·lease 조회가 Unsupported다.
    {
        UniquePtr<World> editor = scene.MakeWorld("PrefabLeaseEditor", 3);
        REQUIRE(editor.Get() != nullptr);
        PrefabArchetypeCache editorCache(env.allocator);
        PrefabWorldDesc desc;
        desc.world = editor.Get();
        desc.cache = &editorCache;
        desc.configuration = ClassDefaultsConfiguration::Editor;
        auto editorPrefabs = PrefabWorld::Create(env.allocator, desc);
        REQUIRE(editorPrefabs);
        const PrefabPlacementArchetypes supply =
            MakeResidentPrefabArchetypes(*editorPrefabs.Value());
        CHECK(supply.resolve(FixedId(PrefabId), &diagnostic, supply.user).Error() ==
              ErrorCode::Unsupported);
        CHECK(diagnostic.error == ErrorCode::Unsupported && diagnostic.asset == FixedId(PrefabId));
        CHECK(GetLeasedPrefabArchetype(*editorPrefabs.Value(), scene.PrefabLease()).Error() ==
              ErrorCode::Unsupported);
        editorPrefabs.Value().Reset();
        CHECK(editor->Shutdown());
    }

    // 공급 lease가 배치 에셋의 것이 아니면 계약 위반 InvalidArgument다(아무것도 남기지 않는다).
    {
        MismatchSupply mismatch{scene.prefabs.Get(), &scene.PrefabLease(), &scene.ready.leases[1]};
        PrefabPlacementArchetypes supply;
        supply.resolve = &ResolveMismatch;
        supply.user = &mismatch;
        auto wrong = PrefabLevelPlacements::Create(env.allocator, *scene.prefabs, supply);
        REQUIRE(wrong);
        PrefabPlacement placement(env.allocator);
        REQUIRE(MakePlacement(LeasedInstance, placement));
        CHECK(SpawnPrefabPlacement(*wrong.Value(), level, placement).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(scene.prefabs->InstanceCount() == 0);
        CHECK(wrong.Value()->Stats().failed == 1);

        // lease 없이 준 원형이 배치 에셋(PlainId)의 것이 아니어도 InvalidArgument다.
        mismatch.other = nullptr;
        PrefabPlacement plain(env.allocator);
        REQUIRE(MakePlacement(LeasedInstance, plain, PlainId));
        CHECK(SpawnPrefabPlacement(*wrong.Value(), level, plain).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(scene.prefabs->InstanceCount() == 0);
        CHECK(wrong.Value()->Stats().failed == 2);
    }

    auto placements = PrefabLevelPlacements::Create(env.allocator, *scene.prefabs,
                                                    MakeResidentPrefabArchetypes(*scene.prefabs));
    REQUIRE(placements);
    PrefabPlacement placement(env.allocator);
    REQUIRE(MakePlacement(LeasedInstance, placement));
    placement.baseRevision = leased.Value()->ResolvedRevision();
    auto spawned = SpawnPrefabPlacement(*placements.Value(), level, placement);
    REQUIRE(spawned);
    CHECK(placements.Value()->Stats().spawned == 1);
    CHECK(placements.Value()->Stats().revisionChanged == 0);
    CHECK(scene.prefabs->HoldsLease(FixedId(PrefabId)));
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(spawned.Value());
    REQUIRE(record != nullptr);
    REQUIRE(record->actors.Size() == 1);
    const ObjectHandle actor = record->actors[0];

    // 호출자 lease(장면 티켓의 것)를 놓아도 장부 lease가 단위를 붙잡는다.
    scene.ready.leases[0] = AssetLease();
    REQUIRE(scene.rig.Pump());
    REQUIRE(scene.rig.UnitOf(PrefabId).found);
    CHECK(scene.rig.UnitOf(PrefabId).info.leases == 1);

    REQUIRE(scene.target->DestroyActor(actor));
    REQUIRE(scene.Frame());
    CHECK(!scene.prefabs->HoldsLease(FixedId(PrefabId)));
    REQUIRE(scene.rig.Pump());
    CHECK(!scene.rig.UnitOf(PrefabId).found);

    // 상주가 끝난 prefab의 배치는 NotReady 실패다(로드를 시작하지 않는다).
    PrefabPlacement late(env.allocator);
    REQUIRE(MakePlacement(LateInstance, late));
    CHECK(SpawnPrefabPlacement(*placements.Value(), level, late, nullptr, &diagnostic).Error() ==
          ErrorCode::NotReady);
    CHECK(diagnostic.error == ErrorCode::NotReady && diagnostic.asset == FixedId(PrefabId));
    CHECK(placements.Value()->Stats().failed == 1);
    CHECK(!scene.rig.IsLoaded(PrefabId));
    placements.Value().Reset();
}

namespace {

// 상주가 아닌 prefab 공급의 Error 로그 수를 센다.
class NotResidentCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        const char needle[] = "(PrefabPlacementNotResident)";
        const usize bytes = sizeof(needle) - 1;
        const StringView text = event.message;
        for (usize start = 0; start + bytes <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle, bytes) == 0) {
                ++count;
                break;
            }
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
};

LogSystemConfig ManualLogs() noexcept {
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Debug;
    return config;
}

} // namespace

// 게임 공급 조회 길(Docs/Design/Prefab 15.26절 — 15.14절이 미룬 시험): 상주 prefab의
// GetPrefabArchetypeById는 GetLeasedPrefabArchetype과 같은 원형(같은 캐시)이고, 대표가 prefab이
// 아니면 TypeMismatch, 상주가 끝난 prefab은 NotReady와 Error 로그(PrefabPlacementNotResident)다.
TEST(PrefabResolve_GameSourceNotResident) {
    NotResidentCounter counter;
    SystemAllocator logAllocator;
    LogSystem logs(logAllocator, ManualLogs());
    LogInstallScope installed(logs);
    REQUIRE(logs.Start());
    REQUIRE(logs.AddSink(counter));

    AssetEnv env;
    REQUIRE(env.Ready());
    LeaseScene scene(env);
    REQUIRE(scene.Start());
    const PrefabResolveSources sources = MakeResidentPrefabResolveSources(*scene.prefabs);
    CHECK(!sources.memoRevisionsMayChange);
    CHECK(sources.names == scene.rig.manager->Registry().Names());
    auto lookup = [&](uint64 id, AssetDiagnostic* failure) noexcept {
        return GetPrefabArchetypeById(scene.prefabs->Cache(), sources, env.allocator, env.types,
                                      ClassDefaultsConfiguration::Cooked, FixedId(id), failure);
    };

    AssetDiagnostic diagnostic;
    auto leased = GetLeasedPrefabArchetype(*scene.prefabs, scene.PrefabLease());
    REQUIRE(leased);
    auto resident = lookup(PrefabId, &diagnostic);
    REQUIRE(resident);
    CHECK(resident.Value().Get() == leased.Value().Get());

    auto plain = lookup(PlainId, &diagnostic);
    REQUIRE(!plain);
    CHECK(plain.Error() == ErrorCode::TypeMismatch);
    CHECK(diagnostic.error == ErrorCode::TypeMismatch && diagnostic.asset == FixedId(PlainId));

    // 호출자 lease를 놓으면 다음 Pump가 단위를 Discard한다(통지가 캐시 항목을 버린다).
    leased.Value().Reset();
    resident.Value().Reset();
    scene.ready.leases[0] = AssetLease();
    REQUIRE(scene.rig.Pump());
    REQUIRE(!scene.rig.UnitOf(PrefabId).found);
    (void)logs.Pump();
    const uint32 before = counter.count;
    auto late = lookup(PrefabId, &diagnostic);
    REQUIRE(!late);
    CHECK(late.Error() == ErrorCode::NotReady);
    CHECK(diagnostic.error == ErrorCode::NotReady && diagnostic.asset == FixedId(PrefabId));
    CHECK(!scene.rig.IsLoaded(PrefabId));
    (void)logs.Pump();
    CHECK(counter.count == before + 1);
}

// 쿠킹 holder(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C3): 중첩만 prefab의 쿠킹 패키지는
// 펼친 원형 칸을 담아 게임이 사슬을 걷지 않는다 — 원형은 중첩 노드 하나(경로 [HolderInstance])이고
// 캐시에는 holder만 든다(안쪽 프리팹은 따로 조회해야 들어간다). 추적 spawn은 중첩 Actor 하나를
// 만들고 그 Entity는 Derive(인스턴스, 주소 Entity)다.
TEST(PrefabResolve_GameSourceCookedHolder) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LeaseScene scene(env);
    REQUIRE(scene.Start(Authored::Save, 1, true));
    const AssetLease& holderLease = scene.ready.leases[HolderLeaseCount - 1];

    AssetDiagnostic diagnostic;
    auto holder = GetLeasedPrefabArchetype(*scene.prefabs, holderLease, &diagnostic);
    REQUIRE(holder);
    const PrefabArchetype& archetype = *holder.Value();
    CHECK(archetype.Asset() == FixedId(HolderId));
    REQUIRE(archetype.NodeCount() == 1);
    REQUIRE(archetype.Paths().Size() == 2);
    REQUIRE(archetype.Paths()[1].path.Size() == 1);
    CHECK(archetype.Paths()[1].path[0] == HolderInstance);
    CHECK(archetype.NodePaths()[0] == 1);
    CHECK(archetype.ResolveIssues().IsEmpty() && archetype.LayeredNested().IsEmpty());
    CHECK(scene.cache->Size() == 1);

    auto inner = GetLeasedPrefabArchetype(*scene.prefabs, scene.PrefabLease());
    REQUIRE(inner);
    CHECK(scene.cache->Size() == 2);
    CHECK(scene.cache->Find(FixedId(PrefabId), inner.Value()->ResolvedRevision()).Get() ==
          inner.Value().Get());
    CHECK(inner.Value()->NodeInfo()[0].node == archetype.NodeInfo()[0].node);

    auto again = GetLeasedPrefabArchetype(*scene.prefabs, holderLease);
    REQUIRE(again);
    CHECK(again.Value().Get() == holder.Value().Get());

    auto spawned = SpawnPrefab(*scene.prefabs, holderLease, scene.Params(), &diagnostic);
    REQUIRE(spawned);
    REQUIRE(spawned.Value().actors.Size() == 1);
    auto entity = scene.target->With<Actor>(
        spawned.Value().actors[0], [](Actor& value) noexcept { return value.GetEntityGuid(); });
    REQUIRE(entity);
    CHECK(entity.Value() ==
          DerivePrefabEntityId(spawned.Value().instanceGuid, archetype.NodeEntity(0)));
}

namespace {

// actor root component의 월드 행렬과 상대 행렬이다(없으면 false).
bool RootMatrices(World& world, ObjectHandle actor, Mat4d& worldMatrix,
                  Mat4d& relativeMatrix) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root || root.Value().IsNull()) {
        return false;
    }

    auto read = world.With<SceneComponent>(root.Value(), [&](SceneComponent& value) noexcept {
        worldMatrix = value.WorldMatrix();
        relativeMatrix = value.RelativeTransform().ToMatrix();
    });
    return read.IsOk();
}

bool NearMatrix(const Mat4d& a, const Mat4d& b) noexcept {
    constexpr double Tolerance = 1.0e-9;
    for (usize index = 0; index < 16; ++index) {
        const double delta = a.m[index] - b.m[index];
        if (delta > Tolerance || delta < -Tolerance) {
            return false;
        }
    }

    return true;
}

} // namespace

// 묶음 spawn의 root frame(15.27절 PF6d2 — 리뷰 권장): holder가 같은 프리팹을 두 번 중첩하고
// (HolderInstance는 회전·비균일 scale transform, HolderSecond는 항등) 인스턴스 둘을 서로 다른
// transform으로 한 묶음에 추적 spawn한다. 인스턴스마다 root 둘의 월드 행렬 = 상대 × 자기 경로 frame
// × 그 인스턴스 transform이다(frame slice가 인스턴스·root 차례와 맞다).
TEST(SpawnPrefabBatch_RootFramesPerInstanceAndRoot) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LeaseScene scene(env);
    scene.holderTransform.rotation =
        Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.5235987755982988).Value();
    scene.holderTransform.translation = Vec3d(40.0, 0.0, 0.0);
    scene.holderTransform.scale = Vec3d(2.0, 1.0, 1.0);
    scene.holderPair = true;
    REQUIRE(scene.Start(Authored::Subobject, 1, true));
    const AssetLease& holderLease = scene.ready.leases[HolderLeaseCount - 1];
    auto holder = GetLeasedPrefabArchetype(*scene.prefabs, holderLease);
    REQUIRE(holder);
    const PrefabArchetype& archetype = *holder.Value();
    const Transform chain[] = {scene.holderTransform};
    auto frame = MakeComponentAnchorFrame(chain);
    REQUIRE(frame);

    // 두 중첩 Actor 노드(같은 NodeGuid, 다른 경로)다.
    const Guid innerNode = holder.Value()->NodeInfo()[0].node;
    const Guid firstPath[] = {HolderInstance};
    const Guid secondPath[] = {HolderSecond};
    auto firstNode = archetype.FindNode(firstPath, innerNode);
    auto secondNode = archetype.FindNode(secondPath, innerNode);
    REQUIRE(firstNode && secondNode);

    constexpr usize BatchCount = 2;
    Transform instances[BatchCount];
    instances[0].translation = Vec3d(0.0, 0.0, 50.0);
    instances[0].scale = Vec3d(1.0, 3.0, 1.0);
    instances[1].rotation = Quatd::TryFromAxisAngle(Vec3d(0.0, 1.0, 0.0), 0.25).Value();
    instances[1].translation = Vec3d(-20.0, 10.0, 0.0);
    SpawnPrefabParams params[BatchCount];
    for (usize index = 0; index < BatchCount; ++index) {
        params[index] = scene.Params();
        params[index].tracked = true;
        params[index].transform = instances[index];
    }

    Array<PrefabSpawnResult> out(env.allocator);
    REQUIRE(SpawnPrefabBatch(*scene.prefabs, holderLease, params, out));
    REQUIRE(out.Size() == BatchCount);
    for (usize index = 0; index < BatchCount; ++index) {
        const PrefabSpawnResult& result = out[index];
        const Guid firstEntity =
            DerivePrefabEntityId(result.instanceGuid, archetype.NodeEntity(firstNode.Value()));
        const Guid secondEntity =
            DerivePrefabEntityId(result.instanceGuid, archetype.NodeEntity(secondNode.Value()));
        usize matched = 0;
        for (const ObjectHandle actor : result.actors) {
            auto entity = scene.target->With<Actor>(
                actor, [](Actor& value) noexcept { return value.GetEntityGuid(); });
            REQUIRE(entity);
            Mat4d worldMatrix;
            Mat4d relativeMatrix;
            REQUIRE(RootMatrices(*scene.target, actor, worldMatrix, relativeMatrix));
            const Mat4d instance = instances[index].ToMatrix();
            if (entity.Value() == firstEntity) {
                CHECK(NearMatrix(worldMatrix, relativeMatrix * frame.Value().matrix * instance));
                ++matched;
            } else if (entity.Value() == secondEntity) {
                CHECK(NearMatrix(worldMatrix, relativeMatrix * instance));
                ++matched;
            }
        }

        CHECK(matched == 2);
    }
}

} // namespace prefab_spawn_lease_tests_file
