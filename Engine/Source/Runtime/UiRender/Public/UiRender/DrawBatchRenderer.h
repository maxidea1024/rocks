#pragma once

#include <Graphics/Device.h>
#include <RenderBase/ShaderSet.h>
#include <UiCore/DrawBatch.h>

namespace rocks::ui {

// UI 그리기 파이프라인을 만든다(Docs/Design/UiToolkit 18.4절 — UiLaneRenderer가 렌더 lane에서
// 연다). 파이프라인은 DrawVertex의 position·uv·color와 16 byte 화면 변환 상수를 받는다. 셰이더는
// 엔진 셰이더 집합(UiShaderTypes 등록, 9.1절 UW1a)의 UI 셰이더이고, 반환한 파이프라인은 호출자가
// Retire한다. 집합이 Ready가 아니면 NotReady, UI 셰이더 타입이 없으면 NotFound다.
class ROCKS_UIRENDER_API DrawBatchRenderer {
public:
    // 단색 사각형용 파이프라인을 만든다.
    static Result<graphics::PipelineHandle>
    CreateSolidPipeline(graphics::Device& device, render::ShaderSet& shaders,
                        graphics::PixelFormat format) noexcept;
    // 직선 알파 텍스처(이미지·컬러 글리프·장면)를 정점 색에 곱한다.
    static Result<graphics::PipelineHandle>
    CreateImagePipeline(graphics::Device& device, render::ShaderSet& shaders,
                        graphics::PixelFormat format) noexcept;
    // 투명 바탕에 그린 하위 트리는 RGB에 알파가 이미 곱해져 있다.
    static Result<graphics::PipelineHandle>
    CreateRetainedPipeline(graphics::Device& device, render::ShaderSet& shaders,
                           graphics::PixelFormat format) noexcept;
    // R8 글리프의 R을 덮임률로 읽고 정점 색의 알파에 곱한다.
    static Result<graphics::PipelineHandle>
    CreateMaskPipeline(graphics::Device& device, render::ShaderSet& shaders,
                       graphics::PixelFormat format) noexcept;
    // premultiplied 마스크 표면의 A를 덮임률로 읽고 정점 색의 알파에 곱한다(모양 그림자 —
    // Docs/Design/UiToolkit 45.6절 6항).
    static Result<graphics::PipelineHandle>
    CreateAlphaMaskPipeline(graphics::Device& device, render::ShaderSet& shaders,
                            graphics::PixelFormat format) noexcept;
    // 둥근 상자(채움 + 안쪽 외곽선, straight 알파)를 그린다(UW3a).
    static Result<graphics::PipelineHandle>
    CreateRoundedBoxPipeline(graphics::Device& device, render::ShaderSet& shaders,
                             graphics::PixelFormat format) noexcept;
    // 안티에일리어싱 선(uv = 가장자리 거리, straight 알파)을 그린다(Docs/Design/UiToolkit 30.2절).
    static Result<graphics::PipelineHandle>
    CreateLinePipeline(graphics::Device& device, render::ShaderSet& shaders,
                       graphics::PixelFormat format) noexcept;
    // 흐림 사슬 결과를 흐림 명령 사각형에 둥근 모서리 덮임으로 합성한다(Docs/Design/UiToolkit
    // 18.9절 4 — UiBackdropBlur.rsf).
    static Result<graphics::PipelineHandle>
    CreateBlurPipeline(graphics::Device& device, render::ShaderSet& shaders,
                       graphics::PixelFormat format) noexcept;
    // liquid glass를 SDF 모양 굴절·반사광으로 합성한다(Docs/Design/UiToolkit 43.5절 — UiGlass.rsf).
    static Result<graphics::PipelineHandle>
    CreateGlassPipeline(graphics::Device& device, render::ShaderSet& shaders,
                        graphics::PixelFormat format) noexcept;
    // Dual Kawase 사슬 pass다(18.9절 3 — 네 표본 줄이기·같은 크기, 두 배 키우기). 정점 버퍼 없는
    // 전체화면 삼각형(RenderBase FullscreenTriangleVertex)으로 그린다.
    static Result<graphics::PipelineHandle>
    CreateBlurResamplePipeline(graphics::Device& device, render::ShaderSet& shaders,
                               graphics::PixelFormat format) noexcept;
    static Result<graphics::PipelineHandle>
    CreateBlurUpsamplePipeline(graphics::Device& device, render::ShaderSet& shaders,
                               graphics::PixelFormat format) noexcept;
};

} // namespace rocks::ui
