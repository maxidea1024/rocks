#pragma once

#include <Base/Types.h>
#include <ShaderCore/ShaderType.h>

// 프레임 생성 보간의 엔진 CS 타입 이름이다(Docs/Design/Renderer 57.5절 FG2). 원문은
// /Engine/Private/PostProcess/FrameGeneration/이고 FidelityFX v1.1.4 논리
// 헤더(/ThirdParty/FidelityFXFrameGeneration)를 include한다. compute 형식 기능을 요구하고
// D3D11·GLES 형식에서는 컴파일하지 않는다(57.3절 D12). 파라미터 구조체는
// RendererShaders/FrameInterpolationShaderParameters.h다.
//
// 사용 예(host):
//   const shader::ShaderTypeName& type = render::FrameInterpolationBlendComputeType;
namespace rocks::render {

// 넓힌 깊이·motion과 앞 깊이다(8×8 묶음, 렌더 크기).
ROCKS_SHADER_TYPE_NAME(FrameInterpolationPrepareComputeType, "FrameInterpolationPrepareCompute");
// 이력을 비운 뒤의 프레임 수를 고친다(묶음 하나).
ROCKS_SHADER_TYPE_NAME(FrameInterpolationSetupComputeType, "FrameInterpolationSetupCompute");
// 가운데 시각의 깊이다(8×8 묶음, 렌더 크기).
ROCKS_SHADER_TYPE_NAME(FrameInterpolationMiddleDepthComputeType,
                       "FrameInterpolationMiddleDepthCompute");
// 게임 움직임을 가운데 시각의 자리에 쓴 field다(8×8 묶음, 렌더 크기).
ROCKS_SHADER_TYPE_NAME(FrameInterpolationMotionFieldComputeType,
                       "FrameInterpolationMotionFieldCompute");
// 게임 움직임 field의 pyramid다(SPD, 256 thread 묶음이 64×64를 맡는다).
ROCKS_SHADER_TYPE_NAME(FrameInterpolationMotionPyramidComputeType,
                       "FrameInterpolationMotionPyramidCompute");
// optical flow를 가운데 시각의 블록에 쓴 field다(8×8 묶음, 흐름 크기).
ROCKS_SHADER_TYPE_NAME(FrameInterpolationFlowFieldComputeType,
                       "FrameInterpolationFlowFieldCompute");
// 앞·이번 프레임에서 보이는가다(8×8 묶음, 렌더 크기).
ROCKS_SHADER_TYPE_NAME(FrameInterpolationDisocclusionComputeType,
                       "FrameInterpolationDisocclusionCompute");
// 두 장면 층을 옮겨 섞는다(8×8 묶음, 창 크기).
ROCKS_SHADER_TYPE_NAME(FrameInterpolationBlendComputeType, "FrameInterpolationBlendCompute");
// 채울 자리를 뺀 색의 pyramid다(SPD, 256 thread 묶음이 64×64를 맡는다).
ROCKS_SHADER_TYPE_NAME(FrameInterpolationFillPyramidComputeType,
                       "FrameInterpolationFillPyramidCompute");
// 빈 곳을 채워 생성 프레임의 장면 층을 쓴다(8×8 묶음, 창 크기).
ROCKS_SHADER_TYPE_NAME(FrameInterpolationFillComputeType, "FrameInterpolationFillCompute");
// 움직임이나 가림 마스크의 진단 그림이다(8×8 묶음, 창 크기).
ROCKS_SHADER_TYPE_NAME(FrameInterpolationVisualizeComputeType,
                       "FrameInterpolationVisualizeCompute");

// 픽셀 pass의 thread group 한 변이다.
inline constexpr uint32 FrameInterpolationTileSize = 8;
// 한 pyramid dispatch가 만드는 단계 수의 최대다. 넘으면 두 번에 나눈다(57.5절 개정 823).
inline constexpr uint32 FrameInterpolationPyramidLevels = 6;

} // namespace rocks::render
