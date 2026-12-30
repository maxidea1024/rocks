#include <Renderer/SceneTableBuffer.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/Device.h>
#include <Platform/Memory.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>

#include "OwnedBuffer.h"

namespace rocks::render {

namespace {

constexpr uint64 MinimumSceneTableBytes = 4096;

} // namespace

Result<void> SceneTableBuffer::Update(const SceneGpuFrame& frame, Allocator& allocator,
                                      const SceneTableContents& contents) noexcept {
    const uint64 bytes = contents.bytes.Size();
    if (handle_.IsNull() || bytes > capacityBytes_) {
        const graphics::DeviceLimits& limits = frame.device.Caps().limits;
        const uint64 limit = math::Min(uint64{limits.texelBufferElements} *
                                           graphics::GetPixelFormatInfo(contents.format).blockBytes,
                                       limits.bufferBytes);
        if (bytes > limit) {
            if (!tooLargeReported_) {
                tooLargeReported_ = true;
                Log::Error(LogRenderer,
                           "{Name} needs {Bytes} bytes and the device allows {Limit}; the feature "
                           "that reads it is off for the scene (reported once)",
                           contents.name, bytes, limit);
            }

            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        uint64 capacity = MinimumSceneTableBytes;
        while (capacity < bytes) {
            capacity *= 2;
        }

        capacity = math::Min(capacity, limit);
        Array<uint8> initial(allocator);
        if (auto sized = initial.TryResize(static_cast<usize>(capacity)); !sized) {
            return sized;
        }

        platform::MemoryZero(initial.Data(), initial.Size());
        if (bytes != 0) {
            platform::MemoryCopy(initial.Data(), contents.bytes.Data(), contents.bytes.Size());
        }

        auto created =
            CreateOwnedBuffer(frame.device, frame.handles, graphics::BufferUsage::ShaderRead,
                              initial.View(), contents.name);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        HandBackResource(handle_, frame.retired, contents.name);
        handle_ = created.Value();
        capacityBytes_ = capacity;
        usedBytes_ = bytes;
        return Result<void>::Success();
    }

    auto buffer = frame.handles.Buffer(handle_);
    if (!buffer) {
        return Result<void>::Failure(buffer.Error());
    }

    // 표가 줄었으면 그 밖은 읽는 곳이 없고, 늘었으면 늘어난 끝은 구간에 없어도 올린다.
    const uint64 kept = contents.all ? 0 : math::Min(usedBytes_, bytes);
    const auto upload = [&](uint64 first, uint64 end) noexcept {
        return first >= end
                   ? Result<void>::Success()
                   : frame.device.UpdateBuffer(buffer.Value(), first,
                                               Span<const uint8>(contents.bytes.Data() + first,
                                                                 static_cast<usize>(end - first)));
    };
    for (const ElementRange& range : contents.dirty) {
        const uint64 first = uint64{range.first} * contents.strideBytes;
        const uint64 end = math::Min(first + uint64{range.count} * contents.strideBytes, kept);
        if (auto updated = upload(first, end); !updated) {
            return updated;
        }
    }

    if (auto updated = upload(kept, bytes); !updated) {
        return updated;
    }

    usedBytes_ = bytes;
    return Result<void>::Success();
}

Result<GraphBufferView>
SceneTableBuffer::Import(const SceneGpuFrame& frame,
                         const SceneTableContents& contents) const noexcept {
    auto imported = frame.graph.ImportBuffer(handle_, contents.name);
    if (!imported) {
        return Result<GraphBufferView>::Failure(imported.Error());
    }

    graphics::BufferViewDesc view;
    view.format = contents.format;
    return frame.graph.CreateBufferView(imported.Value(), view);
}

void SceneTableBuffer::Release(Array<RenderHandle>& retired, const char* name) noexcept {
    HandBackResource(handle_, retired, name);
    capacityBytes_ = 0;
    usedBytes_ = 0;
}

} // namespace rocks::render
