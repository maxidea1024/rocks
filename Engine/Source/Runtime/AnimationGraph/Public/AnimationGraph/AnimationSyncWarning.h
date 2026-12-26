#pragma once

#include <AnimationGraph/AnimationProgramIndex.h>
#include <Base/Types.h>
#include <Core/Text/Name.h>

namespace rocks {

// 동기 그룹의 재생 하나가 마커를 맞추는 클립이다.
struct AnimationSyncClip {
    // 클립을 재생하는 그래프의 경로다(19.6절). 주 그래프면 비어 있다. 아래의 번호는 그 그래프의
    // 것이다.
    Name path;
    // 블렌드의 표본이면 그래프의 blends 번호이고 clip은 그 블렌드의 클립 번호다. 그래프가 바로
    // 재생하면 NoAnimationSyncBlend이고 clip은 그래프의 clips 번호다.
    uint32 blend = NoAnimationSyncBlend;
    uint32 clip = 0;
};

// 동기 그룹에서 마커의 순서가 이끄는 클립과 맞지 않는 재생이 있어, 그 재생을 길이 비율로 맞췄다는
// 알림이다(Docs/Design/AnimationGraph 7.2절). 그룹마다 한 번만 나온다.
struct AnimationSyncWarning {
    Name group;
    AnimationSyncClip leader;
    AnimationSyncClip follower;
};

} // namespace rocks
