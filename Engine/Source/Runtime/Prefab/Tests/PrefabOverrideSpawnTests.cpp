#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/PathKey.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabSpawn.h>
#include <Serialization/Record.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/PrefabOverrideFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// override를 담은 spawn 시험이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.6.1절 PF4d1 — 원형
// 노드의 값·key 항목): 부분 Record 적용(멤버·Atomic struct·배열·Optional·InstancedStruct·참조·
// Registry Map 통째·최상위 아닌 component Transform), Set·단일 값 Map key 항목(값 종류마다), 고아·
// 검토·형식 불일치 진단, 규칙 위반 거부, 실패 원자성. 일괄 spawn의 인스턴스별 집합은 PrefabEditor
// PrefabSpawnLeaseTests다. 값은 원본 World의 기증 Actor를 EncodeObjectRecord로 써서 단위를
// 뽑는다(수집과 같은 byte).
using namespace rocks;
using world_fixture::PrefabCacheActor;
using world_fixture::PrefabEventComponent;
using world_fixture::PrefabOverrideActor;
using world_fixture::PrefabOverrideAtom;
using world_fixture::PrefabOverridePoint;
using world_fixture::PrefabOverrideTag;
using world_fixture::SubobjectActor;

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
        : types(allocator), modules(types, allocator), cache(allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && RegisterPrefabTypes(modules).IsOk() &&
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
    }

    UniquePtr<World> MakeWorld(const char* name, uint64 context) noexcept {
        WorldDesc desc;
        desc.name = name;
        desc.context = {OverrideContextKind, context};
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

        PrefabArchetypeInput input(allocator);
        input.asset = OverrideAsset;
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

    // donor의 Record다(참조는 numbers 표로).
    Result<Array<uint8>> Record(ObjectHandle donor, const NumberTable& numbers) noexcept {
        ObjectRecordReferences references;
        references.number = &NumberTable::Number;
        references.user = const_cast<NumberTable*>(&numbers);
        return EncodeObjectRecord(allocator, source->Objects(), source->Access(), donor,
                                  references);
    }

    // set으로 spawn한다(nodes는 원형 노드 수 — 비면 받지 않는다).
    Result<PrefabSpawnResult> Spawn(const SharedPtr<const PrefabArchetype>& archetype,
                                    const PrefabOverrideSet* set,
                                    Array<PrefabOverrideIssue>* issues,
                                    Span<ObjectHandle> nodes = {},
                                    AssetDiagnostic* failure = nullptr) noexcept {
        SpawnPrefabParams params;
        params.level = target->PersistentLevel();
        params.overrides = set;
        params.issues = issues;
        return SpawnPrefabArchetype(*prefabs, archetype, params, nodes, failure);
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
    single("TopRootTransform", rootIndex + 1, FieldOf<SceneComponent>("relativeTransform"),
           RecordWire);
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

// 집합 검증 실패는 Stage 전 그 진단이고, added·removed 항목은 d1에서 Unsupported다.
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

    {
        OverrideBuilder builder(scene.allocator);
        REQUIRE(builder.Begin(*archetype));
        REQUIRE(builder.set.removed.TryPushBack(1u));
        auto spawned = scene.Spawn(archetype, &builder.set, nullptr);
        CHECK(!spawned && spawned.Error() == ErrorCode::Unsupported);
    }

    CHECK(scene.SpawnedCount() == 0);
}

} // namespace prefab_override_spawn_tests_file
