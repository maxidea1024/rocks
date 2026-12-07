#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <Graphics/DeviceCaps.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/PipelineCache.h>
#include <RenderData/PostSettings.h>
#include <RenderData/RenderIds.h>
#include <RenderGraph/RenderGraph.h>

// 업스케일러 계약이다(Docs/Design/Renderer 29.8절 RS6c, 계획 12.1절 — UE ISpatialUpscaler·
// ITemporalUpscaler). render 크기의 색을 출력 사각형 크기로 옮기는 pass를 그래프에 넣는다. 사슬 안
// 자리는 종류가 정한다: spatial은 tone map·FXAA 뒤(LDR 부호화 입력), temporal은 tone map 앞(HDR —
// RS6d). 내장은 SpatialUpscaler(UE AddDefaultUpscalePass)이고 외부(FSR·DLSS·XeSS)는 U2·U3이다.
//
// 사용 예(사슬이 view마다 — 입력은 tone map 뒤 LDR 중간):
//   render::SpatialUpscaler upscaler(opened.upscaleRequest, opened.upscaleInputSlot,
//                                    settings.upscaleMethod);
//   render::UpscaleInputs in;
//   in.color = ldr;  in.renderSize = renderSize;
//   in.swapChain = swapChain;  in.outputRectMin = outputMin;  in.outputSize = outputSize;
//   auto written = upscaler.AddPasses(graph, cache, in);  // 스왑체인이면 null 텍스처
namespace rocks::render {

enum class UpscalerKind : uint8 {
    // 한 프레임만 읽는다(tone map 뒤, LDR 부호화 입력).
    Spatial = 0,
    // 이력을 쓴다(tone map 앞, HDR 입력 — RS6d).
    Temporal = 1,
};

// 업스케일러의 능력이다(QueryCaps).
struct UpscalerCaps {
    // 이 장치에서 쓸 수 있는지다. 거짓이면 나머지 칸은 뜻이 없다.
    bool supported = false;
    UpscalerKind kind = UpscalerKind::Spatial;
    // 필요 입력이다(깊이, motion vector, 투영 jitter, 노출 텍스처).
    bool needsDepth = false;
    bool needsMotion = false;
    bool needsJitter = false;
    bool needsExposure = false;
    // HDR(선형 장면) 입력을 받는지다. 거짓이면 tone map 뒤 부호화 값이다.
    bool hdrInput = false;
    // 내부 sharpen이 있는지다(있으면 사슬 sharpen과 겹치지 않게 호스트가 고른다).
    bool internalSharpen = false;
    // 받는 화면 비율(render ÷ 출력, 축마다) 범위다.
    float minFraction = 0.0f;
    float maxFraction = 0.0f;
};

// 출력 크기와 원하는 비율이다(Configure).
struct UpscaleConfig {
    IntVec2 outputSize;
    float fraction = 1.0f;
};

// Configure 결과다: 이 업스케일러가 쓸 render 크기와 실제 비율이다.
struct UpscalePlan {
    IntVec2 renderSize;
    float fraction = 1.0f;
};

// AddPasses 입력이다(그래프 자원은 같은 그래프의 것).
struct UpscaleInputs {
    // 입력 색과 그 사각형이다. spatial은 원점 사각형 LDR 중간(PostLdrFormat)이다.
    GraphTexture color{};
    IntVec2 colorRectMin;
    IntVec2 renderSize;
    // temporal 입력이다(UpscalerCaps의 needs* — 없으면 null).
    GraphTexture depth{};
    GraphTexture motion{};
    GraphTexture exposure{};
    GraphTexture reactiveMask{};
    GraphTexture transparencyMask{};
    // 출력: 스왑체인이 null이 아니면 그 스왑체인, 아니면 outputTexture(RendererDisplayFormat 렌더
    // 타깃)의 출력 사각형이다.
    graphics::SwapChainHandle swapChain{};
    GraphTexture outputTexture{};
    IntVec2 outputRectMin;
    IntVec2 outputSize;
    // 출력 대상을 먼저 지울지(처음 쓰는 view)다. 아니면 Load다(사각형 밖 보존).
    bool clearOutput = true;
    graphics::ClearColor clear{0.0f, 0.0f, 0.0f, 1.0f};
    // temporal 입력이다: view, 투영 jitter(픽셀), 프레임 간격(초), 이력 버림.
    ViewId view{};
    Vec2 jitter;
    float deltaTime = 0.0f;
    bool resetHistory = false;
};

// 업스케일러 interface다. 객체는 렌더러 스레드 하나에서 쓴다.
class ROCKS_RENDERER_API Upscaler {
public:
    virtual ~Upscaler() = default;

    // 장치에서의 능력이다.
    virtual UpscalerCaps QueryCaps(const graphics::DeviceCaps& caps) const noexcept = 0;

    // 출력 크기와 원하는 비율로 render 크기를 정한다. 실패: 출력 크기 < 1, 비율이 능력 범위 밖
    // (NaN 포함) InvalidArgument.
    virtual Result<UpscalePlan> Configure(const UpscaleConfig& config) const noexcept = 0;

    // 업스케일 pass를 넣는다. 반환은 출력 텍스처(스왑체인 출력이면 null)다. 실패: 입력 누락·
    // render ÷ 출력 비 범위 밖 InvalidArgument(Log Error), 그래프 오류.
    virtual Result<GraphTexture> AddPasses(RenderGraph& graph, PipelineCache& cache,
                                           const UpscaleInputs& inputs) noexcept = 0;

    // view의 이력을 버린다(view 제거·cut). 이력 없는 업스케일러는 아무것도 하지 않는다.
    virtual void RetireView(ViewId view) noexcept = 0;
};

// 내장 spatial 업스케일러다(UE ISpatialUpscaler::AddDefaultUpscalePass — Nearest·Bilinear·
// Catmull-Rom). 입력은 sRGB 부호화 LDR이고 출력은 sRGB view 대상에 선형으로 되돌려 쓴다.
// request·slot은 OpenPostChain의 upscaleRequest·upscaleInputSlot이다.
class ROCKS_RENDERER_API SpatialUpscaler final : public Upscaler {
public:
    SpatialUpscaler(const GraphicsPipelineRequest& request, uint32 inputSlot,
                    UpscaleMethod method) noexcept;

    UpscalerCaps QueryCaps(const graphics::DeviceCaps& caps) const noexcept override;
    Result<UpscalePlan> Configure(const UpscaleConfig& config) const noexcept override;
    Result<GraphTexture> AddPasses(RenderGraph& graph, PipelineCache& cache,
                                   const UpscaleInputs& inputs) noexcept override;
    void RetireView(ViewId view) noexcept override;

private:
    GraphicsPipelineRequest request;
    uint32 inputSlot = 0;
    UpscaleMethod method = UpscaleMethod::CatmullRom;
};

} // namespace rocks::render
