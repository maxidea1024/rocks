#include "MaterialInstanceParameterKey.h"

#include <MaterialCompiler/MaterialStaticParameterValue.h>

namespace rocks::detail {

bool IsOverrideOf(const material::ParameterKey& key,
                  const MaterialInstanceParameter& parameter) noexcept {
    if (!material::IsStaticParameterType(parameter.type)) {
        return material::CompareParameterKeys(key, parameter.key) == 0;
    }

    const bool isLayered = material::IsLayerStaticScope(parameter.key.scope.kind);
    if (!(key.parameterId == parameter.key.parameterId) ||
        material::IsLayerStaticScope(key.scope.kind) != isLayered) {
        return false;
    }

    return !isLayered || (key.scope.kind == parameter.key.scope.kind &&
                          key.scope.layer == parameter.key.scope.layer);
}

bool IsFunctionOverrideOf(const material::ParameterKey& key,
                          const MaterialInstanceParameter& parameter) noexcept {
    // static 값은 소유 에셋을 이미 보지 않는다.
    return material::IsStaticParameterType(parameter.type)
               ? IsOverrideOf(key, parameter)
               : material::CompareParameterKeyParts(
                     key, key.ownerAssetId, parameter.key.parameterId, parameter.key.scope.kind,
                     parameter.key.scope.layer, parameter.key.scope.callPath.View()) == 0;
}

} // namespace rocks::detail
