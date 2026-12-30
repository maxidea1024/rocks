#include "UiTargetFormat.h"
#include "UiTargetSpace.h"

#include <Core/Diagnostics/Log.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <UiRender/DrawBatchRenderer.h>
#include <UiRender/UiHdrComposite.h>
#include <UiRender/UiShaderTypes.h>

// 창 층 합성 pass다(Docs/Design/Renderer 51.8.17절).
namespace rocks::ui {

namespace {

constexpr LogCategory LogUiHdr{"UiRender"};

TraceScopeName UiHdrCompositeName("UiHdrComposite");

// UiHdrComposite.rsf UiHdrCompositeConstants다.
struct HdrCompositeConstants {
    Vec4 rows[3];
    Vec4 options;
    Vec4 sources;
};

float EncodingOption(graphics::SwapChainColorSpace colorSpace) noexcept {
    switch (colorSpace) {
    case graphics::SwapChainColorSpace::Srgb:
        break;
    case graphics::SwapChainColorSpace::Hdr10:
        return 1.0f;
    case graphics::SwapChainColorSpace::ScRgb:
        return 2.0f;
    }

    return 0.0f;
}

HdrCompositeConstants MakeConstants(const UiHdrCompositeInputs& inputs, bool hasLayer) noexcept {
    const UiHdrOutputSettings& settings = inputs.settings;
    const ColorVisionMatrix matrix = MakeColorVisionMatrix(inputs.colorVision);
    HdrCompositeConstants constants{};
    const float extra[3] = {settings.paperWhiteNits, settings.uiNits * settings.uiLevel,
                            settings.transfer == UiHdrTransfer::Srgb ? 1.0f : 0.0f};
    for (usize row = 0; row < 3; ++row) {
        constants.rows[row] = {matrix.m[row][0], matrix.m[row][1], matrix.m[row][2], extra[row]};
    }

    constants.options = {settings.blend == UiHdrBlend::Linear ? 1.0f : 0.0f,
                         EncodingOption(inputs.colorSpace),
                         ColorVisionChangesImage(inputs.colorVision) ? 1.0f : 0.0f,
                         StoresEncodedColor(inputs.format) ? 1.0f : 0.0f};
    constants.sources = {inputs.scene.IsNull() ? 0.0f : 1.0f, hasLayer ? 1.0f : 0.0f, 0.0f, 0.0f};
    return constants;
}

} // namespace

const UiHdrComposite::Entry* UiHdrComposite::Find(graphics::PixelFormat format) const noexcept {
    for (usize index = 0; index < count_; ++index) {
        if (entries_[index].format == format) {
            return &entries_[index];
        }
    }

    return nullptr;
}

Result<void> UiHdrComposite::Prepare(graphics::Device& device, render::ShaderSet& shaders,
                                     graphics::PixelFormat format) noexcept {
    if (failure_ != ErrorCode::None) {
        return Result<void>::Failure(failure_);
    }

    if (Find(format) != nullptr) {
        return Result<void>::Success();
    }

    const auto fail = [this, format](const char* what, ErrorCode error) noexcept {
        failure_ = error;
        Log::Error(LogUiHdr,
                   "The HDR window composite {What} for format {Format} could not be created "
                   "({Error}); windows stay in standard dynamic range until the UI shaders are "
                   "reloaded",
                   what, graphics::PixelFormatName(format), ErrorCodeName(error));
        return Result<void>::Failure(error);
    };
    if (count_ == MaxFormats) {
        return fail("pipeline slot", ErrorCode::CapacityExceeded);
    }

    auto scene = UiPixelTextureSlot(shaders, UiHdrCompositePixelType, UiHdrSceneName);
    auto layer = UiPixelTextureSlot(shaders, UiHdrCompositePixelType, UiHdrLayerName);
    if (!scene || !layer) {
        return fail("texture slot", !scene ? scene.Error() : layer.Error());
    }

    auto created = DrawBatchRenderer::CreateHdrCompositePipeline(device, shaders, format);
    if (!created) {
        return fail("pipeline", created.Error());
    }

    sceneSlot_ = scene.Value();
    layerSlot_ = layer.Value();
    entries_[count_++] = {format, created.Value()};
    return Result<void>::Success();
}

Result<void> UiHdrComposite::AddPass(render::RenderGraph& graph, graphics::Device& device,
                                     render::ShaderSet& shaders,
                                     const UiHdrCompositeInputs& inputs) noexcept {
    const bool external = !inputs.uiExternal.IsNull();
    const bool hasLayer = external || !inputs.ui.IsNull();
    if (inputs.swapChain.IsNull() == inputs.target.IsNull() || (external && !inputs.ui.IsNull()) ||
        (!hasLayer && inputs.scene.IsNull()) || inputs.width == 0 || inputs.height == 0 ||
        !graphics::IsValidSwapChainColorSpace(inputs.colorSpace)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto prepared = Prepare(device, shaders, inputs.format); !prepared) {
        return prepared;
    }

    render::GraphPassAccesses accesses(graph);
    if (!inputs.scene.IsNull()) {
        accesses.Texture(inputs.scene, graphics::ResourceAccess::SrvGraphics);
    }

    if (!inputs.ui.IsNull()) {
        accesses.Texture(inputs.ui, graphics::ResourceAccess::SrvGraphics);
    }

    if (!inputs.swapChain.IsNull()) {
        accesses.SwapChainTarget(inputs.swapChain, render::GraphLoadAction::DontCare, {},
                                 detail::SwapChainEncodingOf(inputs.format));
    } else {
        accesses.RenderTarget(inputs.target, render::GraphLoadAction::DontCare);
    }

    if (accesses.Error() != ErrorCode::None) {
        return Result<void>::Failure(accesses.Error());
    }

    auto added = graph.AddPass(
        UiHdrCompositeName, render::GraphPassKind::Raster, render::GraphPassFlags::HasSideEffects,
        accesses,
        [scene = inputs.scene, ui = inputs.ui, layerTexture = inputs.uiExternal,
         pipeline = Find(inputs.format)->pipeline, sceneSlot = sceneSlot_, layerSlot = layerSlot_,
         constants = MakeConstants(inputs, hasLayer), width = inputs.width,
         height = inputs.height](render::GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            graphics::TextureHandle sceneTexture;
            graphics::TextureHandle layer = layerTexture;
            if (!scene.IsNull()) {
                sceneTexture = pass.Texture(scene);
            }

            if (!ui.IsNull()) {
                layer = pass.Texture(ui);
            }

            // 없는 층의 slot에는 다른 층을 묶는다(셰이더가 0을 곱한다). 빈 slot은 장치 검증이
            // 거부한다.
            sceneTexture = sceneTexture.IsNull() ? layer : sceneTexture;
            layer = layer.IsNull() ? sceneTexture : layer;
            commands.SetViewport(
                {0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1});
            commands.SetScissor({0, 0, width, height});
            commands.SetPipeline(pipeline);
            (void)commands.SetDrawConstants(graphics::DrawConstantBytes(constants));
            commands.SetTexture(graphics::ShaderStage::Pixel, sceneSlot, sceneTexture);
            commands.SetTexture(graphics::ShaderStage::Pixel, layerSlot, layer);
            render::DrawFullscreenTriangle(commands);
            // 다음 그래프가 같은 텍스처를 대상으로 붙일 수 있다. 읽기 묶음을 남기지 않는다(D3D11
            // SRV·RTV 겹침).
            commands.SetTexture(graphics::ShaderStage::Pixel, sceneSlot, {});
            commands.SetTexture(graphics::ShaderStage::Pixel, layerSlot, {});
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

void UiHdrComposite::Retire(graphics::Device& device) noexcept {
    for (usize index = 0; index < count_; ++index) {
        device.Retire(entries_[index].pipeline);
        entries_[index] = {};
    }

    count_ = 0;
    sceneSlot_ = graphics::MaxResourceSlots;
    layerSlot_ = graphics::MaxResourceSlots;
    failure_ = ErrorCode::None;
}

} // namespace rocks::ui
