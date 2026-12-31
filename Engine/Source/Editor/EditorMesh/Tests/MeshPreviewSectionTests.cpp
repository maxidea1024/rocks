#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Clothing/ClothingTab.h"
#include "../Private/MeshEditorWindow.h"
#include "../Private/Preview/MeshPreview.h"
#include "../Private/Preview/MeshPreviewState.h"
#include "../Private/Preview/MeshSectionBounds.h"
#include "MeshPreviewSectionTestSupport.h"

#include <EditorMesh/MeshEditorIds.h>
#include <EditorViewport/EditorViewportCommandIds.h>
#include <EditorViewport/EditorViewportView.h>

#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>

// 메시 편집기 미리보기의 섹션 표시 시험이다(Docs/Design/MeshEditor 13.9절 MX5b): 창 상태의
// 강조·격리가 렌더 장면에 감, 클릭한 섹션 강조와 빈 곳, 앞 LOD를 그리는 동안의 답, 칠하는 동안의
// 클릭, F의 섹션 맞추기, 섹션 경계.
namespace mesh_preview_section_tests_file {

using namespace rocks;
using namespace mesh_details_test;
using namespace mesh_preview_section_test;
using editor::MeshSectionBounds;
using editor::MeshSectionRef;

namespace {

// 미리보기 메시 컴포넌트가 렌더 장면에 준 값이다.
EditorSectionView ShownSections(World& world, MeshEditorKind kind) noexcept {
    ObjectHandle component;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        auto found =
            kind == MeshEditorKind::Skeletal
                ? world.With<SkeletalMeshActor>(actor,
                                                [](SkeletalMeshActor& value) noexcept {
                                                    return value.SkeletalMeshComponentHandle();
                                                })
                : world.With<StaticMeshActor>(actor, [](StaticMeshActor& value) noexcept {
                      return value.StaticMeshComponentHandle();
                  });
        if (found) {
            component = found.Value();
        }
    });
    const auto* render = world.GetSubsystem<RenderSceneSubsystem>();
    return render != nullptr ? render->GetEditorSections(component) : EditorSectionView{};
}

} // namespace

// 창 상태의 강조와 격리는 두 종류 모두 다음 프레임에 렌더 장면으로 간다. 섹션 값은 그 LOD 번호와
// 함께 가고, 바뀐 것이 없으면 다시 그리지 않는다.
TEST(MeshPreview_ShowsMarks) {
    Scene scene;
    REQUIRE(scene.ready);
    PreviewWorlds worlds;
    REQUIRE(worlds.registered);
    PreviewConfig settings(worlds);
    REQUIRE(settings.ready);
    for (const MeshEditorKind kind : {MeshEditorKind::Static, MeshEditorKind::Skeletal}) {
        PreviewWindow bench(scene, kind, &worlds);
        REQUIRE(bench.window && bench.window->Preview()->HasScene());
        MeshPreviewState& state = bench.window->PreviewState();
        World& world = *worlds.last;
        worlds.Frame();
        CHECK(ShownSections(world, kind).IsDefault());

        state.HighlightSection({.lod = 0, .section = 1});
        state.IsolateSection({.lod = 0, .section = 1});
        worlds.Frame();
        EditorSectionView shown = ShownSections(world, kind);
        CHECK(shown.lod == 0 && shown.selectedSection == 1 && shown.isolatedSection == 1);
        CHECK(shown.selectedMaterial == -1 && shown.isolatedMaterial == -1);
        const uint64 redraws = bench.Viewport()->View().RedrawChanges();
        worlds.Frame();
        CHECK(bench.Viewport()->View().RedrawChanges() == redraws);

        state.HighlightSlot(2);
        worlds.Frame();
        shown = ShownSections(world, kind);
        CHECK(shown.selectedMaterial == 2 && shown.selectedSection == -1);
        CHECK(shown.isolatedSection == -1 && shown.isolatedMaterial == -1);
        state.IsolateSlot(2);
        state.ClearHighlight();
        worlds.Frame();
        shown = ShownSections(world, kind);
        CHECK(shown.selectedMaterial == -1 && shown.isolatedMaterial == 2);

        // 그리지 못하는 LOD의 섹션 값은 가지 않는다(메시가 로드되지 않아 아직 LOD 0이다).
        state.HighlightSection({.lod = 1, .section = 0});
        worlds.Frame();
        CHECK(ShownSections(world, kind).IsDefault());
        state.ClearMarks();
        worlds.Frame();
        CHECK(ShownSections(world, kind).IsDefault());
    }
}

// 스킨 메시는 왼쪽·오른쪽 클릭이 그 자리의 섹션을 강조한다. 누른 칸이 비면 둘레에서 찾고, 메시가
// 없으면 강조를 지운다. 문서는 바뀌지 않는다.
TEST(MeshPreview_ClickHighlightsSection) {
    Scene scene;
    REQUIRE(scene.ready);
    PreviewWorlds worlds;
    REQUIRE(worlds.registered);
    PreviewConfig settings(worlds);
    REQUIRE(settings.ready);
    SectionRenderer renderer(worlds);
    SectionBench bench(scene, MeshEditorKind::Skeletal, worlds);
    REQUIRE(bench.ready && renderer.Attach());
    REQUIRE(GiveSkinnedLods(*worlds.last, worlds.allocator, 2));
    REQUIRE(renderer.GiveFloor(*bench.window->window->Preview()->Scene()));
    REQUIRE(renderer.Frame() && renderer.adds == 1u && !renderer.other.IsNull());
    const uint64 revision = scene.bodyDoc->Revision();
    MeshPreviewState& state = bench.State();

    bench.Click();
    REQUIRE(bench.Answer(renderer.body, 1));
    CHECK(state.HighlightedSection() == (MeshSectionRef{0, 1}));
    CHECK(state.Lod() == MeshPreviewState::AutoLod);
    REQUIRE(renderer.Frame());
    CHECK(ShownSections(*worlds.last, MeshEditorKind::Skeletal).selectedSection == 1);
    // 누른 칸이 비면 둘레 칸이다.
    bench.Click(input::MouseButton::Right);
    REQUIRE(bench.Answer(renderer.body, 0, 0));
    CHECK(state.HighlightedSection() == (MeshSectionRef{0, 0}));
    // 빈 곳, 섹션을 모르는 칸, 다른 물체는 강조를 지운다. 격리는 남는다.
    state.IsolateSection({.lod = 0, .section = 0});
    bench.Click();
    REQUIRE(bench.Answer(render::RenderInstanceId{}, render::EditorPickNoSection));
    CHECK(!state.HighlightedSection().HasValue() && state.IsolatedSection().HasValue());
    state.ClearMarks();
    state.HighlightSlot(1);
    bench.Click();
    REQUIRE(bench.Answer(renderer.other, 0));
    CHECK(!state.HighlightedSlot().HasValue());
    // 격리한 슬롯의 섹션을 눌러도 격리가 남는다.
    state.IsolateSlot(1);
    bench.Click();
    REQUIRE(bench.Answer(renderer.body, 1));
    CHECK(state.HighlightedSection() == (MeshSectionRef{0, 1}) && state.IsolatedSlot() == 1u);
    CHECK(scene.bodyDoc->Revision() == revision);

    // 창을 놓으면 묻지 않는다.
    bench.window->window->Release();
    bench.Click();
    CHECK(!bench.Viewport().IsPickPending());
}

// 새 LOD를 기다리며 앞 LOD를 그리는 동안의 답은 다른 LOD의 번호다. 강조를 고치지도 지우지도 않는다.
TEST(MeshPreview_ClickIgnoresPreviousLod) {
    Scene scene;
    REQUIRE(scene.ready);
    PreviewWorlds worlds;
    REQUIRE(worlds.registered);
    PreviewConfig settings(worlds);
    REQUIRE(settings.ready);
    SectionRenderer renderer(worlds);
    SectionBench bench(scene, MeshEditorKind::Skeletal, worlds);
    REQUIRE(bench.ready && renderer.Attach());
    REQUIRE(GiveSkinnedLods(*worlds.last, worlds.allocator, 2));
    REQUIRE(renderer.Frame() && renderer.adds == 1u);
    MeshPreviewState& state = bench.State();
    renderer.resources.waitingLod = 1;
    state.SetLod(1);
    REQUIRE(renderer.Frame() && renderer.adds == 1u);
    bench.Click();
    REQUIRE(bench.Answer(renderer.body, 1));
    CHECK(!state.HighlightedSection().HasValue());
    state.HighlightSlot(2);
    bench.Click();
    REQUIRE(bench.Answer(renderer.body, 1));
    CHECK(state.HighlightedSlot() == 2u && state.Lod() == 1);

    // 답이 오는 사이 새 LOD로 바뀌면 답은 앞 LOD의 것이다. 인스턴스 id는 그대로지만 새 LOD의 섹션
    // 번호로 읽지 않는다. 빈 곳을 누른 것도 아니다.
    bench.Click();
    REQUIRE(bench.Send());
    renderer.resources.waitingLod = NumericLimits<uint32>::Max();
    REQUIRE(renderer.Frame() && renderer.adds == 1u && renderer.swaps == 1u);
    REQUIRE(bench.Answer(renderer.body, 1));
    CHECK(state.HighlightedSlot() == 2u && !state.HighlightedSection().HasValue());
    bench.Click();
    REQUIRE(bench.Answer(renderer.body, 1));
    CHECK(state.HighlightedSection() == (MeshSectionRef{1, 1}));
}

// 답이 오는 사이 메시를 다시 로드하면 답의 인스턴스는 이미 없다. 빈 곳을 누른 것이 아니므로 강조를
// 고치지도 지우지도 않는다. 새 인스턴스를 누르면 다시 고른다.
TEST(MeshPreview_ClickIgnoresRebuiltMesh) {
    Scene scene;
    REQUIRE(scene.ready);
    PreviewWorlds worlds;
    REQUIRE(worlds.registered);
    PreviewConfig settings(worlds);
    REQUIRE(settings.ready);
    SectionRenderer renderer(worlds);
    SectionBench bench(scene, MeshEditorKind::Skeletal, worlds);
    REQUIRE(bench.ready && renderer.Attach());
    REQUIRE(GiveSkinnedLods(*worlds.last, worlds.allocator, 2));
    REQUIRE(renderer.Frame() && renderer.adds == 1u);
    const render::RenderInstanceId before = renderer.body;
    MeshPreviewState& state = bench.State();
    state.HighlightSlot(2);
    bench.Click();
    REQUIRE(bench.Send());

    REQUIRE(GiveSkinnedLods(*worlds.last, worlds.allocator, 2));
    REQUIRE(renderer.Frame() && renderer.adds == 2u && renderer.swaps == 0u);
    REQUIRE(renderer.body != before && !renderer.scene->FindComponent(before).HasValue());
    REQUIRE(bench.Answer(before, 1));
    CHECK(state.HighlightedSlot() == 2u && !state.HighlightedSection().HasValue());

    bench.Click();
    REQUIRE(bench.Answer(renderer.body, 1));
    CHECK(state.HighlightedSection() == (MeshSectionRef{0, 1}));
}

// 메시의 Minimum LOD가 1이면 자동은 LOD 1을 그린다. 누른 섹션은 LOD 1의 것이고 자동이 풀리지
// 않는다. LOD 0을 골라도 LOD 1을 그린다.
TEST(MeshPreview_ClickFollowsMinimumLod) {
    Scene scene;
    REQUIRE(scene.ready);
    PreviewWorlds worlds;
    REQUIRE(worlds.registered);
    PreviewConfig settings(worlds);
    REQUIRE(settings.ready);
    SectionRenderer renderer(worlds);
    SectionBench bench(scene, MeshEditorKind::Skeletal, worlds);
    REQUIRE(bench.ready && renderer.Attach());
    MeshPreviewState& state = bench.State();
    state.HighlightSection({.lod = 0, .section = 0});
    REQUIRE(GiveSkinnedLods(*worlds.last, worlds.allocator, 3, 1));
    REQUIRE(renderer.Frame() && renderer.adds == 1u);
    CHECK(state.MinimumLod() == 1u && state.DrawnLod() == 1u);
    CHECK(!state.HighlightedSection().HasValue());
    bench.Click();
    REQUIRE(bench.Answer(renderer.body, 1));
    CHECK(state.HighlightedSection() == (MeshSectionRef{1, 1}));
    CHECK(state.Lod() == MeshPreviewState::AutoLod);
    REQUIRE(renderer.Frame());
    const EditorSectionView shown = ShownSections(*worlds.last, MeshEditorKind::Skeletal);
    CHECK(shown.lod == 1 && shown.selectedSection == 1);

    state.SetLod(0);
    REQUIRE(renderer.Frame());
    CHECK(bench.window->window->Preview()->ShownLod() == 1);
    CHECK(state.HighlightedSection() == (MeshSectionRef{1, 1}));
}

// 정적 메시 창과 칠하는 동안에는 클릭이 섹션을 고르지 않는다. 답을 기다리는 사이 칠하기를 켜도
// 같다.
TEST(MeshPreview_ClickNeedsSelectionMode) {
    Scene scene;
    REQUIRE(scene.ready);
    PreviewWorlds worlds;
    REQUIRE(worlds.registered);
    PreviewConfig settings(worlds);
    REQUIRE(settings.ready);
    {
        // 정적 메시 창의 클릭은 소켓과 충돌, 변의 것이다(StaticMeshViewPickTests).
        SectionBench bench(scene, MeshEditorKind::Static, worlds);
        REQUIRE(bench.ready);
        bench.Click();
        REQUIRE(bench.Viewport().IsPickPending() && bench.Answer(render::RenderInstanceId{}, 0));
        CHECK(!bench.State().HighlightedSection().HasValue());
    }

    SectionRenderer renderer(worlds);
    SectionBench bench(scene, MeshEditorKind::Skeletal, worlds);
    REQUIRE(bench.ready && renderer.Attach());
    REQUIRE(GiveSkinnedLods(*worlds.last, worlds.allocator, 1));
    REQUIRE(renderer.Frame());
    bench.Click();
    CHECK(bench.Viewport().IsPickPending());
    // 창 제어가 없는 시험에서 자리 없는 Clothing 탭은 viewport를 덮는다. 세부 묶음을 자리로 준다.
    REQUIRE(bench.window->window->Docks()->SetClosedPlace(editor::SkeletalMeshEditorClothingTab,
                                                          editor::SkeletalMeshEditorAssetDetailsTab,
                                                          ui::DockSide::Center));
    bench.window->window->SetClothPaintActive(true);
    REQUIRE(bench.window->window->IsClothPaintActive());
    REQUIRE(bench.Answer(renderer.body, 1));
    CHECK(!bench.State().HighlightedSection().HasValue());
    bench.Click();
    CHECK(!bench.Viewport().IsPickPending());
    bench.window->window->SetClothPaintActive(false);
    bench.Click();
    CHECK(bench.Viewport().IsPickPending());
}

// F는 강조한 섹션이 있으면 그 섹션만 맞춘다. 경계를 모르는 섹션이면 카메라가 그대로다. 강조가
// 없으면 메시 전체를 맞춘다.
TEST(MeshPreview_FocusFramesSection) {
    Scene scene;
    REQUIRE(scene.ready);
    PreviewWorlds worlds;
    REQUIRE(worlds.registered);
    SectionBench bench(scene, MeshEditorKind::Skeletal, worlds);
    REQUIRE(bench.ready && bench.Viewport().Commands() != nullptr);
    // 메시가 올라온 첫 프레임이 전체를 맞춘다.
    CHECK(bench.Viewport().IsFramePending());
    REQUIRE(GiveSkinnedLods(*worlds.last, worlds.allocator, 1));
    render::ViewDesc drawn;
    (void)bench.Viewport().FillSceneView(drawn, render::ViewId{});
    REQUIRE(!bench.Viewport().IsFramePending());
    const auto lookAt = [&bench]() noexcept {
        return bench.Viewport().View().Navigation().Camera().perspective.lookAt;
    };
    const auto focus = [&bench]() noexcept {
        return bench.Viewport().Commands()->Execute(editor::EditorViewportFrameSelectedCommand);
    };
    bench.State().HighlightSection({.lod = 0, .section = 0});
    CHECK(focus());
    CHECK(lookAt() == Vec3d(50.0, 50.0, 0.0));
    bench.State().HighlightSection({.lod = 0, .section = 1});
    CHECK(focus());
    CHECK(lookAt() == Vec3d(50.0, 0.0, 50.0));
    // LOD 2는 원본이 없는 줄인 LOD라 줄일 LOD 0의 섹션이다. 없는 섹션이면 카메라는 그대로다.
    bench.State().HighlightSection({.lod = 2, .section = 0});
    CHECK(focus());
    CHECK(lookAt() == Vec3d(50.0, 50.0, 0.0));
    bench.State().HighlightSection({.lod = 2, .section = 7});
    const uint64 camera = bench.Viewport().View().Navigation().Revision();
    CHECK(focus());
    CHECK(bench.Viewport().View().Navigation().Revision() == camera);
    CHECK(!bench.Viewport().IsFramePending());

    // 슬롯만 강조했으면 메시 전체다.
    bench.State().HighlightSlot(0);
    CHECK(focus());
    CHECK(bench.Viewport().IsFramePending());
}

// 섹션 경계는 원본 LOD의 그 묶음 정점으로 구한다. 문서가 바뀌면 다시 읽고, 읽지 못하면 빈 값이다.
TEST(MeshSectionBounds_ReadsSourceSections) {
    Scene scene;
    REQUIRE(scene.ready);
    MeshSectionBounds bounds(scene.allocator);
    CHECK(!bounds.Find({.lod = 0, .section = 0}).HasValue());
    bounds.Start(*scene.bodyDoc, scene.commands, scene.body);
    const Optional<Box<double>> flat = bounds.Find({.lod = 0, .section = 0});
    const Optional<Box<double>> upright = bounds.Find({.lod = 0, .section = 1});
    REQUIRE(flat.HasValue() && upright.HasValue());
    CHECK(flat.Value().min == Vec3d(0.0, 0.0, 0.0) && flat.Value().max == Vec3d(100.0, 100.0, 0.0));
    CHECK(upright.Value().min == Vec3d(0.0, 0.0, 0.0) &&
          upright.Value().max == Vec3d(100.0, 0.0, 100.0));
    CHECK(!bounds.Find({.lod = 0, .section = 2}).HasValue());
    // LOD 2는 원본이 없는 줄인 LOD라 줄일 LOD 0의 섹션이다.
    const Optional<Box<double>> reduced = bounds.Find({.lod = 2, .section = 1});
    CHECK(reduced.HasValue() && reduced.Value().max == Vec3d(100.0, 0.0, 100.0));
    CHECK(!bounds.Find({.lod = 9, .section = 0}).HasValue());
    CHECK(bounds.Find({.lod = 1, .section = 1}).HasValue());

    // LOD 0이 원본을 잃으면 기억한 값을 주지 않는다.
    REQUIRE(bounds.Find({.lod = 0, .section = 0}).HasValue());
    const StringView fields[] = {"sourceLods"};
    REQUIRE(scene.EditBody(
        fields, [](SkeletalMesh& mesh) noexcept { mesh.sourceLods[0].hasSource = false; }));
    CHECK(!bounds.Find({.lod = 0, .section = 0}).HasValue());
    CHECK(!bounds.Find({.lod = 2, .section = 0}).HasValue());
    // 되돌리면 다시 읽는다.
    REQUIRE(scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess());
    const Optional<Box<double>> restored = bounds.Find({.lod = 0, .section = 0});
    CHECK(restored.HasValue() && restored.Value().max == Vec3d(100.0, 100.0, 0.0));
    bounds.Release();
    CHECK(!bounds.Find({.lod = 1, .section = 1}).HasValue());
}

} // namespace mesh_preview_section_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
