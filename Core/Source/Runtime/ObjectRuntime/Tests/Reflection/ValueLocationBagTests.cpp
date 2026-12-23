#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/IntegerWidthFixture.generated.h>
#include <ReflectionTestFixtures/MapFixture.generated.h>
#include <ReflectionTestFixtures/PropertyBagFixture.generated.h>
#include <ReflectionTestFixtures/TextFixture.generated.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Object/ExternalFieldOps.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyBagLayouts.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/SoftObjectRef.h>
#include <Object/TypeRegistry.h>
#include <Object/ValueLocation.h>
#include <Platform/Fatal.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 묶음(PropertyBag) root와 PropertyBag 멤버 안의 값 자리
// 시험이다(Docs/Design/StateTree/08-ParametersPropertyRef.ko.md 8.2·8.8절): 칸 값(수·enum·참조)의
// load·store와 정규형, 주소가 있는 멤버와 struct 안 경로, 생성 상자·형식 지움 Array의 원소·길이,
// 형식 지움 컨테이너 복사, 실패 사유.
using namespace rocks;
using reflection_fixture::AssignInner;
using reflection_fixture::AssignKindBase;
using reflection_fixture::AssignKindCurrent;
using reflection_fixture::ByteOffset;
using reflection_fixture::MapColor;
using reflection_fixture::PropertyBagHost;
using reflection_fixture::TextQuality;
namespace value_location_bag_tests_file {

namespace {

constexpr Guid SmallId{0x5281, 1};
constexpr Guid CountId{0x5281, 2};
constexpr Guid SpeedId{0x5281, 3};
constexpr Guid EnabledId{0x5281, 4};
constexpr Guid GradeId{0x5281, 5};
constexpr Guid TargetId{0x5281, 6};
constexpr Guid AssetFieldId{0x5281, 7};
constexpr Guid KindId{0x5281, 8};
constexpr Guid LabelId{0x5281, 9};
constexpr Guid TagId{0x5281, 10};
constexpr Guid InnerId{0x5281, 11};
constexpr Guid NumbersId{0x5281, 12};
constexpr Guid ColorsId{0x5281, 13};
constexpr Guid InnersId{0x5281, 14};
constexpr Guid CostsId{0x5281, 15};
constexpr Guid RatioId{0x5281, 16};
constexpr Guid MarksId{0x5281, 17};
constexpr Guid MissingId{0x5281, 99};

PropertyBagPropertyDesc Desc(Allocator& allocator, Guid id, StringView name,
                             PropertyBagPropertyType type, TypeId typeId = TypeId{}) noexcept {
    PropertyBagPropertyDesc desc(allocator);
    desc.id = id;
    if (!desc.name.TryAssign(name)) {
        platform::Fatal("Bag value location test descriptor name allocation failed");
    }

    desc.valueType = type;
    desc.valueTypeId = typeId;
    return desc;
}

PropertyBagPropertyDesc ArrayDesc(Allocator& allocator, Guid id, StringView name,
                                  PropertyBagPropertyType type, TypeId typeId = TypeId{}) noexcept {
    PropertyBagPropertyDesc desc = Desc(allocator, id, name, type, typeId);
    desc.container = PropertyBagContainerType::Array;
    return desc;
}

FieldValue IntegerValue(Allocator& allocator, ValueKind kind, int64 value) noexcept {
    FieldValue field(allocator);
    field.kind = kind;
    field.signedInteger = value;
    field.unsignedInteger = static_cast<uint64>(value);
    return field;
}

FieldValue EnumValue(Allocator& allocator, TypeId type, int64 value) noexcept {
    FieldValue field(allocator);
    field.kind = ValueKind::Enum;
    field.type = type;
    field.signedInteger = value;
    return field;
}

template <class T>
Guid FieldOf(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    platform::Fatal("fixture field missing");
}

struct Fixture {
    SystemAllocator allocator;
    TypeRegistry types{allocator};
    ModuleRegistration registration{types, allocator};

    bool Start() noexcept {
        return static_cast<bool>(
            generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    }

    // 끝: 모든 묶음이 놓인 뒤 부른다.
    bool Finish() noexcept {
        return static_cast<bool>(types.PropertyBags().Collect()) &&
               static_cast<bool>(registration.Unregister()) && static_cast<bool>(types.Shutdown());
    }

    // bag의 steps 경로를 푼다(실패하면 거짓).
    template <usize N>
    bool Resolve(const PropertyBag& bag, const PathStep (&steps)[N], ValueLocation& out) noexcept {
        return static_cast<bool>(ResolveValueLocation(types, bag.StructType(),
                                                      PropertyPath{Span<const PathStep>(steps, N)},
                                                      Span<const TypeId>(), out));
    }

    bool ResolveMember(const PropertyBag& bag, Guid id, ValueLocation& out) noexcept {
        const PathStep steps[] = {PathStep{id}};
        return Resolve(bag, steps, out);
    }
};

// 칸 멤버에 native 값을 쓰고 다시 읽는다. 읽은 값이 쓴 값과 byte까지 같아야 한다.
template <class T>
bool RoundTrip(const ValueLocation& location, PropertyBag& bag, const T& value) noexcept {
    const ValueSlotAccess* access = location.SlotAccess();
    if (access == nullptr || access->native != location.Ops() ||
        access->native->size != sizeof(T)) {
        return false;
    }

    void* slot = ResolveValueSteps(location.Steps(), bag.Data());
    T read{};
    return slot != nullptr && access->store(slot, &value) && access->load(slot, &read) &&
           read == value;
}

// 배치가 같은 두 묶음의 칸 값이 모두 같은지다(정규형 비교 — 상자·struct 멤버가 없는 묶음만).
bool SameSlots(const PropertyBag& left, const PropertyBag& right) noexcept {
    if (left.Layout() != right.Layout()) {
        return false;
    }

    const detail::ErasedSlot* leftSlots = detail::ErasedStructSlots(left.Data());
    const detail::ErasedSlot* rightSlots = detail::ErasedStructSlots(right.Data());
    for (usize index = 0; index < left.Layout()->PropertyCount(); ++index) {
        if (!detail::ErasedSlotEqual()(leftSlots[index], rightSlots[index])) {
            return false;
        }
    }

    return true;
}

struct Failure {
    ErrorCode code = ErrorCode::None;
    PropertyPathError reason = PropertyPathError::None;
    usize step = 0;
};

template <usize N>
Failure Fails(Fixture& fixture, const PropertyBag& bag, const PathStep (&steps)[N]) noexcept {
    ValueLocation location;
    PropertyPathFailure failure;
    auto resolved = ResolveValueLocation(fixture.types, bag.StructType(),
                                         PropertyPath{Span<const PathStep>(steps, N)},
                                         Span<const TypeId>(), location, &failure);
    CHECK(!resolved);
    CHECK(location.Steps().Size() == 0);
    return resolved ? Failure{} : Failure{resolved.Error(), failure.reason, failure.step};
}

bool Same(const Failure& failure, ErrorCode code, PropertyPathError reason, usize step) noexcept {
    return failure.code == code && failure.reason == reason && failure.step == step;
}

// struct의 PropertyBag 멤버 bag 안으로 내려가는 장면이다. 묶음은 {Small, Inner, Numbers}다.
struct HostedBag {
    explicit HostedBag(Fixture& source) noexcept : fixture(source) {
        Allocator& allocator = fixture.allocator;
        const PropertyBagPropertyDesc descs[] = {
            Desc(allocator, SmallId, "Small", PropertyBagPropertyType::Int8),
            Desc(allocator, InnerId, "Inner", PropertyBagPropertyType::Struct,
                 GeneratedType<AssignInner>::Id()),
            ArrayDesc(allocator, NumbersId, "Numbers", PropertyBagPropertyType::Int32)};
        auto type =
            fixture.types.AcquireValueType(GeneratedType<PropertyBagHost>::Id(), TypeKind::Struct);
        ready = type && host.bag.MigrateTo(fixture.types, allocator, descs);
        if (type) {
            root = Move(type.Value());
        }

        bagType = host.bag.StructType().Id();
    }

    // bag 다음에 steps를 붙인 경로를 푼다. content는 bag 단계에 줄 묶음 형식이다.
    template <usize N>
    Failure Resolve(const PathStep (&steps)[N], ValueLocation& out, TypeId content) noexcept {
        PathStep all[N + 1] = {PathStep{FieldOf<PropertyBagHost>("bag")}};
        TypeId instanced[N + 1] = {content};
        for (usize index = 0; index < N; ++index) {
            all[index + 1] = steps[index];
        }

        PropertyPathFailure failure;
        auto resolved = ResolveValueLocation(fixture.types, root,
                                             PropertyPath{Span<const PathStep>(all, N + 1)},
                                             Span<const TypeId>(instanced, N + 1), out, &failure);
        return resolved ? Failure{} : Failure{resolved.Error(), failure.reason, failure.step};
    }

    Fixture& fixture;
    TypeLease root;
    PropertyBagHost host;
    TypeId bagType{};
    bool ready = false;
};

} // namespace

// 칸 값: 접근 표로 쓴 값을 묶음 API가 같은 값으로 읽는다. 좁은 음수·enum은 부호 확장된 정규형이라
// 묶음 API로 쓴 묶음과 칸이 같다.
TEST(ValueLocation_BagSlotValues) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    const TypeId quality = GeneratedType<TextQuality>::Id();
    const TypeId kindBase = GeneratedType<AssignKindBase>::Id();
    {
        const PropertyBagPropertyDesc descs[] = {
            Desc(allocator, SmallId, "Small", PropertyBagPropertyType::Int8),
            Desc(allocator, CountId, "Count", PropertyBagPropertyType::UInt16),
            Desc(allocator, SpeedId, "Speed", PropertyBagPropertyType::Float32),
            Desc(allocator, RatioId, "Ratio", PropertyBagPropertyType::Float64),
            Desc(allocator, EnabledId, "Enabled", PropertyBagPropertyType::Bool),
            Desc(allocator, GradeId, "Grade", PropertyBagPropertyType::Enum, quality),
            Desc(allocator, TargetId, "Target", PropertyBagPropertyType::Object, kindBase),
            Desc(allocator, AssetFieldId, "Asset", PropertyBagPropertyType::SoftObject, kindBase),
            Desc(allocator, KindId, "Kind", PropertyBagPropertyType::Class, kindBase)};
        PropertyBag bag;
        REQUIRE(bag.MigrateTo(fixture.types, allocator, descs));
        PropertyBag expected;
        REQUIRE(expected.MigrateTo(fixture.types, allocator, descs));

        ValueLocation location;
        REQUIRE(fixture.ResolveMember(bag, SmallId, location));
        CHECK(location.Kind() == ValueKind::Int8 && location.CanCopy());
        CHECK(location.Flags() == 0 && location.RootFieldFlags() == 0);
        CHECK(location.Steps().Size() == 1);
        CHECK(location.Steps()[0].kind == ValueLocationStepKind::RuntimeMember);
        CHECK(location.Steps()[0].slotPart == ValueSlotPart::Slot);
        CHECK(RoundTrip(location, bag, int8{-5}));
        REQUIRE(expected.SetInt64("Small", -5));

        REQUIRE(fixture.ResolveMember(bag, CountId, location));
        CHECK(RoundTrip(location, bag, uint16{65535}));
        REQUIRE(expected.SetInt64("Count", 65535));

        REQUIRE(fixture.ResolveMember(bag, SpeedId, location));
        CHECK(RoundTrip(location, bag, -1.5f));
        REQUIRE(expected.SetFloat64("Speed", -1.5));

        REQUIRE(fixture.ResolveMember(bag, RatioId, location));
        CHECK(RoundTrip(location, bag, 0.25));
        REQUIRE(expected.SetFloat64("Ratio", 0.25));

        REQUIRE(fixture.ResolveMember(bag, EnabledId, location));
        CHECK(!location.IsBit());
        CHECK(RoundTrip(location, bag, true));
        REQUIRE(expected.SetBool("Enabled", true));

        // enum의 native는 underlying(uint8)이다.
        REQUIRE(fixture.ResolveMember(bag, GradeId, location));
        CHECK(location.Kind() == ValueKind::Enum && location.TargetType() == quality);
        CHECK(RoundTrip(location, bag, static_cast<uint8>(TextQuality::High)));
        REQUIRE(expected.SetEnum("Grade", quality, static_cast<int64>(TextQuality::High)));

        ObjectHandle handle;
        handle.registry = 7;
        handle.slot = 0x80000001u;
        handle.generation = 0xFFFFFFFEu;
        REQUIRE(fixture.ResolveMember(bag, TargetId, location));
        CHECK(location.Kind() == ValueKind::WeakObjectReference);
        CHECK(location.TargetType() == kindBase);
        REQUIRE(location.SlotAccess() != nullptr);
        void* slot = ResolveValueSteps(location.Steps(), bag.Data());
        const WeakObjectRef<Object> weak(handle);
        REQUIRE(location.SlotAccess()->store(slot, &weak));
        WeakObjectRef<Object> weakRead;
        REQUIRE(location.SlotAccess()->load(slot, &weakRead));
        CHECK(weakRead.Handle() == handle);
        FieldValue read(allocator);
        REQUIRE(bag.GetValue("Target", read));
        CHECK(read.reference == handle);
        REQUIRE(expected.SetValue("Target", read));

        REQUIRE(fixture.ResolveMember(bag, KindId, location));
        CHECK(RoundTrip(location, bag, ClassRef<Object>(GeneratedType<AssignKindCurrent>::Id())));
        REQUIRE(bag.GetValue("Kind", read));
        CHECK(read.guid == GeneratedType<AssignKindCurrent>::Id());
        REQUIRE(expected.SetValue("Kind", read));

        REQUIRE(fixture.ResolveMember(bag, AssetFieldId, location));
        REQUIRE(location.SlotAccess() != nullptr);
        slot = ResolveValueSteps(location.Steps(), bag.Data());
        SoftObjectRef<Object> soft(allocator);
        REQUIRE(soft.TryAssign(AssetId{Guid{0x5281, 77}}, "Main.Rock"));
        REQUIRE(location.SlotAccess()->store(slot, &soft));
        SoftObjectRef<Object> softRead(allocator);
        REQUIRE(location.SlotAccess()->load(slot, &softRead));
        CHECK(softRead.asset == soft.asset);
        CHECK(softRead.objectPath.View() == StringView("Main.Rock"));
        REQUIRE(bag.GetValue("Asset", read));
        CHECK(read.guid == soft.asset.value && read.string.View() == StringView("Main.Rock"));
        REQUIRE(expected.SetValue("Asset", read));

        CHECK(SameSlots(bag, expected));
    }

    CHECK(fixture.Finish());
}

// 할당이 실패한 Soft store는 칸을 그대로 둔다(asset도 바꾸지 않는다).
TEST(ValueLocation_BagSoftStoreFailureKeepsSlot) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    test::NFailAllocator failing(fixture.allocator);
    {
        const PropertyBagPropertyDesc descs[] = {Desc(fixture.allocator, AssetFieldId, "Asset",
                                                      PropertyBagPropertyType::SoftObject,
                                                      GeneratedType<AssignKindBase>::Id())};
        PropertyBag bag;
        REQUIRE(bag.MigrateTo(fixture.types, failing, descs));
        ValueLocation location;
        REQUIRE(fixture.ResolveMember(bag, AssetFieldId, location));
        REQUIRE(location.SlotAccess() != nullptr);
        void* slot = ResolveValueSteps(location.Steps(), bag.Data());
        SoftObjectRef<Object> first(fixture.allocator);
        REQUIRE(first.TryAssign(AssetId{Guid{0x5281, 70}}, "A"));
        REQUIRE(location.SlotAccess()->store(slot, &first));

        // 저장된 경로보다 길어 새 할당이 필요하다.
        SoftObjectRef<Object> second(fixture.allocator);
        REQUIRE(second.TryAssign(AssetId{Guid{0x5281, 71}},
                                 "A.Much.Longer.Object.Path.That.Needs.A.New.Allocation"));
        failing.FailOnAttempt(1);
        auto stored = location.SlotAccess()->store(slot, &second);
        failing.DisableFailure();
        CHECK(!stored && stored.Error() == ErrorCode::OutOfMemory);
        SoftObjectRef<Object> read(fixture.allocator);
        REQUIRE(location.SlotAccess()->load(slot, &read));
        CHECK(read.asset == first.asset && read.objectPath.View() == StringView("A"));
    }

    CHECK(fixture.Finish());
}

// 주소가 있는 멤버: String·Name·struct 통째와 struct 멤버 안 경로가 묶음 안 값의 주소를 준다.
TEST(ValueLocation_BagAddressedMembers) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    const TypeId inner = GeneratedType<AssignInner>::Id();
    {
        const PropertyBagPropertyDesc descs[] = {
            Desc(allocator, LabelId, "Label", PropertyBagPropertyType::String),
            Desc(allocator, TagId, "Tag", PropertyBagPropertyType::Name),
            Desc(allocator, InnerId, "Inner", PropertyBagPropertyType::Struct, inner)};
        PropertyBag bag;
        REQUIRE(bag.MigrateTo(fixture.types, allocator, descs));

        ValueLocation location;
        REQUIRE(fixture.ResolveMember(bag, LabelId, location));
        CHECK(location.Kind() == ValueKind::Utf8String && location.CanCopy());
        CHECK(location.SlotAccess() == nullptr);
        auto* label = static_cast<String*>(ResolveValueSteps(location.Steps(), bag.Data()));
        REQUIRE(label != nullptr);
        REQUIRE(label->TryAssign("front"));
        CHECK(bag.GetString("Label").Value() == StringView("front"));

        NamePool names(allocator);
        REQUIRE(names.Initialize());
        auto socket = names.TryIntern("Socket_7");
        REQUIRE(socket);
        REQUIRE(fixture.ResolveMember(bag, TagId, location));
        CHECK(location.Kind() == ValueKind::Name && location.SlotAccess() == nullptr);
        auto* tag = static_cast<Name*>(ResolveValueSteps(location.Steps(), bag.Data()));
        REQUIRE(tag != nullptr);
        *tag = socket.Value();
        CHECK(bag.GetName("Tag").Value() == socket.Value());

        REQUIRE(fixture.ResolveMember(bag, InnerId, location));
        CHECK(location.Kind() == ValueKind::Struct && location.TargetType() == inner);
        CHECK(location.CanCopy());
        CHECK(ResolveValueSteps(location.Steps(), bag.Data()) ==
              bag.GetStruct("Inner", inner).Value());

        const PathStep nested[] = {PathStep{InnerId}, PathStep{FieldOf<AssignInner>("value")}};
        REQUIRE(fixture.Resolve(bag, nested, location));
        CHECK(location.Kind() == ValueKind::Int32 && location.SlotAccess() == nullptr);
        auto* value = static_cast<int32*>(ResolveValueSteps(location.Steps(), bag.Data()));
        REQUIRE(value != nullptr);
        *value = 42;
        CHECK(static_cast<const AssignInner*>(bag.GetStruct("Inner", inner).Value())->value == 42);
    }

    CHECK(fixture.Finish());
}

// Array: 생성 상자(int32)·형식 지움(enum·struct) 모두 원소 주소·범위 밖 miss·길이 변경이 되고, enum
// 원소 쓰기는 이웃 원소를 바꾸지 않는다.
TEST(ValueLocation_BagArrays) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    const TypeId color = GeneratedType<MapColor>::Id();
    const TypeId inner = GeneratedType<AssignInner>::Id();
    {
        const PropertyBagPropertyDesc descs[] = {
            ArrayDesc(allocator, NumbersId, "Numbers", PropertyBagPropertyType::Int32),
            ArrayDesc(allocator, ColorsId, "Colors", PropertyBagPropertyType::Enum, color),
            ArrayDesc(allocator, InnersId, "Inners", PropertyBagPropertyType::Struct, inner)};
        PropertyBag bag;
        REQUIRE(bag.MigrateTo(fixture.types, allocator, descs));

        ValueLocation location;
        REQUIRE(fixture.ResolveMember(bag, NumbersId, location));
        CHECK(location.Kind() == ValueKind::Array);
        CHECK(location.ElementKind() == ValueKind::Int32 && location.ErasedCopy() == nullptr);
        CHECK(location.ElementOps() != nullptr && location.ElementSlotAccess() == nullptr);
        REQUIRE(location.ArrayResize() != nullptr && location.ElementAddress() != nullptr);
        void* numbers = ResolveValueSteps(location.Steps(), bag.Data());
        REQUIRE(location.ArrayResize()(numbers, 2));
        *static_cast<int32*>(location.ElementAddress()(numbers, 1)) = 9;
        CHECK(location.ElementAddress()(numbers, 2) == nullptr);
        FieldValue read(allocator);
        REQUIRE(bag.GetArray("Numbers").Value().GetValue(1, read));
        CHECK(read.signedInteger == 9);

        const PathStep second[] = {PathStep{NumbersId, 1, PathSelector::Index}};
        REQUIRE(fixture.Resolve(bag, second, location));
        CHECK(location.Kind() == ValueKind::Int32 && location.SlotAccess() == nullptr);
        CHECK(*static_cast<int32*>(ResolveValueSteps(location.Steps(), bag.Data())) == 9);
        const PathStep outside[] = {PathStep{NumbersId, 5, PathSelector::Index}};
        REQUIRE(fixture.Resolve(bag, outside, location));
        ValueLocationMiss miss;
        CHECK(ResolveValueSteps(location.Steps(), bag.Data(), &miss) == nullptr);
        CHECK(miss.reason == ValueLocationMissReason::ArrayIndexOutOfRange && miss.step == 1);

        // enum 원소 셋 가운데 것만 쓴다.
        REQUIRE(fixture.ResolveMember(bag, ColorsId, location));
        CHECK(location.ElementKind() == ValueKind::Enum);
        CHECK(location.ElementTargetType() == color && location.ErasedCopy() != nullptr);
        CHECK(location.ElementOps() == nullptr);
        REQUIRE(location.ElementSlotAccess() != nullptr);
        PropertyBagArrayRef colors = bag.GetMutableArray("Colors").Value();
        for (usize index = 0; index < 3; ++index) {
            REQUIRE(
                colors.AddValue(EnumValue(allocator, color, static_cast<int64>(MapColor::Blue))));
        }

        const PathStep middle[] = {PathStep{ColorsId, 1, PathSelector::Index}};
        ValueLocation element;
        REQUIRE(fixture.Resolve(bag, middle, element));
        CHECK(element.Kind() == ValueKind::Enum && element.TargetType() == color);
        CHECK(RoundTrip(element, bag, static_cast<uint8>(MapColor::Green)));
        const MapColor want[] = {MapColor::Blue, MapColor::Green, MapColor::Blue};
        for (usize index = 0; index < 3; ++index) {
            REQUIRE(colors.GetValue(index, read));
            CHECK(read.signedInteger == static_cast<int64>(want[index]));
        }

        void* cells = ResolveValueSteps(location.Steps(), bag.Data());
        CHECK(location.ElementAddress()(cells, 2) != nullptr);
        CHECK(location.ElementAddress()(cells, 3) == nullptr);
        REQUIRE(location.ArrayResize()(cells, 1));
        CHECK(colors.Num() == 1);

        // struct 원소: 원소 안 멤버 경로.
        AssignInner value;
        value.value = 3;
        PropertyBagArrayRef inners = bag.GetMutableArray("Inners").Value();
        REQUIRE(inners.AddStruct(inner, &value));
        const PathStep nested[] = {PathStep{InnersId, 0, PathSelector::Index},
                                   PathStep{FieldOf<AssignInner>("value")}};
        REQUIRE(fixture.Resolve(bag, nested, location));
        CHECK(*static_cast<int32*>(ResolveValueSteps(location.Steps(), bag.Data())) == 3);
    }

    CHECK(fixture.Finish());
}

// 음수 enum(underlying int8): 멤버 칸과 배열 원소 칸 모두 int64로 부호 확장되고, 원소 쓰기는 이웃을
// 바꾸지 않는다.
TEST(ValueLocation_BagNegativeEnum) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    const TypeId offset = GeneratedType<ByteOffset>::Id();
    constexpr int8 Low = static_cast<int8>(ByteOffset::Low);
    {
        const PropertyBagPropertyDesc descs[] = {
            Desc(allocator, GradeId, "Offset", PropertyBagPropertyType::Enum, offset),
            ArrayDesc(allocator, ColorsId, "Offsets", PropertyBagPropertyType::Enum, offset)};
        PropertyBag bag;
        REQUIRE(bag.MigrateTo(fixture.types, allocator, descs));
        ValueLocation location;
        REQUIRE(fixture.ResolveMember(bag, GradeId, location));
        CHECK(RoundTrip(location, bag, Low));
        CHECK(bag.GetEnum("Offset", offset).Value() == static_cast<int64>(Low));

        PropertyBagArrayRef offsets = bag.GetMutableArray("Offsets").Value();
        for (usize index = 0; index < 3; ++index) {
            REQUIRE(offsets.AddValue(
                EnumValue(allocator, offset, static_cast<int64>(ByteOffset::High))));
        }

        const PathStep middle[] = {PathStep{ColorsId, 1, PathSelector::Index}};
        REQUIRE(fixture.Resolve(bag, middle, location));
        CHECK(RoundTrip(location, bag, Low));
        const ByteOffset want[] = {ByteOffset::High, ByteOffset::Low, ByteOffset::High};
        FieldValue read(allocator);
        for (usize index = 0; index < 3; ++index) {
            REQUIRE(offsets.GetValue(index, read));
            CHECK(read.signedInteger == static_cast<int64>(want[index]));
        }
    }

    CHECK(fixture.Finish());
}

// 생성 상자 Array의 원소 종류 전부: 원소 연산의 크기, 원소 간격, 범위 밖, 길이 함수. String·Soft
// 원소만 길이 함수가 없다. 생성 상자 Set<Name>은 형식 지움 복사 함수 없이 값 연산으로 복사된다.
TEST(ValueLocation_BagGeneratedContainerKinds) {
    struct Case {
        PropertyBagPropertyType type;
        ValueKind kind;
        usize size;
        bool reference = false;
        bool resizable = true;
    };

    Fixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    const Case cases[] = {
        {PropertyBagPropertyType::Bool, ValueKind::Bool, sizeof(bool)},
        {PropertyBagPropertyType::Int8, ValueKind::Int8, sizeof(int8)},
        {PropertyBagPropertyType::Int16, ValueKind::Int16, sizeof(int16)},
        {PropertyBagPropertyType::Int32, ValueKind::Int32, sizeof(int32)},
        {PropertyBagPropertyType::Int64, ValueKind::Int64, sizeof(int64)},
        {PropertyBagPropertyType::UInt8, ValueKind::UInt8, sizeof(uint8)},
        {PropertyBagPropertyType::UInt16, ValueKind::UInt16, sizeof(uint16)},
        {PropertyBagPropertyType::UInt32, ValueKind::UInt32, sizeof(uint32)},
        {PropertyBagPropertyType::UInt64, ValueKind::UInt64, sizeof(uint64)},
        {PropertyBagPropertyType::Float32, ValueKind::Float32, sizeof(float)},
        {PropertyBagPropertyType::Float64, ValueKind::Float64, sizeof(double)},
        {PropertyBagPropertyType::String, ValueKind::Utf8String, sizeof(String), false, false},
        {PropertyBagPropertyType::Name, ValueKind::Name, sizeof(Name)},
        {PropertyBagPropertyType::Text, ValueKind::Text, sizeof(Text)},
        {PropertyBagPropertyType::Object, ValueKind::WeakObjectReference,
         sizeof(WeakObjectRef<Object>), true},
        {PropertyBagPropertyType::SoftObject, ValueKind::SoftObjectReference,
         sizeof(SoftObjectRef<Object>), true, false},
        {PropertyBagPropertyType::Class, ValueKind::ClassReference, sizeof(ClassRef<Object>),
         true}};
    for (const Case& item : cases) {
        const PropertyBagPropertyDesc descs[] = {
            ArrayDesc(allocator, NumbersId, "Values", item.type,
                      item.reference ? GeneratedType<AssignKindBase>::Id() : TypeId{})};
        PropertyBag bag;
        REQUIRE(bag.MigrateTo(fixture.types, allocator, descs));
        PropertyBagArrayRef values = bag.GetMutableArray("Values").Value();
        REQUIRE(values.AddDefault());
        REQUIRE(values.AddDefault());

        ValueLocation location;
        REQUIRE(fixture.ResolveMember(bag, NumbersId, location));
        CHECK(location.Kind() == ValueKind::Array && location.ElementKind() == item.kind);
        CHECK(location.CanCopy() && location.ErasedCopy() == nullptr);
        CHECK(location.ElementSlotAccess() == nullptr);
        REQUIRE(location.ElementOps() != nullptr && location.ElementAddress() != nullptr);
        CHECK(location.ElementOps()->size == item.size);
        void* box = ResolveValueSteps(location.Steps(), bag.Data());
        const auto* first = static_cast<const uint8*>(location.ElementAddress()(box, 0));
        const auto* second = static_cast<const uint8*>(location.ElementAddress()(box, 1));
        REQUIRE(first != nullptr && second != nullptr);
        CHECK(static_cast<usize>(second - first) == item.size);
        CHECK(location.ElementAddress()(box, 2) == nullptr);
        CHECK((location.ArrayResize() != nullptr) == item.resizable);
        if (location.ArrayResize() != nullptr) {
            CHECK(location.ArrayResize()(box, 5));
            CHECK(values.Num() == 5);
            CHECK(location.ArrayResize()(box, 1));
            CHECK(values.Num() == 1);
        }

        const PathStep element[] = {PathStep{NumbersId, 0, PathSelector::Index}};
        REQUIRE(fixture.Resolve(bag, element, location));
        CHECK(location.Kind() == item.kind && location.SlotAccess() == nullptr);
        CHECK(location.Ops() != nullptr && location.Ops()->size == item.size);
    }

    {
        PropertyBagPropertyDesc marks =
            Desc(allocator, MarksId, "Marks", PropertyBagPropertyType::Name);
        marks.container = PropertyBagContainerType::Set;
        PropertyBag bag;
        REQUIRE(bag.MigrateTo(fixture.types, allocator,
                              Span<const PropertyBagPropertyDesc>(&marks, 1)));
        ValueLocation location;
        REQUIRE(fixture.ResolveMember(bag, MarksId, location));
        CHECK(location.Kind() == ValueKind::Set && location.ElementKind() == ValueKind::Name);
        CHECK(location.CanCopy() && location.ErasedCopy() == nullptr);
    }

    CHECK(fixture.Finish());
}

// 형식 지움 컨테이너 복사: 서술이 다른 두 묶음 사이에서도 대상 상자의 형식으로 깊은 복사하고,
// 할당이 실패하면 대상은 그대로다. 원천 묶음을 지워도 대상 값은 산다.
TEST(ValueLocation_BagErasedCopy) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    test::NFailAllocator failing(allocator);
    const TypeId inner = GeneratedType<AssignInner>::Id();
    {
        PropertyBagPropertyDesc costs =
            Desc(allocator, CostsId, "Costs", PropertyBagPropertyType::Struct, inner);
        costs.container = PropertyBagContainerType::Map;
        costs.keyType = PropertyBagPropertyType::Int32;
        const PropertyBagPropertyDesc targetDescs[] = {
            Desc(allocator, SmallId, "Small", PropertyBagPropertyType::Int8),
            ArrayDesc(allocator, InnersId, "Inners", PropertyBagPropertyType::Struct, inner)};
        PropertyBag target;
        REQUIRE(target.MigrateTo(fixture.types, failing, targetDescs));
        REQUIRE(target.AddProperties(fixture.types, failing,
                                     Span<const PropertyBagPropertyDesc>(&costs, 1)));
        AssignInner old;
        old.value = 1;
        PropertyBagArrayRef targetInners = target.GetMutableArray("Inners").Value();
        REQUIRE(targetInners.AddStruct(inner, &old));

        ValueLocation targetArray;
        ValueLocation targetMap;
        REQUIRE(fixture.ResolveMember(target, InnersId, targetArray));
        REQUIRE(fixture.ResolveMember(target, CostsId, targetMap));
        CHECK(targetMap.Kind() == ValueKind::Map && targetMap.KeyKind() == ValueKind::Int32);
        CHECK(targetMap.ElementKind() == ValueKind::Struct);
        CHECK(targetMap.ElementTargetType() == inner);
        REQUIRE(targetArray.ErasedCopy() != nullptr && targetMap.ErasedCopy() != nullptr);
        void* arrayBox = ResolveValueSteps(targetArray.Steps(), target.Data());
        void* mapBox = ResolveValueSteps(targetMap.Steps(), target.Data());
        const FieldValue key = IntegerValue(allocator, ValueKind::Int32, 4);
        {
            const PropertyBagPropertyDesc sourceDescs[] = {
                ArrayDesc(allocator, InnersId, "Inners", PropertyBagPropertyType::Struct, inner)};
            PropertyBag source;
            REQUIRE(source.MigrateTo(fixture.types, allocator, sourceDescs));
            REQUIRE(source.AddProperties(fixture.types, allocator,
                                         Span<const PropertyBagPropertyDesc>(&costs, 1)));
            AssignInner value;
            value.value = 7;
            PropertyBagArrayRef sourceInners = source.GetMutableArray("Inners").Value();
            REQUIRE(sourceInners.AddStruct(inner, &value));
            REQUIRE(sourceInners.AddStruct(inner, &value));
            PropertyBagMapRef sourceCosts = source.GetMutableMap("Costs").Value();
            REQUIRE(sourceCosts.SetStruct(key, inner, &value));

            ValueLocation sourceArray;
            ValueLocation sourceMap;
            REQUIRE(fixture.ResolveMember(source, InnersId, sourceArray));
            REQUIRE(fixture.ResolveMember(source, CostsId, sourceMap));
            const void* fromArray = ResolveValueSteps(sourceArray.Steps(), source.Data());
            const void* fromMap = ResolveValueSteps(sourceMap.Steps(), source.Data());

            failing.FailOnAttempt(1);
            auto copied = targetArray.ErasedCopy()(arrayBox, fromArray);
            failing.DisableFailure();
            CHECK(!copied && copied.Error() == ErrorCode::OutOfMemory);
            CHECK(target.GetArray("Inners").Value().Num() == 1);

            REQUIRE(targetArray.ErasedCopy()(arrayBox, fromArray));
            REQUIRE(targetMap.ErasedCopy()(mapBox, fromMap));
        }

        CHECK(fixture.types.PropertyBags().Collect());
        const PropertyBagArrayView inners = target.GetArray("Inners").Value();
        REQUIRE(inners.Num() == 2);
        CHECK(static_cast<const AssignInner*>(inners.GetStruct(1, inner).Value())->value == 7);
        const PropertyBagMapView map = target.GetMap("Costs").Value();
        REQUIRE(map.Num() == 1);
        CHECK(static_cast<const AssignInner*>(map.FindStruct(key, inner).Value())->value == 7);
    }

    CHECK(fixture.Finish());
}

// 실패 사유: 없는 서술 id, 배열이 아닌 멤버의 원소, struct가 아닌 값 안으로 내려감, key 단계.
TEST(ValueLocation_BagResolveFailures) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    const TypeId inner = GeneratedType<AssignInner>::Id();
    {
        const PropertyBagPropertyDesc descs[] = {
            Desc(allocator, SmallId, "Small", PropertyBagPropertyType::Int8),
            Desc(allocator, InnerId, "Inner", PropertyBagPropertyType::Struct, inner),
            ArrayDesc(allocator, NumbersId, "Numbers", PropertyBagPropertyType::Int32)};
        PropertyBag bag;
        REQUIRE(bag.MigrateTo(fixture.types, allocator, descs));
        const Guid value = FieldOf<AssignInner>("value");

        const PathStep missing[] = {PathStep{MissingId}};
        CHECK(Same(Fails(fixture, bag, missing), ErrorCode::NotFound,
                   PropertyPathError::UnknownField, 0));
        const PathStep notArray[] = {PathStep{SmallId, 0, PathSelector::Index}};
        CHECK(Same(Fails(fixture, bag, notArray), ErrorCode::TypeMismatch,
                   PropertyPathError::NotArray, 0));
        const PathStep intoNumber[] = {PathStep{SmallId}, PathStep{value}};
        CHECK(Same(Fails(fixture, bag, intoNumber), ErrorCode::TypeMismatch,
                   PropertyPathError::NotStruct, 1));
        const PathStep intoArray[] = {PathStep{NumbersId}, PathStep{value}};
        CHECK(Same(Fails(fixture, bag, intoArray), ErrorCode::TypeMismatch,
                   PropertyPathError::NotStruct, 1));
        const PathStep intoElement[] = {PathStep{NumbersId, 0, PathSelector::Index},
                                        PathStep{value}};
        CHECK(Same(Fails(fixture, bag, intoElement), ErrorCode::TypeMismatch,
                   PropertyPathError::NotStruct, 1));
        const PathStep key[] = {PathStep{NumbersId, 0, PathSelector::Key}};
        CHECK(
            Same(Fails(fixture, bag, key), ErrorCode::Unsupported, PropertyPathError::NotKeyed, 0));
        const PathStep nestedMissing[] = {PathStep{InnerId}, PathStep{MissingId}};
        CHECK(Same(Fails(fixture, bag, nestedMissing), ErrorCode::NotFound,
                   PropertyPathError::UnknownField, 1));
    }

    CHECK(fixture.Finish());
}

// PropertyBag 멤버 안: 칸 값·struct 안 멤버·배열 원소까지 내려가고, 배치 lease를 쥔다.
TEST(ValueLocation_BagMemberSteps) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    {
        HostedBag hosted(fixture);
        REQUIRE(hosted.ready);
        PropertyBagHost& host = hosted.host;
        ValueLocation small;
        const PathStep smallSteps[] = {PathStep{SmallId}};
        REQUIRE(hosted.Resolve(smallSteps, small, hosted.bagType).code == ErrorCode::None);
        REQUIRE(small.Steps().Size() == 3);
        CHECK(small.Steps()[0].kind == ValueLocationStepKind::Member);
        CHECK(small.Steps()[1].kind == ValueLocationStepKind::Bag);
        CHECK(small.Steps()[1].bagLayout == host.bag.Layout());
        CHECK(small.Steps()[2].kind == ValueLocationStepKind::RuntimeMember);
        CHECK(small.Kind() == ValueKind::Int8 && small.CanCopy());
        REQUIRE(small.InstancedLeases().Size() == 1);
        CHECK(small.InstancedLeases()[0].Id() == hosted.bagType);
        const ValueSlotAccess* const access = small.SlotAccess();
        REQUIRE(access != nullptr);
        void* const slot = ResolveValueSteps(small.Steps(), &host);
        const int8 written = -7;
        REQUIRE(slot != nullptr && access->store(slot, &written));
        auto stored = host.bag.GetInt64("Small");
        CHECK(stored && stored.Value() == written);

        ValueLocation inner;
        const PathStep innerSteps[] = {PathStep{InnerId}, PathStep{FieldOf<AssignInner>("value")}};
        REQUIRE(hosted.Resolve(innerSteps, inner, hosted.bagType).code == ErrorCode::None);
        auto content = host.bag.GetStruct("Inner", GeneratedType<AssignInner>::Id());
        REQUIRE(content);
        CHECK(ResolveValueSteps(inner.Steps(), &host) ==
              &static_cast<const AssignInner*>(content.Value())->value);

        ValueLocation number;
        const PathStep numberSteps[] = {PathStep{NumbersId, 0, PathSelector::Index}};
        REQUIRE(hosted.Resolve(numberSteps, number, hosted.bagType).code == ErrorCode::None);
        ValueLocationMiss miss;
        CHECK(ResolveValueSteps(number.Steps(), &host, &miss) == nullptr);
        CHECK(miss.reason == ValueLocationMissReason::ArrayIndexOutOfRange && miss.step == 3);
    }

    CHECK(fixture.Finish());
}

// PropertyBag 멤버가 비었거나 배치가 바뀌면 실행 중에 자리가 없다. 같은 배치로 돌아오면 다시 있다.
TEST(ValueLocation_BagMemberLayoutChanges) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    {
        HostedBag hosted(fixture);
        REQUIRE(hosted.ready);
        ValueLocation small;
        const PathStep steps[] = {PathStep{SmallId}};
        REQUIRE(hosted.Resolve(steps, small, hosted.bagType).code == ErrorCode::None);
        PropertyBag other;
        const PropertyBagPropertyDesc descs[] = {
            Desc(fixture.allocator, SmallId, "Small", PropertyBagPropertyType::Int8)};
        REQUIRE(other.MigrateTo(fixture.types, fixture.allocator, descs));
        PropertyBagHost changed;
        changed.bag = Move(other);
        PropertyBagHost empty;
        for (PropertyBagHost* const host : {&changed, &empty}) {
            ValueLocationMiss miss;
            CHECK(ResolveValueSteps(small.Steps(), host, &miss) == nullptr);
            CHECK(miss.reason == ValueLocationMissReason::BagLayoutMismatch && miss.step == 1);
        }

        auto cloned = hosted.host.bag.TryClone(fixture.allocator);
        REQUIRE(cloned);
        changed.bag = Move(cloned.Value());
        CHECK(ResolveValueSteps(small.Steps(), &changed) != nullptr);
    }

    CHECK(fixture.Finish());
}

// PropertyBag 멤버의 실패 사유다. 단계 번호는 경로 전체에서 센다.
TEST(ValueLocation_BagMemberFailures) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    {
        HostedBag hosted(fixture);
        REQUIRE(hosted.ready);
        ValueLocation out;
        const PathStep small[] = {PathStep{SmallId}};
        CHECK(Same(hosted.Resolve(small, out, TypeId{}), ErrorCode::NotFound,
                   PropertyPathError::InstancedEmpty, 0));
        // 묶음 struct가 아닌 형식과 등록되지 않은 형식이다.
        for (const TypeId content : {GeneratedType<AssignInner>::Id(), TypeId{0x5281, 77}}) {
            CHECK(Same(hosted.Resolve(small, out, content), ErrorCode::NotFound,
                       PropertyPathError::NotStruct, 0));
        }

        const PathStep missing[] = {PathStep{MissingId}};
        CHECK(Same(hosted.Resolve(missing, out, hosted.bagType), ErrorCode::NotFound,
                   PropertyPathError::UnknownField, 1));
        const PathStep intoNumber[] = {PathStep{SmallId}, PathStep{MissingId}};
        CHECK(Same(hosted.Resolve(intoNumber, out, hosted.bagType), ErrorCode::TypeMismatch,
                   PropertyPathError::NotStruct, 2));
        const PathStep innerMissing[] = {PathStep{InnerId}, PathStep{MissingId}};
        CHECK(Same(hosted.Resolve(innerMissing, out, hosted.bagType), ErrorCode::NotFound,
                   PropertyPathError::UnknownField, 2));
        CHECK(out.Steps().Size() == 0);
    }

    CHECK(fixture.Finish());
}

} // namespace value_location_bag_tests_file
