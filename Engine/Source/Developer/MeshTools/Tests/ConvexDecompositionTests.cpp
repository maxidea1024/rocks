#include <Base/InitializerList.h>
#include <Core/CancelToken.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <MeshTools/Collision/ConvexDecomposition.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/PlatformMath.h>
#include <Platform/Thread.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <TestSupport/TestGate.h>

// convex로 나누기 시험이다(Docs/Design/MeshEditor 16.3절 MX8b).
using namespace rocks;
namespace convex_decomposition_tests_file {

namespace {

// 시험은 가장 낮은 정밀도로 빨리 돈다.
constexpr ConvexDecompositionSettings QuickSettings{
    .hullCount = 4, .maxHullVertices = 16, .hullPrecision = MinConvexHullPrecision};
// voxel 한 칸쯤의 어긋남이다(한 변 100에 약 31칸).
constexpr double VoxelTolerance = 5.0;

struct TestMesh {
    explicit TestMesh(Allocator& allocator) noexcept : positions(allocator), triangles(allocator) {
    }

    CollisionFitPoints Points() const noexcept {
        return {.positions = positions.View()};
    }

    Array<Vec3> positions;
    Array<uint32> triangles;
};

// 닫힌 상자를 더한다. 비트 0·1·2가 X·Y·Z의 + 쪽이다.
bool AddBox(TestMesh& mesh, const Vec3& low, const Vec3& high) noexcept {
    constexpr uint32 Faces[] = {1, 7, 3, 1, 5, 7, 0, 2, 6, 0, 6, 4, 2, 3, 7, 2, 7, 6,
                                0, 5, 1, 0, 4, 5, 4, 7, 5, 4, 6, 7, 0, 1, 3, 0, 3, 2};
    const auto first = static_cast<uint32>(mesh.positions.Size());
    bool added = true;
    for (uint32 corner = 0; corner < 8; ++corner) {
        added = added && mesh.positions.TryPushBack(Vec3((corner & 1u) != 0 ? high.x : low.x,
                                                         (corner & 2u) != 0 ? high.y : low.y,
                                                         (corner & 4u) != 0 ? high.z : low.z));
    }

    for (const uint32 corner : Faces) {
        added = added && mesh.triangles.TryPushBack(first + corner);
    }

    return added;
}

double VolumeOf(const ConvexGeometry& hull) noexcept {
    double volume = 0.0;
    for (usize corner = 0; corner + 2 < hull.indices.Size(); corner += 3) {
        volume -= Dot(hull.vertices[hull.indices[corner]],
                      Cross(hull.vertices[hull.indices[corner + 1]],
                            hull.vertices[hull.indices[corner + 2]])) /
                  6.0;
    }

    return volume;
}

// point가 hull에서 tolerance보다 안쪽인지다.
bool IsInside(const ConvexGeometry& hull, const Vec3d& point, double tolerance) noexcept {
    for (usize corner = 0; corner + 2 < hull.indices.Size(); corner += 3) {
        const Vec3d& a = hull.vertices[hull.indices[corner]];
        const Vec3d outward = Cross(hull.vertices[hull.indices[corner + 2]] - a,
                                    hull.vertices[hull.indices[corner + 1]] - a);
        const double length = outward.Length();
        if (length > 0.0 && Dot(outward, point - a) / length > -tolerance) {
            return false;
        }
    }

    return true;
}

bool AnyInside(Span<const ConvexGeometry> hulls, const Vec3d& point, double tolerance) noexcept {
    for (const ConvexGeometry& hull : hulls) {
        if (IsInside(hull, point, tolerance)) {
            return true;
        }
    }

    return false;
}

bool AreValid(Span<const ConvexGeometry> hulls, uint32 maxVertices) noexcept {
    for (const ConvexGeometry& hull : hulls) {
        if (!ValidateConvexGeometry(hull) || hull.indices.IsEmpty() ||
            hull.vertices.Size() > maxVertices || VolumeOf(hull) <= 0.0) {
            return false;
        }
    }

    return true;
}

bool SameHulls(Span<const ConvexGeometry> a, Span<const ConvexGeometry> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize hull = 0; hull < a.Size(); ++hull) {
        if (a[hull].vertices.Size() != b[hull].vertices.Size()) {
            return false;
        }

        for (usize index = 0; index < a[hull].vertices.Size(); ++index) {
            if (a[hull].vertices[index] != b[hull].vertices[index]) {
                return false;
            }
        }
    }

    return true;
}

// L자 기둥이다: X로 100, Z로 100인 두 다리의 두께가 20이다. 안쪽 모서리(X 60, Z 60)는 비었다.
bool AddLShape(TestMesh& mesh) noexcept {
    return AddBox(mesh, Vec3(0.0f, 0.0f, 0.0f), Vec3(100.0f, 40.0f, 20.0f)) &&
           AddBox(mesh, Vec3(0.0f, 0.0f, 20.0f), Vec3(20.0f, 40.0f, 100.0f));
}

struct ProgressLog {
    // cancelAt번째 통지에서 source를 취소한다.
    CancelSource* source = nullptr;
    uint32 cancelAt = 1;
    float last = 0.0f;
    uint32 calls = 0;
    bool ordered = true;

    static void Record(void* context, float fraction) noexcept {
        auto& log = *static_cast<ProgressLog*>(context);
        log.ordered = log.ordered && fraction >= log.last && fraction <= 1.0f;
        log.last = fraction;
        ++log.calls;
        if (log.source != nullptr && log.calls == log.cancelAt) {
            log.source->Cancel();
        }
    }
};

// worker의 첫 할당에서 hook을 부르고 worker가 한 할당을 센다. 작업이 도는 중인 때를 정한다.
class WorkerHookAllocator final : public Allocator {
public:
    WorkerHookAllocator(Allocator& backing, void (*hook)(void*) noexcept, void* context) noexcept
        : backing_(backing), hook_(hook), context_(context), owner_(platform::CurrentThreadId()) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        if (platform::CurrentThreadId() != owner_ &&
            workerAllocations_.FetchAdd<platform::MemoryOrder::AcquireRelease>(1) == 0 &&
            hook_ != nullptr) {
            hook_(context_);
        }

        return backing_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return backing_.Deallocate(address);
    }

    uint32 WorkerAllocations() const noexcept {
        return workerAllocations_.Load<platform::MemoryOrder::Acquire>();
    }

private:
    Allocator& backing_;
    void (*hook_)(void*) noexcept;
    void* context_;
    uint64 owner_;
    platform::Atomic<uint32> workerAllocations_;
};

} // namespace

// 상자는 convex 하나이고 메시의 자리와 크기에 맞는다. 배율과 음수 축도 따라간다.
TEST(ConvexDecomposition_Box) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    REQUIRE(AddBox(mesh, Vec3(10.0f, 20.0f, 30.0f), Vec3(110.0f, 80.0f, 70.0f)));
    Array<ConvexGeometry> hulls(allocator);
    ProgressLog log;
    auto made = DecomposeConvex(mesh.Points(), mesh.triangles.View(), QuickSettings,
                                {.progress = &ProgressLog::Record, .context = &log}, hulls);
    REQUIRE(made && made.Value());
    REQUIRE(hulls.Size() == 1);
    CHECK(AreValid(hulls.View(), QuickSettings.maxHullVertices));
    CHECK(math::Abs(VolumeOf(hulls[0]) - 240000.0) < 240000.0 * 0.05);
    CHECK(IsInside(hulls[0], Vec3d(105.0, 75.0, 65.0), 0.0));
    CHECK(!IsInside(hulls[0], Vec3d(116.0, 50.0, 50.0), 0.0));
    CHECK(log.calls > 0 && log.ordered);

    made = DecomposeConvex({.positions = mesh.positions.View(), .scale = Vec3d(2.0, -1.0, 1.0)},
                           mesh.triangles.View(), QuickSettings, {}, hulls);
    REQUIRE(made && made.Value() && hulls.Size() == 1);
    CHECK(math::Abs(VolumeOf(hulls[0]) - 480000.0) < 480000.0 * 0.05);
    CHECK(IsInside(hulls[0], Vec3d(120.0, -50.0, 50.0), VoxelTolerance));
}

// 오목한 자리는 비고 다리는 덮인다. hull 하나로 줄이면 오목한 자리도 덮인다.
TEST(ConvexDecomposition_LShape) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    REQUIRE(AddLShape(mesh));
    Array<ConvexGeometry> hulls(allocator);
    auto made = DecomposeConvex(mesh.Points(), mesh.triangles.View(), QuickSettings, {}, hulls);
    REQUIRE(made && made.Value());
    CHECK(hulls.Size() >= 2 && hulls.Size() <= QuickSettings.hullCount);
    CHECK(AreValid(hulls.View(), QuickSettings.maxHullVertices));
    CHECK(AnyInside(hulls.View(), Vec3d(90.0, 20.0, 10.0), 0.0));
    CHECK(AnyInside(hulls.View(), Vec3d(10.0, 20.0, 90.0), 0.0));
    CHECK(!AnyInside(hulls.View(), Vec3d(60.0, 20.0, 60.0), 0.0));

    // 같은 입력은 같은 결과다.
    Array<ConvexGeometry> again(allocator);
    made = DecomposeConvex(mesh.Points(), mesh.triangles.View(), QuickSettings, {}, again);
    CHECK(made && made.Value() && SameHulls(hulls.View(), again.View()));

    ConvexDecompositionSettings single = QuickSettings;
    single.hullCount = 1;
    made = DecomposeConvex(mesh.Points(), mesh.triangles.View(), single, {}, hulls);
    REQUIRE(made && made.Value() && hulls.Size() == 1);
    CHECK(IsInside(hulls[0], Vec3d(50.0, 20.0, 50.0), 0.0));

    // 범위 밖 설정은 끝값으로 고친다.
    made = DecomposeConvex(mesh.Points(), mesh.triangles.View(),
                           {.hullCount = 0, .maxHullVertices = 0, .hullPrecision = 0}, {}, hulls);
    REQUIRE(made && made.Value());
    CHECK(hulls.Size() == MinConvexHullCount && AreValid(hulls.View(), MinConvexHullVertices));

    ConvexDecompositionSettings most = QuickSettings;
    most.hullCount = MaxConvexHullCount;
    most.maxHullVertices = MaxConvexHullVertices;
    made = DecomposeConvex(mesh.Points(), mesh.triangles.View(), most, {}, hulls);
    REQUIRE(made && made.Value());
    most.hullCount = MaxConvexHullCount + 1;
    most.maxHullVertices = MaxConvexHullVertices + 1;
    made = DecomposeConvex(mesh.Points(), mesh.triangles.View(), most, {}, again);
    REQUIRE(made && made.Value());
    CHECK(SameHulls(hulls.View(), again.View()));
    CHECK(hulls.Size() <= MaxConvexHullCount && AreValid(hulls.View(), MaxConvexHullVertices));
}

// 긴 변에 견줘 아주 얇은 메시도 제 두께로 덮인다. 삼각형의 순서는 상관없다.
TEST(ConvexDecomposition_ThinMeshes) {
    SystemAllocator allocator;
    for (const Vec3& size :
         {Vec3(2000.0f, 1.0f, 1.0f), Vec3(2000.0f, 2000.0f, 1.0f), Vec3(1.0f, 2000.0f, 0.2f)}) {
        TestMesh mesh(allocator);
        REQUIRE(AddBox(mesh, Vec3(), size));
        const double volume = static_cast<double>(size.x) * size.y * size.z;
        for (uint32 pass = 0; pass < 2; ++pass) {
            Array<ConvexGeometry> hulls(allocator);
            auto made =
                DecomposeConvex(mesh.Points(), mesh.triangles.View(), QuickSettings, {}, hulls);
            REQUIRE(made && made.Value());
            REQUIRE(hulls.Size() == 1);
            CHECK(AreValid(hulls.View(), QuickSettings.maxHullVertices));
            CHECK(math::Abs(VolumeOf(hulls[0]) - volume) < volume * 0.1);
            CHECK(IsInside(hulls[0], Vec3d(size) * 0.5, 0.0));
            // 뒤에서부터 다시 한다.
            const usize count = mesh.triangles.Size();
            for (usize index = 0; index < count / 2; ++index) {
                const uint32 front = mesh.triangles[index];
                mesh.triangles[index] = mesh.triangles[count - 1 - index];
                mesh.triangles[count - 1 - index] = front;
            }
        }
    }
}

// 큰 메시에 달린 얇은 부분도 빠지지 않는다. 기울어진 면은 두께가 있는 hull이 된다.
TEST(ConvexDecomposition_ThinParts) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    REQUIRE(AddBox(mesh, Vec3(), Vec3(400.0f, 400.0f, 400.0f)));
    REQUIRE(AddBox(mesh, Vec3(400.0f, 200.0f, 200.0f), Vec3(2000.0f, 201.0f, 201.0f)));
    Array<ConvexGeometry> hulls(allocator);
    auto made = DecomposeConvex(mesh.Points(), mesh.triangles.View(), QuickSettings, {}, hulls);
    REQUIRE(made && made.Value());
    CHECK(AreValid(hulls.View(), QuickSettings.maxHullVertices));
    CHECK(AnyInside(hulls.View(), Vec3d(200.0, 200.0, 200.0), 0.0));
    CHECK(AnyInside(hulls.View(), Vec3d(1000.0, 200.5, 200.5), 0.0));
    CHECK(AnyInside(hulls.View(), Vec3d(1950.0, 200.5, 200.5), 0.0));
    CHECK(!AnyInside(hulls.View(), Vec3d(1950.0, 390.0, 390.0), 0.0));

    TestMesh sheet(allocator);
    REQUIRE(sheet.positions.TryAppend(
        Span<const Vec3>({Vec3(0.0f, 0.0f, 0.0f), Vec3(100.0f, 0.0f, 33.0f),
                          Vec3(100.0f, 100.0f, 50.0f), Vec3(0.0f, 100.0f, 17.0f)})));
    REQUIRE(sheet.triangles.TryAppend(Span<const uint32>({0, 1, 2, 0, 2, 3})));
    made = DecomposeConvex(sheet.Points(), sheet.triangles.View(), QuickSettings, {}, hulls);
    REQUIRE(made && made.Value());
    CHECK(AreValid(hulls.View(), QuickSettings.maxHullVertices));
    for (const ConvexGeometry& hull : hulls) {
        CHECK(VolumeOf(hull) > 1.0);
    }
}

// 만들 것이 없으면 거짓이고, 잘못된 입력은 오류다.
TEST(ConvexDecomposition_Input) {
    SystemAllocator allocator;
    TestMesh small(allocator);
    TestMesh flat(allocator);
    TestMesh mesh(allocator);
    REQUIRE(AddBox(small, Vec3(), Vec3(0.9f, 0.9f, 0.9f)));
    REQUIRE(AddBox(flat, Vec3(), Vec3(100.0f, 100.0f, 0.05f)));
    REQUIRE(AddBox(mesh, Vec3(), Vec3(100.0f, 100.0f, 100.0f)));
    // 앞 결과는 언제나 비운다.
    Array<ConvexGeometry> hulls(allocator);
    for (const TestMesh* tested : {&small, &flat}) {
        REQUIRE(hulls.TryPushBack(ConvexGeometry(allocator)));
        auto made =
            DecomposeConvex(tested->Points(), tested->triangles.View(), QuickSettings, {}, hulls);
        CHECK(made && !made.Value() && hulls.IsEmpty());
    }
    auto made = DecomposeConvex(mesh.Points(), {}, QuickSettings, {}, hulls);
    CHECK(made && !made.Value());

    // 삼각형이 쓰지 않는 점은 결과를 바꾸지 않는다(크기 판정에도 들지 않는다).
    REQUIRE(small.positions.TryPushBack(Vec3(500.0f, 500.0f, 500.0f)));
    made = DecomposeConvex(small.Points(), small.triangles.View(), QuickSettings, {}, hulls);
    CHECK(made && !made.Value());

    const uint32 outside[] = {0, 1, 8};
    const uint32 partial[] = {0, 1};
    for (const Span<const uint32> triangles :
         {Span<const uint32>(outside), Span<const uint32>(partial)}) {
        made = DecomposeConvex(mesh.Points(), triangles, QuickSettings, {}, hulls);
        CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
    }
    mesh.positions[3].x = platform::PlatformMath::Infinity<float>();
    made = DecomposeConvex(mesh.Points(), mesh.triangles.View(), QuickSettings, {}, hulls);
    CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
}

// 닫히지 않았거나 부피가 없는 메시도 죽지 않는다. 결과가 있으면 충돌 자료 규칙을 지킨다.
TEST(ConvexDecomposition_BrokenMeshes) {
    SystemAllocator allocator;
    TestMesh open(allocator);
    TestMesh dust(allocator);
    TestMesh repeated(allocator);
    REQUIRE(AddBox(open, Vec3(), Vec3(100.0f, 60.0f, 40.0f)));
    REQUIRE(open.triangles.TryResize(30));
    // 아주 작은 삼각형이 멀리 흩어져 있다.
    for (uint32 index = 0; index < 8; ++index) {
        const Vec3 corner((index & 1u) != 0 ? 1000.0f : 0.0f, (index & 2u) != 0 ? 1000.0f : 0.0f,
                          (index & 4u) != 0 ? 1000.0f : 0.0f);
        for (const Vec3& offset : {Vec3(), Vec3(0.01f, 0.0f, 0.0f), Vec3(0.0f, 0.01f, 0.0f)}) {
            REQUIRE(dust.triangles.TryPushBack(static_cast<uint32>(dust.positions.Size())));
            REQUIRE(dust.positions.TryPushBack(corner + offset));
        }
    }
    // 같은 점을 되풀이하는 삼각형이다.
    REQUIRE(AddBox(repeated, Vec3(), Vec3(100.0f, 60.0f, 40.0f)));
    for (usize corner = 0; corner < repeated.triangles.Size(); corner += 3) {
        repeated.triangles[corner + 1] = repeated.triangles[corner];
    }

    for (const TestMesh* tested : {&open, &dust, &repeated}) {
        Array<ConvexGeometry> hulls(allocator);
        // 넓이가 있는 삼각형이 하나라도 있으면 결과가 있다.
        auto made =
            DecomposeConvex(tested->Points(), tested->triangles.View(), QuickSettings, {}, hulls);
        REQUIRE(made);
        CHECK(made.Value() == (tested != &repeated) && hulls.IsEmpty() == !made.Value());
        CHECK(AreValid(hulls.View(), QuickSettings.maxHullVertices));
    }
}

// 어느 통지에서 취소해도 그 단계에서 멈춘다. 통지는 나누기·합치기 한 번마다 오므로 오래 도는 단계의
// 안쪽도 함께 본다.
TEST(ConvexDecomposition_CancelAnywhere) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    REQUIRE(AddLShape(mesh));
    ConvexDecompositionSettings single = QuickSettings;
    single.hullCount = 1; // 합치는 단계까지 간다
    Array<ConvexGeometry> hulls(allocator);
    ProgressLog whole;
    REQUIRE(DecomposeConvex(mesh.Points(), mesh.triangles.View(), single,
                            {.progress = &ProgressLog::Record, .context = &whole}, hulls));
    constexpr uint32 Samples = 24;
    REQUIRE(whole.calls > Samples);
    for (uint32 sample = 0; sample <= Samples; ++sample) {
        auto source = CancelSource::Create(allocator);
        REQUIRE(source);
        ProgressLog log;
        log.source = &source.Value();
        log.cancelAt = 1 + (whole.calls - 1) * sample / Samples;
        auto made = DecomposeConvex(
            mesh.Points(), mesh.triangles.View(), single,
            {.cancel = source.Value().Token(), .progress = &ProgressLog::Record, .context = &log},
            hulls);
        CHECK(!made && made.Error() == ErrorCode::Cancelled && hulls.IsEmpty());
        // 멈춘 단계의 끝을 한 번 더 알릴 수 있다.
        CHECK(log.calls >= log.cancelAt && log.calls <= log.cancelAt + 1);
    }
}

TEST(ConvexDecomposition_Cancel) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    REQUIRE(AddLShape(mesh));
    auto source = CancelSource::Create(allocator);
    REQUIRE(source);
    ProgressLog log;
    log.source = &source.Value();
    Array<ConvexGeometry> hulls(allocator);
    auto made = DecomposeConvex(
        mesh.Points(), mesh.triangles.View(), QuickSettings,
        {.cancel = source.Value().Token(), .progress = &ProgressLog::Record, .context = &log},
        hulls);
    CHECK(!made && made.Error() == ErrorCode::Cancelled && hulls.IsEmpty());
    // 첫 진행 통지에서 멈췄다.
    const uint32 calls = log.calls;
    CHECK(calls > 0);
    made = DecomposeConvex(
        mesh.Points(), mesh.triangles.View(), QuickSettings,
        {.cancel = source.Value().Token(), .progress = &ProgressLog::Record, .context = &log},
        hulls);
    CHECK(!made && made.Error() == ErrorCode::Cancelled && log.calls == calls);
}

TEST(ConvexDecomposition_AllocationFailure) {
    SystemAllocator backing;
    TestMesh mesh(backing);
    REQUIRE(AddBox(mesh, Vec3(), Vec3(100.0f, 60.0f, 40.0f)));
    bool finished = false;
    for (uint64 attempt = 1; attempt < 200 && !finished; ++attempt) {
        test::NFailAllocator allocator(backing);
        Array<ConvexGeometry> hulls(allocator);
        allocator.FailOnAttempt(attempt);
        auto made = DecomposeConvex(mesh.Points(), mesh.triangles.View(), QuickSettings, {}, hulls);
        finished = made.IsOk();
        if (!finished) {
            CHECK(made.Error() == ErrorCode::OutOfMemory && hulls.IsEmpty());
        }
    }
    CHECK(finished);
}

// worker에서 돈 결과가 바로 부른 결과와 같다. 결과는 한 번만 가져간다.
TEST(ConvexDecompositionRun_Result) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    REQUIRE(scheduler.Start({.workerCount = 1}));
    ConvexDecompositionRun run(allocator);
    Array<ConvexGeometry> hulls(allocator);
    CHECK(!run.IsRunning() && !run.HasResult() && run.Progress() == 0.0f);
    CHECK(run.TakeResult(hulls).Error() == ErrorCode::NotReady);

    {
        // 시작한 뒤 입력을 버려도 된다.
        TestMesh mesh(allocator);
        REQUIRE(AddLShape(mesh));
        REQUIRE(run.Start(scheduler, mesh.Points(), mesh.triangles.View(), QuickSettings));
    }
    // Drain은 작업이 끝난 뒤에 돌아온다.
    REQUIRE(scheduler.Shutdown(WorkerShutdownMode::Drain));
    CHECK(!run.IsRunning());
    REQUIRE(run.HasResult());
    CHECK(run.Progress() > 0.9f);
    auto made = run.TakeResult(hulls);
    REQUIRE(made && made.Value());
    CHECK(!run.HasResult() && !run.IsRunning());

    TestMesh mesh(allocator);
    REQUIRE(AddLShape(mesh));
    Array<ConvexGeometry> direct(allocator);
    REQUIRE(DecomposeConvex(mesh.Points(), mesh.triangles.View(), QuickSettings, {}, direct));
    CHECK(SameHulls(hulls.View(), direct.View()));

    // 닫힌 scheduler는 받지 않는다.
    CHECK(!run.Start(scheduler, mesh.Points(), mesh.triangles.View(), QuickSettings));
    CHECK(!run.IsRunning() && !run.HasResult());
}

// 취소·다시 시작·소멸은 앞 작업이 도는 중이든 기다리는 중이든 같다. 남은 작업은 자료를 스스로 갖고
// 있다.
TEST(ConvexDecompositionRun_CancelAndRestart) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    REQUIRE(scheduler.Start({.workerCount = 1}));
    TestMesh mesh(allocator);
    REQUIRE(AddBox(mesh, Vec3(), Vec3(100.0f, 60.0f, 40.0f)));
    TestMesh broken(allocator);
    REQUIRE(AddBox(broken, Vec3(), Vec3(100.0f, 60.0f, 40.0f)));
    broken.triangles[0] = 99;

    ConvexDecompositionRun run(allocator);
    REQUIRE(run.Start(scheduler, mesh.Points(), mesh.triangles.View(), QuickSettings));
    run.Cancel();
    CHECK(!run.IsRunning() && !run.HasResult());

    // 다시 시작하면 앞 결과가 아니라 뒤 결과가 온다.
    REQUIRE(run.Start(scheduler, mesh.Points(), mesh.triangles.View(), QuickSettings));
    REQUIRE(run.Start(scheduler, broken.Points(), broken.triangles.View(), QuickSettings));
    {
        ConvexDecompositionRun dropped(allocator);
        REQUIRE(dropped.Start(scheduler, mesh.Points(), mesh.triangles.View(), QuickSettings));
    }
    REQUIRE(scheduler.Shutdown(WorkerShutdownMode::Drain));
    REQUIRE(run.HasResult());
    Array<ConvexGeometry> hulls(allocator);
    CHECK(run.TakeResult(hulls).Error() == ErrorCode::InvalidArgument && hulls.IsEmpty());
}

// 몸체가 도는 중에 취소하고 다시 시작한다.
TEST(ConvexDecompositionRun_CancelWhileRunning) {
    struct Gates {
        test::TestGate started;
        test::TestGate proceed;
    };

    SystemAllocator backing;
    Gates gates;
    WorkerHookAllocator allocator(
        backing,
        [](void* context) noexcept {
            auto& waiting = *static_cast<Gates*>(context);
            waiting.started.Open();
            waiting.proceed.Wait();
        },
        &gates);
    WorkerScheduler scheduler(backing);
    REQUIRE(scheduler.Start({.workerCount = 1}));
    TestMesh mesh(backing);
    REQUIRE(AddBox(mesh, Vec3(), Vec3(100.0f, 60.0f, 40.0f)));

    ConvexDecompositionRun run(allocator);
    REQUIRE(run.Start(scheduler, mesh.Points(), mesh.triangles.View(), QuickSettings));
    gates.started.Wait();
    CHECK(run.IsRunning() && !run.HasResult());
    run.Cancel();
    CHECK(!run.IsRunning() && !run.HasResult());
    mesh.triangles[0] = 99;
    REQUIRE(run.Start(scheduler, mesh.Points(), mesh.triangles.View(), QuickSettings));
    gates.proceed.Open();
    REQUIRE(scheduler.Shutdown(WorkerShutdownMode::Drain));
    REQUIRE(run.HasResult());
    Array<ConvexGeometry> hulls(backing);
    CHECK(run.TakeResult(hulls).Error() == ErrorCode::InvalidArgument && hulls.IsEmpty());
}

// scheduler를 취소하며 닫으면 도는 작업도 결과를 만들지 않고 멈춘다.
TEST(ConvexDecompositionRun_ShutdownCancels) {
    struct Closing {
        const WorkerScheduler* scheduler = nullptr;
        test::TestGate started;
    };

    SystemAllocator backing;
    TestMesh mesh(backing);
    REQUIRE(AddLShape(mesh));
    uint32 allocations[2] = {};
    for (uint32 pass = 0; pass < 2; ++pass) {
        const bool cancelled = pass == 1;
        WorkerScheduler scheduler(backing);
        REQUIRE(scheduler.Start({.workerCount = 1}));
        Closing closing;
        closing.scheduler = &scheduler;
        // worker가 닫히는 것을 볼 때까지 스스로 기다린다. 취소 요청은 그때 이미 있다.
        WorkerHookAllocator allocator(
            backing,
            [](void* context) noexcept {
                auto& waiting = *static_cast<Closing*>(context);
                waiting.started.Open();
                while (waiting.scheduler->Stats().accepting) {
                    platform::YieldThread();
                }
            },
            &closing);
        ConvexDecompositionRun run(allocator);
        REQUIRE(run.Start(scheduler, mesh.Points(), mesh.triangles.View(), QuickSettings));
        closing.started.Wait();
        REQUIRE(
            scheduler.Shutdown(cancelled ? WorkerShutdownMode::Cancel : WorkerShutdownMode::Drain));
        REQUIRE(run.HasResult());
        Array<ConvexGeometry> hulls(backing);
        auto made = run.TakeResult(hulls);
        CHECK(cancelled ? !made && made.Error() == ErrorCode::Cancelled : made && made.Value());
        CHECK(hulls.IsEmpty() == cancelled);
        allocations[pass] = allocator.WorkerAllocations();
    }
    // 취소한 쪽은 hull을 만들지 않았다.
    CHECK(allocations[1] < allocations[0]);
}

} // namespace convex_decomposition_tests_file
