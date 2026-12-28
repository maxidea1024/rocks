#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 클립을 블렌드나 컴포지션에 놓을 수 없는 까닭이다(Docs/Design/AnimationBlend 10.3.2절,
// Docs/Design/AnimationComposition 13.8.3절). 가산 종류는 놓을 곳에 따라 다르므로 쓰는 쪽이 본다.
enum class AnimationClipProblem : uint8 {
    None,
    // 비었거나, 열린 클립이 아니다.
    NotClip,
    OtherSkeleton,
    // 가산 클립의 기준 클립이 풀리지 않거나 스켈레톤이 다르다.
    BaseClip,
    // 배율이 0이거나 유한하지 않다.
    Rate,
};

} // namespace rocks::editor
