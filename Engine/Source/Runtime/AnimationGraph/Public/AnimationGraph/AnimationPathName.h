#pragma once

#include <Core/Text/StringView.h>

// 부르는 노드의 이름을 이은 경로다(Docs/Design/AnimationGraph 19.2절): "Upper/Aim/Locomotion".
// 부르는 노드, 입력 pose, 상태 기계, 파라미터의 이름은 이 규칙을 지킨다.
namespace rocks {

inline constexpr StringView AnimationPathSeparator = "/";

// 후처리 그래프의 경로가 시작하는 이름이다. 부르는 노드의 이름으로 쓸 수 없다.
inline constexpr StringView AnimationPostProcessPathName = "PostProcess";

// 이름에 경로를 나누는 글자가 들었는지다.
constexpr bool HasAnimationPathSeparator(StringView name) noexcept {
    for (const char letter : name) {
        if (letter == AnimationPathSeparator.Data()[0]) {
            return true;
        }
    }

    return false;
}

} // namespace rocks
