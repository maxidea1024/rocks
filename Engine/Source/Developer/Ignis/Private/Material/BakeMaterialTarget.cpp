#include "BakeMaterialTarget.h"

#include <MaterialCook/MaterialCookTarget.h>
#include <RenderData/MaterialEnums.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <TargetProfiles/TargetProfile.h>

namespace rocks::bake_material {

material::MaterialTranslationTarget
MakeBakeMaterialTarget(BakeMaterialUse use, const shader::ShaderFormatFacts& facts,
                       const ShaderSettings& settings) noexcept {
    material::MaterialTranslationTarget target = MakeMaterialCookTarget(
        material::MaterialQualityLevel::None, facts, settings, shader::ShaderRenderPathForwardPlus);
    target.lightBake = use == BakeMaterialUse::Surface;
    target.proxyBake = use == BakeMaterialUse::Hlod;
    target.runtimeVirtualTextures = false;
    return target;
}

} // namespace rocks::bake_material
