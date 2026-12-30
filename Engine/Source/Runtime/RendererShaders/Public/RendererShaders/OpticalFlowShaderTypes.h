#pragma once

#include <Base/Types.h>
#include <ShaderCore/ShaderType.h>

// 프레임 생성 optical flow의 엔진 CS 타입 이름이다(Docs/Design/Renderer 57.5절 FG1b). 원문은
// /Engine/Private/PostProcess/FrameGeneration/이고 FidelityFX v1.1.4 논리
// 헤더(/ThirdParty/FidelityFXFrameGeneration)를 include한다. compute 형식 기능을 요구하고
// D3D11·GLES 형식에서는 컴파일하지 않는다(57.3절 D12). 파라미터 구조체는
// RendererShaders/OpticalFlowShaderParameters.h다.
//
// 사용 예(host):
//   const shader::ShaderTypeName& type = render::OpticalFlowSearchComputeType;
namespace rocks::render {

// 창 색 → 8 bit luma다(16×16 묶음, thread마다 2×2 픽셀).
ROCKS_SHADER_TYPE_NAME(OpticalFlowPrepareLumaComputeType, "OpticalFlowPrepareLumaCompute");
// luma pyramid 1–6단이다(SPD, 256 thread 묶음이 64×64 픽셀).
ROCKS_SHADER_TYPE_NAME(OpticalFlowLumaPyramidComputeType, "OpticalFlowLumaPyramidCompute");
// 화면을 3×3으로 나눈 luma 히스토그램이다(32×8 묶음).
ROCKS_SHADER_TYPE_NAME(OpticalFlowSceneHistogramComputeType, "OpticalFlowSceneHistogramCompute");
// 앞 히스토그램과 비교한 장면 바뀜 판정이다(256 thread 묶음).
ROCKS_SHADER_TYPE_NAME(OpticalFlowSceneChangeComputeType, "OpticalFlowSceneChangeCompute");
// 블록 검색이다(64 thread 묶음이 블록 2×2).
ROCKS_SHADER_TYPE_NAME(OpticalFlowSearchComputeType, "OpticalFlowSearchCompute");
// 3×3 벡터 중앙값 거르기다(16×4 묶음).
ROCKS_SHADER_TYPE_NAME(OpticalFlowFilterComputeType, "OpticalFlowFilterCompute");
// 다음(더 고운) 단계의 예측으로 늘리기다(4×4×4 묶음).
ROCKS_SHADER_TYPE_NAME(OpticalFlowUpscaleComputeType, "OpticalFlowUpscaleCompute");

// 움직임 하나가 맡는 블록의 한 변(픽셀)과 pyramid 단계 수다(FFX1 원문).
inline constexpr uint32 OpticalFlowBlockSize = 8;
inline constexpr uint32 OpticalFlowLevelCount = 7;

// 장면 바뀜 히스토그램이다: 축마다 나눈 수, 칸 수, 옮겨 비교하는 횟수(FFX1 원문).
inline constexpr uint32 OpticalFlowHistogramsPerAxis = 3;
inline constexpr uint32 OpticalFlowHistogramBins = 256;
inline constexpr uint32 OpticalFlowHistogramShifts = 3;
inline constexpr uint32 OpticalFlowHistogramWidth =
    OpticalFlowHistogramBins * OpticalFlowHistogramsPerAxis * OpticalFlowHistogramsPerAxis;

// 장면 바뀜 텍스처(R32Uint 3×1)의 칸이다: 바뀐 정도(float bit), 최근 프레임의 판정(bit마다 한
// 프레임, 최하위가 이번), 끝난 묶음 수(pass 뒤에는 0).
inline constexpr uint32 OpticalFlowSceneChangeWidth = 3;
inline constexpr uint32 OpticalFlowSceneChangeValueSlot = 0;
inline constexpr uint32 OpticalFlowSceneChangeHistorySlot = 1;
// 판정 bit 가운데 흐름을 0으로 두는 범위(최근 네 프레임)다.
inline constexpr uint32 OpticalFlowSceneChangeHistoryMask = 0xF;
// 이력을 비운 뒤 장면 바뀜으로 다루는 프레임 수(번호 0–5)다.
inline constexpr uint32 OpticalFlowWarmupFrames = 6;

// 전달 함수 번호다(FFX1 backbufferTransferFunction — PQ 1은 쓰지 않는다, 57.3절 D6).
inline constexpr uint32 OpticalFlowTransferSdr = 0;
inline constexpr uint32 OpticalFlowTransferScRgb = 2;

// thread group 크기다(FFX1 원문 — host dispatch 계산이 쓴다).
inline constexpr uint32 OpticalFlowLumaGroupPixels = 32;
inline constexpr uint32 OpticalFlowHistogramGroupPixels = 128;
inline constexpr uint32 OpticalFlowHistogramGroupsY = 16;
inline constexpr uint32 OpticalFlowSearchGroupBlocks = 2;
inline constexpr uint32 OpticalFlowFilterGroupX = 16;
inline constexpr uint32 OpticalFlowFilterGroupY = 4;
inline constexpr uint32 OpticalFlowUpscaleGroup = 4;

} // namespace rocks::render
