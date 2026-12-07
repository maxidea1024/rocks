#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/TextFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/DetachedPath.h>
#include <Object/ExternalFieldOps.h>
#include <Object/InstancedStruct.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/StructRecord.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// 런타임 struct(Docs/Design/ExternalFieldStorage.ko.md 21절 XF10 — XF10a)의 시험이다: 배치(멤버 —
// int32·String·enum·엔진 struct, 기본 이미지)로 만든 함수표를 RegisterStruct에 넘기고, 기본 생성
// (ConstructValue — 기본 이미지), 멤버 경로 읽기·쓰기(struct 멤버 Descend), Record 왕복(빠진 멤버는
// 기본 값), 복사·교환을 본다.
using namespace rocks;
using reflection_fixture::AssignInner;
using reflection_fixture::TextQuality;
namespace erased_struct_tests_file {

namespace {

constexpr TypeId GearType{0x584668, 1};
constexpr Guid LevelId{0x584668, 0x10};
constexpr Guid TagId{0x584668, 0x11};
constexpr Guid GradeId{0x584668, 0x12};
constexpr Guid InnerId{0x584668, 0x13};
constexpr usize MemberCount = 4;

Guid MemberIdOf(TypeRegistry& types, TypeId type, StringView name) noexcept {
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

PropertyPath PathOf(PathStep (&steps)[2], Guid first, Guid second = Guid{}) noexcept {
    steps[0] = PathStep{first};
    steps[1] = PathStep{second};
    return PropertyPath{Span<const PathStep>(steps, second == Guid{} ? 1 : 2)};
}

} // namespace

// 런타임 struct: 기본 이미지 생성, 멤버 경로, Record 왕복, 복사·교환.
TEST(ErasedStruct_RuntimeStructValues) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    const TypeId quality = GeneratedType<TextQuality>::Id();
    const TypeId innerType = GeneratedType<AssignInner>::Id();
    const Guid value = MemberIdOf(types, innerType, "value");
    {
        auto innerLease = types.AcquireValueType(innerType, TypeKind::Struct);
        REQUIRE(innerLease);
        RuntimeValueOps inner;
        detail::StructValueOps(innerLease.Value(), inner);
        const detail::ErasedStructMember members[MemberCount] = {
            {LevelId, {ValueKind::Int32, TypeId{}}, nullptr},
            {TagId, {ValueKind::Utf8String, TypeId{}}, nullptr},
            {GradeId, {ValueKind::Enum, quality}, nullptr},
            {InnerId, {ValueKind::Struct, innerType}, &inner}};
        detail::ErasedStructLayout layout(allocator);
        REQUIRE(layout.Assign(members));
        // 기본 이미지(SL 초기값 대역): Level 7, Tag "x", Grade High, Inner.value 5.
        layout.DefaultSlot(0).bits = 7;
        REQUIRE(layout.DefaultSlot(1).text.TryAssign("x"));
        layout.DefaultSlot(2).bits = static_cast<uint64>(TextQuality::High);
        static_cast<AssignInner*>(layout.DefaultSlot(3).structure)->value = 5;

        FieldSchema schema[MemberCount] = {};
        const char* names[MemberCount] = {"Level", "Tag", "Grade", "Inner"};
        const usize lengths[MemberCount] = {5, 3, 5, 5};
        for (usize index = 0; index < MemberCount; ++index) {
            schema[index].id = members[index].id;
            schema[index].name = {names[index], lengths[index]};
            schema[index].value = members[index].type;
        }

        RuntimeStructFieldOps fields[MemberCount];
        RuntimeStructOps ops = detail::MakeErasedStructOps(layout, &layout, fields);
        auto token = types.RegisterStruct({GearType, 1, schema, {"Gear", 4}}, Move(ops));
        REQUIRE(token);
        {
            ObjectRegistry registry(allocator, types, {0x584668, 1});
            const ObjectAccessContext access = registry.OwnerAccess();
            auto lease = types.AcquireValueType(GearType, TypeKind::Struct);
            REQUIRE(lease);
            const RuntimeStructOps& stored = lease.Value().Struct().StructOps();
            auto memory = allocator.Allocate(stored.size, stored.alignment);
            REQUIRE(memory);
            void* gear = memory.Value();
            REQUIRE(detail::ConstructValue(stored, gear, allocator));
            const detail::ErasedSlot* slots = detail::ErasedStructSlots(gear);
            CHECK(slots[0].bits == 7);
            CHECK(slots[1].text.View() == StringView("x"));
            CHECK(static_cast<const AssignInner*>(slots[3].structure)->value == 5);

            // 멤버 경로: 단일 값 읽기·쓰기, struct 멤버로 내려가기.
            const PathTarget target =
                PathTarget::Value(lease.Value(), lease.Value().Struct(), gear, allocator);
            PathStep steps[2];
            FieldValue read(allocator);
            REQUIRE(PathRead(registry, access, target, PathOf(steps, LevelId), read));
            CHECK(read.signedInteger == 7);
            FieldValue nine(allocator);
            nine.kind = ValueKind::Int32;
            nine.signedInteger = 9;
            REQUIRE(PathWrite(registry, access, target, PathOf(steps, LevelId), nine));
            REQUIRE(PathRead(registry, access, target, PathOf(steps, GradeId), read));
            CHECK(read.kind == ValueKind::Enum &&
                  read.signedInteger == static_cast<int64>(TextQuality::High));
            REQUIRE(PathRead(registry, access, target, PathOf(steps, InnerId, value), read));
            CHECK(read.signedInteger == 5);
            FieldValue six(allocator);
            six.kind = ValueKind::Int32;
            six.signedInteger = 6;
            REQUIRE(PathWrite(registry, access, target, PathOf(steps, InnerId, value), six));
            FieldValue word(allocator);
            word.kind = ValueKind::Utf8String;
            REQUIRE(word.string.TryAssign("yz"));
            REQUIRE(PathWrite(registry, access, target, PathOf(steps, TagId), word));

            // Record 왕복(새 기본 값에 적용 — 바뀐 멤버가 이어진다).
            auto bytes = SaveStructRecord(allocator, registry, access, lease.Value(), gear);
            REQUIRE(bytes);
            auto loadedMemory = allocator.Allocate(stored.size, stored.alignment);
            REQUIRE(loadedMemory);
            void* loaded = loadedMemory.Value();
            REQUIRE(detail::ConstructValue(stored, loaded, registry.ObjectAllocator()));
            REQUIRE(LoadStructRecord(allocator, registry, access, bytes.Value().View(),
                                     lease.Value(), loaded));
            const detail::ErasedSlot* copy = detail::ErasedStructSlots(loaded);
            CHECK(copy[0].bits == 9);
            CHECK(copy[1].text.View() == StringView("yz"));
            CHECK(static_cast<const AssignInner*>(copy[3].structure)->value == 6);

            // 복사·교환.
            REQUIRE(stored.copy(loaded, gear, allocator));
            CHECK(detail::ErasedStructSlots(loaded)[0].bits == 9);
            stored.swap(loaded, gear);
            CHECK(detail::ErasedStructSlots(gear)[1].text.View() == StringView("yz"));

            stored.destroy(loaded);
            stored.destroy(gear);
            static_cast<void>(allocator.Deallocate(loaded));
            static_cast<void>(allocator.Deallocate(gear));
            REQUIRE(registry.Shutdown(access));
        }

        CHECK(types.Unregister(token.Value()));
    }

    CHECK(registration.Unregister());
    CHECK(types.Shutdown());
}

namespace {

constexpr TypeId KitType{0x584668, 2};
constexpr Guid KitLevelId{0x584668, 0x20};
constexpr Guid KitTagId{0x584668, 0x21};
constexpr Guid NumsId{0x584668, 0x22};
constexpr Guid GradesId{0x584668, 0x23};
constexpr Guid MaybeId{0x584668, 0x24};
constexpr Guid MoodId{0x584668, 0x25};
constexpr Guid PartsId{0x584668, 0x26};
constexpr Guid ExtraId{0x584668, 0x27};
constexpr usize KitMembers = 8;

// 형식 지움 상자의 형식 채우기다(host 대역 — 상자 함수표 문맥이 enum TypeId를 가리킨다).
void ShapeGrades(const detail::ErasedStructMember& member, void* box) noexcept {
    static_cast<detail::ErasedArray*>(box)->SetEnumElements(
        *static_cast<const TypeId*>(member.box->context));
}

void ShapeMood(const detail::ErasedStructMember& member, void* box) noexcept {
    FieldValue& value = *static_cast<FieldValue*>(box);
    value.kind = ValueKind::Enum;
    value.type = *static_cast<const TypeId*>(member.box->context);
    value.present = false;
}

void ShapeParts(const detail::ErasedStructMember& member, void* box) noexcept {
    static_cast<detail::ErasedArray*>(box)->SetStructElements(*member.box->inner);
}

void ShapeExtra(const detail::ErasedStructMember& member, void* box) noexcept {
    static_cast<detail::ErasedOptionalStruct*>(box)->SetInner(*member.box->inner);
}

PathStep IndexStep(Guid field, uint32 index) noexcept {
    return PathStep{field, index, PathSelector::Index};
}

} // namespace

// 런타임 struct의 컨테이너·Optional 멤버(XF10b — 24절): 상자 기본 값(형식 채움), 상자 경로(원소
// 넣기·읽기, Optional 채우기), Record 왕복, 상자·단일 값 멤버 Detach·Attach(같은 멤버만), 복사.
TEST(ErasedStruct_BoxedMembers) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        ModuleRegistration registration(types, allocator);
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
        const TypeId quality = GeneratedType<TextQuality>::Id();
        const int64 high = static_cast<int64>(TextQuality::High);
        const TypeId innerType = GeneratedType<AssignInner>::Id();
        const Guid innerValue = MemberIdOf(types, innerType, "value");
        auto innerLease = types.AcquireValueType(innerType, TypeKind::Struct);
        REQUIRE(innerLease);
        RuntimeValueOps inner;
        detail::StructValueOps(innerLease.Value(), inner);

        RuntimeExternalFieldOps nums =
            detail::MakeExternalFieldOps<Array<int32>, ValueKind::Int32>();
        const RuntimeParameterOps gradesSlot{&detail::ErasedArrayValueOps(), nullptr, nullptr,
                                             nullptr};
        RuntimeExternalFieldOps grades =
            detail::MakeErasedArrayExternalFieldOps(gradesSlot, nullptr);
        grades.context = &quality;
        RuntimeExternalFieldOps maybe =
            detail::MakeExternalFieldOps<Optional<int32>, ValueKind::Int32>();
        RuntimeExternalFieldOps mood = detail::MakeErasedExternalFieldOps(true);
        mood.context = &quality;
        const RuntimeParameterOps partsSlot{&detail::ErasedArrayValueOps(), nullptr, nullptr,
                                            nullptr};
        RuntimeExternalFieldOps parts = detail::MakeErasedArrayExternalFieldOps(partsSlot, &inner);
        const RuntimeParameterOps extraSlot{&detail::ErasedOptionalStructValueOps(), nullptr,
                                            nullptr, nullptr};
        RuntimeExternalFieldOps extra =
            detail::MakeErasedOptionalStructExternalFieldOps(extraSlot, inner);

        detail::ErasedStructMember members[KitMembers] = {};
        members[0] = {KitLevelId, {ValueKind::Int32, TypeId{}}};
        members[1] = {KitTagId, {ValueKind::Utf8String, TypeId{}}};
        members[2] = {NumsId, {ValueKind::Array, TypeId{}}, nullptr, &nums};
        members[3] = {GradesId,    {ValueKind::Array, TypeId{}},    nullptr,
                      &grades,     detail::ErasedValueNativeType(), nullptr,
                      &ShapeGrades};
        members[4] = {MaybeId, {ValueKind::Optional, TypeId{}}, nullptr, &maybe};
        members[5] = {MoodId,    {ValueKind::Optional, TypeId{}}, nullptr,
                      &mood,     detail::ErasedValueNativeType(), nullptr,
                      &ShapeMood};
        members[6] = {
            PartsId,    {ValueKind::Array, TypeId{}}, nullptr, &parts, inner.nativeType, nullptr,
            &ShapeParts};
        members[7] = {
            ExtraId,    {ValueKind::Optional, TypeId{}}, nullptr, &extra, inner.nativeType, nullptr,
            &ShapeExtra};

        {
            // 상자와 inner를 함께 준 멤버는 거부한다.
            RuntimeValueOps fake = detail::ErasedSlotValueOps();
            detail::ErasedStructMember both = members[2];
            both.inner = &fake;
            detail::ErasedStructLayout rejected(allocator);
            CHECK(rejected.Assign(Span<const detail::ErasedStructMember>(&both, 1)).Error() ==
                  ErrorCode::InvalidArgument);
        }

        detail::ErasedStructLayout layout(allocator);
        REQUIRE(layout.Assign(members));
        layout.DefaultSlot(0).bits = 7;

        FieldSchema schema[KitMembers] = {};
        const char* names[KitMembers] = {"Level", "Tag",  "Nums",  "Grades",
                                         "Maybe", "Mood", "Parts", "Extra"};
        for (usize index = 0; index < KitMembers; ++index) {
            schema[index].id = members[index].id;
            schema[index].name = {names[index], StringView(names[index]).ByteCount()};
            schema[index].value = members[index].type;
        }

        schema[2].element = {ValueKind::Int32, TypeId{}};
        schema[2].maxElements = 16;
        schema[3].element = {ValueKind::Enum, quality};
        schema[3].maxElements = 16;
        schema[4].element = {ValueKind::Int32, TypeId{}};
        schema[5].element = {ValueKind::Enum, quality};
        schema[6].element = {ValueKind::Struct, innerType};
        schema[6].maxElements = 16;
        schema[7].element = {ValueKind::Struct, innerType};

        RuntimeStructFieldOps fields[KitMembers];
        RuntimeStructOps ops = detail::MakeErasedStructOps(layout, &layout, fields);
        auto token = types.RegisterStruct({KitType, 1, schema, {"Kit", 3}}, Move(ops));
        REQUIRE(token);
        {
            ObjectRegistry registry(allocator, types, {0x584668, 2});
            const ObjectAccessContext access = registry.OwnerAccess();
            auto lease = types.AcquireValueType(KitType, TypeKind::Struct);
            REQUIRE(lease);
            const RuntimeStructOps& stored = lease.Value().Struct().StructOps();
            void* values[3] = {};
            for (void*& value : values) {
                auto memory = allocator.Allocate(stored.size, stored.alignment);
                REQUIRE(memory);
                value = memory.Value();
                REQUIRE(detail::ConstructValue(stored, value, allocator));
            }

            const auto target = [&](void* value) noexcept {
                return PathTarget::Value(lease.Value(), lease.Value().Struct(), value, allocator);
            };
            PathStep steps[2];
            const PathTarget kit = target(values[0]);
            const auto count = [&](const PathTarget& on, Guid id) noexcept -> int64 {
                PathStep step[1] = {PathStep{id}};
                PropertyPathFailure failure;
                auto counted = PathCount(registry, access, on,
                                         PropertyPath{Span<const PathStep>(step, 1)}, &failure);
                if (!counted) {
                    return -1;
                }

                return static_cast<int64>(counted.Value());
            };

            // 기본 값: 빈 상자(형식 지움 상자는 형식이 채워져 진입할 수 있다).
            CHECK(count(kit, NumsId) == 0);
            CHECK(count(kit, GradesId) == 0);
            FieldValue read(allocator);
            REQUIRE(PathRead(registry, access, kit, PathOf(steps, MaybeId), read));
            CHECK(!read.present);
            REQUIRE(PathRead(registry, access, kit, PathOf(steps, MoodId), read));
            CHECK(!read.present);

            // 상자 경로: 원소 넣기·읽기, Optional 채우기·쓰기.
            FieldValue four(allocator);
            four.kind = ValueKind::Int32;
            four.signedInteger = 4;
            four.present = true;
            steps[0] = IndexStep(NumsId, 0);
            REQUIRE(PathInsertElement(registry, access, kit,
                                      PropertyPath{Span<const PathStep>(steps, 1)}, &four));
            FieldValue grade(allocator);
            grade.kind = ValueKind::Enum;
            grade.type = quality;
            grade.signedInteger = high;
            grade.present = true;
            steps[0] = IndexStep(GradesId, 0);
            REQUIRE(PathInsertElement(registry, access, kit,
                                      PropertyPath{Span<const PathStep>(steps, 1)}, &grade));
            REQUIRE(PathWrite(registry, access, kit, PathOf(steps, MaybeId), four));
            REQUIRE(PathWrite(registry, access, kit, PathOf(steps, MoodId), grade));
            FieldValue word(allocator);
            word.kind = ValueKind::Utf8String;
            REQUIRE(word.string.TryAssign("kit"));
            REQUIRE(PathWrite(registry, access, kit, PathOf(steps, KitTagId), word));

            // struct 원소 배열·Optional<struct> 멤버(원소 struct 프레임 — Record 왕복에서 본다).
            FieldValue six(allocator);
            six.kind = ValueKind::Int32;
            six.signedInteger = 6;
            steps[0] = IndexStep(PartsId, 0);
            REQUIRE(PathInsertElement(registry, access, kit,
                                      PropertyPath{Span<const PathStep>(steps, 1)}, nullptr));
            steps[1] = PathStep{innerValue};
            REQUIRE(PathWrite(registry, access, kit, PropertyPath{Span<const PathStep>(steps, 2)},
                              six));
            REQUIRE(PathEmplaceOptional(registry, access, kit, PathOf(steps, ExtraId)));
            REQUIRE(PathWrite(registry, access, kit, PathOf(steps, ExtraId, innerValue), four));

            // Record 왕복(새 기본 값에 적용).
            auto bytes = SaveStructRecord(allocator, registry, access, lease.Value(), values[0]);
            REQUIRE(bytes);
            REQUIRE(LoadStructRecord(allocator, registry, access, bytes.Value().View(),
                                     lease.Value(), values[1]));
            const PathTarget loaded = target(values[1]);
            steps[0] = IndexStep(NumsId, 0);
            REQUIRE(PathRead(registry, access, loaded, PropertyPath{Span<const PathStep>(steps, 1)},
                             read));
            CHECK(read.signedInteger == 4);
            steps[0] = IndexStep(GradesId, 0);
            REQUIRE(PathRead(registry, access, loaded, PropertyPath{Span<const PathStep>(steps, 1)},
                             read));
            CHECK(read.kind == ValueKind::Enum && read.signedInteger == high);
            REQUIRE(PathRead(registry, access, loaded, PathOf(steps, MaybeId), read));
            CHECK(read.present && read.signedInteger == 4);
            REQUIRE(PathRead(registry, access, loaded, PathOf(steps, MoodId), read));
            CHECK(read.present && read.signedInteger == high);
            steps[0] = IndexStep(PartsId, 0);
            steps[1] = PathStep{innerValue};
            REQUIRE(PathRead(registry, access, loaded, PropertyPath{Span<const PathStep>(steps, 2)},
                             read));
            CHECK(read.signedInteger == 6);
            REQUIRE(PathRead(registry, access, loaded, PathOf(steps, ExtraId, innerValue), read));
            CHECK(read.signedInteger == 4);

            // Detach·Attach: 상자 멤버와 단일 값 멤버는 같은 멤버의 다른 값에 붙는다.
            const PathTarget fresh = target(values[2]);
            const Guid moved[] = {NumsId, GradesId, MaybeId, KitTagId, KitLevelId};
            for (const Guid& id : moved) {
                DetachedValue box(allocator);
                REQUIRE(PathDetach(registry, access, kit, PathOf(steps, id), box));
                PreparedAttach prepared;
                REQUIRE(
                    PathPrepareAttach(registry, access, fresh, PathOf(steps, id), box, prepared));
                REQUIRE(prepared.Publish());
            }

            CHECK(count(fresh, NumsId) == 1);
            CHECK(count(fresh, GradesId) == 1);
            REQUIRE(PathRead(registry, access, fresh, PathOf(steps, MaybeId), read));
            CHECK(read.present && read.signedInteger == 4);
            REQUIRE(PathRead(registry, access, fresh, PathOf(steps, KitTagId), read));
            CHECK(read.string.View() == StringView("kit"));
            {
                // 분리 상자 위 경로(칸 상자 — 형식은 상자가 담은 멤버 스키마).
                DetachedValue box(allocator);
                REQUIRE(PathDetach(registry, access, kit, PathOf(steps, KitLevelId), box));
                REQUIRE(PathRead(registry, access, PathTarget::Value(box),
                                 PathOf(steps, KitLevelId), read));
                CHECK(read.signedInteger == 7);
                REQUIRE(PathWrite(registry, access, PathTarget::Value(box),
                                  PathOf(steps, KitLevelId), four));

                // 다른 멤버에는 붙지 않는다(같은 native 키여도 필드가 다르다).
                PreparedAttach prepared;
                PropertyPathFailure failure;
                auto wrong = PathPrepareAttach(registry, access, fresh, PathOf(steps, KitTagId),
                                               box, prepared, &failure);
                CHECK(!wrong && wrong.Error() == ErrorCode::TypeMismatch);
                REQUIRE(PathPrepareAttach(registry, access, fresh, PathOf(steps, KitLevelId), box,
                                          prepared));
                REQUIRE(prepared.Publish());
                REQUIRE(PathRead(registry, access, fresh, PathOf(steps, KitLevelId), read));
                CHECK(read.signedInteger == 4);
            }

            // 복사(상자 칸은 상자 값 연산 — 형식도 옮긴다).
            REQUIRE(stored.copy(values[2], values[1], allocator));
            REQUIRE(PathRead(registry, access, fresh, PathOf(steps, MoodId), read));
            CHECK(read.present && read.signedInteger == high);

            for (void* value : values) {
                stored.destroy(value);
                static_cast<void>(allocator.Deallocate(value));
            }

            REQUIRE(registry.Shutdown(access));
        }

        CHECK(types.Unregister(token.Value()));
        innerLease.Value().Reset();
        CHECK(registration.Unregister());
        CHECK(types.Shutdown());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

namespace {

constexpr TypeId NodeType{0x584668, 3};
constexpr Guid NodeValueId{0x584668, 0x30};
constexpr Guid KidsId{0x584668, 0x31};
constexpr Guid NextId{0x584668, 0x32};
constexpr usize NodeMembers = 3;

// Kids[0]을 levels번 내려가는 경로(끝에 tail 단계를 붙인다 — tail.field가 비면 붙이지 않는다)다.
PropertyPath KidChain(PathStep (&steps)[MaxPropertyPathSteps], usize levels,
                      PathStep tail) noexcept {
    for (usize index = 0; index < levels; ++index) {
        steps[index] = IndexStep(KidsId, 0);
    }

    usize count = levels;
    if (tail.fieldId != Guid{}) {
        steps[count++] = tail;
    }

    return PropertyPath{Span<const PathStep>(steps, count)};
}

} // namespace

// 자기 참조 런타임 struct(XF10c — 26절): Array<self>·Optional<self> 멤버 등록, 중첩 원소 경로,
// Record 왕복, 데이터 깊이 불변식(넣기·Emplace·Attach 경계), 복사, 해제(자기 계수 없음), 거부.
TEST(ErasedStruct_SelfReference) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        detail::ErasedStructLayout layout(allocator);
        // 자기 값 연산은 배치가 정해진 뒤 채운다(native 키는 배치 주소 — 함수표와 같다).
        RuntimeValueOps self;
        self.nativeType = &layout;
        const RuntimeParameterOps kidsSlot{&detail::ErasedArrayValueOps(), nullptr, nullptr,
                                           nullptr};
        RuntimeExternalFieldOps kids = detail::MakeErasedArrayExternalFieldOps(kidsSlot, &self);
        const RuntimeParameterOps nextSlot{&detail::ErasedOptionalStructValueOps(), nullptr,
                                           nullptr, nullptr};
        RuntimeExternalFieldOps next =
            detail::MakeErasedOptionalStructExternalFieldOps(nextSlot, self);
        detail::ErasedStructMember members[NodeMembers] = {};
        members[0] = {NodeValueId, {ValueKind::Int32, TypeId{}}};
        members[1] = {KidsId,     {ValueKind::Array, TypeId{}}, nullptr, &kids, &layout, nullptr,
                      &ShapeParts};
        members[2] = {NextId,     {ValueKind::Optional, TypeId{}}, nullptr, &next, &layout, nullptr,
                      &ShapeExtra};
        REQUIRE(layout.Assign(members));
        FieldSchema schema[NodeMembers] = {};
        const char* names[NodeMembers] = {"Value", "Kids", "Next"};
        for (usize index = 0; index < NodeMembers; ++index) {
            schema[index].id = members[index].id;
            schema[index].name = {names[index], StringView(names[index]).ByteCount()};
            schema[index].value = members[index].type;
        }

        schema[1].element = {ValueKind::Struct, NodeType};
        schema[1].maxElements = 16;
        schema[2].element = {ValueKind::Struct, NodeType};
        {
            // 자기 대상의 native 키가 등록 함수표와 다르면 TypeMismatch다.
            detail::ErasedStructLayout other(allocator);
            RuntimeStructFieldOps otherFields[NodeMembers];
            RuntimeStructOps wrong = detail::MakeErasedStructOps(layout, &other, otherFields);
            auto refused = types.RegisterStruct({NodeType, 1, schema, {"Node", 4}}, Move(wrong));
            CHECK(!refused && refused.Error() == ErrorCode::TypeMismatch);

            // 직접 struct 멤버의 자기 대상은 값이 무한이라 InvalidArgument다.
            FieldSchema direct[NodeMembers] = {schema[0], schema[1], schema[2]};
            direct[2].value = {ValueKind::Struct, NodeType};
            direct[2].element = {};
            RuntimeStructFieldOps directFields[NodeMembers];
            RuntimeStructOps directOps = detail::MakeErasedStructOps(layout, &layout, directFields);
            auto infinite =
                types.RegisterStruct({NodeType, 1, direct, {"Node", 4}}, Move(directOps));
            CHECK(!infinite && infinite.Error() == ErrorCode::InvalidArgument);
        }

        RuntimeStructFieldOps fields[NodeMembers];
        RuntimeStructOps ops = detail::MakeErasedStructOps(layout, &layout, fields);
        detail::StructValueOps(ops, self);
        auto token = types.RegisterStruct({NodeType, 1, schema, {"Node", 4}}, Move(ops));
        REQUIRE(token);
        {
            ObjectRegistry registry(allocator, types, {0x584668, 3});
            const ObjectAccessContext access = registry.OwnerAccess();
            auto lease = types.AcquireValueType(NodeType, TypeKind::Struct);
            REQUIRE(lease);
            CHECK(lease.Value().Struct().Depth() == 1);
            // 값 깊이가 데이터마다 달라 InstancedStruct에 담지 못한다(XF-D32).
            CHECK(lease.Value().Struct().ContainsSelfReference());
            CHECK(detail::CheckInstancedStructContent(lease.Value().Struct()).Error() ==
                  ErrorCode::InvalidArgument);
            const RuntimeStructOps& stored = lease.Value().Struct().StructOps();
            void* values[3] = {};
            for (void*& value : values) {
                auto memory = allocator.Allocate(stored.size, stored.alignment);
                REQUIRE(memory);
                value = memory.Value();
                REQUIRE(detail::ConstructValue(stored, value, allocator));
            }

            const auto target = [&](void* value) noexcept {
                return PathTarget::Value(lease.Value(), lease.Value().Struct(), value, allocator);
            };
            const PathTarget root = target(values[0]);
            PathStep steps[MaxPropertyPathSteps];
            FieldValue level(allocator);
            level.kind = ValueKind::Int32;

            // 사슬: 시작 값(깊이 1) 아래 Kids[0]을 15단계 — 값 깊이 16(MaxStructDepth)까지 넣는다.
            for (usize levels = 0; levels + 1 < MaxStructDepth; ++levels) {
                REQUIRE(PathInsertElement(registry, access, root,
                                          KidChain(steps, levels, IndexStep(KidsId, 0)), nullptr));
                level.signedInteger = static_cast<int64>(levels + 1);
                REQUIRE(PathWrite(registry, access, root,
                                  KidChain(steps, levels + 1, PathStep{NodeValueId}), level));
            }

            // 한 단계 더(위치 16 + 원소 1)는 CapacityExceeded이고 아무것도 바꾸지 않는다.
            PropertyPathFailure failure;
            auto deeper = PathInsertElement(
                registry, access, root, KidChain(steps, MaxStructDepth - 1, IndexStep(KidsId, 0)),
                nullptr, &failure);
            CHECK(!deeper && deeper.Error() == ErrorCode::CapacityExceeded &&
                  failure.reason == PropertyPathError::TooDeep);
            CHECK(PathCount(registry, access, root,
                            KidChain(steps, MaxStructDepth - 1, PathStep{KidsId}))
                      .Value() == 0);
            auto emplaced = PathEmplaceOptional(
                registry, access, root, KidChain(steps, MaxStructDepth - 1, PathStep{NextId}),
                &failure);
            CHECK(!emplaced && emplaced.Error() == ErrorCode::CapacityExceeded);
            REQUIRE(PathEmplaceOptional(registry, access, root,
                                        KidChain(steps, MaxStructDepth - 2, PathStep{NextId})));
            FieldValue read(allocator);
            REQUIRE(PathRead(registry, access, root,
                             KidChain(steps, MaxStructDepth - 1, PathStep{NodeValueId}), read));
            CHECK(read.signedInteger == static_cast<int64>(MaxStructDepth - 1));

            // Record 왕복(깊이 16 값).
            auto bytes = SaveStructRecord(allocator, registry, access, lease.Value(), values[0]);
            REQUIRE(bytes);
            REQUIRE(LoadStructRecord(allocator, registry, access, bytes.Value().View(),
                                     lease.Value(), values[1]));
            REQUIRE(PathRead(registry, access, target(values[1]),
                             KidChain(steps, MaxStructDepth - 1, PathStep{NodeValueId}), read));
            CHECK(read.signedInteger == static_cast<int64>(MaxStructDepth - 1));

            // Attach: 데이터 깊이 15인 Kids 상자는 위치 1에 붙고 위치 2에는 붙지 않는다.
            const PathTarget spare = target(values[2]);
            REQUIRE(PathInsertElement(registry, access, spare,
                                      KidChain(steps, 0, IndexStep(KidsId, 0)), nullptr));
            {
                DetachedValue box(allocator);
                REQUIRE(
                    PathDetach(registry, access, root, KidChain(steps, 0, PathStep{KidsId}), box));
                PreparedAttach prepared;
                auto nested =
                    PathPrepareAttach(registry, access, spare, KidChain(steps, 1, PathStep{KidsId}),
                                      box, prepared, &failure);
                CHECK(!nested && nested.Error() == ErrorCode::CapacityExceeded &&
                      failure.reason == PropertyPathError::TooDeep);
                REQUIRE(PathPrepareAttach(registry, access, spare,
                                          KidChain(steps, 0, PathStep{KidsId}), box, prepared));
                REQUIRE(prepared.Publish());
            }

            REQUIRE(PathRead(registry, access, spare,
                             KidChain(steps, MaxStructDepth - 1, PathStep{NodeValueId}), read));
            CHECK(read.signedInteger == static_cast<int64>(MaxStructDepth - 1));

            // 복사(깊은 값 — 상자 원소마다 자기 값 연산).
            REQUIRE(stored.copy(values[0], values[2], allocator));
            REQUIRE(
                PathRead(registry, access, root, KidChain(steps, 2, PathStep{NodeValueId}), read));
            CHECK(read.signedInteger == 2);

            for (void* value : values) {
                stored.destroy(value);
                static_cast<void>(allocator.Deallocate(value));
            }

            REQUIRE(registry.Shutdown(access));
        }

        // 자기 대상은 의존 계수를 올리지 않는다(해제가 Busy 아님).
        CHECK(types.Unregister(token.Value()));
        CHECK(types.Shutdown());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace erased_struct_tests_file
