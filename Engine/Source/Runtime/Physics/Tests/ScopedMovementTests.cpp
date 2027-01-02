// Physics 모듈 PH12b 시험이다(Docs/Design/PhysicsModule 11.3절): 묶은 이동 갱신 범위
// (ScopedMovementUpdate)의 transform 통지·overlap 갱신·막는 hit 미루기, 가장 바깥 범위 끝 처리(응답
// 다시 보기·발행 중 파괴·발행 중 새 범위), RevertMove(안쪽 몫·바깥 범위 거부·다시 붙임·Immediate),
// 안쪽 범위 합치기, teleport 합치기, null·옛·다른 타입 handle, 범위 중 파괴, 회전만·제자리 이동,
// Primitive가 아닌 SceneComponent 범위, 끝 전파 중 재진입, 파괴 뒤 같은 깊이 새 범위(범위 번호).
// World·컴포넌트 공개 API만 쓰므로 Modular 시험에서도 돈다.
#include "PhysicsBodyFixture.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <World/MovementEventHold.h>
#include <World/Physics/MoveOptions.h>
#include <World/ScopedMovementUpdate.h>

using namespace rocks;
namespace scoped_movement_tests_file {

using namespace physics_test_support;

namespace {

constexpr double BoxHalf = 10.0;
constexpr double WallX = 100.0;
constexpr double MoveDistance = 200.0;
// 벽(WallX) 앞에 멈춘 이동 상자 중심 x다(맞닿음 80 − pullback).
constexpr double StoppedX = 79.0;
constexpr double StopTolerance = 1.5;
constexpr double MoveTolerance = 0.05;
// 범위 안에서 옮기는 거리다.
constexpr double Shift = 50.0;
constexpr double ChildX = 300.0;
// 끝에서 겹침 상자 안에 머무는 이동 거리다(이동 상자 중심이 겹침 상자 중심에 닿는다).
constexpr double IntoTrigger = 100.0;
constexpr double YawDegrees = 30.0;
constexpr double RotationTolerance = 1.0e-4;

// 알림 기록 하나다(B 시작 겹침, E 끝 겹침, H 막는 hit).
struct EventRecord {
    char kind = 0;
    ObjectHandle actor;
    ObjectHandle other;
    bool selfMoved = false;
};

constexpr int MaxRecords = 32;

// 겹침·hit 알림을 기록하는 Actor다(기록은 시험 하나 안에서만 쓴다).
class ScopedRecordingActor final : public Actor {
    ROCKS_NATIVE_TYPE(ScopedRecordingActor, Actor, 0x58c1e3a9f2b04d67ull, 0xb4e07d2c9a613f85ull)

public:
    explicit ScopedRecordingActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    void OnBeginOverlap(ObjectHandle other) noexcept override {
        Record('B', other, false);
    }

    void OnEndOverlap(ObjectHandle other) noexcept override {
        Record('E', other, false);
    }

    void OnHit(ObjectHandle myComponent, ObjectHandle otherActor, ObjectHandle, bool selfMoved,
               const Vec3d&, const HitResult&) noexcept override {
        Record('H', otherActor, selfMoved);
        if (!selfMoved) {
            return;
        }

        World& world = GetWorld();
        // 앞선 hit 알림이 컴포넌트를 파괴한다(남은 미룬 hit는 나지 않아야 한다 — UE SC:1312).
        if (myComponent == destroyTarget) {
            destroyTarget = {};
            (void)world.DestroyComponent(myComponent);
            return;
        }

        // 발행 중 같은 컴포넌트에 새 가장 바깥 범위를 열고 옮긴다(목록이 섞이지 않아야 한다).
        if (myComponent == reenterTarget) {
            reenterTarget = {};
            const ScopedMovementUpdate scope(world, myComponent);
            (void)world.With<PrimitiveComponent>(
                myComponent, [](PrimitiveComponent& primitive) noexcept {
                    return primitive.MoveComponent(reenterDelta, primitive.WorldQuaternion(), true,
                                                   nullptr, {});
                });
        }
    }

    void Record(char kind, ObjectHandle other, bool selfMoved) noexcept {
        if (count < MaxRecords) {
            records[count] = {kind, Handle(), other, selfMoved};
        }

        ++count;
    }

    static inline EventRecord records[MaxRecords];
    static inline int count = 0;
    static inline ObjectHandle destroyTarget;
    static inline ObjectHandle reenterTarget;
    static inline Vec3d reenterDelta;

    static void Reset() noexcept {
        count = 0;
        destroyTarget = {};
        reenterTarget = {};
        reenterDelta = Vec3d::Zero();
    }

    // actor가 받은 kind 알림 수다(H는 자기가 옮긴 쪽만 센다).
    static int Count(char kind, ObjectHandle actor) noexcept {
        int found = 0;
        for (int index = 0; index < count && index < MaxRecords; ++index) {
            const EventRecord& record = records[index];
            if (record.kind == kind && record.actor == actor && (kind != 'H' || record.selfMoved)) {
                ++found;
            }
        }

        return found;
    }
};

// transform 통지를 받으면(armed일 때 한 번) 부모에 움직이지 않는 범위를 열었다 닫는 SceneComponent
// 다(11.3.8절 12 — 가장 바깥 범위 끝 전파 중 같은 컴포넌트에 새 범위가 열리는 재진입). 파괴 정리의
// 떼기 hook에서는(outer가 있을 때 한 번) 자기에게 새 범위를 열고 옮긴 뒤 정리 전에 열린 옛 범위를
// 살핀다(11.3.8절 7 — 범위 번호).
class ReenteringScene final : public SceneComponent {
    ROCKS_NATIVE_TYPE(ReenteringScene, SceneComponent, 0x3b7d1f95c2e84a06ull, 0xd06a4c82e1f9b375ull)

public:
    explicit ReenteringScene(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

    static inline bool armed = false;
    static inline int reentered = 0;
    static inline ScopedMovementUpdate* outer = nullptr;
    static inline int detachProbes = 0;
    static inline bool innerMoved = false;
    static inline bool outerMoved = true;
    static inline TeleportMode outerTeleport = TeleportMode::None;
    static inline double probedX = 0.0;

    static void Reset() noexcept {
        armed = false;
        reentered = 0;
        outer = nullptr;
        detachProbes = 0;
        innerMoved = false;
        outerMoved = true;
        outerTeleport = TeleportMode::None;
        probedX = 0.0;
    }

protected:
    void OnDetachingFromParent() noexcept override {
        SceneComponent::OnDetachingFromParent();
        if (outer == nullptr) {
            return;
        }

        ScopedMovementUpdate* const probed = outer;
        outer = nullptr;
        const ScopedMovementUpdate inner(GetWorld(), Handle());
        if (!inner.IsDeferringUpdates()) {
            return;
        }

        ++detachProbes;
        (void)SetRelativeLocation(RelativeLocation() + Vec3d(Shift, 0.0, 0.0));
        UpdateOverlaps();
        innerMoved = inner.HasMoved(false);
        outerMoved = probed->HasMoved(false);
        outerTeleport = probed->GetTeleport();
        // 깊이만 보면 새 범위 기록을 되돌려 시작 자리(0)로 간다.
        probed->RevertMove();
        probedX = RelativeLocation().x;
    }

    void OnTransformUpdated() noexcept override {
        SceneComponent::OnTransformUpdated();
        if (!armed || Parent().IsNull()) {
            return;
        }

        armed = false;
        const ScopedMovementUpdate scope(GetWorld(), Parent());
        if (scope.IsDeferringUpdates()) {
            ++reentered;
        }
    }
};

// 범위 진단(ScopedMovementContract Error·ScopedRevertReparented Warning)을 센다.
class ScopedDiagnostics final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Error &&
            StringView(event.message)
                .Contains("(ScopedMovementContract)", StringComparison::CaseSensitive)) {
            ++contractErrors;
        }

        if (event.level == LogLevel::Warning &&
            StringView(event.message)
                .Contains("(ScopedRevertReparented)", StringComparison::CaseSensitive)) {
            ++reparentWarnings;
        }

        return Result<void>::Success();
    }

    int contractErrors = 0;
    int reparentWarnings = 0;
};

// 진단을 받는 Manual LogSystem이다(World보다 먼저 만들고 나중에 지운다).
struct ScopedLog {
    ScopedLog() noexcept : logs(allocator, Config()) {
        started = logs.Start().IsOk() && logs.AddSink(diagnostics).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    int ContractErrors() noexcept {
        (void)logs.Pump();
        return diagnostics.contractErrors;
    }

    int ReparentWarnings() noexcept {
        (void)logs.Pump();
        return diagnostics.reparentWarnings;
    }

    ScopedDiagnostics diagnostics;
    SystemAllocator allocator;
    LogSystem logs;
    bool started = false;
};

// 기록 Actor 클래스를 등록한 물리 World다. Spawn한 Actor는 Settle 뒤 Playing이다.
struct ScopedScene {
    ScopedScene() noexcept : installed(log.logs) {
        auto registeredToken = RegisterNativeClass<ScopedRecordingActor>(fixture.types);
        registered = registeredToken.IsOk();
        if (registeredToken) {
            token = registeredToken.Value();
        }

        auto sceneToken = RegisterNativeClass<ReenteringScene>(fixture.types);
        reenteringRegistered = sceneToken.IsOk();
        if (sceneToken) {
            reenteringToken = sceneToken.Value();
        }

        // 두 클래스가 모두 등록돼야 시작한다(아래 started).
        ScopedRecordingActor::Reset();
        ReenteringScene::Reset();
        started = log.started && fixture.registered && registered && reenteringRegistered &&
                  fixture.world && fixture.world->Initialize() && fixture.world->BeginPlay();
    }

    ~ScopedScene() {
        ScopedRecordingActor::Reset();
        if (fixture.world) {
            (void)fixture.world->Shutdown();
        }

        if (reenteringRegistered) {
            CHECK(fixture.types.Unregister(reenteringToken).IsOk());
        }

        if (registered) {
            CHECK(fixture.types.Unregister(token).IsOk());
        }
    }

    World& GetWorld() noexcept {
        return *fixture.world;
    }

    // (x, y)에 반폭 BoxHalf 상자를 기록 Actor로 둔다(기본 응답 — 모두 Block).
    template <class Configure>
    ObjectHandle Box(double x, double y, Configure&& configure) noexcept {
        return fixture.SpawnShapeOn<ScopedRecordingActor, BoxComponent>(
            [&](BoxComponent& box) noexcept {
                (void)box.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
                (void)box.SetRelativeLocation(Vec3d(x, y, 0.0));
                configure(box);
            });
    }

    ObjectHandle Box(double x, double y = 0.0) noexcept {
        return Box(x, y, [](BoxComponent&) noexcept {});
    }

    // 모든 채널에 Overlap인 상자다(trigger).
    ObjectHandle Trigger(double x, double y = 0.0) noexcept {
        return Box(x, y, [](BoxComponent& box) noexcept {
            (void)box.SetCollisionResponseToAllChannels(CollisionResponse::Overlap);
        });
    }

    // Spawn한 Actor를 Playing으로 만든다(한 프레임).
    void Settle() noexcept {
        fixture.Step(1);
    }

    Result<bool> Move(ObjectHandle component, const Vec3d& delta, bool sweep = true,
                      const MoveOptions& options = {}) noexcept {
        Result<bool> moved = Result<bool>::Failure(ErrorCode::NotFound);
        (void)GetWorld().With<PrimitiveComponent>(
            component, [&](PrimitiveComponent& primitive) noexcept {
                moved = primitive.MoveComponent(delta, primitive.WorldQuaternion(), sweep, nullptr,
                                                options);
                return Result<void>::Success();
            });
        return moved;
    }

    Result<bool> Turn(ObjectHandle component, const Quatd& rotation) noexcept {
        Result<bool> moved = Result<bool>::Failure(ErrorCode::NotFound);
        (void)GetWorld().With<PrimitiveComponent>(
            component, [&](PrimitiveComponent& primitive) noexcept {
                moved = primitive.MoveComponent(Vec3d::Zero(), rotation, true, nullptr, {});
                return Result<void>::Success();
            });
        return moved;
    }

    Vec3d Location(ObjectHandle component) noexcept {
        return fixture.ComponentPose(component).translation;
    }

    Vec3d BodyLocation(ObjectHandle component) noexcept {
        return fixture.Kinematics(component).location;
    }

    ObjectHandle Owner(ObjectHandle component) noexcept {
        auto owner = GetWorld().With<Component>(
            component, [](Component& value) noexcept { return value.GetOwner(); });
        return owner ? owner.Value() : ObjectHandle{};
    }

    bool Overlapping(ObjectHandle component, ObjectHandle other) noexcept {
        auto found = GetWorld().With<PrimitiveComponent>(
            component, [other](PrimitiveComponent& primitive) noexcept {
                return primitive.IsOverlappingComponent(other);
            });
        return found && found.Value();
    }

    // 막는 hit 기록에서 actor가 자기 이동으로 받은 index번째 상대 Actor다.
    static ObjectHandle HitOther(ObjectHandle actor, int index) noexcept {
        int seen = 0;
        for (int at = 0; at < ScopedRecordingActor::count && at < MaxRecords; ++at) {
            const EventRecord& record = ScopedRecordingActor::records[at];
            if (record.kind == 'H' && record.actor == actor && record.selfMoved) {
                if (seen == index) {
                    return record.other;
                }

                ++seen;
            }
        }

        return {};
    }

    ScopedLog log;
    LogInstallScope installed;
    BodyWorldFixture fixture;
    TypeRegistrationToken token;
    TypeRegistrationToken reenteringToken;
    bool registered = false;
    bool reenteringRegistered = false;
    bool started = false;
};

bool NearX(const Vec3d& value, double x, double tolerance = MoveTolerance) noexcept {
    return Near(value.x, x, tolerance);
}

} // namespace

// 11.3.8절 1: 미루는 동안 컴포넌트·부착 자식 위치는 새 값이고 body는 옛 자세다. 끝나면 body가
// 따라간다.
TEST(ScopedMovement_BodiesFollowAtEnd) {
    ScopedScene scene;
    REQUIRE(scene.started);
    ObjectHandle parent;
    ObjectHandle child;
    REQUIRE((scene.fixture.SpawnAttached<BoxComponent, BoxComponent>(
        parent, child, [](BoxComponent&) noexcept {},
        [](BoxComponent& box) noexcept {
            (void)box.SetRelativeLocation(Vec3d(ChildX, 0.0, 0.0));
        })));
    {
        ScopedMovementUpdate scope(scene.GetWorld(), parent);
        CHECK(scope.IsDeferringUpdates());
        CHECK(scope.GetComponent() == parent);
        REQUIRE(scene.Move(parent, Vec3d(Shift, 0.0, 0.0), false));
        REQUIRE(scene.Move(parent, Vec3d(Shift, 0.0, 0.0), false));
        CHECK(NearX(scene.Location(parent), Shift * 2.0));
        CHECK(NearX(scene.Location(child), ChildX + Shift * 2.0));
        CHECK(NearX(scene.BodyLocation(parent), 0.0));
        CHECK(NearX(scene.BodyLocation(child), ChildX));
        CHECK(scope.IsTransformDirty());
        CHECK(scope.HasMoved(false));
        CHECK(NearX(scope.GetInitialTransform().translation, 0.0));
        auto deferring =
            scene.GetWorld().With<SceneComponent>(parent, [](SceneComponent& value) noexcept {
                return value.IsDeferringMovementUpdates() &&
                       value.GetCurrentScopedMovementDepth() == 1;
            });
        CHECK((deferring && deferring.Value()));
    }

    CHECK(NearX(scene.BodyLocation(parent), Shift * 2.0));
    CHECK(NearX(scene.BodyLocation(child), ChildX + Shift * 2.0));
    auto ended = scene.GetWorld().With<SceneComponent>(parent, [](SceneComponent& value) noexcept {
        return !value.IsDeferringMovementUpdates() && value.GetCurrentScopedMovementDepth() == 0;
    });
    CHECK((ended && ended.Value()));
    CHECK(scene.log.ContractErrors() == 0);
}

// 11.3.8절 2: 지나가며 겹친 표적은 범위 안에서 알림이 없고 끝에서 시작·끝이 한 번씩이다. 끝 자리
// 겹침은 시작만이다. 부착 자식의 겹침도 끝에서 갱신된다.
TEST(ScopedMovement_OverlapsUpdateAtEnd) {
    ScopedScene scene;
    REQUIRE(scene.started);
    const ObjectHandle mover = scene.Box(0.0);
    const ObjectHandle passed = scene.Trigger(WallX);
    const ObjectHandle resting = scene.Trigger(WallX, MoveDistance);
    REQUIRE(!mover.IsNull() && !passed.IsNull() && !resting.IsNull());
    scene.Settle();
    const ObjectHandle moverActor = scene.Owner(mover);
    const ObjectHandle passedActor = scene.Owner(passed);
    const ObjectHandle restingActor = scene.Owner(resting);
    {
        const ScopedMovementUpdate scope(scene.GetWorld(), mover);
        auto through = scene.Move(mover, Vec3d(MoveDistance, 0.0, 0.0));
        REQUIRE(through);
        CHECK(through.Value());
        // (200, 0)에서 (100, 200)으로 — 끝에서 resting 안에 머문다.
        REQUIRE(scene.Move(mover, Vec3d(-IntoTrigger, MoveDistance, 0.0)));
        CHECK(ScopedRecordingActor::count == 0);
        CHECK(!scene.Overlapping(mover, passed));
        CHECK(!scene.Overlapping(mover, resting));
    }

    CHECK(ScopedRecordingActor::Count('B', moverActor) == 2);
    CHECK(ScopedRecordingActor::Count('E', moverActor) == 1);
    CHECK(ScopedRecordingActor::Count('B', passedActor) == 1);
    CHECK(ScopedRecordingActor::Count('E', passedActor) == 1);
    CHECK(ScopedRecordingActor::Count('B', restingActor) == 1);
    CHECK(ScopedRecordingActor::Count('E', restingActor) == 0);
    CHECK(!scene.Overlapping(mover, passed));
    CHECK(scene.Overlapping(mover, resting));

    // 부착 자식 Primitive의 겹침도 끝에서 갱신된다(자식은 sweep하지 않는다).
    ObjectHandle parent;
    ObjectHandle child;
    REQUIRE((scene.fixture.SpawnAttached<BoxComponent, BoxComponent>(
        parent, child,
        [](BoxComponent& box) noexcept {
            (void)box.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
            (void)box.SetRelativeLocation(Vec3d(0.0, -MoveDistance * 2.0, 0.0));
        },
        [](BoxComponent& box) noexcept {
            (void)box.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
            (void)box.SetRelativeLocation(Vec3d(-WallX, 0.0, 0.0));
        })));
    const ObjectHandle childTrigger = scene.Trigger(0.0, -MoveDistance * 2.0);
    REQUIRE(!childTrigger.IsNull());
    scene.Settle();
    {
        const ScopedMovementUpdate scope(scene.GetWorld(), parent);
        REQUIRE(scene.Move(parent, Vec3d(WallX, 0.0, 0.0), false));
        CHECK(!scene.Overlapping(child, childTrigger));
    }

    CHECK(scene.Overlapping(child, childTrigger));
}

// 11.3.8절 3: 막는 hit는 범위 안에서 없고 끝에서 한 번이다. 범위 안에서 상대 응답이 Overlap이
// 되거나 상대가 NoCollision이 되면 끝에서 내지 않는다.
TEST(ScopedMovement_BlockingHitsAtEnd) {
    ScopedScene scene;
    REQUIRE(scene.started);
    const ObjectHandle mover = scene.Box(0.0);
    const ObjectHandle wall = scene.Box(WallX);
    REQUIRE(!mover.IsNull() && !wall.IsNull());
    scene.Settle();
    const ObjectHandle moverActor = scene.Owner(mover);
    const ObjectHandle wallActor = scene.Owner(wall);
    {
        const ScopedMovementUpdate scope(scene.GetWorld(), mover);
        REQUIRE(scene.Move(mover, Vec3d(MoveDistance, 0.0, 0.0)));
        CHECK(NearX(scene.Location(mover), StoppedX, StopTolerance));
        CHECK(ScopedRecordingActor::count == 0);
    }

    CHECK(ScopedRecordingActor::Count('H', moverActor) == 1);
    CHECK(ScopedScene::HitOther(moverActor, 0) == wallActor);

    // 응답을 Overlap으로 바꾸면 미룬 hit는 내지 않는다.
    ScopedRecordingActor::Reset();
    REQUIRE(scene.Move(mover, Vec3d(-WallX, 0.0, 0.0), false));
    {
        const ScopedMovementUpdate scope(scene.GetWorld(), mover);
        REQUIRE(scene.Move(mover, Vec3d(MoveDistance, 0.0, 0.0)));
        REQUIRE(scene.GetWorld().With<PrimitiveComponent>(
            wall, [](PrimitiveComponent& primitive) noexcept {
                return primitive.SetCollisionResponseToChannel(CollisionChannel::WorldStatic,
                                                               CollisionResponse::Overlap);
            }));
    }

    CHECK(ScopedRecordingActor::Count('H', moverActor) == 0);

    // 상대가 NoCollision이 되어도 내지 않는다.
    REQUIRE(
        scene.GetWorld().With<PrimitiveComponent>(wall, [](PrimitiveComponent& primitive) noexcept {
            return primitive.SetCollisionResponseToChannel(CollisionChannel::WorldStatic,
                                                           CollisionResponse::Block);
        }));
    REQUIRE(scene.Move(mover, Vec3d(-WallX, 0.0, 0.0), false));
    ScopedRecordingActor::Reset();
    {
        const ScopedMovementUpdate scope(scene.GetWorld(), mover);
        REQUIRE(scene.Move(mover, Vec3d(MoveDistance, 0.0, 0.0)));
        CHECK(NearX(scene.Location(mover), StoppedX, StopTolerance));
        REQUIRE(scene.GetWorld().With<PrimitiveComponent>(
            wall, [](PrimitiveComponent& primitive) noexcept {
                return primitive.SetCollisionEnabled(CollisionEnabled::NoCollision);
            }));
    }

    CHECK(ScopedRecordingActor::Count('H', moverActor) == 0);
    CHECK(scene.log.ContractErrors() == 0);
}

// 11.3.8절 3: 앞선 hit 알림이 컴포넌트를 파괴하면 남은 hit를 내지 않는다. 발행 중 알림이 같은
// 컴포넌트에 새 범위를 열고 옮겨도 목록이 섞이지 않는다(새 범위 hit가 그 끝에서 한 번, 남은 hit가
// 그 뒤 한 번).
TEST(ScopedMovement_HitDispatchDestroysOrReenters) {
    ScopedScene scene;
    REQUIRE(scene.started);
    // 벽 A는 +x, 벽 B는 A 앞에 멈춘 자리에서 +y, 벽 C는 B 앞에 멈춘 자리에서 −x에 있다.
    const ObjectHandle mover = scene.Box(0.0);
    const ObjectHandle wallA = scene.Box(WallX);
    const ObjectHandle wallB = scene.Box(StoppedX, WallX);
    const ObjectHandle wallC = scene.Box(-WallX * 0.6, StoppedX);
    REQUIRE(!mover.IsNull() && !wallA.IsNull() && !wallB.IsNull() && !wallC.IsNull());
    scene.Settle();
    const ObjectHandle moverActor = scene.Owner(mover);
    const ObjectHandle actorA = scene.Owner(wallA);
    const ObjectHandle actorB = scene.Owner(wallB);
    const ObjectHandle actorC = scene.Owner(wallC);

    ScopedRecordingActor::reenterTarget = mover;
    ScopedRecordingActor::reenterDelta = Vec3d(-MoveDistance, 0.0, 0.0);
    {
        const ScopedMovementUpdate scope(scene.GetWorld(), mover);
        REQUIRE(scene.Move(mover, Vec3d(MoveDistance, 0.0, 0.0)));
        REQUIRE(scene.Move(mover, Vec3d(0.0, MoveDistance, 0.0)));
        CHECK(ScopedRecordingActor::count == 0);
    }

    CHECK(ScopedRecordingActor::Count('H', moverActor) == 3);
    CHECK(ScopedScene::HitOther(moverActor, 0) == actorA);
    CHECK(ScopedScene::HitOther(moverActor, 1) == actorC);
    CHECK(ScopedScene::HitOther(moverActor, 2) == actorB);
    auto settled = scene.GetWorld().With<SceneComponent>(mover, [](SceneComponent& value) noexcept {
        return value.GetCurrentScopedMovementDepth() == 0;
    });
    CHECK((settled && settled.Value()));

    // 첫 hit 알림이 파괴하면 둘째 hit는 없다.
    const ObjectHandle victim = scene.Box(0.0, -WallX * 3.0);
    const ObjectHandle wallD = scene.Box(WallX, -WallX * 3.0);
    const ObjectHandle wallE = scene.Box(StoppedX, -WallX * 2.0);
    REQUIRE(!victim.IsNull() && !wallD.IsNull() && !wallE.IsNull());
    scene.Settle();
    const ObjectHandle victimActor = scene.Owner(victim);
    ScopedRecordingActor::Reset();
    ScopedRecordingActor::destroyTarget = victim;
    {
        const ScopedMovementUpdate scope(scene.GetWorld(), victim);
        REQUIRE(scene.Move(victim, Vec3d(MoveDistance, 0.0, 0.0)));
        REQUIRE(scene.Move(victim, Vec3d(0.0, MoveDistance, 0.0)));
    }

    CHECK(ScopedRecordingActor::Count('H', victimActor) == 1);
    CHECK(ScopedScene::HitOther(victimActor, 0) == scene.Owner(wallD));
    CHECK(scene.log.ContractErrors() == 0);
}

// 11.3.8절 4: RevertMove는 시작 자리로 돌리고 겹침·hit 알림이 없다. 안쪽 범위의 RevertMove는 바깥
// 몫을 남긴다. 안쪽이 살아 있을 때 바깥 범위 RevertMove는 Error·무동작이다.
TEST(ScopedMovement_RevertMove) {
    ScopedScene scene;
    REQUIRE(scene.started);
    const ObjectHandle mover = scene.Box(0.0);
    const ObjectHandle wallA = scene.Box(WallX);
    const ObjectHandle trigger = scene.Trigger(StoppedX, WallX);
    REQUIRE(!mover.IsNull() && !wallA.IsNull() && !trigger.IsNull());
    scene.Settle();
    const ObjectHandle moverActor = scene.Owner(mover);
    {
        ScopedMovementUpdate scope(scene.GetWorld(), mover);
        REQUIRE(scene.Move(mover, Vec3d(MoveDistance, 0.0, 0.0)));
        REQUIRE(scene.Move(mover, Vec3d(0.0, MoveDistance, 0.0)));
        scope.RevertMove();
        CHECK(NearX(scene.Location(mover), 0.0));
        CHECK(Near(scene.Location(mover).y, 0.0, MoveTolerance));
        CHECK(!scope.IsTransformDirty());
        CHECK(!scope.HasMoved());
        CHECK(scope.GetTeleport() == TeleportMode::None);
    }

    CHECK(ScopedRecordingActor::count == 0);
    CHECK(NearX(scene.BodyLocation(mover), 0.0));

    // 안쪽 범위의 RevertMove는 안쪽 몫(벽 B hit)만 버린다.
    const ObjectHandle wallB = scene.Box(StoppedX, -WallX);
    REQUIRE(!wallB.IsNull());
    scene.Settle();
    {
        const ScopedMovementUpdate outer(scene.GetWorld(), mover);
        REQUIRE(scene.Move(mover, Vec3d(MoveDistance, 0.0, 0.0)));
        const double outerX = scene.Location(mover).x;
        {
            ScopedMovementUpdate inner(scene.GetWorld(), mover);
            REQUIRE(scene.Move(mover, Vec3d(0.0, -MoveDistance, 0.0)));
            CHECK(scene.Location(mover).y < 0.0);
            inner.RevertMove();
        }

        CHECK(NearX(scene.Location(mover), outerX));
        CHECK(Near(scene.Location(mover).y, 0.0, MoveTolerance));
    }

    CHECK(ScopedRecordingActor::Count('H', moverActor) == 1);
    CHECK(ScopedScene::HitOther(moverActor, 0) == scene.Owner(wallA));
    CHECK(NearX(scene.BodyLocation(mover), StoppedX, StopTolerance));

    // 안쪽이 살아 있을 때 바깥 RevertMove는 Error이고 아무것도 하지 않는다.
    REQUIRE(scene.Move(mover, Vec3d(-StoppedX, 0.0, 0.0), false));
    const double before = scene.Location(mover).x;
    {
        ScopedMovementUpdate outer(scene.GetWorld(), mover);
        REQUIRE(scene.Move(mover, Vec3d(-Shift, 0.0, 0.0), false));
        {
            const ScopedMovementUpdate inner(scene.GetWorld(), mover);
            REQUIRE(scene.Move(mover, Vec3d(-Shift, 0.0, 0.0), false));
            outer.RevertMove();
            CHECK(NearX(scene.Location(mover), before - Shift * 2.0));
        }

        CHECK(scene.log.ContractErrors() == 1);
        outer.RevertMove();
        CHECK(NearX(scene.Location(mover), before));
    }

    CHECK(NearX(scene.BodyLocation(mover), before));
    CHECK(scene.log.ContractErrors() == 1);
}

// 11.3.9절: 알림을 쥐어도 body는 바로 움직여 서로의 지금 자리에 부딪친다. 끝나면 마지막 자리에서
// 처음과 달라진 겹침만 알린다.
TEST(MovementEventHold_TellsOnlyWhatChangedAtTheEnd) {
    ScopedScene scene;
    REQUIRE(scene.started);
    const ObjectHandle mover = scene.Box(0.0);
    const ObjectHandle passed = scene.Trigger(WallX);
    const ObjectHandle resting = scene.Trigger(WallX, MoveDistance);
    const ObjectHandle wall = scene.Box(MoveDistance + WallX);
    REQUIRE((!mover.IsNull() && !passed.IsNull() && !resting.IsNull() && !wall.IsNull()));
    scene.Settle();
    const ObjectHandle moverActor = scene.Owner(mover);
    for (int turn = 0; turn < 2; ++turn) {
        // 둘째는 겹친 채 시작해 밖을 돌아 제자리로 온다. 아무것도 달라지지 않는다.
        ScopedRecordingActor::Reset();
        {
            MovementEventHold held(scene.GetWorld());
            if (turn != 0) {
                REQUIRE(scene.Move(mover, Vec3d(-IntoTrigger, -MoveDistance, 0.0), false));
            }

            // passed를 지나 벽까지 간다.
            REQUIRE(scene.Move(mover, Vec3d(MoveDistance * 2.0, 0.0, 0.0)));
            CHECK(NearX(scene.BodyLocation(mover), scene.Location(mover).x));
            CHECK(scene.Location(mover).x < MoveDistance + WallX);
            // 벽이 비켜난 자리까지 더 간다.
            REQUIRE(scene.Move(wall, Vec3d(Shift, 0.0, 0.0), false));
            const double stopped = scene.Location(mover).x;
            REQUIRE(scene.Move(mover, Vec3d(MoveDistance, 0.0, 0.0)));
            CHECK(NearX(scene.Location(mover), stopped + Shift, StopTolerance));
            REQUIRE(scene.Move(wall, Vec3d(-Shift, 0.0, 0.0), false));
            REQUIRE(scene.Move(mover, Vec3d(WallX - scene.Location(mover).x, MoveDistance, 0.0),
                               false));
            CHECK(ScopedRecordingActor::count == 0);
        }

        CHECK(ScopedRecordingActor::Count('H', moverActor) == 0);
        CHECK(ScopedRecordingActor::Count('B', moverActor) == (turn == 0 ? 1 : 0));
        CHECK(ScopedRecordingActor::Count('E', moverActor) == 0);
        CHECK((scene.Overlapping(mover, resting) && !scene.Overlapping(mover, passed)));
    }

    // 함께 옮긴 둘의 겹침은 그대로다.
    const ObjectHandle follower = scene.Trigger(WallX, MoveDistance);
    REQUIRE(!follower.IsNull());
    scene.Settle();
    CHECK(scene.Overlapping(mover, follower));
    ScopedRecordingActor::Reset();
    {
        MovementEventHold held(scene.GetWorld());
        REQUIRE(scene.Move(mover, Vec3d(0.0, MoveDistance, 0.0), false));
        REQUIRE(scene.Move(follower, Vec3d(0.0, MoveDistance, 0.0), false));
    }

    CHECK(scene.Overlapping(mover, follower));
    CHECK(ScopedRecordingActor::Count('B', moverActor) == 0);
    CHECK(ScopedRecordingActor::Count('E', moverActor) == 1); // resting뿐이다

    // 놓은 뒤의 이동은 보통대로 알린다. 안쪽 것은 아무것도 하지 않는다.
    REQUIRE(scene.Move(mover, Vec3d(-WallX, -MoveDistance * 2.0, 0.0), false));
    ScopedRecordingActor::Reset();
    {
        MovementEventHold held(scene.GetWorld());
        {
            MovementEventHold inner(scene.GetWorld());
        }

        CHECK(scene.GetWorld().IsHoldingMovementEvents());
        held.Release();
        REQUIRE(scene.Move(mover, Vec3d(MoveDistance * 2.0, 0.0, 0.0)));
        CHECK(ScopedRecordingActor::Count('H', moverActor) == 1);
    }

    CHECK(ScopedRecordingActor::Count('H', moverActor) == 1);
    CHECK(!scene.GetWorld().IsHoldingMovementEvents());
    CHECK(scene.log.ContractErrors() == 0);
}

// 11.3.8절 4: 중첩 없는 Immediate 범위의 RevertMove는 전파·overlap 갱신이 바로 된다. 범위 중 다른
// 부모로 다시 붙였으면 Warning ScopedRevertReparented다.
TEST(ScopedMovement_RevertImmediateAndReparented) {
    ScopedScene scene;
    REQUIRE(scene.started);
    const ObjectHandle mover = scene.Box(0.0);
    const ObjectHandle trigger = scene.Trigger(WallX);
    REQUIRE(!mover.IsNull() && !trigger.IsNull());
    scene.Settle();
    const ObjectHandle moverActor = scene.Owner(mover);
    {
        ScopedMovementUpdate scope(scene.GetWorld(), mover, ScopedUpdateMode::Immediate);
        CHECK(!scope.IsDeferringUpdates());
        CHECK(scope.GetComponent() == mover);
        REQUIRE(scene.Move(mover, Vec3d(IntoTrigger, 0.0, 0.0)));
        CHECK(ScopedRecordingActor::Count('B', moverActor) == 1);
        CHECK(NearX(scene.BodyLocation(mover), IntoTrigger));
        CHECK(scope.IsTransformDirty());
        scope.RevertMove();
        CHECK(ScopedRecordingActor::Count('E', moverActor) == 1);
        CHECK(NearX(scene.Location(mover), 0.0));
        CHECK(NearX(scene.BodyLocation(mover), 0.0));
        CHECK(!scope.IsTransformDirty());
    }

    CHECK(ScopedRecordingActor::Count('B', moverActor) == 1);
    CHECK(ScopedRecordingActor::Count('E', moverActor) == 1);

    // 다시 붙이면 새 부모 기준으로 되돌리고 Warning이다.
    ObjectHandle parent;
    ObjectHandle child;
    REQUIRE((scene.fixture.SpawnAttached<BoxComponent, BoxComponent>(
        parent, child, [](BoxComponent&) noexcept {},
        [](BoxComponent& box) noexcept {
            (void)box.SetRelativeLocation(Vec3d(ChildX, 0.0, 0.0));
        })));
    const ObjectHandle other = scene.Box(0.0, ChildX);
    REQUIRE(!other.IsNull());
    {
        ScopedMovementUpdate scope(scene.GetWorld(), child);
        REQUIRE(scene.Move(child, Vec3d(Shift, 0.0, 0.0), false));
        REQUIRE(scene.GetWorld().With<SceneComponent>(
            child, [other](SceneComponent& value) noexcept { return value.AttachTo(other); }));
        scope.RevertMove();
        CHECK(scene.log.ReparentWarnings() == 1);
        auto relative = scene.GetWorld().With<SceneComponent>(
            child, [](SceneComponent& value) noexcept { return value.RelativeLocation(); });
        REQUIRE(relative);
        CHECK(NearX(relative.Value(), ChildX));
    }

    CHECK(scene.log.ContractErrors() == 0);
}

// 11.3.8절 5: 안쪽 범위 끝에서는 아무 알림이 없고 바깥 끝에서 한 번이다. 미루는 범위 안의
// Immediate는 Deferred가 되고 Error다.
TEST(ScopedMovement_InnerScopesMerge) {
    ScopedScene scene;
    REQUIRE(scene.started);
    const ObjectHandle mover = scene.Box(0.0);
    const ObjectHandle trigger = scene.Trigger(WallX);
    REQUIRE(!mover.IsNull() && !trigger.IsNull());
    scene.Settle();
    const ObjectHandle moverActor = scene.Owner(mover);
    {
        const ScopedMovementUpdate outer(scene.GetWorld(), mover);
        {
            const ScopedMovementUpdate inner(scene.GetWorld(), mover, ScopedUpdateMode::Immediate);
            CHECK(inner.IsDeferringUpdates());
            CHECK(scene.log.ContractErrors() == 1);
            REQUIRE(scene.Move(mover, Vec3d(IntoTrigger, 0.0, 0.0)));
            auto depth =
                scene.GetWorld().With<SceneComponent>(mover, [](SceneComponent& value) noexcept {
                    return value.GetCurrentScopedMovementDepth();
                });
            REQUIRE(depth);
            CHECK(depth.Value() == 2u);
        }

        CHECK(ScopedRecordingActor::count == 0);
        CHECK(NearX(scene.BodyLocation(mover), 0.0));
        CHECK(outer.HasMoved(false));
        CHECK(outer.IsTransformDirty());
    }

    CHECK(ScopedRecordingActor::Count('B', moverActor) == 1);
    CHECK(ScopedRecordingActor::Count('E', moverActor) == 0);
    CHECK(scene.Overlapping(mover, trigger));
    CHECK(NearX(scene.BodyLocation(mover), IntoTrigger));
    CHECK(scene.log.ContractErrors() == 1);
}

// 11.3.8절 6: 범위 안 TeleportPhysics 이동이 있으면 끝의 body 이동이 teleport다(kinematic 속도를
// 만들지 않는다). teleport 없는 범위는 끝의 이동 전체가 속도가 된다. 섞이면 큰 쪽이다.
TEST(ScopedMovement_TeleportAtEnd) {
    ScopedScene scene;
    REQUIRE(scene.started);
    const ObjectHandle mover = scene.Box(0.0);
    REQUIRE(!mover.IsNull());
    scene.Settle();
    MoveOptions teleport;
    teleport.teleport = TeleportMode::TeleportPhysics;
    {
        const ScopedMovementUpdate scope(scene.GetWorld(), mover);
        REQUIRE(scene.Move(mover, Vec3d(Shift, 0.0, 0.0), false));
        CHECK(scope.GetTeleport() == TeleportMode::None);
        REQUIRE(scene.Move(mover, Vec3d(Shift, 0.0, 0.0), false, teleport));
        CHECK(scope.GetTeleport() == TeleportMode::TeleportPhysics);
    }

    scene.fixture.Step(1);
    CHECK(scene.fixture.Kinematics(mover).linearVelocity == Vec3d::Zero());

    {
        const ScopedMovementUpdate scope(scene.GetWorld(), mover);
        REQUIRE(scene.Move(mover, Vec3d(Shift, 0.0, 0.0), false));
        REQUIRE(scene.Move(mover, Vec3d(Shift, 0.0, 0.0), false));
    }

    scene.fixture.Step(1);
    CHECK(Near(scene.fixture.Kinematics(mover).linearVelocity.x, Shift * 2.0 / StepSeconds,
               VelocityTolerance));

    MoveOptions reset;
    reset.teleport = TeleportMode::ResetPhysics;
    {
        const ScopedMovementUpdate outer(scene.GetWorld(), mover);
        {
            const ScopedMovementUpdate inner(scene.GetWorld(), mover);
            REQUIRE(scene.Move(mover, Vec3d(Shift, 0.0, 0.0), false, reset));
            CHECK(inner.GetTeleport() == TeleportMode::ResetPhysics);
        }

        REQUIRE(scene.Move(mover, Vec3d(Shift, 0.0, 0.0), false, teleport));
        CHECK(outer.GetTeleport() == TeleportMode::ResetPhysics);
    }

    scene.fixture.Step(1);
    CHECK(scene.fixture.Kinematics(mover).linearVelocity == Vec3d::Zero());
}

// 11.3.8절 7: null·옛 handle 범위는 아무것도 하지 않고, SceneComponent가 아닌 객체 handle은
// Error다. 범위 중 컴포넌트가 파괴되면 끝에서 아무것도 하지 않는다.
TEST(ScopedMovement_NullStaleWrongAndDestroyed) {
    ScopedScene scene;
    REQUIRE(scene.started);
    const ObjectHandle mover = scene.Box(0.0);
    const ObjectHandle victim = scene.Box(0.0, WallX);
    REQUIRE(!mover.IsNull() && !victim.IsNull());
    scene.Settle();
    {
        ScopedMovementUpdate none(scene.GetWorld(), ObjectHandle{});
        CHECK(!none.IsDeferringUpdates());
        CHECK(none.GetComponent().IsNull());
        REQUIRE(scene.Move(mover, Vec3d(Shift, 0.0, 0.0), false));
        CHECK(NearX(scene.BodyLocation(mover), Shift));
        CHECK(!none.HasMoved());
        CHECK(!none.IsTransformDirty());
        CHECK(none.GetTeleport() == TeleportMode::None);
        none.RevertMove();
        CHECK(NearX(scene.Location(mover), Shift));
    }

    {
        const ScopedMovementUpdate wrong(scene.GetWorld(), scene.Owner(mover));
        CHECK(!wrong.IsDeferringUpdates());
        CHECK(wrong.GetComponent().IsNull());
    }

    CHECK(scene.log.ContractErrors() == 1);

    {
        const ScopedMovementUpdate scope(scene.GetWorld(), victim);
        REQUIRE(scene.Move(victim, Vec3d(Shift, 0.0, 0.0), false));
        REQUIRE(scene.GetWorld().DestroyComponent(victim));
    }

    scene.Settle();
    {
        const ScopedMovementUpdate stale(scene.GetWorld(), victim);
        CHECK(!stale.IsDeferringUpdates());
        CHECK(stale.GetComponent().IsNull());
    }

    // 다른 컴포넌트의 새 범위는 정상이다.
    {
        const ScopedMovementUpdate scope(scene.GetWorld(), mover);
        CHECK(scope.IsDeferringUpdates());
        REQUIRE(scene.Move(mover, Vec3d(Shift, 0.0, 0.0), false));
        CHECK(NearX(scene.BodyLocation(mover), Shift));
    }

    CHECK(NearX(scene.BodyLocation(mover), Shift * 2.0));
    CHECK(scene.log.ContractErrors() == 1);

    // 파괴 정리가 기록을 비운 뒤 같은 컴포넌트에 같은 깊이로 새 범위가 열려도(정리 중 떼기 hook)
    // 옛 범위는 새 범위 기록을 건드리지 않는다(범위 번호 — 11.3.2절): 옛 범위 HasMoved는 거짓,
    // GetTeleport는 None, RevertMove는 아무것도 하지 않는다.
    World& world = scene.GetWorld();
    auto holder = world.SpawnActorDeferred<ScopedRecordingActor>();
    REQUIRE(holder);
    auto anchor = world.AddComponent<BoxComponent>(holder.Value());
    auto probe = world.AddComponent<ReenteringScene>(holder.Value());
    REQUIRE(anchor);
    REQUIRE(probe);
    const ObjectHandle anchorHandle = anchor.Value();
    const ObjectHandle reused = probe.Value();
    REQUIRE(world.With<SceneComponent>(reused, [anchorHandle](SceneComponent& value) noexcept {
        return value.AttachTo(anchorHandle);
    }));
    REQUIRE(world.FinishSpawning(holder.Value()));
    scene.Settle();
    {
        ScopedMovementUpdate first(world, reused);
        REQUIRE(first.IsDeferringUpdates());
        REQUIRE(world.DestroyComponent(reused));
        ReenteringScene::outer = &first;
        // 정리(DetachForDestroy)가 기록을 비운 뒤 떼기 hook이 같은 깊이(1)에 새 범위를 연다.
        scene.Settle();
        CHECK(ReenteringScene::outer == nullptr);
    }

    CHECK(ReenteringScene::detachProbes == 1);
    CHECK(ReenteringScene::innerMoved);
    CHECK(!ReenteringScene::outerMoved);
    CHECK(ReenteringScene::outerTeleport == TeleportMode::None);
    CHECK(Near(ReenteringScene::probedX, Shift, MoveTolerance));
    CHECK(scene.log.ContractErrors() == 1);
}

// 11.3.8절 8: 회전만 바꾼 이동은 끝에서 body 회전을 옮긴다. 갔다가 제자리로 온 이동은 지나며 겹친
// 것만 끝에서 갱신한다. Primitive가 아닌 SceneComponent 범위는 끝에서 자식 겹침을 갱신한다.
TEST(ScopedMovement_RotationRoundTripAndSceneRoot) {
    ScopedScene scene;
    REQUIRE(scene.started);
    const ObjectHandle mover = scene.Box(0.0);
    const ObjectHandle trigger = scene.Trigger(WallX);
    REQUIRE(!mover.IsNull() && !trigger.IsNull());
    scene.Settle();
    const ObjectHandle moverActor = scene.Owner(mover);
    const Quatd yaw =
        Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), math::DegreesToRadians(YawDegrees));
    {
        const ScopedMovementUpdate scope(scene.GetWorld(), mover);
        REQUIRE(scene.Turn(mover, yaw));
        CHECK(AngularDistance(scene.fixture.Kinematics(mover).rotation, Quatd()) <
              RotationTolerance);
        CHECK(scope.IsTransformDirty());
    }

    CHECK(AngularDistance(scene.fixture.Kinematics(mover).rotation, yaw) < RotationTolerance);
    REQUIRE(scene.Turn(mover, Quatd()));

    {
        const ScopedMovementUpdate scope(scene.GetWorld(), mover);
        REQUIRE(scene.Move(mover, Vec3d(MoveDistance, 0.0, 0.0)));
        REQUIRE(scene.Move(mover, Vec3d(-MoveDistance, 0.0, 0.0)));
        CHECK(!scope.IsTransformDirty());
        CHECK(scope.HasMoved());
        CHECK(ScopedRecordingActor::count == 0);
    }

    CHECK(ScopedRecordingActor::Count('B', moverActor) == 1);
    CHECK(ScopedRecordingActor::Count('E', moverActor) == 1);
    CHECK(NearX(scene.BodyLocation(mover), 0.0));

    // SceneComponent 루트에 붙은 상자는 루트 범위 끝에서 겹침을 갱신한다.
    World& world = scene.GetWorld();
    auto actor = world.SpawnActorDeferred<PhysicsTestActor>();
    REQUIRE(actor);
    auto root = world.AddComponent<SceneComponent>(actor.Value());
    auto box = world.AddComponent<BoxComponent>(actor.Value());
    REQUIRE(root);
    REQUIRE(box);
    const ObjectHandle rootHandle = root.Value();
    REQUIRE(world.With<SceneComponent>(rootHandle, [](SceneComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(0.0, -MoveDistance * 2.0, 0.0));
    }));
    REQUIRE(world.With<BoxComponent>(box.Value(), [rootHandle](BoxComponent& value) noexcept {
        (void)value.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
        return value.AttachTo(rootHandle);
    }));
    REQUIRE(world.FinishSpawning(actor.Value()));
    const ObjectHandle rootTrigger = scene.Trigger(WallX, -MoveDistance * 2.0);
    REQUIRE(!rootTrigger.IsNull());
    scene.Settle();
    {
        const ScopedMovementUpdate scope(world, rootHandle);
        CHECK(scope.IsDeferringUpdates());
        REQUIRE(world.With<SceneComponent>(rootHandle, [](SceneComponent& value) noexcept {
            return value.SetRelativeLocation(Vec3d(WallX, -MoveDistance * 2.0, 0.0));
        }));
        CHECK(!scene.Overlapping(box.Value(), rootTrigger));
        CHECK(NearX(scene.BodyLocation(box.Value()), 0.0));
    }

    CHECK(scene.Overlapping(box.Value(), rootTrigger));
    CHECK(NearX(scene.BodyLocation(box.Value()), WallX));
    CHECK(scene.log.ContractErrors() == 0);
}

// 11.3.8절 12: 가장 바깥 범위 끝 전파 중 자식 hook이 같은 컴포넌트에 움직이지 않는 범위를 열었다
// 닫아도, 지나가며 겹친 표적의 시작·끝 알림과 막는 hit 알림은 각각 한 번이다(목록은 전파 전에
// 꺼낸다 — 11.3.5절).
TEST(ScopedMovement_EndPropagationReentry) {
    ScopedScene scene;
    REQUIRE(scene.started);
    World& world = scene.GetWorld();
    auto actor = world.SpawnActorDeferred<ScopedRecordingActor>();
    REQUIRE(actor);
    auto box = world.AddComponent<BoxComponent>(actor.Value());
    auto hook = world.AddComponent<ReenteringScene>(actor.Value());
    REQUIRE(box);
    REQUIRE(hook);
    const ObjectHandle mover = box.Value();
    REQUIRE(world.With<BoxComponent>(mover, [](BoxComponent& value) noexcept {
        return value.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
    }));
    REQUIRE(world.With<SceneComponent>(
        hook.Value(), [mover](SceneComponent& value) noexcept { return value.AttachTo(mover); }));
    REQUIRE(world.FinishSpawning(actor.Value()));
    const ObjectHandle passed = scene.Trigger(WallX);
    // (MoveDistance, 0)에서 +y로 옮기면 막히는 벽이다.
    const ObjectHandle wall = scene.Box(MoveDistance, WallX);
    REQUIRE(!passed.IsNull() && !wall.IsNull());
    scene.Settle();
    const ObjectHandle moverActor = actor.Value();
    const ObjectHandle passedActor = scene.Owner(passed);
    const ObjectHandle wallActor = scene.Owner(wall);
    {
        const ScopedMovementUpdate scope(world, mover);
        REQUIRE(scene.Move(mover, Vec3d(MoveDistance, 0.0, 0.0)));
        REQUIRE(scene.Move(mover, Vec3d(0.0, MoveDistance, 0.0)));
        CHECK(ScopedRecordingActor::count == 0);
        ReenteringScene::armed = true;
    }

    CHECK(ReenteringScene::reentered == 1);
    CHECK(ScopedRecordingActor::Count('B', passedActor) == 1);
    CHECK(ScopedRecordingActor::Count('E', passedActor) == 1);
    CHECK(ScopedRecordingActor::Count('H', moverActor) == 1);
    CHECK(ScopedScene::HitOther(moverActor, 0) == wallActor);
    CHECK(!scene.Overlapping(mover, passed));
    CHECK(scene.log.ContractErrors() == 0);
}

} // namespace scoped_movement_tests_file
