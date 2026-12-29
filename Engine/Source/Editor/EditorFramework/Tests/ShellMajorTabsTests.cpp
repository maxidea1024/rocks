#include "../Private/Home/HomeView.h"
#include "../Private/Projects/RecentProjects.h"
#include "../Private/Shell/ShellContent.h"
#include "../Private/Shell/ShellLayout.h"
#include "../Private/Shell/ShellMajorTabs.h"
#include "../Private/Shell/ShellMenuBar.h"
#include "../Private/Shell/ShellProjectSwitch.h"
#include "ShellTestShaper.h"

#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/StartupProject.h>
#include <EditorFramework/Shell/ShellMenuNames.h>

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <ToolElements/Menus/MenuBar.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/PlainLabel.h>

// 주 창 메이저 탭 시험이다(Docs/Design/RocksStrata 43.4.4절): 레벨 탭으로 시작하고, Home 화면은
// 처음 앞에 올 때 한 번 만들고, 앞 탭을 따라 메뉴 막대·알림 자리·키 초점이 바뀐다.
namespace shell_major_tabs_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

constexpr float TestNotificationInset = 24.0f;

// 키 초점을 받는 레벨 탭 안 요소다.
class LevelField final : public ui::Frame {
public:
    explicit LevelField(Allocator& allocator) noexcept : Frame(allocator) {
    }

    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }
};

struct MajorTabsBench {
    bool Start() noexcept {
        auto tabs = SharedPtr<ui::DockManager>::TryMake(
            allocator, allocator, ui::DockTabMode::Fixed, ui::DockTabLook::Major);
        auto level = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        auto made = SharedPtr<LevelField>::TryMake(allocator, allocator);
        auto area = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
        auto text = SharedPtr<ShellTestShaper>::TryMake(allocator, allocator);
        if (!tabs || !level || !made || !area || !text) {
            return false;
        }

        shaper = SharedPtr<ui::TextShaper>(text.Value());
        field = made.Value();
        content.majorTabs = tabs.Value();
        content.majorTabs->SetTextShaper(shaper);
        content.level = level.Value();
        content.notificationArea = area.Value();
        content.notificationInset = TestNotificationInset;
        if (!level.Value()->TryAddChild(field) ||
            !area.Value()->SetPadding({0.0f, 0.0f, 0.0f, TestNotificationInset})) {
            return false;
        }

        app.SetRoot(content.majorTabs);
        return true;
    }

    ~MajorTabsBench() noexcept {
        app.SetRoot({});
    }

    ShellMajorTabs::HomeFactory Factory() noexcept {
        return ShellMajorTabs::HomeFactory::CreateLambda(
            [this]() noexcept -> Result<SharedPtr<HomeView>> {
                ++homesMade;
                if (homeError != ErrorCode::None) {
                    return Result<SharedPtr<HomeView>>::Failure(homeError);
                }

                auto view =
                    SharedPtr<HomeView>::TryMake(allocator, allocator, shaper, recent, projects,
                                                 notifications, startup, renderer);
                if (!view) {
                    return view;
                }

                auto built = view.Value()->Initialize({}, HomeNotificationPlace::Window);
                return built ? Move(view) : Result<SharedPtr<HomeView>>::Failure(built.Error());
            });
    }

    Delegate<void()> Reload() noexcept {
        return Delegate<void()>::CreateLambda([this]() noexcept { ++reloads; });
    }

    float NotificationBottom() const noexcept {
        return content.notificationArea->GetPadding().w;
    }

    SystemAllocator allocator;
    ui::Application app{allocator};
    SharedPtr<ui::TextShaper> shaper;
    RecentProjects recent{allocator};
    EditorNotifications notifications;
    StartupProject startup{allocator};
    ui::NullUiRenderer renderer{allocator};
    ShellProjectSwitch projects{allocator, nullptr, notifications, {}, {}, {}};
    // Home 화면이 위 객체를 참조하므로 먼저 부서지게 뒤에 둔다.
    ShellContent content;
    SharedPtr<LevelField> field;
    ErrorCode homeError = ErrorCode::None;
    int homesMade = 0;
    int reloads = 0;
};

} // namespace

TEST(ShellMajorTabs_StartOnTheLevelAndMakeHomeOnce) {
    MajorTabsBench bench;
    REQUIRE(bench.Start());
    ShellMajorTabs tabs(bench.allocator, bench.content, bench.shaper);
    REQUIRE(tabs.Initialize(bench.Factory(), bench.Reload()));
    CHECK(tabs.Initialize(bench.Factory(), {}).Error() == ErrorCode::AlreadyExists);
    tabs.SetApplication(&bench.app);
    tabs.Tick();
    CHECK(!tabs.IsHomeShown());
    CHECK(tabs.Home() == nullptr);
    CHECK(bench.homesMade == 0);
    REQUIRE(bench.app.SetFocus(0, bench.field));
    tabs.Tick();

    // Home이 앞이면 상태 표시줄 자리를 띄우지 않고, 초점은 Home 화면 안이다. 레벨 내용은 닿지
    // 않는다.
    tabs.ShowHome();
    tabs.Tick();
    CHECK(tabs.IsHomeShown());
    REQUIRE(tabs.Home() != nullptr);
    CHECK(bench.homesMade == 1);
    CHECK(bench.reloads == 1);
    CHECK(tabs.Home()->Notifications().Get() == nullptr);
    CHECK(bench.NotificationBottom() == 0.0f);
    CHECK(!bench.content.level->IsInputPathActive(*bench.content.majorTabs, false));
    const SharedPtr<ui::Element> homeFocus = bench.app.GetFocus(0);
    REQUIRE(homeFocus);
    CHECK(homeFocus->IsWithin(*tabs.Home()));
    tabs.Tick();
    CHECK(bench.reloads == 1);

    // 돌아오면 레벨 탭에서 마지막으로 쓰던 요소가 초점을 되받는다. Home 화면은 다시 만들지 않는다.
    tabs.ShowLevel();
    tabs.Tick();
    CHECK(!tabs.IsHomeShown());
    CHECK(bench.NotificationBottom() == TestNotificationInset);
    CHECK(bench.app.GetFocus(0).Get() == bench.field.Get());
    tabs.ShowHome();
    tabs.Tick();
    CHECK(bench.homesMade == 1);
    CHECK(bench.reloads == 2);
}

// Home 화면을 만들지 못하면 레벨 탭으로 돌아온다. 다음에 다시 만들어 본다.
TEST(ShellMajorTabs_FailedHomeReturnsToTheLevel) {
    MajorTabsBench bench;
    REQUIRE(bench.Start());
    ShellMajorTabs tabs(bench.allocator, bench.content, bench.shaper);
    REQUIRE(tabs.Initialize(bench.Factory(), bench.Reload()));
    bench.homeError = ErrorCode::OutOfMemory;
    tabs.ShowHome();
    tabs.Tick();
    CHECK(!tabs.IsHomeShown());
    CHECK(tabs.Home() == nullptr);
    CHECK(bench.reloads == 0);
    CHECK(bench.NotificationBottom() == TestNotificationInset);

    bench.homeError = ErrorCode::None;
    tabs.ShowHome();
    tabs.Tick();
    CHECK(tabs.IsHomeShown());
    CHECK(tabs.Home() != nullptr);
}

TEST(ShellMajorTabs_LevelTitleShowsUnsavedEdits) {
    MajorTabsBench bench;
    REQUIRE(bench.Start());
    ShellMajorTabs tabs(bench.allocator, bench.content, bench.shaper);
    REQUIRE(tabs.Initialize(bench.Factory(), {}));
    CHECK(tabs.LevelTitle() == "");
    tabs.SetLevelTitle("Arena", false);
    CHECK(tabs.LevelTitle() == "Arena");
    tabs.SetLevelTitle("Arena", true);
    CHECK(tabs.LevelTitle() == "Arena*");
    tabs.SetLevelTitle("", false);
    CHECK(tabs.LevelTitle() == "");
}

// 앞 탭의 막대만 있다.
TEST(ShellMajorTabs_SwitchTheMenuBar) {
    MajorTabsBench bench;
    REQUIRE(bench.Start());
    MenuRegistry registry(bench.allocator);
    auto owner = registry.CreateOwner("Shell");
    REQUIRE(owner);
    for (const StringView name : {ShellMainMenuName, ShellHomeMenuName}) {
        REQUIRE(registry.RegisterMenu(owner.Value(), name, {.kind = MenuKind::MenuBar}));
        REQUIRE(registry.AddEntry(owner.Value(), name, {},
                                  {.kind = MenuEntryKind::SubMenu,
                                   .name = "File",
                                   .label = Text::FromValue("File"),
                                   .subMenu = "Probe.File"}));
    }

    MajorTabsBench* const source = &bench;
    const PanelLabelFactory labels = PanelLabelFactory::CreateLambda(
        [source](const Text& text, const ui::FontStyle& style) noexcept {
            return ui::MakeStyledLabel(source->allocator, source->shaper, text, style);
        });
    ShellMenuBar levelBar(bench.allocator, registry, labels);
    ShellMenuBar homeBar(bench.allocator, registry, labels);
    ShellMajorTabs tabs(bench.allocator, bench.content, bench.shaper);
    REQUIRE(tabs.Initialize(bench.Factory(), {}));
    ui::Application window(bench.allocator);
    auto host = tabs.BuildMenuBars(window, levelBar, homeBar);
    REQUIRE(host);
    window.SetRoot(host.Value());
    CHECK(levelBar.Current() != nullptr);
    CHECK(homeBar.Current() == nullptr);

    tabs.ShowHome();
    tabs.Tick();
    CHECK(levelBar.Current() == nullptr);
    CHECK(homeBar.Current() != nullptr);
    tabs.ShowLevel();
    tabs.Tick();
    CHECK(levelBar.Current() != nullptr);
    CHECK(homeBar.Current() == nullptr);
    tabs.ReleaseMenuBars();
    window.SetRoot({});
}

// 이미 연 프로젝트를 고르면 다시 띄우지 않고 정한 동작을 부른다. 실행 파일 경로가 없어도 된다.
TEST(ShellMajorTabs_CurrentProjectReturnsToTheLevel) {
    constexpr StringView Current = "C:/Games/Arena/Arena.rocksproject";
    SystemAllocator allocator;
    EditorNotifications notifications;
    ShellProjectSwitch projects(allocator, nullptr, notifications, {}, {}, Current);
    int shown = 0;
    projects.SetCurrentProjectAction(
        Delegate<void()>::CreateLambda([&shown]() noexcept { ++shown; }));
    CHECK(!projects.CanSwitch());
    projects.SwitchTo(Current);
    CHECK(shown == 1);
    projects.SwitchTo("C:/Games/Other/Other.rocksproject");
    CHECK(shown == 1);
    projects.SetCurrentProjectAction({});
    projects.SwitchTo(Current);
    CHECK(shown == 1);
}

// 기본 배치로 되돌리면 그 영역이 든 탭을 앞으로 부른다.
TEST(ShellMajorTabs_ResetLayoutRevealsTheLevel) {
    SystemAllocator allocator;
    auto area = SharedPtr<ui::DockManager>::TryMake(allocator, allocator);
    REQUIRE(area);
    ShellLayout layout(allocator, *area.Value());
    int shown = 0;
    layout.SetAreaRevealer(Delegate<void()>::CreateLambda([&shown]() noexcept { ++shown; }));
    CHECK(!layout.Reset());
    CHECK(shown == 0);
    REQUIRE(layout.CaptureDefault());
    REQUIRE(layout.Reset());
    CHECK(shown == 1);
}

} // namespace shell_major_tabs_tests_file
