#include <Object/ObjectSetter.h>
#include <Object/ValueSame.h>
#include <UiInventorySample/InventoryItemViewModel.generated.h>
#include <UiInventorySample/InventoryItemViewModel.h>

namespace rocks::inventory_sample {

InventoryItemViewModel::InventoryItemViewModel(Allocator&) noexcept {
}

Result<bool> InventoryItemViewModel::Use() noexcept {
    if (quantity_ <= 0) {
        return Result<bool>::Success(false);
    }

    auto changed = SetAndNotify<&InventoryItemViewModel::quantity_>(quantity_ - 1);
    if (!changed) {
        return Result<bool>::Failure(changed.Error());
    }

    return Result<bool>::Success(true);
}

Result<bool> InventoryItemViewModel::SetName(Text name) noexcept {
    if (detail::ValueSame<Text>::Same(name_, name)) {
        return Result<bool>::Success(false);
    }

    name_ = Move(name);
    if (auto notified = NotifyChanged<&InventoryItemViewModel::name_>(); !notified) {
        return Result<bool>::Failure(notified.Error());
    }

    return Result<bool>::Success(true);
}

Result<bool> InventoryItemViewModel::SetQuantity(int32 quantity) noexcept {
    if (quantity < 0) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    return SetAndNotify<&InventoryItemViewModel::quantity_>(quantity);
}

Result<bool> InventoryItemViewModel::SetIconColor(LinearColor color) noexcept {
    return SetAndNotify<&InventoryItemViewModel::iconColor_>(color);
}

const Text& InventoryItemViewModel::Name() const noexcept {
    return name_;
}

int32 InventoryItemViewModel::Quantity() const noexcept {
    return quantity_;
}

LinearColor InventoryItemViewModel::IconColor() const noexcept {
    return iconColor_;
}

} // namespace rocks::inventory_sample
