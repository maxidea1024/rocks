#pragma once

#include <Meta/Annotations.h>

namespace rocks {

class AnimationNodeInputs;
class SkeletalMeshComponent;

// 같은 Actor의 스켈레탈 메시가 재생하는 애니메이션 그래프에 값을 주는 컴포넌트다
// (Docs/Design/AnimationGraph 22.2절). IK의 목표처럼 그래프 파라미터로 줄 수 없는 값을 준다.
//
//   void MyGoals::ProvideAnimationInputs(const SkeletalMeshComponent& mesh,
//                                        AnimationNodeInputs& out) noexcept {
//       if (mesh.Handle() == target_) {
//           (void)out.Add(input_);   // input_은 멤버다. 평가가 끝날 때까지 살아 있어야 한다
//       }
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_INTERFACE(NativeOnly)
class ROCKS_WORLDINTEGRATION_API IAnimationInputSource {
    ROCKS_GENERATED_BODY()

public:
    // mesh의 그래프를 평가하기 바로 전에 부른다. 이런 값을 읽는 노드가 있는 그래프일 때만 부른다.
    // 후처리 그래프와 본 자리의 질의에도 따로 부르므로 한 프레임에 여러 번일 수 있고, 그때마다 같은
    // 값을 준다. out에 넣은 포인터는 평가가 끝날 때까지 살아 있어야 한다.
    //
    // Actor에 컴포넌트를 더하거나 지우지 않고, mesh의 자세를 묻지 않는다.
    virtual void ProvideAnimationInputs(const SkeletalMeshComponent& mesh,
                                        AnimationNodeInputs& out) noexcept = 0;

protected:
    ~IAnimationInputSource() = default;
};

} // namespace rocks
