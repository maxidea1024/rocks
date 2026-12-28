#include <MaterialCook/MaterialCookTarget.h>
#include <TargetProfiles/TargetProfile.h>

// 쿠킹 번역 대상이다(Docs/Design/MaterialSystem 12.8절 MS3d3).
namespace rocks {

material::MaterialTranslationTarget
MakeMaterialTranslationTarget(material::MaterialQualityLevel quality,
                              const shader::ShaderFormatFacts& facts) noexcept {
    material::MaterialTranslationTarget target;
    target.quality = quality;
    target.isMobile = (facts.platformClasses & shader::ShaderPlatformClassMobile) != 0;
    target.isPc = (facts.platformClasses & shader::ShaderPlatformClassPc) != 0;
    target.isConsole = (facts.platformClasses & shader::ShaderPlatformClassConsole) != 0;
    if (facts.limits.samplers != 0) {
        target.maxSamplers = facts.limits.samplers;
    }

    target.dualSourceBlending = facts.dualSourceBlending;
    target.runtimeVirtualTextures = (facts.features & shader::ShaderFeaturePixelStorage) != 0;

    return target;
}

material::MaterialTranslationTarget MakeMaterialCookTarget(material::MaterialQualityLevel quality,
                                                           const shader::ShaderFormatFacts& facts,
                                                           const ShaderSettings& settings,
                                                           uint32 renderPaths) noexcept {
    material::MaterialTranslationTarget target = MakeMaterialTranslationTarget(quality, facts);
    target.clearCoatBottomNormal = settings.clearCoatBottomNormal;
    target.irisNormal = settings.irisNormal;
    target.forwardScreenSpaceReflections = settings.forwardScreenSpaceReflections;
    const uint32 paths = shader::ShaderRenderPathsForFormat(renderPaths, facts.features);
    if ((paths & shader::ShaderRenderPathDeferredLayered) != 0) {
        target.surfaceStorage = material::MaterialSurfaceStorage::Adaptive;
        target.surfaceBytesPerPixel = settings.layeredBytesPerPixel;
        target.surfaceClosuresPerPixel = settings.layeredClosuresPerPixel;
    }

    return target;
}

bool SameConsultedTarget(const material::MaterialTranslationTarget& left,
                         const material::MaterialTranslationTarget& right,
                         material::MaterialTargetFieldMask mask) noexcept {
    using material::MaterialTargetField;
    const auto read = [mask](MaterialTargetField field) noexcept {
        return (mask & material::ToMask(field)) != 0;
    };

    return (!read(MaterialTargetField::Quality) || left.quality == right.quality) &&
           (!read(MaterialTargetField::IsMobile) || left.isMobile == right.isMobile) &&
           (!read(MaterialTargetField::IsPc) || left.isPc == right.isPc) &&
           (!read(MaterialTargetField::IsConsole) || left.isConsole == right.isConsole) &&
           (!read(MaterialTargetField::MaxSamplers) || left.maxSamplers == right.maxSamplers) &&
           (!read(MaterialTargetField::Bindless) || left.bindless == right.bindless) &&
           (!read(MaterialTargetField::DistanceFields) ||
            left.distanceFields == right.distanceFields) &&
           (!read(MaterialTargetField::VirtualTexturing) ||
            left.virtualTexturing == right.virtualTexturing) &&
           (!read(MaterialTargetField::RayTracing) || left.rayTracing == right.rayTracing) &&
           (!read(MaterialTargetField::VirtualizedGeometry) ||
            left.virtualizedGeometry == right.virtualizedGeometry) &&
           (!read(MaterialTargetField::ProxyBake) || left.proxyBake == right.proxyBake) &&
           (!read(MaterialTargetField::LightBake) || left.lightBake == right.lightBake) &&
           (!read(MaterialTargetField::SimulateMobileForLowQuality) ||
            left.simulateMobileForLowQuality == right.simulateMobileForLowQuality) &&
           (!read(MaterialTargetField::SurfaceStorage) ||
            left.surfaceStorage == right.surfaceStorage) &&
           (!read(MaterialTargetField::SurfaceBytesPerPixel) ||
            left.surfaceBytesPerPixel == right.surfaceBytesPerPixel) &&
           (!read(MaterialTargetField::SurfaceClosuresPerPixel) ||
            left.surfaceClosuresPerPixel == right.surfaceClosuresPerPixel) &&
           (!read(MaterialTargetField::ClearCoatBottomNormal) ||
            left.clearCoatBottomNormal == right.clearCoatBottomNormal) &&
           (!read(MaterialTargetField::IrisNormal) || left.irisNormal == right.irisNormal) &&
           (!read(MaterialTargetField::DualSourceBlending) ||
            left.dualSourceBlending == right.dualSourceBlending) &&
           (!read(MaterialTargetField::ForwardScreenSpaceReflections) ||
            left.forwardScreenSpaceReflections == right.forwardScreenSpaceReflections) &&
           (!read(MaterialTargetField::RuntimeVirtualTextures) ||
            left.runtimeVirtualTextures == right.runtimeVirtualTextures);
}

} // namespace rocks
