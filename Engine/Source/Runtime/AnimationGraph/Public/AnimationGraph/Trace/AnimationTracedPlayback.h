#pragma once

#include <AnimationGraph/AnimationReference.h>
#include <Base/Types.h>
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
};

} // namespace rocks
