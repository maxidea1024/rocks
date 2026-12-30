#include <Renderer/ReflectionBrightnessGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <Renderer/RendererLog.h>

// 반사 capture slot 평균 밝기 버퍼의 복사 pass들이다(Docs/Design/Renderer 30.6.8절 RS7e3).
namespace rocks::render {

namespace {

TraceScopeName ReflectionBrightnessCopyPassName("Renderer.ReflectionBrightnessCopy");
TraceScopeName ReflectionBrightnessClearPassName("Renderer.ReflectionBrightnessClear");
TraceScopeName ReflectionBrightnessUploadPassName("Renderer.ReflectionBrightnessUpload");

// 버퍼 구간 복사 하나다(byte 단위).
struct ReflectionBrightnessCopy {
    GraphBuffer source;
    GraphBuffer target;
    uint64 targetOffset = 0;
    uint64 size = 0;
};

Result<void> AddReflectionBrightnessBufferCopy(RenderGraph& graph, TraceScopeName& name,
                                               const ReflectionBrightnessCopy& copy) noexcept {
    GraphPassAccesses accesses(graph);
    accesses.Buffer(copy.source, graphics::ResourceAccess::CopySource)
        .Buffer(copy.target, graphics::ResourceAccess::CopyDestination);
    auto added = graph.AddPass(
        name, GraphPassKind::Copy, GraphPassFlags::None, accesses,
        [copy](GraphPassContext& pass) noexcept {
            auto copied = pass.Commands().CopyBuffer(pass.Buffer(copy.target), copy.targetOffset,
                                                     pass.Buffer(copy.source), 0, copy.size);
            if (!copied) {
                Log::Error(LogRenderer,
                           "Reflection capture brightness could not be copied; reflections are "
                           "mixed with stale brightness: {Error}",
                           ErrorCodeName(copied.Error()));
            }
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

// 빈 slot 값으로 채운 버퍼다.
Result<GraphBuffer> CreateEmptyReflectionBrightness(RenderGraph& graph, uint32 elements,
                                                    graphics::BufferUsage usage,
                                                    const char* name) noexcept {
    graphics::BufferDesc desc;
    desc.size = uint64{elements} * sizeof(float);
    desc.usage = usage;
    auto buffer = graph.CreateBuffer(desc, name);
    if (!buffer) {
        return buffer;
    }

    auto values = graph.Arena().TryNewArray<float>(elements);
    if (!values) {
        return Result<GraphBuffer>::Failure(values.Error());
    }

    for (float& value : values.Value()) {
        value = ReflectionCaptureEmptyBrightness;
    }

    if (auto uploaded = graph.UploadBuffer(
            buffer.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(values.Value().Data()), desc.size));
        !uploaded) {
        return Result<GraphBuffer>::Failure(uploaded.Error());
    }

    return buffer;
}

} // namespace

uint32 ReflectionBrightnessElements(uint32 slots) noexcept {
    return (slots + ReflectionCaptureBrightnessPerRow - 1) / ReflectionCaptureBrightnessPerRow *
           ReflectionCaptureBrightnessPerRow;
}

Result<GraphBuffer> CreateReflectionBrightnessBuffer(RenderGraph& graph, uint32 slots) noexcept {
    if (slots == 0) {
        return Result<GraphBuffer>::Failure(ErrorCode::InvalidArgument);
    }

    return CreateEmptyReflectionBrightness(graph, ReflectionBrightnessElements(slots),
                                           graphics::BufferUsage::ShaderRead |
                                               graphics::BufferUsage::ShaderWrite,
                                           "ReflectionBrightness");
}

Result<void> AddReflectionBrightnessCopyPass(RenderGraph& graph, GraphBuffer source,
                                             GraphBuffer target, uint32 slots) noexcept {
    if (slots == 0) {
        return Result<void>::Success();
    }

    return AddReflectionBrightnessBufferCopy(
        graph, ReflectionBrightnessCopyPassName,
        ReflectionBrightnessCopy{source, target, 0, uint64{slots} * sizeof(float)});
}

Result<void> AddReflectionBrightnessClearPass(RenderGraph& graph, GraphBuffer brightness,
                                              uint32 slot) noexcept {
    auto empty = CreateEmptyReflectionBrightness(graph, ReflectionCaptureBrightnessPerRow,
                                                 graphics::BufferUsage::ShaderRead,
                                                 "ReflectionBrightnessEmpty");
    if (!empty) {
        return Result<void>::Failure(empty.Error());
    }

    return AddReflectionBrightnessBufferCopy(graph, ReflectionBrightnessClearPassName,
                                             ReflectionBrightnessCopy{empty.Value(), brightness,
                                                                      uint64{slot} * sizeof(float),
                                                                      sizeof(float)});
}

Result<void> AddReflectionBrightnessUploadPass(RenderGraph& graph, GraphBuffer brightness,
                                               const ViewLightGrid& grid,
                                               GraphBuffer lightData) noexcept {
    if (grid.reflectionBrightnessRows == 0) {
        return Result<void>::Success();
    }

    return AddReflectionBrightnessBufferCopy(
        graph, ReflectionBrightnessUploadPassName,
        ReflectionBrightnessCopy{
            brightness, lightData,
            uint64{grid.reflectionBrightnessStart} * sizeof(shader::ShaderFloat4),
            uint64{grid.reflectionBrightnessRows} * sizeof(shader::ShaderFloat4)});
}

} // namespace rocks::render
