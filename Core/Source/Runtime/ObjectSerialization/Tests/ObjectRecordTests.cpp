#include <ReflectionTestFixtures/ClassDefaultsFixture.generated.h>
#include <ReflectionTestFixtures/EventFixture.generated.h>
#include <ReflectionTestFixtures/SubobjectFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Base/Compiler.h>
#include <Object/ModuleRegistration.h>
#include <Object/OverrideSet.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Serialization/OptionalWire.h>
#include <Serialization/RecordList.h>
#include <Serialization/ValueArray.h>

#include "MapTestSupport.h"

// 프리팹 override 수집의 읽기 기반 시험이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.4절 PF4a1):
// 객체 하나의 전부 저장 Record(EncodeObjectRecord — 참조 번호 콜백·건너뛸 필드), 그래프 본문 노드
// Record와 같은 byte, Record 단위 조회(FindRecordUnit)·Set/Map 항목 자르기(ReadKeyedEntries),
// struct Guid 멤버 다시 쓰기(RewriteRecordGuids — 모든 중첩 위치), 노드 기준
// Record(AcquireNodeBaseline), override 단위 열거(ForEachOverrideUnit).
using namespace rocks;
using reflection_fixture::DefaultsHolder;
using reflection_fixture::EventPublisher;
using reflection_fixture::SubobjectOwner;
using reflection_fixture::SubobjectPart;
using reflection_fixture::SubobjectScenePart;

namespace object_record_tests_file {

using namespace rocks::test::map;

namespace {

constexpr uint32 Wire(WireType type) noexcept {
    return static_cast<uint32>(type);
}

// 값을 돌려주는 도우미 안의 확인이다(REQUIRE는 값 없이 return해 쓸 수 없다 — 실패하면 시험 중단).
template <class Value>
void MustAt(const Value& value, int line) noexcept {
    if (!value) {
        char text[] = "object record test setup failed at line 00000";
        for (int at = 0; at < 5; ++at) {
            text[sizeof(text) - 2 - at] = static_cast<char>('0' + line % 10);
            line /= 10;
        }

        platform::Fatal(text);
    }
}

#define Must(value) MustAt((value), __LINE__)

// 참조 번호 표다(handle → 번호, 못 찾으면 NotFound). 콜백 호출 수와 weak 호출 수를 센다.
struct Numbers {
    explicit Numbers(Allocator& allocator) noexcept : handles(allocator) {
    }

    Array<ObjectHandle> handles;
    usize calls = 0;
    usize weakCalls = 0;
};

Result<uint32> NumberOf(ObjectHandle target, bool weak, void* user) noexcept {
    auto& numbers = *static_cast<Numbers*>(user);
    ++numbers.calls;
    numbers.weakCalls += weak ? 1 : 0;
    for (usize index = 0; index < numbers.handles.Size(); ++index) {
        if (numbers.handles[index] == target) {
            return Result<uint32>::Success(static_cast<uint32>(index + 1));
        }
    }

    return Result<uint32>::Failure(ErrorCode::NotFound);
}

ObjectRecordReferences ReferencesOf(Numbers& numbers) noexcept {
    ObjectRecordReferences references;
    references.number = NumberOf;
    references.user = &numbers;
    return references;
}

uint32 U32At(Span<const uint8> payload) noexcept {
    Must(payload.Size() == sizeof(uint32));
    return uint32{payload[0]} | (uint32{payload[1]} << 8) | (uint32{payload[2]} << 16) |
           (uint32{payload[3]} << 24);
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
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

const FieldSchema& OwnerField(StringView name) noexcept {
    return SchemaField(TypeOf<SubobjectOwner>(), name);
}

// 소유 객체 fixture다(선언 subobject 셋 + 실행 중 더한 부품 하나).
struct OwnerFixture {
    explicit OwnerFixture(Allocator& allocator) noexcept
        : types(allocator), registry(allocator, types, {0x4f524543, 1}) {
    }

    ~OwnerFixture() {
        owner = RootRef<Object>();
        CHECK(registry.Shutdown(registry.OwnerAccess()));
    }

    bool Start() noexcept {
        return GeneratedType<SubobjectPart>::Register(types) &&
               GeneratedType<SubobjectScenePart>::Register(types) &&
               GeneratedType<SubobjectOwner>::Register(types);
    }

    bool MakeOwner() noexcept {
        const ObjectAccessContext access = registry.OwnerAccess();
        ConstructionContext transaction(registry, access);
        auto created = transaction.Create<SubobjectOwner>(TypeIdOf<SubobjectOwner>());
        if (!created || !transaction.CreateDeclaredSubobjects(created.Value(), declared)) {
            transaction.Rollback();
            return false;
        }

        auto committed = transaction.Commit();
        if (!committed) {
            return false;
        }

        owner = Move(committed.Value());
        auto made = registry.NewObject<SubobjectPart>(access, TypeIdOf<SubobjectPart>(),
                                                      owner.Handle(), "extra");
        if (!made) {
            return false;
        }

        extra = made.Value().Handle();
        auto view = registry.ResolveForWrite<SubobjectOwner>(access, owner.Handle());
        return view && registry.AddReference(access, owner.Handle(),
                                             view.Value().Get().Value()->parts, extra);
    }

    TypeRegistry types;
    ObjectRegistry registry;
    RootRef<Object> owner;
    ObjectHandle declared[MaxClassSubobjects]{};
    ObjectHandle extra{};
};

// 시험용 struct·바깥 Record 스키마다(RewriteRecordGuids는 스키마 등록 없이 wire만 본다).
constexpr Guid TargetStruct{0x5354525543540001ull, 1};
constexpr Guid OtherStruct{0x5354525543540002ull, 2};
constexpr Guid OuterSchema{0x4f55544552000001ull, 3};
constexpr Guid EntityMember{0x454e544954590001ull, 4};
constexpr Guid OtherMember{0x454e544954590002ull, 5};
constexpr Guid FromValue{0x46524f4d00000001ull, 6};
constexpr Guid ToValue{0x544f000000000001ull, 7};
// 바깥 Record 필드 ID다(필드 Record·Record 목록·Optional·Map·ValueArray·InstancedStruct·다른
// struct).
constexpr Guid FieldRecord{0x4649454c44000001ull, 1};
constexpr Guid FieldList{0x4649454c44000002ull, 2};
constexpr Guid FieldOptional{0x4649454c44000003ull, 3};
constexpr Guid FieldMap{0x4649454c44000004ull, 4};
constexpr Guid FieldArray{0x4649454c44000005ull, 5};
constexpr Guid FieldInstanced{0x4649454c44000006ull, 6};
constexpr Guid FieldOther{0x4649454c44000007ull, 7};
// 시험 Record들의 스키마 버전이다.
constexpr uint32 SchemaVersion = 1;
// 바깥 Record 필드 ID 더(Map 값 InstancedStruct·다른 struct 안 대상 struct·Text·Soft 형제)다.
constexpr Guid FieldInstancedMap{0x4649454c44000008ull, 8};
constexpr Guid FieldDeep{0x4649454c44000009ull, 9};
constexpr Guid FieldText{0x4649454c4400000aull, 10};
constexpr Guid FieldSoft{0x4649454c4400000bull, 11};
// 다른 struct 안에 대상 struct를 담는 멤버 ID다(깊이 2).
constexpr Guid DeepMember{0x4445455000000001ull, 12};
// 바꿀 값을 담는 위치 수(필드 Record 1·목록 2·Optional 1·Map 1·배열 1·InstancedStruct 1·Map 값
// InstancedStruct 1·깊이 2 struct 1)다.
constexpr usize RewrittenPositions = 9;
// Record 목록 payload의 count byte 수다(첫 항목 길이 u64가 그 뒤에 온다).
constexpr usize ListCountBytes = sizeof(uint32);

// schema Record 하나(member Guid 하나 + other Guid 하나)다.
Array<uint8> GuidRecord(Allocator& allocator, Guid schema, Guid value) noexcept {
    RecordBuilder builder(allocator, schema, SchemaVersion);
    ArchiveWriter member(allocator);
    Must(member.WriteGuid(value));
    Must(builder.AddField(EntityMember, WireType::Guid, member.View()));
    ArchiveWriter other(allocator);
    Must(other.WriteGuid(value));
    Must(builder.AddField(OtherMember, WireType::Guid, other.View()));
    auto built = builder.Build();
    Must(built);
    return Move(built.Value());
}

void WritePrefixed(ArchiveWriter& out, Span<const uint8> content) noexcept {
    Must(out.WriteU64(content.Size()));
    for (const uint8 value : content) {
        Must(out.WriteU8(value));
    }
}

// 모든 중첩 위치에 TargetStruct{FromValue}를 담고, 다른 struct에도 같은 값을 담은 바깥 Record다.
Array<uint8> NestedRecord(Allocator& allocator) noexcept {
    const Array<uint8> target = GuidRecord(allocator, TargetStruct, FromValue);
    const Array<uint8> other = GuidRecord(allocator, OtherStruct, FromValue);
    RecordBuilder builder(allocator, OuterSchema, SchemaVersion);
    Must(builder.AddField(FieldRecord, WireType::Record, target.View()));

    ArchiveWriter list(allocator);
    Must(list.WriteU32(2));
    WritePrefixed(list, target.View());
    WritePrefixed(list, target.View());
    Must(builder.AddField(FieldList, WireType::RecordList, list.View()));

    ArchiveWriter optional(allocator);
    Must(optional.WriteU8(1));
    Must(optional.WriteU32(Wire(WireType::Record)));
    for (const uint8 value : target) {
        Must(optional.WriteU8(value));
    }

    Must(builder.AddField(FieldOptional, WireType::Optional, optional.View()));

    ArchiveWriter map(allocator);
    Must(map.WriteU32(Wire(WireType::String)));
    Must(map.WriteU32(Wire(WireType::Record)));
    Must(map.WriteU32(1));
    Must(map.WriteString("key"));
    WritePrefixed(map, target.View());
    Must(builder.AddField(FieldMap, WireType::Map, map.View()));

    ArchiveWriter array(allocator);
    Must(array.WriteU32(Wire(WireType::InstancedStruct)));
    Must(array.WriteU32(2));
    WritePrefixed(array, target.View());
    WritePrefixed(array, {});
    Must(builder.AddField(FieldArray, WireType::ValueArray, array.View()));

    Must(builder.AddField(FieldInstanced, WireType::InstancedStruct, target.View()));
    Must(builder.AddField(FieldOther, WireType::Record, other.View()));

    ArchiveWriter instancedMap(allocator);
    Must(instancedMap.WriteU32(Wire(WireType::U32)));
    Must(instancedMap.WriteU32(Wire(WireType::InstancedStruct)));
    Must(instancedMap.WriteU32(1));
    Must(instancedMap.WriteU32(7));
    WritePrefixed(instancedMap, target.View());
    Must(builder.AddField(FieldInstancedMap, WireType::Map, instancedMap.View()));

    RecordBuilder deep(allocator, OtherStruct, SchemaVersion);
    Must(deep.AddField(DeepMember, WireType::Record, target.View()));
    auto deepBuilt = deep.Build();
    Must(deepBuilt);
    Must(builder.AddField(FieldDeep, WireType::Record, deepBuilt.Value().View()));

    ArchiveWriter text(allocator);
    Must(text.WriteU8(1));
    Must(text.WriteString("caption"));
    Must(builder.AddField(FieldText, WireType::Text, text.View()));
    ArchiveWriter soft(allocator);
    Must(soft.WriteGuid(FromValue));
    Must(soft.WriteString("/Game/Path"));
    Must(builder.AddField(FieldSoft, WireType::SoftObjectReference, soft.View()));
    auto built = builder.Build();
    Must(built);
    return Move(built.Value());
}

Result<Guid> MapFrom(Guid value, void*) noexcept {
    return Result<Guid>::Success(value == FromValue ? ToValue : value);
}

Result<Guid> FailMap(Guid, void*) noexcept {
    return Result<Guid>::Failure(ErrorCode::Busy);
}

// record 안 path 단위가 Guid value인지다.
bool UnitGuidIs(Allocator& allocator, Span<const uint8> record, Span<const Guid> path,
                Guid value) noexcept {
    RecordUnit unit;
    bool found = false;
    Must(FindRecordUnit(allocator, record, path, unit, found));
    Must(found);
    auto reader = ArchiveReader::Create(unit.payload);
    Must(reader);
    auto read = reader.Value().ReadGuid();
    Must(read);
    return read.Value() == value;
}

// 단위 하나를 모으는 콜백이다(사슬을 OverrideSet에 더한다).
Result<void> CollectUnit(Span<const Guid> unit, void* user) noexcept {
    return static_cast<OverrideSet*>(user)->Add(unit);
}

} // namespace

// 객체 하나의 전부 저장 Record: 참조는 콜백 번호(강한 참조 = 표 번호, null은 콜백 없음), 건너뛸
// 필드는 빠지고, 표 밖 대상의 콜백 실패는 encode 실패다. 같은 값이면 그래프 본문 노드 Record의 그
// 필드와 같은 byte다(ReadGraphNodeTable 항목 record — 참조 번호를 같은 표로 매기면).
TEST(ObjectRecord_ReferenceNumbersAndSkip) {
    SystemAllocator allocator;
    {
        OwnerFixture fixture(allocator);
        REQUIRE(fixture.Start());
        REQUIRE(fixture.MakeOwner());
        const ObjectAccessContext access = fixture.registry.OwnerAccess();
        // 그래프 저장 노드 순서와 같은 번호 표(그래프를 저장해 노드 목록을 그대로 쓴다).
        ObjectGraphSaveOptions save;
        save.writeNodeTable = true;
        save.externals = GraphExternalPolicy::Include;
        const ObjectHandle set[] = {fixture.owner.Handle()};
        auto graph = SaveObjectGraphSet(allocator, fixture.registry, access, set, save);
        REQUIRE(graph);
        Numbers numbers(allocator);
        for (const ObjectHandle node : graph.Value().Nodes()) {
            REQUIRE(numbers.handles.TryPushBack(node));
        }

        auto record = EncodeObjectRecord(allocator, fixture.registry, access,
                                         fixture.owner.Handle(), ReferencesOf(numbers));
        REQUIRE(record);
        CHECK(numbers.calls > 0);
        CHECK(numbers.weakCalls == 0);

        Array<GraphNodeTableEntry> entries(allocator);
        REQUIRE(ReadGraphNodeTable(allocator, graph.Value().Bytes(), {}, entries));
        REQUIRE(entries.Size() == numbers.handles.Size());
        // 노드 Record 범위는 입력 안이고 머리를 읽을 수 있다.
        for (const GraphNodeTableEntry& entry : entries) {
            CHECK(!entry.record.IsEmpty());
            CHECK(entry.record.Data() >= graph.Value().Bytes().Data());
            CHECK(ReadRecordHeader(entry.record));
        }

        // 기준 없는 그래프 저장(baseline None)이라 본문 노드 Record와 전부 저장 Record의 필드가
        // 같다.
        const char* const fields[] = {"parts", "root", "body", "arm", "plain"};
        for (const char* name : fields) {
            const Guid id = OwnerField(name).id;
            RecordUnit mine;
            RecordUnit graphUnit;
            bool found = false;
            bool graphFound = false;
            REQUIRE(FindRecordUnit(allocator, record.Value().View(), Span<const Guid>(&id, 1), mine,
                                   found));
            REQUIRE(FindRecordUnit(allocator, entries[0].record, Span<const Guid>(&id, 1),
                                   graphUnit, graphFound));
            REQUIRE(found && graphFound);
            CHECK(mine.wireType == graphUnit.wireType);
            CHECK(SameBytes(mine.payload, graphUnit.payload));
        }

        // 선언 subobject 필드(body)와 Root 필드(root — 생성이 body로 둔다)는 같은 표 번호다.
        const Guid body = OwnerField("body").id;
        RecordUnit unit;
        bool found = false;
        REQUIRE(FindRecordUnit(allocator, record.Value().View(), Span<const Guid>(&body, 1), unit,
                               found));
        REQUIRE(found && unit.wireType == Wire(WireType::U32));
        const uint32 bodyNumber = U32At(unit.payload);
        REQUIRE(bodyNumber != 0);
        CHECK(numbers.handles[bodyNumber - 1] == fixture.declared[0]);
        const Guid root = OwnerField("root").id;
        REQUIRE(FindRecordUnit(allocator, record.Value().View(), Span<const Guid>(&root, 1), unit,
                               found));
        REQUIRE(found);
        CHECK(U32At(unit.payload) == bodyNumber);

        // 건너뛸 필드(소유 목록)는 Record에 없다.
        const Guid parts = OwnerField("parts").id;
        ObjectRecordOptions options;
        options.skipFields = Span<const Guid>(&parts, 1);
        auto skipped = EncodeObjectRecord(allocator, fixture.registry, access,
                                          fixture.owner.Handle(), ReferencesOf(numbers), options);
        REQUIRE(skipped);
        REQUIRE(FindRecordUnit(allocator, skipped.Value().View(), Span<const Guid>(&parts, 1), unit,
                               found));
        CHECK(!found);

        // 표 밖 대상(extra를 표에서 뺀다)은 콜백 실패가 encode 실패다. 콜백 없음은 InvalidArgument.
        Numbers partial(allocator);
        for (const ObjectHandle node : numbers.handles) {
            if (!(node == fixture.extra)) {
                REQUIRE(partial.handles.TryPushBack(node));
            }
        }

        auto refused = EncodeObjectRecord(allocator, fixture.registry, access,
                                          fixture.owner.Handle(), ReferencesOf(partial));
        REQUIRE(!refused);
        CHECK(refused.Error() == ErrorCode::NotFound);
        ObjectRecordReferences none;
        auto missing =
            EncodeObjectRecord(allocator, fixture.registry, access, fixture.owner.Handle(), none);
        REQUIRE(!missing);
        CHECK(missing.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// weak 참조는 콜백에 weak로 오고, 죽은 weak 대상은 콜백 없이 0이다.
TEST(ObjectRecord_WeakReferenceNumbers) {
    SystemAllocator allocator;
    {
        OwnerFixture fixture(allocator);
        REQUIRE(fixture.Start());
        const ObjectAccessContext access = fixture.registry.OwnerAccess();
        auto parent =
            fixture.registry.NewObject<SubobjectScenePart>(access, TypeIdOf<SubobjectScenePart>());
        auto child =
            fixture.registry.NewObject<SubobjectScenePart>(access, TypeIdOf<SubobjectScenePart>());
        REQUIRE(parent && child);
        {
            auto view = fixture.registry.ResolveForWrite<SubobjectScenePart>(
                access, child.Value().Handle());
            REQUIRE(view);
            view.Value().Get().Value()->parent =
                WeakObjectRef<SubobjectScenePart>(parent.Value().Handle());
        }

        Numbers numbers(allocator);
        REQUIRE(numbers.handles.TryPushBack(parent.Value().Handle()));
        const Guid field = SchemaField(TypeOf<SubobjectScenePart>(), "parent").id;
        auto record = EncodeObjectRecord(allocator, fixture.registry, access,
                                         child.Value().Handle(), ReferencesOf(numbers));
        REQUIRE(record);
        CHECK(numbers.weakCalls == 1);
        RecordUnit unit;
        bool found = false;
        REQUIRE(FindRecordUnit(allocator, record.Value().View(), Span<const Guid>(&field, 1), unit,
                               found));
        REQUIRE(found);
        CHECK(U32At(unit.payload) == 1);

        // 대상을 없앤 뒤에는 콜백 없이 0이다.
        REQUIRE(fixture.registry.RequestDestroy(access, parent.Value().Handle()));
        numbers.calls = 0;
        auto again = EncodeObjectRecord(allocator, fixture.registry, access, child.Value().Handle(),
                                        ReferencesOf(numbers));
        REQUIRE(again);
        CHECK(numbers.calls == 0);
        REQUIRE(FindRecordUnit(allocator, again.Value().View(), Span<const Guid>(&field, 1), unit,
                               found));
        REQUIRE(found);
        CHECK(U32At(unit.payload) == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 바인딩 기록 읽기: RecordList가 아닌 wire는 InvalidArgument, 빈 목록은 항목 0개, 잘린 목록·바인딩
// 기록 schema가 아닌 항목은 CorruptData다(항목을 읽는 경우는 PrefabEditor 수집 Event 시험이 본다).
TEST(ObjectRecord_ReadEventBindingsRejectsMalformed) {
    SystemAllocator allocator;
    {
        Array<RecordEventBinding> bindings(allocator);
        const uint8 empty[] = {0, 0, 0, 0};
        auto wrongWire = ReadRecordEventBindings(allocator, static_cast<uint32>(WireType::U32),
                                                 Span<const uint8>(empty), bindings);
        REQUIRE(!wrongWire);
        CHECK(wrongWire.Error() == ErrorCode::InvalidArgument);
        REQUIRE(ReadRecordEventBindings(allocator, static_cast<uint32>(WireType::RecordList),
                                        Span<const uint8>(empty), bindings));
        CHECK(bindings.IsEmpty());
        // 항목 하나라면서 내용이 없다.
        const uint8 truncated[] = {1, 0, 0, 0};
        auto cut = ReadRecordEventBindings(allocator, static_cast<uint32>(WireType::RecordList),
                                           Span<const uint8>(truncated), bindings);
        REQUIRE(!cut);
        CHECK(cut.Error() == ErrorCode::CorruptData);
        // 남는 byte가 있는 빈 목록이다.
        const uint8 trailing[] = {0, 0, 0, 0, 7};
        auto extra = ReadRecordEventBindings(allocator, static_cast<uint32>(WireType::RecordList),
                                             Span<const uint8>(trailing), bindings);
        REQUIRE(!extra);
        CHECK(extra.Error() == ErrorCode::CorruptData);
        CHECK(bindings.IsEmpty());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 단위 조회: 최상위·struct 멤버(중첩 Record)를 찾고, 없는 단계는 found 거짓, 중간이 Record가 아니면
// TypeMismatch, 빈 경로 InvalidArgument. Set·Map payload는 삽입 순서 항목으로 잘리고(key byte =
// PathKey 정규형), struct 값 Map은 Unsupported, Set·Map이 아닌 wire는 InvalidArgument, 잘린
// payload는 CorruptData다.
TEST(ObjectRecord_FindNestedAndKeyedEntries) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry registry(allocator, types, {0x4f524543, 2});
        RootRef<MapHolder> holder = New(registry);
        Allocator& objects = registry.ObjectAllocator();
        With(registry, holder.Handle(), [&](MapHolder& value) noexcept {
            Put(value.counts, uint32{20}, int32{-2});
            Put(value.counts, uint32{10}, int32{-1});
            REQUIRE(value.words.Add(MakeString(objects, "beta")));
            REQUIRE(value.words.Add(MakeString(objects, "alpha")));
            REQUIRE(value.bag.words.Add(MakeString(objects, "inner")));
            MapPoint point(objects);
            point.x = 1;
            Put(value.points, MakeString(objects, "p"), Move(point));
        });

        Numbers numbers(allocator);
        auto record = EncodeObjectRecord(allocator, registry, registry.OwnerAccess(),
                                         holder.Handle(), ReferencesOf(numbers));
        REQUIRE(record);
        const Span<const uint8> bytes = record.Value().View();

        RecordUnit unit;
        bool found = false;
        const Guid counts = HolderField("counts");
        REQUIRE(FindRecordUnit(allocator, bytes, Span<const Guid>(&counts, 1), unit, found));
        REQUIRE(found && unit.wireType == Wire(WireType::Map));
        KeyedEntries entries(allocator);
        REQUIRE(ReadKeyedEntries(unit.wireType, unit.payload, entries));
        CHECK(entries.keyWire == Wire(WireType::U32));
        CHECK(entries.valueWire == Wire(WireType::I64));
        REQUIRE(entries.entries.Size() == 2);
        CHECK(U32At(entries.entries[0].key) == 20);
        CHECK(U32At(entries.entries[1].key) == 10);
        CHECK(entries.entries[0].value.Size() == sizeof(int64));

        const Guid words = HolderField("words");
        REQUIRE(FindRecordUnit(allocator, bytes, Span<const Guid>(&words, 1), unit, found));
        REQUIRE(found && unit.wireType == Wire(WireType::Set));
        REQUIRE(ReadKeyedEntries(unit.wireType, unit.payload, entries));
        CHECK(entries.keyWire == Wire(WireType::String) && entries.valueWire == 0);
        REQUIRE(entries.entries.Size() == 2);
        CHECK(entries.entries[0].key.Size() == sizeof(uint64) + 4);
        CHECK(entries.entries[0].value.IsEmpty());

        // struct 멤버(bag.words)는 중첩 Record 안이다.
        const Guid nested[] = {HolderField("bag"), SchemaField(TypeOf<MapBag>(), "words").id};
        REQUIRE(FindRecordUnit(allocator, bytes, nested, unit, found));
        REQUIRE(found && unit.wireType == Wire(WireType::Set));
        REQUIRE(ReadKeyedEntries(unit.wireType, unit.payload, entries));
        CHECK(entries.entries.Size() == 1);

        // 없는 단계는 found 거짓(최상위·멤버), 중간이 Record가 아니면 TypeMismatch.
        const Guid unknown{0x554e4b4e4f574e00ull, 1};
        REQUIRE(FindRecordUnit(allocator, bytes, Span<const Guid>(&unknown, 1), unit, found));
        CHECK(!found);
        const Guid missingMember[] = {HolderField("bag"), unknown};
        REQUIRE(FindRecordUnit(allocator, bytes, missingMember, unit, found));
        CHECK(!found);
        const Guid throughMap[] = {counts, unknown};
        auto mismatch = FindRecordUnit(allocator, bytes, throughMap, unit, found);
        REQUIRE(!mismatch);
        CHECK(mismatch.Error() == ErrorCode::TypeMismatch);
        auto empty = FindRecordUnit(allocator, bytes, {}, unit, found);
        REQUIRE(!empty);
        CHECK(empty.Error() == ErrorCode::InvalidArgument);

        // struct 값 Map은 key 단위가 아니다.
        const Guid points = HolderField("points");
        REQUIRE(FindRecordUnit(allocator, bytes, Span<const Guid>(&points, 1), unit, found));
        REQUIRE(found);
        auto unsupported = ReadKeyedEntries(unit.wireType, unit.payload, entries);
        REQUIRE(!unsupported);
        CHECK(unsupported.Error() == ErrorCode::Unsupported);
        CHECK(entries.entries.IsEmpty());

        // Set·Map이 아닌 wire, 잘린 payload.
        auto wrongWire = ReadKeyedEntries(Wire(WireType::U32), unit.payload, entries);
        REQUIRE(!wrongWire);
        CHECK(wrongWire.Error() == ErrorCode::InvalidArgument);
        REQUIRE(FindRecordUnit(allocator, bytes, Span<const Guid>(&counts, 1), unit, found));
        auto truncated = ReadKeyedEntries(
            unit.wireType, Span<const uint8>(unit.payload.Data(), unit.payload.Size() - 1),
            entries);
        REQUIRE(!truncated);
        CHECK(truncated.Error() == ErrorCode::CorruptData);
        CHECK(entries.entries.IsEmpty());
        holder = RootRef<MapHolder>();
        CHECK(registry.Shutdown(registry.OwnerAccess()));
    }

    CHECK(types.Shutdown());
}

// 단위 색인(13.7.1절): 한 번 연 Record에서 단위를 여러 번 찾고, 같은 중첩 Record의 형제 멤버는 연
// reader를 다시 쓴다(연 수로 확인). 결과는 FindRecordUnit과 같다. 빈 record는 "모두 없음", Open
// 전 찾기는 InvalidArgument다(FindRecordUnit의 빈 byte는 CorruptData).
TEST(RecordUnitIndex_ReusesOpenedReaders) {
    SystemAllocator allocator;
    {
        const Array<uint8> record = NestedRecord(allocator);
        RecordUnitIndex index(allocator);
        RecordUnit unit;
        bool found = false;
        const Guid first[] = {FieldRecord, EntityMember};
        CHECK(index.Find(first, unit, found).Error() == ErrorCode::InvalidArgument);
        REQUIRE(index.Open(record.View()));
        CHECK(index.OpenedReaders() == 1);
        const Guid sibling[] = {FieldRecord, OtherMember};
        const Guid deep[] = {FieldDeep, DeepMember, EntityMember};
        const Guid missing[] = {FieldRecord, FieldSoft};
        const Span<const Guid> paths[] = {first, sibling, deep, first};
        const usize opened[] = {2, 2, 4, 5};
        for (usize step = 0; step < 4; ++step) {
            REQUIRE(index.Find(paths[step], unit, found));
            CHECK(found);
            CHECK(index.OpenedReaders() == opened[step]);
            RecordUnit expected;
            bool expectedFound = false;
            REQUIRE(FindRecordUnit(allocator, record.View(), paths[step], expected, expectedFound));
            CHECK(expectedFound);
            CHECK(unit.wireType == expected.wireType);
            CHECK(unit.payload.Data() == expected.payload.Data() &&
                  unit.payload.Size() == expected.payload.Size());
        }

        REQUIRE(index.Find(missing, unit, found));
        CHECK(!found);
        const Guid notRecord[] = {FieldText, EntityMember};
        CHECK(index.Find(notRecord, unit, found).Error() == ErrorCode::TypeMismatch);
        REQUIRE(index.Open({}));
        REQUIRE(index.Find(first, unit, found));
        CHECK(!found);
        CHECK(FindRecordUnit(allocator, {}, first, unit, found).Error() == ErrorCode::CorruptData);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// struct Guid 멤버 다시 쓰기: 필드 Record·Record 목록 항목·Optional 안·Map 값·InstancedStruct 배열
// 원소·InstancedStruct 필드의 대상 struct만 바뀌고(다른 멤버·다른 struct는 그대로), 길이는 같다.
// 같은 값을 돌려주면 바꾸지 않는다. 인자 오류 InvalidArgument, map 오류는 그대로, 손상 CorruptData.
TEST(ObjectRecord_RewriteRecordGuidsAllPositions) {
    SystemAllocator allocator;
    {
        Array<uint8> record = NestedRecord(allocator);
        const usize size = record.Size();
        auto changed = RewriteRecordGuids(allocator, Span<uint8>(record.Data(), record.Size()),
                                          TargetStruct, EntityMember, MapFrom, nullptr);
        REQUIRE(changed);
        CHECK(changed.Value() == RewrittenPositions);
        CHECK(record.Size() == size);

        const Guid inRecord[] = {FieldRecord, EntityMember};
        CHECK(UnitGuidIs(allocator, record.View(), inRecord, ToValue));
        const Guid otherMember[] = {FieldRecord, OtherMember};
        CHECK(UnitGuidIs(allocator, record.View(), otherMember, FromValue));
        const Guid otherStruct[] = {FieldOther, EntityMember};
        CHECK(UnitGuidIs(allocator, record.View(), otherStruct, FromValue));
        // InstancedStruct 필드는 단위 조회가 내려가지 않는다(필드 통째가 단위) — 내용 Record를 직접
        // 본다.
        RecordUnit instanced;
        bool found = false;
        REQUIRE(FindRecordUnit(allocator, record.View(), Span<const Guid>(&FieldInstanced, 1),
                               instanced, found));
        REQUIRE(found && instanced.wireType == Wire(WireType::InstancedStruct));
        CHECK(
            UnitGuidIs(allocator, instanced.payload, Span<const Guid>(&EntityMember, 1), ToValue));
        const Guid throughInstanced[] = {FieldInstanced, EntityMember};
        auto mismatch =
            FindRecordUnit(allocator, record.View(), throughInstanced, instanced, found);
        REQUIRE(!mismatch);
        CHECK(mismatch.Error() == ErrorCode::TypeMismatch);

        const Guid deepTarget[] = {FieldDeep, DeepMember, EntityMember};
        CHECK(UnitGuidIs(allocator, record.View(), deepTarget, ToValue));
        // Soft 형제의 Guid(같은 값)는 struct 멤버가 아니라 바뀌지 않는다.
        RecordUnit softUnit;
        bool softFound = false;
        REQUIRE(FindRecordUnit(allocator, record.View(), Span<const Guid>(&FieldSoft, 1), softUnit,
                               softFound));
        REQUIRE(softFound);
        auto softReader = ArchiveReader::Create(softUnit.payload);
        REQUIRE(softReader);
        auto softGuid = softReader.Value().ReadGuid();
        REQUIRE(softGuid);
        CHECK(softGuid.Value() == FromValue);

        // 다시 부르면 바꿀 값이 없다.
        auto again = RewriteRecordGuids(allocator, Span<uint8>(record.Data(), record.Size()),
                                        TargetStruct, EntityMember, MapFrom, nullptr);
        REQUIRE(again);
        CHECK(again.Value() == 0);

        auto invalid = RewriteRecordGuids(allocator, Span<uint8>(record.Data(), record.Size()),
                                          TypeId{}, EntityMember, MapFrom, nullptr);
        REQUIRE(!invalid);
        CHECK(invalid.Error() == ErrorCode::InvalidArgument);
        auto noMap = RewriteRecordGuids(allocator, Span<uint8>(record.Data(), record.Size()),
                                        TargetStruct, EntityMember, nullptr, nullptr);
        REQUIRE(!noMap);
        CHECK(noMap.Error() == ErrorCode::InvalidArgument);
        auto failed = RewriteRecordGuids(allocator, Span<uint8>(record.Data(), record.Size()),
                                         TargetStruct, EntityMember, FailMap, nullptr);
        REQUIRE(!failed);
        CHECK(failed.Error() == ErrorCode::Busy);
        auto corrupt = RewriteRecordGuids(allocator, Span<uint8>(record.Data(), record.Size() - 1),
                                          TargetStruct, EntityMember, MapFrom, nullptr);
        REQUIRE(!corrupt);
        CHECK(corrupt.Error() == ErrorCode::CorruptData);

        // 중첩 길이 손상: Record 목록 첫 항목 길이를 부풀리면 CorruptData다.
        RecordUnit list;
        bool listFound = false;
        REQUIRE(FindRecordUnit(allocator, record.View(), Span<const Guid>(&FieldList, 1), list,
                               listFound));
        REQUIRE(listFound);
        const usize lengthAt =
            static_cast<usize>(list.payload.Data() - record.Data()) + ListCountBytes;
        Array<uint8> inflated(allocator);
        REQUIRE(inflated.TryAppend(record.View()));
        inflated[lengthAt + sizeof(uint32)] = 0xff;
        auto overLength =
            RewriteRecordGuids(allocator, Span<uint8>(inflated.Data(), inflated.Size()),
                               TargetStruct, EntityMember, MapFrom, nullptr);
        REQUIRE(!overLength);
        CHECK(overLength.Error() == ErrorCode::CorruptData);

        // Map 키 wire 자리에 받지 않는 tag(RecordList)를 넣으면 CorruptData다.
        RecordUnit map;
        bool mapFound = false;
        REQUIRE(FindRecordUnit(allocator, record.View(), Span<const Guid>(&FieldMap, 1), map,
                               mapFound));
        REQUIRE(mapFound);
        Array<uint8> badKey(allocator);
        REQUIRE(badKey.TryAppend(record.View()));
        badKey[static_cast<usize>(map.payload.Data() - record.Data())] =
            static_cast<uint8>(Wire(WireType::RecordList));
        auto badKeyWire = RewriteRecordGuids(allocator, Span<uint8>(badKey.Data(), badKey.Size()),
                                             TargetStruct, EntityMember, MapFrom, nullptr);
        REQUIRE(!badKeyWire);
        CHECK(badKeyWire.Error() == ErrorCode::CorruptData);

        // Optional present가 0·1이 아니면 CorruptData다.
        RecordUnit optional;
        bool optionalFound = false;
        REQUIRE(FindRecordUnit(allocator, record.View(), Span<const Guid>(&FieldOptional, 1),
                               optional, optionalFound));
        REQUIRE(optionalFound);
        Array<uint8> badPresent(allocator);
        REQUIRE(badPresent.TryAppend(record.View()));
        badPresent[static_cast<usize>(optional.payload.Data() - record.Data())] = 2;
        auto present =
            RewriteRecordGuids(allocator, Span<uint8>(badPresent.Data(), badPresent.Size()),
                               TargetStruct, EntityMember, MapFrom, nullptr);
        REQUIRE(!present);
        CHECK(present.Error() == ErrorCode::CorruptData);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 값 단위 Guid 다시 쓰기(RewriteWireValueGuids — Prefab 14.9절): 필드 하나의 payload만 넘겨도
// Record·Record 목록·Optional·Map 값·ValueArray 원소·InstancedStruct 안 대상 struct가 바뀌고,
// Record가 없는 wire(Guid 단일 값)는 0이다. 인자 오류 InvalidArgument, 손상 CorruptData.
TEST(ObjectRecord_RewriteWireValueGuidsPayloadKinds) {
    SystemAllocator allocator;
    {
        const Array<uint8> record = NestedRecord(allocator);
        struct Expected {
            Guid field;
            usize changed;
        };

        const Expected cases[] = {{FieldRecord, 1},       {FieldList, 2},  {FieldOptional, 1},
                                  {FieldMap, 1},          {FieldArray, 1}, {FieldInstanced, 1},
                                  {FieldInstancedMap, 1}, {FieldDeep, 1},  {FieldOther, 0}};
        for (const Expected& expected : cases) {
            RecordUnit unit;
            bool found = false;
            REQUIRE(FindRecordUnit(allocator, record.View(), Span<const Guid>(&expected.field, 1),
                                   unit, found));
            REQUIRE(found);
            Array<uint8> payload(allocator);
            REQUIRE(payload.TryAppend(unit.payload));
            auto changed = RewriteWireValueGuids(allocator, unit.wireType,
                                                 Span<uint8>(payload.Data(), payload.Size()),
                                                 TargetStruct, EntityMember, MapFrom, nullptr);
            REQUIRE(changed);
            CHECK(changed.Value() == expected.changed);
            CHECK(payload.Size() == unit.payload.Size());
            auto again = RewriteWireValueGuids(allocator, unit.wireType,
                                               Span<uint8>(payload.Data(), payload.Size()),
                                               TargetStruct, EntityMember, MapFrom, nullptr);
            REQUIRE(again);
            CHECK(again.Value() == 0);
        }

        // 단위 끝이 멤버 Guid 자체인 값(wire Guid)은 내려갈 Record가 없다 — 0, 바뀌지 않는다.
        ArchiveWriter leaf(allocator);
        REQUIRE(leaf.WriteGuid(FromValue));
        Array<uint8> leafBytes(allocator);
        REQUIRE(leafBytes.TryAppend(leaf.View()));
        auto leafChanged = RewriteWireValueGuids(allocator, Wire(WireType::Guid),
                                                 Span<uint8>(leafBytes.Data(), leafBytes.Size()),
                                                 TargetStruct, EntityMember, MapFrom, nullptr);
        REQUIRE(leafChanged);
        CHECK(leafChanged.Value() == 0);
        auto leafReader = ArchiveReader::Create(leafBytes.View());
        REQUIRE(leafReader);
        auto leafGuid = leafReader.Value().ReadGuid();
        REQUIRE(leafGuid);
        CHECK(leafGuid.Value() == FromValue);

        RecordUnit list;
        bool listFound = false;
        REQUIRE(FindRecordUnit(allocator, record.View(), Span<const Guid>(&FieldList, 1), list,
                               listFound));
        REQUIRE(listFound);
        Array<uint8> listBytes(allocator);
        REQUIRE(listBytes.TryAppend(list.payload));
        auto invalid = RewriteWireValueGuids(allocator, list.wireType,
                                             Span<uint8>(listBytes.Data(), listBytes.Size()),
                                             TypeId{}, EntityMember, MapFrom, nullptr);
        REQUIRE(!invalid);
        CHECK(invalid.Error() == ErrorCode::InvalidArgument);
        auto noField = RewriteWireValueGuids(allocator, list.wireType,
                                             Span<uint8>(listBytes.Data(), listBytes.Size()),
                                             TargetStruct, Guid{}, MapFrom, nullptr);
        REQUIRE(!noField);
        CHECK(noField.Error() == ErrorCode::InvalidArgument);
        auto corrupt = RewriteWireValueGuids(allocator, list.wireType,
                                             Span<uint8>(listBytes.Data(), listBytes.Size() - 1),
                                             TargetStruct, EntityMember, MapFrom, nullptr);
        REQUIRE(!corrupt);
        CHECK(corrupt.Error() == ErrorCode::CorruptData);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 노드 기준 Record: 선언 subobject 노드는 소유 클래스의 subobject 기본값 레코드(SubobjectGuid로
// 고른 항목), 그 밖은 클래스 레코드다. owner가 있는데 subobject 0·표에 없는 SubobjectGuid는
// InvalidArgument다.
TEST(NodeBaseline_SubobjectUsesOwnerRecord) {
    SystemAllocator allocator;
    {
        OwnerFixture fixture(allocator);
        REQUIRE(fixture.Start());
        auto owner = fixture.types.Acquire(TypeIdOf<SubobjectOwner>());
        auto part = fixture.types.Acquire(TypeIdOf<SubobjectScenePart>());
        REQUIRE(owner && part);
        const TypeSchema& schema = owner.Value().Schema();
        REQUIRE(schema.subobjects.Size() != 0);

        auto entries = AcquireSubobjectDefaults(owner.Value(), allocator);
        REQUIRE(entries);
        for (usize index = 0; index < schema.subobjects.Size(); ++index) {
            auto baseline =
                AcquireNodeBaseline(part.Value(), &owner.Value(), schema.subobjects[index].id,
                                    ClassDefaultsConfiguration::Editor, allocator);
            REQUIRE(baseline);
            CHECK(baseline.Value().present);
            CHECK(baseline.Value().record.Data() ==
                  entries.Value()[index].Record(ClassDefaultsConfiguration::Editor).Data());
        }

        auto defaults = AcquireClassDefaults(owner.Value(), allocator);
        REQUIRE(defaults);
        auto own = AcquireNodeBaseline(owner.Value(), nullptr, Guid{},
                                       ClassDefaultsConfiguration::Cooked, allocator);
        REQUIRE(own);
        CHECK(own.Value().present);
        CHECK(own.Value().record.Data() ==
              defaults.Value()->Record(ClassDefaultsConfiguration::Cooked).Data());

        auto zero = AcquireNodeBaseline(part.Value(), &owner.Value(), Guid{},
                                        ClassDefaultsConfiguration::Editor, allocator);
        REQUIRE(!zero);
        CHECK(zero.Error() == ErrorCode::InvalidArgument);
        const Guid unknown{0x554e4b4e4f574e00ull, 2};
        auto missing = AcquireNodeBaseline(part.Value(), &owner.Value(), unknown,
                                           ClassDefaultsConfiguration::Editor, allocator);
        REQUIRE(!missing);
        CHECK(missing.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 단위 열거는 최상위 필드마다 AddOverrideUnits로 더한 집합과 같다(비Atomic struct는 잎 멤버로
// 펼친다). 콜백 오류는 그대로, 콜백 없음 InvalidArgument.
TEST(OverrideSet_ForEachOverrideUnitMatchesAdd) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        auto lease = types.Acquire(TypeIdOf<MapHolder>());
        REQUIRE(lease);
        OverrideSet listed(allocator);
        REQUIRE(ForEachOverrideUnit(lease.Value(), CollectUnit, &listed));
        OverrideSet added(allocator);
        for (const FieldSchema& field : lease.Value().Schema().fields) {
            const PathStep step{field.id};
            REQUIRE(AddOverrideUnits(lease.Value(), Span<const PathStep>(&step, 1), added));
        }

        REQUIRE(listed.Count() == added.Count());
        for (usize index = 0; index < listed.Count(); ++index) {
            const Span<const Guid> left = listed.At(index);
            const Span<const Guid> right = added.At(index);
            REQUIRE(left.Size() == right.Size());
            for (usize step = 0; step < left.Size(); ++step) {
                CHECK(left[step] == right[step]);
            }
        }

        // 비Atomic struct(bag)는 필드 자체가 아니라 잎 멤버다.
        const Guid bag = HolderField("bag");
        CHECK(!listed.Contains(Span<const Guid>(&bag, 1)));
        const Guid bagWords[] = {bag, SchemaField(TypeOf<MapBag>(), "words").id};
        CHECK(listed.Contains(Span<const Guid>(bagWords, 2)));

        auto fail = [](Span<const Guid>, void*) noexcept -> Result<void> {
            return Result<void>::Failure(ErrorCode::Busy);
        };
        auto failed = ForEachOverrideUnit(lease.Value(), fail, nullptr);
        REQUIRE(!failed);
        CHECK(failed.Error() == ErrorCode::Busy);
        auto none = ForEachOverrideUnit(lease.Value(), nullptr, nullptr);
        REQUIRE(!none);
        CHECK(none.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(types.Shutdown());
}

namespace {

// 모듈 fixture 전체를 등록한 Registry다(ClassDefaults·Event fixture).
struct ModuleFixture {
    explicit ModuleFixture(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator),
          registry(allocator, types, {0x4f524543, 3}) {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration)) {
            platform::Fatal("fixture registration failed");
        }
    }

    ~ModuleFixture() {
        CHECK(registry.Shutdown(registry.OwnerAccess()));
    }

    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry registry;
};

// 차이 저장 그래프 bytes의 노드마다 모든 override 단위가 "본문 노드 Record의 단위 → 없으면 노드
// 기준 Record의 단위"와 인스턴스 전부 저장 Record의 단위가 byte로 같은지 본다(P4-D2 전제). 비교한
// 단위 수를 돌려준다.
usize CheckUnitsMatch(Allocator& allocator, ObjectRegistry& registry, Span<const uint8> bytes,
                      Span<const ObjectHandle> nodes) noexcept {
    const ObjectAccessContext access = registry.OwnerAccess();
    Array<GraphNodeTableEntry> entries(allocator);
    Must(ReadGraphNodeTable(allocator, bytes, {}, entries));
    Must(entries.Size() == nodes.Size());
    Numbers numbers(allocator);
    for (const ObjectHandle node : nodes) {
        Must(numbers.handles.TryPushBack(node));
    }

    usize compared = 0;
    for (usize index = 0; index < nodes.Size(); ++index) {
        auto lease = registry.AcquireType(access, nodes[index]);
        Must(lease);
        TypeLease ownerLease;
        Guid subobject{};
        if (entries[index].kind == GraphNodeKindDeclaredSubobject) {
            auto owner = registry.AcquireType(access, nodes[entries[index].outer - 1]);
            Must(owner);
            ownerLease = Move(owner.Value());
            subobject = entries[index].subobject;
        }

        const TypeLease* owner = ownerLease.IsValid() ? &ownerLease : nullptr;
        auto baseline = AcquireNodeBaseline(lease.Value(), owner, subobject,
                                            ClassDefaultsConfiguration::Editor, allocator);
        Must(baseline);
        Must(baseline.Value().present);
        auto instance =
            EncodeObjectRecord(allocator, registry, access, nodes[index], ReferencesOf(numbers));
        Must(instance);
        OverrideSet units(allocator);
        Must(ForEachOverrideUnit(lease.Value(), CollectUnit, &units));
        for (usize unit = 0; unit < units.Count(); ++unit) {
            const Span<const Guid> path = units.At(unit);
            RecordUnit expected;
            bool found = false;
            Must(FindRecordUnit(allocator, entries[index].record, path, expected, found));
            if (!found) {
                Must(FindRecordUnit(allocator, baseline.Value().record, path, expected, found));
            }

            RecordUnit actual;
            bool present = false;
            Must(FindRecordUnit(allocator, instance.Value().View(), path, actual, present));
            CHECK(found && present);
            CHECK(expected.wireType == actual.wireType);
            CHECK(SameBytes(expected.payload, actual.payload));
            ++compared;
        }
    }

    return compared;
}

ObjectGraphSaveOptions DiffSave() noexcept {
    ObjectGraphSaveOptions options;
    options.writeNodeTable = true;
    options.externals = GraphExternalPolicy::Include;
    options.baseline = GraphBaseline::Editor;
    return options;
}

} // namespace

// 차이 저장 본문(기준 Editor — 비Atomic struct 멤버 차이, 강제 쓰기 필드, 선언 subobject 노드의
// subobject 기본값 기준)에서도 단위마다 "본문 → 없으면 노드 기준 Record"의 값이 인스턴스 전부 저장
// Record와 byte로 같다: 기본값 그대로·고친 값(struct 멤버·Map 항목·배열)·선언 subobject를 가진 소유
// 객체 모두(P4-D2 — 고치지 않은 인스턴스는 빈 수집의 전제).
TEST(ObjectRecord_DiffBodyUnitsMatchInstance) {
    SystemAllocator allocator;
    {
        ModuleFixture fixture(allocator);
        const ObjectAccessContext access = fixture.registry.OwnerAccess();
        auto holder =
            fixture.registry.NewObject<DefaultsHolder>(access, TypeIdOf<DefaultsHolder>());
        REQUIRE(holder);
        const ObjectHandle set[] = {holder.Value().Handle()};
        auto plain = SaveObjectGraphSet(allocator, fixture.registry, access, set, DiffSave());
        REQUIRE(plain);
        CHECK(CheckUnitsMatch(allocator, fixture.registry, plain.Value().Bytes(),
                              plain.Value().Nodes()) != 0);

        With<DefaultsHolder>(fixture.registry, holder.Value().Handle(),
                             [&](DefaultsHolder& value) noexcept {
                                 value.count = 7;
                                 value.point.x = 99;
                                 REQUIRE(value.values.TryPushBack(5));
                                 REQUIRE(value.table.Insert(1, 2));
                             });
        auto edited = SaveObjectGraphSet(allocator, fixture.registry, access, set, DiffSave());
        REQUIRE(edited);
        CHECK(CheckUnitsMatch(allocator, fixture.registry, edited.Value().Bytes(),
                              edited.Value().Nodes()) != 0);
    }

    {
        OwnerFixture fixture(allocator);
        REQUIRE(fixture.Start());
        REQUIRE(fixture.MakeOwner());
        const ObjectAccessContext access = fixture.registry.OwnerAccess();
        const ObjectHandle set[] = {fixture.owner.Handle()};
        auto graph = SaveObjectGraphSet(allocator, fixture.registry, access, set, DiffSave());
        REQUIRE(graph);
        CHECK(CheckUnitsMatch(allocator, fixture.registry, graph.Value().Bytes(),
                              graph.Value().Nodes()) != 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 단위 열거는 Transient 필드와 이벤트 필드를 빼고, EncodeObjectRecord의 excludedFlags(EditorOnly)는
// 그 필드를 쓰지 않는다.
TEST(ObjectRecord_TransientEventAndExcludedFields) {
    SystemAllocator allocator;
    {
        ModuleFixture fixture(allocator);
        auto holder = fixture.types.Acquire(TypeIdOf<DefaultsHolder>());
        auto publisher = fixture.types.Acquire(TypeIdOf<EventPublisher>());
        REQUIRE(holder && publisher);
        OverrideSet units(allocator);
        REQUIRE(ForEachOverrideUnit(holder.Value(), CollectUnit, &units));
        const Guid scratch = SchemaField(TypeOf<DefaultsHolder>(), "scratch").id;
        CHECK(!units.Contains(Span<const Guid>(&scratch, 1)));
        const Guid count = SchemaField(TypeOf<DefaultsHolder>(), "count").id;
        CHECK(units.Contains(Span<const Guid>(&count, 1)));

        OverrideSet events(allocator);
        REQUIRE(ForEachOverrideUnit(publisher.Value(), CollectUnit, &events));
        for (const FieldSchema& field : publisher.Value().Schema().fields) {
            CHECK(events.Contains(Span<const Guid>(&field.id, 1)) == !IsEventField(field));
        }

#if ROCKS_WITH_EDITOR_DATA
        const ObjectAccessContext access = fixture.registry.OwnerAccess();
        auto object =
            fixture.registry.NewObject<DefaultsHolder>(access, TypeIdOf<DefaultsHolder>());
        REQUIRE(object);
        Numbers numbers(allocator);
        const Guid editorValue = SchemaField(TypeOf<DefaultsHolder>(), "editorValue").id;
        RecordUnit unit;
        bool found = false;
        auto full = EncodeObjectRecord(allocator, fixture.registry, access, object.Value().Handle(),
                                       ReferencesOf(numbers));
        REQUIRE(full);
        REQUIRE(FindRecordUnit(allocator, full.Value().View(), Span<const Guid>(&editorValue, 1),
                               unit, found));
        CHECK(found);
        ObjectRecordOptions cooked;
        cooked.policy.excludedFlags = static_cast<uint32>(FieldFlags::EditorOnly);
        auto stripped = EncodeObjectRecord(allocator, fixture.registry, access,
                                           object.Value().Handle(), ReferencesOf(numbers), cooked);
        REQUIRE(stripped);
        REQUIRE(FindRecordUnit(allocator, stripped.Value().View(),
                               Span<const Guid>(&editorValue, 1), unit, found));
        CHECK(!found);
#endif
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 객체 노드 기준 시험이 부품 count를 읽고 쓴다.
int32 PartCount(OwnerFixture& fixture, ObjectHandle part) noexcept {
    auto view = fixture.registry.Resolve<SubobjectPart>(fixture.registry.OwnerAccess(), part);
    return view ? view.Value().Get().Value()->count : -1;
}

bool SetPartCount(OwnerFixture& fixture, ObjectHandle part, int32 count) noexcept {
    auto view =
        fixture.registry.ResolveForWrite<SubobjectPart>(fixture.registry.OwnerAccess(), part);
    if (!view) {
        return false;
    }

    view.Value().Get().Value()->count = count;
    return true;
}

bool HasChanged(Span<const PropertyPathBuffer> changed, Guid field) noexcept {
    for (const PropertyPathBuffer& path : changed) {
        if (path.count == 1 && path.steps[0].fieldId == field) {
            return true;
        }
    }

    return false;
}

// 객체 노드 기준(Docs/Design/RocksStrata 29장 ST6c2 세부 2): 선언 subobject는 소유 클래스 표의 그
// 항목 레코드, 실행 중 만든 부품·소유 객체는 구체 클래스 레코드다.
TEST(ObjectBaseline_DeclaredSubobjectUsesOwnerEntry) {
    SystemAllocator allocator;
    {
        OwnerFixture fixture(allocator);
        REQUIRE(fixture.Start());
        REQUIRE(fixture.MakeOwner());
        const ObjectAccessContext access = fixture.registry.OwnerAccess();
        const ObjectHandle body = fixture.declared[0];
        String name(allocator);
        REQUIRE(fixture.registry.GetName(access, body, name));
        REQUIRE(name.View() == "body");

        auto owner = fixture.types.Acquire(TypeIdOf<SubobjectOwner>());
        auto part = fixture.types.Acquire(TypeIdOf<SubobjectPart>());
        REQUIRE(owner && part);
        auto entries = AcquireSubobjectDefaults(owner.Value(), allocator);
        REQUIRE(entries);

        auto declared = AcquireObjectBaseline(fixture.registry, access, body,
                                              ClassDefaultsConfiguration::Editor, allocator);
        REQUIRE(declared);
        CHECK(declared.Value().baseline.present);
        CHECK(declared.Value().baseline.record.Data() ==
              entries.Value()[0].Record(ClassDefaultsConfiguration::Editor).Data());

        auto partDefaults = AcquireClassDefaults(part.Value(), allocator);
        REQUIRE(partDefaults);
        auto extra = AcquireObjectBaseline(fixture.registry, access, fixture.extra,
                                           ClassDefaultsConfiguration::Editor, allocator);
        REQUIRE(extra);
        CHECK(extra.Value().baseline.present);
        CHECK(extra.Value().baseline.record.Data() ==
              partDefaults.Value()->Record(ClassDefaultsConfiguration::Editor).Data());

        auto ownerDefaults = AcquireClassDefaults(owner.Value(), allocator);
        REQUIRE(ownerDefaults);
        auto self = AcquireObjectBaseline(fixture.registry, access, fixture.owner.Handle(),
                                          ClassDefaultsConfiguration::Editor, allocator);
        REQUIRE(self);
        CHECK(self.Value().baseline.record.Data() ==
              ownerDefaults.Value()->Record(ClassDefaultsConfiguration::Editor).Data());

        auto stale = AcquireObjectBaseline(fixture.registry, access, ObjectHandle{},
                                           ClassDefaultsConfiguration::Editor, allocator);
        CHECK(!stale);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 노드 기준 다름: 선언 body의 count 1(소유 클래스 덮기)은 노드 기준으로 같고 클래스 기준으로는
// 다르다. 바꾸면 노드 기준으로도 다르다. ChangedFieldsTouch는 덮음·아래 멤버·다른 필드를 가른다.
TEST(ObjectBaseline_ChangedFieldsAndTouch) {
    SystemAllocator allocator;
    {
        OwnerFixture fixture(allocator);
        REQUIRE(fixture.Start());
        REQUIRE(fixture.MakeOwner());
        const ObjectAccessContext access = fixture.registry.OwnerAccess();
        const ObjectHandle body = fixture.declared[0];
        const Guid count = SchemaField(TypeOf<SubobjectPart>(), "count").id;
        REQUIRE(PartCount(fixture, body) == 1);

        auto baseline = AcquireObjectBaseline(fixture.registry, access, body,
                                              ClassDefaultsConfiguration::Editor, allocator);
        REQUIRE(baseline);
        Array<PropertyPathBuffer> changed(allocator);
        REQUIRE(FindChangedFields(fixture.registry, access, body, baseline.Value().baseline,
                                  allocator, changed));
        CHECK(!HasChanged(changed.View(), count));
        REQUIRE(FindChangedFields(fixture.registry, access, body, allocator, changed));
        CHECK(HasChanged(changed.View(), count));

        REQUIRE(SetPartCount(fixture, body, 5));
        REQUIRE(FindChangedFields(fixture.registry, access, body, baseline.Value().baseline,
                                  allocator, changed));
        CHECK(HasChanged(changed.View(), count));

        const NodeBaseline absent{};
        auto unsupported =
            FindChangedFields(fixture.registry, access, body, absent, allocator, changed);
        REQUIRE(!unsupported);
        CHECK(unsupported.Error() == ErrorCode::Unsupported);
    }

    const Guid first{0x544f554348000001ull, 1};
    const Guid member{0x544f554348000002ull, 2};
    const Guid other{0x544f554348000003ull, 3};
    PropertyPathBuffer whole;
    whole.steps[0] = PathStep{first};
    whole.count = 1;
    PropertyPathBuffer leaf;
    leaf.steps[0] = PathStep{first};
    leaf.steps[1] = PathStep{member};
    leaf.count = 2;
    const PropertyPathBuffer covers[] = {whole};
    const PropertyPathBuffer below[] = {leaf};
    const PathStep top[] = {{first}};
    const PathStep nested[] = {{first}, {member}};
    const PathStep element[] = {{first, 2, PathSelector::Index}, {member}};
    const PathStep elsewhere[] = {{other}};
    CHECK(ChangedFieldsTouch(covers, PropertyPath{top}));
    CHECK(ChangedFieldsTouch(covers, PropertyPath{nested}));
    CHECK(ChangedFieldsTouch(covers, PropertyPath{element}));
    CHECK(ChangedFieldsTouch(below, PropertyPath{top}));
    CHECK(!ChangedFieldsTouch(covers, PropertyPath{elsewhere}));
    CHECK(!ChangedFieldsTouch(covers, PropertyPath{}));
    CHECK(!ChangedFieldsTouch({}, PropertyPath{top}));
    CHECK(allocator.Stats().liveAllocations == 0);
}

#if ROCKS_WITH_EDITOR_DATA
// 노드 기준 되돌리기 편집: body는 소유 클래스 덮기 값(1), 실행 중 만든 부품은 클래스 값(0)으로
// 되돌리고 이미 기준과 같은 plain은 쓰지 않는다. 선택자 있는 단계·빈 대상은 InvalidArgument다.
TEST(ObjectBaseline_EditRevertToNodeBaseline) {
    SystemAllocator allocator;
    {
        OwnerFixture fixture(allocator);
        REQUIRE(fixture.Start());
        REQUIRE(fixture.MakeOwner());
        const ObjectAccessContext access = fixture.registry.OwnerAccess();
        const ObjectHandle body = fixture.declared[0];
        const ObjectHandle plain = fixture.declared[2];
        const Guid count = SchemaField(TypeOf<SubobjectPart>(), "count").id;
        REQUIRE(SetPartCount(fixture, body, 5));
        REQUIRE(SetPartCount(fixture, fixture.extra, 7));
        REQUIRE(PartCount(fixture, plain) == 0);

        const ObjectHandle targets[] = {body, fixture.extra, plain};
        const PathStep steps[] = {{count}};
        auto reverted = EditRevertToNodeBaseline(fixture.registry, access, targets,
                                                 PropertyPath{steps}, allocator, EditOrigin::User);
        REQUIRE(reverted);
        CHECK(reverted.Value().written == 2);
        CHECK(reverted.Value().unchanged == 1);
        CHECK(PartCount(fixture, body) == 1);
        CHECK(PartCount(fixture, fixture.extra) == 0);
        CHECK(PartCount(fixture, plain) == 0);

        const PathStep indexed[] = {{count, 1, PathSelector::Index}};
        auto selector = EditRevertToNodeBaseline(
            fixture.registry, access, targets, PropertyPath{indexed}, allocator, EditOrigin::User);
        REQUIRE(!selector);
        CHECK(selector.Error() == ErrorCode::InvalidArgument);
        auto empty = EditRevertToNodeBaseline(fixture.registry, access, {}, PropertyPath{steps},
                                              allocator, EditOrigin::User);
        REQUIRE(!empty);
        CHECK(empty.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}
#endif

} // namespace object_record_tests_file

#undef Must
