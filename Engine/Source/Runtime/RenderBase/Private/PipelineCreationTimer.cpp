#include <RenderBase/PipelineCreationTimer.h>

#include <Platform/Clock.h>
#include <Platform/Memory.h>
#include <RenderBase/PipelineCreationLog.h>

namespace rocks::render {

namespace pipeline_creation_timer_detail {

void Describe(const ShaderSet& set, uint32 entry, usize index,
              PipelineCreationRecord& record) noexcept {
    const shader::ShaderLibraryEntry* found = set.Entry(entry);
    if (found == nullptr) {
        return;
    }

    record.permutations[index] = found->key.permutationId;
    if (index == 0) {
        record.bundleId = found->key.bundleId;
        record.vertexInputType = found->key.vertexInputType;
    }

    const StringView name = set.Library().TypeName(found->key.nameHash);
    const usize bytes = name.ByteCount() < shader::MaxShaderTypeNameBytes
                            ? name.ByteCount()
                            : shader::MaxShaderTypeNameBytes;
    if (bytes != 0) {
        platform::MemoryCopy(record.shaders[index], name.Data(), bytes);
    }

    record.shaders[index][bytes] = '\0';
}

} // namespace pipeline_creation_timer_detail

PipelineCreationTimer::~PipelineCreationTimer() noexcept {
    if (log_ == nullptr) {
        return;
    }

    if (!finished_) {
        Finish(false);
    }

    log_->Add(record_);
}

void PipelineCreationTimer::Start(const ShaderSet& set, uint32 entry, const ShaderSet* pixelSet,
                                  uint32 pixelEntry) noexcept {
    log_ = set.PipelineLog();
    if (log_ == nullptr) {
        return;
    }

    pipeline_creation_timer_detail::Describe(set, entry, 0, record_);
    if (pixelSet != nullptr) {
        pipeline_creation_timer_detail::Describe(*pixelSet, pixelEntry, 1, record_);
    }

    started_ = platform::MonotonicNanoseconds();
}

void PipelineCreationTimer::Finish(bool created) noexcept {
    if (log_ == nullptr) {
        return;
    }

    record_.driverNanoseconds = platform::MonotonicNanoseconds() - started_;
    // 미리 만들기가 없는 동안은 렌더 lane이 만들기가 끝날 때까지 기다린다.
    record_.blockedNanoseconds = record_.driverNanoseconds;
    record_.created = created;
    finished_ = true;
}

} // namespace rocks::render
