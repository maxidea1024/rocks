#pragma once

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

// 프리팹 override 수집·되돌리기 시험 공용 장면이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.7절·
// 13.8.2절): 원형을 만드는 World와 spawn·수집 대상 World, 비교 도구.
namespace rocks::prefab_override_test {

inline constexpr uint64 CollectContextKind = 0x50434f4cull;
inline constexpr AssetId CollectAsset{Guid{0x50434f41, 1}};
// spawn 원점(cm)이다.
inline constexpr double SpawnX = 100.0;
inline constexpr double SpawnY = 20.0;
inline constexpr uint32 U32KeyBytes = 4;
// 파괴 요청을 정리하는 프레임 길이(초)다.
inline constexpr double FrameSeconds = 1.0 / 60.0;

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

inline bool SameGuids(const Array<Guid>& path, Span<const Guid> expected) noexcept {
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

inline uint32 ReadU32(const Array<uint8>& bytes) noexcept {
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

inline int32 ReadI32Value(const Array<uint8>& bytes) noexcept {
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

// WorldTestFixtures 모듈 타입을 등록한다(PrefabOverrideTestScene.cpp — 손으로 쓴 헤더는 모듈 생성
// 헤더를 열지 않는다).
Result<void> RegisterSceneFixtureTypes(ModuleRegistration& modules) noexcept;

// 원형을 만드는 World(source)와 spawn·수집 대상 World(target)다(편집기 구성 PrefabWorld).
struct CollectScene {
    explicit CollectScene(uint64 context) noexcept
        : types(allocator), modules(types, allocator), names(allocator), cache(allocator) {
        registered = names.Initialize().IsOk() && RegisterWorldTypes(modules).IsOk() &&
                     RegisterPrefabTypes(modules).IsOk() &&
                     RegisterSceneFixtureTypes(modules).IsOk();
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
inline Array<uint8> U32Key(Allocator& allocator, uint32 number) noexcept {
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

inline bool SameByteArrays(const Array<uint8>& left, const Array<uint8>& right) noexcept {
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
inline Result<void> ApplyText(World& world, ObjectHandle object,
                              Span<const reflection_text::TextAssignment> inputs,
                              Allocator& allocator,
                              PrefabExplicitOverrides* explicitOverrides = nullptr,
                              Guid node = {}) noexcept {
    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    ObjectAccessScope scope(access);
    reflection_text::TextCodecOptions options;
    reflection_text::TextDiagnostics diagnostics(allocator);
    auto prepared = reflection_text::PrepareAssignments(
        reflection_text::AssignmentTarget::Live(registry, access, object), inputs, options,
        diagnostics);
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

inline bool SameKeyEntries(const PrefabOverrideSet& left, const PrefabOverrideSet& right) noexcept {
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
inline bool SameSets(const PrefabOverrideSet& left, const PrefabOverrideSet& right) noexcept {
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
inline bool RecordHas(Allocator& allocator, const Array<uint8>& record,
                      const Guid& field) noexcept {
    RecordUnit unit;
    bool found = false;
    CHECK(FindRecordUnit(allocator, record.View(), Span<const Guid>(&field, 1), unit, found));
    return found;
}

// set에서 path·key의 key 항목이다(없으면 null).
inline const PrefabKeyOverride* FindKey(const PrefabOverrideSet& set, Span<const Guid> path,
                                        uint32 number) noexcept {
    for (const PrefabKeyOverride& key : set.keys) {
        if (SameGuids(key.path, path) && ReadU32(key.key) == number) {
            return &key;
        }
    }

    return nullptr;
}

inline void ExpectEmpty(const PrefabOverrideSet& set, const PrefabArchetype& archetype) noexcept {
    CHECK(set.values.IsEmpty());
    CHECK(set.keys.IsEmpty());
    CHECK(set.added.IsEmpty());
    CHECK(set.removed.IsEmpty());
    CHECK(set.typeVersions.IsEmpty());
    CHECK(set.archetypeNodes == archetype.NodeInfo().Size());
    CHECK(set.addresses.Size() == archetype.NodeInfo().Size());
}
} // namespace rocks::prefab_override_test
