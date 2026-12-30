#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// Vectors 범주 노드 속성의 열거다(Docs/Design/MaterialSystem 19.13.2절). 값 번호와 뜻은
// UE 5.8 열거와 같고 이름은 UE 접두를 뗀 나머지다. UE의 숨은 값과 _MAX 표지는 두지 않는다. 저장
// 형식이라 바꾸지 않는다.
namespace rocks::material {

// BoundsType 값이다(UE EMaterialExpressionBoundsType —
// RE/Public/Materials/MaterialExpressionBounds.h).
ROCKS_ENUM()
enum class BoundsType : uint8 {
    InstanceLocal = 0,
    ObjectLocal = 1,
    PreSkinnedLocal ROCKS_ENUMERATOR(DisplayName = "Pre-Skinned Local") = 2
};

// PositionOrigin 값이다(UE EPositionOrigin — RE/Public/Materials/MaterialExpression.h).
ROCKS_ENUM()
enum class PositionOrigin : uint8 {
    Absolute ROCKS_ENUMERATOR(DisplayName = "Absolute World Position") = 0,
    CameraRelative ROCKS_ENUMERATOR(DisplayName = "Camera Relative World Position") = 1
};

// PositionTransformSpace 값이다(UE EMaterialPositionTransformSource —
// RE/Public/Materials/MaterialExpressionTransformPosition.h).
ROCKS_ENUM()
enum class PositionTransformSpace : uint8 {
    Local ROCKS_ENUMERATOR(DisplayName = "Local Space") = 0,
    World ROCKS_ENUMERATOR(DisplayName = "Absolute World Space") = 1,
    PeriodicWorld ROCKS_ENUMERATOR(DisplayName = "Periodic World Space") = 2,
    TranslatedWorld ROCKS_ENUMERATOR(DisplayName = "Camera Relative World Space") = 3,
    FirstPersonTranslatedWorld
    ROCKS_ENUMERATOR(DisplayName = "First Person Space (Camera Relative World Space)") = 4,
    View ROCKS_ENUMERATOR(DisplayName = "View Space") = 5,
    Camera ROCKS_ENUMERATOR(DisplayName = "Camera Space") = 6,
    // UE TRANSFORMPOSSOURCE_Particle(UMETA(Hidden) — 저장된 에셋에는 나온다).
    Particle ROCKS_ENUMERATOR(DisplayName = "Mesh Particle Space") = 7,
    Instance ROCKS_ENUMERATOR(DisplayName = "Instance & Particle Space") = 8
};

// VectorTransformDestination 값이다(UE EMaterialVectorCoordTransform —
// RE/Public/Materials/MaterialExpressionTransform.h).
ROCKS_ENUM()
enum class VectorTransformDestination : uint8 {
    Tangent ROCKS_ENUMERATOR(DisplayName = "Tangent Space") = 0,
    Local ROCKS_ENUMERATOR(DisplayName = "Local Space") = 1,
    World ROCKS_ENUMERATOR(DisplayName = "World Space") = 2,
    View ROCKS_ENUMERATOR(DisplayName = "View Space") = 3,
    Camera ROCKS_ENUMERATOR(DisplayName = "Camera Space") = 4,
    // UE TRANSFORM_ParticleWorld(UMETA(Hidden) — 저장된 에셋에는 나온다).
    ParticleWorld ROCKS_ENUMERATOR(DisplayName = "Mesh particle space") = 5,
    Instance ROCKS_ENUMERATOR(DisplayName = "Instance & Particle Space") = 6
};

// VectorTransformSource 값이다(UE EMaterialVectorCoordTransformSource —
// RE/Public/Materials/MaterialExpressionTransform.h).
ROCKS_ENUM()
enum class VectorTransformSource : uint8 {
    Tangent ROCKS_ENUMERATOR(DisplayName = "Tangent Space") = 0,
    Local ROCKS_ENUMERATOR(DisplayName = "Local Space") = 1,
    World ROCKS_ENUMERATOR(DisplayName = "World Space") = 2,
    View ROCKS_ENUMERATOR(DisplayName = "View Space") = 3,
    Camera ROCKS_ENUMERATOR(DisplayName = "Camera Space") = 4,
    // UE TRANSFORMSOURCE_ParticleWorld(UMETA(Hidden) — 저장된 에셋에는 나온다).
    ParticleWorld ROCKS_ENUMERATOR(DisplayName = "Mesh particle space") = 5,
    Instance ROCKS_ENUMERATOR(DisplayName = "Instance & Particle Space") = 6
};

} // namespace rocks::material
