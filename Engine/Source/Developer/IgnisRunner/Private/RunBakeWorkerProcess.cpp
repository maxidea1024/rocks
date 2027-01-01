#include <IgnisRunner/RunBakeWorkerProcess.h>

#include <IgnisRunner/RunBake.h>
#include <Localization/Loc.h>
#include <Platform/Atomics.h>
#include <Progress/ProgressHub.h>

#include "WorkerPreviewLink.h"

namespace rocks::ignis {

namespace RunBakeWorkerProcess_cpp {

constexpr TextLiteral BakeTaskTitle = Loc("Ignis.Progress.Lightmaps", "Baking lightmaps");
constexpr uint32 MiBShift = 20;

// 최상위 진행 작업을 연다. 실패하면 빈 handle이다.
ProgressTaskHandle BeginTask() noexcept {
    const Text title = BakeTaskTitle;
    ProgressTaskDesc desc;
    desc.title = &title;
    desc.presentation = ProgressPresentation::Background;
    desc.cancel = ProgressCancel::UserCancellable;
    auto begun = ProgressHub::Get().Begin(desc);
    return begun ? static_cast<ProgressTaskHandle&&>(begun.Value()) : ProgressTaskHandle();
}

ProgressOutcome OutcomeOf(BakeWorkerExit exit) noexcept {
    switch (exit) {
    case BakeWorkerExit::Success:
        return ProgressOutcome::Succeeded;
    case BakeWorkerExit::Cancelled:
        return ProgressOutcome::Cancelled;
    case BakeWorkerExit::BadInput:
    case BakeWorkerExit::Failed:
    case BakeWorkerExit::Unsupported:
        break;
    }

    return ProgressOutcome::Failed;
}

} // namespace RunBakeWorkerProcess_cpp

BakeWorkerExit RunBakeWorkerProcess(const BakeWorkerArguments& arguments,
                                    Allocator& allocator) noexcept {
    using namespace RunBakeWorkerProcess_cpp;
    platform::Atomic<uint64> work{0};
    CommandProgressDesc progressDesc;
    progressDesc.workCounter = &work;
    // 수신 스레드가 부르므로 progress보다 오래 산다.
    WorkerPreviewLink preview(allocator);
    progressDesc.controlExtension = &WorkerPreviewLink::HandleCommand;
    progressDesc.controlExtensionContext = &preview;
    CommandProgress progress;
    preview.Connect(progress);
    // 진행을 보고하지 못하면 부모가 취소할 수도, 멈춘 것을 알 수도 없다.
    if (auto started = progress.Start(allocator, arguments.progress, progressDesc); !started) {
        return BakeWorkerExit::Failed;
    }

    BakeWorkerExit exit = BakeWorkerExit::Failed;
    {
        ProgressTaskHandle task = BeginTask();
        // 작업이 없으면 부모의 취소가 닿지 않는다. 진행 줄을 내지 않는 실행도 hub는 켜져 있다.
        if (!task.IsValid()) {
            return BakeWorkerExit::Failed;
        }

        BakeRunDesc desc;
        desc.scenePath = arguments.scenePath;
        desc.outDirectory = arguments.outDirectory;
        desc.backend = arguments.backend;
        desc.threads = arguments.threads;
        desc.memoryBudgetBytes = arguments.memoryBudgetMiB << MiBShift;
        desc.cancel = task.Token();
        desc.task = &task;
        desc.workCounter = &work;
        desc.preview = arguments.showsPreview ? &preview : nullptr;
        desc.hooks = arguments.hooks;
        exit = RunBake(desc, allocator);
        // 마지막 계수 줄을 end 줄보다 먼저 낸다.
        progress.Flush();
        (void)task.Finish(OutcomeOf(exit));
    }

    progress.Stop();
    return exit;
}

} // namespace rocks::ignis
