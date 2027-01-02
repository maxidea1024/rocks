#include "ReferencesOnlyTestSupport.h"
#include "InstancedStructTestSupport.h"
#include <ReflectionTestFixtures/MapFixture.generated.h>
#include <ReflectionTestFixtures/PropertyBagFixture.generated.h>
#include <Core/Text/NamePool.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyBagLayouts.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <ObjectSerialization/PartialRecord.h>
#include <Platform/Thread.h>
#include <Serialization/PropertyBagWire.h>

// 리플렉션 B9n PropertyBag PROPERTY의 그래프 저장·복원 시험이다(Docs/Design/
// ReflectionExtensions.ko.md 28.2·28.3·28.8절): 모든 서술 종류·컨테이너·자리(필드·Array 원소·정적
// 배열 원소·Map 값·struct 멤버) 왕복과 다시 저장한 byte 같음, 필드 자리 wire byte 대조, 형식
// 버전·깨진 서술·TypeId 불일치 CorruptData, 미등록 enum 정책 두 가지, 깊이 합(encode·decode), 다른
// 스레드 1단계의 WrongThread와 등록된 배치 열기, 배치 lease가 담긴 enum 등록을 붙잡음, Soft 참조
// 수집 경로, ObjectRecord 걷기(참조 번호 다시 쓰기·번호 훑기·Soft 값 훑기·바꾸기·Guid 바꾸기),
// 부분 Record 적용, 묶음을 담은
// struct의 InstancedStruct 내용 거부.
using namespace rocks;
namespace property_bag_graph_tests_file {

using namespace rocks::test::instanced;
using reflection_fixture::MapColor;
using reflection_fixture::PropertyBagHolder;
using reflection_fixture::PropertyBagHost;

namespace {

constexpr Guid FlagId{0x5242, 1};
constexpr Guid SmallId{0x5242, 2};
constexpr Guid CountId{0x5242, 3};
constexpr Guid BigId{0x5242, 4};
constexpr Guid SpeedId{0x5242, 5};
constexpr Guid RatioId{0x5242, 6};
constexpr Guid LabelId{0x5242, 7};
constexpr Guid TagId{0x5242, 8};
constexpr Guid CaptionId{0x5242, 9};
constexpr Guid ColorId{0x5242, 10};
constexpr Guid PointId{0x5242, 11};
constexpr Guid KindId{0x5242, 12};
constexpr Guid SoftId{0x5242, 13};
constexpr Guid TargetId{0x5242, 14};
constexpr Guid SpeedsId{0x5242, 15};
constexpr Guid LabelsId{0x5242, 16};
constexpr Guid CostsId{0x5242, 17};
constexpr Guid DeepId{0x5242, 18};
constexpr Guid RockAsset{0x5242, 77};
constexpr usize AllKindCount = 17;

// 서술 하나를 만든다(이름 할당 실패는 시험 환경 고장이라 Fatal이다).
PropertyBagPropertyDesc
BagDesc(Allocator& allocator, Guid id, StringView name, PropertyBagPropertyType type,
        TypeId typeId = TypeId{},
        PropertyBagContainerType container = PropertyBagContainerType::None,
        PropertyBagPropertyType keyType = PropertyBagPropertyType::None) noexcept {
    PropertyBagPropertyDesc desc(allocator);
    desc.id = id;
    if (!desc.name.TryAssign(name)) {
        platform::Fatal("PropertyBag graph test descriptor name allocation failed");
    }

    desc.valueType = type;
    desc.valueTypeId = typeId;
    desc.container = container;
    desc.keyType = keyType;
    return desc;
}

void PushDesc(Array<PropertyBagPropertyDesc>& descs, PropertyBagPropertyDesc desc) noexcept {
    if (!descs.TryPushBack(Move(desc))) {
        platform::Fatal("PropertyBag graph test descriptor push failed");
    }
}

// 서술 하나짜리 목록이다.
Array<PropertyBagPropertyDesc> OneDesc(Allocator& allocator, Guid id, StringView name,
                                       PropertyBagPropertyType type,
                                       TypeId typeId = TypeId{}) noexcept {
    Array<PropertyBagPropertyDesc> descs(allocator);
    PushDesc(descs, BagDesc(allocator, id, name, type, typeId));
    return descs;
}

// 모든 값 종류와 컨테이너 셋의 서술이다(Object·SoftObject·Class 대상 = PropertyBagHolder).
Array<PropertyBagPropertyDesc> AllKindDescs(Allocator& allocator) noexcept {
    using Type = PropertyBagPropertyType;
    const TypeId holder = TypeIdOf<PropertyBagHolder>();
    Array<PropertyBagPropertyDesc> descs(allocator);
    PushDesc(descs, BagDesc(allocator, FlagId, "Flag", Type::Bool));
    PushDesc(descs, BagDesc(allocator, SmallId, "Small", Type::Int8));
    PushDesc(descs, BagDesc(allocator, CountId, "Count", Type::Int32));
    PushDesc(descs, BagDesc(allocator, BigId, "Big", Type::UInt64));
    PushDesc(descs, BagDesc(allocator, SpeedId, "Speed", Type::Float32));
    PushDesc(descs, BagDesc(allocator, RatioId, "Ratio", Type::Float64));
    PushDesc(descs, BagDesc(allocator, LabelId, "Label", Type::String));
    PushDesc(descs, BagDesc(allocator, TagId, "Tag", Type::Name));
    PushDesc(descs, BagDesc(allocator, CaptionId, "Caption", Type::Text));
    PushDesc(descs,
             BagDesc(allocator, ColorId, "Color", Type::Enum, GeneratedType<MapColor>::Id()));
    PushDesc(descs, BagDesc(allocator, PointId, "Point", Type::Struct, TypeIdOf<InstancedPoint>()));
    PushDesc(descs, BagDesc(allocator, KindId, "Kind", Type::Class, holder));
    PushDesc(descs, BagDesc(allocator, SoftId, "Asset", Type::SoftObject, holder));
    PushDesc(descs, BagDesc(allocator, TargetId, "Target", Type::Object, holder));
    PushDesc(descs, BagDesc(allocator, SpeedsId, "Speeds", Type::Float32, TypeId{},
                            PropertyBagContainerType::Array));
    PushDesc(descs, BagDesc(allocator, LabelsId, "Labels", Type::String, TypeId{},
                            PropertyBagContainerType::Set));
    PushDesc(descs, BagDesc(allocator, CostsId, "Costs", Type::String, TypeId{},
                            PropertyBagContainerType::Map, Type::Int32));
    return descs;
}

// fixture 형식을 등록한다(color = false면 MapColor를 등록하지 않는다 — 미등록 enum 정책 시험).
bool RegisterBagFixture(TypeRegistry& types, bool color = true) noexcept {
    return (!color || GeneratedType<MapColor>::Register(types).IsOk()) &&
           GeneratedType<InstancedPoint>::Register(types).IsOk() && RegisterDepthChain(types) &&
           GeneratedType<PropertyBagHost>::Register(types).IsOk() &&
           GeneratedType<PropertyBagHolder>::Register(types).IsOk();
}

// 배치를 거둔 뒤 등록을 닫는다(배치가 담긴 enum·struct lease를 쥔다).
bool ShutdownTypes(TypeRegistry& types) noexcept {
    return static_cast<bool>(types.PropertyBags().Collect()) && static_cast<bool>(types.Shutdown());
}

RegistryOptions NamesOption(NamePool& names) noexcept {
    RegistryOptions options;
    options.names = &names;
    return options;
}

// root로 쥔 새 객체다(실패하면 시험 중단).
RootRef<PropertyBagHolder> NewHolder(ObjectRegistry& objects) noexcept {
    auto created =
        objects.NewObject<PropertyBagHolder>(objects.OwnerAccess(), TypeIdOf<PropertyBagHolder>());
    if (!created) {
        platform::Fatal("test object creation failed");
    }

    return Move(created.Value());
}

// 객체 값을 edit로 바꾸거나 본다(Borrow 동안).
template <class Edit>
void WithHolder(ObjectRegistry& objects, ObjectHandle handle, Edit&& edit) noexcept {
    auto borrowed = objects.Resolve<PropertyBagHolder>(objects.OwnerAccess(), handle);
    REQUIRE(borrowed);
    auto value = borrowed.Value().Get();
    REQUIRE(value);
    edit(*value.Value());
}

// bag에 descs 배치를 준다(실패하면 시험 중단).
void Describe(ObjectRegistry& objects, PropertyBag& bag,
              Span<const PropertyBagPropertyDesc> descs) noexcept {
    if (!bag.AddProperties(objects.Types(), objects.ObjectAllocator(), descs)) {
        platform::Fatal("test property bag describe failed");
    }
}

// Int32 속성 하나(Count = value)의 묶음을 bag에 둔다.
void CountBag(ObjectRegistry& objects, Allocator& allocator, PropertyBag& bag,
              int64 value) noexcept {
    auto descs = OneDesc(allocator, CountId, "Count", PropertyBagPropertyType::Int32);
    Describe(objects, bag, descs.View());
    REQUIRE(bag.SetInt64("Count", value));
}

// Color(enum) 속성 하나의 묶음을 bag에 둔다.
void ColorBag(ObjectRegistry& objects, Allocator& allocator, PropertyBag& bag) noexcept {
    auto descs = OneDesc(allocator, ColorId, "Color", PropertyBagPropertyType::Enum,
                         GeneratedType<MapColor>::Id());
    Describe(objects, bag, descs.View());
    REQUIRE(
        bag.SetEnum("Color", GeneratedType<MapColor>::Id(), static_cast<int64>(MapColor::Green)));
}

FieldValue BagValue(Allocator& allocator, ValueKind kind) noexcept {
    FieldValue value(allocator);
    value.kind = kind;
    return value;
}

// 모든 종류 묶음의 값을 채운다(Target = self — 같은 그래프 안 weak 참조).
void FillAllKinds(PropertyBag& bag, Allocator& allocator, Name tag, ObjectHandle self) noexcept {
    REQUIRE(bag.SetBool("Flag", true));
    REQUIRE(bag.SetInt64("Small", -5));
    REQUIRE(bag.SetInt64("Count", 42));
    REQUIRE(bag.SetUInt64("Big", uint64{1} << 40));
    REQUIRE(bag.SetFloat64("Speed", 2.5));
    REQUIRE(bag.SetFloat64("Ratio", -0.125));
    REQUIRE(bag.SetString("Label", "spot"));
    REQUIRE(bag.SetName("Tag", tag));
    REQUIRE(bag.SetText("Caption", Text::FromValue("hello")));
    REQUIRE(
        bag.SetEnum("Color", GeneratedType<MapColor>::Id(), static_cast<int64>(MapColor::Blue)));
    InstancedPoint point(allocator);
    point.x = 3;
    point.y = -4;
    REQUIRE(point.label.TryAssign("pin"));
    REQUIRE(bag.SetStruct("Point", TypeIdOf<InstancedPoint>(), &point));
    FieldValue kind = BagValue(allocator, ValueKind::ClassReference);
    kind.guid = TypeIdOf<PropertyBagHolder>();
    REQUIRE(bag.SetValue("Kind", kind));
    FieldValue soft = BagValue(allocator, ValueKind::SoftObjectReference);
    soft.guid = RockAsset;
    REQUIRE(soft.string.TryAssign("Main.Rock"));
    REQUIRE(bag.SetValue("Asset", soft));
    FieldValue weak = BagValue(allocator, ValueKind::WeakObjectReference);
    weak.reference = self;
    REQUIRE(bag.SetValue("Target", weak));

    auto speeds = bag.GetMutableArray("Speeds");
    REQUIRE(speeds);
    FieldValue speed = BagValue(allocator, ValueKind::Float32);
    speed.float32 = 1.5f;
    REQUIRE(speeds.Value().AddValue(speed));
    speed.float32 = -2.0f;
    REQUIRE(speeds.Value().AddValue(speed));
    auto labels = bag.GetMutableSet("Labels");
    REQUIRE(labels);
    FieldValue label = BagValue(allocator, ValueKind::Utf8String);
    REQUIRE(label.string.TryAssign("b"));
    REQUIRE(labels.Value().Add(label));
    REQUIRE(label.string.TryAssign("a"));
    REQUIRE(labels.Value().Add(label));
    auto costs = bag.GetMutableMap("Costs");
    REQUIRE(costs);
    FieldValue key = BagValue(allocator, ValueKind::Int32);
    FieldValue cost = BagValue(allocator, ValueKind::Utf8String);
    key.signedInteger = 7;
    REQUIRE(cost.string.TryAssign("seven"));
    REQUIRE(costs.Value().Set(key, cost));
    key.signedInteger = -1;
    REQUIRE(cost.string.TryAssign("minus"));
    REQUIRE(costs.Value().Set(key, cost));
}

template <class T>
bool HasValue(const Result<T>& result, const T& expected) noexcept {
    return result && result.Value() == expected;
}

// FillAllKinds의 값을 확인한다(self = 복원한 객체).
void CheckAllKinds(const PropertyBag& bag, Allocator& allocator, Name tag,
                   ObjectHandle self) noexcept {
    REQUIRE(bag.Descs().Size() == AllKindCount);
    const PropertyBagPropertyDesc* costs = bag.FindDescById(CostsId);
    REQUIRE(costs);
    CHECK(costs->name.View() == "Costs" && costs->container == PropertyBagContainerType::Map &&
          costs->keyType == PropertyBagPropertyType::Int32 &&
          costs->valueType == PropertyBagPropertyType::String);
    CHECK(HasValue(bag.GetBool("Flag"), true));
    CHECK(HasValue(bag.GetInt64("Small"), int64{-5}));
    CHECK(HasValue(bag.GetInt64("Count"), int64{42}));
    CHECK(HasValue(bag.GetUInt64("Big"), uint64{1} << 40));
    CHECK(HasValue(bag.GetFloat64("Speed"), 2.5));
    CHECK(HasValue(bag.GetFloat64("Ratio"), -0.125));
    CHECK(HasValue(bag.GetString("Label"), StringView("spot")));
    CHECK(HasValue(bag.GetName("Tag"), tag));
    auto caption = bag.GetText("Caption");
    CHECK(caption && caption.Value().IsIdentical(Text::FromValue("hello")));
    CHECK(HasValue(bag.GetEnum("Color", GeneratedType<MapColor>::Id()),
                   static_cast<int64>(MapColor::Blue)));
    auto point = bag.GetStruct("Point", TypeIdOf<InstancedPoint>());
    REQUIRE(point);
    const auto* loadedPoint = static_cast<const InstancedPoint*>(point.Value());
    CHECK(loadedPoint->x == 3 && loadedPoint->y == -4 && loadedPoint->label.View() == "pin");
    FieldValue read(allocator);
    REQUIRE(bag.GetValue("Kind", read));
    CHECK(read.guid == TypeIdOf<PropertyBagHolder>());
    REQUIRE(bag.GetValue("Asset", read));
    CHECK(read.guid == RockAsset && read.string.View() == "Main.Rock");
    REQUIRE(bag.GetValue("Target", read));
    CHECK(read.reference == self);

    auto speeds = bag.GetArray("Speeds");
    REQUIRE(speeds && speeds.Value().Num() == 2);
    REQUIRE(speeds.Value().GetValue(1, read));
    CHECK(read.float32 == -2.0f);
    auto labels = bag.GetSet("Labels");
    REQUIRE(labels && labels.Value().Num() == 2);
    FieldValue label = BagValue(allocator, ValueKind::Utf8String);
    REQUIRE(label.string.TryAssign("a"));
    CHECK(HasValue(labels.Value().Contains(label), true));
    auto costMap = bag.GetMap("Costs");
    REQUIRE(costMap && costMap.Value().Num() == 2);
    FieldValue key = BagValue(allocator, ValueKind::Int32);
    key.signedInteger = -1;
    REQUIRE(costMap.Value().Find(key, read));
    CHECK(read.string.View() == "minus");
}

// 모든 묶음 자리를 채운다: value = 모든 종류, spare 비어 있음, list = [Count 7, 비어 있음,
// Count 8], fixed = [Count 9, 비어 있음], table = {3: Count 10, 5: 비어 있음}, host = {Count 11,
// 6}.
void FillHolder(ObjectRegistry& objects, Allocator& allocator, ObjectHandle holder,
                Name tag) noexcept {
    auto descs = AllKindDescs(allocator);
    WithHolder(objects, holder, [&](PropertyBagHolder& value) noexcept {
        Describe(objects, value.value, descs.View());
        FillAllKinds(value.value, allocator, tag, holder);
        REQUIRE(value.list.TryEmplaceBack());
        REQUIRE(value.list.TryEmplaceBack());
        REQUIRE(value.list.TryEmplaceBack());
        CountBag(objects, allocator, value.list[0], 7);
        CountBag(objects, allocator, value.list[2], 8);
        CountBag(objects, allocator, value.fixed[0], 9);
        REQUIRE(value.table.Insert(3u, PropertyBag()));
        CountBag(objects, allocator, *value.table.Find(3u), 10);
        REQUIRE(value.table.Insert(5u, PropertyBag()));
        CountBag(objects, allocator, value.host.bag, 11);
        value.host.count = 6;
    });
}

void CheckHolder(ObjectRegistry& objects, Allocator& allocator, ObjectHandle holder,
                 Name tag) noexcept {
    WithHolder(objects, holder, [&](PropertyBagHolder& value) noexcept {
        CheckAllKinds(value.value, allocator, tag, holder);
        CHECK(value.spare.IsEmpty());
        REQUIRE(value.list.Size() == 3);
        CHECK(HasValue(value.list[0].GetInt64("Count"), int64{7}));
        CHECK(value.list[1].IsEmpty());
        CHECK(HasValue(value.list[2].GetInt64("Count"), int64{8}));
        CHECK(HasValue(value.fixed[0].GetInt64("Count"), int64{9}));
        CHECK(value.fixed[1].IsEmpty());
        REQUIRE(value.table.Count() == 2);
        CHECK(value.table.Find(3u) && HasValue(value.table.Find(3u)->GetInt64("Count"), int64{10}));
        CHECK(value.table.Find(5u) && value.table.Find(5u)->IsEmpty());
        CHECK(HasValue(value.host.bag.GetInt64("Count"), int64{11}));
        CHECK(value.host.count == 6u);
        // 같은 서술의 묶음은 한 배치를 쓴다.
        CHECK(value.list[0].StructType().Id() == value.host.bag.StructType().Id());
    });
}

// 묶음 필드 payload를 쓴다(서술 수 0이면 Record 없음, schema 0이면 서술에서 다시 계산한 배치 ID).
Array<uint8> BagPayload(Allocator& allocator, Span<const PropertyBagPropertyDesc> descs,
                        Span<const FieldBytes> members, uint8 version = PropertyBagFormatVersion,
                        Guid schema = Guid{}) noexcept {
    ArchiveWriter out(allocator);
    auto writer =
        PropertyBagWireWriter::Begin(out, false, version, static_cast<uint32>(descs.Size()));
    if (!writer) {
        platform::Fatal("test bag payload begin failed");
    }

    for (const PropertyBagPropertyDesc& desc : descs) {
        PropertyBagWireDesc wire;
        wire.id = desc.id;
        wire.name = desc.name.View();
        wire.valueType = static_cast<uint8>(desc.valueType);
        wire.valueTypeId = desc.valueTypeId;
        wire.container = static_cast<uint8>(desc.container);
        wire.keyType = static_cast<uint8>(desc.keyType);
        wire.keyTypeId = desc.keyTypeId;
        if (!writer.Value().AddDesc(wire)) {
            platform::Fatal("test bag payload desc failed");
        }
    }

    if (descs.Size() != 0) {
        const Guid layout = schema == Guid{} ? PropertyBagLayouts::TypeIdOf(descs) : schema;
        auto record = RecordOf(allocator, layout, 1, members);
        if (!out.WriteRaw(record.View())) {
            platform::Fatal("test bag payload record failed");
        }
    }

    if (!writer.Value().End()) {
        platform::Fatal("test bag payload end failed");
    }

    return out.TakeBytes();
}

// PropertyBagHolder 노드 하나짜리 그래프다.
Array<uint8> BagHolderGraph(Allocator& allocator, Span<const FieldBytes> fields) noexcept {
    auto record = RecordOf(allocator, TypeIdOf<PropertyBagHolder>(),
                           TypeOf<PropertyBagHolder>().version, fields);
    auto graph = test::graph::Single(allocator, TypeIdOf<PropertyBagHolder>(), record.View());
    if (!graph) {
        platform::Fatal("test graph build failed");
    }

    return Move(graph.Value());
}

// value 필드 payload가 content인 그래프다.
Array<uint8> BagValueGraph(Allocator& allocator, Span<const uint8> content) noexcept {
    const FieldBytes fields[] = {
        {FieldOf<PropertyBagHolder>("value"), static_cast<uint32>(WireType::PropertyBag), content}};
    return BagHolderGraph(allocator, fields);
}

// 저장한 그래프의 첫 노드 Record에서 field 값 payload를 꺼낸다.
Span<const uint8> SavedPayload(Allocator& allocator, Span<const uint8> graph,
                               Array<GraphNodeTableEntry>& nodes, Guid field) noexcept {
    if (!ReadGraphNodeTable(allocator, graph, ObjectGraphLimits{}, nodes) || nodes.Size() == 0) {
        platform::Fatal("test graph node table read failed");
    }

    const uint32 version = TypeOf<PropertyBagHolder>().version;
    auto reader = RecordReader::Open(allocator, nodes[0].record, TypeIdOf<PropertyBagHolder>(),
                                     version, version);
    if (!reader) {
        platform::Fatal("test graph record open failed");
    }

    auto found = reader.Value().Find(field);
    if (!found) {
        platform::Fatal("test graph field missing");
    }

    return found.Value().payload;
}

// Soft 참조 수집을 기록한다.
struct SoftRecorder final : FieldCodecHooks {
    Result<void> CollectSoftReference(const SoftReferenceInfo& info) noexcept override {
        ++count;
        asset = info.asset;
        expectedType = info.expectedType;
        steps = static_cast<uint32>(info.path.Size());
        if (steps == 2) {
            first = info.path[0].fieldId;
            second = info.path[1].fieldId;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
    AssetId asset{};
    TypeId expectedType{};
    uint32 steps = 0;
    Guid first{};
    Guid second{};
};

// 다른 스레드에서 단계형 복원 1단계(Validate)를 부른다.
struct OffThreadValidate {
    ObjectGraphStage* stage = nullptr;
    Span<const uint8> bytes;
    ErrorCode result = ErrorCode::None;

    static void Run(void* user) noexcept {
        auto& self = *static_cast<OffThreadValidate*>(user);
        ObjectGraphInput input;
        input.bytes = self.bytes;
        self.result = ErrorOf(self.stage->Validate(input));
    }
};

ErrorCode ValidateOffThread(Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
                            Span<const uint8> bytes) noexcept {
    ObjectGraphStage stage(allocator, objects, types, objects.OwnerAccess(), {});
    OffThreadValidate worker{&stage, bytes, ErrorCode::None};
    platform::Thread thread;
    if (thread.Start(&OffThreadValidate::Run, &worker) != platform::ThreadStatus::Success ||
        thread.Join() != platform::ThreadStatus::Success) {
        platform::Fatal("test thread failed");
    }

    return worker.result;
}

} // namespace

// 모든 서술 종류·컨테이너와 모든 자리(필드·Array 원소·정적 배열 원소·Map 값·struct 멤버)의 묶음과
// 비어 있음이 그대로 왕복하고(같은 그래프 안 weak 값은 복원 객체로), 복원한 그래프를 다시 저장하면
// byte가 같다. 참조만 저장(LP3f)도 묶음 필드를 방문한다.
TEST(PropertyBagGraph_RoundTripAllKindsAndPositions) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize(NamePoolConfig{}));
    auto tag = names.TryIntern("Socket_7");
    REQUIRE(tag);
    TypeRegistry types(allocator);
    REQUIRE(RegisterBagFixture(types));
    {
        ObjectRegistry source(allocator, types, {0x504247, 1}, NamesOption(names));
        ObjectRegistry target(allocator, types, {0x504247, 2}, NamesOption(names));
        {
            RootRef<PropertyBagHolder> holder = NewHolder(source);
            FillHolder(source, allocator, holder.Handle(), tag.Value());
            CheckHolder(source, allocator, holder.Handle(), tag.Value());
            auto saved = SaveObjectGraph(allocator, source, source.OwnerAccess(), holder.Handle());
            REQUIRE(saved);
            CHECK(test::references_only::MatchesFullSave(allocator, source, holder.Handle(), {},
                                                         nullptr));
            auto loaded = LoadObjectGraph(allocator, target, types, target.OwnerAccess(),
                                          saved.Value().View());
            REQUIRE(loaded);
            CheckHolder(target, allocator, loaded.Value().Handle(), tag.Value());
            auto again =
                SaveObjectGraph(allocator, target, target.OwnerAccess(), loaded.Value().Handle());
            REQUIRE(again);
            CHECK(test::graph::SameBytes(saved.Value().View(), again.Value().View()));
        }

        REQUIRE(source.Shutdown(source.OwnerAccess()));
        REQUIRE(target.Shutdown(target.OwnerAccess()));
    }

    CHECK(ShutdownTypes(types));
}

// 필드 자리 wire: 저장한 payload는 손으로 조립한 {버전 1, 서술 수, 서술, Record(schema = 서술에서
// 계산한 배치 ID)}와 byte가 같고, 빈 묶음은 {1, 0, 0, 0, 0}이다. 손으로 조립한 payload를 읽으면
// 서술 id·이름과 값이 그대로다(Record에 없는 멤버는 배치 기본 값).
TEST(PropertyBagGraph_FieldWireMatchesHandAssembly) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterBagFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x504247, 3});
        auto descs = OneDesc(allocator, CountId, "Count", PropertyBagPropertyType::Int32);
        auto value = I64Payload(allocator, 42);
        const FieldBytes members[] = {{CountId, static_cast<uint32>(WireType::I64), value.View()}};
        auto hand = BagPayload(allocator, descs.View(), members);
        {
            RootRef<PropertyBagHolder> holder = NewHolder(objects);
            WithHolder(objects, holder.Handle(), [&](PropertyBagHolder& target) noexcept {
                CountBag(objects, allocator, target.value, 42);
            });

            auto saved =
                SaveObjectGraph(allocator, objects, objects.OwnerAccess(), holder.Handle());
            REQUIRE(saved);
            Array<GraphNodeTableEntry> nodes(allocator);
            CHECK(test::graph::SameBytes(SavedPayload(allocator, saved.Value().View(), nodes,
                                                      FieldOf<PropertyBagHolder>("value")),
                                         hand.View()));
            Array<GraphNodeTableEntry> spareNodes(allocator);
            const uint8 emptyBag[] = {PropertyBagFormatVersion, 0, 0, 0, 0};
            CHECK(test::graph::SameBytes(SavedPayload(allocator, saved.Value().View(), spareNodes,
                                                      FieldOf<PropertyBagHolder>("spare")),
                                         emptyBag));
        }

        auto graph = BagValueGraph(allocator, hand.View());
        auto loaded =
            LoadObjectGraph(allocator, objects, types, objects.OwnerAccess(), graph.View());
        REQUIRE(loaded);
        WithHolder(objects, loaded.Value().Handle(), [](PropertyBagHolder& target) noexcept {
            REQUIRE(target.value.Descs().Size() == 1);
            CHECK(target.value.Descs()[0].id == CountId &&
                  target.value.Descs()[0].name.View() == "Count");
            CHECK(HasValue(target.value.GetInt64("Count"), int64{42}));
        });

        loaded.Value().Reset();
        auto defaults = BagPayload(allocator, descs.View(), {});
        auto defaultGraph = BagValueGraph(allocator, defaults.View());
        auto defaulted =
            LoadObjectGraph(allocator, objects, types, objects.OwnerAccess(), defaultGraph.View());
        REQUIRE(defaulted);
        WithHolder(objects, defaulted.Value().Handle(), [](PropertyBagHolder& target) noexcept {
            CHECK(HasValue(target.value.GetInt64("Count"), int64{0}));
        });

        defaulted.Value().Reset();
        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
    }

    CHECK(ShutdownTypes(types));
}

// 저장 데이터 손상은 정책과 무관하게 CorruptData다: 모르는 형식 버전(빈 묶음 포함), Record
// schema가 서술에서 계산한 배치 ID와 다름, 서술 규칙 위반(빈 이름·같은 id·모르는 종류 번호·종류와
// 다른 레코드의 type id·담을 수 없는 struct·깊이 초과 struct).
TEST(PropertyBagGraph_CorruptPayloadsAreRejected) {
    using Type = PropertyBagPropertyType;
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterBagFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x504247, 4});
        ObjectGraphLoadOptions lenient;
        lenient.policy.unknownStructType = UnknownStructTypePolicy::ReportAndClear;
        Recorder recorder;
        lenient.hooks = &recorder;
        const auto rejects = [&](Span<const uint8> payload) noexcept {
            auto graph = BagValueGraph(allocator, payload);
            auto loaded = LoadObjectGraph(allocator, objects, types, objects.OwnerAccess(),
                                          graph.View(), lenient);
            CHECK(!loaded && loaded.Error() == ErrorCode::CorruptData);
        };

        auto count = OneDesc(allocator, CountId, "Count", Type::Int32);
        rejects(BagPayload(allocator, count.View(), {}, 2).View());
        const uint8 emptyNextVersion[] = {2, 0, 0, 0, 0};
        rejects(emptyNextVersion);
        rejects(BagPayload(allocator, count.View(), {}, PropertyBagFormatVersion, Guid{0x5242, 99})
                    .View());

        rejects(
            BagPayload(allocator, OneDesc(allocator, CountId, "", Type::Int32).View(), {}).View());
        Array<PropertyBagPropertyDesc> twice(allocator);
        PushDesc(twice, BagDesc(allocator, CountId, "Count", Type::Int32));
        PushDesc(twice, BagDesc(allocator, CountId, "Other", Type::Int32));
        rejects(BagPayload(allocator, twice.View(), {}).View());
        rejects(BagPayload(allocator,
                           OneDesc(allocator, CountId, "Count", static_cast<Type>(99)).View(), {})
                    .View());
        rejects(
            BagPayload(
                allocator,
                OneDesc(allocator, ColorId, "Color", Type::Enum, TypeIdOf<InstancedPoint>()).View(),
                {})
                .View());
        rejects(BagPayload(
                    allocator,
                    OneDesc(allocator, PointId, "Host", Type::Struct, TypeIdOf<PropertyBagHost>())
                        .View(),
                    {})
                    .View());
        rejects(BagPayload(
                    allocator,
                    OneDesc(allocator, DeepId, "Deep", Type::Struct, TypeIdOf<InstancedDepth16>())
                        .View(),
                    {})
                    .View());
        CHECK(recorder.count == 0);
        CHECK(objects.Stats().liveObjects == 0);
        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
    }

    CHECK(ShutdownTypes(types));
}

// 서술이 가리키는 enum이 복원 쪽에 없으면 decode 정책 unknownStructType을 따른다: Reject(기본)는
// NotFound, ReportAndClear는 진단 hook이 없으면 InvalidArgument이고, 있으면 그 묶음마다
// UnknownStructType(valueType = 묶음 배치 ID, 경로 = [value]·[list[0]]·[table[3]]·[host, bag])을
// 내고 비운다 — 다른 묶음은 그대로다.
TEST(PropertyBagGraph_UnknownEnumFollowsDecodePolicy) {
    SystemAllocator allocator;
    TypeRegistry sourceTypes(allocator);
    TypeRegistry targetTypes(allocator);
    REQUIRE(RegisterBagFixture(sourceTypes));
    REQUIRE(RegisterBagFixture(targetTypes, false));
    {
        ObjectRegistry source(allocator, sourceTypes, {0x504247, 5});
        ObjectRegistry target(allocator, targetTypes, {0x504247, 6});
        RootRef<PropertyBagHolder> holder = NewHolder(source);
        WithHolder(source, holder.Handle(), [&](PropertyBagHolder& value) noexcept {
            ColorBag(source, allocator, value.value);
            REQUIRE(value.list.TryEmplaceBack());
            REQUIRE(value.list.TryEmplaceBack());
            ColorBag(source, allocator, value.list[0]);
            CountBag(source, allocator, value.list[1], 2);
            CountBag(source, allocator, value.fixed[0], 3);
            REQUIRE(value.table.Insert(3u, PropertyBag()));
            ColorBag(source, allocator, *value.table.Find(3u));
            ColorBag(source, allocator, value.host.bag);
        });

        auto bytes = SaveObjectGraph(allocator, source, source.OwnerAccess(), holder.Handle());
        REQUIRE(bytes);
        auto rejected = LoadObjectGraph(allocator, target, targetTypes, target.OwnerAccess(),
                                        bytes.Value().View());
        CHECK(!rejected && rejected.Error() == ErrorCode::NotFound);

        ObjectGraphLoadOptions silent;
        silent.policy.unknownStructType = UnknownStructTypePolicy::ReportAndClear;
        auto unreported = LoadObjectGraph(allocator, target, targetTypes, target.OwnerAccess(),
                                          bytes.Value().View(), silent);
        CHECK(!unreported && unreported.Error() == ErrorCode::InvalidArgument);
        CHECK(target.Stats().liveObjects == 0);

        Recorder recorder;
        ObjectGraphLoadOptions reported = silent;
        reported.hooks = &recorder;
        auto loaded = LoadObjectGraph(allocator, target, targetTypes, target.OwnerAccess(),
                                      bytes.Value().View(), reported);
        REQUIRE(loaded);
        auto colorDescs = OneDesc(allocator, ColorId, "Color", PropertyBagPropertyType::Enum,
                                  GeneratedType<MapColor>::Id());
        const TypeId layout = PropertyBagLayouts::TypeIdOf(colorDescs.View());
        REQUIRE(recorder.count == 4);
        uint32 nested = 0;
        for (uint32 index = 0; index < recorder.count; ++index) {
            CHECK(recorder.entries[index].kind == FieldDiagnosticKind::UnknownStructType);
            CHECK(recorder.entries[index].valueType == layout);
            if (recorder.entries[index].steps == 2) {
                ++nested;
                CHECK(recorder.entries[index].path[0].fieldId ==
                      FieldOf<PropertyBagHolder>("host"));
                CHECK(recorder.entries[index].path[1].fieldId == FieldOf<PropertyBagHost>("bag"));
            } else {
                CHECK(recorder.entries[index].steps == 1);
            }
        }

        CHECK(nested == 1);
        WithHolder(target, loaded.Value().Handle(), [](PropertyBagHolder& value) noexcept {
            CHECK(value.value.IsEmpty());
            REQUIRE(value.list.Size() == 2);
            CHECK(value.list[0].IsEmpty());
            CHECK(HasValue(value.list[1].GetInt64("Count"), int64{2}));
            CHECK(HasValue(value.fixed[0].GetInt64("Count"), int64{3}));
            CHECK(value.table.Find(3u) && value.table.Find(3u)->IsEmpty());
            CHECK(value.host.bag.IsEmpty());
        });

        loaded.Value().Reset();
        holder.Reset();
        REQUIRE(source.Shutdown(source.OwnerAccess()));
        REQUIRE(target.Shutdown(target.OwnerAccess()));
    }

    CHECK(ShutdownTypes(sourceTypes));
    CHECK(ShutdownTypes(targetTypes));
}

// 깊이 합: 위치 깊이 + 묶음 struct 깊이(멤버 struct 깊이 + 1) ≤ 16. 깊이 15 struct 멤버의 묶음(깊이
// 16)은 최상위 필드(위치 0)에서 왕복하고, struct 멤버 host.bag(위치 1)에서는 저장이
// InvalidArgument, 같은 내용을 담은 파일은 decode 1단계가 InvalidArgument로 거부한다.
TEST(PropertyBagGraph_DepthSumIsCheckedOnEncodeAndDecode) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterBagFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x504247, 7});
        auto deep = OneDesc(allocator, DeepId, "Deep", PropertyBagPropertyType::Struct,
                            TypeIdOf<InstancedDepth15>());
        RootRef<PropertyBagHolder> holder = NewHolder(objects);
        WithHolder(objects, holder.Handle(), [&](PropertyBagHolder& value) noexcept {
            Describe(objects, value.value, deep.View());
        });

        auto saved = SaveObjectGraph(allocator, objects, objects.OwnerAccess(), holder.Handle());
        REQUIRE(saved);
        auto loaded =
            LoadObjectGraph(allocator, objects, types, objects.OwnerAccess(), saved.Value().View());
        REQUIRE(loaded);
        WithHolder(objects, loaded.Value().Handle(), [](PropertyBagHolder& value) noexcept {
            CHECK(value.value.FindDescById(DeepId) != nullptr);
        });

        loaded.Value().Reset();
        WithHolder(objects, holder.Handle(), [&](PropertyBagHolder& value) noexcept {
            Describe(objects, value.host.bag, deep.View());
        });

        auto tooDeep = SaveObjectGraph(allocator, objects, objects.OwnerAccess(), holder.Handle());
        CHECK(!tooDeep && tooDeep.Error() == ErrorCode::InvalidArgument);

        auto content = BagPayload(allocator, deep.View(), {});
        const FieldBytes hostFields[] = {{FieldOf<PropertyBagHost>("bag"),
                                          static_cast<uint32>(WireType::PropertyBag),
                                          content.View()}};
        auto host = RecordOf(allocator, TypeIdOf<PropertyBagHost>(), 1, hostFields);
        const FieldBytes holderFields[] = {{FieldOf<PropertyBagHolder>("host"),
                                            static_cast<uint32>(WireType::Record), host.View()}};
        auto graph = BagHolderGraph(allocator, holderFields);
        auto rejected =
            LoadObjectGraph(allocator, objects, types, objects.OwnerAccess(), graph.View());
        CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);

        auto top = BagValueGraph(allocator, content.View());
        auto accepted =
            LoadObjectGraph(allocator, objects, types, objects.OwnerAccess(), top.View());
        REQUIRE(accepted);
        accepted.Value().Reset();
        holder.Reset();
        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
    }

    CHECK(ShutdownTypes(types));
}

// 배치 등록은 생성 스레드 전용이다: 다른 스레드의 1단계는 배치가 없으면 WrongThread이고, 생성
// 스레드가 같은 서술의 배치를 연 뒤에는 그 배치를 열어 통과한다. 생성 스레드 1단계는 배치를
// 등록한다.
TEST(PropertyBagGraph_OffThreadValidateNeedsRegisteredLayout) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterBagFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x504247, 8});
        auto descs = OneDesc(allocator, CountId, "Count", PropertyBagPropertyType::Int32);
        auto value = I64Payload(allocator, 5);
        const FieldBytes members[] = {{CountId, static_cast<uint32>(WireType::I64), value.View()}};
        auto payload = BagPayload(allocator, descs.View(), members);
        auto graph = BagValueGraph(allocator, payload.View());
        CHECK(ValidateOffThread(allocator, objects, types, graph.View()) == ErrorCode::WrongThread);

        PropertyBag held;
        Describe(objects, held, descs.View());
        CHECK(ValidateOffThread(allocator, objects, types, graph.View()) == ErrorCode::None);
        held.Reset();
        REQUIRE(types.PropertyBags().Collect());
        CHECK(ValidateOffThread(allocator, objects, types, graph.View()) == ErrorCode::WrongThread);

        auto loaded =
            LoadObjectGraph(allocator, objects, types, objects.OwnerAccess(), graph.View());
        REQUIRE(loaded);
        CHECK(ValidateOffThread(allocator, objects, types, graph.View()) == ErrorCode::None);
        loaded.Value().Reset();
        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
    }

    CHECK(ShutdownTypes(types));
}

// 복원한 묶음의 배치는 담긴 enum의 lease를 쥐므로 그 enum의 Unregister는 Busy이고(저장한 쪽
// 객체는 이미 없다), 객체를 거두고 배치를 회수한 뒤에는 된다.
TEST(PropertyBagGraph_LayoutLeaseKeepsRegistration) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    auto token = GeneratedType<MapColor>::Register(types);
    REQUIRE(token);
    REQUIRE(RegisterBagFixture(types, false));
    Array<uint8> saved(allocator);
    {
        ObjectRegistry source(allocator, types, {0x504247, 9});
        RootRef<PropertyBagHolder> holder = NewHolder(source);
        WithHolder(source, holder.Handle(), [&](PropertyBagHolder& value) noexcept {
            ColorBag(source, allocator, value.value);
        });

        auto bytes = SaveObjectGraph(allocator, source, source.OwnerAccess(), holder.Handle());
        REQUIRE(bytes);
        saved = Move(bytes.Value());
        holder.Reset();
        REQUIRE(source.Shutdown(source.OwnerAccess()));
    }

    REQUIRE(types.PropertyBags().Collect());
    {
        ObjectRegistry target(allocator, types, {0x504247, 10});
        auto loaded = LoadObjectGraph(allocator, target, types, target.OwnerAccess(), saved.View());
        REQUIRE(loaded);
        REQUIRE(types.PropertyBags().Collect());
        CHECK(ErrorOf(types.Unregister(token.Value())) == ErrorCode::Busy);
        loaded.Value().Reset();
        REQUIRE(target.Shutdown(target.OwnerAccess()));
    }

    REQUIRE(types.PropertyBags().Collect());
    CHECK(types.Unregister(token.Value()));
    CHECK(ShutdownTypes(types));
}

// 묶음 SoftObject 값은 저장·복원 모두 Soft 수집 hook에 한 번씩 온다(경로 = [value, 서술 id], 기대
// 형식 = 서술 type id).
TEST(PropertyBagGraph_SoftReferencesAreCollected) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterBagFixture(types));
    {
        ObjectRegistry source(allocator, types, {0x504247, 11});
        ObjectRegistry target(allocator, types, {0x504247, 12});
        {
            RootRef<PropertyBagHolder> holder = NewHolder(source);
            auto descs = OneDesc(allocator, SoftId, "Asset", PropertyBagPropertyType::SoftObject,
                                 TypeIdOf<PropertyBagHolder>());
            WithHolder(source, holder.Handle(), [&](PropertyBagHolder& value) noexcept {
                Describe(source, value.value, descs.View());
                FieldValue soft = BagValue(allocator, ValueKind::SoftObjectReference);
                soft.guid = RockAsset;
                REQUIRE(soft.string.TryAssign("Main.Rock"));
                REQUIRE(value.value.SetValue("Asset", soft));
            });

            SoftRecorder saveHooks;
            ObjectGraphSaveOptions saveOptions;
            saveOptions.hooks = &saveHooks;
            auto saved = SaveObjectGraph(allocator, source, source.OwnerAccess(), holder.Handle(),
                                         saveOptions);
            REQUIRE(saved);
            CHECK(saveHooks.count == 1 && saveHooks.asset == AssetId{RockAsset});
            CHECK(saveHooks.expectedType == TypeIdOf<PropertyBagHolder>());
            CHECK(saveHooks.steps == 2 && saveHooks.first == FieldOf<PropertyBagHolder>("value") &&
                  saveHooks.second == SoftId);

            SoftRecorder loadHooks;
            ObjectGraphLoadOptions loadOptions;
            loadOptions.hooks = &loadHooks;
            auto loaded = LoadObjectGraph(allocator, target, types, target.OwnerAccess(),
                                          saved.Value().View(), loadOptions);
            REQUIRE(loaded);
            CHECK(loadHooks.count == 1 && loadHooks.asset == AssetId{RockAsset});
            CHECK(loadHooks.steps == 2 && loadHooks.second == SoftId);
        }

        REQUIRE(source.Shutdown(source.OwnerAccess()));
        REQUIRE(target.Shutdown(target.OwnerAccess()));
    }

    CHECK(ShutdownTypes(types));
}

namespace {

// ObjectRecord 걷기 시험의 대상 수다(첫 번호 i + 1, 둘째 번호 (i + 1) % 3 + 1).
constexpr uint32 BagTargetCount = 3;
// 다섯 자리(value·list[0]·fixed[1]·table[3]·host.bag)마다 weak 참조 하나다.
constexpr usize BagReferenceCount = 5;
constexpr char BagTargetName[] = "Target";
constexpr usize BagTargetNameSize = sizeof(BagTargetName) - 1;

struct BagNumbering {
    ObjectHandle targets[BagTargetCount]{};
    bool second = false;
};

Result<uint32> BagNumberOf(ObjectHandle target, bool, void* user) noexcept {
    const BagNumbering& numbering = *static_cast<const BagNumbering*>(user);
    for (uint32 index = 0; index < BagTargetCount; ++index) {
        if (numbering.targets[index] == target) {
            const uint32 first = index + 1;
            return Result<uint32>::Success(numbering.second ? first % BagTargetCount + 1 : first);
        }
    }

    return Result<uint32>::Failure(ErrorCode::NotFound);
}

// 첫 번호 → 둘째 번호다.
Result<uint32> BagRenumber(uint32 wire, void*) noexcept {
    return Result<uint32>::Success(wire % BagTargetCount + 1);
}

Result<void> BagCountNumber(uint32, void* user) noexcept {
    ++*static_cast<usize*>(user);
    return Result<void>::Success();
}

Result<Array<uint8>> BagEncode(Allocator& allocator, ObjectRegistry& objects, ObjectHandle object,
                               BagNumbering& numbering) noexcept {
    ObjectRecordReferences references;
    references.number = &BagNumberOf;
    references.user = &numbering;
    return EncodeObjectRecord(allocator, objects, objects.OwnerAccess(), object, references,
                              ObjectRecordOptions{});
}

// Object 속성 하나(Target = target의 weak 참조)의 묶음을 bag에 둔다.
void TargetBag(ObjectRegistry& objects, Allocator& allocator, PropertyBag& bag,
               ObjectHandle target) noexcept {
    auto descs = OneDesc(allocator, TargetId, "Target", PropertyBagPropertyType::Object,
                         TypeIdOf<PropertyBagHolder>());
    Describe(objects, bag, descs.View());
    FieldValue weak = BagValue(allocator, ValueKind::WeakObjectReference);
    weak.reference = target;
    REQUIRE(bag.SetValue("Target", weak));
}

// 다섯 자리 묶음에 대상 0·1·2·0·1을 둔다.
void FillTargetBags(ObjectRegistry& objects, Allocator& allocator, ObjectHandle holder,
                    const BagNumbering& numbering) noexcept {
    WithHolder(objects, holder, [&](PropertyBagHolder& value) noexcept {
        TargetBag(objects, allocator, value.value, numbering.targets[0]);
        REQUIRE(value.list.TryEmplaceBack());
        TargetBag(objects, allocator, value.list[0], numbering.targets[1]);
        TargetBag(objects, allocator, value.fixed[1], numbering.targets[2]);
        REQUIRE(value.table.Insert(3u, PropertyBag()));
        TargetBag(objects, allocator, *value.table.Find(3u), numbering.targets[0]);
        TargetBag(objects, allocator, value.host.bag, numbering.targets[1]);
    });
}

bool BagSameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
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

// record 안 첫 서술 이름 "Target"의 끝 글자를 바꾼다(길이는 그대로 — 배치 ID만 달라진다).
bool RenameFirstTarget(Array<uint8>& record) noexcept {
    for (usize at = 0; at + BagTargetNameSize <= record.Size(); ++at) {
        bool match = true;
        for (usize index = 0; index < BagTargetNameSize && match; ++index) {
            match = record[at + index] == static_cast<uint8>(BagTargetName[index]);
        }

        if (match) {
            record[at + BagTargetNameSize - 1] = static_cast<uint8>('x');
            return true;
        }
    }

    return false;
}

// 적용 쪽 번호 → handle이다(번호 i는 targets[i − 1], 밖은 CorruptData). weak 호출 수를 센다.
struct BagResolver {
    const BagNumbering* numbering = nullptr;
    usize weakCalls = 0;
};

Result<ObjectHandle> BagResolve(uint32 wire, bool weak, void* user) noexcept {
    auto& resolver = *static_cast<BagResolver*>(user);
    resolver.weakCalls += weak ? 1 : 0;
    if (wire == 0 || wire > BagTargetCount) {
        return Result<ObjectHandle>::Failure(ErrorCode::CorruptData);
    }

    return Result<ObjectHandle>::Success(resolver.numbering->targets[wire - 1]);
}

// record의 최상위 필드 name 단위를 부분 Record로 감싼다.
Array<uint8> BagUnitOf(Allocator& allocator, const TypeLease& lease, Span<const uint8> record,
                       const char* name) noexcept {
    const Guid path[] = {FieldOf<PropertyBagHolder>(name)};
    RecordUnit unit;
    bool found = false;
    if (!FindRecordUnit(allocator, record, path, unit, found) || !found) {
        platform::Fatal("PropertyBag partial record unit lookup failed");
    }

    auto made = MakeUnitRecord(allocator, lease, path, unit.wireType, unit.payload, 0);
    if (!made || made.Value().skipped) {
        platform::Fatal("PropertyBag partial record unit wrap failed");
    }

    return Move(made.Value().record);
}

// 묶음 Target 값이 target의 weak 참조인지다.
bool TargetIs(const PropertyBag& bag, Allocator& allocator, ObjectHandle target) noexcept {
    FieldValue read(allocator);
    return bag.GetValue("Target", read) && read.reference == target;
}

// 다른 스레드에서 참조 번호 다시 쓰기를 한다(생성 스레드 밖 — 배치를 등록하지 못한다).
struct OffThreadRewrite {
    Allocator* allocator = nullptr;
    TypeRegistry* types = nullptr;
    Span<uint8> record{};
    ErrorCode error = ErrorCode::None;
    ReferenceRewriteResult result{};

    static void Run(void* user) noexcept {
        auto& self = *static_cast<OffThreadRewrite*>(user);
        auto rewritten = RewriteRecordReferences(*self.allocator, *self.types, self.record,
                                                 &BagRenumber, nullptr);
        if (!rewritten) {
            self.error = rewritten.Error();
            return;
        }

        self.result = rewritten.Value();
    }
};

OffThreadRewrite RewriteOffThread(Allocator& allocator, TypeRegistry& types,
                                  Array<uint8>& record) noexcept {
    OffThreadRewrite worker;
    worker.allocator = &allocator;
    worker.types = &types;
    worker.record = Span<uint8>(record.Data(), record.Size());
    platform::Thread thread;
    if (thread.Start(&OffThreadRewrite::Run, &worker) != platform::ThreadStatus::Success ||
        thread.Join() != platform::ThreadStatus::Success) {
        platform::Fatal("test thread failed");
    }

    return worker;
}

// 스키마 없는 걷기 시험의 묶음 자리 수다(필드·Array 원소·Map 값·struct 멤버).
constexpr usize SchemaLessBagCount = 4;
constexpr Guid MovedAsset{0x5242, 78};
constexpr Guid MovedKind{0x5242, 79};

// Class(Kind)·SoftObject(Asset) 두 속성의 서술이다(대상 = PropertyBagHolder).
Array<PropertyBagPropertyDesc> KindAssetDescs(Allocator& allocator) noexcept {
    using Type = PropertyBagPropertyType;
    Array<PropertyBagPropertyDesc> descs(allocator);
    PushDesc(descs, BagDesc(allocator, KindId, "Kind", Type::Class, TypeIdOf<PropertyBagHolder>()));
    PushDesc(descs,
             BagDesc(allocator, SoftId, "Asset", Type::SoftObject, TypeIdOf<PropertyBagHolder>()));
    return descs;
}

// Kind = PropertyBagHolder, Asset = RockAsset("Main.Rock")인 묶음을 bag에 둔다.
void KindAssetBag(ObjectRegistry& objects, Allocator& allocator, PropertyBag& bag) noexcept {
    auto descs = KindAssetDescs(allocator);
    Describe(objects, bag, descs.View());
    FieldValue kind = BagValue(allocator, ValueKind::ClassReference);
    kind.guid = TypeIdOf<PropertyBagHolder>();
    REQUIRE(bag.SetValue("Kind", kind));
    FieldValue soft = BagValue(allocator, ValueKind::SoftObjectReference);
    soft.guid = RockAsset;
    REQUIRE(soft.string.TryAssign("Main.Rock"));
    REQUIRE(bag.SetValue("Asset", soft));
}

// RockAsset Soft 값의 수를 센다.
Result<void> BagCountRock(AssetId asset, StringView, void* user) noexcept {
    *static_cast<usize*>(user) += asset == AssetId{RockAsset} ? 1 : 0;
    return Result<void>::Success();
}

AssetId BagMoveAsset(void*, AssetId asset) noexcept {
    return asset == AssetId{RockAsset} ? AssetId{MovedAsset} : asset;
}

// PropertyBagHolder 클래스 값을 MovedKind로 바꾸고 부른 수를 센다.
Result<Guid> BagMoveKind(Guid value, void* user) noexcept {
    ++*static_cast<usize*>(user);
    return Result<Guid>::Success(value == TypeIdOf<PropertyBagHolder>() ? MovedKind : value);
}

} // namespace

// ObjectRecord 걷기(리플렉션 B9n — 28.3절): 참조 번호 다시 쓰기는 다섯 자리(필드·Array 원소·정적
// 배열 원소·Map 값·struct 멤버) 묶음 안 weak 참조를 모두 바꿔 둘째 번호 매기기 Record와 같은 byte가
// 된다. 결과는 그 배치를 쥔 값이 살아 있는지에 달리지 않는다: 배치가 없는 TypeRegistry에서도 생성
// 스레드면 배치를 등록해 같은 결과이고, 생성 스레드 밖에서 배치가 없으면 다섯 자리를 풀 수 없는
// 자리로 센다(바꾸지 않음). 서술 대상 enum이 없으면 풀 수 없는 자리, 서술 이름을 바꿔 배치 ID가
// schema와 어긋나면 CorruptData(버퍼 그대로)다. 스키마 없는 번호 훑기도 묶음 Record로 내려가 다섯
// 자리를 모두 찾는다(걸을 수 없는 자리 0).
TEST(PropertyBagGraph_ObjectRecordWalksBags) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    TypeRegistry bare(allocator);
    TypeRegistry cold(allocator);
    TypeRegistry colorless(allocator);
    REQUIRE(RegisterBagFixture(types));
    REQUIRE(RegisterBagFixture(bare));
    REQUIRE(RegisterBagFixture(cold));
    REQUIRE(RegisterBagFixture(colorless, false));
    {
        ObjectRegistry objects(allocator, types, {0x504247, 13});
        RootRef<PropertyBagHolder> targets[BagTargetCount] = {
            NewHolder(objects), NewHolder(objects), NewHolder(objects)};
        BagNumbering first;
        for (uint32 index = 0; index < BagTargetCount; ++index) {
            first.targets[index] = targets[index].Handle();
        }

        BagNumbering second = first;
        second.second = true;
        RootRef<PropertyBagHolder> holder = NewHolder(objects);
        FillTargetBags(objects, allocator, holder.Handle(), first);
        auto before = BagEncode(allocator, objects, holder.Handle(), first);
        auto after = BagEncode(allocator, objects, holder.Handle(), second);
        REQUIRE(before && after);
        CHECK(!BagSameBytes(before.Value().View(), after.Value().View()));

        Array<uint8> record(allocator);
        REQUIRE(record.TryAppend(before.Value().View()));
        auto rewritten = RewriteRecordReferences(
            allocator, types, Span<uint8>(record.Data(), record.Size()), &BagRenumber, nullptr);
        REQUIRE(rewritten);
        CHECK(rewritten.Value().changed == BagReferenceCount);
        CHECK(rewritten.Value().unknownMembers == 0);
        CHECK(BagSameBytes(record.View(), after.Value().View()));

        Array<uint8> offThread(allocator);
        REQUIRE(offThread.TryAppend(before.Value().View()));
        const OffThreadRewrite worker = RewriteOffThread(allocator, cold, offThread);
        CHECK(worker.error == ErrorCode::None);
        CHECK(worker.result.changed == 0);
        CHECK(worker.result.unknownMembers == BagReferenceCount);
        CHECK(BagSameBytes(offThread.View(), before.Value().View()));
        CHECK(cold.PropertyBags().Count() == 0);

        Array<uint8> fresh(allocator);
        REQUIRE(fresh.TryAppend(before.Value().View()));
        auto registered = RewriteRecordReferences(
            allocator, bare, Span<uint8>(fresh.Data(), fresh.Size()), &BagRenumber, nullptr);
        REQUIRE(registered);
        CHECK(registered.Value().changed == BagReferenceCount);
        CHECK(registered.Value().unknownMembers == 0);
        CHECK(BagSameBytes(fresh.View(), after.Value().View()));

        RootRef<PropertyBagHolder> colored = NewHolder(objects);
        WithHolder(objects, colored.Handle(), [&](PropertyBagHolder& value) noexcept {
            ColorBag(objects, allocator, value.value);
        });
        auto colorRecord = BagEncode(allocator, objects, colored.Handle(), first);
        REQUIRE(colorRecord);
        Array<uint8> noColor(allocator);
        REQUIRE(noColor.TryAppend(colorRecord.Value().View()));
        auto missingEnum = RewriteRecordReferences(allocator, colorless,
                                                   Span<uint8>(noColor.Data(), noColor.Size()),
                                                   &BagRenumber, nullptr);
        REQUIRE(missingEnum);
        CHECK(missingEnum.Value().changed == 0 && missingEnum.Value().unknownMembers == 1);
        colored = RootRef<PropertyBagHolder>();

        Array<uint8> renamed(allocator);
        REQUIRE(renamed.TryAppend(before.Value().View()));
        REQUIRE(RenameFirstTarget(renamed));
        Array<uint8> renamedCopy(allocator);
        REQUIRE(renamedCopy.TryAppend(renamed.View()));
        auto broken = RewriteRecordReferences(
            allocator, types, Span<uint8>(renamed.Data(), renamed.Size()), &BagRenumber, nullptr);
        CHECK(!broken && broken.Error() == ErrorCode::CorruptData);
        CHECK(BagSameBytes(renamed.View(), renamedCopy.View()));

        usize seen = 0;
        auto scanned = ScanWireNumbers(allocator, static_cast<uint32>(WireType::Record),
                                       before.Value().View(), &BagCountNumber, &seen);
        REQUIRE(scanned);
        CHECK(scanned.Value().numbers == BagReferenceCount && seen == BagReferenceCount);
        CHECK(scanned.Value().opaque == 0);

        holder = RootRef<PropertyBagHolder>();
        for (RootRef<PropertyBagHolder>& target : targets) {
            target = RootRef<PropertyBagHolder>();
        }

        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
    }

    CHECK(ShutdownTypes(types));
    CHECK(ShutdownTypes(bare));
    CHECK(ShutdownTypes(cold));
    CHECK(ShutdownTypes(colorless));
}

// 스키마 없는 걷기(리플렉션 B9n — 28.3절)는 네 자리(필드·Array 원소·Map 값·struct 멤버) 묶음
// Record로 내려간다: Soft 값 훑기는 네 값을 모두 찾고(걸을 수 없는 자리 0), Soft 값 바꾸기는 네
// 값을 모두 바꾸며, Guid 바꾸기는 배치 struct의 Class 값 네 개를 바꾼다.
TEST(PropertyBagGraph_SchemaLessWalksReachBagRecords) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterBagFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x504247, 15});
        RootRef<PropertyBagHolder> holder = NewHolder(objects);
        WithHolder(objects, holder.Handle(), [&](PropertyBagHolder& value) noexcept {
            KindAssetBag(objects, allocator, value.value);
            REQUIRE(value.list.TryEmplaceBack());
            KindAssetBag(objects, allocator, value.list[0]);
            REQUIRE(value.table.Insert(3u, PropertyBag()));
            KindAssetBag(objects, allocator, *value.table.Find(3u));
            KindAssetBag(objects, allocator, value.host.bag);
        });
        BagNumbering none;
        auto record = BagEncode(allocator, objects, holder.Handle(), none);
        REQUIRE(record);
        const auto recordWire = static_cast<uint32>(WireType::Record);

        usize rocks = 0;
        auto scanned = ScanWireSoftReferences(allocator, recordWire, record.Value().View(),
                                              &BagCountRock, &rocks);
        REQUIRE(scanned);
        CHECK(scanned.Value().values == SchemaLessBagCount && rocks == SchemaLessBagCount);
        CHECK(scanned.Value().opaque == 0);

        Array<uint8> moved(allocator);
        REQUIRE(moved.TryAppend(record.Value().View()));
        auto remapped = RewriteWireSoftReferences(
            allocator, recordWire, Span<uint8>(moved.Data(), moved.Size()), &BagMoveAsset, nullptr);
        REQUIRE(remapped);
        CHECK(remapped.Value().rewritten == SchemaLessBagCount && remapped.Value().opaque == 0);
        usize leftover = 0;
        REQUIRE(
            ScanWireSoftReferences(allocator, recordWire, moved.View(), &BagCountRock, &leftover));
        CHECK(leftover == 0);

        auto descs = KindAssetDescs(allocator);
        Array<uint8> kinds(allocator);
        REQUIRE(kinds.TryAppend(record.Value().View()));
        usize mapped = 0;
        auto changed = RewriteRecordGuids(allocator, Span<uint8>(kinds.Data(), kinds.Size()),
                                          PropertyBagLayouts::TypeIdOf(descs.View()), KindId,
                                          &BagMoveKind, &mapped);
        REQUIRE(changed);
        CHECK(changed.Value() == SchemaLessBagCount && mapped == SchemaLessBagCount);

        holder = RootRef<PropertyBagHolder>();
        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
    }

    CHECK(ShutdownTypes(types));
}

// 그래프의 묶음 배치를 모은다: 네 자리(필드·Array 원소·Map 값·struct 멤버)에서 찾고, 같은 배치와 빈
// 묶음은 담지 않는다. 모은 서술을 생성 스레드에서 등록해 쥐면 다른 스레드의 1단계가 통과한다.
TEST(PropertyBagGraph_CollectsLayoutsForOffThreadValidate) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterBagFixture(types));
    Array<uint8> saved(allocator);
    {
        ObjectRegistry source(allocator, types, {0x504247, 30});
        RootRef<PropertyBagHolder> holder = NewHolder(source);
        WithHolder(source, holder.Handle(), [&](PropertyBagHolder& value) noexcept {
            CountBag(source, allocator, value.value, 1);
            REQUIRE(value.list.TryEmplaceBack());
            REQUIRE(value.list.TryEmplaceBack());
            CountBag(source, allocator, value.list[0], 2);
            REQUIRE(value.table.Insert(3u, PropertyBag()));
            ColorBag(source, allocator, *value.table.Find(3u));
            KindAssetBag(source, allocator, value.host.bag);
        });
        ObjectGraphSaveOptions options;
        options.writeNodeTable = true;
        auto bytes =
            SaveObjectGraph(allocator, source, source.OwnerAccess(), holder.Handle(), options);
        REQUIRE(bytes);
        saved = Move(bytes.Value());
        holder.Reset();
        REQUIRE(source.Shutdown(source.OwnerAccess()));
    }

    REQUIRE(types.PropertyBags().Collect());
    REQUIRE(types.PropertyBags().Count() == 0);
    Array<Array<PropertyBagPropertyDesc>> layouts(allocator);
    REQUIRE(CollectGraphPropertyBags(allocator, saved.View(), ObjectGraphLimits{}, layouts));
    REQUIRE(layouts.Size() == 3);
    CHECK(types.PropertyBags().Count() == 0);
    {
        ObjectRegistry target(allocator, types, {0x504247, 31});
        CHECK(ValidateOffThread(allocator, target, types, saved.View()) == ErrorCode::WrongThread);
        Array<TypeLease> leases(allocator);
        for (const Array<PropertyBagPropertyDesc>& descs : layouts) {
            auto lease = types.PropertyBags().Acquire(descs.View());
            REQUIRE(lease);
            REQUIRE(leases.TryPushBack(Move(lease.Value())));
        }

        CHECK(ValidateOffThread(allocator, target, types, saved.View()) == ErrorCode::None);
        REQUIRE(target.Shutdown(target.OwnerAccess()));
    }

    // 잘린 그래프는 오류이고 out은 빈다.
    CHECK(!CollectGraphPropertyBags(allocator, saved.View().Slice(0, saved.Size() - 1),
                                    ObjectGraphLimits{}, layouts));
    CHECK(layouts.IsEmpty());
    CHECK(ScanWirePropertyBags(allocator, static_cast<uint32>(WireType::Record), saved.View(),
                               nullptr, nullptr)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(ShutdownTypes(types));
}

// 부분 Record 적용(리플렉션 B9n — PartialRecord 문맥도 배치 hook을 구현한다): 묶음 필드·묶음 배열
// 단위를 staged 객체에 쓰면 배치와 값이 원본과 같고, 묶음 안 weak 참조는 resolve 콜백(weak)으로
// 푼다.
TEST(PropertyBagGraph_PartialRecordAppliesBags) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterBagFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x504247, 14});
        RootRef<PropertyBagHolder> targets[BagTargetCount] = {
            NewHolder(objects), NewHolder(objects), NewHolder(objects)};
        BagNumbering numbering;
        for (uint32 index = 0; index < BagTargetCount; ++index) {
            numbering.targets[index] = targets[index].Handle();
        }

        RootRef<PropertyBagHolder> source = NewHolder(objects);
        FillTargetBags(objects, allocator, source.Handle(), numbering);
        auto full = BagEncode(allocator, objects, source.Handle(), numbering);
        REQUIRE(full);
        auto lease = types.Acquire(TypeIdOf<PropertyBagHolder>());
        REQUIRE(lease);
        const Array<uint8> valueUnit =
            BagUnitOf(allocator, lease.Value(), full.Value().View(), "value");
        const Array<uint8> listUnit =
            BagUnitOf(allocator, lease.Value(), full.Value().View(), "list");

        const ObjectAccessContext access = objects.OwnerAccess();
        ConstructionContext transaction(objects, access);
        auto staged = transaction.Create<PropertyBagHolder>(TypeIdOf<PropertyBagHolder>());
        REQUIRE(staged);
        BagResolver resolver;
        resolver.numbering = &numbering;
        PartialRecordReferences references;
        references.resolve = &BagResolve;
        references.user = &resolver;
        REQUIRE(ApplyPartialRecord(allocator, transaction, staged.Value(), valueUnit.View(),
                                   references));
        REQUIRE(ApplyPartialRecord(allocator, transaction, staged.Value(), listUnit.View(),
                                   references));
        // value와 list[0]의 weak 값 하나씩이다.
        CHECK(resolver.weakCalls == 2);
        auto committed = transaction.Commit();
        REQUIRE(committed);
        WithHolder(objects, committed.Value().Handle(), [&](PropertyBagHolder& value) noexcept {
            CHECK(TargetIs(value.value, allocator, numbering.targets[0]));
            CHECK(value.list.Size() == 1 &&
                  TargetIs(value.list[0], allocator, numbering.targets[1]));
            CHECK(value.spare.IsEmpty() && value.host.bag.IsEmpty());
        });

        committed.Value() = RootRef<Object>();
        source = RootRef<PropertyBagHolder>();
        for (RootRef<PropertyBagHolder>& target : targets) {
            target = RootRef<PropertyBagHolder>();
        }

        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
    }

    CHECK(ShutdownTypes(types));
}

// PropertyBag을 담은 struct(PropertyBagHost)는 InstancedStruct 내용이 될 수 없다(28.8절 B9n1 —
// 묶음 안 lease를 담긴 내용 기록에 둘 곳이 없다): 생성 형질이 참이라 정적 Emplace<T>는 컴파일에서
// 막히고, 실행 중 내용 검사가 거부하며 lease Emplace도 실패한다.
TEST(PropertyBagGraph_HostStructIsNotInstancedContent) {
    static_assert(GeneratedType<PropertyBagHost>::ContainsInstancedStruct);
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterBagFixture(types));
    {
        auto lease = types.AcquireValueType(TypeIdOf<PropertyBagHost>(), TypeKind::Struct);
        REQUIRE(lease);
        CHECK(lease.Value().Struct().ContainsInstancedStruct());
        CHECK(!detail::CheckInstancedStructContent(lease.Value().Struct()));
        InstancedStruct<> boxed;
        CHECK(!boxed.Emplace(Move(lease.Value()), allocator));
        CHECK(boxed.IsEmpty());
    }

    CHECK(ShutdownTypes(types));
}

} // namespace property_bag_graph_tests_file
