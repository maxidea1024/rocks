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
    case BakeMaterialUse::Hlod:
        break;
    }

    return BakeContextRule{BakeMaterialStatus::Contract, false};
}

} // namespace BakeContextTable_cpp

BakeContextTable::BakeContextTable(Allocator& allocator) noexcept : rules_(allocator) {
}

template <typename RuleOf>
Result<void> BakeContextTable::Fill(BakeMaterialUse use, RuleOf ruleOf) noexcept {
    const usize count = material::MaterialContextValues().Size();
    if (auto sized = rules_.TryResize(count); !sized) {
        return sized;
    }

    use_ = use;
    for (usize index = 0; index < count; ++index) {
        rules_[index] = ruleOf(static_cast<uint32>(index));
    }

    return Result<void>::Success();
}

Result<void> BakeContextTable::Build(BakeMaterialUse use, bool isStaticSky) noexcept {
    if (use == BakeMaterialUse::Hlod) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Fill(use, [use, isStaticSky](uint32 index) noexcept {
        return BakeContextTable_cpp::RuleOf(use, index, isStaticSky);
    });
}

Result<void> BakeContextTable::BuildHlod(const BakeHlodTargetFacts& facts) noexcept {
    return Fill(BakeMaterialUse::Hlod,
                [&facts](uint32 index) noexcept { return HlodContextRule(index, facts); });
}

} // namespace rocks::bake_material
