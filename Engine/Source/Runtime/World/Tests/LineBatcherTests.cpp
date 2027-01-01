#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <World/Debug/DebugDraw.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/Debug/LineBatcher.h>
#include <World/World.h>

// World 디버그 그리기 시험이다(Docs/Design/Renderer 39.5d절 RS13d1 — UE LineBatchComponent·
// DrawDebugHelpers와 같은 선 배치·batcher 규칙).
namespace rocks::test::line_batcher_tests_file {

constexpr double LineTolerance = 1.0e-9;
constexpr uint32 MyBatch = 7;
constexpr double FrameSeconds = 1.0 / 60.0;

bool Near(const Vec3d& a, const Vec3d& b) noexcept {
    return (a - b).Length() <= LineTolerance;
}

// 상자 모서리 12개가 축 정렬 상자의 모서리(두 끝이 한 축만 다르고 그 차이가 2 × extent)다.
TEST(LineBatcher_BoxAndShapesMatchUe) {
    SystemAllocator allocator;
    LineBatcher batcher(allocator);
    const Vec3d center(10.0, 20.0, 30.0);
    const Vec3d extent(1.0, 2.0, 3.0);
    batcher.DrawBox(center, extent, Color::Red(), 0.0f, DebugDepthGroup::World, 0.0f);
    REQUIRE(batcher.Lines().Size() == 12);
    for (const BatchedLine& line : batcher.Lines()) {
        const Vec3d delta = (line.end - line.start).GetAbs();
        const uint32 axes =
            (delta.x > 0.0 ? 1u : 0u) + (delta.y > 0.0 ? 1u : 0u) + (delta.z > 0.0 ? 1u : 0u);
        CHECK(axes == 1);
        CHECK(math::Abs(delta.x + delta.y + delta.z -
                        (delta.x > 0.0   ? 2.0
                         : delta.y > 0.0 ? 4.0
                                         : 6.0)) <= LineTolerance);
        const Vec3d local = (line.start - center).GetAbs();
        CHECK(Near(local, extent));
    }

    batcher.Flush();
    batcher.DrawSphere(Vec3d(), 5.0f, 8, Color::Red(), 0.0f, DebugDepthGroup::World, 0.0f);
    CHECK(batcher.Lines().Size() == 8 * 8 * 2);
    for (const BatchedLine& line : batcher.Lines()) {
        CHECK(math::Abs(line.start.Length() - 5.0) <= 1.0e-6);
    }

    batcher.Flush();
    batcher.DrawCapsule(Vec3d(), 50.0f, 20.0f, Quatd::Identity(), Color::Red(), 0.0f,
                        DebugDepthGroup::World, 0.0f);
    // 원 둘(16) + 반원 넷(8) + 세로 넷이다.
    CHECK(batcher.Lines().Size() == 2 * 16 + 4 * 8 + 4);

    batcher.Flush();
    batcher.DrawCone(Vec3d(), Vec3d(1.0, 0.0, 0.0), 100.0f, 0.5f, 0.5f, 6, Color::Red(), 0.0f,
                     DebugDepthGroup::World, 0.0f);
    CHECK(batcher.Lines().Size() == 12);
    for (const BatchedLine& line : batcher.Lines()) {
        // 바깥 꼭짓점은 원점에서 length 거리다.
        CHECK(math::Abs(line.end.Length() - 100.0) <= 1.0e-6);
    }

    batcher.Flush();
    batcher.DrawCylinder(Vec3d(), Vec3d(0.0, 0.0, 10.0), 2.0f, 6, Color::Red(), 0.0f,
                         DebugDepthGroup::World, 0.0f);
    CHECK(batcher.Lines().Size() == 18);

    batcher.Flush();
    batcher.DrawDirectionalArrow(Vec3d(), Vec3d(100.0, 0.0, 0.0), 16.0f, Color::Red(), 0.0f,
                                 DebugDepthGroup::World, 0.0f);
    REQUIRE(batcher.Lines().Size() == 3);
    // 촉은 √16 = 4만큼 뒤·옆이다.
    CHECK(Near(batcher.Lines()[1].end, Vec3d(96.0, 4.0, 0.0)) ||
          Near(batcher.Lines()[1].end, Vec3d(96.0, -4.0, 0.0)));

    batcher.Flush();
    batcher.DrawSolidBox(Box<double>(Vec3d(-1.0, -1.0, -1.0), Vec3d(1.0, 1.0, 1.0)),
                         Transform::Identity(), Color::Green(), DebugDepthGroup::World, 0.0f);
    CHECK(batcher.Triangles().Size() == 12 && batcher.Lines().IsEmpty());
}

// 꽉 찬 구의 꼭짓점은 반지름에 닿고, 면은 꽉 찬 상자처럼 바깥에서 볼 때 시계 방향이다.
TEST(LineBatcher_SolidSphere) {
    SystemAllocator allocator;
    LineBatcher batcher(allocator);
    const Vec3d center(10.0, 20.0, 30.0);
    batcher.DrawSolidSphere(center, 5.0f, Color::Green(), DebugDepthGroup::World, 1.5f, MyBatch);
    REQUIRE(batcher.Triangles().Size() == 20 && batcher.Lines().IsEmpty());
    Vec3d sum;
    for (const BatchedTriangle& triangle : batcher.Triangles()) {
        const Vec3d a = triangle.a - center;
        const Vec3d b = triangle.b - center;
        const Vec3d c = triangle.c - center;
        CHECK(math::Abs(a.Length() - 5.0) <= 1.0e-6 && math::Abs(b.Length() - 5.0) <= 1.0e-6);
        CHECK(math::Abs(c.Length() - 5.0) <= 1.0e-6);
        CHECK(Dot(Cross(b - a, c - a), a + b + c) < 0.0);
        CHECK(triangle.color == Color::Green() && triangle.batchId == MyBatch);
        CHECK(triangle.remainingLifeTime == 1.5f);
        sum += Cross(b - a, c - a);
    }

    // 닫힌 면이다. 빠지거나 겹친 면이 있으면 0이 아니다.
    CHECK(sum.Length() <= 1.0e-6);
}

// 수명 > 0은 Tick으로 줄어 0 이하에서 빠지고, 0 이하 수명은 남는다. ClearBatch는 그 batch만,
// RemoveBefore는 앞 프레임만 뺀다. 잘못된 메시는 넣지 않는다.
TEST(LineBatcher_LifetimeBatchesAndFrames) {
    SystemAllocator allocator;
    LineBatcher batcher(allocator);
    batcher.DrawLine(Vec3d(), Vec3d(1.0, 0.0, 0.0), Color::Red(), DebugDepthGroup::World, 0.0f,
                     1.0f);
    batcher.DrawLine(Vec3d(), Vec3d(2.0, 0.0, 0.0), Color::Red(), DebugDepthGroup::World, 0.0f,
                     LineBatcherPersistentLifeTime, MyBatch);
    batcher.DrawPoint(Vec3d(), Color::Blue(), 4.0f, DebugDepthGroup::Foreground, 0.5f, MyBatch);
    batcher.Tick(0.6f);
    CHECK(batcher.Lines().Size() == 2 && batcher.Points().IsEmpty());
    batcher.Tick(0.6f);
    REQUIRE(batcher.Lines().Size() == 1);
    CHECK(batcher.Lines()[0].remainingLifeTime == LineBatcherPersistentLifeTime);
    batcher.ClearBatch(LineBatcherNoBatchId);
    CHECK(batcher.Lines().Size() == 1);
    batcher.ClearBatch(MyBatch);
    CHECK(batcher.IsEmpty());

    const Vec3d vertices[] = {Vec3d(), Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0)};
    const int32 bad[] = {0, 1, 3};
    const int32 partial[] = {0, 1};
    batcher.DrawMesh(vertices, bad, Color::Red(), DebugDepthGroup::World);
    batcher.DrawMesh(vertices, partial, Color::Red(), DebugDepthGroup::World);
    CHECK(batcher.Triangles().IsEmpty());
    const int32 good[] = {0, 1, 2};
    batcher.DrawMesh(vertices, good, Color::Red(), DebugDepthGroup::World);
    REQUIRE(batcher.Triangles().Size() == 1);
    CHECK(Near(batcher.Triangles()[0].c, vertices[2]));

    // clock이 없으면 프레임은 0이다 — RemoveBefore(1)이 뺀다.
    batcher.RemoveBefore(0);
    CHECK(batcher.Triangles().Size() == 1);
    batcher.RemoveBefore(1);
    CHECK(batcher.IsEmpty());
}

namespace {

struct LineWorld {
    LineWorld() noexcept : LineWorld(WorldKind::Game) {
    }

    explicit LineWorld(WorldKind kind) noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk();
        subsystemTypes[0] = LineBatchSubsystem::Type();
        WorldDesc desc;
        desc.name = "LineBatch";
        desc.context = {0x4C494E45ull, 1};
        desc.kind = kind;
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes, 1);
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~LineWorld() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    WorldSubsystemType subsystemTypes[1];
    bool registered = false;
    UniquePtr<World> world;
};

} // namespace

// DrawDebug*의 batcher 고르기·수명(UE GetDebugLineBatcher·GetDebugLineLifeTime), 일시 batcher의
// 소비자 없는 정리, 지속 수명의 tick(pause 중 멈춤), FlushPersistentDebugLines다.
TEST(DebugDraw_ChoosesBatchersAndExpires) {
    LineWorld fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    LineBatchSubsystem* lines = world.GetSubsystem<LineBatchSubsystem>();
    REQUIRE(lines != nullptr);
    const Vec3d a(0.0, 0.0, 0.0);
    const Vec3d b(100.0, 0.0, 0.0);
    DrawDebugLine(world, a, b, Color::Red());
    DrawDebugLine(world, a, b, Color::Red(), false, 2.0f);
    DrawDebugLine(world, a, b, Color::Red(), true);
    DrawDebugLine(world, a, b, Color::Red(), false, -1.0f, DebugDepthGroup::Foreground);
    DrawDebugLine(world, a, b, Color::Red(), true, -1.0f, DebugDepthGroup::Foreground);
    DrawDebugSolidBox(world, a, Vec3d(1.0, 1.0, 1.0), Color::Green(), false, -1.0f,
                      DebugDepthGroup::Foreground);
#if ROCKS_DEBUG_DRAWING
    const LineBatcher& transient = lines->Batcher(LineBatcherType::World);
    const LineBatcher& persistent = lines->Batcher(LineBatcherType::WorldPersistent);
    const LineBatcher& foreground = lines->Batcher(LineBatcherType::Foreground);
    const LineBatcher& foregroundPersistent = lines->Batcher(LineBatcherType::ForegroundPersistent);
    REQUIRE(transient.Lines().Size() == 1 && persistent.Lines().Size() == 2);
    REQUIRE(foreground.Lines().Size() == 1 && foregroundPersistent.Lines().Size() == 1);
    CHECK(transient.Lines()[0].remainingLifeTime == LineBatcherDefaultLifeTime);
    CHECK(persistent.Lines()[0].remainingLifeTime == 2.0f);
    CHECK(persistent.Lines()[1].remainingLifeTime == LineBatcherPersistentLifeTime);
    CHECK(foreground.Lines()[0].depthGroup == DebugDepthGroup::Foreground);
    // 꽉 찬 상자는 UE처럼 World 쪽 batcher에 넣고 그룹은 항목에 남는다.
    REQUIRE(transient.Triangles().Size() == 12);
    CHECK(transient.Triangles()[0].depthGroup == DebugDepthGroup::Foreground);

    // 소비자가 없으면 일시 항목은 그린 프레임 + 1 프레임 뒤 빠진다.
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(transient.Lines().Size() == 1);
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(transient.IsEmpty() && foreground.IsEmpty());

    // 2초 수명은 pause 중 줄지 않고, 진행하면 빠진다. 위 두 프레임은 pause가 아니라 이미 줄었다.
    const float beforePause = persistent.Lines()[0].remainingLifeTime;
    CHECK(beforePause < 2.0f);
    world.SetPaused(true);
    for (uint32 frame = 0; frame < 180; ++frame) {
        REQUIRE(world.Tick(FrameSeconds));
    }

    CHECK(persistent.Lines().Size() == 2);
    CHECK(persistent.Lines()[0].remainingLifeTime == beforePause);
    // 디버그 단일 스텝 프레임은 pause가 아니므로 그 한 프레임만큼 수명이 준다.
    REQUIRE(world.Clock().RequestSingleStep());
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(persistent.Lines()[0].remainingLifeTime < beforePause);
    REQUIRE(world.Tick(FrameSeconds));
    const float afterStep = persistent.Lines()[0].remainingLifeTime;
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(persistent.Lines()[0].remainingLifeTime == afterStep);
    world.SetPaused(false);
    for (uint32 frame = 0; frame < 130; ++frame) {
        REQUIRE(world.Tick(FrameSeconds));
    }

    REQUIRE(persistent.Lines().Size() == 1);
    CHECK(persistent.Lines()[0].remainingLifeTime == LineBatcherPersistentLifeTime);
    FlushPersistentDebugLines(world);
    CHECK(lines->IsEmpty());
#else
    CHECK(lines->IsEmpty());
#endif
    REQUIRE(world.Shutdown());
}

// 미리보기 World에도 있다. 스켈레톤 섬네일이 뼈를 이것으로 그린다.
TEST(LineBatchSubsystem_ExistsInPreviewWorlds) {
    LineWorld preview(WorldKind::Preview);
    REQUIRE(preview.registered && preview.world && preview.world->Initialize());
    CHECK(preview.world->GetSubsystem<LineBatchSubsystem>() != nullptr);
    REQUIRE(preview.world->Shutdown());

    LineWorld inactive(WorldKind::Inactive);
    REQUIRE(inactive.registered && inactive.world && inactive.world->Initialize());
    CHECK(inactive.world->GetSubsystem<LineBatchSubsystem>() == nullptr);
    REQUIRE(inactive.world->Shutdown());
}

#if ROCKS_DEBUG_DRAWING
// Tick하지 않는 편집 World에서도 한 프레임 선과 수명이 있는 선이 빠진다.
TEST(DebugDraw_ExpiresInEditorWorlds) {
    LineWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world && fixture.world->Initialize());
    World& world = *fixture.world;
    LineBatchSubsystem* lines = world.GetSubsystem<LineBatchSubsystem>();
    REQUIRE(lines != nullptr);
    const Vec3d a(0.0, 0.0, 0.0);
    const Vec3d b(100.0, 0.0, 0.0);
    constexpr float LifeFrames = 10.0f;
    DrawDebugLine(world, a, b, Color::Red());
    DrawDebugLine(world, a, b, Color::Red(), false, static_cast<float>(FrameSeconds) * LifeFrames);
    DrawDebugLine(world, a, b, Color::Red(), true);
    const LineBatcher& transient = lines->Batcher(LineBatcherType::World);
    const LineBatcher& persistent = lines->Batcher(LineBatcherType::WorldPersistent);
    REQUIRE(transient.Lines().Size() == 1 && persistent.Lines().Size() == 2);
    for (uint32 frame = 0; frame < 5; ++frame) {
        REQUIRE(world.UpdateEditorFrame(FrameSeconds));
    }

    CHECK(transient.IsEmpty() && persistent.Lines().Size() == 2);
    for (uint32 frame = 0; frame < 10; ++frame) {
        REQUIRE(world.UpdateEditorFrame(FrameSeconds));
    }

    REQUIRE(persistent.Lines().Size() == 1);
    CHECK(persistent.Lines()[0].remainingLifeTime == LineBatcherPersistentLifeTime);
    REQUIRE(world.Shutdown());
}
#endif

namespace {

constexpr usize MaxSourceCalls = 8;

// 불린 차례와 받은 view를 적고, 선 하나를 그리는 공급자다.
class RecordingSource final : public DebugDrawSource {
public:
    RecordingSource(uint32 id, uint32 (&calls)[MaxSourceCalls], usize& callCount) noexcept
        : id_(id), calls_(calls), callCount_(callCount) {
    }

    void DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept override {
        if (callCount_ < MaxSourceCalls) {
            calls_[callCount_++] = id_;
        }

        location = view.location;
        if (duringCall != nullptr) {
            addError = duringCall->AddSource(*this).Error();
            removeError = duringCall->RemoveSource(*this).Error();
        }

        out.DrawLine(view.location, view.location + Vec3d(1.0, 0.0, 0.0), Color::Red(),
                     DebugDepthGroup::World);
    }

    Vec3d location;
    // 있으면 불린 동안 이 목록을 바꾸려 해 본다.
    LineBatchSubsystem* duringCall = nullptr;
    ErrorCode addError = ErrorCode::None;
    ErrorCode removeError = ErrorCode::None;

private:
    uint32 id_;
    uint32 (&calls_)[MaxSourceCalls];
    usize& callCount_;
};

} // namespace

// 공급자는 더한 차례로 불리고, 항목은 그 부름에만 남는다.
TEST(DebugDrawSource_CalledInOrderPerView) {
    LineWorld fixture;
    REQUIRE(fixture.registered && fixture.world && fixture.world->Initialize());
    World& world = *fixture.world;
    LineBatchSubsystem* lines = world.GetSubsystem<LineBatchSubsystem>();
    REQUIRE(lines != nullptr);
    uint32 calls[MaxSourceCalls] = {};
    usize callCount = 0;
    RecordingSource first(1, calls, callCount);
    RecordingSource second(2, calls, callCount);
    RecordingSource third(3, calls, callCount);
    REQUIRE(lines->AddSource(first) && lines->AddSource(second) && lines->AddSource(third));
    CHECK(lines->AddSource(second).Error() == ErrorCode::AlreadyExists);
    REQUIRE(lines->RemoveSource(second));
    CHECK(lines->RemoveSource(second).Error() == ErrorCode::NotFound);
    REQUIRE(lines->AddSource(second));

    const DebugDrawView view{Vec3d(10.0, 20.0, 30.0)};
    lines->DrawSources(&view);
#if ROCKS_DEBUG_DRAWING
    REQUIRE(callCount == 3);
    CHECK(calls[0] == 1 && calls[1] == 3 && calls[2] == 2);
    CHECK(Near(first.location, view.location));
    CHECK(lines->SourceBatcher().Lines().Size() == 3);
    // 네 World batcher와 따로다.
    CHECK(lines->IsEmpty());

    // 앞 packet의 항목은 남지 않는다. World가 멈춰 있어도 그린다.
    world.SetPaused(true);
    lines->DrawSources(&view);
    CHECK(lines->SourceBatcher().Lines().Size() == 3 && callCount == 6);

    // view가 없으면 비우기만 한다.
    lines->DrawSources(nullptr);
    CHECK(lines->SourceBatcher().IsEmpty() && callCount == 6);

    // 부르는 동안에는 목록을 바꾸지 못한다.
    first.duringCall = lines;
    lines->DrawSources(&view);
    CHECK(first.addError == ErrorCode::WrongContext);
    CHECK(first.removeError == ErrorCode::WrongContext);
    CHECK(lines->SourceBatcher().Lines().Size() == 3);
#else
    CHECK(callCount == 0 && lines->SourceBatcher().IsEmpty());
#endif
    CHECK(lines->RemoveSource(first) && lines->RemoveSource(second) && lines->RemoveSource(third));
    REQUIRE(world.Shutdown());
}

TEST(LineBatcher_TriangleKeepsItsValuesAndLimit) {
    SystemAllocator allocator;
    LineBatcher batcher(allocator);
    const Vec3d a(0.0, 0.0, 0.0);
    const Vec3d b(1.0, 0.0, 0.0);
    const Vec3d c(0.0, 1.0, 0.0);
    batcher.DrawTriangle(a, b, c, Color::Green(), DebugDepthGroup::Foreground, 2.0f, MyBatch);
    REQUIRE(batcher.Triangles().Size() == 1);
    const BatchedTriangle& triangle = batcher.Triangles()[0];
    CHECK(Near(triangle.a, a) && Near(triangle.b, b) && Near(triangle.c, c));
    CHECK(triangle.color == Color::Green() && triangle.remainingLifeTime == 2.0f);
    CHECK(triangle.depthGroup == DebugDepthGroup::Foreground && triangle.batchId == MyBatch);
    for (uint32 i = 0; i < LineBatcherMaxTriangles; ++i) {
        batcher.DrawTriangle(a, b, c, Color::Green(), DebugDepthGroup::World, 0.0f,
                             LineBatcherNoBatchId);
    }

    CHECK(batcher.Triangles().Size() == LineBatcherMaxTriangles);
}

} // namespace rocks::test::line_batcher_tests_file
