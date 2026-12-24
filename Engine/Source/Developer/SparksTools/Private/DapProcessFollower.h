#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <SparksTools/DebugAdapter.h>

#include "DapFollowedProcesses.h"

// allProcesses로 붙은 동안 새 process를 찾는 스레드다(Docs/Design/SparksDebugger.ko.md 6.4절
// DB-D17). 답하지 않는 process를 기다리는 동안에도 어댑터는 요청에 답한다.
namespace rocks::sparks::tools::detail {

class DapProcessFollower final {
public:
    // 할 일이 생겼거나 찾기가 실패했을 때 찾는 스레드에서 불린다. Take로 꺼낸다.
    using Notify = void (*)(void* context) noexcept;

    // processes와 context는 이 객체보다 오래 산다. 도는 동안 processes를 다른 곳에서 쓰지 않는다.
    DapProcessFollower(Allocator& allocator, DebugProcessList& processes, Notify notify,
                       void* context) noexcept
        : allocator_(allocator), processes_(processes), notify_(notify), context_(context),
          followed_(allocator), steps_(allocator) {
    }

    // 스레드를 끝낸다. 목록을 만드는 중이면 그것까지 기다린다.
    ~DapProcessFollower() noexcept;
    DapProcessFollower(const DapProcessFollower&) = delete;
    DapProcessFollower& operator=(const DapProcessFollower&) = delete;

    // 바로 한 번, 그 뒤로 1초마다 목록을 본다. own은 이미 붙은 process다. 한 번만 부른다. 실패:
    // OutOfMemory, 스레드를 만들지 못하면 DependencyFailed.
    Result<void> Start(uint32 own) noexcept;

    // 지금까지 정한 일을 steps로 옮긴다(이전 내용은 지운다). 실패: 찾기가 실패해 끝난 까닭. 한 번만
    // 알린다.
    Result<void> Take(Array<DapFollowStep>& steps) noexcept;

private:
    static void Run(void* context) noexcept;
    Result<void> Look() noexcept;

    Allocator& allocator_;
    DebugProcessList& processes_;
    Notify notify_;
    void* context_;
    platform::Thread thread_;
    platform::ManualResetEvent stop_;

    DapFollowedProcesses followed_; // 찾는 스레드의 것이다(시작하기 전에는 부르는 쪽)

    platform::Mutex mutex_;
    Array<DapFollowStep> steps_; // mutex_
    bool failed_ = false;        // mutex_
    ErrorCode failure_{};        // mutex_
};

} // namespace rocks::sparks::tools::detail
