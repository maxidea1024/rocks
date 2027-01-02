#include "PipelineStateRecord.h"

namespace rocks::render {

PipelineStateRecord::PipelineStateRecord(Allocator& allocator, PipelineStateKey&& key) noexcept
    : key_(Move(key)), attributes_(allocator), streams_(allocator), names_(allocator) {
}

Result<void> PipelineStateRecord::CopyNames(graphics::PipelineBindingNames& names) noexcept {
    StringView* const groups[] = {names.bufferViews, names.writableBuffers, names.writableTextures};
    usize bytes = 0;
    for (const StringView* group : groups) {
        for (uint32 slot = 0; slot < graphics::MaxPipelineNamedSlots; ++slot) {
            bytes += group[slot].ByteCount();
        }
    }

    // 미리 자리를 잡아, 베끼는 동안 앞서 가리킨 주소가 바뀌지 않게 한다.
    if (!names_.TryReserve(bytes)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (StringView* group : groups) {
        for (uint32 slot = 0; slot < graphics::MaxPipelineNamedSlots; ++slot) {
            StringView& name = group[slot];
            if (name.IsEmpty()) {
                name = StringView();
                continue;
            }

            const usize start = names_.Size();
            (void)names_.TryAppend(Span<const char>(name.Data(), name.ByteCount()));
            name = StringView(names_.Data() + start, name.ByteCount());
        }
    }

    return Result<void>::Success();
}

Result<void> PipelineStateRecord::Assign(const graphics::PipelineDesc& state) noexcept {
    state_ = state;
    state_.vertexShader = {};
    state_.pixelShader = {};
    state_.compile = nullptr;
    if (!attributes_.TryAppend(state.layout.attributes) ||
        !streams_.TryAppend(state.layout.streams)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    state_.layout.attributes = attributes_.View();
    state_.layout.streams = streams_.View();
    return CopyNames(state_.bindings);
}

} // namespace rocks::render
