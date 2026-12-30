#include <MaterialSchema/MaterialParameterCopy.h>
#include <MaterialSchema/MaterialParameterInfo.generated.h>
#include <MaterialSchema/ParameterKey.generated.h>
#include <Object/ValueCopy.h>

namespace rocks::material {

Result<Array<MaterialParameterInfo>>
TryCopyMaterialParameters(Span<const MaterialParameterInfo> parameters,
                          Allocator& allocator) noexcept {
    using Copy = Result<Array<MaterialParameterInfo>>;
    Array<MaterialParameterInfo> copy(allocator);
    if (auto reserved = copy.TryEnsureCapacity(parameters.Size()); !reserved) {
        return Copy::Failure(reserved.Error());
    }

    for (const MaterialParameterInfo& parameter : parameters) {
        (void)copy.TryEmplaceBack(allocator);
        if (auto copied = rocks::detail::TryCopyValue(copy.Last(), parameter, allocator); !copied) {
            return Copy::Failure(copied.Error());
        }
    }

    return Copy::Success(Move(copy));
}

Result<void> CopyMaterialParameterValues(Span<const MaterialParameterInfo> parameters,
                                         Span<MaterialParameterValue> values) noexcept {
    if (parameters.Size() != values.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < parameters.Size(); ++index) {
        for (usize component = 0; component < MaterialParameterComponents; ++component) {
            values[index].values[component] = parameters[index].defaults[component];
        }

        values[index].texture = parameters[index].texture;
    }

    return Result<void>::Success();
}

Result<void> ApplyMaterialParameterValues(Span<const MaterialParameterValue> values,
                                          Span<MaterialParameterInfo> parameters) noexcept {
    if (parameters.Size() != values.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < parameters.Size(); ++index) {
        for (usize component = 0; component < MaterialParameterComponents; ++component) {
            parameters[index].defaults[component] = values[index].values[component];
        }

        parameters[index].texture = values[index].texture;
    }

    return Result<void>::Success();
}

} // namespace rocks::material
