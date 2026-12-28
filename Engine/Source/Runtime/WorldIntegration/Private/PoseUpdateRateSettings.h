#pragma once

#include <Config/CVar.h>

// 화면 크기로 정하는 pose 계산 간격의 CVar다(Docs/Design/AnimationBudget 6.4절). 정의와 등록은
// WorldIntegrationSettings.cpp에 있다.
namespace rocks::pose_update_rate_settings {

inline constexpr bool DefaultEnabled = true;
inline constexpr double DefaultVisibilityMargin = 500.0;
inline constexpr bool DefaultInterpolation = true;

extern CVar<bool> EnabledVar;
extern CVar<double> VisibilityMarginVar;
extern CVar<bool> InterpolationVar;
extern CVar<bool> DebugDrawVar;
extern CVar<int32> DebugForceIntervalVar;
extern CVar<bool> DebugForceInterpolationVar;

// 지금 값이다. 설정 문맥 없이 장면을 만드는 호스트(시험·도구)에서는 기본값이다.
bool IsEnabled() noexcept;
// 화면 밖의 메시를 화면에 있는 것으로 보는 거리다(cm).
double VisibilityMargin() noexcept;
bool Interpolates() noexcept;
bool Draws() noexcept;
int32 ForcedInterval() noexcept;
bool ForcesInterpolation() noexcept;

} // namespace rocks::pose_update_rate_settings
