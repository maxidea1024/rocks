#include <WorldIntegration/Materials/DynamicMaterialValues.h>

namespace rocks {

Result<void> DynamicMaterialValues::SetScalar(Name name, float value) noexcept {
    return Store(DynamicMaterialValue{name, LinearColor(value, 0.0f, 0.0f, 0.0f), false});
}

Result<void> DynamicMaterialValues::SetVector(Name name, const LinearColor& value) noexcept {
    return Store(DynamicMaterialValue{name, value, true});
}

Result<void> DynamicMaterialValues::Store(const DynamicMaterialValue& entry) noexcept {
    if (!entry.name.IsValid() || entry.name.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (DynamicMaterialValue& known : values_) {
        if (known.isVector != entry.isVector || known.name != entry.name) {
            continue;
        }

        if (known.value.r == entry.value.r && known.value.g == entry.value.g &&
            known.value.b == entry.value.b && known.value.a == entry.value.a) {
            return Result<void>::Success();
        }

        known.value = entry.value;
        ++version_;
        return Result<void>::Success();
    }

    if (auto pushed = values_.TryPushBack(entry); !pushed) {
        return pushed;
    }

    ++version_;
    return Result<void>::Success();
}

} // namespace rocks
