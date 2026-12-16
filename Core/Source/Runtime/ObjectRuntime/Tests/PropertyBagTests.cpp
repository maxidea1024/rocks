#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/TextFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyBagLayouts.h>
#include <Object/TypeRegistry.h>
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
using reflection_fixture::TextQuality;
namespace property_bag_tests_file {

namespace {

constexpr Guid SpeedId{0x5230, 1};
constexpr Guid CountId{0x5230, 2};
constexpr Guid LabelId{0x5230, 3};

// 서술 하나를 만든다(이름 할당 실패는 시험이 REQUIRE로 잡는다 — 빈 이름이 남는다).
PropertyBagPropertyDesc MakeDesc(Allocator& allocator, Guid id, StringView name,
                                 PropertyBagPropertyType type, TypeId typeId = TypeId{}) noexcept {
    PropertyBagPropertyDesc desc(allocator);
    desc.id = id;
    static_cast<void>(desc.name.TryAssign(name));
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

    // 끝: 모든 묶음이 놓인 뒤 부른다(Shutdown이 배치를 거둔다).
    bool Finish() noexcept {
        // 배치가 담긴 enum·struct를 붙잡으므로 등록 해제 전에 거둔다.
        return static_cast<bool>(types.PropertyBags().Collect()) &&
               static_cast<bool>(registration.Unregister()) && static_cast<bool>(types.Shutdown());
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
    PropertyBagPropertyDesc unknown =
        MakeDesc(allocator, SpeedId, "Speed", PropertyBagPropertyType::Float32);
    unknown.valueType = static_cast<PropertyBagPropertyType>(PropertyBagPropertyTypeCount);
    check(Move(unknown), ErrorCode::InvalidArgument, PropertyBagError::UnknownType);
    PropertyBagPropertyDesc listed =
        MakeDesc(allocator, SpeedId, "Speeds", PropertyBagPropertyType::Float32);
    listed.container = PropertyBagContainerType::Array;
    check(Move(listed), ErrorCode::Unsupported, PropertyBagError::ContainerPending);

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
        CHECK(!types.AcquireByToolName(Span<const char>("PropertyBag", 11)));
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
    CHECK(fixture.Finish());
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
            MakeDesc(allocator, Guid{0x5230, 21}, "Kind", PropertyBagPropertyType::Class,
                     kindBase)};
        PropertyBag bag;
        REQUIRE(bag.MigrateTo(types, allocator, descs));

        // 수: 대상 종류로 변환하고 범위 밖은 Overflow, 수가 아닌 멤버는 TypeMismatch.
        REQUIRE(bag.SetInt64("Small", -128));
        CHECK(bag.GetInt64("Small").Value() == -128);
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

        // enum: 다른 enum ID는 TypeMismatch, 기본 값은 첫 열거자.
        CHECK(bag.GetEnum("Grade", quality).Value() == static_cast<int64>(TextQuality::Low));
        REQUIRE(bag.SetEnum("Grade", quality, static_cast<int64>(TextQuality::High)));
        CHECK(bag.GetEnum("Grade", quality).Value() == static_cast<int64>(TextQuality::High));
        CHECK(!bag.SetEnum("Grade", inner, 0));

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
        REQUIRE(to.CopyMatchingValuesById(types, from));
        CHECK(to.GetFloat64("speed").Value() == 0.0);
        REQUIRE(to.CopyMatchingValuesByName(types, from));
        CHECK(to.GetFloat64("speed").Value() == 1.5);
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
