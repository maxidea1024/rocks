#include "MeshOperationTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <MeshOperations/MeshWeightMirror.h>

// 거울 본과 거울 면 건너편의 가중치 시험이다(Docs/Design/MeshModeling 7.5절).
namespace mesh_weight_mirror_tests_file {

using namespace rocks;
using namespace rocks::mesh_operation_test;

namespace {

// 가운데가 x = 0인 4×4칸 격자다. 정점 (x, y)의 번호는 y * 5 + x이고 자리는 (x - 2, y)다.
struct MirrorFixture {
    bool Start() noexcept {
        if (!BuildFlatGrid(mesh, 4)) {
            return false;
        }

        for (const uint32 vertex : mesh.Vertices()) {
            if (!positions.TryPushBack(mesh.Position(vertex) - Vec3d(2.0, 0.0, 0.0)) ||
                !weights.TryPushBack(EditedBoneWeights::From({}))) {
                return false;
            }
        }

        return true;
    }

    void Follow(uint32 vertex, uint32 bone) noexcept {
        const EditedBoneWeight item[] = {{bone, 1.0f}};
        weights[vertex] = EditedBoneWeights::FromItems(item);
    }

    SystemAllocator allocator;
    DynamicMesh mesh{allocator};
    Array<Vec3d> positions{allocator};
    Array<EditedBoneWeights> weights{allocator};
    Array<uint32> targets{allocator};
    Array<EditedBoneWeights> mirrored{allocator};
    MeshWeightMirror mirror{allocator};
};

constexpr MeshMirrorBone Arms[] = {
    {"root", {0.0, 0.0, 0.0}}, {"arm_l", {2.0, 0.0, 0.0}}, {"arm_r", {-2.0, 0.0, 0.0}}};

uint32 MirrorOf(Span<const MeshMirrorBone> bones, uint32 bone) noexcept {
    return FindMirroredBone(bones, bone, {.axis = 0});
}

} // namespace

TEST(FindMirroredBone_SwapsTheSideInTheName) {
    // 자리가 모두 같아 이름만으로 갈린다.
    const MeshMirrorBone pairs[][2] = {
        {{"r_hand", {}}, {"l_hand", {}}},           {{"R_hand", {}}, {"L_hand", {}}},
        {{"hand_l", {}}, {"hand_r", {}}},           {{"hand_R", {}}, {"hand_L", {}}},
        {{"rightHand", {}}, {"leftHand", {}}},      {{"RightHand", {}}, {"LeftHand", {}}},
        {{"HandLeft", {}}, {"HandRight", {}}},      {{"handleft", {}}, {"handright", {}}},
        {{"arm_l_twist", {}}, {"arm_r_twist", {}}}, {{"arm_Left_01", {}}, {"arm_Right_01", {}}},
    };
    for (const auto& pair : pairs) {
        const MeshMirrorBone bones[] = {pair[0], {"hand", {}}, {"arm", {}}, pair[1]};
        CHECK(MirrorOf(bones, 0) == 3);
        CHECK(MirrorOf(bones, 3) == 0);
    }
}

TEST(FindMirroredBone_KeepsMiddleBones) {
    const MeshMirrorBone bones[] = {
        {"pelvis", {5.0, 0.0, 0.0}}, {"other", {-5.0, 0.0, 0.0}}, {"Spine_01", {5.0, 0.0, 0.0}}};
    CHECK(MirrorOf(bones, 0) == 0);
    CHECK(MirrorOf(bones, 2) == 2);
}

TEST(FindMirroredBone_FallsBackToTheMirroredPlace) {
    const MeshMirrorBone bones[] = {{"root", {0.0, 0.0, 0.0}},
                                    {"wing_l", {10.0, 0.0, 0.0}},
                                    {"flap", {-12.5, 0.0, 0.0}},
                                    {"tail", {0.0, 30.0, 0.0}}};
    // wing_r이 없다.
    CHECK(MirrorOf(bones, 1) == 2);
    CHECK(MirrorOf(bones, 3) == 3);
}

TEST(FindMirroredBone_BreaksTiesByName) {
    const MeshMirrorBone bones[] = {{"root", {0.0, 0.0, 0.0}},
                                    {"fin.left", {10.0, 0.0, 0.0}},
                                    {"zzz", {-10.0, 0.0, 0.0}},
                                    {"fin.rite", {-10.5, 0.0, 0.0}}};
    CHECK(MirrorOf(bones, 1) == 3);
    const MeshMirrorBone plain[] = {{"root", {0.0, 0.0, 0.0}},
                                    {"finA", {10.0, 0.0, 0.0}},
                                    {"zzzz", {-10.0, 0.0, 0.0}},
                                    {"finB", {-10.5, 0.0, 0.0}}};
    CHECK(MirrorOf(plain, 1) == 3);
}

TEST(MeshWeightMirror_CopiesAcrossThePlane) {
    MirrorFixture fixture;
    REQUIRE(fixture.Start());
    fixture.Follow(4, 1);
    REQUIRE(fixture.mirror.Build(fixture.mesh, fixture.positions.View(), Arms, {.axis = 0}));
    // 받는 쪽을 골라도, 주는 쪽을 골라도 같다.
    for (const uint32 picked : {uint32{0}, uint32{4}}) {
        const uint32 vertices[] = {picked};
        REQUIRE(fixture.mirror.Mirror(vertices, fixture.weights.View(), fixture.targets,
                                      fixture.mirrored));
        REQUIRE(fixture.targets.Size() == 1);
        CHECK(fixture.targets[0] == 0 && fixture.mirrored[0].WeightOf(2) == 1.0f);
        CHECK(fixture.mirror.MissingCount() == 0);
    }
}

TEST(MeshWeightMirror_DirectionChoosesTheTargetSide) {
    MirrorFixture fixture;
    REQUIRE(fixture.Start());
    fixture.Follow(0, 2);
    REQUIRE(fixture.mirror.Build(fixture.mesh, fixture.positions.View(), Arms,
                                 {.axis = 0, .towardNegative = false}));
    const uint32 vertices[] = {0, 2};
    REQUIRE(
        fixture.mirror.Mirror(vertices, fixture.weights.View(), fixture.targets, fixture.mirrored));
    // 면 위의 정점 2는 받지 않는다.
    REQUIRE(fixture.targets.Size() == 1);
    CHECK(fixture.targets[0] == 4 && fixture.mirrored[0].WeightOf(1) == 1.0f);
}

TEST(MeshWeightMirror_CountsVerticesWithoutAPartner) {
    MirrorFixture fixture;
    REQUIRE(fixture.Start());
    // 정점 0의 건너편은 비고, 정점 1의 건너편에서 가장 가까운 것은 받는 쪽의 저 자신이다.
    fixture.positions[0] = Vec3d(-60.0, 0.0, 0.0);
    fixture.positions[1] = Vec3d(-0.1, -40.0, 0.0);
    REQUIRE(fixture.mirror.Build(fixture.mesh, fixture.positions.View(), Arms, {.axis = 0}));
    const uint32 vertices[] = {0, 1, 5};
    REQUIRE(
        fixture.mirror.Mirror(vertices, fixture.weights.View(), fixture.targets, fixture.mirrored));
    REQUIRE(fixture.targets.Size() == 1);
    CHECK(fixture.targets[0] == 5 && fixture.mirror.MissingCount() == 2);
}

TEST(MeshWeightMirror_SumsBonesThatMirrorToTheSameOne) {
    MirrorFixture fixture;
    REQUIRE(fixture.Start());
    constexpr MeshMirrorBone Bones[] = {
        {"root", {0.0, 0.0, 0.0}}, {"a", {5.0, 0.0, 0.0}}, {"b", {5.5, 0.0, 0.0}}};
    const EditedBoneWeight both[] = {{1, 0.25f}, {2, 0.75f}};
    fixture.weights[4] = EditedBoneWeights::FromItems(both);
    REQUIRE(fixture.mirror.Build(fixture.mesh, fixture.positions.View(), Bones, {.axis = 0}));
    CHECK(fixture.mirror.Bones()[1] == 0 && fixture.mirror.Bones()[2] == 0);
    const uint32 vertices[] = {0};
    REQUIRE(
        fixture.mirror.Mirror(vertices, fixture.weights.View(), fixture.targets, fixture.mirrored));
    REQUIRE(fixture.mirrored.Size() == 1);
    CHECK(fixture.mirrored[0].Items().Size() == 1);
    CHECK(math::Abs(fixture.mirrored[0].WeightOf(0) - 1.0f) <= 1.0e-5f);
}

} // namespace mesh_weight_mirror_tests_file
