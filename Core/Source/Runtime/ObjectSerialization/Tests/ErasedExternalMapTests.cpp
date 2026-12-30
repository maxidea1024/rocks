#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/TextFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Text.h>
#include <Object/ExternalFieldOps.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathKey.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// 형식 지움 Set·Map 상자(Docs/Design/ExternalFieldStorage.ko.md 19절 XF-D20 — XF9)의 시험이다. 가짜
// host(handle별 상자 넷 — enum Set, String → int32 Map, enum → struct Map, uint8 → enum Map)와
// detail::MakeErasedMapExternalFieldOps로: 등록 규칙(표지·inner 조합), 키 Contains·InsertKey(있는
// 키 그대로·struct 값 기본 값 교체)·EraseKey(removed)·ReadKeys·Length·Clear, 단일 값 Map 값
// 읽기·쓰기 (있는 키 교체·없는 키 넣기·previous present = false), struct 값 멤버 경로, 미선언 enum
// 키 거부, EraseKey 뒤 다시 넣은 키는 끝으로, 그래프 왕복 순서 보존, 클래스 기본값 레코드를 본다.
// Text 값 Map(28절 XF9b)은 값 쓰기·교체·EraseKey와 그래프 왕복의 형태 보존을 본다.
using namespace rocks;
using reflection_fixture::AssignInner;
using reflection_fixture::TextQuality;
namespace erased_external_map_tests_file {

namespace {

struct Mapped final : Object {};

constexpr TypeId MappedType{0x584666, 1};
constexpr Guid TagsId{0x584666, 0x10};
constexpr Guid ScoresId{0x584666, 0x11};
constexpr Guid LayersId{0x584666, 0x12};
constexpr Guid RanksId{0x584666, 0x13};
constexpr Guid OffsetsId{0x584666, 0x14};
constexpr Guid PacksId{0x584666, 0x15};
constexpr Guid CaptionsId{0x584666, 0x16};
constexpr Guid LinksId{0x584666, 0x17};
constexpr Guid MarksId{0x584666, 0x18};
constexpr usize FieldCount = 9;
// Guid 키·값 시험 값이다(31절 XF10f).
constexpr Guid FromMark{0x71, 1};
constexpr Guid ToMark{0x71, 2};
// Localized Text 값의 문구 id·원문 판이다(28절 시험).
constexpr Guid CaptionTextId{0x584666, 0x99};
constexpr uint64 CaptionRevision = 3;
constexpr usize MaxInstances = 8;

// 가짜 host다(handle별 상자 넷 — attach는 Tags {High}, Scores {"a": 1}, Layers {Low: 기본 struct},
// Ranks {3: High}).
struct MapHost {
    explicit MapHost(Allocator& allocator) noexcept : allocator(&allocator) {
    }

    struct Slot {
        explicit Slot(Allocator& allocator) noexcept
            : maps{detail::ErasedMap(allocator), detail::ErasedMap(allocator),
                   detail::ErasedMap(allocator), detail::ErasedMap(allocator),
                   detail::ErasedMap(allocator), detail::ErasedMap(allocator),
                   detail::ErasedMap(allocator), detail::ErasedMap(allocator),
                   detail::ErasedMap(allocator)} {
        }

        ObjectHandle handle{};
        detail::ErasedMap maps[FieldCount];
    };

    Slot* Find(ObjectHandle handle) noexcept {
        for (usize index = 0; index < count; ++index) {
            if (slots[index]->handle == handle) {
                return slots[index];
            }
        }

        return nullptr;
    }

    Slot* slots[MaxInstances] = {};
    usize count = 0;
    detail::ErasedMapShape shapes[FieldCount];
    RuntimeValueOps inner;
    TypeLease structType;
    RuntimeParameterOps slot;
    Allocator* allocator;
};

MapHost& HostOf(const void* context) noexcept {
    return *static_cast<MapHost*>(const_cast<void*>(context));
}

// 필드 기록(context)이다.
struct MapField {
    MapHost* host = nullptr;
    usize index = 0;
};

TypeId QualityType() noexcept {
    return GeneratedType<TextQuality>::Id();
}

// index 필드의 기본 상자 값을 채운다.
Result<void> FillDefault(MapHost& host, usize index, detail::ErasedMap& map) noexcept {
    map.SetShape(host.shapes[index]);
    map.Clear();
    if (index >= 4) {
        return Result<void>::Success(); // Offsets·Packs·Captions·Links·Marks는 비어 시작한다
    }

    detail::ErasedSlot key = map.MakeSlot();
    detail::ErasedSlot value = map.MakeSlot();
    switch (index) {
    case 0:
        key.bits = static_cast<uint64>(TextQuality::High);
        if (auto added = map.Set().Add(Move(key)); !added) {
            return Result<void>::Failure(added.Error());
        }

        return Result<void>::Success();
    case 1:
        if (auto assigned = key.text.TryAssign("a"); !assigned) {
            return assigned;
        }

        value.bits = 1;
        break;
    case 2: {
        key.bits = static_cast<uint64>(TextQuality::Low);
        auto memory = host.allocator->Allocate(host.inner.size, host.inner.alignment);
        if (!memory) {
            return Result<void>::Failure(memory.Error());
        }

        host.inner.construct(memory.Value(), *host.allocator);
        value.structure = memory.Value();
        value.inner = &host.inner;
        break;
    }
    default:
        key.bits = 3;
        value.bits = static_cast<uint64>(TextQuality::High);
        break;
    }

    if (auto added = map.Map().Insert(Move(key), Move(value)); !added) {
        return Result<void>::Failure(added.Error());
    }

    return Result<void>::Success();
}

Result<void> AttachMaps(const RuntimeExternalInstanceOps& self, ObjectHandle handle,
                        Object&) noexcept {
    MapHost& host = HostOf(self.context);
    if (host.count == MaxInstances) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto made = host.allocator->Allocate(sizeof(MapHost::Slot), alignof(MapHost::Slot));
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    auto* slot = ::new (made.Value()) MapHost::Slot(*host.allocator);
    slot->handle = handle;
    for (usize index = 0; index < FieldCount; ++index) {
        if (auto filled = FillDefault(host, index, slot->maps[index]); !filled) {
            slot->~Slot();
            static_cast<void>(host.allocator->Deallocate(slot));
            return filled;
        }
    }

    host.slots[host.count++] = slot;
    return Result<void>::Success();
}

void ReleaseMaps(const RuntimeExternalInstanceOps& self, ObjectHandle handle) noexcept {
    MapHost& host = HostOf(self.context);
    for (usize index = 0; index < host.count; ++index) {
        if (host.slots[index]->handle == handle) {
            MapHost::Slot* slot = host.slots[index];
            host.slots[index] = host.slots[host.count - 1];
            --host.count;
            slot->~Slot();
            static_cast<void>(host.allocator->Deallocate(slot));
            return;
        }
    }
}

Result<void> LoadMap(const RuntimeExternalFieldOps& self, const ExternalFieldTarget& target,
                     void* box) noexcept {
    const MapField& field = *static_cast<const MapField*>(self.context);
    MapHost& host = *field.host;
    const RuntimeValueOps& ops = detail::ErasedMapValueOps();
    if (target.registry == nullptr && target.construction == nullptr) {
        detail::ErasedMap defaults(*host.allocator);
        if (auto filled = FillDefault(host, field.index, defaults); !filled) {
            return filled;
        }

        return ops.copy(box, &defaults, *host.allocator);
    }

    MapHost::Slot* slot = host.Find(target.handle);
    if (slot == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return ops.copy(box, &slot->maps[field.index], *host.allocator);
}

struct PreparedMap {
    MapHost::Slot* target = nullptr;
    detail::ErasedMap* pending = nullptr;
};

Result<void> PrepareMap(const RuntimeExternalFieldOps& self, const ExternalFieldTarget& target,
                        void* box, PreparedExternalStore& prepared) noexcept {
    const MapField& field = *static_cast<const MapField*>(self.context);
    MapHost& host = *field.host;
    MapHost::Slot* slot = host.Find(target.handle);
    if (slot == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto memory = host.allocator->Allocate(sizeof(detail::ErasedMap), alignof(detail::ErasedMap));
    if (!memory) {
        return Result<void>::Failure(memory.Error());
    }

    auto* pending = ::new (memory.Value()) detail::ErasedMap(*host.allocator);
    if (auto copied = detail::ErasedMapValueOps().copy(pending, box, *host.allocator); !copied) {
        pending->~ErasedMap();
        static_cast<void>(host.allocator->Deallocate(pending));
        return copied;
    }

    PreparedMap ready{slot, pending};
    platform::MemoryCopy(prepared.bytes, &ready, sizeof(ready));
    return Result<void>::Success();
}

void CommitMap(const RuntimeExternalFieldOps& self, PreparedExternalStore& prepared) noexcept {
    const MapField& field = *static_cast<const MapField*>(self.context);
    PreparedMap ready;
    platform::MemoryCopy(&ready, prepared.bytes, sizeof(ready));
    ready.target->maps[field.index].Swap(*ready.pending);
}

void DiscardMap(const RuntimeExternalFieldOps& self, PreparedExternalStore& prepared) noexcept {
    const MapField& field = *static_cast<const MapField*>(self.context);
    PreparedMap ready;
    platform::MemoryCopy(&ready, prepared.bytes, sizeof(ready));
    ready.pending->~ErasedMap();
    static_cast<void>(field.host->allocator->Deallocate(ready.pending));
}

struct MapWorld {
    explicit MapWorld(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), host(allocator) {
    }

    // broken이 0이 아니면 그 칸의 함수표 표지를 틀리게 해 등록 거부를 본다(1: Map enum 키 표지
    // 없음, 2: struct 값 inner 없음, 3: Set enum 원소 표지 없음).
    Result<TypeRegistrationToken> Register(uint32 broken = 0) noexcept {
        auto lease = types.AcquireValueType(GeneratedType<AssignInner>::Id(), TypeKind::Struct);
        if (!lease) {
            return Result<TypeRegistrationToken>::Failure(lease.Error());
        }

        host.structType = Move(lease.Value());
        detail::StructValueOps(host.structType, host.inner);
        host.slot = RuntimeParameterOps{};
        host.slot.value = &detail::ErasedMapValueOps();
        const TypeId inner = GeneratedType<AssignInner>::Id();
        // Tags: Set<TextQuality>, Scores: Map<String, int32>, Layers: Map<TextQuality,
        // AssignInner>, Ranks: Map<uint8, TextQuality>.
        host.shapes[0] = {true, {ValueKind::Enum, QualityType()}, {}, nullptr};
        host.shapes[1] = {
            false, {ValueKind::Utf8String, TypeId{}}, {ValueKind::Int32, TypeId{}}, nullptr};
        host.shapes[2] = {
            false, {ValueKind::Enum, QualityType()}, {ValueKind::Struct, inner}, &host.inner};
        host.shapes[3] = {
            false, {ValueKind::UInt8, TypeId{}}, {ValueKind::Enum, QualityType()}, nullptr};
        // Offsets: Map<int8, float64>(음수 키 부호 확장), Packs: Map<Soft, String>(asset·경로 키).
        host.shapes[4] = {
            false, {ValueKind::Int8, TypeId{}}, {ValueKind::Float64, TypeId{}}, nullptr};
        host.shapes[5] = {false,
                          {ValueKind::SoftObjectReference, TypeId{}},
                          {ValueKind::Utf8String, TypeId{}},
                          nullptr};
        // Captions: Map<int32, Text>(Text 값 칸 — 28절 XF9b).
        host.shapes[6] = {
            false, {ValueKind::Int32, TypeId{}}, {ValueKind::Text, TypeId{}}, nullptr};
        // Links: Map<Guid, Guid>, Marks: Set<Guid>(Guid 칸 — 31절 XF10f).
        host.shapes[7] = {false, {ValueKind::Guid, TypeId{}}, {ValueKind::Guid, TypeId{}}, nullptr};
        host.shapes[8] = {true, {ValueKind::Guid, TypeId{}}, {}, nullptr};
        const Guid ids[FieldCount] = {TagsId,  ScoresId,   LayersId, RanksId, OffsetsId,
                                      PacksId, CaptionsId, LinksId,  MarksId};
        const char* names[FieldCount] = {"Tags",  "Scores",   "Layers", "Ranks", "Offsets",
                                         "Packs", "Captions", "Links",  "Marks"};
        const usize lengths[FieldCount] = {4, 6, 6, 5, 7, 5, 8, 5, 5};
        for (usize index = 0; index < FieldCount; ++index) {
            const detail::ErasedMapShape& shape = host.shapes[index];
            contexts[index] = MapField{&host, index};
            const bool dropInner = broken == 2 && index == 2;
            ops[index] = detail::MakeErasedMapExternalFieldOps(
                host.slot, dropInner ? nullptr : shape.valueInner);
            ops[index].context = &contexts[index];
            ops[index].load = &LoadMap;
            ops[index].prepareStore = &PrepareMap;
            ops[index].commitStore = &CommitMap;
            ops[index].discardStore = &DiscardMap;
            fields[index] = FieldSchema{};
            fields[index].id = ids[index];
            fields[index].name = {names[index], lengths[index]};
            fields[index].value = {shape.set ? ValueKind::Set : ValueKind::Map, TypeId{}};
            fields[index].key = shape.set ? ValueType{} : shape.key;
            fields[index].element = shape.set ? shape.key : shape.value;
            fields[index].maxElements = MaxArrayElements;
            fieldOps[index] = RuntimeFieldOps{};
            fieldOps[index].fieldId = ids[index];
            fieldOps[index].external = &ops[index];
            const ValueType& element = fields[index].element;
            if (element.kind == ValueKind::Enum && !(broken == 3 && index == 0)) {
                fieldOps[index].valueNativeType = detail::ErasedValueNativeType();
            } else if (element.kind == ValueKind::Struct) {
                fieldOps[index].valueNativeType = host.inner.nativeType;
            }

            if (fields[index].key.kind == ValueKind::Enum && !(broken == 1 && index == 2)) {
                fieldOps[index].keyNativeType = detail::ErasedValueNativeType();
            }
        }

        auto runtime = MakeRuntimeTypeOps<Mapped>();
        runtime.fields = fieldOps;
        runtime.completeFieldLayout = true;
        runtime.generatedFieldCodecs = true;
        runtime.externalInstance.context = &host;
        runtime.externalInstance.attach = &AttachMaps;
        runtime.externalInstance.release = &ReleaseMaps;
        return types.Register({MappedType, 1, fields, {"Mapped", 6}}, Move(runtime));
    }

    TypeRegistry types;
    ModuleRegistration registration;
    MapHost host;
    MapField contexts[FieldCount];
    RuntimeExternalFieldOps ops[FieldCount];
    FieldSchema fields[FieldCount];
    RuntimeFieldOps fieldOps[FieldCount];
};

// key 단계 경로다(binary 키 — wire는 키가 산다).
struct KeyPath {
    explicit KeyPath(Allocator& allocator) noexcept : wire(allocator) {
    }

    PropertyPath Make(Guid field, const PathKeyValue& value) noexcept {
        wire.Clear();
        if (!AppendPathKey(value, wire)) {
            platform::Fatal("test path key encoding failed");
        }

        steps[0] = PathStep{field, 0, PathSelector::Key};
        keys[0] = PathKey{value.kind, wire.View()};
        return PropertyPath{Span<const PathStep>(steps, 1), Span<const PathKey>(keys, 1)};
    }

    // field[key].member 경로다.
    PropertyPath Member(Guid field, const PathKeyValue& value, Guid member) noexcept {
        Make(field, value);
        steps[1] = PathStep{member};
        return PropertyPath{Span<const PathStep>(steps, 2), Span<const PathKey>(keys, 1)};
    }

    Array<uint8> wire;
    PathStep steps[2] = {};
    PathKey keys[1] = {};
};

PathKeyValue QualityKey(TextQuality value) noexcept {
    PathKeyValue key;
    key.kind = ValueKind::Enum;
    key.signedInteger = static_cast<int64>(value);
    return key;
}

PathKeyValue TextKey(StringView text) noexcept {
    PathKeyValue key;
    key.kind = ValueKind::Utf8String;
    key.text = text;
    return key;
}

PathKeyValue SignedKey(int8 value) noexcept {
    PathKeyValue key;
    key.kind = ValueKind::Int8;
    key.signedInteger = value;
    return key;
}

PathKeyValue SoftKey(Guid asset, StringView path) noexcept {
    PathKeyValue key;
    key.kind = ValueKind::SoftObjectReference;
    key.guid = asset;
    key.text = path;
    return key;
}

PathKeyValue GuidKey(Guid value) noexcept {
    PathKeyValue key;
    key.kind = ValueKind::Guid;
    key.guid = value;
    return key;
}

FieldValue GuidValue(Allocator& allocator, Guid value) noexcept {
    FieldValue out(allocator);
    out.kind = ValueKind::Guid;
    out.guid = value;
    return out;
}

PathKeyValue NumberKey(int32 value) noexcept {
    PathKeyValue key;
    key.kind = ValueKind::Int32;
    key.signedInteger = value;
    return key;
}

FieldValue TextValue(Allocator& allocator, Text text) noexcept {
    FieldValue out(allocator);
    out.kind = ValueKind::Text;
    out.text = Move(text);
    return out;
}

PathKeyValue SmallKey(uint8 value) noexcept {
    PathKeyValue key;
    key.kind = ValueKind::UInt8;
    key.unsignedInteger = value;
    return key;
}

PropertyPath Top(PathStep& step, Guid field) noexcept {
    step = PathStep{field};
    return PropertyPath{Span<const PathStep>(&step, 1)};
}

Guid MemberId(TypeRegistry& types, TypeId type, StringView name) noexcept {
    auto lease = types.AcquireValueType(type, TypeKind::Struct);
    if (!lease) {
        return Guid{};
    }

    for (const FieldSchema& entry : lease.Value().Schema().fields) {
        if (StringView(entry.name.Data(), entry.name.Size()) == name) {
            return entry.id;
        }
    }

    return Guid{};
}

FieldValue IntValue(Allocator& allocator, ValueKind kind, int64 value) noexcept {
    FieldValue out(allocator);
    out.kind = kind;
    out.signedInteger = value;
    return out;
}

} // namespace

// 형식 지움 Set·Map: 등록 규칙, 키 연산, 단일 값·struct 값 Map, 그래프 왕복, 레코드.
TEST(ErasedExternalMap_SetAndMapFields) {
    SystemAllocator allocator;
    {
        MapWorld world(allocator);
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(world.registration));
        // 표지·inner 조합이 상자 형식과 맞지 않으면 거부한다.
        CHECK(world.Register(1).Error() == ErrorCode::InvalidArgument);
        CHECK(world.Register(2).Error() == ErrorCode::InvalidArgument);
        CHECK(world.Register(3).Error() == ErrorCode::InvalidArgument);
        auto registered = world.Register();
        REQUIRE(registered);
        const Guid value = MemberId(world.types, GeneratedType<AssignInner>::Id(), "value");
        {
            ObjectRegistry registry(allocator, world.types, {0x584666, 1});
            const ObjectAccessContext access = registry.OwnerAccess();
            {
                auto lease = world.types.Acquire(MappedType);
                REQUIRE(lease);
                auto status = ClassifyClassDefaults(lease.Value(), allocator);
                REQUIRE(status);
                CHECK(status.Value().availability == ClassDefaultsAvailability::Present);
            }

            {
                auto object = registry.NewObject<Mapped>(access, MappedType);
                REQUIRE(object);
                const ObjectHandle handle = object.Value().Handle();
                MapHost::Slot* slot = world.host.Find(handle);
                REQUIRE(slot);
                KeyPath path(allocator);
                PathStep top;
                FieldValue read(allocator);
                const auto contains = [&](Guid field, const PathKeyValue& key) noexcept {
                    auto found = PathContains(registry, access, handle, path.Make(field, key));
                    CHECK(found);
                    return found && found.Value();
                };

                // enum Set: Contains·InsertKey(있는 키 0)·EraseKey(removed)·미선언 키 거부.
                CHECK(contains(TagsId, QualityKey(TextQuality::High)));
                CHECK(!contains(TagsId, QualityKey(TextQuality::Low)));
                auto again = PathInsertKey(registry, access, handle,
                                           path.Make(TagsId, QualityKey(TextQuality::High)));
                REQUIRE(again);
                CHECK(!again.Value());
                auto inserted = PathInsertKey(registry, access, handle,
                                              path.Make(TagsId, QualityKey(TextQuality::Low)));
                REQUIRE(inserted);
                CHECK(inserted.Value());
                CHECK(slot->maps[0].Count() == 2);
                PathKeyValue undeclared = QualityKey(TextQuality::Low);
                undeclared.signedInteger = 77;
                CHECK(!PathInsertKey(registry, access, handle, path.Make(TagsId, undeclared)));
                FieldValue removed(allocator);
                REQUIRE(PathEraseKey(registry, access, handle,
                                     path.Make(TagsId, QualityKey(TextQuality::High)), &removed));
                CHECK(removed.kind == ValueKind::Enum &&
                      removed.signedInteger == static_cast<int64>(TextQuality::High));
                // 지운 뒤 다시 넣은 키는 끝으로 간다(넣은 순서).
                REQUIRE(PathInsertKey(registry, access, handle,
                                      path.Make(TagsId, QualityKey(TextQuality::High))));
                Array<FieldValue> keys(allocator);
                REQUIRE(PathReadKeys(registry, access, handle, Top(top, TagsId), keys));
                REQUIRE(keys.Size() == 2);
                CHECK(keys[0].signedInteger == static_cast<int64>(TextQuality::Low));
                CHECK(keys[1].signedInteger == static_cast<int64>(TextQuality::High));

                // String → int32 Map: 값 읽기, 있는 키 쓰기(previous), 없는 키 쓰기(넣기 —
                // previous present = false), 단일 값 Map의 InsertKey 거부.
                REQUIRE(
                    PathRead(registry, access, handle, path.Make(ScoresId, TextKey("a")), read));
                CHECK(read.kind == ValueKind::Int32 && read.signedInteger == 1);
                FieldValue previous(allocator);
                REQUIRE(PathWrite(registry, access, handle, path.Make(ScoresId, TextKey("a")),
                                  IntValue(allocator, ValueKind::Int32, 5), &previous));
                CHECK(previous.signedInteger == 1);
                REQUIRE(PathWrite(registry, access, handle, path.Make(ScoresId, TextKey("bb")),
                                  IntValue(allocator, ValueKind::Int32, 7), &previous));
                CHECK(!previous.present);
                CHECK(slot->maps[1].Count() == 2);
                CHECK(
                    !PathRead(registry, access, handle, path.Make(ScoresId, TextKey("zz")), read));
                CHECK(!PathInsertKey(registry, access, handle, path.Make(ScoresId, TextKey("cc"))));
                auto length = PathCount(registry, access, handle, Top(top, ScoresId));
                REQUIRE(length);
                CHECK(length.Value() == 2);

                // enum → struct Map: 멤버 쓰기, 새 키 기본 값 넣기, 있는 키 InsertKey는 기본 값으로
                // 교체.
                REQUIRE(PathWrite(registry, access, handle,
                                  path.Member(LayersId, QualityKey(TextQuality::Low), value),
                                  IntValue(allocator, ValueKind::Int32, 9)));
                REQUIRE(PathRead(registry, access, handle,
                                 path.Member(LayersId, QualityKey(TextQuality::Low), value), read));
                CHECK(read.signedInteger == 9);
                inserted = PathInsertKey(registry, access, handle,
                                         path.Make(LayersId, QualityKey(TextQuality::High)));
                REQUIRE(inserted);
                CHECK(inserted.Value());
                REQUIRE(PathWrite(registry, access, handle,
                                  path.Member(LayersId, QualityKey(TextQuality::High), value),
                                  IntValue(allocator, ValueKind::Int32, 4)));

                // uint8 → enum Map: 값 쓰기·읽기.
                FieldValue low(allocator);
                low.kind = ValueKind::Enum;
                low.type = QualityType();
                low.signedInteger = static_cast<int64>(TextQuality::Low);
                REQUIRE(PathWrite(registry, access, handle, path.Make(RanksId, SmallKey(3)), low));
                REQUIRE(PathRead(registry, access, handle, path.Make(RanksId, SmallKey(3)), read));
                CHECK(read.kind == ValueKind::Enum &&
                      read.signedInteger == static_cast<int64>(TextQuality::Low));

                // 정규형 교차(경로로 넣은 키를 저장·로드한 상자에서 찾는다): 음수 int8 키(부호
                // 확장), Soft 키(asset만·경로 있는 것은 다른 키).
                FieldValue real(allocator);
                real.kind = ValueKind::Float64;
                real.float64 = 2.5;
                REQUIRE(
                    PathWrite(registry, access, handle, path.Make(OffsetsId, SignedKey(-3)), real));
                real.float64 = -0.5;
                REQUIRE(
                    PathWrite(registry, access, handle, path.Make(OffsetsId, SignedKey(-3)), real));
                CHECK(slot->maps[4].Count() == 1);
                CHECK(slot->maps[4].Map().begin()->key.bits == static_cast<uint64>(int64{-3}));
                FieldValue word(allocator);
                word.kind = ValueKind::Utf8String;
                REQUIRE(word.string.TryAssign("whole"));
                REQUIRE(PathWrite(registry, access, handle,
                                  path.Make(PacksId, SoftKey(Guid{0x55, 0x66}, {})), word));
                REQUIRE(word.string.TryAssign("part"));
                REQUIRE(PathWrite(registry, access, handle,
                                  path.Make(PacksId, SoftKey(Guid{0x55, 0x66}, "Sub")), word));
                CHECK(slot->maps[5].Count() == 2);

                // int32 → Text Map(28절 XF9b): 없는 키 쓰기(previous present = false), 있는 키
                // 교체(previous는 옛 Text), 읽기, EraseKey removed, 빈 Text 값.
                const Text first = Text::FromValue("first");
                auto localized = Text::Localized(CaptionTextId, CaptionRevision, "Hello");
                REQUIRE(localized);
                REQUIRE(PathWrite(registry, access, handle, path.Make(CaptionsId, NumberKey(1)),
                                  TextValue(allocator, first.Clone()), &previous));
                CHECK(!previous.present);
                REQUIRE(PathWrite(registry, access, handle, path.Make(CaptionsId, NumberKey(1)),
                                  TextValue(allocator, localized.Value().Clone()), &previous));
                CHECK(previous.kind == ValueKind::Text && previous.text.IsIdentical(first));
                REQUIRE(
                    PathRead(registry, access, handle, path.Make(CaptionsId, NumberKey(1)), read));
                CHECK(read.kind == ValueKind::Text && read.text.IsIdentical(localized.Value()));
                REQUIRE(PathWrite(registry, access, handle, path.Make(CaptionsId, NumberKey(2)),
                                  TextValue(allocator, Text::FromValue("gone"))));
                REQUIRE(PathWrite(registry, access, handle, path.Make(CaptionsId, NumberKey(3)),
                                  TextValue(allocator, Text())));
                REQUIRE(PathEraseKey(registry, access, handle, path.Make(CaptionsId, NumberKey(2)),
                                     &removed));
                CHECK(removed.kind == ValueKind::Text &&
                      removed.text.IsIdentical(Text::FromValue("gone")));
                CHECK(slot->maps[6].Count() == 2);

                // Guid 키·값 Map과 Guid Set(31절 XF10f): 없는 키 쓰기, 읽기, 넣기·지우기.
                REQUIRE(PathWrite(registry, access, handle, path.Make(LinksId, GuidKey(FromMark)),
                                  GuidValue(allocator, ToMark), &previous));
                CHECK(!previous.present);
                REQUIRE(PathRead(registry, access, handle, path.Make(LinksId, GuidKey(FromMark)),
                                 read));
                CHECK(read.kind == ValueKind::Guid && read.guid == ToMark);
                auto marked =
                    PathInsertKey(registry, access, handle, path.Make(MarksId, GuidKey(FromMark)));
                REQUIRE(marked);
                CHECK(marked.Value());
                REQUIRE(
                    PathInsertKey(registry, access, handle, path.Make(MarksId, GuidKey(ToMark))));
                REQUIRE(PathEraseKey(registry, access, handle,
                                     path.Make(MarksId, GuidKey(FromMark)), &removed));
                CHECK(slot->maps[8].Count() == 1);
                CHECK(slot->maps[8].Set().begin()->guid == ToMark);

                // 그래프 왕복(순서 보존).
                auto bytes = SaveObjectGraph(allocator, registry, access, handle);
                REQUIRE(bytes);
                {
                    auto loaded = LoadObjectGraph(allocator, registry, world.types, access,
                                                  bytes.Value().View());
                    REQUIRE(loaded);
                    const ObjectHandle copy = loaded.Value().Handle();
                    REQUIRE(PathReadKeys(registry, access, copy, Top(top, TagsId), keys));
                    REQUIRE(keys.Size() == 2);
                    CHECK(keys[0].signedInteger == static_cast<int64>(TextQuality::Low));
                    REQUIRE(PathReadKeys(registry, access, copy, Top(top, ScoresId), keys));
                    REQUIRE(keys.Size() == 2);
                    CHECK(keys[1].string.View() == StringView("bb"));
                    REQUIRE(
                        PathRead(registry, access, copy, path.Make(ScoresId, TextKey("a")), read));
                    CHECK(read.signedInteger == 5);
                    REQUIRE(PathRead(registry, access, copy,
                                     path.Member(LayersId, QualityKey(TextQuality::High), value),
                                     read));
                    CHECK(read.signedInteger == 4);
                    REQUIRE(
                        PathRead(registry, access, copy, path.Make(RanksId, SmallKey(3)), read));
                    CHECK(read.signedInteger == static_cast<int64>(TextQuality::Low));
                    REQUIRE(PathRead(registry, access, copy, path.Make(OffsetsId, SignedKey(-3)),
                                     read));
                    CHECK(read.float64 == -0.5);
                    REQUIRE(PathRead(registry, access, copy,
                                     path.Make(PacksId, SoftKey(Guid{0x55, 0x66}, "Sub")), read));
                    CHECK(read.string.View() == StringView("part"));
                    REQUIRE(PathRead(registry, access, copy,
                                     path.Make(PacksId, SoftKey(Guid{0x55, 0x66}, {})), read));
                    CHECK(read.string.View() == StringView("whole"));
                    // Text 값은 형태(Localized id·판·원문, 빈 값)가 그대로다.
                    REQUIRE(PathReadKeys(registry, access, copy, Top(top, CaptionsId), keys));
                    REQUIRE(keys.Size() == 2);
                    CHECK(keys[0].signedInteger == 1 && keys[1].signedInteger == 3);
                    REQUIRE(PathRead(registry, access, copy, path.Make(CaptionsId, NumberKey(1)),
                                     read));
                    CHECK(read.text.IsIdentical(localized.Value()));
                    TextPersistentView form;
                    REQUIRE(read.text.TryGetPersistentForm(form));
                    CHECK(form.form == TextPersistentForm::Localized && form.id == CaptionTextId &&
                          form.sourceRevision == CaptionRevision);
                    REQUIRE(PathRead(registry, access, copy, path.Make(CaptionsId, NumberKey(3)),
                                     read));
                    CHECK(read.kind == ValueKind::Text && read.text.IsEmpty());
                    // Guid 키·값과 원소가 그대로다.
                    REQUIRE(PathRead(registry, access, copy, path.Make(LinksId, GuidKey(FromMark)),
                                     read));
                    CHECK(read.guid == ToMark);
                    REQUIRE(PathReadKeys(registry, access, copy, Top(top, MarksId), keys));
                    REQUIRE(keys.Size() == 1);
                    CHECK(keys[0].kind == ValueKind::Guid && keys[0].guid == ToMark);
                }

                // 있는 struct 값 키의 InsertKey는 기본 값으로 바꾼다(자리 유지 — 결과 0).
                auto replaced = PathInsertKey(registry, access, handle,
                                              path.Make(LayersId, QualityKey(TextQuality::Low)));
                REQUIRE(replaced);
                CHECK(!replaced.Value());
                REQUIRE(PathRead(registry, access, handle,
                                 path.Member(LayersId, QualityKey(TextQuality::Low), value), read));
                CHECK(read.signedInteger == 0);

                // 비우기(형식은 둔다).
                REQUIRE(PathClear(registry, access, handle, Top(top, LayersId)));
                CHECK(slot->maps[2].Count() == 0);
                CHECK(slot->maps[2].HasShape());
            }

            REQUIRE(registry.Shutdown(access));
        }

        CHECK(world.types.Unregister(registered.Value()));
        world.host.structType = TypeLease{};
        CHECK(world.registration.Unregister());
        CHECK(world.types.Shutdown());
    }
}

} // namespace erased_external_map_tests_file
