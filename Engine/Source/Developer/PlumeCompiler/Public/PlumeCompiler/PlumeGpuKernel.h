#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <PlumeCompiler/PlumeGpuKernelInfo.h>

// HLSL 백엔드 결과다(Docs/Design/Plume/08-Simulation/08.26-Pu9aHlslBackend.ko.md 8.26.1·8.26.3절).
// source는 compute 원문(엔트리 PlumeSimulateMain, include는 /Engine/Private/Plume/PlumeVmOps.rsh·
// PlumeSimulation.rsh)이고 info는 그 서술이다. 같은 요청은 같은 byte의 원문이다.
//
// 사용 예:
//   auto kernel = CompilePlumeIrToHlsl(request);
//   if (kernel) { Use(kernel.Value().source.View()); }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다).
namespace rocks {

struct ROCKS_PLUMECOMPILER_API PlumeGpuKernel {
    PlumeGpuKernel() noexcept;
    PlumeGpuKernel(PlumeGpuKernel&& other) noexcept = default;
    PlumeGpuKernel& operator=(PlumeGpuKernel&& other) noexcept = default;
    PlumeGpuKernel(const PlumeGpuKernel&) = delete;
    PlumeGpuKernel& operator=(const PlumeGpuKernel&) = delete;

    String source;
    PlumeGpuKernelInfo info;
    // 단계마다 IR uniform slot 수(요청 stages 차례 — 08.32.7절).
    Array<uint32> stageUniformSlots;
};

} // namespace rocks
