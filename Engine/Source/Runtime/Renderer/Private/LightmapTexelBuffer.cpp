#include <Renderer/LightmapTexelBuffer.h>

#include "EngineComputeDispatch.h"

#include <Core/Diagnostics/Log.h>
#include <Renderer/RenderLightmapTexelTable.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

namespace lightmap_texel_buffer_cpp {

constexpr char BufferName[] = "LightmapTexelMarks";

Result<GraphBufferView> ReadView(RenderGraph& graph, GraphBuffer buffer) noexcept {
    graphics::BufferViewDesc view;
    view.kind = graphics::BufferViewKind::Raw;
    view.access = graphics::ViewAccess::Read;
    return graph.CreateBufferView(buffer, view);
}

} // namespace lightmap_texel_buffer_cpp

Result<GraphBufferView> LightmapTexelBuffer::Record(RenderGraph& graph,
                                                    const RenderHandleTable& handles,
                                                    const RenderLightmapTexelTable& table,
                                                    bool isUsed,
                                                    Array<RenderHandle>& retired) noexcept {
    using namespace lightmap_texel_buffer_cpp;
    using Recorded = Result<GraphBufferView>;
    const Span<const uint32> words = table.Words();
    if (words.IsEmpty()) {
        Release(retired);
    }

    if (!isUsed || words.IsEmpty()) {
        return engine_compute::UploadRawBuffer(graph, Span<const uint8>(),
                                               "LightmapTexelMarksEmpty");
    }

    if (!buffer_.IsNull()) {
        // 올린 그래프가 실패했으면 Ready가 아니다.
        auto state = handles.State(buffer_);
        const bool isReady = state && state.Value() == RenderResourceState::Ready;
        if (isReady && revision_ == table.Revision()) {
            auto imported = graph.ImportBuffer(buffer_, BufferName);
            return imported ? ReadView(graph, imported.Value())
                            : Recorded::Failure(imported.Error());
        }

        Release(retired);
    }

    const Span<const uint8> bytes = engine_compute::BytesOf(words);
    graphics::BufferDesc desc;
    desc.size = bytes.Size();
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::Raw;
    auto buffer = graph.CreateBuffer(desc, BufferName);
    if (!buffer) {
        return Recorded::Failure(buffer.Error());
    }

    if (auto uploaded = graph.UploadBuffer(buffer.Value(), bytes); !uploaded) {
        return Recorded::Failure(uploaded.Error());
    }

    auto exported = graph.ExportBuffer(buffer.Value(), graphics::ResourceAccess::SrvGraphics);
    if (!exported) {
        return Recorded::Failure(exported.Error());
    }

    buffer_ = exported.Value();
    revision_ = table.Revision();
    return ReadView(graph, buffer.Value());
}

void LightmapTexelBuffer::Release(Array<RenderHandle>& retired) noexcept {
    if (buffer_.IsNull()) {
        return;
    }

    if (auto pushed = retired.TryPushBack(buffer_); !pushed) {
        Log::Error(LogRenderer,
                   "Lightmap texel mark buffer handle {Index} could not be handed back for retire",
                   buffer_.slot.index);
    }

    buffer_ = RenderHandle{};
    revision_ = 0;
}

} // namespace rocks::render
