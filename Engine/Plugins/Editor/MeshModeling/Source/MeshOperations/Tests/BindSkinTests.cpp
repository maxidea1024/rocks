#include "../Private/MeshSurfaceTree.h"
#include "MeshOperationTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <DynamicMesh/MeshSkinLayer.h>
#include <MeshOperations/BindSkin.h>

// 본의 자리로 가중치를 만드는 계산의 시험이다(Docs/Design/MeshModeling 5.4절).
namespace bind_skin_tests_file {

using namespace rocks;
using namespace rocks::mesh_operation_test;

namespace {

constexpr double Total = MeshBoneWeights::Total;

// 정해진 수만큼 물은 뒤에 그만두라고 한다.
class StopAfter final : public MeshOperationStop {
public:
    explicit StopAfter(uint32 answers) noexcept : left_(answers) {
    }
    bool IsRequested() const noexcept override {
        if (left_ == 0) {
            return true;
        }

        --left_;
        return false;
    }

private:
    mutable uint32 left_;
};

MeshBoneWeights WeightsAt(const DynamicMesh& mesh, uint32 vertex) noexcept {
    const uint32 layer = mesh.Attributes().FindSkinLayer({});
    return layer != InvalidMeshId ? mesh.Attributes().SkinLayer(layer)->Get(vertex)
                                  : MeshBoneWeights{};
}

double ShareOf(const DynamicMesh& mesh, uint32 vertex, uint32 bone) noexcept {
    return static_cast<double>(WeightsAt(mesh, vertex).WeightOf(bone)) / Total;
}

uint32 AddPoint(DynamicMesh& mesh, const Vec3d& position) noexcept {
    auto added = mesh.AddVertex(position);
    return added ? added.Value() : InvalidMeshId;
}

// 상자를 더한다. 겉은 밖을 본다. 첫 정점의 번호를 준다.
uint32 AddBox(DynamicMesh& mesh, const Vec3d& low, const Vec3d& high,
              uint32 skippedFace = 6) noexcept {
    const uint32 first = mesh.VertexIdLimit();
    for (uint32 corner = 0; corner < 8; ++corner) {
        (void)AddPoint(mesh,
                       {(corner & 1) != 0 ? high.x : low.x, (corner & 2) != 0 ? high.y : low.y,
                        (corner & 4) != 0 ? high.z : low.z});
    }

    // 면마다 겉에서 보아 차례로 도는 네 꼭짓점이다: -x, +x, -y, +y, -z, +z.
    constexpr uint32 Faces[6][4] = {{0, 2, 6, 4}, {1, 5, 7, 3}, {0, 4, 5, 1},
                                    {2, 3, 7, 6}, {0, 1, 3, 2}, {4, 6, 7, 5}};
    for (uint32 face = 0; face < 6; ++face) {
        if (face == skippedFace) {
            continue;
        }

        const uint32(&f)[4] = Faces[face];
        uint32 triangle = InvalidMeshId;
        (void)mesh.AddTriangle({{first + f[0], first + f[1], first + f[2]}}, triangle);
        (void)mesh.AddTriangle({{first + f[0], first + f[2], first + f[3]}}, triangle);
    }

    return first;
}

double WeightAt(double distance, double stiffness) noexcept {
    const double stiffened = (1.0 - stiffness) * distance + stiffness * distance * distance;
    return 1.0 / (stiffened * stiffened);
}

} // namespace

TEST(BindSkin_DirectDistanceFollowsTheFormula) {
    SystemAllocator allocator;
    for (const double stiffness : {0.0, 0.2, 1.0}) {
        DynamicMesh mesh(allocator);
        const uint32 first = AddPoint(mesh, {0.0, 3.0, 0.0});
        (void)AddPoint(mesh, {10.0, 0.0, 0.0});
        // 뿌리의 선분은 (0,0,0)–(6,0,0)이고 자식은 점이다.
        const MeshBindBone bones[] = {{{0.0, 0.0, 0.0}, -1}, {{6.0, 0.0, 0.0}, 0}};
        REQUIRE(BindSkin(mesh, bones, {.stiffness = stiffness}, NeverStop{}));

        const double diagonal = math::Sqrt(109.0);
        const double root = WeightAt(3.0 / diagonal, stiffness);
        const double child = WeightAt(math::Sqrt(45.0) / diagonal, stiffness);
        CHECK(math::Abs(ShareOf(mesh, first, 0) - root / (root + child)) < 2.0e-5);
        CHECK(math::Abs(ShareOf(mesh, first, 1) - child / (root + child)) < 2.0e-5);
        // 선분의 끝이 두 본에 똑같이 가까우면 반씩이다.
        CHECK(math::Abs(ShareOf(mesh, first + 1, 0) - 0.5) < 2.0e-5);
    }
}

TEST(BindSkin_KeepsTheStrongestInfluences) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    const uint32 near = AddPoint(mesh, {0.0, 1.0, 0.0});
    (void)AddPoint(mesh, {30.0, 0.0, 0.0});
    const MeshBindBone bones[] = {
        {{0.0, 0.0, 0.0}, -1}, {{10.0, 0.0, 0.0}, 0}, {{20.0, 0.0, 0.0}, 1}, {{30.0, 0.0, 0.0}, 2}};
    REQUIRE(BindSkin(mesh, bones, {.maxInfluences = 2}, NeverStop{}));
    CHECK(WeightsAt(mesh, near).Count() == 2);
    CHECK(WeightsAt(mesh, near).Items()[0].bone == 0);
    CHECK(WeightsAt(mesh, near).Items()[1].bone == 1);

    // 하나만 따르면 끝 본은 쓰지 않는다: 끝 본 바로 위의 정점도 그 부모를 따른다.
    REQUIRE(BindSkin(mesh, bones, {.maxInfluences = 1}, NeverStop{}));
    CHECK(WeightsAt(mesh, near + 1).Count() == 1);
    CHECK(WeightsAt(mesh, near + 1).WeightOf(2) == MeshBoneWeights::Total);
}

TEST(BindSkin_UsesTheRootWhenNothingElseIsLeft) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    REQUIRE(BuildCubeMesh(mesh, 10.0));
    const MeshBindBone bone[] = {{{0.0, 0.0, 0.0}, -1}};
    for (const MeshBindType type : {MeshBindType::DirectDistance, MeshBindType::GeodesicVoxel}) {
        for (const uint32 influences : {1u, 5u}) {
            REQUIRE(BindSkin(mesh, bone,
                             {.type = type, .maxInfluences = influences, .voxelResolution = 8},
                             NeverStop{}));
            for (const uint32 vertex : mesh.Vertices()) {
                CHECK(WeightsAt(mesh, vertex).WeightOf(0) == MeshBoneWeights::Total);
            }
        }
    }
}

TEST(BindSkin_MeshWithoutSizeIsBound) {
    SystemAllocator allocator;
    const MeshBindBone bones[] = {{{0.0, 0.0, 0.0}, -1}, {{0.0, 0.0, 0.0}, 0}};
    for (const MeshBindType type : {MeshBindType::DirectDistance, MeshBindType::GeodesicVoxel}) {
        DynamicMesh empty(allocator);
        CHECK(BindSkin(empty, bones, {.type = type}, NeverStop{}));

        DynamicMesh point(allocator);
        const uint32 vertex = AddPoint(point, {5.0, 5.0, 5.0});
        REQUIRE(BindSkin(point, bones, {.type = type}, NeverStop{}));
        // 겹친 두 본은 똑같이 듣는다.
        CHECK(math::Abs(ShareOf(point, vertex, 0) - 0.5) < 2.0e-5);
        CHECK(math::Abs(ShareOf(point, vertex, 1) - 0.5) < 2.0e-5);
    }
}

TEST(BindSkin_VoxelDistanceStaysInsideTheMesh) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    // 아래에서 이어진 두 기둥이다. 왼쪽 기둥의 안쪽 면은 왼쪽 본보다 오른쪽 본에 곧게 더 가깝다.
    (void)AddBox(mesh, {0.0, 0.0, 0.0}, {10.0, 4.0, 40.0});
    (void)AddBox(mesh, {11.0, 0.0, 0.0}, {21.0, 4.0, 40.0});
    (void)AddBox(mesh, {1.0, 0.5, -10.0}, {20.0, 3.5, 1.0});
    const uint32 inner = AddPoint(mesh, {10.0, 2.0, 39.0});
    const MeshBindBone bones[] = {{{10.5, 2.0, -8.0}, -1},
                                  {{1.0, 2.0, 30.0}, 0},
                                  {{1.0, 2.0, 39.0}, 1},
                                  {{12.0, 2.0, 30.0}, 0},
                                  {{12.0, 2.0, 39.0}, 3}};
    REQUIRE(BindSkin(mesh, bones, {}, NeverStop{}));
    CHECK(ShareOf(mesh, inner, 3) > ShareOf(mesh, inner, 1));

    REQUIRE(BindSkin(mesh, bones, {.type = MeshBindType::GeodesicVoxel, .voxelResolution = 200},
                     NeverStop{}));
    CHECK(ShareOf(mesh, inner, 1) > ShareOf(mesh, inner, 3));
}

TEST(BindSkin_ThinSheetIsConnected) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    // 삼각형 둘뿐인 넓은 판이다. 정점이 든 칸 사이를 삼각형이 지나는 칸이 잇는다.
    const uint32 first = AddPoint(mesh, {0.0, 0.0, 0.0});
    (void)AddPoint(mesh, {0.0, 100.0, 0.0});
    (void)AddPoint(mesh, {100.0, 0.0, 0.0});
    (void)AddPoint(mesh, {100.0, 100.0, 0.0});
    uint32 triangle = InvalidMeshId;
    REQUIRE(mesh.AddTriangle({{first, first + 1, first + 2}}, triangle) == MeshEditStatus::Ok);
    REQUIRE(mesh.AddTriangle({{first + 2, first + 1, first + 3}}, triangle) == MeshEditStatus::Ok);
    const MeshBindBone bones[] = {{{40.0, 50.0, 0.0}, -1}, {{100.0, 50.0, 0.0}, 0}};
    REQUIRE(BindSkin(mesh, bones, {.type = MeshBindType::GeodesicVoxel, .voxelResolution = 32},
                     NeverStop{}));
    CHECK(ShareOf(mesh, first, 0) > 0.7);
    CHECK(math::Abs(ShareOf(mesh, first, 0) - ShareOf(mesh, first + 1, 0)) < 0.05);
}

TEST(BindSkin_VoxelsReachFromABoneOutsideTheMesh) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    (void)AddBox(mesh, {0.0, 0.0, 0.0}, {10.0, 10.0, 10.0});
    // 첫 본은 격자에서 아주 멀고, 둘째는 상자 한쪽 끝 안에 있다.
    const MeshBindBone bones[] = {{{1.0e12, 0.0, 0.0}, -1}, {{1.0, 5.0, 5.0}, -1}};
    REQUIRE(BindSkin(mesh, bones, {.type = MeshBindType::GeodesicVoxel, .voxelResolution = 16},
                     NeverStop{}));
    for (const uint32 vertex : mesh.Vertices()) {
        CHECK(ShareOf(mesh, vertex, 1) > ShareOf(mesh, vertex, 0));
    }
}

TEST(BindSkin_LoosePieceUsesTheDirectDistance) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    (void)AddBox(mesh, {0.0, 0.0, 0.0}, {10.0, 10.0, 100.0});
    // 본이 지나지 않는 떨어진 조각이다. 둘째 본에 가깝다.
    const uint32 loose = AddBox(mesh, {30.0, 2.0, 80.0}, {34.0, 6.0, 84.0});
    const MeshBindBone bones[] = {{{5.0, 5.0, 5.0}, -1}, {{5.0, 5.0, 82.0}, -1}};
    REQUIRE(BindSkin(mesh, bones, {.type = MeshBindType::GeodesicVoxel, .voxelResolution = 50},
                     NeverStop{}));
    const MeshBoneWeights weights = WeightsAt(mesh, loose);
    DynamicMesh direct(allocator);
    REQUIRE(direct.CopyFrom(mesh));
    REQUIRE(BindSkin(direct, bones, {}, NeverStop{}));
    CHECK(weights == WeightsAt(direct, loose));
    CHECK(weights.Items()[0].bone == 1);
}

TEST(BindSkin_VoxelsFillTheInsideOfAnOpenMesh) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    // 윗면이 없는 상자다. 한 본은 바닥에, 한 본은 속에 있다. 속이 밖이면 둘째 본은 어디에도 닿지
    // 못해 위쪽 꼭짓점이 두 본을 비슷하게 따른다.
    const uint32 first = AddBox(mesh, {0.0, 0.0, 0.0}, {40.0, 40.0, 40.0}, 5);
    const MeshBindBone bones[] = {{{20.0, 20.0, 0.0}, -1}, {{20.0, 20.0, 20.0}, -1}};
    REQUIRE(BindSkin(mesh, bones, {.type = MeshBindType::GeodesicVoxel, .voxelResolution = 40},
                     NeverStop{}));
    // 위쪽 꼭짓점은 위의 본을, 아래쪽은 아래의 본을 더 따른다.
    CHECK(ShareOf(mesh, first + 4, 1) > 0.6);
    CHECK(ShareOf(mesh, first, 0) > 0.5);
}

TEST(BindSkin_KeepsProfilesAndPositions) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    REQUIRE(BuildCubeMesh(mesh, 10.0));
    auto profile = mesh.Attributes().AddSkinLayer("Tight");
    REQUIRE(profile);
    const MeshBoneWeight item{1, MeshBoneWeights::Total};
    const MeshBoneWeights kept = MeshBoneWeights::From({&item, 1});
    REQUIRE(mesh.Attributes().SkinLayer(profile.Value())->Set(0, kept) == MeshEditStatus::Ok);
    const Vec3d position = mesh.Position(0);
    const MeshBindBone bones[] = {{{0.0, 0.0, -5.0}, -1}, {{0.0, 0.0, 5.0}, 0}};
    REQUIRE(BindSkin(mesh, bones, {}, NeverStop{}));
    CHECK(mesh.Attributes().SkinLayer(mesh.Attributes().FindSkinLayer("Tight"))->Get(0) == kept);
    CHECK(mesh.Position(0) == position);
    CHECK(IsSound(mesh));
}

TEST(BindSkin_StoppingLeavesTheMesh) {
    SystemAllocator allocator;
    const MeshBindBone bones[] = {{{0.0, 0.0, -5.0}, -1}, {{0.0, 0.0, 5.0}, 0}};
    for (const MeshBindType type : {MeshBindType::DirectDistance, MeshBindType::GeodesicVoxel}) {
        for (const uint32 answers : {0u, 1u, 10u}) {
            DynamicMesh mesh(allocator);
            REQUIRE(BuildCubeMesh(mesh, 10.0));
            // 곧은 거리는 정점 여덟에 한 번만 묻고, 끝나기 전에 한 번 더 묻는다.
            const StopAfter stop(type == MeshBindType::DirectDistance ? math::Min(answers, 1u)
                                                                      : answers);
            CHECK(BindSkin(mesh, bones, {.type = type, .voxelResolution = 16}, stop));
            CHECK(mesh.Attributes().FindSkinLayer({}) == InvalidMeshId);
        }
    }
}

TEST(BindSkin_RejectsBadInput) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    REQUIRE(BuildCubeMesh(mesh, 10.0));
    const MeshBindBone good[] = {{{0.0, 0.0, 0.0}, -1}};
    const MeshBindBone late[] = {{{0.0, 0.0, 0.0}, 1}, {{0.0, 0.0, 0.0}, -1}};
    const auto code = [&](Span<const MeshBindBone> bones,
                          const MeshBindSettings& settings) noexcept {
        return BindSkin(mesh, bones, settings, NeverStop{}).Error();
    };
    CHECK(code({}, {}) == ErrorCode::InvalidArgument);
    CHECK(code(late, {}) == ErrorCode::InvalidArgument);
    CHECK(code(good, {.stiffness = -0.1}) == ErrorCode::InvalidArgument);
    CHECK(code(good, {.stiffness = 1.1}) == ErrorCode::InvalidArgument);
    CHECK(code(good, {.maxInfluences = 0}) == ErrorCode::InvalidArgument);
    CHECK(code(good, {.maxInfluences = 13}) == ErrorCode::InvalidArgument);
    CHECK(code(good, {.voxelResolution = 0}) == ErrorCode::InvalidArgument);
    CHECK(code(good, {.voxelResolution = 1025}) == ErrorCode::InvalidArgument);
    // 정육면체를 1024개로 나누면 칸이 10억 개를 넘는다.
    CHECK(code(good, {.type = MeshBindType::GeodesicVoxel, .voxelResolution = 1024}) ==
          ErrorCode::CapacityExceeded);
    CHECK(mesh.Attributes().FindSkinLayer({}) == InvalidMeshId);
}

TEST(MeshSurfaceTree_WindingTellsInsideFromOutside) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    (void)AddBox(mesh, {-5.0, -5.0, -5.0}, {5.0, 5.0, 5.0});
    (void)AddBox(mesh, {95.0, -5.0, -5.0}, {105.0, 5.0, 5.0});
    // 윗면이 없는 상자다.
    (void)AddBox(mesh, {195.0, -5.0, -5.0}, {205.0, 5.0, 5.0}, 5);
    Array<Vec3d> positions(allocator);
    REQUIRE(positions.TryResize(mesh.VertexIdLimit()));
    for (const uint32 vertex : mesh.Vertices()) {
        positions[vertex] = mesh.Position(vertex);
    }

    MeshSurfaceTree tree(allocator);
    REQUIRE(tree.Build(mesh, positions.View()));
    REQUIRE(tree.PrepareWinding());
    CHECK(math::Abs(tree.Winding({0.0, 0.0, 0.0}) - 1.0) < 0.02);
    CHECK(math::Abs(tree.Winding({100.0, 4.0, 4.0}) - 1.0) < 0.02);
    CHECK(math::Abs(tree.Winding({50.0, 0.0, 0.0})) < 0.02);
    CHECK(math::Abs(tree.Winding({0.0, 0.0, 6.0})) < 0.02);
    // 열린 면이 여섯 가운데 하나이므로 가운데는 5/6이다.
    CHECK(math::Abs(tree.Winding({200.0, 0.0, 0.0}) - 5.0 / 6.0) < 0.02);
    CHECK(tree.Winding({200.0, 0.0, 8.0}) < 0.5);
}

} // namespace bind_skin_tests_file
