#include "Capture.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <RasterCodec/RasterEncode.h>
#include <TraceCapture/TraceCpuScope.h>

namespace breakwater {

using namespace rocks;

namespace {

constexpr LogCategory LogCapture{"Breakwater.Capture"};
TraceScopeName CapturePass("Breakwater.Capture");

} // namespace

bool Capture::Record(graphics::Device& device, render::RenderGraph& graph,
                     graphics::SwapChainHandle swapChain, uint32 width, uint32 height) noexcept {
    if (texture_.IsNull()) {
        graphics::TextureDesc desc;
        desc.width = width;
        desc.height = height;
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

bool Capture::WritePng(graphics::Device& device, Allocator& allocator, uint32 width, uint32 height,
                       uint64 frame) noexcept {
    raster::RasterImage image(allocator);
    image.width = width;
    image.height = height;
    image.format = raster::PixelFormat::RGBA8;
    Array<uint8> png(allocator);
    if (!copied_ || !image.pixels.TryResize(static_cast<usize>(width) * height * 4) ||
        !device.ReadPixels(texture_, image.pixels.View())) {
        return false;
    }
    for (usize i = 3; i < image.pixels.Size(); i += 4) {
        image.pixels[i] = 255;
    }
    if (!raster::EncodePng(image, allocator, png)) {
        return false;
    }
    char buffer[96]{};
    FixedStringBuilder path{Span<char>(buffer, 95)};
    platform::File file;
    if (!path.TryAppendFormat("Breakwater-{}.png", frame) ||
        !file.Open(buffer, platform::FileOpenMode::CreateNew)) {
        return false;
    }
    const auto result = file.WriteAll(png.Data(), png.Size());
    const auto closed = file.Close();
    if (!result.status || result.bytes != png.Size() || !closed) {
        return false;
    }
    Log::Info(LogCapture, "Saved {Path}", path.View());
    return true;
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
