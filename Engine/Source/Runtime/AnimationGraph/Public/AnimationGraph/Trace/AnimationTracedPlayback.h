#pragma once

#include <AnimationGraph/AnimationReference.h>
#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <Core/Text/Name.h>

namespace rocks {

// 마지막 갱신에 진행한 재생 하나다(AnimationGraphTrace::playbacks).
struct AnimationTracedPlayback {
    // 재생을 가진 노드다(AnimationGraphTrace::nodes의 번호).
    uint32 node = 0;
    // Clip이면 그 그래프의 clips, Blend면 blends의 번호가 asset이다.
    AnimationReferenceKind kind = AnimationReferenceKind::Clip;
    uint32 asset = 0;
    // 클립이면 시간과 길이(초)다. 블렌드면 0–1의 재생 위치와 1이다.
    double position = 0.0;
    double length = 0.0;
    // 노드의 가중에 이 재생의 몫을 곱한 것이다.
    float weight = 0.0f;
    // 함께 맞춘 동기 그룹이다. 혼자 갔으면 비어 있다.
    Name syncGroup;
    // 그룹을 이끌었는지다. 컴포지션이 이끌었으면 어느 재생도 참이 아니다.
    bool leadsSync = false;
    // 마커로 맞췄는지다. 거짓이면 길이 비율이다.
    bool usesMarkers = false;
    // 컴포지션의 자리로 옮겨졌는지다. 다음 갱신에도 옮겨지므로 DebugSetPlaybackPosition이
    // Unsupported다. 같은 그룹에서도 혼자 가는 재생(ExclusiveLead)은 거짓이다.
    bool followsComposition = false;
    // 블렌드의 축 값이다: 노드가 준 입력과 그것을 완화한 것. 가중은 완화한 것으로 구한다. 클립이면
    // 0이다.
    Vec2d blendInput;
    Vec2d blendSmoothed;
};

} // namespace rocks
