#pragma once

#include <Base/Types.h>
#include <Platform/Atomics.h>

namespace rocks::render {

// 그래프를 실행하는 동안 pass가 자원을 묶지 못한 횟수다. 프레임마다 이어지는 실패의 로그는 처음 한
// 번만 남게 한다.
//
// 사용 예:
//   record.failures = streak.Counter();                 // pass를 더할 때
//   if (platform::AtomicFetchAdd(record.failures, 1u) == 0) { Log::Error(...); }    // pass 안
//   if (streak.Take() != 0) { ... }                     // 그래프가 끝난 뒤
//
// 스레드: Counter와 Take는 렌더 lane 전용이고, Counter가 준 자리는 어느 스레드든 더한다.
class PassFailureStreak {
public:
    // pass가 실패를 더할 자리다(atomic). 이 프레임에 pass가 있었음을 적는다.
    uint32* Counter() noexcept {
        hasPass_ = true;
        return &count_;
    }

    // 앞의 Take 뒤에 실패한 횟수다. 앞에서도 실패했으면 다음에는 1부터 세므로 pass는 처음 오른
    // 것으로 보지 않는다. pass가 있었고 실패하지 않았으면 이어짐이 끝난다.
    uint32 Take() noexcept {
        const uint32 failures = platform::AtomicExchange(&count_, 0u) - (isFailing_ ? 1u : 0u);
        if (hasPass_) {
            isFailing_ = failures != 0;
        }

        hasPass_ = false;
        count_ = isFailing_ ? 1u : 0u;
        return failures;
    }

private:
    uint32 count_ = 0;
    bool isFailing_ = false;
    bool hasPass_ = false;
};

} // namespace rocks::render
