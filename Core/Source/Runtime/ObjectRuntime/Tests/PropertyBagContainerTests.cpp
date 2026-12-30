#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/InterfaceFixture.generated.h>
#include <ReflectionTestFixtures/MapFixture.generated.h>
#include <ReflectionTestFixtures/TextFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyBagLayouts.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 매개변수 묶음 컨테이너 시험이다(Docs/Design/StateTree/02-PropertyBag.ko.md 2.11·2.13절 —
// SR0a2): 컨테이너 서술 규칙, Array·Set·Map 읽기·쓰기(종류·범위·enum·Class 검사, 순번 범위,
// 중복·없음, 상한), 단일 값 API 거부, 서술 변경·사본·옮기기에서의 깊은 복사와 호환 판정.
using namespace rocks;
using reflection_fixture::AssignInner;
using reflection_fixture::AssignKindBase;
using reflection_fixture::AssignKindCurrent;
using reflection_fixture::InterfaceUser;
using reflection_fixture::MapColor;
using reflection_fixture::TextQuality;
namespace property_bag_container_tests_file {

namespace {

// 컨테이너 서술 하나를 만든다(이름 할당 실패는 시험 환경 고장이라 Fatal이다).
PropertyBagPropertyDesc
ContainerDesc(Allocator& allocator, Guid id, StringView name, PropertyBagContainerType container,
              PropertyBagPropertyType type, TypeId typeId = TypeId{},
              PropertyBagPropertyType keyType = PropertyBagPropertyType::None,
              TypeId keyTypeId = TypeId{}) noexcept {
    PropertyBagPropertyDesc desc(allocator);
    desc.id = id;
    if (!desc.name.TryAssign(name)) {
        platform::Fatal("PropertyBag container test descriptor name allocation failed");
    }

    desc.container = container;
    desc.valueType = type;
    desc.valueTypeId = typeId;
    desc.keyType = keyType;
    desc.keyTypeId = keyTypeId;
    return desc;
}

// 정수 값이다(부호 있는 종류는 signedInteger, 부호 없는 종류는 unsignedInteger).
FieldValue ContainerInteger(Allocator& allocator, ValueKind kind, int64 value) noexcept {
    FieldValue field(allocator);
    field.kind = kind;
    field.signedInteger = value;
    field.unsignedInteger = static_cast<uint64>(value);
    return field;
}

FieldValue ContainerEnum(Allocator& allocator, TypeId type, int64 value) noexcept {
    FieldValue field(allocator);
    field.kind = ValueKind::Enum;
    field.type = type;
    field.signedInteger = value;
    return field;
}

FieldValue ContainerString(Allocator& allocator, StringView value) noexcept {
    FieldValue field(allocator);
    field.kind = ValueKind::Utf8String;
    if (!field.string.TryAssign(value)) {
        platform::Fatal("PropertyBag container test string allocation failed");
    }

    return field;
}

FieldValue ContainerClass(Allocator& allocator, TypeId type) noexcept {
    FieldValue field(allocator);
    field.kind = ValueKind::ClassReference;
    field.guid = type;
    return field;
}

// 묶음 시험 환경이다(TypeRegistry + 반사 시험 형식).
struct ContainerFixture {
    SystemAllocator allocator;
    TypeRegistry types{allocator};
    ModuleRegistration registration{types, allocator};

    bool Start() noexcept {
        return static_cast<bool>(
            generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    }

    // 끝: 모든 묶음이 놓인 뒤 부른다(배치가 담긴 형식을 붙잡으므로 등록 해제 전에 거둔다).
    bool Finish() noexcept {
        return static_cast<bool>(types.PropertyBags().Collect()) &&
               static_cast<bool>(registration.Unregister()) && static_cast<bool>(types.Shutdown());
    }
};

} // namespace

// 컨테이너 서술 규칙(2.13절 표): Set 원소·Map 키 해시 가능, Map 키 필수, Map Name 키·값 거부,
// 키 type id 유무, Map이 아닌 키 거부, 담을 수 없는 원소 struct, 받는 조합은 배치가 된다.
TEST(PropertyBag_ContainerDescriptors) {
    ContainerFixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    PropertyBagLayouts& layouts = fixture.types.PropertyBags();
    const TypeId color = GeneratedType<MapColor>::Id();
    const TypeId inner = GeneratedType<AssignInner>::Id();
    const TypeId kindBase = GeneratedType<AssignKindBase>::Id();
    const Guid id{0x5231, 1};
    PropertyBagError reason = PropertyBagError::None;
    const auto refuse = [&](PropertyBagPropertyDesc desc, PropertyBagError expected) noexcept {
        reason = PropertyBagError::None;
        auto lease = layouts.Acquire(Span<const PropertyBagPropertyDesc>(&desc, 1), &reason);
        CHECK(!lease && lease.Error() == ErrorCode::InvalidArgument);
        CHECK(reason == expected);
    };
    const auto accept = [&](PropertyBagPropertyDesc desc) noexcept {
        auto lease = layouts.Acquire(Span<const PropertyBagPropertyDesc>(&desc, 1), &reason);
        CHECK(lease);
    };

    using Container = PropertyBagContainerType;
    using Type = PropertyBagPropertyType;
    // Set 원소: 실수·Text·struct·Object는 해시할 수 없다.
    refuse(ContainerDesc(allocator, id, "S", Container::Set, Type::Float64),
           PropertyBagError::KeyTypeNotHashable);
    refuse(ContainerDesc(allocator, id, "S", Container::Set, Type::Text),
           PropertyBagError::KeyTypeNotHashable);
    refuse(ContainerDesc(allocator, id, "S", Container::Set, Type::Struct, inner),
           PropertyBagError::KeyTypeNotHashable);
    refuse(ContainerDesc(allocator, id, "S", Container::Set, Type::Object, kindBase),
           PropertyBagError::KeyTypeNotHashable);
    // Map: 키 없음, Name 키·값, 해시할 수 없는 키, 키 type id 없음·불필요.
    refuse(ContainerDesc(allocator, id, "M", Container::Map, Type::Int32),
           PropertyBagError::KeyTypeMissing);
    refuse(ContainerDesc(allocator, id, "M", Container::Map, Type::Int32, TypeId{}, Type::Name),
           PropertyBagError::NameInErasedMap);
    refuse(ContainerDesc(allocator, id, "M", Container::Map, Type::Name, TypeId{}, Type::Int32),
           PropertyBagError::NameInErasedMap);
    refuse(ContainerDesc(allocator, id, "M", Container::Map, Type::Int32, TypeId{}, Type::Float32),
           PropertyBagError::KeyTypeNotHashable);
    refuse(ContainerDesc(allocator, id, "M", Container::Map, Type::Int32, TypeId{}, Type::Struct,
                         inner),
           PropertyBagError::KeyTypeNotHashable);
    refuse(ContainerDesc(allocator, id, "M", Container::Map, Type::Int32, TypeId{}, Type::Enum),
           PropertyBagError::TypeIdMissing);
    refuse(ContainerDesc(allocator, id, "M", Container::Map, Type::Int32, TypeId{}, Type::Int32,
                         color),
           PropertyBagError::TypeIdUnexpected);
    // Map이 아닌 컨테이너의 키는 받지 않는다.
    refuse(ContainerDesc(allocator, id, "A", Container::Array, Type::Int32, TypeId{}, Type::Int32),
           PropertyBagError::TypeIdUnexpected);
    // 원소 형식도 단일 값과 같은 검사를 거친다.
    refuse(ContainerDesc(allocator, id, "A", Container::Array, Type::Enum),
           PropertyBagError::TypeIdMissing);
    refuse(ContainerDesc(allocator, id, "A", Container::Array, Type::Enum, inner),
           PropertyBagError::TypeKindMismatch);
    refuse(
        ContainerDesc(allocator, id, "M", Container::Map, Type::Int32, TypeId{}, Type::Enum, inner),
        PropertyBagError::TypeKindMismatch);
    {
        PropertyBagPropertyDesc missing =
            ContainerDesc(allocator, id, "M", Container::Map, Type::Int32, TypeId{}, Type::Enum,
                          TypeId{0x5231, 99});
        auto lease = layouts.Acquire(Span<const PropertyBagPropertyDesc>(&missing, 1), &reason);
        CHECK(!lease && lease.Error() == ErrorCode::NotFound);
        CHECK(reason == PropertyBagError::TypeNotFound);
    }

    CHECK(layouts.Count() == 0);
    // 받는 조합: Bool 키, enum 키, Set<Name>, Array<Text>, enum 원소 Array, struct 값 Map.
    accept(ContainerDesc(allocator, id, "M", Container::Map, Type::Float64, TypeId{}, Type::Bool));
    accept(
        ContainerDesc(allocator, id, "M", Container::Map, Type::Struct, inner, Type::Enum, color));
    accept(ContainerDesc(allocator, id, "S", Container::Set, Type::Name));
    accept(ContainerDesc(allocator, id, "A", Container::Array, Type::Text));
    accept(ContainerDesc(allocator, id, "A", Container::Array, Type::Enum, color));
    CHECK(fixture.Finish());
}

// Array 접근: 생성 상자(수·String·Name·Text·Soft·Class)와 형식 지움 상자(enum·struct), 순번 범위,
// 쓰기 검사(범위·enum·Class), 넣기·지우기·비우기, 상한.
TEST(PropertyBag_ContainerArrays) {
    ContainerFixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    TypeRegistry& types = fixture.types;
    const TypeId color = GeneratedType<MapColor>::Id();
    const TypeId inner = GeneratedType<AssignInner>::Id();
    const TypeId kindBase = GeneratedType<AssignKindBase>::Id();
    const TypeId kindCurrent = GeneratedType<AssignKindCurrent>::Id();
    using Container = PropertyBagContainerType;
    using Type = PropertyBagPropertyType;
    {
        PropertyBagPropertyDesc descs[] = {
            ContainerDesc(allocator, Guid{0x5231, 10}, "Small", Container::Array, Type::Int8),
            ContainerDesc(allocator, Guid{0x5231, 11}, "Labels", Container::Array, Type::String),
            ContainerDesc(allocator, Guid{0x5231, 12}, "Tags", Container::Array, Type::Name),
            ContainerDesc(allocator, Guid{0x5231, 13}, "Captions", Container::Array, Type::Text),
            ContainerDesc(allocator, Guid{0x5231, 14}, "Colors", Container::Array, Type::Enum,
                          color),
            ContainerDesc(allocator, Guid{0x5231, 15}, "Inners", Container::Array, Type::Struct,
                          inner),
            ContainerDesc(allocator, Guid{0x5231, 16}, "Assets", Container::Array, Type::SoftObject,
                          kindBase),
            ContainerDesc(allocator, Guid{0x5231, 17}, "Kinds", Container::Array, Type::Class,
                          kindBase),
            ContainerDesc(allocator, Guid{0x5231, 18}, "Bytes", Container::Array, Type::UInt8),
            ContainerDesc(allocator, Guid{0x5231, 19}, "Speed", Container::None, Type::Float32)};
        PropertyBag bag;
        REQUIRE(bag.MigrateTo(types, allocator, descs));

        // 찾기: 없는 이름 NotFound, 다른 종류(Array 아님·단일 값) TypeMismatch. 단일 값 API는
        // 컨테이너에 TypeMismatch다.
        auto missing = bag.GetArray("Nope");
        CHECK(!missing && missing.Error() == ErrorCode::NotFound);
        auto single = bag.GetMutableArray("Speed");
        CHECK(!single && single.Error() == ErrorCode::TypeMismatch);
        auto notSet = bag.GetSet("Small");
        CHECK(!notSet && notSet.Error() == ErrorCode::TypeMismatch);
        auto notMap = bag.GetMutableMap("Small");
        CHECK(!notMap && notMap.Error() == ErrorCode::TypeMismatch);
        FieldValue read(allocator);
        auto whole = bag.GetValue("Small", read);
        CHECK(!whole && whole.Error() == ErrorCode::TypeMismatch);
        auto wholeSet = bag.SetValue("Small", ContainerInteger(allocator, ValueKind::Int8, 1));
        CHECK(!wholeSet && wholeSet.Error() == ErrorCode::TypeMismatch);
        auto number = bag.GetInt64("Small");
        CHECK(!number && number.Error() == ErrorCode::TypeMismatch);

        // 수 원소: 범위 밖은 Overflow로 원소를 남기지 않고, 종류가 다르면 TypeMismatch다.
        {
            auto small = bag.GetMutableArray("Small");
            REQUIRE(small);
            PropertyBagArrayRef& array = small.Value();
            CHECK(array.ElementType().kind == ValueKind::Int8);
            CHECK(array.AddValue(ContainerInteger(allocator, ValueKind::Int8, -128)).Value() == 0);
            CHECK(array.AddValue(ContainerInteger(allocator, ValueKind::Int8, 127)).Value() == 1);
            auto wide = array.AddValue(ContainerInteger(allocator, ValueKind::Int8, 128));
            CHECK(!wide && wide.Error() == ErrorCode::Overflow);
            auto wrongKind = array.AddValue(ContainerString(allocator, "x"));
            CHECK(!wrongKind && wrongKind.Error() == ErrorCode::TypeMismatch);
            CHECK(array.Num() == 2);
            auto setWide = array.SetValue(0, ContainerInteger(allocator, ValueKind::Int8, -129));
            CHECK(!setWide && setWide.Error() == ErrorCode::Overflow);
            REQUIRE(array.GetValue(0, read));
            CHECK(read.kind == ValueKind::Int8 && read.signedInteger == -128);
            // 순번 범위: 읽기·쓰기·지우기는 Num 미만, 넣기는 Num 이하.
            auto past = array.GetValue(2, read);
            CHECK(!past && past.Error() == ErrorCode::InvalidArgument);
            auto pastSet = array.SetValue(2, ContainerInteger(allocator, ValueKind::Int8, 1));
            CHECK(!pastSet && pastSet.Error() == ErrorCode::InvalidArgument);
            auto pastRemove = array.RemoveAt(2);
            CHECK(!pastRemove && pastRemove.Error() == ErrorCode::InvalidArgument);
            auto pastInsert = array.InsertDefault(3);
            CHECK(!pastInsert && pastInsert.Error() == ErrorCode::InvalidArgument);
            REQUIRE(array.InsertDefault(1));
            REQUIRE(array.InsertDefault(3));
            CHECK(array.Num() == 4);
            REQUIRE(array.GetValue(1, read));
            CHECK(read.signedInteger == 0);
            REQUIRE(array.GetValue(2, read));
            CHECK(read.signedInteger == 127);
            REQUIRE(array.RemoveAt(0));
            REQUIRE(array.GetValue(0, read));
            CHECK(read.signedInteger == 0);
            CHECK(array.Num() == 3);
            array.Empty();
            CHECK(array.Num() == 0);
        }

        // String·Name·Text 원소.
        {
            auto labels = bag.GetMutableArray("Labels");
            REQUIRE(labels);
            REQUIRE(labels.Value().AddValue(ContainerString(allocator, "front")));
            REQUIRE(labels.Value().AddDefault());
            REQUIRE(labels.Value().SetValue(1, ContainerString(allocator, "back")));
            REQUIRE(labels.Value().GetValue(1, read));
            CHECK(read.kind == ValueKind::Utf8String && read.string.View() == StringView("back"));
            NamePool names(allocator);
            REQUIRE(names.Initialize());
            auto socket = names.TryIntern("Socket_7");
            REQUIRE(socket);
            auto tags = bag.GetMutableArray("Tags");
            REQUIRE(tags);
            FieldValue tag(allocator);
            tag.kind = ValueKind::Name;
            tag.name = socket.Value();
            REQUIRE(tags.Value().AddValue(tag));
            REQUIRE(tags.Value().GetValue(0, read));
            CHECK(read.kind == ValueKind::Name && read.name == socket.Value());
            auto captions = bag.GetMutableArray("Captions");
            REQUIRE(captions);
            FieldValue caption(allocator);
            caption.kind = ValueKind::Text;
            caption.text = Text::FromValue("hello");
            REQUIRE(captions.Value().AddValue(caption));
            REQUIRE(captions.Value().GetValue(0, read));
            CHECK(read.kind == ValueKind::Text && read.text.IsIdentical(caption.text));
        }

        // enum 원소: 기본은 대체 규칙 값(MapColor는 0이 열거자가 아니라 Red), 선언되지 않은 값은
        // InvalidArgument, 다른 enum ID는 TypeMismatch.
        {
            auto colors = bag.GetMutableArray("Colors");
            REQUIRE(colors);
            PropertyBagArrayRef& array = colors.Value();
            CHECK(array.ElementType().kind == ValueKind::Enum && array.ElementType().type == color);
            REQUIRE(array.AddDefault());
            REQUIRE(array.GetValue(0, read));
            CHECK(read.kind == ValueKind::Enum && read.type == color &&
                  read.signedInteger == static_cast<int64>(MapColor::Red));
            auto zero = array.AddValue(ContainerEnum(allocator, color, 0));
            CHECK(!zero && zero.Error() == ErrorCode::InvalidArgument);
            auto other =
                array.AddValue(ContainerEnum(allocator, GeneratedType<TextQuality>::Id(), 1));
            CHECK(!other && other.Error() == ErrorCode::TypeMismatch);
            REQUIRE(array.AddValue(
                ContainerEnum(allocator, color, static_cast<int64>(MapColor::Blue))));
            REQUIRE(array.InsertDefault(0));
            REQUIRE(array.GetValue(0, read));
            CHECK(read.signedInteger == static_cast<int64>(MapColor::Red));
            REQUIRE(array.GetValue(2, read));
            CHECK(read.signedInteger == static_cast<int64>(MapColor::Blue));
            CHECK(array.Num() == 3);
        }

        // struct 원소: 주소 읽기·쓰기, 깊은 복사 더하기·쓰기, FieldValue 읽기는 Unsupported.
        {
            auto inners = bag.GetMutableArray("Inners");
            REQUIRE(inners);
            PropertyBagArrayRef& array = inners.Value();
            AssignInner value;
            value.value = 42;
            CHECK(array.AddStruct(inner, &value).Value() == 0);
            REQUIRE(array.AddDefault());
            auto wrongType = array.AddStruct(color, &value);
            CHECK(!wrongType && wrongType.Error() == ErrorCode::TypeMismatch);
            auto unsupported = array.GetValue(0, read);
            CHECK(!unsupported && unsupported.Error() == ErrorCode::Unsupported);
            auto first = array.GetStruct(0, inner);
            REQUIRE(first);
            CHECK(static_cast<const AssignInner*>(first.Value())->value == 42);
            auto second = array.GetMutableStruct(1, inner);
            REQUIRE(second);
            CHECK(static_cast<AssignInner*>(second.Value())->value == 0);
            static_cast<AssignInner*>(second.Value())->value = 7;
            value.value = 9;
            REQUIRE(array.SetStruct(0, inner, &value));
            value.value = 100;
            CHECK(static_cast<const AssignInner*>(array.GetStruct(0, inner).Value())->value == 9);
            CHECK(static_cast<const AssignInner*>(array.GetStruct(1, inner).Value())->value == 7);
            auto badIndex = array.GetStruct(2, inner);
            CHECK(!badIndex && badIndex.Error() == ErrorCode::InvalidArgument);
            auto badType = array.GetStruct(0, color);
            CHECK(!badType && badType.Error() == ErrorCode::TypeMismatch);
            REQUIRE(array.RemoveAt(0));
            CHECK(static_cast<const AssignInner*>(array.GetStruct(0, inner).Value())->value == 7);
        }

        // Soft·Class 원소: Class는 Base의 파생만 받는다.
        {
            auto assets = bag.GetMutableArray("Assets");
            REQUIRE(assets);
            FieldValue soft(allocator);
            soft.kind = ValueKind::SoftObjectReference;
            soft.guid = Guid{0x5231, 77};
            REQUIRE(soft.string.TryAssign("Main.Rock"));
            REQUIRE(assets.Value().AddValue(soft));
            REQUIRE(assets.Value().GetValue(0, read));
            CHECK(read.guid == soft.guid && read.string.View() == StringView("Main.Rock"));
            auto kinds = bag.GetMutableArray("Kinds");
            REQUIRE(kinds);
            REQUIRE(kinds.Value().AddValue(ContainerClass(allocator, kindCurrent)));
            auto unrelated = kinds.Value().AddValue(
                ContainerClass(allocator, GeneratedType<InterfaceUser>::Id()));
            CHECK(!unrelated && unrelated.Error() == ErrorCode::TypeMismatch);
            auto unknown = kinds.Value().SetValue(0, ContainerClass(allocator, TypeId{0x5231, 98}));
            CHECK(!unknown && unknown.Error() == ErrorCode::NotFound);
            CHECK(kinds.Value().Num() == 1);
            REQUIRE(kinds.Value().GetValue(0, read));
            CHECK(read.kind == ValueKind::ClassReference && read.guid == kindCurrent);
        }

        // 상한: MaxArrayElements에서 더하기·넣기는 CapacityExceeded다.
        {
            auto bytes = bag.GetMutableArray("Bytes");
            REQUIRE(bytes);
            PropertyBagArrayRef& array = bytes.Value();
            for (usize index = 0; index < MaxArrayElements; ++index) {
                REQUIRE(array.AddDefault());
            }

            auto full = array.AddDefault();
            CHECK(!full && full.Error() == ErrorCode::CapacityExceeded);
            auto fullInsert = array.InsertDefault(0);
            CHECK(!fullInsert && fullInsert.Error() == ErrorCode::CapacityExceeded);
            auto fullValue = array.AddValue(ContainerInteger(allocator, ValueKind::UInt8, 1));
            CHECK(!fullValue && fullValue.Error() == ErrorCode::CapacityExceeded);
            CHECK(array.Num() == MaxArrayElements);
            array.Empty();
            CHECK(array.Num() == 0);
        }

        // View는 읽기만 하고 같은 값을 본다.
        const PropertyBag& view = bag;
        auto colors = view.GetArray("Colors");
        REQUIRE(colors);
        CHECK(colors.Value().Num() == 3);
    }

    CHECK(fixture.Finish());
}

// Set 접근: Name 원소(생성 OrderedSet)와 형식 지움 원소(수·String·enum·Class), 중복·없음, 넣은
// 순서, 쓰기 검사.
TEST(PropertyBag_ContainerSets) {
    ContainerFixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    TypeRegistry& types = fixture.types;
    const TypeId quality = GeneratedType<TextQuality>::Id();
    const TypeId kindBase = GeneratedType<AssignKindBase>::Id();
    const TypeId kindCurrent = GeneratedType<AssignKindCurrent>::Id();
    using Container = PropertyBagContainerType;
    using Type = PropertyBagPropertyType;
    {
        PropertyBagPropertyDesc descs[] = {
            ContainerDesc(allocator, Guid{0x5231, 20}, "Tags", Container::Set, Type::Name),
            ContainerDesc(allocator, Guid{0x5231, 21}, "Small", Container::Set, Type::Int16),
            ContainerDesc(allocator, Guid{0x5231, 22}, "Labels", Container::Set, Type::String),
            ContainerDesc(allocator, Guid{0x5231, 23}, "Grades", Container::Set, Type::Enum,
                          quality),
            ContainerDesc(allocator, Guid{0x5231, 24}, "Kinds", Container::Set, Type::Class,
                          kindBase)};
        PropertyBag bag;
        REQUIRE(bag.MigrateTo(types, allocator, descs));
        auto notArray = bag.GetArray("Tags");
        CHECK(!notArray && notArray.Error() == ErrorCode::TypeMismatch);

        // Name 원소.
        {
            NamePool names(allocator);
            REQUIRE(names.Initialize());
            auto first = names.TryIntern("Alpha");
            auto second = names.TryIntern("Beta");
            REQUIRE(first && second);
            auto tags = bag.GetMutableSet("Tags");
            REQUIRE(tags);
            PropertyBagSetRef& set = tags.Value();
            FieldValue tag(allocator);
            tag.kind = ValueKind::Name;
            tag.name = second.Value();
            REQUIRE(set.Add(tag));
            tag.name = first.Value();
            REQUIRE(set.Add(tag));
            auto duplicate = set.Add(tag);
            CHECK(!duplicate && duplicate.Error() == ErrorCode::AlreadyExists);
            CHECK(set.Num() == 2);
            CHECK(set.Contains(tag).Value());
            Array<FieldValue> values(allocator);
            REQUIRE(set.GetValues(values));
            REQUIRE(values.Size() == 2);
            CHECK(values[0].name == second.Value() && values[1].name == first.Value());
            REQUIRE(set.Remove(tag));
            auto gone = set.Remove(tag);
            CHECK(!gone && gone.Error() == ErrorCode::NotFound);
            CHECK(!set.Contains(tag).Value());
            auto wrongKind = set.Contains(ContainerString(allocator, "Alpha"));
            CHECK(!wrongKind && wrongKind.Error() == ErrorCode::TypeMismatch);
            set.Empty();
            CHECK(set.Num() == 0);
        }

        // 수 원소: 범위 밖 더하기는 Overflow, 찾기·지우기는 없음이다(들어 있을 수 없다 — UE와
        // 같다). 다른 종류 찾기는 TypeMismatch다.
        {
            auto small = bag.GetMutableSet("Small");
            REQUIRE(small);
            PropertyBagSetRef& set = small.Value();
            REQUIRE(set.Add(ContainerInteger(allocator, ValueKind::Int16, -5)));
            auto wide = set.Add(ContainerInteger(allocator, ValueKind::Int16, 70000));
            CHECK(!wide && wide.Error() == ErrorCode::Overflow);
            auto wideFind = set.Contains(ContainerInteger(allocator, ValueKind::Int16, 70000));
            CHECK(wideFind && !wideFind.Value());
            auto wideRemove = set.Remove(ContainerInteger(allocator, ValueKind::Int16, 70000));
            CHECK(!wideRemove && wideRemove.Error() == ErrorCode::NotFound);
            auto otherKind = set.Contains(ContainerInteger(allocator, ValueKind::Int32, -5));
            CHECK(!otherKind && otherKind.Error() == ErrorCode::TypeMismatch);
            CHECK(set.Contains(ContainerInteger(allocator, ValueKind::Int16, -5)).Value());
            CHECK(!set.Contains(ContainerInteger(allocator, ValueKind::Int16, 5)).Value());
            CHECK(set.Num() == 1);
        }

        // String 원소: 지운 뒤 다시 더하면 끝에 선다.
        {
            auto labels = bag.GetMutableSet("Labels");
            REQUIRE(labels);
            PropertyBagSetRef& set = labels.Value();
            REQUIRE(set.Add(ContainerString(allocator, "x")));
            REQUIRE(set.Add(ContainerString(allocator, "y")));
            REQUIRE(set.Remove(ContainerString(allocator, "x")));
            REQUIRE(set.Add(ContainerString(allocator, "x")));
            Array<FieldValue> values(allocator);
            REQUIRE(set.GetValues(values));
            REQUIRE(values.Size() == 2);
            CHECK(values[0].kind == ValueKind::Utf8String);
            CHECK(values[0].string.View() == StringView("y"));
            CHECK(values[1].string.View() == StringView("x"));
        }

        // enum 원소: 선언되지 않은 값 InvalidArgument, 읽은 값은 enum ID를 단다.
        {
            auto grades = bag.GetMutableSet("Grades");
            REQUIRE(grades);
            REQUIRE(grades.Value().Add(
                ContainerEnum(allocator, quality, static_cast<int64>(TextQuality::High))));
            auto undeclared = grades.Value().Add(ContainerEnum(allocator, quality, 99));
            CHECK(!undeclared && undeclared.Error() == ErrorCode::InvalidArgument);
            auto undeclaredFind = grades.Value().Contains(ContainerEnum(allocator, quality, 99));
            CHECK(undeclaredFind && !undeclaredFind.Value());
            auto otherEnum = grades.Value().Contains(ContainerEnum(
                allocator, GeneratedType<MapColor>::Id(), static_cast<int64>(MapColor::Red)));
            CHECK(!otherEnum && otherEnum.Error() == ErrorCode::TypeMismatch);
            Array<FieldValue> values(allocator);
            REQUIRE(grades.Value().GetValues(values));
            REQUIRE(values.Size() == 1);
            CHECK(values[0].kind == ValueKind::Enum && values[0].type == quality &&
                  values[0].signedInteger == static_cast<int64>(TextQuality::High));
        }

        // Class 원소: Base 파생만.
        {
            auto kinds = bag.GetMutableSet("Kinds");
            REQUIRE(kinds);
            REQUIRE(kinds.Value().Add(ContainerClass(allocator, kindCurrent)));
            auto unrelated =
                kinds.Value().Add(ContainerClass(allocator, GeneratedType<InterfaceUser>::Id()));
            CHECK(!unrelated && unrelated.Error() == ErrorCode::TypeMismatch);
            const PropertyBag& view = bag;
            auto read = view.GetSet("Kinds");
            REQUIRE(read);
            CHECK(read.Value().Contains(ContainerClass(allocator, kindCurrent)).Value());
            auto unrelatedFind = read.Value().Contains(
                ContainerClass(allocator, GeneratedType<InterfaceUser>::Id()));
            CHECK(unrelatedFind && !unrelatedFind.Value());
            CHECK(read.Value().Num() == 1);
        }
    }

    CHECK(fixture.Finish());
}

// Map 접근: enum 키·struct 값, String 키·Text 값, 수 키·enum 값, Bool 키. 기본 값 더하기, 자리를
// 지키는 바꾸기, 찾기·지우기·키 사본, 키·값 쓰기 검사.
TEST(PropertyBag_ContainerMaps) {
    ContainerFixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    TypeRegistry& types = fixture.types;
    const TypeId color = GeneratedType<MapColor>::Id();
    const TypeId quality = GeneratedType<TextQuality>::Id();
    const TypeId inner = GeneratedType<AssignInner>::Id();
    using Container = PropertyBagContainerType;
    using Type = PropertyBagPropertyType;
    {
        PropertyBagPropertyDesc descs[] = {
            ContainerDesc(allocator, Guid{0x5231, 30}, "Inners", Container::Map, Type::Struct,
                          inner, Type::Enum, color),
            ContainerDesc(allocator, Guid{0x5231, 31}, "Captions", Container::Map, Type::Text,
                          TypeId{}, Type::String),
            ContainerDesc(allocator, Guid{0x5231, 32}, "Grades", Container::Map, Type::Enum,
                          quality, Type::UInt8),
            ContainerDesc(allocator, Guid{0x5231, 33}, "Switches", Container::Map, Type::Float64,
                          TypeId{}, Type::Bool)};
        PropertyBag bag;
        REQUIRE(bag.MigrateTo(types, allocator, descs));
        FieldValue read(allocator);

        // enum 키·struct 값.
        {
            auto inners = bag.GetMutableMap("Inners");
            REQUIRE(inners);
            PropertyBagMapRef& map = inners.Value();
            CHECK(map.MapKeyType().kind == ValueKind::Enum && map.MapKeyType().type == color);
            CHECK(map.MapValueType().kind == ValueKind::Struct && map.MapValueType().type == inner);
            const FieldValue red =
                ContainerEnum(allocator, color, static_cast<int64>(MapColor::Red));
            const FieldValue green =
                ContainerEnum(allocator, color, static_cast<int64>(MapColor::Green));
            REQUIRE(map.Add(red));
            auto again = map.Add(red);
            CHECK(!again && again.Error() == ErrorCode::AlreadyExists);
            CHECK(static_cast<const AssignInner*>(map.FindStruct(red, inner).Value())->value == 0);
            AssignInner value;
            value.value = 7;
            REQUIRE(map.SetStruct(green, inner, &value));
            value.value = 100;
            auto stored = map.FindMutableStruct(green, inner);
            REQUIRE(stored);
            CHECK(static_cast<AssignInner*>(stored.Value())->value == 7);
            static_cast<AssignInner*>(stored.Value())->value = 8;
            CHECK(static_cast<const AssignInner*>(map.FindStruct(green, inner).Value())->value ==
                  8);
            auto unsupported = map.Find(red, read);
            CHECK(!unsupported && unsupported.Error() == ErrorCode::Unsupported);
            auto plain = map.Set(red, ContainerInteger(allocator, ValueKind::Int32, 1));
            CHECK(!plain && plain.Error() == ErrorCode::Unsupported);
            auto badType = map.FindStruct(red, color);
            CHECK(!badType && badType.Error() == ErrorCode::TypeMismatch);
            auto undeclared = map.Add(ContainerEnum(allocator, color, 0));
            CHECK(!undeclared && undeclared.Error() == ErrorCode::InvalidArgument);
            // 선언되지 않은 키 찾기·지우기는 없음이다(들어 있을 수 없다).
            const FieldValue zero = ContainerEnum(allocator, color, 0);
            auto zeroFind = map.Contains(zero);
            CHECK(zeroFind && !zeroFind.Value());
            auto zeroStruct = map.FindStruct(zero, inner);
            CHECK(!zeroStruct && zeroStruct.Error() == ErrorCode::NotFound);
            auto zeroRemove = map.Remove(zero);
            CHECK(!zeroRemove && zeroRemove.Error() == ErrorCode::NotFound);
            const FieldValue blue =
                ContainerEnum(allocator, color, static_cast<int64>(MapColor::Blue));
            auto absent = map.FindStruct(blue, inner);
            CHECK(!absent && absent.Error() == ErrorCode::NotFound);
            Array<FieldValue> keys(allocator);
            REQUIRE(map.GetKeys(keys));
            REQUIRE(keys.Size() == 2);
            CHECK(keys[0].kind == ValueKind::Enum && keys[0].type == color);
            CHECK(keys[0].signedInteger == static_cast<int64>(MapColor::Red));
            CHECK(keys[1].signedInteger == static_cast<int64>(MapColor::Green));
            REQUIRE(map.Remove(red));
            auto gone = map.Remove(red);
            CHECK(!gone && gone.Error() == ErrorCode::NotFound);
            CHECK(map.Num() == 1);
        }

        // String 키·Text 값: Set은 있는 키의 자리를 지킨 채 값을 바꾼다.
        {
            auto captions = bag.GetMutableMap("Captions");
            REQUIRE(captions);
            PropertyBagMapRef& map = captions.Value();
            FieldValue caption(allocator);
            caption.kind = ValueKind::Text;
            caption.text = Text::FromValue("one");
            REQUIRE(map.Set(ContainerString(allocator, "a"), caption));
            REQUIRE(map.Set(ContainerString(allocator, "b"), caption));
            caption.text = Text::FromValue("two");
            REQUIRE(map.Set(ContainerString(allocator, "a"), caption));
            REQUIRE(map.Find(ContainerString(allocator, "a"), read));
            CHECK(read.kind == ValueKind::Text && read.text.IsIdentical(caption.text));
            Array<FieldValue> keys(allocator);
            REQUIRE(map.GetKeys(keys));
            REQUIRE(keys.Size() == 2);
            CHECK(keys[0].string.View() == StringView("a"));
            CHECK(keys[1].string.View() == StringView("b"));
            auto absent = map.Find(ContainerString(allocator, "c"), read);
            CHECK(!absent && absent.Error() == ErrorCode::NotFound);
            auto wrongValue =
                map.Set(ContainerString(allocator, "c"), ContainerString(allocator, "x"));
            CHECK(!wrongValue && wrongValue.Error() == ErrorCode::TypeMismatch);
            auto wrongKey = map.Set(ContainerInteger(allocator, ValueKind::Int32, 1), caption);
            CHECK(!wrongKey && wrongKey.Error() == ErrorCode::TypeMismatch);
            CHECK(map.Num() == 2);
            map.Empty();
            CHECK(map.Num() == 0);
        }

        // 수 키·enum 값: 기본 값은 enum 대체 규칙(TextQuality는 Low = 0), 키 범위 밖 Overflow,
        // 선언되지 않은 값 InvalidArgument.
        {
            auto grades = bag.GetMutableMap("Grades");
            REQUIRE(grades);
            PropertyBagMapRef& map = grades.Value();
            REQUIRE(map.Add(ContainerInteger(allocator, ValueKind::UInt8, 1)));
            REQUIRE(map.Find(ContainerInteger(allocator, ValueKind::UInt8, 1), read));
            CHECK(read.kind == ValueKind::Enum && read.type == quality &&
                  read.signedInteger == static_cast<int64>(TextQuality::Low));
            REQUIRE(
                map.Set(ContainerInteger(allocator, ValueKind::UInt8, 2),
                        ContainerEnum(allocator, quality, static_cast<int64>(TextQuality::High))));
            REQUIRE(map.Find(ContainerInteger(allocator, ValueKind::UInt8, 2), read));
            CHECK(read.signedInteger == static_cast<int64>(TextQuality::High));
            auto undeclared = map.Set(ContainerInteger(allocator, ValueKind::UInt8, 2),
                                      ContainerEnum(allocator, quality, 99));
            CHECK(!undeclared && undeclared.Error() == ErrorCode::InvalidArgument);
            auto wideKey = map.Add(ContainerInteger(allocator, ValueKind::UInt8, 256));
            CHECK(!wideKey && wideKey.Error() == ErrorCode::Overflow);
            auto wideFind = map.Find(ContainerInteger(allocator, ValueKind::UInt8, 256), read);
            CHECK(!wideFind && wideFind.Error() == ErrorCode::NotFound);
            auto otherKind = map.Contains(ContainerInteger(allocator, ValueKind::UInt16, 2));
            CHECK(!otherKind && otherKind.Error() == ErrorCode::TypeMismatch);
            CHECK(map.Contains(ContainerInteger(allocator, ValueKind::UInt8, 2)).Value());
            CHECK(map.Num() == 2);
        }

        // Bool 키.
        {
            auto switches = bag.GetMutableMap("Switches");
            REQUIRE(switches);
            FieldValue on(allocator);
            on.kind = ValueKind::Bool;
            on.boolean = true;
            FieldValue speed(allocator);
            speed.kind = ValueKind::Float64;
            speed.float64 = 2.5;
            REQUIRE(switches.Value().Set(on, speed));
            const PropertyBag& view = bag;
            auto map = view.GetMap("Switches");
            REQUIRE(map);
            REQUIRE(map.Value().Find(on, read));
            CHECK(read.kind == ValueKind::Float64 && read.float64 == 2.5);
            on.boolean = false;
            CHECK(!map.Value().Contains(on).Value());
        }
    }

    CHECK(fixture.Finish());
}

// 서술 변경·사본·옮기기: 컨테이너 값은 깊게 복사되고(사본을 고쳐도 원본은 그대로), 호환
// 컨테이너(같은 컨테이너·원소·키, Class 원소는 Base 파생)만 옮기며, 그 밖은 건너뛴 id에 넣는다.
TEST(PropertyBag_ContainerMigration) {
    ContainerFixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    TypeRegistry& types = fixture.types;
    const TypeId inner = GeneratedType<AssignInner>::Id();
    const TypeId kindBase = GeneratedType<AssignKindBase>::Id();
    const TypeId kindCurrent = GeneratedType<AssignKindCurrent>::Id();
    const Guid numbersId{0x5231, 40};
    const Guid innersId{0x5231, 41};
    const Guid labelsId{0x5231, 42};
    const Guid kindsId{0x5231, 43};
    const Guid captionsId{0x5231, 44};
    using Container = PropertyBagContainerType;
    using Type = PropertyBagPropertyType;
    {
        PropertyBagPropertyDesc source[] = {
            ContainerDesc(allocator, numbersId, "Numbers", Container::Array, Type::Int32),
            ContainerDesc(allocator, innersId, "Inners", Container::Array, Type::Struct, inner),
            ContainerDesc(allocator, labelsId, "Labels", Container::Set, Type::String),
            ContainerDesc(allocator, kindsId, "Kinds", Container::Array, Type::Class, kindCurrent),
            ContainerDesc(allocator, captionsId, "Captions", Container::Map, Type::Text, TypeId{},
                          Type::String)};
        PropertyBag bag;
        REQUIRE(bag.MigrateTo(types, allocator, source));
        FieldValue read(allocator);
        {
            auto numbers = bag.GetMutableArray("Numbers");
            REQUIRE(numbers);
            REQUIRE(numbers.Value().AddValue(ContainerInteger(allocator, ValueKind::Int32, 1)));
            REQUIRE(numbers.Value().AddValue(ContainerInteger(allocator, ValueKind::Int32, 2)));
            auto inners = bag.GetMutableArray("Inners");
            REQUIRE(inners);
            AssignInner value;
            value.value = 5;
            REQUIRE(inners.Value().AddStruct(inner, &value));
            auto labels = bag.GetMutableSet("Labels");
            REQUIRE(labels);
            REQUIRE(labels.Value().Add(ContainerString(allocator, "x")));
            auto kinds = bag.GetMutableArray("Kinds");
            REQUIRE(kinds);
            REQUIRE(kinds.Value().AddValue(ContainerClass(allocator, kindCurrent)));
            auto captions = bag.GetMutableMap("Captions");
            REQUIRE(captions);
            FieldValue caption(allocator);
            caption.kind = ValueKind::Text;
            caption.text = Text::FromValue("one");
            REQUIRE(captions.Value().Set(ContainerString(allocator, "a"), caption));
        }

        // 사본: 컨테이너를 깊게 복사한다.
        auto clone = bag.TryClone(allocator);
        REQUIRE(clone);
        {
            auto numbers = clone.Value().GetMutableArray("Numbers");
            REQUIRE(numbers);
            REQUIRE(numbers.Value().SetValue(0, ContainerInteger(allocator, ValueKind::Int32, 9)));
            auto inners = clone.Value().GetMutableArray("Inners");
            REQUIRE(inners);
            static_cast<AssignInner*>(inners.Value().GetMutableStruct(0, inner).Value())->value = 6;
            auto labels = clone.Value().GetMutableSet("Labels");
            REQUIRE(labels);
            REQUIRE(labels.Value().Add(ContainerString(allocator, "y")));
            auto captions = clone.Value().GetMutableMap("Captions");
            REQUIRE(captions);
            captions.Value().Empty();
        }

        REQUIRE(bag.GetArray("Numbers").Value().GetValue(0, read));
        CHECK(read.signedInteger == 1);
        CHECK(static_cast<const AssignInner*>(
                  bag.GetArray("Inners").Value().GetStruct(0, inner).Value())
                  ->value == 5);
        CHECK(bag.GetSet("Labels").Value().Num() == 1);
        CHECK(bag.GetMap("Captions").Value().Num() == 1);

        // 서술 변경(더하기) 뒤에도 같은 id 컨테이너 값이 남는다.
        PropertyBagPropertyDesc extra[] = {
            ContainerDesc(allocator, Guid{0x5231, 45}, "Speed", Container::None, Type::Float32)};
        REQUIRE(bag.AddProperties(types, allocator, extra));
        CHECK(bag.GetArray("Numbers").Value().Num() == 2);
        REQUIRE(bag.GetMap("Captions").Value().Find(ContainerString(allocator, "a"), read));
        CHECK(read.text.IsIdentical(Text::FromValue("one")));

        // 옮기기: Array<Int32> → Array<Int64>(원소 변환 없음 — 건너뜀), Set → Array(건너뜀),
        // Class 원소 Current → Base(파생 — 옮김), Map 그대로(옮김), struct 원소 그대로(옮김).
        PropertyBagPropertyDesc target[] = {
            ContainerDesc(allocator, numbersId, "Numbers", Container::Array, Type::Int64),
            ContainerDesc(allocator, innersId, "Inners", Container::Array, Type::Struct, inner),
            ContainerDesc(allocator, labelsId, "Labels", Container::Array, Type::String),
            ContainerDesc(allocator, kindsId, "Kinds", Container::Array, Type::Class, kindBase),
            ContainerDesc(allocator, captionsId, "Captions", Container::Map, Type::Text, TypeId{},
                          Type::String)};
        Array<Guid> skipped(allocator);
        REQUIRE(bag.MigrateTo(types, allocator, target, &skipped));
        REQUIRE(skipped.Size() == 2);
        CHECK(skipped[0] == numbersId);
        CHECK(skipped[1] == labelsId);
        CHECK(bag.GetArray("Numbers").Value().Num() == 0);
        CHECK(bag.GetArray("Labels").Value().Num() == 0);
        CHECK(static_cast<const AssignInner*>(
                  bag.GetArray("Inners").Value().GetStruct(0, inner).Value())
                  ->value == 5);
        REQUIRE(bag.GetArray("Kinds").Value().GetValue(0, read));
        CHECK(read.guid == kindCurrent);
        CHECK(bag.GetMap("Captions").Value().Num() == 1);

        // 반대 방향 Class 원소(Base → Current)는 건너뛴다. 단일 값과 컨테이너 사이도 건너뛴다.
        PropertyBagPropertyDesc narrow[] = {
            ContainerDesc(allocator, kindsId, "Kinds", Container::Array, Type::Class, kindCurrent),
            ContainerDesc(allocator, captionsId, "Captions", Container::None, Type::Text)};
        Array<Guid> refused(allocator);
        REQUIRE(bag.MigrateTo(types, allocator, narrow, &refused));
        REQUIRE(refused.Size() == 2);
        CHECK(refused[0] == kindsId);
        CHECK(refused[1] == captionsId);
        CHECK(bag.GetArray("Kinds").Value().Num() == 0);
    }

    CHECK(fixture.Finish());
}

// 서술 변경이 거듭돼도(사본 없이 — 옛 배치가 거둬진다) 형식 지움 컨테이너 상자의 형식은 지금
// 배치의 것이다(2.13절 옮기기): struct 원소 Array·struct 값 Map의 값 연산이 배치 StructOps이고,
// 파생 대상으로 옮긴 Set·Map의 키·값 type이 대상 필드 스키마다. 값은 모든 변경 뒤에 남는다.
TEST(PropertyBag_ContainerLayoutChanges) {
    ContainerFixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    TypeRegistry& types = fixture.types;
    const TypeId color = GeneratedType<MapColor>::Id();
    const TypeId inner = GeneratedType<AssignInner>::Id();
    const TypeId kindBase = GeneratedType<AssignKindBase>::Id();
    const TypeId kindCurrent = GeneratedType<AssignKindCurrent>::Id();
    const Guid innersId{0x5231, 50};
    const Guid pairsId{0x5231, 51};
    const Guid kindsId{0x5231, 52};
    const Guid assetsId{0x5231, 53};
    using Container = PropertyBagContainerType;
    using Type = PropertyBagPropertyType;
    // 상자 형식이 묶음의 지금 배치와 같은지다.
    const auto shapedByLayout = [](const PropertyBag& bag) noexcept {
        const PropertyBagLayout& layout = *bag.Layout();
        const detail::ErasedSlot* slots = detail::ErasedStructSlots(bag.Data());
        for (usize index = 0; index < layout.PropertyCount(); ++index) {
            const PropertyBagPropertyDesc& desc = layout.Descs()[index];
            if (desc.container == Container::Array && desc.valueType == Type::Struct) {
                const auto* array = static_cast<const detail::ErasedArray*>(slots[index].structure);
                if (array->Inner() != layout.StructOps(index)) {
                    return false;
                }
            } else if (desc.container == Container::Set || desc.container == Container::Map) {
                const detail::ErasedMapShape& shape =
                    static_cast<const detail::ErasedMap*>(slots[index].structure)->Shape();
                const detail::ErasedMapShape expected =
                    detail::ErasedMapShapeOf(layout.MemberField(index), layout.StructOps(index));
                if (shape.set != expected.set || shape.key.kind != expected.key.kind ||
                    shape.key.type != expected.key.type ||
                    shape.value.kind != expected.value.kind ||
                    shape.value.type != expected.value.type ||
                    shape.valueInner != expected.valueInner) {
                    return false;
                }
            }
        }

        return true;
    };

    {
        PropertyBagPropertyDesc source[] = {
            ContainerDesc(allocator, innersId, "Inners", Container::Array, Type::Struct, inner),
            ContainerDesc(allocator, pairsId, "Pairs", Container::Map, Type::Struct, inner,
                          Type::Enum, color),
            ContainerDesc(allocator, kindsId, "Kinds", Container::Set, Type::Class, kindCurrent),
            ContainerDesc(allocator, assetsId, "Assets", Container::Map, Type::SoftObject,
                          kindCurrent, Type::String)};
        PropertyBag bag;
        REQUIRE(bag.MigrateTo(types, allocator, source));
        const FieldValue red = ContainerEnum(allocator, color, static_cast<int64>(MapColor::Red));
        FieldValue soft(allocator);
        soft.kind = ValueKind::SoftObjectReference;
        soft.guid = Guid{0x5231, 78};
        REQUIRE(soft.string.TryAssign("Main.Pebble"));
        {
            auto inners = bag.GetMutableArray("Inners");
            REQUIRE(inners);
            AssignInner value;
            value.value = 5;
            REQUIRE(inners.Value().AddStruct(inner, &value));
            value.value = 6;
            REQUIRE(inners.Value().AddStruct(inner, &value));
            auto pairs = bag.GetMutableMap("Pairs");
            REQUIRE(pairs);
            value.value = 7;
            REQUIRE(pairs.Value().SetStruct(red, inner, &value));
            auto kinds = bag.GetMutableSet("Kinds");
            REQUIRE(kinds);
            REQUIRE(kinds.Value().Add(ContainerClass(allocator, kindCurrent)));
            auto assets = bag.GetMutableMap("Assets");
            REQUIRE(assets);
            REQUIRE(assets.Value().Set(ContainerString(allocator, "a"), soft));
        }

        CHECK(shapedByLayout(bag));
        const auto valuesSurvive = [&]() noexcept {
            auto inners = bag.GetArray("Inners");
            auto pairs = bag.GetMap("Pairs");
            REQUIRE(inners && pairs);
            REQUIRE(inners.Value().Num() == 2);
            CHECK(static_cast<const AssignInner*>(inners.Value().GetStruct(0, inner).Value())
                      ->value == 5);
            CHECK(static_cast<const AssignInner*>(inners.Value().GetStruct(1, inner).Value())
                      ->value == 6);
            CHECK(static_cast<const AssignInner*>(pairs.Value().FindStruct(red, inner).Value())
                      ->value == 7);
            CHECK(bag.GetSet("Kinds")
                      .Value()
                      .Contains(ContainerClass(allocator, kindCurrent))
                      .Value());
            FieldValue read(allocator);
            REQUIRE(bag.GetMap("Assets").Value().Find(ContainerString(allocator, "a"), read));
            CHECK(read.guid == soft.guid && read.string.View() == StringView("Main.Pebble"));
        };

        // 변경 두 번: 두 번째 배치를 만들 때 첫 배치가 거둬진다(사본이 없다).
        PropertyBagPropertyDesc first[] = {
            ContainerDesc(allocator, Guid{0x5231, 54}, "Speed", Container::None, Type::Float32)};
        REQUIRE(bag.AddProperties(types, allocator, first));
        CHECK(shapedByLayout(bag));
        PropertyBagPropertyDesc second[] = {
            ContainerDesc(allocator, Guid{0x5231, 55}, "Count", Container::None, Type::Int32)};
        REQUIRE(bag.AddProperties(types, allocator, second));
        REQUIRE(types.PropertyBags().Collect());
        CHECK(shapedByLayout(bag));
        valuesSurvive();

        // 옮긴 뒤 쓰기도 지금 배치의 연산으로 만든다.
        {
            auto inners = bag.GetMutableArray("Inners");
            REQUIRE(inners);
            AssignInner value;
            value.value = 9;
            REQUIRE(inners.Value().AddStruct(inner, &value));
            REQUIRE(inners.Value().RemoveAt(2));
        }

        // 파생 대상으로 옮기기: Set<Class Current> → Set<Class Base>, Map 값 Soft Current → Base.
        PropertyBagPropertyDesc widened[] = {
            ContainerDesc(allocator, innersId, "Inners", Container::Array, Type::Struct, inner),
            ContainerDesc(allocator, pairsId, "Pairs", Container::Map, Type::Struct, inner,
                          Type::Enum, color),
            ContainerDesc(allocator, kindsId, "Kinds", Container::Set, Type::Class, kindBase),
            ContainerDesc(allocator, assetsId, "Assets", Container::Map, Type::SoftObject, kindBase,
                          Type::String)};
        Array<Guid> skipped(allocator);
        REQUIRE(bag.MigrateTo(types, allocator, widened, &skipped));
        CHECK(skipped.Size() == 0);
        REQUIRE(types.PropertyBags().Collect());
        CHECK(shapedByLayout(bag));
        valuesSurvive();
    }

    CHECK(fixture.Finish());
}

// 할당 실패(2.13절 — 실패한 쓰기는 컨테이너를 바꾸지 않는다): String 원소 더하기, Map 값 넣기·
// 바꾸기, 사본(GetValues·GetKeys)이 실패하면 원소 수·내용·out이 부르기 전 그대로다.
TEST(PropertyBag_ContainerAllocationFailures) {
    ContainerFixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    TypeRegistry& types = fixture.types;
    test::NFailAllocator failing(allocator);
    // 작은 문자열 저장을 넘는 길이다(원소마다 할당한다).
    const StringView first("first-long-string-value-that-does-not-fit-in-small-storage-0001");
    const StringView second("second-long-string-value-that-does-not-fit-in-small-storage-002");
    constexpr uint64 ContainerMaxAttempts = 64;
    using Container = PropertyBagContainerType;
    using Type = PropertyBagPropertyType;
    // attempt번째 할당만 실패시키며 write를 성공할 때까지 되풀이한다. 실패마다 unchanged를
    // 확인한다.
    const auto exhaust = [&](auto write, auto unchanged) noexcept {
        bool failed = false;
        bool succeeded = false;
        for (uint64 attempt = 1; attempt <= ContainerMaxAttempts && !succeeded; ++attempt) {
            failing.FailOnAttempt(attempt);
            auto result = write();
            failing.DisableFailure();
            if (result) {
                succeeded = true;
                break;
            }

            failed = true;
            CHECK(result.Error() == ErrorCode::OutOfMemory);
            unchanged();
        }

        CHECK(failed);
        CHECK(succeeded);
    };

    {
        PropertyBagPropertyDesc descs[] = {
            ContainerDesc(allocator, Guid{0x5231, 60}, "Names", Container::Array, Type::String),
            ContainerDesc(allocator, Guid{0x5231, 61}, "Labels", Container::Set, Type::String),
            ContainerDesc(allocator, Guid{0x5231, 62}, "Captions", Container::Map, Type::Text,
                          TypeId{}, Type::String)};
        PropertyBag bag;
        REQUIRE(bag.MigrateTo(types, failing, descs));
        FieldValue read(allocator);

        // Array String 원소 더하기.
        {
            auto names = bag.GetMutableArray("Names");
            REQUIRE(names);
            PropertyBagArrayRef& array = names.Value();
            REQUIRE(array.AddValue(ContainerString(allocator, first)));
            exhaust([&]() noexcept { return array.AddValue(ContainerString(allocator, second)); },
                    [&]() noexcept {
                        CHECK(array.Num() == 1);
                        REQUIRE(array.GetValue(0, read));
                        CHECK(read.string.View() == first);
                    });
            CHECK(array.Num() == 2);
        }

        // Map 새 키 넣기와 있는 키 값 바꾸기.
        {
            auto captions = bag.GetMutableMap("Captions");
            REQUIRE(captions);
            PropertyBagMapRef& map = captions.Value();
            FieldValue caption(allocator);
            caption.kind = ValueKind::Text;
            caption.text = Text::FromValue("one");
            REQUIRE(map.Set(ContainerString(allocator, first), caption));
            const auto keepsFirst = [&]() noexcept {
                REQUIRE(map.Find(ContainerString(allocator, first), read));
                CHECK(read.text.IsIdentical(Text::FromValue("one")));
            };
            exhaust([&]() noexcept { return map.Set(ContainerString(allocator, second), caption); },
                    [&]() noexcept {
                        CHECK(map.Num() == 1);
                        keepsFirst();
                    });
            CHECK(map.Num() == 2);
            FieldValue replaced(allocator);
            replaced.kind = ValueKind::Text;
            replaced.text = Text::FromValue("two");
            exhaust([&]() noexcept { return map.Set(ContainerString(allocator, first), replaced); },
                    [&]() noexcept {
                        CHECK(map.Num() == 2);
                        keepsFirst();
                    });
            REQUIRE(map.Find(ContainerString(allocator, first), read));
            CHECK(read.text.IsIdentical(replaced.text));
        }

        // 사본: 실패하면 out이 부르기 전 크기·내용이다.
        {
            auto labels = bag.GetMutableSet("Labels");
            REQUIRE(labels);
            REQUIRE(labels.Value().Add(ContainerString(allocator, first)));
            REQUIRE(labels.Value().Add(ContainerString(allocator, second)));
            Array<FieldValue> values(failing);
            REQUIRE(values.TryPushBack(ContainerString(allocator, "kept")));
            const auto keepsOne = [&]() noexcept {
                REQUIRE(values.Size() == 1);
                CHECK(values[0].string.View() == StringView("kept"));
            };
            exhaust([&]() noexcept { return labels.Value().GetValues(values); }, keepsOne);
            REQUIRE(values.Size() == 3);
            CHECK(values[2].string.View() == second);
            REQUIRE(values.TryRemoveAt(1, 2));
            exhaust([&]() noexcept { return bag.GetMap("Captions").Value().GetKeys(values); },
                    keepsOne);
            REQUIRE(values.Size() == 3);
            CHECK(values[1].string.View() == first);
        }
    }

    CHECK(fixture.Finish());
}

} // namespace property_bag_container_tests_file
