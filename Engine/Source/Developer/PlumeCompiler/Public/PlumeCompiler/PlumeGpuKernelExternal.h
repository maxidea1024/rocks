#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks {

// GPU kernel의 외부 함수 칸
// 하나다(Docs/Design/Plume/08-Simulation/08.28-Pu9g1PortGpuFunctions.ko.md 8.28.2절 4항). IR 외부
// 번호 차례로 놓이고, 백엔드는 ExternalCall을 hlsl(base, 입력…, 출력…) 호출로 낸다.
// - hlsl: 포트 include 안 HLSL 함수 이름. 비면 GPU 함수가 없는 칸이다(그 외부를 부르면
//   Unsupported).
// - base: 포트 구역 안 그 포트 word의 시작(PlumePortWord(base + k)).
//
// 사용 예:
//   const PlumeGpuKernelExternal externals[] = {{"PlumeCurvePort_Sample1", 0}};
//   request.updateExternals = externals;
//
// 수명: hlsl 글은 포트 서술(정적 수명)이 가진다.
struct PlumeGpuKernelExternal {
    StringView hlsl;
    uint16 base = 0;
};

} // namespace rocks
