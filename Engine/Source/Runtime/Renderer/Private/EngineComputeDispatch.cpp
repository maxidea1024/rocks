#include "EngineComputeDispatch.h"

#include <ShaderCore/ShaderLibrary.h>
#include <ShaderCore/ShaderTypeRegistry.h>

namespace rocks::render::engine_compute {

namespace {

inline constexpr uint32 MaxRawClearTargets = 8;

struct RawClearRecord {
    GraphBufferView targets[MaxRawClearTargets];
    uint32 count = 0;
    uint32 value = 0;
    const char* what = "";
    uint32* failures = nullptr;
};

} // namespace

Result<void> CheckRootConstants(const ShaderSet& shaders, uint32 entry,
                                const ShaderResourceMap& resourceMap, uint32 sentBytes) noexcept {
    const uint32 read = resourceMap.DrawConstantBytes();
    if (read == 0 || read == sentBytes) {
        return Result<void>::Success();
    }

    const shader::ShaderTypeDesc* const type =
        shaders.Registry().Find(shaders.Entry(entry)->key.nameHash);
    Log::Error(LogRenderer,
               "Renderer compute shader {Type} reads {Read} bytes of root constants but the pass "
               "sends {Sent}; the pass is not added",
               type != nullptr ? type->name : StringView("?"), read, sentBytes);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<GraphBufferView> UploadFloat4Table(RenderGraph& graph,
                                          Span<const shader::ShaderFloat4> values,
                                          const char* name) noexcept {
    using Out = Result<GraphBufferView>;
    const Span<const uint8> bytes = BytesOf(values);
    graphics::BufferDesc desc;
    desc.size = bytes.Size();
    desc.usage = graphics::BufferUsage::ShaderRead;
    auto buffer = graph.CreateBuffer(desc, name);
    if (!buffer) {
        return Out::Failure(buffer.Error());
    }

    if (auto uploaded = graph.UploadBuffer(buffer.Value(), bytes); !uploaded) {
        return Out::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc view;
    view.format = graphics::PixelFormat::RGBA32Float;
    return graph.CreateBufferView(buffer.Value(), view);
}

Result<void> AddRawClear(RenderGraph& graph, Span<const GraphBufferView> targets, uint32 value,
                         TraceScopeName& name, const char* what) noexcept {
    if (targets.IsEmpty() || targets.Size() > MaxRawClearTargets) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    RawClearRecord record;
    record.value = value;
    record.what = what;
    record.failures = failures.Value();
    GraphPassAccesses accesses(graph);
    for (const GraphBufferView& target : targets) {
        accesses.BufferView(target, graphics::ResourceAccess::UavCompute);
        record.targets[record.count++] = target;
    }

    auto added = graph.AddPass(
        name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            for (uint32 index = 0; index < record.count; ++index) {
                auto cleared = pass.Commands().ClearWritableBufferView(
                    pass.View(record.targets[index]), record.value);
                if (!cleared && platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "{Name} could not be cleared ({Error}); its contents are undefined",
                               record.what, ErrorCodeName(cleared.Error()));
                }
            }
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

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
