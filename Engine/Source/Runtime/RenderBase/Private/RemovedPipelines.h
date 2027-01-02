#pragma once

#include "PipelineCacheEntry.h"

namespace rocks::render {

// 캐시에서 뺀 항목을 모아 두었다가 사라질 때 장치에 회수하고 지운다. 잠금보다 먼저 선언해, 장치를
// 부르고 메모리를 놓는 일이 잠금 밖에서 일어나게 한다. 항목끼리 이어 두므로 할당하지 않는다.
//
// 파이프라인이 있는 항목은 장치를 소유한 스레드에서만 사라져야 한다(Device::Retire 규칙).
//
// 사용 예:
//   RemovedPipelines removed(device_);
//   platform::LockGuard lock(gate_);
//   RemoveLocked(entry, removed);
class RemovedPipelines final {
public:
    explicit RemovedPipelines(graphics::Device& device) noexcept : device_(device) {
    }

    ~RemovedPipelines() noexcept;
    RemovedPipelines(const RemovedPipelines&) = delete;
    RemovedPipelines& operator=(const RemovedPipelines&) = delete;

    void Add(UniquePtr<PipelineCacheEntry>&& entry) noexcept;

private:
    graphics::Device& device_;
    UniquePtr<PipelineCacheEntry> first_;
};

} // namespace rocks::render
