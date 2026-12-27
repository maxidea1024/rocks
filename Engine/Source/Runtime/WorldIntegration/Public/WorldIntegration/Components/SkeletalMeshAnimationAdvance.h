#pragma once

#include <AnimationRuntime/ClipTravel.h>
#include <Base/Types.h>
#include <Core/Math/Transform.h>
#include <Core/Optional.h>

namespace rocks {

// SkeletalMeshComponent가 애니메이션 시간을 진행한
// 결과다(Docs/Design/AnimationComposition 8.3.2절). 캐릭터 이동이 시간을 먼저 진행하면, 남은
// 일(pose 평가와 이벤트)을 컴포넌트의 Tick이 이 값으로 이어서 한다. 게임 코드는 쓰지 않는다.
struct SkeletalMeshAnimationAdvance {
    // 이동이 시간을 진행했다. 다음 Tick은 시간을 다시 진행하지 않는다.
    bool isAhead = false;
    // 아직 내지 않은 이벤트와 통지가 있다.
    bool hasEvents = false;
    bool evaluatesPose = false;

    // 단일 재생의 시간을 진행했다. 클립이 지나간 구간은 clipTravel이고, 블렌드 표본의 구간은
    // SkeletalMeshBlendPlayback::AdvancedSamples다.
    bool movesClip = false;
    ClipTravel clipTravel;
    // 진행할 때의 클립 번호다. 그 뒤에 클립이 바뀌었으면 구간의 이벤트를 내지 않는다.
    uint32 clipSerial = 0;
    // 애니메이션 그래프를 갱신했다. 이벤트는 SkeletalMeshGraphPlayback이 갖는다.
    bool movesGraph = false;
    // 단일 재생이나 그래프를 멈추면서 진행 중인 구간 이벤트를 끝낸다.
    bool endsMainEvents = false;

    // 그동안의 움직임(component 공간)이다. 위치가 움직인 재생이 없으면 비어 있다.
    Optional<Transform3f> motion;
};

} // namespace rocks
