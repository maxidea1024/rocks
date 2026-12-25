#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Text/Name.h>

namespace rocks {

// 이어질 섹션이 없음을 뜻하는 섹션 번호다.
inline constexpr uint32 AnimationCompositionNoSection = NumericLimits<uint32>::Max();

// AnimationCompositionTimeline의 섹션 하나다. 시간은 타임라인 기준 초이고 start < end다.
struct AnimationCompositionTimelineSection {
    Name name;
    float start = 0.0f;
    float end = 0.0f;
    // 정방향으로 끝에 닿으면 갈 섹션이다(없으면 AnimationCompositionNoSection).
    uint32 next = AnimationCompositionNoSection;
    // 역방향으로 시작에 닿으면 갈 섹션이다. 이 섹션을 next로 가리키는 것 가운데 뒤에 놓인 것이다.
    uint32 previous = AnimationCompositionNoSection;
};

} // namespace rocks
