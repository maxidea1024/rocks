#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphBufferSrvParameter.h>
#include <RenderGraph/Parameters/GraphBufferUavParameter.h>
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

// setup CS의 dispatch별 상수다(64 byte — 셰이더는 DepthOfFieldSetupRoot.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldSetupRoot", RootConstants)
struct alignas(16) DepthOfFieldSetupConstants {
    // 장면 색의 view 사각형 min x·y와 폭·높이다.
    shader::ShaderInt4 setupSceneRect;
    // 무한 배경 반경·전경 한도(0 이하)·배경 한도(모두 × encoded 기준 폭)와 초점 거리(cm)다.
    shader::ShaderFloat4 setupFocus;
    // 거리 흐림 반경(× encoded 기준 폭)·지수(1 ÷ cm)와 1 ÷ 깊이 = device Z × z + w의 z·w다.
    shader::ShaderFloat4 setupBlur;
    // 초점이 맞은 것으로 보는 배경의 CoC 반경(× encoded 기준 폭 — 음수면 끔), 나머지 0이다.
    shader::ShaderFloat4 setupOffset;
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

// 조리개 모양 LUT CS의 자원이다(51.5.7절 PP2b — 엔진 타입 DepthOfFieldBokehLutCompute): 32 × 32
// LUT 하나다.
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldBokehLut")
struct alignas(16) DepthOfFieldBokehLutParameters {
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        dofBokehLutTarget;
};

// LUT CS의 dispatch별 상수다(48 byte — 셰이더는 DepthOfFieldBokehLutRoot.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldBokehLutRoot", RootConstants)
struct alignas(16) DepthOfFieldBokehLutConstants {
    // 형식(DepthOfFieldBokehLutFormat), 모양(1 곧은 날, 2 둥근 날), 날 수, 0이다.
    shader::ShaderInt4 lutOptions;
    // 회전(라디안), CoC 반경 → 외접원·내접원 배율, squeeze다.
    shader::ShaderFloat4 lutShape;
    // 둥근 날의 원 반경과 그 중심이 bokeh 중심에서 떨어진 거리(나머지 0)다.
    shader::ShaderFloat4 lutBlade;
};

// gather CS의 자원이다(51.5.7절 PP2b — 엔진 타입 DepthOfFieldGatherCompute): gather 입력 밉(색,
// 알파 view CoC), 넓힌 CoC 타일 둘, 조리개 모양 LUT(약한 흐림은 EdgeFactor, 나머지는
// GatherOffset), 층 색·층 알파(알파 view)·배경 가림 대상이다. 퍼뮤테이션이 쓰지 않는 자리는 비워
// 둔다. 색은 bilinear clamp, LUT는 bilinear wrap 샘플러다.
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldGather")
struct alignas(16) DepthOfFieldGatherParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> dofGatherColor;
    GraphTextureParameter<shader::ShaderTexture2D<float>> dofGatherCoc;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofGatherTileForeground;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofGatherTileBackground;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofGatherBokehLut;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        dofGatherTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        dofGatherAlphaTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        dofGatherOcclusionTarget;
};

// gather CS의 dispatch별 상수다(80 byte — 셰이더는 DepthOfFieldGatherRoot.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldGatherRoot", RootConstants)
struct alignas(16) DepthOfFieldGatherConstants {
    // 입력(preprocess) 크기와 gather 크기다.
    shader::ShaderInt4 gatherSizes;
    // 고리 수(3–5), 입력 밉 수, squeeze, 1 ÷ squeeze다.
    shader::ShaderFloat4 gatherKernel;
    // 입력 텍스처의 밉 0 크기와 그 역이다.
    shader::ShaderFloat4 gatherReduced;
    // Petzval 변환(51.5.10절 PP2e): 세기, 감쇠 지수, 제외 사각형 반 크기 x·y와 그 모서리
    // 반경(나머지 0)이다. 낮은 품질 판은 쓰지 않는다.
    shader::ShaderFloat4 gatherPetzval;
    shader::ShaderFloat4 gatherPetzvalBox;
};

// postfilter CS의 자원이다(51.5.7절 PP2b — 엔진 타입 DepthOfFieldPostfilterCompute): 모은 층의
// 색·알파(알파 view), 넓힌 CoC 타일 둘(최댓값 판만), 결과다.
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldPostfilter")
struct alignas(16) DepthOfFieldPostfilterParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> dofPostfilterColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofPostfilterAlpha;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofPostfilterTileForeground;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofPostfilterTileBackground;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        dofPostfilterTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        dofPostfilterAlphaTarget;
};

// postfilter CS의 dispatch별 상수다(16 byte — 셰이더는 DepthOfFieldPostfilterRoot.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldPostfilterRoot", RootConstants)
struct alignas(16) DepthOfFieldPostfilterConstants {
    // gather 크기, 층(0 전경, 3 배경 — DepthOfFieldTileGather.rsh), 0이다.
    shader::ShaderInt4 postfilterOptions;
};

// 밝은 점 고르기 CS의 자원이다(51.5.8절 PP2c — 엔진 타입 DepthOfFieldScatterSelectCompute): gather
// 입력(색, 알파 view CoC), 이웃 비교용 축소 색, 노출 1 × 1(없으면 입력 색을 묶고 상수로 알린다),
// 흩뿌릴 목록(raw), 입력 밉 0의 대상이다.
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldScatterSelect")
struct alignas(16) DepthOfFieldScatterSelectParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> dofSelectColor;
    GraphTextureParameter<shader::ShaderTexture2D<float>> dofSelectCoc;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofSelectNeighbors;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofSelectExposure;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> dofSelectList;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        dofSelectColorTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>
        dofSelectCocTarget;
};

// 고르기 CS의 dispatch별 상수다(80 byte — 셰이더는 DepthOfFieldScatterSelectRoot.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldScatterSelectRoot", RootConstants)
struct alignas(16) DepthOfFieldScatterSelectConstants {
    // 입력(preprocess) 크기와 밉 0 크기다.
    shader::ShaderInt4 selectSizes;
    // 축소 텍스처 크기, 노출 텍스처가 있는가(0·1), 0이다.
    shader::ShaderInt4 selectNeighbors;
    // 전경·배경 묶음 한도(0이면 흩뿌리지 않는다)와 첫 묶음 번호다.
    shader::ShaderUint4 selectGroups;
    // encoded CoC → gather CoC 배율, 최소 CoC 반경(gather 픽셀), squeeze ÷ π, 1 ÷ preExposure다.
    shader::ShaderFloat4 selectScale;
    // 이웃 비교 색 상한, 밝은 점을 버리는 문턱(0이면 끔), 나머지 0이다.
    shader::ShaderFloat4 selectLimits;
};

// 목록 묶기 CS의 자원이다(51.5.8절 PP2c — 엔진 타입 DepthOfFieldScatterPackCompute): 목록(raw)과
// 간접 그리기 인자 둘(R32Uint)이다.
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldScatterPack")
struct alignas(16) DepthOfFieldScatterPackParameters {
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> dofPackList;
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>>
        dofPackArguments;
};

// 묶기 CS의 dispatch별 상수다(16 byte — 셰이더는 DepthOfFieldScatterPackRoot.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldScatterPackRoot", RootConstants)
struct alignas(16) DepthOfFieldScatterPackConstants {
    // 전경·배경 묶음 한도와 첫 묶음 번호다.
    shader::ShaderUint4 packGroups;
};

// 흩뿌리기 VS·PS의 자원이다(51.5.8절 PP2c — 엔진 타입 DepthOfFieldScatterVertex·
// DepthOfFieldScatterPixel): 목록(RGBA32Float typed view, VS), 조리개 모양 LUT(EdgeFactor,
// bilinear wrap), 배경 가림이다. 퍼뮤테이션이 쓰지 않는 자리는 비워 둔다.
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldScatter")
struct alignas(16) DepthOfFieldScatterParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> dofScatterList;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofScatterBokehLut;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofScatterOcclusion;
};

// 흩뿌리기 그리기별 상수다(128 byte — 셰이더는 DepthOfFieldScatterRoot.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldScatterRoot", RootConstants)
struct alignas(16) DepthOfFieldScatterConstants {
    // gather 크기의 역, gather 폭 ÷ preprocess 폭, CoC 반경 → 외접원 배율이다.
    shader::ShaderFloat4 scatterView;
    // squeeze, 1 ÷ squeeze, 조리개 방향(전경 −1, 배경 1), Petzval 제외 사각형의 모서리 반경이다.
    shader::ShaderFloat4 scatterShape;
    // 층의 첫 묶음 번호다(정수 — 상수 칸 하나에 형을 섞지 않으려고 float로 둔다, 묶음 수는 2^24
    // 아래라 정확하다). 아래는 렌즈 판(DEPTH_OF_FIELD_SCATTER_LENS)만 읽는다.
    float scatterFirstGroup;
    // 렌즈 통의 반경(cm)과, 통 끝 면에서 본 조리개 반경 = x + y × 부호 있는 CoC 반경(cm)이다.
    float scatterBarrelRadius;
    shader::ShaderFloat2 scatterAperture;
    // Petzval 세기, 감쇠 지수, 제외 사각형 반 크기 x·y다.
    shader::ShaderFloat4 scatterPetzval;
    // 화면 자리(가운데 0, 끝 ±1)를 통 끝 면의 자리로 바꾸는 배율(cm)과 시선의 기울기다.
    shader::ShaderFloat4 scatterBarrel;
    // 가림판 셋: 방향 × 기울기 x·y, 화면 가운데 점의 한계, 시선이 비스듬할 때 한계가 늘어나는
    // 정도(cm)다.
    shader::ShaderFloat4 scatterFlag0;
    shader::ShaderFloat4 scatterFlag1;
    shader::ShaderFloat4 scatterFlag2;
};

// 합치기 CS의 자원이다(51.5.9절 PP2d — 엔진 타입 DepthOfFieldRecombineCompute): 전체 해상도
// 색(setup 결과나 장면 색)과 깊이, 조리개 모양 LUT(PixelToCoc), 흐린 층 넷의 색·알파(알파 view),
// 결과다. 퍼뮤테이션이 쓰지 않는 자리는 비워 둔다. 층은 bilinear clamp 샘플러다.
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldRecombine")
struct alignas(16) DepthOfFieldRecombineParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> dofRecombineColor;
    GraphTextureParameter<shader::ShaderTexture2D<float>> dofRecombineDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofRecombineBokehLut;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofRecombineForeground;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofRecombineForegroundAlpha;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofRecombineHoles;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofRecombineHolesAlpha;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofRecombineSlight;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofRecombineBackground;
    GraphTextureParameter<shader::ShaderTexture2D<>> dofRecombineBackgroundAlpha;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        dofRecombineTarget;
};

// 합치기 CS의 dispatch별 상수다(112 byte — 셰이더는 DepthOfFieldRecombineRoot.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "DepthOfFieldRecombineRoot", RootConstants)
struct alignas(16) DepthOfFieldRecombineConstants {
    // 장면 텍스처 안 view 사각형(최솟점, 크기)이다.
    shader::ShaderInt4 recombineRect;
    // 사각형 안 픽셀 가운데 → 층 자리(gather 픽셀)의 배율과 이동이다.
    shader::ShaderFloat4 recombineMapping;
    // 층 크기, 프레임 번호 mod 8, 1 ÷ squeeze다.
    shader::ShaderFloat4 recombineLayer;
    // 전체 해상도에서 모으는 가장 큰 CoC(gather 픽셀), encoded CoC → gather CoC 배율, divisor, 약한
    // 흐림 층의 범위를 넓히는 정도다.
    shader::ShaderFloat4 recombineCoc;
    // DepthOfFieldCocFromDeviceZ의 focus·blur·inFocusRadius(x)다(gather 기준 폭).
    shader::ShaderFloat4 recombineFocus;
    shader::ShaderFloat4 recombineBlur;
    shader::ShaderFloat4 recombineOffset;
};

} // namespace rocks::render
