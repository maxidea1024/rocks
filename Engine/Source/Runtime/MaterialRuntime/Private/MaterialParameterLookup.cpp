#include <MaterialRuntime/MaterialParameterLookup.h>

namespace rocks::material {

Result<uint32> FindMaterialParameter(Span<const MaterialParameterInfo> parameters,
                                     const ParameterKey& key) noexcept {
    usize low = 0;
    usize high = parameters.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const int32 order = CompareParameterKeys(parameters[middle].key, key);
        if (order == 0) {
            return Result<uint32>::Success(static_cast<uint32>(middle));
        }

        if (order < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return Result<uint32>::Failure(ErrorCode::NotFound);
}

Result<uint32> FindMaterialParameter(Span<const MaterialParameterInfo> parameters,
                                     Name name) noexcept {
    usize found = parameters.Size();
    for (usize index = 0; index < parameters.Size(); ++index) {
        const MaterialParameterInfo& parameter = parameters[index];
        if (parameter.key.scope.kind != ParameterScopeKind::Global || parameter.name != name) {
            continue;
        }

        if (found != parameters.Size()) {
            return Result<uint32>::Failure(ErrorCode::InvalidArgument);
        }

        found = index;
    }

    if (found != parameters.Size()) {
        return Result<uint32>::Success(static_cast<uint32>(found));
    }

    // 다른 pool의 이름은 글자가 같아도 같지 않다 — 없다고 하지 않고 문맥 오류로 알린다.
    for (const MaterialParameterInfo& parameter : parameters) {
        if (name.kind == NameKind::Normal && parameter.name.kind == NameKind::Normal &&
            parameter.name.domain != name.domain) {
            return Result<uint32>::Failure(ErrorCode::WrongContext);
        }
    }

    return Result<uint32>::Failure(ErrorCode::NotFound);
}

} // namespace rocks::material
