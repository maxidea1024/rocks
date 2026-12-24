#include <Plume/PlumeSpriteRendererProperties.h>

#include "PlumeRendererAttributeNames.h"

#include <Plume/PlumeRendererBoundsInput.h>
#include <Plume/PlumeRendererBoundsNames.h>

namespace rocks {

namespace {

// UE 기본 binding 이름(이름공간 없음 — 암시 Particles)과 타입 등록표 이름이다(UE InitBindings·
// NiagaraModule 속성 정의).
constexpr StringView SpriteTypePosition = "position";
constexpr StringView SpriteTypeColor = "color";
constexpr StringView SpriteTypeVec2 = "vec2";
constexpr StringView SpriteTypeVec3 = "vec3";
constexpr StringView SpriteTypeVec4 = "vec4";
constexpr StringView SpriteTypeFloat = "float";
constexpr StringView SpriteTypeInt = "int";
constexpr StringView SpritePositionRoot = "Position";
constexpr StringView SpriteColorRoot = "Color";
constexpr StringView SpriteVelocityRoot = "Velocity";
constexpr StringView SpriteSpriteRotationRoot = "SpriteRotation";
constexpr StringView SpriteSpriteSizeRoot = "SpriteSize";
constexpr StringView SpriteSpriteFacingRoot = "SpriteFacing";
constexpr StringView SpriteSpriteAlignmentRoot = "SpriteAlignment";
constexpr StringView SpriteSubImageIndexRoot = "SubImageIndex";
constexpr StringView SpriteDynamicMaterialParameterRoot = "DynamicMaterialParameter";
constexpr StringView SpriteDynamicMaterialParameter1Root = "DynamicMaterialParameter1";
constexpr StringView SpriteDynamicMaterialParameter2Root = "DynamicMaterialParameter2";
constexpr StringView SpriteDynamicMaterialParameter3Root = "DynamicMaterialParameter3";
constexpr StringView SpriteCameraOffsetRoot = "CameraOffset";
constexpr StringView SpriteUVScaleRoot = "UVScale";
constexpr StringView SpritePivotOffsetRoot = "PivotOffset";
constexpr StringView SpriteMaterialRandomRoot = "MaterialRandom";
constexpr StringView SpriteAgeRoot = "Age";
constexpr StringView SpriteNormalizedAgeRoot = "NormalizedAge";
constexpr StringView SpriteVisibilityTagRoot = "VisibilityTag";

} // namespace

PlumeSpriteRendererProperties::PlumeSpriteRendererProperties(Allocator& allocator) noexcept
    : PlumeRendererProperties(allocator), materialParameters(allocator),
      positionBinding(allocator, SpritePositionRoot, SpriteTypePosition),
      colorBinding(allocator, SpriteColorRoot, SpriteTypeColor),
      velocityBinding(allocator, SpriteVelocityRoot, SpriteTypeVec3),
      spriteRotationBinding(allocator, SpriteSpriteRotationRoot, SpriteTypeFloat),
      spriteSizeBinding(allocator, SpriteSpriteSizeRoot, SpriteTypeVec2),
      spriteFacingBinding(allocator, SpriteSpriteFacingRoot, SpriteTypeVec3),
      spriteAlignmentBinding(allocator, SpriteSpriteAlignmentRoot, SpriteTypeVec3),
      subImageIndexBinding(allocator, SpriteSubImageIndexRoot, SpriteTypeFloat),
      dynamicMaterialBinding(allocator, SpriteDynamicMaterialParameterRoot, SpriteTypeVec4),
      dynamicMaterial1Binding(allocator, SpriteDynamicMaterialParameter1Root, SpriteTypeVec4),
      dynamicMaterial2Binding(allocator, SpriteDynamicMaterialParameter2Root, SpriteTypeVec4),
      dynamicMaterial3Binding(allocator, SpriteDynamicMaterialParameter3Root, SpriteTypeVec4),
      cameraOffsetBinding(allocator, SpriteCameraOffsetRoot, SpriteTypeFloat),
      uvScaleBinding(allocator, SpriteUVScaleRoot, SpriteTypeVec2),
      pivotOffsetBinding(allocator, SpritePivotOffsetRoot, SpriteTypeVec2),
      materialRandomBinding(allocator, SpriteMaterialRandomRoot, SpriteTypeFloat),
      customSortingBinding(allocator, SpriteAgeRoot, SpriteTypeFloat),
      normalizedAgeBinding(allocator, SpriteNormalizedAgeRoot, SpriteTypeFloat),
      rendererVisibilityTagBinding(allocator, SpriteVisibilityTagRoot, SpriteTypeInt),
      cutoutVertices(allocator) {
}

PlumeRendererSourceMode PlumeSpriteRendererProperties::SourceMode() const noexcept {
    return sourceMode;
}

const PlumeSpriteRendererProperties* PlumeSpriteRendererProperties::AsSprite() const noexcept {
    return this;
}

Result<bool> PlumeSpriteRendererProperties::MakeBoundsCalculator(
    const PlumeRendererBoundsInput& input, PlumeBoundsCalculator& out,
    PlumeRendererBoundsNames& names) const noexcept {
    (void)input;
    (void)names;
    if (sourceMode == PlumeRendererSourceMode::Emitter) {
        return Result<bool>::Success(false);
    }

    out = PlumeBoundsCalculator();
    out.kind = PlumeBoundsCalculatorKind::Sprite;
    return Result<bool>::Success(true);
}

const PlumeAttributeBinding*
PlumeSpriteRendererProperties::PreviousSource(usize index) const noexcept {
    const PlumeAttributeBinding* sources[PreviousBindingCount] = {
        &positionBinding,     &velocityBinding,        &spriteRotationBinding, &spriteSizeBinding,
        &spriteFacingBinding, &spriteAlignmentBinding, &cameraOffsetBinding,   &pivotOffsetBinding};
    return index < PreviousBindingCount ? sources[index] : nullptr;
}

Result<void>
PlumeSpriteRendererProperties::CollectBoundAttributes(const PlumeRendererBindingContext& context,
                                                      Array<String>& out) const noexcept {
    if (auto base = PlumeRendererProperties::CollectBoundAttributes(context, out); !base) {
        return base;
    }

    const StringView emitter = context.sourceEmitterName;
    const PlumeAttributeBinding* bindings[] = {&positionBinding,
                                               &colorBinding,
                                               &velocityBinding,
                                               &spriteRotationBinding,
                                               &spriteSizeBinding,
                                               &spriteFacingBinding,
                                               &spriteAlignmentBinding,
                                               &subImageIndexBinding,
                                               &dynamicMaterialBinding,
                                               &dynamicMaterial1Binding,
                                               &dynamicMaterial2Binding,
                                               &dynamicMaterial3Binding,
                                               &cameraOffsetBinding,
                                               &uvScaleBinding,
                                               &pivotOffsetBinding,
                                               &materialRandomBinding,
                                               &customSortingBinding,
                                               &normalizedAgeBinding,
                                               &rendererVisibilityTagBinding};
    for (const PlumeAttributeBinding* binding : bindings) {
        if (auto added = PlumeAddBoundAttribute(*binding, sourceMode, emitter, out); !added) {
            return added;
        }
    }

    if (NeedsPreciseMotionVectors(context)) {
        for (usize index = 0; index < PreviousBindingCount; ++index) {
            if (auto added =
                    PlumeAddPreviousAttribute(*PreviousSource(index), sourceMode, emitter, out);
                !added) {
                return added;
            }
        }
    }

    return PlumeAddMaterialAttributeNames(materialParameters, emitter, out);
}

Result<void>
PlumeSpriteRendererProperties::CollectPreviousAttributes(const PlumeRendererBindingContext& context,
                                                         Array<String>& out) const noexcept {
    if (!NeedsPreciseMotionVectors(context)) {
        return Result<void>::Success();
    }

    for (usize index = 0; index < PreviousBindingCount; ++index) {
        if (auto added = PlumeAddPreviousAttribute(*PreviousSource(index), sourceMode,
                                                   context.sourceEmitterName, out);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
