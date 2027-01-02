#include "OwnedBuffer.h"

#include <Core/Diagnostics/Log.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

namespace {

// create가 만든 장치 버퍼를 새 handle에 묶는다.
template <typename CreateFn>
Result<RenderHandle> OwnBuffer(graphics::Device& device, RenderHandleTable& handles,
                               const char* name, const CreateFn& create) noexcept {
    auto handle = handles.Reserve(RenderResourceKind::Buffer);
    if (!handle) {
        return Result<RenderHandle>::Failure(handle.Error());
    }

    Result<graphics::BufferHandle> buffer = create();
    const auto abandon = [&handles, &handle, name](ErrorCode error) noexcept {
        (void)handles.MarkFailed(handle.Value(), error);
        if (auto begun = handles.BeginRetire(handle.Value());
            !begun || !handles.Remove(handle.Value())) {
            Log::Error(LogRenderer, "Renderer {Name} handle {Index} could not be removed", name,
                       handle.Value().slot.index);
        }
    };

    if (!buffer) {
        abandon(buffer.Error());
        return Result<RenderHandle>::Failure(buffer.Error());
    }

    if (auto bound = handles.BindBuffer(handle.Value(), buffer.Value()); !bound) {
        device.Retire(buffer.Value());
        abandon(bound.Error());
        return Result<RenderHandle>::Failure(bound.Error());
    }

    return Result<RenderHandle>::Success(handle.Value());
}

} // namespace

Result<RenderHandle> CreateOwnedBuffer(graphics::Device& device, RenderHandleTable& handles,
                                       graphics::BufferUsage usage, Span<const uint8> contents,
                                       const char* name) noexcept {
    graphics::BufferDesc desc;
    desc.size = contents.Size();
    desc.usage = usage;
    return CreateOwnedBuffer(device, handles, desc, contents, name);
}

Result<RenderHandle> CreateOwnedBuffer(graphics::Device& device, RenderHandleTable& handles,
                                       const graphics::BufferDesc& desc, Span<const uint8> contents,
                                       const char* name) noexcept {
    return OwnBuffer(device, handles, name,
                     [&]() noexcept { return device.CreateBuffer(desc, contents); });
}

Result<RenderHandle> CreateOwnedZeroedBuffer(graphics::Device& device, RenderHandleTable& handles,
                                             const graphics::BufferDesc& desc,
                                             const char* name) noexcept {
    return OwnBuffer(device, handles, name,
                     [&]() noexcept { return device.CreateZeroedBuffer(desc); });
}

void HandBackResource(RenderHandle& handle, Array<RenderHandle>& retired,
                      const char* name) noexcept {
    if (handle.IsNull()) {
        return;
    }

    if (auto pushed = retired.TryPushBack(handle); !pushed) {
        Log::Error(LogRenderer, "Renderer {Name} handle could not be handed back for retire", name);
    }

    handle = RenderHandle{};
}

} // namespace rocks::render
