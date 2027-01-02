#include "MeshOperationTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <MeshOperations/EditedBoneWeights.h>
#include <MeshOperations/MeshWeightRelaxer.h>

// 붓이 가중치를 나누고 번지게 하는 계산의 시험이다(Docs/Design/MeshModeling 6.4절).
namespace edited_bone_weights_tests_file {

using namespace rocks;
using namespace rocks::mesh_operation_test;

namespace {

bool IsClose(float left, float right, float tolerance = 1.0e-5f) noexcept {
    return math::Abs(left - right) <= tolerance;
}

float TotalOf(const EditedBoneWeights& weights) noexcept {
    float total = 0.0f;
    for (const EditedBoneWeight& item : weights.Items()) {
        total += item.weight;
    }

    return total;
}

EditedBoneWeights Make(Span<const EditedBoneWeight> items) noexcept {
    return EditedBoneWeights::FromItems(items);
}

} // namespace

TEST(EditedBoneWeights_KeepsTheRatioOfTheOthers) {
    const EditedBoneWeight items[] = {{1, 0.5f}, {2, 0.375f}, {3, 0.125f}};
    EditedBoneWeights weights = Make(items);
    weights.SetWeight(1, 0.2f, 0);
    CHECK(IsClose(weights.WeightOf(1), 0.2f));
    CHECK(IsClose(weights.WeightOf(2), 0.6f));
    CHECK(IsClose(weights.WeightOf(3), 0.2f));

    // 새 본도 나머지에서 가져온다.
    weights.SetWeight(7, 0.5f, 0);
    CHECK(IsClose(weights.WeightOf(7), 0.5f));
    CHECK(IsClose(weights.WeightOf(2), 0.3f));

    weights.SetWeight(7, 4.0f, 0);
    CHECK(weights.WeightOf(7) == 1.0f);
    CHECK(weights.WeightOf(2) == 0.0f);
    weights.SetWeight(7, -1.0f, 0);
    CHECK(weights.WeightOf(7) == 0.0f);
    CHECK(IsClose(TotalOf(weights), 1.0f));
}

TEST(EditedBoneWeights_GivesTheRestToARememberedBone) {
    const EditedBoneWeight items[] = {{1, 0.75f}, {2, 0.25f}};
    EditedBoneWeights weights = Make(items);
    weights.SetWeight(1, 1.0f, 9);
    CHECK(weights.WeightOf(2) == 0.0f);
    CHECK(weights.Items().Size() == 2);
    weights.SetWeight(1, 0.4f, 9);
    CHECK(IsClose(weights.WeightOf(2), 0.6f));
    CHECK(weights.WeightOf(9) == 0.0f);
}

TEST(EditedBoneWeights_GivesTheRestToTheParent) {
    const EditedBoneWeight items[] = {{5, 1.0f}};
    EditedBoneWeights weights = Make(items);
    weights.SetWeight(5, 0.25f, 4);
    CHECK(IsClose(weights.WeightOf(5), 0.25f));
    CHECK(IsClose(weights.WeightOf(4), 0.75f));

    // 본이 하나뿐인 메시는 줄 곳이 없다.
    EditedBoneWeights alone = EditedBoneWeights::From({});
    alone.SetWeight(0, 0.25f, 0);
    CHECK(alone.WeightOf(0) == 1.0f);
    CHECK(alone.Items().Size() == 1);
}

TEST(EditedBoneWeights_MakesRoomForTheEditedBone) {
    EditedBoneWeight items[EditedBoneWeights::MaxCount];
    for (uint32 index = 0; index < EditedBoneWeights::MaxCount; ++index) {
        items[index] = {index, static_cast<float>(index + 1)};
    }

    EditedBoneWeights weights = Make(items);
    weights.SetWeight(40, 0.001f, 0);
    CHECK(weights.Items().Size() == EditedBoneWeights::MaxCount);
    CHECK(weights.WeightOf(0) == 0.0f);
    CHECK(IsClose(weights.WeightOf(40), 0.001f));
    CHECK(IsClose(TotalOf(weights), 1.0f));

    // 지금 본이 가장 작아도 남는다.
    weights.SetWeight(41, 0.5f, 0);
    weights.SetWeight(41, 0.0001f, 0);
    CHECK(IsClose(weights.WeightOf(41), 0.0001f));
    CHECK(IsClose(TotalOf(weights), 1.0f));
}

TEST(EditedBoneWeights_RoundTripsThroughTheMesh) {
    const MeshBoneWeight stored[] = {{3, 40000}, {1, 20000}, {2, 5535}};
    const MeshBoneWeights before = MeshBoneWeights::From(stored);
    const MeshBoneWeights after = EditedBoneWeights::From(before).ToMesh();
    for (const uint32 bone : {1u, 2u, 3u}) {
        CHECK(after.WeightOf(bone) == before.WeightOf(bone));
    }

    // 빈 정점은 루트를 따른다. 0인 본은 메시에 가지 않는다.
    EditedBoneWeights empty = EditedBoneWeights::From({});
    CHECK(empty.WeightOf(0) == 1.0f);
    empty.SetWeight(6, 1.0f, 0);
    CHECK(empty.ToMesh().Count() == 1);
    CHECK(empty.ToMesh().WeightOf(6) == MeshBoneWeights::Total);
}

namespace {

struct RelaxFixture {
    explicit RelaxFixture(uint32 size) noexcept : size_(size) {
    }

    bool Start() noexcept {
        if (!BuildFlatGrid(mesh, size_) || !relaxer.Build(mesh)) {
            return false;
        }

        for (uint32 vertex = 0; vertex < mesh.VertexIdLimit(); ++vertex) {
            if (!weights.TryPushBack(EditedBoneWeights::From({}))) {
                return false;
            }
        }

        return true;
    }

    uint32 size_;
    SystemAllocator allocator;
    DynamicMesh mesh{allocator};
    MeshWeightRelaxer relaxer{allocator};
    Array<EditedBoneWeights> weights{allocator};
    Array<EditedBoneWeights> relaxed{allocator};
};

} // namespace

TEST(MeshWeightRelaxer_MovesTowardTheNeighbors) {
    RelaxFixture fixture(2);
    REQUIRE(fixture.Start());
    const EditedBoneWeight other[] = {{3, 1.0f}};
    fixture.weights[4] = Make(other);
    const uint32 center[] = {4};
    const float half[] = {0.5f};
    REQUIRE(fixture.relaxer.Relax(center, half, fixture.weights.View(), fixture.relaxed));
    CHECK(IsClose(fixture.relaxed[0].WeightOf(3), 0.5f));
    CHECK(IsClose(fixture.relaxed[0].WeightOf(0), 0.5f));

    const float full[] = {1.0f};
    REQUIRE(fixture.relaxer.Relax(center, full, fixture.weights.View(), fixture.relaxed));
    CHECK(IsClose(fixture.relaxed[0].WeightOf(0), 1.0f));

    const float mismatched[] = {1.0f, 1.0f};
    CHECK(fixture.relaxer.Relax(center, mismatched, fixture.weights.View(), fixture.relaxed)
              .Error() == ErrorCode::InvalidArgument);
}

TEST(MeshWeightRelaxer_IgnoresTheOrderOfVertices) {
    RelaxFixture fixture(3);
    REQUIRE(fixture.Start());
    for (uint32 vertex = 0; vertex < fixture.weights.Size(); vertex += 3) {
        const EditedBoneWeight other[] = {{1 + vertex % 5, 1.0f}};
        fixture.weights[vertex] = Make(other);
    }

    const uint32 forward[] = {5, 6, 9, 10};
    const uint32 backward[] = {10, 9, 6, 5};
    const float amounts[] = {0.7f, 0.7f, 0.7f, 0.7f};
    REQUIRE(fixture.relaxer.Relax(forward, amounts, fixture.weights.View(), fixture.relaxed));
    Array<EditedBoneWeights> reversed(fixture.allocator);
    REQUIRE(fixture.relaxer.Relax(backward, amounts, fixture.weights.View(), reversed));
    for (usize index = 0; index < 4; ++index) {
        CHECK(fixture.relaxed[index] == reversed[3 - index]);
    }
}

TEST(MeshWeightRelaxer_WeakStampsAddUp) {
    RelaxFixture fixture(2);
    REQUIRE(fixture.Start());
    const EditedBoneWeight other[] = {{3, 1.0f}};
    fixture.weights[4] = Make(other);
    // 한 번의 변화가 16비트의 한 칸보다 작다.
    const uint32 center[] = {4};
    const float weak[] = {5.0e-6f};
    for (uint32 stamp = 0; stamp < 800; ++stamp) {
        REQUIRE(fixture.relaxer.Relax(center, weak, fixture.weights.View(), fixture.relaxed));
        fixture.weights[4] = fixture.relaxed[0];
    }

    CHECK(IsClose(fixture.weights[4].WeightOf(3), 0.996f, 1.0e-3f));
    CHECK(fixture.weights[4].WeightOf(3) < 0.9975f);
}

TEST(MeshWeightRelaxer_LeavesAVertexWithoutNeighbors) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    REQUIRE(mesh.AddVertex({0.0, 0.0, 0.0}));
    MeshWeightRelaxer relaxer(allocator);
    REQUIRE(relaxer.Build(mesh));
    const EditedBoneWeight item[] = {{2, 1.0f}};
    const EditedBoneWeights weights[] = {Make(item)};
    const uint32 vertex[] = {0};
    const float amount[] = {1.0f};
    Array<EditedBoneWeights> relaxed(allocator);
    REQUIRE(relaxer.Relax(vertex, amount, weights, relaxed));
    CHECK(relaxed[0] == weights[0]);
}

} // namespace edited_bone_weights_tests_file
