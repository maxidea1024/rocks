#pragma once

#include <Base/Types.h>

namespace rocks {

// SkeletalMeshComponent에서 그래프가 맡는 일이다.
enum class SkeletalMeshGraphRole : uint8 {
    // animationMode가 AnimationGraph일 때의 주 재생이다.
    Main,
    // 재생이 끝난 pose를 고친다(Docs/Design/AnimationGraph 19.9절). 경로가 PostProcess로 시작한다.
    PostProcess
};

} // namespace rocks
