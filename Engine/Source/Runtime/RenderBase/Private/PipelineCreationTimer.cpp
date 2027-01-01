#include <RenderBase/PipelineCreationTimer.h>

#include <Platform/Clock.h>
#include <Platform/Memory.h>
#include <RenderBase/PipelineCreationLog.h>

namespace rocks::render {

namespace pipeline_creation_timer_detail {

void DescribeStage(const ShaderSet& set, uint32 entry, usize index,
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

void PipelineCreationTimer::Describe(const ShaderSet& set, uint32 entry, const ShaderSet* pixelSet,
                                     uint32 pixelEntry, PipelineCreationRecord& record) noexcept {
    pipeline_creation_timer_detail::DescribeStage(set, entry, 0, record);
    if (pixelSet != nullptr) {
        pipeline_creation_timer_detail::DescribeStage(*pixelSet, pixelEntry, 1, record);
    }
}

void PipelineCreationTimer::Start(const ShaderSet& set, uint32 entry, const ShaderSet* pixelSet,
                                  uint32 pixelEntry) noexcept {
    log_ = set.PipelineLog();
    if (log_ == nullptr) {
        return;
    }

    Describe(set, entry, pixelSet, pixelEntry, record_);
    started_ = platform::MonotonicNanoseconds();
}

void PipelineCreationTimer::Finish(bool created) noexcept {
    if (log_ == nullptr) {
        return;
    }

    record_.driverNanoseconds = platform::MonotonicNanoseconds() - started_;
    // 이 객체를 쓰는 코드는 모두 lane에서 만든다. 미리 만드는 것은 캐시가 따로 적는다.
    record_.blockedNanoseconds = record_.driverNanoseconds;
    record_.created = created;
    finished_ = true;
}

} // namespace rocks::render
