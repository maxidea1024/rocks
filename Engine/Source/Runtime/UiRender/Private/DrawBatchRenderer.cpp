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
    CoverageRoundedImage,
    GrayscaleRoundedImage,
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

constexpr graphics::VertexAttribute ElementAttributes[] = {
    {0, graphics::VertexFormat::Float2, 0, offsetof(DrawVertex, position)},
    {1, graphics::VertexFormat::Float4, 0, offsetof(DrawVertex, color)},
    {2, graphics::VertexFormat::Float2, 0, offsetof(DrawVertex, uv)},
    {3, graphics::VertexFormat::Float4, 0, offsetof(DrawVertex, material)}};
constexpr graphics::VertexStream ElementStreams[] = {
    {sizeof(DrawVertex), graphics::VertexStepRate::Vertex}};

// 섞는 방법의 블렌드 상태다(Docs/Design/ScreenCanvas 5.3절). 픽셀 셰이더가 내는 값은
// CreateBlendPipeline이 함께 고른다.
graphics::ColorTargetBlend BlendStateOf(PaintBlend blend) noexcept {
    using graphics::BlendFactor;
    graphics::ColorTargetBlend state = render::AlphaBlend();
    switch (blend) {
    case PaintBlend::Translucent:
    case PaintBlend::Opaque:
        break;
    case PaintBlend::Additive:
        // 대상 알파를 올리면 보관 표면을 합칠 때 뒤를 가린다.
        state = render::AdditiveBlend();
        state.sourceAlpha = BlendFactor::Zero;
        break;
    case PaintBlend::Modulate:
        state.sourceColor = BlendFactor::DestinationColor;
        state.destinationColor = BlendFactor::InverseSourceAlpha;
        state.sourceAlpha = BlendFactor::Zero;
        state.destinationAlpha = BlendFactor::One;
        break;
    case PaintBlend::AlphaComposite:
        state = render::PremultipliedAlphaBlend();
        break;
    case PaintBlend::AlphaHoldout:
        state.sourceColor = BlendFactor::Zero;
        state.sourceAlpha = BlendFactor::Zero;
        break;
    }

    return state;
}

// 텍스처를 읽는 source의 셰이더 순열 값이다.
UiPictureSource PictureSourceOf(UiBlendSource source) noexcept {
    switch (source) {
    case UiBlendSource::GammaImage:
        return UiPictureSource::Gamma;
    case UiBlendSource::Coverage:
        return UiPictureSource::Coverage;
    case UiBlendSource::Grayscale:
        return UiPictureSource::Grayscale;
    case UiBlendSource::Color:
    case UiBlendSource::Image:
        break;
    }

    return UiPictureSource::Linear;
}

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
                                                const UiPipelineTarget& target, UiShader shader,
                                                const UiPipelineStencil& stencil = {}) noexcept {
    // 흐림 합성은 위치·위젯 안 위치(색 칸)만 읽고, 사슬 pass는 정점 버퍼가 없다(전체화면 삼각형).
    // 복사·색각·층 합성도 전체화면 삼각형이다.
    const bool chain = shader == UiShader::BlurResample || shader == UiShader::BlurUpsample ||
                       shader == UiShader::PresentCopy || shader == UiShader::ColorVision ||
                       shader == UiShader::HdrComposite;
    const bool textured =
        shader != UiShader::Solid && shader != UiShader::Blur && shader != UiShader::Glass;
    const bool roundedImage =
        shader == UiShader::RoundedImage || shader == UiShader::GammaRoundedImage ||
        shader == UiShader::CoverageRoundedImage || shader == UiShader::GrayscaleRoundedImage;
    const uint32 attributeCount = roundedImage ? RoundedImageAttributeCount
                                  : textured   ? TexturedAttributeCount
                                               : SolidAttributeCount;
    graphics::PipelineDesc desc;
    if (!chain) {
        desc.layout = {Span<const graphics::VertexAttribute>(ElementAttributes, attributeCount),
                       ElementStreams};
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
    desc.colorFormats[0] = target.format;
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
    const bool gamma = target.encodes;
    const uint32 output = UiPixelPermutation(gamma);
    switch (shader) {
    case UiShader::Solid:
        return CreateUiPipeline(device, shaders, UiSolidVertexType, UiSolidPixelType, desc, output);
    case UiShader::Image:
        return CreateUiPipeline(device, shaders, UiImageVertexType, UiImagePixelType, desc,
                                UiPixelPermutation(gamma, UiPictureSource::Linear));
    case UiShader::GammaImage:
        return CreateUiPipeline(device, shaders, UiImageVertexType, UiImagePixelType, desc,
                                UiPixelPermutation(gamma, UiPictureSource::Gamma));
    case UiShader::Mask:
        return CreateUiPipeline(device, shaders, UiImageVertexType, UiMaskPixelType, desc, output);
    case UiShader::Retained:
        return CreateUiPipeline(device, shaders, UiImageVertexType, UiRetainedPixelType, desc,
                                UiPixelPermutation(gamma, UiPictureSource::Linear));
    case UiShader::GammaRetained:
        return CreateUiPipeline(device, shaders, UiImageVertexType, UiRetainedPixelType, desc,
                                UiPixelPermutation(gamma, UiPictureSource::Gamma));
    case UiShader::RoundedBox:
        return CreateUiPipeline(device, shaders, UiRoundedBoxVertexType, UiRoundedBoxPixelType,
                                desc, output);
    case UiShader::RoundedImage:
        return CreateUiPipeline(device, shaders, UiRoundedImageVertexType, UiRoundedImagePixelType,
                                desc, UiPixelPermutation(gamma, UiPictureSource::Linear));
    case UiShader::GammaRoundedImage:
        return CreateUiPipeline(device, shaders, UiRoundedImageVertexType, UiRoundedImagePixelType,
                                desc, UiPixelPermutation(gamma, UiPictureSource::Gamma));
    case UiShader::CoverageRoundedImage:
        return CreateUiPipeline(device, shaders, UiRoundedImageVertexType, UiRoundedImagePixelType,
                                desc, UiPixelPermutation(gamma, UiPictureSource::Coverage));
    case UiShader::GrayscaleRoundedImage:
        return CreateUiPipeline(device, shaders, UiRoundedImageVertexType, UiRoundedImagePixelType,
                                desc, UiPixelPermutation(gamma, UiPictureSource::Grayscale));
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
                                       const UiPipelineTarget& target,
                                       const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, target, UiShader::Solid, stencil);
}

Result<graphics::PipelineHandle> DrawBatchRenderer::CreateBlendPipeline(
    graphics::Device& device, render::ShaderSet& shaders, const UiPipelineTarget& target,
    PaintBlend blend, UiBlendSource source, const UiPipelineStencil& stencil) noexcept {
    if (static_cast<uint32>(blend) >= PaintBlendCount ||
        static_cast<uint32>(source) >= UiBlendSourceCount) {
        return Result<graphics::PipelineHandle>::Failure(ErrorCode::InvalidArgument);
    }

    const bool textured = source != UiBlendSource::Color;
    const uint32 attributeCount = textured ? TexturedAttributeCount : SolidAttributeCount;
    graphics::PipelineDesc desc;
    desc.layout = {Span<const graphics::VertexAttribute>(ElementAttributes, attributeCount),
                   ElementStreams};
    desc.drawConstantBytes = UiDrawConstantBytes;
    desc.colorFormats[0] = target.format;
    desc.blend[0] = BlendStateOf(blend);
    ApplyPipelineStencil(stencil, desc);

    const bool gamma = target.encodes;
    const bool multiplied = blend == PaintBlend::Additive || blend == PaintBlend::Modulate;
    if (!textured) {
        // 단색에는 텍스처의 알파가 없어 Opaque는 straight 출력이다. AlphaComposite는 색에 알파를
        // 곱해야 덮은 결과가 그것과 같다.
        const bool premultiplied = multiplied || blend == PaintBlend::AlphaComposite;
        return CreateUiPipeline(device, shaders, UiSolidVertexType,
                                premultiplied ? UiSolidPremultipliedPixelType : UiSolidPixelType,
                                desc, UiPixelPermutation(gamma));
    }

    const UiPictureSource picture = PictureSourceOf(source);
    if (blend == PaintBlend::Translucent || blend == PaintBlend::AlphaHoldout) {
        return CreateUiPipeline(device, shaders, UiImageVertexType, UiImagePixelType, desc,
                                UiPixelPermutation(gamma, picture));
    }

    const UiBlendOutput output = multiplied ? UiBlendOutput::Premultiplied
                                 : blend == PaintBlend::Opaque
                                     ? UiBlendOutput::Coverage
                                     : UiBlendOutput::PremultipliedTexture;
    return CreateUiPipeline(device, shaders, UiImageVertexType, UiImageBlendPixelType, desc,
                            UiImageBlendPermutation(gamma, picture, output));
}

Result<graphics::PipelineHandle> DrawBatchRenderer::CreateRoundedPicturePipeline(
    graphics::Device& device, render::ShaderSet& shaders, const UiPipelineTarget& target,
    UiBlendSource source, const UiPipelineStencil& stencil) noexcept {
    UiShader shader = UiShader::RoundedBox;
    switch (source) {
    case UiBlendSource::Color:
        break;
    case UiBlendSource::Image:
        shader = UiShader::RoundedImage;
        break;
    case UiBlendSource::GammaImage:
        shader = UiShader::GammaRoundedImage;
        break;
    case UiBlendSource::Coverage:
        shader = UiShader::CoverageRoundedImage;
        break;
    case UiBlendSource::Grayscale:
        shader = UiShader::GrayscaleRoundedImage;
        break;
    default:
        return Result<graphics::PipelineHandle>::Failure(ErrorCode::InvalidArgument);
    }

    return CreatePipeline(device, shaders, target, shader, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateImagePipeline(graphics::Device& device, render::ShaderSet& shaders,
                                       const UiPipelineTarget& target,
                                       const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, target, UiShader::Image, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateGammaImagePipeline(graphics::Device& device, render::ShaderSet& shaders,
                                            const UiPipelineTarget& target,
                                            const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, target, UiShader::GammaImage, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateMaskPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                      const UiPipelineTarget& target,
                                      const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, target, UiShader::Mask, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateAlphaMaskPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                           const UiPipelineTarget& target,
                                           const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, target, UiShader::AlphaMask, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateRetainedPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                          const UiPipelineTarget& target,
                                          const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, target, UiShader::Retained, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateGammaRetainedPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                               const UiPipelineTarget& target,
                                               const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, target, UiShader::GammaRetained, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateRoundedBoxPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                            const UiPipelineTarget& target,
                                            const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, target, UiShader::RoundedBox, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateRoundedImagePipeline(graphics::Device& device, render::ShaderSet& shaders,
                                              const UiPipelineTarget& target,
                                              const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, target, UiShader::RoundedImage, stencil);
}

Result<graphics::PipelineHandle> DrawBatchRenderer::CreateGammaRoundedImagePipeline(
    graphics::Device& device, render::ShaderSet& shaders, const UiPipelineTarget& target,
    const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, target, UiShader::GammaRoundedImage, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateLinePipeline(graphics::Device& device, render::ShaderSet& shaders,
                                      const UiPipelineTarget& target,
                                      const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, target, UiShader::Line, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateSdfTextPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                         const UiPipelineTarget& target,
                                         const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, target, UiShader::SdfText, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateMsdfTextPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                          const UiPipelineTarget& target,
                                          const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, target, UiShader::MsdfText, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateBlurPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                      const UiPipelineTarget& target,
                                      const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, target, UiShader::Blur, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateGlassPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                       const UiPipelineTarget& target,
                                       const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, target, UiShader::Glass, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateBlurResamplePipeline(graphics::Device& device, render::ShaderSet& shaders,
                                              const UiPipelineTarget& target,
                                              const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, target, UiShader::BlurResample, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateBlurUpsamplePipeline(graphics::Device& device, render::ShaderSet& shaders,
                                              const UiPipelineTarget& target,
                                              const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, target, UiShader::BlurUpsample, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreatePresentCopyPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                             const UiPipelineTarget& target,
                                             const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, target, UiShader::PresentCopy, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateColorVisionPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                             const UiPipelineTarget& target,
                                             const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, target, UiShader::ColorVision, stencil);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateHdrCompositePipeline(graphics::Device& device, render::ShaderSet& shaders,
                                              const UiPipelineTarget& target,
                                              const UiPipelineStencil& stencil) noexcept {
    return CreatePipeline(device, shaders, target, UiShader::HdrComposite, stencil);
}

void DrawBatchRenderer::ApplyStencil(const UiPipelineStencil& stencil,
                                     graphics::PipelineDesc& desc) noexcept {
    ApplyPipelineStencil(stencil, desc);
}

} // namespace rocks::ui
