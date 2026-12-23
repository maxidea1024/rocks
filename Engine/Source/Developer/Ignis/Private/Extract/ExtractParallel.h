#pragma once

#include "ExtractState.h"

#include <Progress/ProgressBindingSuspend.h>
#include <Task/ParallelFor.h>

namespace rocks::bake_extract {

// run(번호) → ErrorCode를 [0, count) 번호마다 한 번씩 부른다. scheduler가 있으면 나눠 돌고, 없으면
// 차례로 돈다. 오류는 가장 앞 번호의 것이다(뒤 번호는 돌지 않을 수 있다). 취소하면 남은 번호를
// 부르지 않고 Cancelled다. 진행은 계수(ProgressCounter)로만 보고한다.
//
// 예:
//   return RunExtractTasks(state, tasks.Size(), [&](usize index) noexcept {
//       return RunTask(state, tasks[index]);
//   });
template <typename Run>
Result<void> RunExtractTasks(ExtractState& state, usize count, Run&& run) noexcept {
    const auto range = [&](usize begin, usize end) noexcept -> ErrorCode {
        for (usize index = begin; index < end; ++index) {
            if (state.cancel.IsCancellationRequested()) {
                return ErrorCode::Cancelled;
            }

            if (const ErrorCode error = run(index); error != ErrorCode::None) {
                return error;
            }
        }

        return ErrorCode::None;
    };
    // 부른 스레드도 작업을 돌리므로 그 안의 구간이 진행을 흐리지 않게 한다.
    ProgressBindingSuspend suspend;
    if (state.scheduler != nullptr) {
        return ParallelFor(*state.scheduler, state.allocator, count, range);
    }

    const ErrorCode error = range(0, count);
    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

} // namespace rocks::bake_extract
