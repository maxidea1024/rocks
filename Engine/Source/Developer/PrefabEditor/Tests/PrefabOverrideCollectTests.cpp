#include <Base/Compiler.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabExplicitOverrides.h>
#include <PrefabEditor/PrefabOverrideCollect.h>
#include <ReflectionText/TextAssignments.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SoftEntityId.generated.h>
#include <World/World.h>
#include <World/WorldTypes.generated.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/PrefabOverrideFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 원형 노드 override 수집 시험이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.7.1절 PF4e1): 고치지
// 않은 인스턴스는 빈 집합, spawn이 정하는 단위는 건너뜀, 값·key 단위 기록과 spawn 왕복, 소유
// 목록·Event·외부 참조·편집 위치 규칙, 지운 노드(부분 트리 꼭대기) 기록. 명시 집합·key
// 추출(13.8.1절 PF4e2)과 추가 노드 수집·왕복(13.7.2절 PF4e3)도 여기서 본다.
using namespace rocks;
using reflection_text::AssignmentKind;
using reflection_text::AssignmentTarget;
using reflection_text::PrepareAssignments;
using reflection_text::TextAssignment;
using reflection_text::TextCodecOptions;
using reflection_text::TextDiagnostics;
using world_fixture::PrefabEventComponent;
using world_fixture::PrefabOverrideActor;
using world_fixture::PrefabOverridePoint;
using world_fixture::PrefabTransientComponent;
using world_fixture::SaveActor;
using world_fixture::SubobjectActor;
using world_fixture::SubobjectSceneComponent;

namespace prefab_override_collect_tests_file {

namespace {

constexpr uint64 CollectContextKind = 0x50434f4cull;
constexpr AssetId CollectAsset{Guid{0x50434f41, 1}};
// 원형 Soft 값의 대상 에셋이다(없는 에셋 — 값만 비교한다).
constexpr AssetId SoftTarget{Guid{0x50434f53, 1}};
// Actor가 더한 Component 노드의 NodeGuid다.
constexpr Guid ChildNode{0x50434f43, 1};
constexpr Guid SecondNode{0x50434f43, 2};
// 시험 값이다.
constexpr int32 ArchetypeValue = 1;
constexpr int32 OverrideValue = 40;
constexpr int32 ArchetypePointX = 5;
constexpr int32 ChangedPointX = 7;
constexpr int32 CachedValue = 9;
constexpr int32 ArrayOverride = 9;
constexpr double TickInterval = 0.5;
// component Transform 시험의 원형·override 높이(cm)와 원형 변경 회전(도)이다.
constexpr double ArchetypeHeight = 50.0;
constexpr double OverrideHeight = 250.0;
constexpr double ChangedYaw = 90.0;
// spawn 원점(cm)이다.
constexpr double SpawnX = 100.0;
constexpr double SpawnY = 20.0;
// Set·Map key 시험 값이다.
constexpr uint32 KeepKey = 2;
constexpr uint32 DropKey = 1;
constexpr uint32 NewKey = 3;
constexpr int32 KeepScore = 20;
constexpr int32 ChangedScore = 25;
constexpr int32 NewScore = 30;
constexpr int32 DropScore = 10;
constexpr uint32 U32KeyBytes = 4;
// 파괴 요청을 정리하는 프레임 길이(초)다.
constexpr double FrameSeconds = 1.0 / 60.0;

template <class T>
Guid FieldOf(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        const Span<const char> effective = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(effective.Data(), effective.Size()) == name) {
            return field.id;
        }
    }

    CHECK(false);
    return Guid{};
}

bool SameGuids(const Array<Guid>& path, Span<const Guid> expected) noexcept {
    if (path.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < path.Size(); ++index) {
        if (!(path[index] == expected[index])) {
            return false;
        }
    }

    return true;
}

uint32 ReadU32(const Array<uint8>& bytes) noexcept {
    CHECK(bytes.Size() == U32KeyBytes);
    if (bytes.Size() < U32KeyBytes) {
        return 0;
    }

    uint32 value = 0;
    for (uint32 index = 0; index < U32KeyBytes; ++index) {
        value |= static_cast<uint32>(bytes[index]) << (index * 8);
    }

    return value;
}

int32 ReadI32Value(const Array<uint8>& bytes) noexcept {
    // Map 값 Int32의 wire는 I64(LE)다 — 아래 4 byte가 값이다.
    CHECK(bytes.Size() >= U32KeyBytes);
    if (bytes.Size() < U32KeyBytes) {
        return 0;
    }

    uint32 value = 0;
    for (uint32 index = 0; index < U32KeyBytes; ++index) {
        value |= static_cast<uint32>(bytes[index]) << (index * 8);
    }

    return static_cast<int32>(value);
}

PrefabOverridePoint PointOf(int32 x) noexcept {
    PrefabOverridePoint point;
    point.x = x;
    return point;
}

// Component 노드 둘까지의 NodeGuid 표다.
struct GuidTable {
    ObjectHandle handles[2];
    Guid guids[2];

    static Result<Guid> Lookup(ObjectHandle node, void* user) noexcept {
        const auto* table = static_cast<const GuidTable*>(user);
        for (usize index = 0; index < 2; ++index) {
            if (node == table->handles[index]) {
                return Result<Guid>::Success(table->guids[index]);
            }
        }

        return Result<Guid>::Success(Guid{});
    }

    PrefabNodeGuids Guids() const noexcept {
        return PrefabNodeGuids{&GuidTable::Lookup, const_cast<GuidTable*>(this)};
    }
};

// 원형을 만드는 World(source)와 spawn·수집 대상 World(target)다(편집기 구성 PrefabWorld).
struct CollectScene {
    explicit CollectScene(uint64 context) noexcept
        : types(allocator), modules(types, allocator), names(allocator), cache(allocator) {
        registered = names.Initialize().IsOk() && RegisterWorldTypes(modules).IsOk() &&
                     RegisterPrefabTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        source = MakeWorld("CollectSource", context * 2);
        target = MakeWorld("CollectTarget", context * 2 + 1);
        ready = Ready();
    }

    ~CollectScene() {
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
        CHECK(names.Shutdown().IsOk());
    }

    UniquePtr<World> MakeWorld(const char* name, uint64 context) noexcept {
        WorldDesc desc;
        desc.name = name;
        desc.context = {CollectContextKind, context};
        desc.objects.names = &names;
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        return made ? Move(made.Value()) : UniquePtr<World>();
    }

    bool Ready() noexcept {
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
        desc.configuration = ClassDefaultsConfiguration::Editor;
        auto made = PrefabWorld::Create(allocator, desc);
        if (!made) {
            return false;
        }

        prefabs = Move(made.Value());
        return true;
    }

    template <class T>
    ObjectHandle Author() noexcept {
        SpawnParams params;
        params.level = sourceLevel;
        auto actor = source->SpawnActor<T>(params);
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    // target World의 원형 밖 Actor다.
    template <class T>
    ObjectHandle Outside() noexcept {
        SpawnParams params;
        params.level = target->PersistentLevel();
        auto actor = target->SpawnActor<T>(params);
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    Guid NodeOf(ObjectHandle actor) noexcept {
        auto guid =
            source->With<Actor>(actor, [](Actor& value) noexcept { return value.GetEntityGuid(); });
        return guid ? guid.Value() : Guid{};
    }

    ObjectHandle RootOf(World& world, ObjectHandle actor) noexcept {
        auto root =
            world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    SharedPtr<const PrefabArchetype> Make(Span<const ObjectHandle> roots,
                                          const PrefabNodeGuids& guids = {}) noexcept {
        PrefabBodyEncodeResult encoded(allocator);
        if (!EncodePrefabBody(allocator, source->Objects(), types, source->Access(), roots, guids,
                              encoded)) {
            return {};
        }

        PrefabArchetypeInput input(allocator);
        input.asset = CollectAsset;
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

    // archetype을 set으로 spawn하고 nodes(원형 노드 순서)를 채운다.
    Result<PrefabSpawnResult> Spawn(const SharedPtr<const PrefabArchetype>& archetype,
                                    Array<ObjectHandle>& nodes,
                                    const PrefabOverrideSet* set = nullptr,
                                    ObjectHandle attachParent = {},
                                    Array<PrefabSpawnedNode>* added = nullptr) noexcept {
        if (auto sized = nodes.TryResize(archetype->NodeInfo().Size()); !sized) {
            return Result<PrefabSpawnResult>::Failure(sized.Error());
        }

        SpawnPrefabParams params;
        params.level = target->PersistentLevel();
        params.transform.translation = Vec3d(SpawnX, SpawnY, 0.0);
        params.attachParent = attachParent;
        params.overrides = set;
        params.issues = &spawnIssues;
        return SpawnPrefabArchetype(*prefabs, archetype, params, nodes.View(), added);
    }

    Result<void> Collect(const PrefabArchetype& archetype, const PrefabSpawnResult& spawned,
                         Span<const ObjectHandle> nodes, PrefabOverrideSet& out,
                         AssetDiagnostic* failure = nullptr,
                         const PrefabExplicitOverrides* explicitOverrides = nullptr) noexcept {
        PrefabCollectInput input;
        input.instanceGuid = spawned.instanceGuid;
        input.nodes = nodes;
        input.explicitOverrides = explicitOverrides;
        return CollectPrefabOverrides(*prefabs, archetype, input, out, &issues, failure);
    }

    // node의 원형 주소 번호다(없으면 0).
    static uint32 AddressOf(const PrefabArchetype& archetype, Guid node) noexcept {
        for (usize index = 0; index < archetype.NodeInfo().Size(); ++index) {
            if (archetype.NodeInfo()[index].node == node) {
                return static_cast<uint32>(index + 1);
            }
        }

        return 0;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    PrefabArchetypeCache cache;
    UniquePtr<World> source;
    UniquePtr<World> target;
    UniquePtr<PrefabWorld> prefabs;
    ObjectHandle sourceLevel;
    Array<PrefabOverrideIssue> issues{allocator};
    Array<PrefabOverrideIssue> spawnIssues{allocator};
    bool registered = false;
    bool sourceReady = false;
    bool targetReady = false;
    bool ready = false;
};

// UInt32 key의 정규형 byte다.
Array<uint8> U32Key(Allocator& allocator, uint32 number) noexcept {
    Array<uint8> wire(allocator);
    PathKeyValue key;
    key.kind = ValueKind::UInt32;
    key.unsignedInteger = number;
    CHECK(AppendPathKey(key, wire));
    return wire;
}

// 추가 노드 NodeGuid 표다(편집 세션이 기억하는 값 — 넷까지).
struct AddedGuids {
    static constexpr usize Capacity = 4;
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
        const auto* table = static_cast<const AddedGuids*>(user);
        for (usize index = 0; index < table->count; ++index) {
            if (node == table->handles[index]) {
                return Result<Guid>::Success(table->guids[index]);
            }
        }

        return Result<Guid>::Success(Guid{});
    }

    PrefabNodeGuids Guids() const noexcept {
        return PrefabNodeGuids{&AddedGuids::Lookup, const_cast<AddedGuids*>(this)};
    }
};

bool SameByteArrays(const Array<uint8>& left, const Array<uint8>& right) noexcept {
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

// world의 object에 텍스트 대입을 게시한다(published가 있으면 옛 값을 넘긴다).
Result<void> ApplyText(World& world, ObjectHandle object, Span<const TextAssignment> inputs,
                       Allocator& allocator, PrefabExplicitOverrides* explicitOverrides = nullptr,
                       Guid node = {}) noexcept {
    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    ObjectAccessScope scope(access);
    TextCodecOptions options;
    TextDiagnostics diagnostics(allocator);
    auto prepared = PrepareAssignments(AssignmentTarget::Live(registry, access, object), inputs,
                                       options, diagnostics);
    if (!prepared) {
        return Result<void>::Failure(prepared.Error());
    }

    auto published = prepared.Value().Publish();
    if (!published) {
        return Result<void>::Failure(published.Error());
    }

    for (usize index = 0; explicitOverrides != nullptr && index < published.Value().UnitCount();
         ++index) {
        if (auto recorded = RecordPrefabKeyChanges(*explicitOverrides, node, registry, access,
                                                   object, published.Value().UnitPath(index),
                                                   published.Value().OldValue(index));
            !recorded) {
            return recorded;
        }
    }

    return Result<void>::Success();
}

bool SameKeyEntries(const PrefabOverrideSet& left, const PrefabOverrideSet& right) noexcept {
    if (left.keys.Size() != right.keys.Size()) {
        return false;
    }

    for (usize index = 0; index < left.keys.Size(); ++index) {
        const PrefabKeyOverride& a = left.keys[index];
        const PrefabKeyOverride& b = right.keys[index];
        if (a.address != b.address || !SameGuids(a.path, b.path.View()) || a.keyKind != b.keyKind ||
            a.removed != b.removed || a.valueWireType != b.valueWireType ||
            a.key.Size() != b.key.Size() || a.value.Size() != b.value.Size()) {
            return false;
        }

        for (usize at = 0; at < a.key.Size(); ++at) {
            if (a.key[at] != b.key[at]) {
                return false;
            }
        }

        for (usize at = 0; at < a.value.Size(); ++at) {
            if (a.value[at] != b.value[at]) {
                return false;
            }
        }
    }

    return true;
}

// 두 집합이 같은 내용인지다(수집 → spawn → 수집 왕복 — 13.3절 정렬이라 같은 상태면 같은 순서다).
bool SameSets(const PrefabOverrideSet& left, const PrefabOverrideSet& right) noexcept {
    if (left.archetypeNodes != right.archetypeNodes ||
        left.addresses.Size() != right.addresses.Size() ||
        left.values.Size() != right.values.Size() || left.added.Size() != right.added.Size() ||
        left.removed.Size() != right.removed.Size() ||
        left.typeVersions.Size() != right.typeVersions.Size() || !SameKeyEntries(left, right)) {
        return false;
    }

    for (usize index = 0; index < left.addresses.Size(); ++index) {
        if (!(left.addresses[index].node == right.addresses[index].node) ||
            !left.addresses[index].instancePath.IsEmpty() ||
            !right.addresses[index].instancePath.IsEmpty()) {
            return false;
        }
    }

    for (usize index = 0; index < left.values.Size(); ++index) {
        const PrefabValueOverride& a = left.values[index];
        const PrefabValueOverride& b = right.values[index];
        if (a.address != b.address || !SameGuids(a.path, b.path.View()) ||
            a.wireType != b.wireType || !SameByteArrays(a.payload, b.payload)) {
            return false;
        }
    }

    for (usize index = 0; index < left.added.Size(); ++index) {
        const PrefabAddedNode& a = left.added[index];
        const PrefabAddedNode& b = right.added[index];
        if (a.kind != b.kind || a.parent != b.parent || !(a.subobject == b.subobject) ||
            !(a.type == b.type) || !(a.name == b.name) || a.schemaVersion != b.schemaVersion ||
            !SameByteArrays(a.record, b.record)) {
            return false;
        }
    }

    for (usize index = 0; index < left.removed.Size(); ++index) {
        if (left.removed[index] != right.removed[index]) {
            return false;
        }
    }

    for (usize index = 0; index < left.typeVersions.Size(); ++index) {
        if (!(left.typeVersions[index].type == right.typeVersions[index].type) ||
            left.typeVersions[index].version != right.typeVersions[index].version) {
            return false;
        }
    }

    return true;
}

// record에 최상위 field 단위가 있는지다.
bool RecordHas(Allocator& allocator, const Array<uint8>& record, const Guid& field) noexcept {
    RecordUnit unit;
    bool found = false;
    CHECK(FindRecordUnit(allocator, record.View(), Span<const Guid>(&field, 1), unit, found));
    return found;
}

// set에서 path·key의 key 항목이다(없으면 null).
const PrefabKeyOverride* FindKey(const PrefabOverrideSet& set, Span<const Guid> path,
                                 uint32 number) noexcept {
    for (const PrefabKeyOverride& key : set.keys) {
        if (SameGuids(key.path, path) && ReadU32(key.key) == number) {
            return &key;
        }
    }

    return nullptr;
}

void ExpectEmpty(const PrefabOverrideSet& set, const PrefabArchetype& archetype) noexcept {
    CHECK(set.values.IsEmpty());
    CHECK(set.keys.IsEmpty());
    CHECK(set.added.IsEmpty());
    CHECK(set.removed.IsEmpty());
    CHECK(set.typeVersions.IsEmpty());
    CHECK(set.archetypeNodes == archetype.NodeInfo().Size());
    CHECK(set.addresses.Size() == archetype.NodeInfo().Size());
}

} // namespace

// 고치지 않은 인스턴스는 빈 집합이다(Soft 값·SoftEntityId·원형 안 참조 포함 — P4-D2·P4-D10).
TEST(PrefabOverride_UnmodifiedInstanceCollectsEmpty) {
    CollectScene scene(1);
    REQUIRE(scene.ready);
    const ObjectHandle pointer = scene.Author<SaveActor>();
    const ObjectHandle holder = scene.Author<PrefabOverrideActor>();
    const Guid holderNode = scene.NodeOf(holder);
    REQUIRE(scene.source->With<SaveActor>(pointer, [&](SaveActor& value) noexcept {
        value.score = OverrideValue;
        value.target.entity = holderNode;
        return value.asset.TryAssign(SoftTarget, "");
    }));
    REQUIRE(
        scene.source->With<PrefabOverrideActor>(holder, [&](PrefabOverrideActor& value) noexcept {
            value.value = ArchetypeValue;
            if (!value.markers.Add(KeepKey) || !value.scores.InsertOrAssign(KeepKey, KeepScore)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            return scene.source->Objects().SetReference(scene.source->Access(), holder,
                                                        value.partner, pointer);
        }));
    const ObjectHandle roots[] = {pointer, holder};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    ExpectEmpty(set, *archetype);
    CHECK(scene.issues.IsEmpty());
    for (usize index = 0; index < set.addresses.Size(); ++index) {
        CHECK(set.addresses[index].node == archetype->NodeInfo()[index].node);
    }
}

// spawn이 정하는 단위는 수집하지 않는다(P4-D10): Actor entityGuid(파생 ID), 복제 제외 필드,
// SoftEntityId(파생 ID → NodeGuid 되돌림), 최상위 root Transform·원형 밖 부착 부모.
TEST(PrefabOverride_SpawnAssignedUnitsNotCollected) {
    CollectScene scene(2);
    REQUIRE(scene.ready);
    const ObjectHandle owner = scene.Author<SubobjectActor>();
    const ObjectHandle pointer = scene.Author<SaveActor>();
    const ObjectHandle cached = scene.Author<PrefabOverrideActor>();
    const Guid ownerNode = scene.NodeOf(owner);
    REQUIRE(scene.source->With<SaveActor>(
        pointer, [&](SaveActor& value) noexcept { value.target.entity = ownerNode; }));
    const ObjectHandle roots[] = {owner, pointer, cached};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    const ObjectHandle anchor = scene.Outside<SubobjectActor>();
    const ObjectHandle anchorRoot = scene.RootOf(*scene.target, anchor);
    REQUIRE(!anchorRoot.IsNull());
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes, nullptr, anchorRoot);
    REQUIRE(spawned);
    const uint32 ownerAddress = CollectScene::AddressOf(*archetype, ownerNode);
    const uint32 pointerAddress = CollectScene::AddressOf(*archetype, scene.NodeOf(pointer));
    const uint32 cachedAddress = CollectScene::AddressOf(*archetype, scene.NodeOf(cached));
    REQUIRE(ownerAddress != 0);
    // 인스턴스의 SoftEntityId는 파생 ID다(되돌림이 실제로 일한다).
    auto entity = scene.target->With<SaveActor>(
        nodes[pointerAddress - 1], [](SaveActor& value) noexcept { return value.target.entity; });
    REQUIRE(entity);
    CHECK(entity.Value() == DerivePrefabEntityId(spawned.Value().instanceGuid, ownerNode));
    REQUIRE(scene.target->With<PrefabOverrideActor>(
        nodes[cachedAddress - 1],
        [](PrefabOverrideActor& value) noexcept { value.cached = CachedValue; }));
    const ObjectHandle root = scene.RootOf(*scene.target, nodes[ownerAddress - 1]);
    REQUIRE(scene.target->With<SceneComponent>(root, [](SceneComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(0.0, 0.0, OverrideHeight));
    }));
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    ExpectEmpty(set, *archetype);
    CHECK(scene.issues.IsEmpty());
}

// 수집한 값은 원형의 다른 값이 바뀌어도 남는다(그 단위만 덮는다).
TEST(PrefabOverride_FieldValueSurvivesArchetypeChange) {
    CollectScene scene(3);
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    REQUIRE(scene.source->With<PrefabOverrideActor>(actor, [](PrefabOverrideActor& value) noexcept {
        value.value = ArchetypeValue;
        value.point.x = ArchetypePointX;
    }));
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    REQUIRE(scene.target->With<PrefabOverrideActor>(
        nodes[0], [](PrefabOverrideActor& value) noexcept { value.value = OverrideValue; }));
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    REQUIRE(set.values.Size() == 1);
    const Guid valuePath[] = {FieldOf<PrefabOverrideActor>("value")};
    CHECK(set.values[0].address == 1);
    CHECK(SameGuids(set.values[0].path, valuePath));
    CHECK(set.keys.IsEmpty());
    REQUIRE(set.typeVersions.Size() == 1);
    CHECK(set.typeVersions[0].type == GeneratedType<PrefabOverrideActor>::Id());
    CHECK(set.typeVersions[0].version == GeneratedType<PrefabOverrideActor>::Schema().version);

    // 원형의 다른 값을 바꾼 새 원형에 같은 집합을 쓴다.
    REQUIRE(scene.source->With<PrefabOverrideActor>(
        actor, [](PrefabOverrideActor& value) noexcept { value.point.x = ChangedPointX; }));
    auto changed = scene.Make(roots);
    REQUIRE(changed);
    Array<ObjectHandle> again(scene.allocator);
    REQUIRE(scene.Spawn(changed, again, &set));
    CHECK(scene.spawnIssues.IsEmpty());
    auto read =
        scene.target->With<PrefabOverrideActor>(again[0], [](PrefabOverrideActor& value) noexcept {
            return value.value == OverrideValue && value.point.x == ChangedPointX;
        });
    CHECK(read && read.Value());
}

// root가 아닌 SceneComponent의 이동만 고치면 translation 멤버만 기록하고, 원형 회전 변경이
// 따라온다(Transform은 비Atomic — 최상위 root Transform은 P4-D10으로 PF5).
TEST(PrefabOverride_TransformTranslationOnlyFollowsRotation) {
    CollectScene scene(4);
    REQUIRE(scene.ready);
    const ObjectHandle owner = scene.Author<SubobjectActor>();
    auto child = scene.source->AddComponent<SceneComponent>(owner);
    REQUIRE(child);
    const ObjectHandle root = scene.RootOf(*scene.source, owner);
    REQUIRE(!root.IsNull());
    REQUIRE(scene.source->With<SceneComponent>(child.Value(), [&](SceneComponent& value) noexcept {
        if (auto moved = value.SetRelativeLocation(Vec3d(0.0, 0.0, ArchetypeHeight)); !moved) {
            return moved;
        }

        return value.AttachTo(root);
    }));
    const GuidTable guids{{child.Value(), {}}, {ChildNode, {}}};
    const ObjectHandle roots[] = {owner};
    auto archetype = scene.Make(roots, guids.Guids());
    REQUIRE(archetype);
    const uint32 address = CollectScene::AddressOf(*archetype, ChildNode);
    REQUIRE(address != 0);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    REQUIRE(
        scene.target->With<SceneComponent>(nodes[address - 1], [](SceneComponent& value) noexcept {
            return value.SetRelativeLocation(Vec3d(0.0, 0.0, OverrideHeight));
        }));
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    REQUIRE(set.values.Size() == 1);
    const Guid path[] = {FieldOf<SceneComponent>("relativeTransform"),
                         FieldOf<Transform>("translation")};
    CHECK(set.values[0].address == address);
    CHECK(SameGuids(set.values[0].path, path));

    const Quatd turned = Rotator<double>(0.0, ChangedYaw, 0.0).ToQuaternion();
    REQUIRE(scene.source->With<SceneComponent>(child.Value(), [&](SceneComponent& value) noexcept {
        return value.SetRelativeRotation(turned);
    }));
    auto changed = scene.Make(roots, guids.Guids());
    REQUIRE(changed);
    Array<ObjectHandle> again(scene.allocator);
    REQUIRE(scene.Spawn(changed, again, &set));
    CHECK(scene.spawnIssues.IsEmpty());
    auto read =
        scene.target->With<SceneComponent>(again[address - 1], [&](SceneComponent& value) noexcept {
            const Transform& transform = value.RelativeTransform();
            return transform.translation.z == OverrideHeight && transform.rotation.x == turned.x &&
                   transform.rotation.y == turned.y && transform.rotation.z == turned.z &&
                   transform.rotation.w == turned.w;
        });
    CHECK(read && read.Value());
}

// 배열은 원소 단위 override가 없다 — 원소 하나를 바꿔도 필드 통째 값 항목이다.
TEST(PrefabOverride_ArrayHasNoIndexOverride) {
    CollectScene scene(5);
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    REQUIRE(scene.source
                ->With<PrefabOverrideActor>(actor,
                                            [](PrefabOverrideActor& value) noexcept {
                                                for (int32 number = 1; number <= 3; ++number) {
                                                    if (!value.numbers.TryPushBack(number)) {
                                                        return false;
                                                    }
                                                }

                                                return true;
                                            })
                .Value());
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    REQUIRE(scene.target->With<PrefabOverrideActor>(
        nodes[0], [](PrefabOverrideActor& value) noexcept { value.numbers[1] = ArrayOverride; }));
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    REQUIRE(set.values.Size() == 1);
    const Guid path[] = {FieldOf<PrefabOverrideActor>("numbers")};
    CHECK(SameGuids(set.values[0].path, path));
    CHECK(set.keys.IsEmpty());
    Array<ObjectHandle> again(scene.allocator);
    REQUIRE(scene.Spawn(archetype, again, &set));
    auto read =
        scene.target->With<PrefabOverrideActor>(again[0], [](PrefabOverrideActor& value) noexcept {
            return value.numbers.Size() == 3 && value.numbers[0] == 1 &&
                   value.numbers[1] == ArrayOverride && value.numbers[2] == 3;
        });
    CHECK(read && read.Value());
}

// 소유 목록(Actor components) 차이는 값으로 기록하지 않는다(P4-D9) — 지운 Component는 removed다.
TEST(PrefabOverride_OwnedContainerNotOverridable) {
    CollectScene scene(6);
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    auto first = scene.source->AddComponent<PrefabEventComponent>(actor);
    auto second = scene.source->AddComponent<PrefabEventComponent>(actor);
    REQUIRE(first);
    REQUIRE(second);
    const GuidTable guids{{first.Value(), second.Value()}, {ChildNode, SecondNode}};
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots, guids.Guids());
    REQUIRE(archetype);
    const uint32 address = CollectScene::AddressOf(*archetype, SecondNode);
    REQUIRE(address != 0);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    REQUIRE(scene.target->DestroyComponent(nodes[address - 1]));
    // 파괴 요청은 프레임 끝에 정리된다 — 한 프레임 돌려 지운 노드로 만든다.
    REQUIRE(scene.target->Tick(FrameSeconds));
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    CHECK(set.values.IsEmpty());
    CHECK(set.keys.IsEmpty());
    REQUIRE(set.removed.Size() == 1);
    CHECK(set.removed[0] == address);
}

// Event 필드 바인딩 차이는 기록하지 않고 진단한다(P4-D11 — 바인딩 override는 PF5).
TEST(PrefabOverride_EventFieldReported) {
    CollectScene scene(7);
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    auto publisher = scene.source->AddComponent<PrefabEventComponent>(actor);
    REQUIRE(publisher);
    const GuidTable guids{{publisher.Value(), {}}, {ChildNode, {}}};
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots, guids.Guids());
    REQUIRE(archetype);
    const uint32 address = CollectScene::AddressOf(*archetype, ChildNode);
    REQUIRE(address != 0);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    auto add = scene.types.FindFunctionByName(GeneratedType<PrefabEventComponent>::Id(), "Add");
    REQUIRE(add);
    const Guid function = add.Value().Schema().id;
    const ObjectHandle component = nodes[address - 1];
    REQUIRE(scene.target
                ->With<PrefabEventComponent>(component,
                                             [&](PrefabEventComponent& value) noexcept {
                                                 return value.fired
                                                     .TryBind(scene.target->Objects(),
                                                              scene.target->Access(), component,
                                                              function)
                                                     .IsOk();
                                             })
                .Value());
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    CHECK(set.values.IsEmpty());
    CHECK(set.typeVersions.IsEmpty());
    REQUIRE(scene.issues.Size() == 1);
    CHECK(scene.issues[0].code == AssetDiagnosticCode::PrefabOverridePathInvalid);
    CHECK(scene.issues[0].kind == PrefabOverrideEntryKind::Value);
    CHECK(scene.issues[0].entry == PrefabOverrideBodyEntry);
    CHECK(scene.issues[0].node == ChildNode);
}

// 인스턴스 밖 객체를 가리키는 참조는 수집을 실패시킨다(빈 집합).
TEST(PrefabOverride_ExternalReferenceRejected) {
    CollectScene scene(8);
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const ObjectHandle outside = scene.Outside<PrefabOverrideActor>();
    REQUIRE(
        scene.target->With<PrefabOverrideActor>(nodes[0], [&](PrefabOverrideActor& value) noexcept {
            value.value = OverrideValue;
            return scene.target->Objects().SetReference(scene.target->Access(), nodes[0],
                                                        value.partner, outside);
        }));
    PrefabOverrideSet set(scene.allocator);
    AssetDiagnostic failure;
    auto collected = scene.Collect(*archetype, spawned.Value(), nodes.View(), set, &failure);
    REQUIRE(!collected);
    CHECK(collected.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::PrefabExternalReference);
    CHECK(failure.asset == CollectAsset);
    CHECK(set.values.IsEmpty());
    CHECK(set.addresses.IsEmpty());
}

// EditScope = Archetype 필드의 항목은 진단하고 값은 기록한다(3.11절 — 위치는 정렬 뒤 항목 위치).
TEST(PrefabOverride_EditScopeViolationReported) {
    CollectScene scene(9);
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    const Guid node = scene.NodeOf(actor);
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    REQUIRE(scene.target->With<PrefabOverrideActor>(
        nodes[0], [](PrefabOverrideActor& value) noexcept { value.value = OverrideValue; }));
    REQUIRE(scene.target->SetTickInterval(nodes[0], TickInterval));
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    REQUIRE(set.values.Size() == 2);
    const Guid tickField = FieldOf<Actor>("tickSettings");
    const Guid tickPath[] = {tickField, FieldOf<TickSettings>("intervalSeconds")};
    usize tickEntry = set.values.Size();
    for (usize index = 0; index < set.values.Size(); ++index) {
        if (set.values[index].path[0] == tickField) {
            tickEntry = index;
        }
    }

    REQUIRE(tickEntry < set.values.Size());
    CHECK(SameGuids(set.values[tickEntry].path, tickPath));
    REQUIRE(scene.issues.Size() == 1);
    CHECK(scene.issues[0].code == AssetDiagnosticCode::PrefabEditScopeViolation);
    CHECK(scene.issues[0].kind == PrefabOverrideEntryKind::Value);
    CHECK(scene.issues[0].entry == tickEntry);
    CHECK(scene.issues[0].node == node);
}

// 지운 노드는 부분 트리 꼭대기만 removed(오름차순)다. 선언 subobject 삭제와 실효 루트 0개는
// PrefabRemoveNotAllowed다.
TEST(PrefabOverride_RemovedNodesCollected) {
    CollectScene scene(10);
    REQUIRE(scene.ready);
    const ObjectHandle owner = scene.Author<SubobjectActor>();
    const ObjectHandle doomed = scene.Author<PrefabOverrideActor>();
    auto inner = scene.source->AddComponent<PrefabEventComponent>(doomed);
    auto loose = scene.source->AddComponent<PrefabEventComponent>(owner);
    REQUIRE(inner);
    REQUIRE(loose);
    const GuidTable guids{{inner.Value(), loose.Value()}, {ChildNode, SecondNode}};
    const ObjectHandle roots[] = {owner, doomed};
    auto archetype = scene.Make(roots, guids.Guids());
    REQUIRE(archetype);
    const uint32 doomedAddress = CollectScene::AddressOf(*archetype, scene.NodeOf(doomed));
    const uint32 looseAddress = CollectScene::AddressOf(*archetype, SecondNode);
    REQUIRE(doomedAddress != 0);
    REQUIRE(looseAddress != 0);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    REQUIRE(scene.target->DestroyActor(nodes[doomedAddress - 1]));
    REQUIRE(scene.target->DestroyComponent(nodes[looseAddress - 1]));
    REQUIRE(scene.target->Tick(FrameSeconds));
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    CHECK(set.values.IsEmpty());
    // 지운 Actor 아래 Component(inner)는 꼭대기가 아니라 빠진다.
    REQUIRE(set.removed.Size() == 2);
    const uint32 low = doomedAddress < looseAddress ? doomedAddress : looseAddress;
    const uint32 high = doomedAddress < looseAddress ? looseAddress : doomedAddress;
    CHECK(set.removed[0] == low);
    CHECK(set.removed[1] == high);

    // 선언 subobject 노드(SubobjectActor의 subobject)를 지운 입력은 거부한다.
    Array<ObjectHandle> fresh(scene.allocator);
    auto other = scene.Spawn(archetype, fresh);
    REQUIRE(other);
    usize declared = archetype->NodeInfo().Size();
    for (usize index = 0;
         index < archetype->NodeInfo().Size() && declared == archetype->NodeInfo().Size();
         ++index) {
        if (archetype->NodeInfo()[index].kind == PrefabNodeKind::ClassSubobject) {
            declared = index;
        }
    }

    REQUIRE(declared < archetype->NodeInfo().Size());
    Array<ObjectHandle> missing(scene.allocator);
    REQUIRE(missing.TryAppend(fresh.View()));
    missing[declared] = ObjectHandle{};
    AssetDiagnostic failure;
    auto rejected = scene.Collect(*archetype, other.Value(), missing.View(), set, &failure);
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::PrefabRemoveNotAllowed);
    CHECK(set.removed.IsEmpty());

    // 루트를 모두 지운 입력도 거부한다.
    Array<ObjectHandle> rootless(scene.allocator);
    REQUIRE(rootless.TryAppend(fresh.View()));
    for (const uint32 rootNode : archetype->Roots()) {
        rootless[rootNode] = ObjectHandle{};
    }

    auto empty = scene.Collect(*archetype, other.Value(), rootless.View(), set, &failure);
    REQUIRE(!empty);
    CHECK(failure.code == AssetDiagnosticCode::PrefabRemoveNotAllowed);
}

// Set·단일 값 Map은 key 단위(넣기·바꾸기·지우기)로, 값 struct Map은 필드 통째로 기록하고 spawn
// 왕복이 인스턴스 상태를 되살린다(P4-D8).
TEST(PrefabOverride_KeyedFieldsCollectedAsKeys) {
    CollectScene scene(11);
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    REQUIRE(scene.source
                ->With<PrefabOverrideActor>(
                    actor,
                    [](PrefabOverrideActor& value) noexcept {
                        return value.markers.Add(DropKey) && value.markers.Add(KeepKey) &&
                               value.scores.InsertOrAssign(DropKey, DropScore) &&
                               value.scores.InsertOrAssign(KeepKey, KeepScore) &&
                               value.byKey.InsertOrAssign(KeepKey, PointOf(ArchetypeValue));
                    })
                .Value());
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    REQUIRE(scene.target
                ->With<PrefabOverrideActor>(
                    nodes[0],
                    [](PrefabOverrideActor& value) noexcept {
                        return value.markers.Erase(DropKey) && value.markers.Add(NewKey) &&
                               value.scores.Erase(DropKey) &&
                               value.scores.InsertOrAssign(KeepKey, ChangedScore) &&
                               value.scores.InsertOrAssign(NewKey, NewScore) &&
                               value.byKey.InsertOrAssign(KeepKey, PointOf(OverrideValue));
                    })
                .Value());
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    REQUIRE(set.values.Size() == 1);
    const Guid byKeyPath[] = {FieldOf<PrefabOverrideActor>("byKey")};
    CHECK(SameGuids(set.values[0].path, byKeyPath));
    const Guid markersPath[] = {FieldOf<PrefabOverrideActor>("markers")};
    const Guid scoresPath[] = {FieldOf<PrefabOverrideActor>("scores")};
    usize markerKeys = 0;
    usize scoreKeys = 0;
    for (const PrefabKeyOverride& key : set.keys) {
        CHECK(key.keyKind == static_cast<uint32>(ValueKind::UInt32));
        const uint32 number = ReadU32(key.key);
        if (SameGuids(key.path, markersPath)) {
            ++markerKeys;
            CHECK(key.valueWireType == 0);
            CHECK(key.removed == (number == DropKey));
            CHECK(number == DropKey || number == NewKey);
        } else {
            REQUIRE(SameGuids(key.path, scoresPath));
            ++scoreKeys;
            if (number == DropKey) {
                CHECK(key.removed);
                CHECK(key.value.IsEmpty());
            } else {
                CHECK(!key.removed);
                CHECK(ReadI32Value(key.value) == (number == KeepKey ? ChangedScore : NewScore));
            }
        }
    }

    CHECK(markerKeys == 2);
    CHECK(scoreKeys == 3);
    Array<ObjectHandle> again(scene.allocator);
    REQUIRE(scene.Spawn(archetype, again, &set));
    CHECK(scene.spawnIssues.IsEmpty());
    auto read =
        scene.target->With<PrefabOverrideActor>(again[0], [](PrefabOverrideActor& value) noexcept {
            const int32* keep = value.scores.Find(KeepKey);
            const int32* added = value.scores.Find(NewKey);
            const PrefabOverridePoint* point = value.byKey.Find(KeepKey);
            return value.markers.Count() == 2 && value.markers.Contains(KeepKey) &&
                   value.markers.Contains(NewKey) && value.scores.Count() == 2 && keep != nullptr &&
                   *keep == ChangedScore && added != nullptr && *added == NewScore &&
                   point != nullptr && point->x == OverrideValue;
        });
    CHECK(read && read.Value());
    // 다시 수집하면 같은 집합이다(결정성).
    PrefabOverrideSet repeat(scene.allocator);
    PrefabSpawnResult result = Move(spawned.Value());
    REQUIRE(scene.Collect(*archetype, result, nodes.View(), repeat));
    CHECK(repeat.keys.Size() == set.keys.Size());
}

// 최상위 root는 원형 기준으로 판정한다(spawn 13.6.1절과 같은 집합): 원형에서 붙어 있던 root를 뗀
// 변경은 attachParent·relativeTransform 값으로 기록되고 왕복하며, 원형 최상위 root를 인스턴스
// 노드에 붙인 변경은 기록하지 않고 진단한다(PF5 앵커).
TEST(PrefabOverride_TopRootAttachJudgedFromArchetype) {
    CollectScene scene(12);
    REQUIRE(scene.ready);
    const ObjectHandle base = scene.Author<SubobjectActor>();
    const ObjectHandle hung = scene.Author<SubobjectActor>();
    const ObjectHandle unattached = scene.Author<SubobjectActor>();
    const ObjectHandle basePart =
        scene.source
            ->With<SubobjectActor>(base,
                                   [](SubobjectActor& value) noexcept { return value.Part(); })
            .Value();
    const ObjectHandle hungRoot = scene.RootOf(*scene.source, hung);
    REQUIRE(scene.source->With<SceneComponent>(
        hungRoot, [&](SceneComponent& value) noexcept { return value.AttachTo(basePart); }));
    const ObjectHandle roots[] = {base, hung, unattached};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const ObjectHandle baseActor =
        nodes[CollectScene::AddressOf(*archetype, scene.NodeOf(base)) - 1];
    const ObjectHandle hungActor =
        nodes[CollectScene::AddressOf(*archetype, scene.NodeOf(hung)) - 1];
    const ObjectHandle freeActor =
        nodes[CollectScene::AddressOf(*archetype, scene.NodeOf(unattached)) - 1];
    const ObjectHandle spawnedPart =
        scene.target
            ->With<SubobjectActor>(baseActor,
                                   [](SubobjectActor& value) noexcept { return value.Part(); })
            .Value();
    const ObjectHandle spawnedHungRoot = scene.RootOf(*scene.target, hungActor);
    const ObjectHandle spawnedFreeRoot = scene.RootOf(*scene.target, freeActor);
    uint32 hungAddress = 0;
    uint32 freeAddress = 0;
    for (usize index = 0; index < nodes.Size(); ++index) {
        hungAddress =
            nodes[index] == spawnedHungRoot ? static_cast<uint32>(index + 1) : hungAddress;
        freeAddress =
            nodes[index] == spawnedFreeRoot ? static_cast<uint32>(index + 1) : freeAddress;
    }

    REQUIRE(hungAddress != 0);
    REQUIRE(freeAddress != 0);
    // 원형에서 붙어 있던 root를 떼어 옮기고, 원형 최상위 root를 인스턴스 노드에 붙인다.
    REQUIRE(scene.target->With<SceneComponent>(spawnedHungRoot, [](SceneComponent& value) noexcept {
        if (auto detached = value.Detach(); !detached) {
            return detached;
        }

        return value.SetRelativeLocation(Vec3d(0.0, 0.0, OverrideHeight));
    }));
    REQUIRE(
        scene.target->With<SceneComponent>(spawnedFreeRoot, [&](SceneComponent& value) noexcept {
            return value.AttachTo(spawnedPart);
        }));
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    const Guid attachField = FieldOf<SceneComponent>("attachParent");
    const Guid transformField = FieldOf<SceneComponent>("relativeTransform");
    bool hungAttach = false;
    bool hungMoved = false;
    for (const PrefabValueOverride& value : set.values) {
        CHECK(value.address != freeAddress);
        if (value.address == hungAddress) {
            hungAttach = hungAttach || value.path[0] == attachField;
            hungMoved = hungMoved || value.path[0] == transformField;
        }
    }

    CHECK(hungAttach);
    CHECK(hungMoved);
    REQUIRE(scene.issues.Size() == 1);
    CHECK(scene.issues[0].code == AssetDiagnosticCode::PrefabOverridePathInvalid);
    CHECK(scene.issues[0].entry == PrefabOverrideBodyEntry);
    CHECK(scene.issues[0].node == archetype->NodeInfo()[freeAddress - 1].node);

    // 왕복: 뗀 root는 부모 없이 옮긴 자리다(attachParent 항목이 relativeTransform보다 먼저 와도
    // 최상위 root 판정은 원형 기준이라 거부되지 않는다).
    Array<ObjectHandle> again(scene.allocator);
    REQUIRE(scene.Spawn(archetype, again, &set));
    auto read = scene.target->With<SceneComponent>(
        again[hungAddress - 1], [](SceneComponent& value) noexcept {
            return value.Parent().IsNull() &&
                   value.RelativeTransform().translation.z == OverrideHeight;
        });
    CHECK(read && read.Value());
}

// 같은 프레임의 World 파괴 요청(정리 전)도 지운 노드다 — 삭제가 빠지지 않는다.
TEST(PrefabOverride_SameFrameDestroyCollected) {
    CollectScene scene(13);
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    const ObjectHandle doomed = scene.Author<PrefabOverrideActor>();
    auto component = scene.source->AddComponent<PrefabEventComponent>(actor);
    auto inner = scene.source->AddComponent<PrefabEventComponent>(doomed);
    REQUIRE(component);
    REQUIRE(inner);
    const GuidTable guids{{component.Value(), inner.Value()}, {ChildNode, SecondNode}};
    const ObjectHandle roots[] = {actor, doomed};
    auto archetype = scene.Make(roots, guids.Guids());
    REQUIRE(archetype);
    const uint32 componentAddress = CollectScene::AddressOf(*archetype, ChildNode);
    const uint32 doomedAddress = CollectScene::AddressOf(*archetype, scene.NodeOf(doomed));
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    REQUIRE(scene.target->DestroyComponent(nodes[componentAddress - 1]));
    REQUIRE(scene.target->DestroyActor(nodes[doomedAddress - 1]));
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    REQUIRE(set.removed.Size() == 2);
    const uint32 low = componentAddress < doomedAddress ? componentAddress : doomedAddress;
    const uint32 high = componentAddress < doomedAddress ? doomedAddress : componentAddress;
    CHECK(set.removed[0] == low);
    CHECK(set.removed[1] == high);
}

// spawn이 만들지 않는 원형 바인딩(지운 노드 대상)은 Event 차이가 아니다 — 고치지 않은 Event에
// 진단이 없고, 수집 → spawn → 수집이 같은 집합이다.
TEST(PrefabOverride_EventDroppedBindingsNotReported) {
    CollectScene scene(14);
    REQUIRE(scene.ready);
    const ObjectHandle publisherActor = scene.Author<PrefabOverrideActor>();
    const ObjectHandle listenerActor = scene.Author<PrefabOverrideActor>();
    auto publisher = scene.source->AddComponent<PrefabEventComponent>(publisherActor);
    auto listener = scene.source->AddComponent<PrefabEventComponent>(listenerActor);
    REQUIRE(publisher);
    REQUIRE(listener);
    auto add = scene.types.FindFunctionByName(GeneratedType<PrefabEventComponent>::Id(), "Add");
    REQUIRE(add);
    const Guid function = add.Value().Schema().id;
    REQUIRE(scene.source
                ->With<PrefabEventComponent>(publisher.Value(),
                                             [&](PrefabEventComponent& value) noexcept {
                                                 return value.fired
                                                     .TryBind(scene.source->Objects(),
                                                              scene.source->Access(),
                                                              listener.Value(), function)
                                                     .IsOk();
                                             })
                .Value());
    const GuidTable guids{{publisher.Value(), listener.Value()}, {ChildNode, SecondNode}};
    const ObjectHandle roots[] = {publisherActor, listenerActor};
    auto archetype = scene.Make(roots, guids.Guids());
    REQUIRE(archetype);
    const uint32 listenerAddress = CollectScene::AddressOf(*archetype, scene.NodeOf(listenerActor));
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    // 고치지 않은 바인딩은 진단이 없다.
    PrefabOverrideSet untouched(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), untouched));
    CHECK(scene.issues.IsEmpty());
    REQUIRE(scene.target->DestroyActor(nodes[listenerAddress - 1]));
    REQUIRE(scene.target->Tick(FrameSeconds));
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    CHECK(scene.issues.IsEmpty());
    REQUIRE(set.removed.Size() == 1);
    CHECK(set.removed[0] == listenerAddress);
    Array<ObjectHandle> again(scene.allocator);
    auto respawned = scene.Spawn(archetype, again, &set);
    REQUIRE(respawned);
    PrefabOverrideSet repeat(scene.allocator);
    REQUIRE(scene.Collect(*archetype, respawned.Value(), again.View(), repeat));
    CHECK(scene.issues.IsEmpty());
    REQUIRE(repeat.removed.Size() == 1);
    CHECK(repeat.removed[0] == listenerAddress);
    CHECK(repeat.values.IsEmpty());
}

// 입력 검사: 노드 수, 추가 루트(원형 노드·Actor 아닌 객체·NodeGuid 없음·겹침), 다른 Registry, 타입
// 불일치, 같은 handle 중복.
TEST(PrefabOverride_CollectInputRejected) {
    CollectScene scene(15);
    REQUIRE(scene.ready);
    const ObjectHandle first = scene.Author<PrefabOverrideActor>();
    const ObjectHandle second = scene.Author<PrefabOverrideActor>();
    const ObjectHandle roots[] = {first, second};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    PrefabOverrideSet set(scene.allocator);
    auto collect = [&](const PrefabCollectInput& input) noexcept {
        return CollectPrefabOverrides(*scene.prefabs, *archetype, input, set, &scene.issues);
    };
    PrefabCollectInput input;
    input.instanceGuid = spawned.Value().instanceGuid;
    input.nodes = Span<const ObjectHandle>(nodes.Data(), 1);
    auto shortNodes = collect(input);
    REQUIRE(!shortNodes);
    CHECK(shortNodes.Error() == ErrorCode::InvalidArgument);

    input.nodes = nodes.View();
    const ObjectHandle archetypeRoot[] = {nodes[0]};
    input.addedRoots = archetypeRoot;
    auto archetypeAdded = collect(input);
    REQUIRE(!archetypeAdded);
    CHECK(archetypeAdded.Error() == ErrorCode::InvalidArgument);

    const ObjectHandle stranger = scene.Outside<SubobjectActor>();
    const ObjectHandle strangerRoot[] = {scene.RootOf(*scene.target, stranger)};
    input.addedRoots = strangerRoot;
    auto componentAdded = collect(input);
    REQUIRE(!componentAdded);
    CHECK(componentAdded.Error() == ErrorCode::InvalidArgument);

    const ObjectHandle strangerActor[] = {stranger};
    input.addedRoots = strangerActor;
    auto unguided = collect(input);
    REQUIRE(!unguided);
    CHECK(unguided.Error() == ErrorCode::InvalidArgument);

    AddedGuids archetypeGuid;
    archetypeGuid.Add(stranger, archetype->NodeInfo()[0].node);
    input.guids = archetypeGuid.Guids();
    AssetDiagnostic failure;
    auto duplicate =
        CollectPrefabOverrides(*scene.prefabs, *archetype, input, set, &scene.issues, &failure);
    REQUIRE(!duplicate);
    CHECK(duplicate.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::PrefabDuplicateNodeGuid);
    input.addedRoots = {};
    input.guids = {};

    Array<ObjectHandle> changed(scene.allocator);
    REQUIRE(changed.TryAppend(nodes.View()));
    input.nodes = changed.View();
    changed[1] = first;
    auto foreign = collect(input);
    REQUIRE(!foreign);
    CHECK(foreign.Error() == ErrorCode::WrongContext);

    changed[1] = scene.Outside<SaveActor>();
    auto mismatched = collect(input);
    REQUIRE(!mismatched);
    CHECK(mismatched.Error() == ErrorCode::InvalidArgument);

    changed[1] = changed[0];
    auto repeated = collect(input);
    REQUIRE(!repeated);
    CHECK(repeated.Error() == ErrorCode::InvalidArgument);
    CHECK(set.addresses.IsEmpty());
}

// 선언 subobject 노드의 값은 소유 클래스 subobject 기본값과 비교한다(기본값 그대로면 기록 없음).
TEST(PrefabOverride_DeclaredSubobjectValueCollected) {
    CollectScene scene(16);
    REQUIRE(scene.ready);
    const ObjectHandle owner = scene.Author<SubobjectActor>();
    const ObjectHandle roots[] = {owner};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const ObjectHandle part =
        scene.target
            ->With<SubobjectActor>(nodes[0],
                                   [](SubobjectActor& value) noexcept { return value.Part(); })
            .Value();
    uint32 address = 0;
    for (usize index = 0; index < nodes.Size(); ++index) {
        address = nodes[index] == part ? static_cast<uint32>(index + 1) : address;
    }

    REQUIRE(address != 0);
    REQUIRE(archetype->NodeInfo()[address - 1].kind == PrefabNodeKind::ClassSubobject);
    PrefabOverrideSet untouched(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), untouched));
    ExpectEmpty(untouched, *archetype);
    REQUIRE(scene.target->With<SubobjectSceneComponent>(
        part, [](SubobjectSceneComponent& value) noexcept { value.setting = OverrideValue; }));
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    REQUIRE(set.values.Size() == 1);
    const Guid path[] = {FieldOf<SubobjectSceneComponent>("setting")};
    CHECK(set.values[0].address == address);
    CHECK(SameGuids(set.values[0].path, path));
    Array<ObjectHandle> again(scene.allocator);
    REQUIRE(scene.Spawn(archetype, again, &set));
    auto read = scene.target->With<SubobjectSceneComponent>(
        again[address - 1],
        [](SubobjectSceneComponent& value) noexcept { return value.setting == OverrideValue; });
    CHECK(read && read.Value());
}

// 순서만 다른 Set은 항목이 없고(typeVersions 행도 없다), 비운 Map은 원형 key마다 지우기다.
TEST(PrefabOverride_KeyedOrderOnlyAndEmptied) {
    CollectScene scene(17);
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    REQUIRE(scene.source
                ->With<PrefabOverrideActor>(
                    actor,
                    [](PrefabOverrideActor& value) noexcept {
                        return value.markers.Add(DropKey) && value.markers.Add(KeepKey) &&
                               value.scores.InsertOrAssign(DropKey, DropScore) &&
                               value.scores.InsertOrAssign(KeepKey, KeepScore);
                    })
                .Value());
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    REQUIRE(scene.target
                ->With<PrefabOverrideActor>(nodes[0],
                                            [](PrefabOverrideActor& value) noexcept {
                                                return value.markers.Erase(DropKey) &&
                                                       value.markers.Add(DropKey);
                                            })
                .Value());
    PrefabOverrideSet reordered(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), reordered));
    ExpectEmpty(reordered, *archetype);
    REQUIRE(scene.target
                ->With<PrefabOverrideActor>(nodes[0],
                                            [](PrefabOverrideActor& value) noexcept {
                                                return value.scores.Erase(DropKey) &&
                                                       value.scores.Erase(KeepKey);
                                            })
                .Value());
    PrefabOverrideSet emptied(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), emptied));
    REQUIRE(emptied.keys.Size() == 2);
    for (const PrefabKeyOverride& key : emptied.keys) {
        CHECK(key.removed);
        CHECK(key.valueWireType == 0);
        CHECK(key.value.IsEmpty());
    }

    CHECK(emptied.typeVersions.Size() == 1);
}

// 명시 단위·key는 원형과 같아도 기록하고, 원형을 바꿔 다시 spawn해도 명시 값이 남는다(13.8.1절 —
// 3.5절 D16). 원형에 없는 key의 명시는 지움, 최상위 root 배치 필드 명시는 진단이다. 명시 집합은
// key 단위 필드·spawn이 정하는 필드·Event를 단위로 받지 않고 key 종류·정규형을 검사한다.
TEST(PrefabOverride_SameValueExplicitOverrideIsKept) {
    CollectScene scene(18);
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    const ObjectHandle holder = scene.Author<SubobjectActor>();
    REQUIRE(scene.source
                ->With<PrefabOverrideActor>(
                    actor,
                    [](PrefabOverrideActor& value) noexcept {
                        value.value = ArchetypeValue;
                        value.point.x = ArchetypePointX;
                        return value.scores.InsertOrAssign(KeepKey, KeepScore).IsOk();
                    })
                .Value());
    const ObjectHandle roots[] = {actor, holder};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    const uint32 actorAddress = CollectScene::AddressOf(*archetype, scene.NodeOf(actor));
    const uint32 holderAddress = CollectScene::AddressOf(*archetype, scene.NodeOf(holder));
    REQUIRE(actorAddress != 0);
    REQUIRE(holderAddress != 0);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const ObjectHandle holderRoot = scene.RootOf(*scene.target, nodes[holderAddress - 1]);
    uint32 rootAddress = 0;
    for (usize index = 0; index < nodes.Size(); ++index) {
        rootAddress = nodes[index] == holderRoot ? static_cast<uint32>(index + 1) : rootAddress;
    }

    REQUIRE(rootAddress != 0);
    const Guid actorGuid = archetype->NodeInfo()[actorAddress - 1].node;
    const Guid rootGuid = archetype->NodeInfo()[rootAddress - 1].node;
    auto lease = scene.types.Acquire(GeneratedType<PrefabOverrideActor>::Id());
    REQUIRE(lease);
    auto eventLease = scene.types.Acquire(GeneratedType<PrefabEventComponent>::Id());
    REQUIRE(eventLease);
    auto rootLease = [&]() noexcept {
        ObjectAccessScope scope(scene.target->Access());
        return scene.target->Objects().AcquireType(scene.target->Access(), holderRoot);
    }();
    REQUIRE(rootLease);
    const Guid valueField = FieldOf<PrefabOverrideActor>("value");
    const Guid pointField = FieldOf<PrefabOverrideActor>("point");
    const Guid scoresField = FieldOf<PrefabOverrideActor>("scores");
    PrefabExplicitOverrides explicitOverrides(scene.allocator);
    // 단위 거부: key 단위 필드(원소 단계도 그 필드로 자른다)·entityGuid·소유 목록·복제 제외·
    // Event, node 0.
    const Guid rejected[] = {scoresField, FieldOf<PrefabOverrideActor>("entityGuid"),
                             GeneratedType<PrefabOverrideActor>::Schema().subobjectListField,
                             FieldOf<PrefabOverrideActor>("cached")};
    for (const Guid& field : rejected) {
        const PathStep steps[] = {{field}};
        auto added = explicitOverrides.Add(actorGuid, lease.Value(), steps);
        REQUIRE(!added);
        CHECK(added.Error() == ErrorCode::InvalidArgument);
    }

    const PathStep eventSteps[] = {{FieldOf<PrefabEventComponent>("fired")}};
    CHECK(explicitOverrides.Add(actorGuid, eventLease.Value(), eventSteps).Error() ==
          ErrorCode::InvalidArgument);
    const PathStep valueSteps[] = {{valueField}};
    CHECK(explicitOverrides.Add(Guid{}, lease.Value(), valueSteps).Error() ==
          ErrorCode::InvalidArgument);
    // key 거부: key 단위 아닌 필드·복제 제외 Set, 종류 다름, 정규형 아님, 스키마에 없는 필드.
    const Array<uint8> keepWire = U32Key(scene.allocator, KeepKey);
    const PathKey keep{ValueKind::UInt32, keepWire.View()};
    CHECK(explicitOverrides.AddKey(actorGuid, lease.Value(), valueField, keep).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(
        explicitOverrides
            .AddKey(actorGuid, lease.Value(), FieldOf<PrefabOverrideActor>("skippedMarkers"), keep)
            .Error() == ErrorCode::InvalidArgument);
    CHECK(explicitOverrides
              .AddKey(actorGuid, lease.Value(), scoresField,
                      PathKey{ValueKind::Int32, keepWire.View()})
              .Error() == ErrorCode::TypeMismatch);
    const uint8 shortWire[] = {1, 0, 0};
    CHECK(explicitOverrides
              .AddKey(actorGuid, lease.Value(), scoresField,
                      PathKey{ValueKind::UInt32, Span<const uint8>(shortWire)})
              .Error() == ErrorCode::InvalidArgument);
    CHECK(explicitOverrides.AddKey(actorGuid, lease.Value(), ChildNode, keep).Error() ==
          ErrorCode::NotFound);
    CHECK(explicitOverrides.IsEmpty());
    // 원형과 같은 값·struct(잎 멤버로 펼친다)·Map 값, 원형에 없는 key, 최상위 root Transform.
    const PathStep pointSteps[] = {{pointField}};
    REQUIRE(explicitOverrides.Add(actorGuid, lease.Value(), valueSteps));
    REQUIRE(explicitOverrides.Add(actorGuid, lease.Value(), pointSteps));
    REQUIRE(explicitOverrides.AddKey(actorGuid, lease.Value(), scoresField, keep));
    REQUIRE(explicitOverrides.AddKey(actorGuid, lease.Value(), scoresField, keep));
    const Array<uint8> newWire = U32Key(scene.allocator, NewKey);
    REQUIRE(explicitOverrides.AddKey(actorGuid, lease.Value(), scoresField,
                                     PathKey{ValueKind::UInt32, newWire.View()}));
    const PathStep transformSteps[] = {{FieldOf<SceneComponent>("relativeTransform")}};
    REQUIRE(explicitOverrides.Add(rootGuid, rootLease.Value(), transformSteps));
    // 주소 표에 없는 NodeGuid의 명시 항목은 쓰지 않는다(인스턴스에 그 노드가 없다 — 진단 없음).
    REQUIRE(explicitOverrides.Add(ChildNode, lease.Value(), valueSteps));
    REQUIRE(explicitOverrides.Units(actorGuid) != nullptr);
    CHECK(explicitOverrides.Units(actorGuid)->Count() == 3);
    CHECK(explicitOverrides.Keys(actorGuid).Size() == 2);
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(
        scene.Collect(*archetype, spawned.Value(), nodes.View(), set, nullptr, &explicitOverrides));
    REQUIRE(set.values.Size() == 3);
    for (const PrefabValueOverride& value : set.values) {
        CHECK(value.address == actorAddress);
        CHECK(value.path[0] == valueField || value.path[0] == pointField);
    }

    const Guid scoresPath[] = {scoresField};
    const PrefabKeyOverride* kept = FindKey(set, scoresPath, KeepKey);
    REQUIRE(kept != nullptr);
    CHECK(!kept->removed);
    CHECK(ReadI32Value(kept->value) == KeepScore);
    const PrefabKeyOverride* absent = FindKey(set, scoresPath, NewKey);
    REQUIRE(absent != nullptr);
    CHECK(absent->removed);
    CHECK(set.keys.Size() == 2);
    CHECK(set.typeVersions.Size() == 1);
    REQUIRE(scene.issues.Size() == 1);
    CHECK(scene.issues[0].code == AssetDiagnosticCode::PrefabOverridePathInvalid);
    CHECK(scene.issues[0].kind == PrefabOverrideEntryKind::Value);
    CHECK(scene.issues[0].entry == PrefabOverrideBodyEntry);
    CHECK(scene.issues[0].node == rootGuid);
    // 원형을 바꿔도 명시 값이 남고, 원형이 더한 key는 지운 채다.
    REQUIRE(scene.source
                ->With<PrefabOverrideActor>(
                    actor,
                    [](PrefabOverrideActor& value) noexcept {
                        value.value = OverrideValue;
                        value.point.x = ChangedPointX;
                        return value.scores.InsertOrAssign(KeepKey, ChangedScore) &&
                               value.scores.InsertOrAssign(NewKey, NewScore);
                    })
                .Value());
    auto changed = scene.Make(roots);
    REQUIRE(changed);
    Array<ObjectHandle> again(scene.allocator);
    REQUIRE(scene.Spawn(changed, again, &set));
    CHECK(scene.spawnIssues.IsEmpty());
    auto read = scene.target->With<PrefabOverrideActor>(
        again[actorAddress - 1], [](PrefabOverrideActor& value) noexcept {
            const int32* score = value.scores.Find(KeepKey);
            return value.value == ArchetypeValue && value.point.x == ArchetypePointX &&
                   value.scores.Count() == 1 && score != nullptr && *score == KeepScore;
        });
    CHECK(read && read.Value());
    // 지우기: 단위·key를 모두 지우면 노드 항목이 빠지고, Forget은 노드째 지운다.
    REQUIRE(explicitOverrides.Remove(actorGuid, lease.Value(), pointSteps));
    CHECK(explicitOverrides.Units(actorGuid)->Count() == 1);
    REQUIRE(explicitOverrides.Remove(actorGuid, lease.Value(), valueSteps));
    CHECK(explicitOverrides.Units(actorGuid) == nullptr);
    explicitOverrides.RemoveKey(actorGuid, scoresField, keep);
    CHECK(explicitOverrides.Keys(actorGuid).Size() == 1);
    explicitOverrides.RemoveKey(actorGuid, scoresField, PathKey{ValueKind::UInt32, newWire.View()});
    CHECK(explicitOverrides.Keys(actorGuid).IsEmpty());
    explicitOverrides.Forget(rootGuid);
    CHECK(!explicitOverrides.IsEmpty());
    explicitOverrides.Forget(ChildNode);
    CHECK(explicitOverrides.IsEmpty());
}

// 텍스트 대입 묶음 게시의 옛 값으로 Map·Set key 넣기·바꾸기·지우기를 명시 key로 뽑는다(13.8.1절).
// key 단위가 아닌 단위는 무동작이고, 값을 원형과 같게 되돌린 뒤에도 명시 key로 기록한다.
TEST(PrefabOverride_MapKeyAddChangeRemoveExtractedFromPublish) {
    CollectScene scene(19);
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    REQUIRE(scene.source
                ->With<PrefabOverrideActor>(
                    actor,
                    [](PrefabOverrideActor& value) noexcept {
                        value.value = ArchetypeValue;
                        return value.markers.Add(KeepKey) &&
                               value.scores.InsertOrAssign(DropKey, DropScore) &&
                               value.scores.InsertOrAssign(KeepKey, KeepScore);
                    })
                .Value());
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const ObjectHandle instance = nodes[0];
    const Guid actorGuid = archetype->NodeInfo()[0].node;
    PrefabExplicitOverrides explicitOverrides(scene.allocator);
    {
        ObjectRegistry& registry = scene.target->Objects();
        const ObjectAccessContext access = scene.target->Access();
        ObjectAccessScope scope(access);
        const TextAssignment inputs[] = {{AssignmentKind::Set, "scores[3]", "30", 0},
                                         {AssignmentKind::Set, "scores[2]", "25", 1},
                                         {AssignmentKind::Erase, "scores[1]", "", 2},
                                         {AssignmentKind::Set, "markers[3]", "", 3},
                                         {AssignmentKind::Set, "value", "40", 4}};
        TextCodecOptions options;
        TextDiagnostics diagnostics(scene.allocator);
        auto prepared = PrepareAssignments(AssignmentTarget::Live(registry, access, instance),
                                           inputs, options, diagnostics);
        REQUIRE(prepared);
        auto published = prepared.Value().Publish();
        REQUIRE(published);
        CHECK(published.Value().UnitCount() == 3);
        for (usize index = 0; index < published.Value().UnitCount(); ++index) {
            REQUIRE(RecordPrefabKeyChanges(explicitOverrides, actorGuid, registry, access, instance,
                                           published.Value().UnitPath(index),
                                           published.Value().OldValue(index)));
        }
    }

    CHECK(explicitOverrides.Units(actorGuid) == nullptr);
    const Span<const PrefabExplicitKey> keys = explicitOverrides.Keys(actorGuid);
    REQUIRE(keys.Size() == 4);
    const Guid markersField = FieldOf<PrefabOverrideActor>("markers");
    const Guid scoresField = FieldOf<PrefabOverrideActor>("scores");
    usize markerKeys = 0;
    usize scoreKeys = 0;
    for (const PrefabExplicitKey& key : keys) {
        CHECK(key.keyKind == static_cast<uint32>(ValueKind::UInt32));
        const uint32 number = ReadU32(key.key);
        if (key.field == markersField) {
            ++markerKeys;
            CHECK(number == NewKey);
        } else {
            REQUIRE(key.field == scoresField);
            ++scoreKeys;
            CHECK((number == DropKey || number == KeepKey || number == NewKey));
        }
    }

    CHECK(markerKeys == 1);
    CHECK(scoreKeys == 3);
    // 바꾼 값을 원형과 같게 되돌려도 명시 key라 기록한다.
    REQUIRE(scene.target
                ->With<PrefabOverrideActor>(
                    instance,
                    [](PrefabOverrideActor& value) noexcept {
                        return value.scores.InsertOrAssign(KeepKey, KeepScore).IsOk();
                    })
                .Value());
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(
        scene.Collect(*archetype, spawned.Value(), nodes.View(), set, nullptr, &explicitOverrides));
    CHECK(scene.issues.IsEmpty());
    REQUIRE(set.values.Size() == 1);
    CHECK(set.values[0].path[0] == FieldOf<PrefabOverrideActor>("value"));
    const Guid scoresPath[] = {scoresField};
    const Guid markersPath[] = {markersField};
    const PrefabKeyOverride* dropped = FindKey(set, scoresPath, DropKey);
    const PrefabKeyOverride* kept = FindKey(set, scoresPath, KeepKey);
    const PrefabKeyOverride* added = FindKey(set, scoresPath, NewKey);
    const PrefabKeyOverride* marker = FindKey(set, markersPath, NewKey);
    REQUIRE(dropped != nullptr);
    REQUIRE(kept != nullptr);
    REQUIRE(added != nullptr);
    REQUIRE(marker != nullptr);
    CHECK(dropped->removed);
    CHECK(!kept->removed);
    CHECK(ReadI32Value(kept->value) == KeepScore);
    CHECK(!added->removed);
    CHECK(ReadI32Value(added->value) == NewScore);
    CHECK(!marker->removed);
    CHECK(set.keys.Size() == 4);
    // 명시 없이 수집하면 되돌린 key는 차이가 아니다.
    PrefabOverrideSet plain(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), plain));
    CHECK(FindKey(plain, scoresPath, KeepKey) == nullptr);
    CHECK(plain.keys.Size() == 3);
}

// 문자열·Name key의 명시 key 왕복이다(13.8.1절 — 명시 key 정규형 byte가 저장 Record key byte와
// 같아야 수집이 인스턴스 항목을 찾는다. 다르면 명시 key가 지움으로 기록되어 항목이 사라진다).
// Name은 표시 문자열(번호 접미 `Silver_3`·None 포함), 직접 AddKey한 String key도 같다.
TEST(PrefabOverride_StringAndNameExplicitKeysRoundTrip) {
    CollectScene scene(20);
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    const TextAssignment authored[] = {{AssignmentKind::Set, "words[\"alpha\"]", "", 0},
                                       {AssignmentKind::Set, "words[\"gamma\"]", "", 1},
                                       {AssignmentKind::Set, "nameScores[Gold]", "1", 2}};
    REQUIRE(ApplyText(*scene.source, actor, authored, scene.allocator));
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const Guid actorGuid = archetype->NodeInfo()[0].node;
    PrefabExplicitOverrides explicitOverrides(scene.allocator);
    const TextAssignment edits[] = {{AssignmentKind::Erase, "words[\"alpha\"]", "", 0},
                                    {AssignmentKind::Set, "words[\"beta\"]", "", 1},
                                    {AssignmentKind::Set, "nameScores[Gold]", "2", 2},
                                    {AssignmentKind::Set, "nameScores[Silver_3]", "5", 3},
                                    {AssignmentKind::Set, "nameScores[None]", "7", 4}};
    REQUIRE(
        ApplyText(*scene.target, nodes[0], edits, scene.allocator, &explicitOverrides, actorGuid));
    // 원형과 인스턴스 모두 가진 String key를 직접 명시한다.
    auto lease = scene.types.Acquire(GeneratedType<PrefabOverrideActor>::Id());
    REQUIRE(lease);
    Array<uint8> gammaWire(scene.allocator);
    PathKeyValue gamma;
    gamma.kind = ValueKind::Utf8String;
    gamma.text = "gamma";
    REQUIRE(AppendPathKey(gamma, gammaWire));
    const Guid wordsField = FieldOf<PrefabOverrideActor>("words");
    const Guid nameScoresField = FieldOf<PrefabOverrideActor>("nameScores");
    REQUIRE(explicitOverrides.AddKey(actorGuid, lease.Value(), wordsField,
                                     PathKey{ValueKind::Utf8String, gammaWire.View()}));
    CHECK(explicitOverrides.Keys(actorGuid).Size() == 6);
    // Gold를 원형 값으로 되돌린다(명시 key라 계속 기록된다).
    const TextAssignment revert[] = {{AssignmentKind::Set, "nameScores[Gold]", "1", 0}};
    REQUIRE(ApplyText(*scene.target, nodes[0], revert, scene.allocator));
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(
        scene.Collect(*archetype, spawned.Value(), nodes.View(), set, nullptr, &explicitOverrides));
    CHECK(scene.issues.IsEmpty());
    CHECK(set.values.IsEmpty());
    REQUIRE(set.keys.Size() == 6);
    usize wordKeys = 0;
    usize wordRemoved = 0;
    usize nameKeys = 0;
    for (const PrefabKeyOverride& key : set.keys) {
        if (key.path[0] == wordsField) {
            ++wordKeys;
            wordRemoved += key.removed ? 1 : 0;
            CHECK(key.keyKind == static_cast<uint32>(ValueKind::Utf8String));
        } else {
            REQUIRE(key.path[0] == nameScoresField);
            ++nameKeys;
            CHECK(!key.removed);
            CHECK(key.keyKind == static_cast<uint32>(ValueKind::Name));
        }
    }

    CHECK(wordKeys == 3);
    CHECK(wordRemoved == 1);
    CHECK(nameKeys == 3);
    // 다시 spawn하면 인스턴스 상태가 되살아나고, 다시 수집하면 같은 key 항목이다.
    Array<ObjectHandle> again(scene.allocator);
    auto respawned = scene.Spawn(archetype, again, &set);
    REQUIRE(respawned);
    CHECK(scene.spawnIssues.IsEmpty());
    auto counts =
        scene.target->With<PrefabOverrideActor>(again[0], [](PrefabOverrideActor& value) noexcept {
            return value.words.Count() == 2 && value.nameScores.Count() == 3;
        });
    CHECK(counts && counts.Value());
    PrefabOverrideSet repeat(scene.allocator);
    REQUIRE(scene.Collect(*archetype, respawned.Value(), again.View(), repeat, nullptr,
                          &explicitOverrides));
    CHECK(SameKeyEntries(set, repeat));
}

// 수집 → override spawn → 수집이 같은 집합이다(13.7.2절): 원형 Actor에 더한 Component, 추가 Actor
// 둘(선언 subobject 포함), 추가 Actor를 가리키는 참조·SoftEntityId. 추가 Actor의 entityGuid와
// 복제 제외 필드는 기록하지 않고(spawn이 정한다), 다시 spawn한 추가 Actor의 entityGuid는 NodeGuid
// 파생 ID다.
TEST(PrefabOverride_CollectSpawnCollectSameBytes) {
    CollectScene scene(21);
    REQUIRE(scene.ready);
    const ObjectHandle pointer = scene.Author<SaveActor>();
    const ObjectHandle holder = scene.Author<PrefabOverrideActor>();
    const ObjectHandle roots[] = {pointer, holder};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    const uint32 pointerAddress = CollectScene::AddressOf(*archetype, scene.NodeOf(pointer));
    const uint32 holderAddress = CollectScene::AddressOf(*archetype, scene.NodeOf(holder));
    REQUIRE(pointerAddress != 0);
    REQUIRE(holderAddress != 0);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const ObjectHandle pointerInstance = nodes[pointerAddress - 1];
    const ObjectHandle holderInstance = nodes[holderAddress - 1];
    auto component = scene.target->AddComponent<PrefabEventComponent>(holderInstance);
    REQUIRE(component);
    REQUIRE(scene.target->With<PrefabEventComponent>(
        component.Value(),
        [](PrefabEventComponent& value) noexcept { value.total = OverrideValue; }));
    const ObjectHandle mover = scene.Outside<PrefabOverrideActor>();
    REQUIRE(scene.target->With<PrefabOverrideActor>(mover, [](PrefabOverrideActor& value) noexcept {
        value.value = OverrideValue;
        value.cached = CachedValue;
    }));
    const ObjectHandle builder = scene.Outside<SubobjectActor>();
    const ObjectHandle builderPart =
        scene.target
            ->With<SubobjectActor>(builder,
                                   [](SubobjectActor& value) noexcept { return value.Part(); })
            .Value();
    REQUIRE(scene.target->With<SubobjectSceneComponent>(
        builderPart,
        [](SubobjectSceneComponent& value) noexcept { value.setting = ChangedPointX; }));
    auto moverEntity = scene.target->With<Actor>(
        mover, [](Actor& value) noexcept { return value.GetEntityGuid(); });
    REQUIRE(moverEntity);
    REQUIRE(scene.target->With<SaveActor>(pointerInstance, [&](SaveActor& value) noexcept {
        value.target.entity = moverEntity.Value();
    }));
    REQUIRE(scene.target->With<PrefabOverrideActor>(
        holderInstance, [&](PrefabOverrideActor& value) noexcept {
            return scene.target->Objects().SetReference(scene.target->Access(), holderInstance,
                                                        value.partner, mover);
        }));
    constexpr Guid ComponentNode{0x50434f45, 1};
    constexpr Guid MoverNode{0x50434f45, 2};
    constexpr Guid BuilderNode{0x50434f45, 3};
    AddedGuids guids;
    guids.Add(component.Value(), ComponentNode);
    guids.Add(mover, MoverNode);
    guids.Add(builder, BuilderNode);
    const ObjectHandle addedRoots[] = {mover, builder};
    PrefabCollectInput input;
    input.instanceGuid = spawned.Value().instanceGuid;
    input.nodes = nodes.View();
    input.addedRoots = addedRoots;
    input.guids = guids.Guids();
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(CollectPrefabOverrides(*scene.prefabs, *archetype, input, set, &scene.issues));
    CHECK(scene.issues.IsEmpty());
    // 추가 노드: Component(원형 Actor 아래) → mover → builder → builder의 선언 subobject 셋.
    const uint32 archetypeNodes = set.archetypeNodes;
    REQUIRE(set.added.Size() == 6);
    CHECK(set.added[0].kind == PrefabAddedNodeKind::Object);
    CHECK(set.added[0].parent == holderAddress);
    CHECK(set.added[0].type == GeneratedType<PrefabEventComponent>::Id());
    CHECK(!(set.added[0].name == Name{}));
    CHECK(set.addresses[archetypeNodes].node == ComponentNode);
    CHECK(set.added[1].parent == 0);
    CHECK(set.added[1].name == Name{});
    CHECK(set.addresses[archetypeNodes + 1].node == MoverNode);
    CHECK(set.added[2].parent == 0);
    CHECK(set.addresses[archetypeNodes + 2].node == BuilderNode);
    for (usize index = 3; index < set.added.Size(); ++index) {
        CHECK(set.added[index].kind == PrefabAddedNodeKind::DeclaredSubobject);
        CHECK(set.added[index].parent == archetypeNodes + 3);
        CHECK(set.addresses[archetypeNodes + index].node ==
              PrefabSubobjectNodeGuid(BuilderNode, set.added[index].subobject));
    }

    // spawn이 정하는 값은 Record에 없다(추가 Actor entityGuid·복제 제외 필드·추가 루트 root 배치).
    CHECK(!RecordHas(scene.allocator, set.added[1].record,
                     FieldOf<PrefabOverrideActor>("entityGuid")));
    CHECK(!RecordHas(scene.allocator, set.added[1].record, FieldOf<PrefabOverrideActor>("cached")));
    CHECK(RecordHas(scene.allocator, set.added[1].record, FieldOf<PrefabOverrideActor>("value")));
    // 원형 노드 값이 추가 Actor를 가리킨다(참조 = 주소, SoftEntityId = NodeGuid).
    const Guid partnerPath[] = {FieldOf<PrefabOverrideActor>("partner")};
    const Guid targetField = FieldOf<SaveActor>("target");
    bool partner = false;
    bool target = false;
    for (const PrefabValueOverride& value : set.values) {
        if (value.address == holderAddress && SameGuids(value.path, partnerPath)) {
            partner = true;
            CHECK(ReadU32(value.payload) == archetypeNodes + 2);
        }

        target = target || (value.address == pointerAddress && value.path[0] == targetField);
    }

    CHECK(partner);
    CHECK(target);
    // 다시 spawn하고 added 대응으로 수집하면 같은 집합이다.
    Array<ObjectHandle> again(scene.allocator);
    Array<PrefabSpawnedNode> added(scene.allocator);
    auto respawned = scene.Spawn(archetype, again, &set, {}, &added);
    REQUIRE(respawned);
    CHECK(scene.spawnIssues.IsEmpty());
    REQUIRE(added.Size() == set.added.Size());
    auto moved = scene.target->With<PrefabOverrideActor>(
        added[1].handle, [](PrefabOverrideActor& value) noexcept {
            return value.value == OverrideValue && value.cached == 0;
        });
    CHECK(moved && moved.Value());
    auto respawnedEntity = scene.target->With<Actor>(
        added[1].handle, [](Actor& value) noexcept { return value.GetEntityGuid(); });
    REQUIRE(respawnedEntity);
    CHECK(respawnedEntity.Value() ==
          DerivePrefabEntityId(respawned.Value().instanceGuid, MoverNode));
    // 추가 루트 builder의 root component Record에는 배치 필드가 없다(spawn이 거부한다 — P4-D10).
    const ObjectHandle builderRoot = scene.RootOf(*scene.target, added[2].handle);
    usize rootIndex = added.Size();
    for (usize index = 0; index < added.Size(); ++index) {
        rootIndex = added[index].handle == builderRoot ? index : rootIndex;
    }

    REQUIRE(rootIndex < added.Size());
    CHECK(!RecordHas(scene.allocator, set.added[rootIndex].record,
                     FieldOf<SceneComponent>("relativeTransform")));
    CHECK(!RecordHas(scene.allocator, set.added[rootIndex].record,
                     FieldOf<SceneComponent>("attachParent")));
    PrefabCollectInput repeatInput;
    repeatInput.instanceGuid = respawned.Value().instanceGuid;
    repeatInput.nodes = again.View();
    repeatInput.added = added.View();
    PrefabOverrideSet repeat(scene.allocator);
    REQUIRE(CollectPrefabOverrides(*scene.prefabs, *archetype, repeatInput, repeat, &scene.issues));
    CHECK(scene.issues.IsEmpty());
    CHECK(SameSets(set, repeat));
}

// 저장 불가 클래스 객체·같은 프레임 파괴 요청한 추가 Component·지운 대응 노드는 추가 노드가 아니다
// (13.7.2절 — 지운 추가 노드는 기록에서 빠진다).
TEST(PrefabOverride_TransientObjectsNotAdded) {
    CollectScene scene(22);
    REQUIRE(scene.ready);
    const ObjectHandle holder = scene.Author<PrefabOverrideActor>();
    const ObjectHandle roots[] = {holder};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    auto kept = scene.target->AddComponent<PrefabEventComponent>(nodes[0]);
    REQUIRE(kept);
    constexpr Guid KeptNode{0x50434f46, 1};
    AddedGuids guids;
    guids.Add(kept.Value(), KeptNode);
    PrefabCollectInput input;
    input.instanceGuid = spawned.Value().instanceGuid;
    input.nodes = nodes.View();
    input.guids = guids.Guids();
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(CollectPrefabOverrides(*scene.prefabs, *archetype, input, set, &scene.issues));
    REQUIRE(set.added.Size() == 1);
    Array<ObjectHandle> again(scene.allocator);
    Array<PrefabSpawnedNode> added(scene.allocator);
    auto respawned = scene.Spawn(archetype, again, &set, {}, &added);
    REQUIRE(respawned);
    REQUIRE(added.Size() == 1);
    // 다시 spawn한 추가 Component를 지우고, 저장 불가 Component와 곧 지울 Component를 더한다.
    REQUIRE(scene.target->DestroyComponent(added[0].handle));
    REQUIRE(scene.target->AddComponent<PrefabTransientComponent>(again[0]));
    auto doomed = scene.target->AddComponent<PrefabEventComponent>(again[0]);
    REQUIRE(doomed);
    REQUIRE(scene.target->DestroyComponent(doomed.Value()));
    PrefabCollectInput repeatInput;
    repeatInput.instanceGuid = respawned.Value().instanceGuid;
    repeatInput.nodes = again.View();
    repeatInput.added = added.View();
    PrefabOverrideSet repeat(scene.allocator);
    REQUIRE(CollectPrefabOverrides(*scene.prefabs, *archetype, repeatInput, repeat, &scene.issues));
    ExpectEmpty(repeat, *archetype);
    CHECK(scene.issues.IsEmpty());
}

// 추가 노드의 Event 바인딩은 기록하지 않고 진단한다(P4-D11 — Record는 Event 없이 기록해 다시
// spawn된다). 바인딩 없는 추가 Component는 진단이 없다.
TEST(PrefabOverride_AddedNodeEventFieldReported) {
    CollectScene scene(23);
    REQUIRE(scene.ready);
    const ObjectHandle holder = scene.Author<PrefabOverrideActor>();
    const ObjectHandle roots[] = {holder};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    auto bound = scene.target->AddComponent<PrefabEventComponent>(nodes[0]);
    REQUIRE(bound);
    auto quiet = scene.target->AddComponent<PrefabEventComponent>(nodes[0]);
    REQUIRE(quiet);
    auto outward = scene.target->AddComponent<PrefabEventComponent>(nodes[0]);
    REQUIRE(outward);
    const ObjectHandle listener = scene.Outside<PrefabOverrideActor>();
    auto listening = scene.target->AddComponent<PrefabEventComponent>(listener);
    REQUIRE(listening);
    auto add = scene.types.FindFunctionByName(GeneratedType<PrefabEventComponent>::Id(), "Add");
    REQUIRE(add);
    const Guid function = add.Value().Schema().id;
    const ObjectHandle publisher = bound.Value();
    REQUIRE(scene.target
                ->With<PrefabEventComponent>(publisher,
                                             [&](PrefabEventComponent& value) noexcept {
                                                 return value.fired
                                                     .TryBind(scene.target->Objects(),
                                                              scene.target->Access(), publisher,
                                                              function)
                                                     .IsOk();
                                             })
                .Value());
    // 인스턴스 밖 객체에 묶은 바인딩도 실패 대신 진단이다.
    const ObjectHandle outside = listening.Value();
    REQUIRE(scene.target
                ->With<PrefabEventComponent>(outward.Value(),
                                             [&](PrefabEventComponent& value) noexcept {
                                                 return value.fired
                                                     .TryBind(scene.target->Objects(),
                                                              scene.target->Access(), outside,
                                                              function)
                                                     .IsOk();
                                             })
                .Value());
    constexpr Guid BoundNode{0x50434f47, 1};
    constexpr Guid QuietNode{0x50434f47, 2};
    constexpr Guid OutwardNode{0x50434f47, 3};
    AddedGuids guids;
    guids.Add(bound.Value(), BoundNode);
    guids.Add(quiet.Value(), QuietNode);
    guids.Add(outward.Value(), OutwardNode);
    PrefabCollectInput input;
    input.instanceGuid = spawned.Value().instanceGuid;
    input.nodes = nodes.View();
    input.guids = guids.Guids();
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(CollectPrefabOverrides(*scene.prefabs, *archetype, input, set, &scene.issues));
    REQUIRE(set.added.Size() == 3);
    usize boundIndex = set.added.Size();
    usize outwardIndex = set.added.Size();
    for (usize index = 0; index < set.added.Size(); ++index) {
        const Guid& node = set.addresses[set.archetypeNodes + index].node;
        boundIndex = node == BoundNode ? index : boundIndex;
        outwardIndex = node == OutwardNode ? index : outwardIndex;
    }

    REQUIRE(boundIndex < set.added.Size());
    REQUIRE(outwardIndex < set.added.Size());
    REQUIRE(scene.issues.Size() == 2);
    for (const PrefabOverrideIssue& issue : scene.issues) {
        CHECK(issue.code == AssetDiagnosticCode::PrefabOverridePathInvalid);
        CHECK(issue.kind == PrefabOverrideEntryKind::Added);
        CHECK((issue.entry == boundIndex && issue.node == BoundNode) ||
              (issue.entry == outwardIndex && issue.node == OutwardNode));
    }

    CHECK(scene.issues[0].entry != scene.issues[1].entry);
    const Guid firedField = FieldOf<PrefabEventComponent>("fired");
    CHECK(!RecordHas(scene.allocator, set.added[boundIndex].record, firedField));
    Array<ObjectHandle> again(scene.allocator);
    REQUIRE(scene.Spawn(archetype, again, &set));
    CHECK(scene.spawnIssues.IsEmpty());
}

// 원형 Actor의 root를 추가 Component로 바꾸면 최상위 root는 원형 기준 그대로이고 root 변경은
// 진단한다(13.7.1절 — 인스턴스 root로 판정하지 않는다, PF5 앵커).
TEST(PrefabOverride_RootChangeToAddedComponentReported) {
    CollectScene scene(24);
    REQUIRE(scene.ready);
    const ObjectHandle owner = scene.Author<SubobjectActor>();
    const Guid ownerNode = scene.NodeOf(owner);
    const ObjectHandle roots[] = {owner};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    const uint32 ownerAddress = CollectScene::AddressOf(*archetype, ownerNode);
    REQUIRE(ownerAddress != 0);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const ObjectHandle actor = nodes[ownerAddress - 1];
    auto replacement = scene.target->AddComponent<SubobjectSceneComponent>(actor);
    REQUIRE(replacement);
    REQUIRE(scene.target->With<Actor>(
        actor, [&](Actor& value) noexcept { return value.SetRootComponent(replacement.Value()); }));
    constexpr Guid ReplacementNode{0x50434f48, 1};
    AddedGuids guids;
    guids.Add(replacement.Value(), ReplacementNode);
    PrefabCollectInput input;
    input.instanceGuid = spawned.Value().instanceGuid;
    input.nodes = nodes.View();
    input.guids = guids.Guids();
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(CollectPrefabOverrides(*scene.prefabs, *archetype, input, set, &scene.issues));
    REQUIRE(set.added.Size() == 1);
    bool reported = false;
    for (const PrefabOverrideIssue& issue : scene.issues) {
        reported = reported || (issue.code == AssetDiagnosticCode::PrefabOverridePathInvalid &&
                                issue.entry == PrefabOverrideBodyEntry && issue.node == ownerNode);
    }

    CHECK(reported);
}

// 추가 루트를 인스턴스 노드에 붙인 배치는 기록하지 않고 진단한다(13.7.2절 — 추가 루트 root의
// attachParent·relativeTransform은 Record에 없다).
TEST(PrefabOverride_AddedRootAttachedToNodeReported) {
    CollectScene scene(25);
    REQUIRE(scene.ready);
    const ObjectHandle owner = scene.Author<SubobjectActor>();
    const ObjectHandle roots[] = {owner};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const ObjectHandle anchor = scene.RootOf(*scene.target, nodes[0]);
    REQUIRE(!anchor.IsNull());
    const ObjectHandle hung = scene.Outside<SubobjectActor>();
    const ObjectHandle hungRoot = scene.RootOf(*scene.target, hung);
    REQUIRE(scene.target->With<SceneComponent>(
        hungRoot, [&](SceneComponent& value) noexcept { return value.AttachTo(anchor); }));
    constexpr Guid HungNode{0x50434f49, 1};
    AddedGuids guids;
    guids.Add(hung, HungNode);
    const ObjectHandle addedRoots[] = {hung};
    PrefabCollectInput input;
    input.instanceGuid = spawned.Value().instanceGuid;
    input.nodes = nodes.View();
    input.addedRoots = addedRoots;
    input.guids = guids.Guids();
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(CollectPrefabOverrides(*scene.prefabs, *archetype, input, set, &scene.issues));
    REQUIRE(!set.added.IsEmpty());
    REQUIRE(scene.issues.Size() == 1);
    CHECK(scene.issues[0].code == AssetDiagnosticCode::PrefabOverridePathInvalid);
    CHECK(scene.issues[0].kind == PrefabOverrideEntryKind::Added);
    CHECK(scene.issues[0].entry == 0);
    CHECK(scene.issues[0].node == HungNode);
}

// 같은 프레임 파괴 요청한 객체를 가리키는 참조는 실패 대신 null로 쓰고 진단한다(그래프 저장
// Exclude·spawn 지운 노드 참조와 같다). 파괴 요청한 추가 루트는 건너뛴다.
TEST(PrefabOverride_ReferenceToDestroyedObjectNulled) {
    CollectScene scene(26);
    REQUIRE(scene.ready);
    const ObjectHandle holder = scene.Author<PrefabOverrideActor>();
    const Guid holderNode = scene.NodeOf(holder);
    const ObjectHandle roots[] = {holder};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const ObjectHandle doomed = scene.Outside<PrefabOverrideActor>();
    REQUIRE(
        scene.target->With<PrefabOverrideActor>(nodes[0], [&](PrefabOverrideActor& value) noexcept {
            return scene.target->Objects().SetReference(scene.target->Access(), nodes[0],
                                                        value.partner, doomed);
        }));
    REQUIRE(scene.target->DestroyActor(doomed));
    constexpr Guid DoomedNode{0x50434f4a, 1};
    AddedGuids guids;
    guids.Add(doomed, DoomedNode);
    const ObjectHandle addedRoots[] = {doomed};
    PrefabCollectInput input;
    input.instanceGuid = spawned.Value().instanceGuid;
    input.nodes = nodes.View();
    input.addedRoots = addedRoots;
    input.guids = guids.Guids();
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(CollectPrefabOverrides(*scene.prefabs, *archetype, input, set, &scene.issues));
    ExpectEmpty(set, *archetype);
    REQUIRE(scene.issues.Size() == 1);
    CHECK(scene.issues[0].code == AssetDiagnosticCode::PrefabReferenceToRemovedNode);
    CHECK(scene.issues[0].kind == PrefabOverrideEntryKind::Value);
    CHECK(scene.issues[0].entry == PrefabOverrideBodyEntry);
    CHECK(scene.issues[0].node == holderNode);
}

} // namespace prefab_override_collect_tests_file
