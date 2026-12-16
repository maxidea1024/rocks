#include "CharacterMovementTestSupport.h"

#include <Base/InitializerList.h>
#include <Gameplay/Ai/CrowdAiController.generated.h>
#include <Gameplay/Ai/CrowdAiController.h>
#include <Gameplay/Ai/CrowdFollowingComponent.generated.h>
#include <Gameplay/Ai/CrowdFollowingComponent.h>
#include <Gameplay/Ai/PathFollowingComponent.generated.h>
#include <Gameplay/Ai/PathFollowingComponent.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <World/Navigation/NavAvoidanceMask.h>

// crowd 회피 그룹 시험이다(Docs/Design/EngineRuntime 42.21절, CM16b2 미룬 시험). Floating 이동은
// IRvoAvoidance가 없어 그룹이 모두 0이므로(42.5.3절) 그룹 bit는 CharacterMovementComponent 장면에서
// 본다. 물리 바닥 위 navmesh에서 CrowdAiController가 조종하는 Character 둘이 같은 줄을 마주 걷는다.
using namespace rocks;
namespace gameplay_crowd_character_avoidance_tests_file {

using namespace character_movement_test_support;

namespace {

// navmesh 경계 volume 배율이다(바닥 ±2000 안 ±1200).
const Vec3d BoundsScale(12.0, 12.0, 3.0);
constexpr int SettleFrames = 2;
constexpr int MaxWalkFrames = 600;
// 두 Character가 서는 x(±)다.
constexpr double StartX = 400.0;
// capsule 둘이 닿았다고 보는 중심 거리다(반경 둘 + 1 cm — 물리가 겹침을 막아 닿은 둘도 반경 둘
// 아래로는 가까워지지 않는다). 닿기 전까지만 옆으로 비킨 거리를 본다.
constexpr double ContactSkin = 1.0;
constexpr double ContactDistance = 2.0 * Character::DefaultCapsuleRadius + ContactSkin;
// 피했다고 보는 옆 거리와 곧게 걸었다고 보는 옆 거리(cm)다.
constexpr double AvoidedLateral = 10.0;
constexpr double StraightLateral = 1.0;
constexpr double ArriveTolerance = 60.0;

struct Walker {
    ObjectHandle character;
    ObjectHandle movement;
    ObjectHandle crowd;
    ObjectHandle controller;
};

// 이동 요청 끝 알림 기록이다.
struct FinishRecord {
    int32 count = 0;
    PathFollowingResult last;
};

// 마주 걷기 결과다. lateral은 닿기 전 옆(|y|) 거리 최댓값이다.
struct HeadOnResult {
    double lateralA = 0.0;
    double lateralB = 0.0;
    bool contact = false;
    bool arrivedA = false;
    bool arrivedB = false;
    FinishRecord finishA;
    FinishRecord finishB;
};

// at에 Character를 두고 CrowdAiController가 조종하게 한다.
bool SpawnWalker(Fixture& fixture, const Vec3d& at, Walker& out) noexcept {
    if (!fixture.SpawnCharacter<CrowdAiController>(at, out.character, out.movement)) {
        return false;
    }

    out.controller = fixture.controller;
    auto following = fixture.Current().With<AiController>(
        out.controller, [](AiController& value) noexcept { return value.PathFollowingHandle(); });
    if (!following || following.Value().IsNull()) {
        return false;
    }

    out.crowd = following.Value();
    return true;
}

template <class Call>
bool WithCrowd(World& world, const Walker& walker, Call&& call) noexcept {
    return world
        .With<CrowdFollowingComponent>(
            walker.crowd, [&](CrowdFollowingComponent& value) noexcept { call(value); })
        .IsOk();
}

void Record(World& world, const Walker& walker, FinishRecord& record) noexcept {
    FinishRecord* const target = &record;
    CHECK(WithCrowd(world, walker, [target](CrowdFollowingComponent& value) noexcept {
        CHECK(value.requestFinished
                  .TryAddLambda([target](AiRequestId, const PathFollowingResult& result) noexcept {
                      target->last = result;
                      ++target->count;
                  })
                  .IsOk());
    }));
}

// 경로 추종이 Success로 한 번 끝났는지다.
bool FinishedWithSuccess(const FinishRecord& record) noexcept {
    return record.count == 1 && record.last.code == PathFollowingResultCode::Success;
}

bool IsIdle(World& world, const Walker& walker) noexcept {
    auto status = world.With<PathFollowingComponent>(
        walker.crowd, [](PathFollowingComponent& value) noexcept { return value.Status(); });
    return status && status.Value() == PathFollowingStatus::Idle;
}

bool MoveTo(World& world, const Walker& walker, const Vec3d& goal) noexcept {
    auto moved = world.With<AiController>(walker.controller, [&](AiController& value) noexcept {
        return value.MoveToLocation(goal);
    });
    return moved && moved.Value().code == PathFollowingRequestResultCode::RequestSuccessful;
}

double Distance2D(const Vec3d& a, const Vec3d& b) noexcept {
    return Vec3d(a.x - b.x, a.y - b.y, 0.0).Length();
}

// a는 −x에서 +x로, b는 +x에서 −x로 y = 0 줄을 걷는다. configure가 걷기 전에 그룹을 정한다.
template <class Configure>
void WalkHeadOn(Configure&& configure, HeadOnResult& result) noexcept {
    Fixture fixture(true, false, true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture.Floor().IsNull());
    auto bounds = world.SpawnActor<NavMeshBoundsVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), BoundsScale)));
    REQUIRE(bounds);
    // 시험 World엔 충돌 profile 표가 없어 volume의 'NoCollision' profile이 custom 값(막음)으로
    // 남는다(CollisionData 5절). 그대로 두면 Character가 volume 윗면에 서므로 충돌을 직접 끈다.
    auto root = world.With<Actor>(bounds.Value(),
                                  [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(root);
    REQUIRE(world
                .With<PrimitiveComponent>(
                    root.Value(),
                    [](PrimitiveComponent& value) noexcept {
                        return value.SetCollisionEnabled(CollisionEnabled::NoCollision).IsOk();
                    })
                .Value());
    NavigationWorldSubsystem* const navigation = world.GetSubsystem<NavigationWorldSubsystem>();
    REQUIRE(navigation != nullptr);
    REQUIRE(navigation->Rebuild());
    fixture.Frames(SettleFrames);
    Walker a;
    Walker b;
    REQUIRE(SpawnWalker(fixture, Vec3d(-StartX, 0.0, StandHeight), a));
    REQUIRE(SpawnWalker(fixture, Vec3d(StartX, 0.0, StandHeight), b));
    configure(world, a, b);
    const Vec3d goalA(StartX, 0.0, 0.0);
    const Vec3d goalB(-StartX, 0.0, 0.0);
    Record(world, a, result.finishA);
    Record(world, b, result.finishB);
    REQUIRE(MoveTo(world, a, goalA));
    REQUIRE(MoveTo(world, b, goalB));
    for (int frame = 0; frame < MaxWalkFrames && !(IsIdle(world, a) && IsIdle(world, b)); ++frame) {
        fixture.Frames(1);
        const Vec3d at = LocationOf(world, a.character);
        const Vec3d bt = LocationOf(world, b.character);
        result.contact = result.contact || Distance2D(at, bt) < ContactDistance;
        if (!result.contact) {
            result.lateralA = math::Max(result.lateralA, math::Abs(at.y));
            result.lateralB = math::Max(result.lateralB, math::Abs(bt.y));
        }
    }

    result.arrivedA =
        IsIdle(world, a) && Distance2D(LocationOf(world, a.character), goalA) < ArriveTolerance;
    result.arrivedB =
        IsIdle(world, b) && Distance2D(LocationOf(world, b.character), goalB) < ArriveTolerance;
}

} // namespace

// 42.21절: Character 이동은 IRvoAvoidance라 기본 그룹(Group0, 모든 그룹을 피함)이 crowd agent에
// 간다. 마주 걷는 둘이 서로 피해 닿지 않고 각자 끝에 닿는다.
TEST(CrowdCharacter_DefaultGroupsAvoidEachOther) {
    HeadOnResult result;
    WalkHeadOn(
        [](World& world, const Walker& a, const Walker&) noexcept {
            CHECK(WithCrowd(world, a, [](CrowdFollowingComponent& value) noexcept {
                CHECK(value.AvoidanceGroup() == NavAvoidanceBits(NavAvoidanceMask::Group0));
                CHECK(value.GroupsToAvoid() == NavAvoidanceBits(NavAvoidanceAllGroups));
            }));
        },
        result);
    CHECK(!result.contact);
    CHECK(result.lateralA > AvoidedLateral);
    CHECK(result.lateralB > AvoidedLateral);
    CHECK(result.arrivedA && result.arrivedB);
    CHECK(FinishedWithSuccess(result.finishA) && FinishedWithSuccess(result.finishB));
}

// 42.21절: 그룹 bit는 한쪽으로만 간다 — b를 Group1에 두고 둘 다 Group0만 피하면 a는 b를 이웃으로
// 보지 않아 곧게 걷고, b만 a를 피한다(UE groupsToAvoid & 이웃 avoidanceGroup). Detour 회피는 상대도
// 절반을 비킨다고 보므로 한쪽만 피하면 둘이 닿을 만큼 가까워질 수 있다(UE와 같다) — 닿기 전까지의
// 옆 거리만 본다.
TEST(CrowdCharacter_GroupBitsAvoidOneWay) {
    HeadOnResult result;
    WalkHeadOn(
        [](World& world, const Walker& a, const Walker& b) noexcept {
            const uint32 group0 = NavAvoidanceBits(NavAvoidanceMask::Group0);
            const uint32 group1 = NavAvoidanceBits(NavAvoidanceMask::Group1);
            CHECK(WithCrowd(world, a, [&](CrowdFollowingComponent& value) noexcept {
                value.SetGroupsToAvoid(group0);
            }));
            CHECK(WithCrowd(world, b, [&](CrowdFollowingComponent& value) noexcept {
                value.SetAvoidanceGroup(group1);
                value.SetGroupsToAvoid(group0);
                CHECK(value.AvoidanceGroup() == group1 && value.GroupsToAvoid() == group0);
            }));
        },
        result);
    CHECK(result.lateralA < StraightLateral);
    CHECK(result.lateralB > AvoidedLateral);
    CHECK(result.arrivedA && result.arrivedB);
    CHECK(FinishedWithSuccess(result.finishA) && FinishedWithSuccess(result.finishB));
}

} // namespace gameplay_crowd_character_avoidance_tests_file
