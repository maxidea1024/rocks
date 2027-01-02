#include "SlottedComputeGpu.h"

#include <Core/Diagnostics/Log.h>
#include <RenderBase/ComputePipelineState.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

namespace {

using Out = Result<SlottedComputePipeline>;

Out Fail(const SlottedComputeDesc& desc, const char* owner, const char* what,
         ErrorCode error) noexcept {
    if (owner != nullptr) {
        Log::Error(LogRenderer,
                   "Renderer {Owner} could not open the engine shader {Type} ({What}); recook the "
                   "engine shaders if it is missing: {Error}",
                   owner, desc.type.name, what, ErrorCodeName(error));
    }

    return Out::Failure(error);
}

} // namespace

Result<SlottedComputePipeline> OpenSlottedCompute(ShaderSet& shaders, PipelineCache& cache,
                                                  const SlottedComputeDesc& desc,
                                                  const char* owner) noexcept {
    if (desc.reads.Size() > SlottedComputePipeline::MaxReads ||
        desc.writes.Size() > SlottedComputePipeline::MaxWrites) {
        return Fail(desc, owner, "too many resources", ErrorCode::CapacityExceeded);
    }

    auto entry = shaders.FindEntry(desc.type.hash, shader::NoVertexInputType, desc.permutation);
    if (!entry) {
        return Fail(desc, owner, "entry", entry.Error());
    }

    const shader::ShaderBindingLayout* layout = shaders.BindingLayout(entry.Value());
    if (layout == nullptr) {
        return Fail(desc, owner, "binding layout", ErrorCode::NotFound);
    }

    SlottedComputePipeline opened;
    opened.entry = entry.Value();
    for (usize index = 0; index < desc.reads.Size(); ++index) {
        auto slot = FindBufferViewSlot(*layout, desc.reads[index]);
        if (!slot) {
            return Fail(desc, owner, desc.reads[index], slot.Error());
        }

        opened.reads[index] = slot.Value();
    }

    for (usize index = 0; index < desc.writes.Size(); ++index) {
        auto slot = FindWritableSlot(*layout, desc.writes[index]);
        if (!slot) {
            return Fail(desc, owner, desc.writes[index], slot.Error());
        }

        opened.writes[index] = slot.Value();
    }

    auto sends = ReadsDrawConstants(*layout, desc.constantBytes);
    if (!sends) {
        return Fail(desc, owner, "root constant size", sends.Error());
    }

    opened.sendsConstants = sends.Value();
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = entry.Value();
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        return Fail(desc, owner, "pipeline", pipeline.Error());
    }

    opened.pipeline = pipeline.Value();
    return Out::Success(opened);
}

} // namespace rocks::render
