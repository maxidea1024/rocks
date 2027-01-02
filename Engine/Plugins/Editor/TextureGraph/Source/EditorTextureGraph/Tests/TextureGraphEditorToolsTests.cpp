#include "../Private/TextureGraphExportDialog.h"
#include "../Private/TextureSurfaceCanvas.h"
#include "../Private/TextureSurfacePreview.h"
#include "TextureGraphEditorTestSupport.h"

#include <Base/Compiler.h>
#include <EditorTextureGraph/TextureGraphEditorIds.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/ModalWindowService.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/CheckBox.h>

// 텍스처 그래프 편집기의 보기와 내보내기 창 시험이다(Docs/Design/TextureGraph.ko.md 7.3절·7.4절):
// 채널, 분포, 자동 갱신, 3D 미리보기, 확대, 내보낼 출력 고르기, 부르는 그래프 따라가기.
#if ROCKS_WITH_EDITOR_DATA

namespace texture_graph_editor_tools_tests_file {

using namespace rocks;
using namespace rocks::texture_graph_editor_test;
using editor::TexturePreviewChannel;

namespace {

// 모달 창의 내용을 다른 Application에 붙인다. 창 닫기는 세기만 한다.
class DialogHost final : public ui::ModalWindowService {
public:
    explicit DialogHost(ui::Application& app) noexcept : app_(app) {
    }

    Result<ui::ModalWindowId> OpenModal(ui::ModalWindowRequest&&,
                                        const SharedPtr<ui::Element>& content) noexcept override {
        app_.SetRoot(content);
        return Result<ui::ModalWindowId>::Success(++opened);
    }

    Result<void> CloseModal(ui::ModalWindowId) noexcept override {
        ++closed;
        return Result<void>::Success();
    }

    uint32 opened = 0;
    uint32 closed = 0;

private:
    ui::Application& app_;
};

// 내보내기 창을 띄울 수 있는 장면이다.
struct ExportDialogScene {
    ExportDialogScene(const char* projectTag, const char* engineTag) noexcept
        : scene(projectTag, engineTag), dialogApp(scene.allocator) {
        auto made = SharedPtr<DialogHost>::TryMake(scene.allocator, dialogApp);
        ready = scene.ready && made && scene.app.SetModalWindowService(made.Value()) &&
                dialogApp.SetModalWindowService(made.Value()) && scene.Register() &&
                scene.OpenNew();
        if (made) {
            host = made.Value();
        }
    }

    ~ExportDialogScene() noexcept {
        scene.CloseContent();
        dialogApp.SetRoot({});
        (void)scene.app.SetModalWindowService({});
        (void)dialogApp.SetModalWindowService({});
    }

    TextureGraphEditorScene scene;
    ui::Application dialogApp;
    SharedPtr<DialogHost> host;
    bool ready = false;
};

ui::PointerEvent PointerAt(ui::PointerEventType type, Vec2 at) noexcept {
    ui::PointerEvent event{type, at};
    event.button = input::MouseButton::Left;
    return event;
}

} // namespace

TEST(EditorTextureGraph_ChannelsAndHistogramFollowTheShownNode) {
    TextureGraphEditorScene scene("texture-graph-channel", "texture-graph-channel-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew());
    REQUIRE(scene.AddFromMenu("Gradient") && scene.Settle());
    editor::TextureGraphPreviews& previews = *scene.window->Previews();
    CHECK(previews.Histogram().texels > 0);
    CHECK(previews.Histogram().minimum < 0.1f && previews.Histogram().maximum > 0.9f);

    // 채널을 바꾸어도 다시 계산하지 않는다.
    const uint64 computed = previews.EvaluationCount();
    const SharedPtr<ui::CommandList> commands = scene.window->Commands();
    CHECK(commands->IsChecked(editor::TextureGraphEditorColorChannelCommand));
    CHECK(commands->Execute(editor::TextureGraphEditorGreenChannelCommand));
    CHECK(previews.Channel() == TexturePreviewChannel::Green);
    CHECK(commands->IsChecked(editor::TextureGraphEditorGreenChannelCommand) &&
          !commands->IsChecked(editor::TextureGraphEditorColorChannelCommand));
    REQUIRE(scene.Settle());
    CHECK(previews.EvaluationCount() == computed);
}

TEST(EditorTextureGraph_AutoUpdateOffKeepsTheImage) {
    TextureGraphEditorScene scene("texture-graph-auto", "texture-graph-auto-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew());
    REQUIRE(scene.AddFromMenu("Noise") && scene.Settle());
    editor::TextureGraphPreviews& previews = *scene.window->Previews();
    const Guid noise = scene.FindNode("Texture.Noise");
    const Guid output = scene.FindNode("Texture.Output");
    previews.TogglePinned(output);
    REQUIRE(scene.Settle());

    const SharedPtr<ui::CommandList> commands = scene.window->Commands();
    CHECK(commands->IsChecked(editor::TextureGraphEditorAutoUpdateCommand));
    CHECK(commands->Execute(editor::TextureGraphEditorAutoUpdateCommand));
    CHECK(!previews.IsAutoUpdate());
    const uint64 before = previews.EvaluationCount();
    REQUIRE(scene.Connect(noise, "Output", output, "Image") && scene.Settle());
    CHECK(previews.EvaluationCount() == before);

    CHECK(commands->Execute(editor::TextureGraphEditorUpdateCommand));
    REQUIRE(scene.Settle());
    const uint64 updated = previews.EvaluationCount();
    CHECK(updated > before);

    // 켜면 밀린 것을 바로 계산한다.
    REQUIRE(scene.AddFromMenu("Checker") && scene.Settle());
    const uint64 added = previews.EvaluationCount();
    REQUIRE(scene.Connect(scene.FindNode("Texture.Checker"), "Output",
                          scene.FindNode("Texture.Output"), "Image") &&
            scene.Settle());
    CHECK(previews.EvaluationCount() == added);
    CHECK(commands->Execute(editor::TextureGraphEditorAutoUpdateCommand));
    REQUIRE(scene.Settle());
    CHECK(previews.IsAutoUpdate() && previews.EvaluationCount() > added);
}

TEST(EditorTextureGraph_SurfaceDrawsOnlyWhileShown) {
    TextureGraphEditorScene scene("texture-graph-surface", "texture-graph-surface-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew());
    const editor::TextureSurfacePreview& surface = scene.window->Previews()->Surface();
    // 처음에는 보이므로 닫고 시작한다.
    ui::DockManager& docks = *scene.window->Docks();
    REQUIRE(docks.CloseTab(editor::TextureGraphEditorSurfaceTab));
    REQUIRE(scene.Paint());
    const uint64 closed = surface.DrawCount();
    REQUIRE(scene.Settle());
    CHECK(!surface.IsShown() && surface.DrawCount() == closed);

    REQUIRE(docks.InvokeTab(editor::TextureGraphEditorSurfaceTab));
    REQUIRE(scene.Paint() && scene.Settle());
    CHECK(surface.IsShown() && surface.DrawCount() > closed);

    // 그대로면 다시 그리지 않고, 돌리면 다시 그린다.
    const uint64 drawn = surface.DrawCount();
    REQUIRE(scene.Settle());
    CHECK(surface.DrawCount() == drawn);
    editor::TextureSurfaceCanvas& canvas = *surface.Canvas();
    const float yaw = canvas.View().yaw;
    CHECK(canvas.OnPointerEvent(PointerAt(ui::PointerEventType::Down, {10, 10})).capture);
    CHECK(canvas.OnPointerEvent(PointerAt(ui::PointerEventType::Move, {40, 10})).handled);
    CHECK(canvas.OnPointerEvent(PointerAt(ui::PointerEventType::Up, {40, 10})).releaseCapture);
    CHECK(canvas.View().yaw != yaw);
    REQUIRE(scene.Settle());
    const uint64 turned = surface.DrawCount();
    CHECK(turned > drawn);

    // 닫힌 동안 그래프를 고치면 다시 보일 때 그린다.
    REQUIRE(docks.CloseTab(editor::TextureGraphEditorSurfaceTab));
    REQUIRE(scene.AddFromMenu("Noise") &&
            scene.Connect(scene.FindNode("Texture.Noise"), "Output",
                          scene.FindNode("Texture.Output"), "Image") &&
            scene.Settle());
    CHECK(!surface.IsShown() && surface.DrawCount() == turned);
    REQUIRE(docks.InvokeTab(editor::TextureGraphEditorSurfaceTab));
    REQUIRE(scene.Paint() && scene.Settle());
    CHECK(surface.DrawCount() > turned);
}

TEST(TexturePreviewImage_ZoomsAroundThePointer) {
    SystemAllocator allocator;
    ui::Application app(allocator);
    auto shaper = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<editor::TexturePreviewImage>::TryMake(
        allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()), 100.0f);
    REQUIRE(made);
    editor::TexturePreviewImage& image = *made.Value();
    app.SetRoot(made.Value());
    REQUIRE(app.UpdatePaintCache(ui::Geometry::Root({100, 100}, {}), 1));

    ui::PointerEvent wheel{ui::PointerEventType::Wheel, Vec2(25.0f, 50.0f)};
    wheel.wheel = 2.0f;
    CHECK(!image.OnPointerEvent(wheel).handled && image.Zoom() == 1.0f);
    image.SetZoomable(true);
    CHECK(image.OnPointerEvent(wheel).handled);
    const float zoomed = image.Zoom();
    CHECK(zoomed > 1.0f);
    wheel.wheel = 1000.0f;
    CHECK(image.OnPointerEvent(wheel).handled && image.Zoom() == 32.0f);
    wheel.wheel = -1000.0f;
    CHECK(image.OnPointerEvent(wheel).handled && image.Zoom() == 1.0f);

    // 두 번 누르면 처음으로 돌아간다.
    wheel.wheel = 2.0f;
    CHECK(image.OnPointerEvent(wheel).handled && image.Zoom() == zoomed);
    ui::PointerEvent twice = PointerAt(ui::PointerEventType::Down, {50, 50});
    twice.clickCount = 2;
    CHECK(image.OnPointerEvent(twice).handled && image.Zoom() == 1.0f);
    app.Shutdown();
}

TEST(EditorTextureGraph_ExportWindowChoosesOutputs) {
    ExportDialogScene bench("texture-graph-choose", "texture-graph-choose-engine");
    REQUIRE(bench.ready);
    TextureGraphEditorScene& scene = bench.scene;
    const SharedPtr<ui::CommandList> commands = scene.window->Commands();
    REQUIRE(commands->Execute(editor::TextureGraphEditorExportCommand));
    REQUIRE(bench.host->opened == 1);
    editor::TextureGraphExportDialog* const dialog = scene.window->ExportDialog();
    REQUIRE(dialog != nullptr && dialog->RowAt(0) != nullptr && dialog->RowAt(1) == nullptr);

    const auto toggle = [](ui::CheckBox& check) noexcept {
        (void)check.SendKey(0, input::InputEvent::KeyDown(input::Key::Space));
        (void)check.SendKey(0, input::InputEvent::KeyUp(input::Key::Space));
    };
    // 모두 끄면 내보낼 수 없다.
    CHECK(dialog->Dialog()->ButtonAt(0)->IsEnabled());
    toggle(*dialog->RowAt(0));
    CHECK(!dialog->Dialog()->ButtonAt(0)->IsEnabled());
    toggle(*dialog->RowAt(0));
    REQUIRE(dialog->Dialog()->PressButton(0));
    CHECK(bench.host->closed == 1 && scene.scene.Entry("/Game/Textures/TG_Test_Output") != nullptr);
    CHECK(scene.NoticeIs(0, "Textures were exported", "1 created, 0 updated"));
}

} // namespace texture_graph_editor_tools_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
