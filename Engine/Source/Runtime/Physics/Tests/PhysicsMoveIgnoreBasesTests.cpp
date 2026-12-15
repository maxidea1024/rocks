// Physics 모듈 PH12c 시험이다(Docs/Design/PhysicsModule 11.4.4절): 이동의 base 무시
// (MoveOptions::ignoreBases — 붙은 Actor 양쪽 방향·조상 둘째 단계·관계 없는 Actor·겹침 유지),
// Actor·SceneComponent IsAttachedTo·IsBasedOnActor, ComponentOverlapComponent(놓는 자리·weld 부분·
// null·Primitive 아님), 이동 저장소 재사용(알림 안 재이동·반복 이동). World·컴포넌트 공개 API만
// 쓰므로 Modular 시험에서도 돈다.
#include "PhysicsBodyFixture.h"

#include <Core/Math/Rotator.h>
#include <Platform/PlatformMath.h>
#include <World/Physics/MoveOptions.h>

using namespace rocks;
namespace physics_move_ignore_bases_tests_file {

using namespace physics_test_support;

namespace {

constexpr double BoxHalf = 10.0;
constexpr double WallX = 100.0;
constexpr double MoveDistance = 200.0;
// 벽(WallX) 앞에 멈춘 이동 상자 중심 x다(맞닿음 80 − pullback).
constexpr double StoppedX = 79.0;
constexpr double StopTolerance = 1.5;
constexpr double MoveTolerance = 0.05;
// 조상 사슬 가운데 Actor를 이동 길에서 비켜 두는 y다.
constexpr double AsideY = 500.0;
// 놓는 자리 시험: 겹치는 x(겹침 5 cm)와 떨어진 x(틈 5 cm)다.
constexpr double PlacedOverlapX = 15.0;
constexpr double PlacedGapX = 25.0;
// 놓는 상자의 지금 자리(표적과 겹친다 — 지금 자세는 보지 않아야 한다).
constexpr double PlacedCurrentX = 5.0;
// 긴 막대(반폭 30·2·2)를 표적 옆 y = 35에 놓는다. 그대로면 비키고 90도 돌리면 겹친다.
constexpr double RodHalfLength = 30.0;
constexpr double RodHalfThickness = 2.0;
constexpr double RodY = 35.0;
constexpr double QuarterTurnDegrees = 90.0;
// weld 시험: 루트 구(반경 SphereRadius) 위 z = 100의 자식 상자와 멀리 둔 탐침 상자다.
constexpr double ChildOffset = 100.0;
constexpr double ProbeX = 500.0;
// 이동 저장소 시험: 두 번째 겹침 상자(y = 500)와 그리로 가는 알림 안 이동이다.
constexpr double SecondTriggerY = 500.0;
constexpr double InnerMoveY = 1000.0;
constexpr int RepeatedPasses = 3;

// 알림 기록 하나다(B 시작 겹침, E 끝 겹침).
struct BaseEventRecord {
    char kind = 0;
    ObjectHandle actor;
    ObjectHandle other;
};

constexpr int MaxBaseRecords = 32;

// 겹침 알림을 기록하고, 정한 Actor와의 시작 겹침에서 자기 컴포넌트를 다시 sweep 이동하는 Actor다.
class BaseRecordingActor final : public Actor {
    ROCKS_NATIVE_TYPE(BaseRecordingActor, Actor, 0x7d2a91c4e6b30f58ull, 0x3e85b0d7a1c94f26ull)

public:
    explicit BaseRecordingActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    void OnBeginOverlap(ObjectHandle other) noexcept override {
        Record('B', other);
        if (other.IsNull() || other != reenterOn || reenterComponent.IsNull()) {
            return;
        }

        // 바깥 이동의 겹침 갱신 중 같은 컴포넌트를 다시 sweep 이동한다(11.4.3절 — 저장소가 섞이지
        // 않아야 한다).
        const ObjectHandle component = reenterComponent;
        reenterComponent = {};
        (void)GetWorld().With<PrimitiveComponent>(
            component, [](PrimitiveComponent& primitive) noexcept {
                return primitive.MoveComponent(reenterDelta, primitive.WorldQuaternion(), true,
                                               nullptr, {});
            });
    }

    void OnEndOverlap(ObjectHandle other) noexcept override {
        Record('E', other);
    }

    void Record(char kind, ObjectHandle other) noexcept {
        if (count < MaxBaseRecords) {
            records[count] = {kind, Handle(), other};
        }

        ++count;
    }

    static inline BaseEventRecord records[MaxBaseRecords];
    static inline int count = 0;
    static inline ObjectHandle reenterOn;
    static inline ObjectHandle reenterComponent;
    static inline Vec3d reenterDelta;

    static void Reset() noexcept {
        count = 0;
        reenterOn = {};
        reenterComponent = {};
        reenterDelta = Vec3d::Zero();
    }

    // actor가 other에게서 받은 kind 알림 수다.
    static int Count(char kind, ObjectHandle actor, ObjectHandle other) noexcept {
        int found = 0;
        for (int index = 0; index < count && index < MaxBaseRecords; ++index) {
            const BaseEventRecord& record = records[index];
            if (record.kind == kind && record.actor == actor && record.other == other) {
                ++found;
            }
        }

        return found;
    }
};

// 기록 Actor 클래스를 등록한 물리 World다. Spawn한 Actor는 Settle 뒤 Playing이다.
struct BaseScene {
    BaseScene() noexcept {
        auto registeredToken = RegisterNativeClass<BaseRecordingActor>(fixture.types);
        registered = registeredToken.IsOk();
        if (registeredToken) {
            token = registeredToken.Value();
        }

        BaseRecordingActor::Reset();
        started = fixture.registered && registered && fixture.world &&
                  fixture.world->Initialize() && fixture.world->BeginPlay();
    }

    ~BaseScene() {
        BaseRecordingActor::Reset();
        if (fixture.world) {
            (void)fixture.world->Shutdown();
        }

        if (registered) {
            CHECK(fixture.types.Unregister(token).IsOk());
        }
    }

    World& GetWorld() noexcept {
        return *fixture.world;
    }

    // at에 반폭 BoxHalf 상자를 기록 Actor의 root로 둔다(기본 응답 — 모두 Block, Movable). Actor
    // 부착 관계(IsAttachedTo)는 root 사슬을 보므로 root를 지정한다.
    template <class Configure>
    ObjectHandle Box(const Vec3d& at, Configure&& configure) noexcept {
        const ObjectHandle box = fixture.SpawnShapeOn<BaseRecordingActor, BoxComponent>(
            [&](BoxComponent& value) noexcept {
                (void)value.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
                (void)value.SetRelativeLocation(at);
                configure(value);
            });
        if (box.IsNull()) {
            return {};
        }

        auto rooted = GetWorld().With<Actor>(
            Owner(box), [box](Actor& actor) noexcept { return actor.SetRootComponent(box); });
        CHECK(rooted);
        return rooted ? box : ObjectHandle{};
    }

    ObjectHandle Box(const Vec3d& at) noexcept {
        return Box(at, [](BoxComponent&) noexcept {});
    }

    // 모든 채널에 Overlap인 상자다(trigger).
    ObjectHandle Trigger(const Vec3d& at) noexcept {
        return Box(at, [](BoxComponent& box) noexcept {
            (void)box.SetCollisionResponseToAllChannels(CollisionResponse::Overlap);
        });
    }

    // 정적 상자다.
    ObjectHandle StaticBox(const Vec3d& at) noexcept {
        return Box(at,
                   [](BoxComponent& box) noexcept { box.SetMobility(ComponentMobility::Static); });
    }

    // child를 parent에 월드 자리를 지켜 붙인다.
    bool Attach(ObjectHandle child, ObjectHandle parent) noexcept {
        return GetWorld()
            .With<SceneComponent>(child,
                                  [parent](SceneComponent& scene) noexcept {
                                      return scene.AttachTo(parent,
                                                            AttachmentRules::KeepWorldTransform());
                                  })
            .IsOk();
    }

    // Spawn한 Actor를 Playing으로 만든다(한 프레임).
    void Settle() noexcept {
        fixture.Step(1);
    }

    Result<bool> Move(ObjectHandle component, const Vec3d& delta,
                      const MoveOptions& options = {}) noexcept {
        Result<bool> moved = Result<bool>::Failure(ErrorCode::NotFound);
        (void)GetWorld().With<PrimitiveComponent>(
            component, [&](PrimitiveComponent& primitive) noexcept {
                moved = primitive.MoveComponent(delta, primitive.WorldQuaternion(), true, nullptr,
                                                options);
                return Result<void>::Success();
            });
        return moved;
    }

    Vec3d Location(ObjectHandle component) noexcept {
        return fixture.ComponentPose(component).translation;
    }

    ObjectHandle Owner(ObjectHandle component) noexcept {
        auto owner = GetWorld().With<Component>(
            component, [](Component& value) noexcept { return value.GetOwner(); });
        return owner ? owner.Value() : ObjectHandle{};
    }

    // actor.IsAttachedTo(other)·IsBasedOnActor(other)다(빌리지 못하면 거짓).
    bool AttachedTo(ObjectHandle actor, ObjectHandle other) noexcept {
        auto found = GetWorld().With<Actor>(
            actor, [other](Actor& value) noexcept { return value.IsAttachedTo(other); });
        return found && found.Value();
    }

    bool BasedOn(ObjectHandle actor, ObjectHandle other) noexcept {
        auto found = GetWorld().With<Actor>(
            actor, [other](Actor& value) noexcept { return value.IsBasedOnActor(other); });
        return found && found.Value();
    }

    // receiver.ComponentOverlapComponent(placed, location, rotation)이다.
    bool OverlapPlaced(ObjectHandle receiver, ObjectHandle placed, const Vec3d& location,
                       const Quatd& rotation = Quatd::Identity()) noexcept {
        auto found = GetWorld().With<PrimitiveComponent>(
            receiver, [&](PrimitiveComponent& primitive) noexcept {
                return primitive.ComponentOverlapComponent(placed, location, rotation);
            });
        return found && found.Value();
    }

    BodyWorldFixture fixture;
    TypeRegistrationToken token;
    bool registered = false;
    bool started = false;
};

// 이동 Actor와 벽 Actor의 관계다.
enum class BaseRelation : uint8 {
    // 관계 없음.
    None,
    // 이동 Actor root가 벽 root에 붙었다.
    MoverOnWall,
    // 이동 Actor root가 가운데 Actor에, 가운데 Actor root가 벽 root에 붙었다(조상 둘째 단계).
    MoverOnMiddleOnWall,
    // 벽 Actor root가 이동 Actor root에 붙었다(반대 방향).
    WallOnMover,
};

// 준비·이동이 실패한 MoveIntoWall 값이다(어느 기대 x와도 멀다).
constexpr double MoveFailed = -1.0e6;

// relation으로 놓은 이동 상자(원점)를 +x로 MoveDistance sweep 이동한 끝 x다(벽은 WallX). 준비나
// 이동이 실패하면 기록하고 MoveFailed다.
double MoveIntoWall(BaseRelation relation, bool ignoreBases) noexcept {
    BaseScene scene;
    const bool wallMoves = relation == BaseRelation::WallOnMover;
    const ObjectHandle wall = !scene.started ? ObjectHandle{}
                              : wallMoves    ? scene.Box(Vec3d(WallX, 0.0, 0.0))
                                             : scene.StaticBox(Vec3d(WallX, 0.0, 0.0));
    const ObjectHandle mover = scene.started ? scene.Box(Vec3d::Zero()) : ObjectHandle{};
    bool ready = !wall.IsNull() && !mover.IsNull();
    switch (relation) {
    case BaseRelation::None:
        break;
    case BaseRelation::MoverOnWall:
        ready = ready && scene.Attach(mover, wall);
        break;
    case BaseRelation::MoverOnMiddleOnWall: {
        const ObjectHandle middle = ready ? scene.Box(Vec3d(0.0, AsideY, 0.0)) : ObjectHandle{};
        ready =
            ready && !middle.IsNull() && scene.Attach(middle, wall) && scene.Attach(mover, middle);
        break;
    }
    case BaseRelation::WallOnMover:
        ready = ready && scene.Attach(wall, mover);
        break;
    }

    CHECK(ready);
    if (!ready) {
        return MoveFailed;
    }

    scene.Settle();
    MoveOptions options;
    options.ignoreBases = ignoreBases;
    const bool moved = scene.Move(mover, Vec3d(MoveDistance, 0.0, 0.0), options).IsOk();
    CHECK(moved);
    return moved ? scene.Location(mover).x : MoveFailed;
}

} // namespace

// 11.4.4절 1: ignoreBases면 이동 Actor가 붙은 Actor(조상 둘째 단계 포함)·이동 Actor에 붙은 Actor의
// 막는 hit를 지나가고, 관계 없는 Actor에는 막힌다. ignoreBases가 거짓이면 붙은 Actor에도 막힌다.
TEST(PhysicsMove_IgnoreBasesSkipsBaseRelatedBlocks) {
    const BaseRelation related[] = {BaseRelation::MoverOnWall, BaseRelation::MoverOnMiddleOnWall,
                                    BaseRelation::WallOnMover};
    for (const BaseRelation relation : related) {
        CHECK(Near(MoveIntoWall(relation, true), MoveDistance, MoveTolerance));
        CHECK(Near(MoveIntoWall(relation, false), StoppedX, StopTolerance));
    }

    CHECK(Near(MoveIntoWall(BaseRelation::None, true), StoppedX, StopTolerance));
    CHECK(Near(MoveIntoWall(BaseRelation::None, false), StoppedX, StopTolerance));
}

// 11.4.4절 1: base Actor의 겹침은 거르지 않는다(UE — 겹침은 여전히 필요하다). 붙은 trigger를
// 지나가는 ignoreBases 이동은 시작·끝 겹침 알림을 한 번씩 낸다.
TEST(PhysicsMove_IgnoreBasesKeepsBaseOverlaps) {
    BaseScene scene;
    REQUIRE(scene.started);
    const ObjectHandle trigger = scene.Trigger(Vec3d(WallX, 0.0, 0.0));
    const ObjectHandle mover = scene.Box(Vec3d::Zero());
    REQUIRE(!trigger.IsNull() && !mover.IsNull());
    REQUIRE(scene.Attach(mover, trigger));
    scene.Settle();
    const ObjectHandle moverActor = scene.Owner(mover);
    const ObjectHandle triggerActor = scene.Owner(trigger);

    MoveOptions options;
    options.ignoreBases = true;
    REQUIRE(scene.Move(mover, Vec3d(MoveDistance, 0.0, 0.0), options));
    CHECK(Near(scene.Location(mover).x, MoveDistance, MoveTolerance));
    CHECK(BaseRecordingActor::Count('B', moverActor, triggerActor) == 1);
    CHECK(BaseRecordingActor::Count('E', moverActor, triggerActor) == 1);
}

// 11.4.4절 2: IsAttachedTo는 root 부모 사슬(둘째 단계 포함)이고 반대 방향·자기 자신·root 없음·
// 상대 root 없음·null은 거짓이다. Actor 기본 IsBasedOnActor는 IsAttachedTo다.
TEST(PhysicsMove_IsAttachedToWalksRootChain) {
    BaseScene scene;
    REQUIRE(scene.started);
    const ObjectHandle wall = scene.StaticBox(Vec3d(WallX, 0.0, 0.0));
    const ObjectHandle middle = scene.Box(Vec3d(0.0, AsideY, 0.0));
    const ObjectHandle mover = scene.Box(Vec3d::Zero());
    REQUIRE(!wall.IsNull() && !middle.IsNull() && !mover.IsNull());
    REQUIRE(scene.Attach(middle, wall));
    REQUIRE(scene.Attach(mover, middle));
    auto empty = scene.GetWorld().SpawnActorDeferred<BaseRecordingActor>();
    REQUIRE(empty);
    REQUIRE(scene.GetWorld().FinishSpawning(empty.Value()));
    scene.Settle();
    const ObjectHandle wallActor = scene.Owner(wall);
    const ObjectHandle middleActor = scene.Owner(middle);
    const ObjectHandle moverActor = scene.Owner(mover);
    const ObjectHandle rootless = empty.Value();

    CHECK(scene.AttachedTo(moverActor, middleActor));
    CHECK(scene.AttachedTo(moverActor, wallActor));
    CHECK(scene.AttachedTo(middleActor, wallActor));
    CHECK(!scene.AttachedTo(wallActor, moverActor));
    CHECK(!scene.AttachedTo(middleActor, moverActor));
    CHECK(!scene.AttachedTo(moverActor, moverActor));
    CHECK(!scene.AttachedTo(rootless, wallActor));
    CHECK(!scene.AttachedTo(moverActor, rootless));
    CHECK(!scene.AttachedTo(moverActor, ObjectHandle{}));
    CHECK(scene.BasedOn(moverActor, wallActor));
    CHECK(!scene.BasedOn(wallActor, moverActor));

    // SceneComponent 사슬도 같다.
    auto componentChain =
        scene.GetWorld().With<SceneComponent>(mover, [&](SceneComponent& value) noexcept {
            return value.IsAttachedTo(wall) && value.IsAttachedTo(middle) &&
                   !value.IsAttachedTo(mover) && !value.IsAttachedTo(ObjectHandle{});
        });
    CHECK(componentChain && componentChain.Value());
}

// 11.4.4절 3: 다른 컴포넌트를 주어진 자리에 놓아 잰다(지금 자세는 보지 않는다). 놓는 쪽 회전을
// 쓴다. null·Primitive 아님은 거짓이다.
TEST(PhysicsMove_ComponentOverlapComponentPlacesOther) {
    BaseScene scene;
    REQUIRE(scene.started);
    const ObjectHandle target = scene.StaticBox(Vec3d::Zero());
    const ObjectHandle placed = scene.Box(Vec3d(PlacedCurrentX, 0.0, 0.0));
    const ObjectHandle rod = scene.Box(Vec3d(0.0, AsideY, 0.0), [](BoxComponent& box) noexcept {
        (void)box.SetBoxExtent(Vec3d(RodHalfLength, RodHalfThickness, RodHalfThickness));
    });
    REQUIRE(!target.IsNull() && !placed.IsNull() && !rod.IsNull());
    scene.Settle();

    CHECK(scene.OverlapPlaced(target, placed, Vec3d(PlacedOverlapX, 0.0, 0.0)));
    CHECK(!scene.OverlapPlaced(target, placed, Vec3d(PlacedGapX, 0.0, 0.0)));
    // 지금 겹쳐 있어도 먼 자리에 놓으면 거짓이다.
    CHECK(!scene.OverlapPlaced(target, placed, Vec3d(MoveDistance, 0.0, 0.0)));
    // 받는 쪽과 놓는 쪽을 바꿔도 같다(대칭인 상자).
    CHECK(scene.OverlapPlaced(placed, target, Vec3d(PlacedCurrentX + PlacedOverlapX, 0.0, 0.0)));

    const Quatd quarterTurn = Rotator<double>(0.0, QuarterTurnDegrees, 0.0).ToQuaternion();
    CHECK(!scene.OverlapPlaced(target, rod, Vec3d(0.0, RodY, 0.0)));
    CHECK(scene.OverlapPlaced(target, rod, Vec3d(0.0, RodY, 0.0), quarterTurn));

    CHECK(!scene.OverlapPlaced(target, ObjectHandle{}, Vec3d::Zero()));
    CHECK(!scene.OverlapPlaced(target, scene.Owner(placed), Vec3d::Zero()));
    // 비유한 자리·0 회전은 거짓이다(로그 없음).
    const double infinity = platform::PlatformMath::Infinity<double>();
    CHECK(!scene.OverlapPlaced(target, placed, Vec3d(infinity, 0.0, 0.0)));
    CHECK(!scene.OverlapPlaced(target, placed, Vec3d::Zero(), Quatd(0.0, 0.0, 0.0, 0.0)));
}

// 11.4.4절 3: weld 자식은 놓는 쪽·받는 쪽 모두 자기 원소만이다.
TEST(PhysicsMove_ComponentOverlapComponentWeldParts) {
    BaseScene scene;
    REQUIRE(scene.started);
    ObjectHandle root;
    ObjectHandle child;
    const bool spawned = scene.fixture.SpawnAttached<SphereComponent, BoxComponent>(
        root, child,
        [](SphereComponent& sphere) noexcept {
            (void)sphere.SetSphereRadius(static_cast<float>(SphereRadius));
            sphere.SetSimulatePhysics(true);
            sphere.SetEnableGravity(false);
        },
        [](BoxComponent& box) noexcept {
            (void)box.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
            (void)box.SetRelativeLocation(Vec3d(0.0, 0.0, ChildOffset));
            box.SetAutoWeld(true);
        });
    REQUIRE(spawned);
    const ObjectHandle probe = scene.StaticBox(Vec3d(ProbeX, 0.0, 0.0));
    REQUIRE(!probe.IsNull());
    scene.Settle();
    bool welded = false;
    REQUIRE(Apply<PrimitiveComponent>(scene.GetWorld(), child, [&](PrimitiveComponent& primitive) {
        welded = primitive.IsWelded();
    }));
    REQUIRE(welded);

    // 받는 쪽: 자식 자리에 놓은 탐침은 자식만, 루트 자리에 놓은 탐침은 루트만 겹친다.
    const Vec3d atChild(0.0, 0.0, ChildOffset);
    CHECK(scene.OverlapPlaced(child, probe, atChild));
    CHECK(!scene.OverlapPlaced(child, probe, Vec3d::Zero()));
    CHECK(scene.OverlapPlaced(root, probe, Vec3d::Zero()));
    CHECK(!scene.OverlapPlaced(root, probe, atChild));

    // 놓는 쪽: 자식은 자기 상자만 놓인다(루트 구는 따라오지 않는다). 루트는 자기 구만 놓인다.
    const Vec3d atProbe(ProbeX, 0.0, 0.0);
    const Vec3d belowProbe(ProbeX, 0.0, -ChildOffset);
    CHECK(scene.OverlapPlaced(probe, child, atProbe));
    CHECK(!scene.OverlapPlaced(probe, child, Vec3d(ProbeX, 0.0, ChildOffset)));
    CHECK(scene.OverlapPlaced(probe, root, atProbe));
    CHECK(!scene.OverlapPlaced(probe, root, belowProbe));
}

// 11.4.4절 4: 지나친 겹침의 시작 알림이 같은 컴포넌트를 다시 sweep 이동해도 두 이동의 겹침 알림이
// 각각 한 번씩이다(저장소가 섞이지 않는다). 같은 이동을 되풀이해도 알림이 같다.
TEST(PhysicsMove_ScratchReuseKeepsMovesApart) {
    BaseScene scene;
    REQUIRE(scene.started);
    const ObjectHandle first = scene.Trigger(Vec3d(WallX, 0.0, 0.0));
    const ObjectHandle second = scene.Trigger(Vec3d(MoveDistance, SecondTriggerY, 0.0));
    const ObjectHandle mover = scene.Box(Vec3d::Zero());
    REQUIRE(!first.IsNull() && !second.IsNull() && !mover.IsNull());
    scene.Settle();
    const ObjectHandle moverActor = scene.Owner(mover);
    const ObjectHandle firstActor = scene.Owner(first);
    const ObjectHandle secondActor = scene.Owner(second);

    BaseRecordingActor::reenterOn = firstActor;
    BaseRecordingActor::reenterComponent = mover;
    BaseRecordingActor::reenterDelta = Vec3d(0.0, InnerMoveY, 0.0);
    REQUIRE(scene.Move(mover, Vec3d(MoveDistance, 0.0, 0.0)));
    CHECK(BaseRecordingActor::reenterComponent.IsNull());
    CHECK(Near(scene.Location(mover).x, MoveDistance, MoveTolerance));
    CHECK(Near(scene.Location(mover).y, InnerMoveY, MoveTolerance));
    CHECK(BaseRecordingActor::Count('B', moverActor, firstActor) == 1);
    CHECK(BaseRecordingActor::Count('E', moverActor, firstActor) == 1);
    CHECK(BaseRecordingActor::Count('B', moverActor, secondActor) == 1);
    CHECK(BaseRecordingActor::Count('E', moverActor, secondActor) == 1);

    // 같은 trigger를 오가며 되풀이해 지나간다: 지날 때마다 시작·끝 한 번씩이다.
    BaseRecordingActor::Reset();
    REQUIRE(scene.Move(mover, Vec3d(0.0, -InnerMoveY, 0.0)));
    REQUIRE(scene.Move(mover, Vec3d(-MoveDistance, 0.0, 0.0)));
    BaseRecordingActor::Reset();
    for (int pass = 0; pass < RepeatedPasses; ++pass) {
        const double direction = pass % 2 == 0 ? 1.0 : -1.0;
        REQUIRE(scene.Move(mover, Vec3d(direction * MoveDistance, 0.0, 0.0)));
    }

    CHECK(BaseRecordingActor::Count('B', moverActor, firstActor) == RepeatedPasses);
    CHECK(BaseRecordingActor::Count('E', moverActor, firstActor) == RepeatedPasses);
}

} // namespace physics_move_ignore_bases_tests_file
