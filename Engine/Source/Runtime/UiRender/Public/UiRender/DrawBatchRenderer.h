#pragma once

#include <Graphics/Device.h>
#include <RenderBase/ShaderSet.h>
#include <UiCore/DrawBatch.h>

namespace rocks::ui {

// UI 파이프라인의 stencil 쓰임이다(Docs/Design/UiToolkit 45.7절 SH-F4 — UE stencil clipping
// zone). stencil 대상 pass(zone 명령이 있는 pass)의 파이프라인은 깊이·stencil 형식을 pass와 같이
// 가져야 하므로(Vulkan·Metal) zone 없는 명령도 Ignore 변형으로 그린다.
enum class UiStencilMode : uint8 {
    // 깊이·stencil attachment가 없는 pass다.
    None,
    // stencil pass 안의 zone 없는 명령이다(시험·쓰기 끔).
    Ignore,
    // zone 목록이 모두 겹친 화소만 그린다(Equal — 기준 값 maskingId + zone 수).
    Equal,
    // 첫 zone을 쓴다(Replace, 색 쓰기 끔 — 기준 값 maskingId + 1).
    WriteFirst,
    // 나머지 zone을 쓴다(IncrementSaturate, 색 쓰기 끔).
    WriteNext
};

// 파이프라인의 stencil 설정이다. mode가 None이 아니면 depthFormat은 pass 깊이·stencil 형식이다.
struct UiPipelineStencil {
    UiStencilMode mode = UiStencilMode::None;
    graphics::PixelFormat depthFormat = graphics::PixelFormat::Unknown;
};

// 파이프라인이 그리는 색 대상이다. 형식만 주면 창과 보관 표면의 규칙을 따른다: RGBA8Unorm에는
// 셰이더가 sRGB로 부호화한 값을 쓴다. 게임의 render target은 RGBA8Unorm에도 선형 값을 담으므로
// encodes를 거짓으로 준다(Docs/Design/ScreenCanvas 7장).
//
// 사용 예:
//   DrawBatchRenderer::CreateSolidPipeline(device, shaders, graphics::PixelFormat::RGBA8Unorm);
//   DrawBatchRenderer::CreateSolidPipeline(device, shaders, UiPipelineTarget(format, false));
struct UiPipelineTarget {
    // 형식 하나로 만드는 것이 보통이라 암시 변환을 둔다.
    constexpr UiPipelineTarget(graphics::PixelFormat colorFormat) noexcept
        : UiPipelineTarget(colorFormat, colorFormat == graphics::PixelFormat::RGBA8Unorm) {
    }

    constexpr UiPipelineTarget(graphics::PixelFormat colorFormat, bool encodesColor) noexcept
        : format(colorFormat), encodes(encodesColor) {
    }

    friend constexpr bool operator==(const UiPipelineTarget& left,
                                     const UiPipelineTarget& right) noexcept {
        return left.format == right.format && left.encodes == right.encodes;
    }

    graphics::PixelFormat format;
    // 셰이더가 끝에서 sRGB로 부호화한다. 거짓이면 선형 값을 낸다.
    bool encodes;
};

// 상자와 삼각형이 읽는 것이다.
enum class UiBlendSource : uint8 {
    // 정점 색뿐이다.
    Color,
    // 직선 알파 텍스처다.
    Image,
    // 부호화된 값을 담은 감마 렌더 타깃이다.
    GammaImage,
    // R이 덮임률인 텍스처다(UiTextureSampling::Mask).
    Coverage,
    // 한 채널 회색 그림이다(UiTextureSampling::Grayscale).
    Grayscale
};
inline constexpr uint32 UiBlendSourceCount = static_cast<uint32>(UiBlendSource::Grayscale) + 1;

// UI 그리기 파이프라인을 만든다(Docs/Design/UiToolkit 18.4절 — UiLaneRenderer가 렌더 lane에서
// 연다). 파이프라인은 DrawVertex의 position·uv·color와 16 byte 화면 변환 상수를 받는다. 셰이더는
// 엔진 셰이더 집합(UiShaderTypes 등록, 9.1절 UW1a)의 UI 셰이더이고, 반환한 파이프라인은 호출자가
// Retire한다. 집합이 Ready가 아니면 NotReady, UI 셰이더 타입이 없으면 NotFound다.
//
// target이 혼합 공간을 정한다(53.8절 1항): encodes면 셰이더가 끝에서 sRGB로 부호화하고(감마 공간
// 혼합), 아니면 선형 값을 낸다(RGBA8UnormSrgb이면 장치가 부호화).
class ROCKS_UIRENDER_API DrawBatchRenderer {
public:
    // 단색 사각형용 파이프라인을 만든다.
    static Result<graphics::PipelineHandle>
    CreateSolidPipeline(graphics::Device& device, render::ShaderSet& shaders,
                        const UiPipelineTarget& target,
                        const UiPipelineStencil& stencil = {}) noexcept;
    // blend로 섞는 단색이나 텍스처를 그린다(Docs/Design/ScreenCanvas 5.3절). Translucent는
    // 단색·이미지 파이프라인과 같다. 모르는 값이면 InvalidArgument다.
    static Result<graphics::PipelineHandle>
    CreateBlendPipeline(graphics::Device& device, render::ShaderSet& shaders,
                        const UiPipelineTarget& target, PaintBlend blend, UiBlendSource source,
                        const UiPipelineStencil& stencil = {}) noexcept;
    // 채움색에 source를 곱하는 둥근 상자다. 모르는 값이면 InvalidArgument다.
    static Result<graphics::PipelineHandle>
    CreateRoundedPicturePipeline(graphics::Device& device, render::ShaderSet& shaders,
                                 const UiPipelineTarget& target, UiBlendSource source,
                                 const UiPipelineStencil& stencil = {}) noexcept;
    // 직선 알파 텍스처(이미지·컬러 글리프·장면)를 정점 색에 곱한다.
    static Result<graphics::PipelineHandle>
    CreateImagePipeline(graphics::Device& device, render::ShaderSet& shaders,
                        const UiPipelineTarget& target,
                        const UiPipelineStencil& stencil = {}) noexcept;
    // 이미지 파이프라인과 같고 텍스처가 부호화된 값을 담은 감마 렌더 타깃이다(끌기 미리보기 등).
    static Result<graphics::PipelineHandle>
    CreateGammaImagePipeline(graphics::Device& device, render::ShaderSet& shaders,
                             const UiPipelineTarget& target,
                             const UiPipelineStencil& stencil = {}) noexcept;
    // 투명 바탕에 그린 하위 트리는 RGB에 알파가 이미 곱해져 있다.
    static Result<graphics::PipelineHandle>
    CreateRetainedPipeline(graphics::Device& device, render::ShaderSet& shaders,
                           const UiPipelineTarget& target,
                           const UiPipelineStencil& stencil = {}) noexcept;
    // 보관 파이프라인과 같고 표면이 부호화된 값을 담은 감마 렌더 타깃이다. 표면과 대상의 공간이
    // 같으면 읽은 값을 그대로 섞는다(UE NoGamma).
    static Result<graphics::PipelineHandle>
    CreateGammaRetainedPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                const UiPipelineTarget& target,
                                const UiPipelineStencil& stencil = {}) noexcept;
    // R8 글리프의 R을 덮임률로 읽고 정점 색의 알파에 곱한다.
    static Result<graphics::PipelineHandle>
    CreateMaskPipeline(graphics::Device& device, render::ShaderSet& shaders,
                       const UiPipelineTarget& target,
                       const UiPipelineStencil& stencil = {}) noexcept;
    // premultiplied 마스크 표면의 A를 덮임률로 읽고 정점 색의 알파에 곱한다(모양 그림자 —
    // Docs/Design/UiToolkit 45.6절 6항).
    static Result<graphics::PipelineHandle>
    CreateAlphaMaskPipeline(graphics::Device& device, render::ShaderSet& shaders,
                            const UiPipelineTarget& target,
                            const UiPipelineStencil& stencil = {}) noexcept;
    // 둥근 상자(채움 + 안쪽 외곽선, straight 알파)를 그린다(UW3a).
    static Result<graphics::PipelineHandle>
    CreateRoundedBoxPipeline(graphics::Device& device, render::ShaderSet& shaders,
                             const UiPipelineTarget& target,
                             const UiPipelineStencil& stencil = {}) noexcept;
    // 둥근 상자의 채움색에 직선 알파 텍스처를 곱한다(brush uv로 읽는다). 그리기 상수는 둥근 상자와
    // 같다.
    static Result<graphics::PipelineHandle>
    CreateRoundedImagePipeline(graphics::Device& device, render::ShaderSet& shaders,
                               const UiPipelineTarget& target,
                               const UiPipelineStencil& stencil = {}) noexcept;
    // 위와 같고 텍스처가 부호화된 값을 담은 감마 렌더 타깃이다.
    static Result<graphics::PipelineHandle>
    CreateGammaRoundedImagePipeline(graphics::Device& device, render::ShaderSet& shaders,
                                    const UiPipelineTarget& target,
                                    const UiPipelineStencil& stencil = {}) noexcept;
    // 안티에일리어싱 선(uv = 가장자리 거리, straight 알파)을 그린다(Docs/Design/UiToolkit 30.2절).
    static Result<graphics::PipelineHandle>
    CreateLinePipeline(graphics::Device& device, render::ShaderSet& shaders,
                       const UiPipelineTarget& target,
                       const UiPipelineStencil& stencil = {}) noexcept;
    // 거리장 글자를 그린다(Docs/Design/UiToolkit 49.2절 UO1a — UiDistanceFieldText.rsf, straight
    // 알파). Sdf는 한 채널 거리(R8의 r 또는 MTSDF의 a — 상수 params2.x로 고른다), Msdf는 rgb
    // 중앙값이다. 그리기 상수는 UiDistanceFieldConstants(48 byte)다.
    static Result<graphics::PipelineHandle>
    CreateSdfTextPipeline(graphics::Device& device, render::ShaderSet& shaders,
                          const UiPipelineTarget& target,
                          const UiPipelineStencil& stencil = {}) noexcept;
    static Result<graphics::PipelineHandle>
    CreateMsdfTextPipeline(graphics::Device& device, render::ShaderSet& shaders,
                           const UiPipelineTarget& target,
                           const UiPipelineStencil& stencil = {}) noexcept;
    // 흐림 사슬 결과를 흐림 명령 사각형에 둥근 모서리 덮임으로 합성한다(Docs/Design/UiToolkit
    // 18.9절 4 — UiBackdropBlur.rsf).
    static Result<graphics::PipelineHandle>
    CreateBlurPipeline(graphics::Device& device, render::ShaderSet& shaders,
                       const UiPipelineTarget& target,
                       const UiPipelineStencil& stencil = {}) noexcept;
    // liquid glass를 SDF 모양 굴절·반사광으로 합성한다(Docs/Design/UiToolkit 43.5절 — UiGlass.rsf).
    static Result<graphics::PipelineHandle>
    CreateGlassPipeline(graphics::Device& device, render::ShaderSet& shaders,
                        const UiPipelineTarget& target,
                        const UiPipelineStencil& stencil = {}) noexcept;
    // Dual Kawase 사슬 pass다(18.9절 3 — 네 표본 줄이기·같은 크기, 두 배 키우기). 정점 버퍼 없는
    // 전체화면 삼각형(RenderBase FullscreenTriangleVertex)으로 그린다.
    static Result<graphics::PipelineHandle>
    CreateBlurResamplePipeline(graphics::Device& device, render::ShaderSet& shaders,
                               const UiPipelineTarget& target,
                               const UiPipelineStencil& stencil = {}) noexcept;
    // 텍스처를 대상 전체에 blend 없이 옮긴다(45.7절 SH-F4 UiPresentCopy — 창 zone 프레임의 중간
    // 텍스처를 스왑 체인에, Load 창의 백버퍼 사본을 중간 텍스처에). 엔진 셰이더
    // FullscreenTriangleVertex + CopyTexturePixel이고 텍스처는 slot Source다.
    static Result<graphics::PipelineHandle>
    CreatePresentCopyPipeline(graphics::Device& device, render::ShaderSet& shaders,
                              const UiPipelineTarget& target,
                              const UiPipelineStencil& stencil = {}) noexcept;
    // 창 색의 사본에 색각 행렬을 곱해 창 전체를 덮는다(Docs/Design/Renderer 51.8.8절 —
    // UiColorVision.rsf). 텍스처는 slot UiColorVisionSource, 그리기 상수는 64 byte다.
    static Result<graphics::PipelineHandle>
    CreateColorVisionPipeline(graphics::Device& device, render::ShaderSet& shaders,
                              const UiPipelineTarget& target,
                              const UiPipelineStencil& stencil = {}) noexcept;
    // 창의 장면 층과 UI 층을 합쳐 대상 전체를 덮는다(Docs/Design/Renderer 51.8.17절 —
    // UiHdrComposite.rsf). 텍스처는 slot UiHdrScene·UiHdrLayer, 그리기 상수는 80 byte다.
    static Result<graphics::PipelineHandle>
    CreateHdrCompositePipeline(graphics::Device& device, render::ShaderSet& shaders,
                               const UiPipelineTarget& target,
                               const UiPipelineStencil& stencil = {}) noexcept;
    // stencil 설정을 파이프라인 desc에 넣는다(깊이 형식·stencil 시험·zone 쓰기의 색 쓰기 끔). UI
    // 머티리얼 파이프라인도 같은 규칙으로 만든다(45.7절 SH-F4b). mode가 None이면 바꾸지 않는다.
    static void ApplyStencil(const UiPipelineStencil& stencil,
                             graphics::PipelineDesc& desc) noexcept;
    static Result<graphics::PipelineHandle>
    CreateBlurUpsamplePipeline(graphics::Device& device, render::ShaderSet& shaders,
                               const UiPipelineTarget& target,
                               const UiPipelineStencil& stencil = {}) noexcept;
};

} // namespace rocks::ui
