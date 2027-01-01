#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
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
#include <World/World.h>
#include <WorldTestFixtures/PrefabMigrateFixture.generated.h>
#include <WorldTestFixtures/PrefabOverrideFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// override 마이그레이션 시험이다(Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md 16.36.4절
// PF7g1): 옛 스키마 버전 값·key 항목과 추가 노드 Record를 spawn이 계획 앞에서 타입 migrate로
// 올린다. 타입 단위 전부 아니면 무, 노드 없는 주소의 후보 규칙, key probe, 추적 기록·출력, Cooked
// EditorOnly 경로, 결정성을 본다.
using namespace rocks;
using world_fixture::PrefabMigrateActor;
using world_fixture::PrefabMigrateStaleActor;
using world_fixture::PrefabOverridePoint;

namespace prefab_override_migrate_tests_file {

namespace {

constexpr uint64 MigrateContextKind = 0x504d4743ull;
constexpr AssetId MigrateAsset{Guid{0x504d4741, 1}};
// 원형에 없는 NodeGuid다(사라진 노드).
constexpr Guid VanishedNode{0x504d4744, 1};
// 어느 스키마에도 없는 필드 ID다(이미 고아인 항목).
constexpr Guid VanishedField{0x504d4746, 1};
// 추가 Actor 노드의 NodeGuid다.
constexpr Guid AddedActorNode{0x504d4741, 2};
constexpr uint32 U32Wire = static_cast<uint32>(WireType::U32);
constexpr uint32 I64Wire = static_cast<uint32>(WireType::I64);
// 시험 값이다.
constexpr uint32 ArchetypeCount = 1;
constexpr uint32 OverrideCount = 9;
constexpr uint32 AddedCount = 7;
constexpr int32 ArchetypeX = 3;
constexpr int32 OverrideX = 30;
constexpr int32 StaleValue = 5;
constexpr uint32 MarkerKey = 4;
// 옛 저장 버전이다.
constexpr uint32 OldVersion = 1;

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

Array<uint8> U32Bytes(Allocator& allocator, uint32 value) noexcept {
    Array<uint8> out(allocator);
    for (uint32 shift = 0; shift < 32; shift += 8) {
        CHECK(out.TryPushBack(static_cast<uint8>(value >> shift)));
    }

    return out;
}

Array<uint8> I64Bytes(Allocator& allocator, int64 value) noexcept {
    Array<uint8> out(allocator);
    const uint64 bits = static_cast<uint64>(value);
    for (uint32 shift = 0; shift < 64; shift += 8) {
        CHECK(out.TryPushBack(static_cast<uint8>(bits >> shift)));
    }

    return out;
}

bool MigratePathLess(const Array<Guid>& left, const Array<Guid>& right) noexcept {
    const usize count = left.Size() < right.Size() ? left.Size() : right.Size();
    for (usize index = 0; index < count; ++index) {
        if (!(left[index] == right[index])) {
            return GuidLess(left[index], right[index]);
        }
    }

    return left.Size() < right.Size();
}

// 시험 집합을 만든다(항목을 아무 순서로 넣고 Sort가 정렬한다).
struct MigrateBuilder {
    explicit MigrateBuilder(Allocator& allocator) noexcept : allocator(allocator), set(allocator) {
    }

    // 원형 노드 주소(원형 순서)와 원형에 없는 노드 extra를 둔다.
    void Begin(const PrefabArchetype& archetype, Span<const Guid> extra = {}) noexcept {
        for (const PrefabNodeInfo& info : archetype.NodeInfo()) {
            Address(info.node);
        }

        for (const Guid& node : extra) {
            Address(node);
        }

        set.archetypeNodes = static_cast<uint32>(set.addresses.Size());
    }

    void Address(Guid node) noexcept {
        PrefabNodeAddress address(allocator);
        address.node = node;
        CHECK(set.addresses.TryPushBack(Move(address)));
    }

    uint32 NumberOf(Guid node) const noexcept {
        for (usize index = 0; index < set.addresses.Size(); ++index) {
            if (set.addresses[index].node == node) {
                return static_cast<uint32>(index + 1);
            }
        }

        return 0;
    }

    void Value(uint32 address, Span<const Guid> path, uint32 wire,
               Span<const uint8> payload) noexcept {
        PrefabValueOverride value(allocator);
        value.address = address;
        value.wireType = wire;
        CHECK(value.path.TryAppend(path));
        CHECK(value.payload.TryAppend(payload));
        CHECK(set.values.TryPushBack(Move(value)));
    }

    // UInt32 Set 원소 key 항목이다.
    void Key(uint32 address, Span<const Guid> path, uint32 key) noexcept {
        PrefabKeyOverride entry(allocator);
        entry.address = address;
        entry.keyKind = static_cast<uint32>(ValueKind::UInt32);
        CHECK(entry.path.TryAppend(path));
        CHECK(entry.key.TryAppend(U32Bytes(allocator, key).View()));
        CHECK(set.keys.TryPushBack(Move(entry)));
    }

    // 최상위 추가 Actor 하나를 둔다(주소 번호를 돌려준다).
    uint32 AddActor(Guid type, Guid node, Span<const uint8> record, uint32 version) noexcept {
        PrefabAddedNode added(allocator);
        added.kind = PrefabAddedNodeKind::Object;
        added.type = type;
        added.schemaVersion = version;
        CHECK(added.record.TryAppend(record));
        Address(node);
        CHECK(set.added.TryPushBack(Move(added)));
        return static_cast<uint32>(set.addresses.Size());
    }

    void Version(Guid type, uint32 version) noexcept {
        CHECK(set.typeVersions.TryPushBack(PrefabTypeVersion{type, version}));
    }

    void Sort() noexcept {
        set.values.Sort(
            [](const PrefabValueOverride& left, const PrefabValueOverride& right) noexcept {
                return left.address != right.address ? left.address < right.address
                                                     : MigratePathLess(left.path, right.path);
            });
        set.typeVersions.Sort(
            [](const PrefabTypeVersion& left, const PrefabTypeVersion& right) noexcept {
                return GuidLess(left.type, right.type);
            });
    }

    Allocator& allocator;
    PrefabOverrideSet set;
};

// 원형을 만드는 World(source)와 spawn 대상 World(target)다.
struct MigrateScene {
    explicit MigrateScene(uint64 context) noexcept
        : types(allocator), modules(types, allocator), names(allocator), cache(allocator) {
        registered = names.Initialize().IsOk() && RegisterWorldTypes(modules).IsOk() &&
                     RegisterPrefabTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        source = MakeWorld("MigrateSource", context * 2);
        target = MakeWorld("MigrateTarget", context * 2 + 1);
    }

    ~MigrateScene() {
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
        desc.context = {MigrateContextKind, context};
        desc.objects.names = &names;
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        return made ? Move(made.Value()) : UniquePtr<World>();
    }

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

    SharedPtr<const PrefabArchetype> Make(Span<const ObjectHandle> roots) noexcept {
        PrefabBodyEncodeResult encoded(allocator);
        if (!EncodePrefabBody(allocator, source->Objects(), types, source->Access(), roots, {},
                              encoded)) {
            return {};
        }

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
        input.asset = MigrateAsset;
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

    // set으로 추적 spawn한다(migrated가 있으면 올린 집합 출력을 받는다).
    Result<PrefabSpawnResult> Spawn(const SharedPtr<const PrefabArchetype>& archetype,
                                    const PrefabOverrideSet* set,
                                    Array<PrefabOverrideIssue>* issues,
                                    PrefabOverrideSet* migrated = nullptr) noexcept {
        SpawnPrefabParams params;
        params.level = target->PersistentLevel();
        params.overrides = set;
        params.issues = issues;
        params.tracked = true;
        params.migratedOverrides = migrated;
        return SpawnPrefabArchetype(*prefabs, archetype, params, {}, nullptr, nullptr);
    }

    // 실효 루트 k의 count다.
    uint32 CountOf(ObjectHandle actor) noexcept {
        auto count = target->With<PrefabMigrateActor>(
            actor, [](PrefabMigrateActor& value) noexcept { return value.count; });
        CHECK(count);
        return count ? count.Value() : 0;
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

// (code, kind)인 진단 수다.
usize CountIssues(Span<const PrefabOverrideIssue> issues, AssetDiagnosticCode code,
                  PrefabOverrideEntryKind kind) noexcept {
    usize count = 0;
    for (const PrefabOverrideIssue& issue : issues) {
        count += issue.code == code && issue.kind == kind ? 1 : 0;
    }

    return count;
}

// set의 type 행 버전이다(없으면 0).
uint32 RowOf(const PrefabOverrideSet& set, Guid type) noexcept {
    for (const PrefabTypeVersion& row : set.typeVersions) {
        if (row.type == type) {
            return row.version;
        }
    }

    return 0;
}

// set에 (address, path[0] = field) 값 항목이 있는지다.
bool HasValue(const PrefabOverrideSet& set, uint32 address, Guid field) noexcept {
    for (const PrefabValueOverride& value : set.values) {
        if (value.address == address && value.path[0] == field) {
            return true;
        }
    }

    return false;
}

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

// 두 집합의 값·key·추가·행이 byte까지 같은지다.
bool SameSet(const PrefabOverrideSet& left, const PrefabOverrideSet& right) noexcept {
    if (left.values.Size() != right.values.Size() || left.keys.Size() != right.keys.Size() ||
        left.added.Size() != right.added.Size() ||
        left.typeVersions.Size() != right.typeVersions.Size()) {
        return false;
    }

    for (usize index = 0; index < left.values.Size(); ++index) {
        const PrefabValueOverride& a = left.values[index];
        const PrefabValueOverride& b = right.values[index];
        if (a.address != b.address || a.wireType != b.wireType || MigratePathLess(a.path, b.path) ||
            MigratePathLess(b.path, a.path) || !SameBytes(a.payload, b.payload)) {
            return false;
        }
    }

    for (usize index = 0; index < left.added.Size(); ++index) {
        if (left.added[index].schemaVersion != right.added[index].schemaVersion ||
            !SameBytes(left.added[index].record, right.added[index].record)) {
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

// PrefabMigrateActor v1 Record(옛 count 필드 하나)다.
Array<uint8> LegacyActorRecord(Allocator& allocator, Span<const uint8> count) noexcept {
    RecordBuilder builder(allocator, GeneratedType<PrefabMigrateActor>::Id(), OldVersion);
    CHECK(builder.AddField(PrefabMigrateActor::LegacyCountFieldId, U32Wire, count));
    auto built = builder.Build();
    CHECK(built);
    return built ? Move(built.Value()) : Array<uint8>(allocator);
}

} // namespace

// 옛 버전(r = 1) 값 항목이 migrate로 올라 적용된다: 옛 필드 ID 항목이 새 필드에 쓰이고 struct 멤버
// 경로는 그대로 간다. 출력·추적 기록이 올린 집합이고 행은 2다.
TEST(PrefabMigrate_OldEntriesMigratedAndApplied) {
    MigrateScene scene(1);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<PrefabMigrateActor>();
    REQUIRE(scene.source->With<PrefabMigrateActor>(actor, [](PrefabMigrateActor& value) noexcept {
        value.count = ArchetypeCount;
        value.point = PrefabOverridePoint{ArchetypeX, 0};
    }));
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    MigrateBuilder builder(scene.allocator);
    builder.Begin(*archetype);
    const uint32 address = builder.NumberOf(scene.NodeOf(actor));
    REQUIRE(address != 0);
    const Guid legacy[] = {PrefabMigrateActor::LegacyCountFieldId};
    const Guid pointX[] = {FieldOf<PrefabMigrateActor>("point"), FieldOf<PrefabOverridePoint>("x")};
    builder.Value(address, legacy, U32Wire, U32Bytes(scene.allocator, OverrideCount).View());
    builder.Value(address, pointX, I64Wire, I64Bytes(scene.allocator, OverrideX).View());
    builder.Version(GeneratedType<PrefabMigrateActor>::Id(), OldVersion);
    builder.Sort();
    REQUIRE(ValidatePrefabOverrideSet(scene.allocator, builder.set, PrefabOverrideSource::Caller));

    PrefabMigrateActor::migrations = 0;
    PrefabOverrideSet migrated(scene.allocator);
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto spawned = scene.Spawn(archetype, &builder.set, &issues, &migrated);
    REQUIRE(spawned);
    CHECK(issues.IsEmpty());
    CHECK(PrefabMigrateActor::migrations == 1);
    CHECK(spawned.Value().overridesMigrated);
    REQUIRE(spawned.Value().actors.Size() == 1);
    const ObjectHandle made = spawned.Value().actors[0];
    CHECK(scene.CountOf(made) == OverrideCount);
    auto x = scene.target->With<PrefabMigrateActor>(
        made, [](PrefabMigrateActor& value) noexcept { return value.point.x; });
    REQUIRE(x);
    CHECK(x.Value() == OverrideX);

    const Guid type = GeneratedType<PrefabMigrateActor>::Id();
    CHECK(RowOf(migrated, type) == GeneratedType<PrefabMigrateActor>::Schema().version);
    CHECK(HasValue(migrated, address, FieldOf<PrefabMigrateActor>("count")));
    CHECK(!HasValue(migrated, address, PrefabMigrateActor::LegacyCountFieldId));
    CHECK(HasValue(migrated, address, FieldOf<PrefabMigrateActor>("point")));
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(spawned.Value().instance);
    REQUIRE(record != nullptr);
    CHECK(SameSet(record->overrides, migrated));
    CHECK(RowOf(builder.set, type) == OldVersion);
}

// 현재 버전 집합은 migrate를 부르지 않고 출력도 건드리지 않는다.
TEST(PrefabMigrate_CurrentVersionLeavesOutputUntouched) {
    MigrateScene scene(2);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<PrefabMigrateActor>();
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    MigrateBuilder builder(scene.allocator);
    builder.Begin(*archetype);
    const uint32 address = builder.NumberOf(scene.NodeOf(actor));
    const Guid count[] = {FieldOf<PrefabMigrateActor>("count")};
    builder.Value(address, count, U32Wire, U32Bytes(scene.allocator, OverrideCount).View());
    builder.Version(GeneratedType<PrefabMigrateActor>::Id(),
                    GeneratedType<PrefabMigrateActor>::Schema().version);
    builder.Sort();

    PrefabMigrateActor::migrations = 0;
    PrefabOverrideSet migrated(scene.allocator);
    migrated.archetypeNodes = 77;
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto spawned = scene.Spawn(archetype, &builder.set, &issues, &migrated);
    REQUIRE(spawned);
    CHECK(issues.IsEmpty());
    CHECK(PrefabMigrateActor::migrations == 0);
    CHECK(!spawned.Value().overridesMigrated);
    CHECK(migrated.archetypeNodes == 77);
    CHECK(migrated.values.IsEmpty());
    REQUIRE(spawned.Value().actors.Size() == 1);
    CHECK(scene.CountOf(spawned.Value().actors[0]) == OverrideCount);
}

// migrate 없는 타입(행 r < c)은 검토 진단이고 값은 원형 그대로다.
TEST(PrefabMigrate_TypeWithoutMigrateNeedsReview) {
    MigrateScene scene(3);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<PrefabMigrateStaleActor>();
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    MigrateBuilder builder(scene.allocator);
    builder.Begin(*archetype);
    const uint32 address = builder.NumberOf(scene.NodeOf(actor));
    const Guid value[] = {FieldOf<PrefabMigrateStaleActor>("value")};
    builder.Value(address, value, I64Wire, I64Bytes(scene.allocator, StaleValue).View());
    builder.Version(GeneratedType<PrefabMigrateStaleActor>::Id(), OldVersion);
    builder.Sort();

    PrefabOverrideSet migrated(scene.allocator);
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto spawned = scene.Spawn(archetype, &builder.set, &issues, &migrated);
    REQUIRE(spawned);
    CHECK(!spawned.Value().overridesMigrated);
    CHECK(CountIssues(issues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview,
                      PrefabOverrideEntryKind::Value) == 1);
    REQUIRE(spawned.Value().actors.Size() == 1);
    auto read = scene.target->With<PrefabMigrateStaleActor>(
        spawned.Value().actors[0],
        [](PrefabMigrateStaleActor& actorValue) noexcept { return actorValue.value; });
    REQUIRE(read);
    CHECK(read.Value() == 0);
    CHECK(migrated.values.IsEmpty());
}

// 같은 타입 두 주소 중 하나의 payload가 손상되면(migrate가 CorruptData) 그 타입 전부 검토다.
TEST(PrefabMigrate_CorruptAddressKeepsWholeType) {
    MigrateScene scene(4);
    REQUIRE(scene.Ready());
    const ObjectHandle first = scene.Author<PrefabMigrateActor>();
    const ObjectHandle second = scene.Author<PrefabMigrateActor>();
    REQUIRE(scene.source->With<PrefabMigrateActor>(
        first, [](PrefabMigrateActor& value) noexcept { value.count = ArchetypeCount; }));
    const ObjectHandle roots[] = {first, second};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    MigrateBuilder builder(scene.allocator);
    builder.Begin(*archetype);
    const Guid legacy[] = {PrefabMigrateActor::LegacyCountFieldId};
    const uint8 broken[] = {1, 2};
    builder.Value(builder.NumberOf(scene.NodeOf(first)), legacy, U32Wire,
                  U32Bytes(scene.allocator, OverrideCount).View());
    builder.Value(builder.NumberOf(scene.NodeOf(second)), legacy, U32Wire, broken);
    builder.Version(GeneratedType<PrefabMigrateActor>::Id(), OldVersion);
    builder.Sort();

    PrefabOverrideSet migrated(scene.allocator);
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto spawned = scene.Spawn(archetype, &builder.set, &issues, &migrated);
    REQUIRE(spawned);
    CHECK(!spawned.Value().overridesMigrated);
    CHECK(migrated.values.IsEmpty());
    CHECK(CountIssues(issues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview,
                      PrefabOverrideEntryKind::Value) == 2);
    REQUIRE(spawned.Value().actors.Size() == 2);
    for (const ObjectHandle made : spawned.Value().actors) {
        CHECK(scene.CountOf(made) != OverrideCount);
    }
}

// 사라진 노드 주소의 항목은 후보(path[0]을 가진 행 타입)가 하나면 함께 올라간다. 이미 고아인 항목은
// 값 항목으로 남아 적용이 고아로 진단하고, unapplied 번호가 추적 기록의 올린 집합 항목을 가리킨다.
TEST(PrefabMigrate_VanishedAddressJoinsAndUnappliedFollowsRecord) {
    MigrateScene scene(5);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<PrefabMigrateActor>();
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    MigrateBuilder builder(scene.allocator);
    const Guid extra[] = {VanishedNode};
    builder.Begin(*archetype, extra);
    const uint32 address = builder.NumberOf(scene.NodeOf(actor));
    const uint32 vanished = builder.NumberOf(VanishedNode);
    const Guid legacy[] = {PrefabMigrateActor::LegacyCountFieldId};
    const Guid orphan[] = {VanishedField};
    const Guid pointX[] = {FieldOf<PrefabMigrateActor>("point"), FieldOf<PrefabOverridePoint>("x")};
    builder.Value(address, legacy, U32Wire, U32Bytes(scene.allocator, OverrideCount).View());
    builder.Value(address, orphan, U32Wire, U32Bytes(scene.allocator, OverrideCount).View());
    builder.Value(vanished, pointX, I64Wire, I64Bytes(scene.allocator, OverrideX).View());
    builder.Version(GeneratedType<PrefabMigrateActor>::Id(), OldVersion);
    builder.Sort();

    PrefabOverrideSet migrated(scene.allocator);
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto spawned = scene.Spawn(archetype, &builder.set, &issues, &migrated);
    REQUIRE(spawned);
    CHECK(spawned.Value().overridesMigrated);
    CHECK(RowOf(migrated, GeneratedType<PrefabMigrateActor>::Id()) ==
          GeneratedType<PrefabMigrateActor>::Schema().version);
    CHECK(HasValue(migrated, vanished, FieldOf<PrefabMigrateActor>("point")));
    CHECK(HasValue(migrated, address, VanishedField));
    CHECK(HasValue(migrated, address, FieldOf<PrefabMigrateActor>("count")));
    REQUIRE(spawned.Value().actors.Size() == 1);
    CHECK(scene.CountOf(spawned.Value().actors[0]) == OverrideCount);

    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(spawned.Value().instance);
    REQUIRE(record != nullptr);
    CHECK(SameSet(record->overrides, migrated));
    REQUIRE(record->unapplied.Size() == 2);
    for (const PrefabOverrideEntryRef& entry : record->unapplied) {
        REQUIRE(entry.kind == PrefabOverrideEntryKind::Value);
        REQUIRE(entry.entry < record->overrides.values.Size());
        const PrefabValueOverride& value = record->overrides.values[entry.entry];
        CHECK((value.address == vanished || value.path[0] == VanishedField));
    }
}

// key probe: Set 필드를 그대로 두는 migrate는 key 항목을 유지하고 타입을 올린다. 옛 필드 ID의 Set을
// 옮기는(바꾸는) migrate는 그 타입을 검토로 둔다.
TEST(PrefabMigrate_KeyProbeKeepsOrReviews) {
    MigrateScene scene(6);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<PrefabMigrateActor>();
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    const Guid type = GeneratedType<PrefabMigrateActor>::Id();
    const Guid legacy[] = {PrefabMigrateActor::LegacyCountFieldId};
    {
        MigrateBuilder builder(scene.allocator);
        builder.Begin(*archetype);
        const uint32 address = builder.NumberOf(scene.NodeOf(actor));
        const Guid markers[] = {FieldOf<PrefabMigrateActor>("markers")};
        builder.Value(address, legacy, U32Wire, U32Bytes(scene.allocator, OverrideCount).View());
        builder.Key(address, markers, MarkerKey);
        builder.Version(type, OldVersion);
        builder.Sort();
        PrefabOverrideSet migrated(scene.allocator);
        Array<PrefabOverrideIssue> issues(scene.allocator);
        auto spawned = scene.Spawn(archetype, &builder.set, &issues, &migrated);
        REQUIRE(spawned);
        CHECK(issues.IsEmpty());
        CHECK(spawned.Value().overridesMigrated);
        CHECK(RowOf(migrated, type) == GeneratedType<PrefabMigrateActor>::Schema().version);
        CHECK(migrated.keys.Size() == 1);
        REQUIRE(spawned.Value().actors.Size() == 1);
        auto has = scene.target->With<PrefabMigrateActor>(
            spawned.Value().actors[0],
            [](PrefabMigrateActor& value) noexcept { return value.markers.Contains(MarkerKey); });
        REQUIRE(has);
        CHECK(has.Value());
    }

    {
        MigrateBuilder builder(scene.allocator);
        builder.Begin(*archetype);
        const uint32 address = builder.NumberOf(scene.NodeOf(actor));
        const Guid oldMarkers[] = {PrefabMigrateActor::LegacyMarkersFieldId};
        builder.Value(address, legacy, U32Wire, U32Bytes(scene.allocator, OverrideCount).View());
        builder.Key(address, oldMarkers, MarkerKey);
        builder.Version(type, OldVersion);
        builder.Sort();
        PrefabOverrideSet migrated(scene.allocator);
        Array<PrefabOverrideIssue> issues(scene.allocator);
        auto spawned = scene.Spawn(archetype, &builder.set, &issues, &migrated);
        REQUIRE(spawned);
        CHECK(!spawned.Value().overridesMigrated);
        CHECK(migrated.values.IsEmpty());
        CHECK(CountIssues(issues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview,
                          PrefabOverrideEntryKind::Value) == 1);
    }
}

// 추가 노드 Record(v1)가 올라 만들어지고 최상위 추가 Actor라 actors에 든다. Record가 손상되면
// 검토 노드라 만들지 않는다.
TEST(PrefabMigrate_AddedRecordMigratedOrReviewed) {
    MigrateScene scene(7);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<PrefabMigrateStaleActor>();
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    const Guid type = GeneratedType<PrefabMigrateActor>::Id();
    {
        MigrateBuilder builder(scene.allocator);
        builder.Begin(*archetype);
        const Array<uint8> record =
            LegacyActorRecord(scene.allocator, U32Bytes(scene.allocator, AddedCount).View());
        builder.AddActor(type, AddedActorNode, record.View(), OldVersion);
        PrefabOverrideSet migrated(scene.allocator);
        Array<PrefabOverrideIssue> issues(scene.allocator);
        auto spawned = scene.Spawn(archetype, &builder.set, &issues, &migrated);
        REQUIRE(spawned);
        CHECK(issues.IsEmpty());
        CHECK(spawned.Value().overridesMigrated);
        REQUIRE(migrated.added.Size() == 1);
        CHECK(migrated.added[0].schemaVersion ==
              GeneratedType<PrefabMigrateActor>::Schema().version);
        REQUIRE(spawned.Value().actors.Size() == 2);
        CHECK(scene.CountOf(spawned.Value().actors[1]) == AddedCount);
    }

    {
        MigrateBuilder builder(scene.allocator);
        builder.Begin(*archetype);
        const uint8 broken[] = {1, 2};
        const Array<uint8> record = LegacyActorRecord(scene.allocator, broken);
        builder.AddActor(type, AddedActorNode, record.View(), OldVersion);
        PrefabOverrideSet migrated(scene.allocator);
        Array<PrefabOverrideIssue> issues(scene.allocator);
        auto spawned = scene.Spawn(archetype, &builder.set, &issues, &migrated);
        REQUIRE(spawned);
        CHECK(!spawned.Value().overridesMigrated);
        CHECK(CountIssues(issues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview,
                          PrefabOverrideEntryKind::Added) == 1);
        CHECK(spawned.Value().actors.Size() == 1);
    }
}

// 없는 필드에서 값을 만들지 않고(count 항목이 없는 집합을 올려도 count 항목이 없다), 같은 입력을 두
// 번 올리면 같은 집합이다.
TEST(PrefabMigrate_NoFabricationAndDeterministic) {
    MigrateScene scene(8);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<PrefabMigrateActor>();
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    MigrateBuilder builder(scene.allocator);
    builder.Begin(*archetype);
    const uint32 address = builder.NumberOf(scene.NodeOf(actor));
    const Guid pointX[] = {FieldOf<PrefabMigrateActor>("point"), FieldOf<PrefabOverridePoint>("x")};
    builder.Value(address, pointX, I64Wire, I64Bytes(scene.allocator, OverrideX).View());
    builder.Version(GeneratedType<PrefabMigrateActor>::Id(), OldVersion);
    builder.Sort();

    PrefabOverrideSet first(scene.allocator);
    PrefabOverrideSet second(scene.allocator);
    auto done = MigratePrefabOverrideSet(scene.allocator, *archetype, scene.types, builder.set,
                                         false, first);
    REQUIRE(done);
    CHECK(done.Value());
    auto again = MigratePrefabOverrideSet(scene.allocator, *archetype, scene.types, builder.set,
                                          false, second);
    REQUIRE(again);
    CHECK(again.Value());
    CHECK(SameSet(first, second));
    CHECK(first.values.Size() == 1);
    CHECK(!HasValue(first, address, FieldOf<PrefabMigrateActor>("count")));
    CHECK(HasValue(first, address, FieldOf<PrefabMigrateActor>("point")));

    // 같은 객체를 출력으로 주면 거부한다.
    auto same = MigratePrefabOverrideSet(scene.allocator, *archetype, scene.types, builder.set,
                                         false, builder.set);
    REQUIRE(!same);
    CHECK(same.Error() == ErrorCode::InvalidArgument);
}

#if ROCKS_WITH_EDITOR_DATA
// Cooked 구성: EditorOnly 경로 항목이 있어도 타입이 올라간다(그 항목은 입력에서 빠지고 그대로
// 남는다 — 적용이 걷어 낸다).
TEST(PrefabMigrate_CookedSkipsEditorOnlyPaths) {
    MigrateScene scene(9);
    REQUIRE(scene.Ready(ClassDefaultsConfiguration::Cooked));
    const ObjectHandle actor = scene.Author<PrefabMigrateActor>();
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    MigrateBuilder builder(scene.allocator);
    builder.Begin(*archetype);
    const uint32 address = builder.NumberOf(scene.NodeOf(actor));
    const Guid legacy[] = {PrefabMigrateActor::LegacyCountFieldId};
    const Guid note[] = {FieldOf<PrefabMigrateActor>("note")};
    const Guid editorMarkers[] = {FieldOf<PrefabMigrateActor>("editorMarkers")};
    builder.Value(address, legacy, U32Wire, U32Bytes(scene.allocator, OverrideCount).View());
    builder.Value(address, note, I64Wire, I64Bytes(scene.allocator, StaleValue).View());
    builder.Key(address, editorMarkers, MarkerKey);
    builder.Version(GeneratedType<PrefabMigrateActor>::Id(), OldVersion);
    builder.Sort();

    PrefabOverrideSet migrated(scene.allocator);
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto spawned = scene.Spawn(archetype, &builder.set, &issues, &migrated);
    REQUIRE(spawned);
    CHECK(issues.IsEmpty());
    CHECK(spawned.Value().overridesMigrated);
    CHECK(HasValue(migrated, address, FieldOf<PrefabMigrateActor>("note")));
    CHECK(migrated.keys.Size() == 1);
    REQUIRE(spawned.Value().actors.Size() == 1);
    CHECK(scene.CountOf(spawned.Value().actors[0]) == OverrideCount);
}
#endif

} // namespace prefab_override_migrate_tests_file
