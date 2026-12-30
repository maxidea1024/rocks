#pragma once

namespace rocks {

// SkeletalMeshComponent::DescribeAnimation이 쓸 부분이다(Docs/Design/AnimationGraph 20.4절).
struct SkeletalMeshAnimationDescription {
    // 파라미터, 레이어, 상태 기계다.
    bool states = true;
    // 재생과 동기 그룹이다.
    bool playbacks = true;
    // 돌고 있는 노드의 나무다.
    bool nodes = true;
    bool compositions = true;
    // 마지막 평가의 커브다. 수가 많아 처음에는 쓰지 않는다.
    bool curves = false;
};

} // namespace rocks
