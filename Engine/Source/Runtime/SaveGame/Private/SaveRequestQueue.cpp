#include "SaveRequestQueue.h"

#include <Core/Function.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>

namespace rocks {

SaveRequestQueue::SaveRequestQueue(Allocator& allocator, SaveSlotStore& store) noexcept
    : allocator_(allocator), store_(store), lane_(allocator), pending_(allocator) {
}

SaveRequestQueue::~SaveRequestQueue() {
    if (open_) {
        platform::Fatal("SaveRequestQueue destroyed before Close");
    }
}

Result<void> SaveRequestQueue::Start(DedicatedLaneLauncher launch, void* context) noexcept {
    DedicatedLaneConfig config;
    config.lane = TaskLane::Io;
    config.thread.name = "SaveGame";
    config.launch = launch;
    config.launchContext = context;
    if (auto started = lane_.Start(config); !started) {
        return started;
    }

    open_ = true;
    return Result<void>::Success();
}

Result<void> SaveRequestQueue::Submit(SharedPtr<SaveRequest> request) noexcept {
    if (!open_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    // 줄에 먼저 넣는다. IO 스레드가 쓰는 동안 pending_이 요청을 붙잡으므로 작업은 주소만 가진다.
    SaveRequest* target = request.Get();
    if (auto pushed = pending_.TryPushBack(Move(request)); !pushed) {
        return pushed;
    }

    auto task = Function<void()>::TryCreate(
        allocator_, [target, store = &store_]() noexcept { target->Execute(*store); });
    Result<void> posted =
        task ? lane_.Post(Move(task.Value())) : Result<void>::Failure(task.Error());
    if (!posted) {
        static_cast<void>(pending_.TryRemoveAt(pending_.Size() - 1));
    }

    return posted;
}

void SaveRequestQueue::DeliverFinished() noexcept {
    if (delivering_) {
        return;
    }

    delivering_ = true;
    // 줄은 순서대로 끝나므로 앞에서부터 끝난 만큼이다.
    usize ready = 0;
    while (ready < pending_.Size() && pending_[ready]->IsFinished()) {
        ++ready;
    }

    for (; ready > 0; --ready) {
        // 콜백이 새 요청을 세울 수 있으므로 줄에서 뺀 뒤 전한다.
        const SharedPtr<SaveRequest> request = Move(pending_[0]);
        static_cast<void>(pending_.TryRemoveAt(0));
        request->Deliver();
    }

    delivering_ = false;
}

void SaveRequestQueue::CancelLoadsInto(const ObjectRegistry& registry) noexcept {
    // 콜백이 새 요청을 세우면 pending_이 다시 할당될 수 있어 번호로 돌고 요청을 붙잡는다. IO
    // 스레드가 아직 쓰는 중일 수 있으므로 줄에서 빼지 않는다.
    const usize count = pending_.Size();
    for (usize index = 0; index < count && index < pending_.Size(); ++index) {
        const SharedPtr<SaveRequest> request = pending_[index];
        if (!request->IsDelivered() && request->CreatesIn(registry)) {
            request->Cancel();
        }
    }
}

Result<void> SaveRequestQueue::Flush() noexcept {
    return open_ ? lane_.Flush() : Result<void>::Failure(ErrorCode::ShuttingDown);
}

Result<void> SaveRequestQueue::Close() noexcept {
    if (!open_) {
        return Result<void>::Success();
    }

    open_ = false;
    for (usize index = 0; index < pending_.Size(); ++index) {
        pending_[index]->CancelIfOptional();
    }

    // 남은 작업을 모두 실행한 뒤 스레드를 끝낸다.
    const Result<void> stopped = lane_.Shutdown();
    if (!stopped) {
        platform::Fatal("The save thread could not be stopped");
    }

    DeliverFinished();
    return stopped;
}

} // namespace rocks
