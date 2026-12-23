#include "BakeContextTable.h"

#include "BakeCloudContextValues.h"

#include <MaterialSchema/MaterialContextValue.h>

namespace rocks::bake_material {

BakeContextTable::BakeContextTable(Allocator& allocator) noexcept : rules_(allocator) {
}

Result<void> BakeContextTable::Build(BakeMaterialUse use) noexcept {
    const usize count = material::MaterialContextValues().Size();
    if (auto sized = rules_.TryResize(count); !sized) {
        return sized;
    }

    use_ = use;
    for (usize index = 0; index < count; ++index) {
        const uint32 number = static_cast<uint32>(index);
        rules_[index] =
            use == BakeMaterialUse::Cloud ? CloudContextRule(number) : ContextRule(number);
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_material
