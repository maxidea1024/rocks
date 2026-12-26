#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/PathFixture.generated.h>
#include <ReflectionTestFixtures/ValueLocationFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ValueLocation.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

// 값 자리 풀기 시험이다(Object/ValueLocation.h — Docs/Design/StateTree/07-PropertyBinding.ko.md
// 7.2·7.10절, fixture ReflectionTestFixtures/ValueLocationFixture.h): 멤버·중첩 struct·정적 배열·
// Array<E> 원소(범위 밖 miss)·InstancedStruct(파생 형식 받음 — base offset이 0이 아닌 파생
// 포함·형식 다름 miss·빈 값 miss·담을 수 없는 형식·struct가 아닌 형식)·bit 멤버 읽기·쓰기, 실패
// 사유(UnknownField·NoPathAccess·NotArray·NotKeyed·NotStruct·TooDeep·
// IndexOutOfRange·InstancedEmpty·StaticTypeMismatch·Syntax, root가 struct 아님, instancedTypes 길이
// 다름), 끝 값 정보(종류·형식·원소·플래그·CanCopy·값 연산 표), 빈 경로 통째, InstancedStruct 단계
// lease.
using namespace rocks;
namespace value_location_tests_file {

using reflection_fixture::LocationBoostedLeaf;
using reflection_fixture::LocationLeaf;
using reflection_fixture::LocationLinked;
using reflection_fixture::LocationOther;
using reflection_fixture::LocationRoot;
using reflection_fixture::LocationShiftedLeaf;
using reflection_fixture::PathOwner;

namespace {

template <class T>
Guid FieldOf(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    platform::Fatal("fixture field missing");
}

PathStep Member(Guid id) noexcept {
    return PathStep{id};
}

PathStep Element(Guid id, uint32 index) noexcept {
    return PathStep{id, index, PathSelector::Index};
}

template <usize N>
PropertyPath PathOf(const PathStep (&steps)[N]) noexcept {
    return PropertyPath{Span<const PathStep>(steps, N)};
}

constexpr uint32 Flag(FieldFlags flag) noexcept {
    return static_cast<uint32>(flag);
}

// fixture 모듈 형식을 등록하고 struct lease를 연다.
struct Fixture {
    SystemAllocator allocator;
    TypeRegistry types{allocator};
    ModuleRegistration registration{types, allocator};
    TypeLease root;
    TypeLease leaf;

    // 실패하면 false다 — 시험은 REQUIRE(fixture.Start())로 멈춘다.
    bool Start() noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration)) {
            return false;
        }

        auto rootLease = types.AcquireStructByNative(NativeTypeKey<LocationRoot>());
        auto leafLease = types.AcquireStructByNative(NativeTypeKey<LocationLeaf>());
        if (!rootLease || !leafLease) {
            return false;
        }

        root = Move(rootLease.Value());
        leaf = Move(leafLease.Value());
        return true;
    }

    // lease를 모두 놓은 뒤 등록을 푼다.
    void Finish() noexcept {
        root.Reset();
        leaf.Reset();
        CHECK(registration.Unregister());
    }
};

Guid Input() noexcept {
    return FieldOf<LocationRoot>("input");
}

Guid OptionalInput() noexcept {
    return FieldOf<LocationRoot>("optionalInput");
}

Guid Output() noexcept {
    return FieldOf<LocationRoot>("output");
}

Guid Context() noexcept {
    return FieldOf<LocationRoot>("context");
}

Guid Nested() noexcept {
    return FieldOf<LocationRoot>("nested");
}

Guid Fixed() noexcept {
    return FieldOf<LocationRoot>("fixed");
}

Guid Leaves() noexcept {
    return FieldOf<LocationRoot>("leaves");
}

Guid Counts() noexcept {
    return FieldOf<LocationRoot>("counts");
}

Guid Payload() noexcept {
    return FieldOf<LocationRoot>("payload");
}

Guid Payloads() noexcept {
    return FieldOf<LocationRoot>("payloads");
}

Guid Maybe() noexcept {
    return FieldOf<LocationRoot>("maybe");
}

Guid Table() noexcept {
    return FieldOf<LocationRoot>("table");
}

Guid Marks() noexcept {
    return FieldOf<LocationRoot>("marks");
}

Guid Linked() noexcept {
    return FieldOf<LocationRoot>("linked");
}

Guid Watcher() noexcept {
    return FieldOf<LocationRoot>("watcher");
}

Guid Links() noexcept {
    return FieldOf<LocationRoot>("links");
}

Guid RootFlag() noexcept {
    return FieldOf<LocationRoot>("flag");
}

Guid Amount() noexcept {
    return FieldOf<LocationLeaf>("amount");
}

Guid Speed() noexcept {
    return FieldOf<LocationLeaf>("speed");
}

Guid Ready() noexcept {
    return FieldOf<LocationLeaf>("ready");
}

Guid Boost() noexcept {
    return FieldOf<LocationBoostedLeaf>("boost");
}

Guid Other() noexcept {
    return FieldOf<LocationOther>("other");
}

Guid Count() noexcept {
    return FieldOf<LocationLinked>("count");
}

// 풀기 실패의 오류 코드·사유·단계 번호다.
struct Failure {
    ErrorCode code = ErrorCode::None;
    PropertyPathError reason = PropertyPathError::None;
    usize step = 0;
};

Failure Fails(Fixture& fixture, const TypeLease& root, PropertyPath path,
              Span<const TypeId> instancedTypes = {}) noexcept {
    ValueLocation location;
    PropertyPathFailure failure;
    auto resolved =
        ResolveValueLocation(fixture.types, root, path, instancedTypes, location, &failure);
    CHECK(!resolved);
    if (resolved) {
        return Failure{};
    }

    CHECK(location.Steps().Size() == 0);
    return Failure{resolved.Error(), failure.reason, failure.step};
}

bool Same(const Failure& failure, ErrorCode code, PropertyPathError reason, usize step) noexcept {
    return failure.code == code && failure.reason == reason && failure.step == step;
}

} // namespace

// 단일 멤버와 중첩 struct 멤버: 단계 목록이 실제 멤버 주소를 주고, 끝 값의 종류·형식·플래그(첫
// 멤버 자기 플래그와 전파된 유효 플래그)·값 연산 표가 맞는다.
TEST(ValueLocation_MembersAndNestedStructs) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    LocationRoot value(fixture.allocator);

    ValueLocation input;
    const PathStep inputPath[] = {Member(Input())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(inputPath), {}, input));
    CHECK(input.Kind() == ValueKind::Int32 && !input.IsWholeValue() && !input.IsBit());
    CHECK(input.Steps().Size() == 1);
    CHECK(ResolveValueSteps(input.Steps(), &value) == &value.input);
    CHECK(input.RootFieldFlags() == Flag(FieldFlags::BindInput));
    CHECK(input.Flags() == Flag(FieldFlags::BindInput));
    REQUIRE(input.Ops() != nullptr);
    CHECK(input.Ops()->size == sizeof(int32) && input.CanCopy());

    ValueLocation amount;
    const PathStep amountPath[] = {Member(Nested()), Member(Amount())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(amountPath), {}, amount));
    CHECK(amount.Steps().Size() == 2);
    CHECK(ResolveValueSteps(amount.Steps(), &value) == &value.nested.amount);
    // ReadOnly는 안쪽으로 전파되고 첫 단계 자기 플래그는 바깥 멤버의 것이다.
    CHECK(amount.RootFieldFlags() == Flag(FieldFlags::ReadOnly));
    CHECK(HasFlag(amount.Flags(), FieldFlags::ReadOnly));

    ValueLocation context;
    const PathStep contextPath[] = {Member(Context())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(contextPath), {}, context));
    CHECK(context.Kind() == ValueKind::Struct);
    CHECK(context.TargetType() == GeneratedType<LocationLeaf>::Id());
    CHECK(context.RootFieldFlags() == Flag(FieldFlags::BindContext));
    CHECK(ResolveValueSteps(context.Steps(), &value) == &value.context);
    REQUIRE(context.Ops() != nullptr);
    CHECK(context.Ops()->size == sizeof(LocationLeaf) && context.CanCopy());

    // 값 연산 표로 끝 값을 복사한다.
    value.context.amount = 7;
    LocationLeaf copied;
    REQUIRE(context.Ops()->copy(&copied, ResolveValueSteps(context.Steps(), &value),
                                fixture.allocator));
    CHECK(copied.amount == 7);

    ValueLocation output;
    const PathStep outputPath[] = {Member(Output())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(outputPath), {}, output));
    CHECK(output.Kind() == ValueKind::Float32);
    CHECK(output.RootFieldFlags() == Flag(FieldFlags::BindOutput));

    ValueLocation optional;
    const PathStep optionalPath[] = {Member(OptionalInput())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(optionalPath), {}, optional));
    CHECK(optional.RootFieldFlags() ==
          (Flag(FieldFlags::BindInput) | Flag(FieldFlags::BindOptional)));
    fixture.Finish();
}

// 정적 배열: 원소 단계의 범위는 풀 때 보고, 통째 값은 원소 기준 형식을 준다.
TEST(ValueLocation_StaticArrayElements) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    LocationRoot value(fixture.allocator);

    ValueLocation speed;
    const PathStep speedPath[] = {Element(Fixed(), 2), Member(Speed())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(speedPath), {}, speed));
    CHECK(speed.Steps().Size() == 3);
    CHECK(speed.Steps()[1].kind == ValueLocationStepKind::StaticElement);
    CHECK(ResolveValueSteps(speed.Steps(), &value) == &value.fixed[2].speed);
    CHECK(speed.Kind() == ValueKind::Float32);

    const PathStep outside[] = {Element(Fixed(), 3)};
    CHECK(Same(Fails(fixture, fixture.root, PathOf(outside)), ErrorCode::InvalidArgument,
               PropertyPathError::IndexOutOfRange, 0));

    ValueLocation whole;
    const PathStep wholePath[] = {Member(Fixed())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(wholePath), {}, whole));
    CHECK(whole.Kind() == ValueKind::StaticArray);
    CHECK(whole.ElementKind() == ValueKind::Struct);
    CHECK(whole.ElementTargetType() == GeneratedType<LocationLeaf>::Id());
    CHECK(whole.TargetType() == GeneratedType<LocationLeaf>::Id());
    CHECK(ResolveValueSteps(whole.Steps(), &value) == &value.fixed);
    CHECK(whole.CanCopy());
    fixture.Finish();
}

// Array<E>: 원소 범위는 실행 중에 보고 범위 밖은 nullptr와 ArrayIndexOutOfRange다.
TEST(ValueLocation_ArrayElementsCheckRangeAtRunTime) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    LocationRoot value(fixture.allocator);

    ValueLocation amount;
    const PathStep amountPath[] = {Element(Leaves(), 1), Member(Amount())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(amountPath), {}, amount));
    CHECK(amount.Steps()[1].kind == ValueLocationStepKind::ArrayElement);

    ValueLocationMiss miss;
    CHECK(ResolveValueSteps(amount.Steps(), &value, &miss) == nullptr);
    CHECK(miss.reason == ValueLocationMissReason::ArrayIndexOutOfRange && miss.step == 1);
    REQUIRE(value.leaves.TryPushBack(LocationLeaf{}));
    CHECK(ResolveValueSteps(amount.Steps(), &value) == nullptr);
    REQUIRE(value.leaves.TryPushBack(LocationLeaf{}));
    CHECK(ResolveValueSteps(amount.Steps(), &value, &miss) == &value.leaves[1].amount);

    ValueLocation count;
    const PathStep countPath[] = {Element(Counts(), 0)};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(countPath), {}, count));
    CHECK(count.Kind() == ValueKind::Int32 && count.CanCopy());
    REQUIRE(value.counts.TryPushBack(5));
    CHECK(ResolveValueSteps(count.Steps(), &value) == &value.counts[0]);

    ValueLocation counts;
    const PathStep countsPath[] = {Member(Counts())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(countsPath), {}, counts));
    CHECK(counts.Kind() == ValueKind::Array && counts.ElementKind() == ValueKind::Int32);
    CHECK(counts.TargetType() == TypeId{} && counts.ElementTargetType() == TypeId{});
    fixture.Finish();
}

// InstancedStruct: 단계의 형식이나 그 파생을 담은 값이면 담긴 값의 멤버 주소, 비었거나 다른
// 형식이면 InstancedTypeMismatch다. 풀기는 그 형식 lease를 쥐어 준다.
TEST(ValueLocation_InstancedStructSteps) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    LocationRoot value(fixture.allocator);
    const TypeId leafId = GeneratedType<LocationLeaf>::Id();
    const TypeId boostedId = GeneratedType<LocationBoostedLeaf>::Id();
    const TypeId otherId = GeneratedType<LocationOther>::Id();

    ValueLocation amount;
    const PathStep amountPath[] = {Member(Payload()), Member(Amount())};
    const TypeId leafTypes[] = {leafId, TypeId{}};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(amountPath),
                                 Span<const TypeId>(leafTypes, 2), amount));
    CHECK(amount.Steps().Size() == 3);
    CHECK(amount.Steps()[1].kind == ValueLocationStepKind::Instanced);
    CHECK(amount.Steps()[1].instancedType == leafId);
    REQUIRE(amount.InstancedLeases().Size() == 1);
    CHECK(amount.InstancedLeases()[0].Id() == leafId);

    ValueLocationMiss miss;
    CHECK(ResolveValueSteps(amount.Steps(), &value, &miss) == nullptr);
    CHECK(miss.reason == ValueLocationMissReason::InstancedTypeMismatch && miss.step == 1);

    // 파생 형식을 담아도 받는다(UE IsChildOf).
    REQUIRE(value.payload.Emplace<LocationBoostedLeaf>(fixture.types, fixture.allocator));
    CHECK(ResolveValueSteps(amount.Steps(), &value) ==
          &value.payload.Get<LocationBoostedLeaf>()->amount);
    REQUIRE(value.payload.Emplace<LocationLeaf>(fixture.types, fixture.allocator));
    CHECK(ResolveValueSteps(amount.Steps(), &value) == &value.payload.Get<LocationLeaf>()->amount);

    // 파생 형식 단계에 기반 형식 값이 담기면 miss다.
    ValueLocation boost;
    const PathStep boostPath[] = {Member(Payload()), Member(Boost())};
    const TypeId boostedTypes[] = {boostedId, TypeId{}};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(boostPath),
                                 Span<const TypeId>(boostedTypes, 2), boost));
    CHECK(ResolveValueSteps(boost.Steps(), &value, &miss) == nullptr);
    CHECK(miss.reason == ValueLocationMissReason::InstancedTypeMismatch);
    REQUIRE(value.payload.Emplace<LocationBoostedLeaf>(fixture.types, fixture.allocator));
    CHECK(ResolveValueSteps(boost.Steps(), &value) ==
          &value.payload.Get<LocationBoostedLeaf>()->boost);

    // Base(LocationLeaf) 파생이 아닌 형식, 빈 형식, 형식 목록 없음.
    const PathStep otherPath[] = {Member(Payload()), Member(Other())};
    const TypeId otherTypes[] = {otherId, TypeId{}};
    CHECK(Same(Fails(fixture, fixture.root, PathOf(otherPath), Span<const TypeId>(otherTypes, 2)),
               ErrorCode::TypeMismatch, PropertyPathError::StaticTypeMismatch, 0));
    const TypeId emptyTypes[] = {TypeId{}, TypeId{}};
    CHECK(Same(Fails(fixture, fixture.root, PathOf(amountPath), Span<const TypeId>(emptyTypes, 2)),
               ErrorCode::NotFound, PropertyPathError::InstancedEmpty, 0));
    CHECK(Same(Fails(fixture, fixture.root, PathOf(amountPath)), ErrorCode::NotFound,
               PropertyPathError::InstancedEmpty, 0));
    // 등록되지 않은 형식이다.
    const TypeId unknownTypes[] = {TypeId{0x5641AE0000000000ull, 9}, TypeId{}};
    CHECK(Fails(fixture, fixture.root, PathOf(amountPath), Span<const TypeId>(unknownTypes, 2))
              .reason == PropertyPathError::NotStruct);
    // 등록됐지만 struct가 아닌 형식(클래스)이다.
    const TypeId classTypes[] = {GeneratedType<PathOwner>::Id(), TypeId{}};
    CHECK(Same(Fails(fixture, fixture.root, PathOf(amountPath), Span<const TypeId>(classTypes, 2)),
               ErrorCode::TypeMismatch, PropertyPathError::NotStruct, 0));
    // InstancedStruct에 담을 수 없는 struct(강한 참조)다.
    const PathStep linkedPath[] = {Element(Payloads(), 0), Member(Count())};
    const TypeId linkedTypes[] = {GeneratedType<LocationLinked>::Id(), TypeId{}};
    CHECK(Same(Fails(fixture, fixture.root, PathOf(linkedPath), Span<const TypeId>(linkedTypes, 2)),
               ErrorCode::TypeMismatch, PropertyPathError::StaticTypeMismatch, 0));

    // base가 offset 0이 아닌 파생(빈 비리플렉션 base 둘 뒤): base 하위 객체로 옮겨 멤버와 bit를
    // 찾는다.
    REQUIRE(value.payload.Emplace<LocationShiftedLeaf>(fixture.types, fixture.allocator));
    LocationShiftedLeaf* shifted = value.payload.Get<LocationShiftedLeaf>();
    REQUIRE(shifted != nullptr);
    LocationLeaf* shiftedBase = shifted;
    CHECK(static_cast<void*>(shiftedBase) != static_cast<void*>(shifted));
    CHECK(ResolveValueSteps(amount.Steps(), &value) == &shifted->amount);
    ValueLocation shiftedReady;
    const PathStep readyPath[] = {Member(Payload()), Member(Ready())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(readyPath),
                                 Span<const TypeId>(leafTypes, 2), shiftedReady));
    REQUIRE(shiftedReady.IsBit());
    void* readyHolder = ResolveValueSteps(shiftedReady.Steps(), &value);
    REQUIRE(readyHolder == shiftedBase);
    shiftedReady.WriteBit()(readyHolder, true);
    CHECK(shifted->ready == 1 && shifted->shift == 0);
    shiftedReady = ValueLocation();

    // InstancedStruct<> 원소 배열: 원소 단계 뒤 Instanced 단계.
    ValueLocation other;
    const PathStep elementPath[] = {Element(Payloads(), 0), Member(Other())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(elementPath),
                                 Span<const TypeId>(otherTypes, 2), other));
    CHECK(other.Steps().Size() == 4);
    REQUIRE(value.payloads.TryPushBack(InstancedStruct<>()));
    REQUIRE(value.payloads[0].Emplace<LocationOther>(fixture.types, fixture.allocator));
    CHECK(ResolveValueSteps(other.Steps(), &value) ==
          &value.payloads[0].Get<LocationOther>()->other);

    value.payload.Reset();
    value.payloads[0].Reset();
    amount = ValueLocation();
    boost = ValueLocation();
    other = ValueLocation();
    fixture.Finish();
}

// bit 멤버: 단계 목록은 bit를 담은 struct까지이고 ReadBit·WriteBit로 읽고 쓴다. 이웃 멤버는
// 그대로다.
TEST(ValueLocation_BitMembers) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    LocationRoot value(fixture.allocator);

    ValueLocation flag;
    const PathStep flagPath[] = {Member(RootFlag())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(flagPath), {}, flag));
    CHECK(flag.IsBit() && !flag.IsWholeValue() && flag.CanCopy());
    CHECK(flag.Kind() == ValueKind::Bool && flag.Ops() == nullptr);
    CHECK(flag.Steps().Size() == 0);
    void* holder = ResolveValueSteps(flag.Steps(), &value);
    CHECK(holder == &value);
    CHECK(!flag.ReadBit()(holder));
    flag.WriteBit()(holder, true);
    CHECK(value.flag == 1 && flag.ReadBit()(holder));

    ValueLocation ready;
    const PathStep readyPath[] = {Member(Context()), Member(Ready())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(readyPath), {}, ready));
    CHECK(ready.IsBit() && ready.Steps().Size() == 1);
    value.context.amount = 11;
    void* context = ResolveValueSteps(ready.Steps(), &value);
    CHECK(context == &value.context);
    ready.WriteBit()(context, true);
    CHECK(value.context.ready == 1 && value.context.amount == 11 && value.nested.ready == 0);

    // bit 멤버는 원소를 고르거나 안으로 내려갈 수 없다.
    const PathStep indexed[] = {Element(RootFlag(), 0)};
    CHECK(Same(Fails(fixture, fixture.root, PathOf(indexed)), ErrorCode::TypeMismatch,
               PropertyPathError::NotArray, 0));
    const PathStep inside[] = {Member(Context()), Member(Ready()), Member(Amount())};
    CHECK(Same(Fails(fixture, fixture.root, PathOf(inside)), ErrorCode::TypeMismatch,
               PropertyPathError::NotStruct, 2));
    fixture.Finish();
}

// 풀기 실패 사유와 단계 번호다.
TEST(ValueLocation_ResolveFailures) {
    Fixture fixture;
    REQUIRE(fixture.Start());

    const PathStep unknown[] = {Member(Guid{0x5641AE0000000000ull, 1})};
    CHECK(Same(Fails(fixture, fixture.root, PathOf(unknown)), ErrorCode::NotFound,
               PropertyPathError::UnknownField, 0));
    const PathStep unknownInner[] = {Member(Context()), Member(Input())};
    CHECK(Same(Fails(fixture, fixture.root, PathOf(unknownInner)), ErrorCode::NotFound,
               PropertyPathError::UnknownField, 1));

    const PathStep notArray[] = {Element(Input(), 0)};
    CHECK(Same(Fails(fixture, fixture.root, PathOf(notArray)), ErrorCode::TypeMismatch,
               PropertyPathError::NotArray, 0));
    const PathStep keyed[] = {PathStep{Table(), 0, PathSelector::Key}};
    CHECK(Same(Fails(fixture, fixture.root, PathOf(keyed)), ErrorCode::Unsupported,
               PropertyPathError::NotKeyed, 0));
    const PathStep indexedMember[] = {PathStep{Input(), 1, PathSelector::None}};
    CHECK(Same(Fails(fixture, fixture.root, PathOf(indexedMember)), ErrorCode::InvalidArgument,
               PropertyPathError::Syntax, 0));

    // struct·InstancedStruct가 아닌 값 안으로는 내려가지 않는다.
    const PathStep intoOptional[] = {Member(Maybe()), Member(Amount())};
    CHECK(Same(Fails(fixture, fixture.root, PathOf(intoOptional)), ErrorCode::TypeMismatch,
               PropertyPathError::NotStruct, 1));
    const PathStep intoMap[] = {Member(Table()), Member(Amount())};
    CHECK(Same(Fails(fixture, fixture.root, PathOf(intoMap)), ErrorCode::TypeMismatch,
               PropertyPathError::NotStruct, 1));
    const PathStep intoWeak[] = {Member(Watcher()), Member(Amount())};
    CHECK(Same(Fails(fixture, fixture.root, PathOf(intoWeak)), ErrorCode::TypeMismatch,
               PropertyPathError::NotStruct, 1));
    const PathStep intoArray[] = {Member(Leaves()), Member(Amount())};
    CHECK(Same(Fails(fixture, fixture.root, PathOf(intoArray)), ErrorCode::TypeMismatch,
               PropertyPathError::NotStruct, 1));
    const PathStep intoScalar[] = {Member(Input()), Member(Amount())};
    CHECK(Same(Fails(fixture, fixture.root, PathOf(intoScalar)), ErrorCode::TypeMismatch,
               PropertyPathError::NotStruct, 1));

    PathStep tooDeep[MaxPropertyPathSteps + 1];
    for (PathStep& step : tooDeep) {
        step = Member(Context());
    }

    CHECK(Same(Fails(fixture, fixture.root, PathOf(tooDeep)), ErrorCode::InvalidArgument,
               PropertyPathError::TooDeep, MaxPropertyPathSteps));

    const PathStep amountPath[] = {Member(Payload()), Member(Amount())};
    const TypeId oneType[] = {GeneratedType<LocationLeaf>::Id()};
    CHECK(Fails(fixture, fixture.root, PathOf(amountPath), Span<const TypeId>(oneType, 1)).code ==
          ErrorCode::InvalidArgument);

    // root가 struct가 아니다(클래스 lease).
    auto owner = fixture.types.Acquire(GeneratedType<PathOwner>::Id());
    REQUIRE(owner);
    const PathStep inputPath[] = {Member(Input())};
    CHECK(Same(Fails(fixture, owner.Value(), PathOf(inputPath)), ErrorCode::TypeMismatch,
               PropertyPathError::NotStruct, 0));
    owner.Value().Reset();
    fixture.Finish();
}

// 끝 값 정보: 복사할 수 없는 값(강한 참조를 담은 struct)은 풀기가 성공하고 CanCopy가 거짓이다. 그
// 안의 복사할 수 있는 멤버로는 내려간다. 빈 경로는 struct 통째다.
TEST(ValueLocation_EndValueInfo) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    LocationRoot value(fixture.allocator);

    ValueLocation linked;
    const PathStep linkedPath[] = {Member(Linked())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(linkedPath), {}, linked));
    CHECK(linked.Kind() == ValueKind::Struct && !linked.CanCopy() && linked.Ops() == nullptr);
    CHECK(linked.TargetType() == GeneratedType<LocationLinked>::Id());

    ValueLocation count;
    const PathStep countPath[] = {Member(Linked()), Member(Count())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(countPath), {}, count));
    CHECK(count.CanCopy());
    CHECK(ResolveValueSteps(count.Steps(), &value) == &value.linked.count);

    ValueLocation watcher;
    const PathStep watcherPath[] = {Member(Watcher())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(watcherPath), {}, watcher));
    CHECK(watcher.Kind() == ValueKind::WeakObjectReference && watcher.CanCopy());

    // InstancedStruct·Optional 통째 끝 값이다(안으로 내려가지 않으면 형식 목록이 필요 없다).
    ValueLocation payload;
    const PathStep payloadPath[] = {Member(Payload())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(payloadPath), {}, payload));
    CHECK(payload.Kind() == ValueKind::InstancedStruct && payload.CanCopy());
    CHECK(payload.TargetType() == GeneratedType<LocationLeaf>::Id());
    CHECK(payload.InstancedLeases().Size() == 0);
    ValueLocation maybe;
    const PathStep maybePath[] = {Member(Maybe())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(maybePath), {}, maybe));
    CHECK(maybe.Kind() == ValueKind::Optional && maybe.CanCopy());
    CHECK(ResolveValueSteps(maybe.Steps(), &value) == &value.maybe);

    // 빈 경로: 강한 참조를 담은 root는 복사할 수 없고 LocationLeaf root는 복사할 수 있다.
    ValueLocation wholeRoot;
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PropertyPath{}, {}, wholeRoot));
    CHECK(wholeRoot.IsWholeValue() && wholeRoot.Kind() == ValueKind::Struct);
    CHECK(wholeRoot.TargetType() == GeneratedType<LocationRoot>::Id());
    CHECK(!wholeRoot.CanCopy() && wholeRoot.Ops() == nullptr);
    CHECK(ResolveValueSteps(wholeRoot.Steps(), &value) == &value);

    ValueLocation wholeLeaf;
    REQUIRE(ResolveValueLocation(fixture.types, fixture.leaf, PropertyPath{}, {}, wholeLeaf));
    CHECK(wholeLeaf.IsWholeValue() && wholeLeaf.CanCopy());
    CHECK(wholeLeaf.TargetType() == GeneratedType<LocationLeaf>::Id());
    fixture.Finish();
}

// 컨테이너 통째 끝 값의 내부 형식·키·N, InstancedStruct 내용 함수와 Array 길이 함수다(7.2절 SR2b2).
TEST(ValueLocation_ContainerEndInfo) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    LocationRoot value(fixture.allocator);
    ValueLocation maybe;
    const PathStep maybePath[] = {Member(Maybe())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(maybePath), {}, maybe));
    CHECK(maybe.ElementKind() == ValueKind::Struct);
    CHECK(maybe.ElementTargetType() == GeneratedType<LocationLeaf>::Id());
    CHECK(maybe.TargetType() == TypeId{} && maybe.ElementCount() == 0);
    CHECK(maybe.KeyKind() == ValueKind::Opaque && maybe.ArrayResize() == nullptr);

    ValueLocation table;
    const PathStep tablePath[] = {Member(Table())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(tablePath), {}, table));
    CHECK(table.Kind() == ValueKind::Map && table.KeyKind() == ValueKind::Int32);
    CHECK(table.ElementKind() == ValueKind::Int32 && table.KeyTargetType() == TypeId{});

    ValueLocation marks;
    const PathStep marksPath[] = {Member(Marks())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(marksPath), {}, marks));
    CHECK(marks.Kind() == ValueKind::Set && marks.ElementKind() == ValueKind::Int32);
    CHECK(marks.KeyKind() == ValueKind::Opaque);

    // 정적 배열 통째: N이 있고 길이를 바꿀 수 없다.
    ValueLocation fixed;
    const PathStep fixedPath[] = {Member(Fixed())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(fixedPath), {}, fixed));
    CHECK(fixed.Kind() == ValueKind::StaticArray && fixed.ElementCount() == 3);
    CHECK(fixed.ElementKind() == ValueKind::Struct && fixed.ArrayResize() == nullptr);
    REQUIRE(fixed.ElementAddress() != nullptr);
    CHECK(fixed.ElementAddress()(&value.fixed, 2) == &value.fixed[2]);
    CHECK(fixed.ElementAddress()(&value.fixed, 3) == nullptr);
    CHECK(fixed.ElementOps() != nullptr && fixed.ElementOps()->size == sizeof(LocationLeaf));

    // Array<E> 통째: 길이 함수가 원소를 기본값으로 늘리고 줄인다.
    ValueLocation counts;
    const PathStep countsPath[] = {Member(Counts())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(countsPath), {}, counts));
    CHECK(counts.ElementKind() == ValueKind::Int32 && counts.ElementCount() == 0);
    REQUIRE(counts.ArrayResize() != nullptr);
    REQUIRE(value.counts.TryPushBack(7));
    REQUIRE(counts.ArrayResize()(&value.counts, 3));
    CHECK(value.counts.Size() == 3 && value.counts[0] == 7 && value.counts[2] == 0);
    REQUIRE(counts.ArrayResize()(&value.counts, 1));
    CHECK(value.counts.Size() == 1 && value.counts[0] == 7);
    REQUIRE(counts.ElementAddress() != nullptr);
    CHECK(counts.ElementAddress()(&value.counts, 0) == &value.counts[0]);
    CHECK(counts.ElementAddress()(&value.counts, 1) == nullptr);
    CHECK(counts.ElementOps() != nullptr && counts.ElementOps()->size == sizeof(int32));

    // ObjectRefArray의 원소는 읽기만 한다. 값 연산과 길이 함수가 없다.
    ValueLocation links;
    const PathStep linksPath[] = {Member(Links())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(linksPath), {}, links));
    CHECK(links.ElementAddress() != nullptr && links.ElementOps() == nullptr);
    CHECK(links.ArrayResize() == nullptr);
    ValueLocation link;
    const PathStep linkPath[] = {Element(Links(), 0)};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(linkPath), {}, link));
    CHECK(link.Kind() == ValueKind::ObjectReference && !link.CanCopy());
    CHECK(ResolveValueSteps(link.Steps(), &value) == nullptr);
    CHECK(maybe.ElementAddress() == nullptr && maybe.ElementOps() == nullptr);

    // 원소 끝 값은 컨테이너 정보가 없다.
    ValueLocation element;
    const PathStep elementPath[] = {Element(Counts(), 0)};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(elementPath), {}, element));
    CHECK(element.Kind() == ValueKind::Int32 && element.ElementKind() == ValueKind::Opaque);
    CHECK(element.ArrayResize() == nullptr && element.InstancedContent() == nullptr);

    // InstancedStruct 끝 값(멤버·원소)은 내용 함수가 있다.
    ValueLocation payload;
    const PathStep payloadPath[] = {Member(Payload())};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(payloadPath), {}, payload));
    REQUIRE(payload.InstancedContent() != nullptr);
    const TypeLease* contained = nullptr;
    CHECK(payload.InstancedContent()(&value.payload, contained) == nullptr);
    REQUIRE(value.payload.Emplace<LocationLeaf>(fixture.types, fixture.allocator));
    CHECK(payload.InstancedContent()(&value.payload, contained) ==
          value.payload.Get<LocationLeaf>());
    REQUIRE(contained != nullptr);
    CHECK(contained->Id() == GeneratedType<LocationLeaf>::Id());
    ValueLocation payloadElement;
    const PathStep payloadElementPath[] = {Element(Payloads(), 0)};
    REQUIRE(ResolveValueLocation(fixture.types, fixture.root, PathOf(payloadElementPath), {},
                                 payloadElement));
    CHECK(payloadElement.Kind() == ValueKind::InstancedStruct);
    CHECK(payloadElement.InstancedContent() != nullptr);
    value.payload.Reset();
    fixture.Finish();
}
} // namespace value_location_tests_file
