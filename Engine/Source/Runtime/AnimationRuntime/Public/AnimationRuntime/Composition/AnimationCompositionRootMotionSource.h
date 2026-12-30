#pragma once

#include <Animation/Composition/AnimationCompositionHandle.h>
#include <AnimationRuntime/Composition/AnimationCompositionBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/Composition/AnimationCompositionRange.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks {

// 한 진행에서 재생 하나가 낸 root motion이다(Docs/Design/AnimationComposition 8.6절). 움직임을 고쳐
// 쓰는 쪽이 어느 재생의 어느 범위에서 나왔는지 읽는다.
struct AnimationCompositionRootMotionSource {
    AnimationCompositionHandle handle;
    // 재생이 끝나 지워진 뒤에도 남는다.
    SharedRef<const AnimationCompositionData> data;
    SharedRef<const AnimationCompositionBinding> binding;
    // 움직임을 낸 범위를 지나간 순서로 담는다. 목록의 주인이 갖는다. 읽는 쪽은 section, begin,
    // end만 쓴다. 경과 시간 필드는 진행이 즉시 이벤트로 나뉘면 범위마다 기준이 다르다.
    Span<const AnimationCompositionRange> ranges;
    // 진행이 끝난 때에 활성인지다. 거짓이면 블렌드 아웃 중이거나 끝났다.
    bool isActive = true;
    // component 공간의 움직임이다. 가중을 곱하지 않았다. 제자리에 머문 부분을 지나면 항등이다.
    // rootMotionMode가 Everything이면 내놓은 움직임에 이 재생의 몫이 없을 수도 있다.
    Transform3f motion;
};

} // namespace rocks
