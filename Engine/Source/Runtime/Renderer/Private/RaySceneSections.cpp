#include "RaySceneSections.h"

#include <RenderData/SceneChangeList.h>
#include <Renderer/RayHitBins.h>
#include <Renderer/RenderMaterialTable.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/RaySceneLayout.h>

namespace rocks::render {

uint32 RayGeometryFlagsOf(const RenderMaterial* material) noexcept {
    if (material == nullptr || material->traits.domain != MaterialDomain::Surface ||
        SkyPassNeeded(material->traits) || SingleLayerWaterPassNeeded(material->traits)) {
        return RayGeometryHidden;
    }

    uint32 flags = 0;
    if (material->traits.blendMode == BlendMode::Masked) {
        flags |= RayGeometryMasked;
    } else if (TranslucentPassNeeded(material->traits)) {
        flags |= RayGeometryTranslucent;
    }

    if (material->state.twoSided) {
        flags |= RayGeometryTwoSided;
    }

    if (material->state.castsShadow && material->traits.blendMode != BlendMode::Additive) {
        flags |= RayGeometryCastShadow;
    }

    return flags;
}

uint32 RayGeometryValueOf(uint32 flags, uint32 hitBin) noexcept {
    const uint32 number = hitBin == NoRayHitBin ? 0u : hitBin + 1u;
    return (flags & RayGeometryFlagMask) | number << RayGeometryBinShift;
}

namespace {

// 경로 추적의 광선에 보이는가다(10.2절). 간접광에 넣지 않는 설정은 경로 추적만 지킨다.
uint32 PathMaskOf(uint32 rowFlags) noexcept {
    const bool visible = (rowFlags & RenderInstanceVisible) != 0;
    uint32 mask = 0;
    if (visible && (rowFlags & RenderInstanceNoMainPass) == 0) {
        mask |= RayMaskCamera;
    }

    if (visible ? (rowFlags & RenderInstanceNoDynamicIndirect) == 0
                : (rowFlags & RenderInstanceIndirectWhileHidden) != 0) {
        mask |= RayMaskPathIndirect;
    }

    return mask;
}

} // namespace

void AddRaySection(uint32 sectionFlags, uint32 rowFlags, bool first, uint32& firstFlags,
                   RayInstanceTraits& traits) noexcept {
    constexpr uint32 NonOpaque = RayGeometryMasked | RayGeometryTranslucent | RayGeometryHidden;
    if (first) {
        firstFlags = sectionFlags;
    }

    // 구획마다 그림자 설정이나 양면 여부가 다르면 광선이 구획을 봐야 한다.
    traits.forceNonOpaque =
        traits.forceNonOpaque || (sectionFlags & NonOpaque) != 0 ||
        ((sectionFlags ^ firstFlags) & (RayGeometryCastShadow | RayGeometryTwoSided)) != 0;
    if ((sectionFlags & RayGeometryHidden) != 0) {
        return;
    }

    const bool translucent = (sectionFlags & RayGeometryTranslucent) != 0;
    const bool seen = (rowFlags & (RenderInstanceVisible | RenderInstanceIndirectWhileHidden)) != 0;
    if (seen) {
        traits.mask |= translucent ? RayMaskTranslucent : RayMaskOpaque | RayMaskOpaqueReflection;
    }

    if (!translucent) {
        traits.mask |= PathMaskOf(rowFlags);
    }

    if ((rowFlags & RenderInstanceCastShadow) != 0 && (sectionFlags & RayGeometryCastShadow) != 0) {
        traits.mask |= translucent ? RayMaskTranslucentShadow : RayMaskOpaqueShadow;
    }

    traits.twoSided = traits.twoSided || (sectionFlags & RayGeometryTwoSided) != 0;
}

graphics::RayInstanceFlags RayInstanceFlagsOf(const RayInstanceTraits& traits) noexcept {
    using Flags = graphics::RayInstanceFlags;
    // 앞면은 늘 반시계다. 거울상 변환이어도 두 API가 물체 공간에서 정하므로 뒤집지 않는다(RYD18).
    return Flags::FrontCounterClockwise |
           (traits.twoSided ? Flags::DisableTriangleCull : Flags::None) |
           (traits.forceNonOpaque ? Flags::ForceNonOpaque : Flags::None);
}

} // namespace rocks::render
