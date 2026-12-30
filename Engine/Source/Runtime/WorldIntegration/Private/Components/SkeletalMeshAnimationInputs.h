#pragma once

#include <WorldIntegration/Components/AnimationTickPrerequisites.h>
#include <WorldIntegration/Components/ParentMeshPoseInput.h>

namespace rocks {

class AnimationGraphInstance;
class AnimationNodeInputs;
class SkeletalMeshComponent;

// 스켈레탈 메시가 스스로 주는 값의 자리다. 평가가 끝날 때까지 살아 있어야 한다.
struct AnimationInputStorage {
    ParentMeshPoseInput parentMesh;
    // 값을 준 컴포넌트들이 이번 Tick을 끝내야 하는 것이다.
    AnimationTickPrerequisites waits;
};

// 부착 부모를 거슬러 올라가 처음 만나는 스켈레탈 메시다. 없으면 null이다.
ObjectHandle FindParentMesh(const SkeletalMeshComponent& mesh) noexcept;

// instance가 컴포넌트의 값을 쓰면(AnimationGraphInstance::UsesInputs) 붙어 있는 메시의 자세를
// 넣고, mesh의 Actor에 있는 IAnimationInputSource 컴포넌트에 더한 순서로 물어 out에 모은다. out의
// 포인터는 이번 평가 동안만 유효하다(Docs/Design/AnimationGraph 22.2절). 쓰지 않는 그래프면
// 거짓이고 아무것도 하지 않는다.
bool CollectAnimationInputs(const SkeletalMeshComponent& mesh,
                            const AnimationGraphInstance& instance, AnimationInputStorage& storage,
                            AnimationNodeInputs& out) noexcept;

} // namespace rocks
