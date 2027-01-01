#pragma once

#include <Base/Types.h>

namespace rocks {

// HLOD 층 에셋의 잘못이다(Docs/Design/Hlod 2.1절). 이런 층은 저장과 굽기가 거부한다.
enum class HlodLayerProblem : uint8 {
    None = 0,
    // 설정의 수가 유한하지 않거나 범위를 벗어났다.
    ValueOutOfRange,
    // kind가 Custom인데 customBuilder가 비었다.
    MissingCustomBuilder,
    // 줄이기의 lockBorders와 maxTriangles를 함께 켰다.
    LockedBordersWithTriangleLimit,
    // replacements에 source나 replacement가 빈 것이 있다.
    EmptyReplacement,
    // replacements의 source가 겹친다.
    RepeatedReplacement,
    // 부모를 따라가다 같은 층이 다시 나온다.
    ParentCycle,
    // 단계가 MaxHlodStages를 넘는다.
    TooManyStages,
    // 머티리얼을 굽는 층의 부모가 소스 머티리얼을 그대로 쓴다.
    ParentKeepsSourceMaterials
};

} // namespace rocks
