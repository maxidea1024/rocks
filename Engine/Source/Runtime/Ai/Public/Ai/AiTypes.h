#pragma once

#include <Base/NumericLimits.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// AI 공용 무효 값이다(UE FAISystem — Docs/Design/AiRuntime 2.1절). 무효 위치·회전은 세 성분이
// float 최댓값이다. blackboard Vector·Rotator key의 지운 값이고, 위치를 못 구했다는 표지로 쓴다.
//
// 사용 예:
//   if (!IsValidAiLocation(location)) { return false; }
inline constexpr double AiInvalidComponent = static_cast<double>(NumericLimits<float>::Max());
inline constexpr Vec3d AiInvalidLocation(AiInvalidComponent, AiInvalidComponent,
                                         AiInvalidComponent);
inline constexpr Rotator<double> AiInvalidRotation(AiInvalidComponent, AiInvalidComponent,
                                                   AiInvalidComponent);

// 무효 거리다(UE FAISystem::InvalidRange — sight 자동 성공 범위 등에서 "끔").
inline constexpr float AiInvalidRange = -1.0f;

// 세 성분이 모두 (-FLT_MAX, FLT_MAX) 안이면 유효한 위치다(UE FAISystem::IsValidLocation). NaN은
// 무효다.
constexpr bool IsValidAiLocation(const Vec3d& location) noexcept {
    return -AiInvalidComponent < location.x && location.x < AiInvalidComponent &&
           -AiInvalidComponent < location.y && location.y < AiInvalidComponent &&
           -AiInvalidComponent < location.z && location.z < AiInvalidComponent;
}

// 무효 회전과 정확히 다르면 유효한 회전이다(UE FAISystem::IsValidRotation).
constexpr bool IsValidAiRotation(const Rotator<double>& rotation) noexcept {
    return rotation != AiInvalidRotation;
}

} // namespace rocks
