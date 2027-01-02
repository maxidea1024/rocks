#include "BakeSurfaceSpaces.h"

#include "BakeSurfacePlan.h"

#include <IgnisCore/Scene/BakeSurfaceChannelInfo.h>

namespace rocks::bake_surface {

Result<BakeSurfaceSpaces>
ResolveBakeSurfaceSpaces(Allocator& allocator, const material::IrModule& module,
                         const material::MaterialTraitsDesc& traits,
                         const MaterialLightBakeSettings& settings,
                         const bake_material::BakeContextTable& table) noexcept {
    BakeSurfaceSpaces spaces;
    bake_material::BakeMaterialScan scan(allocator);
    for (uint32 index = 0; index < BakeSurfaceChannelCount; ++index) {
        // 이 채널만 떼어 낸 계획의 마지막 pass가 채널이 읽는 결과를 말한다.
        BakeSurfaceChannelUse channel;
        channel.*BakeSurfaceChannelTable[index].use = true;
        auto plan = MakeBakeSurfacePlan(module, traits, settings, channel);
        if (!plan) {
            return Result<BakeSurfaceSpaces>::Failure(plan.Error());
        }

        if (!plan.Value().instanceChannels.HasAny()) {
            continue;
        }

        const BakeSurfaceRoots& roots = plan.Value().passes[plan.Value().passCount - 1].roots;
        const material::IrValueId values[] = {roots.baseColor, roots.emissive,
                                              roots.normal,    roots.shadingModel,
                                              roots.opacity,   roots.opacityMask};
        if (auto scanned = ScanBakeMaterialValues(module, table, values, scan); !scanned) {
            return Result<BakeSurfaceSpaces>::Failure(scanned.Error());
        }

        if (!scan.readsInstance) {
            continue;
        }

        spaces.instanceChannels.*BakeSurfaceChannelTable[index].use = true;
        if (scan.derivative.HasValue() && !spaces.derivative.HasValue()) {
            spaces.derivative = scan.derivative.Value();
        }
    }

    return Result<BakeSurfaceSpaces>::Success(Move(spaces));
}

} // namespace rocks::bake_surface
