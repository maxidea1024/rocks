#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// motion blur pass의 상수와 자원이다(Docs/Design/Renderer 51.6.5절 PP3b). 셰이더 원문은
// /Engine/Private/PostProcess/MotionBlur/다. 빌드가 MotionBlurShaderParameters.shaderparams.h(생성
// 표)와 /Engine/Generated/RendererShaders/<구조체 이름>.rsh(생성 HLSL)를 만든다. 자원은 멤버 이름
// 그대로, root 상수는 <Name>.<멤버>로 읽는다. 채우는 쪽은 Renderer/PostMotionBlurGpu다.
//
// 타일 텍스처(RGBA16Float)는 velocity 16 × 16 픽셀의 움직임 범위다(색 픽셀 단위 직교 좌표): 범위
// 0은 가장 짧은 것 xy·가장 긴 것 zw, 범위 1은 방향이 다른 것 가운데 가장 긴 것 xy다(방향 2만).
namespace rocks::render {

// velocity 펴기 CS의 자원이다(엔진 타입 MotionBlurFlattenCompute): 장면 깊이·velocity와 결과
// (RGBA16Float — 길이, 각, view 깊이, 0)다.
ROCKS_SHADER_PARAMETERS(Name = "MotionBlurFlatten")
struct alignas(16) MotionBlurFlattenParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> motionBlurSceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> motionBlurSceneVelocity;
    // 렌즈 왜곡 LUT다. 색이 왜곡한 화면일 때만 읽는다(flattenOptions z·w).
    GraphTextureParameter<shader::ShaderTexture2D<>> motionBlurLensLut;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        motionBlurFlatTarget;
};

// velocity 펴기 CS의 dispatch별 상수다(128 byte — 셰이더는 MotionBlurFlattenRoot.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "MotionBlurFlattenRoot", RootConstants)
struct alignas(16) MotionBlurFlattenConstants {
    // 깊이·velocity의 view 사각형 min x·y와 폭·높이다.
    shader::ShaderInt4 flattenRect;
    // device Z → view 깊이 변환(ComputeInvDeviceZToWorldZTransform)이다.
    shader::ShaderFloat4 flattenDepth;
    // 부호화 velocity → 흐림 한쪽의 픽셀 x·y 배율, 그 길이 상한, 0이다.
    shader::ShaderFloat4 flattenScale;
    // x = 직교 view인가, y = 물체 움직임에서 카메라 이동분을 빼는가, z·w = 렌즈 왜곡 LUT의
    // 폭·높이(0이면 색이 곧은 화면이다)다.
    shader::ShaderInt4 flattenOptions;
    // 현재 → 이전 clip 행렬(jitter 없음)이다.
    shader::ShaderFloat4x4 flattenClipToPrevClip;
};

// 타일 범위 CS의 자원이다(엔진 타입 MotionBlurTileReduceCompute): 펴진 velocity와 타일 텍스처다.
ROCKS_SHADER_PARAMETERS(Name = "MotionBlurTileReduce")
struct alignas(16) MotionBlurTileReduceParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> motionBlurReduceFlat;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        motionBlurReduceTarget0;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        motionBlurReduceTarget1;
};

ROCKS_SHADER_PARAMETERS(Name = "MotionBlurTileReduceRoot", RootConstants)
struct alignas(16) MotionBlurTileReduceConstants {
    // velocity 크기와 타일 수다.
    shader::ShaderInt4 reduceSizes;
};

// 타일 넓히기 CS의 자원이다(엔진 타입 MotionBlurTileGatherCompute): 가운데 타일로 읽을 범위(보통
// 이웃과 같은 텍스처, 그리기로 넓힌 뒤면 그 결과)와 이웃으로 읽을 범위, 결과다.
ROCKS_SHADER_PARAMETERS(Name = "MotionBlurTileGather")
struct alignas(16) MotionBlurTileGatherParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> motionBlurGatherCenter0;
    GraphTextureParameter<shader::ShaderTexture2D<>> motionBlurGatherCenter1;
    GraphTextureParameter<shader::ShaderTexture2D<>> motionBlurGatherRange0;
    GraphTextureParameter<shader::ShaderTexture2D<>> motionBlurGatherRange1;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        motionBlurGatherTarget0;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        motionBlurGatherTarget1;
};

ROCKS_SHADER_PARAMETERS(Name = "MotionBlurTileGatherRoot", RootConstants)
struct alignas(16) MotionBlurTileGatherConstants {
    // 타일 수 x·y, 나머지 0이다.
    shader::ShaderInt4 gatherTileCount;
    // x = 색 픽셀 길이 → 타일 길이 배율, 나머지 0이다.
    shader::ShaderFloat4 gatherScale;
};

// 타일 그리기 VS의 자원이다(엔진 타입 MotionBlurTileScatterVertex·MotionBlurTileScatterPixel):
// 타일 범위 0이다. PS는 자원을 읽지 않는다.
ROCKS_SHADER_PARAMETERS(Name = "MotionBlurTileScatter")
struct alignas(16) MotionBlurTileScatterParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> motionBlurScatterRange;
};

ROCKS_SHADER_PARAMETERS(Name = "MotionBlurTileScatterRoot", RootConstants)
struct alignas(16) MotionBlurTileScatterConstants {
    // 타일 수 x·y, z = 깊이가 가장 긴 움직임인가(0이면 가장 짧은 움직임), w = 0이다.
    shader::ShaderInt4 scatterTileCount;
    // x = 색 픽셀 길이 → 타일 길이 배율, 나머지 0이다.
    shader::ShaderFloat4 scatterScale;
};

// 필터 CS의 자원이다(엔진 타입 MotionBlurFilterCompute): 장면 색(bilinear), 펴진 velocity, 넓힌
// 타일 범위 둘, 결과(RGBA16Float, 색 사각형 크기, 원점부터)다.
ROCKS_SHADER_PARAMETERS(Name = "MotionBlurFilter")
struct alignas(16) MotionBlurFilterParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> motionBlurFilterColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> motionBlurFilterFlat;
    GraphTextureParameter<shader::ShaderTexture2D<>> motionBlurFilterRange0;
    GraphTextureParameter<shader::ShaderTexture2D<>> motionBlurFilterRange1;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        motionBlurFilterTarget;
};

ROCKS_SHADER_PARAMETERS(Name = "MotionBlurFilterRoot", RootConstants)
struct alignas(16) MotionBlurFilterConstants {
    // 색의 view 사각형 min x·y와 폭·높이다.
    shader::ShaderInt4 filterRect;
    // 1 ÷ 색 텍스처 크기 x·y와 velocity 크기 z·w다.
    shader::ShaderFloat4 filterExtent;
    // 타일 수 x·y, 표본 수 상한, 반해상도로 모아도 되는가다.
    shader::ShaderInt4 filterTiles;
    // x = 색 타일 번호 → velocity 타일 번호 배율, y = 알파를 0·1에 맞추는가, 나머지 0이다.
    shader::ShaderFloat4 filterOptions;
};

} // namespace rocks::render
