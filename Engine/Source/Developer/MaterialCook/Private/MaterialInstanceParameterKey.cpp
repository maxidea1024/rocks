#include "MaterialInstanceParameterKey.h"

#include <MaterialCompiler/MaterialStaticParameterValue.h>

namespace rocks::detail {

bool IsOverrideOf(const material::ParameterKey& key,
                  const MaterialInstanceParameter& parameter) noexcept {
    const bool isStatic = parameter.type == material::MaterialParameterType::StaticSwitch ||
                          parameter.type == material::MaterialParameterType::StaticComponentMask ||
                          parameter.type == material::MaterialParameterType::StaticEnum;
    if (!isStatic) {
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

} // namespace rocks::detail
