#include "EngineComputeDispatch.h"

namespace rocks::render::engine_compute {

Result<GraphBufferView> UploadRawBuffer(RenderGraph& graph, Span<const uint8> bytes,
                                        const char* name) noexcept {
    static const uint32 Zero = 0;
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

} // namespace rocks::render::engine_compute
