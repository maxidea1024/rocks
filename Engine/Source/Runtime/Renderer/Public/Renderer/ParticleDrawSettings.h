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
    // ribbon 구간 나누기다(53.13b절 FU13b — UE Niagara.Ribbon.Tessellation.*). 끄면 한 구간이 한
    // 번이다(고정 나눔은 그대로 한다).
    bool ribbonTessellation = true;
    uint32 ribbonMaxTessellation = 16;
    // 나누지 않는 각(라디안)이다. CVar는 도다.
    float ribbonMinAngle = 0.2617994f;
    // 곡선과 직선의 차이 상한이다: 화면 비율과 절대 길이(cm) 가운데 큰 쪽.
    float ribbonMaxScreenError = 0.002f;
    float ribbonMinError = 0.5f;
};

} // namespace rocks::render
