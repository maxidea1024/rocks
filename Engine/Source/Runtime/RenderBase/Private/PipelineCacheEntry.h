#pragma once

#include "PipelineCacheKey.h"
#include "QueuedPipeline.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Platform/Atomics.h>
#include <Platform/Thread.h>
#include <RenderBase/PipelineCreationRecord.h>
#include <RenderBase/PipelineFailureText.h>
#include <RenderBase/PipelinePriority.h>

namespace rocks::render {

class PipelineCache;
class PipelineCreationLog;

enum class PipelineCacheState : uint8 {
    // 컴파일러의 큐에서 차례를 기다린다.
    Queued,
    // 어느 스레드가 잠금을 놓고 만드는 중이다.
    Compiling,
    // 파이프라인이 있다.
    Ready,
    // 장치가 거절했다.
    Failed
};

// 항목을 쓰는 집합의 쌍이다. 두 집합이 같거나 compute면 두 epoch가 같다.
struct PipelineCacheUser {
    uint64 epoch = 0;
    uint64 pixelEpoch = 0;

    friend constexpr bool operator==(const PipelineCacheUser&,
                                     const PipelineCacheUser&) noexcept = default;
};

// 작업 스레드가 만든 것을 기다린 lane에게 넘기는 기록이다.
struct PipelineLateRecord {
    PipelineCreationRecord record;
    PipelineCreationLog* log = nullptr;
};

// 파이프라인 캐시의 항목 하나다(Docs/Design/PipelinePrewarm 5.2절). 하나씩 할당해, 잠금을 놓고
// 만드는 동안 목록이 커져도 주소가 바뀌지 않는다. boosted 말고는 캐시의 잠금이 지킨다.
struct PipelineCacheEntry {
    PipelineCacheEntry(Allocator& allocator, const PipelineCacheKey& source) noexcept
        : key(source), users(allocator) {
    }

    PipelineCacheKey key;
    // 쓰는 집합이다. 비면 아무도 쓰지 않는 것이라, 만드는 중이 아니면 바로 지운다.
    Array<PipelineCacheUser> users;
    PipelineCacheState state = PipelineCacheState::Compiling;
    ErrorCode error = ErrorCode::None;
    graphics::PipelineHandle pipeline;
    // 기억한 실패의 까닭이다. 메모리가 모자라면 없다.
    UniquePtr<PipelineFailureText> failure;
    uint64 serial = 0;
    // 캐시 목록에서의 자리다.
    usize index = 0;

    // --- 미리 만들기 ---
    PipelineCache* cache = nullptr;
    // Queued인 동안의 요청이다.
    UniquePtr<QueuedPipeline> queued;
    PipelineCacheEntry* previous = nullptr;
    PipelineCacheEntry* next = nullptr;
    PipelinePriority priority = PipelinePriority::Low;
    // PipelineCompiler::PendingRequired가 이것을 세고 있는가다.
    bool countsRequired = false;
    // 기다린 스레드가 있는가다. 작업 스레드가 끝낼 때 누가 기록을 적을지 정한다.
    bool awaited = false;
    // 미리 만들었고 아직 그리는 데 쓰지 않았는가다.
    bool unused = false;
    // 만드는 중인 작업 스레드다. 렌더 lane이 만들면 null이다.
    platform::Thread* worker = nullptr;
    // 기다리는 lane이 있어 우선순위를 내리지 말아야 하는가다. lane이 먼저 적고 스레드를 올리며,
    // 스레드는 내린 뒤에 다시 본다. 어느 차례로 겹쳐도 낮은 채로 남지 않는다.
    platform::Atomic<uint32> boosted;
    UniquePtr<PipelineLateRecord> late;
    // 지워진 항목의 목록이다(RemovedPipelines).
    UniquePtr<PipelineCacheEntry> nextRemoved;
};

} // namespace rocks::render
