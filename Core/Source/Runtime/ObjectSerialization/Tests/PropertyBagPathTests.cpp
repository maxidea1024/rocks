#include "InstancedStructTestSupport.h"
#include <ReflectionTestFixtures/PropertyBagFixture.generated.h>
#include <ReflectionTestFixtures/ValidateFixture.generated.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyBagLayouts.h>
#include <Platform/Thread.h>

// 리플렉션 B9n PropertyBag의 경로 시험이다(Docs/Design/ReflectionExtensions.ko.md 28.5절 — B9n3a):
// 모든 자리(필드·Array 원소·정적 배열 원소·Map 값·struct 멤버)의 묶음 멤버 읽기·쓰기(문자열 경로
// 대소문자 무시·출력 왕복, 묶음 안 컨테이너 멤버), 담긴 타입 조회가 배치를 돌려줌, 통째 읽기·형
// 바꾸기 거부, 빈 묶음의 멤버 단계, 원소 삽입·지우기 규칙, 서술 읽기·바꾸기(값 옮기기·건너뛴 id·
// 비우기·실패 때 불변), 거부(서술 위반·미등록 대상·묶음 아닌 끝·ReadOnly·깊이 합·없는 키·범위 밖
// index), ReadOnly 묶음의 멤버 쓰기, weak 멤버의 대상 검사, 모든 자리의 묶음 멤버 struct 검증
// hook(멤버 쓰기·묶음 Array 멤버 원소·서술 바꾸기의 기본값), 생성 스레드 밖의 새 배치 WrongThread와
// 등록된 배치 쓰기.
using namespace rocks;
namespace property_bag_path_tests_file {

using namespace rocks::test::instanced;
using reflection_fixture::PropertyBagHolder;
using reflection_fixture::PropertyBagHost;
using reflection_fixture::ValidNonEmpty;
using reflection_fixture::ValidRange;

namespace {

constexpr Guid CountId{0x504250, 1};
constexpr Guid LabelId{0x504250, 2};
constexpr Guid SpeedsId{0x504250, 3};
constexpr Guid FlagId{0x504250, 4};
constexpr Guid TargetId{0x504250, 5};
constexpr Guid RangeId{0x504250, 6};
constexpr Guid EmptyId{0x504250, 7};
constexpr Guid DeepId{0x504250, 8};
constexpr Guid JunkId{0x504250, 99};

using Type = PropertyBagPropertyType;

PropertyBagPropertyDesc
PathDesc(Allocator& allocator, Guid id, StringView name, Type type, TypeId typeId = TypeId{},
         PropertyBagContainerType container = PropertyBagContainerType::None) noexcept {
    PropertyBagPropertyDesc desc(allocator);
    desc.id = id;
    if (!desc.name.TryAssign(name)) {
        platform::Fatal("PropertyBag path test descriptor name allocation failed");
    }

    desc.valueType = type;
    desc.valueTypeId = typeId;
    desc.container = container;
    return desc;
}

void PushPathDesc(Array<PropertyBagPropertyDesc>& descs, PropertyBagPropertyDesc desc) noexcept {
    if (!descs.TryPushBack(Move(desc))) {
        platform::Fatal("PropertyBag path test descriptor push failed");
    }
}

// Count(Int32)·Label(String)·Speeds(Array<Float32>) 서술이다.
Array<PropertyBagPropertyDesc> MemberDescs(Allocator& allocator) noexcept {
    Array<PropertyBagPropertyDesc> descs(allocator);
    PushPathDesc(descs, PathDesc(allocator, CountId, "Count", Type::Int32));
    PushPathDesc(descs, PathDesc(allocator, LabelId, "Label", Type::String));
    PushPathDesc(descs, PathDesc(allocator, SpeedsId, "Speeds", Type::Float32, TypeId{},
                                 PropertyBagContainerType::Array));
    return descs;
}

// 서술 하나짜리 목록이다.
Array<PropertyBagPropertyDesc> SingleDesc(Allocator& allocator, Guid id, StringView name, Type type,
                                          TypeId typeId = TypeId{}) noexcept {
    Array<PropertyBagPropertyDesc> descs(allocator);
    PushPathDesc(descs, PathDesc(allocator, id, name, type, typeId));
    return descs;
}

bool RegisterPathFixture(TypeRegistry& types) noexcept {
    return RegisterFixture(types) && GeneratedType<ValidRange>::Register(types).IsOk() &&
           GeneratedType<ValidNonEmpty>::Register(types).IsOk() &&
           GeneratedType<PropertyBagHost>::Register(types).IsOk() &&
           GeneratedType<PropertyBagHolder>::Register(types).IsOk();
}

// 배치를 거둔 뒤 등록을 닫는다.
bool ShutdownPathTypes(TypeRegistry& types) noexcept {
    return static_cast<bool>(types.PropertyBags().Collect()) && static_cast<bool>(types.Shutdown());
}

RootRef<PropertyBagHolder> NewBagHolder(ObjectRegistry& objects) noexcept {
    auto created =
        objects.NewObject<PropertyBagHolder>(objects.OwnerAccess(), TypeIdOf<PropertyBagHolder>());
    if (!created) {
        platform::Fatal("test object creation failed");
    }

    return Move(created.Value());
}

template <class Edit>
void WithBagHolder(ObjectRegistry& objects, ObjectHandle handle, Edit&& edit) noexcept {
    auto borrowed = objects.Resolve<PropertyBagHolder>(objects.OwnerAccess(), handle);
    REQUIRE(borrowed);
    auto value = borrowed.Value().Get();
    REQUIRE(value);
    edit(*value.Value());
}

PropertyPathBuffer ParseBagPath(ObjectRegistry& objects, ObjectHandle holder,
                                StringView text) noexcept {
    PropertyPathBuffer path;
    auto parsed = ParsePropertyPath(objects, objects.OwnerAccess(), holder, text, path);
    CHECK(parsed);
    return path;
}

FieldValue BagI32(Allocator& allocator, int64 value) noexcept {
    FieldValue result(allocator);
    result.kind = ValueKind::Int32;
    result.signedInteger = value;
    return result;
}

FieldValue BagF32(Allocator& allocator, float value) noexcept {
    FieldValue result(allocator);
    result.kind = ValueKind::Float32;
    result.float32 = value;
    return result;
}

FieldValue BagText(Allocator& allocator, StringView value) noexcept {
    FieldValue result(allocator);
    result.kind = ValueKind::Utf8String;
    if (!result.string.TryAssign(value)) {
        platform::Fatal("PropertyBag path test string allocation failed");
    }

    return result;
}

FieldValue BagWeak(Allocator& allocator, ObjectHandle target) noexcept {
    FieldValue result(allocator);
    result.kind = ValueKind::WeakObjectReference;
    result.reference = target;
    return result;
}

// 자리 text(묶음 값으로 끝나는 문자열 경로)의 묶음에 MemberDescs를 주고 멤버를 쓰고 읽는다.
void CheckMembersAt(ObjectRegistry& objects, ObjectHandle handle, StringView bagText) noexcept {
    SystemAllocator scratch;
    const ObjectAccessContext& access = objects.OwnerAccess();
    const PropertyPathBuffer bag = ParseBagPath(objects, handle, bagText);
    const auto descs = MemberDescs(scratch);
    REQUIRE(PathSetPropertyBagDescs(objects, access, handle, bag.View(), descs.View()));

    String countText(scratch);
    REQUIRE(countText.TryAssign(bagText));
    REQUIRE(countText.TryAppend(".COUNT"));
    const PropertyPathBuffer count = ParseBagPath(objects, handle, countText.View());
    REQUIRE(PathWrite(objects, access, handle, count.View(), BagI32(scratch, 41)));
    FieldValue read(scratch);
    REQUIRE(PathRead(objects, access, handle, count.View(), read));
    CHECK(read.kind == ValueKind::Int32 && read.signedInteger == 41);

    // 출력은 서술 이름 철자다.
    String formatted(scratch);
    REQUIRE(FormatPropertyPath(objects, access, handle, count.View(), formatted));
    String expected(scratch);
    REQUIRE(expected.TryAssign(bagText));
    REQUIRE(expected.TryAppend(".Count"));
    CHECK(formatted.View() == expected.View());

    String labelText(scratch);
    REQUIRE(labelText.TryAssign(bagText));
    REQUIRE(labelText.TryAppend(".label"));
    const PropertyPathBuffer label = ParseBagPath(objects, handle, labelText.View());
    REQUIRE(PathWrite(objects, access, handle, label.View(), BagText(scratch, "rock")));
    FieldValue labelRead(scratch);
    REQUIRE(PathRead(objects, access, handle, label.View(), labelRead));
    CHECK(labelRead.string.View() == StringView("rock"));

    // 묶음 안 컨테이너 멤버의 원소 삽입·개수.
    String speedText(scratch);
    REQUIRE(speedText.TryAssign(bagText));
    REQUIRE(speedText.TryAppend(".Speeds[0]"));
    const PropertyPathBuffer speed = ParseBagPath(objects, handle, speedText.View());
    FieldValue given = BagF32(scratch, 2.5f);
    REQUIRE(PathInsertElement(objects, access, handle, speed.View(), &given));
    String speedsText(scratch);
    REQUIRE(speedsText.TryAssign(bagText));
    REQUIRE(speedsText.TryAppend(".Speeds"));
    const PropertyPathBuffer speeds = ParseBagPath(objects, handle, speedsText.View());
    auto counted = PathCount(objects, access, handle, speeds.View());
    REQUIRE(counted);
    CHECK(counted.Value() == 1);

    // 담긴 타입 조회는 서술의 배치 struct다.
    auto type = PathReadInstancedType(objects, access, handle, bag.View());
    REQUIRE(type);
    CHECK(type.Value().IsValid() &&
          type.Value().Id() == PropertyBagLayouts::TypeIdOf(descs.View()));
}

// 묶음 값의 C++ 상태다(Count·Label 멤버).
void CheckBagValue(const PropertyBag& bag, int64 count, StringView label) noexcept {
    auto readCount = bag.GetInt64("Count");
    REQUIRE(readCount);
    CHECK(readCount.Value() == count);
    auto readLabel = bag.GetString("Label");
    REQUIRE(readLabel);
    CHECK(readLabel.Value() == label);
}

struct OffThreadBagWrite {
    ObjectRegistry* objects = nullptr;
    PathTarget target{ObjectHandle{}};
    PropertyPath path{};
    Span<const PropertyBagPropertyDesc> descs;
    ErrorCode error = ErrorCode::None;
    PropertyPathError reason = PropertyPathError::None;

    static void Run(void* user) noexcept {
        auto& self = *static_cast<OffThreadBagWrite*>(user);
        PropertyPathFailure failure;
        auto set = PathSetPropertyBagDescs(*self.objects, self.objects->OwnerAccess(), self.target,
                                           self.path, self.descs, nullptr, &failure);
        self.error = set ? ErrorCode::None : set.Error();
        self.reason = failure.reason;
    }
};

// 다른 스레드에서 descs로 서술을 바꾼다.
OffThreadBagWrite SetDescsOffThread(ObjectRegistry& objects, const PathTarget& target,
                                    PropertyPath path,
                                    Span<const PropertyBagPropertyDesc> descs) noexcept {
    OffThreadBagWrite worker;
    worker.objects = &objects;
    worker.target = target;
    worker.path = path;
    worker.descs = descs;
    platform::Thread thread;
    if (thread.Start(&OffThreadBagWrite::Run, &worker) != platform::ThreadStatus::Success ||
        thread.Join() != platform::ThreadStatus::Success) {
        platform::Fatal("PropertyBag path test thread failed");
    }

    return worker;
}

} // namespace

// 모든 자리에서 묶음 멤버를 문자열 경로(대소문자 무시)로 읽고 쓰고, 출력은 서술 이름이며, 묶음 안
// 컨테이너 멤버의 원소를 넣는다. 담긴 타입 조회는 배치 struct를 돌려준다.
TEST(PropertyBagPath_MembersAtEveryPosition) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterPathFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x504250, 1});
        RootRef<PropertyBagHolder> holder = NewBagHolder(objects);
        const ObjectHandle handle = holder.Handle();
        const ObjectAccessContext& access = objects.OwnerAccess();
        // 원소 자리를 먼저 만든다(Array 삽입·Map 키 넣기는 빈 묶음).
        const PropertyPathBuffer listFirst = ParseBagPath(objects, handle, "list[0]");
        REQUIRE(PathInsertElement(objects, access, handle, listFirst.View(), nullptr));
        const PropertyPathBuffer tableKey = ParseBagPath(objects, handle, "table[3]");
        auto inserted = PathInsertKey(objects, access, handle, tableKey.View());
        REQUIRE(inserted);
        CHECK(inserted.Value());

        CheckMembersAt(objects, handle, "value");
        CheckMembersAt(objects, handle, "list[0]");
        CheckMembersAt(objects, handle, "fixed[1]");
        CheckMembersAt(objects, handle, "table[3]");
        CheckMembersAt(objects, handle, "host.bag");
        WithBagHolder(objects, handle, [](PropertyBagHolder& held) noexcept {
            CheckBagValue(held.value, 41, "rock");
            REQUIRE(held.list.Size() == 1);
            CheckBagValue(held.list[0], 41, "rock");
            CheckBagValue(held.fixed[1], 41, "rock");
            CHECK(held.fixed[0].IsEmpty());
            PropertyBag* mapped = held.table.Find(3u);
            REQUIRE(mapped != nullptr);
            CheckBagValue(*mapped, 41, "rock");
            CheckBagValue(held.host.bag, 41, "rock");
            auto speeds = held.host.bag.GetArray("Speeds");
            REQUIRE(speeds);
            CHECK(speeds.Value().Num() == 1);
        });

        holder.Reset();
        REQUIRE(objects.Shutdown(access));
    }

    CHECK(ShutdownPathTypes(types));
}

// 통째 읽기·형 바꾸기·비우기 거부, 빈 묶음의 멤버 단계, 원소 삽입·지우기의 값 규칙.
TEST(PropertyBagPath_AggregateAndEmptyRules) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterPathFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x504250, 2});
        RootRef<PropertyBagHolder> holder = NewBagHolder(objects);
        const ObjectHandle handle = holder.Handle();
        const ObjectAccessContext& access = objects.OwnerAccess();
        const PathStep valueStep[] = {{FieldOf<PropertyBagHolder>("value")}};
        const PropertyPath value{valueStep};
        const auto descs = MemberDescs(allocator);
        REQUIRE(PathSetPropertyBagDescs(objects, access, handle, value, descs.View()));

        PropertyPathFailure failure;
        FieldValue whole(allocator);
        auto read = PathRead(objects, access, handle, value, whole, &failure);
        CHECK(!read && read.Error() == ErrorCode::Unsupported);
        CHECK(failure.reason == PropertyPathError::AggregateValue);
        auto written =
            PathWrite(objects, access, handle, value, BagI32(allocator, 1), nullptr, &failure);
        CHECK(!written && written.Error() == ErrorCode::Unsupported);
        CHECK(failure.reason == PropertyPathError::AggregateValue);

        // 묶음은 서술 연산으로 바꾼다(InstancedStruct 형 바꾸기·비우기는 NotInstanced).
        auto setType = PathSetInstancedType(objects, access, handle, value,
                                            TypeIdOf<InstancedPoint>(), &failure);
        CHECK(!setType && setType.Error() == ErrorCode::TypeMismatch);
        CHECK(failure.reason == PropertyPathError::NotInstanced);
        auto cleared = PathClearInstanced(objects, access, handle, value, &failure);
        CHECK(!cleared && cleared.Error() == ErrorCode::TypeMismatch);
        CHECK(failure.reason == PropertyPathError::NotInstanced);

        // 빈 묶음(spare)의 멤버 단계: 문자열 해석과 id 경로 모두 NotFound(InstancedEmpty).
        PropertyPathBuffer unresolved;
        CHECK(!ParsePropertyPath(objects, access, handle, "spare.Count", unresolved, &failure));
        CHECK(failure.reason == PropertyPathError::InstancedEmpty);
        const PathStep spareCount[] = {{FieldOf<PropertyBagHolder>("spare")}, {CountId}};
        auto empty = PathWrite(objects, access, handle, PropertyPath{spareCount},
                               BagI32(allocator, 1), nullptr, &failure);
        CHECK(!empty && empty.Error() == ErrorCode::NotFound);
        CHECK(failure.reason == PropertyPathError::InstancedEmpty);
        auto spareType = PathReadInstancedType(objects, access, handle,
                                               PropertyPath{Span<const PathStep>(spareCount, 1)});
        REQUIRE(spareType);
        CHECK(!spareType.Value().IsValid());

        // 서술에 없는 멤버 id는 UnknownField다.
        const PathStep unknown[] = {{FieldOf<PropertyBagHolder>("value")}, {JunkId}};
        auto missing = PathWrite(objects, access, handle, PropertyPath{unknown},
                                 BagI32(allocator, 1), nullptr, &failure);
        CHECK(!missing && missing.Error() == ErrorCode::NotFound);
        CHECK(failure.reason == PropertyPathError::UnknownField);

        // Array 원소: 값 없는 삽입은 빈 묶음, 값을 주면 AggregateValue, removed를 주면
        // InvalidArgument(AggregateValue).
        const PropertyPathBuffer first = ParseBagPath(objects, handle, "list[0]");
        REQUIRE(PathInsertElement(objects, access, handle, first.View(), nullptr));
        FieldValue given = BagI32(allocator, 1);
        auto withValue = PathInsertElement(objects, access, handle, first.View(), &given, &failure);
        CHECK(!withValue && withValue.Error() == ErrorCode::Unsupported);
        CHECK(failure.reason == PropertyPathError::AggregateValue);
        FieldValue removed(allocator);
        auto capture = PathRemoveElement(objects, access, handle, first.View(), &removed, &failure);
        CHECK(!capture && capture.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.reason == PropertyPathError::AggregateValue);
        WithBagHolder(objects, handle, [](PropertyBagHolder& held) noexcept {
            REQUIRE(held.list.Size() == 1);
            CHECK(held.list[0].IsEmpty());
        });

        REQUIRE(PathRemoveElement(objects, access, handle, first.View(), nullptr));
        WithBagHolder(objects, handle,
                      [](PropertyBagHolder& held) noexcept { CHECK(held.list.IsEmpty()); });
        holder.Reset();
        REQUIRE(objects.Shutdown(access));
    }

    CHECK(ShutdownPathTypes(types));
}

// 서술 읽기·바꾸기: 같은 id의 값을 옮기고(수끼리 변환), 옮기지 못한 id는 skipped(바꾼다)이며,
// 서술 0개는 비우기다. 실패하면 대상과 skipped는 그대로다.
TEST(PropertyBagPath_DescsReadSetAndSkipped) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterPathFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x504250, 3});
        RootRef<PropertyBagHolder> holder = NewBagHolder(objects);
        const ObjectHandle handle = holder.Handle();
        const ObjectAccessContext& access = objects.OwnerAccess();
        const PathStep valueStep[] = {{FieldOf<PropertyBagHolder>("value")}};
        const PropertyPath value{valueStep};

        // 빈 묶음의 서술은 0개다(out의 옛 내용은 버린다).
        Array<PropertyBagPropertyDesc> read(allocator);
        PushPathDesc(read, PathDesc(allocator, JunkId, "Junk", Type::Bool));
        REQUIRE(PathReadPropertyBagDescs(objects, access, handle, value, read));
        CHECK(read.IsEmpty());

        const auto descs = MemberDescs(allocator);
        REQUIRE(PathSetPropertyBagDescs(objects, access, handle, value, descs.View()));
        const PropertyPathBuffer count = ParseBagPath(objects, handle, "value.Count");
        const PropertyPathBuffer label = ParseBagPath(objects, handle, "value.Label");
        REQUIRE(PathWrite(objects, access, handle, count.View(), BagI32(allocator, 5)));
        REQUIRE(PathWrite(objects, access, handle, label.View(), BagText(allocator, "x")));
        REQUIRE(PathReadPropertyBagDescs(objects, access, handle, value, read));
        REQUIRE(read.Size() == 3);
        CHECK(read[0].id == CountId && read[0].name.View() == StringView("Count"));
        CHECK(read[1].id == LabelId && read[1].valueType == Type::String);
        CHECK(read[2].id == SpeedsId && read[2].container == PropertyBagContainerType::Array);

        // Count는 Float64로(수 변환), Label은 같은 id의 Int32로(옮길 수 없음), Flag는 새 서술.
        Array<PropertyBagPropertyDesc> next(allocator);
        PushPathDesc(next, PathDesc(allocator, CountId, "Count", Type::Float64));
        PushPathDesc(next, PathDesc(allocator, LabelId, "Label", Type::Int32));
        PushPathDesc(next, PathDesc(allocator, FlagId, "Flag", Type::Bool));
        Array<Guid> skipped(allocator);
        REQUIRE(skipped.TryPushBack(JunkId));
        REQUIRE(PathSetPropertyBagDescs(objects, access, handle, value, next.View(), &skipped));
        REQUIRE(skipped.Size() == 1);
        CHECK(skipped[0] == LabelId);
        WithBagHolder(objects, handle, [](PropertyBagHolder& held) noexcept {
            auto converted = held.value.GetFloat64("Count");
            REQUIRE(converted);
            CHECK(converted.Value() == 5.0);
            auto relabeled = held.value.GetInt64("Label");
            REQUIRE(relabeled);
            CHECK(relabeled.Value() == 0);
            CHECK(held.value.FindDescById(SpeedsId) == nullptr);
        });

        // 실패(같은 id 두 서술)하면 대상과 skipped는 그대로다.
        Array<PropertyBagPropertyDesc> twice(allocator);
        PushPathDesc(twice, PathDesc(allocator, FlagId, "A", Type::Bool));
        PushPathDesc(twice, PathDesc(allocator, FlagId, "B", Type::Bool));
        PropertyPathFailure failure;
        auto duplicate = PathSetPropertyBagDescs(objects, access, handle, value, twice.View(),
                                                 &skipped, &failure);
        CHECK(!duplicate && duplicate.Error() == ErrorCode::AlreadyExists);
        CHECK(failure.reason == PropertyPathError::InvalidValue);
        CHECK(skipped.Size() == 1 && skipped[0] == LabelId);
        REQUIRE(PathReadPropertyBagDescs(objects, access, handle, value, read));
        CHECK(read.Size() == 3 && read[2].id == FlagId);

        // 대상 타입 미등록은 NotFound(InvalidValue)다.
        const auto unknown =
            SingleDesc(allocator, RangeId, "Range", Type::Struct, TypeId{0x504250, 77});
        auto unregistered = PathSetPropertyBagDescs(objects, access, handle, value, unknown.View(),
                                                    nullptr, &failure);
        CHECK(!unregistered && unregistered.Error() == ErrorCode::NotFound);
        CHECK(failure.reason == PropertyPathError::InvalidValue);

        // 서술 0개는 비우기다(skipped는 빈 목록으로 바뀐다).
        REQUIRE(PathSetPropertyBagDescs(objects, access, handle, value, {}, &skipped));
        CHECK(skipped.IsEmpty());
        REQUIRE(PathReadPropertyBagDescs(objects, access, handle, value, read));
        CHECK(read.IsEmpty());
        WithBagHolder(objects, handle,
                      [](PropertyBagHolder& held) noexcept { CHECK(held.value.IsEmpty()); });
        holder.Reset();
        REQUIRE(objects.Shutdown(access));
    }

    CHECK(ShutdownPathTypes(types));
}

// 서술 연산의 끝 거부(묶음이 아님·Set 원소 없음)·ReadOnly·깊이 합(놓인 자리 위치 깊이 + 배치
// 깊이).
TEST(PropertyBagPath_DescsRejections) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterPathFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x504250, 4});
        RootRef<PropertyBagHolder> holder = NewBagHolder(objects);
        const ObjectHandle handle = holder.Handle();
        const ObjectAccessContext& access = objects.OwnerAccess();
        const auto descs = MemberDescs(allocator);
        PropertyPathFailure failure;

        const PropertyPathBuffer count = ParseBagPath(objects, handle, "host.count");
        auto notBag = PathSetPropertyBagDescs(objects, access, handle, count.View(), descs.View(),
                                              nullptr, &failure);
        CHECK(!notBag && notBag.Error() == ErrorCode::TypeMismatch);
        CHECK(failure.reason == PropertyPathError::NotPropertyBag);
        Array<PropertyBagPropertyDesc> read(allocator);
        auto readNotBag =
            PathReadPropertyBagDescs(objects, access, handle, count.View(), read, &failure);
        CHECK(!readNotBag && readNotBag.Error() == ErrorCode::TypeMismatch);
        CHECK(failure.reason == PropertyPathError::NotPropertyBag);
        // 배열 통째(원소가 아닌 끝)도 묶음 값이 아니다.
        const PathStep listStep[] = {{FieldOf<PropertyBagHolder>("list")}};
        auto wholeList = PathSetPropertyBagDescs(objects, access, handle, PropertyPath{listStep},
                                                 descs.View(), nullptr, &failure);
        CHECK(!wholeList && wholeList.Error() == ErrorCode::TypeMismatch);
        CHECK(failure.reason == PropertyPathError::NotPropertyBag);

        const PathStep lockedStep[] = {{FieldOf<PropertyBagHolder>("locked")}};
        auto locked = PathSetPropertyBagDescs(objects, access, handle, PropertyPath{lockedStep},
                                              descs.View(), nullptr, &failure);
        CHECK(!locked && locked.Error() == ErrorCode::Unsupported);
        CHECK(failure.reason == PropertyPathError::ReadOnly);
        REQUIRE(PathReadPropertyBagDescs(objects, access, handle, PropertyPath{lockedStep}, read));
        CHECK(read.IsEmpty());

        // 배치 깊이 = 멤버 struct 깊이 + 1: Depth15 멤버(배치 16)는 위치 0에 놓이고 위치 1
        // (host.bag)에는 넘친다.
        const auto deep =
            SingleDesc(allocator, DeepId, "Deep", Type::Struct, TypeIdOf<InstancedDepth15>());
        const PathStep valueStep[] = {{FieldOf<PropertyBagHolder>("value")}};
        REQUIRE(
            PathSetPropertyBagDescs(objects, access, handle, PropertyPath{valueStep}, deep.View()));
        const PropertyPathBuffer hostBag = ParseBagPath(objects, handle, "host.bag");
        auto tooDeep = PathSetPropertyBagDescs(objects, access, handle, hostBag.View(), deep.View(),
                                               nullptr, &failure);
        CHECK(!tooDeep && tooDeep.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.reason == PropertyPathError::InvalidValue);
        WithBagHolder(objects, handle, [](PropertyBagHolder& held) noexcept {
            CHECK(held.host.bag.IsEmpty());
            CHECK(held.locked.IsEmpty());
            CHECK(held.value.FindDescById(DeepId) != nullptr);
        });

        holder.Reset();
        REQUIRE(objects.Shutdown(access));
    }

    CHECK(ShutdownPathTypes(types));
}

// 묶음의 weak Object 멤버 쓰기는 경로 쓰기 규칙대로 대상을 본다: 서술 대상 클래스의 객체는 받고,
// 다른 클래스는 거부하며, 파괴된 대상도 거부한다. null은 받는다.
TEST(PropertyBagPath_WeakMemberWriteChecksTarget) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterPathFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x504250, 5});
        RootRef<PropertyBagHolder> holder = NewBagHolder(objects);
        RootRef<PropertyBagHolder> other = NewBagHolder(objects);
        RootRef<InstancedHolder> stranger = New(objects);
        const ObjectHandle handle = holder.Handle();
        const ObjectAccessContext& access = objects.OwnerAccess();
        const auto descs =
            SingleDesc(allocator, TargetId, "Target", Type::Object, TypeIdOf<PropertyBagHolder>());
        const PathStep valueStep[] = {{FieldOf<PropertyBagHolder>("value")}};
        REQUIRE(PathSetPropertyBagDescs(objects, access, handle, PropertyPath{valueStep},
                                        descs.View()));
        const PropertyPathBuffer target = ParseBagPath(objects, handle, "value.target");
        REQUIRE(
            PathWrite(objects, access, handle, target.View(), BagWeak(allocator, other.Handle())));
        FieldValue read(allocator);
        REQUIRE(PathRead(objects, access, handle, target.View(), read));
        CHECK(read.kind == ValueKind::WeakObjectReference && read.reference == other.Handle());

        PropertyPathFailure failure;
        auto wrongClass = PathWrite(objects, access, handle, target.View(),
                                    BagWeak(allocator, stranger.Handle()), nullptr, &failure);
        CHECK(!wrongClass && wrongClass.Error() == ErrorCode::TypeMismatch);
        CHECK(failure.reason == PropertyPathError::InvalidValue);

        const ObjectHandle gone = other.Handle();
        other.Reset();
        REQUIRE(objects.RequestDestroy(access, gone));
        auto destroyed = PathWrite(objects, access, handle, target.View(), BagWeak(allocator, gone),
                                   nullptr, &failure);
        CHECK(!destroyed && destroyed.Error() == ErrorCode::Destroyed);
        CHECK(failure.reason == PropertyPathError::None);
        REQUIRE(
            PathWrite(objects, access, handle, target.View(), BagWeak(allocator, ObjectHandle{})));
        WithBagHolder(objects, handle, [&allocator](PropertyBagHolder& held) noexcept {
            FieldValue stored(allocator);
            REQUIRE(held.value.GetValue("Target", stored));
            CHECK(stored.reference.IsNull());
        });

        holder.Reset();
        stranger.Reset();
        REQUIRE(objects.Shutdown(access));
    }

    CHECK(ShutdownPathTypes(types));
}

// bagText 뒤에 suffix를 붙인 문자열 경로다.
PropertyPathBuffer ParseBagMember(ObjectRegistry& objects, ObjectHandle holder, StringView bagText,
                                  StringView suffix) noexcept {
    SystemAllocator scratch;
    String text(scratch);
    if (!text.TryAssign(bagText) || !text.TryAppend(suffix)) {
        platform::Fatal("PropertyBag path test path text allocation failed");
    }

    return ParseBagPath(objects, holder, text.View());
}

// ReadBagI32가 읽지 못했을 때 돌려주는 값이다(그때 CHECK가 실패한다).
constexpr int64 UnreadableBagValue = -1;

// path의 Int32 값이다.
int64 ReadBagI32(ObjectRegistry& objects, ObjectHandle holder, PropertyPath path) noexcept {
    SystemAllocator scratch;
    FieldValue read(scratch);
    const bool readable =
        static_cast<bool>(PathRead(objects, objects.OwnerAccess(), holder, path, read));
    CHECK(readable && read.kind == ValueKind::Int32);
    return readable ? read.signedInteger : UnreadableBagValue;
}

// 자리 bagText의 묶음에 Range(ValidRange)·Ranges(Array<ValidRange>) 서술을 주고 hook struct 안
// 멤버를 쓴다: low > high는 상자 경로에서 거부되고(InvalidArgument(StructValidation)) 값은
// 그대로다. 묶음 Array 멤버의 원소(ErasedArray 상자의 validateTree)도 같다. 마지막으로 서술
// 바꾸기가 만든 기본값(ValidNonEmpty count 0 — hook을 어김)이 거부되고 서술은 그대로다.
void CheckHookMembersAt(ObjectRegistry& objects, ObjectHandle handle, StringView bagText) noexcept {
    SystemAllocator scratch;
    const ObjectAccessContext& access = objects.OwnerAccess();
    const PropertyPathBuffer bag = ParseBagPath(objects, handle, bagText);
    Array<PropertyBagPropertyDesc> descs(scratch);
    PushPathDesc(descs, PathDesc(scratch, RangeId, "Range", Type::Struct, TypeIdOf<ValidRange>()));
    PushPathDesc(descs, PathDesc(scratch, SpeedsId, "Ranges", Type::Struct, TypeIdOf<ValidRange>(),
                                 PropertyBagContainerType::Array));
    REQUIRE(PathSetPropertyBagDescs(objects, access, handle, bag.View(), descs.View()));

    const PropertyPathBuffer high = ParseBagMember(objects, handle, bagText, ".Range.high");
    REQUIRE(PathWrite(objects, access, handle, high.View(), BagI32(scratch, 9)));
    const PropertyPathBuffer low = ParseBagMember(objects, handle, bagText, ".Range.low");
    PropertyPathFailure failure;
    auto inverted =
        PathWrite(objects, access, handle, low.View(), BagI32(scratch, 10), nullptr, &failure);
    CHECK(!inverted && inverted.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.reason == PropertyPathError::StructValidation);
    CHECK(ReadBagI32(objects, handle, low.View()) == 0);
    REQUIRE(PathWrite(objects, access, handle, low.View(), BagI32(scratch, 3)));
    CHECK(ReadBagI32(objects, handle, low.View()) == 3);

    const PropertyPathBuffer element = ParseBagMember(objects, handle, bagText, ".Ranges[0]");
    REQUIRE(PathInsertElement(objects, access, handle, element.View(), nullptr));
    const PropertyPathBuffer elementHigh =
        ParseBagMember(objects, handle, bagText, ".Ranges[0].high");
    REQUIRE(PathWrite(objects, access, handle, elementHigh.View(), BagI32(scratch, 5)));
    const PropertyPathBuffer elementLow =
        ParseBagMember(objects, handle, bagText, ".Ranges[0].low");
    auto elementInverted = PathWrite(objects, access, handle, elementLow.View(), BagI32(scratch, 6),
                                     nullptr, &failure);
    CHECK(!elementInverted && elementInverted.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.reason == PropertyPathError::StructValidation);
    CHECK(ReadBagI32(objects, handle, elementLow.View()) == 0);
    REQUIRE(PathWrite(objects, access, handle, elementLow.View(), BagI32(scratch, 2)));
    CHECK(ReadBagI32(objects, handle, elementLow.View()) == 2);

    const auto empty =
        SingleDesc(scratch, EmptyId, "Empty", Type::Struct, TypeIdOf<ValidNonEmpty>());
    auto invalidDefault = PathSetPropertyBagDescs(objects, access, handle, bag.View(), empty.View(),
                                                  nullptr, &failure);
    CHECK(!invalidDefault && invalidDefault.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.reason == PropertyPathError::StructValidation);
    Array<PropertyBagPropertyDesc> kept(scratch);
    REQUIRE(PathReadPropertyBagDescs(objects, access, handle, bag.View(), kept));
    REQUIRE(kept.Size() == 2);
    CHECK(kept[0].id == RangeId && kept[1].id == SpeedsId);
    CHECK(ReadBagI32(objects, handle, low.View()) == 3);
}

// 묶음 멤버 struct의 검증 hook: 모든 자리(필드·Array 원소·정적 배열 원소·Map 값 — 저장소 경계 뒤
// hook이라 실행기가 상자 단위를 경계로 당긴다)에서 hook struct 안 멤버 쓰기와 서술 바꾸기가 만든
// 기본값이 상자 경로에서 거부되고 값은 그대로다.
TEST(PropertyBagPath_HookStructMembersAreValidated) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterPathFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x504250, 6});
        RootRef<PropertyBagHolder> holder = NewBagHolder(objects);
        const ObjectHandle handle = holder.Handle();
        const ObjectAccessContext& access = objects.OwnerAccess();
        const PropertyPathBuffer listFirst = ParseBagPath(objects, handle, "list[0]");
        REQUIRE(PathInsertElement(objects, access, handle, listFirst.View(), nullptr));
        const PropertyPathBuffer tableKey = ParseBagPath(objects, handle, "table[3]");
        REQUIRE(PathInsertKey(objects, access, handle, tableKey.View()));

        CheckHookMembersAt(objects, handle, "value");
        CheckHookMembersAt(objects, handle, "list[0]");
        CheckHookMembersAt(objects, handle, "fixed[1]");
        CheckHookMembersAt(objects, handle, "table[3]");
        CheckHookMembersAt(objects, handle, "host.bag");
        WithBagHolder(objects, handle, [](PropertyBagHolder& held) noexcept {
            auto stored = held.table.Find(3u)->GetStruct("Range", TypeIdOf<ValidRange>());
            REQUIRE(stored);
            const auto& kept = *static_cast<const ValidRange*>(stored.Value());
            CHECK(kept.low == 3 && kept.high == 9);
            CHECK(held.fixed[0].IsEmpty());
        });

        holder.Reset();
        REQUIRE(objects.Shutdown(access));
    }

    CHECK(ShutdownPathTypes(types));
}

// 서술 연산의 원소 자리: 없는 Map 키는 NotFound(KeyNotFound), 범위 밖 index는
// InvalidArgument(IndexOutOfRange)이고, 원소·Map 값 자리의 서술 읽기는 그 묶음의 서술이다.
// ReadOnly 묶음의 멤버 쓰기는 유효 플래그가 내용 단계를 지나 전파되어 Unsupported(ReadOnly)다.
TEST(PropertyBagPath_ElementPositionsAndReadOnlyMembers) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterPathFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x504250, 8});
        RootRef<PropertyBagHolder> holder = NewBagHolder(objects);
        const ObjectHandle handle = holder.Handle();
        const ObjectAccessContext& access = objects.OwnerAccess();
        const auto descs = MemberDescs(allocator);
        PropertyPathFailure failure;

        const PropertyPathBuffer missingKey = ParseBagPath(objects, handle, "table[9]");
        auto noKey = PathSetPropertyBagDescs(objects, access, handle, missingKey.View(),
                                             descs.View(), nullptr, &failure);
        CHECK(!noKey && noKey.Error() == ErrorCode::NotFound);
        CHECK(failure.reason == PropertyPathError::KeyNotFound);
        const PropertyPathBuffer pastList = ParseBagPath(objects, handle, "list[5]");
        auto noElement = PathSetPropertyBagDescs(objects, access, handle, pastList.View(),
                                                 descs.View(), nullptr, &failure);
        CHECK(!noElement && noElement.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.reason == PropertyPathError::IndexOutOfRange);
        const PathStep pastFixed[] = {
            {FieldOf<PropertyBagHolder>("fixed"), 2, PathSelector::Index}};
        Array<PropertyBagPropertyDesc> read(allocator);
        auto noFixed = PathReadPropertyBagDescs(objects, access, handle, PropertyPath{pastFixed},
                                                read, &failure);
        CHECK(!noFixed && noFixed.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.reason == PropertyPathError::IndexOutOfRange);

        const PropertyPathBuffer listFirst = ParseBagPath(objects, handle, "list[0]");
        REQUIRE(PathInsertElement(objects, access, handle, listFirst.View(), nullptr));
        const PropertyPathBuffer tableKey = ParseBagPath(objects, handle, "table[3]");
        REQUIRE(PathInsertKey(objects, access, handle, tableKey.View()));
        REQUIRE(PathSetPropertyBagDescs(objects, access, handle, listFirst.View(), descs.View()));
        REQUIRE(PathSetPropertyBagDescs(objects, access, handle, tableKey.View(),
                                        SingleDesc(allocator, FlagId, "Flag", Type::Bool).View()));
        REQUIRE(PathReadPropertyBagDescs(objects, access, handle, listFirst.View(), read));
        REQUIRE(read.Size() == 3);
        CHECK(read[0].id == CountId && read[2].id == SpeedsId &&
              read[2].container == PropertyBagContainerType::Array);
        REQUIRE(PathReadPropertyBagDescs(objects, access, handle, tableKey.View(), read));
        REQUIRE(read.Size() == 1);
        CHECK(read[0].id == FlagId && read[0].name.View() == StringView("Flag") &&
              read[0].valueType == Type::Bool);

        // ReadOnly 묶음은 C++로 서술을 주고 경로로 멤버를 쓴다.
        WithBagHolder(objects, handle, [&](PropertyBagHolder& held) noexcept {
            REQUIRE(held.locked.AddProperties(types, allocator, descs.View()));
        });
        const PropertyPathBuffer lockedCount = ParseBagPath(objects, handle, "locked.Count");
        auto lockedWrite = PathWrite(objects, access, handle, lockedCount.View(),
                                     BagI32(allocator, 7), nullptr, &failure);
        CHECK(!lockedWrite && lockedWrite.Error() == ErrorCode::Unsupported);
        CHECK(failure.reason == PropertyPathError::ReadOnly);
        CHECK(ReadBagI32(objects, handle, lockedCount.View()) == 0);

        holder.Reset();
        REQUIRE(objects.Shutdown(access));
    }

    CHECK(ShutdownPathTypes(types));
}

// 배치 등록은 생성 스레드 전용이다: 다른 스레드의 서술 바꾸기는 새 배치면 WrongThread(InvalidValue)
// 이고, 생성 스레드가 같은 서술의 배치를 먼저 등록하면 된다(struct 값 시작 위치 — Registry 소유
// 스레드와 무관한 시작 위치로 TypeRegistry 스레드 규칙만 본다). 빈 서술 목록은 다른 스레드에서도
// 된다.
TEST(PropertyBagPath_OffThreadNewLayoutIsWrongThread) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterPathFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x504250, 7});
        auto lease = types.AcquireValueType(TypeIdOf<PropertyBagHost>(), TypeKind::Struct);
        REQUIRE(lease);
        PropertyBagHost host;
        const PathTarget target =
            PathTarget::Value(lease.Value(), lease.Value().Struct(), &host, allocator);
        const PathStep bagStep[] = {{FieldOf<PropertyBagHost>("bag")}};
        const auto descs = MemberDescs(allocator);
        const OffThreadBagWrite refused =
            SetDescsOffThread(objects, target, PropertyPath{bagStep}, descs.View());
        CHECK(refused.error == ErrorCode::WrongThread);
        CHECK(refused.reason == PropertyPathError::InvalidValue);
        CHECK(host.bag.IsEmpty());

        auto registered = types.PropertyBags().Acquire(descs.View());
        REQUIRE(registered);
        const OffThreadBagWrite accepted =
            SetDescsOffThread(objects, target, PropertyPath{bagStep}, descs.View());
        CHECK(accepted.error == ErrorCode::None);
        CHECK(!host.bag.IsEmpty() && host.bag.Descs().Size() == 3);
        // 빈 서술 목록(비우기 — 클래스 기본값 되돌리기 ClearPropertyBag, B9n4a)은 새 배치가
        // 필요 없어 다른 스레드에서도 된다.
        const OffThreadBagWrite cleared = SetDescsOffThread(objects, target, PropertyPath{bagStep},
                                                            Span<const PropertyBagPropertyDesc>());
        CHECK(cleared.error == ErrorCode::None);
        CHECK(host.bag.IsEmpty());
        host.bag.Reset();
        registered.Value().Reset();
        lease.Value().Reset();
        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
    }

    CHECK(ShutdownPathTypes(types));
}

} // namespace property_bag_path_tests_file
