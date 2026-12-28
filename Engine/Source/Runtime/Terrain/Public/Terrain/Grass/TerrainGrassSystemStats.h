#pragma once

#include <Base/Types.h>

namespace rocks {

// grass 시스템의 지금 상태와 누적 수다(진단과 시험).
struct TerrainGrassSystemStats {
    // grass map과 종류 테이블이 있는 지형 component 수다.
    uint32 components = 0;
    // 입력이 바뀌어 다음 Tick에 다시 읽을 component 수다. 색인 전체를 다시 읽기로 했으면 0이다.
    uint32 pendingComponents = 0;
    // 인스턴스가 있는 구역(인스턴스 컴포넌트) 수다. 바꿔 넣으려고 남겨 둔 앞의 것도 센다.
    uint32 sections = 0;
    // 돌고 있거나 받기를 기다리는 배치 작업 수다.
    uint32 jobs = 0;
    // 시작한 배치 작업, 결과를 넣은 작업, 결과를 버린 작업의 누적 수다.
    uint64 startedJobs = 0;
    uint64 placedJobs = 0;
    uint64 droppedJobs = 0;
    // 멀어져서 지운 구역의 누적 수다.
    uint64 expiredSections = 0;
};

} // namespace rocks
