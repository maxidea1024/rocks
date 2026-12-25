#pragma once

#include <AnimationGraph/AnimationSyncSettings.h>
#include <Base/Types.h>
#include <Core/Optional.h>

namespace rocks {

// 클립 재생 하나의 이번 갱신이다(AnimationUpdateContext::Play).
struct AnimationClipPlayStep {
    // AnimationGraphData::clips의 번호다. 바뀌면 새 클립을 처음부터 재생한다.
    uint32 clip = 0;
    // 재생 배율이다. 클립의 rateScale을 여기에 곱한다. 음수면 거꾸로 간다. 유한해야 한다.
    float rate = 1.0f;
    // 처음 재생할 때의 시간(초)이다. 클립의 길이로 자른다. 0이고 거꾸로 가면 끝에서 시작한다. 그
    // 뒤에는 읽지 않는다.
    float start = 0.0f;
    // 거짓이면 끝에서 멈춘다.
    bool loop = true;
    // 노드의 가중 가운데 이 재생의 몫(0–1)이다. 이벤트의 가중과 root motion에 곱한다. 한 노드가
    // 재생을 둘 이상 할 때 쓴다.
    float weight = 1.0f;
    // root motion에만 다르게 줄 몫이다. 정하지 않으면 weight다.
    Optional<float> rootMotion;
    // 동기 그룹이다.
    AnimationSyncSettings sync;
};

} // namespace rocks
