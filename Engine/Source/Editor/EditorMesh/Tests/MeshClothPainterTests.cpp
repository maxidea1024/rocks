#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Clothing/ClothingState.h"
#include "../Private/Clothing/Paint/ClothPainter.h"
#include "MeshClothTestSupport.h"

#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorMesh/ClothPaintSettings.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>

// 천 칠하기 한 획의 시험이다(Docs/Design/MeshEditor 14.8절 MX6d): 도구마다 획의 값과 실행 취소
// 하나, 흐름, 기록 없는 획, Gradient 고르기와 적용, 획을 버리는 때, 고칠 수 없는 때.
namespace mesh_cloth_painter_tests_file {

using namespace mesh_cloth_test;
using editor::ClothGradientPoint;
using editor::ClothingState;
using editor::ClothPainter;
using editor::ClothPaintMesh;
using editor::ClothPaintPointer;
using editor::ClothPaintSettings;
using editor::ClothPaintTool;

namespace {

// 한 변에 정점 셋, 간격 10 cm인 판이다. 정점 번호 = y × 3 + x다.
constexpr uint32 GridSide = 3;
constexpr uint32 GridVertices = GridSide * GridSide;
constexpr float GridStep = 10.0f;
constexpr uint32 GridCenter = 4;
constexpr float GridValue = 5.0f;
constexpr StringView StrokeTitle = "Painting Cloth Property Values";

bool MakeGrid(ClothingLod& lod) noexcept {
    Allocator& allocator = lod.simMesh.positions.GetAllocator();
    Array<Vec3> positions(allocator);
    Array<Vec3> normals(allocator);
    Array<uint32> indices(allocator);
    bool made = true;
    for (uint32 vertex = 0; vertex < GridVertices; ++vertex) {
        const float x = static_cast<float>(vertex % GridSide) * GridStep;
        const float y = static_cast<float>(vertex / GridSide) * GridStep;
        made = made && positions.TryPushBack(Vec3(x, y, 0)).IsOk() &&
               normals.TryPushBack(Vec3(0, 0, 1)).IsOk();
    }

    for (uint32 y = 0; y + 1 < GridSide; ++y) {
        for (uint32 x = 0; x + 1 < GridSide; ++x) {
            const uint32 first = y * GridSide + x;
            const uint32 corners[] = {
                first,           first + 1, first + GridSide, first + 1, first + GridSide + 1,
                first + GridSide};
            for (const uint32 corner : corners) {
                made = made && indices.TryPushBack(corner).IsOk();
            }
        }
    }

    lod.simMesh.positions = Move(positions);
    lod.simMesh.normals = Move(normals);
    lod.simMesh.indices = Move(indices);
    for (ClothWeightMap& mask : lod.weightMaps) {
        const float value = mask.values.IsEmpty() ? 0.0f : mask.values[0];
        mask.values.Clear();
        for (uint32 vertex = 0; vertex < GridVertices; ++vertex) {
            made = made && mask.values.TryPushBack(value).IsOk();
        }
    }

    return made;
}

// Cloak LOD 0이 판이고 그 첫 마스크 "Reach"(값 5)를 고른 칠하기다.
struct PainterBench {
    PainterBench() noexcept
        : window(scene.allocator, ""), state(scene.allocator), painter(scene.allocator) {
        bool grid = false;
        ready = scene.ready && AddCloths(scene, true) &&
                scene.EditBody(ClothFields,
                               [&](SkeletalMesh& mesh) noexcept {
                                   grid = MakeGrid(mesh.clothing[0].lods[0]);
                               }) &&
                grid &&
                state
                    .Start({.document = scene.bodyDoc,
                            .commands = &scene.commands,
                            .mesh = scene.body,
                            .window = &window})
                    .IsOk();
        settings.radius = 1.0f;
        settings.falloff = 1.0f;
        if (ready) {
            state.SelectCloth(0);
            painter.Start(state);
            Use(ClothPaintTool::Brush);
        }
    }

    ~PainterBench() noexcept {
        painter.Stop();
        state.Release();
    }

    void Use(ClothPaintTool tool) noexcept {
        painter.Sync(tool);
        records = Records();
    }

    usize Records() noexcept {
        return scene.bodyDoc->History().UndoCount();
    }

    // Use 뒤로 기록이 count개 늘었는지다.
    bool Recorded(usize count) noexcept {
        return Records() == records + count;
    }

    bool Undo() noexcept {
        const bool undone = scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess();
        painter.Sync(painter.Tool());
        return undone;
    }

    // vertex를 위(+Z)에서 똑바로 내려다보는 포인터다.
    static ClothPaintPointer At(uint32 vertex) noexcept {
        ClothPaintPointer pointer;
        pointer.origin = Vec3d(static_cast<double>(vertex % GridSide) * GridStep,
                               static_cast<double>(vertex / GridSide) * GridStep, 100.0);
        pointer.direction = Vec3d(0.0, 0.0, -1.0);
        pointer.viewPosition = pointer.origin;
        return pointer;
    }

    static ClothPaintPointer Outside() noexcept {
        ClothPaintPointer pointer = At(0);
        pointer.origin = Vec3d(-50.0, -50.0, 100.0);
        return pointer;
    }

    // 누르고 바로 떼는 획이다.
    bool Click(const ClothPaintPointer& pointer) noexcept {
        return painter.BeginStroke(settings, pointer) && painter.EndStroke();
    }

    bool Shown(uint32 vertex, float value) const noexcept {
        return vertex < painter.Values().Size() &&
               math::Abs(painter.Values()[vertex] - value) < 1.0e-3f;
    }

    // 문서에 있는 mask의 값이다.
    float Stored(uint32 vertex, uint32 mask = 0) noexcept {
        float value = -1.0f;
        CHECK(scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
            value = mesh.clothing[0].lods[0].weightMaps[mask].values[vertex];
            return true;
        }));
        return value;
    }

    Scene scene;
    RecordingWindow window;
    ClothingState state;
    ClothPainter painter;
    ClothPaintSettings settings;
    usize records = 0;
    bool ready = false;
};

} // namespace

// Brush 한 획은 뗄 때 문서에 한 번 쓰인다. 획 중의 값은 화면에만 보인다. 실행 취소 하나로 돌아간다.
TEST(MeshClothPainter_BrushStrokeIsOneRecord) {
    PainterBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.painter.IsReady());
    CHECK(bench.painter.Mesh().VertexCount() == GridVertices);

    REQUIRE(bench.painter.BeginStroke(bench.settings, PainterBench::At(GridCenter)));
    CHECK(bench.painter.IsPainting());
    CHECK(bench.Shown(GridCenter, 52.5f) && bench.Shown(0, GridValue));
    CHECK(bench.Stored(GridCenter) == GridValue && bench.Recorded(0));

    // 끌면 지나는 곳을 이어 칠하고, 멈춰 있으면 쌓인다.
    bench.painter.ContinueStroke(bench.settings, PainterBench::At(GridCenter));
    bench.painter.ContinueStroke(bench.settings, PainterBench::At(8));
    CHECK(bench.Shown(GridCenter, 76.25f) && bench.Shown(8, 52.5f));
    REQUIRE(bench.painter.EndStroke());
    CHECK(!bench.painter.IsPainting() && bench.Recorded(1));
    CHECK(bench.scene.bodyDoc->History().NextUndoTitle() == StrokeTitle);
    CHECK(math::Abs(bench.Stored(GridCenter) - 76.25f) < 1.0e-3f);

    bench.painter.Sync(ClothPaintTool::Brush);
    CHECK(bench.Shown(GridCenter, 76.25f) && bench.Shown(8, 52.5f));
    REQUIRE(bench.Undo());
    CHECK(bench.Shown(GridCenter, GridValue) && bench.Shown(8, GridValue));
    CHECK(bench.window.notices == 0u && bench.window.errors == 0u);
}

// 획 사이에 화면을 그리지 않아도 다음 획은 앞 획이 쓴 값에서 시작한다.
TEST(MeshClothPainter_StrokesInARowNeedNoSync) {
    PainterBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.Click(PainterBench::At(GridCenter)) && bench.Click(PainterBench::At(GridCenter)));
    CHECK(bench.Recorded(2) && math::Abs(bench.Stored(GridCenter) - 76.25f) < 1.0e-3f);
}

// Falloff가 1보다 작으면 반지름 × Falloff까지 온전히, 그 밖은 반지름까지 줄어들며 칠한다.
TEST(MeshClothPainter_BrushFallsOff) {
    PainterBench bench;
    REQUIRE(bench.ready);
    bench.settings.radius = 20.0f;
    bench.settings.falloff = 0.6f;
    REQUIRE(bench.painter.BeginStroke(bench.settings, PainterBench::At(GridCenter)));
    CHECK(bench.Shown(GridCenter, 52.5f) && bench.Shown(1, 52.5f));
    // 모서리는 14.142 cm다: 5 + 95 × 0.5 × (20 - 14.142) / 8.
    CHECK(math::Abs(bench.painter.Values()[0] - 39.781f) < 1.0e-2f);
    CHECK(bench.painter.EndStroke() && bench.Recorded(1));
}

// 천을 맞히지 못한 누름은 획이 아니다. 획 중에 벗어나면 그동안만 칠하지 않는다.
TEST(MeshClothPainter_MissDoesNotPaint) {
    PainterBench bench;
    REQUIRE(bench.ready);
    CHECK(!bench.painter.BeginStroke(bench.settings, PainterBench::Outside()));
    CHECK(!bench.painter.IsPainting() && bench.painter.EndStroke());

    REQUIRE(bench.painter.BeginStroke(bench.settings, PainterBench::At(0)));
    bench.painter.ContinueStroke(bench.settings, PainterBench::Outside());
    CHECK(bench.painter.IsPainting() && bench.Shown(0, 52.5f));
    CHECK(bench.painter.EndStroke() && bench.Recorded(1));
}

// 값이 그대로인 획은 기록하지 않는다. 버린 획은 문서에 닿지 않는다.
TEST(MeshClothPainter_UnchangedAndCanceledStrokes) {
    PainterBench bench;
    REQUIRE(bench.ready);
    bench.settings.paintValue = GridValue;
    CHECK(bench.Click(PainterBench::At(GridCenter)) && bench.Recorded(0));

    bench.settings.paintValue = 100.0f;
    REQUIRE(bench.painter.BeginStroke(bench.settings, PainterBench::At(GridCenter)));
    bench.painter.CancelStroke();
    CHECK(!bench.painter.IsPainting() && bench.Shown(GridCenter, GridValue));
    CHECK(bench.painter.EndStroke() && bench.Recorded(0));
    CHECK(bench.Stored(GridCenter) == GridValue);
}

// Ignore Back-Facing이면 시점을 등진 면의 정점을 칠하지 않는다(판의 앞면은 -Z 쪽이다).
TEST(MeshClothPainter_IgnoresBackFacing) {
    PainterBench bench;
    REQUIRE(bench.ready);
    bench.settings.ignoreBackFacing = true;
    CHECK(bench.Click(PainterBench::At(GridCenter)) && bench.Recorded(0));

    ClothPaintPointer below = PainterBench::At(GridCenter);
    below.origin.z = -100.0;
    below.direction = Vec3d(0.0, 0.0, 1.0);
    below.viewPosition = below.origin;
    CHECK(bench.Click(below) && bench.Recorded(1));
    CHECK(math::Abs(bench.Stored(GridCenter) - 52.5f) < 1.0e-3f);
}

// Smooth는 Smooth의 세기를 쓴다. 이웃 평균이 5라 칠한 정점이 절반 내려간다.
TEST(MeshClothPainter_SmoothUsesItsStrength) {
    PainterBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Click(PainterBench::At(GridCenter)));
    bench.Use(ClothPaintTool::Smooth);
    bench.settings.smoothStrength = 0.5f;
    bench.settings.strength = 0.0f;
    CHECK(bench.Click(PainterBench::At(GridCenter)) && bench.Recorded(1));
    CHECK(math::Abs(bench.Stored(GridCenter) - 28.75f) < 1.0e-3f);
}

// Fill은 브러시 반지름과 상관없이 가장 가까운 정점에서 채우고, 끌어도 다시 채우지 않는다.
TEST(MeshClothPainter_FillsOncePerStroke) {
    PainterBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Click(PainterBench::At(GridCenter)));
    bench.Use(ClothPaintTool::Fill);
    bench.settings.fillValue = 40.0f;
    ClothPaintPointer corner = PainterBench::At(0);
    corner.origin.x += 3.0;
    REQUIRE(bench.painter.BeginStroke(bench.settings, corner));
    CHECK(bench.Shown(0, 40.0f) && bench.Shown(8, 40.0f) && bench.Shown(GridCenter, 52.5f));

    bench.painter.ContinueStroke(bench.settings, PainterBench::At(GridCenter));
    CHECK(bench.Shown(GridCenter, 52.5f));
    CHECK(bench.painter.EndStroke() && bench.Recorded(1));

    // 문턱 안이면 가운데까지 채운다.
    bench.painter.Sync(ClothPaintTool::Fill);
    bench.settings.fillThreshold = 20.0f;
    bench.settings.fillValue = 10.0f;
    CHECK(bench.Click(PainterBench::At(8)));
    CHECK(bench.Stored(GridCenter) == 10.0f && bench.Stored(0) == 10.0f);
}

// Gradient는 점을 고를 뿐 값을 쓰지 않는다. 한 정점은 한쪽에만 들고, 지우기는 지금 쪽만 뺀다.
TEST(MeshClothPainter_GradientPicksPoints) {
    PainterBench bench;
    REQUIRE(bench.ready);
    bench.Use(ClothPaintTool::Gradient);
    CHECK(bench.painter.GradientPoints().IsEmpty() && !bench.painter.CanApplyGradient());

    ClothPaintPointer pointer = PainterBench::At(0);
    REQUIRE(bench.Click(pointer));
    REQUIRE(bench.painter.GradientPoints().Size() == GridVertices);
    CHECK(bench.painter.GradientPoints()[0] == ClothGradientPoint::Start);
    CHECK(!bench.painter.CanApplyGradient());

    // 정점에서 2 cm보다 멀면 아무것도 고르지 않는다.
    ClothPaintPointer between = PainterBench::At(1);
    between.origin.x -= 5.0;
    REQUIRE(bench.Click(between));
    CHECK(bench.painter.GradientPoints()[1] == ClothGradientPoint::None);

    pointer.endPoints = true;
    REQUIRE(bench.Click(pointer));
    CHECK(bench.painter.GradientPoints()[0] == ClothGradientPoint::End);

    pointer.endPoints = false;
    pointer.erase = true;
    REQUIRE(bench.Click(pointer));
    CHECK(bench.painter.GradientPoints()[0] == ClothGradientPoint::End);
    pointer.endPoints = true;
    REQUIRE(bench.Click(pointer));
    CHECK(bench.painter.GradientPoints()[0] == ClothGradientPoint::None);

    // Use Regular Brush면 반지름 안을 모두 고른다.
    bench.settings.gradientUsesBrush = true;
    bench.settings.radius = 10.5f;
    REQUIRE(bench.Click(PainterBench::At(GridCenter)));
    uint32 picked = 0;
    for (const ClothGradientPoint point : bench.painter.GradientPoints()) {
        picked += point == ClothGradientPoint::Start ? 1u : 0u;
    }

    CHECK(picked == 5u);
    CHECK(bench.Recorded(0));
}

// 적용은 실행 취소 하나이고 고른 점을 비운다. 도구·마스크·LOD를 바꿔도 비운다.
TEST(MeshClothPainter_GradientAppliesOnce) {
    PainterBench bench;
    REQUIRE(bench.ready);
    bench.Use(ClothPaintTool::Gradient);
    CHECK(!bench.painter.ApplyGradient(bench.settings) && bench.Recorded(0));
    ClothPaintPointer end = PainterBench::At(8);
    end.endPoints = true;
    REQUIRE(bench.Click(PainterBench::At(0)) && bench.Click(end));
    REQUIRE(bench.painter.CanApplyGradient());
    REQUIRE(bench.painter.ApplyGradient(bench.settings));
    CHECK(bench.Recorded(1));
    CHECK(bench.scene.bodyDoc->History().NextUndoTitle() == StringView("Apply gradient"));
    CHECK(bench.Stored(0) == 0.0f && bench.Stored(8) == 100.0f);
    CHECK(math::Abs(bench.Stored(GridCenter) - 50.0f) < 1.0e-3f);

    bench.painter.Sync(ClothPaintTool::Gradient);
    CHECK(bench.Shown(8, 100.0f) && bench.painter.GradientPoints().IsEmpty());
    CHECK(!bench.painter.ApplyGradient(bench.settings) && bench.Recorded(1));
    REQUIRE(bench.Undo());
    CHECK(bench.Shown(8, GridValue));

    // 문서가 바뀌어도 정점 수가 같으면 고른 점이 남는다.
    REQUIRE(bench.Click(PainterBench::At(0)) && bench.Click(end));
    REQUIRE(bench.scene.EditBody(ClothFields, [](SkeletalMesh& mesh) noexcept {
        mesh.clothing[0].lods[0].weightMaps[0].values[2] = 33.0f;
    }));
    bench.painter.Sync(ClothPaintTool::Gradient);
    CHECK(bench.painter.CanApplyGradient());

    bench.state.SelectMask(1);
    bench.painter.Sync(ClothPaintTool::Gradient);
    CHECK(bench.painter.GradientPoints().IsEmpty());
    REQUIRE(bench.Click(PainterBench::At(0)));
    bench.state.SelectLod(1);
    bench.painter.Sync(ClothPaintTool::Gradient);
    CHECK(bench.painter.GradientPoints().IsEmpty());

    bench.state.SelectLod(0);
    bench.painter.Sync(ClothPaintTool::Gradient);
    REQUIRE(bench.Click(PainterBench::At(0)));
    bench.painter.Sync(ClothPaintTool::Brush);
    CHECK(bench.painter.GradientPoints().IsEmpty());
}

// 획 중에 문서나 마스크 고르기가 바뀌면 그 획을 버린다.
TEST(MeshClothPainter_DropsStrokeWhenSourceChanges) {
    PainterBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.painter.BeginStroke(bench.settings, PainterBench::At(0)));
    bench.state.SelectMask(1);
    bench.painter.Sync(ClothPaintTool::Brush);
    CHECK(!bench.painter.IsPainting() && bench.Shown(0, 7.0f) && bench.Recorded(0));
    // 버린 획은 떼는 자리에 한 번 알린다.
    CHECK(!bench.painter.EndStroke() && bench.painter.EndStroke());

    REQUIRE(bench.painter.BeginStroke(bench.settings, PainterBench::At(0)));
    REQUIRE(bench.scene.EditBody(ClothFields, [](SkeletalMesh& mesh) noexcept {
        mesh.clothing[0].lods[0].weightMaps[1].values[2] = 33.0f;
    }));
    bench.painter.Sync(ClothPaintTool::Brush);
    CHECK(!bench.painter.IsPainting() && !bench.painter.EndStroke());
    CHECK(bench.Stored(0, 1) == 7.0f && bench.Shown(2, 33.0f) && bench.Recorded(1));

    // 같은 상태에서 다시 맞추면 획이 이어진다.
    REQUIRE(bench.painter.BeginStroke(bench.settings, PainterBench::At(0)));
    bench.painter.Sync(ClothPaintTool::Brush);
    CHECK(bench.painter.IsPainting() && bench.painter.EndStroke() && bench.Recorded(2));

    // 끝내기 직전에 문서가 바뀌면 맞추지 않았어도 그 변경을 덮지 않는다.
    REQUIRE(bench.painter.BeginStroke(bench.settings, PainterBench::At(GridCenter)));
    REQUIRE(bench.scene.EditBody(ClothFields, [](SkeletalMesh& mesh) noexcept {
        mesh.clothing[0].lods[0].weightMaps[1].values[2] = 44.0f;
    }));
    CHECK(!bench.painter.EndStroke() && !bench.painter.IsPainting());
    CHECK(bench.Stored(2, 1) == 44.0f && bench.Recorded(3));
}

// 획 중의 실행 취소와 LOD·천 지우기, 상태 내려놓기는 획을 버린다. 도구를 바꾸면 조용히 그만둔다.
TEST(MeshClothPainter_DropsStrokeWhenTargetGoes) {
    PainterBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Click(PainterBench::At(0)));
    REQUIRE(bench.painter.BeginStroke(bench.settings, PainterBench::At(GridCenter)));
    REQUIRE(bench.Undo());
    CHECK(!bench.painter.IsPainting() && !bench.painter.EndStroke() && bench.Recorded(0));
    CHECK(bench.Stored(0) == GridValue && bench.Stored(GridCenter) == GridValue);

    REQUIRE(bench.painter.BeginStroke(bench.settings, PainterBench::At(0)));
    bench.painter.Sync(ClothPaintTool::Smooth);
    CHECK(!bench.painter.IsPainting() && bench.painter.EndStroke() && bench.Recorded(0));
    bench.painter.Sync(ClothPaintTool::Brush);

    REQUIRE(bench.painter.BeginStroke(bench.settings, PainterBench::At(0)));
    REQUIRE(bench.state.Editing().DeleteLastLod(0));
    CHECK(!bench.painter.EndStroke() && bench.painter.IsReady() && bench.Recorded(1));

    REQUIRE(bench.painter.BeginStroke(bench.settings, PainterBench::At(0)));
    REQUIRE(bench.state.Editing().DeleteCloth(0));
    CHECK(!bench.painter.EndStroke() && !bench.painter.IsReady() && bench.Recorded(2));

    REQUIRE(bench.Undo());
    bench.state.SelectCloth(0);
    REQUIRE(bench.painter.BeginStroke(bench.settings, PainterBench::At(0)));
    bench.state.Release();
    CHECK(!bench.painter.EndStroke() && !bench.painter.IsReady());
    CHECK(!bench.painter.BeginStroke(bench.settings, PainterBench::At(0)));
    CHECK(bench.Stored(0) == GridValue && bench.window.notices == 0u);
}

// 읽기 전용 문서는 칠하지 못한다. 획 중에 읽기 전용이 되면 쓰지 못한 것을 한 번 알린다.
TEST(MeshClothPainter_ReadOnlyDocument) {
    PainterBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.painter.BeginStroke(bench.settings, PainterBench::At(0)));
    bench.scene.bodyDoc->SetReadOnly(true);
    CHECK(!bench.painter.EndStroke() && !bench.painter.IsPainting());
    CHECK(bench.window.notices == 1u && bench.Recorded(0) && bench.Shown(0, GridValue));
    CHECK(!bench.painter.BeginStroke(bench.settings, PainterBench::At(0)));
    CHECK(bench.painter.ValueAt(bench.settings, PainterBench::At(0)).HasValue());

    bench.scene.bodyDoc->SetReadOnly(false);
    bench.Use(ClothPaintTool::Gradient);
    ClothPaintPointer end = PainterBench::At(8);
    end.endPoints = true;
    REQUIRE(bench.Click(PainterBench::At(0)) && bench.Click(end));
    REQUIRE(bench.painter.CanApplyGradient());
    bench.scene.bodyDoc->SetReadOnly(true);
    CHECK(!bench.painter.CanApplyGradient() && !bench.painter.ApplyGradient(bench.settings));
    CHECK(bench.Recorded(0) && bench.window.notices == 1u);
    bench.scene.bodyDoc->SetReadOnly(false);
    CHECK(bench.painter.CanApplyGradient());
}

// 할당에 실패한 획은 문서를 두고 한 번 알린다. Gradient 적용이 실패하면 고른 점이 남는다.
TEST(MeshClothPainter_AllocationFailures) {
    PainterBench bench;
    REQUIRE(bench.ready);
    test::NFailAllocator failing(bench.scene.allocator);
    ClothPainter painter(failing);
    painter.Start(bench.state);
    failing.FailOnAttempt(1);
    painter.Sync(ClothPaintTool::Brush);
    CHECK(!painter.IsReady() && painter.Values().IsEmpty());

    // 읽지 못한 값은 문서나 고르기가 바뀔 때 다시 읽는다.
    failing.DisableFailure();
    bench.state.SelectMask(1);
    painter.Sync(ClothPaintTool::Brush);
    bench.state.SelectMask(0);
    painter.Sync(ClothPaintTool::Brush);
    REQUIRE(painter.IsReady());

    failing.FailOnAttempt(1);
    CHECK(painter.BeginStroke(bench.settings, PainterBench::At(0)) && !painter.IsPainting());
    CHECK(bench.window.notices == 1u && bench.Recorded(0));
    CHECK(!painter.EndStroke() && painter.EndStroke());
    failing.DisableFailure();
    CHECK(painter.BeginStroke(bench.settings, PainterBench::At(0)) && painter.EndStroke());
    CHECK(bench.Recorded(1));

    ClothPainter gradient(failing);
    gradient.Start(bench.state);
    gradient.Sync(ClothPaintTool::Gradient);
    REQUIRE(gradient.IsReady());
    ClothPaintPointer end = PainterBench::At(8);
    end.endPoints = true;
    CHECK(gradient.BeginStroke(bench.settings, PainterBench::At(0)) && gradient.EndStroke());
    CHECK(gradient.BeginStroke(bench.settings, end) && gradient.EndStroke());
    REQUIRE(gradient.CanApplyGradient());
    failing.FailFromAttempt(1);
    CHECK(!gradient.ApplyGradient(bench.settings) && gradient.CanApplyGradient());
    CHECK(bench.window.notices == 2u && bench.Recorded(1));
    failing.DisableFailure();
    CHECK(gradient.ApplyGradient(bench.settings) && bench.Recorded(2));
    gradient.Stop();
    painter.Stop();
}

// 칠할 메시를 옮기다 실패하면 몇 번째 할당이든 앞 내용이 남는다.
TEST(MeshClothPainter_PaintMeshKeepsOldOnFailure) {
    PainterBench bench;
    REQUIRE(bench.ready);
    test::NFailAllocator failing(bench.scene.allocator);
    ClothPaintMesh mesh(failing);
    REQUIRE(bench.state.Editing().ReadPaintMesh(0, 0, 0, mesh));
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 100; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto read = bench.state.Editing().ReadPaintMesh(0, 0, 1, mesh);
        failing.DisableFailure();
        if (read) {
            break;
        }

        ++failures;
        CHECK(read.Error() == ErrorCode::OutOfMemory);
        CHECK(mesh.VertexCount() == GridVertices && mesh.Values()[0] == GridValue);
    }

    CHECK(failures >= 4u && mesh.Values()[0] == 7.0f);
}

// "Cloth Value"의 값이다. 획 중에는 칠하는 값이고, 천 밖이면 없다.
TEST(MeshClothPainter_ReadsValueUnderPointer) {
    PainterBench bench;
    REQUIRE(bench.ready);
    CHECK(!bench.painter.ValueAt(bench.settings, PainterBench::Outside()).HasValue());
    ClothPaintPointer pointer = PainterBench::At(GridCenter);
    pointer.origin.x += 2.0;
    Optional<float> value = bench.painter.ValueAt(bench.settings, pointer);
    REQUIRE(value.HasValue());
    CHECK(value.Value() == GridValue);

    REQUIRE(bench.painter.BeginStroke(bench.settings, PainterBench::At(GridCenter)));
    value = bench.painter.ValueAt(bench.settings, pointer);
    REQUIRE(value.HasValue());
    CHECK(math::Abs(value.Value() - 52.5f) < 1.0e-3f);
    bench.painter.CancelStroke();
}

// 고른 마스크가 없거나 Stop 뒤에는 칠할 것이 없다.
TEST(MeshClothPainter_NeedsMask) {
    PainterBench bench;
    REQUIRE(bench.ready);
    bench.state.SelectCloth(1);
    bench.painter.Sync(ClothPaintTool::Brush);
    CHECK(!bench.painter.IsReady() && bench.painter.Values().IsEmpty());
    CHECK(!bench.painter.BeginStroke(bench.settings, PainterBench::At(0)));

    bench.state.SelectCloth(0);
    bench.painter.Sync(ClothPaintTool::Brush);
    CHECK(bench.painter.IsReady());
    bench.painter.Stop();
    CHECK(!bench.painter.IsReady());
    CHECK(!bench.painter.Trace(PainterBench::At(0)).HasValue());
    bench.painter.Sync(ClothPaintTool::Brush);
    CHECK(!bench.painter.IsReady());
}

// 값 쓰기와 읽기의 실패: 길이가 다른 값은 문서를 그대로 두고 알리고, 번호 밖은 InvalidArgument다.
TEST(MeshClothPainter_EditingFailures) {
    PainterBench bench;
    REQUIRE(bench.ready);
    const float few[] = {1.0f, 2.0f};
    CHECK(!bench.state.Editing().SetMaskValues(0, 0, 0, StrokeTitle, few));
    CHECK(bench.window.notices == 1u && bench.Recorded(0) && bench.Stored(0) == GridValue);
    float infinite[GridVertices] = {};
    infinite[3] = platform::PlatformMath::Infinity<float>();
    CHECK(!bench.state.Editing().SetMaskValues(0, 0, 0, StrokeTitle, infinite));
    CHECK(bench.window.notices == 2u && bench.Recorded(0) && bench.Stored(3) == GridValue);

    ClothPaintMesh mesh(bench.scene.allocator);
    const auto read = bench.state.Editing().ReadPaintMesh(0, 0, 99, mesh);
    CHECK(!read && read.Error() == ErrorCode::InvalidArgument);
    CHECK(mesh.VertexCount() == 0u);
    REQUIRE(bench.state.Editing().ReadPaintMesh(0, 0, 0, mesh));

    // 값 수가 정점 수와 다르면 앞 내용이 남는다.
    REQUIRE(bench.scene.EditBody(ClothFields, [](SkeletalMesh& body) noexcept {
        (void)body.clothing[0].lods[0].weightMaps[0].values.TryPushBack(1.0f);
    }));
    const auto broken = bench.state.Editing().ReadPaintMesh(0, 0, 0, mesh);
    CHECK(!broken && broken.Error() == ErrorCode::InvalidArgument);
    CHECK(mesh.VertexCount() == GridVertices && mesh.Values()[0] == GridValue);
    bench.painter.Sync(ClothPaintTool::Brush);
    CHECK(!bench.painter.IsReady());

    // 정점 수와 다른 값은 지금 값과 같아도 실패다.
    float same[GridVertices + 1] = {};
    for (uint32 vertex = 0; vertex < GridVertices; ++vertex) {
        same[vertex] = GridValue;
    }

    same[GridVertices] = 1.0f;
    CHECK(!bench.state.Editing().SetMaskValues(0, 0, 0, StrokeTitle, same));
    CHECK(bench.window.notices == 3u);
}

} // namespace mesh_cloth_painter_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
