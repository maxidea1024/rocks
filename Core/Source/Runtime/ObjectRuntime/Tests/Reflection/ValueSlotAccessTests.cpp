#include <Core/Memory/SystemAllocator.h>
#include <Object/ExternalFieldOps.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/ValueSlotAccess.h>
#include <TestSupport/Test.h>

// C++ 형식 주소가 없는 칸의 접근 표 시험이다(Object/ValueSlotAccess.h — Docs/Design/StateTree 8.2·
// 13.2절): Guid 멤버 칸, 객체 밖 enum 필드의 상자(kind·type은 그대로, 음수의 부호), 접근 표가 없는
// 종류. 묶음 멤버 칸은 ValueLocationBagTests가 본다.
using namespace rocks;
namespace value_slot_access_tests_file {

TEST(ValueSlotAccess_GuidMember) {
    SystemAllocator allocator;
    const ValueSlotAccess* const access =
        detail::MemberValueSlotAccess(ValueKind::Guid, ValueKind::Opaque);
    REQUIRE(access);
    CHECK(access->native->size == sizeof(Guid));
    detail::ErasedSlot slot(allocator);
    const Guid written{3, 4};
    REQUIRE(access->store(&slot, &written));
    CHECK(slot.guid == written && slot.bits == 0 && slot.text.IsEmpty());
    Guid read{};
    REQUIRE(access->load(&slot, &read));
    CHECK(read == written);
}

TEST(ValueSlotAccess_EnumBox) {
    SystemAllocator allocator;
    constexpr TypeId EnumType{0x56534145, 1};
    FieldValue box(allocator);
    box.kind = ValueKind::Enum;
    box.type = EnumType;
    box.signedInteger = -3;
    const ValueSlotAccess* const access = detail::EnumBoxSlotAccess(ValueKind::Int8);
    REQUIRE(access);
    CHECK(access->native->size == sizeof(int8));
    int8 read = 0;
    REQUIRE(access->load(&box, &read));
    CHECK(read == -3);
    read = 5;
    REQUIRE(access->store(&box, &read));
    CHECK(box.signedInteger == 5 && box.kind == ValueKind::Enum && box.type == EnumType);

    // 부호 없는 underlying은 0 확장이다.
    const ValueSlotAccess* const wide = detail::EnumBoxSlotAccess(ValueKind::UInt8);
    REQUIRE(wide);
    const uint8 high = 250;
    REQUIRE(wide->store(&box, &high));
    CHECK(box.signedInteger == 250);
    CHECK(detail::EnumBoxSlotAccess(ValueKind::Float32) == nullptr);
    CHECK(detail::EnumBoxSlotAccess(ValueKind::Opaque) == nullptr);
}

} // namespace value_slot_access_tests_file
