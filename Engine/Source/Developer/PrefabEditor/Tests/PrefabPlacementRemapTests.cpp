#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabOverride.generated.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabPlacementRemap.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <TestSupport/Test.h>
#include <World/Level.generated.h>
#include <World/SoftEntityId.generated.h>
#include <World/World.h>

// 레벨 복제의 프리팹 배치 다시 매기기 hook 단위 시험이다(Docs/Design/Prefab/11-Pf5Placement.ko.md
// 14.9절): apply가 instanceGuid와 override payload 종류마다(값 항목 단위 끝 Guid·Record 목록·key
// 항목 값·추가 노드 record)의 SoftEntityId를 대응표로 고치고 자기 NodeGuid 값·다른 struct는 그대로
// 둔다. derive는 원형 nodeInfo의 Object 노드 ∪ override 주소를 중복 없이 대응하고, 원형이 없으면
// 주소만, 대표 객체가 PrefabAsset이 아니면 TypeMismatch다.
namespace rocks::prefab_placement_remap_tests_file {

namespace {

constexpr ContextId RemapContext{0x5052454d41500001ull, 1};
constexpr Guid LevelActorOld{0x01d0000000000000ull, 1};
constexpr Guid LevelActorNew{0x01d0000000000000ull, 2};
constexpr Guid OtherDerivedOld{0x0de0000000000000ull, 1};
constexpr Guid OtherDerivedNew{0x0de0000000000000ull, 2};
constexpr Guid OwnNode{0x0e0e000000000000ull, 7};
constexpr Guid OldInstance{0x1a57000000000000ull, 1};
constexpr Guid FreshInstance{0x1a57000000000000ull, 2};
constexpr Guid NodeA{0x0a00000000000000ull, 1};
constexpr Guid NodeB{0x0b00000000000000ull, 1};
constexpr Guid NodeC{0x0c00000000000000ull, 1};
constexpr Guid Subobject{0x5b00000000000000ull, 1};
constexpr Guid PrefabAssetId{0x0a55e70000000000ull, 1};
// 시험 Record의 바깥 스키마·필드 ID다(스키마 등록 없이 wire만 본다).
constexpr Guid OuterSchema{0x0072000000000000ull, 1};
constexpr Guid OuterField{0x0072000000000000ull, 2};
constexpr Guid UnitField{0x0072000000000000ull, 3};
constexpr uint32 SchemaVersion = 1;

struct RemapScene {
    RemapScene() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && RegisterPrefabTypes(modules).IsOk();
    }

    ~RemapScene() {
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
};

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

Guid EntityField() noexcept {
    for (const FieldSchema& field : GeneratedType<SoftEntityId>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == "entity") {
            return field.id;
        }
    }

    return Guid{};
}

// 도우미의 쓰기 실패는 CHECK로 남기고 빈 값을 돌려준다(뒤 비교가 실패한다).
Array<uint8> GuidBytes(Allocator& allocator, Guid value) noexcept {
    ArchiveWriter writer(allocator);
    Array<uint8> out(allocator);
    CHECK(writer.WriteGuid(value) && out.TryAppend(writer.View()));
    return out;
}

// schema Record 하나(entity 멤버 Guid 하나)다.
Array<uint8> EntityRecord(Allocator& allocator, Guid schema, Guid value) noexcept {
    RecordBuilder builder(allocator, schema, SchemaVersion);
    const Array<uint8> member = GuidBytes(allocator, value);
    CHECK(builder.AddField(EntityField(), WireType::Guid, member.View()));
    auto built = builder.Build();
    CHECK(built);
    return built ? Move(built.Value()) : Array<uint8>(allocator);
}

// Record 목록 payload(항목 하나)다.
Array<uint8> RecordList(Allocator& allocator, Span<const uint8> record) noexcept {
    ArchiveWriter writer(allocator);
    Array<uint8> out(allocator);
    CHECK(writer.WriteU32(1) && writer.WriteU64(record.Size()) && writer.WriteRaw(record) &&
          out.TryAppend(writer.View()));
    return out;
}

// wire Guid 값 하나를 읽는다(못 읽으면 빈 Guid).
Guid ReadGuid(Span<const uint8> bytes) noexcept {
    auto reader = ArchiveReader::Create(bytes);
    if (!reader) {
        return Guid{};
    }

    auto value = reader.Value().ReadGuid();
    return value ? value.Value() : Guid{};
}

// entity 멤버의 값이다(record는 SoftEntityId Record 하나 — 못 읽으면 빈 Guid).
Guid RecordEntity(Allocator& allocator, Span<const uint8> record) noexcept {
    auto opened = RecordReader::Open(allocator, record, GeneratedType<SoftEntityId>::Id(),
                                     SchemaVersion, SchemaVersion);
    if (!opened) {
        return Guid{};
    }

    auto field = opened.Value().Find(EntityField());
    return field ? ReadGuid(field.Value().payload) : Guid{};
}

// from 정렬 대응표다.
const EntityRemap Table[] = {{LevelActorOld, LevelActorNew}, {OtherDerivedOld, OtherDerivedNew}};

} // namespace

// embed(레벨 인스턴스 굽기 — Docs/Design/WorldStreaming 3.8절 9): 레벨 인스턴스 Guid와 옮긴
// Transform을 적고 payload 값을 대응표로 고치며, instanceGuid와 파생 틀은 그대로다. 이미 구운
// 배치는 InvalidArgument, 다른 원소는 TypeMismatch다.
TEST(PrefabPlacementRemap_EmbedKeepsInstanceAndFrame) {
    RemapScene scene;
    REQUIRE(scene.registered);
    Allocator& allocator = scene.allocator;
    const EntityRemapPlacementHook& hook = PrefabPlacementRemapHook();
    REQUIRE(hook.embed != nullptr && hook.embeddedIn != nullptr);
    const Guid frame[] = {Guid{0xf4a3e00000000000ull, 1}, Guid{0xf4a3e00000000000ull, 2}};
    InstancedStruct<> element;
    REQUIRE(element.Emplace<PrefabPlacement>(scene.types, allocator));
    PrefabPlacement& placement = *element.Get<PrefabPlacement>();
    placement.instanceGuid = OldInstance;
    placement.transform.translation = Vec3d(10.0, 0.0, 0.0);
    REQUIRE(placement.entityFrame.TryAppend(Span<const Guid>(frame, 2)));
    PrefabValueOverride value(allocator);
    value.address = 1;
    REQUIRE(value.path.TryPushBack(UnitField) && value.path.TryPushBack(EntityField()));
    value.wireType = static_cast<uint32>(WireType::Guid);
    value.payload = GuidBytes(allocator, LevelActorOld);
    REQUIRE(placement.overrides.values.TryPushBack(Move(value)));

    EntityRemapEmbed embed;
    embed.levelInstance = Guid{0xe3bed00000000000ull, 1};
    embed.levelTransform.translation = Vec3d(300.0, 5.0, 0.0);
    embed.levelTransform.scale = Vec3d(2.0, 1.0, 1.0);
    REQUIRE(hook.embed(allocator, element, embed, Table));
    auto held = hook.embeddedIn(element);
    CHECK(held && held.Value() == embed.levelInstance);
    CHECK(placement.levelInstanceGuid == embed.levelInstance);
    CHECK(placement.instanceGuid == OldInstance);
    REQUIRE(placement.entityFrame.Size() == 2);
    CHECK(placement.entityFrame[0] == frame[0] && placement.entityFrame[1] == frame[1]);
    CHECK(placement.transform.translation == Vec3d(320.0, 5.0, 0.0));
    CHECK(placement.transform.scale == Vec3d(2.0, 1.0, 1.0));
    CHECK(ReadGuid(placement.overrides.values[0].payload.View()) == LevelActorNew);
    CHECK(ErrorOf(hook.embed(allocator, element, embed, Table)) == ErrorCode::InvalidArgument);

    InstancedStruct<> wrong;
    REQUIRE(wrong.Emplace<PrefabTypeVersion>(scene.types, allocator));
    CHECK(ErrorOf(hook.embed(allocator, wrong, embed, Table)) == ErrorCode::TypeMismatch);
}

// apply: instanceGuid = fresh. 값 항목 단위 끝 Guid(레벨 Actor → 새 값, 자기 NodeGuid는 그대로),
// Record 목록 payload 안 SoftEntityId(다른 배치 파생 값 → 새 값), key 항목 값 Record, 추가 노드
// record 안 SoftEntityId가 바뀌고 다른 struct의 같은 멤버는 그대로다. PrefabPlacement가 아닌
// 원소는 TypeMismatch다.
TEST(PrefabPlacementRemap_ApplyRewritesPayloadKinds) {
    RemapScene scene;
    REQUIRE(scene.registered);
    Allocator& allocator = scene.allocator;
    const EntityRemapPlacementHook& hook = PrefabPlacementRemapHook();
    REQUIRE(hook.instance && hook.derive && hook.apply);
    const Guid entity = EntityField();
    REQUIRE(entity != Guid{});
    const TypeId softEntity = GeneratedType<SoftEntityId>::Id();
    {
        InstancedStruct<> element;
        REQUIRE(element.Emplace<PrefabPlacement>(scene.types, allocator));
        PrefabPlacement& placement = *element.Get<PrefabPlacement>();
        placement.instanceGuid = OldInstance;
        PrefabOverrideSet& set = placement.overrides;

        const auto addValue = [&](Span<const Guid> path, WireType wire,
                                  Array<uint8>&& payload) noexcept {
            PrefabValueOverride value(allocator);
            value.address = 1;
            REQUIRE(value.path.TryAppend(path));
            value.wireType = static_cast<uint32>(wire);
            value.payload = Move(payload);
            REQUIRE(set.values.TryPushBack(Move(value)));
        };

        const Guid leafPath[] = {UnitField, entity};
        addValue(leafPath, WireType::Guid, GuidBytes(allocator, LevelActorOld));
        addValue(leafPath, WireType::Guid, GuidBytes(allocator, OwnNode));
        const Array<uint8> other = EntityRecord(allocator, softEntity, OtherDerivedOld);
        const Guid listPath[] = {UnitField};
        addValue(listPath, WireType::RecordList, RecordList(allocator, other.View()));

        PrefabKeyOverride key(allocator);
        key.address = 1;
        REQUIRE(key.path.TryPushBack(UnitField));
        key.valueWireType = static_cast<uint32>(WireType::Record);
        key.value = EntityRecord(allocator, softEntity, LevelActorOld);
        REQUIRE(set.keys.TryPushBack(Move(key)));

        // 추가 노드 record: 바깥 Record의 필드 하나에 SoftEntityId, 다른 필드에 다른 struct.
        const Array<uint8> inner = EntityRecord(allocator, softEntity, LevelActorOld);
        const Array<uint8> foreign = EntityRecord(allocator, OuterSchema, LevelActorOld);
        RecordBuilder outer(allocator, OuterSchema, SchemaVersion);
        REQUIRE(outer.AddField(OuterField, WireType::Record, inner.View()));
        REQUIRE(outer.AddField(UnitField, WireType::Record, foreign.View()));
        auto built = outer.Build();
        REQUIRE(built);
        PrefabAddedNode added(allocator);
        added.record = Move(built.Value());
        REQUIRE(set.added.TryPushBack(Move(added)));

        REQUIRE(hook.apply(allocator, nullptr, element, FreshInstance, Table));
        CHECK(placement.instanceGuid == FreshInstance);
        CHECK(ReadGuid(set.values[0].payload.View()) == LevelActorNew);
        CHECK(ReadGuid(set.values[1].payload.View()) == OwnNode);
        // Record 목록: count u32 + 길이 u64 뒤가 항목 Record다.
        const Span<const uint8> list = set.values[2].payload.View();
        constexpr usize ListHeader = sizeof(uint32) + sizeof(uint64);
        CHECK(RecordEntity(allocator,
                           Span<const uint8>(list.Data() + ListHeader, list.Size() - ListHeader)) ==
              OtherDerivedNew);
        CHECK(RecordEntity(allocator, set.keys[0].value.View()) == LevelActorNew);
        auto opened = RecordReader::Open(allocator, set.added[0].record.View(), OuterSchema,
                                         SchemaVersion, SchemaVersion);
        REQUIRE(opened);
        auto inside = opened.Value().Find(OuterField);
        auto beside = opened.Value().Find(UnitField);
        REQUIRE(inside && beside);
        CHECK(RecordEntity(allocator, inside.Value().payload) == LevelActorNew);
        auto foreignOpened = RecordReader::Open(allocator, beside.Value().payload, OuterSchema,
                                                SchemaVersion, SchemaVersion);
        REQUIRE(foreignOpened);
        auto foreignEntity = foreignOpened.Value().Find(entity);
        REQUIRE(foreignEntity);
        CHECK(ReadGuid(foreignEntity.Value().payload) == LevelActorOld);
    }

    // 손상 payload(Record 목록이 잘렸다)는 CorruptData다(바꾸기 단계 — 호출자는 사본을 버린다).
    {
        InstancedStruct<> element;
        REQUIRE(element.Emplace<PrefabPlacement>(scene.types, allocator));
        PrefabPlacement& placement = *element.Get<PrefabPlacement>();
        placement.instanceGuid = OldInstance;
        const Array<uint8> record = EntityRecord(allocator, softEntity, LevelActorOld);
        Array<uint8> list = RecordList(allocator, record.View());
        REQUIRE(list.Size() > 1);
        REQUIRE(list.TryResize(list.Size() - 1));
        PrefabValueOverride value(allocator);
        value.address = 1;
        REQUIRE(value.path.TryPushBack(UnitField));
        value.wireType = static_cast<uint32>(WireType::RecordList);
        value.payload = Move(list);
        REQUIRE(placement.overrides.values.TryPushBack(Move(value)));
        CHECK(ErrorOf(hook.apply(allocator, nullptr, element, FreshInstance, Table)) ==
              ErrorCode::CorruptData);
    }

    {
        InstancedStruct<> wrong;
        REQUIRE(wrong.Emplace<PrefabTypeVersion>(scene.types, allocator));
        CHECK(ErrorOf(hook.instance(wrong)) == ErrorCode::TypeMismatch);
        Array<EntityRemap> out(allocator);
        CHECK(ErrorOf(hook.derive(nullptr, wrong, FreshInstance, out)) == ErrorCode::TypeMismatch);
        CHECK(ErrorOf(hook.apply(allocator, nullptr, wrong, FreshInstance, Table)) ==
              ErrorCode::TypeMismatch);
    }
}

namespace {

// apply Soft 시험의 원본·사본 asset이다(16.39.2절 G5).
constexpr AssetId SoftOriginal{Guid{0x50534f46ull, 1}};
constexpr AssetId SoftCopy{Guid{0x50534f46ull, 2}};
constexpr AssetId SoftOutside{Guid{0x50534f46ull, 3}};

AssetId MapSoftOriginal(void*, AssetId asset) noexcept {
    return asset == SoftOriginal ? SoftCopy : asset;
}

// Soft 값 wire byte(asset + 빈 경로)다.
Array<uint8> SoftWire(Allocator& allocator, AssetId asset) noexcept {
    ArchiveWriter writer(allocator);
    CHECK(writer.WriteGuid(asset.value));
    CHECK(writer.WriteString(""));
    Array<uint8> out(allocator);
    CHECK(out.TryAppend(writer.View()));
    return out;
}

} // namespace

// apply의 Soft 바꾸기(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G5): assets의
// softAsset이 있으면 override 값 payload의 Soft asset을 그것으로 고치고 표 밖 값은 그대로다.
// assets가 없거나 softAsset이 null이면 Soft 값을 바꾸지 않는다(Entity 다시 매기기는 그대로 한다).
TEST(PrefabPlacementRemap_ApplyRewritesSoftPayload) {
    RemapScene scene;
    REQUIRE(scene.registered);
    Allocator& allocator = scene.allocator;
    const EntityRemapPlacementHook& hook = PrefabPlacementRemapHook();
    const auto make = [&](InstancedStruct<>& element) noexcept {
        REQUIRE(element.Emplace<PrefabPlacement>(scene.types, allocator));
        PrefabPlacement& placement = *element.Get<PrefabPlacement>();
        placement.instanceGuid = OldInstance;
        for (const AssetId asset : {SoftOriginal, SoftOutside}) {
            PrefabValueOverride value(allocator);
            value.address = 1;
            REQUIRE(value.path.TryPushBack(UnitField));
            value.wireType = static_cast<uint32>(WireType::SoftObjectReference);
            value.payload = SoftWire(allocator, asset);
            REQUIRE(placement.overrides.values.TryPushBack(Move(value)));
        }
    };

    EntityRemapAssets assets;
    assets.softAsset = &MapSoftOriginal;
    const EntityRemapAssets noSoft;
    {
        InstancedStruct<> element;
        make(element);
        REQUIRE(hook.apply(allocator, &assets, element, FreshInstance, Table));
        const PrefabPlacement& placement = *element.Get<PrefabPlacement>();
        CHECK(placement.instanceGuid == FreshInstance);
        CHECK(ReadGuid(placement.overrides.values[0].payload.View()) == SoftCopy.value);
        CHECK(ReadGuid(placement.overrides.values[1].payload.View()) == SoftOutside.value);
    }

    for (const EntityRemapAssets* without : {static_cast<const EntityRemapAssets*>(nullptr),
                                             static_cast<const EntityRemapAssets*>(&noSoft)}) {
        InstancedStruct<> element;
        make(element);
        REQUIRE(hook.apply(allocator, without, element, FreshInstance, Table));
        const PrefabPlacement& placement = *element.Get<PrefabPlacement>();
        CHECK(placement.instanceGuid == FreshInstance);
        CHECK(ReadGuid(placement.overrides.values[0].payload.View()) == SoftOriginal.value);
    }
}

namespace {

// derive 시험의 원형 조회 user다.
struct FindUser {
    ObjectHandle object;
    ErrorCode error = ErrorCode::None;
};

Result<ObjectHandle> FindPrefab(void* user, AssetId) noexcept {
    const auto* find = static_cast<const FindUser*>(user);
    if (find->error != ErrorCode::None) {
        return Result<ObjectHandle>::Failure(find->error);
    }

    return Result<ObjectHandle>::Success(find->object);
}

// out에 node의 파생 대응이 있는지다.
bool HasNode(Span<const EntityRemap> out, Guid node) noexcept {
    const EntityRemap expected{DerivePrefabEntityId(OldInstance, node),
                               DerivePrefabEntityId(FreshInstance, node)};
    for (const EntityRemap& entry : out) {
        if (entry.from == expected.from && entry.to == expected.to) {
            return true;
        }
    }

    return false;
}

} // namespace

// derive: 원형 nodeInfo의 Object 노드(A·B — ClassSubobject 제외) ∪ override 주소(A·C)를 중복 없이
// 대응한다. 원형이 없으면(NotFound·assets null) 주소만, 대표 객체가 PrefabAsset이 아니면
// TypeMismatch, 그 밖의 조회 오류는 그대로다.
TEST(PrefabPlacementRemap_DeriveCoversNodesAndMissingPrefab) {
    RemapScene scene;
    REQUIRE(scene.registered);
    Allocator& allocator = scene.allocator;
    const EntityRemapPlacementHook& hook = PrefabPlacementRemapHook();
    {
        ObjectRegistry registry(allocator, scene.types, RemapContext);
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            auto prefab = registry.NewObject<PrefabAsset>(access, GeneratedType<PrefabAsset>::Id());
            auto level = registry.NewObject<Level>(access, GeneratedType<Level>::Id());
            REQUIRE(prefab && level);
            {
                auto borrowed =
                    registry.ResolveForWrite<PrefabAsset>(access, prefab.Value().Handle());
                REQUIRE(borrowed);
                auto value = borrowed.Value().Get();
                REQUIRE(value);
                PrefabNodeInfo info[3];
                info[0].node = NodeA;
                info[1].node = Subobject;
                info[1].kind = PrefabNodeKind::ClassSubobject;
                info[2].node = NodeB;
                for (const PrefabNodeInfo& row : info) {
                    REQUIRE(value.Value()->nodeInfo.TryPushBack(row));
                }
            }

            InstancedStruct<> element;
            REQUIRE(element.Emplace<PrefabPlacement>(scene.types, allocator));
            PrefabPlacement& placement = *element.Get<PrefabPlacement>();
            placement.instanceGuid = OldInstance;
            placement.prefab.asset = AssetId{PrefabAssetId};
            const Guid addressNodes[] = {NodeA, NodeC};
            for (const Guid node : addressNodes) {
                PrefabNodeAddress address(allocator);
                address.node = node;
                REQUIRE(placement.overrides.addresses.TryPushBack(Move(address)));
            }

            FindUser user{prefab.Value().Handle()};
            EntityRemapAssets assets;
            assets.registry = &registry;
            assets.access = &access;
            assets.find = &FindPrefab;
            assets.user = &user;

            Array<EntityRemap> out(allocator);
            REQUIRE(hook.derive(&assets, element, FreshInstance, out));
            CHECK(out.Size() == 3);
            CHECK(HasNode(out.View(), NodeA) && HasNode(out.View(), NodeB) &&
                  HasNode(out.View(), NodeC) && !HasNode(out.View(), Subobject));

            // 원형 없음: 주소만(A·C).
            user.error = ErrorCode::NotFound;
            out.Clear();
            REQUIRE(hook.derive(&assets, element, FreshInstance, out));
            CHECK(out.Size() == 2 && HasNode(out.View(), NodeA) && HasNode(out.View(), NodeC));
            out.Clear();
            REQUIRE(hook.derive(nullptr, element, FreshInstance, out));
            CHECK(out.Size() == 2);

            // 그 밖의 조회 오류는 그대로, PrefabAsset이 아닌 대표 객체는 TypeMismatch다.
            user.error = ErrorCode::Busy;
            CHECK(ErrorOf(hook.derive(&assets, element, FreshInstance, out)) == ErrorCode::Busy);
            user.error = ErrorCode::None;
            user.object = level.Value().Handle();
            CHECK(ErrorOf(hook.derive(&assets, element, FreshInstance, out)) ==
                  ErrorCode::TypeMismatch);
            // 찾기가 성공했는데 null handle이면 assets 계약 위반 InvalidArgument다.
            user.object = ObjectHandle{};
            CHECK(ErrorOf(hook.derive(&assets, element, FreshInstance, out)) ==
                  ErrorCode::InvalidArgument);
        }

        CHECK(registry.Shutdown(access));
    }
}

namespace {

constexpr Guid FrameFirst{0x0f00000000000000ull, 1};
constexpr Guid FrameSecond{0x0f00000000000000ull, 2};
constexpr Guid NestedFrame{0x0f00000000000000ull, 3};
constexpr Guid NestedNode{0x0f00000000000000ull, 4};
constexpr Guid NestedPrefabId{0x0a55e70000000000ull, 2};

// 배치 prefab(PrefabAssetId)만 찾고 다른 prefab은 열려 있지 않다(NotFound).
Result<ObjectHandle> FindRootOnly(void* user, AssetId asset) noexcept {
    if (asset.value != PrefabAssetId) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    return Result<ObjectHandle>::Success(static_cast<const FindUser*>(user)->object);
}

bool HasRemap(Span<const EntityRemap> out, Guid from, Guid to) noexcept {
    for (const EntityRemap& entry : out) {
        if (entry.from == from && entry.to == to) {
            return true;
        }
    }

    return false;
}

} // namespace

// 틀 있는 배치(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O4): derive의 옛 Entity는 옛
// 틀로(AddressEntity([F1, F2], e)), 새 Entity는 새 instanceGuid로 계산한다. prefab 안 중첩 배치의
// 틀(NestedFrame)은 그 아래 주소의 Entity 접두가 된다. apply는 instanceGuid를 바꾸고 틀을 비운다.
TEST(PrefabPlacementRemap_FramedPlacementClearsFrame) {
    RemapScene scene;
    REQUIRE(scene.registered);
    Allocator& allocator = scene.allocator;
    const EntityRemapPlacementHook& hook = PrefabPlacementRemapHook();
    {
        ObjectRegistry registry(allocator, scene.types, RemapContext);
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            auto prefab = registry.NewObject<PrefabAsset>(access, GeneratedType<PrefabAsset>::Id());
            REQUIRE(prefab);
            {
                auto borrowed =
                    registry.ResolveForWrite<PrefabAsset>(access, prefab.Value().Handle());
                REQUIRE(borrowed);
                auto value = borrowed.Value().Get();
                REQUIRE(value);
                PrefabNodeInfo info;
                info.node = NodeA;
                REQUIRE(value.Value()->nodeInfo.TryPushBack(info));
                PrefabPlacement nested(allocator);
                nested.instanceGuid = NestedNode;
                nested.prefab.asset = AssetId{NestedPrefabId};
                REQUIRE(nested.entityFrame.TryPushBack(NestedFrame));
                PrefabNodeAddress address(allocator);
                address.node = NodeB;
                REQUIRE(nested.overrides.addresses.TryPushBack(Move(address)));
                REQUIRE(value.Value()->nested.TryPushBack(Move(nested)));
            }

            InstancedStruct<> element;
            REQUIRE(element.Emplace<PrefabPlacement>(scene.types, allocator));
            PrefabPlacement& placement = *element.Get<PrefabPlacement>();
            placement.instanceGuid = OldInstance;
            placement.prefab.asset = AssetId{PrefabAssetId};
            const Guid frame[] = {FrameFirst, FrameSecond};
            REQUIRE(placement.entityFrame.TryAppend(Span<const Guid>(frame, 2)));

            FindUser user{prefab.Value().Handle()};
            EntityRemapAssets assets;
            assets.registry = &registry;
            assets.access = &access;
            assets.find = &FindRootOnly;
            assets.user = &user;
            Array<EntityRemap> out(allocator);
            REQUIRE(hook.derive(&assets, element, FreshInstance, out));
            CHECK(HasRemap(out.View(), DerivePrefabAddressEntity(Span<const Guid>(frame, 2), NodeA),
                           DerivePrefabEntityId(FreshInstance, NodeA)));
            const Guid nestedLocal = DerivePrefabEntityId(NestedFrame, NodeB);
            CHECK(
                HasRemap(out.View(),
                         PrefabInstanceEntity(OldInstance, Span<const Guid>(frame, 2), nestedLocal),
                         DerivePrefabEntityId(FreshInstance, nestedLocal)));
            // 틀 없는 옛 식(Derive(Old, e))은 쓰지 않는다.
            CHECK(!HasRemap(out.View(), DerivePrefabEntityId(OldInstance, NodeA),
                            DerivePrefabEntityId(FreshInstance, NodeA)));

            REQUIRE(hook.apply(allocator, nullptr, element, FreshInstance, out.View()));
            CHECK(placement.instanceGuid == FreshInstance);
            CHECK(placement.entityFrame.IsEmpty());
        }

        CHECK(registry.Shutdown(access));
    }
}

} // namespace rocks::prefab_placement_remap_tests_file
