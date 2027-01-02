#include "MeshOperationTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <MeshOperations/MeshWeightEdits.h>

// 정점의 가중치를 통째로 고치는 계산의 시험이다(Docs/Design/MeshModeling 7.4절).
namespace mesh_weight_edits_tests_file {

using namespace rocks;
using namespace rocks::mesh_operation_test;

namespace {

EditedBoneWeights Make(std::initializer_list<EditedBoneWeight> items) noexcept {
    return EditedBoneWeights::FromItems(Span<const EditedBoneWeight>(items.begin(), items.size()));
}

bool IsClose(float left, double right) noexcept {
    return math::Abs(static_cast<double>(left) - right) <= 1.0e-5;
}

bool Remembers(const EditedBoneWeights& weights, uint32 bone) noexcept {
    for (const EditedBoneWeight& item : weights.Items()) {
        if (item.bone == bone) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(MeshWeightEdits_AverageWeighsEveryVertexEqually) {
    SystemAllocator allocator;
    const EditedBoneWeights weights[] = {Make({{1, 1.0f}}), Make({{1, 0.5f}, {2, 0.5f}}),
                                         Make({{9, 1.0f}})};
    const uint32 picked[] = {0, 1};
    EditedBoneWeights average;
    REQUIRE(AverageWeights(allocator, picked, weights, average));
    CHECK(IsClose(average.WeightOf(1), 0.75) && IsClose(average.WeightOf(2), 0.25));
    CHECK(!Remembers(average, 9));
}

TEST(MeshWeightEdits_AverageDropsTheSmallestBeyondTwelve) {
    SystemAllocator allocator;
    EditedBoneWeights weights[14];
    uint32 picked[14];
    for (uint32 index = 0; index < 14; ++index) {
        weights[index] = index == 0 ? Make({{0, 0.5f}, {20, 0.5f}}) : Make({{index, 1.0f}});
        picked[index] = index;
    }

    EditedBoneWeights average;
    REQUIRE(AverageWeights(allocator, picked, weights, average));
    CHECK(average.Items().Size() == EditedBoneWeights::MaxCount);
    CHECK(!Remembers(average, 0) && !Remembers(average, 20));
    CHECK(IsClose(average.WeightOf(average.Items()[0].bone), 1.0 / 12.0));
}

TEST(MeshWeightEdits_BlendGoesPartOfTheWay) {
    const EditedBoneWeights from = Make({{1, 1.0f}});
    const EditedBoneWeights to = Make({{1, 0.2f}, {2, 0.8f}});
    const EditedBoneWeights half = BlendWeights(from, to, 0.5f);
    CHECK(IsClose(half.WeightOf(1), 0.6) && IsClose(half.WeightOf(2), 0.4));
    CHECK(BlendWeights(from, to, 0.0f) == from);
    CHECK(BlendWeights(from, to, 1.0f) == to);
    CHECK(BlendWeights(from, to, 5.0f) == to);
    // 다 가도 앞의 본은 0으로 기억한다.
    const EditedBoneWeights moved = BlendWeights(from, Make({{2, 1.0f}}), 1.0f);
    CHECK(Remembers(moved, 1) && moved.WeightOf(1) == 0.0f && IsClose(moved.WeightOf(2), 1.0));
}

TEST(MeshWeightEdits_NormalizeLeavesWholeWeightsAlone) {
    const EditedBoneWeights whole = Make({{1, 0.3f}, {2, 0.3f}, {3, 0.4f}});
    CHECK(NormalizedWeights(whole) == whole);
}

TEST(MeshWeightEdits_PruneForgetsSmallBones) {
    const EditedBoneWeights weights = Make({{1, 0.6f}, {2, 0.395f}, {3, 0.005f}});
    const EditedBoneWeights pruned = PrunedWeights(weights, 0.01f);
    CHECK(!Remembers(pruned, 3));
    CHECK(IsClose(pruned.WeightOf(1), 0.6 / 0.995) && IsClose(pruned.WeightOf(2), 0.395 / 0.995));
    CHECK(PrunedWeights(weights, 0.0f) == weights);
    const EditedBoneWeights none = PrunedWeights(weights, 1.0f);
    CHECK(none.Items().Size() == 1 && none.WeightOf(0) == 1.0f);
}

TEST(MeshWeightEdits_RemovingABoneSplitsEvenlyAmongRememberedOnes) {
    EditedBoneWeights weights = Make({{1, 0.5f}, {2, 0.3f}, {3, 0.2f}});
    weights.SetWeight(1, 1.0f, 0);
    REQUIRE(Remembers(weights, 2) && Remembers(weights, 3));
    const EditedBoneWeights left = WeightsWithoutBone(weights, 1);
    CHECK(IsClose(left.WeightOf(2), 0.5) && IsClose(left.WeightOf(3), 0.5));
    const EditedBoneWeights root = WeightsWithoutBone(Make({{4, 1.0f}}), 4);
    CHECK(root.Items().Size() == 1 && root.WeightOf(0) == 1.0f);
    CHECK(WeightsWithoutBone(left, 7) == left);
}

TEST(MeshWeightEdits_ClampKeepsTheLargest) {
    const EditedBoneWeights weights = Make({{1, 0.1f}, {2, 0.4f}, {3, 0.1f}, {4, 0.4f}});
    const EditedBoneWeights two = ClampedWeights(weights, 2);
    CHECK(two.Items().Size() == 2);
    CHECK(IsClose(two.WeightOf(2), 0.5) && IsClose(two.WeightOf(4), 0.5));
    const EditedBoneWeights three = ClampedWeights(weights, 3);
    CHECK(Remembers(three, 1) && !Remembers(three, 3));
    CHECK(ClampedWeights(weights, 4) == weights);
}

TEST(MeshWeightEdits_NearestOutsideFollowsTheSurface) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    REQUIRE(BuildFlatGrid(mesh, 4));
    Array<Vec3d> positions(allocator);
    for (const uint32 vertex : mesh.Vertices()) {
        // 왼쪽 두 줄의 사이를 벌려 오른쪽이 더 가깝게 한다.
        const Vec3d at = mesh.Position(vertex);
        REQUIRE(positions.TryPushBack(at.x < 0.5 ? Vec3d(-9.0, at.y, 0.0) : at));
    }

    // 가운데 세 세로줄의 안쪽이다.
    const uint32 picked[] = {1, 6, 11, 16, 21, 2, 7, 12, 17, 22};
    Array<uint32> nearest(allocator);
    REQUIRE(FindNearestOutside(mesh, positions.View(), picked, nearest));
    REQUIRE(nearest.Size() == 10);
    CHECK(nearest[2] == 13 && nearest[7] == 13);
}

TEST(MeshWeightEdits_NearestOutsideIsMissingForAWholePiece) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    REQUIRE(BuildFlatGrid(mesh, 1));
    Array<Vec3d> positions(allocator);
    for (const uint32 vertex : mesh.Vertices()) {
        REQUIRE(positions.TryPushBack(mesh.Position(vertex)));
    }

    const uint32 picked[] = {0, 1, 2, 3};
    Array<uint32> nearest(allocator);
    REQUIRE(FindNearestOutside(mesh, positions.View(), picked, nearest));
    for (const uint32 found : nearest) {
        CHECK(found == InvalidMeshId);
    }

    const auto wrong = FindNearestOutside(mesh, {}, picked, nearest);
    CHECK(!wrong && wrong.Error() == ErrorCode::InvalidArgument);
}

} // namespace mesh_weight_edits_tests_file
