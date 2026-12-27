#pragma once

#include <AnimationGraph/AnimationPathTarget.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class NamePool;

// 경로를 마지막 이름에서 나눈 것이다(Docs/Design/AnimationGraph 19.8절).
struct AnimationPathParts {
    // 그래프의 경로다. 주 그래프면 비어 있다.
    Name graph;
    // 그 그래프에 있는 것의 이름이다.
    Name name;
};

// "Upper/Aim/Recoil"을 "Upper/Aim"과 "Recoil"로 나눈다. 이름을 새로 만들지 않는다. 오류: 나눈
// 이름이 없거나 '/'의 앞이나 뒤가 비었음 NotFound, NamePool의 오류.
Result<AnimationPathParts> SplitAnimationPath(NamePool& names, Name path) noexcept;

} // namespace rocks
