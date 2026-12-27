#include "Translation/CustomOutputState.h"

#include <MaterialCompiler/MaterialCustomOutputs.h>
#include <MaterialSchema/MaterialNodeSnapshot.h>
#include <MaterialSchema/MaterialSchemaModule.h>

namespace rocks::material {

bool IsMaterialCustomOutputNode(StringView type, const MaterialNodeSnapshot* nodes) noexcept {
    if (type == detail::CustomOutputCacheType) {
        return true;
    }

    for (const MaterialCustomOutputKind& kind : BuiltinMaterialCustomOutputs()) {
        if (type == kind.type) {
            return true;
        }
    }

    return nodes != nullptr && nodes->FindRegisteredCustomOutput(type) != nullptr;
}

} // namespace rocks::material
