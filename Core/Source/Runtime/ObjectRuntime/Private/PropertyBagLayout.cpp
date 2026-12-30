#include <Object/PropertyBagLayout.h>

#include <Core/Text/Name.h>

// 매개변수 묶음 배치 하나의 조회다(Docs/Design/StateTree/02-PropertyBag.ko.md 2.2절). 만들기·등록은
// PropertyBagLayouts.cpp다.
namespace rocks {

PropertyBagLayout::PropertyBagLayout(Allocator& allocator) noexcept
    : descs_(allocator), fields_(allocator), members_(allocator), fieldOps_(allocator),
      inners_(allocator), typeLeases_(allocator), keyLeases_(allocator), slots_(allocator),
      boxes_(allocator), layout_(allocator) {
}

PropertyBagLayout::~PropertyBagLayout() = default;

bool PropertyBagLayout::HoldsRetiredType() const noexcept {
    for (usize index = 0; index < typeLeases_.Size(); ++index) {
        const TypeLease& value = typeLeases_[index];
        const TypeLease& key = keyLeases_[index];
        if ((value.IsValid() && !value.IsCurrent()) || (key.IsValid() && !key.IsCurrent())) {
            return true;
        }
    }

    return false;
}

usize PropertyBagLayout::FindById(Guid id) const noexcept {
    for (usize index = 0; index < descs_.Size(); ++index) {
        if (descs_[index].id == id) {
            return index;
        }
    }

    return NoProperty;
}

usize PropertyBagLayout::FindByName(StringView name) const noexcept {
    for (usize index = 0; index < descs_.Size(); ++index) {
        if (NameTextEquals(descs_[index].name.View(), name)) {
            return index;
        }
    }

    return NoProperty;
}

const PropertyBagLayout* PropertyBagLayoutOf(const TypeLease& lease) noexcept {
    if (!lease.IsValid() || lease.Kind() != TypeKind::Struct ||
        !HasFlag(lease.Schema().flags, TypeFlags::PropertyBag)) {
        return nullptr;
    }

    // 배치 표가 등록할 때 함수표 nativeType을 배치 주소로 둔다(PropertyBagLayouts::Build).
    return static_cast<const PropertyBagLayout*>(lease.StructOps().nativeType);
}

} // namespace rocks
