#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumePortGpuFunction.h>

namespace rocks {

// 포트 word 수 한도다(서술 하나 — 8.28.1절).
inline constexpr uint16 PlumePortGpuMaxWords = 64;

// GPU kernel 하나의 포트 word 합 한도다(8.28.2절 3항 — 넘으면 UnsupportedTarget).
inline constexpr uint32 PlumeGpuKernelMaxPortWords = 1024;

// dispatch 하나의 포트 데이터(PlumePortData) word 수 한도다(8.28.3절 — GLES가 보장하는 typed
// buffer 최소 texel 수, Vulkan 최소도 같음). PU9c가 실행 때 넘으면 그 인스턴스를 Error와 함께
// 완료하고, 배열 포트 문제 ArrayTooLargeForGpu가 포트 객체 하나로 넘는 것을 미리 알린다.
inline constexpr uint32 PlumeGpuPortDataMaxWords = 65536;

// 포트 class의 GPU 서술이다(Docs/Design/Plume/08-Simulation/08.28-Pu9g1PortGpuFunctions.ko.md
// 8.28.1절). 시스템 컴파일러가 GPU kernel 원문에 include와 함수 호출을 내는 근거다(UE DI의
// GetParameterDefinitionHLSL·GetFunctionHLSL 자리 — 이름 치환 대신 고정 include, PUD484).
// - include: 셰이더 가상 경로(/로 시작, 비지 않음 — 예 /Engine/Private/Plume/Ports/
//   PlumeCurvePort.rsh). PlumeVmOps.rsh·PlumeSimulation.rsh 뒤에 include된다.
// - words: 포트 word 수(1–PlumePortGpuMaxWords). 실행 객체 WriteGpuWords가 같은 수를 채운다.
// - functions: GPU로 부를 수 있는 함수. 포트 서술 함수 중 targets에 Gpu가 있는 것과 이름이
//   하나씩 맞아야 한다(등록이 검사 — InvalidArgument).
//
// 사용 예:
//   constexpr PlumePortGpuDesc CurveGpu{"/Engine/Private/Plume/Ports/PlumeCurvePort.rsh", 4,
//                                       CurveGpuFunctions};
//   desc.gpu = &CurveGpu;
//
// 수명: 정적 수명이다(서술이 포인터로 가리킨다).
struct PlumePortGpuDesc {
    StringView include;
    uint16 words = 0;
    Span<const PlumePortGpuFunction> functions;
};

} // namespace rocks
