#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/TextFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ExternalFieldOps.h>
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

} // namespace erased_struct_tests_file
