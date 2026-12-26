// 절차 메시의 비동기 충돌이다(Docs/Design/DynamicMesh 4.6절).
#include "ProceduralMeshCookSubsystem.h"

#include "ProceduralMeshAllocator.h"
#include "ProceduralMeshLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Function.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Physics/PhysicsShapePrepare.h>
#include <Physics/WorldPhysicsSettings.h>
#include <ProceduralMesh/ProceduralMeshComponent.generated.h>
#include <ProceduralMesh/ProceduralMeshComponent.h>

namespace rocks {
namespace {

using detail::ProceduralMeshCookJob;

// 작업 스레드 하나에 쌓아 두는 작업 수다. 스케줄러는 World의 다른 일(GC, navmesh)도 하므로 가득
// 채우지 않는다.
constexpr usize MaxCooksPerWorker = 4;

const detail::ProceduralMeshCookTestHooks* cookTestHooks = nullptr;

void RunCook(ProceduralMeshCookJob& job, const WorkerTaskContext& context) noexcept {
    if (job.hooks.beforeCook != nullptr) {
        job.hooks.beforeCook(job.hooks.context);
    }
    if (job.hooks.failCook != ErrorCode::None) {
        job.error = job.hooks.failCook;
        return;
    }

    for (BodyShapeElement& element : job.shape->elements) {
        if (context.IsCancellationRequested()) {
            return;
        }
        if (auto prepared = PrepareBodyShape(element, job.scale, job.settings); !prepared) {
            job.error = prepared.Error();
            return;
        }
    }

    job.error = ErrorCode::None;
}

// 끝난 작업이면 아무 일도 없다.
void StopJob(const ProceduralMeshCookJob& job) noexcept {
    (void)job.task.RequestCancel();
    (void)job.task.TryRevoke();
}

bool IsFinished(const WorkerTaskHandle& task) noexcept {
    const auto status = task.Status();
    if (!status) {
        return true;
    }

    const WorkerTaskState state = status.Value().state;
    return state == WorkerTaskState::Succeeded || state == WorkerTaskState::Failed ||
           state == WorkerTaskState::Cancelled;
}

} // namespace

void detail::SetCookHooksForTesting(const ProceduralMeshCookTestHooks* hooks) noexcept {
    cookTestHooks = hooks;
}

WorldSubsystemType ProceduralMeshCookSubsystem::Type() noexcept {
    auto type = MakeSubsystemType<WorldSubsystem, ProceduralMeshCookSubsystem>(
        "ProceduralMeshCookSubsystem");
    type.shouldCreate = &WorldSubsystemGameOnly;
    return type;
}

ProceduralMeshCookSubsystem::ProceduralMeshCookSubsystem() noexcept
    : queued_(detail::ProceduralMeshAllocator()), jobs_(detail::ProceduralMeshAllocator()) {
}

Result<void> ProceduralMeshCookSubsystem::Initialize(World& world) noexcept {
    scheduler_ = world.GcScheduler();
    // 물리 장면은 만들어질 때의 설정을 끝까지 쓴다. 도중에 설정을 바꿔도 미리 만든 형상이 맞게
    // 한다.
    settings_ = WorldPhysicsSettings(world);
    return Result<void>::Success();
}

void ProceduralMeshCookSubsystem::Deinitialize(World&) noexcept {
    // 하나를 기다리는 동안 다음 것이 시작하지 않게 모두 취소한 뒤에 기다린다.
    for (const UniquePtr<ProceduralMeshCookJob>& job : jobs_) {
        StopJob(*job);
    }
    for (const UniquePtr<ProceduralMeshCookJob>& job : jobs_) {
        (void)job->task.Wait();
    }

    jobs_.Clear();
    queued_.Clear();
    scheduler_ = nullptr;
}

Result<void> ProceduralMeshCookSubsystem::Queue(ObjectHandle component) noexcept {
    return queued_.TryPushBack(component);
}

void ProceduralMeshCookSubsystem::Cancel(ObjectHandle component, uint32 ticket) noexcept {
    for (const UniquePtr<ProceduralMeshCookJob>& job : jobs_) {
        // 결과를 적용하는 중인 자리는 비어 있다.
        if (job && job->component == component && job->ticket == ticket) {
            StopJob(*job);
        }
    }
}

void ProceduralMeshCookSubsystem::OnTick(World& world, const TickContext&) noexcept {
    ApplyFinished(world);
    SubmitQueued(world);
}

void ProceduralMeshCookSubsystem::ApplyFinished(World& world) noexcept {
    usize kept = 0;
    for (usize index = 0; index < jobs_.Size(); ++index) {
        if (!IsFinished(jobs_[index]->task)) {
            if (kept != index) {
                jobs_[kept] = Move(jobs_[index]);
            }

            ++kept;
            continue;
        }

        const UniquePtr<ProceduralMeshCookJob> job = Move(jobs_[index]);
        // 그사이에 사라진 컴포넌트의 결과는 버린다.
        (void)world.With<ProceduralMeshComponent>(
            job->component, [&](ProceduralMeshComponent& mesh) noexcept {
                mesh.FinishCook(job->ticket, job->error, Move(job->shape));
            });
    }

    (void)jobs_.TryResize(kept);
}

void ProceduralMeshCookSubsystem::SubmitQueued(World& world) noexcept {
    if (queued_.IsEmpty() || scheduler_ == nullptr) {
        return;
    }

    const auto workers = static_cast<usize>(math::Max(scheduler_->Stats().workerCount, 1u));
    usize taken = 0;
    // 바로 만드는 동안 난 이벤트가 queued_ 끝에 더할 수 있다.
    while (taken < queued_.Size() && jobs_.Size() < workers * MaxCooksPerWorker) {
        bool full = false;
        (void)world.With<ProceduralMeshComponent>(
            queued_[taken], [&](ProceduralMeshComponent& mesh) noexcept {
                if (!mesh.WaitsForCook()) {
                    return;
                }

                const Result<void> submitted = Submit(mesh);
                if (submitted) {
                    submitFailureReported_ = false;
                    return;
                }
                // 스케줄러가 가득 찼다. 다음 갱신에 다시 보낸다.
                if (submitted.Error() == ErrorCode::CapacityExceeded) {
                    full = true;
                    return;
                }

                if (!submitFailureReported_) {
                    submitFailureReported_ = true;
                    LogContextScope context("World", world.Name());
                    Log::Warning(LogProceduralMesh,
                                 "Procedural mesh collision could not be sent to a worker thread "
                                 "({Error}); building it on the game thread",
                                 ErrorCodeName(submitted.Error()));
                }

                mesh.BuildCollisionNow();
            });
        if (full) {
            break;
        }

        ++taken;
    }

    (void)queued_.TryRemoveAt(0, taken);
}

Result<void> ProceduralMeshCookSubsystem::Submit(ProceduralMeshComponent& mesh) noexcept {
    Allocator& allocator = detail::ProceduralMeshAllocator();
    // 보낸 작업을 잃지 않게 자리를 먼저 잡는다.
    if (auto reserved = jobs_.TryEnsureCapacity(jobs_.Size() + 1); !reserved) {
        return reserved;
    }

    auto made = UniquePtr<ProceduralMeshCookJob>::TryMake(allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    ProceduralMeshCookJob& job = *made.Value();
    if (cookTestHooks != nullptr) {
        job.hooks = *cookTestHooks;
        if (job.hooks.failSubmit != ErrorCode::None) {
            return Result<void>::Failure(job.hooks.failSubmit);
        }
    }

    auto shape = mesh.MakeCollisionShape(allocator);
    if (!shape) {
        return Result<void>::Failure(shape.Error());
    }

    job.component = mesh.Handle();
    job.shape = Move(shape.Value());
    job.scale = mesh.WorldScale3D();
    job.settings = settings_;
    ProceduralMeshCookJob* const running = &job;
    auto body = Function<void(WorkerTaskContext&)>::TryCreate(
        allocator, [running](WorkerTaskContext& context) noexcept { RunCook(*running, context); });
    if (!body) {
        return Result<void>::Failure(body.Error());
    }

    // 작업은 ticket을 읽지 않는다. 보낸 뒤에 적어도 된다.
    auto task = scheduler_->Submit(Move(body.Value()));
    if (!task) {
        return Result<void>::Failure(task.Error());
    }

    job.task = Move(task.Value());
    job.ticket = mesh.StartCook();
    // 자리를 앞에서 잡았으므로 실패하지 않는다.
    (void)jobs_.TryPushBack(Move(made.Value()));
    return Result<void>::Success();
}

} // namespace rocks
