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

QueuedPipeline::~QueuedPipeline() noexcept {
    ReleaseSets();
}

Result<void> QueuedPipeline::Assign(const PipelineWork& work) noexcept {
    work_ = work;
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
        work_.entry = detail::SameShader(previous, work_.entry, next, code);
        if (work_.entry == NoShaderSetEntry || !next.TryAcquireLease()) {
            return false;
        }

        set_->ReleaseLease();
        set_ = &next;
        work_.set = &next;
    }

    if (pixelSet_ == &previous) {
        if (!work_.IsCompute()) {
            work_.pixelEntry = detail::SameShader(previous, work_.pixelEntry, next, pixelCode);
            if (work_.pixelEntry == NoShaderSetEntry) {
                return false;
            }
        }

        if (!next.TryAcquireLease()) {
            return false;
        }

        pixelSet_->ReleaseLease();
        pixelSet_ = &next;
        work_.pixelSet = &next;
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
