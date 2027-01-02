#include "RemovedPipelines.h"

#include <RenderBase/PipelineCreationLog.h>

namespace rocks::render {

RemovedPipelines::~RemovedPipelines() noexcept {
    while (first_) {
        UniquePtr<PipelineCacheEntry> entry = Move(first_);
        first_ = Move(entry->nextRemoved);
        if (entry->state == PipelineCacheState::Ready) {
            device_.Retire(entry->pipeline);
        }

        // 기다리던 lane이 가져가기 전에 지워졌다. 만든 것은 만든 것이므로 센다.
        if (entry->late && entry->late->log != nullptr) {
            entry->late->log->Add(entry->late->record);
        }
    }
}

void RemovedPipelines::Add(UniquePtr<PipelineCacheEntry>&& entry) noexcept {
    entry->nextRemoved = Move(first_);
    first_ = Move(entry);
}

} // namespace rocks::render
