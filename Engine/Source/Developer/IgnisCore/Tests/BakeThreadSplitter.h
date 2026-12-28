#pragma once

#include <IgnisCore/Backend/BakeWorkSplitter.h>
#include <Platform/Atomics.h>
#include <Platform/Thread.h>

namespace rocks::ignis::test {

// 조각을 스레드 넷이 함께 가져가 돌린다. 스레드는 모두 만든 뒤에 함께 시작한다. 스레드를 만들지
// 못하면 SystemError 대신 Unsupported로 답한다.
class BakeThreadSplitter final : public BakeWorkSplitter {
public:
    static constexpr uint32 ThreadCount = 4;

    ErrorCode RunPieces(usize count, Piece piece, const void* body) noexcept override {
        Job job;
        job.count = count;
        job.piece = piece;
        job.body = body;
        platform::Thread threads[ThreadCount];
        uint32 started = 0;
        while (started < ThreadCount &&
               threads[started].Start(&Run, &job) == platform::ThreadStatus::Success) {
            ++started;
        }

        platform::AtomicStore<platform::MemoryOrder::Release>(&job.isOpen, 1u);
        for (uint32 index = 0; index < started; ++index) {
            (void)threads[index].Join();
        }

        return started == ThreadCount
                   ? static_cast<ErrorCode>(
                         platform::AtomicLoad<platform::MemoryOrder::Acquire>(&job.error))
                   : ErrorCode::Unsupported;
    }

    void AddProgress(uint64) noexcept override {
    }

private:
    struct Job {
        usize count = 0;
        Piece piece = nullptr;
        const void* body = nullptr;
        uint64 next = 0;
        uint32 isOpen = 0;
        uint32 error = 0;
    };

    static void Run(void* context) noexcept {
        Job& job = *static_cast<Job*>(context);
        while (platform::AtomicLoad<platform::MemoryOrder::Acquire>(&job.isOpen) == 0) {
            platform::YieldThread();
        }

        for (;;) {
            const uint64 index =
                platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&job.next, 1);
            if (index >= job.count) {
                return;
            }

            if (const ErrorCode error = job.piece(job.body, static_cast<usize>(index));
                error != ErrorCode::None) {
                platform::AtomicStore<platform::MemoryOrder::Release>(&job.error,
                                                                      static_cast<uint32>(error));
                return;
            }
        }
    }
};

} // namespace rocks::ignis::test
