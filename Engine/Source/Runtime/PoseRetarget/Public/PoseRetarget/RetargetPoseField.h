#pragma once

#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>

namespace rocks {

// step의 정의에서 대상의 리타깃 pose를 이름으로 적는
// 칸이다(RetargetStepDefinition::TargetPoseField).
struct RetargetPoseField {
    // 프로필이 부르는 경로다. 예: settings.pose. 글자는 정적이어야 한다.
    StringView field;
    // 그 칸이다. 정의가 살아 있는 동안만 쓴다. 없으면 nullptr이다.
    Name* name = nullptr;
};

} // namespace rocks
