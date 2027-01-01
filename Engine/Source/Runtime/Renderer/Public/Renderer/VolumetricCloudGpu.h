#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <GraphicsTypes/Sampler.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/FullscreenPixelShader.h>
#include <Renderer/VirtualShadowReads.h>
#include <Renderer/VolumetricCloudShadow.h>
#include <RendererShaders/RendererShaderParameters.h>

// 볼륨 구름 엔진 PS 셋(1/2 깊이·재구성·합성)이다(Docs/Design/Renderer 44.5b절 VC2·44.5c절 VC3 — UE
// DownsampleDepthPixelShader CBMINMAX, ReconstructVolumetricRenderTargetPS,
// ComposeVolumetricRTOverScenePS UpsamplingMode 4). 머티리얼 추적 PS는
// RendererGpu(RendererVolumetricCloud.cpp)가 그린다.
//
// 사용 예(렌더러 — view마다, bindings에 View·VolumetricCloud가 묶였다):
//   auto depth = AddVolumetricCloudDepthDownsamplePass(graph, cache, engineSet, opened, inputs);
//   // … 추적 pass가 depth를 읽고 color·cloudDepth를 쓴다 …
//   AddVolumetricCloudComposePass(graph, cache, engineSet, opened, inputs, color, cloudDepth, fog);
namespace rocks::render {

// 추적 결과 형식이다: (휘도, 투과율) RGBA16Float, (앞 깊이 km, 추적 깊이 km) RG16Float, 1/2 깊이
// R32Float(UE 형식 — 형식 넷 렌더 타깃).
inline constexpr graphics::PixelFormat VolumetricCloudColorFormat =
    graphics::PixelFormat::RGBA16Float;
inline constexpr graphics::PixelFormat VolumetricCloudDepthFormat =
    graphics::PixelFormat::RG16Float;
inline constexpr graphics::PixelFormat VolumetricCloudHalfDepthFormat =
    graphics::PixelFormat::R32Float;
// holdout 덮개 형식이다(44.5g절 VC8e2 — UE PF_R16F, 추적 CS 쓰기 slot 2).
inline constexpr graphics::PixelFormat VolumetricCloudHoldoutFormat =
    graphics::PixelFormat::R16Float;
// 빈 공간 건너뛰기 앞 깊이 형식이다(44.5h절 VC7a — UE PF_R16F, km).
inline constexpr graphics::PixelFormat VolumetricCloudEmptySpaceSkippingFormat =
    graphics::PixelFormat::R16Float;
// min/max 갈래(44.5g절 VC8c)의 추적·재구성 깊이 형식((앞, 장면, closest, furthest) km — UE
// FDepthData 넷)과 1/2·1/4 min/max 장면 깊이 형식((min, max) device Z — UE G16R16F)이다.
inline constexpr graphics::PixelFormat VolumetricCloudTraceMinMaxDepthFormat =
    graphics::PixelFormat::RGBA16Float;
inline constexpr graphics::PixelFormat VolumetricCloudSceneDepthMinMaxFormat =
    graphics::PixelFormat::RG16Float;
// 구름 그림자 맵 형식이다(44.5d절 VC4 — (앞 깊이 km, 평균 소멸, 최대 광학 깊이, 0) RGBA16Float, UE
// R11G11B10F 대신: GLES 렌더 타깃 보장·앞 깊이 정밀도).
inline constexpr graphics::PixelFormat VolumetricCloudShadowFormat =
    graphics::PixelFormat::RGBA16Float;

// 그림자 맵 CS 종류다(2×2 축소 — UE MainShadowFilterCS, 1/2 추적 복제 — UE
// MainShadowTemporalProcessCS의 history 무효 갈래).
enum class VolumetricCloudShadowCompute : uint8 {
    Filter,
    Expand,
};
inline constexpr uint32 VolumetricCloudShadowComputeCount = 2;

// 열린 구름 엔진 셰이더다.
struct VolumetricCloudShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    FullscreenPixelShader depthDownsample;
    // min/max 깊이 PS 둘(44.5g절 VC8c — 장면 깊이 → 1/2 (min, max) → 1/4)이다.
    FullscreenPixelShader depthMinMax;
    FullscreenPixelShader depthMinMaxReduce;
    // 합성 PS와 그 표본별 판(44.5f절 VC6g — MSAA Forward+ view, 장치·형식에 없으면 For가
    // nullptr)이다.
    SampledFullscreenPixelShaders compose;
    // min/max 합성 PS와 그 표본별 판(44.5g절 VC8c — UE FMinMaxDepthAvailable, MSAA와 독립)이다.
    SampledFullscreenPixelShaders composeMinMax;
    // 한 표본 합성 PS와 그 표본별 판(44.5g절 VC8e1 — UE UpsamplingMode 2, Mode 2·3)이다.
    SampledFullscreenPixelShaders composeNearest;
    // 덮개 합성 PS와 그 표본별 판(44.5g절 VC8e2 — UE OutputAlphaHoldout, Mode 3)이다.
    SampledFullscreenPixelShaders composeHoldout;
    FullscreenPixelShader reconstruct;
    // 재구성 PS의 안개 판(44.5f절 VC6h3 — 반투명용 안개 든 출력을 더한다)이다.
    FullscreenPixelShader reconstructFog;
    // min/max 재구성 PS와 그 안개 판(44.5g절 VC8c — closest 결과를 더 쓴다)이다.
    FullscreenPixelShader reconstructMinMax;
    FullscreenPixelShader reconstructMinMaxFog;
    // Mode 2 재구성 PS와 그 안개 판(44.5g절 VC8e1 — 추적이 재구성의 1/4)이다.
    FullscreenPixelShader reconstructFull;
    FullscreenPixelShader reconstructFullFog;
    // 구름 위 고품질 공중 원근 PS와 구름 위 안개 PS(44.5f절 VC6h1)다.
    FullscreenPixelShader aerialPerspective;
    FullscreenPixelShader fog;
    // 그림자 맵 CS 둘(44.5d절 VC4 — 공유 상수 없음)이다.
    uint32 shadowEntries[VolumetricCloudShadowComputeCount] = {NoShaderSetEntry, NoShaderSetEntry};
    UniquePtr<ShaderResourceMap> shadowMaps[VolumetricCloudShadowComputeCount];
    // sky AO 필터 CS(44.5e절 VC5b — root 상수 VolumetricCloudSkyAoFilter)다.
    uint32 skyAoFilterEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> skyAoFilterMap;

    bool IsOpen() const noexcept {
        return compose.single.IsOpen() && depthDownsample.IsOpen() && reconstruct.IsOpen() &&
               reconstructFog.IsOpen() && aerialPerspective.IsOpen() && fog.IsOpen() &&
               depthMinMax.IsOpen() && depthMinMaxReduce.IsOpen() &&
               composeMinMax.single.IsOpen() && reconstructMinMax.IsOpen() &&
               reconstructMinMaxFog.IsOpen() && composeNearest.single.IsOpen() &&
               composeHoldout.single.IsOpen() && reconstructFull.IsOpen() &&
               reconstructFullFog.IsOpen() &&
               shadowMaps[VolumetricCloudShadowComputeCount - 1] != nullptr &&
               skyAoFilterMap != nullptr;
    }
};

// 추적 결과의 짝 샘플러다(bilinear, clamp — UE 합성의 bilinear 표본).
ROCKS_RENDERER_API graphics::SamplerDesc VolumetricCloudSampler() noexcept;

// 대기 광원 0·1의 구름 그림자 맵(44.5d절 VC4b — 맵 없는 광원은 호출자가 넣은 검정 1×1)을 파라미터
// 묶음에 넣는다. 짝 샘플러는 VolumetricCloudSampler(bilinear·clamp — UE GetCloudVolumetricShadow
// SamplerLinearClamp)다. 대기 LUT·sky light capture(44.5d절 VC4b5·VC4b5b)가 쓴다.
// 예: FillCloudShadowMapResources(cloudShadow.maps, parameters->cloudShadowMaps);
ROCKS_RENDERER_API void
FillCloudShadowMapResources(const GraphTexture (&maps)[VolumetricCloudShadowMaxLights],
                            CloudShadowMapResources& out) noexcept;

// 구름 그림자 맵 둘의 읽기 접근을 accesses에 더한다. 두 광원이 같은 텍스처(맵 없는 광원 둘의 검정
// 1×1)면 한 번만 선언한다.
ROCKS_RENDERER_API void
AddCloudShadowMapAccesses(const GraphTexture (&maps)[VolumetricCloudShadowMaxLights],
                          graphics::ResourceAccess access, GraphPassAccesses& accesses) noexcept;

// 구름 sky AO 맵(44.5e절 VC5b — 맵이 없으면 호출자가 넣은 검정 1×1)을 파라미터에 넣는다. 짝
// 샘플러는 VolumetricCloudSampler(bilinear·clamp)다. 예: FillCloudSkyAoMapResource(skyAo,
// parameters->cloudSkyAoMap);
ROCKS_RENDERER_API void
FillCloudSkyAoMapResource(GraphTexture map,
                          GraphTextureParameter<shader::ShaderTexture2D<>>& out) noexcept;

// sky AO 맵의 읽기 접근을 accesses에 더한다. 구름 그림자 맵 maps 가운데 같은 텍스처(맵 없음의 검정
// 1×1)가 있으면 이미 선언된 것이라 더하지 않는다(AddCloudShadowMapAccesses 뒤에 부른다).
ROCKS_RENDERER_API void
AddCloudSkyAoMapAccess(const GraphTexture (&maps)[VolumetricCloudShadowMaxLights],
                       GraphTexture skyAo, graphics::ResourceAccess access,
                       GraphPassAccesses& accesses) noexcept;

// 합성 PS의 늦은 안개 자원이다(44.5f절 VC6b — height fog pass와 같은 것: 먼 하늘빛 LUT, 볼륨 안개
// 적분 볼륨, 지역 안개 볼륨 헤더·볼륨 값 buffer·tile 목록·sky 조도 SH). 늦은 안개가 꺼져도 모두
// 있어야 한다(빈 대체 — 셰이더가 읽지 않는다).
struct VolumetricCloudComposeFogInputs {
    GraphTexture distantSkyLightLut;
    GraphTexture volumetricFogIntegrated;
    GraphBufferView localFogVolumeData;
    GraphBufferView localFogVolumeTiles;
    GraphTexture localFogVolumeSkyIrradiance;
};

// view 하나의 입력이다(그래프 자원 — 같은 그래프의 것).
struct VolumetricCloudPassInputs {
    // 1표본 장면 깊이(reversed-Z — MSAA view는 resolve 결과)와 장면 색(합성 대상 — MSAA view는 MSAA
    // 장면 색)이다.
    GraphTexture sceneDepth;
    GraphTexture sceneColor;
    // view 표본 수와 MSAA 장면 깊이(44.5f절 VC6g — 표본 수 > 1이면 깊이 attachment, 합성 표본별
    // 판만 읽는다)다.
    uint32 sampleCount = 1;
    GraphTexture sceneDepthMsaa;
    // Deferred view의 GBuffer B(44.5f절 VC6j 개정 515 — 합성의 물 픽셀 판정, 구름 상수
    // cloudTraceLayout.w 0일 때만 읽는다)다. GBuffer가 없는 view는 null이다.
    GraphTexture gbufferB;
    // 장면 view 사각형, 합성 원본 크기(VolumetricCloudRenderTarget::reconstructSize — 재구성 결과와
    // Mode 0·1의 1/2 깊이 크기, Mode 0·1은 view의 1/2 올림)와 추적 텍스처 크기다.
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    IntVec2 halfSize;
    IntVec2 traceSize;
    // 볼륨 렌더 타깃 방식(44.5g절 VC8e1 — VolumetricCloudRenderTarget::mode)이다. 재구성은 Mode 2면
    // Mode 2 판, 합성은 Mode 2·3이면 한 표본 판을 그린다.
    uint32 renderTargetMode = 0;
    // View·VolumetricCloud 상수가 묶인 공유 상수 묶음이다(값으로 잡는다).
    const SharedConstantBindings* bindings = nullptr;
    // view 표지(View 상수 viewFlags — 44.5f절 VC6i)다. 합성 blend가 전파 bit를 본다
    // (VolumetricCloudComposeBlendFor).
    uint32 viewFlags = 0;
};

// 머티리얼 추적 pass 입력이다: 추적 크기, 1/2 깊이, 먼 하늘빛 LUT(대기가 없으면 1×1 검정), sky
// light 조도 SH(7×1), 파란 잡음 시스템 텍스처(RenderBase 11.6절 — jitter), 대기 광원 0·1의 구름
// 그림자 맵(44.5d절 VC4b — 없으면 CreateVolumetricCloudShadowBlackTexture의 1×1 검정, null은
// 거부), 그 view의 광원 데이터 buffer와 그림자 atlas(44.5d절 VC4b2 — 대기 광원 0 불투명 그림자,
// 구름 상수가 끄면 읽지 않는다, null은 거부)다.
struct VolumetricCloudTraceInputs {
    IntVec2 traceSize;
    GraphTexture halfDepth;
    GraphTexture distantSkyLightLut;
    GraphTexture skyIrradiance;
    GraphTexture blueNoise;
    GraphTexture cloudShadowMaps[VolumetricCloudShadowMaxLights];
    GraphBufferView lightData;
    GraphTexture shadowAtlas;
    // 가상 그림자의 표와 풀이다(Docs/Design/VirtualShadows 8.8절). 없는 화면도 빈 것을 준다.
    VirtualShadowReads virtualShadows;
    // view light grid(44.5h절 VC7b — local 광원 퍼뮤테이션만 읽는다, localLights면 null이 아니어야
    // 한다)다.
    GraphBufferView lightGrid;
    // 카메라 AP 볼륨(44.5f절 VC6a — 대기가 없으면 빈 볼륨, 셰이더가 읽지 않는다)과 Mie·Rayleigh
    // 분리 AP 볼륨(VC6a2 — 분리하지 않으면 읽지 않는 자리)이다.
    GraphTexture aerialPerspective;
    GraphTexture aerialPerspectiveSeparated;
    // 볼륨 안개 적분 볼륨(44.5f절 VC6b — 추적 안 적용, 끄면 빈 볼륨 — 구름 안개 마커가 꺼지면 읽지
    // 않는다)이다.
    GraphTexture volumetricFogIntegrated;
    // 대기 투과율 LUT(44.5f절 VC6f — 표본마다 대기 투과율, 대기가 없으면 1×1 검정 — 읽지 않는다)다.
    GraphTexture transmittanceLut;
    // 직접 배치(44.5f절 VC6c2 — 반사·sky capture view)의 장면 색이다. 있으면 추적 PS가 여기에 바로
    // 섞고(rgb = src + dst × src.a, a = dst.a × src.a — UE BF_One·BF_SourceAlpha, 알파
    // BF_Zero·BF_SourceAlpha) 깊이 출력은 버리는 임시 대상(UE Cloud.DummyDepth)이며, 결과
    // (VolumetricCloudTraceTargets)는 비어 있다. halfDepth는 이때 장면 깊이다.
    GraphTexture directSceneColor;
    // 직접 배치 장면 색의 표본 수(44.5f절 VC6g — MSAA 직교 view, 픽셀 빈도로 모든 표본에 쓴다)다.
    // 직접 배치가 아니면 1이어야 한다(아니면 InvalidArgument).
    uint32 sampleCount = 1;
    // CS 추적을 끄는가다(44.5g절 VC8a — VolumetricCloudSettings::disableCompute). 끄지 않아도 CS는
    // VolumetricCloudTraceUsesCompute가 참일 때만이다.
    bool disableCompute = false;
    // 직접 배치 장면 색이 Storage 용도인가다(44.5g절 VC8b — VolumetricCloudSceneColorStorage가 참일
    // 때 장면 색을 만든 쪽이 더한다). 아니면 직접 배치는 PS다.
    bool directSceneColorStorage = false;
    // Mode 3 holdout 덮개를 누적하는가다(44.5g절 VC8e2 — VolumetricCloudAccumulatesHoldout, 직접
    // 배치는 거짓). 참이고 CS 갈래면 결과 holdout(추적 크기 VolumetricCloudHoldoutFormat)을 채운다.
    bool accumulateHoldout = false;
    // 빈 공간 건너뛰기를 요청하는가다(44.5h절 VC7a — 렌더러가 VolumetricCloudSettings::
    // emptySpaceSkipping ∧ 반사·하늘빛 capture view 아님으로 준다). CS 갈래이고 머티리얼에 빈 공간
    // 건너뛰기 CS가 있으면 추적 앞에 그 pass를 넣고 추적 CS가 앞 깊이를 읽는다
    // (VolumetricCloudUsesEmptySpaceSkipping). 아니면 추적 CS는 1 × 1 검정을 읽는다.
    bool emptySpaceSkipping = false;
    // local 광원 표본을 요청하는가다(44.5h절 VC7b — 렌더러가 VolumetricCloudSettings::
    // localLightsSampling으로 준다). CS 갈래면 추적 CS의 local 광원 퍼뮤테이션
    // (VolumetricCloudTraceLocalLightsPermutationId)이 lightGrid를 읽고, PS 갈래면 렌더러가 Warning
    // 한 번이고 local 광원 없이 추적한다.
    bool localLights = false;
    // 1/4 min/max 장면 깊이(44.5g절 VC8c — AddVolumetricCloudDepthMinMaxPasses)다. 있으면 min/max
    // 추적 CS로 그리고(halfDepth는 장면 깊이 — 읽지 않는다) 결과에 closest(secondary)가 있다.
    // 렌더러는 RendererGpu::VolumetricCloudTraceMinMax가 참일 때만 넣는다(아니면 InvalidArgument).
    GraphTexture sceneDepthMinMax;
    // view의 지역 안개 볼륨 값·tile 목록(44.5g절 VC8d — 늦은 안개·높이 안개 pass와 같은 버퍼)이다.
    // 필수다(비면 InvalidArgument). 추적 CS가 상수 표지 cloudTraceOutput.y가 켜졌을 때만 읽는다
    // (sky capture face는 읽지 않는 1원소 버퍼).
    GraphBufferView localFogVolumeData;
    GraphBufferView localFogVolumeTiles;
};

// 재구성 pass 입력이다(44.5c절 VC3): 이번 추적 결과 둘, 직전 재구성 결과 둘(history가 없으면 null —
// 상수 history 칸이 0이라 읽지 않는다), 1/2 깊이다. traceSecondary가 있으면 min/max 재구성(44.5g절
// VC8c)이다: 깊이는 넷이고, history가 있으면 historySecondary도 있어야 하며, 1/2 깊이는 읽지 않는다
// (null이어도 된다).
struct VolumetricCloudReconstructSources {
    GraphTexture traceColor;
    GraphTexture traceDepth;
    GraphTexture historyColor;
    GraphTexture historyDepth;
    GraphTexture halfDepth;
    GraphTexture traceSecondary;
    GraphTexture historySecondary;
};

// 고품질 공중 원근 view(44.5f절 VC6h1)의 구름 위 pass 입력이다: 구름 (휘도, 투과율)과 (앞 깊이 km,
// 추적 깊이 km)(추적 크기 — 추적 결과 또는 앞 pass 결과)와 추적 크기다. sceneColor가 있으면(직접
// 배치 view — 추적 크기가 view 크기) 결과를 장면 색에 섞고(rgb = src + dst × src.a, a = dst.a ×
// src.a, 표본 수 sampleCount의 픽셀 빈도 — viewport·섞기는 직접 배치 추적과 같다), 없으면 추적 크기
// RGBA16Float 결과를 만든다(sampleCount는 1이어야 한다). bindings에는 View·VolumetricCloud와
// pass마다 SkyAtmosphere·CloudShadowSampling·CloudSkyAoSampling(AP) 또는 Fog(안개)가 묶여 있어야
// 한다.
struct VolumetricCloudHighQualityInputs {
    GraphTexture cloudColor;
    GraphTexture cloudDepth;
    IntVec2 traceSize;
    GraphTexture sceneColor;
    uint32 sampleCount = 1;
    const SharedConstantBindings* bindings = nullptr;
};

// AP pass의 대기 자원이다: 장면 투과율·다중 산란 LUT와 대기 광원 0·1의 구름 그림자 맵·구름 sky AO
// 맵(맵이 없으면 검정 1×1 — null은 거부), 대기 광원의 불투명 그림자(53.6절)가 읽는 view 광원
// 데이터와 그림자 atlas(null은 거부)다.
struct VolumetricCloudAerialPerspectiveResources {
    GraphTexture transmittanceLut;
    GraphTexture multiScatteringLut;
    GraphTexture cloudShadowMaps[VolumetricCloudShadowMaxLights];
    GraphTexture cloudSkyAoMap;
    GraphBufferView opaqueLightData;
    GraphTexture opaqueShadowAtlas;
    // 그 광원이 가상 그림자를 쓸 때 읽는 표와 풀이다(표의 null은 거부).
    VirtualShadowReads opaqueVirtualShadows;
};

// 구름 위 안개 pass의 자원이다: 먼 하늘빛 LUT(height fog — 대기가 없으면 1×1 검정)와 볼륨 안개
// 적분 볼륨(끄면 빈 볼륨)이다.
struct VolumetricCloudFogResources {
    GraphTexture distantSkyLightLut;
    GraphTexture volumetricFogIntegrated;
};

// 추적 결과다((휘도, 투과율)·(앞 깊이, 추적 깊이)). 그리지 못했으면 비어 있다. fogged는 재구성
// 안개 판(44.5f절 VC6h3)만 채운다: color에 늦은 안개를 덮은 (휘도, 투과율)(RGBA16Float, color와
// 같은 크기 — 반투명 위 구름이 읽는다)이고, 그 밖에는 비어 있다. secondary는 min/max 갈래(44.5g절
// VC8c)만 채운다: closest (휘도, 투과율)(RGBA16Float)이고, 그때 depth는 RGBA16Float (앞, 장면,
// closest, furthest) km다. holdout은 Mode 3 덮개 누적(44.5g절 VC8e2 — VolumetricCloudTraceInputs::
// accumulateHoldout) ∧ CS 갈래만 채운다: 추적 크기 R16Float
// 덮개(AddVolumetricCloudComposeHoldoutPass가 읽는다)다.
struct VolumetricCloudTraceTargets {
    GraphTexture color;
    GraphTexture depth;
    GraphTexture fogged;
    GraphTexture secondary;
    GraphTexture holdout;
};

// 엔진 집합에서 구름 셰이더를 연다. 실패: 타입이 없음(옛 쿠킹 — NotFound, Log 없음 — 쓰려는 view가
// Error 한 번), 지도를 만들 수 없음(Log Error).
ROCKS_RENDERER_API Result<void> OpenVolumetricCloud(Allocator& allocator, ShaderSet& shaders,
                                                    const SharedConstantSlotTable& slots,
                                                    VolumetricCloudShaders& out) noexcept;

// 구름 그림자 맵이 없는 광원의 표본 자리(1×1 VolumetricCloudShadowFormat 0 — 광학 깊이 0, 44.5d절
// VC4b)를 만든다. 실패: 그래프 오류.
ROCKS_RENDERER_API Result<GraphTexture>
CreateVolumetricCloudShadowBlackTexture(RenderGraph& graph) noexcept;

// 반투명 위 구름(44.5f절 VC6h2)의 구름 없는 버퍼 둘(1×1 — 색 (0, 0, 0, 1)·깊이 0, UE
// BlackAlphaOneDummy·BlackDummy)을 만든다. 덮어도 안개가 그대로다. 실패: 그래프 오류.
ROCKS_RENDERER_API Result<VolumetricCloudTraceTargets>
CreateVolumetricCloudOnTranslucentDummy(RenderGraph& graph) noexcept;

// min/max 깊이 pass 둘(44.5g절 VC8c — 장면 깊이 2 × 2 → 1/2 크기 (min, max), 그 2 × 2 → 추적
// 크기)을 넣고 1/4 min/max 텍스처(VolumetricCloudSceneDepthMinMaxFormat, 추적 크기)를 돌려준다.
// 실패: 열리지 않음·빈 입력(InvalidArgument), 그래프·파이프라인 오류. 예: auto quarter =
// AddVolumetricCloudDepthMinMaxPasses(graph, cache, shaders, opened, inputs);
ROCKS_RENDERER_API Result<GraphTexture>
AddVolumetricCloudDepthMinMaxPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                    const VolumetricCloudShaders& opened,
                                    const VolumetricCloudPassInputs& inputs) noexcept;

// 1/2 깊이 pass를 넣고 R32Float 텍스처(1/2 크기)를 돌려준다.
ROCKS_RENDERER_API Result<GraphTexture>
AddVolumetricCloudDepthDownsamplePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                      const VolumetricCloudShaders& opened,
                                      const VolumetricCloudPassInputs& inputs) noexcept;

// 재구성 pass를 넣고 (휘도, 투과율)·(앞 깊이, 깊이 버퍼 거리) 텍스처(inputs.halfSize)를 돌려준다
// (44.5c절 — Mode 0, inputs.renderTargetMode가 2면 Mode 2 판 — 44.5g절 VC8e1, 1/2 깊이를 읽지 않고
// min/max가 아니어야 한다). fog가 있으면(44.5f절 VC6h3 — VolumetricCloudFogsCloudOnTranslucent가
// 참인 view) 안개 판을 그리고 결과 fogged에 늦은 안개를 덮은 색을 채운다(bindings에 Fog가 묶여
// 있어야 한다). min/max 재구성(sources.traceSecondary — 44.5g절 VC8c)이면 결과 depth가 넷이고
// secondary(closest)를 더 채운다. 실패: 열리지 않음·빈 입력·history 짝이 맞지 않음·fog 자원
// 하나라도 없음(InvalidArgument), 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<VolumetricCloudTraceTargets>
AddVolumetricCloudReconstructPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                  const VolumetricCloudShaders& opened,
                                  const VolumetricCloudPassInputs& inputs,
                                  const VolumetricCloudReconstructSources& sources,
                                  const VolumetricCloudComposeFogInputs* fog = nullptr) noexcept;

// 그림자 맵 CS pass를 넣고 결과(VolumetricCloudShadowFormat, 저장소 — 다음 pass가 읽는다)를
// 돌려준다(44.5d절 VC4). Filter는 출력 크기 = floor(원본 ÷ 2), Expand는 출력 크기(전체 해상도)를
// 받는다. 실패: 열리지 않음·크기 0(InvalidArgument), 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<GraphTexture>
AddVolumetricCloudShadowComputePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                    const VolumetricCloudShaders& opened,
                                    VolumetricCloudShadowCompute kind, GraphTexture source,
                                    const IntVec2& outputSize) noexcept;

// sky AO 필터 CS pass를 넣고 결과(VolumetricCloudShadowFormat, size × size — 원본과 같은 크기)를
// 돌려준다(44.5e절 VC5b — 원본은 bilinear·clamp로 읽는다, 상수는
// ComputeVolumetricCloudSkyAoFilterConstants). 실패: 열리지 않음·크기 0(InvalidArgument), 그래프·
// 파이프라인 오류.
ROCKS_RENDERER_API Result<GraphTexture>
AddVolumetricCloudSkyAoFilterPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                  const VolumetricCloudShaders& opened, GraphTexture source,
                                  uint32 size,
                                  const VolumetricCloudSkyAoFilterConstants& constants) noexcept;

// 구름 위 고품질 공중 원근 pass를 넣고 결과(추적 크기 RGBA16Float, 장면 색 출력이면 그 장면 색)를
// 돌려준다(44.5f절 VC6h1 — 추적 픽셀마다 앞 깊이까지 대기 직접 ray march). 실패: 열리지 않음·입력
// 없음·크기 0·표본 수 0(InvalidArgument), 그래프·파이프라인 오류.
// 예: auto aerial = AddVolumetricCloudAerialPerspectivePass(graph, cache, shaders, opened, inputs,
//     sky);
ROCKS_RENDERER_API Result<GraphTexture> AddVolumetricCloudAerialPerspectivePass(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const VolumetricCloudShaders& opened, const VolumetricCloudHighQualityInputs& inputs,
    const VolumetricCloudAerialPerspectiveResources& resources) noexcept;

// 구름 위 안개 pass를 넣고 결과(AP pass와 같은 규칙)를 돌려준다(44.5f절 VC6h1 — height fog·볼륨
// 안개). 실패는 AP pass와 같다.
ROCKS_RENDERER_API Result<GraphTexture>
AddVolumetricCloudFogPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                          const VolumetricCloudShaders& opened,
                          const VolumetricCloudHighQualityInputs& inputs,
                          const VolumetricCloudFogResources& resources) noexcept;

// 합성 pass를 넣는다: 장면 색 = 장면 색 × 투과율 + 휘도(One·SrcAlpha, rgb만). 원본은 1/2 크기다.
// 구름 상수의 늦은 안개 마커(44.5f절 VC6b)가 켜지면 합성 표본에 안개를 덮는다(fog 자원 — 모두
// 있어야 한다, null이면 InvalidArgument). 공유 상수 묶음에 Fog slot이 있어야 한다. MSAA
// view(inputs.sampleCount > 1 — 44.5f절 VC6g)는 표본별 판이 MSAA 깊이(sceneDepthMsaa — 없으면
// InvalidArgument)를 표본마다 읽는다. 그 표본 수의 판이 열리지 않았으면 Error와 Unsupported다.
// cloudSecondary(closest — 재구성 결과 secondary)가 있으면 min/max 합성(44.5g절 VC8c)이고
// cloudDepth는 넷이다. inputs.renderTargetMode가 2·3이면 한 표본 합성(44.5g절 VC8e1 — min/max가
// 아니어야 한다)이다.
ROCKS_RENDERER_API Result<void>
AddVolumetricCloudComposePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                              const VolumetricCloudShaders& opened,
                              const VolumetricCloudPassInputs& inputs, GraphTexture cloudColor,
                              GraphTexture cloudDepth, const VolumetricCloudComposeFogInputs& fog,
                              GraphTexture cloudSecondary = {}) noexcept;

// 덮개 합성 pass를 넣는다(44.5g절 VC8e2 — UE OutputAlphaHoldout): 장면 알파 += 덮개
// (VolumetricCloudHoldoutComposeBlend — RGB는 그대로). 한 표본 합성(Mode 3)과 같은 시작 거리·앞
// 깊이 버림이고 늦은 안개는 없다. holdout은 추적 결과 holdout, cloudDepth는 같은 추적의 깊이, fog는
// 합성과 같은 자원(같은 파라미터 구조체라 묶는다 — 읽지 않는다)이다. 합성 pass 뒤에 넣는다. 실패:
// 입력이 비거나 inputs.renderTargetMode가 3이 아님(InvalidArgument), 그 밖은 합성 pass와 같다.
//
// 예: AddVolumetricCloudComposeHoldoutPass(graph, cache, engineSet, opened, inputs, traced.holdout,
// traced.depth, fog);
ROCKS_RENDERER_API Result<void>
AddVolumetricCloudComposeHoldoutPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                     const VolumetricCloudShaders& opened,
                                     const VolumetricCloudPassInputs& inputs, GraphTexture holdout,
                                     GraphTexture cloudDepth,
                                     const VolumetricCloudComposeFogInputs& fog) noexcept;

} // namespace rocks::render
