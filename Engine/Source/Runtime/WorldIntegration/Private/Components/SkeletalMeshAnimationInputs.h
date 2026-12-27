#pragma once

namespace rocks {

class AnimationGraphInstance;
class AnimationNodeInputs;
class SkeletalMeshComponent;

// instance가 컴포넌트의 값을 쓰면(AnimationGraphInstance::UsesInputs) mesh의 Actor에 있는
// IAnimationInputSource 컴포넌트에 더한 순서로 물어 out에 모은다. out의 포인터는 이번 평가 동안만
// 유효하다(Docs/Design/AnimationGraph 22.2절).
void CollectAnimationInputs(const SkeletalMeshComponent& mesh,
                            const AnimationGraphInstance& instance,
                            AnimationNodeInputs& out) noexcept;

} // namespace rocks
