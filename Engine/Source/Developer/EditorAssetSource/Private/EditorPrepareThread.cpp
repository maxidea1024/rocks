#include "EditorAssetSourceImpl.h"

#include <Core/Assert.h>
#include <Platform/Fatal.h>

// 준비 스레드다(Docs/Design/AssetSystem 22.4.2 3·5 — Thread 방식): 시작 단계(원천 패키지 집합·
// 원천 머리), 일 받기·하기·완료 알림, 멈춤(원천 패키지 집합을 이 스레드에서 파괴한다). 일 칸은
// 넘기기(posted)와 완료(done) 신호 사이에만 준비 스레드 것이다.
namespace rocks {

namespace {

// 준비 스레드 이름이다(OS 힌트).
inline constexpr const char* EditorPrepareThreadName = "EditorPrepare";

// 시작 실패 상태의 오류다. 옵션 검사 실패만 호출자 잘못이고, 그 밖(OS 거부)은 스레드·스택 자원
// 부족으로 본다(DedicatedLane과 같은 규칙 — 22.4.2 3).
ErrorCode EditorPrepareStartError(platform::ThreadStatus status) noexcept {
    return status == platform::ThreadStatus::InvalidArgument ? ErrorCode::InvalidArgument
                                                             : ErrorCode::OutOfMemory;
}

// 준비 스레드 본문이다: 시작 단계 결과를 알리고, 멈춤 요청까지 넘긴 일을 하나씩 하고 완료를
// 알린다. 멈춤이 오면 넘겼지만 시작하지 않은 일은 하지 않는다(파괴는 결과를 버린다).
void RunEditorPrepareThread(void* raw) noexcept {
    EditorAssetSource::Impl& impl = *static_cast<EditorAssetSource::Impl*>(raw);
    EditorPrepareWorker& worker = impl.worker;
    const Result<void> built = detail::BuildEditorSourceSet(impl);
    {
        platform::LockGuard lock(worker.gate);
        worker.threadId = platform::CurrentThreadId();
        worker.started = true;
        worker.startup = built ? ErrorCode::None : built.Error();
    }

    worker.changed.NotifyAll();
    for (;;) {
        bool stop = false;
        {
            platform::LockGuard lock(worker.gate);
            while (!worker.posted && !worker.stopping) {
                ROCKS_ASSERT(worker.changed.Wait(worker.gate) != platform::WaitResult::Failed);
            }

            stop = worker.stopping;
            worker.posted = false;
        }

        if (stop) {
            break;
        }

        detail::RunEditorJob(impl);
        {
            platform::LockGuard lock(worker.gate);
            worker.done = true;
        }

        worker.changed.NotifyAll();
    }

    // 원천 패키지 집합(과 그 Registry)은 만든 이 스레드에서 파괴한다(22.4.2 3).
    impl.packages.Reset();
}

} // namespace

EditorPrepareWorker::~EditorPrepareWorker() noexcept {
    if (!thread.IsJoinable()) {
        return;
    }

    {
        platform::LockGuard lock(gate);
        stopping = true;
    }

    changed.NotifyAll();
    if (thread.Join() != platform::ThreadStatus::Success) {
        platform::Fatal("EditorAssetSource could not join its preparation thread");
    }
}

namespace detail {

Result<void> StartEditorPrepareThread(EditorAssetSource::Impl& impl) noexcept {
    EditorPrepareWorker& worker = impl.worker;
    platform::ThreadOptions options;
    options.name = EditorPrepareThreadName;
    const EditorAssetSourceConfig& config = impl.config;
    const platform::ThreadStatus status =
        config.launch != nullptr ? config.launch(config.launchContext, worker.thread,
                                                 RunEditorPrepareThread, &impl, options)
                                 : worker.thread.Start(RunEditorPrepareThread, &impl, options);
    if (status != platform::ThreadStatus::Success || !worker.thread.IsJoinable()) {
        // launcher가 실패를 돌려주면서도 스레드를 시작했으면(계약 위반) 원천 상태 파괴가 멈춤을
        // 알리고 join한다(worker 파괴자).
        return Result<void>::Failure(status == platform::ThreadStatus::Success
                                         ? ErrorCode::OutOfMemory
                                         : EditorPrepareStartError(status));
    }

    platform::LockGuard lock(worker.gate);
    while (!worker.started) {
        ROCKS_ASSERT(worker.changed.Wait(worker.gate) != platform::WaitResult::Failed);
    }

    if (worker.startup != ErrorCode::None) {
        return Result<void>::Failure(worker.startup);
    }

    return Result<void>::Success();
}

void StartEditorJob(EditorAssetSource::Impl& impl) noexcept {
    if (!EditorPrepareThreaded(impl)) {
        RunEditorJob(impl);
        return;
    }

    EditorPrepareWorker& worker = impl.worker;
    {
        platform::LockGuard lock(worker.gate);
        worker.done = false;
        worker.posted = true;
    }

    worker.changed.NotifyAll();
}

bool EditorJobDone(EditorAssetSource::Impl& impl) noexcept {
    if (!EditorPrepareThreaded(impl)) {
        return true;
    }

    EditorPrepareWorker& worker = impl.worker;
    platform::LockGuard lock(worker.gate);
    return worker.done;
}

void WaitEditorJob(EditorAssetSource::Impl& impl) noexcept {
    if (!EditorPrepareThreaded(impl)) {
        return;
    }

    // 끝나지 않은 일을 기다린다: 표지를 세워 알리고 기다림 통계에 센다(22.4.2 9 AS5f4). 시계(설정 —
    // 바깥 코드)는 gate 밖에서 부른다. 기다리는 동안 준비 스레드만 표지를 바꾸므로 시각은 앞뒤로
    // 잰다.
    EditorPrepareWorker& worker = impl.worker;
    const uint64 waiting = EditorSourceNow(impl);
    {
        platform::LockGuard lock(worker.gate);
        if (worker.done) {
            return;
        }

        worker.gameWaiting = true;
        worker.changed.NotifyAll();
        while (!worker.done) {
            ROCKS_ASSERT(worker.changed.Wait(worker.gate) != platform::WaitResult::Failed);
        }

        worker.gameWaiting = false;
    }

    ++impl.totals.preparationWaits;
    impl.totals.preparationWaitNanoseconds += EditorSourceNow(impl) - waiting;
}

} // namespace detail

} // namespace rocks
