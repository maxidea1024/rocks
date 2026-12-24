#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <RenderGraph/RenderGraph.h>

// 그래프 안에서 한 번 읽는 raw 버퍼(ByteAddressBuffer)를 만드는 도우미다.
namespace rocks::render {

// bytes(4의 배수)를 담은 raw 버퍼를 만들어 올리고 읽기 view를 준다. 빈 자료는 0 낱말 하나다(버퍼
// 크기는 0일 수 없다). 버퍼를 쓰는 pass보다 먼저 부른다.
inline Result<GraphBufferView> UploadRawBuffer(RenderGraph& graph, Span<const uint8> bytes,
                                               const char* name) noexcept {
    static constexpr uint32 Zero = 0;
    const Span<const uint8> data =
        bytes.IsEmpty() ? Span<const uint8>(reinterpret_cast<const uint8*>(&Zero), sizeof(Zero))
                        : bytes;
    graphics::BufferDesc desc;
    desc.size = data.Size();
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::Raw;
    auto buffer = graph.CreateBuffer(desc, name);
    if (!buffer) {
        return Result<GraphBufferView>::Failure(buffer.Error());
    }

    if (auto uploaded = graph.UploadBuffer(buffer.Value(), data); !uploaded) {
        return Result<GraphBufferView>::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc view;
    view.kind = graphics::BufferViewKind::Raw;
    view.access = graphics::ViewAccess::Read;
    return graph.CreateBufferView(buffer.Value(), view);
}

// 값 배열의 byte다.
template <typename T>
Span<const uint8> BytesOf(Span<const T> values) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(values.Data()),
                             values.Size() * sizeof(T));
}

} // namespace rocks::render
