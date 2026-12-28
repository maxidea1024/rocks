#pragma once

#include <Core/Text/Name.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class AnimationGraph;

// 함께 바꿀 레이어 하나다(SkeletalMeshComponent::SetAnimationLayers — UE LinkAnimClassLayers).
//
// 사용 예(무기를 바꿀 때):
//   const AnimationLayerChoice choices[] = {{upper, &weapon.upperGraph}, {aim, &weapon.aimGraph}};
//   (void)mesh.SetAnimationLayers(choices);
struct AnimationLayerChoice {
    // Layer 노드의 이름이다. 다른 그래프 안의 것이면 부르는 노드를 이은 경로다("Upper/Aim").
    Name layer;
    // 그 레이어에 재생할 그래프다. 부르는 동안만 읽는다. nullptr이거나 빈 참조면 노드의 기본
    // 그래프로 돌아간다.
    const SoftObjectRef<AnimationGraph>* graph = nullptr;
};

} // namespace rocks
