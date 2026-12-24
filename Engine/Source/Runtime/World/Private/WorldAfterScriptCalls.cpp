#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Platform/Fatal.h>
#include <World/World.h>
#include <World/WorldLog.h>

namespace rocks {

// --- 스크립트가 돌아온 뒤에 부르기(Docs/Design/EngineRuntime 7.4절 ERD206) ---

Result<bool> World::RunAfterScriptCall(AfterScriptCall run, void* context) noexcept {
    if (run == nullptr) {
        platform::Fatal("World::RunAfterScriptCall was called without a function");
    }

    if (!InScriptEntry()) {
        return Result<bool>::Success(false);
    }

    if (auto pushed = afterScriptCalls_.TryPushBack(AfterScriptCallRequest{run, context});
        !pushed) {
        return Result<bool>::Failure(pushed.Error());
    }

    return Result<bool>::Success(true);
}

void World::CancelAfterScriptCall(void* context) noexcept {
    usize kept = 0;
    for (usize index = 0; index < afterScriptCalls_.Size(); ++index) {
        const AfterScriptCallRequest request = afterScriptCalls_[index];
        if (request.context != context) {
            afterScriptCalls_[kept++] = request;
        }
    }

    // 줄이기는 할당하지 않는다.
    if (!afterScriptCalls_.TryRemoveAt(kept, afterScriptCalls_.Size() - kept)) {
        platform::Fatal("World could not cancel the requests that wait for a script to return");
    }
}

void World::RunAfterScriptCalls() noexcept {
    // 부른 함수가 스크립트를 부르면 그 진입의 끝도 여기로 온다. 새 요청은 바깥 루프가 이어서
    // 부른다.
    if (runningAfterScriptCalls_ || InScriptEntry() || afterScriptCalls_.IsEmpty()) {
        return;
    }

    runningAfterScriptCalls_ = true;
    for (uint32 count = 0; count < MaxAfterScriptCalls && !afterScriptCalls_.IsEmpty(); ++count) {
        // 먼저 빼고 부른다. 부르는 동안 더하거나 거두어도 된다.
        const AfterScriptCallRequest request = afterScriptCalls_[0];
        (void)afterScriptCalls_.TryRemoveAt(0);
        request.run(request.context);
    }

    runningAfterScriptCalls_ = false;
    if (afterScriptCalls_.IsEmpty()) {
        afterScriptCallsCarried_ = false;
        return;
    }

    if (!afterScriptCallsCarried_) {
        afterScriptCallsCarried_ = true;
        LogContextScope context("World", Name());
        Log::Warning(LogWorld,
                     "Work that waits for scripts to return kept adding more work; {Count} "
                     "requests are left after {Limit} calls and run at the next script return "
                     "({Code})",
                     afterScriptCalls_.Size(), MaxAfterScriptCalls, DiagAfterScriptCallsCarried);
    }
}

} // namespace rocks
