#pragma once

#include <AnimationGraph/AnimationSyncSettings.h>
#include <Base/Types.h>
#include <Core/Text/Name.h>

namespace rocks {

// 재생 하나가 동기 그룹에 대해 기억하는 것이다(Docs/Design/AnimationGraph 18.3–18.5절). 재생이 갖고
// 그룹이 쓴다.
struct AnimationSyncRecord {
    // 이번 갱신에 적은 설정이다.
    AnimationSyncSettings settings;
    // 마지막으로 들어 있던 그룹과 그 갱신의 번호다. 0은 없음이다.
    Name group;
    uint64 update = 0;
    // 마지막에 마커로 맞췄는지다. 거짓이면 길이 비율이다.
    bool usesMarkers = false;
    // 그 갱신에 그룹을 이끌었는지다. 진단이 읽는다.
    bool leads = false;
    // 그 갱신에 컴포지션의 자리로 옮겨졌는지다.
    bool followsComposition = false;
    // 쓰이기 시작한 뒤로 가중이 1이 된 적이 있다.
    bool wasFull = false;
    // 반복하지 않는 재생이 클립의 처음이나 끝을 넘은 만큼이다. 마커로 맞췄으면 실제 마커 좌표에서
    // 끝난 시간의 좌표를 뺀 값이고, 아니면 길이 비율이다.
    double beyond = 0.0;

    // 다음 갱신이 그룹에 새로 들어온 재생으로 보게 한다.
    void Leave() noexcept {
        update = 0;
        beyond = 0.0;
    }
};

} // namespace rocks
