#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Clothing/ClothingPanel.h"
#include "../Private/Clothing/Paint/ClothBrushStep.h"
#include "../Private/Clothing/Paint/ClothPaintCommands.h"
#include "../Private/Clothing/Paint/ClothPaintPanel.h"
#include "../Private/Clothing/Paint/ClothPaintViewportTool.h"
#include "../Private/Preview/MeshPreview.h"
#include "../Private/Skeleton/SkeletalMeshViewTool.h"
#include "MeshClothPaintTestSupport.h"
#include "MeshClothPaintWindowTestSupport.h"

#include <Base/InitializerList.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <Inspector/FieldHandle.h>
#include <Inspector/InspectorView.h>
#include <RenderData/ViewDesc.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

// 천 칠하기 입력의 시험이다(Docs/Design/MeshEditor 14.8절 9 MX6d2): 획과 흐름, 카메라로 가는
// 누름, 획이 끝나는 길, H, 브러시 단축키, Gradient 고르기와 적용, 처음 0.2초 원.
namespace mesh_cloth_paint_input_tests_file {

using namespace mesh_cloth_paint_test;
using namespace mesh_cloth_paint_window_test;
using editor::ClothBrushStep;
using editor::ClothPaintPanel;
using editor::ClothPaintViewportTool;
using editor::EditorViewportButton;
using editor::EditorViewportCamera;
using editor::EditorViewportModifiers;
using editor::EditorViewportPointer;
using editor::EditorViewportProjection;
using settings_section_test::UserFolder;

namespace {

constexpr Vec2 InputView{1600, 1000};
constexpr double InputEyeHeight = 100.0;
// 판이 화면을 다 덮는 높이다.
constexpr double InputCloseHeight = 5.0;
constexpr EditorViewportModifiers HoldAlt{.control = false, .shift = false, .alt = true};
constexpr EditorViewportModifiers HoldControl{.control = true, .shift = false, .alt = false};
// 기본 브러시(반지름 128, 세기 0.5, Paint Value 100)가 판 전체의 값 5를 한 번, 두 번, 세 번 칠한
// 값이다.
constexpr float PaintedOnce = 52.5f;
constexpr float PaintedTwice = 76.25f;
constexpr float PaintedThrice = 88.125f;
// 브러시 원 하나의 선 수다.
constexpr usize CircleLines = 128;

// 판을 칠하는 스킨 메시 창을 화면에 붙인 자리다. 원근 카메라가 판의 가운데를 위에서 똑바로 본다.
struct InputBench {
    explicit InputBench(const config::ConfigContextOptions& options = {},
                        bool withSettings = true) noexcept
        : rig(options), app(scene.allocator), elements(scene.allocator) {
        app.SetClock(clock.Function());
        bool grid = false;
        if (!rig.ready || !scene.ready || !AddCloths(scene, true) ||
            !scene.EditBody(
                ClothFields,
                [&](SkeletalMesh& mesh) noexcept { grid = MakeGrid(mesh.clothing[0].lods[0]); }) ||
            !grid) {
            return;
        }

        auto madeServices = UniquePtr<PaintWindowSettings>::TryMake(scene.allocator, rig);
        auto root = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator);
        if (!madeServices || !root) {
            return;
        }

        services = Move(madeServices.Value());
        auto madeWindow =
            UniquePtr<PaintWindow>::TryMake(scene.allocator, scene, MeshEditorKind::Skeletal,
                                            withSettings ? services.Get() : nullptr);
        if (!madeWindow) {
            return;
        }

        window = Move(madeWindow.Value());
        if (!window->window ||
            !root.Value()->TryAddChild(SharedPtr<ui::Element>(window->window->Docks()))) {
            return;
        }

        app.SetRoot(root.Value());
        tool = window->window->PaintTool();
        // Clothing 탭은 선언한 자리가 없어 제품에서는 새 창에 열린다. 창 제어가 없는 여기서는
        // viewport 묶음에 열려 viewport를 덮으므로 세부 묶음을 자리로 준다.
        if (!window->window->Docks()->SetClosedPlace(editor::SkeletalMeshEditorClothingTab,
                                                     editor::SkeletalMeshEditorAssetDetailsTab,
                                                     ui::DockSide::Center)) {
            return;
        }

        window->window->SetClothPaintActive(true);
        if (tool == nullptr || window->window->Clothing()->State() == nullptr) {
            return;
        }

        window->window->Clothing()->State()->SelectCloth(0);
        Frames();
        ready = LookDown() && Draw() && tool->Painter().IsReady();
        records = Records();
    }

    ~InputBench() noexcept {
        if (window && window->window) {
            window->window->Release();
        }

        app.SetRoot({});
        app.Shutdown();
        window = nullptr;
        services = nullptr;
    }

    void Frames() noexcept {
        for (uint32 frame = 0; frame < 4; ++frame) {
            clock.Advance(0.016);
            app.BeginFrame();
            CHECK(app.PrepareLayout(ui::Geometry::Root(InputView, {}), 1.0f));
        }
    }

    editor::EditorViewportView& View() const noexcept {
        return window->window->Preview()->Viewport()->View();
    }

    bool LookDown(double height = InputEyeHeight) noexcept {
        EditorViewportCamera camera;
        camera.perspective.location = Vec3d(GridStep, GridStep, height);
        camera.perspective.rotation = Rotator<double>(-90.0, 0.0, 0.0);
        return View().Navigation().SetCamera(camera).IsOk() && View().PixelSize().x > 0 &&
               View().PixelSize().y > 0;
    }

    // vertex 옆(1 cm 안쪽)이 보이는 자리다. 꼭짓점과 변은 반올림에 따라 삼각형을 빗나가므로 어느
    // 삼각형의 안을 가리킨다.
    EditorViewportPointer At(uint32 vertex, EditorViewportModifiers modifiers = {}) const noexcept {
        const Vec3d corner(static_cast<double>(vertex % GridSide) * GridStep,
                           static_cast<double>(vertex / GridSide) * GridStep, 0.0);
        const Vec3d inner(GridStep * 1.3, GridStep * 0.9, 0.0);
        const auto projection =
            EditorViewportProjection::Make(View().Navigation().Camera(), View().PixelSize());
        const Optional<Vec2d> pixel =
            projection.HasValue()
                ? projection.Value().WorldToPixel(corner + (inner - corner) * 0.05)
                : Optional<Vec2d>();
        CHECK(pixel.HasValue());
        return {.pixel = pixel.HasValue() ? pixel.Value() : Vec2d(1.0, 1.0),
                .modifiers = modifiers};
    }

    // viewport 구석이다(처음 높이에서는 천이 없다).
    static EditorViewportPointer Corner() noexcept {
        return {.pixel = Vec2d(1.0, 1.0)};
    }

    // viewport 바로 밖이다.
    static EditorViewportPointer Beyond() noexcept {
        return {.pixel = Vec2d(-1.0, 10.0)};
    }

    bool Draw() noexcept {
        elements.Clear();
        return tool->DrawElements(view, elements).IsOk();
    }

    bool Click(const EditorViewportPointer& pointer) noexcept {
        if (!tool->OnLeftDown(pointer)) {
            return false;
        }

        tool->OnLeftUp(pointer);
        return true;
    }

    bool Key(input::Key key, bool down = true, EditorViewportModifiers modifiers = {},
             bool repeat = false) noexcept {
        const input::InputEvent event =
            down ? input::InputEvent::KeyDown(key, repeat) : input::InputEvent::KeyUp(key);
        return tool->OnKey({.input = event,
                            .chord = {.key = key,
                                      .shift = modifiers.shift,
                                      .control = modifiers.control,
                                      .alt = modifiers.alt}});
    }

    ClothPaintPanel* Panel() const noexcept {
        return window->window->Clothing()->Panel()->PaintPanel();
    }

    bool SetFlag(StringView row, bool on) noexcept {
        FieldValue value(scene.allocator);
        value.kind = ValueKind::Bool;
        value.boolean = on;
        auto written = Panel()->Details()->FindField(row).Set(value);
        return written && written.Value().IsSuccess();
    }

    usize Records() noexcept {
        return scene.bodyDoc->History().UndoCount();
    }

    // 처음부터 기록이 count개 늘었는지다.
    bool Recorded(usize count) noexcept {
        return Records() == records + count;
    }

    static bool Same(float value, float expected) noexcept {
        return math::Abs(value - expected) < 1.0e-3f;
    }

    // 화면에 보일 vertex의 값이다.
    float Shown(uint32 vertex) const noexcept {
        const Span<const float> values = tool->Painter().Values();
        return vertex < values.Size() ? values[vertex] : -1.0f;
    }

    // 문서에 있는 첫 마스크의 값이다.
    float Stored(uint32 vertex) noexcept {
        float value = -1.0f;
        CHECK(scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
            value = mesh.clothing[0].lods[0].weightMaps[0].values[vertex];
            return true;
        }));
        return value;
    }

    usize BrushLineCount() const noexcept {
        return elements.Lines(render::RenderDepthGroup::Foreground).Size();
    }

    Scene scene;
    PaintRig rig;
    ui::ManualClock clock;
    ui::Application app;
    editor::SceneViewElements elements;
    render::ViewDesc view = []() noexcept {
        render::ViewDesc made;
        made.cameraLocation = Vec3d(GridStep, GridStep, InputEyeHeight);
        made.cameraRotation = Rotator<double>(-90.0, 0.0, 0.0);
        return made;
    }();
    UniquePtr<PaintWindowSettings> services;
    UniquePtr<PaintWindow> window;
    ClothPaintViewportTool* tool = nullptr;
    usize records = 0;
    bool ready = false;
};

} // namespace

// 획 하나: 누를 때 한 번 칠하고, 흐름이 켜져 있으면 그릴 때마다 한 번 더 칠한다(멈춰 있어도
// 쌓인다). 떼면 한 번 쓰고, 실행 취소 하나로 돌아간다.
TEST(MeshClothPaintInput_StrokeFlowsAndRecordsOnce) {
    InputBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.tool->OnLeftDown(bench.At(GridCenter)));
    CHECK(bench.Same(bench.Shown(0), PaintedOnce));
    CHECK(bench.Draw() && bench.Same(bench.Shown(0), PaintedTwice));
    CHECK(bench.Draw() && bench.Same(bench.Shown(8), PaintedThrice));
    // 그리기 전에는 끌어도 칠하지 않는다.
    bench.tool->OnLeftDrag(InputBench::Corner());
    CHECK(bench.Draw() && bench.Same(bench.Shown(0), PaintedThrice));
    CHECK(bench.Same(bench.Stored(0), GridValue) && bench.Recorded(0));

    bench.tool->OnLeftUp(bench.At(GridCenter));
    CHECK(bench.Same(bench.Stored(0), PaintedThrice) && bench.Recorded(1));
    CHECK(bench.Draw() && bench.Same(bench.Shown(0), PaintedThrice) && bench.Recorded(1));
    REQUIRE(bench.scene.commands.Undo(bench.scene.Header(bench.scene.bodyDoc)).IsSuccess());
    CHECK(bench.Draw() && bench.Same(bench.Shown(0), GridValue));
}

// 천이 화면 밖까지 이어져도 viewport 밖에서는 칠하지 않는다. 밖에서 떼거나 누름을 잃으면 브러시도
// 사라진다.
TEST(MeshClothPaintInput_OutsideViewportPaintsNothing) {
    InputBench bench;
    REQUIRE(bench.ready && bench.LookDown(InputCloseHeight));
    bench.tool->OnHover({});
    REQUIRE(bench.Draw());
    const usize without = bench.BrushLineCount();
    REQUIRE(bench.tool->OnLeftDown(bench.At(GridCenter)));
    bench.tool->OnLeftDrag(InputBench::Beyond());
    CHECK(bench.Draw() && bench.Same(bench.Shown(0), PaintedOnce));
    // 바로 안쪽은 칠한다.
    bench.tool->OnLeftDrag(InputBench::Corner());
    CHECK(bench.Draw() && bench.Same(bench.Shown(0), PaintedTwice));
    CHECK(bench.BrushLineCount() > without);
    bench.tool->OnLeftDrag(InputBench::Beyond());
    bench.tool->OnLeftUp(InputBench::Beyond());
    CHECK(bench.Recorded(1) && bench.Same(bench.Stored(0), PaintedTwice));
    CHECK(bench.Draw() && bench.BrushLineCount() == without);

    REQUIRE(bench.tool->OnLeftDown(bench.At(GridCenter)));
    bench.tool->OnLeftDrag(InputBench::Beyond());
    bench.tool->OnLeftLost();
    CHECK(bench.Recorded(2) && bench.Draw() && bench.BrushLineCount() == without);
    // 안에서 떼면 브러시가 남는다.
    REQUIRE(bench.Click(bench.At(GridCenter)));
    CHECK(bench.Draw() && bench.BrushLineCount() > without);
}

// 흐름을 끄면 누를 때 한 번만 칠한다. 끌어도 이어지지 않는다.
TEST(MeshClothPaintInput_WithoutFlowPaintsOnce) {
    UserFolder folder("cloth-paint-flow");
    InputBench bench(folder.Options());
    REQUIRE(bench.ready);
    REQUIRE(bench.SetFlag("SettingsSectionObject/Brush/enableFlow", false));
    REQUIRE(bench.tool->OnLeftDown(bench.At(GridCenter)));
    CHECK(bench.Draw() && bench.Draw());
    bench.tool->OnLeftDrag(bench.At(0));
    CHECK(bench.Draw() && bench.Same(bench.Shown(0), PaintedOnce));
    bench.tool->OnLeftUp(bench.At(0));
    CHECK(bench.Same(bench.Stored(0), PaintedOnce) && bench.Recorded(1));
}

// 천을 빗나간 누름, Alt 누름, 직교 view, H를 누르는 동안과 꺼진 뒤의 누름은 카메라의 것이다.
TEST(MeshClothPaintInput_CameraKeepsOtherPresses) {
    InputBench bench;
    REQUIRE(bench.ready);
    CHECK(!bench.tool->OnLeftDown(InputBench::Corner()));
    CHECK(!bench.tool->OnLeftDown(bench.At(GridCenter, HoldAlt)));
    CHECK(bench.Key(input::Key::H) && !bench.tool->OnLeftDown(bench.At(GridCenter)));
    CHECK(bench.Key(input::Key::H, false));

    const EditorViewportPointer center = bench.At(GridCenter);
    bench.View().Navigation().SetViewportType(editor::EditorViewportType::Top);
    CHECK(!bench.tool->OnLeftDown(center));
    bench.View().Navigation().SetViewportType(editor::EditorViewportType::Perspective);
    REQUIRE(bench.Click(center));
    CHECK(bench.Recorded(1));

    bench.window->window->SetClothPaintActive(false);
    CHECK(!bench.tool->OnLeftDown(center) && !bench.Key(input::Key::H));
    CHECK(bench.Recorded(1));
}

// 오른쪽 단추, Alt 키, 누름 잃음, 칠하기 끄기는 거기까지 칠한 것을 쓰고 획을 끝낸다. 가운데 단추는
// 삼키기만 한다. 끝난 뒤의 끌기와 뗌은 아무것도 바꾸지 않는다.
TEST(MeshClothPaintInput_StrokeEnds) {
    InputBench bench;
    REQUIRE(bench.ready);
    const EditorViewportPointer center = bench.At(GridCenter);
    REQUIRE(bench.tool->OnLeftDown(center));
    bench.tool->OnOtherButtonDown(EditorViewportButton::Middle);
    CHECK(bench.tool->Painter().IsPainting() && bench.Recorded(0));
    bench.tool->OnOtherButtonDown(EditorViewportButton::Right);
    CHECK(!bench.tool->Painter().IsPainting() && bench.Recorded(1));
    bench.tool->OnLeftDrag(center);
    CHECK(bench.Draw());
    bench.tool->OnLeftUp(center);
    CHECK(bench.Recorded(1) && bench.Same(bench.Stored(0), PaintedOnce));

    REQUIRE(bench.tool->OnLeftDown(center));
    CHECK(bench.Key(input::Key::LeftAlt, true, HoldAlt) && bench.Recorded(2));
    bench.tool->OnLeftUp(center);
    CHECK(!bench.Key(input::Key::LeftAlt, true, HoldAlt) && bench.Recorded(2));

    REQUIRE(bench.tool->OnLeftDown(center));
    bench.tool->OnLeftLost();
    CHECK(bench.Recorded(3));

    REQUIRE(bench.tool->OnLeftDown(center));
    bench.window->window->SetClothPaintActive(false);
    CHECK(bench.Recorded(4) && !bench.tool->Painter().IsReady());
    bench.tool->OnLeftUp(center);
    CHECK(bench.Recorded(4));
}

// 창을 놓을 때 진행 중이던 획은 쓰지 않는다.
TEST(MeshClothPaintInput_ReleaseDropsStroke) {
    InputBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.tool->OnLeftDown(bench.At(GridCenter)));
    bench.window->window->Release();
    CHECK(bench.Recorded(0) && bench.Same(bench.Stored(0), GridValue));
}

// H를 누르는 동안은 값 메시와 브러시가 없고 획도 칠하지 않는다. 뗌이나 초점 잃음으로 돌아온다.
// Ctrl+H는 이 도구의 키가 아니다.
TEST(MeshClothPaintInput_HoldToHide) {
    InputBench bench;
    REQUIRE(bench.ready);
    CHECK(!bench.Key(input::Key::H, true, HoldControl) && !bench.Key(input::Key::H, false));
    CHECK(bench.Draw() && !bench.elements.IsEmpty());

    CHECK(bench.Key(input::Key::H) && bench.Key(input::Key::H, true, {}, true));
    CHECK(bench.Draw() && bench.elements.IsEmpty());
    CHECK(bench.Key(input::Key::H, false));
    CHECK(bench.Draw() && !bench.elements.IsEmpty());

    REQUIRE(bench.tool->OnLeftDown(bench.At(GridCenter)));
    CHECK(bench.Key(input::Key::H) && bench.Draw());
    CHECK(bench.tool->Painter().IsPainting() && bench.Same(bench.Shown(0), PaintedOnce));
    bench.tool->OnViewFocusLost();
    CHECK(bench.Draw() && !bench.elements.IsEmpty());
    CHECK(bench.Same(bench.Shown(0), PaintedTwice) && !bench.Key(input::Key::H, false));
    bench.tool->OnLeftLost();
}

// 포인터 아래의 값은 그릴 때 읽는다: 획 중에는 방금 칠한 값이고 H를 눌러도 남는다. 천이나 viewport
// 밖, 꺼진 뒤에는 없다. 칠하는 동안 화면 글이 그 값을 보인다.
TEST(MeshClothPaintInput_HoverValue) {
    InputBench bench;
    REQUIRE(bench.ready && bench.LookDown(InputCloseHeight));
    const auto reads = [&bench](float expected) noexcept {
        const bool drawn = bench.Draw();
        const Optional<float> value = bench.tool->HoverValue();
        return drawn && value.HasValue() && bench.Same(value.Value(), expected);
    };
    const auto readsNothing = [&bench]() noexcept {
        return bench.Draw() && !bench.tool->HoverValue().HasValue();
    };
    const EditorViewportPointer center = bench.At(GridCenter);
    bench.tool->OnHover(center);
    CHECK(reads(GridValue));
    bench.tool->OnHover(InputBench::Beyond());
    CHECK(readsNothing());
    bench.tool->OnHover({});
    CHECK(readsNothing());

    REQUIRE(bench.tool->OnLeftDown(center));
    CHECK(reads(PaintedTwice) && bench.Key(input::Key::H) && reads(PaintedTwice));
    CHECK(bench.Key(input::Key::H, false));
    bench.tool->OnLeftLost();

    REQUIRE(bench.LookDown());
    bench.tool->OnHover(InputBench::Corner());
    CHECK(readsNothing());

    bench.tool->OnHover(bench.At(GridCenter));
    editor::SkeletalMeshViewTool* const host = bench.window->window->SkeletalViewTool();
    REQUIRE(host != nullptr && host->DrawElements(bench.view, bench.elements));
    CHECK(host->Overlay()->ClothValueLine() == "Cloth Value: 76.250");
    bench.window->window->SetClothPaintActive(false);
    CHECK(readsNothing() && host->DrawElements(bench.view, bench.elements));
    CHECK(host->Overlay()->ClothValueLine().IsEmpty());
}

// H를 누르는 동안은 칠하는 천에 묶인 섹션도 보인다.
TEST(MeshClothPaintInput_HoldShowsSections) {
    InputBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.scene.EditBody(ClothFields, [](SkeletalMesh& mesh) noexcept {
        CHECK(mesh.sourceLods[0].clothBindings.TryPushBack({.section = 0, .dataIndex = 0}));
    }));
    Array<uint32> sections(bench.scene.allocator);
    REQUIRE(bench.tool->AppendHiddenSections(0, sections));
    CHECK(sections.Size() == 1u);
    sections.Clear();
    CHECK(bench.Key(input::Key::H));
    REQUIRE(bench.tool->AppendHiddenSections(0, sections));
    CHECK(sections.IsEmpty());
}

// 획 중의 Ctrl 조합은 먹고 아무 일도 하지 않는다. 획이 없으면 창의 몫이다.
TEST(MeshClothPaintInput_StrokeSwallowsControlKeys) {
    InputBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Click(bench.At(GridCenter)));
    CHECK(!bench.Key(input::Key::Z, true, HoldControl));
    REQUIRE(bench.tool->OnLeftDown(bench.At(GridCenter)));
    CHECK(bench.Key(input::Key::Z, true, HoldControl) &&
          bench.Key(input::Key::Y, true, HoldControl) &&
          bench.Key(input::Key::H, true, HoldControl));
    CHECK(bench.Draw() && !bench.elements.IsEmpty() && !bench.Key(input::Key::H, false));
    CHECK(!bench.Key(input::Key::Z) && !bench.Key(input::Key::Z, false, HoldControl));
    CHECK(bench.tool->Painter().IsPainting() && bench.Recorded(1));
    bench.tool->OnLeftUp(bench.At(GridCenter));
    CHECK(bench.Recorded(2) && !bench.Key(input::Key::Z, true, HoldControl));
}

// 단축키 여섯은 사용자 설정을 바꾼다: 반지름 5%, 세기와 감쇠 0.02. 누르고 있으면 되풀이하고, 획
// 중에도 된다. 메시 기록에는 남지 않는다.
TEST(MeshClothPaintInput_BrushKeys) {
    UserFolder folder("cloth-paint-keys");
    InputBench bench(folder.Options());
    REQUIRE(bench.ready);
    constexpr EditorViewportModifiers Both{.control = true, .shift = true, .alt = false};
    const auto& settings = bench.rig;
    CHECK(bench.Key(input::Key::RightBracket));
    CHECK(bench.Same(settings.Settings().radius, 134.4f));
    CHECK(bench.Key(input::Key::LeftBracket, true, {}, true));
    CHECK(bench.Same(settings.Settings().radius, 127.68f));
    CHECK(bench.Key(input::Key::RightBracket, true, HoldControl));
    CHECK(bench.Same(settings.Settings().strength, 0.52f));
    CHECK(bench.Key(input::Key::LeftBracket, true, HoldControl) &&
          bench.Key(input::Key::LeftBracket, true, HoldControl, true));
    CHECK(bench.Same(settings.Settings().strength, 0.48f));
    CHECK(bench.Key(input::Key::RightBracket, true, Both));
    CHECK(bench.Same(settings.Settings().falloff, 0.52f));
    CHECK(bench.Key(input::Key::LeftBracket, true, Both) &&
          bench.Key(input::Key::LeftBracket, true, Both));
    CHECK(bench.Same(settings.Settings().falloff, 0.48f));
    CHECK(!bench.Key(input::Key::RightBracket, false) && bench.Recorded(0));

    REQUIRE(bench.tool->OnLeftDown(bench.At(GridCenter)));
    CHECK(bench.Key(input::Key::RightBracket, true, HoldControl));
    CHECK(bench.Same(settings.Settings().strength, 0.5f) && bench.tool->Painter().IsPainting());
    bench.tool->OnLeftUp(bench.At(GridCenter));
}

// 설정을 고칠 수 없으면(설정 모듈 없음, 사용자 층 없음) 단축키는 이 도구의 것이 아니다.
TEST(MeshClothPaintInput_BrushKeysNeedSettings) {
    for (const bool withSettings : {false, true}) {
        InputBench bench({}, withSettings);
        REQUIRE(bench.ready);
        CHECK(!bench.Panel()->CanStepBrush() && !bench.Key(input::Key::RightBracket));
        bench.Panel()->StepBrush(ClothBrushStep::RadiusUp);
        CHECK(bench.rig.Settings().radius == 128.0f);
    }
}

// 걸음은 설정 칸의 범위에서 멈춘다. 걸음 하나가 실행 취소 하나이고, 끝 값에서는 기록하지 않는다.
TEST(MeshClothPaintInput_BrushStepsStayInRange) {
    UserFolder folder("cloth-paint-steps");
    PaintRig rig(folder.Options());
    REQUIRE(rig.ready);
    auto editing = rig.sessions->Edit(*rig.config, GeneratedType<ClothPaintSettings>::Id());
    REQUIRE(editing);
    editor::SettingsSectionEditing& section = *editing.Value();
    const auto step = [&](ClothBrushStep one) noexcept {
        return editor::StepClothBrush(rig.allocator, section, one).IsOk();
    };
    const auto undos = [&]() noexcept { return section.Document().History().UndoCount(); };
    CHECK(step(ClothBrushStep::RadiusUp) && undos() == 1u);

    struct Range {
        ClothBrushStep step;
        float ClothPaintSettings::* member;
        float limit;
    };

    // 0.02씩 스물다섯 걸음이면 끝에 닿는다(반올림이 남으면 한 걸음 더).
    constexpr uint32 StepsToLimit = 27;
    for (const Range& range :
         {Range{ClothBrushStep::StrengthDown, &ClothPaintSettings::strength, 0.0f},
          Range{ClothBrushStep::FalloffUp, &ClothPaintSettings::falloff, 1.0f}}) {
        for (uint32 count = 0; count < StepsToLimit; ++count) {
            CHECK(step(range.step));
        }

        CHECK(rig.Settings().*range.member == range.limit);
        const usize before = undos();
        CHECK(step(range.step) && undos() == before);
    }
}

// 명령 일곱은 스킨 메시 편집기 셋에만 있고, 다시 더해도 한 번이다. 키는 UE와 같다.
TEST(MeshClothPaintInput_CommandsDefined) {
    SystemAllocator allocator;
    ui::CommandSet skeletal(allocator);
    REQUIRE(editor::DefineMeshEditorCommands(MeshEditorKind::Skeletal, skeletal));
    const usize count = skeletal.Commands().Size();
    REQUIRE(editor::DefineClothPaintCommands(skeletal));
    CHECK(skeletal.Commands().Size() == count);
    CHECK(editor::ClothBrushCommands().Size() == 6u);
    for (const editor::ClothBrushCommand& command : editor::ClothBrushCommands()) {
        const ui::CommandInfo* const info = skeletal.Find(command.id);
        REQUIRE(info != nullptr);
        const bool up = command.step == ClothBrushStep::RadiusUp ||
                        command.step == ClothBrushStep::StrengthUp ||
                        command.step == ClothBrushStep::FalloffUp;
        CHECK(info->defaults.primary.key ==
              (up ? input::Key::RightBracket : input::Key::LeftBracket));
    }

    const ui::CommandInfo* const gradient =
        skeletal.Find(editor::SkeletalMeshApplyClothGradientCommand);
    REQUIRE(gradient != nullptr);
    CHECK(gradient->defaults.primary == ui::KeyChord{.key = input::Key::Enter});

    ui::CommandSet fixed(allocator);
    REQUIRE(editor::DefineMeshEditorCommands(MeshEditorKind::Static, fixed));
    CHECK(fixed.Find(editor::SkeletalMeshApplyClothGradientCommand) == nullptr);
}

// Gradient: 누름은 시작 점, Ctrl 누름은 끝 점을 고르고 기록하지 않는다. 두 쪽이 다 있을 때 Enter가
// 기울기를 한 번 쓰고 점을 비운다.
TEST(MeshClothPaintInput_GradientPicksAndApplies) {
    InputBench bench;
    REQUIRE(bench.ready);
    bench.window->window->Clothing()->Paint().SetTool(ClothPaintTool::Gradient);
    REQUIRE(bench.Click(bench.At(0)));
    CHECK(bench.tool->Painter().GradientPoints()[0] == ClothGradientPoint::Start);
    CHECK(!bench.Key(input::Key::Enter) && bench.Recorded(0));
    REQUIRE(bench.Click(bench.At(8, HoldControl)));
    CHECK(bench.tool->Painter().GradientPoints()[8] == ClothGradientPoint::End);
    CHECK(bench.Recorded(0));

    CHECK(bench.Key(input::Key::Enter) && bench.Recorded(1));
    CHECK(bench.Same(bench.Stored(0), 0.0f) && bench.Same(bench.Stored(8), 100.0f));
    CHECK(bench.Same(bench.Stored(GridCenter), 50.0f));
    CHECK(!bench.Key(input::Key::Enter) && bench.Recorded(1));

    bench.window->window->Clothing()->Paint().SetTool(ClothPaintTool::Brush);
    CHECK(!bench.Key(input::Key::Enter));
}

// 획의 처음 0.2초에만 작은 원이 더 있다. 시간은 UI 프레임 시각이다.
TEST(MeshClothPaintInput_StartCircleFollowsTime) {
    InputBench bench;
    REQUIRE(bench.ready);
    bench.tool->OnHover(bench.At(GridCenter));
    REQUIRE(bench.Draw());
    const usize idle = bench.BrushLineCount();
    REQUIRE(bench.tool->OnLeftDown(bench.At(GridCenter)));
    CHECK(bench.Draw() && bench.BrushLineCount() == idle + CircleLines);
    for (uint32 frame = 0; frame < 3; ++frame) {
        bench.clock.Advance(0.1);
        bench.app.BeginFrame();
    }

    CHECK(bench.Draw() && bench.BrushLineCount() == idle);
    bench.tool->OnLeftUp(bench.At(GridCenter));
    REQUIRE(bench.tool->OnLeftDown(bench.At(GridCenter)));
    CHECK(bench.Draw() && bench.BrushLineCount() == idle + CircleLines);
    bench.tool->OnLeftUp(bench.At(GridCenter));
}

} // namespace mesh_cloth_paint_input_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
