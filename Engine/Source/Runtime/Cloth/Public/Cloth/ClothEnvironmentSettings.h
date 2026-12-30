#pragma once

#include <Base/Types.h>

namespace rocks {

// 환경 충돌 설정 기본값이다(UE [ClothSettings] EnvironmentCollisionPadding·Thickness·MaxShapes —
// EnvironmentalCollisions.cpp:23–37).
inline constexpr float ClothEnvironmentDefaultPadding = 2.0f;
inline constexpr float ClothEnvironmentDefaultThickness = 2.0f;
inline constexpr int32 ClothEnvironmentDefaultMaxShapes = 32;

// 환경 충돌 설정이다(Docs/Design/ClothSimulation 11.7.7절).
struct ClothEnvironmentSettings {
    // 질의 상자를 천 bounds보다 키우는 값(cm)이다. 밀어낸 뒤에도 형상을 다시 찾게 한다(질의 — CX7).
    float padding = ClothEnvironmentDefaultPadding;
    // 상자 반폭과 convex 평면에 더하는 두께(cm)다(모서리 있는 형상).
    float thickness = ClothEnvironmentDefaultThickness;
    // body 하나의 형상 수 상한이다. 넘으면 그 body를 쓰지 않는다(환경 충돌은 비싸다).
    int32 maxShapes = ClothEnvironmentDefaultMaxShapes;
};

} // namespace rocks
