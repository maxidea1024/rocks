#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Plume/PlumeCompiledSimStageData.h>
#include <Plume/PlumeCompiledSimStageLoopData.h>
#include <Plume/PlumeGpuKernelPort.h>
#include <Plume/PlumeGpuThreadUniform.h>

// 읽은 컴파일 결과의 GPU 시뮬레이션 kernel 하나다(Docs/Design/Plume/08-Simulation/
// 08.27-Pu9b1GpuCompileFormat.ko.md 8.27.2·8.27.3절 GpuKernels 구역). GPU 이미터마다 있고 PU9c
// (PlumeGpuSimulator)가 버퍼 배치와 dispatch 상수를 이것으로 정한다.
// - source: HLSL 백엔드가 낸 원문(PlumeSimulationKernel.rsf가 메모리 include로 받는다).
// - floatComponents·intComponents·halfComponents: 데이터셋 0 성분 수(입자 layout 열 수와 같다).
// - spawnUniformSlots·updateUniformSlots: 생성·갱신 IR uniform slot 수(스크립트 uniformCount와
//   같다).
// - usesIds·usesCompaction·usesNoise·usesRandom: 기능 표지다(PU9c가 ID 버퍼·압축 경로를 고른다).
// - spawnThreadUniforms·updateThreadUniforms: thread가 고르는 uniform slot 표(slot 차례).
// - portWords·ports: 포트 구역 word 수와 칸(08.28-Pu9g1PortGpuFunctions.ko.md 8.28.2절 — 칸 words의
//   합이 portWords, 포트가 없으면 0과 빈 표). 쪽 번호는 생성 0, 갱신 1, 단계 n(1부터)은 1 + n이다.
// - stages·loops: 켜진 시뮬레이션 단계와 묶음 반복 구간이다(08.32-Pu10aSimulationStages.ko.md
//   8.32.9절 — 단계가 없으면 stages는 비고 loops는 {1, "", 0, 0} 하나다).
//
// 사용 예:
//   if (emitter.hasGpuKernel) {
//       PrepareBuffers(emitter.gpuKernel.floatComponents, emitter.gpuKernel.usesIds);
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다).
namespace rocks {

struct ROCKS_PLUME_API PlumeCompiledGpuKernelData {
    PlumeCompiledGpuKernelData() noexcept;
    PlumeCompiledGpuKernelData(PlumeCompiledGpuKernelData&& other) noexcept = default;
    PlumeCompiledGpuKernelData& operator=(PlumeCompiledGpuKernelData&& other) noexcept = default;
    PlumeCompiledGpuKernelData(const PlumeCompiledGpuKernelData&) = delete;
    PlumeCompiledGpuKernelData& operator=(const PlumeCompiledGpuKernelData&) = delete;

    String source;
    uint16 floatComponents = 0;
    uint16 intComponents = 0;
    uint16 halfComponents = 0;
    uint32 spawnUniformSlots = 0;
    uint32 updateUniformSlots = 0;
    bool usesIds = false;
    bool usesCompaction = false;
    bool usesNoise = false;
    bool usesRandom = false;
    Array<PlumeGpuThreadUniform> spawnThreadUniforms;
    Array<PlumeGpuThreadUniform> updateThreadUniforms;
    uint32 portWords = 0;
    Array<PlumeGpuKernelPort> ports;
    Array<PlumeCompiledSimStageData> stages;
    Array<PlumeCompiledSimStageLoopData> loops;
};

} // namespace rocks
