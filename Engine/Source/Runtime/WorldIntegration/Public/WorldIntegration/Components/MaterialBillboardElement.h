#pragma once

#include <Core/Result.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <Material/MaterialBase.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// MaterialBillboardComponent가 그리는 사각형 하나다(Docs/Design/EngineRuntime 48.2절 — UE
// FMaterialSpriteElement). UE의 BaseSizeX는 설명과 달리 세로 반 크기다. 여기서는 실제 방향대로
// 이름을 지었다(BaseSizeX = halfHeight, BaseSizeY = halfWidth).
//
// 사용 예:
//   MaterialBillboardElement glow(allocator);
//   (void)glow.material.TryAssign(glowMaterial, {});
//   glow.halfHeight = 50.0f;
//   glow.halfWidth = 50.0f;
//
// 수명: 할당기는 이 값보다 오래 살아야 한다.
ROCKS_STRUCT()
struct ROCKS_WORLDINTEGRATION_API MaterialBillboardElement {
    ROCKS_GENERATED_BODY()

    static constexpr float DefaultHalfSize = 32.0f;

    explicit MaterialBillboardElement(Allocator& allocator) noexcept
        : material(allocator), distanceToSizeCurve(allocator), distanceToOpacityCurve(allocator) {
    }

    // other를 깊게 복사한다(실패하면 그대로). 오류: 할당 실패.
    Result<void> TryCopyFrom(const MaterialBillboardElement& other) noexcept;

    // 오류: 음수나 유한하지 않은 크기, 잘못된 참조면 InvalidArgument.
    Result<void> CheckValues() const noexcept;

    // 없으면 이 사각형을 그리지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Element",
                   Help = "Material drawn on the quad. Without it the quad is not drawn.")
    SoftObjectRef<MaterialBase> material;
    ROCKS_PROPERTY(Edit, Category = "Element", Min = 0,
                   Help = "Half of the height. In centimeters, or relative to the screen.")
    float halfHeight = DefaultHalfSize;
    ROCKS_PROPERTY(Edit, Category = "Element", Min = 0,
                   Help = "Half of the width. In centimeters, or relative to the screen.")
    float halfWidth = DefaultHalfSize;
    // 화면 기준이면 거리가 달라져도 화면에서 크기가 같다.
    ROCKS_PROPERTY(Edit, Category = "Element",
                   Help = "Keep the same size on the screen at any distance.")
    bool sizeIsInScreenSpace = false;
    ROCKS_PROPERTY(Edit, Category = "Element",
                   Help = "Scales the size by the distance from the camera in centimeters.")
    SoftObjectRef<FloatCurveAsset> distanceToSizeCurve;
    ROCKS_PROPERTY(Edit, Category = "Element",
                   Help = "Scales the vertex color alpha by the distance from the camera in "
                          "centimeters.")
    SoftObjectRef<FloatCurveAsset> distanceToOpacityCurve;
};

} // namespace rocks
