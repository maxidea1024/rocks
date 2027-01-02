#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../../EditorFramework/Tests/TexturePreviewTestBench.h"
#include "../Private/TextureEditorCommands.h"
#include "../Private/TextureEditorPreferences.h"
#include "../Private/TextureEditorToolBar.h"
#include "../Private/TextureMipControl.h"
#include "../Private/TexturePreviewPanel.h"
#include "../Private/TextureZoomControl.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/Slider.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/Overlay.h>

// 텍스처 화면 시험이다(Docs/Design/TextureEditor.ko.md 3장 3·7.3절). 실제 텍스처 캐시로 쿠킹한
// 텍스처를 올리고(Inline 렌더 lane·기록 장치) 상태 글과 그리기 요청, 저장한 새 판, 휠·끌기, 툴바
// 칸을 본다. 화면의 주기 확인은 시험이 Refresh로 부른다.
namespace texture_preview_panel_tests_file {

using namespace rocks;
using editor::TextureEditorPreferences;
using editor::TexturePreviewPanel;
using editor::TexturePreviewStatus;
using editor::TextureViewFit;
using editor::texture_preview_test::TexturePreviewTestBench;
using texture_cache_test::TextureNode;
using texture_cache_test::TextureRenderCacheRig;

namespace {

constexpr uint64 PanelTexture = 21;
constexpr Vec2 PanelArea{320.0f, 240.0f};
// 가장 큰 배율(16배)의 4 × 4 텍스처(64픽셀)보다 작은 칸이다 — 두 축 모두 끌 수 있다.
constexpr Vec2 SmallArea{40.0f, 32.0f};

// 창 하나를 채운 텍스처 화면이다.
struct PanelBench {
    explicit PanelBench(TextureAvailability availability = TextureAvailability::GPU,
                        Vec2 panelArea = PanelArea) noexcept
        : area(panelArea), app(rendering.assets.allocator), bindings(rendering.assets.allocator) {
        TextureNode node{PanelTexture};
        node.availability = availability;
        ready = rendering.assets.AddTexture(node) && rendering.Start();
    }

    ~PanelBench() noexcept {
        if (panel) {
            panel->Release();
        }
    }

    bool Open() noexcept {
        Allocator& allocator = rendering.assets.allocator;
        auto text = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!ready || !text || !root) {
            return false;
        }

        shaper = SharedPtr<ui::TextShaper>(text.Value());
        auto made = SharedPtr<TexturePreviewPanel>::TryMake(
            allocator, allocator, shaper,
            editor::TexturePreviewPanelArgs{.texture = asset_test::FixedId(PanelTexture),
                                            .scenes = rendering.scenes.Get(),
                                            .textures = rendering.textures.Get(),
                                            .preferences = &preferences,
                                            .channels = editor::TextureViewAllChannels});
        if (!made || !made.Value()->Initialize() || !root.Value()->TryAddChild(made.Value())) {
            return false;
        }

        panel = Move(made.Value());
        host = Move(root.Value());
        panel->SetOnInfoChanged(TexturePreviewPanel::InfoChangedHandler::CreateLambda(
            [this]() noexcept { ++infoChanges; }));
        app.SetClock(clock.Function());
        app.SetRoot(host);
        return Frame();
    }

    bool Frame() noexcept {
        app.BeginFrame();
        return app.UpdatePaintCache(ui::Geometry::Root(area, {}), 1).IsOk();
    }

    // 텍스처를 끝까지 올리고 화면이 본다.
    bool Show() noexcept {
        if (!Open() || !rendering.assets.RunFrame()) {
            return false;
        }

        panel->Refresh();
        rendering.textures->Frame();
        return Frame() && panel->HasImage();
    }

    // 그리기를 보내고 지금까지 보낸 프레임 수를 준다.
    uint64 Submitted() noexcept {
        rendering.textures->Frame();
        return rendering.textures->FramesSubmitted();
    }

    Vec2 area;
    TexturePreviewTestBench rendering;
    TextureEditorPreferences preferences;
    ui::ManualClock clock;
    ui::Application app;
    ui::BindingManager bindings;
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<ui::Overlay> host;
    SharedPtr<TexturePreviewPanel> panel;
    uint32 infoChanges = 0;
    bool ready = false;
};

// element 아래(자신 포함) T의 수다.
template <class T>
uint32 CountElements(ui::Element& element) noexcept {
    uint32 count = ui::ElementCast<T>(&element) != nullptr ? 1u : 0u;
    for (usize index = 0; index < element.ChildCount(); ++index) {
        count += CountElements<T>(*element.ChildAt(index));
    }

    return count;
}

} // namespace

// 올라오기 전에는 Compiling이고 그림이 없다. 올라오면 상태가 사라지고 한 번 그리며, 바뀐 것이
// 없으면 다시 그리지 않는다.
TEST(TextureEditor_PanelShowsUploadedTexture) {
    PanelBench bench;
    REQUIRE(bench.Open());
    TexturePreviewPanel& panel = *bench.panel;
    CHECK(panel.Status() == TexturePreviewStatus::Compiling);
    CHECK(panel.Info() == nullptr && !panel.HasImage());
    CHECK(bench.Submitted() == 0);

    REQUIRE(bench.rendering.assets.RunFrame());
    const uint32 before = bench.infoChanges;
    panel.Refresh();
    CHECK(panel.Status() == TexturePreviewStatus::None && panel.HasImage());
    CHECK(bench.infoChanges == before + 1);
    REQUIRE(panel.Info() != nullptr);
    CHECK(panel.Info()->width == texture_cache_test::Side);
    CHECK((panel.Layout().ContentSize() == IntVec2{static_cast<int32>(texture_cache_test::Side),
                                                   static_cast<int32>(texture_cache_test::Side)}));
    CHECK(bench.Submitted() == 1);
    panel.Refresh();
    REQUIRE(bench.Frame());
    CHECK(bench.Submitted() == 1 && bench.infoChanges == before + 1);

    // 화면의 값을 바꾸면 다시 그린다.
    panel.SetDesaturated(true);
    CHECK(bench.Submitted() == 2);
}

// CPU에만 두는 텍스처와 만들지 못한 텍스처는 그림 대신 이유를 보인다.
TEST(TextureEditor_PanelStatusWithoutImage) {
    PanelBench cpu(TextureAvailability::CPU);
    REQUIRE(cpu.Open() && cpu.rendering.assets.RunFrame());
    cpu.panel->Refresh();
    CHECK(cpu.panel->Status() == TexturePreviewStatus::CpuOnly);
    CHECK(!cpu.panel->HasImage() && cpu.Submitted() == 0);

    PanelBench failed;
    REQUIRE(failed.ready);
    asset_test::TestPackageIo::File* file =
        failed.rendering.assets.io.FindFile(failed.rendering.assets.paths[0].View());
    REQUIRE(file != nullptr);
    file->completeError = ErrorCode::IoError;
    REQUIRE(failed.Open() && failed.rendering.assets.RunFrame());
    failed.panel->Refresh();
    CHECK(failed.panel->Status() == TexturePreviewStatus::Failed);
    CHECK(failed.panel->StatusError() != ErrorCode::None);
    CHECK(!failed.panel->HasImage() && failed.Submitted() == 0);
}

// 다시 저장하면 새 판이 올 때까지 Compiling을 옛 그림 위에 보이고(그동안 보기를 바꾸면 옛 판으로
// 그린다), 새 판이 오면 바로 다시 그린다.
TEST(TextureEditor_PanelFollowsSavedVersion) {
    TextureRenderCacheRig version;
    TextureNode changed{PanelTexture};
    changed.alpha = TextureSwizzle::Zero;
    REQUIRE(version.ready && version.AddTexture(changed));
    PanelBench bench;
    REQUIRE(bench.Show());
    TexturePreviewPanel& panel = *bench.panel;
    CHECK(bench.Submitted() == 1);

    REQUIRE(bench.rendering.assets.Save(version, {PanelTexture}));
    (void)bench.rendering.assets.cache->Update();
    panel.Refresh();
    CHECK(panel.Status() == TexturePreviewStatus::Compiling && panel.HasImage());
    REQUIRE(panel.Info() != nullptr);
    CHECK(panel.Info()->swizzle.alpha == graphics::SwizzleSource::One);
    CHECK(bench.Submitted() == 1);
    panel.SetDesaturated(true);
    CHECK(bench.Submitted() == 2);

    const uint32 before = bench.infoChanges;
    REQUIRE(bench.rendering.assets.RunFrame());
    CHECK(bench.rendering.PublishSaved() == 1);
    panel.Refresh();
    CHECK(panel.Status() == TexturePreviewStatus::None && panel.HasImage());
    CHECK(panel.Info()->swizzle.alpha == graphics::SwizzleSource::Zero);
    CHECK(bench.infoChanges == before + 1);
    CHECK(bench.Submitted() == 3);
    CHECK(bench.rendering.assets.lane.Failure() == ErrorCode::None);
}

// 휠은 포인터 자리의 texel을 붙잡고 확대한다(정밀 휠의 조각은 모인다). 오른쪽 끌기는 그림을 옮긴다.
TEST(TextureEditor_PanelWheelAndDrag) {
    // 그림의 왼쪽 위는 정수 픽셀로 맞춰진다. 포인터 자리는 배율마다 반 픽셀까지 어긋난다.
    constexpr double PixelTolerance = 0.5;
    PanelBench bench(TextureAvailability::GPU, SmallArea);
    REQUIRE(bench.Show());
    TexturePreviewPanel& panel = *bench.panel;
    panel.SetZoomStep(0);
    // 그림이 viewport보다 커야 끌 수 있다.
    panel.ZoomBy(editor::TextureZoomMaxStep);
    REQUIRE(bench.Frame());
    const double zoomed = panel.Layout().Zoom();

    const auto exceedsArea = [&panel]() noexcept {
        const Vec2d drawn = panel.Layout().DrawnSize();
        return drawn.x > static_cast<double>(SmallArea.x) &&
               drawn.y > static_cast<double>(SmallArea.y);
    };
    REQUIRE(exceedsArea());

    const Vec2 at{SmallArea.x * 0.5f + 8.0f, SmallArea.y * 0.5f - 6.0f};
    const auto texelAt = [&panel](Vec2 point) noexcept {
        const Vec2d origin = panel.Layout().Origin();
        const double zoom = panel.Layout().Zoom();
        return Vec2d{(static_cast<double>(point.x) - origin.x) / zoom,
                     (static_cast<double>(point.y) - origin.y) / zoom};
    };
    const Vec2d before = texelAt(at);
    ui::PointerEvent wheel{ui::PointerEventType::Wheel, at};
    wheel.wheel = -0.5f;
    REQUIRE(bench.app.RoutePointer(wheel));
    CHECK(panel.Layout().Zoom() == zoomed);
    REQUIRE(bench.app.RoutePointer(wheel));
    CHECK(panel.Layout().Zoom() < zoomed);
    CHECK(panel.Layout().Fit() == TextureViewFit::Custom);
    REQUIRE(exceedsArea());
    const Vec2d after = texelAt(at);
    const double tolerance = PixelTolerance / zoomed + PixelTolerance / panel.Layout().Zoom();
    CHECK(math::Abs(after.x - before.x) <= tolerance && math::Abs(after.y - before.y) <= tolerance);

    panel.SetZoomStep(editor::TextureZoomMaxStep);
    REQUIRE(bench.Frame());
    const Vec2d origin = panel.Layout().Origin();
    ui::PointerEvent press{ui::PointerEventType::Down, at};
    press.button = input::MouseButton::Right;
    REQUIRE(bench.app.RoutePointer(press));
    ui::PointerEvent move{ui::PointerEventType::Move, Vec2{at.x + 5.0f, at.y + 3.0f}};
    REQUIRE(bench.app.RoutePointer(move));
    const Vec2d moved = panel.Layout().Origin();
    CHECK(moved.x == origin.x + 5.0 && moved.y == origin.y + 3.0);
    ui::PointerEvent release{ui::PointerEventType::Up, move.position};
    release.button = input::MouseButton::Right;
    REQUIRE(bench.app.RoutePointer(release));
    ui::PointerEvent free{ui::PointerEventType::Move, at};
    REQUIRE(bench.app.RoutePointer(free));
    CHECK(panel.Layout().Origin() == moved);
}

// 툴바 칸: 채널·mip·배율은 늘 서고, HDR·배열·cube가 아니면 노출·층·면은 없다.
TEST(TextureEditor_ToolBarFollowsTexture) {
    PanelBench bench;
    REQUIRE(bench.Open());
    Allocator& allocator = bench.rendering.assets.allocator;
    auto set = SharedPtr<ui::CommandSet>::TryMake(allocator, allocator);
    REQUIRE(set && editor::DefineTextureEditorCommands(*set.Value()));
    auto commands = editor::MakeTextureEditorCommandList(allocator, set.Value(), bench.bindings,
                                                         bench.panel, bench.preferences);
    REQUIRE(commands);
    struct Counts {
        uint32 channels = 0;
        uint32 numbers = 0;
        usize blocks = 0;
    };
    const auto build = [&](Counts& out) noexcept {
        ui::ToolBarBuilder bar(allocator, bench.shaper, commands.Value(), ui::ToolBarKind::Slim);
        if (!editor::AppendTextureEditorToolBar(bar, allocator,
                                                {.panel = bench.panel,
                                                 .commands = commands.Value(),
                                                 .shaper = bench.shaper,
                                                 .preferences = &bench.preferences})) {
            return false;
        }

        auto made = bar.MakeToolBar();
        if (!made) {
            return false;
        }

        out.channels = CountElements<ui::CheckBox>(*made.Value());
        out.numbers = CountElements<ui::SpinBox>(*made.Value());
        out.blocks = made.Value()->BlockCount();
        return true;
    };

    Counts waiting;
    REQUIRE(build(waiting));
    CHECK(waiting.channels >= 4 && waiting.numbers == 0);
    REQUIRE(bench.rendering.assets.RunFrame());
    bench.panel->Refresh();
    Counts ready;
    REQUIRE(build(ready));
    // 2D LDR 텍스처에는 숫자 칸이 없고, 칸의 수는 준비 전과 같다(mip 칸은 꺼진 채 선다).
    CHECK(ready.blocks == waiting.blocks && ready.numbers == 0);
}

// mip 칸은 고정했을 때만 콤보가 켜지고, 배율 칸은 화면의 배율을 따르고 바꾼다.
TEST(TextureEditor_ToolBarControlsFollowPanel) {
    PanelBench bench;
    REQUIRE(bench.Show());
    Allocator& allocator = bench.rendering.assets.allocator;
    auto set = SharedPtr<ui::CommandSet>::TryMake(allocator, allocator);
    REQUIRE(set && editor::DefineTextureEditorCommands(*set.Value()));
    auto commands = editor::MakeTextureEditorCommandList(allocator, set.Value(), bench.bindings,
                                                         bench.panel, bench.preferences);
    REQUIRE(commands);
    auto mip = SharedPtr<editor::TextureMipControl>::TryMake(allocator, allocator, bench.shaper,
                                                             bench.panel);
    auto zoom = SharedPtr<editor::TextureZoomControl>::TryMake(
        allocator, allocator, bench.shaper, bench.panel, commands.Value(), &bench.preferences);
    REQUIRE(mip && zoom);
    REQUIRE(mip.Value()->Initialize());
    REQUIRE(zoom.Value()->Initialize());
    CHECK(mip.Value()->Initialize().Error() == ErrorCode::AlreadyExists);
    CHECK(zoom.Value()->Initialize().Error() == ErrorCode::AlreadyExists);
    REQUIRE(bench.host->TryAddChild(mip.Value()));
    REQUIRE(bench.host->TryAddChild(zoom.Value()));
    REQUIRE(bench.Frame());
    CHECK(!mip.Value()->LevelCombo()->IsEnabled());

    bench.panel->SetMipFixed(true);
    REQUIRE(bench.Frame());
    CHECK(bench.panel->Info()->mips > 1);
    CHECK(mip.Value()->LevelCombo()->IsEnabled());

    bench.panel->SetZoomStep(editor::TextureZoomStepsPerOctave);
    REQUIRE(bench.Frame());
    CHECK(zoom.Value()->ZoomSlider()->GetValue() == editor::TextureZoomSliderOf(2.0));
}

// 화면을 놓으면 텍스처와 타깃을 놓고, 그 뒤에는 아무것도 그리지 않는다.
TEST(TextureEditor_PanelReleaseLetsTextureGo) {
    PanelBench bench;
    REQUIRE(bench.Show());
    const uint64 submitted = bench.Submitted();
    CHECK(bench.rendering.assets.cache->Count() == 1);
    bench.panel->SetDesaturated(true);
    bench.panel->Release();
    CHECK(bench.panel->IsReleased() && !bench.panel->HasImage());
    CHECK(bench.rendering.assets.cache->Count() == 0);
    CHECK(bench.Submitted() == submitted);
    bench.panel->Refresh();
    REQUIRE(bench.Frame());
    CHECK(bench.Submitted() == submitted);
}

} // namespace texture_preview_panel_tests_file
