#pragma once

#include <Base/Types.h>
#include <ShaderCore/ShaderType.h>

// FSR 3.1 업스케일러 엔진 CS 타입 이름이다(Docs/Design/Renderer 50.6절 UP2b). 원문은
// /Engine/Private/PostProcess/Fsr/이고 FidelityFX 논리 헤더(/ThirdParty/FidelityFX)를 include한다.
// 모두 compute 형식 기능을 요구하고 GLES 형식에서는 컴파일하지 않는다(FSR 내부 storage image 형식
// R16Float·RG16Float·R8Unorm이 ES image 형식에 없다 — QueryCaps 거짓). 파라미터 구조체는
// RendererShaders/FsrShaderParameters.h다.
//
// 사용 예(host — UP2c):
//   const shader::ShaderTypeName& type = render::FsrAccumulateComputeType;
//   const uint32 permutation = sharpen ? render::FsrApplySharpeningPermutation : 0;
namespace rocks::render {

// motion 준비 CS(50.6절 4 — 쓰지 않은 velocity 표본을 깊이와 clipToPrevClip으로 다시 만든다,
// 8×8)다.
ROCKS_SHADER_TYPE_NAME(FsrPrepareMotionComputeType, "FsrPrepareMotionCompute");
// FFX pass 여덟과 reactive 생성이다(묶음 크기는 FFX 원문 — 8×8, SPD 256, RCAS 64).
ROCKS_SHADER_TYPE_NAME(FsrPrepareInputsComputeType, "FsrPrepareInputsCompute");
ROCKS_SHADER_TYPE_NAME(FsrLumaPyramidComputeType, "FsrLumaPyramidCompute");
ROCKS_SHADER_TYPE_NAME(FsrShadingChangePyramidComputeType, "FsrShadingChangePyramidCompute");
ROCKS_SHADER_TYPE_NAME(FsrShadingChangeComputeType, "FsrShadingChangeCompute");
ROCKS_SHADER_TYPE_NAME(FsrPrepareReactivityComputeType, "FsrPrepareReactivityCompute");
ROCKS_SHADER_TYPE_NAME(FsrLumaInstabilityComputeType, "FsrLumaInstabilityCompute");
ROCKS_SHADER_TYPE_NAME(FsrAccumulateComputeType, "FsrAccumulateCompute");
ROCKS_SHADER_TYPE_NAME(FsrRcasComputeType, "FsrRcasCompute");
ROCKS_SHADER_TYPE_NAME(FsrGenerateReactiveComputeType, "FsrGenerateReactiveCompute");

// accumulate CS의 퍼뮤테이션 차원 이름과 sharpen 판 번호다(1이면 internal upscaled만 쓰고 RCAS가
// 출력에 쓴다 — FFX FFX_FSR3UPSCALER_OPTION_APPLY_SHARPENING).
inline constexpr char FsrApplySharpeningDimension[] = "FSR_APPLY_SHARPENING";
inline constexpr uint32 FsrApplySharpeningPermutation = 1;

// thread group 크기다(FFX 원문 — host dispatch 계산이 쓴다).
inline constexpr uint32 FsrTileSize = 8;
inline constexpr uint32 FsrSpdThreadCount = 256;
inline constexpr uint32 FsrRcasThreadCount = 64;
inline constexpr uint32 FsrRcasTileSize = 16;

} // namespace rocks::render
