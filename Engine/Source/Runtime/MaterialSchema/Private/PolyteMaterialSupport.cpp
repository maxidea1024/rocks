#include <MaterialSchema/PolyteMaterialSupport.h>

#include <MaterialSchema/MaterialShaderTraitsFixed.h>

namespace rocks::material {

PolyteMaterialSupport PolyteMaterialSupportOf(const MaterialShaderTraitsFixed& traits) noexcept {
    if (traits.domain == MaterialDomain::Volume) {
        return PolyteMaterialSupport::Unsupported;
    }

    if (traits.domain != MaterialDomain::Surface) {
        return PolyteMaterialSupport::Opaque;
    }

    const bool water =
        traits.shadingModels == 1u << static_cast<uint32>(ShadingModel::SingleLayerWater);
    if (water || traits.isSky) {
        return PolyteMaterialSupport::Unsupported;
    }

    switch (traits.blendMode) {
    case BlendMode::Opaque:
        return PolyteMaterialSupport::Opaque;
    case BlendMode::Masked:
        return PolyteMaterialSupport::Masked;
    default:
        return PolyteMaterialSupport::Unsupported;
    }
}

} // namespace rocks::material
