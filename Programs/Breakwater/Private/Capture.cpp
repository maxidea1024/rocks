#include "Capture.h"

#include <Core/Diagnostics/Log.h>
#include <TraceCapture/TraceCpuScope.h>

namespace breakwater {

using namespace rocks;

namespace {

constexpr LogCategory LogCapture{"Breakwater.Capture"};
TraceScopeName CapturePass("Breakwater.Capture");

} // namespace

bool Capture::Record(graphics::Device& device, render::RenderGraph& graph,
                     graphics::SwapChainHandle swapChain) noexcept {
    if (texture_.IsNull()) {
        graphics::TextureDesc desc;
        desc.width = Width;
        desc.height = Height;
        desc.format = graphics::PixelFormat::RGBA8UnormSrgb;
        desc.usage = graphics::TextureUsage::RenderTarget;
        auto created = device.CreateTexture(desc, {});
        if (!created) {
            return false;
        }

        texture_ = created.Value();
    }

    copied_ = false;
    render::GraphPassAccesses accesses(graph);
    accesses.SwapChainTarget(swapChain, render::GraphLoadAction::Load);
    auto added = graph.AddPass(CapturePass, render::GraphPassKind::Raster,
                               render::GraphPassFlags::HasSideEffects, accesses,
                               [this](render::GraphPassContext& pass) noexcept {
                                   copied_ = pass.Commands().CopyPassTarget(texture_).IsOk();
                               });
    return added.IsOk();
}

bool Capture::Write(graphics::Device& device) noexcept {
    constexpr usize Bytes = Width * Height * 4;
    if (!file_.IsOpen() && (!pixels_.TryResize(Bytes) ||
                            !file_.Open("Breakwater.rgba", platform::FileOpenMode::CreateNew))) {
        Log::Error(LogCapture, "Could not create Breakwater.rgba in the working directory");
        return false;
    }

    if (!copied_ || !device.ReadPixels(texture_, pixels_.View())) {
        return false;
    }

    const auto transfer = file_.WriteAll(pixels_.Data(), Bytes);
    if (!transfer.status || transfer.bytes != Bytes) {
        return false;
    }

    ++written_;
    return written_ != (End - Warmup) / 2 || static_cast<bool>(file_.Close());
}

void Capture::Close(graphics::Device& device) noexcept {
    if (file_.IsOpen() && !file_.Close()) {
        Log::Error(LogCapture, "Could not close partial capture");
    }

    if (!texture_.IsNull()) {
        device.Retire(texture_);
        texture_ = {};
    }
}

} // namespace breakwater
