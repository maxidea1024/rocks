#pragma once

#include <Base/Types.h>
#include <Plume/PlumeGpuThreadValue.h>

// IR uniform slot 하나를 thread가 고르는 값으로 바꾸라는 표 칸이다(Docs/Design/Plume/08-Simulation/
// 08.26-Pu9aHlslBackend.ko.md 8.26.1절). slot은 그 IR의 uniform slot
// 번호(PlumeIrScript::Uniforms()의 번호)이고 컴파일 uniform 번호가 아니다. 표는 시스템 컴파일러가
// uniform 근원(kind Engine·자기 이미터·previous 아님·slot 하나)으로 만들고 컴파일 형식(GpuKernels
// 구역 — 08.27-Pu9b1GpuCompileFormat.ko.md 8.27.3절)에 싣는다. 런타임(PU9c)이 읽으므로 Plume
// 런타임 모듈에 있다(PUD482).
//
// 사용 예:
//   const PlumeGpuThreadUniform table[] = {{0, PlumeGpuThreadValue::ExecutionCount}};
namespace rocks {

struct PlumeGpuThreadUniform {
    uint16 slot = 0;
    PlumeGpuThreadValue value = PlumeGpuThreadValue::ExecutionCount;
};

} // namespace rocks
