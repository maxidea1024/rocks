#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 모양 감쇠의 열거형이다(Docs/Design/InputActions 10.2절, UE Attenuation.h). 값은 소리 쪽의
// SoundAttenuationShape·SoundDistanceModel·SoundNaturalFalloffMode와 같다.
namespace rocks {

// 감쇠가 시작되는 모양이다(UE EAttenuationShape). 모양마다 크기(extents) 성분의 뜻이 다르다.
ROCKS_ENUM()
enum class AttenuationShape : uint8 {
    // X = 반경(cm).
    Sphere = 0,
    // X = 반높이, Y = 반지름(cm).
    Capsule = 1,
    // X·Y·Z = 반폭(cm).
    Box = 2,
    // X = 길이(cm), Y = 반각(도), Z = 각도 falloff(도).
    Cone = 3
};

// 모양 밖의 거리에서 세기를 정하는 방법이다(UE EAttenuationDistanceModel).
ROCKS_ENUM()
enum class AttenuationModel : uint8 {
    Linear = 0,
    Logarithmic = 1,
    Inverse = 2,
    LogReverse = 3,
    NaturalSound = 4,
    // 사용자 커브를 쓴다.
    Custom = 5
};

// NaturalSound가 falloff 거리 밖에서 하는 일이다(UE ENaturalSoundFalloffMode).
ROCKS_ENUM()
enum class NaturalFalloffMode : uint8 {
    // falloff에서의 값을 유지한다.
    Hold = 0,
    // 0이다.
    Silent = 1,
    // 같은 기울기로 계속 줄어든다.
    Continues = 2
};

// 감쇠 모양의 기본 반경(cm — UE AttenuationShapeExtents (400, 0, 0))이다.
inline constexpr float DefaultShapeAttenuationRadius = 400.0f;
// 원뿔 각도의 상한(도)이다.
inline constexpr float MaxShapeAttenuationAngle = 180.0f;

} // namespace rocks
