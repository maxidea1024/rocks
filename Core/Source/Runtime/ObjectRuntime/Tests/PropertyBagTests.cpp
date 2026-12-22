#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/ClassDefaultsFixture.generated.h>
#include <ReflectionTestFixtures/InterfaceFixture.generated.h>
#include <ReflectionTestFixtures/MapFixture.generated.h>
#include <ReflectionTestFixtures/TextFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Object/ExternalFieldOps.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyBagLayouts.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>

// 매개변수 묶음 시험이다(Docs/Design/StateTree/02-PropertyBag.ko.md 2.11절 — SR0a1): 서술 검사,
// 배치 공유·숨김·회수, 생성 스레드 밖 열기와 회수의 순서(명시 gate), 단일 값 읽기·쓰기(범위·종류),
// 서술 변경, 옮기기·변환, 사본, 이름 정리.
using namespace rocks;
using reflection_fixture::AssignInner;
using reflection_fixture::AssignKindBase;
using reflection_fixture::AssignKindCurrent;
using reflection_fixture::AssignMixed;
using reflection_fixture::DefaultsPair;
using reflection_fixture::IFixtureReusable;
using reflection_fixture::IFixtureUsable;
using reflection_fixture::InterfaceUser;
using reflection_fixture::MapAccess;
using reflection_fixture::MapColor;
using reflection_fixture::TextQuality;
namespace property_bag_tests_file {

namespace {

constexpr Guid SpeedId{0x5230, 1};
constexpr Guid CountId{0x5230, 2};
constexpr Guid LabelId{0x5230, 3};

// 서술 하나를 만든다(이름 할당 실패는 시험 환경 고장이라 Fatal이다).
PropertyBagPropertyDesc MakeDesc(Allocator& allocator, Guid id, StringView name,
                                 PropertyBagPropertyType type, TypeId typeId = TypeId{}) noexcept {
    PropertyBagPropertyDesc desc(allocator);
    desc.id = id;
    if (!desc.name.TryAssign(name)) {
        platform::Fatal("PropertyBag test descriptor name allocation failed");
    }

    desc.valueType = type;
    desc.valueTypeId = typeId;
    return desc;
}

// 묶음 시험 환경이다(TypeRegistry + 반사 시험 형식).
struct BagFixture {
    SystemAllocator allocator;
    TypeRegistry types{allocator};
    ModuleRegistration registration{types, allocator};

    bool Start() noexcept {
        return static_cast<bool>(
            generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    }

    // 끝: 모든 묶음이 놓인 뒤 부른다(등록 해제가 lease 0인 배치를 먼저 거둔다 — B9n4a).
    bool Finish() noexcept {
        return static_cast<bool>(registration.Unregister()) && static_cast<bool>(types.Shutdown());
    }
};

// 생성 스레드 밖에서 배치를 연다(gate로 순서를 정한다).
struct OffThreadAcquire {
    PropertyBagLayouts* layouts = nullptr;
    Span<const PropertyBagPropertyDesc> descs;
    ErrorCode first = ErrorCode::None;
    PropertyBagError firstReason = PropertyBagError::None;
    TypeLease held;
    platform::ManualResetEvent tried;
    platform::ManualResetEvent registered;
    platform::ManualResetEvent acquired;
    platform::ManualResetEvent collected;
    platform::ManualResetEvent released;

    static void Run(void* context) noexcept {
        OffThreadAcquire& self = *static_cast<OffThreadAcquire*>(context);
        // 등록 전: 표를 보지 않으므로 없는 배치는 WrongThread다.
        auto missing = self.layouts->Acquire(self.descs, &self.firstReason);
        self.first = missing ? ErrorCode::None : missing.Error();
        self.tried.Signal();
        // 생성 스레드가 등록한 뒤: lease를 얻어 쥔 채 신호한다.
        static_cast<void>(self.registered.Wait());
        auto lease = self.layouts->Acquire(self.descs);
        if (lease) {
            self.held = Move(lease.Value());
        }

        self.acquired.Signal();
        // 생성 스레드의 Collect(Busy로 건너뜀)가 끝난 뒤 놓는다.
        static_cast<void>(self.collected.Wait());
        self.held.Reset();
        self.released.Signal();
    }
};

} // namespace

// 서술 검사: 이름·겹침·id·type id·종류·컨테이너·미등록 형식·담을 수 없는 struct.
TEST(PropertyBag_DescriptorValidation) {
    BagFixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    PropertyBagLayouts& layouts = fixture.types.PropertyBags();
    PropertyBagError reason = PropertyBagError::None;
    const auto check = [&](PropertyBagPropertyDesc desc, ErrorCode code,
                           PropertyBagError expected) noexcept {
        auto lease = layouts.Acquire(Span<const PropertyBagPropertyDesc>(&desc, 1), &reason);
        CHECK(!lease);
        CHECK(!lease && lease.Error() == code);
        CHECK(reason == expected);
    };

    check(MakeDesc(allocator, SpeedId, "", PropertyBagPropertyType::Float32),
          ErrorCode::InvalidArgument, PropertyBagError::NameEmpty);
    check(MakeDesc(allocator, SpeedId, "a.b", PropertyBagPropertyType::Float32),
          ErrorCode::InvalidArgument, PropertyBagError::NameInvalidCharacters);
    check(MakeDesc(allocator, Guid{}, "Speed", PropertyBagPropertyType::Float32),
          ErrorCode::InvalidArgument, PropertyBagError::IdMissing);
    check(MakeDesc(allocator, SpeedId, "Grade", PropertyBagPropertyType::Enum),
          ErrorCode::InvalidArgument, PropertyBagError::TypeIdMissing);
    check(MakeDesc(allocator, SpeedId, "Speed", PropertyBagPropertyType::Float32,
                   GeneratedType<TextQuality>::Id()),
          ErrorCode::InvalidArgument, PropertyBagError::TypeIdUnexpected);
    check(MakeDesc(allocator, SpeedId, "Grade", PropertyBagPropertyType::Enum, TypeId{0x5230, 9}),
          ErrorCode::NotFound, PropertyBagError::TypeNotFound);
    check(MakeDesc(allocator, SpeedId, "Mixed", PropertyBagPropertyType::Struct,
                   GeneratedType<AssignMixed>::Id()),
          ErrorCode::InvalidArgument, PropertyBagError::StructNotContainable);
    check(MakeDesc(allocator, SpeedId, "Grade", PropertyBagPropertyType::Enum,
                   GeneratedType<AssignInner>::Id()),
          ErrorCode::InvalidArgument, PropertyBagError::TypeKindMismatch);
    check(MakeDesc(allocator, SpeedId, "Kind", PropertyBagPropertyType::Class,
                   GeneratedType<TextQuality>::Id()),
          ErrorCode::InvalidArgument, PropertyBagError::TypeKindMismatch);
    PropertyBagPropertyDesc unknown =
        MakeDesc(allocator, SpeedId, "Speed", PropertyBagPropertyType::Float32);
    unknown.valueType = static_cast<PropertyBagPropertyType>(PropertyBagPropertyTypeCount);
    check(Move(unknown), ErrorCode::InvalidArgument, PropertyBagError::UnknownType);
    PropertyBagPropertyDesc listed =
        MakeDesc(allocator, SpeedId, "Speeds", PropertyBagPropertyType::Float32);
    listed.container = PropertyBagContainerType::Set;
    check(Move(listed), ErrorCode::InvalidArgument, PropertyBagError::KeyTypeNotHashable);

    // 겹침: 대소문자만 다른 이름, 같은 id.
    {
        PropertyBagPropertyDesc pair[2] = {
            MakeDesc(allocator, SpeedId, "Speed", PropertyBagPropertyType::Float32),
            MakeDesc(allocator, CountId, "SPEED", PropertyBagPropertyType::Int32)};
        auto lease = layouts.Acquire(pair, &reason);
        CHECK(!lease && lease.Error() == ErrorCode::AlreadyExists);
        CHECK(reason == PropertyBagError::DuplicateName);
    }

    {
        PropertyBagPropertyDesc pair[2] = {
            MakeDesc(allocator, SpeedId, "Speed", PropertyBagPropertyType::Float32),
            MakeDesc(allocator, SpeedId, "Count", PropertyBagPropertyType::Int32)};
        auto lease = layouts.Acquire(pair, &reason);
        CHECK(!lease && lease.Error() == ErrorCode::AlreadyExists);
        CHECK(reason == PropertyBagError::DuplicateId);
    }

    CHECK(layouts.Count() == 0);
    CHECK(fixture.Finish());
}

// 복사 연산이 없는 struct는 단일 값으로도 컨테이너 원소로도 담지 않는다(묶음은 값으로 복사된다).
TEST(PropertyBag_RejectsStructWithoutCopy) {
    SystemAllocator allocator;
    TypeRegistry types{allocator};
    RuntimeStructOps ops = GeneratedType<DefaultsPair>::Ops();
    ops.copy = nullptr;
    auto token = types.RegisterStruct(GeneratedType<DefaultsPair>::Schema(), ops);
    REQUIRE(token);

    const PropertyBagContainerType containers[] = {PropertyBagContainerType::None,
                                                   PropertyBagContainerType::Array,
                                                   PropertyBagContainerType::Map};
    for (PropertyBagContainerType container : containers) {
        PropertyBagPropertyDesc desc =
            MakeDesc(allocator, SpeedId, "Pair", PropertyBagPropertyType::Struct,
                     GeneratedType<DefaultsPair>::Id());
        desc.container = container;
        if (container == PropertyBagContainerType::Map) {
            desc.keyType = PropertyBagPropertyType::Int32;
        }

        PropertyBagError reason = PropertyBagError::None;
        auto lease =
            types.PropertyBags().Acquire(Span<const PropertyBagPropertyDesc>(&desc, 1), &reason);
        CHECK(!lease && lease.Error() == ErrorCode::InvalidArgument);
        CHECK(reason == PropertyBagError::StructNotContainable);
    }

    CHECK(types.PropertyBags().Count() == 0);
    CHECK(types.Unregister(token.Value()));
    CHECK(types.Shutdown());
}

// 배치 공유·숨김·회수: 같은 서술은 같은 배치, 순서가 다르면 다른 배치, 숨김(조회·나열), 마지막 묶음
// 뒤 Collect로 해제, 등록된 동안 담긴 enum 해제는 Busy.
TEST(PropertyBag_LayoutSharingHidingAndCollect) {
    BagFixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    TypeRegistry& types = fixture.types;
    Array<TypeVersionEntry> before(allocator);
    REQUIRE(types.ListTypeVersions(before));
    const TypeId quality = GeneratedType<TextQuality>::Id();
    PropertyBagPropertyDesc descs[2] = {
        MakeDesc(allocator, SpeedId, "Speed", PropertyBagPropertyType::Float32),
        MakeDesc(allocator, LabelId, "Grade", PropertyBagPropertyType::Enum, quality)};
    PropertyBagPropertyDesc swapped[2] = {
        MakeDesc(allocator, LabelId, "Grade", PropertyBagPropertyType::Enum, quality),
        MakeDesc(allocator, SpeedId, "Speed", PropertyBagPropertyType::Float32)};
    {
        PropertyBag first;
        PropertyBag second;
        PropertyBag other;
        REQUIRE(first.MigrateTo(types, allocator, descs));
        REQUIRE(second.MigrateTo(types, allocator, descs));
        REQUIRE(other.MigrateTo(types, allocator, swapped));
        CHECK(first.Layout() == second.Layout());
        CHECK(first.Layout() != other.Layout());
        CHECK(first.Layout()->Type() == PropertyBagLayouts::TypeIdOf(descs));
        CHECK(first.Layout()->Type() != other.Layout()->Type());
        CHECK(types.PropertyBags().Count() == 2);

        // 숨김: 값 형식 조회·도구 이름·전체 나열에 보이지 않는다.
        const TypeId bagType = first.Layout()->Type();
        auto hidden = types.AcquireValueType(bagType, TypeKind::Struct);
        CHECK(!hidden && hidden.Error() == ErrorCode::NotFound);
        auto asClass = types.Acquire(bagType);
        CHECK(!asClass && asClass.Error() == ErrorCode::NotFound);
        auto asTarget = types.AcquireReferenceTarget(bagType);
        CHECK(!asTarget && asTarget.Error() == ErrorCode::NotFound);
        auto byNative = types.AcquireStructByNative(first.Layout());
        CHECK(!byNative && byNative.Error() == ErrorCode::NotFound);

        // 다른 등록이 묶음 TypeId를 struct 멤버 형식으로 쓰면 NotFound다(묶음에 의존을 걸어
        // 배치를 영원히 붙잡지 못한다).
        {
            RuntimeValueOps bagOps;
            detail::StructValueOps(first.StructType(), bagOps);
            constexpr Guid HolderMemberId{0x5230, 90};
            detail::ErasedStructMember member{HolderMemberId, {ValueKind::Struct, bagType}};
            member.inner = &bagOps;
            detail::ErasedStructLayout holder(allocator);
            REQUIRE(holder.Assign(Span<const detail::ErasedStructMember>(&member, 1)));
            FieldSchema field;
            field.id = HolderMemberId;
            field.name = Span<const char>("Bag", 3);
            field.value = member.type;
            RuntimeStructFieldOps fieldOps[1];
            RuntimeStructOps ops = detail::MakeErasedStructOps(holder, &holder, fieldOps);
            TypeSchema schema;
            schema.id = TypeId{0x5230, 91};
            schema.version = 1;
            schema.fields = Span<const FieldSchema>(&field, 1);
            schema.name = Span<const char>("Holder", 6);
            auto refused = types.RegisterStruct(schema, Move(ops));
            CHECK(!refused && refused.Error() == ErrorCode::NotFound);
        }

        Array<TypeVersionEntry> during(allocator);
        REQUIRE(types.ListTypeVersions(during));
        CHECK(during.Size() == before.Size());

        // lease가 남은 동안 Collect는 아무것도 거두지 않는다.
        auto none = types.PropertyBags().Collect();
        REQUIRE(none);
        CHECK(none.Value() == 0);

        // 담긴 enum은 배치가 등록된 동안 붙잡힌다(모듈 등록 해제가 그 enum에서 Busy로 멈춘다 —
        // 남은 기록은 Finish가 다시 되돌린다).
        auto busy = fixture.registration.Unregister();
        CHECK(!busy && busy.Error() == ErrorCode::Busy);
    }

    auto collected = types.PropertyBags().Collect();
    REQUIRE(collected);
    CHECK(collected.Value() == 2);
    CHECK(types.PropertyBags().Count() == 0);
    auto gone = types.AcquireValueType(PropertyBagLayouts::TypeIdOf(descs), TypeKind::Struct);
    CHECK(!gone && gone.Error() == ErrorCode::NotFound);

    // Shutdown은 남은 묶음이 있으면 닫지 않고 Busy다 — 놓은 뒤 다시 부르면 닫는다.
    {
        PropertyBag kept;
        REQUIRE(kept.MigrateTo(types, allocator, descs));
        auto busy = types.Shutdown();
        CHECK(!busy && busy.Error() == ErrorCode::Busy);
        CHECK(types.PropertyBags().Count() == 1);
    }

    CHECK(fixture.Finish());
}

// 모듈 해제(리플렉션 B9n4a): 묶음을 모두 놓으면 lease 0인 배치가 남아 있어도 모듈 등록 해제는
// 성공한다(TypeRegistry::Unregister가 먼저 거둔다). 묶음이 남은 동안은 Busy이고 배치도 그대로다.
TEST(PropertyBag_ModuleUnregisterCollectsIdleLayouts) {
    BagFixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    TypeRegistry& types = fixture.types;
    const TypeId quality = GeneratedType<TextQuality>::Id();
    PropertyBagPropertyDesc descs[1] = {
        MakeDesc(allocator, LabelId, "Grade", PropertyBagPropertyType::Enum, quality)};
    {
        PropertyBag kept;
        REQUIRE(kept.MigrateTo(types, allocator, descs));
        // 담긴 enum에서 멈춘다(남은 기록은 아래 해제가 이어서 푼다).
        auto busy = fixture.registration.Unregister();
        CHECK(!busy && busy.Error() == ErrorCode::Busy);
        CHECK(types.PropertyBags().Count() == 1);
    }

    CHECK(types.PropertyBags().Count() == 1);
    REQUIRE(fixture.registration.Unregister());
    CHECK(types.PropertyBags().Count() == 0);
    auto gone = types.AcquireValueType(quality, TypeKind::Enum);
    CHECK(!gone && gone.Error() == ErrorCode::NotFound);
    CHECK(types.Shutdown());
}

// 생성 스레드 밖 열기: 등록되지 않은 배치는 WrongThread, 등록된 배치는 lease를 얻고, 그 lease가
// 있는 동안 생성 스레드 Collect는 Busy로 건너뛰며, 놓은 뒤 Collect가 거둔다(명시 gate — sleep
// 없음).
TEST(PropertyBag_OffThreadAcquireAndCollect) {
    BagFixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    TypeRegistry& types = fixture.types;
    PropertyBagPropertyDesc speed =
        MakeDesc(allocator, SpeedId, "Speed", PropertyBagPropertyType::Float32);
    OffThreadAcquire job;
    job.layouts = &types.PropertyBags();
    job.descs = Span<const PropertyBagPropertyDesc>(&speed, 1);
    platform::Thread thread;
    REQUIRE(thread.Start(&OffThreadAcquire::Run, &job) == platform::ThreadStatus::Success);
    // 다른 스레드의 첫 시도(등록 전)가 끝난 뒤 등록하고 신호한다.
    REQUIRE(job.tried.Wait() == platform::WaitResult::Signaled);
    {
        PropertyBag bag;
        REQUIRE(bag.MigrateTo(types, allocator, job.descs));
        job.registered.Signal();
        REQUIRE(job.acquired.Wait() == platform::WaitResult::Signaled);
    }

    // 생성 스레드의 묶음은 놓였고 다른 스레드가 lease를 쥐었다 — Busy로 건너뛴다.
    auto skipped = types.PropertyBags().Collect();
    REQUIRE(skipped);
    CHECK(skipped.Value() == 0);
    CHECK(types.PropertyBags().Count() == 1);
    job.collected.Signal();
    REQUIRE(job.released.Wait() == platform::WaitResult::Signaled);
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    CHECK(job.first == ErrorCode::WrongThread);
    CHECK(job.firstReason == PropertyBagError::LayoutNotRegistered);
    auto collected = types.PropertyBags().Collect();
    REQUIRE(collected);
    CHECK(collected.Value() == 1);
    CHECK(fixture.Finish());
}

// 단일 값 읽기·쓰기: 수(변환·범위)·String·Name·Text·enum·struct·Soft·Class·weak.
TEST(PropertyBag_SingleValues) {
    BagFixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    TypeRegistry& types = fixture.types;
    const TypeId quality = GeneratedType<TextQuality>::Id();
    const TypeId inner = GeneratedType<AssignInner>::Id();
    const TypeId kindBase = GeneratedType<AssignKindBase>::Id();
    {
        PropertyBagPropertyDesc descs[] = {
            MakeDesc(allocator, Guid{0x5230, 10}, "Small", PropertyBagPropertyType::Int8),
            MakeDesc(allocator, Guid{0x5230, 11}, "Count", PropertyBagPropertyType::UInt16),
            MakeDesc(allocator, Guid{0x5230, 12}, "Speed", PropertyBagPropertyType::Float32),
            MakeDesc(allocator, Guid{0x5230, 13}, "Enabled", PropertyBagPropertyType::Bool),
            MakeDesc(allocator, Guid{0x5230, 14}, "Label", PropertyBagPropertyType::String),
            MakeDesc(allocator, Guid{0x5230, 15}, "Tag", PropertyBagPropertyType::Name),
            MakeDesc(allocator, Guid{0x5230, 16}, "Caption", PropertyBagPropertyType::Text),
            MakeDesc(allocator, Guid{0x5230, 17}, "Grade", PropertyBagPropertyType::Enum, quality),
            MakeDesc(allocator, Guid{0x5230, 18}, "Inner", PropertyBagPropertyType::Struct, inner),
            MakeDesc(allocator, Guid{0x5230, 19}, "Target", PropertyBagPropertyType::Object,
                     kindBase),
            MakeDesc(allocator, Guid{0x5230, 20}, "Asset", PropertyBagPropertyType::SoftObject,
                     kindBase),
            MakeDesc(allocator, Guid{0x5230, 21}, "Kind", PropertyBagPropertyType::Class, kindBase),
            MakeDesc(allocator, Guid{0x5230, 24}, "Wide", PropertyBagPropertyType::Int64)};
        PropertyBag bag;
        REQUIRE(bag.MigrateTo(types, allocator, descs));

        // 수: 대상 종류로 변환하고 범위 밖은 Overflow, 수가 아닌 멤버는 TypeMismatch.
        REQUIRE(bag.SetInt64("Small", -128));
        CHECK(bag.GetInt64("Small").Value() == -128);
        REQUIRE(bag.SetInt64("Wide", NumericLimits<int64>::Min()));
        CHECK(bag.GetInt64("Wide").Value() == NumericLimits<int64>::Min());
        auto low = bag.SetInt64("Small", -129);
        CHECK(!low && low.Error() == ErrorCode::Overflow);
        auto negative = bag.SetInt64("Count", -1);
        CHECK(!negative && negative.Error() == ErrorCode::Overflow);
        REQUIRE(bag.SetFloat64("Count", 65535.9));
        CHECK(bag.GetUInt64("Count").Value() == 65535);
        REQUIRE(bag.SetUInt64("Speed", 600));
        CHECK(bag.GetFloat64("Speed").Value() == 600.0);
        REQUIRE(bag.SetBool("Enabled", true));
        CHECK(bag.GetBool("Enabled").Value());
        CHECK(bag.GetInt64("Enabled").Value() == 1);
        // 실수 경계: NaN은 Bool·정수로 바꾸지 않고, Float32 범위 밖 유한 값은 Overflow, 무한대는
        // 그대로다. UInt64 끝(2^64)은 Overflow, Int64 최솟값은 그대로다.
        const double NotANumber = platform::BitCast<double>(uint64{0x7FF8000000000000});
        const double Infinity = platform::BitCast<double>(uint64{0x7FF0000000000000});
        auto nanBool = bag.SetFloat64("Enabled", NotANumber);
        CHECK(!nanBool && nanBool.Error() == ErrorCode::Overflow);
        auto nanInt = bag.SetFloat64("Small", NotANumber);
        CHECK(!nanInt && nanInt.Error() == ErrorCode::Overflow);
        auto huge = bag.SetFloat64("Speed", 1e39);
        CHECK(!huge && huge.Error() == ErrorCode::Overflow);
        REQUIRE(bag.SetFloat64("Speed", Infinity));
        CHECK(bag.GetFloat64("Speed").Value() == Infinity);
        REQUIRE(bag.SetUInt64("Speed", 600));
        auto past = bag.SetFloat64("Count", 18446744073709551616.0);
        CHECK(!past && past.Error() == ErrorCode::Overflow);
        auto notNumber = bag.SetInt64("Label", 1);
        CHECK(!notNumber && notNumber.Error() == ErrorCode::TypeMismatch);
        auto missing = bag.GetInt64("Nope");
        CHECK(!missing && missing.Error() == ErrorCode::NotFound);

        // String·Name(대소문자 무시 이름 조회)·Text.
        REQUIRE(bag.SetString("label", "front"));
        CHECK(bag.GetString("LABEL").Value() == StringView("front"));
        NamePool names(allocator);
        REQUIRE(names.Initialize());
        auto socket = names.TryIntern("Socket_7");
        REQUIRE(socket);
        REQUIRE(bag.SetName("Tag", socket.Value()));
        CHECK(bag.GetName("Tag").Value() == socket.Value());
        const Text caption = Text::FromValue("hello");
        REQUIRE(bag.SetText("Caption", caption));
        CHECK(bag.GetText("Caption").Value().IsIdentical(caption));

        // enum: 다른 enum ID는 TypeMismatch, 선언되지 않은 값은 InvalidArgument(FieldValue 쓰기도).
        CHECK(bag.GetEnum("Grade", quality).Value() == static_cast<int64>(TextQuality::Low));
        REQUIRE(bag.SetEnum("Grade", quality, static_cast<int64>(TextQuality::High)));
        CHECK(bag.GetEnum("Grade", quality).Value() == static_cast<int64>(TextQuality::High));
        auto otherEnum = bag.SetEnum("Grade", inner, 0);
        CHECK(!otherEnum && otherEnum.Error() == ErrorCode::TypeMismatch);
        auto undeclared = bag.SetEnum("Grade", quality, 99);
        CHECK(!undeclared && undeclared.Error() == ErrorCode::InvalidArgument);
        FieldValue undeclaredValue(allocator);
        undeclaredValue.kind = ValueKind::Enum;
        undeclaredValue.type = quality;
        undeclaredValue.signedInteger = 99;
        auto undeclaredSet = bag.SetValue("Grade", undeclaredValue);
        CHECK(!undeclaredSet && undeclaredSet.Error() == ErrorCode::InvalidArgument);
        CHECK(bag.GetEnum("Grade", quality).Value() == static_cast<int64>(TextQuality::High));

        // struct: 주소 읽기·깊은 복사 쓰기.
        AssignInner value;
        value.value = 42;
        REQUIRE(bag.SetStruct("Inner", inner, &value));
        auto stored = bag.GetStruct("Inner", inner);
        REQUIRE(stored);
        CHECK(static_cast<const AssignInner*>(stored.Value())->value == 42);
        CHECK(!bag.GetStruct("Inner", quality));

        // Class·Soft·weak는 FieldValue로 읽고 쓴다.
        FieldValue classValue(allocator);
        classValue.kind = ValueKind::ClassReference;
        classValue.guid = GeneratedType<AssignKindCurrent>::Id();
        REQUIRE(bag.SetValue("Kind", classValue));
        FieldValue read(allocator);
        REQUIRE(bag.GetValue("Kind", read));
        CHECK(read.kind == ValueKind::ClassReference &&
              read.guid == GeneratedType<AssignKindCurrent>::Id());
        FieldValue wrong(allocator);
        wrong.kind = ValueKind::Int32;
        CHECK(!bag.SetValue("Kind", wrong));
        // Class 값은 Base의 파생이어야 한다(무관한 클래스·enum ID는 TypeMismatch, 미등록 NotFound,
        // 0은 null). 실패하면 값은 그대로다.
        classValue.guid = GeneratedType<InterfaceUser>::Id();
        auto unrelated = bag.SetValue("Kind", classValue);
        CHECK(!unrelated && unrelated.Error() == ErrorCode::TypeMismatch);
        classValue.guid = quality;
        auto enumAsClass = bag.SetValue("Kind", classValue);
        CHECK(!enumAsClass && enumAsClass.Error() == ErrorCode::TypeMismatch);
        classValue.guid = TypeId{0x5230, 99};
        auto unknownClass = bag.SetValue("Kind", classValue);
        CHECK(!unknownClass && unknownClass.Error() == ErrorCode::NotFound);
        REQUIRE(bag.GetValue("Kind", read));
        CHECK(read.guid == GeneratedType<AssignKindCurrent>::Id());
        classValue.guid = TypeId{};
        REQUIRE(bag.SetValue("Kind", classValue));
        FieldValue soft(allocator);
        soft.kind = ValueKind::SoftObjectReference;
        soft.guid = Guid{0x5230, 77};
        REQUIRE(soft.string.TryAssign("Main.Rock"));
        REQUIRE(bag.SetValue("Asset", soft));
        REQUIRE(bag.GetValue("Asset", read));
        CHECK(read.guid == soft.guid && read.string.View() == StringView("Main.Rock"));
        FieldValue weak(allocator);
        weak.kind = ValueKind::WeakObjectReference;
        REQUIRE(bag.GetValue("Target", weak));
        CHECK(weak.reference == ObjectHandle{});
    }

    // enum 기본 값: 0이 열거자가 아니면 첫 열거자(MapColor::Red = 1), Flags는 0. Flags는 선언
    // 비트의 OR만 받는다.
    {
        const TypeId color = GeneratedType<MapColor>::Id();
        const TypeId access = GeneratedType<MapAccess>::Id();
        PropertyBagPropertyDesc descs[] = {
            MakeDesc(allocator, Guid{0x5230, 22}, "Color", PropertyBagPropertyType::Enum, color),
            MakeDesc(allocator, Guid{0x5230, 23}, "Access", PropertyBagPropertyType::Enum, access)};
        PropertyBag bag;
        REQUIRE(bag.MigrateTo(types, allocator, descs));
        CHECK(bag.GetEnum("Color", color).Value() == static_cast<int64>(MapColor::Red));
        CHECK(bag.GetEnum("Access", access).Value() == 0);
        const int64 readExec =
            static_cast<int64>(MapAccess::Read) | static_cast<int64>(MapAccess::Exec);
        REQUIRE(bag.SetEnum("Access", access, readExec));
        CHECK(bag.GetEnum("Access", access).Value() == readExec);
        auto unknownBit = bag.SetEnum("Access", access, 8);
        CHECK(!unknownBit && unknownBit.Error() == ErrorCode::InvalidArgument);
        auto zeroColor = bag.SetEnum("Color", color, 0);
        CHECK(!zeroColor && zeroColor.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(fixture.Finish());
}

// 서술 변경: 더하기(덮어쓰기·거부·새 id), 지우기, 이름 바꾸기, 순서 바꾸기, 복제(UE 번호 규칙),
// 변경 뒤에도 같은 id 값이 남는다.
TEST(PropertyBag_Alterations) {
    BagFixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    TypeRegistry& types = fixture.types;
    {
        PropertyBag bag;
        PropertyBagPropertyDesc added[] = {
            MakeDesc(allocator, Guid{}, "Speed", PropertyBagPropertyType::Float64),
            MakeDesc(allocator, Guid{}, "Count", PropertyBagPropertyType::Int32)};
        REQUIRE(bag.AddProperties(types, allocator, added));
        REQUIRE(bag.Descs().Size() == 2);
        CHECK(bag.Descs()[0].id != Guid{});
        CHECK(bag.Descs()[0].id != bag.Descs()[1].id);
        const Guid speedId = bag.Descs()[0].id;
        REQUIRE(bag.SetFloat64("Speed", 3.5));
        REQUIRE(bag.SetInt64("Count", 7));

        // 같은 이름: 거부(overwrite 거짓), 덮어쓰기(같은 자리·같은 id, 값은 변환해 옮긴다).
        PropertyBagPropertyDesc again =
            MakeDesc(allocator, Guid{}, "count", PropertyBagPropertyType::Int64);
        PropertyBagError reason = PropertyBagError::None;
        auto refused = bag.AddProperties(
            types, allocator, Span<const PropertyBagPropertyDesc>(&again, 1), false, &reason);
        CHECK(!refused && refused.Error() == ErrorCode::AlreadyExists);
        CHECK(reason == PropertyBagError::DuplicateName);
        REQUIRE(
            bag.AddProperties(types, allocator, Span<const PropertyBagPropertyDesc>(&again, 1)));
        CHECK(bag.Descs().Size() == 2);
        CHECK(bag.Descs()[1].valueType == PropertyBagPropertyType::Int64);
        // 덮어쓰기는 새 서술의 철자를 쓴다(UE bOverwrite — 서술 통째).
        CHECK(bag.Descs()[1].name.View() == StringView("count"));
        CHECK(bag.GetInt64("Count").Value() == 7);

        // 이름 바꾸기: id·값 그대로, 다른 서술의 이름이면 AlreadyExists, 없으면 NotFound.
        REQUIRE(bag.RenameProperty(types, allocator, "Speed", "Velocity"));
        CHECK(bag.FindDescById(speedId)->name.View() == StringView("Velocity"));
        CHECK(bag.GetFloat64("Velocity").Value() == 3.5);
        CHECK(!bag.RenameProperty(types, allocator, "Velocity", "COUNT"));
        CHECK(!bag.RenameProperty(types, allocator, "Nope", "Other"));

        // 순서 바꾸기: Count를 Velocity 앞으로.
        REQUIRE(bag.ReorderProperty(types, allocator, "Count", "Velocity", true));
        CHECK(bag.Descs()[0].name.View() == StringView("count"));
        CHECK(bag.GetFloat64("Velocity").Value() == 3.5);

        // 복제: 끝에 더하고 값 복사, 번호 규칙.
        String made(allocator);
        REQUIRE(bag.DuplicateProperty(types, allocator, "Velocity", &made));
        CHECK(made.View() == StringView("Velocity_2"));
        CHECK(bag.Descs()[2].name.View() == StringView("Velocity_2"));
        CHECK(bag.GetFloat64("Velocity_2").Value() == 3.5);
        String next(allocator);
        REQUIRE(bag.DuplicateProperty(types, allocator, "Velocity_2", &next));
        CHECK(next.View() == StringView("Velocity_3"));

        // 지우기: 없는 이름은 NotFound(이 값은 그대로).
        const StringView gone[] = {"Velocity_2"};
        REQUIRE(bag.RemoveProperties(types, allocator, gone));
        CHECK(bag.Descs().Size() == 3);
        const StringView absent[] = {"Velocity_2"};
        CHECK(!bag.RemoveProperties(types, allocator, absent));
        CHECK(bag.Descs().Size() == 3);
    }

    CHECK(fixture.Finish());
}

// 옮기기: id 짝·이름 짝, 수 변환(Bool 포함)과 범위 밖 건너뜀, Class cast, Object(weak)·SoftObject
// 사이와 다른 enum은 건너뜀(건너뛴 id 목록), 사본은 같은 배치·깊은 값.
TEST(PropertyBag_MigrationAndCopy) {
    BagFixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    TypeRegistry& types = fixture.types;
    const TypeId kindBase = GeneratedType<AssignKindBase>::Id();
    const TypeId kindCurrent = GeneratedType<AssignKindCurrent>::Id();
    const Guid flagId{0x5230, 30};
    const Guid bigId{0x5230, 31};
    const Guid kindId{0x5230, 32};
    const Guid targetId{0x5230, 33};
    {
        PropertyBagPropertyDesc source[] = {
            MakeDesc(allocator, flagId, "Flag", PropertyBagPropertyType::Bool),
            MakeDesc(allocator, bigId, "Big", PropertyBagPropertyType::Int64),
            MakeDesc(allocator, kindId, "Kind", PropertyBagPropertyType::Class, kindCurrent),
            MakeDesc(allocator, targetId, "Target", PropertyBagPropertyType::Object, kindBase),
            MakeDesc(allocator, SpeedId, "Speed", PropertyBagPropertyType::Float32)};
        PropertyBag bag;
        REQUIRE(bag.MigrateTo(types, allocator, source));
        REQUIRE(bag.SetBool("Flag", true));
        REQUIRE(bag.SetInt64("Big", 300));
        FieldValue current(allocator);
        current.kind = ValueKind::ClassReference;
        current.guid = kindCurrent;
        REQUIRE(bag.SetValue("Kind", current));
        REQUIRE(bag.SetFloat64("Speed", 2.75));

        // 사본: 같은 배치, 값은 따로.
        auto clone = bag.TryClone(allocator);
        REQUIRE(clone);
        CHECK(clone.Value().Layout() == bag.Layout());
        REQUIRE(clone.Value().SetFloat64("Speed", 9.0));
        CHECK(bag.GetFloat64("Speed").Value() == 2.75);

        // 새 서술: Flag → Int32(1), Big → UInt8(300 범위 밖 — 건너뜀), Kind → Class(Base — cast
        // 가능), Target → SoftObject(건너뜀), Speed → Int32(2 — 자름).
        PropertyBagPropertyDesc target[] = {
            MakeDesc(allocator, flagId, "Flag", PropertyBagPropertyType::Int32),
            MakeDesc(allocator, bigId, "Big", PropertyBagPropertyType::UInt8),
            MakeDesc(allocator, kindId, "Kind", PropertyBagPropertyType::Class, kindBase),
            MakeDesc(allocator, targetId, "Target", PropertyBagPropertyType::SoftObject, kindBase),
            MakeDesc(allocator, SpeedId, "Speed", PropertyBagPropertyType::Int32)};
        Array<Guid> skipped(allocator);
        REQUIRE(bag.MigrateTo(types, allocator, target, &skipped));
        CHECK(bag.GetInt64("Flag").Value() == 1);
        CHECK(bag.GetInt64("Big").Value() == 0);
        FieldValue read(allocator);
        REQUIRE(bag.GetValue("Kind", read));
        CHECK(read.guid == kindCurrent);
        CHECK(bag.GetInt64("Speed").Value() == 2);
        REQUIRE(skipped.Size() == 2);
        CHECK(skipped[0] == bigId);
        CHECK(skipped[1] == targetId);

        // 반대 방향 Class(Base → Current)는 cast할 수 없어 건너뛴다.
        PropertyBagPropertyDesc narrow[] = {
            MakeDesc(allocator, kindId, "Kind", PropertyBagPropertyType::Class, kindCurrent)};
        Array<Guid> refused(allocator);
        REQUIRE(bag.MigrateTo(types, allocator, narrow, &refused));
        REQUIRE(refused.Size() == 1);
        CHECK(refused[0] == kindId);

        // 이름 짝 옮기기(id가 다른 두 묶음).
        PropertyBagPropertyDesc left[] = {
            MakeDesc(allocator, Guid{0x5230, 40}, "Speed", PropertyBagPropertyType::Float64)};
        PropertyBagPropertyDesc right[] = {
            MakeDesc(allocator, Guid{0x5230, 41}, "speed", PropertyBagPropertyType::Float64)};
        PropertyBag from;
        PropertyBag to;
        REQUIRE(from.MigrateTo(types, allocator, left));
        REQUIRE(to.MigrateTo(types, allocator, right));
        REQUIRE(from.SetFloat64("Speed", 1.5));
        REQUIRE(to.CopyMatchingValuesById(from));
        CHECK(to.GetFloat64("speed").Value() == 0.0);
        REQUIRE(to.CopyMatchingValuesByName(from));
        CHECK(to.GetFloat64("speed").Value() == 1.5);
    }

    CHECK(fixture.Finish());
}

// 상자(Name·Text)·struct 멤버가 서술 변경(MigrateTo·AddProperties)·사본·복제를 거쳐 깊게 복사된다.
TEST(PropertyBag_BoxedAndStructMembersSurviveChanges) {
    BagFixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    TypeRegistry& types = fixture.types;
    const TypeId inner = GeneratedType<AssignInner>::Id();
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    auto socket = names.TryIntern("Socket_7");
    REQUIRE(socket);
    const Text caption = Text::FromValue("hello");
    {
        PropertyBagPropertyDesc descs[] = {
            MakeDesc(allocator, Guid{0x5230, 50}, "Tag", PropertyBagPropertyType::Name),
            MakeDesc(allocator, Guid{0x5230, 51}, "Caption", PropertyBagPropertyType::Text),
            MakeDesc(allocator, Guid{0x5230, 52}, "Inner", PropertyBagPropertyType::Struct, inner)};
        PropertyBag bag;
        REQUIRE(bag.MigrateTo(types, allocator, descs));
        REQUIRE(bag.SetName("Tag", socket.Value()));
        REQUIRE(bag.SetText("Caption", caption));
        AssignInner value;
        value.value = 42;
        REQUIRE(bag.SetStruct("Inner", inner, &value));

        // 서술을 더하면(새 배치) 상자·struct 값이 옮겨진다.
        PropertyBagPropertyDesc extra =
            MakeDesc(allocator, Guid{}, "Speed", PropertyBagPropertyType::Float64);
        REQUIRE(
            bag.AddProperties(types, allocator, Span<const PropertyBagPropertyDesc>(&extra, 1)));
        CHECK(bag.GetName("Tag").Value() == socket.Value());
        CHECK(bag.GetText("Caption").Value().IsIdentical(caption));
        CHECK(static_cast<const AssignInner*>(bag.GetStruct("Inner", inner).Value())->value == 42);

        // 사본은 깊은 값이다(사본을 바꿔도 원본은 그대로).
        auto clone = bag.TryClone(allocator);
        REQUIRE(clone);
        AssignInner changed;
        changed.value = 7;
        REQUIRE(clone.Value().SetStruct("Inner", inner, &changed));
        REQUIRE(clone.Value().SetText("Caption", Text::FromValue("bye")));
        CHECK(static_cast<const AssignInner*>(bag.GetStruct("Inner", inner).Value())->value == 42);
        CHECK(bag.GetText("Caption").Value().IsIdentical(caption));
        CHECK(clone.Value().GetName("Tag").Value() == socket.Value());

        // 복제는 상자·struct 값을 새 멤버에 복사한다.
        REQUIRE(bag.DuplicateProperty(types, allocator, "Inner"));
        REQUIRE(bag.DuplicateProperty(types, allocator, "Caption"));
        REQUIRE(bag.DuplicateProperty(types, allocator, "Tag"));
        CHECK(static_cast<const AssignInner*>(bag.GetStruct("Inner_2", inner).Value())->value ==
              42);
        CHECK(bag.GetText("Caption_2").Value().IsIdentical(caption));
        CHECK(bag.GetName("Tag_2").Value() == socket.Value());
    }

    CHECK(fixture.Finish());
}

// Object 대상 호환(UE CompatibleType — interface 대상 포함): 같은 interface는 서술을 바꿔도 값이
// 남고, 구현 클래스 → interface·파생 interface → 기반 interface는 호환, 그 반대는 건너뛴다.
TEST(PropertyBag_InterfaceTargetMigration) {
    BagFixture fixture;
    REQUIRE(fixture.Start());
    Allocator& allocator = fixture.allocator;
    TypeRegistry& types = fixture.types;
    const TypeId usable = GeneratedType<IFixtureUsable>::Id();
    const TypeId reusable = GeneratedType<IFixtureReusable>::Id();
    const TypeId user = GeneratedType<InterfaceUser>::Id();
    const Guid targetId{0x5230, 60};
    {
        PropertyBagPropertyDesc first[] = {
            MakeDesc(allocator, targetId, "Target", PropertyBagPropertyType::Object, usable)};
        PropertyBag bag;
        REQUIRE(bag.MigrateTo(types, allocator, first));
        PropertyBagPropertyDesc more[] = {
            MakeDesc(allocator, targetId, "Target", PropertyBagPropertyType::Object, usable),
            MakeDesc(allocator, SpeedId, "Speed", PropertyBagPropertyType::Float32)};
        Array<Guid> skipped(allocator);
        REQUIRE(bag.MigrateTo(types, allocator, more, &skipped));
        CHECK(skipped.Size() == 0);

        const auto moves = [&](TypeId from, TypeId to) noexcept {
            PropertyBagPropertyDesc source[] = {
                MakeDesc(allocator, targetId, "Target", PropertyBagPropertyType::Object, from)};
            PropertyBagPropertyDesc target[] = {
                MakeDesc(allocator, targetId, "Target", PropertyBagPropertyType::Object, to)};
            PropertyBag value;
            Array<Guid> refused(allocator);
            return value.MigrateTo(types, allocator, source) &&
                   value.MigrateTo(types, allocator, target, &refused) && refused.Size() == 0;
        };
        CHECK(moves(user, usable));
        CHECK(moves(reusable, usable));
        CHECK(!moves(usable, user));
        CHECK(!moves(usable, reusable));
    }

    CHECK(fixture.Finish());
}

// 이름 검사·정리(UE IsPropertyNameValid·SanitizePropertyName).
TEST(PropertyBag_NameRules) {
    SystemAllocator allocator;
    PropertyBagError reason = PropertyBagError::None;
    CHECK(IsPropertyBagNameValid("Speed Max", &reason));
    CHECK(!IsPropertyBagNameValid("", &reason) && reason == PropertyBagError::NameEmpty);
    CHECK(!IsPropertyBagNameValid("a=b", &reason) &&
          reason == PropertyBagError::NameInvalidCharacters);
    String clean(allocator);
    REQUIRE(SanitizePropertyBagName("my speed.max", '_', clean));
    CHECK(clean.View() == StringView("my_speed_max"));
    REQUIRE(SanitizePropertyBagName("", '_', clean));
    CHECK(clean.View() == StringView("Property"));
    CHECK(!SanitizePropertyBagName("x", '.', clean));
}

} // namespace property_bag_tests_file
