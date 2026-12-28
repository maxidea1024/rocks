#include <UiRender/DrawBatchRenderer.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/PipelineStatePresets.h>
#include <UiRender/UiDistanceFieldConstants.h>
#include <UiRender/UiRoundedBoxConstants.h>
#include <UiRender/UiShaderTypes.h>
#include <stddef.h>

#include "UiTargetSpace.h"

namespace rocks::ui {

namespace {

enum class UiShader {
    Solid,
    Image,
    GammaImage,
    Mask,
    Retained,
    GammaRetained,
    AlphaMask,
    Blur,
    RoundedBox,
    RoundedImage,
    GammaRoundedImage,
    Line,
    SdfText,
    MsdfText,
    BlurResample,
    BlurUpsample,
    Glass,
    PresentCopy,
    ColorVision,
    HdrComposite
};

// 그리기별 상수 byte 수다(UiElements.rsf UiDrawConstants·UiBackdropBlur.rsf UiBlurConstants·
// UiBackdropBlurChain.rsf UiBlurPassConstants).
constexpr uint32 UiDrawConstantBytes = 16;
constexpr uint32 UiBlurConstantBytes = 64;
constexpr uint32 UiBlurPassConstantBytes = 64;
// UiColorVision.rsf UiColorVisionConstants다(행렬 세 행과 옵션).
constexpr uint32 UiColorVisionConstantBytes = 64;
// UiHdrComposite.rsf UiHdrCompositeConstants다(행렬 세 행, 옵션, 층 유무).
constexpr uint32 UiHdrCompositeConstantBytes = 80;
// UiGlass.rsf UiGlassConstants다(GlassShading.h GlassShaderConstants).
constexpr uint32 UiGlassConstantBytes = 112;
// UiLines.rsf UiLineConstants(화면·params)다.
constexpr uint32 UiLineConstantBytes = 32;

// 정점 속성 수다(위치·색, 텍스처는 UV를, 텍스처를 곱한 둥근 상자는 로컬 uv도 더한다).
constexpr uint32 SolidAttributeCount = 2;
constexpr uint32 TexturedAttributeCount = 3;
constexpr uint32 RoundedImageAttributeCount = 4;

// stencil 설정을 desc에 넣는다(45.7절 SH-F4). zone 쓰기는 색을 쓰지 않는다.
void ApplyPipelineStencil(const UiPipelineStencil& stencil, graphics::PipelineDesc& desc) noexcept {
    if (stencil.mode == UiStencilMode::None) {
        return;
    }

    desc.depthFormat = stencil.depthFormat;
    graphics::StencilFace face;
    switch (stencil.mode) {
    case UiStencilMode::None:
    case UiStencilMode::Ignore:
        return;
    case UiStencilMode::Equal:
        face.compare = graphics::CompareFunction::Equal;
        desc.depthStencil.stencilWriteMask = 0;
        break;
    case UiStencilMode::WriteFirst:
        face.pass = graphics::StencilOperation::Replace;
        break;
    case UiStencilMode::WriteNext:
        face.pass = graphics::StencilOperation::IncrementSaturate;
        break;
    }

    desc.depthStencil.stencilTest = true;
    desc.depthStencil.front = face;
    desc.depthStencil.back = face;
    if (stencil.mode == UiStencilMode::WriteFirst || stencil.mode == UiStencilMode::WriteNext) {
        desc.blend[0] = {};
        desc.blend[0].writeMask = graphics::ColorWriteMask::None;
    }
}

Result<graphics::PipelineHandle> CreatePipeline(graphics::Device& device,
                                                render::ShaderSet& shaders,
                                                graphics::PixelFormat format, UiShader shader,
                                                const UiPipelineStencil& stencil = {}) noexcept {
    // 흐림 합성은 위치·위젯 안 위치(색 칸)만 읽고, 사슬 pass는 정점 버퍼가 없다(전체화면 삼각형).
    // 복사·색각·층 합성도 전체화면 삼각형이다.
    const bool chain = shader == UiShader::BlurResample || shader == UiShader::BlurUpsample ||
                       shader == UiShader::PresentCopy || shader == UiShader::ColorVision ||
                       shader == UiShader::HdrComposite;
    const bool textured =
        shader != UiShader::Solid && shader != UiShader::Blur && shader != UiShader::Glass;
    const bool roundedImage =
        shader == UiShader::RoundedImage || shader == UiShader::GammaRoundedImage;
    const uint32 attributeCount = roundedImage ? RoundedImageAttributeCount
                                  : textured   ? TexturedAttributeCount
                                               : SolidAttributeCount;
    const graphics::VertexAttribute attributes[] = {
        {0, graphics::VertexFormat::Float2, 0, offsetof(DrawVertex, position)},
        {1, graphics::VertexFormat::Float4, 0, offsetof(DrawVertex, color)},
        {2, graphics::VertexFormat::Float2, 0, offsetof(DrawVertex, uv)},
        {3, graphics::VertexFormat::Float4, 0, offsetof(DrawVertex, material)}};
    const graphics::VertexStream streams[] = {
        {sizeof(DrawVertex), graphics::VertexStepRate::Vertex}};
    graphics::PipelineDesc desc;
    if (!chain) {
        desc.layout = {Span<const graphics::VertexAttribute>(attributes, attributeCount), streams};
    }

    // 복사 셰이더는 그리기별 상수를 읽지 않는다.
    desc.drawConstantBytes =
        shader == UiShader::PresentCopy                               ? 0
        : shader == UiShader::ColorVision                             ? UiColorVisionConstantBytes
        : shader == UiShader::HdrComposite                            ? UiHdrCompositeConstantBytes
        : chain                                                       ? UiBlurPassConstantBytes
        : shader == UiShader::Blur                                    ? UiBlurConstantBytes
        : shader == UiShader::Glass                                   ? UiGlassConstantBytes
        : shader == UiShader::RoundedBox || roundedImage              ? UiRoundedBoxConstantBytes
        : shader == UiShader::Line                                    ? UiLineConstantBytes
        : shader == UiShader::SdfText || shader == UiShader::MsdfText ? UiDistanceFieldConstantBytes
                                                                      : UiDrawConstantBytes;
    desc.colorFormats[0] = format;
    // 흐림 합성·사슬·유리·복사는 블렌드 없이 쓴다(합성은 원본과 직접 lerp — 18.9절 4·43.4절).
    if (shader != UiShader::Blur && shader != UiShader::Glass && !chain) {
        // 보관 표면은 premultiplied다(RGB에 알파가 이미 곱해져 있다).
        const bool premultiplied =
            shader == UiShader::Retained || shader == UiShader::GammaRetained;
        desc.blend[0] = premultiplied ? render::PremultipliedAlphaBlend() : render::AlphaBlend();
    }

    ApplyPipelineStencil(stencil, desc);

    // 감마 대상이면 셰이더가 부호화한다(53.8절 4항). 흐림·유리·복사 셰이더는 값을 옮기거나 대상
    // 값으로 계산하므로 순열이 없다.
    const bool gamma = detail::IsGammaTargetFormat(format);
    const uint32 output = UiPixelPermutation(gamma);
    switch (shader) {
    case UiShader::Solid:
        return CreateUiPipeline(device, shaders, UiSolidVertexType, UiSolidPixelType, desc, output);
    case UiShader::Image:
        return CreateUiPipeline(device, shaders, UiImageVertexType, UiImagePixelType, desc,
                                UiPixelPermutation(gamma, false));
    case UiShader::GammaImage:
        return CreateUiPipeline(device, shaders, UiImageVertexType, UiImagePixelType, desc,
                                UiPixelPermutation(gamma, true));
    case UiShader::Mask:
        return CreateUiPipeline(device, shaders, UiImageVertexType, UiMaskPixelType, desc, output);
    case UiShader::Retained:
        return CreateUiPipeline(device, shaders, UiImageVertexType, UiRetainedPixelType, desc,
                                UiPixelPermutation(gamma, false));
    case UiShader::GammaRetained:
        return CreateUiPipeline(device, shaders, UiImageVertexType, UiRetainedPixelType, desc,
                                UiPixelPermutation(gamma, true));
    case UiShader::RoundedBox:
        return CreateUiPipeline(device, shaders, UiRoundedBoxVertexType, UiRoundedBoxPixelType,
                                desc, output);
    case UiShader::RoundedImage:
        return CreateUiPipeline(device, shaders, UiRoundedImageVertexType, UiRoundedImagePixelType,
                                desc, UiPixelPermutation(gamma, false));
    case UiShader::GammaRoundedImage:
        return CreateUiPipeline(device, shaders, UiRoundedImageVertexType, UiRoundedImagePixelType,
                                desc, UiPixelPermutation(gamma, true));
    case UiShader::Line:
        return CreateUiPipeline(device, shaders, UiLineVertexType, UiLinePixelType, desc, output);
    case UiShader::SdfText:
        return CreateUiPipeline(device, shaders, UiDistanceFieldTextVertexType, UiSdfTextPixelType,
                                desc, output);
    case UiShader::MsdfText:
        return CreateUiPipeline(device, shaders, UiDistanceFieldTextVertexType, UiMsdfTextPixelType,
                                desc, output);
    case UiShader::BlurResample:
        return CreateUiPipeline(device, shaders, render::FullscreenTriangleVertexType,
                                UiBlurResamplePixelType, desc);
    case UiShader::BlurUpsample:
        return CreateUiPipeline(device, shaders, render::FullscreenTriangleVertexType,
                                UiBlurUpsamplePixelType, desc);
    case UiShader::Glass:
        return CreateUiPipeline(device, shaders, UiGlassVertexType, UiGlassPixelType, desc);
    case UiShader::AlphaMask:
        return CreateUiPipeline(device, shaders, UiImageVertexType, UiAlphaMaskPixelType, desc,
                                output);
    case UiShader::Blur:
        return CreateUiPipeline(device, shaders, UiBlurVertexType, UiBlurPixelType, desc);
    case UiShader::PresentCopy:
        return CreateUiPipeline(device, shaders, render::FullscreenTriangleVertexType,
                                render::CopyTexturePixelType, desc);
    case UiShader::ColorVision:
        return CreateUiPipeline(device, shaders, render::FullscreenTriangleVertexType,
                                UiColorVisionPixelType, desc);
    case UiShader::HdrComposite:
        return CreateUiPipeline(device, shaders, render::FullscreenTriangleVertexType,
                                UiHdrCompositePixelType, desc);
    }

    return Result<graphics::PipelineHandle>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateSolidPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                       graphics::PixelFormat format,
                                       const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::Solid, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateImagePipeline(graphics::Device& device, render::ShaderSet& shaders,
                                       graphics::PixelFormat format,
                                       const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::Image, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateGammaImagePipeline(graphics::Device& device, render::ShaderSet& shaders,
                                            graphics::PixelFormat format,
                                            const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::GammaImage, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateMaskPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                      graphics::PixelFormat format,
                                      const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::Mask, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateAlphaMaskPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                           graphics::PixelFormat format,
                                           const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::AlphaMask, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateRetainedPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                          graphics::PixelFormat format,
                                          const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::Retained, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateGammaRetainedPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                               graphics::PixelFormat format,
                                               const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::GammaRetained, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateRoundedBoxPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                            graphics::PixelFormat format,
                                            const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::RoundedBox, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateRoundedImagePipeline(graphics::Device& device, render::ShaderSet& shaders,
                                              graphics::PixelFormat format,
                                              const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::RoundedImage, stencil);
}

Result<graphics::PipelineHandle> DrawBatchRenderer::CreateGammaRoundedImagePipeline(
    graphics::Device& device, render::ShaderSet& shaders, graphics::PixelFormat format,
    const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::GammaRoundedImage, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateLinePipeline(graphics::Device& device, render::ShaderSet& shaders,
                                      graphics::PixelFormat format,
                                      const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::Line, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateSdfTextPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                         graphics::PixelFormat format,
                                         const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::SdfText, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateMsdfTextPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                          graphics::PixelFormat format,
                                          const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::MsdfText, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateBlurPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                      graphics::PixelFormat format,
                                      const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::Blur, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateGlassPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                       graphics::PixelFormat format,
                                       const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::Glass, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateBlurResamplePipeline(graphics::Device& device, render::ShaderSet& shaders,
                                              graphics::PixelFormat format,
                                              const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::BlurResample, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateBlurUpsamplePipeline(graphics::Device& device, render::ShaderSet& shaders,
                                              graphics::PixelFormat format,
                                              const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::BlurUpsample, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreatePresentCopyPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                             graphics::PixelFormat format,
                                             const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::PresentCopy, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateColorVisionPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                             graphics::PixelFormat format,
                                             const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::ColorVision, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateHdrCompositePipeline(graphics::Device& device, render::ShaderSet& shaders,
                                              graphics::PixelFormat format,
                                              const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::HdrComposite, stencil);
}

void DrawBatchRenderer::ApplyStencil(const UiPipelineStencil& stencil,
                                     graphics::PipelineDesc& desc) noexcept {
    ApplyPipelineStencil(stencil, desc);
}

} // namespace rocks::ui
