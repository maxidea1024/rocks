#pragma once

#include <Core/Text/StringView.h>

namespace rocks {

// 템플릿의 리타깃 사슬 하나다. 본은 템플릿의 이름이다.
struct RigTemplateChain {
    StringView name;
    StringView startBone;
    StringView endBone;
    // 자동 IK가 끝 본에 만들 목표다. 없으면 비어 있다.
    StringView goal{};
};

} // namespace rocks
