#pragma once

#include <Base/Types.h>

namespace rocks {

// 배열 포트 열둘의 편집기 문제 종류다(Docs/Design/Plume/08-Simulation/
// 08.30-Pu9g3ArrayPortsGpuRead.ko.md 8.30.2절 — UE에는 없는 Rocks 추가).
enum class PlumeArrayIssueKind : uint8 {
    // 포트 근원이 GPU kernel 포트 칸에 쓰이는데 포트 객체 배열의 GPU 데이터((원소 수 + 1) × 성분
    // 수 word)가 PlumeGpuPortDataMaxWords를 넘는다. 그 GPU 이미터 인스턴스는 실행 때 Error와 함께
    // 완료된다(8.28.3절). 고침은 없다(배열을 줄이거나 CPU 이미터로 바꾼다).
    ArrayTooLargeForGpu = 0,
};

} // namespace rocks
