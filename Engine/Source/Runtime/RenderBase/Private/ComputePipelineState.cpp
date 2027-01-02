#include <RenderBase/ComputePipelineState.h>

namespace rocks::render {

namespace compute_pipeline_state_detail {

using shader::ShaderBindingResource;
using shader::ShaderResourceKind;
using shader::ShaderResourceShape;

bool IsWritable(const ShaderBindingResource& resource) noexcept {
    return resource.kind == ShaderResourceKind::StorageBufferReadWrite ||
           resource.kind == ShaderResourceKind::StorageImage;
}

// 텍스처가 아니라 버퍼 view로 묶는 자원인가다. 읽는 텍스처는 이름 표 없이 셰이더의 slot에 묶는다.
bool IsBuffer(const ShaderBindingResource& resource) noexcept {
    return resource.kind == ShaderResourceKind::StorageBufferRead ||
           resource.kind == ShaderResourceKind::StorageBufferReadWrite ||
           resource.shape == ShaderResourceShape::TypedBuffer;
}

bool IsReadBuffer(const ShaderBindingResource& resource) noexcept {
    return !IsWritable(resource) && IsBuffer(resource);
}

// 이름 표를 채우는 차례와 같게 센다.
template <typename Includes>
Result<uint32> FindSlot(const shader::ShaderBindingLayout& layout, StringView name,
                        Includes&& includes) noexcept {
    uint32 slot = 0;
    for (const ShaderBindingResource& resource : layout.resources) {
        if (!includes(resource)) {
            continue;
        }

        if (resource.name == name) {
            return Result<uint32>::Success(slot);
        }

        ++slot;
    }

    return Result<uint32>::Failure(ErrorCode::NotFound);
}

} // namespace compute_pipeline_state_detail

Result<graphics::PipelineBindingNames>
ComputeBindingNames(const shader::ShaderBindingLayout& layout) noexcept {
    namespace detail = compute_pipeline_state_detail;
    using Out = Result<graphics::PipelineBindingNames>;
    graphics::PipelineBindingNames names;
    uint32 reads = 0;
    uint32 writes = 0;
    for (const shader::ShaderBindingResource& resource : layout.resources) {
        const bool writable = detail::IsWritable(resource);
        if (!writable && !detail::IsReadBuffer(resource)) {
            continue;
        }

        uint32& next = writable ? writes : reads;
        if (next == graphics::MaxPipelineNamedSlots) {
            return Out::Failure(ErrorCode::CapacityExceeded);
        }

        StringView* const group = !writable                    ? names.bufferViews
                                  : detail::IsBuffer(resource) ? names.writableBuffers
                                                               : names.writableTextures;
        group[next++] = resource.name;
    }

    return Out::Success(names);
}

Result<void> FillComputeState(const shader::ShaderBindingLayout& layout,
                              graphics::ComputePipelineDesc& state) noexcept {
    const auto names = ComputeBindingNames(layout);
    if (!names) {
        return Result<void>::Failure(names.Error());
    }

    state.bindings = names.Value();
    state.drawConstantBytes = layout.rootConstantBytes;
    return Result<void>::Success();
}

Result<uint32> FindBufferViewSlot(const shader::ShaderBindingLayout& layout,
                                  StringView name) noexcept {
    namespace detail = compute_pipeline_state_detail;
    return detail::FindSlot(layout, name, detail::IsReadBuffer);
}

Result<uint32> FindWritableSlot(const shader::ShaderBindingLayout& layout,
                                StringView name) noexcept {
    namespace detail = compute_pipeline_state_detail;
    return detail::FindSlot(layout, name, detail::IsWritable);
}

Result<bool> ReadsDrawConstants(const shader::ShaderBindingLayout& layout,
                                usize constantBytes) noexcept {
    if (layout.rootConstantBytes == 0) {
        return Result<bool>::Success(false);
    }

    return layout.rootConstantBytes == constantBytes
               ? Result<bool>::Success(true)
               : Result<bool>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::render
