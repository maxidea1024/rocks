#include "BakeContextTable.h"

#include "BakeCloudContextValues.h"
#include "BakeSkyContextValues.h"

#include <MaterialSchema/MaterialContextValue.h>

namespace rocks::bake_material {

namespace BakeContextTable_cpp {

BakeContextRule RuleOf(BakeMaterialUse use, uint32 index, bool isStaticSky) noexcept {
    switch (use) {
    case BakeMaterialUse::Surface:
        return ContextRule(index);
    case BakeMaterialUse::Cloud:
        return CloudContextRule(index);
    case BakeMaterialUse::Sky:
        return SkyContextRule(index, isStaticSky);
    }

    return BakeContextRule{BakeMaterialStatus::Contract, false};
}

} // namespace BakeContextTable_cpp

BakeContextTable::BakeContextTable(Allocator& allocator) noexcept : rules_(allocator) {
}

Result<void> BakeContextTable::Build(BakeMaterialUse use, bool isStaticSky) noexcept {
    const usize count = material::MaterialContextValues().Size();
    if (auto sized = rules_.TryResize(count); !sized) {
        return sized;
    }

    use_ = use;
    for (usize index = 0; index < count; ++index) {
        rules_[index] = BakeContextTable_cpp::RuleOf(use, static_cast<uint32>(index), isStaticSky);
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_material
