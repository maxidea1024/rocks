#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 입자 그리기의 렌더러 설정이다(Docs/Design/Renderer 53.13절 FU13 — CVar render.particles.*).
struct ParticleDrawSettings {
    // 한 프레임에 올리는 입자 값 수다(float 하나나 half 둘이 하나 — 기본 16 MiB). 넘는 값을 읽는
    // 묶음은 그리지 않는다.
    uint32 maxValues = 4u * 1024u * 1024u;
    // 입자가 이보다 많으면 radix 정렬, 아니면 비교 정렬이다(UE Niagara.RadixSortThreshold — -1이면
    // 늘 비교 정렬). 결과는 같다.
    int32 radixSortThreshold = 400;
};

} // namespace rocks::render
