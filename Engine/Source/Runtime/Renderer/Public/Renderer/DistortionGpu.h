#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/PipelineState.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/FullscreenPixelShader.h>
#include <Renderer/RoughRefractionGpu.h>

// 굴절 적용의 그래프 쪽이다(Docs/Design/Renderer 28.4절 RS5c). 누적 pass(머티리얼 pass —
// RendererGpu)가 채운 Distortion 텍스처로 SceneColor를 다시 쓴다: SceneColor를 복사(Copy pass)하고
// 엔진 셰이더 FullscreenTriangleVertex·DistortionApplyPixel이 복사본을 offset 위치에서 point로
// 표본해 SceneColor 전체에 쓴다(UE DistortApplyScreenPS — rough refraction 없는 경로, 기본
// SF_Point). 분리 반투명(28.4.1절 RS5c2)이면 합성판 DistortionApplyCompositePixel이 휜 값 위에 분리
// 색·투과를 합성한다(UE Merge — 반투명 표면은 휘지 않는다).
//
// 사용 예(엔진 집합을 열 때 한 번, 굴절이 있는 view마다 한 번):
//   render::DistortionShaders shaders;
//   render::OpenDistortion(allocator, engineSet, slots, shaders);
//   render::DistortionApplyInputs inputs{...};    // bindings에 View가 묶여 있다
//   render::AddDistortionApplyPasses(graph, cache, engineSet, shaders, inputs);
namespace rocks::render {

// 열린 굴절 적용 셰이더다(1표본 DistortionApplyPixel과 표본별 DistortionApplyMsaaPixel — 31.9절
// RS8b1).
struct DistortionShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    SampledFullscreenPixelShaders pixel;
    // 분리 반투명 합성판(1표본만 — 28.4.1절 RS5c2)이다.
    FullscreenPixelShader composite;
    // 흐린 배경을 읽는 판(53.10절 FU10)이다.
    SampledFullscreenPixelShaders roughPixel;
    FullscreenPixelShader roughComposite;
};

// 거친 굴절(53.10절 FU10)의 입력이다. background가 null이면 흐리지 않는다.
struct RoughRefractionApplyInputs {
    // AddRoughRefractionBackgroundPasses의 결과다.
    GraphTexture background;
    // 누적 대상 1·2(표본 수는 distortion과 같다)다.
    GraphTexture varianceCoverage;
    GraphTexture distance;
    // 파란 잡음 시스템 텍스처(RenderBase 11.6절)다.
    GraphTexture blueNoise;
    // 읽을 가장 높은 밉(RoughRefractionMaxMip)과 읽는 자리를 흔드는 폭이다.
    float maxMip = 0.0f;
    float dithering = 0.0f;
};

// view 하나의 굴절 적용 입력이다(같은 그래프의 자원).
struct DistortionApplyInputs {
    GraphTexture sceneColor;
    // 누적 offset(SceneColor와 같은 크기·표본 수 RGBA16Float)이다.
    GraphTexture distortion;
    // 분리 반투명(28.4.1절 RS5c2)의 분리 색(rgb C, α 배경 가시도 — SceneColor 크기)과 Modulate
    // 투과(SceneColor 크기, Modulate batch가 없으면 흰 1×1)다. 둘 다 null이면 sceneColor에 반투명이
    // 이미 그려져 있고(28.4절 경로), 둘 다 있으면 sceneColor는 반투명 없는 장면색이다.
    GraphTexture translucentColor;
    GraphTexture translucentTransmittance;
    // 장면 색·누적의 표본 수(1·2·4)다. 2 이상이면 복사본도 그 표본 수이고 표본별 PS가 같은 표본
    // 번호로 읽는다.
    uint32 sampleCount = 1;
    RoughRefractionApplyInputs rough;
    // SceneColor 크기(복사본을 같은 크기로 만든다)와 view 사각형(픽셀)이다.
    IntVec2 bufferSize;
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    // View 상수가 묶인 공유 상수 묶음이다(값으로 잡는다).
    const SharedConstantBindings* bindings = nullptr;
    // 장면 색 alpha를 그대로 두는가다(46.8절 HO5 — primitive alpha holdout view, UE
    // DistortionRendering.cpp:969–973 Merge 블렌드 alpha Zero·One). 참이면 적용 pass의 쓰기 mask가
    // RGB다(DistortionApplyWriteMask).
    bool preserveAlpha = false;
};

// 굴절 적용 pass의 쓰기 mask다(46.8절 HO5): alpha 보존이면 RGB, 아니면 전부다.
constexpr graphics::ColorWriteMask DistortionApplyWriteMask(bool preserveAlpha) noexcept {
    return preserveAlpha ? graphics::ColorWriteMask::Red | graphics::ColorWriteMask::Green |
                               graphics::ColorWriteMask::Blue
                         : graphics::ColorWriteMask::All;
}

// 엔진 집합에서 굴절 적용 셰이더를 연다(표본별 판은 장치에 표본 빈도 shading이 있을 때만 —
// FullscreenPixelShader.h). 실패: DistortionApplyPixel·DistortionApplyMsaaPixel·
// DistortionApplyCompositePixel(과 RoughRefractionApply* 판)·FullscreenTriangleVertex가 없음(엔진
// 셰이더 쿠킹이 오래됨)
// NotFound, 공유 상수·자원 지도를 만들 수 없음 — 모두 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenDistortion(Allocator& allocator, ShaderSet& shaders,
                                               const SharedConstantSlotTable& slots,
                                               DistortionShaders& out) noexcept;

// SceneColor 복사 pass와 적용 pass를 넣는다. 실패: 분리 입력이 하나만 있거나 분리 입력이 있는데
// 표본 수가 1이 아님(호출 계약 위반) InvalidArgument — Log Error, 그 표본 수의 셰이더가 열리지
// 않음(표본 빈도 shading 없음·1·2·4 밖) Unsupported — Log Error, 그래프 arena·자원·파이프라인
// 오류(그래프 오류로도 남는다).
ROCKS_RENDERER_API Result<void>
AddDistortionApplyPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                         const DistortionShaders& opened,
                         const DistortionApplyInputs& inputs) noexcept;

} // namespace rocks::render
