#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureSrvParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// 피사계 심도(DOF) pass의 상수와 자원이다(Docs/Design/Renderer 51.5절 PP2). 셰이더 원문은
// /Engine/Private/PostProcess/DepthOfField/다. 빌드가 DepthOfFieldShaderParameters.shaderparams.h
// (생성 표)와 /Engine/Generated/RendererShaders/<구조체 이름>.rsh(생성 HLSL)를 만든다. 자원은 멤버
// 이름 그대로, root 상수는 <Name>.<멤버>로 읽는다. 채우는 쪽은 Renderer/PostDepthOfFieldGpu다.
//
// CoC 반경은 음수가 전경, 양수가 배경이다. 알파 view가 아니면 색 텍스처의 알파가 CoC이고, 알파
// view는 CoC가 R32Float 텍스처에 따로 있다.
namespace rocks::render {

// setup CS의 자원이다(51.5.5절 PP2a1 — 엔진 타입 DepthOfFieldSetupCompute): 장면 색·깊이(Load)와
// 퍼뮤테이션이 쓰는 대상(전체·half 색 RGBA16Float, 알파 view CoC R32Float)이다. 퍼뮤테이션이 쓰지
// 않는 대상은 비워 둔다.
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldSetup")
struct alignas(16) DepthOfFieldSetupParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> dofSceneColor;
    GraphTextureParameter<shader::ShaderTexture2D<float>> dofSceneDepth;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        dofFullTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        dofHalfTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>
        dofCocTarget;
};

// setup CS의 dispatch별 상수다(48 byte — 셰이더는 DepthOfFieldSetupRoot.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldSetupRoot", RootConstants)
struct alignas(16) DepthOfFieldSetupConstants {
    // 장면 색의 view 사각형 min x·y와 폭·높이다.
    shader::ShaderInt4 setupSceneRect;
    // 무한 배경 반경·전경 한도(0 이하)·배경 한도(모두 × encoded 기준 폭)와 초점 거리(cm)다.
    shader::ShaderFloat4 setupFocus;
    // 거리 흐림 반경(× encoded 기준 폭)·지수(1 ÷ cm)와 1 ÷ 깊이 = device Z × z + w의 z·w다.
    shader::ShaderFloat4 setupBlur;
};

// CoC 타일 flatten CS의 자원이다(51.5.5절 PP2a1 — 엔진 타입 DepthOfFieldCocFlattenCompute): CoC가
// 든 텍스처(알파 view는 CoC 텍스처, 아니면 색)와 타일 텍스처 둘(RGBA16Float)이다.
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldCocFlatten")
struct alignas(16) DepthOfFieldCocFlattenParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> dofCocInput;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        dofTileForegroundTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        dofTileBackgroundTarget;
};

// flatten CS의 dispatch별 상수다(32 byte — 셰이더는 DepthOfFieldCocFlattenRoot.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldCocFlattenRoot", RootConstants)
struct alignas(16) DepthOfFieldCocFlattenConstants {
    // 입력(preprocess) 크기와 gather 크기다.
    shader::ShaderInt4 flattenSizes;
    // x = CoC가 따로 있는 텍스처인가(0·1 — 1이면 r, 0이면 a), 나머지 0이다.
    shader::ShaderInt4 flattenOptions;
};

// CoC 타일 dilate CS의 자원이다(51.5.5절 PP2a1 — 엔진 타입 DepthOfFieldCocDilateCompute): 타일
// 둘, 먼저 넓힌 최댓값 타일 둘(MinAbs 방식만), 결과 둘(RGBA16Float)이다.
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldCocDilate")
struct alignas(16) DepthOfFieldCocDilateParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> dofTileForeground;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofTileBackground;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofMinMaxForeground;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofMinMaxBackground;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        dofTileForegroundTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        dofTileBackgroundTarget;
};

// dilate CS의 dispatch별 상수다(32 byte — 셰이더는 DepthOfFieldCocDilateRoot.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldCocDilateRoot", RootConstants)
struct alignas(16) DepthOfFieldCocDilateConstants {
    // 타일 수 x·y, 표본 반경(1–3 타일), 표본 간격(타일)이다.
    shader::ShaderInt4 dilateTiles;
    // x = encoded CoC → 가장 먼 gather 거리(gather 픽셀) 배율, y = 그 역(나머지 0)이다.
    shader::ShaderFloat4 dilateScale;
};

// setup TAA CS의 자원이다(51.5.6절 PP2a2 — 엔진 타입 DepthOfFieldTemporalCompute): 이번 입력(색,
// 알파 view CoC), 장면 깊이·velocity(전체 해상도), 이전 결과(색, 알파 view CoC), 노출 1 × 1과
// 결과다. 없는 velocity·이력·노출 자리에는 입력 색을 묶고 표지 bit로 알린다.
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldTemporal")
struct alignas(16) DepthOfFieldTemporalParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> dofTemporalColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofTemporalCoc;
    GraphTextureParameter<shader::ShaderTexture2D<float>> dofTemporalDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofTemporalVelocity;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofTemporalHistory;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofTemporalHistoryCoc;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofTemporalExposure;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        dofTemporalTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>
        dofTemporalCocTarget;
};

// setup TAA CS의 dispatch별 상수다(128 byte — 셰이더는 DepthOfFieldTemporalRoot.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldTemporalRoot", RootConstants)
struct alignas(16) DepthOfFieldTemporalConstants {
    // 현재 jitter 없는 clip → 이전 jitter 없는 clip(행 벡터 p·M)이다.
    shader::ShaderFloat4x4 temporalClipToPrevClip;
    // 장면 깊이의 view 사각형 min x·y와 폭·높이다.
    shader::ShaderInt4 temporalSceneRect;
    // 출력과 이력의 view 폭·높이(divisor로 나누기 전)다.
    shader::ShaderInt4 temporalViews;
    // jitter x·y(render 픽셀), 이력 노출 보정(이번 ÷ 이력 preExposure), 1 ÷ preExposure다.
    shader::ShaderFloat4 temporalJitter;
    // CoC bilateral 세기, 표지 bit(1 이력 없음, 2 노출 있음, 4 velocity 없음), 프레임 번호 mod 8,
    // divisor(1·2)다.
    shader::ShaderFloat4 temporalOptions;
};

// 이웃 비교용 축소 CS의 자원이다(51.5.5절 PP2a1 — 엔진 타입 DepthOfFieldDownsampleCompute):
// 색(알파 view가 아니면 a = CoC)·CoC(알파 view)와 그 짝 대상이다.
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldDownsample")
struct alignas(16) DepthOfFieldDownsampleParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> dofDownsampleColor;
    GraphTextureParameter<shader::ShaderTexture2D<float>> dofDownsampleCoc;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        dofDownsampleColorTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>
        dofDownsampleCocTarget;
};

// 이웃 비교용 축소 CS의 dispatch별 상수다(32 byte — 셰이더는 DepthOfFieldDownsampleRoot.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldDownsampleRoot", RootConstants)
struct alignas(16) DepthOfFieldDownsampleConstants {
    // 입력 크기와 출력 크기(÷ 2 올림)다.
    shader::ShaderInt4 downsampleSizes;
    // x = encoded CoC → gather 기준 CoC 배율(나머지 0)이다.
    shader::ShaderFloat4 downsampleScale;
};

// gather 입력 밉 CS의 자원이다(51.5.5절 PP2a1 — 엔진 타입 DepthOfFieldReduceCompute): 밉 0은 DOF
// 입력을, 밉 m은 같은 텍스처의 밉 m − 1 view를 읽고 밉 하나의 view에 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldReduce")
struct alignas(16) DepthOfFieldReduceParameters {
    GraphTextureSrvParameter<shader::ShaderTexture2D<>> dofReduceColor;
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> dofReduceCoc;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        dofReduceColorTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>
        dofReduceCocTarget;
};

// gather 입력 밉 CS의 dispatch별 상수다(32 byte — 셰이더는 DepthOfFieldReduceRoot.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldReduceRoot", RootConstants)
struct alignas(16) DepthOfFieldReduceConstants {
    // 입력 크기와 쓰는 밉의 크기다.
    shader::ShaderInt4 reduceSizes;
    // x = bilateral 배율(밉 m: 0.5 ÷ 2^(m − 1)), y = 읽기 view의 기준 밉(TextureViewBaseMip),
    // 나머지 0이다.
    shader::ShaderFloat4 reduceScale;
};

} // namespace rocks::render
