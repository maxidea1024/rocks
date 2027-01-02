#include "../../MeshOperations/Tests/MeshOperationTestSupport.h"
#include "../Private/Tools/SkinWeightPainter.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <MeshOperations/MeshBrushSurface.h>

// 한 획이 가중치를 바꾸는 규칙의 시험이다(Docs/Design/MeshModeling 6.4절).
namespace skin_weight_painter_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::mesh_operation_test;

namespace {

constexpr uint32 GridSize = 10;
constexpr uint32 Root = 0;
constexpr uint32 Arm = 1;
constexpr uint32 Hand = 2;
constexpr uint32 Middle = 5 * (GridSize + 1) + 5;

bool IsClose(float left, double right) noexcept {
    return math::Abs(static_cast<double>(left) - right) <= 1.0e-4;
}

// 1cm 격자 위에서 칠한다. 가중치가 없으므로 모두 루트 1에서 시작한다.
struct PaintBench {
    PaintBench() noexcept
        : original(allocator), positions(allocator), changed(allocator), surface(allocator),
          painter(allocator) {
    }

    bool Start() noexcept {
        if (!BuildFlatGrid(original, GridSize)) {
            return false;
        }

        for (uint32 vertex = 0; vertex < original.VertexIdLimit(); ++vertex) {
            if (!positions.TryPushBack(original.Position(vertex))) {
                return false;
            }
        }

        return surface.Build(original, positions.View()).IsOk() && painter.Start(original).IsOk();
    }

    bool StampAt(double x, double y) noexcept {
        const Optional<MeshBrushHit> hit = surface.Trace({x, y, 10.0}, {0.0, 0.0, -1.0});
        return hit.HasValue() && painter.Stamp(surface, *hit, changed).IsOk();
    }

    // 한 번 찍는 획이다.
    bool Paint(const SkinWeightStroke& stroke, double x = 5.0, double y = 5.0) noexcept {
        painter.BeginStroke(stroke);
        const bool stamped = StampAt(x, y);
        painter.KeepStroke();
        return stamped;
    }

    float WeightOf(uint32 bone, uint32 vertex = Middle) const noexcept {
        return painter.Weights()[vertex].WeightOf(bone);
    }

    SystemAllocator allocator;
    DynamicMesh original;
    Array<Vec3d> positions;
    Array<uint32> changed;
    MeshBrushSurface surface;
    SkinWeightPainter painter;
};

// 가운데와 둘레 여덟 정점에 닿고, 끝까지 세기가 1이다.
SkinWeightStroke FlatStroke(EditSkinWeightsMode mode, double strength) noexcept {
    return {.mode = mode, .radius = 1.5, .strength = strength, .falloff = 0.0, .bone = Arm};
}

} // namespace

TEST(SkinWeightPainter_Modes) {
    PaintBench bench;
    REQUIRE(bench.Start());
    CHECK(!bench.painter.HasChanges() && bench.WeightOf(Root) == 1.0f);

    REQUIRE(bench.Paint(FlatStroke(EditSkinWeightsMode::Add, 0.5)));
    CHECK(bench.changed.Size() == 9u && bench.painter.HasChanges());
    CHECK(IsClose(bench.WeightOf(Arm), 0.5) && IsClose(bench.WeightOf(Root), 0.5));
    CHECK(bench.WeightOf(Arm, 0) == 0.0f);

    REQUIRE(bench.Paint(FlatStroke(EditSkinWeightsMode::Replace, 0.8)));
    CHECK(IsClose(bench.WeightOf(Arm), 0.8));
    REQUIRE(bench.Paint(FlatStroke(EditSkinWeightsMode::Multiply, 0.5)));
    CHECK(IsClose(bench.WeightOf(Arm), 0.4) && IsClose(bench.WeightOf(Root), 0.6));

    // Ctrl로 거꾸로 한 것이다.
    const auto inverted = [](EditSkinWeightsMode mode, double strength) noexcept {
        SkinWeightStroke stroke = FlatStroke(mode, strength);
        stroke.isInverted = true;
        return stroke;
    };
    REQUIRE(bench.Paint(inverted(EditSkinWeightsMode::Multiply, 0.5)));
    CHECK(IsClose(bench.WeightOf(Arm), 0.6));
    REQUIRE(bench.Paint(inverted(EditSkinWeightsMode::Replace, 0.8)));
    CHECK(IsClose(bench.WeightOf(Arm), 0.2));
    REQUIRE(bench.Paint(inverted(EditSkinWeightsMode::Add, 0.5)));
    CHECK(bench.WeightOf(Arm) == 0.0f && bench.WeightOf(Root) == 1.0f);
    // 처음 값으로 돌아오면 바뀐 것이 없다.
    CHECK(!bench.painter.HasChanges());
}

// 한 획에서 같은 자리를 여러 번 지나도 한 번 찍은 것과 같고, 약한 찍기가 센 것을 줄이지 않는다.
TEST(SkinWeightPainter_StampsDoNotAddUp) {
    PaintBench bench;
    REQUIRE(bench.Start());
    SkinWeightStroke stroke = FlatStroke(EditSkinWeightsMode::Add, 0.25);
    stroke.falloff = 1.0;
    bench.painter.BeginStroke(stroke);
    REQUIRE(bench.StampAt(5.0, 5.0));
    const float once = bench.WeightOf(Arm);
    CHECK(IsClose(once, 0.25));
    REQUIRE(bench.StampAt(5.0, 5.0));
    CHECK(bench.changed.IsEmpty() && bench.WeightOf(Arm) == once);
    REQUIRE(bench.StampAt(6.0, 5.0));
    CHECK(bench.WeightOf(Arm) == once && IsClose(bench.WeightOf(Arm, Middle + 1), 0.25));
    bench.painter.KeepStroke();

    // 다음 획은 그 위에 더한다.
    REQUIRE(bench.Paint(stroke));
    CHECK(IsClose(bench.WeightOf(Arm), 0.5));
}

TEST(SkinWeightPainter_Relax) {
    PaintBench bench;
    REQUIRE(bench.Start());
    SkinWeightStroke dot = FlatStroke(EditSkinWeightsMode::Add, 1.0);
    dot.radius = 0.5;
    REQUIRE(bench.Paint(dot));
    CHECK(bench.changed.Size() == 1u && bench.WeightOf(Arm) == 1.0f);

    // 이웃이 모두 루트라 가운데도 루트로 간다. 이웃은 가운데에서 조금 받는다.
    SkinWeightStroke relax = FlatStroke(EditSkinWeightsMode::Relax, 0.5);
    bench.painter.BeginStroke(relax);
    REQUIRE(bench.StampAt(5.0, 5.0));
    CHECK(IsClose(bench.WeightOf(Arm), 0.5) && bench.WeightOf(Arm, Middle + 1) > 0.0f);
    REQUIRE(bench.StampAt(5.0, 5.0));
    CHECK(bench.changed.IsEmpty());
    bench.painter.KeepStroke();

    // 쌓는 획은 찍을 때마다 더 번진다. 가만히 대고 있으면 찍지 않는다.
    relax.accumulates = true;
    bench.painter.BeginStroke(relax);
    REQUIRE(bench.StampAt(5.0, 5.0));
    const float first = bench.WeightOf(Arm);
    REQUIRE(bench.StampAt(5.0, 5.0));
    CHECK(bench.WeightOf(Arm) < first);
    const Optional<Vec3d> last(Vec3d(5.0, 5.0, 0.0));
    CHECK(bench.painter.NeedsStampAt({5.0, 5.0, 0.0}, {}));
    CHECK(!bench.painter.NeedsStampAt({5.14, 5.0, 0.0}, last));
    CHECK(bench.painter.NeedsStampAt({5.16, 5.0, 0.0}, last));
}

TEST(SkinWeightPainter_CollectsAndReverts) {
    PaintBench bench;
    REQUIRE(bench.Start());
    Array<uint32> vertices(bench.allocator);
    Array<EditedBoneWeights> before(bench.allocator);
    Array<EditedBoneWeights> after(bench.allocator);
    bench.painter.BeginStroke(FlatStroke(EditSkinWeightsMode::Add, 1.0));
    REQUIRE(bench.StampAt(5.0, 5.0));
    REQUIRE(bench.painter.CollectStroke(vertices, before, after));
    REQUIRE(vertices.Size() == 9u && before.Size() == 9u && after.Size() == 9u);
    CHECK(before[0].WeightOf(Arm) == 0.0f && after[0].WeightOf(Arm) == 1.0f);

    bench.painter.RevertStroke();
    CHECK(bench.painter.StrokeVertices().Size() == 9u);
    bench.painter.KeepStroke();
    CHECK(bench.painter.StrokeVertices().IsEmpty() && !bench.painter.HasChanges() &&
          bench.WeightOf(Arm) == 0.0f);

    bench.painter.SetWeights(vertices.View(), after.View());
    CHECK(bench.painter.HasChanges() && bench.WeightOf(Arm) == 1.0f);
    // 메시를 넘긴 뒤 다시 만들어도 칠한 것이 남는다.
    {
        const DynamicMesh given = Move(bench.painter.Mesh());
    }
    REQUIRE(bench.painter.RebuildMesh());
    CHECK(bench.painter.HasChanges());
    bench.painter.SetWeights(vertices.View(), before.View());
    CHECK(!bench.painter.HasChanges());

    // 바뀐 것이 없는 획은 모을 것도 없다.
    bench.painter.BeginStroke(FlatStroke(EditSkinWeightsMode::Multiply, 0.5));
    REQUIRE(bench.StampAt(5.0, 5.0));
    REQUIRE(bench.painter.CollectStroke(vertices, before, after));
    CHECK(vertices.IsEmpty() && before.IsEmpty() && after.IsEmpty());
}

// 칠한 본을 되돌린 뒤 루트를 지우면 되돌린 본이 아니라 루트의 첫 자식으로 간다.
TEST(SkinWeightPainter_UndoneBonesAreForgotten) {
    PaintBench bench;
    REQUIRE(bench.Start());
    SkinWeightStroke stroke = FlatStroke(EditSkinWeightsMode::Add, 1.0);
    stroke.bone = Hand;
    stroke.remainder = Arm;
    Array<uint32> vertices(bench.allocator);
    Array<EditedBoneWeights> before(bench.allocator);
    Array<EditedBoneWeights> after(bench.allocator);
    bench.painter.BeginStroke(stroke);
    REQUIRE(bench.StampAt(5.0, 5.0));
    REQUIRE(bench.painter.CollectStroke(vertices, before, after));
    bench.painter.KeepStroke();
    CHECK(bench.WeightOf(Hand) == 1.0f);
    bench.painter.SetWeights(vertices.View(), before.View());

    stroke.bone = Root;
    stroke.remainder = Arm;
    stroke.isInverted = true;
    REQUIRE(bench.Paint(stroke));
    CHECK(bench.WeightOf(Root) == 0.0f && bench.WeightOf(Arm) == 1.0f &&
          bench.WeightOf(Hand) == 0.0f);
}

// 명령은 한 획에서 여러 번 바꿔도 되돌리는 것이 획 앞의 값이다.
TEST(SkinWeightPainter_ChangesGivenVertices) {
    PaintBench bench;
    REQUIRE(bench.Start());
    const uint32 vertices[] = {Middle, Middle + 1};
    const EditedBoneWeights original = bench.painter.Weights()[Middle];
    EditedBoneWeights half = original;
    half.SetWeight(Arm, 0.5f, Root);
    bench.painter.BeginStroke({});
    const EditedBoneWeights first[] = {half, original};
    REQUIRE(bench.painter.Change(vertices, first, bench.changed));
    // 값이 그대로인 정점은 닿은 것이 아니다.
    REQUIRE(bench.changed.Size() == 1u);
    CHECK(bench.changed[0] == Middle && bench.painter.StrokeVertices().Size() == 1u &&
          IsClose(bench.WeightOf(Arm), 0.5));
    const EditedBoneWeights second[] = {half, half};
    REQUIRE(bench.painter.Change(vertices, second, bench.changed));
    CHECK(bench.changed.Size() == 1u && bench.painter.StrokeVertices().Size() == 2u);

    Array<uint32> collected(bench.allocator);
    Array<EditedBoneWeights> before(bench.allocator);
    Array<EditedBoneWeights> after(bench.allocator);
    REQUIRE(bench.painter.CollectStroke(collected, before, after));
    REQUIRE(before.Size() == 2u);
    CHECK(before[0] == original && before[1] == original && after[0] == half);
    bench.painter.RevertStroke();
    bench.painter.KeepStroke();
    CHECK(!bench.painter.HasChanges());
}

// 모두 지금 가중치에서 세므로 먼저 센 정점이 다음 정점에 번지지 않고, 세기만 해서는 바뀌지 않는다.
TEST(SkinWeightPainter_RelaxesTogether) {
    PaintBench bench;
    REQUIRE(bench.Start());
    SkinWeightStroke dot = FlatStroke(EditSkinWeightsMode::Add, 1.0);
    dot.radius = 0.5;
    REQUIRE(bench.Paint(dot));
    const uint32 forward[] = {Middle, Middle + 1};
    const uint32 backward[] = {Middle + 1, Middle};
    Array<EditedBoneWeights> relaxed(bench.allocator);
    Array<EditedBoneWeights> reversed(bench.allocator);
    REQUIRE(bench.painter.RelaxTogether(forward, 0.5f, relaxed));
    REQUIRE(bench.painter.RelaxTogether(backward, 0.5f, reversed));
    REQUIRE(relaxed.Size() == 2u && reversed.Size() == 2u);
    CHECK(IsClose(relaxed[0].WeightOf(Arm), 0.5) && relaxed[1].WeightOf(Arm) > 0.0f);
    CHECK(relaxed[0] == reversed[1] && relaxed[1] == reversed[0]);
    CHECK(bench.WeightOf(Arm) == 1.0f);
}

// 메시의 16비트 값이 그대로인 변화는 단계로 남지 않는다.
TEST(SkinWeightPainter_DropsRounding) {
    PaintBench bench;
    REQUIRE(bench.Start());
    const uint32 vertices[] = {Middle};
    EditedBoneWeights quarter = bench.painter.Weights()[Middle];
    quarter.SetWeight(Arm, 0.25f, Root);
    const EditedBoneWeights start[] = {quarter};
    bench.painter.SetWeights(vertices, start);

    EditedBoneWeights nearby = quarter;
    nearby.SetWeight(Arm, 0.250001f, Root);
    REQUIRE(!(nearby == quarter));
    const EditedBoneWeights slight[] = {nearby};
    bench.painter.BeginStroke({});
    REQUIRE(bench.painter.Change(vertices, slight, bench.changed));
    bench.painter.DropRounding();
    CHECK(bench.painter.Weights()[Middle] == quarter);

    EditedBoneWeights distant = quarter;
    distant.SetWeight(Arm, 0.3f, Root);
    const EditedBoneWeights clear[] = {distant};
    REQUIRE(bench.painter.Change(vertices, clear, bench.changed));
    bench.painter.DropRounding();
    CHECK(bench.painter.Weights()[Middle] == distant);
    bench.painter.KeepStroke();
}

} // namespace skin_weight_painter_tests_file
