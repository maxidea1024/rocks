#include <Plume/PlumeRibbonRendererProperties.h>

#include "PlumeRendererAttributeNames.h"

#include <Plume/PlumeRendererBoundsInput.h>
#include <Plume/PlumeRendererBoundsNames.h>

namespace rocks {

namespace {

// UE 기본 binding 이름(이름공간 없음 — 암시 Particles)과 타입 등록표 이름이다(UE InitBindings·
// NiagaraModule 속성 정의).
constexpr StringView RibbonTypePosition = "position";
constexpr StringView RibbonTypeColor = "color";
constexpr StringView RibbonTypeVec2 = "vec2";
constexpr StringView RibbonTypeVec3 = "vec3";
constexpr StringView RibbonTypeVec4 = "vec4";
constexpr StringView RibbonTypeFloat = "float";
constexpr StringView RibbonTypeId = "id";
constexpr StringView RibbonPositionRoot = "Position";
constexpr StringView RibbonColorRoot = "Color";
constexpr StringView RibbonVelocityRoot = "Velocity";
constexpr StringView RibbonNormalizedAgeRoot = "NormalizedAge";
constexpr StringView RibbonTwistRoot = "RibbonTwist";
constexpr StringView RibbonWidthRoot = "RibbonWidth";
constexpr StringView RibbonFacingRoot = "RibbonFacing";
constexpr StringView RibbonIdRoot = "RibbonID";
constexpr StringView RibbonLinkOrderRoot = "RibbonLinkOrder";
constexpr StringView RibbonMaterialRandomRoot = "MaterialRandom";
constexpr StringView RibbonDynamicMaterialParameterRoot = "DynamicMaterialParameter";
constexpr StringView RibbonDynamicMaterialParameter1Root = "DynamicMaterialParameter1";
constexpr StringView RibbonDynamicMaterialParameter2Root = "DynamicMaterialParameter2";
constexpr StringView RibbonDynamicMaterialParameter3Root = "DynamicMaterialParameter3";
constexpr StringView RibbonUvDistanceRoot = "RibbonUVDistance";
constexpr StringView RibbonU0OverrideRoot = "RibbonU0Override";
constexpr StringView RibbonV0RangeOverrideRoot = "RibbonV0RangeOverride";
constexpr StringView RibbonU1OverrideRoot = "RibbonU1Override";
constexpr StringView RibbonV1RangeOverrideRoot = "RibbonV1RangeOverride";
// linkOrderUseUniqueId가 더하는 이름이다(UE GetBoundAttributes AddUnique(UniqueID)).
constexpr StringView RibbonUniqueIdName = "Particles.UniqueID";

} // namespace

PlumeRibbonRendererProperties::PlumeRibbonRendererProperties(Allocator& allocator) noexcept
    : PlumeRendererProperties(allocator), materialParameters(allocator), customVertices(allocator),
      positionBinding(allocator, RibbonPositionRoot, RibbonTypePosition),
      colorBinding(allocator, RibbonColorRoot, RibbonTypeColor),
      velocityBinding(allocator, RibbonVelocityRoot, RibbonTypeVec3),
      normalizedAgeBinding(allocator, RibbonNormalizedAgeRoot, RibbonTypeFloat),
      ribbonTwistBinding(allocator, RibbonTwistRoot, RibbonTypeFloat),
      ribbonWidthBinding(allocator, RibbonWidthRoot, RibbonTypeFloat),
      ribbonFacingBinding(allocator, RibbonFacingRoot, RibbonTypeVec3),
      ribbonIdBinding(allocator, RibbonIdRoot, RibbonTypeId),
      ribbonLinkOrderBinding(allocator, RibbonLinkOrderRoot, RibbonTypeFloat),
      materialRandomBinding(allocator, RibbonMaterialRandomRoot, RibbonTypeFloat),
      dynamicMaterialBinding(allocator, RibbonDynamicMaterialParameterRoot, RibbonTypeVec4),
      dynamicMaterial1Binding(allocator, RibbonDynamicMaterialParameter1Root, RibbonTypeVec4),
      dynamicMaterial2Binding(allocator, RibbonDynamicMaterialParameter2Root, RibbonTypeVec4),
      dynamicMaterial3Binding(allocator, RibbonDynamicMaterialParameter3Root, RibbonTypeVec4),
      ribbonUvDistanceBinding(allocator, RibbonUvDistanceRoot, RibbonTypeFloat),
      u0OverrideBinding(allocator, RibbonU0OverrideRoot, RibbonTypeFloat),
      v0RangeOverrideBinding(allocator, RibbonV0RangeOverrideRoot, RibbonTypeVec2),
      u1OverrideBinding(allocator, RibbonU1OverrideRoot, RibbonTypeFloat),
      v1RangeOverrideBinding(allocator, RibbonV1RangeOverrideRoot, RibbonTypeVec2) {
}

const PlumeRibbonRendererProperties* PlumeRibbonRendererProperties::AsRibbon() const noexcept {
    return this;
}

int32 PlumeRibbonRendererProperties::WidthSegmentationCountClamped() const noexcept {
    if (widthSegmentationCount < MinWidthSegmentationCount) {
        return MinWidthSegmentationCount;
    }

    return widthSegmentationCount > MaxWidthSegmentationCount ? MaxWidthSegmentationCount
                                                              : widthSegmentationCount;
}

Result<bool> PlumeRibbonRendererProperties::MakeBoundsCalculator(
    const PlumeRendererBoundsInput& input, PlumeBoundsCalculator& out,
    PlumeRendererBoundsNames& names) const noexcept {
    (void)input;
    (void)names;
    // 소스 모드가 없어 늘 서술이 있다(UE FNiagaraBoundsCalculatorHelper<false, false, true>).
    out = PlumeBoundsCalculator();
    out.kind = PlumeBoundsCalculatorKind::Ribbon;
    return Result<bool>::Success(true);
}

const PlumeAttributeBinding*
PlumeRibbonRendererProperties::PreviousSource(usize index) const noexcept {
    const PlumeAttributeBinding* sources[PreviousBindingCount] = {
        &positionBinding, &ribbonWidthBinding, &ribbonFacingBinding, &ribbonTwistBinding};
    return index < PreviousBindingCount ? sources[index] : nullptr;
}

Result<void>
PlumeRibbonRendererProperties::CollectBoundAttributes(const PlumeRendererBindingContext& context,
                                                      Array<String>& out) const noexcept {
    if (auto base = PlumeRendererProperties::CollectBoundAttributes(context, out); !base) {
        return base;
    }

    const StringView emitter = context.sourceEmitterName;
    const PlumeRendererSourceMode mode = SourceMode();
    const PlumeAttributeBinding* bindings[] = {&positionBinding,         &colorBinding,
                                               &velocityBinding,         &normalizedAgeBinding,
                                               &ribbonTwistBinding,      &ribbonWidthBinding,
                                               &ribbonFacingBinding,     &ribbonIdBinding,
                                               &ribbonLinkOrderBinding,  &materialRandomBinding,
                                               &dynamicMaterialBinding,  &dynamicMaterial1Binding,
                                               &dynamicMaterial2Binding, &dynamicMaterial3Binding,
                                               &ribbonUvDistanceBinding, &u0OverrideBinding,
                                               &v0RangeOverrideBinding,  &u1OverrideBinding,
                                               &v1RangeOverrideBinding};
    for (const PlumeAttributeBinding* binding : bindings) {
        if (auto added = PlumeAddBoundAttribute(*binding, mode, emitter, out); !added) {
            return added;
        }
    }

    if (NeedsPreciseMotionVectors(context)) {
        for (usize index = 0; index < PreviousBindingCount; ++index) {
            if (auto added = PlumeAddPreviousAttribute(*PreviousSource(index), mode, emitter, out);
                !added) {
                return added;
            }
        }
    }

    if (linkOrderUseUniqueId) {
        if (auto added = PlumeAddAttributeName(RibbonUniqueIdName, out); !added) {
            return added;
        }
    }

    return PlumeAddMaterialAttributeNames(materialParameters, emitter, out);
}

Result<void>
PlumeRibbonRendererProperties::CollectPreviousAttributes(const PlumeRendererBindingContext& context,
                                                         Array<String>& out) const noexcept {
    if (!NeedsPreciseMotionVectors(context)) {
        return Result<void>::Success();
    }

    // Ribbon은 소스 모드가 없어 이전 binding도 늘 Particles로 만든다(UE GetCurrentSourceMode 기본).
    for (usize index = 0; index < PreviousBindingCount; ++index) {
        if (auto added = PlumeAddPreviousAttribute(*PreviousSource(index), SourceMode(),
                                                   context.sourceEmitterName, out);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
