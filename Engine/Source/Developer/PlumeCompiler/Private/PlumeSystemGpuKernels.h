#pragma once

#include <Core/Result.h>
#include <PlumeCompiler/PlumeCompiledSystem.h>
#include <PlumeCompiler/PlumeSystemCompileRequest.h>

// 시스템 합성의 GPU kernel 만들기다(Docs/Design/Plume/08-Simulation/
// 08.27-Pu9b1GpuCompileFormat.ko.md 8.27.1절). 모듈 밖에 보이지 않는다.
namespace rocks::detail {

// 켜진 GPU 이미터마다 particleSpawn.ir(보간 생성이면 link 결과)과 particleUpdate.ir로
// CompilePlumeIrToHlsl을 불러 result.emitters[i]의 hasGpuKernel·gpuKernel·gpuSpawnThreads·
// gpuUpdateThreads를 채운다. thread uniform 표는 uniform 근원(Engine·previous 아님·자기 이미터·
// slot 하나·다섯 엔진 값)으로 만든다(8.27.1절 5항). 백엔드 Unsupported는 메시지 UnsupportedTarget,
// InvalidArgument는 InternalError(subject 이미터 이름, 그 이미터 id)를 result.messages 끝에 더하고,
// 성공한 이미터마다 같은 꼴의 Warning GpuSimulationNotAvailable을 더한다(8.27.1절 8항).
// 포트 GPU 함수는 전역 포트 등록표의 GPU 서술로 찾아 외부 칸·include·포트 칸(gpuPorts)을 만든다
// (08.28-Pu9g1PortGpuFunctions.ko.md 8.28.2절): word 합이 PlumeGpuKernelMaxPortWords를 넘으면
// UnsupportedTarget, specifier가 있는 GPU 함수 호출은 InternalError다.
// 전제: 결과에 Error가 없다(결합·link가 끝났다). 오류: OutOfMemory.
Result<void> PlumeComposeGpuKernels(const PlumeSystemCompileRequest& request,
                                    PlumeCompiledSystem& result) noexcept;

} // namespace rocks::detail
