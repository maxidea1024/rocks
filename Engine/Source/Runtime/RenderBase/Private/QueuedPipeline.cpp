#include "QueuedPipeline.h"

namespace rocks::render {

namespace queued_pipeline_detail {

// previous의 entry와 같은 셰이더를 next에서 찾는다. 코드가 code와 다르면 없는 것으로 본다.
uint32 SameShader(const ShaderSet& previous, uint32 entry, const ShaderSet& next,
                  const ContentHash& code) noexcept {
    const shader::ShaderLibraryEntry* known = previous.Entry(entry);
    if (known == nullptr) {
        return NoShaderSetEntry;
    }

    const auto found = next.FindMaterialEntry(known->key.bundleId, known->key.nameHash,
                                              known->key.vertexInputType, known->key.permutationId);
    const shader::ShaderLibraryEntry* same = found ? next.Entry(found.Value()) : nullptr;
    return same != nullptr && next.Library().CodeHash(same->codeIndex) == code ? found.Value()
                                                                               : NoShaderSetEntry;
}

} // namespace queued_pipeline_detail

QueuedPipeline::QueuedPipeline(Allocator& allocator) noexcept
    : attributes_(allocator), streams_(allocator), names_(allocator) {
}

QueuedPipeline::~QueuedPipeline() noexcept {
    ReleaseSets();
}

Result<void> QueuedPipeline::CopyNames(graphics::PipelineBindingNames& names) noexcept {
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

Result<void> QueuedPipeline::Assign(const PipelineWork& work) noexcept {
    isCompute_ = work.compute != nullptr;
    if (isCompute_) {
        compute_ = *work.compute;
        compute_.state.compile = nullptr;
        if (auto copied = CopyNames(compute_.state.bindings); !copied) {
            return copied;
        }
    } else {
        graphics_ = *work.graphics;
        graphics_.pixelSet = &work.PixelSet();
        graphics_.state.compile = nullptr;
        if (!attributes_.TryAppend(graphics_.state.layout.attributes) ||
            !streams_.TryAppend(graphics_.state.layout.streams)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        graphics_.state.layout.attributes = attributes_.View();
        graphics_.state.layout.streams = streams_.View();
        if (auto copied = CopyNames(graphics_.state.bindings); !copied) {
            return copied;
        }
    }

    if (!work.Set().TryAcquireLease()) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    set_ = &work.Set();
    if (!work.PixelSet().TryAcquireLease()) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    pixelSet_ = &work.PixelSet();
    return Result<void>::Success();
}

PipelineWork QueuedPipeline::Work() const noexcept {
    PipelineWork work;
    work.graphics = isCompute_ ? nullptr : &graphics_;
    work.compute = isCompute_ ? &compute_ : nullptr;
    return work;
}

bool QueuedPipeline::Uses(uint64 epoch) const noexcept {
    return (set_ != nullptr && set_->Epoch() == epoch) ||
           (pixelSet_ != nullptr && pixelSet_->Epoch() == epoch);
}

bool QueuedPipeline::UsesRetired() const noexcept {
    return (set_ != nullptr && set_->State() == ShaderSetState::Retired) ||
           (pixelSet_ != nullptr && pixelSet_->State() == ShaderSetState::Retired);
}

bool QueuedPipeline::ReplaceSet(const ShaderSet& previous, ShaderSet& next, const ContentHash& code,
                                const ContentHash& pixelCode) noexcept {
    namespace detail = queued_pipeline_detail;
    if (set_ == &previous) {
        uint32& entry = isCompute_ ? compute_.computeEntry : graphics_.vertexEntry;
        entry = detail::SameShader(previous, entry, next, code);
        if (entry == NoShaderSetEntry || !next.TryAcquireLease()) {
            return false;
        }

        set_->ReleaseLease();
        set_ = &next;
        (isCompute_ ? compute_.set : graphics_.set) = &next;
    }

    if (pixelSet_ == &previous) {
        if (!isCompute_) {
            graphics_.pixelEntry =
                detail::SameShader(previous, graphics_.pixelEntry, next, pixelCode);
            if (graphics_.pixelEntry == NoShaderSetEntry) {
                return false;
            }
        }

        if (!next.TryAcquireLease()) {
            return false;
        }

        pixelSet_->ReleaseLease();
        pixelSet_ = &next;
        graphics_.pixelSet = isCompute_ ? nullptr : &next;
    }

    return true;
}

void QueuedPipeline::ReleaseSets() noexcept {
    if (pixelSet_ != nullptr) {
        pixelSet_->ReleaseLease();
        pixelSet_ = nullptr;
    }

    if (set_ != nullptr) {
        set_->ReleaseLease();
        set_ = nullptr;
    }
}

} // namespace rocks::render
