#include "RenderGraphTestRig.h"

#include <RenderBase/RenderLane.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;

RenderGraphTestRig::RenderGraphTestRig(graphics::Device& device, Allocator& allocator,
                                       const char* backend, const char* name) noexcept
    : device(device), allocator(allocator), handles(allocator), pool(allocator, device),
      arena(allocator), cache(allocator, device), backend_(backend), name_(name),
      validationBefore_(device.ValidationErrorCount()) {
}

uint8 RenderGraphTestRig::PatternByte(uint32 seed, uint32 x, uint32 y, uint32 channel) noexcept {
    const uint32 mixed = (x * 73u + y * 151u + channel * 29u + seed * 97u) * 2654435761u;
    return static_cast<uint8>(mixed >> 24);
}

void RenderGraphTestRig::Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures_;
        printf("  [FAIL] %s %s: %s\n", backend_, name_, what);
    }
}

render::RenderGraphDesc RenderGraphTestRig::Desc() noexcept {
    render::RenderGraphDesc desc;
    desc.device = &device;
    desc.handles = &handles;
    desc.pool = &pool;
    desc.arena = &arena;
    desc.frame = frame_++;
    return desc;
}

bool RenderGraphTestRig::Execute(render::RenderGraph& graph, bool built,
                                 const char* what) noexcept {
    auto executed = built ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
    Check(executed.IsOk(), what);
    if (!executed) {
        printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
               graph.LastError().Data());
    }

    return executed.IsOk();
}

void RenderGraphTestRig::Retire(render::RenderHandle handle) noexcept {
    if (handle.IsNull()) {
        return;
    }

    auto begun = handles.BeginRetire(handle);
    if (begun) {
        render::ReleaseRetiredResource(device, handle, begun.Value());
        Check(device.WaitIdle().IsOk(), "the device finishes the cleanup");
        Check(handles.Remove(handle).IsOk(), "the exported texture is removed");
    }
}

render::RenderHandle RenderGraphTestRig::MakePattern(uint32 seed, uint32 size,
                                                     uint32 mips) noexcept {
    render::RenderHandle exported;
    {
        render::RenderGraph graph(Desc());
        graphics::TextureDesc desc;
        desc.width = size << (mips - 1);
        desc.height = desc.width;
        desc.mipLevels = mips;
        desc.format = graphics::PixelFormat::RGBA8Unorm;
        desc.usage = graphics::TextureUsage::Sampled;
        auto texture = graph.CreateTexture(desc, "ProfileTestPattern");
        bool built = texture.IsOk();
        for (uint32 mip = 0; built && mip < mips; ++mip) {
            const uint32 width = desc.width >> mip;
            Array<uint8> bytes(allocator);
            built = bytes.TryResize(usize{width} * width * 4).IsOk();
            for (usize index = 0; built && index < bytes.Size(); ++index) {
                const uint32 texel = static_cast<uint32>(index / 4);
                bytes[index] = mip + 1 == mips ? PatternByte(seed, texel % width, texel / width,
                                                             static_cast<uint32>(index % 4))
                                               : uint8{0};
            }

            built = built && graph.UploadTexture(texture.Value(), mip, bytes.View()).IsOk();
        }

        auto handle = built ? graph.ExportTexture(texture.Value())
                            : Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument);
        exported = handle ? handle.Value() : render::RenderHandle{};
        Execute(graph, handle.IsOk(), "the pattern texture is uploaded");
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the pattern upload");
    return exported;
}

bool RenderGraphTestRig::ReadTexture(render::RenderHandle exported, Span<uint8> out) noexcept {
    Check(device.WaitIdle().IsOk(), "the device finishes the graph");
    auto texture = exported.IsNull()
                       ? Result<graphics::TextureHandle>::Failure(ErrorCode::InvalidArgument)
                       : handles.Texture(exported);
    const bool ok = texture && device.ReadTexture(texture.Value(), 0, 0, out).IsOk();
    Check(ok, "the texture reads back");
    Retire(exported);
    return ok;
}

bool RenderGraphTestRig::ReadAtlas(render::RenderHandle exported, usize values,
                                   Array<uint16>& out) noexcept {
    const bool sized = out.TryResize(values).IsOk();
    Check(sized, "the atlas fits in memory");
    return ReadTexture(exported, Span<uint8>(reinterpret_cast<uint8*>(out.Data()),
                                             out.Size() * sizeof(uint16))) &&
           sized;
}

uint32 RenderGraphTestRig::Finish() noexcept {
    Check(handles.Count() == 0, "the handle table is empty after the graphs");
    Check(device.WaitIdle().IsOk(), "the device idles after the test");
    Check(device.ValidationErrorCount() == validationBefore_,
          "the test leaves no validation errors");
    printf("  [%s] %s %s\n", failures_ == 0 ? "PASS" : "FAIL", backend_, name_);
    return failures_;
}

} // namespace sandbox
