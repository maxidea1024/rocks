#include "../Private/MeshAssemblyPlacement.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

#include "SkinnedMeshTestSupport.h"

// 조립 메시의 붙임을 놓는 계산의 시험이다(Docs/Design/Polyte 11.6.1절). 본이 서로 다르게 돌아
// 있어야 곱하는 차례가 드러난다.
using namespace rocks;

namespace mesh_assembly_placement_tests_file {

namespace {

using namespace rocks::mesh_cook;

constexpr double Tolerance = 1.0e-9;

bool Near(const Vec3d& a, const Vec3d& b) noexcept {
    return (a - b).Length() < Tolerance;
}

Transform Turned(double pitch, double yaw, double roll, const Vec3d& at) noexcept {
    return Transform(Rotator<double>(pitch, yaw, roll).ToQuaternion(), at, Vec3d(1.0, 1.0, 1.0));
}

// 본 셋의 사슬이다. 본마다 다른 축으로 돌고 옮긴다.
struct TurnedChain {
    TurnedChain() noexcept : names(allocator), bones(allocator), binds(allocator) {
        ready = names.Initialize().IsOk();
        for (uint32 bone = 0; bone < 3; ++bone) {
            ready = ready && skinned_mesh_test::AddBone(names, bones, static_cast<int32>(bone) - 1,
                                                        locals[bone]);
        }

        ready = ready && ReadBindPoses(bones, binds).IsOk() && binds.Size() == 3;
    }

    // 본 bone의 공간에 있는 점을 부모부터 차례로 올려 메시 공간으로 옮긴다.
    Vec3d ToMesh(uint32 bone, Vec3d point) const noexcept {
        for (uint32 at = bone + 1; at != 0; --at) {
            point = locals[at - 1].TransformPoint(point);
        }

        return point;
    }

    MeshAssemblyBone Influence(uint32 bone, float weight) const noexcept {
        MeshAssemblyBone influence;
        influence.name = bones.bones[bone].name;
        influence.weight = weight;
        return influence;
    }

    SystemAllocator allocator;
    NamePool names;
    BoneHierarchy bones;
    Array<Mat4d> binds;
    const Transform locals[3] = {Turned(20.0, 90.0, 0.0, Vec3d(10.0, 0.0, 3.0)),
                                 Turned(-35.0, 15.0, 70.0, Vec3d(0.0, 25.0, -4.0)),
                                 Turned(5.0, -120.0, 40.0, Vec3d(7.0, 8.0, 9.0))};
    bool ready = false;
};

constexpr Vec3d Points[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 0.0, 0.0), Vec3d(-3.0, 5.0, 2.0),
                            Vec3d(0.5, -2.0, 11.0)};

} // namespace

TEST(MeshAssemblyPlacement_BindPosesFollowTheParents) {
    const TurnedChain chain;
    REQUIRE(chain.ready);
    for (uint32 bone = 0; bone < 3; ++bone) {
        for (const Vec3d& point : Points) {
            CHECK(Near(chain.binds[bone].TransformPoint(point), chain.ToMesh(bone, point)));
        }
    }
}

// 안쪽을 먼저, 바깥쪽을 나중에 적용한다. 고르지 않은 배율이 섞이면 기울임까지 남는다.
TEST(MeshAssemblyPlacement_CombinesInnerThenOuter) {
    Transform inner = Turned(30.0, 45.0, 10.0, Vec3d(4.0, 5.0, 6.0));
    Transform outer = Turned(-60.0, 20.0, 80.0, Vec3d(-7.0, 1.0, 2.0));
    inner.scale = Vec3d(1.0, -2.0, 0.5);
    outer.scale = Vec3d(3.0, 1.0, 0.25);
    const MeshPlacement combined = CombinePlacements(PlacementOf(inner), PlacementOf(outer));
    for (const Vec3d& point : Points) {
        CHECK(Near(PlacePoint(PlacementOf(inner), point), inner.TransformPoint(point)));
        CHECK(Near(PlacePoint(combined, point), outer.TransformPoint(inner.TransformPoint(point))));
    }
}

// 붙임은 본의 공간에서 놓은 다음 본의 bind pose로 옮긴다. 본이 여럿이면 가중 평균이고 가중치의
// 크기는 상관없다.
TEST(MeshAssemblyPlacement_PlacesOnTheBones) {
    const TurnedChain chain;
    REQUIRE(chain.ready);
    const Transform local = Turned(12.0, 34.0, -56.0, Vec3d(2.0, -1.0, 3.0));
    const MeshPlacement place = PlacementOf(local);
    const MeshAssemblyBone one[] = {chain.Influence(2, 5.0f)};
    const MeshAssemblyBone two[] = {chain.Influence(1, 6.0f), chain.Influence(2, 2.0f)};
    const MeshPlacement single = PlaceOnBones(place, chain.bones, chain.binds.View(), one);
    const MeshPlacement blended = PlaceOnBones(place, chain.bones, chain.binds.View(), two);
    for (const Vec3d& point : Points) {
        const Vec3d placed = local.TransformPoint(point);
        const Vec3d second = chain.ToMesh(2, placed);
        CHECK(Near(PlacePoint(single, point), second));
        CHECK(Near(PlacePoint(blended, point), chain.ToMesh(1, placed) * 0.75 + second * 0.25));
    }
}

} // namespace mesh_assembly_placement_tests_file
