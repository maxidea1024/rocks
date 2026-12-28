#include "../Private/Shell/ShellMenuBar.h"

#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellMenuNames.h>

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <ToolElements/Menus/MenuBar.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 창 메뉴 막대 시험이다(Docs/Design/MaterialEditor 05-ME1Details 5.7절 ME1b1, RocksStrata 25장
// 25.5절 6): 막대는 받은 메뉴 이름의 최상위 목록으로 지어지고(주 창 `Shell.MainMenu` 회귀, 다른
// 이름의 막대), 그 메뉴가 바뀔 때만 다시 짓기를 예약하며, 이름 없음·없는 메뉴·두 번 짓기를
// 거절하고, 형식 있는 문맥 객체를 채우기 문맥에 넣는다.
using namespace rocks;

namespace shell_menu_bar_tests_file {

using editor::MenuEntryDesc;
using editor::MenuEntryKind;
using editor::MenuKind;
using editor::MenuOwnerToken;
using editor::MenuRegistry;
using editor::PanelLabelFactory;
using editor::ShellMenuBar;

namespace {

constexpr StringView AssetBarMenu = "AssetEditor.Probe.MainMenu";
constexpr float BarTestGlyphAdvance = 8.0f;

// 채우기 문맥에 넣는 시험 문맥 객체다.
struct ProbeMenuContext {
    static constexpr StringView MenuContextName = "ProbeMenuContext";
    int value = 0;
};

MenuEntryDesc BarMenu(StringView name, StringView menu) noexcept {
    return MenuEntryDesc{.kind = MenuEntryKind::SubMenu,
                         .name = name,
                         .label = Text::FromValue(name),
                         .subMenu = menu};
}

// 코드 포인트마다 폭을 같게 셰이핑하는 시험 셰이퍼다(메뉴 레이블은 Text에 묶여야 한다).
class BarTestShaper final : public ui::TextShaper {
public:
    explicit BarTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        if (auto got = text.TryGetPersistentForm(view); !got) {
            return got;
        }

        auto count = view.source.TryCountCodePoints();
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        Array<text::TextCluster> clusters(allocator_);
        for (usize index = 1; index <= count.Value(); ++index) {
            auto offset = view.source.TryByteOffsetOfCodePoint(index);
            if (!offset) {
                return Result<void>::Failure(offset.Error());
            }

            auto added =
                clusters.TryPushBack({.byteEnd = offset.Value(), .advance = BarTestGlyphAdvance});
            if (!added) {
                return added;
            }
        }

        return label.SetShapedText(view.source, clusters.View(), {}, size, false);
    }

private:
    Allocator& allocator_;
};

// 셸처럼 글자를 레이블에 묶는다(MakeStyledLabel — 셸 레이블 factory와 같은 계약).
PanelLabelFactory MakeBarLabels(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept {
    Allocator* labels = &allocator;
    return PanelLabelFactory::CreateLambda(
        [labels, shaper](const Text& text, const ui::FontStyle& style) noexcept {
            return ui::MakeStyledLabel(*labels, shaper, text, style);
        });
}

template <class T>
ErrorCode BarErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 주 창 막대(File·Edit·Help)와 에셋 편집기 막대(File·Asset) 두 메뉴를 등록한 등록부다.
struct BarBench {
    SystemAllocator allocator;
    MenuRegistry registry{allocator};
    MenuOwnerToken shell;
    SharedPtr<ui::TextShaper> shaper;
    PanelLabelFactory labels;

    bool Start() noexcept {
        auto made = SharedPtr<BarTestShaper>::TryMake(allocator, allocator);
        if (!made) {
            return false;
        }

        shaper = SharedPtr<ui::TextShaper>(made.Value());
        labels = MakeBarLabels(allocator, shaper);
        auto owner = registry.CreateOwner("Shell");
        if (!owner) {
            return false;
        }

        shell = Move(owner.Value());
        return registry.RegisterMenu(shell, editor::ShellMainMenuName,
                                     {.kind = MenuKind::MenuBar}) &&
               registry.AddEntry(shell, editor::ShellMainMenuName, "",
                                 BarMenu("File", "Shell.MainMenu.File")) &&
               registry.AddEntry(shell, editor::ShellMainMenuName, "",
                                 BarMenu("Edit", "Shell.MainMenu.Edit")) &&
               registry.AddEntry(shell, editor::ShellMainMenuName, "",
                                 BarMenu("Help", "Shell.MainMenu.Help")) &&
               registry.RegisterMenu(shell, AssetBarMenu, {.kind = MenuKind::MenuBar}) &&
               registry.AddEntry(shell, AssetBarMenu, "",
                                 BarMenu("File", "AssetEditor.Probe.File")) &&
               registry.AddEntry(shell, AssetBarMenu, "",
                                 BarMenu("Asset", "AssetEditor.Probe.Asset"));
    }
};

} // namespace

// 주 창 막대는 `Shell.MainMenu`의 최상위 셋으로, 에셋 편집기 막대는 자기 메뉴의 둘로 지어진다. 한
// 메뉴가 바뀌면 그 막대만 다시 짓기를 예약한다(25.5절 6 — 최상위 목록 비교).
TEST(ShellMenuBar_BuildsTheNamedMenu) {
    BarBench bench;
    REQUIRE(bench.Start());
    ui::Application mainApp(bench.allocator);
    ui::Application assetApp(bench.allocator);
    ShellMenuBar mainBar(bench.allocator, bench.registry, bench.labels);
    ShellMenuBar assetBar(bench.allocator, bench.registry, bench.labels);
    auto mainHost = mainBar.Build(mainApp, editor::ShellMainMenuName);
    auto assetHost = assetBar.Build(assetApp, AssetBarMenu);
    REQUIRE(mainHost && assetHost);
    mainApp.SetRoot(mainHost.Value());
    assetApp.SetRoot(assetHost.Value());
    REQUIRE(mainBar.Current() != nullptr);
    REQUIRE(assetBar.Current() != nullptr);
    CHECK(mainBar.Current()->MenuCount() == 3);
    CHECK(assetBar.Current()->MenuCount() == 2);
    CHECK(!mainBar.IsRebuildPending());
    CHECK(!assetBar.IsRebuildPending());

    REQUIRE(bench.registry.AddEntry(bench.shell, AssetBarMenu, "",
                                    BarMenu("Window", "AssetEditor.Probe.Window")));
    CHECK(assetBar.IsRebuildPending());
    CHECK(!mainBar.IsRebuildPending());
}

// 이름이 비면 InvalidArgument, 없는 메뉴는 NotFound(그 뒤 맞는 이름으로 지을 수 있다), 두 번 짓기는
// AlreadyExists다.
TEST(ShellMenuBar_RejectsBadBuilds) {
    BarBench bench;
    REQUIRE(bench.Start());
    ui::Application app(bench.allocator);
    ShellMenuBar bar(bench.allocator, bench.registry, bench.labels);
    CHECK(BarErrorOf(bar.Build(app, "")) == ErrorCode::InvalidArgument);
    CHECK(BarErrorOf(bar.Build(app, "AssetEditor.Missing.MainMenu")) == ErrorCode::NotFound);
    CHECK(bar.Current() == nullptr);
    auto built = bar.Build(app, AssetBarMenu);
    REQUIRE(built);
    CHECK(bar.Current()->MenuCount() == 2);
    CHECK(BarErrorOf(bar.Build(app, AssetBarMenu)) == ErrorCode::AlreadyExists);
}

// 창(Application)이 막대보다 먼저 사라지면 메뉴가 바뀌어도 다시 짓기를 예약하지 않는다(계약
// 위반 — Error 뒤 무시, 사라진 Application을 건드리지 않는다).
TEST(ShellMenuBar_OutlivedWindowIgnoresMenuChanges) {
    BarBench bench;
    REQUIRE(bench.Start());
    ShellMenuBar bar(bench.allocator, bench.registry, bench.labels);
    {
        ui::Application app(bench.allocator);
        auto host = bar.Build(app, AssetBarMenu);
        REQUIRE(host);
        app.SetRoot(host.Value());
    }

    REQUIRE(bench.registry.AddEntry(bench.shell, AssetBarMenu, "",
                                    BarMenu("Window", "AssetEditor.Probe.Window")));
    CHECK(!bar.IsRebuildPending());
    REQUIRE(bar.Current() != nullptr);
    CHECK(bar.Current()->MenuCount() == 2);
}

// 감춘 막대는 등록부가 바뀌어도 짓지 않고, 다시 보일 때 지금 목록으로 짓는다(RocksStrata 43.4.4절
// STD394).
TEST(ShellMenuBar_HiddenBarRebuildsWhenShown) {
    BarBench bench;
    REQUIRE(bench.Start());
    ui::Application app(bench.allocator);
    ShellMenuBar bar(bench.allocator, bench.registry, bench.labels);
    CHECK(BarErrorOf(bar.SetShown(false)) == ErrorCode::NotReady);
    auto host = bar.Build(app, AssetBarMenu);
    REQUIRE(host);
    app.SetRoot(host.Value());
    CHECK(bar.IsShown());

    // 예약한 다시 짓기는 감출 때 버린다.
    REQUIRE(bench.registry.AddEntry(bench.shell, AssetBarMenu, "",
                                    BarMenu("Window", "AssetEditor.Probe.Window")));
    CHECK(bar.IsRebuildPending());
    REQUIRE(bar.SetShown(false));
    REQUIRE(bar.SetShown(false));
    CHECK(!bar.IsShown());
    CHECK(!bar.IsRebuildPending());
    CHECK(bar.Current() == nullptr);
    CHECK(host.Value()->GetVisibility() == ui::Visibility::Collapsed);
    REQUIRE(bench.registry.AddEntry(bench.shell, AssetBarMenu, "",
                                    BarMenu("Help", "AssetEditor.Probe.Help")));
    CHECK(!bar.IsRebuildPending());

    REQUIRE(bar.SetShown(true));
    REQUIRE(bar.Current() != nullptr);
    CHECK(bar.Current()->MenuCount() == 4);
    CHECK(host.Value()->GetVisibility() == ui::Visibility::Visible);
    REQUIRE(bench.registry.AddEntry(bench.shell, AssetBarMenu, "",
                                    BarMenu("Tools", "AssetEditor.Probe.Tools")));
    CHECK(bar.IsRebuildPending());
}

// 형식 있는 문맥 객체를 채우기 문맥에 넣는다(같은 형식 두 번은 AlreadyExists — 객체를 가리킨다).
TEST(ShellMenuBar_AddsTypedMenuContext) {
    BarBench bench;
    REQUIRE(bench.Start());
    ShellMenuBar bar(bench.allocator, bench.registry, bench.labels);
    ProbeMenuContext context{.value = 7};
    ProbeMenuContext other{.value = 9};
    REQUIRE(bar.AddMenuContext(context));
    CHECK(BarErrorOf(bar.AddMenuContext(other)) == ErrorCode::AlreadyExists);
    const ProbeMenuContext* found = bar.FillContext().Find<ProbeMenuContext>();
    REQUIRE(found != nullptr);
    CHECK(found == &context);
    context.value = 8;
    CHECK(found->value == 8);
}

} // namespace shell_menu_bar_tests_file
