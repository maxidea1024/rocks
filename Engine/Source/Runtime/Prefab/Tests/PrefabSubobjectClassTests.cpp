#include "PrefabExpandTestScene.h"

#include <Base/InitializerList.h>

#include <ContentHashing/ContentHasher.h>
#include <ContentHashing/DeriveGuid.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <Serialization/Record.h>
#include <WorldBody/WorldBody.h>
#include <World/SceneComponent.generated.h>

// 상속 subobject 형 교체(SubobjectClass — Docs/Design/Prefab 16.40절 PF1f2)의 prefab·지문 시험이다:
// subobject 기본값 지문에 항목 형이 들어가 저장 필드를 더하지 않는 교체도 등록 지문(쿠킹 유도 키·
// PrefabRevision 입력)을 바꾸고, 교체한 Actor의 prefab 본문을 spawn하면 교체 형과 파생 필드 값이
// 이어진다.
namespace rocks::prefab_subobject_class_tests_file {

using namespace prefab_expand_test_support;
using world_fixture::SubobjectActor;
using world_fixture::SubobjectFancySceneComponent;
using world_fixture::SubobjectLogicComponent;
using world_fixture::SubobjectQuietLogicComponent;
using world_fixture::SubobjectSceneComponent;
using world_fixture::SubobjectSwapActor;

namespace {

// 펼친 표 번호다(root → part → logic).
constexpr usize PartEntry = 1;
constexpr usize LogicEntry = 2;
// 본문 Actor의 part에 준 값이다(기본값 DefaultShine과 다르다 — 차이로 저장된다).
constexpr int32 AuthoredShine = 5;
// SwapActor 원형의 노드 수다(Actor + 선언 subobject 셋).
constexpr usize SwapNodes = 4;
// Record envelope header byte 수다(Serialization/Record.h — magic·버전·schema·필드 수·payload
// 크기).
constexpr usize RecordHeaderBytes = 44;
// Record header 안 schema version(u32 little-endian)의 위치다.
constexpr usize RecordVersionOffset = 28;
constexpr usize RecordVersionBytes = 4;
constexpr uint32 BitsPerByte = 8;
constexpr uint32 ByteMask = 0xFF;
// override로 준 part.setting이다(기본값 DefaultPartSetting × SettingScale과 다르다).
constexpr int32 OverrideSetting = 11;
// 교체가 바뀐 뒤 override 시험의 별칭 형이다(SubobjectFancySceneComponent 스키마 복사 — base는
// SubobjectSceneComponent, 버전 2, migrate는 버전만 올린다). 그 행의 기록 버전은 1이다.
constexpr TypeId RetypedPartType{0x5052455450415254ull, 1};
constexpr char RetypedPartName[] = "SubobjectClassRetypedPart";
constexpr uint32 RetypedPartVersion = 2;
constexpr uint32 RecordedVersion = 1;

struct DeclaredHandles {
    ObjectHandle root;
    ObjectHandle part;
    ObjectHandle logic;
};

DeclaredHandles HandlesOf(World& world, ObjectHandle actor) noexcept {
    auto read = world.With<SubobjectActor>(actor, [](SubobjectActor& value) noexcept {
        return DeclaredHandles{value.Root(), value.Part(), value.Logic()};
    });
    return read ? read.Value() : DeclaredHandles{};
}

// RetypedPartType migrate 호출 수다(RecordMigration은 user 인자가 없다).
usize& RetypedMigrations() noexcept {
    static usize count = 0;
    return count;
}

// RetypedPartType 자신의 migrate다: record 사본의 header 버전만 to로 바꾼다.
Result<Array<uint8>> MigrateRetypedPart(Allocator& allocator, TypeId, uint32, uint32 to,
                                        Span<const uint8> record) noexcept {
    ++RetypedMigrations();
    if (record.Size() < RecordVersionOffset + RecordVersionBytes) {
        return Result<Array<uint8>>::Failure(ErrorCode::CorruptData);
    }

    Array<uint8> copy(allocator);
    if (!copy.TryAppend(record)) {
        return Result<Array<uint8>>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < RecordVersionBytes; ++index) {
        copy[RecordVersionOffset + index] =
            static_cast<uint8>((to >> (index * BitsPerByte)) & ByteMask);
    }

    return Result<Array<uint8>>::Success(Move(copy));
}

Result<TypeRegistrationToken> RegisterRetypedPart(TypeRegistry& types) noexcept {
    TypeSchema schema = GeneratedType<SubobjectFancySceneComponent>::Schema();
    schema.id = RetypedPartType;
    schema.toolName = Span<const char>(RetypedPartName, sizeof(RetypedPartName) - 1);
    schema.version = RetypedPartVersion;
    RuntimeTypeOps ops = GeneratedType<SubobjectFancySceneComponent>::Ops();
    ops.migrate = &MigrateRetypedPart;
    return types.Register(schema, Move(ops));
}

// SwapActor 하나(기본값)를 원형으로 푼다. part는 part 원형 노드의 NodeGuid다.
bool MakeSwapArchetype(ExpandScene& scene, SharedPtr<const PrefabArchetype>& archetype,
                       Guid& part) noexcept {
    const ObjectHandle actor = scene.Author<SubobjectSwapActor>();
    if (actor.IsNull()) {
        return false;
    }

    const ObjectHandle roots[] = {actor};
    InputBuilder builder(scene, AssetA);
    builder.Add(scene.PlainInput(roots, AssetA));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    if (!Resolve(scene, builder, out, failure) || out.root.Get() == nullptr ||
        out.root->NodeCount() != SwapNodes) {
        return false;
    }

    const Guid partField = FieldOf<SubobjectActor>("part");
    for (const PrefabNodeInfo& info : out.root->NodeInfo()) {
        if (info.kind == PrefabNodeKind::ClassSubobject && info.subobject == partField) {
            part = info.node;
        }
    }

    archetype = Move(out.root);
    return !(part == Guid{});
}

// 부호 있는 정수 wire(I64 — 폭과 무관, FieldWireType) payload byte다(8 byte little-endian).
constexpr usize I64Bytes = 8;

void EncodeI64(int64 value, uint8 (&out)[I64Bytes]) noexcept {
    const uint64 bits = static_cast<uint64>(value);
    for (usize index = 0; index < I64Bytes; ++index) {
        out[index] = static_cast<uint8>((bits >> (index * BitsPerByte)) & ByteMask);
    }
}

// address의 최상위 field에 정수 값 항목을 둔다.
void AddI64Value(SetBuilder& builder, uint32 address, Guid field, int64 value) noexcept {
    uint8 payload[I64Bytes]{};
    EncodeI64(value, payload);
    PrefabValueOverride entry(builder.allocator);
    entry.address = address;
    entry.wireType = static_cast<uint32>(WireType::I64);
    REQUIRE(entry.path.TryPushBack(field));
    REQUIRE(entry.payload.TryAppend(Span<const uint8>(payload, I64Bytes)));
    REQUIRE(builder.set.values.TryPushBack(Move(entry)));
}

// header 형이 type이고 setting 필드 하나를 담은 part Record다(추가 선언 subobject 노드 Record).
Result<Array<uint8>> PartRecord(Allocator& allocator, TypeId type, int64 setting) noexcept {
    uint8 payload[I64Bytes]{};
    EncodeI64(setting, payload);
    RecordBuilder builder(allocator, type, RecordedVersion);
    if (auto added = builder.AddField(FieldOf<SubobjectSceneComponent>("setting"), WireType::I64,
                                      Span<const uint8>(payload, I64Bytes));
        !added) {
        return Result<Array<uint8>>::Failure(added.Error());
    }

    return builder.Build();
}

// 선언 subobject 하나의 등록 지문이다: 항목 id 뒤에 기본값 지문을 잇는다.
ContentHash EntryFingerprint(const Guid& id, const ContentHash& defaults) noexcept {
    ContentHasher hasher;
    hasher.Update(GuidBytes(id).View());
    hasher.Update(Span<const uint8>(defaults.bytes, ContentHash::Bytes));
    return hasher.Finish();
}

// part의 (setting, shine)이 (setting, shine)인지다.
bool PartValuesAre(World& world, Span<const ObjectHandle> spawned, int32 setting,
                   int32 shine) noexcept {
    for (const ObjectHandle node : spawned) {
        if (!world.Resolve<SubobjectSwapActor>(node)) {
            continue;
        }

        auto part = world.With<SubobjectFancySceneComponent>(
            HandlesOf(world, node).part, [&](SubobjectFancySceneComponent& value) noexcept {
                return value.setting == setting && value.shine == shine;
            });
        return part && part.Value();
    }

    return false;
}

} // namespace

// 저장 필드를 더하지 않는 교체(logic → SubobjectQuietLogicComponent)도 기본값 레코드 header의 형이
// 달라 지문이 다르다(SC7 — 필드 TLV는 같다). 필드를 더하는 교체(part)는 필드부터 다르다. 등록
// 지문(WorldTypeFingerprints — 쿠킹 유도 키·PrefabRevision 입력)의 subobject 칸도 같이 갈린다.
TEST(SubobjectClass_FingerprintIncludesEntryType) {
    ExpandScene scene(910);
    REQUIRE(scene.Ready());
    auto plain = scene.types.Acquire(GeneratedType<SubobjectActor>::Id());
    auto swapped = scene.types.Acquire(GeneratedType<SubobjectSwapActor>::Id());
    REQUIRE(plain && swapped);
    auto plainDefaults = AcquireSubobjectDefaults(plain.Value(), scene.allocator);
    auto swappedDefaults = AcquireSubobjectDefaults(swapped.Value(), scene.allocator);
    REQUIRE(plainDefaults && swappedDefaults);
    REQUIRE(plainDefaults.Value().Size() == 3 && swappedDefaults.Value().Size() == 3);
    for (const ClassDefaultsConfiguration configuration :
         {ClassDefaultsConfiguration::Editor, ClassDefaultsConfiguration::Cooked}) {
        const ClassDefaults& plainLogic = plainDefaults.Value()[LogicEntry];
        const ClassDefaults& swappedLogic = swappedDefaults.Value()[LogicEntry];
        // 두 레코드는 header의 형(schema Guid)만 다르고 필드 TLV는 같다.
        const Span<const uint8> left = plainLogic.Record(configuration);
        const Span<const uint8> right = swappedLogic.Record(configuration);
        auto leftHeader = ReadRecordHeader(left);
        auto rightHeader = ReadRecordHeader(right);
        REQUIRE(leftHeader && rightHeader);
        CHECK(leftHeader.Value().schema == GeneratedType<SubobjectLogicComponent>::Id());
        CHECK(rightHeader.Value().schema == GeneratedType<SubobjectQuietLogicComponent>::Id());
        CHECK(leftHeader.Value().fieldCount == rightHeader.Value().fieldCount);
        bool sameFields = left.Size() == right.Size();
        for (usize index = RecordHeaderBytes; sameFields && index < left.Size(); ++index) {
            sameFields = left[index] == right[index];
        }

        CHECK(sameFields);
        CHECK(plainLogic.Fingerprint(configuration) != swappedLogic.Fingerprint(configuration));
        CHECK(plainDefaults.Value()[PartEntry].Fingerprint(configuration) !=
              swappedDefaults.Value()[PartEntry].Fingerprint(configuration));

        WorldTypeFingerprint plainType(scene.allocator);
        WorldTypeFingerprint swappedType(scene.allocator);
        REQUIRE(WorldTypeFingerprints(scene.allocator, scene.types,
                                      GeneratedType<SubobjectActor>::Id(), configuration,
                                      plainType));
        REQUIRE(WorldTypeFingerprints(scene.allocator, scene.types,
                                      GeneratedType<SubobjectSwapActor>::Id(), configuration,
                                      swappedType));
        REQUIRE(plainType.subobjects.Size() == 3 && swappedType.subobjects.Size() == 3);
        const Guid& entry = plain.Value().Schema().subobjects[LogicEntry].id;
        CHECK(swapped.Value().Schema().subobjects[LogicEntry].id == entry);
        CHECK(plainType.subobjects[LogicEntry] ==
              EntryFingerprint(entry, plainLogic.Fingerprint(configuration)));
        CHECK(swappedType.subobjects[LogicEntry] ==
              EntryFingerprint(entry, swappedLogic.Fingerprint(configuration)));
        CHECK(plainType.subobjects[LogicEntry] != swappedType.subobjects[LogicEntry]);
    }
}

// 교체한 Actor의 prefab 본문을 spawn하면 subobject가 교체 형으로 생기고, 기본값(파생 hook)과 본문의
// 차이 값(part.shine)이 이어진다. Root 항목(root)도 교체 형이고 part는 그 자식이다.
TEST(SubobjectClass_PrefabSpawnKeepsReplacementTypes) {
    ExpandScene scene(911);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<SubobjectSwapActor>();
    REQUIRE(!actor.IsNull());
    const DeclaredHandles authored = HandlesOf(*scene.source, actor);
    REQUIRE(scene.source->With<SubobjectFancySceneComponent>(
        authored.part,
        [](SubobjectFancySceneComponent& value) noexcept { value.shine = AuthoredShine; }));

    const ObjectHandle roots[] = {actor};
    InputBuilder builder(scene, AssetA);
    builder.Add(scene.PlainInput(roots, AssetA));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    REQUIRE(out.root.Get() != nullptr);
    REQUIRE(out.root->NodeCount() == SwapNodes);

    ObjectHandle spawned[SwapNodes];
    REQUIRE(scene.Spawn(out.root, Span<ObjectHandle>(spawned, SwapNodes)));
    World& target = *scene.target;
    ObjectHandle spawnedActor{};
    for (const ObjectHandle node : spawned) {
        if (target.Resolve<SubobjectSwapActor>(node)) {
            spawnedActor = node;
        }
    }

    REQUIRE(!spawnedActor.IsNull());
    const DeclaredHandles parts = HandlesOf(target, spawnedActor);
    auto part = target.With<SubobjectFancySceneComponent>(
        parts.part, [&](SubobjectFancySceneComponent& value) noexcept {
            return value.shine == AuthoredShine &&
                   value.setting ==
                       SubobjectActor::DefaultPartSetting * SubobjectSwapActor::SettingScale &&
                   value.Parent() == parts.root;
        });
    CHECK(part && part.Value());
    auto root = target.With<SubobjectFancySceneComponent>(
        parts.root, [](SubobjectFancySceneComponent& value) noexcept {
            return value.shine == SubobjectSwapActor::DefaultShine;
        });
    CHECK(root && root.Value());
    CHECK(target.Resolve<SubobjectQuietLogicComponent>(parts.logic));
    auto rooted = target.With<Actor>(
        spawnedActor, [&](Actor& value) noexcept { return value.RootComponent() == parts.root; });
    CHECK(rooted && rooted.Value());
}

// 교체가 바뀐 뒤 원형 선언 subobject 노드의 override(16.40.5 개정 174 — typeVersions는 타입마다 행
// 하나라 노드마다 기록 형을 모른다). part 노드에 setting·shine 값 항목을 두고 행만 바꿔 spawn한다:
// - 지금 표 형(SubobjectFancySceneComponent) 행: 적용.
// - 표 형 행이 없고 필드 형 SubobjectSceneComponent의 파생인 행 후보가 하나(교체 전 형
//   SubobjectSceneComponent 지금 버전): 그 행으로 판정해 지금 객체에 필드 ID로 적용.
// - 후보 하나가 옛 버전이고 그 형이 migrate를 가짐(RetypedPartType 버전 1): spawn의 옮김이 그
// 주소를
//   그 형에 묶어 migrate를 부른 뒤 적용(묶지 않으면 행만 올라가고 항목은 옮겨지지 않는다).
// - 후보 둘(SubobjectSceneComponent·RetypedPartType), 후보 하나의 버전이 그 형 지금 버전과 다름, 행
//   없음: 어느 형으로 기록했는지·버전을 가를 수 없어 검토(적용하지 않는다 — 기본값 그대로).
TEST(SubobjectClass_OverrideFollowsReplacementChange) {
    ExpandScene scene(912);
    REQUIRE(scene.Ready());
    auto token = RegisterRetypedPart(scene.types);
    REQUIRE(token);
    SharedPtr<const PrefabArchetype> archetype;
    Guid part{};
    REQUIRE(MakeSwapArchetype(scene, archetype, part));
    const Guid setting = FieldOf<SubobjectSceneComponent>("setting");
    const Guid shine = FieldOf<SubobjectFancySceneComponent>("shine");
    const int32 defaultSetting =
        SubobjectActor::DefaultPartSetting * SubobjectSwapActor::SettingScale;
    const PrefabTypeVersion fancyRow = VersionOf<SubobjectFancySceneComponent>();
    const PrefabTypeVersion plainRow = VersionOf<SubobjectSceneComponent>();
    const PrefabTypeVersion plainNewer{plainRow.type, plainRow.version + 1};
    const PrefabTypeVersion retypedOld{RetypedPartType, RecordedVersion};

    auto spawnWith = [&](Span<const PrefabTypeVersion> rows, int32 expectedSetting,
                         int32 expectedShine) noexcept {
        SetBuilder builder(scene.allocator);
        const uint32 address = builder.Archetype(part);
        AddI64Value(builder, address, setting, OverrideSetting);
        AddI64Value(builder, address, shine, AuthoredShine);
        for (const PrefabTypeVersion& row : rows) {
            builder.Version(row);
        }

        builder.Sort();
        ObjectHandle spawned[SwapNodes];
        auto result = scene.Spawn(archetype, Span<ObjectHandle>(spawned, SwapNodes), &builder.set);
        CHECK(result);
        CHECK(result && PartValuesAre(*scene.target, Span<const ObjectHandle>(spawned, SwapNodes),
                                      expectedSetting, expectedShine));
    };

    spawnWith(Span<const PrefabTypeVersion>(&fancyRow, 1), OverrideSetting, AuthoredShine);
    spawnWith(Span<const PrefabTypeVersion>(&plainRow, 1), OverrideSetting, AuthoredShine);

    const usize migrationsBefore = RetypedMigrations();
    spawnWith(Span<const PrefabTypeVersion>(&retypedOld, 1), OverrideSetting, AuthoredShine);
    CHECK(RetypedMigrations() > migrationsBefore);

    const PrefabTypeVersion both[] = {plainRow, retypedOld};
    spawnWith(Span<const PrefabTypeVersion>(both, 2), defaultSetting,
              SubobjectSwapActor::DefaultShine);
    spawnWith(Span<const PrefabTypeVersion>(&plainNewer, 1), defaultSetting,
              SubobjectSwapActor::DefaultShine);
    spawnWith(Span<const PrefabTypeVersion>{}, defaultSetting, SubobjectSwapActor::DefaultShine);

    archetype.Reset();
    CHECK(scene.types.Unregister(token.Value()).IsOk());
}

// 추가 선언 subobject 노드 Record의 header 형이 지금 표 형과 다르면(교체가 바뀌었다 — 16.40.5 개정
// 174) 버전이 다른 경우처럼 소유 추가 Object째 검토 노드다: spawn은 성공하고 추가 Actor를 만들지
// 않는다(전에는 부분 Record 적용이 spawn 전체를 PrefabOverridePathInvalid로 거부했다). header가 표
// 형과 같은 Record는 추가 Actor를 만든다(대조).
TEST(SubobjectClass_AddedSubobjectRecordOfOldTypeNeedsReview) {
    ExpandScene scene(913);
    REQUIRE(scene.Ready());
    SharedPtr<const PrefabArchetype> archetype;
    Guid part{};
    REQUIRE(MakeSwapArchetype(scene, archetype, part));
    const Guid partField = FieldOf<SubobjectActor>("part");

    auto spawnAdded = [&](TypeId recordType) noexcept -> usize {
        auto record = PartRecord(scene.allocator, recordType, OverrideSetting);
        CHECK(record);
        if (!record) {
            return 0;
        }

        SetBuilder builder(scene.allocator);
        builder.Archetype(part);
        const uint32 actor =
            builder.Add(PrefabAddedNodeKind::Object, 0, GeneratedType<SubobjectSwapActor>::Id(),
                        Name{}, AddedActor, 0);
        builder.Add(PrefabAddedNodeKind::DeclaredSubobject, actor, Guid{}, Name{}, AddedComponent,
                    RecordedVersion, record.Value().View());
        builder.set.added[builder.set.added.Size() - 1].subobject = partField;
        builder.Sort();
        const usize before = scene.SpawnedCount();
        ObjectHandle spawned[SwapNodes];
        auto result = scene.Spawn(archetype, Span<ObjectHandle>(spawned, SwapNodes), &builder.set);
        CHECK(result);
        return scene.SpawnedCount() - before;
    };

    // 원형 Actor 하나만 생긴다(추가 Actor는 검토).
    CHECK(spawnAdded(GeneratedType<SubobjectSceneComponent>::Id()) == 1);
    // 원형 Actor와 추가 Actor 둘이 생긴다.
    CHECK(spawnAdded(GeneratedType<SubobjectFancySceneComponent>::Id()) == 2);
}

} // namespace rocks::prefab_subobject_class_tests_file
