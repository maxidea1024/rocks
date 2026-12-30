#pragma once

#include <MotionWarping/MotionWarpEventSettings.h>
#include <MotionWarping/RootMotionScaleEventSettings.h>

namespace rocks {

class Skeleton;

// 구간 설정에서 어긴 규칙 하나의 문장이다(Docs/Design/MotionWarping 2.1절 "검증"). 없으면 null이다.
// 이벤트에 실은 설정은 쿠킹과 로드가 이미 보았으므로, 코드로 만든 설정에만 쓴다. skeleton이
// null이면 본이 있는지는 보지 않는다.
//
// 사용 예:
//   if (const char* problem = FindMotionWarpSettingsProblem(settings, nullptr)) {
//       Log::Warning(LogGame, "The warp window was not added: {Problem}", problem);
//   }
ROCKS_MOTIONWARPING_API const char*
FindMotionWarpSettingsProblem(const MotionWarpEventSettings& settings,
                              const Skeleton* skeleton) noexcept;
ROCKS_MOTIONWARPING_API const char*
FindMotionWarpSettingsProblem(const RootMotionScaleEventSettings& settings) noexcept;

} // namespace rocks
