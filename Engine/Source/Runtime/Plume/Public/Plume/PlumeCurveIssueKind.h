#pragma once

#include <Base/Types.h>

namespace rocks {

// 커브 포트 다섯의 편집기 문제 종류다(Docs/Design/Plume/08-Simulation/
// 08.28-Pu9g1PortGpuFunctions.ko.md 8.28.4절 — UE CurveBase GetErrors).
enum class PlumeCurveIssueKind : uint8 {
    // 포트 근원이 GPU kernel 포트 칸에 쓰이는데 useLut이 거짓이다(UE "bUseLUT Required" — GPU는
    // LUT로만 표본, PUD488). 고침은 useLut 켜기다.
    LutRequiredForGpu = 0,
};

} // namespace rocks
