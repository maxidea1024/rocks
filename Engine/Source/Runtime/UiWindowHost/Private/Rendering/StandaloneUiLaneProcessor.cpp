#include <UiWindowHost/Rendering/StandaloneShaderHost.h>
#include <UiWindowHost/Rendering/StandaloneUiLaneProcessor.h>
#include <UiWindowHost/WindowHostLog.h>

#include <Core/Diagnostics/Log.h>
#include <PlatformWindow/Window.h>

namespace rocks::ui {

namespace {

void PumpSentMessagesOnly(void*) noexcept {
    platform::PumpSentMessages();
}

} // namespace

StandaloneUiLaneProcessor::StandaloneUiLaneProcessor(Allocator& allocator) noexcept
    : resources_(allocator), ui_(allocator) {
}

Result<void> StandaloneUiLaneProcessor::OnLaneStart(render::RenderLaneContext& context) noexcept {
    graphics::Device& device = context.Device();
    if (auto opened = StandaloneShaderHost::OpenShaders(resources_, device); !opened) {
        Log::Error(LogUiWindowHost, "The UI shader set could not be opened: {Problem}",
                   resources_.Problem());
        return opened;
    }

    // 집합 원천으로 연다 — 감시 재컴파일의 셰이더 교체를 프레임마다 받는다(SSD76).
    // 창은 UE Slate처럼 감마 공간에서 섞는다(UiToolkit 53.8절).
    return ui_.Open(device, resources_, graphics::PixelFormat::RGBA8Unorm);
}

void StandaloneUiLaneProcessor::OnLaneStop(render::RenderLaneContext& context) noexcept {
    ui_.Close(context.Device());
    resources_.Retire(context.Device());
}

render::RenderLanePump StandaloneUiLaneProcessor::Pump() noexcept {
    return {&PumpSentMessagesOnly, nullptr};
}

} // namespace rocks::ui
