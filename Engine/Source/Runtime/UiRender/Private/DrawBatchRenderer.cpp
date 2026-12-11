#include <UiRender/DrawBatchRenderer.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/PipelineStatePresets.h>
#include <UiRender/UiRoundedBoxConstants.h>
#include <UiRender/UiShaderTypes.h>
#include <stddef.h>

namespace rocks::ui {

namespace {

enum class UiShader {
    Solid,
    Image,
    Mask,
    Retained,
    AlphaMask,
    Blur,
    RoundedBox,
    Line,
    BlurResample,
    BlurUpsample,
    Glass
};

// 그리기별 상수 byte 수다(UiElements.rsf UiDrawConstants·UiBackdropBlur.rsf UiBlurConstants·
// UiBackdropBlurChain.rsf UiBlurPassConstants).
constexpr uint32 UiDrawConstantBytes = 16;
constexpr uint32 UiBlurConstantBytes = 64;
constexpr uint32 UiBlurPassConstantBytes = 64;
// UiGlass.rsf UiGlassConstants다(GlassShading.h GlassShaderConstants).
constexpr uint32 UiGlassConstantBytes = 112;
// UiLines.rsf UiLineConstants(화면·params)다.
constexpr uint32 UiLineConstantBytes = 32;

// 정점 속성 수다(위치·색, 텍스처는 UV를 더한다).
constexpr uint32 SolidAttributeCount = 2;
constexpr uint32 TexturedAttributeCount = 3;

Result<graphics::PipelineHandle> CreatePipeline(graphics::Device& device,
                                                render::ShaderSet& shaders,
                                                graphics::PixelFormat format,
                                                UiShader shader) noexcept {
    // 흐림 합성은 위치·위젯 안 위치(색 칸)만 읽고, 사슬 pass는 정점 버퍼가 없다(전체화면 삼각형).
    const bool chain = shader == UiShader::BlurResample || shader == UiShader::BlurUpsample;
    const bool textured =
        shader != UiShader::Solid && shader != UiShader::Blur && shader != UiShader::Glass;
    const graphics::VertexAttribute attributes[] = {
        {0, graphics::VertexFormat::Float2, 0, offsetof(DrawVertex, position)},
        {1, graphics::VertexFormat::Float4, 0, offsetof(DrawVertex, color)},
        {2, graphics::VertexFormat::Float2, 0, offsetof(DrawVertex, uv)}};
    const graphics::VertexStream streams[] = {
        {sizeof(DrawVertex), graphics::VertexStepRate::Vertex}};
    graphics::PipelineDesc desc;
    if (!chain) {
        desc.layout = {Span<const graphics::VertexAttribute>(
                           attributes, textured ? TexturedAttributeCount : SolidAttributeCount),
                       streams};
    }

    desc.drawConstantBytes = chain                            ? UiBlurPassConstantBytes
                             : shader == UiShader::Blur       ? UiBlurConstantBytes
                             : shader == UiShader::Glass      ? UiGlassConstantBytes
                             : shader == UiShader::RoundedBox ? UiRoundedBoxConstantBytes
                             : shader == UiShader::Line       ? UiLineConstantBytes
                                                              : UiDrawConstantBytes;
    desc.colorFormats[0] = format;
    // 흐림 합성·사슬·유리는 블렌드 없이 쓴다(합성은 원본과 직접 lerp — 18.9절 4·43.4절).
    if (shader != UiShader::Blur && shader != UiShader::Glass && !chain) {
        // 보관 표면은 premultiplied다(RGB에 알파가 이미 곱해져 있다).
        desc.blend[0] =
            shader == UiShader::Retained ? render::PremultipliedAlphaBlend() : render::AlphaBlend();
    }

    switch (shader) {
    case UiShader::Solid:
        return CreateUiPipeline(device, shaders, UiSolidVertexType, UiSolidPixelType, desc);
    case UiShader::Image:
        return CreateUiPipeline(device, shaders, UiImageVertexType, UiImagePixelType, desc);
    case UiShader::Mask:
        return CreateUiPipeline(device, shaders, UiImageVertexType, UiMaskPixelType, desc);
    case UiShader::Retained:
        return CreateUiPipeline(device, shaders, UiImageVertexType, UiRetainedPixelType, desc);
    case UiShader::RoundedBox:
        return CreateUiPipeline(device, shaders, UiRoundedBoxVertexType, UiRoundedBoxPixelType,
                                desc);
    case UiShader::Line:
        return CreateUiPipeline(device, shaders, UiLineVertexType, UiLinePixelType, desc);
    case UiShader::BlurResample:
        return CreateUiPipeline(device, shaders, render::FullscreenTriangleVertexType,
                                UiBlurResamplePixelType, desc);
    case UiShader::BlurUpsample:
        return CreateUiPipeline(device, shaders, render::FullscreenTriangleVertexType,
                                UiBlurUpsamplePixelType, desc);
    case UiShader::Glass:
        return CreateUiPipeline(device, shaders, UiGlassVertexType, UiGlassPixelType, desc);
    case UiShader::AlphaMask:
        return CreateUiPipeline(device, shaders, UiImageVertexType, UiAlphaMaskPixelType, desc);
    case UiShader::Blur:
        return CreateUiPipeline(device, shaders, UiBlurVertexType, UiBlurPixelType, desc);
    }

    return Result<graphics::PipelineHandle>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateSolidPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                       graphics::PixelFormat format) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::Solid);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateImagePipeline(graphics::Device& device, render::ShaderSet& shaders,
                                       graphics::PixelFormat format) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::Image);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateMaskPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                      graphics::PixelFormat format) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::Mask);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateAlphaMaskPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                           graphics::PixelFormat format) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::AlphaMask);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateRetainedPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                          graphics::PixelFormat format) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::Retained);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateRoundedBoxPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                            graphics::PixelFormat format) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::RoundedBox);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateLinePipeline(graphics::Device& device, render::ShaderSet& shaders,
                                      graphics::PixelFormat format) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::Line);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateBlurPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                      graphics::PixelFormat format) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::Blur);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateGlassPipeline(graphics::Device& device, render::ShaderSet& shaders,
                                       graphics::PixelFormat format) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::Glass);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateBlurResamplePipeline(graphics::Device& device, render::ShaderSet& shaders,
                                              graphics::PixelFormat format) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::BlurResample);
}

Result<graphics::PipelineHandle>
DrawBatchRenderer::CreateBlurUpsamplePipeline(graphics::Device& device, render::ShaderSet& shaders,
                                              graphics::PixelFormat format) noexcept {
    return CreatePipeline(device, shaders, format, UiShader::BlurUpsample);
}

} // namespace rocks::ui
