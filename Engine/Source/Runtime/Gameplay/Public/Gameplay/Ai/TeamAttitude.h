#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 한 team이 다른 team을 대하는 태도다(UE ETeamAttitude::Type — 값 순서 그대로,
// Docs/Design/AiRuntime 9.2절). perception 감각의 소속 filter가 이 값을 bit 번호로 쓴다.
ROCKS_ENUM()
enum class TeamAttitude : uint8 {
    Friendly = 0,
    Neutral = 1,
    Hostile = 2,
};

} // namespace rocks
