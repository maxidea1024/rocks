#pragma once

#include "ExtractState.h"

#include <Task/ParallelFor.h>

namespace rocks::bake_extract {

// run(번호) → ErrorCode를 [0, count) 번호마다 한 번씩 부른다. scheduler가 있으면 나눠 돌고, 없으면
// 차례로 돈다. 오류는 가장 앞 번호의 것이다(뒤 번호는 돌지 않을 수 있다).
//
// 예:
//   return RunExtractTasks(state, tasks.Size(), [&](usize index) noexcept {
//       return RunTask(state, tasks[index]);
//   });
template <typename Run>
Result<void> RunExtractTasks(ExtractState& state, usize count, Run&& run) noexcept {
    const auto range = [&run](usize begin, usize end) noexcept -> ErrorCode {
        for (usize index = begin; index < end; ++index) {
            if (const ErrorCode error = run(index); error != ErrorCode::None) {
                return error;
            }
        }

        return ErrorCode::None;
    };
    if (state.scheduler != nullptr) {
        return ParallelFor(*state.scheduler, state.allocator, count, range);
    }

    const ErrorCode error = range(0, count);
    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

} // namespace rocks::bake_extract
