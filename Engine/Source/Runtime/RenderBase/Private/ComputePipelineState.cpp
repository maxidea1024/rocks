#include <RenderBase/ComputePipelineState.h>

#include <RenderBase/ShaderSet.h>

namespace rocks::render {

namespace compute_pipeline_state_detail {

using shader::ShaderBindingResource;
using shader::ShaderResourceKind;
using shader::ShaderResourceShape;

// 텍스처가 아니라 버퍼 view로 묶는 자원인가다.
bool IsBufferShape(ShaderResourceShape shape) noexcept {
    return shape == ShaderResourceShape::TypedBuffer ||
           shape == ShaderResourceShape::StructuredBuffer ||
           shape == ShaderResourceShape::RawBuffer ||
           shape == ShaderResourceShape::AccelerationStructure;
}

uint32 FindSlot(const StringView (&names)[graphics::MaxPipelineNamedSlots],
                StringView name) noexcept {
    for (uint32 slot = 0; slot < graphics::MaxPipelineNamedSlots; ++slot) {
        if (!names[slot].IsEmpty() && names[slot] == name) {
            return slot;
        }
    }

    return NoBindingSlot;
}

} // namespace compute_pipeline_state_detail

using namespace compute_pipeline_state_detail;

Result<void> FillComputeState(const shader::ShaderBindingLayout& layout,
                              graphics::ComputePipelineDesc& state) noexcept {
    graphics::PipelineBindingNames names;
    uint32 reads = 0;
    uint32 writes = 0;
    for (const ShaderBindingResource& resource : layout.resources) {
        const bool buffer = IsBufferShape(resource.shape);
        const bool writable = resource.kind == ShaderResourceKind::StorageBufferReadWrite ||
                              resource.kind == ShaderResourceKind::StorageImage;
        const bool readable = resource.kind == ShaderResourceKind::StorageBufferRead ||
                              (resource.kind == ShaderResourceKind::SampledTexture && buffer);
        if (!readable && !writable) {
            continue;
        }

        uint32& next = writable ? writes : reads;
        if (next == graphics::MaxPipelineNamedSlots) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        (readable ? names.bufferViews
         : buffer ? names.writableBuffers
                  : names.writableTextures)[next++] = resource.name;
    }

    state.bindings = names;
    state.drawConstantBytes = layout.rootConstantBytes;
    return Result<void>::Success();
}

Result<ComputePipelineRequest> MakeComputeRequest(ShaderSet& set, uint32 entry) noexcept {
    using Out = Result<ComputePipelineRequest>;
    const shader::ShaderLibraryEntry* const record = set.Entry(entry);
    const shader::ShaderBindingLayout* const layout = set.BindingLayout(entry);
    if (record == nullptr || layout == nullptr || record->stage != shader::ShaderStageCompute) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    ComputePipelineRequest request;
    request.set = &set;
    request.computeEntry = entry;
    if (auto filled = FillComputeState(*layout, request.state); !filled) {
        return Out::Failure(filled.Error());
    }

    return Out::Success(request);
}

Result<ComputePipelineRequest> MakeComputeRequest(ShaderSet& set, uint32 entry,
                                                  uint32 constantBytes) noexcept {
    auto request = MakeComputeRequest(set, entry);
    const uint32 read = request ? request.Value().state.drawConstantBytes : 0;
    if (read != 0 && read != constantBytes) {
        return Result<ComputePipelineRequest>::Failure(ErrorCode::InvalidArgument);
    }

    return request;
}

uint32 BufferViewSlot(const graphics::PipelineBindingNames& names, StringView name) noexcept {
    return FindSlot(names.bufferViews, name);
}

uint32 WritableSlot(const graphics::PipelineBindingNames& names, StringView name) noexcept {
    const uint32 buffer = FindSlot(names.writableBuffers, name);
    return buffer != NoBindingSlot ? buffer : FindSlot(names.writableTextures, name);
}

} // namespace rocks::render
