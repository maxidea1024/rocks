#pragma once

#include <Base/Types.h>

namespace rocks {

// 추출 한 번의 표면 평가 통계다(Docs/Design/Ignis 14.9.9절 IG4a5d — 진행 표시와 시험이 읽는다).
// 막힌 추출(Blocked)이면 평가한 데까지의 수이고, 작업 자료 상한에 따라 달라질 수 있다.
struct BakeSurfaceStats {
    // 평가가 필요한 표면 수다(재질 공간 조합 + 인스턴스 공간 (인스턴스, section)). Volume처럼 값이
    // 정해진 표면은 세지 않는다.
    uint32 surfaces = 0;
    // 그 가운데 너겟 캐시에서 읽은 수다.
    uint32 cached = 0;
    // 평가한 묶음(표본점 64개) 수다. 모두 캐시에 있으면 0이다.
    uint64 batches = 0;
};

} // namespace rocks
