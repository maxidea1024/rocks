#include <Core/Function.h>
#include <Core/Move.h>
#include <MeshModelingTools/MeshToolCompute.h>
#include <MeshOperations/MeshOperationStop.h>
#include <Task/WorkerScheduler.h>

namespace rocks::editor {

// 계산 하나다. 작업 스레드가 쓰는 것은 작업이 끝날 때까지 여기 산다.
struct MeshToolCompute::Job {
    Job(Allocator& allocator, UniquePtr<MeshOperation>&& work, const DynamicMesh& source) noexcept
        : operation(Move(work)), input(source), mesh(allocator) {
    }

    bool IsFinished() const noexcept {
        auto status = handle.Status();
        return !status || status.Value().state == WorkerTaskState::Succeeded ||
               status.Value().state == WorkerTaskState::Failed ||
               status.Value().state == WorkerTaskState::Cancelled;
    }

    UniquePtr<MeshOperation> operation;
    const DynamicMesh& input;
    DynamicMesh mesh;
    WorkerTaskHandle handle;
};

namespace {

// 작업의 취소 요청을 계산에 보인다.
class TaskStop final : public MeshOperationStop {
public:
    explicit TaskStop(const WorkerTaskContext& context) noexcept : context_(context) {
    }

    bool IsRequested() const noexcept override {
        return context_.IsCancellationRequested();
    }

private:
    const WorkerTaskContext& context_;
};

} // namespace

MeshToolCompute::MeshToolCompute(Allocator& allocator) noexcept
    : allocator_(allocator), retired_(allocator) {
}

MeshToolCompute::~MeshToolCompute() noexcept {
    Stop();
}

Result<void> MeshToolCompute::Start(WorkerScheduler& scheduler,
                                    UniquePtr<MeshOperation>&& operation,
                                    const DynamicMesh& input) noexcept {
    if (operation == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Cancel();
    auto made = UniquePtr<Job>::TryMake(allocator_, allocator_, Move(operation), input);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Job* job = made.Value().Get();
    auto body = Function<void(WorkerTaskContext&)>::TryCreate(
        allocator_, [job](WorkerTaskContext& context) noexcept {
            const TaskStop stop(context);
            auto done = job->mesh.CopyFrom(job->input);
            if (done && !stop.IsRequested()) {
                done = job->operation->Run(job->mesh, stop);
            }

            if (!done) {
                context.Fail(done.Error());
            }
        });
    if (!body) {
        return Result<void>::Failure(body.Error());
    }

    auto submitted = scheduler.Submit(Move(body.Value()));
    if (!submitted) {
        return Result<void>::Failure(submitted.Error());
    }

    job->handle = Move(submitted.Value());
    current_ = Move(made.Value());
    return Result<void>::Success();
}

void MeshToolCompute::Cancel() noexcept {
    DropFinished();
    if (current_ == nullptr) {
        return;
    }

    (void)current_->handle.RequestCancel();
    if (!current_->IsFinished()) {
        // 보관할 자리가 없으면 여기서 기다린다. 도는 계산의 메시를 먼저 놓을 수는 없다.
        if (auto reserved = retired_.TryReserve(retired_.Size() + 1); reserved) {
            (void)retired_.TryPushBack(Move(current_));
        } else {
            (void)current_->handle.Wait();
        }
    }

    current_.Reset();
}

void MeshToolCompute::Stop() noexcept {
    Cancel();
    for (const UniquePtr<Job>& job : retired_) {
        (void)job->handle.Wait();
    }

    retired_.Clear();
}

MeshToolCompute::PollResult MeshToolCompute::Poll(DynamicMesh& result) noexcept {
    DropFinished();
    if (current_ == nullptr || !current_->IsFinished()) {
        return PollResult::None;
    }

    const UniquePtr<Job> job = Move(current_);
    auto status = job->handle.Status();
    if (!status || status.Value().state != WorkerTaskState::Succeeded) {
        // scheduler가 먼저 멈춰 취소된 것도 실패다.
        lastError_ = !status                                   ? status.Error()
                     : status.Value().error != ErrorCode::None ? status.Value().error
                                                               : ErrorCode::Cancelled;
        return PollResult::Failed;
    }

    result = Move(job->mesh);
    return PollResult::Ready;
}

void MeshToolCompute::DropFinished() noexcept {
    for (usize index = retired_.Size(); index > 0; --index) {
        if (retired_[index - 1]->IsFinished()) {
            (void)retired_.TryRemoveAt(index - 1, 1);
        }
    }
}

} // namespace rocks::editor
