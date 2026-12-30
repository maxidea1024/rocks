#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialLayerChildValues.h"

#include "../Instances/MaterialInstanceCreation.h"
#include "../Instances/MaterialInstanceRow.h"

#include <Core/Move.h>
#include <MaterialCompiler/MaterialStaticParameterValue.h>

namespace rocks::editor {

namespace {

using material::MaterialParameterType;
using material::ParameterScopeKind;

} // namespace

Result<void> CollectMaterialLayerChildValues(Span<const MaterialInstanceRow> rows,
                                             const MaterialLayerScope& scope,
                                             Array<MaterialParameterAssignment>& out) noexcept {
    for (const MaterialInstanceRow& row : rows) {
        const material::ParameterKey& key = row.parameter.key;
        if (row.kind != MaterialInstanceRowKind::Parameter || !row.own.isOverridden ||
            key.scope.kind != scope.kind || key.scope.layer != scope.layerId ||
            row.parameter.type == MaterialParameterType::DynamicBool) {
            continue;
        }

        MaterialParameterAssignment value(out.GetAllocator());
        value.parameter.type = row.parameter.type;
        value.parameter.key.ownerAssetId = key.ownerAssetId;
        value.parameter.key.parameterId = key.parameterId;
        value.value = row.own.value;
        if (!material::IsStaticParameterType(row.parameter.type) && !key.scope.callPath.IsEmpty()) {
            value.parameter.key.scope.kind = ParameterScopeKind::FunctionCall;
            if (auto copied =
                    value.parameter.key.scope.callPath.TryAppend(key.scope.callPath.View());
                !copied) {
                return copied;
            }
        }

        if (auto added = out.TryPushBack(Move(value)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
