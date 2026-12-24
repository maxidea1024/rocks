#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../../Runtime/WorldIntegration/Tests/RenderSceneTestSupport.h"
#include "../Private/Clothing/ClothingTab.h"
#include "../Private/MeshEditorWindow.h"
#include "../Private/Preview/MeshPreview.h"
#include "../Private/Preview/MeshPreviewState.h"
#include "../Private/Preview/MeshSectionBounds.h"
#include "MeshPreviewTestSupport.h"

#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportCommandIds.h>
#include <EditorViewport/EditorViewportCommands.h>
#include <EditorViewport/EditorViewportView.h>

#include <Core/Memory/FrameArena.h>
#include <Core/Memory/UniquePtr.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/EditorPicking.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Overlay.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

// 메시 편집기 미리보기의 섹션 표시 시험이다(Docs/Design/MeshEditor 13.9절 MX5b): 창 상태의
// 강조·격리가 렌더 장면에 감, 클릭한 섹션 강조와 빈 곳, 앞 LOD를 그리는 동안의 답, 칠하는 동안의
// 클릭, F의 섹션 맞추기, 섹션 경계.
namespace mesh_preview_section_tests_file {

using namespace rocks;
using namespace mesh_details_test;
using namespace mesh_preview_test;
using editor::MeshPreviewState;
using editor::MeshSectionBounds;
using editor::MeshSectionRef;
using rocks::test::render_scene_test_support::FakeResources;

namespace {

// 시험 창과 viewport 안의 누를 자리다(viewport는 왼쪽 0.8이고 툴바는 위에 있다).
constexpr Vec2 SectionWindow{1000.0f, 600.0f};
constexpr Vec2 SectionClickAt{300.0f, 300.0f};
// 답의 폭과 높이다. 누른 칸이 가운데다.
constexpr int32 AnswerSide = 3;
constexpr usize AnswerCenter = 4;

// 미리보기 World에 붙이는 렌더러 대역이다. 창보다 먼저 만들고, 창이 World를 놓은 뒤 부순다.
struct SectionRenderer {
    explicit SectionRenderer(PreviewWorlds& owner) noexcept : worlds(owner) {
        resources.sectionCount = 2;
        render::RenderLaneConfig config;
        config.mode = render::RenderLaneMode::Inline;
        config.hangTimeoutMs = 0;
        started = lane.Start(config).IsOk();
        auto made =
            UniquePtr<RenderSceneConnection>::TryMake(allocator, allocator, resources, lane);
        if (started && made && made.Value()->Start()) {
            connection = Move(made.Value());
        }
    }

    ~SectionRenderer() {
        connection.Reset();
        if (started) {
            CHECK(lane.Shutdown());
        }
    }

    bool Attach() noexcept {
        scene = worlds.last->GetSubsystem<RenderSceneSubsystem>();
        return connection && scene != nullptr && scene->AttachConnection(connection.Get()).IsOk();
    }

    // 미리보기를 갱신하고 packet 하나를 받아들인다. 스킨 메시를 새로 실었으면 그 인스턴스를 적는다.
    bool Frame() noexcept {
        (void)arena.Reset();
        worlds.Frame();
        connection->Update();
        RenderSceneFrame frame;
        if (!connection->BuildFrame(arena, nullptr, nullptr, frame)) {
            return false;
        }

        for (const auto& packet : frame.packets) {
            for (const render::RenderInstanceAdd& add : packet.changes.adds) {
                if (add.desc.kind == render::RenderInstanceKind::SkinnedMesh) {
                    body = add.id;
                    ++adds;
                } else {
                    other = add.id;
                }
            }
        }

        connection->Commit(true);
        return true;
    }

    SystemAllocator allocator;
    PreviewWorlds& worlds;
    render::testing::RecordingDevice device{allocator};
    render::RenderLane lane{allocator, device};
    FakeResources resources;
    FrameArena arena{allocator};
    UniquePtr<RenderSceneConnection> connection;
    RenderSceneSubsystem* scene = nullptr;
    render::RenderInstanceId body;
    // 바닥이나 하늘이다.
    render::RenderInstanceId other;
    uint32 adds = 0;
    bool started = false;
};

// 창 하나를 화면에 놓고 viewport를 누르는 시험대다.
struct SectionBench {
    SectionBench(Scene& owner, MeshEditorKind kind, PreviewWorlds& worlds) noexcept
        : scene(owner), commands(owner.allocator), set(owner.allocator), app(owner.allocator) {
        auto root = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator);
        if (!root || !editor::DefineEditorViewportCommands(set)) {
            return;
        }

        auto registered = commands.RegisterSet(editor::EditorViewportCommandSetName, set);
        if (!registered) {
            return;
        }

        token = Move(registered.Value());
        auto made =
            UniquePtr<PreviewWindow>::TryMake(scene.allocator, scene, kind, &worlds, &commands);
        if (!made || !made.Value()->window) {
            return;
        }

        window = Move(made.Value());
        if (!root.Value()->TryAddChild(SharedPtr<ui::Element>(window->window->Docks()))) {
            return;
        }

        app.SetRoot(root.Value());
        for (uint32 frame = 0; frame < 3; ++frame) {
            app.BeginFrame();
            if (!app.UpdatePaintCache(ui::Geometry::Root(SectionWindow, {}), 1)) {
                return;
            }
        }

        ready = window->window->Preview()->HasScene();
    }

    ~SectionBench() {
        if (window && window->window) {
            window->window->Release();
        }

        app.SetRoot({});
        app.Shutdown();
        window = nullptr;
        token.Reset();
    }

    EditorPreviewViewport& Viewport() noexcept {
        return *window->Viewport();
    }

    MeshPreviewState& State() noexcept {
        return window->window->PreviewState();
    }

    void Click(input::MouseButton button = input::MouseButton::Left) noexcept {
        for (const ui::PointerEventType type :
             {ui::PointerEventType::Down, ui::PointerEventType::Up}) {
            ui::PointerEvent event{type, SectionClickAt};
            event.button = button;
            const Result<bool> routed = app.RoutePointer(event);
            CHECK(routed && routed.Value());
        }
    }

    // 클릭의 요청에 답한다: 칸 하나가 instance의 section이고 나머지는 비었다. 요청이 없으면
    // 거짓이다.
    bool Answer(render::RenderInstanceId instance, uint32 section,
                usize cell = AnswerCenter) noexcept {
        Array<render::EditorPickRequest> requests(scene.allocator);
        if (!Viewport().CollectEditorPicks(render::ViewDesc{}, requests) || requests.Size() != 1u) {
            return false;
        }

        Viewport().OnSceneViewDrawn();
        render::EditorPickResult result(scene.allocator);
        result.request = requests[0].request;
        result.origin = requests[0].point - IntVec2(AnswerSide / 2, AnswerSide / 2);
        result.size = IntVec2(AnswerSide, AnswerSide);
        for (usize index = 0; index < static_cast<usize>(AnswerSide * AnswerSide); ++index) {
            const bool hit = index == cell;
            if (!result.instances.TryPushBack(hit ? instance : render::RenderInstanceId{}) ||
                !result.sections.TryPushBack(hit ? section : render::EditorPickNoSection)) {
                return false;
            }
        }

        Viewport().OnEditorPickResult(result);
        return true;
    }

    Scene& scene;
    editor::EditorCommands commands;
    ui::CommandSet set;
    editor::CommandSetToken token;
    ui::Application app;
    UniquePtr<PreviewWindow> window;
    bool ready = false;
};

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
    REQUIRE(renderer.Frame() && renderer.adds == 1u);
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

    renderer.resources.waitingLod = NumericLimits<uint32>::Max();
    REQUIRE(renderer.Frame() && renderer.adds == 2u);
    bench.Click();
    REQUIRE(bench.Answer(renderer.body, 1));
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
        SectionBench bench(scene, MeshEditorKind::Static, worlds);
        REQUIRE(bench.ready);
        bench.Click();
        CHECK(!bench.Viewport().IsPickPending());
    }

    SectionRenderer renderer(worlds);
    SectionBench bench(scene, MeshEditorKind::Skeletal, worlds);
    REQUIRE(bench.ready && renderer.Attach());
    REQUIRE(GiveSkinnedLods(*worlds.last, worlds.allocator, 1));
    REQUIRE(renderer.Frame());
    bench.Click();
    CHECK(bench.Viewport().IsPickPending());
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
    // LOD 2에는 원본이 없다.
    bench.State().HighlightSection({.lod = 2, .section = 0});
    const uint64 camera = bench.Viewport().View().Navigation().Revision();
    CHECK(focus());
    CHECK(bench.Viewport().View().Navigation().Revision() == camera);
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
    CHECK(!bounds.Find({.lod = 2, .section = 0}).HasValue());
    CHECK(!bounds.Find({.lod = 9, .section = 0}).HasValue());
    CHECK(bounds.Find({.lod = 1, .section = 1}).HasValue());

    // LOD 0이 원본을 잃으면 기억한 값을 주지 않는다.
    REQUIRE(bounds.Find({.lod = 0, .section = 0}).HasValue());
    const StringView fields[] = {"sourceLods"};
    REQUIRE(scene.EditBody(
        fields, [](SkeletalMesh& mesh) noexcept { mesh.sourceLods[0].hasSource = false; }));
    CHECK(!bounds.Find({.lod = 0, .section = 0}).HasValue());
    bounds.Release();
    CHECK(!bounds.Find({.lod = 1, .section = 1}).HasValue());
}

} // namespace mesh_preview_section_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
