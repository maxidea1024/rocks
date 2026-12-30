#pragma once

#include <AssetRuntime/AssetLoader.h>
#include <AssetRuntime/StreamedBulk.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>

// 레벨 로더의 파일 읽기가 나눠 쓰는 것이다(LevelLoader.cpp·LevelLoaderLighting.cpp).
namespace rocks::level_detail {

// 요청 우선순위에 맞는 읽기 우선순위다.
inline BulkReadPriority ReadPriorityOf(LoadPriority priority) noexcept {
    switch (priority) {
    case LoadPriority::Low:
        return BulkReadPriority::Low;
    case LoadPriority::Normal:
        return BulkReadPriority::Normal;
    case LoadPriority::High:
        return BulkReadPriority::High;
    case LoadPriority::Critical:
        return BulkReadPriority::Critical;
    }

    return BulkReadPriority::Normal;
}

// 읽기 callback(worker)의 완료 표지다. callback은 결과를 쓰고 event를 알린 뒤 마지막으로 done을
// Release로 세운다 — done을 Acquire로 본 쪽은 callback이 표지를 더 건드리지 않음을 안다(그 뒤
// 표지를 지워도 된다). Game 진행은 done만 보고, 종료는 event로 잠들었다가 done까지
// 기다린다(Signal이 잠금을 푼 뒤 깨우기를 마치는 짧은 창).
struct ReadMark {
    uint32 done = 0;
    ErrorCode error = ErrorCode::None;
    platform::ManualResetEvent event;

    void Complete(ErrorCode result) noexcept {
        error = result;
        event.Signal();
        platform::AtomicStore<platform::MemoryOrder::Release>(&done, uint32{1});
    }

    bool IsDone() const noexcept {
        return platform::AtomicLoad<platform::MemoryOrder::Acquire>(&done) != 0;
    }

    // 종료 경로의 기다림이다(callback이 반드시 온다 — 취소해도 정확히 한 번).
    void WaitDone() noexcept {
        (void)event.Wait();
        while (!IsDone()) {
        }
    }
};

// 읽기 callback이다. context는 ReadMark다.
inline void CompleteReadMark(void* context, const BulkReadResult& result) noexcept {
    static_cast<ReadMark*>(context)->Complete(result.error);
}

} // namespace rocks::level_detail
