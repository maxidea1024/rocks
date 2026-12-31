#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Task/ParallelFor.h>
#include <Task/WorkerScheduler.h>

// 그림의 행을 worker에 나눠 계산한다(Docs/Design/TextureGraph.ko.md 6.1절).
namespace rocks::texturegraph {

class TextureRowRunner {
public:
    // scheduler가 null이면 부른 스레드가 모두 계산한다. 둘 다 이 값보다 오래 산다.
    TextureRowRunner(WorkerScheduler* scheduler, Allocator& scratch) noexcept
        : scheduler_(scheduler), scratch_(&scratch) {
    }

    // body(begin, end)가 [begin, end) 행을 채운다. 여러 스레드에서 동시에 부른다. 오류:
    // ParallelFor의 오류.
    template <typename Body>
    Result<void> Run(usize count, Body&& body) const noexcept {
        if (scheduler_ == nullptr) {
            body(usize{0}, count);
            return Result<void>::Success();
        }

        return ParallelFor(*scheduler_, *scratch_, count, body, {.minBatchSize = MinRows});
    }

private:
    // 작은 미리보기에서 분배 비용이 계산보다 커지지 않게 하는 행 수다.
    static constexpr usize MinRows = 16;

    WorkerScheduler* scheduler_;
    Allocator* scratch_;
};

} // namespace rocks::texturegraph
