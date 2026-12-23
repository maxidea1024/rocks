#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/TypeSchema.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyBagLayouts.h>
#include <Object/TypeRegistry.h>

// StateTree 매개변수 시험 공용 도움이다(Docs/Design/StateTree 8.8절): 멤버 목록으로 묶음을 만든다.
namespace rocks::state_tree_parameter_test {

// 묶음 서술 id의 위쪽 절반이다(아래쪽은 서술 순번 + 1).
inline constexpr uint64 BagIdHigh = 0x5352326331000000ull;

struct BagMember {
    const char* name;
    PropertyBagPropertyType type;
    TypeId typeId{};
    PropertyBagContainerType container = PropertyBagContainerType::None;
    PropertyBagPropertyType keyType = PropertyBagPropertyType::None;
};

// MakeBag 묶음의 index번째 멤버 서술 id다(binding 세그먼트의 필드 id).
inline constexpr Guid BagField(usize index) noexcept {
    return Guid{BagIdHigh, index + 1};
}

template <usize N>
bool MakeBag(TypeRegistry& types, Allocator& allocator, const BagMember (&members)[N],
             PropertyBag& out) noexcept {
    Array<PropertyBagPropertyDesc> descs(allocator);
    for (usize index = 0; index < N; ++index) {
        PropertyBagPropertyDesc desc(allocator);
        desc.id = BagField(index);
        desc.valueType = members[index].type;
        desc.valueTypeId = members[index].typeId;
        desc.container = members[index].container;
        desc.keyType = members[index].keyType;
        if (!desc.name.TryAssign(members[index].name) || !descs.TryPushBack(Move(desc))) {
            return false;
        }
    }

    return out.MigrateTo(types, allocator, descs.View()).IsOk();
}

} // namespace rocks::state_tree_parameter_test
