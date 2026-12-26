#include "SmartObjectEntranceTestSupport.h"

#include <Base/InitializerList.h>

// 입구를 쓸 수 있는지 하나씩 확인하는 규칙이다(Docs/Design/SmartObject 5.4절 4·5번).
namespace rocks::test {

namespace smart_object_entrance_check_tests_file {

namespace {

using namespace smart_object_test;

constexpr uint32 SlotItself = SmartObjectEntranceHandle::SlotItself;
constexpr uint32 NoEntrance = EntranceScene::NoEntrance;
constexpr double GroundTolerance = 0.5;
// 바닥에 맞춘 위치는 반지름 1cm인 구의 가운데다.
constexpr double GroundHeight = 1.0;
const Vec3d PostHalf(20.0, 20.0, 50.0);

// 바닥에서 떨어져 서 있어, 입구나 자리에 선 사용자만 막는 상자의 가운데다.
Vec3d PostAt(double x, double y) noexcept {
    return Vec3d(x, y, 100.0);
}

// 막힌 입구(0번)와 빈 입구(1번)가 있는 정의다.
struct TwoEntrances {
    static constexpr double Reach = 200.0;

    explicit TwoEntrances(bool navigation = false) noexcept : scene(1, navigation) {
        if (scene.scene.Ready()) {
            first = &scene.Entrance(Vec3d(Reach, 0.0, 0.0));
            second = &scene.Entrance(Vec3d(-Reach, 0.0, 0.0));
        }
    }

    bool Ready() const noexcept {
        return second != nullptr;
    }

    EntranceScene scene;
    SmartObjectSlotEntrance* first = nullptr;
    SmartObjectSlotEntrance* second = nullptr;
};

} // namespace

TEST(SmartObjectEntranceCheck_Overlap) {
    TwoEntrances two;
    REQUIRE(two.Ready() && two.scene.Open());
    CHECK(two.scene.Found(CheckingEntrance()) == 0);
    REQUIRE(!two.scene.Block(PostAt(TwoEntrances::Reach, 0.0), PostHalf).IsNull());
    REQUIRE(two.scene.Settle());
    CHECK(two.scene.Found(CheckingEntrance()) == 1);
    CHECK(two.scene.Found(Unchecked()) == 0);
}

// 넘어갈 수 있는 높이까지는 막지 않는다.
TEST(SmartObjectEntranceCheck_StepHeightIsClear) {
    TwoEntrances two;
    REQUIRE(two.Ready() && two.scene.Open());
    REQUIRE(
        !two.scene.Block(Vec3d(TwoEntrances::Reach, 0.0, 20.0), Vec3d(20.0, 20.0, 25.0)).IsNull());
    REQUIRE(two.scene.Settle());
    CHECK(two.scene.Found(CheckingEntrance()) == 0);
    REQUIRE(
        !two.scene.Block(Vec3d(TwoEntrances::Reach, 0.0, 30.0), Vec3d(20.0, 20.0, 25.0)).IsNull());
    REQUIRE(two.scene.Settle());
    CHECK(two.scene.Found(CheckingEntrance()) == 1);
}

TEST(SmartObjectEntranceCheck_Ground) {
    EntranceScene scene;
    REQUIRE(scene.scene.Ready());
    const double outside = EntranceScene::FloorHalf + 100.0;
    // 바닥 밖, 바닥에서 너무 높은 곳, 바닥 위, 바닥 밖이지만 보지 않는 곳이다.
    scene.Entrance(Vec3d(outside, 0.0, 0.0));
    scene.Entrance(Vec3d(100.0, 0.0, 50.0));
    scene.Entrance(Vec3d(100.0, 30.0, 25.0));
    scene.Entrance(Vec3d(outside, 0.0, 7.0)).traceGroundLocation = false;
    REQUIRE(scene.Open());
    SmartObjectEntranceRequest request = Unchecked();
    CHECK(scene.Found(request) == 0);
    request.traceGround = true;
    const Array<SmartObjectEntranceResult> found = scene.Query(request);
    REQUIRE(Lists(found, {0, 1, 2, 3}));
    CHECK(!found[0].valid && !found[1].valid && found[2].valid && found[3].valid);
    CHECK((found[2].location.location - Vec3d(100.0, 30.0, GroundHeight))
              .IsNearlyZero(GroundTolerance));
    CHECK(found[3].location.location == Vec3d(outside, 0.0, 7.0));
}

// 자리 자신은 늘 바닥에 맞춘다.
TEST(SmartObjectEntranceCheck_GroundOfTheSlotItself) {
    EntranceScene scene;
    REQUIRE(scene.scene.Ready());
    REQUIRE(scene.Open());
    SmartObjectEntranceRequest request = Unchecked();
    request.useSlotLocationAsFallback = true;
    request.traceGround = true;
    Array<SmartObjectEntranceResult> found = scene.Query(request, At(Vec3d(0.0, 0.0, 30.0)));
    REQUIRE(Lists(found, {SlotItself}));
    CHECK(found[0].valid);
    CHECK(
        (found[0].location.location - Vec3d(0.0, 0.0, GroundHeight)).IsNearlyZero(GroundTolerance));
    found = scene.Query(request, At(Vec3d(0.0, 0.0, 60.0)));
    REQUIRE(found.Size() == 1);
    CHECK(!found[0].valid);
}

TEST(SmartObjectEntranceCheck_TransitionIsOptIn) {
    TwoEntrances two;
    REQUIRE(two.Ready());
    two.first->checkTransitionTrajectory = true;
    two.second->checkTransitionTrajectory = true;
    REQUIRE(two.scene.Open());
    SmartObjectEntranceRequest request = Unchecked();
    request.checkTransition = true;
    request.checkEntranceOverlap = true;
    CHECK(two.scene.Found(request) == 0);
    // 입구와 자리 사이의 벽이다. 입구와 자리에 선 사용자에게는 닿지 않는다.
    REQUIRE(
        !two.scene.Block(PostAt(TwoEntrances::Reach * 0.5, 0.0), Vec3d(5.0, 50.0, 100.0)).IsNull());
    REQUIRE(two.scene.Settle());
    CHECK(two.scene.Found(request) == 1);
    request.checkTransition = false;
    CHECK(two.scene.Found(request) == 0);
}

TEST(SmartObjectEntranceCheck_TransitionNeedsTheEntranceFlag) {
    TwoEntrances two;
    REQUIRE(two.Ready() && two.scene.Open());
    REQUIRE(
        !two.scene.Block(PostAt(TwoEntrances::Reach * 0.5, 0.0), Vec3d(5.0, 50.0, 100.0)).IsNull());
    REQUIRE(two.scene.Settle());
    SmartObjectEntranceRequest request = Unchecked();
    request.checkTransition = true;
    CHECK(two.scene.Found(request) == 0);
}

// 길의 높이는 입구에서 80, 자리에서 40이다. 낮은 벽은 자리 쪽에서만 막는다.
TEST(SmartObjectEntranceCheck_TransitionFollowsTheHeights) {
    TwoEntrances two;
    REQUIRE(two.Ready());
    two.first->checkTransitionTrajectory = true;
    two.second->checkTransitionTrajectory = true;
    REQUIRE(two.scene.Open());
    const Vec3d lowWall(5.0, 50.0, 25.0);
    REQUIRE(!two.scene.Block(Vec3d(TwoEntrances::Reach - 20.0, 0.0, 25.0), lowWall).IsNull());
    REQUIRE(!two.scene.Block(Vec3d(-20.0, 0.0, 25.0), lowWall).IsNull());
    REQUIRE(two.scene.Settle());
    SmartObjectEntranceRequest request = Unchecked();
    request.checkTransition = true;
    const Array<SmartObjectEntranceResult> found = two.scene.Query(request);
    REQUIRE(Lists(found, {0, 1}));
    CHECK(found[0].valid && !found[1].valid);
}

TEST(SmartObjectEntranceCheck_SlotNeedsAUserCollision) {
    for (const bool collision : {false, true}) {
        TwoEntrances two;
        REQUIRE(two.Ready());
        if (collision) {
            (void)two.scene.AddData<SmartObjectSlotUserCollision>();
        }

        REQUIRE(two.scene.Open());
        SmartObjectEntranceRequest request = Unchecked();
        request.checkSlotOverlap = true;
        CHECK(two.scene.Found(request) == 0);
        REQUIRE(!two.scene.Block(PostAt(0.0, 0.0), PostHalf).IsNull());
        REQUIRE(two.scene.Settle());
        // 자리가 막히면 모든 입구를 쓸 수 없다.
        CHECK(two.scene.Found(request) == (collision ? NoEntrance : 0u));
        CHECK(two.scene.Found(CheckingEntrance()) == 0);
    }
}

TEST(SmartObjectEntranceCheck_SlotCollisionCanHaveItsOwnSize) {
    for (const bool useUserSize : {false, true}) {
        TwoEntrances two;
        REQUIRE(two.Ready());
        auto& collision = two.scene.AddData<SmartObjectSlotUserCollision>();
        collision.useUserCapsuleSize = useUserSize;
        collision.capsule.radius = 60.0f;
        REQUIRE(two.scene.Open());
        // 자리에서 50 떨어진 면이다. 사용자(35)는 닿지 않고 자리의 크기(60)는 닿는다.
        REQUIRE(!two.scene.Block(PostAt(0.0, 70.0), PostHalf).IsNull());
        REQUIRE(two.scene.Settle());
        SmartObjectEntranceRequest request = Unchecked();
        request.checkSlotOverlap = true;
        CHECK(two.scene.Found(request) == (useUserSize ? 0u : NoEntrance));
    }
}

TEST(SmartObjectEntranceCheck_NavMesh) {
    TwoEntrances two(true);
    REQUIRE(two.Ready());
    // 바닥 위지만 agent의 반경만큼 깎인 navmesh의 밖이다.
    two.first->offset = Vec3d(EntranceScene::FloorHalf - 5.0, 0.0, 0.0);
    REQUIRE(two.scene.Open() && two.scene.BuildNavMesh());
    SmartObjectEntranceRequest request = Unchecked();
    request.traceGround = true;
    CHECK(two.scene.Found(request) == 0);
    request.projectNavigation = true;
    const auto found = two.scene.Find(request);
    REQUIRE(found.IsOk());
    CHECK(found.Value().entrance.entrance == 1);
    CHECK(found.Value().location.polyRef != InvalidNavPolyRef);
    // 높이는 navmesh가 아니라 바닥의 것이다.
    CHECK((found.Value().location.location - Vec3d(-TwoEntrances::Reach, 0.0, GroundHeight))
              .IsNearlyZero(GroundTolerance));
}

TEST(SmartObjectEntranceCheck_OwnerUserAndIgnoredActorDontBlock) {
    EntranceScene scene;
    REQUIRE(scene.scene.Ready());
    scene.Entrance(Vec3d(200.0, 0.0, 0.0));
    REQUIRE(scene.Open());
    // 컴포넌트가 있는 객체를 떨어진 곳에 하나 더 둔다.
    const Vec3d place(0.0, 300.0, 0.0);
    const Vec3d blocked = place + Vec3d(200.0, 0.0, 100.0);
    ObjectHandle component;
    const ObjectHandle owner = scene.scene.Seat(place, component);
    REQUIRE(!owner.IsNull() && !scene.AddBox(owner, blocked, PostHalf).IsNull());
    REQUIRE(scene.Settle());
    scene.object = scene.scene.ObjectOf(component);
    REQUIRE(scene.object.IsSet());
    SmartObjectEntranceRequest request = CheckingEntrance();
    CHECK(scene.Found(request) == 0);

    // 사용자와 뺄 Actor를 하나씩, 그리고 함께 놓는다.
    const ObjectHandle user = scene.Block(blocked, PostHalf);
    REQUIRE(!user.IsNull() && scene.Settle());
    CHECK(scene.Found(request) == NoEntrance);
    request.user = user;
    CHECK(scene.Found(request) == 0);
    const ObjectHandle ignored = scene.Block(blocked, PostHalf);
    REQUIRE(!ignored.IsNull() && scene.Settle());
    CHECK(scene.Found(request) == NoEntrance);
    request.ignoredActor = ignored;
    CHECK(scene.Found(request) == 0);
    request.user = {};
    CHECK(scene.Found(request) == NoEntrance);
    request.user = user;
    REQUIRE(!scene.Block(blocked, PostHalf).IsNull() && scene.Settle());
    CHECK(scene.Found(request) == NoEntrance);
}

// 기울어진 객체의 사용자는 기울어진 채로 본다. 세우면 선 모습으로 본다.
TEST(SmartObjectEntranceCheck_KeepUprightStandsTheCapsule) {
    EntranceScene scene;
    REQUIRE(scene.scene.Ready());
    scene.Entrance(Vec3d{});
    REQUIRE(scene.Open());
    // 앞이 80° 들리면 위가 −X에 가깝다.
    const Transform tilted(Rotator<double>(80.0, 0.0, 0.0).ToQuaternion(), Vec3d(0.0, 0.0, 100.0),
                           Vec3d(1.0, 1.0, 1.0));
    REQUIRE(!scene.Block(Vec3d(-120.0, 0.0, 120.0), Vec3d(10.0, 10.0, 10.0)).IsNull());
    REQUIRE(scene.Settle());
    SmartObjectEntranceRequest request = CheckingEntrance();
    Array<SmartObjectEntranceResult> found = scene.Query(request, tilted);
    REQUIRE(found.Size() == 1);
    CHECK(!found[0].valid);
    request.keepUpright = true;
    found = scene.Query(request, tilted);
    REQUIRE(found.Size() == 1);
    CHECK(found[0].valid);
}

// 자리의 사용자 충돌은 keepUpright여도 자리와 함께 기운다(UE).
TEST(SmartObjectEntranceCheck_KeepUprightLeavesTheSlotCollisionTilted) {
    EntranceScene scene;
    REQUIRE(scene.scene.Ready());
    scene.Entrance(Vec3d{});
    (void)scene.AddData<SmartObjectSlotUserCollision>();
    REQUIRE(scene.Open());
    const Transform tilted(Rotator<double>(80.0, 0.0, 0.0).ToQuaternion(), Vec3d(0.0, 0.0, 100.0),
                           Vec3d(1.0, 1.0, 1.0));
    REQUIRE(!scene.Block(Vec3d(-120.0, 0.0, 120.0), Vec3d(10.0, 10.0, 10.0)).IsNull());
    REQUIRE(scene.Settle());
    SmartObjectEntranceRequest request = CheckingEntrance();
    request.keepUpright = true;
    Array<SmartObjectEntranceResult> found = scene.Query(request, tilted);
    REQUIRE(found.Size() == 1);
    CHECK(found[0].valid);
    request.checkSlotOverlap = true;
    found = scene.Query(request, tilted);
    REQUIRE(found.Size() == 1);
    CHECK(!found[0].valid);
}

} // namespace smart_object_entrance_check_tests_file

} // namespace rocks::test
