#include <MeshTools/Collision/ConvexDecomposition.h>

#include <Base/NumericLimits.h>
#include <Core/Function.h>
#include <Core/Math/MathUtility.h>
#include <MeshTools/Collision/CollisionHull.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>
#include <RocksConvexDecomposition.h>

namespace rocks {

namespace detail {

// 화면과 worker가 함께 갖는 것이다. worker는 입력을 읽고 결과를 쓴다. 화면은 작업이 끝난 것을 본
// 뒤에만 결과를 읽는다.
struct ConvexDecompositionJob {
    explicit ConvexDecompositionJob(Allocator& allocator) noexcept
        : positions(allocator), triangles(allocator), hulls(allocator) {
    }

    Array<Vec3> positions;
    Vec3d scale = Vec3d::One();
    Array<uint32> triangles;
    ConvexDecompositionSettings settings;
    CancelSource cancel;
    // 0에서 1까지인 float의 bit다.
    platform::Atomic<uint32> progress;
    Array<ConvexGeometry> hulls;
    bool made = false;
    ErrorCode error = ErrorCode::None;
};

} // namespace detail

namespace convex_decomposition_file {

namespace {

// 이보다 작은 메시는 나누지 않는다(cm — UE ConvexDecompTool.cpp).
constexpr double MinLongestSide = 1.0;
constexpr double MinShortestSide = 0.1;
constexpr usize PointsPerTriangle = 3;
constexpr uint32 UnusedPoint = NumericLimits<uint32>::Max();
constexpr double PercentToFraction = 0.01;
// 이보다 납작한 메시는 얇은 축을 늘려 나누고 결과를 되돌린다(가장 긴 변에 대한 비). V-HACD는 가장
// 긴 변에 맞춘 허용치로 hull을 만들어, 그대로 두면 얇은 쪽을 부피가 없는 것으로 본다. 늘려도 볼록한
// 것은 볼록하고 부피의 비도 그대로다.
constexpr double MinSideRatio = 0.02;

// 삼각형이 쓰는 점만 모은 입력이다(배율을 곱한 값).
struct UsedPoints {
    explicit UsedPoints(Allocator& allocator) noexcept
        : remap(allocator), positions(allocator), triangles(allocator) {
    }

    // 원래 번호에서 positions의 번호로 간다.
    Array<uint32> remap;
    Array<Vec3d> positions;
    Array<uint32> triangles;
    Vec3d low;
    Vec3d high;
};

Result<void> CollectPoints(const CollisionFitPoints& points, Span<const uint32> triangles,
                           UsedPoints& used) noexcept {
    if (auto reserved = used.remap.TryReserve(points.positions.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < points.positions.Size(); ++index) {
        (void)used.remap.TryPushBack(UnusedPoint);
    }

    if (auto reserved = used.triangles.TryReserve(triangles.Size()); !reserved) {
        return reserved;
    }

    for (const uint32 index : triangles) {
        if (index >= points.positions.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (used.remap[index] == UnusedPoint) {
            const Vec3d position = Vec3d(points.positions[index]) * points.scale;
            if (!position.IsFinite()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            const bool first = used.positions.IsEmpty();
            used.low = first ? position : ComponentMin(used.low, position);
            used.high = first ? position : ComponentMax(used.high, position);
            used.remap[index] = static_cast<uint32>(used.positions.Size());
            if (auto pushed = used.positions.TryPushBack(position); !pushed) {
                return pushed;
            }
        }

        (void)used.triangles.TryPushBack(used.remap[index]);
    }

    return Result<void>::Success();
}

bool IsLargeEnough(const Vec3d& size) noexcept {
    return math::Max(size.x, math::Max(size.y, size.z)) >= MinLongestSide &&
           math::Min(size.x, math::Min(size.y, size.z)) >= MinShortestSide;
}

// 나누는 동안 축마다 곱하는 값이다. 두꺼운 축은 1이다.
Vec3d StretchOf(const Vec3d& size) noexcept {
    const double thickness = math::Max(size.x, math::Max(size.y, size.z)) * MinSideRatio;
    return Vec3d(math::Max(1.0, thickness / size.x), math::Max(1.0, thickness / size.y),
                 math::Max(1.0, thickness / size.z));
}

// 진행과 취소를 잇고 결과를 모은다. 부피가 없는 hull은 버린다.
class HullCollector final : public rocks_vhacd::Listener {
public:
    HullCollector(const ConvexDecompositionControl& control, const Vec3d& stretch,
                  Array<ConvexGeometry>& hulls) noexcept
        : control_(control), stretch_(stretch), hulls_(hulls) {
    }

    bool OnProgress(double percent) noexcept override {
        if (control_.progress != nullptr) {
            control_.progress(control_.context, static_cast<float>(percent * PercentToFraction));
        }

        return !control_.cancel.IsCancellationRequested();
    }

    void OnHull(const double* points, uint32_t pointCount) noexcept override {
        if (error_ == ErrorCode::None) {
            error_ = AddHull(points, pointCount);
        }
    }

    ErrorCode Error() const noexcept {
        return error_;
    }

private:
    ErrorCode AddHull(const double* points, uint32_t pointCount) noexcept {
        ConvexGeometry hull(hulls_.GetAllocator());
        if (auto reserved = hull.vertices.TryReserve(pointCount); !reserved) {
            return reserved.Error();
        }

        for (uint32_t index = 0; index < pointCount; ++index) {
            const double* point = points + static_cast<usize>(index) * 3;
            (void)hull.vertices.TryPushBack(
                Vec3d(point[0] / stretch_.x, point[1] / stretch_.y, point[2] / stretch_.z));
        }

        const Result<bool> completed = CompleteCollisionHull(hull);
        if (!completed) {
            return completed.Error();
        }

        if (completed.Value()) {
            if (auto pushed = hulls_.TryPushBack(Move(hull)); !pushed) {
                return pushed.Error();
            }
        }

        return ErrorCode::None;
    }

    const ConvexDecompositionControl& control_;
    Vec3d stretch_;
    Array<ConvexGeometry>& hulls_;
    ErrorCode error_ = ErrorCode::None;
};

ErrorCode ErrorOf(rocks_vhacd::Outcome outcome) noexcept {
    switch (outcome) {
    case rocks_vhacd::Outcome::Complete:
        return ErrorCode::None;
    case rocks_vhacd::Outcome::Canceled:
        return ErrorCode::Cancelled;
    case rocks_vhacd::Outcome::OutOfMemory:
        return ErrorCode::OutOfMemory;
    case rocks_vhacd::Outcome::Failed:
        break;
    }

    return ErrorCode::DependencyFailed;
}

struct JobProgress {
    detail::ConvexDecompositionJob& job;
    const WorkerTaskContext& task;

    // 진행을 알리고, scheduler가 취소하며 닫히면 작업도 취소한다. 라이브러리는 통지 바로 뒤에
    // 취소를 본다.
    static void Report(void* context, float fraction) noexcept {
        const auto& self = *static_cast<JobProgress*>(context);
        self.job.progress.Store<platform::MemoryOrder::Relaxed>(
            platform::BitCast<uint32>(fraction));
        if (self.task.IsCancellationRequested()) {
            self.job.cancel.Cancel();
        }
    }
};

// worker에서 도는 몸체다.
void RunJob(detail::ConvexDecompositionJob& job, const WorkerTaskContext& task) noexcept {
    JobProgress progress{job, task};
    const ConvexDecompositionControl control{
        .cancel = job.cancel.Token(), .progress = &JobProgress::Report, .context = &progress};
    const Result<bool> made =
        DecomposeConvex({.positions = job.positions.View(), .scale = job.scale},
                        job.triangles.View(), job.settings, control, job.hulls);
    job.made = made && made.Value();
    job.error = made ? ErrorCode::None : made.Error();
}

bool IsTerminal(const WorkerTaskStatus& status) noexcept {
    return status.state == WorkerTaskState::Succeeded || status.state == WorkerTaskState::Failed ||
           status.state == WorkerTaskState::Cancelled;
}

} // namespace

} // namespace convex_decomposition_file

using namespace convex_decomposition_file;

Result<bool> DecomposeConvex(const CollisionFitPoints& points, Span<const uint32> triangles,
                             const ConvexDecompositionSettings& settings,
                             const ConvexDecompositionControl& control,
                             Array<ConvexGeometry>& hulls) noexcept {
    hulls.Clear();
    if (triangles.Size() % PointsPerTriangle != 0 ||
        triangles.Size() / PointsPerTriangle > NumericLimits<uint32>::Max()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    UsedPoints used(hulls.GetAllocator());
    if (auto collected = CollectPoints(points, triangles, used); !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    if (auto checked = control.cancel.CheckCancelled(); !checked) {
        return Result<bool>::Failure(checked.Error());
    }

    if (used.positions.IsEmpty() || !IsLargeEnough(used.high - used.low)) {
        return Result<bool>::Success(false);
    }

    const Vec3d stretch = StretchOf(used.high - used.low);
    for (Vec3d& position : used.positions) {
        position = position * stretch;
    }

    static_assert(sizeof(Vec3d) == 3 * sizeof(double));
    const rocks_vhacd::Input input{
        .points = &used.positions[0].x,
        .pointCount = static_cast<uint32_t>(used.positions.Size()),
        .triangles = used.triangles.Data(),
        .triangleCount = static_cast<uint32_t>(used.triangles.Size() / PointsPerTriangle),
        .maxHulls = math::Clamp(settings.hullCount, MinConvexHullCount, MaxConvexHullCount),
        .maxPointsPerHull =
            math::Clamp(settings.maxHullVertices, MinConvexHullVertices, MaxConvexHullVertices),
        .voxels =
            math::Clamp(settings.hullPrecision, MinConvexHullPrecision, MaxConvexHullPrecision)};
    HullCollector collector(control, stretch, hulls);
    ErrorCode error = ErrorOf(rocks_vhacd::Decompose(input, collector));
    if (error == ErrorCode::None) {
        error = collector.Error();
    }

    if (error != ErrorCode::None) {
        hulls.Clear();
        return Result<bool>::Failure(error);
    }

    return Result<bool>::Success(!hulls.IsEmpty());
}

ConvexDecompositionRun::ConvexDecompositionRun(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

ConvexDecompositionRun::~ConvexDecompositionRun() {
    Cancel();
}

Result<void> ConvexDecompositionRun::Start(WorkerScheduler& scheduler,
                                           const CollisionFitPoints& points,
                                           Span<const uint32> triangles,
                                           const ConvexDecompositionSettings& settings) noexcept {
    Cancel();
    auto made = SharedPtr<detail::ConvexDecompositionJob>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    SharedPtr<detail::ConvexDecompositionJob>& job = made.Value();
    auto cancel = CancelSource::Create(allocator_);
    if (!cancel) {
        return Result<void>::Failure(cancel.Error());
    }

    if (auto copied = job->positions.TryAppend(points.positions); !copied) {
        return copied;
    }

    if (auto copied = job->triangles.TryAppend(triangles); !copied) {
        return copied;
    }

    job->cancel = Move(cancel.Value());
    job->scale = points.scale;
    job->settings = settings;
    auto body = Function<void(WorkerTaskContext&)>::TryCreate(
        allocator_, [job](WorkerTaskContext& task) noexcept { RunJob(*job, task); });
    if (!body) {
        return Result<void>::Failure(body.Error());
    }

    auto task = scheduler.Submit(Move(body.Value()));
    if (!task) {
        return Result<void>::Failure(task.Error());
    }

    job_ = Move(job);
    task_ = Move(task.Value());
    return Result<void>::Success();
}

void ConvexDecompositionRun::Cancel() noexcept {
    if (job_) {
        job_->cancel.Cancel();
        // 아직 시작하지 않았으면 자리를 바로 돌려준다.
        (void)task_.TryRevoke();
    }

    job_.Reset();
    task_.Reset();
}

bool ConvexDecompositionRun::IsRunning() const noexcept {
    return job_ && !HasResult();
}

bool ConvexDecompositionRun::HasResult() const noexcept {
    if (!job_) {
        return false;
    }

    const Result<WorkerTaskStatus> status = task_.Status();
    return !status || IsTerminal(status.Value());
}

float ConvexDecompositionRun::Progress() const noexcept {
    return job_ ? platform::BitCast<float>(job_->progress.Load<platform::MemoryOrder::Relaxed>())
                : 0.0f;
}

Result<bool> ConvexDecompositionRun::TakeResult(Array<ConvexGeometry>& hulls) noexcept {
    if (!HasResult()) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    hulls.Clear();
    const SharedPtr<detail::ConvexDecompositionJob> job = Move(job_);
    const Result<WorkerTaskStatus> status = task_.Status();
    job_.Reset();
    task_.Reset();
    if (!status || status.Value().state != WorkerTaskState::Succeeded) {
        // scheduler가 취소하며 닫혔다(몸체가 돌지 않았거나 도는 중에 멈췄다).
        return Result<bool>::Failure(ErrorCode::Cancelled);
    }

    if (job->error != ErrorCode::None) {
        return Result<bool>::Failure(job->error);
    }

    hulls = Move(job->hulls);
    return Result<bool>::Success(job->made);
}

} // namespace rocks
