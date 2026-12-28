#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>

namespace rocks {

// ExtractAnimationCompositionBoneTransform의 작업 버퍼다(Docs/Design/AnimationComposition 8.7절).
// 내용은 함수가 정하고 부르는 쪽은 읽지 않는다. 다른 메시나 컴포지션에 이어서 써도 된다.
//
// 수명: 할당기는 이 값보다 오래 살아야 한다. 스레드: 계산 하나가 하나를 쓴다.
struct AnimationCompositionBoneScratch {
    explicit AnimationCompositionBoneScratch(Allocator& allocator) noexcept
        : local(allocator), component(allocator), additive(allocator), baseLocal(allocator) {
    }

    Array<Transform3f> local;
    Array<Transform3f> component;
    // 가산 클립의 차이값과 그 기준 pose다.
    Array<Transform3f> additive;
    Array<Transform3f> baseLocal;
};

} // namespace rocks
