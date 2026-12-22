#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/AlphaHoldout.h>
#include <Renderer/FullscreenPixelShader.h>

// height fog pass의 그래프 쪽이다(Docs/Design/Renderer 28.2절 RS5a). 엔진 셰이더
// FullscreenTriangleVertex·HeightFogPixel이 깊이(SRV)에서 위치를 되돌려 안개를 계산하고
// SceneColor에 dst = fog.rgb + dst × fog.a로 섞는다(UE 블렌드 One·SrcAlpha, RGB만 쓴다).
// RendererGpu가 장면에 안개가 있는 view마다 불투명 조명 뒤에 넣는다(Deferred는 조명 pass 뒤,
// Forward+는 base pass 뒤).
//
// 사용 예(엔진 집합을 열 때 한 번, view마다 pass 하나):
//   render::HeightFogShaders shaders;
//   render::OpenHeightFog(allocator, engineSet, slots, shaders);
//   render::HeightFogInputs inputs{...};          // bindings에 View·Fog가 묶여 있다
//   render::AddHeightFogPass(graph, cache, engineSet, shaders, inputs);
namespace rocks::render {

// 열린 안개 pass 셰이더다(1표본 HeightFogPixel과 표본별 HeightFogMsaaPixel — 31.9절 RS8b1).
struct HeightFogShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    SampledFullscreenPixelShaders pixel;
};

// view 하나의 안개 pass 입력이다(그래프 자원 — 같은 그래프의 것).
struct HeightFogInputs {
    GraphTexture sceneColor;
    GraphTexture depth;
    // 장면 색·깊이의 표본 수(1·2·4)다. 2 이상이면 표본별 PS가 MSAA 깊이를 표본마다 읽는다.
    uint32 sampleCount = 1;
    // view 사각형(픽셀)이다.
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    // View·Fog 상수가 묶인 공유 상수 묶음이다(값으로 잡는다).
    const SharedConstantBindings* bindings = nullptr;
    // 먼 하늘빛 LUT(28.8절 RS5g — 장면 LUT의 distantSkyLight, 대기가 없으면
    // CreateSkyAtmosphereBlackLut의 1×1 검정)다. 필수다.
    GraphTexture distantSkyLightLut;
    // 볼륨 안개 적분 볼륨(40.5b절 VF2 — 끄면 1×1×1 빈 볼륨, Fog 상수 적용 표지가 0)이다. 필수다.
    GraphTexture volumetricFogIntegrated;
    // 지역 안개 볼륨(40.5e절 LFV1 — PackLocalFogVolumeData를 올린 RGBA32Float view, tile 목록
    // R32Uint view, sky 조도 SH 텍스처)이다. 필수다(볼륨이 없으면 머리만 — 수 0).
    GraphBufferView localFogVolumeData;
    GraphBufferView localFogVolumeTiles;
    GraphTexture localFogVolumeSkyIrradiance;
    // 광선 축 가림(40.5g절 LS1b — 다운샘플 RGBA16Float, 없으면 1×1 흰색)이다. 필수다.
    GraphTexture lightShaftOcclusion;
    // 합성 blend다(46.6절 HO3 — view viewFlags로 HeightFogAlphaBlendFor가 고른다).
    EnvironmentAlphaBlend alphaBlend = EnvironmentAlphaBlend::Rgb;
};

// 엔진 집합에서 안개 pass 셰이더를 연다(표본별 판은 장치에 표본 빈도 shading이 있을 때만 —
// FullscreenPixelShader.h). 실패: HeightFogPixel·HeightFogMsaaPixel·FullscreenTriangleVertex가
// 없음(엔진 셰이더 쿠킹이 오래됨) NotFound, 공유 상수·자원 지도를 만들 수 없음 — 모두 Log Error와
// 그 오류다.
ROCKS_RENDERER_API Result<void> OpenHeightFog(Allocator& allocator, ShaderSet& shaders,
                                              const SharedConstantSlotTable& slots,
                                              HeightFogShaders& out) noexcept;

// view 하나의 안개 pass를 넣는다(SceneColor Load·섞기, view 사각형 viewport·scissor). 실패:
// bindings·먼 하늘빛 LUT가 없음 InvalidArgument(LUT는 Log Error), 그
// 표본 수의 셰이더가 열리지 않음(표본 빈도 shading 없음·1·2·4 밖) Unsupported — Log Error, 그래프
// arena·파이프라인 오류(그래프 오류로도 남는다).
ROCKS_RENDERER_API Result<void> AddHeightFogPass(RenderGraph& graph, PipelineCache& cache,
                                                 ShaderSet& shaders, const HeightFogShaders& opened,
                                                 const HeightFogInputs& inputs) noexcept;

} // namespace rocks::render
