#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Object/PathKey.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabSpawn.h>
#include <Serialization/Record.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SoftEntityId.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/PrefabOverrideFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SkipFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// override를 담은 spawn 시험이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.6.1절 PF4d1 — 원형
// 노드의 값·key 항목): 부분 Record 적용(멤버·Atomic struct·배열·Optional·InstancedStruct·참조·
// Registry Map 통째·최상위 아닌 component Transform), Set·단일 값 Map key 항목(값 종류마다), 고아·
// 검토·형식 불일치 진단, 규칙 위반 거부, 실패 원자성. 일괄 spawn의 인스턴스별 집합은 PrefabEditor
// PrefabSpawnLeaseTests다. 값은 원본 World의 기증 Actor를 EncodeObjectRecord로 써서 단위를
// 뽑는다(수집과 같은 byte).
using namespace rocks;
using world_fixture::NeedyActor;
using world_fixture::NeedyComponent;
using world_fixture::PrefabCacheActor;
using world_fixture::PrefabEventComponent;
using world_fixture::PrefabOverrideActor;
using world_fixture::PrefabOverrideAtom;
using world_fixture::PrefabOverrideEditorAtom;
using world_fixture::PrefabOverrideEditorComponent;
using world_fixture::PrefabOverrideNote;
using world_fixture::PrefabOverridePoint;
using world_fixture::PrefabOverrideTag;
using world_fixture::ReferenceProbeComponent;
using world_fixture::SaveActor;
using world_fixture::SubobjectActor;
using world_fixture::SubobjectLogicComponent;

namespace prefab_override_spawn_tests_file {

namespace {

constexpr uint64 OverrideContextKind = 0x504f56ull;
constexpr AssetId OverrideAsset{Guid{0x504f564e, 1}};
// 원형에 없는 NodeGuid다(사라진 노드).
constexpr Guid VanishedNode{0x504f5644, 1};
// 스키마에 없는 필드 ID다(사라진 경로).
constexpr Guid VanishedField{0x504f5646, 1};
// key 항목용 사라진 경로다(같은 주소의 값 항목 경로와 겹치면 집합 검증이 거부한다).
constexpr Guid VanishedKeyField{0x504f5646, 2};
constexpr Guid EventNode{0x504f5645, 1};
// 최상위 root 아래 붙인 Component 노드다.
constexpr Guid ChildNode{0x504f5643, 1};
// 추가 노드 주소의 NodeGuid다(d3 전 Unsupported 시험).
constexpr Guid AddedNode{0x504f5641, 1};
// 등록되지 않은 추가 노드 타입이다(모양 시험).
constexpr Guid UnknownShapeType{0x504f5654, 2};
// 삭제만 있는 집합 시험의 spawn 높이다(cm).
constexpr double RemovalLift = 50.0;
constexpr uint32 U32Wire = static_cast<uint32>(WireType::U32);
constexpr uint32 I64Wire = static_cast<uint32>(WireType::I64);
constexpr uint32 RecordWire = static_cast<uint32>(WireType::Record);
constexpr uint32 F32Wire = static_cast<uint32>(WireType::F32);
constexpr uint32 F64Wire = static_cast<uint32>(WireType::F64);
constexpr uint32 GuidWire = static_cast<uint32>(WireType::Guid);
constexpr uint32 StringWire = static_cast<uint32>(WireType::String);
// 주소 수 밖의 참조 번호다.
constexpr uint32 OutsideAddress = 99;
// 시험 값이다.
constexpr int32 ArchetypeValue = 1;
constexpr int32 OverrideValue = 40;
// Map 값 종류 시험 값이다(2진 소수로 정확한 값).
constexpr float WeightValue = 1.5f;
constexpr double RatioValue = 2.25;
constexpr Guid IdValue{0x49445631, 2};
// component Transform 시험의 원형·override 높이(cm)다.
constexpr double ArchetypeHeight = 50.0;
constexpr double OverrideHeight = 250.0;

// 실효 이름(도구 이름, 없으면 C++ 이름)이 name인 필드 ID다(없으면 시험 실패 — 0 ID는 집합 검증이
// 먼저 거부해 거부 시험이 엉뚱한 이유로 통과한다).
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
PrefabTypeVersion VersionOf(int32 delta = 0) noexcept {
    return PrefabTypeVersion{
        GeneratedType<T>::Id(),
        static_cast<uint32>(static_cast<int32>(GeneratedType<T>::Schema().version) + delta)};
}

bool PutU32(Array<uint8>& out, uint32 value) noexcept {
    for (uint32 shift = 0; shift < 32; shift += 8) {
        if (!out.TryPushBack(static_cast<uint8>(value >> shift))) {
            return false;
        }
    }

    return true;
}

bool PutI64(Array<uint8>& out, int64 value) noexcept {
    const uint64 bits = static_cast<uint64>(value);
    for (uint32 shift = 0; shift < 64; shift += 8) {
        if (!out.TryPushBack(static_cast<uint8>(bits >> shift))) {
            return false;
        }
    }

    return true;
}

// Guid wire payload다(high·low 순 u64 LE — ArchiveWriter::WriteGuid와 같다).
bool PutGuid(Array<uint8>& out, Guid value) noexcept {
    return PutI64(out, static_cast<int64>(value.high)) &&
           PutI64(out, static_cast<int64>(value.low));
}

bool PathLess(const Array<Guid>& left, const Array<Guid>& right) noexcept {
    const usize count = left.Size() < right.Size() ? left.Size() : right.Size();
    for (usize index = 0; index < count; ++index) {
        if (GuidLess(left[index], right[index])) {
            return true;
        }

        if (GuidLess(right[index], left[index])) {
            return false;
        }
    }

    return left.Size() < right.Size();
}

bool BytesLess(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    const usize count = left.Size() < right.Size() ? left.Size() : right.Size();
    for (usize index = 0; index < count; ++index) {
        if (left[index] != right[index]) {
            return left[index] < right[index];
        }
    }

    return left.Size() < right.Size();
}

bool SamePath(const Array<Guid>& left, const Array<Guid>& right) noexcept {
    return !PathLess(left, right) && !PathLess(right, left);
}

// 시험 집합을 만든다(항목을 아무 순서로 넣고 Sort가 정렬한다).
struct OverrideBuilder {
    explicit OverrideBuilder(Allocator& allocator) noexcept : allocator(allocator), set(allocator) {
    }

    // 원형 노드 주소(원형 순서)와 원형에 없는 노드 extra를 둔다.
    bool Begin(const PrefabArchetype& archetype, Span<const Guid> extra = {}) noexcept {
        for (const PrefabNodeInfo& info : archetype.NodeInfo()) {
            if (!Address(info.node)) {
                return false;
            }
        }

        for (const Guid& node : extra) {
            if (!Address(node)) {
                return false;
            }
        }

        set.archetypeNodes = static_cast<uint32>(set.addresses.Size());
        return true;
    }

    bool Address(Guid node) noexcept {
        PrefabNodeAddress address(allocator);
        address.node = node;
        return set.addresses.TryPushBack(Move(address)).IsOk();
    }

    // node의 주소 번호다(없으면 0).
    uint32 NumberOf(Guid node) const noexcept {
        for (usize index = 0; index < set.addresses.Size(); ++index) {
            if (set.addresses[index].node == node) {
                return static_cast<uint32>(index + 1);
            }
        }

        return 0;
    }

    bool Value(uint32 address, Span<const Guid> path, uint32 wire,
               Span<const uint8> payload) noexcept {
        PrefabValueOverride value(allocator);
        value.address = address;
        value.wireType = wire;
        return value.path.TryAppend(path) && value.payload.TryAppend(payload) &&
               set.values.TryPushBack(Move(value));
    }

    // record(기증 Actor의 Record)에서 path 단위를 뽑아 값 항목으로 둔다.
    bool ValueFrom(Span<const uint8> record, uint32 address, Span<const Guid> path) noexcept {
        RecordUnit unit;
        bool found = false;
        if (!FindRecordUnit(allocator, record, path, unit, found) || !found) {
            return false;
        }

        return Value(address, path, unit.wireType, unit.payload);
    }

    // UInt32 key 항목이다(value가 비면 Set 원소 또는 지우기).
    bool Key(uint32 address, Span<const Guid> path, uint32 key, bool removed, uint32 valueWire = 0,
             Span<const uint8> value = {}) noexcept {
        PrefabKeyOverride entry(allocator);
        entry.address = address;
        entry.keyKind = static_cast<uint32>(ValueKind::UInt32);
        entry.removed = removed;
        entry.valueWireType = valueWire;
        return entry.path.TryAppend(path) && PutU32(entry.key, key) &&
               entry.value.TryAppend(value) && set.keys.TryPushBack(Move(entry));
    }

    // 추가 노드 하나를 주소 표 끝에 둔다(Begin 뒤 — 주소 번호를 돌려준다, 실패면 0).
    uint32 Add(PrefabAddedNodeKind kind, uint32 parent, Guid type, Name name, Guid node,
               Guid subobject = {}, Span<const uint8> record = {}, uint32 version = 0) noexcept {
        PrefabAddedNode added(allocator);
        added.kind = kind;
        added.parent = parent;
        added.type = type;
        added.name = name;
        added.subobject = subobject;
        added.schemaVersion = version;
        if (!Address(node) || !added.record.TryAppend(record) ||
            !set.added.TryPushBack(Move(added))) {
            return 0;
        }

        return static_cast<uint32>(set.addresses.Size());
    }

    bool Version(PrefabTypeVersion version) noexcept {
        for (const PrefabTypeVersion& existing : set.typeVersions) {
            if (existing.type == version.type) {
                return true;
            }
        }

        return set.typeVersions.TryPushBack(version).IsOk();
    }

    // 13.3절 정렬 규칙으로 정렬한다.
    void Sort() noexcept {
        set.values.Sort(
            [](const PrefabValueOverride& left, const PrefabValueOverride& right) noexcept {
                return left.address != right.address ? left.address < right.address
                                                     : PathLess(left.path, right.path);
            });
        set.keys.Sort([](const PrefabKeyOverride& left, const PrefabKeyOverride& right) noexcept {
            if (left.address != right.address) {
                return left.address < right.address;
            }

            if (!SamePath(left.path, right.path)) {
                return PathLess(left.path, right.path);
            }

            if (left.keyKind != right.keyKind) {
                return left.keyKind < right.keyKind;
            }

            return BytesLess(left.key, right.key);
        });
        set.typeVersions.Sort(
            [](const PrefabTypeVersion& left, const PrefabTypeVersion& right) noexcept {
                return GuidLess(left.type, right.type);
            });
    }

    Allocator& allocator;
    PrefabOverrideSet set;
};

// 기증 Actor Record의 참조를 원형 주소로 바꾸는 표다.
struct NumberTable {
    static constexpr usize Capacity = 4;
    ObjectHandle handles[Capacity];
    uint32 numbers[Capacity] = {};
    usize count = 0;

    void Add(ObjectHandle handle, uint32 number) noexcept {
        REQUIRE(count < Capacity);
        handles[count] = handle;
        numbers[count] = number;
        ++count;
    }

    static Result<uint32> Number(ObjectHandle target, bool, void* user) noexcept {
        const auto* table = static_cast<const NumberTable*>(user);
        for (usize index = 0; index < table->count; ++index) {
            if (table->handles[index] == target) {
                return Result<uint32>::Success(table->numbers[index]);
            }
        }

        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }
};

// Component 노드의 NodeGuid를 정하는 표다.
struct GuidTable {
    ObjectHandle handle;
    Guid guid;

    static Result<Guid> Lookup(ObjectHandle node, void* user) noexcept {
        const auto* table = static_cast<const GuidTable*>(user);
        return Result<Guid>::Success(node == table->handle ? table->guid : Guid{});
    }
};

// 원형을 만드는 World(source)와 spawn 대상 World(target)다(편집기 구성 PrefabWorld).
struct OverrideScene {
    explicit OverrideScene(uint64 context) noexcept
        : types(allocator), modules(types, allocator), names(allocator), cache(allocator) {
        registered = names.Initialize().IsOk() && RegisterWorldTypes(modules).IsOk() &&
                     RegisterPrefabTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        source = MakeWorld("OverrideSource", context * 2);
        target = MakeWorld("OverrideTarget", context * 2 + 1);
    }

    ~OverrideScene() {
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
        desc.context = {OverrideContextKind, context};
        // 추가 노드 이름(Name)을 푸는 pool이다(엔진 World는 엔진 pool을 쓴다).
        desc.objects.names = &names;
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        return made ? Move(made.Value()) : UniquePtr<World>();
    }

    // configuration은 PrefabWorld와 Make가 만드는 원형의 구성이다.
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

    Guid NodeOf(ObjectHandle actor) noexcept {
        auto guid =
            source->With<Actor>(actor, [](Actor& value) noexcept { return value.GetEntityGuid(); });
        return guid ? guid.Value() : Guid{};
    }

    SharedPtr<const PrefabArchetype> Make(Span<const ObjectHandle> roots,
                                          const PrefabNodeGuids& guids = {}) noexcept {
        PrefabBodyEncodeResult encoded(allocator);
        if (!EncodePrefabBody(allocator, source->Objects(), types, source->Access(), roots, guids,
                              encoded)) {
            return {};
        }

        // Cooked면 타입 표를 Cooked 구성으로 다시 센다(쿠킹 본문의 표와 같다).
        WorldBodyDescription description(allocator);
        if (configuration == ClassDefaultsConfiguration::Cooked) {
            if (!DescribeWorldBody(allocator, source->Objects(), types, source->Access(),
                                   encoded.bytes.View(), configuration, MakePrefabGraphLimits(),
                                   description)) {
                return {};
            }
        } else {
            description = Move(encoded.description);
        }

        PrefabArchetypeInput input(allocator);
        input.asset = OverrideAsset;
        input.contentRevision =
            ComputePrefabContentRevision(encoded.bytes.View(), encoded.nodeInfo.View());
        input.objectCount = description.objectCount;
        if (!input.body.TryAppend(encoded.bytes.View()) ||
            !input.nodeInfo.TryAppend(encoded.nodeInfo.View()) ||
            !input.bodyTypes.TryAppend(description.types.View()) ||
            !input.bodySubobjects.TryAppend(description.subobjects.View())) {
            return {};
        }

        auto key = ComputePrefabResolvedRevision(
            allocator, types, configuration,
            PrefabResolveKeyInput{input.contentRevision, input.objectCount, input.bodyTypes.View(),
                                  input.bodySubobjects.View()});
        if (!key) {
            return {};
        }

        input.resolvedRevision = key.Value();
        auto made = ResolvePrefabArchetype(allocator, types, configuration, Move(input));
        return made ? Move(made.Value()) : SharedPtr<const PrefabArchetype>();
    }

    // donor의 Record다(참조는 numbers 표로).
    Result<Array<uint8>> Record(ObjectHandle donor, const NumberTable& numbers) noexcept {
        ObjectRecordReferences references;
        references.number = &NumberTable::Number;
        references.user = const_cast<NumberTable*>(&numbers);
        return EncodeObjectRecord(allocator, source->Objects(), source->Access(), donor,
                                  references);
    }

    // set으로 spawn한다(nodes는 원형 노드 수 — 비면 받지 않는다).
    Result<PrefabSpawnResult>
    Spawn(const SharedPtr<const PrefabArchetype>& archetype, const PrefabOverrideSet* set,
          Array<PrefabOverrideIssue>* issues, Span<ObjectHandle> nodes = {},
          AssetDiagnostic* failure = nullptr, bool tracked = false) noexcept {
        SpawnPrefabParams params;
        params.level = target->PersistentLevel();
        params.overrides = set;
        params.issues = issues;
        params.tracked = tracked;
        return SpawnPrefabArchetype(*prefabs, archetype, params, nodes, nullptr, failure);
    }

    // set으로 spawn하고 추가 노드 대응을 받는다.
    Result<PrefabSpawnResult>
    SpawnAdded(const SharedPtr<const PrefabArchetype>& archetype, const PrefabOverrideSet* set,
               Array<PrefabOverrideIssue>* issues, Array<PrefabSpawnedNode>& added,
               AssetDiagnostic* failure = nullptr, bool tracked = false) noexcept {
        SpawnPrefabParams params;
        params.level = target->PersistentLevel();
        params.overrides = set;
        params.issues = issues;
        params.tracked = tracked;
        return SpawnPrefabArchetype(*prefabs, archetype, params, {}, &added, failure);
    }

    // target pool의 이름이다(추가 노드 이름).
    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name{};
    }

    // target 객체의 이름이다.
    String NameOf(ObjectHandle object) noexcept {
        String name(allocator);
        CHECK(target->Objects().GetName(target->Access(), object, name));
        return name;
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
    NamePool names;
    PrefabArchetypeCache cache;
    ClassDefaultsConfiguration configuration = ClassDefaultsConfiguration::Editor;
    bool registered = false;
    bool sourceReady = false;
    bool targetReady = false;
    UniquePtr<World> source;
    UniquePtr<World> target;
    UniquePtr<PrefabWorld> prefabs;
    ObjectHandle sourceLevel;
};

// 진단 목록에 (code, kind, entry)가 있는지다.
bool HasIssue(Span<const PrefabOverrideIssue> issues, AssetDiagnosticCode code,
              PrefabOverrideEntryKind kind, uint32 entry) noexcept {
    for (const PrefabOverrideIssue& issue : issues) {
        if (issue.code == code && issue.kind == kind && issue.entry == entry) {
            return true;
        }
    }

    return false;
}

// values에서 path(한 단계) 항목의 위치다(없으면 IndexNone).
usize ValueIndex(const PrefabOverrideSet& set, uint32 address, Guid field) noexcept {
    for (usize index = 0; index < set.values.Size(); ++index) {
        if (set.values[index].address == address && set.values[index].path[0] == field) {
            return index;
        }
    }

    return IndexNone;
}

// keys에서 path(한 단계) 항목의 위치다(없으면 IndexNone).
usize KeyIndex(const PrefabOverrideSet& set, uint32 address, Guid field) noexcept {
    for (usize index = 0; index < set.keys.Size(); ++index) {
        if (set.keys[index].address == address && set.keys[index].path[0] == field) {
            return index;
        }
    }

    return IndexNone;
}

// 원형 노드 하나(handle)의 지금 값을 읽는 도우미다.
template <class T, class Read>
auto ReadNode(World& world, ObjectHandle node, Read&& read) noexcept {
    return world.With<T>(node, Forward<Read>(read));
}

} // namespace

// 비Atomic struct 멤버 단위와 Atomic struct 통째 단위를 부분 Record로 쓴다(나머지 필드는 원형 값).
TEST(PrefabOverride_AtomicStructAppliedByPathWire) {
    OverrideScene scene(1);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    const ObjectHandle donor = scene.Author<PrefabOverrideActor>();
    REQUIRE(scene.source->With<PrefabOverrideActor>(actor, [](PrefabOverrideActor& value) noexcept {
        value.value = ArchetypeValue;
        value.atom = PrefabOverrideAtom{1, 2};
        value.point = PrefabOverridePoint{3, 4};
    }));
    REQUIRE(scene.source->With<PrefabOverrideActor>(donor, [](PrefabOverrideActor& value) noexcept {
        value.atom = PrefabOverrideAtom{10, 20};
        value.point = PrefabOverridePoint{30, 99};
    }));
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    NumberTable numbers;
    auto record = scene.Record(donor, numbers);
    REQUIRE(record);
    OverrideBuilder builder(scene.allocator);
    REQUIRE(builder.Begin(*archetype));
    const uint32 address = builder.NumberOf(scene.NodeOf(actor));
    REQUIRE(address != 0);
    const Guid atomPath[] = {FieldOf<PrefabOverrideActor>("atom")};
    const Guid pointX[] = {FieldOf<PrefabOverrideActor>("point"),
                           FieldOf<PrefabOverridePoint>("x")};
    REQUIRE(builder.ValueFrom(record.Value().View(), address, atomPath));
    REQUIRE(builder.ValueFrom(record.Value().View(), address, pointX));
    REQUIRE(builder.Version(VersionOf<PrefabOverrideActor>()));
    builder.Sort();
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto spawned = scene.Spawn(archetype, &builder.set, &issues);
    REQUIRE(spawned);
    REQUIRE(spawned.Value().actors.Size() == 1);
    CHECK(issues.IsEmpty());
    auto read = scene.target->With<PrefabOverrideActor>(
        spawned.Value().actors[0], [](PrefabOverrideActor& value) noexcept {
            return value.value == ArchetypeValue && value.atom.a == 10 && value.atom.b == 20 &&
                   value.point.x == 30 && value.point.y == 4;
        });
    CHECK(read && read.Value());

    // override 없는 spawn은 원형 값이다(집합이 원형을 바꾸지 않는다).
    auto plain = scene.Spawn(archetype, nullptr, nullptr);
    REQUIRE(plain);
    auto kept = scene.target->With<PrefabOverrideActor>(
        plain.Value().actors[0], [](PrefabOverrideActor& value) noexcept {
            return value.atom.a == 1 && value.point.x == 3;
        });
    CHECK(kept && kept.Value());
}

// 배열·Optional·InstancedStruct·참조는 필드 통째 단위다(참조는 주소 번호 → 같은 인스턴스 노드).
TEST(PrefabOverride_ArrayOptionalInstancedStructWholeUnit) {
    OverrideScene scene(2);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    const ObjectHandle partner = scene.Author<PrefabOverrideActor>();
    const ObjectHandle donor = scene.Author<PrefabOverrideActor>();
    ObjectRegistry& registry = scene.source->Objects();
    REQUIRE(scene.source
                ->With<PrefabOverrideActor>(
                    donor,
                    [&](PrefabOverrideActor& value) noexcept {
                        bool made = value.numbers.TryPushBack(7) && value.numbers.TryPushBack(8) &&
                                    value.numbers.TryPushBack(9);
                        value.limit.Emplace(5);
                        made = made && value.payload.Emplace<PrefabOverrideTag>(
                                           scene.types, registry.ObjectAllocator());
                        if (PrefabOverrideTag* tag = value.payload.Get<PrefabOverrideTag>()) {
                            tag->level = 3;
                        }

                        return made && registry
                                           .SetReference(scene.source->Access(), donor,
                                                         value.partner, partner)
                                           .IsOk();
                    })
                .Value());
    const ObjectHandle roots[] = {actor, partner};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    OverrideBuilder builder(scene.allocator);
    REQUIRE(builder.Begin(*archetype));
    const uint32 address = builder.NumberOf(scene.NodeOf(actor));
    const uint32 partnerAddress = builder.NumberOf(scene.NodeOf(partner));
    REQUIRE(address != 0);
    REQUIRE(partnerAddress != 0);
    NumberTable numbers;
    numbers.Add(partner, partnerAddress);
    auto record = scene.Record(donor, numbers);
    REQUIRE(record);
    const char* const names[] = {"numbers", "limit", "payload", "partner"};
    for (const char* name : names) {
        const Guid path[] = {FieldOf<PrefabOverrideActor>(name)};
        REQUIRE(builder.ValueFrom(record.Value().View(), address, path));
    }

    REQUIRE(builder.Version(VersionOf<PrefabOverrideActor>()));
    builder.Sort();
    const usize nodeCount = archetype->NodeInfo().Size();
    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(nodeCount));
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto spawned = scene.Spawn(archetype, &builder.set, &issues, nodes.View());
    REQUIRE(spawned);
    CHECK(issues.IsEmpty());
    const ObjectHandle spawnedActor = nodes[address - 1];
    const ObjectHandle spawnedPartner = nodes[partnerAddress - 1];
    auto read = scene.target->With<PrefabOverrideActor>(
        spawnedActor, [&](PrefabOverrideActor& value) noexcept {
            const PrefabOverrideTag* tag = value.payload.Get<PrefabOverrideTag>();
            return value.numbers.Size() == 3 && value.numbers[0] == 7 && value.numbers[2] == 9 &&
                   value.limit.HasValue() && value.limit.Value() == 5 && tag != nullptr &&
                   tag->level == 3 && value.partner.Handle() == spawnedPartner;
        });
    CHECK(read && read.Value());
}

// Set 넣기·지우기(없는 원소 지우기는 그대로), 단일 값 Map 쓰기·넣기·지우기.
TEST(PrefabOverride_KeyEntriesSetAndMap) {
    OverrideScene scene(3);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    REQUIRE(scene.source
                ->With<PrefabOverrideActor>(actor,
                                            [](PrefabOverrideActor& value) noexcept {
                                                return value.markers.Add(1u).IsOk() &&
                                                       value.markers.Add(2u).IsOk() &&
                                                       value.scores.Insert(1u, 10).IsOk() &&
                                                       value.scores.Insert(2u, 20).IsOk();
                                            })
                .Value());
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    OverrideBuilder builder(scene.allocator);
    REQUIRE(builder.Begin(*archetype));
    const uint32 address = builder.NumberOf(scene.NodeOf(actor));
    const Guid tags[] = {FieldOf<PrefabOverrideActor>("markers")};
    const Guid scores[] = {FieldOf<PrefabOverrideActor>("scores")};
    Array<uint8> twoHundred(scene.allocator);
    Array<uint8> thirty(scene.allocator);
    REQUIRE(PutI64(twoHundred, 200));
    REQUIRE(PutI64(thirty, 30));
    REQUIRE(builder.Key(address, tags, 3, false));
    REQUIRE(builder.Key(address, tags, 1, true));
    REQUIRE(builder.Key(address, tags, 9, true));
    REQUIRE(builder.Key(address, scores, 2, false, I64Wire, twoHundred.View()));
    REQUIRE(builder.Key(address, scores, 3, false, I64Wire, thirty.View()));
    REQUIRE(builder.Key(address, scores, 1, true));
    REQUIRE(builder.Version(VersionOf<PrefabOverrideActor>()));
    builder.Sort();
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto spawned = scene.Spawn(archetype, &builder.set, &issues);
    REQUIRE(spawned);
    CHECK(issues.IsEmpty());
    auto read = scene.target->With<PrefabOverrideActor>(
        spawned.Value().actors[0], [](PrefabOverrideActor& value) noexcept {
            const int32* two = value.scores.Find(2u);
            const int32* three = value.scores.Find(3u);
            return value.markers.Count() == 2 && value.markers.Contains(2u) &&
                   value.markers.Contains(3u) && !value.markers.Contains(1u) &&
                   value.scores.Count() == 2 && !value.scores.Contains(1u) && two != nullptr &&
                   *two == 200 && three != nullptr && *three == 30;
        });
    CHECK(read && read.Value());
}

// 고아·검토·형식 불일치 항목은 적용하지 않고 진단만 남긴다(spawn 성공 — 다른 항목은 적용).
TEST(PrefabOverride_OrphanedEntriesKept) {
    OverrideScene scene(4);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    const ObjectHandle stale = scene.Author<PrefabCacheActor>();
    const ObjectHandle roots[] = {actor, stale};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    OverrideBuilder builder(scene.allocator);
    const Guid extra[] = {VanishedNode};
    REQUIRE(builder.Begin(*archetype, extra));
    const uint32 address = builder.NumberOf(scene.NodeOf(actor));
    const uint32 staleAddress = builder.NumberOf(scene.NodeOf(stale));
    const uint32 vanished = builder.NumberOf(VanishedNode);
    const Guid valuePath[] = {FieldOf<PrefabOverrideActor>("value")};
    const Guid limitPath[] = {FieldOf<PrefabOverrideActor>("limit")};
    const Guid partnerPath[] = {FieldOf<PrefabOverrideActor>("partner")};
    const Guid keptPath[] = {FieldOf<PrefabCacheActor>("kept")};
    const Guid missingPath[] = {VanishedField};
    const Guid tagsPath[] = {FieldOf<PrefabOverrideActor>("markers")};
    Array<uint8> value(scene.allocator);
    Array<uint8> reference(scene.allocator);
    Array<uint8> narrow(scene.allocator);
    REQUIRE(PutI64(value, OverrideValue));
    REQUIRE(PutU32(reference, vanished));
    REQUIRE(PutU32(narrow, 7));
    REQUIRE(builder.Value(address, valuePath, I64Wire, value.View()));
    REQUIRE(builder.Value(address, partnerPath, U32Wire, reference.View()));
    REQUIRE(builder.Value(address, missingPath, I64Wire, value.View()));
    // limit은 Optional wire다 — U32는 형식 불일치다.
    REQUIRE(builder.Value(address, limitPath, U32Wire, narrow.View()));
    REQUIRE(builder.Value(staleAddress, keptPath, I64Wire, value.View()));
    REQUIRE(builder.Value(vanished, valuePath, I64Wire, value.View()));
    REQUIRE(builder.Key(vanished, tagsPath, 1, false));
    // key 항목도 사라진 경로는 고아, 검토 노드는 검토다.
    const Guid missingKeyPath[] = {VanishedKeyField};
    REQUIRE(builder.Key(address, missingKeyPath, 1, false));
    REQUIRE(builder.Key(staleAddress, missingKeyPath, 1, false));
    REQUIRE(builder.Version(VersionOf<PrefabOverrideActor>()));
    // PrefabCacheActor는 저장 버전이 지금과 달라 검토 노드다.
    REQUIRE(builder.Version(VersionOf<PrefabCacheActor>(1)));
    builder.Sort();
    const PrefabOverrideSet& set = builder.set;
    Array<PrefabOverrideIssue> issues(scene.allocator);
    const usize nodeCount = archetype->NodeInfo().Size();
    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(nodeCount));
    auto spawned = scene.Spawn(archetype, &set, &issues, nodes.View());
    REQUIRE(spawned);
    using Kind = PrefabOverrideEntryKind;
    const auto valueAt = [&](uint32 owner, Guid field) noexcept {
        return static_cast<uint32>(ValueIndex(set, owner, field));
    };
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabReferenceToRemovedNode, Kind::Value,
                   valueAt(address, partnerPath[0])));
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabOverrideOrphaned, Kind::Value,
                   valueAt(address, VanishedField)));
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabOverrideTypeMismatch, Kind::Value,
                   valueAt(address, limitPath[0])));
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview, Kind::Value,
                   valueAt(staleAddress, keptPath[0])));
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabOverrideOrphaned, Kind::Value,
                   valueAt(vanished, valuePath[0])));
    const auto keyAt = [&](uint32 owner, Guid field) noexcept {
        return static_cast<uint32>(KeyIndex(set, owner, field));
    };
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabOverrideOrphaned, Kind::Key,
                   keyAt(vanished, tagsPath[0])));
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabOverrideOrphaned, Kind::Key,
                   keyAt(address, VanishedKeyField)));
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview, Kind::Key,
                   keyAt(staleAddress, VanishedKeyField)));
    CHECK(issues.Size() == 8);
    auto read = scene.target->With<PrefabOverrideActor>(
        nodes[address - 1], [](PrefabOverrideActor& value) noexcept {
            return value.value == OverrideValue && value.partner.Handle().IsNull() &&
                   !value.limit.HasValue();
        });
    CHECK(read && read.Value());

    // 수신자가 없으면 로그로 남기고 spawn은 그대로 성공한다.
    CHECK(scene.Spawn(archetype, &set, nullptr));
}

// 규칙 위반 항목은 spawn을 실패시킨다(InvalidArgument·PrefabOverridePathInvalid — 참조 번호 범위
// 밖은 CorruptData).
TEST(PrefabOverride_EntryRulesRejected) {
    OverrideScene scene(5);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    const ObjectHandle owner = scene.Author<SubobjectActor>();
    auto event = scene.source->AddComponent<PrefabEventComponent>(actor);
    REQUIRE(event);
    const GuidTable guids{event.Value(), EventNode};
    const ObjectHandle roots[] = {actor, owner};
    auto archetype =
        scene.Make(roots, PrefabNodeGuids{&GuidTable::Lookup, const_cast<GuidTable*>(&guids)});
    REQUIRE(archetype);
    // SubobjectActor root component 노드(선언 subobject)의 주소와 타입을 spawn 한 번으로 찾는다.
    const usize nodeCount = archetype->NodeInfo().Size();
    Array<ObjectHandle> probe(scene.allocator);
    REQUIRE(probe.TryResize(nodeCount));
    REQUIRE(scene.Spawn(archetype, nullptr, nullptr, probe.View()));
    auto ownerNode = archetype->FindNode(scene.NodeOf(owner));
    REQUIRE(ownerNode);
    auto rootHandle = scene.target->With<Actor>(
        probe[ownerNode.Value()], [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(rootHandle);
    uint32 rootIndex = 0;
    for (uint32 index = 0; index < nodeCount; ++index) {
        rootIndex = probe[index] == rootHandle.Value() ? index : rootIndex;
    }

    auto rootType = scene.target->Objects().AcquireType(scene.target->Access(), rootHandle.Value());
    REQUIRE(rootType);
    const PrefabTypeVersion rootVersion{rootType.Value().Schema().id,
                                        rootType.Value().Schema().version};

    struct Case {
        const char* name;
        ErrorCode error;
        AssetDiagnosticCode code;
    };

    // 한 항목 집합으로 spawn해 결과를 본다.
    auto run = [&](const Case& expected, auto&& fill) noexcept {
        OverrideBuilder builder(scene.allocator);
        REQUIRE(builder.Begin(*archetype));
        REQUIRE(builder.Version(VersionOf<PrefabOverrideActor>()));
        REQUIRE(builder.Version(VersionOf<PrefabEventComponent>()));
        REQUIRE(builder.Version(rootVersion));
        REQUIRE(fill(builder));
        builder.Sort();
        const usize before = scene.SpawnedCount();
        AssetDiagnostic failure;
        auto spawned = scene.Spawn(archetype, &builder.set, nullptr, {}, &failure);
        if (spawned || spawned.Error() != expected.error || failure.code != expected.code ||
            scene.SpawnedCount() != before) {
            test::RecordFailure(expected.name, __FILE__, __LINE__);
        }
    };

    const uint32 address = archetype->FindNode(scene.NodeOf(actor)).Value() + 1;
    const uint32 eventAddress = archetype->FindNode(EventNode).Value() + 1;
    const Case pathInvalid{"", ErrorCode::InvalidArgument,
                           AssetDiagnosticCode::PrefabOverridePathInvalid};
    auto single = [&](const char* name, uint32 target, Guid field, uint32 wire) noexcept {
        Case expected = pathInvalid;
        expected.name = name;
        run(expected, [&](OverrideBuilder& builder) noexcept {
            const Guid path[] = {field};
            return builder.Value(target, path, wire, {});
        });
    };

    single("EntityGuid", address, FieldOf<Actor>("entityGuid"), RecordWire);
    single("DuplicateTransient", address, FieldOf<PrefabOverrideActor>("cached"), I64Wire);
    single("SubobjectList", address, FieldOf<Actor>("components"), RecordWire);
    single("EventField", eventAddress, FieldOf<PrefabEventComponent>("fired"), RecordWire);
    // 최상위 root relativeTransform은 PF5d3부터 override 단위다(Docs/Design/Prefab 14.6절 —
    // PrefabAnchorOverrideTests). 부착 부모는 여전히 spawn이 정한다.
    single("TopRootAttachParent", rootIndex + 1, FieldOf<SceneComponent>("attachParent"), U32Wire);

    // typeVersions에 대상 타입 행이 없으면(기록 뒤 노드 타입이 바뀜) 규칙 위반이 아니라 검토다 —
    // 적용하지 않고 spawn은 된다(P4-D4).
    {
        OverrideBuilder builder(scene.allocator);
        REQUIRE(builder.Begin(*archetype));
        Array<uint8> value(scene.allocator);
        REQUIRE(PutI64(value, OverrideValue));
        const Guid path[] = {FieldOf<PrefabOverrideActor>("value")};
        REQUIRE(builder.Value(address, path, I64Wire, value.View()));
        Array<ObjectHandle> nodes(scene.allocator);
        REQUIRE(nodes.TryResize(nodeCount));
        Array<PrefabOverrideIssue> issues(scene.allocator);
        auto spawned = scene.Spawn(archetype, &builder.set, &issues, nodes.View());
        REQUIRE(spawned);
        CHECK(issues.Size() == 1);
        CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview,
                       PrefabOverrideEntryKind::Value, 0));
        auto read = scene.target->With<PrefabOverrideActor>(
            nodes[address - 1],
            [](PrefabOverrideActor& value) noexcept { return value.value != OverrideValue; });
        CHECK(read && read.Value());
    }

    // key 항목 규칙: Set·key 단위 Map이 아닌 필드, Set에 값 칸, 값 없는 Map 항목.
    const Guid numbers[] = {FieldOf<PrefabOverrideActor>("numbers")};
    const Guid byKey[] = {FieldOf<PrefabOverrideActor>("byKey")};
    const Guid named[] = {FieldOf<PrefabOverrideActor>("named")};
    const Guid tags[] = {FieldOf<PrefabOverrideActor>("markers")};
    const Guid scores[] = {FieldOf<PrefabOverrideActor>("scores")};
    Array<uint8> payload(scene.allocator);
    REQUIRE(PutI64(payload, 1));
    const Guid* const keyedFields[] = {numbers, byKey, named};
    for (const Guid* keyed : keyedFields) {
        Case expected = pathInvalid;
        expected.name = "KeyOnNonKeyedField";
        run(expected, [&](OverrideBuilder& builder) noexcept {
            return builder.Key(address, Span<const Guid>(keyed, 1), 1, false, I64Wire,
                               payload.View());
        });
    }

    Case setValue = pathInvalid;
    setValue.name = "SetWithValue";
    run(setValue, [&](OverrideBuilder& builder) noexcept {
        return builder.Key(address, tags, 1, false, I64Wire, payload.View());
    });
    Case mapEmpty = pathInvalid;
    mapEmpty.name = "MapWithoutValue";
    run(mapEmpty,
        [&](OverrideBuilder& builder) noexcept { return builder.Key(address, scores, 1, false); });

    // key 항목도 값 항목과 같은 단위 합법성이다: Transient·복제 제외 Set은 넣기·지우기 모두 거부.
    const Guid transientSet[] = {FieldOf<PrefabOverrideActor>("transientMarkers")};
    const Guid skippedSet[] = {FieldOf<PrefabOverrideActor>("skippedMarkers")};
    const Guid* const unitFields[] = {transientSet, skippedSet};
    const bool removals[] = {false, true};
    for (const Guid* unit : unitFields) {
        for (const bool removed : removals) {
            Case expected = pathInvalid;
            expected.name = unit == transientSet ? "KeyOnTransientSet" : "KeyOnSkippedSet";
            run(expected, [&](OverrideBuilder& builder) noexcept {
                return builder.Key(address, Span<const Guid>(unit, 1), 1, removed);
            });
        }
    }

    // payload 안 참조 번호가 주소 수 밖이다.
    {
        OverrideBuilder builder(scene.allocator);
        REQUIRE(builder.Begin(*archetype));
        REQUIRE(builder.Version(VersionOf<PrefabOverrideActor>()));
        Array<uint8> reference(scene.allocator);
        REQUIRE(PutU32(reference, OutsideAddress));
        const Guid path[] = {FieldOf<PrefabOverrideActor>("partner")};
        REQUIRE(builder.Value(address, path, U32Wire, reference.View()));
        const usize before = scene.SpawnedCount();
        auto spawned = scene.Spawn(archetype, &builder.set, nullptr);
        CHECK(!spawned && spawned.Error() == ErrorCode::CorruptData);
        CHECK(scene.SpawnedCount() == before);
    }
}

// 단일 값 Map key 항목의 값 종류(Float32·Float64·Guid·Utf8String)를 wire 정규형으로 쓴다.
TEST(PrefabOverride_KeyedMapValueKinds) {
    OverrideScene scene(9);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    OverrideBuilder builder(scene.allocator);
    REQUIRE(builder.Begin(*archetype));
    const uint32 address = builder.NumberOf(scene.NodeOf(actor));
    Array<uint8> weight(scene.allocator);
    Array<uint8> ratio(scene.allocator);
    Array<uint8> id(scene.allocator);
    Array<uint8> label(scene.allocator);
    ByteWriter weightWriter(weight);
    weightWriter.WriteF32LE(WeightValue);
    ByteWriter ratioWriter(ratio);
    ratioWriter.WriteF64LE(RatioValue);
    REQUIRE(weightWriter.Status());
    REQUIRE(ratioWriter.Status());
    PathKeyValue idKey;
    idKey.kind = ValueKind::Guid;
    idKey.guid = IdValue;
    REQUIRE(AppendPathKey(idKey, id));
    PathKeyValue labelKey;
    labelKey.kind = ValueKind::Utf8String;
    labelKey.text = "metal";
    REQUIRE(AppendPathKey(labelKey, label));
    const Guid weights[] = {FieldOf<PrefabOverrideActor>("weights")};
    const Guid ratios[] = {FieldOf<PrefabOverrideActor>("ratios")};
    const Guid ids[] = {FieldOf<PrefabOverrideActor>("ids")};
    const Guid labels[] = {FieldOf<PrefabOverrideActor>("labels")};
    REQUIRE(builder.Key(address, weights, 1, false, F32Wire, weight.View()));
    REQUIRE(builder.Key(address, ratios, 2, false, F64Wire, ratio.View()));
    REQUIRE(builder.Key(address, ids, 3, false, GuidWire, id.View()));
    REQUIRE(builder.Key(address, labels, 4, false, StringWire, label.View()));
    REQUIRE(builder.Version(VersionOf<PrefabOverrideActor>()));
    builder.Sort();
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto spawned = scene.Spawn(archetype, &builder.set, &issues);
    REQUIRE(spawned);
    CHECK(issues.IsEmpty());
    auto read = scene.target->With<PrefabOverrideActor>(
        spawned.Value().actors[0], [](PrefabOverrideActor& value) noexcept {
            const float* w = value.weights.Find(1u);
            const double* r = value.ratios.Find(2u);
            const Guid* g = value.ids.Find(3u);
            const String* l = value.labels.Find(4u);
            return w != nullptr && *w == WeightValue && r != nullptr && *r == RatioValue &&
                   g != nullptr && *g == IdValue && l != nullptr && l->View() == "metal";
        });
    CHECK(read && read.Value());
}

// 최상위 root가 아닌 component(root 아래 붙인 자식)의 relativeTransform 멤버는 override 단위다
// (P4-D10은 최상위 root만 spawn이 정한다).
TEST(PrefabOverride_NestedComponentTransformApplied) {
    OverrideScene scene(10);
    REQUIRE(scene.Ready());
    const ObjectHandle owner = scene.Author<SubobjectActor>();
    const ObjectHandle donorActor = scene.Author<PrefabOverrideActor>();
    auto child = scene.source->AddComponent<SceneComponent>(owner);
    auto donor = scene.source->AddComponent<SceneComponent>(donorActor);
    REQUIRE(child);
    REQUIRE(donor);
    auto root = scene.source->With<Actor>(
        owner, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(root);
    REQUIRE(!root.Value().IsNull());
    REQUIRE(scene.source->With<SceneComponent>(child.Value(), [&](SceneComponent& value) noexcept {
        if (auto moved = value.SetRelativeLocation(Vec3d(0.0, 0.0, ArchetypeHeight)); !moved) {
            return moved;
        }

        return value.AttachTo(root.Value());
    }));
    REQUIRE(scene.source->With<SceneComponent>(donor.Value(), [](SceneComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(0.0, 0.0, OverrideHeight));
    }));
    const GuidTable guids{child.Value(), ChildNode};
    const ObjectHandle roots[] = {owner};
    auto archetype =
        scene.Make(roots, PrefabNodeGuids{&GuidTable::Lookup, const_cast<GuidTable*>(&guids)});
    REQUIRE(archetype);
    OverrideBuilder builder(scene.allocator);
    REQUIRE(builder.Begin(*archetype));
    const uint32 address = builder.NumberOf(ChildNode);
    REQUIRE(address != 0);
    NumberTable numbers;
    auto record = scene.Record(donor.Value(), numbers);
    REQUIRE(record);
    // Transform은 비Atomic struct라 단위는 멤버다(translation만 바꾼다 — 회전·배율은 원형 값).
    const Guid path[] = {FieldOf<SceneComponent>("relativeTransform"),
                         FieldOf<Transform>("translation")};
    REQUIRE(builder.ValueFrom(record.Value().View(), address, path));
    REQUIRE(builder.Version(VersionOf<SceneComponent>()));
    builder.Sort();
    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(archetype->NodeInfo().Size()));
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto spawned = scene.Spawn(archetype, &builder.set, &issues, nodes.View());
    REQUIRE(spawned);
    CHECK(issues.IsEmpty());
    auto read =
        scene.target->With<SceneComponent>(nodes[address - 1], [](SceneComponent& value) noexcept {
            return value.RelativeTransform().translation.z == OverrideHeight;
        });
    CHECK(read && read.Value());
}

// Registry Map(ObjectRefMap)은 필드 통째 값 항목으로 쓴다(P4-D8 — 참조 값은 주소 번호).
TEST(PrefabOverride_RegistryMapWholeField) {
    OverrideScene scene(6);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    const ObjectHandle partner = scene.Author<PrefabOverrideActor>();
    const ObjectHandle donor = scene.Author<PrefabOverrideActor>();
    REQUIRE(
        scene.source->With<PrefabOverrideActor>(donor, [&](PrefabOverrideActor& value) noexcept {
            return scene.source->Objects().SetMapReference(scene.source->Access(), donor,
                                                           value.named, 4u, partner);
        }));
    const ObjectHandle roots[] = {actor, partner};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    OverrideBuilder builder(scene.allocator);
    REQUIRE(builder.Begin(*archetype));
    const uint32 address = builder.NumberOf(scene.NodeOf(actor));
    const uint32 partnerAddress = builder.NumberOf(scene.NodeOf(partner));
    NumberTable numbers;
    numbers.Add(partner, partnerAddress);
    auto record = scene.Record(donor, numbers);
    REQUIRE(record);
    const Guid path[] = {FieldOf<PrefabOverrideActor>("named")};
    REQUIRE(builder.ValueFrom(record.Value().View(), address, path));
    REQUIRE(builder.Version(VersionOf<PrefabOverrideActor>()));
    builder.Sort();
    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(archetype->NodeInfo().Size()));
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto spawned = scene.Spawn(archetype, &builder.set, &issues, nodes.View());
    REQUIRE(spawned);
    CHECK(issues.IsEmpty());
    const ObjectHandle spawnedPartner = nodes[partnerAddress - 1];
    auto read = scene.target->With<PrefabOverrideActor>(
        nodes[address - 1], [&](PrefabOverrideActor& value) noexcept {
            const ObjectHandle* found = value.named.Find(4u);
            return value.named.Count() == 1 && found != nullptr && *found == spawnedPartner;
        });
    CHECK(read && read.Value());
}

// 실패한 spawn은 아무것도 남기지 않고(장부·목록), 실패 전까지 붙인 진단은 남는다.
TEST(PrefabOverride_FailureLeavesNothing) {
    OverrideScene scene(7);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    OverrideBuilder builder(scene.allocator);
    REQUIRE(builder.Begin(*archetype));
    const uint32 address = builder.NumberOf(scene.NodeOf(actor));
    // 사라진 경로(고아 — 진단)와 복제 제외 필드(거부)다. 항목 순서는 정렬 순서다.
    const Guid missing[] = {VanishedField};
    const Guid cached[] = {FieldOf<PrefabOverrideActor>("cached")};
    Array<uint8> value(scene.allocator);
    REQUIRE(PutI64(value, OverrideValue));
    REQUIRE(builder.Value(address, missing, I64Wire, value.View()));
    REQUIRE(builder.Value(address, cached, I64Wire, value.View()));
    REQUIRE(builder.Version(VersionOf<PrefabOverrideActor>()));
    builder.Sort();
    const bool orphanFirst = builder.set.values[0].path[0] == VanishedField;
    Array<PrefabOverrideIssue> issues(scene.allocator);
    AssetDiagnostic failure;
    auto spawned = scene.Spawn(archetype, &builder.set, &issues, {}, &failure);
    REQUIRE(!spawned);
    CHECK(spawned.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::PrefabOverridePathInvalid);
    CHECK(scene.SpawnedCount() == 0);
    CHECK(scene.prefabs->LiveActors(OverrideAsset) == 0);
    CHECK(scene.prefabs->UsageCount() == 0);
    CHECK(issues.Size() == (orphanFirst ? 1u : 0u));

    // 같은 원형의 다음 spawn은 그대로 된다(실패가 장부를 망가뜨리지 않는다).
    auto plain = scene.Spawn(archetype, nullptr, nullptr);
    REQUIRE(plain);
    CHECK(scene.prefabs->LiveActors(OverrideAsset) == 1);
}

// 집합 검증 실패는 Stage 전 그 진단이고, 추가 노드 모양 위반(부모 0인 Actor 아닌 타입·이름 있는
// 루트·부모 있는 Actor·이름 없는 Component·클래스가 아닌 타입·모르는 타입의 이름 있는 루트)은
// PrefabOverridePathInvalid다(13.6.3절).
TEST(PrefabOverride_SetValidationBeforeStage) {
    OverrideScene scene(8);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    {
        OverrideBuilder builder(scene.allocator);
        REQUIRE(builder.Begin(*archetype));
        builder.set.archetypeNodes = static_cast<uint32>(builder.set.addresses.Size()) + 1;
        AssetDiagnostic failure;
        auto spawned = scene.Spawn(archetype, &builder.set, nullptr, {}, &failure);
        CHECK(!spawned && spawned.Error() == ErrorCode::InvalidArgument &&
              failure.code == AssetDiagnosticCode::PrefabOverridePathInvalid);
    }

    // 모양 하나씩: {부모가 원형 Actor인가, 타입, 이름}.
    struct Shape {
        bool parented;
        Guid type;
        const char* name;
    };
    const Shape shapes[] = {
        {false, GeneratedType<SceneComponent>::Id(), nullptr},
        {false, GeneratedType<SaveActor>::Id(), "Named"},
        {true, GeneratedType<SaveActor>::Id(), "Child"},
        {true, GeneratedType<SubobjectLogicComponent>::Id(), nullptr},
        {true, GeneratedType<PrefabOverridePoint>::Id(), "Point"},
        {false, UnknownShapeType, "Ghost"},
    };
    for (const Shape& shape : shapes) {
        OverrideBuilder builder(scene.allocator);
        REQUIRE(builder.Begin(*archetype));
        const uint32 parent = shape.parented ? builder.NumberOf(scene.NodeOf(actor)) : 0;
        const Name name = shape.name != nullptr ? scene.Intern(shape.name) : Name{};
        REQUIRE(builder.Add(PrefabAddedNodeKind::Object, parent, shape.type, name, AddedNode) != 0);
        AssetDiagnostic failure;
        auto spawned = scene.Spawn(archetype, &builder.set, nullptr, {}, &failure);
        CHECK(!spawned && spawned.Error() == ErrorCode::InvalidArgument &&
              failure.code == AssetDiagnosticCode::PrefabOverridePathInvalid);
    }

    CHECK(scene.SpawnedCount() == 0);
}

// 인스턴스 override 집합의 추가 중첩 인스턴스는 거부한다(P6-D8 — prefab 에셋 집합에만 있다):
// Unsupported·PrefabOverridePathInvalid, 아무것도 spawn하지 않는다.
TEST(PrefabSpawn_NestedInstanceOverrideRejected) {
    OverrideScene scene(9);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    OverrideBuilder builder(scene.allocator);
    REQUIRE(builder.Begin(*archetype));
    PrefabNodeAddress address(scene.allocator);
    address.node = AddedNode;
    PrefabAddedNode node(scene.allocator);
    node.kind = PrefabAddedNodeKind::NestedInstance;
    node.prefab.asset = AssetId{Guid{0x0e00000000000001ull, 1}};
    REQUIRE(builder.set.addresses.TryPushBack(Move(address)));
    REQUIRE(builder.set.added.TryPushBack(Move(node)));
    REQUIRE(ValidatePrefabOverrideSet(scene.allocator, builder.set, PrefabOverrideSource::Caller));
    AssetDiagnostic failure;
    auto spawned = scene.Spawn(archetype, &builder.set, nullptr, {}, &failure);
    CHECK(!spawned && spawned.Error() == ErrorCode::Unsupported &&
          failure.code == AssetDiagnosticCode::PrefabOverridePathInvalid);
    CHECK(scene.SpawnedCount() == 0);
}

// 다중 루트 원형의 첫 루트를 지운다(PF4d2 — 13.6.2절): 결과 Actor·Entity ID·장부 계수는 실효
// 루트다. 사라진 노드 삭제는 무시하고, 모든 루트를 지우면 PrefabRemoveNotAllowed다.
TEST(PrefabOverride_RemoveFirstRootOfMultiRoot) {
    OverrideScene scene(11);
    REQUIRE(scene.Ready());
    const ObjectHandle first = scene.Author<PrefabOverrideActor>();
    const ObjectHandle second = scene.Author<PrefabOverrideActor>();
    const ObjectHandle third = scene.Author<PrefabOverrideActor>();
    const ObjectHandle roots[] = {first, second, third};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    OverrideBuilder builder(scene.allocator);
    const Guid extra[] = {VanishedNode};
    REQUIRE(builder.Begin(*archetype, extra));
    REQUIRE(builder.set.removed.TryPushBack(builder.NumberOf(scene.NodeOf(first))));
    REQUIRE(builder.set.removed.TryPushBack(builder.NumberOf(VanishedNode)));
    builder.set.removed.Sort([](uint32 left, uint32 right) noexcept { return left < right; });
    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(archetype->NodeInfo().Size()));
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto spawned = scene.Spawn(archetype, &builder.set, &issues, nodes.View());
    REQUIRE(spawned);
    CHECK(issues.IsEmpty());
    const PrefabSpawnResult& result = spawned.Value();
    REQUIRE(result.actors.Size() == 2);
    // 결과는 원형 루트 순서(본문 순서 — 저작 순서가 아니다)에서 지운 루트를 뺀 것이다.
    const uint32 firstNode = archetype->FindNode(scene.NodeOf(first)).Value();
    CHECK(nodes[firstNode].IsNull());
    usize position = 0;
    for (const uint32 root : archetype->Roots()) {
        if (root == firstNode) {
            continue;
        }

        REQUIRE(position < result.actors.Size());
        CHECK(result.actors[position] == nodes[root]);
        CHECK(scene.target->GetEntityId(result.actors[position]) ==
              DerivePrefabEntityId(result.instanceGuid, archetype->NodeInfo()[root].node));
        ++position;
    }

    CHECK(position == 2);
    CHECK(scene.SpawnedCount() == 2);
    CHECK(scene.prefabs->LiveActors(OverrideAsset) == 2);

    // 모든 루트를 지우면 거부다(아무것도 남지 않는다).
    OverrideBuilder all(scene.allocator);
    REQUIRE(all.Begin(*archetype));
    for (uint32 address = 1; address <= all.set.archetypeNodes; ++address) {
        REQUIRE(all.set.removed.TryPushBack(address));
    }

    AssetDiagnostic failure;
    auto rejected = scene.Spawn(archetype, &all.set, nullptr, {}, &failure);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::PrefabRemoveNotAllowed);
    CHECK(scene.SpawnedCount() == 2);
    CHECK(scene.prefabs->LiveActors(OverrideAsset) == 2);
}

// 선언 subobject 노드는 지울 수 없다(소유 객체가 늘 만든다 — PrefabRemoveNotAllowed).
// AddComponent로 더한 Component는 지울 수 있고 소유 목록에서도 빠진다.
TEST(PrefabOverride_RemoveClassSubobjectRejected) {
    OverrideScene scene(12);
    REQUIRE(scene.Ready());
    const ObjectHandle owner = scene.Author<SubobjectActor>();
    auto extraComponent = scene.source->AddComponent<SceneComponent>(owner);
    REQUIRE(extraComponent);
    const GuidTable guids{extraComponent.Value(), ChildNode};
    const ObjectHandle roots[] = {owner};
    auto archetype =
        scene.Make(roots, PrefabNodeGuids{&GuidTable::Lookup, const_cast<GuidTable*>(&guids)});
    REQUIRE(archetype);
    uint32 declared = 0;
    for (usize index = 0; index < archetype->NodeInfo().Size() && declared == 0; ++index) {
        if (archetype->NodeInfo()[index].kind == PrefabNodeKind::ClassSubobject) {
            declared = static_cast<uint32>(index + 1);
        }
    }

    REQUIRE(declared != 0);
    {
        OverrideBuilder builder(scene.allocator);
        REQUIRE(builder.Begin(*archetype));
        REQUIRE(builder.set.removed.TryPushBack(declared));
        AssetDiagnostic failure;
        auto spawned = scene.Spawn(archetype, &builder.set, nullptr, {}, &failure);
        CHECK(!spawned && spawned.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.code == AssetDiagnosticCode::PrefabRemoveNotAllowed);
        CHECK(scene.SpawnedCount() == 0);
    }

    OverrideBuilder builder(scene.allocator);
    REQUIRE(builder.Begin(*archetype));
    const uint32 component = builder.NumberOf(ChildNode);
    REQUIRE(component != 0);
    REQUIRE(builder.set.removed.TryPushBack(component));
    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(archetype->NodeInfo().Size()));
    auto spawned = scene.Spawn(archetype, &builder.set, nullptr, nodes.View());
    REQUIRE(spawned);
    CHECK(nodes[component - 1].IsNull());
    auto listed = scene.target->With<Actor>(spawned.Value().actors[0], [](Actor& value) noexcept {
        for (const ObjectHandle item : value.Components()) {
            if (item.IsNull()) {
                return false;
            }
        }

        return true;
    });
    CHECK(listed && listed.Value());
    usize count = 0;
    for (const ObjectHandle node : nodes) {
        count += node.IsNull() ? 0 : 1;
    }

    auto components = scene.target->With<Actor>(
        spawned.Value().actors[0], [](Actor& value) noexcept { return value.Components().Size(); });
    REQUIRE(components);
    // 남은 노드 = Actor + 그 Component(지운 Component 빼고).
    CHECK(components.Value() + 1 == count);
}

// 지운 노드를 가리키던 원형 본문 참조는 null이고 본문
// 진단이다(Removed·PrefabOverrideBodyEntry·참조를 담은 노드). 지운 노드와 그 Outer 자손을 겨눈
// 항목은 고아다.
TEST(PrefabOverride_ReferenceToRemovedNodeBecomesNull) {
    OverrideScene scene(13);
    REQUIRE(scene.Ready());
    const ObjectHandle holder = scene.Author<PrefabOverrideActor>();
    const ObjectHandle removed = scene.Author<PrefabOverrideActor>();
    auto child = scene.source->AddComponent<SceneComponent>(removed);
    REQUIRE(child);
    REQUIRE(
        scene.source->With<PrefabOverrideActor>(holder, [&](PrefabOverrideActor& value) noexcept {
            return scene.source->Objects().SetReference(scene.source->Access(), holder,
                                                        value.partner, removed);
        }));
    const GuidTable guids{child.Value(), ChildNode};
    const ObjectHandle roots[] = {holder, removed};
    auto archetype =
        scene.Make(roots, PrefabNodeGuids{&GuidTable::Lookup, const_cast<GuidTable*>(&guids)});
    REQUIRE(archetype);
    OverrideBuilder builder(scene.allocator);
    REQUIRE(builder.Begin(*archetype));
    const uint32 removedAddress = builder.NumberOf(scene.NodeOf(removed));
    const uint32 childAddress = builder.NumberOf(ChildNode);
    REQUIRE(builder.set.removed.TryPushBack(removedAddress));
    Array<uint8> value(scene.allocator);
    REQUIRE(PutI64(value, OverrideValue));
    const Guid valuePath[] = {FieldOf<PrefabOverrideActor>("value")};
    const Guid locationPath[] = {FieldOf<SceneComponent>("relativeTransform"),
                                 FieldOf<Transform>("translation")};
    REQUIRE(builder.Value(removedAddress, valuePath, I64Wire, value.View()));
    REQUIRE(builder.Value(childAddress, locationPath, RecordWire, {}));
    REQUIRE(builder.Version(VersionOf<PrefabOverrideActor>()));
    REQUIRE(builder.Version(VersionOf<SceneComponent>()));
    builder.Sort();
    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(archetype->NodeInfo().Size()));
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto spawned = scene.Spawn(archetype, &builder.set, &issues, nodes.View());
    REQUIRE(spawned);
    REQUIRE(spawned.Value().actors.Size() == 1);
    using Kind = PrefabOverrideEntryKind;
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabReferenceToRemovedNode, Kind::Removed,
                   PrefabOverrideBodyEntry));
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabOverrideOrphaned, Kind::Value,
                   static_cast<uint32>(ValueIndex(builder.set, removedAddress, valuePath[0]))));
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabOverrideOrphaned, Kind::Value,
                   static_cast<uint32>(ValueIndex(builder.set, childAddress, locationPath[0]))));
    CHECK(issues.Size() == 3);
    for (const PrefabOverrideIssue& issue : issues) {
        if (issue.entry == PrefabOverrideBodyEntry) {
            CHECK(issue.node == scene.NodeOf(holder));
        }
    }

    CHECK(nodes[childAddress - 1].IsNull());
    auto read = scene.target->With<PrefabOverrideActor>(
        spawned.Value().actors[0],
        [](PrefabOverrideActor& value) noexcept { return value.partner.Handle().IsNull(); });
    CHECK(read && read.Value());
}

// 지운 노드를 Required로 가리키던 값은 spawn을 실패시킨다(P4-D5 — Required로 번지지 않는다).
TEST(PrefabOverride_RequiredToRemovedNodeFailsSpawn) {
    OverrideScene scene(14);
    REQUIRE(scene.Ready());
    const ObjectHandle needy = scene.Author<NeedyActor>();
    const ObjectHandle target = scene.Author<PrefabOverrideActor>();
    auto component = scene.source->With<NeedyActor>(
        needy, [](NeedyActor& value) noexcept { return value.needy.Handle(); });
    REQUIRE(component);
    REQUIRE(
        scene.source->With<NeedyComponent>(component.Value(), [&](NeedyComponent& value) noexcept {
            return scene.source->Objects().SetReference(scene.source->Access(), component.Value(),
                                                        value.needed, target);
        }));
    const ObjectHandle roots[] = {needy, target};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    OverrideBuilder builder(scene.allocator);
    REQUIRE(builder.Begin(*archetype));
    REQUIRE(builder.set.removed.TryPushBack(builder.NumberOf(scene.NodeOf(target))));
    AssetDiagnostic failure;
    auto spawned = scene.Spawn(archetype, &builder.set, nullptr, {}, &failure);
    CHECK(!spawned && spawned.Error() == ErrorCode::InvalidArgument);
    // Required 실패는 에셋 진단이 아니다(원인은 로그).
    CHECK(failure.code == AssetDiagnosticCode::None);
    CHECK(scene.SpawnedCount() == 0);
    CHECK(scene.prefabs->LiveActors(OverrideAsset) == 0);
    CHECK(scene.prefabs->UsageCount() == 0);
}

// 지운 Actor를 가리키던 SoftEntityId는 빈 Guid이고 본문 진단이다. 남은 Actor를 가리키는 값은 파생
// ID로 다시 매긴다.
TEST(PrefabOverride_SoftEntityIdToRemovedActorBecomesNull) {
    OverrideScene scene(15);
    REQUIRE(scene.Ready());
    const ObjectHandle pointer = scene.Author<SaveActor>();
    const ObjectHandle removed = scene.Author<SaveActor>();
    const ObjectHandle back = scene.Author<SaveActor>();
    const Guid removedEntity = scene.source->GetEntityId(removed);
    const Guid pointerEntity = scene.source->GetEntityId(pointer);
    REQUIRE(scene.source->With<SaveActor>(
        pointer, [&](SaveActor& value) noexcept { value.target.entity = removedEntity; }));
    REQUIRE(scene.source->With<SaveActor>(
        back, [&](SaveActor& value) noexcept { value.target.entity = pointerEntity; }));
    const ObjectHandle roots[] = {pointer, removed, back};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    OverrideBuilder builder(scene.allocator);
    REQUIRE(builder.Begin(*archetype));
    REQUIRE(builder.set.removed.TryPushBack(builder.NumberOf(scene.NodeOf(removed))));
    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(archetype->NodeInfo().Size()));
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto spawned = scene.Spawn(archetype, &builder.set, &issues, nodes.View());
    REQUIRE(spawned);
    REQUIRE(spawned.Value().actors.Size() == 2);
    const ObjectHandle spawnedPointer = nodes[archetype->FindNode(scene.NodeOf(pointer)).Value()];
    const ObjectHandle spawnedBack = nodes[archetype->FindNode(scene.NodeOf(back)).Value()];
    CHECK(issues.Size() == 1);
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabReferenceToRemovedNode,
                   PrefabOverrideEntryKind::Removed, PrefabOverrideBodyEntry));
    CHECK(!issues.IsEmpty() && issues[0].node == scene.NodeOf(pointer));
    auto cleared = scene.target->With<SaveActor>(
        spawnedPointer, [](SaveActor& value) noexcept { return value.target.entity; });
    CHECK(cleared && cleared.Value() == Guid{});
    auto remapped = scene.target->With<SaveActor>(
        spawnedBack, [](SaveActor& value) noexcept { return value.target.entity; });
    CHECK(remapped && remapped.Value() == scene.target->GetEntityId(spawnedPointer));
}

// override 값이 지운 노드를 가리킨다(13.6.2절): 참조 값 항목은 그 항목의 진단(Value)·null이고,
// SoftEntityId 값은 원형 본문 값과 같이 다시 매기기가 빈 Guid로 쓰고 본문 진단(노드마다 하나)이다.
TEST(PrefabOverride_OverrideValuesToRemovedNodes) {
    OverrideScene scene(16);
    REQUIRE(scene.Ready());
    const ObjectHandle holder = scene.Author<PrefabOverrideActor>();
    const ObjectHandle removed = scene.Author<SaveActor>();
    const ObjectHandle pointer = scene.Author<SaveActor>();
    const Guid removedEntity = scene.source->GetEntityId(removed);
    // 본문에도 같은 값이 있다(override 값과 본문 값이 한 노드에서 진단 하나로 합쳐진다).
    REQUIRE(scene.source->With<SaveActor>(
        pointer, [&](SaveActor& value) noexcept { value.target.entity = removedEntity; }));
    const ObjectHandle roots[] = {holder, removed, pointer};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    OverrideBuilder builder(scene.allocator);
    REQUIRE(builder.Begin(*archetype));
    const uint32 holderAddress = builder.NumberOf(scene.NodeOf(holder));
    const uint32 removedAddress = builder.NumberOf(scene.NodeOf(removed));
    const uint32 pointerAddress = builder.NumberOf(scene.NodeOf(pointer));
    REQUIRE(builder.set.removed.TryPushBack(removedAddress));
    Array<uint8> reference(scene.allocator);
    Array<uint8> entity(scene.allocator);
    REQUIRE(PutU32(reference, removedAddress));
    REQUIRE(PutGuid(entity, removedEntity));
    const Guid partnerPath[] = {FieldOf<PrefabOverrideActor>("partner")};
    const Guid targetPath[] = {FieldOf<SaveActor>("target"), FieldOf<SoftEntityId>("entity")};
    REQUIRE(builder.Value(holderAddress, partnerPath, U32Wire, reference.View()));
    REQUIRE(builder.Value(pointerAddress, targetPath, GuidWire, entity.View()));
    REQUIRE(builder.Version(VersionOf<PrefabOverrideActor>()));
    REQUIRE(builder.Version(VersionOf<SaveActor>()));
    builder.Sort();
    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(archetype->NodeInfo().Size()));
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto spawned = scene.Spawn(archetype, &builder.set, &issues, nodes.View());
    REQUIRE(spawned);
    REQUIRE(spawned.Value().actors.Size() == 2);
    using Kind = PrefabOverrideEntryKind;
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabReferenceToRemovedNode, Kind::Value,
                   static_cast<uint32>(ValueIndex(builder.set, holderAddress, partnerPath[0]))));
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabReferenceToRemovedNode, Kind::Removed,
                   PrefabOverrideBodyEntry));
    CHECK(issues.Size() == 2);
    for (const PrefabOverrideIssue& issue : issues) {
        if (issue.entry == PrefabOverrideBodyEntry) {
            CHECK(issue.node == scene.NodeOf(pointer));
        }
    }

    auto partner = scene.target->With<PrefabOverrideActor>(
        nodes[holderAddress - 1],
        [](PrefabOverrideActor& value) noexcept { return value.partner.Handle().IsNull(); });
    CHECK(partner && partner.Value());
    auto cleared = scene.target->With<SaveActor>(
        nodes[pointerAddress - 1], [](SaveActor& value) noexcept { return value.target.entity; });
    CHECK(cleared && cleared.Value() == Guid{});
}

// 삭제만 있는 집합(값·key 항목 없음): SoftEntityId가 없는 원형은 다시 매기기를 건너뛰고, 있는
// 원형은 지운 Actor를 가리키던 값을 빈 Guid로 쓴다. 첫 루트를 지워도 남은 루트의 Transform·부착은
// spawn 인자대로다.
TEST(PrefabOverride_RemovalOnlySets) {
    OverrideScene scene(17);
    REQUIRE(scene.Ready());
    {
        const ObjectHandle first = scene.Author<SubobjectActor>();
        const ObjectHandle second = scene.Author<SubobjectActor>();
        const ObjectHandle roots[] = {first, second};
        auto archetype = scene.Make(roots);
        REQUIRE(archetype);
        REQUIRE(!archetype->HoldsSoftEntityIds());
        OverrideBuilder builder(scene.allocator);
        REQUIRE(builder.Begin(*archetype));
        const uint32 firstRoot = archetype->Roots()[0];
        REQUIRE(builder.set.removed.TryPushBack(firstRoot + 1));
        auto holder = scene.target->SpawnActor<SubobjectActor>();
        REQUIRE(holder);
        auto parent = scene.target->With<Actor>(
            holder.Value(), [](Actor& value) noexcept { return value.RootComponent(); });
        REQUIRE(parent && !parent.Value().IsNull());
        SpawnPrefabParams params;
        params.level = scene.target->PersistentLevel();
        params.overrides = &builder.set;
        params.attachParent = parent.Value();
        params.transform.translation = Vec3d(0.0, 0.0, RemovalLift);
        Array<PrefabOverrideIssue> issues(scene.allocator);
        params.issues = &issues;
        auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params);
        REQUIRE(spawned);
        CHECK(issues.IsEmpty());
        REQUIRE(spawned.Value().actors.Size() == 1);
        auto root = scene.target->With<Actor>(
            spawned.Value().actors[0], [](Actor& value) noexcept { return value.RootComponent(); });
        REQUIRE(root);
        auto attached =
            scene.target->With<SceneComponent>(root.Value(), [&](SceneComponent& value) noexcept {
                return value.Parent() == parent.Value() &&
                       value.RelativeTransform().translation.z == RemovalLift;
            });
        CHECK(attached && attached.Value());
    }

    const ObjectHandle pointer = scene.Author<SaveActor>();
    const ObjectHandle removed = scene.Author<SaveActor>();
    REQUIRE(scene.source->With<SaveActor>(pointer, [&](SaveActor& value) noexcept {
        value.target.entity = scene.source->GetEntityId(removed);
    }));
    const ObjectHandle roots[] = {pointer, removed};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    REQUIRE(archetype->HoldsSoftEntityIds());
    OverrideBuilder builder(scene.allocator);
    REQUIRE(builder.Begin(*archetype));
    REQUIRE(builder.set.removed.TryPushBack(builder.NumberOf(scene.NodeOf(removed))));
    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(archetype->NodeInfo().Size()));
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto spawned = scene.Spawn(archetype, &builder.set, &issues, nodes.View());
    REQUIRE(spawned);
    CHECK(issues.Size() == 1);
    auto cleared = scene.target->With<SaveActor>(
        nodes[archetype->FindNode(scene.NodeOf(pointer)).Value()],
        [](SaveActor& value) noexcept { return value.target.entity; });
    CHECK(cleared && cleared.Value() == Guid{});
}

// 선언 subobject 표에서 type 항목의 SubobjectGuid다.
template <class Owner>
Guid SubobjectOf(TypeId type) noexcept {
    for (const SubobjectSchema& entry : GeneratedType<Owner>::Schema().subobjects) {
        if (entry.type == type) {
            return entry.id;
        }
    }

    CHECK(false);
    return Guid{};
}

constexpr Guid AddedActorNode{0x504f5641, 2};
constexpr Guid AddedLogicNode{0x504f5641, 3};
constexpr Guid AddedExtraNode{0x504f5641, 4};
constexpr Guid AddedSaveNode{0x504f5641, 5};
constexpr Guid UnknownAddedType{0x504f5654, 1};
constexpr Guid UnknownSubobject{0x504f5653, 1};
constexpr int32 DonorLevel = 7;

// 추가 노드(13.6.3절): 추가 루트 Actor·그 선언 subobject 묶기(Record)·원형 Actor 아래 추가
// Component(소유 목록·Record)·추가 Actor의 값 항목(SoftEntityId → 다시 매기기)과 원형 루트 삭제를
// 함께 한다. 결과·Entity ID·장부는 실효 루트, added 출력은 주소 순 대응이다. 생성 출처(14.4절):
// 추가 노드는 InstanceAdded, 추가 노드의 선언 subobject는 ClassSubobject, 원형 노드는 PrefabNode다.
TEST(PrefabOverride_AddAndRemoveNodes) {
    OverrideScene scene(18);
    REQUIRE(scene.Ready());
    const ObjectHandle kept = scene.Author<SubobjectActor>();
    const ObjectHandle removed = scene.Author<SaveActor>();
    const ObjectHandle donorOwner = scene.Author<SubobjectActor>();
    auto donor = scene.source->AddComponent<SubobjectLogicComponent>(donorOwner);
    REQUIRE(donor);
    REQUIRE(scene.source->With<SubobjectLogicComponent>(
        donor.Value(), [](SubobjectLogicComponent& value) noexcept { value.level = DonorLevel; }));
    auto record = scene.Record(donor.Value(), NumberTable{});
    REQUIRE(record);
    const ObjectHandle roots[] = {kept, removed};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    OverrideBuilder builder(scene.allocator);
    REQUIRE(builder.Begin(*archetype));
    const uint32 keptAddress = builder.NumberOf(scene.NodeOf(kept));
    REQUIRE(builder.set.removed.TryPushBack(builder.NumberOf(scene.NodeOf(removed))));
    const uint32 logicVersion = GeneratedType<SubobjectLogicComponent>::Schema().version;
    const uint32 actor = builder.Add(PrefabAddedNodeKind::Object, 0,
                                     GeneratedType<SubobjectActor>::Id(), Name{}, AddedActorNode);
    const uint32 logic =
        builder.Add(PrefabAddedNodeKind::DeclaredSubobject, actor, Guid{}, Name{}, AddedLogicNode,
                    SubobjectOf<SubobjectActor>(GeneratedType<SubobjectLogicComponent>::Id()),
                    record.Value().View(), logicVersion);
    const uint32 extra = builder.Add(
        PrefabAddedNodeKind::Object, keptAddress, GeneratedType<SubobjectLogicComponent>::Id(),
        scene.Intern("Extra"), AddedExtraNode, Guid{}, record.Value().View(), logicVersion);
    const uint32 save = builder.Add(PrefabAddedNodeKind::Object, 0, GeneratedType<SaveActor>::Id(),
                                    Name{}, AddedSaveNode);
    REQUIRE(actor != 0 && logic != 0 && extra != 0 && save != 0);
    Array<uint8> entity(scene.allocator);
    REQUIRE(PutGuid(entity, scene.NodeOf(kept)));
    const Guid targetPath[] = {FieldOf<SaveActor>("target"), FieldOf<SoftEntityId>("entity")};
    REQUIRE(builder.Value(save, targetPath, GuidWire, entity.View()));
    REQUIRE(builder.Version(VersionOf<SaveActor>()));
    builder.Sort();
    Array<PrefabOverrideIssue> issues(scene.allocator);
    Array<PrefabSpawnedNode> added(scene.allocator);
    auto spawned = scene.SpawnAdded(archetype, &builder.set, &issues, added);
    REQUIRE(spawned);
    CHECK(issues.IsEmpty());
    REQUIRE(added.Size() == 4);
    const Guid addedGuids[] = {AddedActorNode, AddedLogicNode, AddedExtraNode, AddedSaveNode};
    for (usize index = 0; index < added.Size(); ++index) {
        CHECK(!added[index].handle.IsNull());
        CHECK(added[index].node == addedGuids[index]);
    }

    // 실효 루트 = 남은 원형 루트, 그 뒤 추가 루트 주소 순.
    const PrefabSpawnResult& result = spawned.Value();
    REQUIRE(result.actors.Size() == 3);
    CHECK(result.actors[1] == added[0].handle);
    CHECK(result.actors[2] == added[3].handle);
    const Guid rootGuids[] = {scene.NodeOf(kept), AddedActorNode, AddedSaveNode};
    for (usize index = 0; index < result.actors.Size(); ++index) {
        CHECK(scene.target->GetEntityId(result.actors[index]) ==
              DerivePrefabEntityId(result.instanceGuid, rootGuids[index]));
    }

    CHECK(scene.SpawnedCount() == 3);
    CHECK(scene.prefabs->LiveActors(OverrideAsset) == 3);
    auto origin = [&](ObjectHandle handle) noexcept {
        auto read = scene.target->Objects().GetOrigin(scene.target->Access(), handle);
        CHECK(read);
        return read ? read.Value() : ObjectOrigin::Default;
    };
    CHECK(origin(result.actors[0]) == ObjectOrigin::PrefabNode);
    CHECK(origin(added[0].handle) == ObjectOrigin::InstanceAdded);
    CHECK(origin(added[1].handle) == ObjectOrigin::ClassSubobject);
    CHECK(origin(added[2].handle) == ObjectOrigin::InstanceAdded);
    CHECK(origin(added[3].handle) == ObjectOrigin::InstanceAdded);
    // 선언 subobject 묶기: 추가 Actor의 logic이 그 노드이고 Record가 쓰였다.
    auto bound = scene.target->With<SubobjectActor>(
        added[0].handle, [&](SubobjectActor& value) { return value.Logic() == added[1].handle; });
    CHECK(bound && bound.Value());
    // 원형 Actor 아래 추가 Component: Outer·소유 목록·이름·Record.
    auto outer = scene.target->Objects().GetOuter(scene.target->Access(), added[2].handle);
    REQUIRE(outer);
    CHECK(outer.Value() == result.actors[0]);
    auto listed = scene.target->With<Actor>(result.actors[0], [&](Actor& value) noexcept {
        for (const ObjectHandle item : value.Components()) {
            if (item == added[2].handle) {
                return true;
            }
        }

        return false;
    });
    CHECK(listed && listed.Value());
    CHECK(scene.NameOf(added[2].handle).View() == StringView("Extra"));
    const usize recorded[] = {1, 2};
    for (const usize index : recorded) {
        auto level = scene.target->With<SubobjectLogicComponent>(
            added[index].handle,
            [](SubobjectLogicComponent& value) noexcept { return value.level; });
        CHECK(level && level.Value() == DonorLevel);
    }

    // 추가 Actor 값 항목의 SoftEntityId(원형 Actor NodeGuid)는 그 인스턴스 Entity ID로 바뀐다.
    auto target = scene.target->With<SaveActor>(
        added[3].handle, [](SaveActor& value) noexcept { return value.target.entity; });
    CHECK(target && target.Value() == scene.target->GetEntityId(result.actors[0]));
}

// 이름 겹침은 _<n> 접미와 진단, 부모가 지워졌거나 만들지 않은 노드는 부모 없음(자손도), 모르는
// 타입·없는 SubobjectGuid는 고아다(13.6.3절). 그래도 spawn은 성공한다.
TEST(PrefabOverride_AddedNodeNameConflictAndMissingParent) {
    OverrideScene scene(19);
    REQUIRE(scene.Ready());
    const ObjectHandle kept = scene.Author<SubobjectActor>();
    const ObjectHandle removed = scene.Author<SubobjectActor>();
    const ObjectHandle roots[] = {kept, removed};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    OverrideBuilder builder(scene.allocator);
    REQUIRE(builder.Begin(*archetype));
    const uint32 keptAddress = builder.NumberOf(scene.NodeOf(kept));
    const uint32 removedAddress = builder.NumberOf(scene.NodeOf(removed));
    REQUIRE(builder.set.removed.TryPushBack(removedAddress));
    const Guid logicType = GeneratedType<SubobjectLogicComponent>::Id();
    using Kind = PrefabAddedNodeKind;
    uint64 next = 10;
    auto add = [&](Kind kind, uint32 parent, Guid type, StringView name,
                   Guid subobject = {}) noexcept {
        return builder.Add(kind, parent, type, name.IsEmpty() ? Name{} : scene.Intern(name),
                           Guid{0x504f5641, ++next}, subobject);
    };
    const uint32 declaredName = add(Kind::Object, keptAddress, logicType, "logic");
    const uint32 first = add(Kind::Object, keptAddress, logicType, "Extra");
    const uint32 second = add(Kind::Object, keptAddress, logicType, "Extra");
    const uint32 lost = add(Kind::Object, removedAddress, logicType, "Lost");
    const uint32 deeper = add(Kind::Object, lost, logicType, "Deeper");
    const uint32 ghost = add(Kind::Object, keptAddress, UnknownAddedType, "Ghost");
    const uint32 underGhost = add(Kind::Object, ghost, logicType, "Haunt");
    const uint32 owner = add(Kind::Object, 0, GeneratedType<SubobjectActor>::Id(), {});
    const uint32 missing = add(Kind::DeclaredSubobject, owner, Guid{}, {}, UnknownSubobject);
    REQUIRE(declaredName != 0 && first != 0 && second != 0 && lost != 0 && deeper != 0 &&
            ghost != 0 && underGhost != 0 && owner != 0 && missing != 0);
    Array<PrefabOverrideIssue> issues(scene.allocator);
    Array<PrefabSpawnedNode> added(scene.allocator);
    auto spawned = scene.SpawnAdded(archetype, &builder.set, &issues, added);
    REQUIRE(spawned);
    REQUIRE(added.Size() == 9);
    const uint32 base = builder.set.archetypeNodes + 1;
    using Code = AssetDiagnosticCode;
    const auto has = [&](Code code, uint32 address) noexcept {
        return HasIssue(issues.View(), code, PrefabOverrideEntryKind::Added, address - base);
    };
    CHECK(has(Code::PrefabNodeNameConflict, declaredName));
    CHECK(has(Code::PrefabNodeNameConflict, second));
    CHECK(has(Code::PrefabAddedNodeParentMissing, lost));
    CHECK(has(Code::PrefabAddedNodeParentMissing, deeper));
    CHECK(has(Code::PrefabOverrideOrphaned, ghost));
    CHECK(has(Code::PrefabAddedNodeParentMissing, underGhost));
    CHECK(has(Code::PrefabOverrideOrphaned, missing));
    CHECK(issues.Size() == 7);
    CHECK(scene.NameOf(added[declaredName - base].handle).View() == StringView("logic_1"));
    CHECK(scene.NameOf(added[first - base].handle).View() == StringView("Extra"));
    CHECK(scene.NameOf(added[second - base].handle).View() == StringView("Extra_1"));
    const uint32 skipped[] = {lost, deeper, ghost, underGhost, missing};
    for (const uint32 address : skipped) {
        CHECK(added[address - base].handle.IsNull());
    }

    // 추가 루트는 남은 원형 루트 뒤에 있다(모르는 타입 노드는 루트가 아니다).
    CHECK(spawned.Value().actors.Size() == 2);
}

// 진단 목록에서 적용하지 못한 항목 표를 만든다(Docs/Design/Prefab 16.6절 — 고아·형식 불일치·검토·
// 부모 없는 추가 코드, (kind, entry) 순·중복 없음).
Array<PrefabOverrideEntryRef> UnappliedOf(Allocator& allocator,
                                          Span<const PrefabOverrideIssue> issues) noexcept {
    Array<PrefabOverrideEntryRef> out(allocator);
    for (const PrefabOverrideIssue& issue : issues) {
        if (issue.code != AssetDiagnosticCode::PrefabOverrideOrphaned &&
            issue.code != AssetDiagnosticCode::PrefabOverrideTypeMismatch &&
            issue.code != AssetDiagnosticCode::PrefabOverrideNeedsReview &&
            issue.code != AssetDiagnosticCode::PrefabAddedNodeParentMissing) {
            continue;
        }

        const PrefabOverrideEntryRef ref{issue.kind, issue.entry};
        usize at = 0;
        while (at < out.Size() && out[at] < ref) {
            ++at;
        }

        if (at == out.Size() || !(out[at] == ref)) {
            CHECK(out.TryInsert(ref, at));
        }
    }

    return out;
}

bool SameEntries(Span<const PrefabOverrideEntryRef> left,
                 Span<const PrefabOverrideEntryRef> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

bool HoldsEntry(Span<const PrefabOverrideEntryRef> entries, PrefabOverrideEntryKind kind,
                uint32 entry) noexcept {
    for (const PrefabOverrideEntryRef& ref : entries) {
        if (ref == PrefabOverrideEntryRef{kind, entry}) {
            return true;
        }
    }

    return false;
}

// 추적 spawn은 적용하지 못한 항목을 추적 항목 unapplied에 남긴다(Docs/Design/Prefab/
// 15-Pf7Propagation.ko.md 16.6절 PF7a1a): 고아 값·key(사라진 필드·사라진 노드), 형식 불일치 값,
// 검토 값·key, 부모 없는 추가 노드(자손 포함)·모르는 타입 추가 노드·모르는 선언 subobject 추가
// 노드가 (kind, entry) 순·중복 없이 들고, 사라진 노드를 가리킨 참조 값(PrefabReferenceToRemovedNode
// — 적용함)·이름 겹침 추가 노드(접미로 적용함)·원형 노드 삭제는 들지 않는다. 진단 수신 목록이 없는
// spawn도 같은 표를 남기고, 추적하지 않는 spawn은 항목이 없다.
TEST(PrefabRebase_UnappliedRecorded) {
    OverrideScene scene(54);
    REQUIRE(scene.Ready());
    using Kind = PrefabOverrideEntryKind;
    using Code = AssetDiagnosticCode;
    {
        const ObjectHandle actor = scene.Author<PrefabOverrideActor>();
        const ObjectHandle stale = scene.Author<PrefabCacheActor>();
        const ObjectHandle roots[] = {actor, stale};
        auto archetype = scene.Make(roots);
        REQUIRE(archetype);
        OverrideBuilder builder(scene.allocator);
        const Guid extra[] = {VanishedNode};
        REQUIRE(builder.Begin(*archetype, extra));
        const uint32 address = builder.NumberOf(scene.NodeOf(actor));
        const uint32 staleAddress = builder.NumberOf(scene.NodeOf(stale));
        const uint32 vanished = builder.NumberOf(VanishedNode);
        const Guid valuePath[] = {FieldOf<PrefabOverrideActor>("value")};
        const Guid limitPath[] = {FieldOf<PrefabOverrideActor>("limit")};
        const Guid partnerPath[] = {FieldOf<PrefabOverrideActor>("partner")};
        const Guid keptPath[] = {FieldOf<PrefabCacheActor>("kept")};
        const Guid missingPath[] = {VanishedField};
        const Guid tagsPath[] = {FieldOf<PrefabOverrideActor>("markers")};
        const Guid missingKeyPath[] = {VanishedKeyField};
        Array<uint8> value(scene.allocator);
        Array<uint8> reference(scene.allocator);
        Array<uint8> narrow(scene.allocator);
        REQUIRE(PutI64(value, OverrideValue));
        REQUIRE(PutU32(reference, vanished));
        REQUIRE(PutU32(narrow, 7));
        REQUIRE(builder.Value(address, valuePath, I64Wire, value.View()));
        REQUIRE(builder.Value(address, partnerPath, U32Wire, reference.View()));
        REQUIRE(builder.Value(address, missingPath, I64Wire, value.View()));
        REQUIRE(builder.Value(address, limitPath, U32Wire, narrow.View()));
        REQUIRE(builder.Value(staleAddress, keptPath, I64Wire, value.View()));
        REQUIRE(builder.Value(vanished, valuePath, I64Wire, value.View()));
        REQUIRE(builder.Key(vanished, tagsPath, 1, false));
        REQUIRE(builder.Key(address, missingKeyPath, 1, false));
        REQUIRE(builder.Key(staleAddress, missingKeyPath, 1, false));
        REQUIRE(builder.Version(VersionOf<PrefabOverrideActor>()));
        REQUIRE(builder.Version(VersionOf<PrefabCacheActor>(1)));
        builder.Sort();
        const PrefabOverrideSet& set = builder.set;
        Array<PrefabOverrideIssue> issues(scene.allocator);
        auto spawned = scene.Spawn(archetype, &set, &issues, {}, nullptr, true);
        REQUIRE(spawned);
        const PrefabInstanceRecord* record = scene.prefabs->FindInstance(spawned.Value().instance);
        REQUIRE(record != nullptr);
        const Array<PrefabOverrideEntryRef> expected = UnappliedOf(scene.allocator, issues.View());
        // 값 넷(고아 둘·형식 불일치·검토)·key 셋(고아 둘·검토)이다.
        constexpr usize Unapplied = 7;
        CHECK(expected.Size() == Unapplied);
        CHECK(SameEntries(record->unapplied.View(), expected.View()));
        const auto valueAt = [&](uint32 owner, Guid field) noexcept {
            return static_cast<uint32>(ValueIndex(set, owner, field));
        };
        const auto keyAt = [&](uint32 owner, Guid field) noexcept {
            return static_cast<uint32>(KeyIndex(set, owner, field));
        };
        const Span<const PrefabOverrideEntryRef> table = record->unapplied.View();
        CHECK(HoldsEntry(table, Kind::Value, valueAt(address, VanishedField)));
        CHECK(HoldsEntry(table, Kind::Value, valueAt(address, limitPath[0])));
        CHECK(HoldsEntry(table, Kind::Value, valueAt(staleAddress, keptPath[0])));
        CHECK(HoldsEntry(table, Kind::Value, valueAt(vanished, valuePath[0])));
        CHECK(HoldsEntry(table, Kind::Key, keyAt(vanished, tagsPath[0])));
        CHECK(HoldsEntry(table, Kind::Key, keyAt(address, VanishedKeyField)));
        CHECK(HoldsEntry(table, Kind::Key, keyAt(staleAddress, VanishedKeyField)));
        // 참조 진단 항목(적용함)과 적용한 값은 들지 않는다.
        CHECK(HasIssue(issues.View(), Code::PrefabReferenceToRemovedNode, Kind::Value,
                       valueAt(address, partnerPath[0])));
        CHECK(!HoldsEntry(table, Kind::Value, valueAt(address, partnerPath[0])));
        CHECK(!HoldsEntry(table, Kind::Value, valueAt(address, valuePath[0])));
        for (usize index = 1; index < table.Size(); ++index) {
            CHECK(table[index - 1] < table[index]);
        }

        // 진단 수신 목록이 없어도 같은 표다.
        auto silent = scene.Spawn(archetype, &set, nullptr, {}, nullptr, true);
        REQUIRE(silent);
        const PrefabInstanceRecord* quiet = scene.prefabs->FindInstance(silent.Value().instance);
        REQUIRE(quiet != nullptr);
        CHECK(SameEntries(quiet->unapplied.View(), expected.View()));

        // 추적하지 않는 spawn은 항목이 없다.
        auto plain = scene.Spawn(archetype, &set, nullptr);
        REQUIRE(plain);
        CHECK(!plain.Value().instance.IsValid());

        // override 없는 추적 spawn은 표가 빈다.
        auto bare = scene.Spawn(archetype, nullptr, nullptr, {}, nullptr, true);
        REQUIRE(bare);
        const PrefabInstanceRecord* empty = scene.prefabs->FindInstance(bare.Value().instance);
        REQUIRE(empty != nullptr);
        CHECK(empty->unapplied.IsEmpty());
    }

    // 추가 노드: 부모가 지워진 노드와 그 자손, 모르는 타입 노드와 그 자손, 모르는 선언 subobject
    // 노드가 들고, 이름 겹침 노드와 원형 노드 삭제는 들지 않는다.
    {
        const ObjectHandle kept = scene.Author<SubobjectActor>();
        const ObjectHandle removed = scene.Author<SubobjectActor>();
        const ObjectHandle roots[] = {kept, removed};
        auto archetype = scene.Make(roots);
        REQUIRE(archetype);
        OverrideBuilder builder(scene.allocator);
        REQUIRE(builder.Begin(*archetype));
        const uint32 keptAddress = builder.NumberOf(scene.NodeOf(kept));
        const uint32 removedAddress = builder.NumberOf(scene.NodeOf(removed));
        REQUIRE(builder.set.removed.TryPushBack(removedAddress));
        const Guid logicType = GeneratedType<SubobjectLogicComponent>::Id();
        using AddedKind = PrefabAddedNodeKind;
        uint64 next = 40;
        auto add = [&](AddedKind kind, uint32 parent, Guid type, StringView name,
                       Guid subobject = {}) noexcept {
            return builder.Add(kind, parent, type, name.IsEmpty() ? Name{} : scene.Intern(name),
                               Guid{0x504f5641, ++next}, subobject);
        };
        const uint32 declaredName = add(AddedKind::Object, keptAddress, logicType, "logic");
        const uint32 lost = add(AddedKind::Object, removedAddress, logicType, "Lost");
        const uint32 deeper = add(AddedKind::Object, lost, logicType, "Deeper");
        const uint32 ghost = add(AddedKind::Object, keptAddress, UnknownAddedType, "Ghost");
        const uint32 underGhost = add(AddedKind::Object, ghost, logicType, "Haunt");
        const uint32 owner = add(AddedKind::Object, 0, GeneratedType<SubobjectActor>::Id(), {});
        const uint32 missing =
            add(AddedKind::DeclaredSubobject, owner, Guid{}, {}, UnknownSubobject);
        // 노드는 만들지만 Record의 level 필드 wire가 스키마와 다르다(형식 불일치 진단 — 그 항목은
        // 표에 들지 않는다, 수집이 만든 노드를 다시 찍는다).
        const TypeSchema& logicSchema = GeneratedType<SubobjectLogicComponent>::Schema();
        RecordBuilder mismatchedRecord(scene.allocator, logicType, logicSchema.version);
        Array<uint8> eight(scene.allocator);
        REQUIRE(PutI64(eight, OverrideValue));
        Array<uint8> guidBytes(scene.allocator);
        REQUIRE(guidBytes.TryResize(sizeof(Guid)));
        REQUIRE(mismatchedRecord.AddField(FieldOf<SubobjectLogicComponent>("level"), WireType::Guid,
                                          guidBytes.View()));
        auto built = mismatchedRecord.Build();
        REQUIRE(built);
        const uint32 partial = builder.Add(AddedKind::Object, keptAddress, logicType,
                                           scene.Intern("Partial"), Guid{0x504f5641, ++next},
                                           Guid{}, built.Value().View(), logicSchema.version);
        // 저장 버전이 다른 추가 노드는 검토(만들지 않음)라 든다.
        const uint32 stale = builder.Add(AddedKind::Object, keptAddress, logicType,
                                         scene.Intern("Stale"), Guid{0x504f5641, ++next}, Guid{},
                                         built.Value().View(), logicSchema.version + 1);
        REQUIRE(declaredName != 0 && lost != 0 && deeper != 0 && ghost != 0 && underGhost != 0 &&
                owner != 0 && missing != 0 && partial != 0 && stale != 0);
        // 만들지 않은 추가 노드를 겨눈 값 항목은 고아로 든다(PF7a1b가 옮길 값의 입력).
        const Guid valuePath[] = {FieldOf<SubobjectLogicComponent>("level")};
        REQUIRE(builder.Value(lost, valuePath, I64Wire, eight.View()));
        builder.Sort();
        Array<PrefabOverrideIssue> issues(scene.allocator);
        Array<PrefabSpawnedNode> added(scene.allocator);
        auto spawned = scene.SpawnAdded(archetype, &builder.set, &issues, added, nullptr, true);
        REQUIRE(spawned);
        const PrefabInstanceRecord* record = scene.prefabs->FindInstance(spawned.Value().instance);
        REQUIRE(record != nullptr);
        const uint32 base = builder.set.archetypeNodes + 1;
        const uint32 lostValue = static_cast<uint32>(ValueIndex(builder.set, lost, valuePath[0]));
        const PrefabOverrideEntryRef expected[] = {
            {Kind::Value, lostValue},         {Kind::Added, lost - base},
            {Kind::Added, deeper - base},     {Kind::Added, ghost - base},
            {Kind::Added, underGhost - base}, {Kind::Added, missing - base},
            {Kind::Added, stale - base}};
        CHECK(SameEntries(record->unapplied.View(), Span<const PrefabOverrideEntryRef>(expected)));
        CHECK(HasIssue(issues.View(), Code::PrefabOverrideOrphaned, Kind::Value, lostValue));
        CHECK(HasIssue(issues.View(), Code::PrefabOverrideNeedsReview, Kind::Added, stale - base));
        CHECK(HasIssue(issues.View(), Code::PrefabNodeNameConflict, Kind::Added,
                       declaredName - base));
        CHECK(!HoldsEntry(record->unapplied.View(), Kind::Added, declaredName - base));
        CHECK(!HoldsEntry(record->unapplied.View(), Kind::Removed, 0));
        // 노드를 만든 추가 항목의 Record 실패는 진단만 남고 표에 들지 않는다.
        CHECK(
            HasIssue(issues.View(), Code::PrefabOverrideTypeMismatch, Kind::Added, partial - base));
        CHECK(!HoldsEntry(record->unapplied.View(), Kind::Added, partial - base));
        REQUIRE(added.Size() > partial - base);
        CHECK(!added[partial - base].handle.IsNull());
    }
}

// 추가 노드 NodeGuid가 부모 경로의 (주소 표에 없는) 원형 노드 NodeGuid와 같으면 흡수 후보다
// (Docs/Design/Prefab 16.28.7절 — 주소 겹침 거부를 대신한다). 타입·Outer가 다르면 흡수하지 않고
// 고아(PrefabOverrideOrphaned)로 unapplied에 남긴다. spawn은 성공하고 추가 노드를 만들지 않는다.
TEST(PrefabOverride_AddedNodeGuidClashOrphaned) {
    OverrideScene scene(27);
    REQUIRE(scene.Ready());
    const ObjectHandle kept = scene.Author<SubobjectActor>();
    const ObjectHandle other = scene.Author<SubobjectActor>();
    const ObjectHandle roots[] = {kept, other};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    OverrideBuilder builder(scene.allocator);
    REQUIRE(builder.Address(scene.NodeOf(kept)));
    builder.set.archetypeNodes = 1;
    REQUIRE(builder.Add(PrefabAddedNodeKind::Object, 1,
                        GeneratedType<SubobjectLogicComponent>::Id(), scene.Intern("Extra"),
                        scene.NodeOf(other)) != 0);
    REQUIRE(ValidatePrefabOverrideSet(scene.allocator, builder.set, PrefabOverrideSource::Caller));
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto spawned = scene.Spawn(archetype, &builder.set, &issues, {}, nullptr, true);
    REQUIRE(spawned);
    CHECK(spawned.Value().actors.Size() == 2);
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabOverrideOrphaned,
                   PrefabOverrideEntryKind::Added, 0));
    CHECK(!HasIssue(issues.View(), AssetDiagnosticCode::PrefabAddedNodeAbsorbed,
                    PrefabOverrideEntryKind::Added, 0));
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(spawned.Value().instance);
    REQUIRE(record != nullptr);
    CHECK(HoldsEntry(record->unapplied.View(), PrefabOverrideEntryKind::Added, 0));
}

// 원형 루트를 모두 지워도 추가 루트가 있으면 된다(P4-D5 루트 규칙 — 추가 루트도 센다).
TEST(PrefabOverride_RemoveAllArchetypeRootsKeepsAddedRoot) {
    OverrideScene scene(20);
    REQUIRE(scene.Ready());
    const ObjectHandle only = scene.Author<SubobjectActor>();
    const ObjectHandle roots[] = {only};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    OverrideBuilder builder(scene.allocator);
    REQUIRE(builder.Begin(*archetype));
    REQUIRE(builder.set.removed.TryPushBack(builder.NumberOf(scene.NodeOf(only))));
    REQUIRE(builder.Add(PrefabAddedNodeKind::Object, 0, GeneratedType<SaveActor>::Id(), Name{},
                        AddedSaveNode) != 0);
    Array<PrefabOverrideIssue> issues(scene.allocator);
    Array<PrefabSpawnedNode> added(scene.allocator);
    auto spawned = scene.SpawnAdded(archetype, &builder.set, &issues, added);
    REQUIRE(spawned);
    CHECK(issues.IsEmpty());
    REQUIRE(spawned.Value().actors.Size() == 1);
    REQUIRE(added.Size() == 1);
    CHECK(spawned.Value().actors[0] == added[0].handle);
    CHECK(scene.target->GetEntityId(added[0].handle) ==
          DerivePrefabEntityId(spawned.Value().instanceGuid, AddedSaveNode));
    CHECK(scene.SpawnedCount() == 1);
    CHECK(scene.prefabs->LiveActors(OverrideAsset) == 1);
}

// 추가 노드의 Required(선언 subobject 포함)도 spawn hook을 거친다(13.6.3절): 비면 실패, 묶은 선언
// subobject에 값 항목으로 채우면 된다. 선언 subobject Record 버전이 다르면 소유째 검토다.
TEST(PrefabOverride_AddedNodeRequired) {
    OverrideScene scene(21);
    REQUIRE(scene.Ready());
    const ObjectHandle anchor = scene.Author<PrefabOverrideActor>();
    const ObjectHandle roots[] = {anchor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    const Guid needySubobject = SubobjectOf<NeedyActor>(GeneratedType<NeedyComponent>::Id());
    {
        OverrideBuilder builder(scene.allocator);
        REQUIRE(builder.Begin(*archetype));
        REQUIRE(builder.Add(PrefabAddedNodeKind::Object, 0, GeneratedType<NeedyActor>::Id(), Name{},
                            AddedActorNode) != 0);
        Array<PrefabSpawnedNode> added(scene.allocator);
        AssetDiagnostic failure;
        auto spawned = scene.SpawnAdded(archetype, &builder.set, nullptr, added, &failure);
        CHECK(!spawned && spawned.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.code == AssetDiagnosticCode::None);
        CHECK(added.IsEmpty());
        CHECK(scene.SpawnedCount() == 0);
    }

    // 선언 subobject 노드의 Record 버전이 다르면 소유 추가 Object째 검토로 만들지 않는다(Required
    // 위반 객체를 남기지 않는다 — spawn은 성공).
    {
        const ObjectHandle donorOwner = scene.Author<SaveActor>();
        auto donor = scene.source->AddComponent<NeedyComponent>(donorOwner);
        REQUIRE(donor);
        auto record = scene.Record(donor.Value(), NumberTable{});
        REQUIRE(record);
        OverrideBuilder builder(scene.allocator);
        REQUIRE(builder.Begin(*archetype));
        const uint32 actor = builder.Add(PrefabAddedNodeKind::Object, 0,
                                         GeneratedType<NeedyActor>::Id(), Name{}, AddedActorNode);
        const uint32 needy =
            builder.Add(PrefabAddedNodeKind::DeclaredSubobject, actor, Guid{}, Name{},
                        AddedLogicNode, needySubobject, record.Value().View(),
                        GeneratedType<NeedyComponent>::Schema().version + 1);
        REQUIRE(actor != 0 && needy != 0);
        Array<PrefabOverrideIssue> issues(scene.allocator);
        Array<PrefabSpawnedNode> added(scene.allocator);
        auto spawned = scene.SpawnAdded(archetype, &builder.set, &issues, added);
        REQUIRE(spawned);
        CHECK(spawned.Value().actors.Size() == 1);
        const uint32 first = builder.set.archetypeNodes + 1;
        CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview,
                       PrefabOverrideEntryKind::Added, actor - first));
        CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview,
                       PrefabOverrideEntryKind::Added, needy - first));
        CHECK(issues.Size() == 2);
        REQUIRE(added.Size() == 2);
        CHECK(added[0].handle.IsNull() && added[1].handle.IsNull());
    }

    OverrideBuilder builder(scene.allocator);
    REQUIRE(builder.Begin(*archetype));
    const uint32 actor = builder.Add(PrefabAddedNodeKind::Object, 0,
                                     GeneratedType<NeedyActor>::Id(), Name{}, AddedActorNode);
    const uint32 needy = builder.Add(PrefabAddedNodeKind::DeclaredSubobject, actor, Guid{}, Name{},
                                     AddedLogicNode, needySubobject);
    REQUIRE(actor != 0 && needy != 0);
    Array<uint8> reference(scene.allocator);
    REQUIRE(PutU32(reference, builder.NumberOf(scene.NodeOf(anchor))));
    const Guid neededPath[] = {FieldOf<NeedyComponent>("needed")};
    REQUIRE(builder.Value(needy, neededPath, U32Wire, reference.View()));
    REQUIRE(builder.Version(VersionOf<NeedyComponent>()));
    builder.Sort();
    Array<PrefabOverrideIssue> issues(scene.allocator);
    Array<PrefabSpawnedNode> added(scene.allocator);
    auto spawned = scene.SpawnAdded(archetype, &builder.set, &issues, added);
    REQUIRE(spawned);
    CHECK(issues.IsEmpty());
    REQUIRE(added.Size() == 2);
    auto needed = scene.target->With<NeedyComponent>(
        added[1].handle, [](NeedyComponent& value) noexcept { return value.needed.Handle(); });
    CHECK(needed && needed.Value() == spawned.Value().actors[0]);
}

// 추가 노드 Record와 참조(13.6.3절): Record 참조가 지운 원형 노드를 가리키면 null과 참조 진단(node
// = 참조를 담은 노드), 뒤 주소 추가 노드를 가리키면 풀린다(Record는 생성 뒤). 원형 Actor 아래
// Component가 아닌 Inner는 소유 목록에 붙지 않는다. Record 버전이 다른 노드는 만들지 않고
// 검토(자손은 부모 없음), 만들지 않은 노드를 겨눈 값 항목은 고아다.
TEST(PrefabOverride_AddedNodeRecordAndReferences) {
    OverrideScene scene(22);
    REQUIRE(scene.Ready());
    const ObjectHandle kept = scene.Author<SubobjectActor>();
    const ObjectHandle removed = scene.Author<SaveActor>();
    const ObjectHandle donorOwner = scene.Author<SubobjectActor>();
    auto donorA = scene.source->AddComponent<ReferenceProbeComponent>(donorOwner);
    auto donorB = scene.source->AddComponent<ReferenceProbeComponent>(donorOwner);
    auto logicDonor = scene.source->AddComponent<SubobjectLogicComponent>(donorOwner);
    REQUIRE(donorA);
    REQUIRE(donorB);
    REQUIRE(logicDonor);
    auto point = [&](ObjectHandle donor, ObjectHandle target) noexcept {
        return scene.source->With<ReferenceProbeComponent>(
            donor, [&](ReferenceProbeComponent& value) noexcept {
                return scene.source->Objects().SetReference(scene.source->Access(), donor,
                                                            value.strong, target);
            });
    };
    REQUIRE(point(donorA.Value(), removed));
    REQUIRE(point(donorB.Value(), donorOwner));
    const ObjectHandle roots[] = {kept, removed};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    OverrideBuilder builder(scene.allocator);
    REQUIRE(builder.Begin(*archetype));
    const uint32 keptAddress = builder.NumberOf(scene.NodeOf(kept));
    const uint32 removedAddress = builder.NumberOf(scene.NodeOf(removed));
    REQUIRE(builder.set.removed.TryPushBack(removedAddress));
    // 추가 노드 주소: probeA, probeB, note, stale, child 순.
    const uint32 first = builder.set.archetypeNodes + 1;
    const uint32 noteAddress = first + 2;
    NumberTable toRemoved;
    toRemoved.Add(removed, removedAddress);
    NumberTable toNote;
    toNote.Add(donorOwner, noteAddress);
    auto recordA = scene.Record(donorA.Value(), toRemoved);
    auto recordB = scene.Record(donorB.Value(), toNote);
    auto logicRecord = scene.Record(logicDonor.Value(), NumberTable{});
    REQUIRE(recordA);
    REQUIRE(recordB);
    REQUIRE(logicRecord);
    const Guid probeType = GeneratedType<ReferenceProbeComponent>::Id();
    const uint32 probeVersion = GeneratedType<ReferenceProbeComponent>::Schema().version;
    const uint32 logicVersion = GeneratedType<SubobjectLogicComponent>::Schema().version;
    using Kind = PrefabAddedNodeKind;
    const uint32 probeA =
        builder.Add(Kind::Object, keptAddress, probeType, scene.Intern("ProbeA"),
                    Guid{0x504f5641, 31}, Guid{}, recordA.Value().View(), probeVersion);
    const uint32 probeB =
        builder.Add(Kind::Object, keptAddress, probeType, scene.Intern("ProbeB"),
                    Guid{0x504f5641, 32}, Guid{}, recordB.Value().View(), probeVersion);
    const uint32 note =
        builder.Add(Kind::Object, keptAddress, GeneratedType<PrefabOverrideNote>::Id(),
                    scene.Intern("Note"), Guid{0x504f5641, 33});
    const uint32 stale =
        builder.Add(Kind::Object, keptAddress, GeneratedType<SubobjectLogicComponent>::Id(),
                    scene.Intern("Stale"), Guid{0x504f5641, 34}, Guid{}, logicRecord.Value().View(),
                    logicVersion + 1);
    const uint32 child =
        builder.Add(Kind::Object, stale, GeneratedType<SubobjectLogicComponent>::Id(),
                    scene.Intern("Child"), Guid{0x504f5641, 35});
    REQUIRE(probeA == first && probeB == first + 1 && note == noteAddress && stale != 0 &&
            child != 0);
    Array<uint8> value(scene.allocator);
    REQUIRE(PutI64(value, OverrideValue));
    const Guid notePath[] = {FieldOf<PrefabOverrideNote>("note")};
    const Guid levelPath[] = {FieldOf<SubobjectLogicComponent>("level")};
    REQUIRE(builder.Value(note, notePath, I64Wire, value.View()));
    REQUIRE(builder.Value(stale, levelPath, I64Wire, value.View()));
    REQUIRE(builder.Version(VersionOf<PrefabOverrideNote>()));
    REQUIRE(builder.Version(VersionOf<SubobjectLogicComponent>()));
    builder.Sort();
    Array<PrefabOverrideIssue> issues(scene.allocator);
    Array<PrefabSpawnedNode> added(scene.allocator);
    auto spawned = scene.SpawnAdded(archetype, &builder.set, &issues, added);
    REQUIRE(spawned);
    REQUIRE(added.Size() == 5);
    using Code = AssetDiagnosticCode;
    const auto has = [&](Code code, uint32 address) noexcept {
        return HasIssue(issues.View(), code, PrefabOverrideEntryKind::Added, address - first);
    };
    CHECK(has(Code::PrefabReferenceToRemovedNode, probeA));
    CHECK(has(Code::PrefabOverrideNeedsReview, stale));
    CHECK(has(Code::PrefabAddedNodeParentMissing, child));
    CHECK(HasIssue(issues.View(), Code::PrefabOverrideOrphaned, PrefabOverrideEntryKind::Value,
                   static_cast<uint32>(ValueIndex(builder.set, stale, levelPath[0]))));
    CHECK(issues.Size() == 4);
    for (const PrefabOverrideIssue& issue : issues) {
        if (issue.code == Code::PrefabReferenceToRemovedNode) {
            CHECK(issue.node == (Guid{0x504f5641, 31}));
        }
    }

    CHECK(added[stale - first].handle.IsNull());
    CHECK(added[child - first].handle.IsNull());
    const ObjectHandle noteHandle = added[note - first].handle;
    REQUIRE(!noteHandle.IsNull());
    auto strongOf = [&](uint32 address) noexcept {
        auto read = scene.target->With<ReferenceProbeComponent>(
            added[address - first].handle,
            [](ReferenceProbeComponent& probe) noexcept { return probe.strong.Handle(); });
        CHECK(read);
        return read ? read.Value() : ObjectHandle{};
    };
    CHECK(strongOf(probeA).IsNull());
    CHECK(strongOf(probeB) == noteHandle);
    // Component가 아닌 Inner: Outer는 원형 Actor, 소유 목록에는 없다, 값 항목은 쓰였다.
    const ObjectHandle keptActor = spawned.Value().actors[0];
    auto outer = scene.target->Objects().GetOuter(scene.target->Access(), noteHandle);
    REQUIRE(outer);
    CHECK(outer.Value() == keptActor);
    auto listed = scene.target->With<Actor>(keptActor, [&](Actor& actor) noexcept {
        usize found = 0;
        for (const ObjectHandle item : actor.Components()) {
            found += item == noteHandle ? 1 : 0;
        }

        return found;
    });
    CHECK(listed && listed.Value() == 0);
    auto noted = scene.target->With<PrefabOverrideNote>(
        noteHandle, [](PrefabOverrideNote& object) noexcept { return object.note; });
    CHECK(noted && noted.Value() == OverrideValue);
}

// 추가 루트 부착은 spawn이 정한다(P4-D10): 추가 루트 Actor root component의 Record에 부착 부모가
// 있으면(전부 저장 Record라 늘 있다) InvalidArgument·PrefabOverridePathInvalid다.
// relativeTransform은 PF5d3부터 받는다(Docs/Design/Prefab 14.6절 — PrefabAnchorOverrideTests).
TEST(PrefabOverride_AddedRootPlacementInRecordRejected) {
    OverrideScene scene(23);
    REQUIRE(scene.Ready());
    const ObjectHandle anchor = scene.Author<SaveActor>();
    const ObjectHandle donorActor = scene.Author<PrefabOverrideActor>();
    auto donor = scene.source->AddComponent<world_fixture::SubobjectSceneComponent>(donorActor);
    REQUIRE(donor);
    REQUIRE(scene.source->With<SceneComponent>(donor.Value(), [](SceneComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(0.0, 0.0, OverrideHeight));
    }));
    auto record = scene.Record(donor.Value(), NumberTable{});
    REQUIRE(record);
    const ObjectHandle roots[] = {anchor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    OverrideBuilder builder(scene.allocator);
    REQUIRE(builder.Begin(*archetype));
    const uint32 actor = builder.Add(PrefabAddedNodeKind::Object, 0,
                                     GeneratedType<SubobjectActor>::Id(), Name{}, AddedActorNode);
    const Guid sceneType = GeneratedType<world_fixture::SubobjectSceneComponent>::Id();
    const uint32 root =
        builder.Add(PrefabAddedNodeKind::DeclaredSubobject, actor, Guid{}, Name{}, AddedLogicNode,
                    SubobjectOf<SubobjectActor>(sceneType), record.Value().View(),
                    GeneratedType<world_fixture::SubobjectSceneComponent>::Schema().version);
    REQUIRE(actor != 0 && root != 0);
    Array<PrefabSpawnedNode> added(scene.allocator);
    AssetDiagnostic failure;
    auto spawned = scene.SpawnAdded(archetype, &builder.set, nullptr, added, &failure);
    CHECK(!spawned && spawned.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::PrefabOverridePathInvalid);
    CHECK(added.IsEmpty());
    CHECK(scene.SpawnedCount() == 0);
}

#if ROCKS_WITH_EDITOR_DATA
// Cooked 규칙(P4-D12·13.6.4절): EditorOnly 경로 값·key 항목과 EditorOnly 타입 추가 노드(자손·추가
// 루트 포함, 그 노드를 겨눈 항목)는 진단 없이 걷어 내고, 추가 노드 Record와 Atomic struct payload
// 안 EditorOnly 멤버는 건너뛴다(편집기 구성은 쓴다). 고아·검토 항목은 Cooked에서 InvalidArgument다.
// Cooked 시험의 참조 담는 추가 노드다.
constexpr Guid CookedProbeNode{0x504f5641, 45};

TEST(PrefabOverride_CookedRulesAndEditorOnly) {
    using Config = ClassDefaultsConfiguration;
    constexpr int32 AtomA = 3;
    constexpr int32 AtomNote = 9;
    constexpr int32 EditorValue = 5;
    constexpr uint32 RecordMarker = 1;
    constexpr uint32 KeyMarker = 2;
    // 읽은 결과다.
    struct Seen {
        int32 value = 0;
        int32 a = 0;
        int32 note = 0;
        int32 editorValue = 0;
        usize markers = 0;
    };
    // configuration 구성으로 같은 집합을 spawn한다(editorTypes면 EditorOnly 타입 추가 노드도
    // 넣는다).
    auto run = [&](uint64 context, Config configuration, bool editorTypes, Seen& seen,
                   Array<PrefabOverrideIssue>& issues, Array<PrefabSpawnedNode>& added,
                   usize& actors) noexcept {
        OverrideScene scene(context);
        REQUIRE(scene.Ready(configuration));
        const ObjectHandle anchor = scene.Author<SaveActor>();
        const ObjectHandle donorActor = scene.Author<SaveActor>();
        auto donor = scene.source->AddComponent<PrefabOverrideEditorComponent>(donorActor);
        REQUIRE(donor);
        REQUIRE(scene.source->With<PrefabOverrideEditorComponent>(
            donor.Value(), [&](PrefabOverrideEditorComponent& value) noexcept {
                value.value = OverrideValue;
                value.atom.a = AtomA;
                value.atom.note = AtomNote;
                value.editorValue = EditorValue;
                return value.editorMarkers.Add(RecordMarker).IsOk();
            }));
        auto record = scene.Record(donor.Value(), NumberTable{});
        REQUIRE(record);
        const ObjectHandle roots[] = {anchor};
        auto archetype = scene.Make(roots);
        REQUIRE(archetype);
        OverrideBuilder builder(scene.allocator);
        REQUIRE(builder.Begin(*archetype));
        const uint32 anchorAddress = builder.NumberOf(scene.NodeOf(anchor));
        using Kind = PrefabAddedNodeKind;
        const uint32 component = builder.Add(
            Kind::Object, anchorAddress, GeneratedType<PrefabOverrideEditorComponent>::Id(),
            scene.Intern("Editable"), Guid{0x504f5641, 41}, Guid{}, record.Value().View(),
            GeneratedType<PrefabOverrideEditorComponent>::Schema().version);
        REQUIRE(component != 0);
        uint32 marker = 0;
        if (editorTypes) {
            marker = builder.Add(Kind::Object, anchorAddress,
                                 GeneratedType<world_fixture::EditorMarkerComponent>::Id(),
                                 scene.Intern("Marker"), Guid{0x504f5641, 42});
            const uint32 below =
                builder.Add(Kind::Object, marker, GeneratedType<SubobjectLogicComponent>::Id(),
                            scene.Intern("Below"), Guid{0x504f5641, 43});
            const uint32 editorActor =
                builder.Add(Kind::Object, 0, GeneratedType<world_fixture::EditorMarkerActor>::Id(),
                            Name{}, Guid{0x504f5641, 44});
            REQUIRE(marker != 0 && below != 0 && editorActor != 0);
            // 걷어 낸 노드를 가리키는 참조는 삭제와 같다(null + 경고 — 실패 아님).
            auto probeDonor = scene.source->AddComponent<ReferenceProbeComponent>(donorActor);
            REQUIRE(probeDonor);
            REQUIRE(scene.source->With<ReferenceProbeComponent>(
                probeDonor.Value(), [&](ReferenceProbeComponent& probe) noexcept {
                    return scene.source->Objects().SetReference(
                        scene.source->Access(), probeDonor.Value(), probe.strong, donorActor);
                }));
            NumberTable toMarker;
            toMarker.Add(donorActor, marker);
            auto probeRecord = scene.Record(probeDonor.Value(), toMarker);
            REQUIRE(probeRecord);
            REQUIRE(builder.Add(Kind::Object, anchorAddress,
                                GeneratedType<ReferenceProbeComponent>::Id(), scene.Intern("Probe"),
                                CookedProbeNode, Guid{}, probeRecord.Value().View(),
                                GeneratedType<ReferenceProbeComponent>::Schema().version) != 0);
            // 걷어 낸 노드를 겨눈 항목은 경로를 보지 않고 넘긴다.
            Array<uint8> value(scene.allocator);
            REQUIRE(PutI64(value, OverrideValue));
            const Guid vanished[] = {VanishedField};
            REQUIRE(builder.Value(marker, vanished, I64Wire, value.View()));
        }

        const Guid atomPath[] = {FieldOf<PrefabOverrideEditorComponent>("atom")};
        const Guid editorPath[] = {FieldOf<PrefabOverrideEditorComponent>("editorValue")};
        const Guid markersPath[] = {FieldOf<PrefabOverrideEditorComponent>("editorMarkers")};
        REQUIRE(builder.ValueFrom(record.Value().View(), component, atomPath));
        REQUIRE(builder.ValueFrom(record.Value().View(), component, editorPath));
        REQUIRE(builder.Key(component, markersPath, KeyMarker, false));
        REQUIRE(builder.Version(VersionOf<PrefabOverrideEditorComponent>()));
        builder.Sort();
        auto spawned = scene.SpawnAdded(archetype, &builder.set, &issues, added);
        REQUIRE(spawned);
        actors = spawned.Value().actors.Size();
        REQUIRE(added.Size() > 0);
        auto read = scene.target->With<PrefabOverrideEditorComponent>(
            added[0].handle, [&](PrefabOverrideEditorComponent& value) noexcept {
                seen.value = value.value;
                seen.a = value.atom.a;
                seen.note = value.atom.note;
                seen.editorValue = value.editorValue;
                seen.markers = value.editorMarkers.Count();
            });
        CHECK(read);
    };

    {
        Seen seen;
        SystemAllocator local;
        Array<PrefabOverrideIssue> issues(local);
        Array<PrefabSpawnedNode> added(local);
        usize actors = 0;
        run(24, Config::Cooked, true, seen, issues, added, actors);
        REQUIRE(issues.Size() == 1);
        CHECK(issues[0].code == AssetDiagnosticCode::PrefabReferenceToRemovedNode);
        CHECK(issues[0].node == CookedProbeNode);
        CHECK(actors == 1);
        REQUIRE(added.Size() == 5);
        for (usize index = 1; index < 4; ++index) {
            CHECK(added[index].handle.IsNull());
        }

        CHECK(!added[4].handle.IsNull());

        CHECK(seen.value == OverrideValue);
        CHECK(seen.a == AtomA);
        CHECK(seen.note == 0);
        CHECK(seen.editorValue == 0);
        CHECK(seen.markers == 0);
    }

    {
        Seen seen;
        SystemAllocator local;
        Array<PrefabOverrideIssue> issues(local);
        Array<PrefabSpawnedNode> added(local);
        usize actors = 0;
        run(25, Config::Editor, false, seen, issues, added, actors);
        CHECK(issues.IsEmpty());
        CHECK(seen.value == OverrideValue);
        CHECK(seen.a == AtomA);
        CHECK(seen.note == AtomNote);
        CHECK(seen.editorValue == EditorValue);
        CHECK(seen.markers == 2);
    }

    // 고아(없는 필드)·형식 불일치(wire 다름)·검토(타입 버전 다름)·부모 없음(지운 원형 노드 아래
    // 추가)은 Cooked에서 spawn 실패다(진단은 남는다). 추가 루트를 다 걷어 내고 원형 루트도 다
    // 지우면 실효 루트 0개다.
    OverrideScene scene(26);
    REQUIRE(scene.Ready(Config::Cooked));
    const ObjectHandle anchor = scene.Author<SaveActor>();
    const ObjectHandle other = scene.Author<SaveActor>();
    const ObjectHandle roots[] = {anchor, other};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    using Code = AssetDiagnosticCode;
    const Code expected[] = {Code::PrefabOverrideOrphaned, Code::PrefabOverrideTypeMismatch,
                             Code::PrefabOverrideNeedsReview, Code::PrefabAddedNodeParentMissing};
    for (usize index = 0; index < 4; ++index) {
        OverrideBuilder builder(scene.allocator);
        REQUIRE(builder.Begin(*archetype));
        const uint32 anchorAddress = builder.NumberOf(scene.NodeOf(anchor));
        const uint32 otherAddress = builder.NumberOf(scene.NodeOf(other));
        Array<uint8> value(scene.allocator);
        REQUIRE(PutI64(value, OverrideValue));
        const Guid path[] = {index == 0 ? VanishedField : FieldOf<SaveActor>("score")};
        if (index == 3) {
            REQUIRE(builder.set.removed.TryPushBack(otherAddress));
            REQUIRE(builder.Add(PrefabAddedNodeKind::Object, otherAddress,
                                GeneratedType<SubobjectLogicComponent>::Id(), scene.Intern("Lost"),
                                Guid{0x504f5641, 51}) != 0);
        } else {
            REQUIRE(
                builder.Value(anchorAddress, path, index == 1 ? GuidWire : I64Wire, value.View()));
            REQUIRE(builder.Version(VersionOf<SaveActor>(index == 2 ? 1 : 0)));
        }

        builder.Sort();
        Array<PrefabOverrideIssue> issues(scene.allocator);
        AssetDiagnostic failure;
        auto spawned = scene.Spawn(archetype, &builder.set, &issues, {}, &failure);
        CHECK(!spawned && spawned.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.code == expected[index]);
        CHECK(issues.Size() == 1 && issues[0].code == expected[index]);
    }

    {
        OverrideBuilder builder(scene.allocator);
        REQUIRE(builder.Begin(*archetype));
        // removed는 주소 오름차순이다(원형 노드 순서는 NodeGuid를 따라 바뀐다).
        const uint32 first = builder.NumberOf(scene.NodeOf(anchor));
        const uint32 second = builder.NumberOf(scene.NodeOf(other));
        REQUIRE(builder.set.removed.TryPushBack(first < second ? first : second));
        REQUIRE(builder.set.removed.TryPushBack(first < second ? second : first));
        REQUIRE(builder.Add(PrefabAddedNodeKind::Object, 0,
                            GeneratedType<world_fixture::EditorMarkerActor>::Id(), Name{},
                            Guid{0x504f5641, 52}) != 0);
        AssetDiagnostic failure;
        auto spawned = scene.Spawn(archetype, &builder.set, nullptr, {}, &failure);
        CHECK(!spawned && spawned.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.code == Code::PrefabRemoveNotAllowed);
    }

    CHECK(scene.SpawnedCount() == 0);
}
#endif

} // namespace prefab_override_spawn_tests_file
