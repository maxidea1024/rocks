#pragma once

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Object/ModuleRegistration.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabResolve.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabSpawn.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/SoftEntityId.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/PrefabOverrideFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SkipFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>

// 펼치기 시험의 공용 장면·도우미다(Docs/Design/Prefab/12-Pf6NestingVariant.ko.md 15.16절 이후 —
// PrefabExpandTests.cpp·PrefabCrossReferenceTests.cpp가 함께 쓴다): 시험 prefab 에셋·노드 상수,
// override 집합 만들기, 원형을 만드는 World와 spawn하는 World, 걷기 결과 자리, 진단 찾기.
namespace rocks::prefab_expand_test_support {

using world_fixture::NeedyActor;
using world_fixture::NeedyComponent;
using world_fixture::PrefabCacheActor;
using world_fixture::PrefabOverrideActor;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;
using world_fixture::SubobjectActor;

// WorldTestFixtures 타입을 등록한다(모듈 생성 헤더는 PrefabExpandTestScene.cpp만 include한다).
Result<void> RegisterExpandFixtureTypes(ModuleRegistration& modules) noexcept;

constexpr uint64 ExpandContextKind = 0x50455850ull;
// 시험 prefab 에셋이다(A·B·C는 variant 사슬, Inner·Outer는 중첩).
constexpr AssetId AssetA{Guid{0x5045585041000000ull, 1}};
constexpr AssetId AssetB{Guid{0x5045585042000000ull, 2}};
constexpr AssetId AssetC{Guid{0x5045585043000000ull, 3}};
constexpr AssetId InnerAsset{Guid{0x50455850494e0000ull, 4}};
constexpr AssetId OuterAsset{Guid{0x504558504f550000ull, 5}};
// 두 단 중첩의 가운데 prefab이다(Outer → Mid → Inner).
constexpr AssetId MidAsset{Guid{0x504558504d490000ull, 6}};
// 중첩 인스턴스 NodeGuid다(NestedInner는 Mid 안의 Inner 중첩).
constexpr Guid NestedFirst{0x4e45535431000000ull, 1};
constexpr Guid NestedSecond{0x4e45535432000000ull, 2};
constexpr Guid NestedInner{0x4e45535449000000ull, 3};
// 추가 중첩 인스턴스 G다(AddedNestedOuter는 variant 집합, AddedNestedInner는 nested 집합의 것).
constexpr Guid AddedNestedOuter{0x4144444e4f000000ull, 1};
constexpr Guid AddedNestedInner{0x4144444e49000000ull, 2};
// 두 Actor(남김·지움)를 담은 안쪽 prefab이다.
constexpr AssetId PairAsset{Guid{0x5045585050410000ull, 7}};
// 추가 노드 NodeGuid다.
constexpr Guid AddedActor{0x4144444541000000ull, 1};
constexpr Guid AddedComponent{0x4144444543000000ull, 2};
// 원형에 없는 NodeGuid다(사라진 노드 — 고아 항목).
constexpr Guid VanishedNode{0x56414e4953480000ull, 1};
// 시험 값이다.
constexpr int32 BaseScore = 1;
constexpr int32 MiddleScore = 2;
constexpr int32 TopScore = 3;
constexpr int32 OuterScore = 5;
constexpr int32 AddedScore = 7;
// 중첩 transform의 이동 값이다(cm).
constexpr double NestedOffset = 100.0;
constexpr double InnerOffset = 10.0;
// 노드 합 한도 시험의 중첩 수다(MaxPrefabNodes 노드 prefab × 17 = 69632 > MaxPrefabInstanceNodes).
constexpr uint32 LimitPlacements = MaxPrefabInstanceNodes / MaxPrefabNodes + 1;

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

template <class T>
PrefabTypeVersion VersionOf() noexcept {
    return PrefabTypeVersion{GeneratedType<T>::Id(), GeneratedType<T>::Schema().version};
}

// 시험 키다(해석 키 자리 — 값은 아무것이나 되고 원형이 그대로 담는지만 본다).
inline ContentHash KeyOf(uint8 tag) noexcept {
    const uint8 bytes[] = {tag};
    return ComputePrefabContentRevision(Span<const uint8>(bytes, 1), {});
}

// override 집합을 만든다(빈 경로 주소 — 안쪽 원형은 평범한 원형).
struct SetBuilder {
    explicit SetBuilder(Allocator& allocator) noexcept : allocator(allocator), set(allocator) {
    }

    uint32 Address(Guid node) noexcept {
        PrefabNodeAddress address(allocator);
        address.node = node;
        CHECK(set.addresses.TryPushBack(Move(address)));
        return static_cast<uint32>(set.addresses.Size());
    }

    // 원형 노드 주소를 둔다(앞에 — 추가 노드보다 먼저 부른다).
    uint32 Archetype(Guid node) noexcept {
        const uint32 number = Address(node);
        set.archetypeNodes = number;
        return number;
    }

    // 중첩 경로가 있는 원형 노드 주소다.
    uint32 ArchetypeAt(Span<const Guid> path, Guid node) noexcept {
        PrefabNodeAddress address(allocator);
        address.node = node;
        CHECK(address.instancePath.TryAppend(path));
        CHECK(set.addresses.TryPushBack(Move(address)));
        set.archetypeNodes = static_cast<uint32>(set.addresses.Size());
        return set.archetypeNodes;
    }

    // record(기증 Actor의 Record)에서 path 단위를 뽑아 값 항목으로 둔다.
    void ValueAt(Span<const uint8> record, uint32 address, Span<const Guid> path) noexcept {
        RecordUnit unit;
        bool found = false;
        REQUIRE(FindRecordUnit(allocator, record, path, unit, found));
        REQUIRE(found);
        PrefabValueOverride value(allocator);
        value.address = address;
        value.wireType = unit.wireType;
        REQUIRE(value.path.TryAppend(path));
        REQUIRE(value.payload.TryAppend(unit.payload));
        REQUIRE(set.values.TryPushBack(Move(value)));
    }

    void ValueFrom(Span<const uint8> record, uint32 address, Guid field) noexcept {
        const Guid path[] = {field};
        ValueAt(record, address, Span<const Guid>(path, 1));
    }

    // SaveActor target.entity 단위다(SoftEntityId struct는 단위가 아니다).
    void TargetFrom(Span<const uint8> record, uint32 address) noexcept {
        const Guid path[] = {FieldOf<SaveActor>("target"), FieldOf<SoftEntityId>("entity")};
        ValueAt(record, address, Span<const Guid>(path, 2));
    }

    uint32 Add(PrefabAddedNodeKind kind, uint32 parent, Guid type, Name name, Guid node,
               uint32 version, Span<const uint8> record = {}) noexcept {
        PrefabAddedNode added(allocator);
        added.kind = kind;
        added.parent = parent;
        added.type = type;
        added.name = name;
        added.schemaVersion = version;
        if (!added.record.TryAppend(record)) {
            CHECK(false);
            return 0;
        }

        const uint32 number = Address(node);
        CHECK(set.added.TryPushBack(Move(added)));
        return number;
    }

    // 추가 중첩 인스턴스(NestedInstance — G = node)다.
    uint32 AddNested(Guid node, AssetId prefab, double offset = 0.0) noexcept {
        PrefabAddedNode added(allocator);
        added.kind = PrefabAddedNodeKind::NestedInstance;
        CHECK(added.prefab.TryAssign(prefab, ""));
        added.transform.translation.x = offset;
        const uint32 number = Address(node);
        CHECK(set.added.TryPushBack(Move(added)));
        return number;
    }

    void Version(PrefabTypeVersion version) noexcept {
        for (const PrefabTypeVersion& existing : set.typeVersions) {
            if (existing.type == version.type) {
                return;
            }
        }

        REQUIRE(set.typeVersions.TryPushBack(version));
    }

    // 값 항목(주소·경로 순)과 타입 버전(타입 순)을 정렬한다(13.3절).
    void Sort() noexcept {
        set.values.Sort(
            [](const PrefabValueOverride& left, const PrefabValueOverride& right) noexcept {
                if (left.address != right.address) {
                    return left.address < right.address;
                }

                const usize common =
                    left.path.Size() < right.path.Size() ? left.path.Size() : right.path.Size();
                for (usize step = 0; step < common; ++step) {
                    if (!(left.path[step] == right.path[step])) {
                        return GuidLess(left.path[step], right.path[step]);
                    }
                }

                return left.path.Size() < right.path.Size();
            });
        set.typeVersions.Sort(
            [](const PrefabTypeVersion& left, const PrefabTypeVersion& right) noexcept {
                return GuidLess(left.type, right.type);
            });
    }

    Allocator& allocator;
    PrefabOverrideSet set;
};

// 원형을 만드는 World(source)와 펼친 원형을 spawn하는 World(target)다(Editor 구성).
struct ExpandScene {
    explicit ExpandScene(uint64 context) noexcept
        : types(allocator), modules(types, allocator), names(allocator), cache(allocator) {
        registered = names.Initialize().IsOk() && RegisterWorldTypes(modules).IsOk() &&
                     RegisterPrefabTypes(modules).IsOk() &&
                     RegisterExpandFixtureTypes(modules).IsOk();
        source = MakeWorld("ExpandSource", context * 2);
        target = MakeWorld("ExpandTarget", context * 2 + 1);
    }

    ~ExpandScene() {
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
        desc.context = {ExpandContextKind, context};
        desc.objects.names = &names;
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        return made ? Move(made.Value()) : UniquePtr<World>();
    }

    // wanted는 PrefabWorld와 PlainInput 입력의 구성이다.
    bool Ready(ClassDefaultsConfiguration wanted = ClassDefaultsConfiguration::Editor) noexcept {
        configuration = wanted;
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
    ObjectHandle Author() noexcept {
        SpawnParams params;
        params.level = sourceLevel;
        auto actor = source->SpawnActor<T>(params);
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    // score가 value인 SaveActor다.
    ObjectHandle Scored(int32 value) noexcept {
        const ObjectHandle actor = Author<SaveActor>();
        CHECK(source->With<SaveActor>(actor,
                                      [&](SaveActor& saved) noexcept { saved.score = value; }));
        return actor;
    }

    Guid NodeOf(ObjectHandle actor) noexcept {
        auto guid =
            source->With<Actor>(actor, [](Actor& value) noexcept { return value.GetEntityGuid(); });
        return guid ? guid.Value() : Guid{};
    }

    // roots 본문의 평범한 해석 입력이다(asset·키를 담는다). guids는 Actor 아닌 더한 노드의
    // NodeGuid다(비면 저장이 정한다). nested는 본문이 가리켜도 되는 중첩 노드다.
    UniquePtr<PrefabArchetypeInput>
    PlainInput(Span<const ObjectHandle> roots, AssetId asset, const PrefabNodeGuids& guids = {},
               const PrefabNestedTargets* nested = nullptr) noexcept {
        auto made = UniquePtr<PrefabArchetypeInput>::TryMake(allocator, allocator);
        PrefabBodyEncodeResult encoded(allocator);
        if (!made || !EncodePrefabBody(allocator, source->Objects(), types, source->Access(), roots,
                                       guids, encoded, nullptr, {}, nested)) {
            CHECK(false);
            return {};
        }

        // Cooked면 타입 표를 Cooked 구성으로 다시 센다(쿠킹 본문의 표와 같다).
        WorldBodyDescription description(allocator);
        if (configuration == ClassDefaultsConfiguration::Cooked) {
            if (!DescribeWorldBody(allocator, source->Objects(), types, source->Access(),
                                   encoded.bytes.View(), configuration, MakePrefabGraphLimits(),
                                   description)) {
                CHECK(false);
                return {};
            }
        } else {
            description = Move(encoded.description);
        }

        PrefabArchetypeInput& input = *made.Value();
        input.asset = asset;
        input.contentRevision =
            ComputePrefabContentRevision(encoded.bytes.View(), encoded.nodeInfo.View());
        input.objectCount = description.objectCount;
        input.body = Move(encoded.bytes);
        input.nodeInfo = Move(encoded.nodeInfo);
        input.bodyTypes = Move(description.types);
        input.bodySubobjects = Move(description.subobjects);
        auto key = ComputePrefabResolvedRevision(
            allocator, types, configuration,
            PrefabResolveKeyInput{input.contentRevision, input.objectCount, input.bodyTypes.View(),
                                  input.bodySubobjects.View()});
        if (!key) {
            CHECK(false);
            return {};
        }

        input.resolvedRevision = key.Value();
        return Move(made.Value());
    }

    // 기준·중첩 칸만 있는 입력이다(본문 없음 — 본문도 쓰는 쪽은 PlainInput에 칸을 더한다).
    UniquePtr<PrefabArchetypeInput> Composite(AssetId asset, uint8 key) noexcept {
        auto made = UniquePtr<PrefabArchetypeInput>::TryMake(allocator, allocator);
        if (!made) {
            CHECK(false);
            return {};
        }

        made.Value()->asset = asset;
        made.Value()->resolvedRevision = KeyOf(key);
        return Move(made.Value());
    }

    // nested 칸 하나다.
    PrefabPlacement Nested(Guid instance, AssetId prefab, double offset = 0.0) noexcept {
        PrefabPlacement placement(allocator);
        placement.instanceGuid = instance;
        CHECK(placement.prefab.TryAssign(prefab, ""));
        placement.transform.translation.x = offset;
        return placement;
    }

    // 기증 Actor의 Record다(시험 값은 객체 참조를 담지 않는다 — 참조 번호는 늘 실패).
    static Result<uint32> NoNumber(ObjectHandle, bool, void*) noexcept {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    Result<Array<uint8>> Record(ObjectHandle donor) noexcept {
        ObjectRecordReferences references;
        references.number = &ExpandScene::NoNumber;
        return EncodeObjectRecord(allocator, source->Objects(), source->Access(), donor,
                                  references);
    }

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name{};
    }

    // 펼친 원형을 target에 spawn한다(nodes는 원형 노드 수 — 노드 handle을 받는다).
    Result<PrefabSpawnResult> Spawn(const SharedPtr<const PrefabArchetype>& archetype,
                                    Span<ObjectHandle> nodes,
                                    const PrefabOverrideSet* overrides = nullptr) noexcept {
        SpawnPrefabParams params;
        params.level = target->PersistentLevel();
        params.overrides = overrides;
        return SpawnPrefabArchetype(*prefabs, archetype, params, nodes, nullptr, nullptr);
    }

    usize SpawnedCount() noexcept {
        auto size = target->With<Level>(target->PersistentLevel(), [](Level& value) noexcept {
            return value.SpawnedActors().Size();
        });
        return size ? size.Value() : 0;
    }

    int32 ScoreOf(ObjectHandle actor) noexcept {
        auto score =
            target->With<SaveActor>(actor, [](SaveActor& value) noexcept { return value.score; });
        CHECK(score);
        return score ? score.Value() : 0;
    }

    Guid TargetOf(ObjectHandle actor) noexcept {
        auto entity = target->With<SaveActor>(
            actor, [](SaveActor& value) noexcept { return value.target.entity; });
        CHECK(entity);
        return entity ? entity.Value() : Guid{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    PrefabArchetypeCache cache;
    bool registered = false;
    bool sourceReady = false;
    bool targetReady = false;
    ClassDefaultsConfiguration configuration = ClassDefaultsConfiguration::Editor;
    UniquePtr<World> source;
    UniquePtr<World> target;
    UniquePtr<PrefabWorld> prefabs;
    ObjectHandle sourceLevel;
};

// 걷기 결과 자리를 손으로 만든다(entries[0]이 뿌리).
struct InputBuilder {
    InputBuilder(ExpandScene& scene, AssetId root) noexcept : input(scene.allocator) {
        input.root = root;
        input.names = &scene.names;
    }

    void Add(UniquePtr<PrefabArchetypeInput> entry) noexcept {
        REQUIRE(entry.Get() != nullptr);
        PrefabResolveEntry made;
        made.asset = entry->asset;
        made.key = entry->resolvedRevision;
        made.input = Move(entry);
        REQUIRE(input.entries.TryPushBack(Move(made)));
    }

    void Cached(const SharedPtr<const PrefabArchetype>& archetype) noexcept {
        PrefabResolveEntry made;
        made.asset = archetype->Asset();
        made.key = archetype->ResolvedRevision();
        made.archetype = archetype;
        REQUIRE(input.entries.TryPushBack(Move(made)));
    }

    PrefabResolveInput input;
};

inline Result<void>
Resolve(ExpandScene& scene, InputBuilder& builder, PrefabResolveOutput& out,
        AssetDiagnostic& failure,
        ClassDefaultsConfiguration configuration = ClassDefaultsConfiguration::Editor) noexcept {
    return ResolvePrefabResolveInput(scene.allocator, scene.types, configuration,
                                     Move(builder.input), out, &failure);
}

// 진단 목록에 (code, kind, entry, path)가 있는지다(asset은 늘 want).
inline bool HasResolveIssue(Span<const PrefabArchetypeIssue> issues, AssetId want,
                            AssetDiagnosticCode code, PrefabOverrideEntryKind kind, uint32 entry,
                            uint32 path) noexcept {
    for (const PrefabArchetypeIssue& issue : issues) {
        if (issue.layer.asset == want && issue.layer.path == path && issue.issue.code == code &&
            issue.issue.kind == kind && issue.issue.entry == entry) {
            return true;
        }
    }

    return false;
}

// 지운 노드 참조 진단(본문 항목)이 path의 node에 있는지다(같은 path에 둘 이상일 때 노드로 가른다).
inline bool HasRemovedReference(Span<const PrefabArchetypeIssue> issues, AssetId want, uint32 path,
                                Guid node) noexcept {
    for (const PrefabArchetypeIssue& issue : issues) {
        if (issue.layer.asset == want && issue.layer.path == path &&
            issue.issue.code == AssetDiagnosticCode::PrefabReferenceToRemovedNode &&
            issue.issue.kind == PrefabOverrideEntryKind::Removed &&
            issue.issue.entry == PrefabOverrideBodyEntry && issue.issue.node == node) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::prefab_expand_test_support
