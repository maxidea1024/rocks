#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionClip.h>
#include <Base/Types.h>

namespace rocks {

// 지나간 시간 범위에 걸린 이벤트 하나다(Docs/Design/AnimationComposition 8.1절).
//
// 이벤트 찾기: clip이 AnimationCompositionNoClip이면 composition.events[eventIndex], 아니면
// composition.clips[clip].data->events[eventIndex]다.
struct AnimationCompositionEventHit {
    // 이벤트를 가진 클립의 번호(AnimationCompositionData::clips)다. 컴포지션 자체의 이벤트면
    // AnimationCompositionNoClip이고 track·segment·loop는 0이다.
    uint32 clip = AnimationCompositionNoClip;
    uint32 track = 0;
    uint32 segment = 0;
    // 세그먼트의 몇 번째 반복인지다(타임라인 순서, 0부터).
    uint32 loop = 0;
    uint32 eventIndex = 0;
    // 이 범위에서 이벤트의 끝(역재생이면 시작)에 닿았는지다. 일반 이벤트는 늘 참이다.
    bool reachedEnd = false;
    // position을 막 지난 뒤에 나는지다. 정방향이면 클립의 처음에, 역재생이면 섹션의 시작이나
    // 클립의 끝에 놓인 이벤트다. 같은 위치의 이벤트를 늘어놓을 때 쓴다.
    bool afterPosition = false;
    // position에 왔을 때 이미 시작해 있던 구간 이벤트인지다. 범위의 시작에서 진행 중이거나,
    // 세그먼트나 반복이 구간의 중간에서 시작했다.
    bool inProgress = false;
    // 이벤트가 일어난 타임라인 위치(초)다. inProgress면 범위나 세그먼트, 반복의 시작이다.
    float position = 0.0f;
    // reachedEnd면 이벤트의 끝(역재생이면 시작)에 닿은 타임라인 위치(초)다. 일반 이벤트는
    // position과 같다. reachedEnd가 아니면 마지막으로 걸린 위치다. 범위의 끝이거나, 세그먼트나
    // 반복이 이벤트의 중간에서 끝난 자리다.
    float endPosition = 0.0f;
    // reachedEnd일 때 endPosition을 막 지난 뒤에 끝나는지다. afterPosition과 같은 뜻이다.
    bool endAfterPosition = false;
    // position에 있던 경과 시간(초)이다. 일반 이벤트는 시간을 어떻게 나눠 불러도 같다.
    double elapsed = 0.0;
};

} // namespace rocks
