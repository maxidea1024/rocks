#include "BakeContextTable.h"

#include <MaterialSchema/MaterialContextValue.h>

namespace rocks::bake_material {

BakeContextTable::BakeContextTable(Allocator& allocator) noexcept : rules_(allocator) {
}

Result<void> BakeContextTable::Build() noexcept {
    const usize count = material::MaterialContextValues().Size();
    if (auto sized = rules_.TryResize(count); !sized) {
        return sized;
    }

    for (usize index = 0; index < count; ++index) {
        rules_[index] = ContextRule(static_cast<uint32>(index));
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_material
