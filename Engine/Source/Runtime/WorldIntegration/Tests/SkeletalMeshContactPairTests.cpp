// SkeletalMeshComponent 래그돌의 접촉 쌍 시작·끝 시험이다(Docs/Design/PhysicsModule 5.4.1절 PH10 —
// 리뷰 반영): 단위는 컴포넌트 쌍이라 뼈 body 여럿이 같은 바닥에 닿아도 쌍 하나이고(시작·끝이 번갈아
// 가며 열린 쌍 하나), 같은 컴포넌트의 body끼리는 쌍이 아니다.
#include "RagdollTestSupport.h"

#include <World/Physics/HitResult.h>

namespace rocks::test::skeletal_mesh_contact_pair_tests_file {

using ragdoll_test_support::ArmBody;
using ragdoll_test_support::Ragdoll;
using ragdoll_test_support::RootBody;
using ragdoll_test_support::TestBodies;

namespace {

// 바닥 값(cm — 래그돌 body 아래)과 떨어져 자리 잡기에 넉넉한 프레임 수다.
constexpr double FloorTop = -20.0;
constexpr double FloorHalfHeight = 10.0;
constexpr double FloorHalfWidth = 500.0;
constexpr int SettleFrames = 180;

// 래그돌이 받은 접촉 쌍 이벤트다(처리기는 capture 없이 적는다).
struct Received {
    static inline ObjectHandle mesh;
    static inline ObjectHandle floor;
    static inline int begins = 0;
    static inline int ends = 0;
    // 시작·끝이 시작부터 번갈아 가는지, 상대가 늘 바닥인지다.
    static inline bool alternates = true;
    static inline bool otherIsFloor = true;
    // hit를 받은 뼈 body 번호다(bit).
    static inline uint32 hitBodies = 0;

    static void Reset() noexcept {
        mesh = {};
        floor = {};
        begins = 0;
        ends = 0;
        alternates = true;
        otherIsFloor = true;
        hitBodies = 0;
    }

    static void Record(bool began, ObjectHandle other) noexcept {
        if (began != (begins == ends)) {
            alternates = false;
        }

        if (!(other == floor)) {
            otherIsFloor = false;
        }

        if (began) {
            ++begins;
        } else {
            ++ends;
        }
    }
};

} // namespace

// 뼈 body 둘(arm·root)이 같은 바닥에 떨어져 닿아도 컴포넌트 쌍 하나다: 시작·끝이 번갈아 가고 자리
// 잡으면 열린 쌍 하나이며, 상대는 늘 바닥이다(같은 컴포넌트의 body끼리는 쌍이 아니다).
TEST(SkeletalPhysics_ContactPairOnePerComponent) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    Received::Reset();
    Received::floor =
        ragdoll_test_support::SpawnStaticFloor(rig, FloorTop, FloorHalfWidth, FloorHalfHeight);
    REQUIRE(!Received::floor.IsNull());
    SharedPtr<PhysicsAssetShared> physics =
        rig.MakeMutablePhysics(BodyCollisionResponse::Enabled, false);
    REQUIRE(physics);
    const ObjectHandle mesh = rig.Spawn(
        [](SkeletalMeshComponent& component) noexcept {
            component.SetEnableGravity(true);
            component.SetSimulatePhysics(true);
            (void)component.componentContactBegan.TryAddLambda(
                [](WeakObjectRef<PrimitiveComponent> self, WeakObjectRef<Actor>,
                   WeakObjectRef<PrimitiveComponent> other, const HitResult&) noexcept {
                    if (self.Handle() == Received::mesh) {
                        Received::Record(true, other.Handle());
                    }
                });
            (void)component.componentContactEnded.TryAddLambda(
                [](WeakObjectRef<PrimitiveComponent> self, WeakObjectRef<Actor>,
                   WeakObjectRef<PrimitiveComponent> other) noexcept {
                    if (self.Handle() == Received::mesh) {
                        Received::Record(false, other.Handle());
                    }
                });
            (void)component.componentHit.TryAddLambda(
                [](WeakObjectRef<PrimitiveComponent>, WeakObjectRef<Actor>,
                   WeakObjectRef<PrimitiveComponent>, Vec3d, const HitResult& hit) noexcept {
                    if (hit.myItem >= 0 && static_cast<usize>(hit.myItem) < TestBodies) {
                        Received::hitBodies |= 1u << static_cast<uint32>(hit.myItem);
                    }
                });
        },
        SharedPtr<const PhysicsAssetShared>(Move(physics)));
    REQUIRE(!mesh.IsNull());
    Received::mesh = mesh;
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        component.SetAllBodiesNotifyRigidBodyCollision(true);
    });

    rig.Frames(SettleFrames);
    // 두 뼈 body가 실제로 바닥을 밀었다(쌍 하나로 합쳐진 것을 보려면 둘 다 닿아야 한다).
    CHECK((Received::hitBodies & (1u << ArmBody)) != 0);
    CHECK((Received::hitBodies & (1u << RootBody)) != 0);
    CHECK(Received::begins >= 1);
    CHECK(Received::alternates);
    CHECK(Received::otherIsFloor);
    CHECK(Received::begins - Received::ends == 1);
    Received::Reset();
}

} // namespace rocks::test::skeletal_mesh_contact_pair_tests_file
