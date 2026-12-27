#pragma once

#include <Base/Types.h>

namespace rocks {

// SkeletalMeshComponent::DescribeAnimation이 쓴 줄 하나다(Docs/Design/AnimationGraph 20.4절).
// 화면이 줄의 색을 정할 때 쓴다.
struct SkeletalMeshAnimationLine {
    enum class Kind : uint8 {
        // 재생 방식과 부분의 제목이다.
        Title,
        Item,
        // 동기 그룹을 이끄는 재생이다.
        Leading,
        // 가중이 0%로 보이는 재생, 노드, 컴포지션이다.
        Idle,
        // 마지막 갱신이 실패한 그래프의 제목이다.
        Failed
    };

    // 글 안의 byte 자리와 길이다. 줄 바꿈은 들지 않는다.
    usize begin = 0;
    usize size = 0;
    Kind kind = Kind::Item;
};

} // namespace rocks
