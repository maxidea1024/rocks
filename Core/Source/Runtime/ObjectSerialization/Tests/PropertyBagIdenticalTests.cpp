#include <ReflectionTestFixtures/InstancedStructFixture.generated.h>
#include <ReflectionTestFixtures/PropertyBagFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyBagLayouts.h>
#include <ObjectSerialization/PropertyBagIdentical.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

// 매개변수 묶음 같음 시험이다(Docs/Design/ReflectionExtensions.ko.md 28.4절 — 리플렉션 B9n): 비어
// 있음, 서술(이름 대소문자 무시·id·종류·수), 값 종류마다의 차이, 삽입 순서만 다른 Set·Map,
// 대소문자만 다른 Name, 실수 비트(NaN·−0), struct 멤버의 Record 비교와 살아 있는 weak 대상 거부.
using namespace rocks;
using reflection_fixture::InstancedPoint;
using reflection_fixture::PropertyBagHolder;
using reflection_fixture::PropertyBagWeakPoint;
namespace property_bag_identical_tests_file {

namespace {

constexpr Guid CountId{0x5249, 1};
constexpr Guid FlagId{0x5249, 2};
constexpr Guid SpeedId{0x5249, 3};
constexpr Guid RatioId{0x5249, 4};
constexpr Guid LabelId{0x5249, 5};
constexpr Guid TagId{0x5249, 6};
constexpr Guid CaptionId{0x5249, 7};
constexpr Guid PointId{0x5249, 8};
constexpr Guid PointsId{0x5249, 9};
constexpr Guid LabelsId{0x5249, 10};
constexpr Guid CostsId{0x5249, 11};
constexpr Guid TagsId{0x5249, 12};
constexpr Guid WeakId{0x5249, 13};
constexpr Guid TargetId{0x5249, 14};

// 같음 시험 환경이다(형식 등록·Name pool·Registry).
struct IdenticalFixture {
    SystemAllocator allocator;
    NamePool names{allocator};
    TypeRegistry types{allocator};
    // pool은 Start가 연다(Registry는 pool 주소만 빌린다).
    ObjectRegistry objects{allocator, types, ContextId{0x504249, 1}, NamesOf(names)};

    static RegistryOptions NamesOf(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    bool Start() noexcept {
        return names.Initialize(NamePoolConfig{}) &&
               GeneratedType<InstancedPoint>::Register(types) &&
               GeneratedType<PropertyBagWeakPoint>::Register(types) &&
               GeneratedType<reflection_fixture::PropertyBagHost>::Register(types) &&
               GeneratedType<PropertyBagHolder>::Register(types);
    }

    // 묶음이 모두 놓인 뒤 부른다.
    bool Finish() noexcept {
        return static_cast<bool>(objects.Shutdown(objects.OwnerAccess())) &&
               static_cast<bool>(types.PropertyBags().Collect()) &&
               static_cast<bool>(types.Shutdown());
    }

    Result<bool> Same(const PropertyBag& left, const PropertyBag& right) noexcept {
        return PropertyBagIdentical(allocator, objects, objects.OwnerAccess(), left, right);
    }

    bool IsSame(const PropertyBag& left, const PropertyBag& right) noexcept {
        auto same = Same(left, right);
        return same && same.Value();
    }

    bool IsDifferent(const PropertyBag& left, const PropertyBag& right) noexcept {
        auto same = Same(left, right);
        return same && !same.Value();
    }
};

PropertyBagPropertyDesc
IdenticalDesc(Allocator& allocator, Guid id, StringView name, PropertyBagPropertyType type,
              TypeId typeId = TypeId{},
              PropertyBagContainerType container = PropertyBagContainerType::None,
              PropertyBagPropertyType keyType = PropertyBagPropertyType::None) noexcept {
    PropertyBagPropertyDesc desc(allocator);
    desc.id = id;
    if (!desc.name.TryAssign(name)) {
        platform::Fatal("PropertyBag identical test descriptor name allocation failed");
    }

    desc.valueType = type;
    desc.valueTypeId = typeId;
    desc.container = container;
    desc.keyType = keyType;
    return desc;
}

void IdenticalPush(Array<PropertyBagPropertyDesc>& descs, PropertyBagPropertyDesc desc) noexcept {
    if (!descs.TryPushBack(Move(desc))) {
        platform::Fatal("PropertyBag identical test descriptor push failed");
    }
}

void IdenticalDescribe(IdenticalFixture& fixture, PropertyBag& bag,
                       Span<const PropertyBagPropertyDesc> descs) noexcept {
    if (!bag.AddProperties(fixture.types, fixture.allocator, descs)) {
        platform::Fatal("PropertyBag identical test describe failed");
    }
}

// Count(Int32) 하나의 묶음이다(이름·id·종류를 바꿔 서술 차이를 만든다).
void CountOnly(IdenticalFixture& fixture, PropertyBag& bag, StringView name = "Count",
               Guid id = CountId,
               PropertyBagPropertyType type = PropertyBagPropertyType::Int32) noexcept {
    Array<PropertyBagPropertyDesc> descs(fixture.allocator);
    IdenticalPush(descs, IdenticalDesc(fixture.allocator, id, name, type));
    IdenticalDescribe(fixture, bag, descs.View());
}

FieldValue IdenticalValue(Allocator& allocator, ValueKind kind) noexcept {
    FieldValue value(allocator);
    value.kind = kind;
    return value;
}

// 값 시험 묶음의 서술이다.
Array<PropertyBagPropertyDesc> ValueDescs(Allocator& allocator) noexcept {
    using Type = PropertyBagPropertyType;
    using Container = PropertyBagContainerType;
    const TypeId point = TypeIdOf<InstancedPoint>();
    Array<PropertyBagPropertyDesc> descs(allocator);
    IdenticalPush(descs, IdenticalDesc(allocator, CountId, "Count", Type::Int32));
    IdenticalPush(descs, IdenticalDesc(allocator, FlagId, "Flag", Type::Bool));
    IdenticalPush(descs, IdenticalDesc(allocator, LabelId, "Label", Type::String));
    IdenticalPush(descs, IdenticalDesc(allocator, TagId, "Tag", Type::Name));
    IdenticalPush(descs, IdenticalDesc(allocator, CaptionId, "Caption", Type::Text));
    IdenticalPush(descs, IdenticalDesc(allocator, PointId, "Point", Type::Struct, point));
    IdenticalPush(
        descs, IdenticalDesc(allocator, PointsId, "Points", Type::Struct, point, Container::Array));
    IdenticalPush(descs, IdenticalDesc(allocator, LabelsId, "Labels", Type::String, TypeId{},
                                       Container::Set));
    IdenticalPush(descs, IdenticalDesc(allocator, CostsId, "Costs", Type::String, TypeId{},
                                       Container::Map, Type::Int32));
    IdenticalPush(descs,
                  IdenticalDesc(allocator, TagsId, "Tags", Type::Name, TypeId{}, Container::Set));
    return descs;
}

// 값 시험 묶음에서 하나만 바꾸는 갈래다(None = 기준 값, Reordered = Set·Map 삽입 순서와 Name
// 대소문자만 다름).
enum class ValueVariant : uint8 {
    None,
    Reordered,
    Count,
    Flag,
    Label,
    Tag,
    Caption,
    PointMember,
    PointsElement,
    PointsLength,
    LabelsElement,
    CostsValue,
    CostsKey,
    TagsElement
};

void AddLabel(PropertyBagSetRef& set, Allocator& allocator, StringView text) noexcept {
    FieldValue value = IdenticalValue(allocator, ValueKind::Utf8String);
    REQUIRE(value.string.TryAssign(text));
    REQUIRE(set.Add(value));
}

void SetCost(PropertyBagMapRef& map, Allocator& allocator, int64 key, StringView text) noexcept {
    FieldValue keyValue = IdenticalValue(allocator, ValueKind::Int32);
    keyValue.signedInteger = key;
    FieldValue value = IdenticalValue(allocator, ValueKind::Utf8String);
    REQUIRE(value.string.TryAssign(text));
    REQUIRE(map.Set(keyValue, value));
}

void AddTag(PropertyBagSetRef& set, Allocator& allocator, Name name) noexcept {
    FieldValue value = IdenticalValue(allocator, ValueKind::Name);
    value.name = name;
    REQUIRE(set.Add(value));
}

Name Intern(IdenticalFixture& fixture, StringView text) noexcept {
    auto name = fixture.names.TryIntern(text);
    if (!name) {
        platform::Fatal("PropertyBag identical test name intern failed");
    }

    return name.Value();
}

// 값 시험 묶음을 채운다.
void FillValues(IdenticalFixture& fixture, PropertyBag& bag, ValueVariant variant) noexcept {
    Allocator& allocator = fixture.allocator;
    auto descs = ValueDescs(allocator);
    IdenticalDescribe(fixture, bag, descs.View());
    const bool reordered = variant == ValueVariant::Reordered;
    REQUIRE(bag.SetInt64("Count", variant == ValueVariant::Count ? 8 : 7));
    REQUIRE(bag.SetBool("Flag", variant != ValueVariant::Flag));
    REQUIRE(bag.SetString("Label", variant == ValueVariant::Label ? "spots" : "spot"));
    REQUIRE(bag.SetName("Tag", Intern(fixture, variant == ValueVariant::Tag ? "Socket_8"
                                               : reordered                  ? "SOCKET_7"
                                                                            : "Socket_7")));
    REQUIRE(bag.SetText("Caption",
                        Text::FromValue(variant == ValueVariant::Caption ? "hullo" : "hello")));
    InstancedPoint point(allocator);
    point.x = variant == ValueVariant::PointMember ? 4 : 3;
    REQUIRE(point.label.TryAssign("pin"));
    REQUIRE(bag.SetStruct("Point", TypeIdOf<InstancedPoint>(), &point));
    auto points = bag.GetMutableArray("Points");
    REQUIRE(points);
    point.x = 1;
    REQUIRE(points.Value().AddStruct(TypeIdOf<InstancedPoint>(), &point));
    point.x = variant == ValueVariant::PointsElement ? 9 : 2;
    REQUIRE(points.Value().AddStruct(TypeIdOf<InstancedPoint>(), &point));
    if (variant == ValueVariant::PointsLength) {
        REQUIRE(points.Value().AddDefault());
    }

    auto labels = bag.GetMutableSet("Labels");
    REQUIRE(labels);
    const StringView second = variant == ValueVariant::LabelsElement ? "c" : "b";
    if (reordered) {
        AddLabel(labels.Value(), allocator, second);
        AddLabel(labels.Value(), allocator, "a");
    } else {
        AddLabel(labels.Value(), allocator, "a");
        AddLabel(labels.Value(), allocator, second);
    }

    auto costs = bag.GetMutableMap("Costs");
    REQUIRE(costs);
    const int64 secondKey = variant == ValueVariant::CostsKey ? 3 : 2;
    const StringView secondCost = variant == ValueVariant::CostsValue ? "too" : "two";
    if (reordered) {
        SetCost(costs.Value(), allocator, secondKey, secondCost);
        SetCost(costs.Value(), allocator, 1, "one");
    } else {
        SetCost(costs.Value(), allocator, 1, "one");
        SetCost(costs.Value(), allocator, secondKey, secondCost);
    }

    auto tags = bag.GetMutableSet("Tags");
    REQUIRE(tags);
    AddTag(tags.Value(), allocator, Intern(fixture, reordered ? "GRIP" : "Grip"));
    AddTag(tags.Value(), allocator,
           Intern(fixture, variant == ValueVariant::TagsElement ? "Tip" : "Hilt"));
}

} // namespace

// 비어 있음과 서술: 둘 다 비면 같고 하나만 비면 다르다. 서술 이름은 대소문자를 무시하고, id·값
// 종류·서술 수가 다르면 다르다.
TEST(PropertyBagIdentical_EmptyAndDescriptors) {
    IdenticalFixture fixture;
    REQUIRE(fixture.Start());
    {
        PropertyBag empty;
        PropertyBag otherEmpty;
        PropertyBag count;
        CountOnly(fixture, count);
        CHECK(fixture.IsSame(empty, otherEmpty));
        CHECK(fixture.IsDifferent(empty, count));
        CHECK(fixture.IsDifferent(count, empty));
        CHECK(fixture.IsSame(count, count));

        PropertyBag lower;
        CountOnly(fixture, lower, "COUNT");
        CHECK(lower.StructType().Id() != count.StructType().Id());
        CHECK(fixture.IsSame(count, lower));
        PropertyBag otherId;
        CountOnly(fixture, otherId, "Count", FlagId);
        CHECK(fixture.IsDifferent(count, otherId));
        PropertyBag otherType;
        CountOnly(fixture, otherType, "Count", CountId, PropertyBagPropertyType::Int64);
        CHECK(fixture.IsDifferent(count, otherType));
        PropertyBag longer;
        CountOnly(fixture, longer);
        Array<PropertyBagPropertyDesc> flag(fixture.allocator);
        IdenticalPush(
            flag, IdenticalDesc(fixture.allocator, FlagId, "Flag", PropertyBagPropertyType::Bool));
        REQUIRE(longer.AddProperties(fixture.types, fixture.allocator, flag.View()));
        CHECK(fixture.IsDifferent(count, longer));
        CHECK(fixture.IsDifferent(longer, count));
    }

    CHECK(fixture.Finish());
}

// 값: 기준 값끼리와 Set·Map 삽입 순서·Name 대소문자만 다른 묶음은 같고, 값 하나(정수·Bool·
// String·Name·Text·struct 멤버·struct 원소·Array 길이·Set 원소·Map 값·Map 키·Name Set 원소)만
// 달라도 양쪽 방향 모두 다르다.
TEST(PropertyBagIdentical_ValuesAndContainers) {
    IdenticalFixture fixture;
    REQUIRE(fixture.Start());
    {
        PropertyBag base;
        FillValues(fixture, base, ValueVariant::None);
        PropertyBag same;
        FillValues(fixture, same, ValueVariant::None);
        CHECK(fixture.IsSame(base, same));
        PropertyBag reordered;
        FillValues(fixture, reordered, ValueVariant::Reordered);
        CHECK(fixture.IsSame(base, reordered));
        CHECK(fixture.IsSame(reordered, base));

        const ValueVariant variants[] = {
            ValueVariant::Count,         ValueVariant::Flag,         ValueVariant::Label,
            ValueVariant::Tag,           ValueVariant::Caption,      ValueVariant::PointMember,
            ValueVariant::PointsElement, ValueVariant::PointsLength, ValueVariant::LabelsElement,
            ValueVariant::CostsValue,    ValueVariant::CostsKey,     ValueVariant::TagsElement};
        for (ValueVariant variant : variants) {
            PropertyBag changed;
            FillValues(fixture, changed, variant);
            CHECK(fixture.IsDifferent(base, changed));
            CHECK(fixture.IsDifferent(changed, base));
        }
    }

    CHECK(fixture.Finish());
}

// 실수는 비트로 본다: 같은 NaN 비트는 같고, 0과 −0은 다르다(Float32·Float64).
TEST(PropertyBagIdentical_FloatsCompareBits) {
    IdenticalFixture fixture;
    REQUIRE(fixture.Start());
    {
        Array<PropertyBagPropertyDesc> descs(fixture.allocator);
        IdenticalPush(descs, IdenticalDesc(fixture.allocator, SpeedId, "Speed",
                                           PropertyBagPropertyType::Float32));
        IdenticalPush(descs, IdenticalDesc(fixture.allocator, RatioId, "Ratio",
                                           PropertyBagPropertyType::Float64));
        const auto make = [&](PropertyBag& bag, double speed, double ratio) noexcept {
            IdenticalDescribe(fixture, bag, descs.View());
            FieldValue single = IdenticalValue(fixture.allocator, ValueKind::Float32);
            single.float32 = static_cast<float>(speed);
            REQUIRE(bag.SetValue("Speed", single));
            REQUIRE(bag.SetFloat64("Ratio", ratio));
        };

        const double nan = platform::BitCast<double>(uint64{0x7ff8000000000001ull});
        PropertyBag left;
        make(left, nan, nan);
        PropertyBag right;
        make(right, nan, nan);
        CHECK(fixture.IsSame(left, right));
        PropertyBag zero;
        make(zero, 0.0, 0.0);
        PropertyBag negativeSpeed;
        make(negativeSpeed, -0.0, 0.0);
        PropertyBag negativeRatio;
        make(negativeRatio, 0.0, -0.0);
        CHECK(fixture.IsDifferent(zero, negativeSpeed));
        CHECK(fixture.IsDifferent(zero, negativeRatio));
        CHECK(fixture.IsDifferent(zero, left));
    }

    CHECK(fixture.Finish());
}

// weak 값: 묶음 Object 멤버는 handle로 본다. struct 멤버 안 weak는 null이면 Record로 비교하고,
// 살아 있는 대상이면 Record가 담을 수 없어 Unsupported다(조용히 같다고 하지 않는다).
TEST(PropertyBagIdentical_WeakValuesAndStructRecordLimit) {
    IdenticalFixture fixture;
    REQUIRE(fixture.Start());
    {
        ObjectRegistry& objects = fixture.objects;
        auto first = objects.NewObject<PropertyBagHolder>(objects.OwnerAccess(),
                                                          TypeIdOf<PropertyBagHolder>());
        REQUIRE(first);
        auto second = objects.NewObject<PropertyBagHolder>(objects.OwnerAccess(),
                                                           TypeIdOf<PropertyBagHolder>());
        REQUIRE(second);
        Array<PropertyBagPropertyDesc> descs(fixture.allocator);
        IdenticalPush(descs, IdenticalDesc(fixture.allocator, TargetId, "Target",
                                           PropertyBagPropertyType::Object,
                                           TypeIdOf<PropertyBagHolder>()));
        IdenticalPush(descs, IdenticalDesc(fixture.allocator, WeakId, "Weak",
                                           PropertyBagPropertyType::Struct,
                                           TypeIdOf<PropertyBagWeakPoint>()));
        const auto make = [&](PropertyBag& bag, ObjectHandle target) noexcept {
            IdenticalDescribe(fixture, bag, descs.View());
            FieldValue weak = IdenticalValue(fixture.allocator, ValueKind::WeakObjectReference);
            weak.reference = target;
            REQUIRE(bag.SetValue("Target", weak));
        };

        PropertyBag left;
        make(left, first.Value().Handle());
        PropertyBag right;
        make(right, first.Value().Handle());
        CHECK(fixture.IsSame(left, right));
        PropertyBag other;
        make(other, second.Value().Handle());
        CHECK(fixture.IsDifferent(left, other));

        PropertyBagWeakPoint point;
        point.target = WeakObjectRef<Object>(first.Value().Handle());
        point.value = 5;
        REQUIRE(right.SetStruct("Weak", TypeIdOf<PropertyBagWeakPoint>(), &point));
        auto unsupported = fixture.Same(left, right);
        CHECK(!unsupported && unsupported.Error() == ErrorCode::Unsupported);
        point.target = WeakObjectRef<Object>();
        REQUIRE(right.SetStruct("Weak", TypeIdOf<PropertyBagWeakPoint>(), &point));
        CHECK(fixture.IsDifferent(left, right));
        point.value = 0;
        REQUIRE(right.SetStruct("Weak", TypeIdOf<PropertyBagWeakPoint>(), &point));
        CHECK(fixture.IsSame(left, right));
    }

    CHECK(fixture.Finish());
}

} // namespace property_bag_identical_tests_file
