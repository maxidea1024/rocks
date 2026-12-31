#include <Core/Diagnostics/Log.h>
#include <UiRender/UiLaneRenderer.h>

// 프레임 생성을 켠 창이다(Docs/Design/Renderer 57.7절): 장치가 빌려준 표시 텍스처 두 장에 생성
// 프레임과 그린 프레임을 합성하고 함께 넘긴다.
namespace rocks::ui {

namespace {

constexpr LogCategory LogUiPacedWindow{"UiRender"};

} // namespace

void UiLaneRenderer::ReleaseUnfinishedPair(WindowSurface& window,
                                           graphics::Device& device) noexcept {
    if (!window.pairAcquired) {
        return;
    }

    window.pairAcquired = false;
    window.pairHasGenerated = false;
    (void)device.ReleasePacedFrame(window.swapChain);
}

Result<graphics::SwapChainPresentMode>
UiLaneRenderer::SetWindowPresentMode(UiWindowSurfaceId id, graphics::Device& device,
                                     graphics::SwapChainPresentMode mode) noexcept {
    using ModeResult = Result<graphics::SwapChainPresentMode>;
    WindowSurface* window = FindWindow(id);
    if (window == nullptr) {
        return ModeResult::Failure(ErrorCode::NotFound);
    }

    if (shaders_ == nullptr) {
        return ModeResult::Failure(ErrorCode::NotReady);
    }

    if (!graphics::IsValidSwapChainPresentMode(mode)) {
        return ModeResult::Failure(ErrorCode::InvalidArgument);
    }

    ReleaseUnfinishedPair(*window, device);
    if (mode == graphics::SwapChainPresentMode::Direct) {
        window->pacedRefused = false;
    }

    const auto change = [&](graphics::SwapChainPresentMode wanted) noexcept {
        if (wanted == window->presentMode) {
            return Result<void>::Success();
        }

        auto changed = device.SetSwapChainPresentMode(window->swapChain, wanted);
        if (changed) {
            window->presentMode = wanted;
        } else {
            window->needsRebuild = true;
        }

        return changed;
    };
    if (mode == graphics::SwapChainPresentMode::Paced && !window->pacedRefused) {
        // 이미 Paced인 창도 파이프라인을 본다. 셰이더를 다시 읽은 뒤 만들지 못하면 합성할 수
        // 없으므로 백버퍼에 바로 그리는 Direct로 돌아간다(원인은 Prepare가 Error로 남긴다).
        auto ready = hdrComposite_.Prepare(device, *shaders_,
                                           graphics::SwapChainBufferFormat(window->colorSpace));
        if (ready) {
            ready = change(mode);
        }

        if (ready) {
            return ModeResult::Success(mode);
        }

        window->pacedRefused = true;
        Log::Warning(LogUiPacedWindow,
                     "A {Width}x{Height} window cannot use paced presentation ({Error}); it shows "
                     "rendered frames only until the setting is turned off and on again or the UI "
                     "shaders are reloaded",
                     window->width, window->height, ErrorCodeName(ready.Error()));
    }

    auto direct = change(graphics::SwapChainPresentMode::Direct);
    if (window->needsRebuild) {
        // 방식을 바꾸지도 되돌리지도 못한 스왑체인에는 이번 프레임을 그릴 수 없다. 그대로 두면
        // 그래프가 실패해 렌더 lane이 멈추므로 여기서 한 번 더 만든다.
        if (auto rebuilt = ResizeWindowSurface(id, window->width, window->height, device);
            !rebuilt) {
            return ModeResult::Failure(rebuilt.Error());
        }

        direct = change(graphics::SwapChainPresentMode::Direct);
    }

    if (!direct) {
        return ModeResult::Failure(direct.Error());
    }

    return ModeResult::Success(graphics::SwapChainPresentMode::Direct);
}

Result<void> UiLaneRenderer::AddPacedComposite(render::RenderGraph& graph, graphics::Device& device,
                                               WindowSurface& window, UiHdrCompositeInputs inputs,
                                               const UiWindowLayers& layers) noexcept {
    ReleaseUnfinishedPair(window, device);
    auto pair = device.AcquirePacedFrame(window.swapChain);
    if (!pair) {
        return Result<void>::Failure(pair.Error());
    }

    // 여기서부터 실패하면 FinishWindowFrame이나 다음 프레임이 쌍을 돌려준다.
    window.pairAcquired = true;
    window.pairHasGenerated = !layers.generated.IsNull();
    inputs.colorSpace = window.colorSpace;
    inputs.format = graphics::SwapChainBufferFormat(window.colorSpace);
    const auto compose = [&](graphics::TextureHandle texture, const char* name,
                             render::GraphTexture scene) noexcept {
        auto target = graph.ImportDeviceTexture(texture, name);
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        inputs.scene = scene;
        inputs.target = target.Value();
        auto added = hdrComposite_.AddPass(graph, device, *shaders_, inputs);
        if (added) {
            ++stats_.passesRecorded;
        }

        return added;
    };
    if (window.pairHasGenerated) {
        if (auto added = compose(pair.Value().generated, "UiPacedGenerated", layers.generated);
            !added) {
            return added;
        }

        ++stats_.generatedComposites;
    }

    return compose(pair.Value().rendered, "UiPacedRendered", layers.scene);
}

Result<void> UiLaneRenderer::SetWindowInputTime(UiWindowSurfaceId id, graphics::Device& device,
                                                uint64 inputTime) noexcept {
    WindowSurface* window = FindWindow(id);
    if (window == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    window->inputTime = inputTime;
    if (window->presentMode == graphics::SwapChainPresentMode::Paced) {
        return Result<void>::Success();
    }

    auto set = device.SetPresentInputTime(window->swapChain, inputTime);
    if (!set && set.Error() != ErrorCode::Unsupported) {
        return set;
    }

    return Result<void>::Success();
}

Result<void> UiLaneRenderer::FinishWindowFrame(UiWindowSurfaceId id, graphics::Device& device,
                                               bool executed,
                                               graphics::PacedFrameTicket ticket) noexcept {
    WindowSurface* window = FindWindow(id);
    if (window == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const uint64 inputTime = window->inputTime;
    window->inputTime = 0;
    if (!executed && inputTime != 0 &&
        window->presentMode == graphics::SwapChainPresentMode::Direct) {
        // 내보내지 않은 프레임의 시각이 다음 present에 붙지 않게 한다. 재기를 지원하지 않는 장치의
        // 거절은 상관없다.
        (void)device.SetPresentInputTime(window->swapChain, 0);
    }

    if (!window->pairAcquired) {
        return Result<void>::Success();
    }

    if (!executed) {
        ReleaseUnfinishedPair(*window, device);
        return Result<void>::Success();
    }

    graphics::PacedPresentDesc present;
    present.ready = device.LastSubmittedFence();
    present.hasGenerated = window->pairHasGenerated;
    present.inputTime = inputTime;
    present.gate = ticket.Gate();
    if (auto presented = device.PresentPaced(window->swapChain, present); !presented) {
        ReleaseUnfinishedPair(*window, device);
        return presented;
    }

    // 표는 표시 스레드가 돌려준다.
    (void)ticket.Detach();
    window->pairAcquired = false;
    window->pairHasGenerated = false;
    return Result<void>::Success();
}

} // namespace rocks::ui
