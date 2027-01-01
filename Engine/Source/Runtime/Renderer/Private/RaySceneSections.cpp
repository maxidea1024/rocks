#include "RaySceneSections.h"

#include <MaterialSchema/MaterialSurfaceEnums.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/RayHitBins.h>
#include <Renderer/RenderMaterialTable.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/RaySceneLayout.h>

namespace rocks::render {

namespace {

// 빛이 표면 아래로 드나드는 머티리얼인가다(12.5절). 여러 겹 표면은 겹의 기능으로 안다.
bool ScattersBelowSurface(const material::MaterialShaderTraitsFixed& traits) noexcept {
    if (traits.surface.layeredShadingModels != 0) {
        return (traits.surface.features &
                material::SurfaceFeatureBit(material::SurfaceFeature::Sss)) != 0;
    }

    constexpr uint32 Models = 1u << static_cast<uint32>(ShadingModel::Subsurface) |
                              1u << static_cast<uint32>(ShadingModel::SubsurfaceProfile) |
                              1u << static_cast<uint32>(ShadingModel::Eye);
    return (traits.shadingModels & Models) != 0;
}

} // namespace

uint32 RayGeometryFlagsOf(const RenderMaterial* material, bool pathTraced) noexcept {
    if (material == nullptr || material->traits.domain != MaterialDomain::Surface ||
        SkyPassNeeded(material->traits)) {
        return RayGeometryHidden;
    }

    const bool water = SingleLayerWaterPassNeeded(material->traits);
    if (water && !pathTraced) {
        return RayGeometryHidden;
    }

    uint32 flags = water ? RayGeometryWater : 0u;
    if (material->traits.blendMode == BlendMode::Masked) {
        flags |= RayGeometryMasked;
    } else if (TranslucentPassNeeded(material->traits)) {
        flags |= RayGeometryTranslucent;
    }

    if (pathTraced && !water && ScattersBelowSurface(material->traits)) {
        flags |= RayGeometrySubsurface;
    }

    if (material->state.twoSided) {
        flags |= RayGeometryTwoSided;
    }

    // 물은 그림자를 드리우지 않는다(10.14.5절). 그림자 맵의 설정(castsShadow)은 보지 않는다. 그것은
    // 반투명이면 마스크처럼 드리우는가라서 색 있는 그림자가 사라진다.
    if (material->state.castsRayTracedShadow && !water &&
        material->traits.blendMode != BlendMode::Additive) {
        flags |= RayGeometryCastShadow;
    }

    return flags;
}

uint32 RaySectionFlagsOf(uint32 materialFlags, bool isVisible, bool castsShadow) noexcept {
    if (!isVisible) {
        return RayGeometryHidden;
    }

    return castsShadow ? materialFlags : materialFlags & ~uint32{RayGeometryCastShadow};
}

RayOpacityUse RayOpacityUseOf(uint32 sectionFlags, const RenderMaterial* material,
                              bool pathTraced) noexcept {
    constexpr uint32 Shading = RayGeometryTranslucent | RayGeometryCastShadow;
    if (material == nullptr) {
        return RayOpacityUse::None;
    }

    if (pathTraced && (sectionFlags & Shading) == Shading) {
        return RayTransmissionNeeded(material->traits) ? RayOpacityUse::Transmission
                                                       : RayOpacityUse::None;
    }

    return (sectionFlags & RayGeometryMasked) != 0 && RayOpacityNeeded(material->traits)
               ? RayOpacityUse::Mask
               : RayOpacityUse::None;
}

uint32 RayGeometryValueOf(uint32 flags, uint32 hitBin) noexcept {
    const uint32 number = hitBin == NoRayHitBin ? 0u : hitBin + 1u;
    return (flags & RayGeometryFlagMask) | number << RayGeometryBinShift;
}

namespace {

// 경로 추적의 광선에 보이는가다(10.2절). 반투명한 구획도 같다(10.13.1절). 간접광에 넣지 않는 설정은
// 경로 추적만 지킨다.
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
    constexpr uint32 NonOpaque =
        RayGeometryMasked | RayGeometryTranslucent | RayGeometryHidden | RayGeometryWater;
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
    // 물은 경로 추적의 광선에만 보인다.
    if (seen && (sectionFlags & RayGeometryWater) == 0) {
        traits.mask |= translucent ? RayMaskTranslucent : RayMaskOpaque | RayMaskOpaqueReflection;
    }

    traits.mask |= PathMaskOf(rowFlags);
    if ((rowFlags & RenderInstanceCastShadow) != 0 && (sectionFlags & RayGeometryCastShadow) != 0) {
        traits.mask |= translucent ? RayMaskTranslucentShadow : RayMaskOpaqueShadow;
    }

    traits.twoSided = traits.twoSided || (sectionFlags & RayGeometryTwoSided) != 0;
}

graphics::RayInstanceFlags RayInstanceFlagsOf(const RayInstanceTraits& traits) noexcept {
    using Flags = graphics::RayInstanceFlags;
    // 앞면은 반시계다. 거울상 변환이어도 두 API가 물체 공간에서 정하므로 뒤집지 않는다. 정점을
    // 물체 공간에서 거울상으로 놓은 것만 시계 방향이다(RYD18).
    return (traits.mirrored ? Flags::None : Flags::FrontCounterClockwise) |
           (traits.twoSided ? Flags::DisableTriangleCull : Flags::None) |
           (traits.forceNonOpaque ? Flags::ForceNonOpaque : Flags::None);
}

} // namespace rocks::render
