#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// Constants 범주 노드 속성의 열거다(Docs/Design/MaterialSystem 19.13.2절). 값 번호와 뜻은
// UE 5.8 열거와 같고 이름은 UE 접두를 뗀 나머지다. UE의 숨은 값과 _MAX 표지는 두지 않는다. 저장
// 형식이라 바꾸지 않는다.
namespace rocks::material {

// ExposedViewProperty 값이다(UE EMaterialExposedViewProperty —
// RE/Public/Materials/MaterialExpressionViewProperty.h).
ROCKS_ENUM()
enum class ExposedViewProperty : uint8 {
    BufferSize ROCKS_ENUMERATOR(DisplayName = "Render Target Size") = 0,
    FieldOfView = 1,
    TanHalfFieldOfView ROCKS_ENUMERATOR(DisplayName = "Tan(0.5 * Field Of View)") = 2,
    ViewSize = 3,
    ViewPosition = 4,
    CameraPosition = 5,
    ViewportOffset = 6,
    TemporalSampleCount = 7,
    TemporalSampleIndex = 8,
    TemporalSampleOffset = 9,
    RuntimeVirtualTextureOutputLevel = 10,
    RuntimeVirtualTextureOutputDerivative = 11,
    PreExposure ROCKS_ENUMERATOR(DisplayName = "Pre-Exposure") = 12,
    RuntimeVirtualTextureMaxLevel = 13,
    ResolutionFraction ROCKS_ENUMERATOR(DisplayName = "ScreenPercentage / 100") = 14,
    PostVolumeUserFlags ROCKS_ENUMERATOR(DisplayName = "Post Process Volume User Flags") = 15,
    FirstPersonFieldOfView = 16,
    FirstPersonTanHalfFieldOfView
    ROCKS_ENUMERATOR(DisplayName = "Tan(0.5 * First Person Field Of View)") = 17,
    FirstPersonScale = 18,
    NearPlane ROCKS_ENUMERATOR(DisplayName = "View Near Plane") = 19
};

} // namespace rocks::material
