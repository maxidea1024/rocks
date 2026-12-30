#include "UiTargetSpace.h"

#include <Core/Diagnostics/Log.h>
#include <Platform/Clock.h>
#include <UiRender/UiLaneRenderer.h>

// HDR 창이다(Docs/Design/Renderer 51.8.17절): 창마다 스왑체인의 색 공간을 고르고, 장면 층과 UI 층을
// 합친다.
namespace rocks::ui {

namespace {

constexpr LogCategory LogUiHdrWindow{"UiRender"};

// 층에 그리는 pass의 이름은 창에 바로 그리는 pass와 같은 뜻이다.
TraceScopeName UiLayerPassName("UiWindowLayer");

// 층과 갈무리는 SDR 창의 UI와 같은 감마 대상이다(Docs/Design/UiToolkit 53.8절). 그래서 반투명
// UI끼리 섞이는 색이 SDR 창과 같다.
constexpr graphics::PixelFormat LayerFormat = detail::GammaTargetFormat;
// 화면을 다시 묻는 간격이다. OS 설정에서 HDR을 켜거나 창을 다른 화면으로 옮긴 것을 이 안에 따른다.
constexpr uint64 DisplayQueryIntervalMs = 1000;

// 창 크기의 층 텍스처를 만든다. 유리는 층을 bilinear로 읽는다.
Result<render::GraphTexture> CreateLayer(render::RenderGraph& graph, uint32 width, uint32 height,
                                         const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = LayerFormat;
    desc.usage = graphics::TextureUsage::RenderTarget;
    desc.sampler.filter = graphics::Filter::Bilinear;
    desc.sampler.addressU = graphics::AddressMode::Clamp;
    desc.sampler.addressV = graphics::AddressMode::Clamp;
    return graph.CreateTexture(desc, name);
}

} // namespace

void UiLaneRenderer::SetHdrOutput(const UiHdrOutputSettings& settings) noexcept {
    if (settings.enabled != hdrOutput_.enabled || settings.encoding != hdrOutput_.encoding) {
        for (WindowSurface& window : windows_) {
            window.displayStale = true;
            window.hdrRefused = false;
        }
    }

    hdrOutput_ = settings;
}

const UiHdrOutputSettings& UiLaneRenderer::HdrOutput() const noexcept {
    return hdrOutput_;
}

void UiLaneRenderer::RefreshWindowOutput(UiWindowSurfaceId id) noexcept {
    if (WindowSurface* window = FindWindow(id)) {
        window->displayStale = true;
        window->hdrRefused = false;
    }
}

UiWindowOutput UiLaneRenderer::WindowOutput(UiWindowSurfaceId id) noexcept {
    platform::LockGuard lock(resultGate_);
    for (const PublishedOutput& entry : outputs_) {
        if (entry.id == id) {
            return entry.output;
        }
    }

    return {};
}

void UiLaneRenderer::PublishWindowOutput(const WindowSurface& window) noexcept {
    const UiWindowOutput output{window.colorSpace, window.display};
    platform::LockGuard lock(resultGate_);
    for (PublishedOutput& entry : outputs_) {
        if (entry.id == window.id) {
            entry.output = output;
            return;
        }
    }

    // 칸을 늘리지 못하면 게임 lane은 그 창을 SDR로 본다. 합성은 SDR view도 맞게 낸다.
    (void)outputs_.TryPushBack({window.id, output});
}

void UiLaneRenderer::QueryWindowDisplay(WindowSurface& window, graphics::Device& device) noexcept {
    const uint64 now = platform::MonotonicMilliseconds();
    if (!window.displayStale && now - window.displayQueriedMs < DisplayQueryIntervalMs) {
        return;
    }

    window.displayStale = false;
    window.displayQueriedMs = now;
    auto display = device.QuerySwapChainDisplay(window.swapChain);
    if (!display) {
        // NotFound는 창이 어느 화면에도 없다는 뜻이다(최소화). 앞 값을 그대로 쓴다.
        if (display.Error() != ErrorCode::NotFound && !displayQueryReported_) {
            displayQueryReported_ = true;
            Log::Warning(LogUiHdrWindow,
                         "The display of a window could not be queried ({Error}); high dynamic "
                         "range output keeps its last known state",
                         ErrorCodeName(display.Error()));
        }

        return;
    }

    if (!window.displayKnown || !(display.Value() == window.display)) {
        window.display = display.Value();
        window.displayKnown = true;
        window.hdrRefused = false;
    }
}

Result<graphics::SwapChainColorSpace>
UiLaneRenderer::UpdateWindowOutput(UiWindowSurfaceId id, graphics::Device& device) noexcept {
    using ColorSpaceResult = Result<graphics::SwapChainColorSpace>;
    WindowSurface* window = FindWindow(id);
    if (window == nullptr) {
        return ColorSpaceResult::Failure(ErrorCode::NotFound);
    }

    if (shaders_ == nullptr) {
        return ColorSpaceResult::Failure(ErrorCode::NotReady);
    }

    ReleaseUnfinishedPair(*window, device);
    graphics::SwapChainColorSpace wanted = graphics::SwapChainColorSpace::Srgb;
    if (hdrOutput_.enabled) {
        QueryWindowDisplay(*window, device);
        if (window->displayKnown && window->display.hdr && !window->hdrRefused) {
            wanted = hdrOutput_.encoding == UiHdrEncoding::ScRgb
                         ? graphics::SwapChainColorSpace::ScRgb
                         : graphics::SwapChainColorSpace::Hdr10;
            // 합칠 파이프라인이 없으면 바꾸지 않는다(원인은 Prepare가 Error로 남긴다). 층 형식은
            // 배경 흐림과 갈무리가 쓴다.
            if (!hdrComposite_.Prepare(device, *shaders_, graphics::SwapChainFormat(wanted)) ||
                !hdrComposite_.Prepare(device, *shaders_, LayerFormat)) {
                window->hdrRefused = true;
                wanted = graphics::SwapChainColorSpace::Srgb;
            }
        }
    }

    if (wanted != window->colorSpace) {
        auto changed = device.SetSwapChainColorSpace(window->swapChain, wanted);
        window->needsRebuild = window->needsRebuild || !changed;
        if (!changed && wanted != graphics::SwapChainColorSpace::Srgb) {
            window->hdrRefused = true;
            Log::Warning(LogUiHdrWindow,
                         "A {Width}x{Height} window refused high dynamic range output ({Error}); "
                         "it stays in standard dynamic range until its display or the settings "
                         "change",
                         window->width, window->height, ErrorCodeName(changed.Error()));
            wanted = graphics::SwapChainColorSpace::Srgb;
            changed = window->colorSpace == wanted
                          ? Result<void>::Success()
                          : device.SetSwapChainColorSpace(window->swapChain, wanted);
        }

        if (!changed) {
            window->needsRebuild = true;
            return ColorSpaceResult::Failure(changed.Error());
        }

        window->colorSpace = wanted;
    }

    PublishWindowOutput(*window);
    return ColorSpaceResult::Success(wanted);
}

Result<void>
UiLaneRenderer::AddWindowLayerPass(render::RenderGraph& graph, render::RenderLaneContext& context,
                                   const UiFrameTarget& target, UiWindowLayers* layers,
                                   Span<const render::RenderHandle> producedTargets,
                                   Span<const render::GraphTexture> producedTextures) noexcept {
    UiWindowLayers own;
    UiWindowLayers& window = layers != nullptr ? *layers : own;
    BatchTarget batch;
    batch.texture = window.ui;
    batch.load = render::GraphLoadAction::Load;
    batch.scene = window.scene;
    if (window.ui.IsNull()) {
        auto created = CreateLayer(graph, target.width, target.height, "UiWindowLayer");
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        batch.texture = created.Value();
        batch.load = render::GraphLoadAction::Clear;
        // 호스트가 합치는 층은 투명에서 시작한다. UI만 있는 창은 바탕색이 불투명하게 깔린다.
        const LinearColor back = detail::EncodeForTarget(target.clear, LayerFormat);
        batch.clear = layers != nullptr ? graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f}
                                        : graphics::ClearColor{back.r, back.g, back.b, 1.0f};
    }

    if (auto added = AddBatchPass(graph, context, target.batch, target.width, target.height,
                                  UiMaterialTargetKind::Offscreen, LayerFormat, batch,
                                  producedTargets, producedTextures, UiLayerPassName);
        !added) {
        return added;
    }

    window.ui = batch.texture;
    return layers != nullptr ? Result<void>::Success()
                             : AddWindowComposite(graph, context.Device(), target.window, window);
}

Result<render::GraphTexture>
UiLaneRenderer::AddBackdropComposite(render::RenderGraph& graph, graphics::Device& device,
                                     render::GraphTexture scene, graphics::TextureHandle layer,
                                     uint32 width, uint32 height) noexcept {
    auto target = CreateLayer(graph, width, height, "UiBackdropComposite");
    if (!target) {
        return target;
    }

    UiHdrCompositeInputs inputs;
    inputs.scene = scene;
    inputs.uiExternal = layer;
    inputs.target = target.Value();
    inputs.format = LayerFormat;
    inputs.width = width;
    inputs.height = height;
    if (auto added = hdrComposite_.AddPass(graph, device, *shaders_, inputs); !added) {
        return Result<render::GraphTexture>::Failure(added.Error());
    }

    ++stats_.passesRecorded;
    ++stats_.backdropComposites;
    return target;
}

Result<void> UiLaneRenderer::AddWindowComposite(render::RenderGraph& graph,
                                                graphics::Device& device, UiWindowSurfaceId id,
                                                const UiWindowLayers& layers) noexcept {
    WindowSurface* window = FindWindow(id);
    if (window == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (shaders_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    UiHdrCompositeInputs inputs;
    inputs.scene = layers.scene;
    inputs.ui = layers.ui;
    inputs.width = window->width;
    inputs.height = window->height;
    inputs.settings = hdrOutput_;
    inputs.colorVision = colorVision_;
    const auto addCapture = [&](render::GraphTexture target, render::GraphTexture scene) noexcept {
        UiHdrCompositeInputs capture = inputs;
        capture.scene = scene;
        capture.target = target;
        capture.format = LayerFormat;
        auto added = hdrComposite_.AddPass(graph, device, *shaders_, capture);
        if (added) {
            ++stats_.passesRecorded;
        }

        return added;
    };
    if (!layers.capture.IsNull()) {
        if (auto added = addCapture(layers.capture, layers.scene); !added) {
            return added;
        }
    }

    if (!layers.generatedCapture.IsNull() && !layers.generated.IsNull()) {
        if (auto added = addCapture(layers.generatedCapture, layers.generated); !added) {
            return added;
        }
    }

    if (window->presentMode == graphics::SwapChainPresentMode::Paced) {
        auto added = AddPacedComposite(graph, device, *window, inputs, layers);
        if (added) {
            ++stats_.windowComposites;
        }

        return added;
    }

    inputs.swapChain = window->swapChain;
    inputs.colorSpace = window->colorSpace;
    inputs.format = window->colorSpace == graphics::SwapChainColorSpace::Srgb
                        ? format_
                        : graphics::SwapChainFormat(window->colorSpace);
    if (auto added = hdrComposite_.AddPass(graph, device, *shaders_, inputs); !added) {
        return added;
    }

    ++stats_.passesRecorded;
    ++stats_.windowComposites;
    return Result<void>::Success();
}

void UiLaneRenderer::RetireHdrComposite(graphics::Device& device) noexcept {
    hdrComposite_.Retire(device);
    for (WindowSurface& window : windows_) {
        window.displayStale = true;
        window.hdrRefused = false;
        window.pacedRefused = false;
    }
}

} // namespace rocks::ui
