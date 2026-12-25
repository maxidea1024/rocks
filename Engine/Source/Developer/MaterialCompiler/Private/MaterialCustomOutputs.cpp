#include "Translation/CustomOutputTable.h"

#include <MaterialCompiler/MaterialCustomOutputs.h>

namespace rocks::material {

bool IsMaterialCustomOutputNode(StringView type) noexcept {
    return type == detail::CustomOutputCacheType || detail::FindCustomOutputKind(type) != nullptr;
}

} // namespace rocks::material
