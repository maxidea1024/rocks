#include "HomeShell.h"

#include "HomeSelfTest.h"
#include "HomeView.h"
#include "../Projects/CreatedProjectPaths.h"
#include "../Projects/RecentProjects.h"
#include "../Rendering/EditorHdrOutput.h"
#include "../Shell/ProjectsWindow.h"
#include "../Shell/ShellBoot.h"
#include "../Shell/ShellExit.h"
#include "../Shell/ShellProjectSwitch.h"
#include "../Shell/ShellSelfTestProject.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/StartupProject.h>
#include <EditorFramework/Style/StrataStyle.h>

#include <Core/Build/BuildInfo.h>
#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <TextCatalog/TextService.h>
#include <Core/Time/DateTime.h>
#include <EditorShellApi/EditorShell.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Window.h>
#include <UiFramework/Application/Application.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Rendering/EngineUiImages.h>
#include <UiWindowHost/Rendering/WindowRasterImages.h>
#include <UiWindowHost/Text/FontText.h>
#include <UiWindowHost/Text/FontTextShaper.h>
#include <UiWindowHost/Services/UiAccessibilitySettings.h>
#include <UiWindowHost/Text/UiFontSettings.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

// 홈 창 복원 크기다(UE FRootWindowLocation 기본 1280×720 — 43.4.1절 2).
constexpr uint32 HomeWindowWidth = 1280;
constexpr uint32 HomeWindowHeight = 720;
// 창을 만들 때의 OS 제목이다(첫 Step이 언어로 푼 제목으로 바꾼다).
constexpr StringView HomeInitialTitle = "Rocks Strata";

constexpr TextLiteral HomeTitleText = Loc("Shell.Home.Title", "Rocks Strata {Version}");

// 홈 self-test 최근 목록이다: 없는 기술자 다음 있는 self-test 기술자(맨 앞 = 있는 것)다.
bool PrepareHomeSelfTestRecent(Allocator& allocator, RecentProjects& recent) noexcept {
    auto loaded = recent.Load(SelfTestRecentDirectory);
    if (!loaded) {
        Log::Error(LogEditorFramework, "The home self-test recent list could not be read ({Error})",
                   ErrorCodeName(loaded.Error()));
        return false;
    }

    String existing(allocator);
    String missing(allocator);
    if (!ShellProjectSwitch::MakeDescriptorPath(allocator, SelfTestProjectDirectory,
                                                SelfTestProjectName, existing) ||
        !ShellProjectSwitch::MakeDescriptorPath(allocator, SelfTestMissingProjectDirectory,
                                                SelfTestMissingProjectName, missing)) {
        Log::Error(LogEditorFramework, "The home self-test project paths could not be made");
        return false;
    }

    const DateTime now = DateTime::UtcNow();
    if (!recent.Add(missing.View(), now) || !recent.Add(existing.View(), now)) {
        Log::Error(LogEditorFramework, "The home self-test recent list could not be filled");
        return false;
    }

    return true;
}

} // namespace

int32 RunHome(const EditorShellArgs& args, ui::UiRenderer& renderer, ui::FontText& font,
              EditorNotifications& notifications) noexcept {
    Allocator& allocator = *args.allocator;
    const bool headless = args.selfTest;
    auto styles = MakeShellStyles(allocator);
    if (!styles) {
        Log::Error(LogEditorFramework, "The shell styles could not be registered ({Error})",
                   ErrorCodeName(styles.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    ui::VectorImageAtlas icons(allocator, renderer);
    if (auto registered = ui::RegisterEngineUiImages(icons); !registered) {
        Log::Error(LogEditorFramework, "Engine UI images could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // 에디터 그림이다(실패는 RegisterEngineImageDirectory가 Warning으로 남긴다 — 아이콘 없이 연다).
    (void)ui::RegisterEngineImageDirectory(icons, EditorIconDirectory);
    ui::WindowRasterImages windowIcons(allocator, ui::WindowIconPath, ui::WindowIconSizes);
    if (auto loaded = windowIcons.Load(); !loaded) {
        Log::Warning(LogEditorFramework,
                     "The window icon could not be loaded ({Error}); using the default icon",
                     ErrorCodeName(loaded.Error()));
    }

    // 최근 목록이다. 사람 실행은 사용자 파일, self-test는 self-test 프로젝트 안 시험 목록이다
    // (43.4.1절 5·8).
    RecentProjects recent(allocator);
    if (headless) {
        if (!PrepareSelfTestProject(allocator) || !PrepareHomeSelfTestRecent(allocator, recent)) {
            return ExitCode(ShellExit::ProjectOpenFailed);
        }
    } else {
        (void)LoadRecentProjects(allocator, recent);
    }

    // 만든 위치다. 사람 없는 실행은 새 프로젝트 검사가 시험 폴더를 읽는다(43.4.3절 10).
    CreatedProjectPaths created(allocator);
    if (!headless) {
        LoadCreatedProjectPaths(allocator, created);
    }

    // "Load on Startup"이다(43장 STD262). self-test는 파일에 붙지 않아 값이 메모리에만 있다.
    StartupProject startup(allocator);
    if (!headless) {
        startup.OpenUserFile();
    }

    auto shaper = SharedPtr<ui::FontTextShaper>::TryMake(allocator, allocator, font);
    if (!shaper) {
        Log::Error(LogEditorFramework, "The home text shaper could not be made ({Error})",
                   ErrorCodeName(shaper.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    const SharedPtr<ui::TextShaper> labelShaper = shaper.Value();
    // 홈은 저장 물음이 없다(exits null — 43.4.1절 5). 지금 프로젝트는 없다. self-test는 실행 파일
    // 경로를 비워 바꾸기를 끈다(시험의 열기가 프로세스를 띄우지 않는다).
    ShellProjectSwitch projectSwitch(allocator, nullptr, notifications,
                                     headless ? StringView() : args.executablePath,
                                     args.launchArguments, StringView());
    projectSwitch.SetTextContextProvider(args.textService);
    ProjectsWindow projectsWindow(allocator, labelShaper,
                                  {.recent = recent,
                                   .created = created,
                                   .projects = projectSwitch,
                                   .images = icons,
                                   .executablePath = headless ? StringView() : args.executablePath,
                                   .configuration = args.buildConfiguration,
                                   .hidden = headless});
    auto view = SharedPtr<HomeView>::TryMake(allocator, allocator, labelShaper, recent,
                                             projectSwitch, notifications, startup);
    if (!view) {
        Log::Error(LogEditorFramework, "The home view could not be made ({Error})",
                   ErrorCodeName(view.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    ProjectsWindow* browser = &projectsWindow;
    if (auto initialized =
            view.Value()->Initialize(Delegate<void(ProjectsWindowMode)>::CreateLambda(
                [browser](ProjectsWindowMode mode) noexcept {
                    if (auto opened = browser->Open(mode); !opened) {
                        Log::Warning(LogEditorFramework,
                                     "The project window could not be opened ({Error})",
                                     ErrorCodeName(opened.Error()));
                    }
                }));
        !initialized) {
        Log::Error(LogEditorFramework, "The home view could not be built ({Error})",
                   ErrorCodeName(initialized.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    ui::UiWindowSet windows(allocator, renderer, {}, icons,
                            MakeLabelFactory(allocator, labelShaper));
    windows.SetWindowsHidden(args.selfTest || args.snapshot);
    windows.SetFrameStats(args.frameStats);
    windows.SetFontText(&font);
    if (args.settings != nullptr) {
        windows.SetFontRasterPolicySource(
            Delegate<text::FontRasterPolicy()>::CreateStatic(&ui::ReadUiFontRasterPolicy));
        windows.SetHangulWrappingSource(
            Delegate<text::HangulWrapping()>::CreateStatic(&ui::ReadUiHangulWrapping));
        windows.SetAccessibilityEnabledSource(
            Delegate<bool()>::CreateStatic(&ui::ReadUiAccessibilityEnabled));
    }

    // 개발 빌드는 키 보기(Ctrl+Alt+K — Docs/Design/Localization 7.8절)를 건다(주 창과 같다).
    if constexpr (!IsReleaseBuild) {
        if (auto attached = windows.SetTextKeyViewer(labelShaper); !attached) {
            Log::Error(LogEditorFramework, "The text key viewer could not be attached ({Error})",
                       ErrorCodeName(attached.Error()));
            return ExitCode(ShellExit::WindowFailed);
        }
    }

    windows.SetTextContextProvider(args.textService);
    if (auto styled = windows.SetStyleRegistry(styles.Value().registry); !styled) {
        Log::Error(LogEditorFramework, "The shell styles could not be set ({Error})",
                   ErrorCodeName(styled.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    windows.SetAppStyle(StrataStyleName);
    windows.SetWindowImages(windowIcons.Images(), {}, {});
    // 저장소 세대가 바뀌면 타일을 다시 읽는다(Project Browser 창의 Remove from List — 43.4.1절 6).
    HomeView* home = view.Value().Get();
    windows.SetFrameUpdate(Delegate<void()>::CreateLambda([home, &windows]() noexcept {
        UpdateEditorHdrOutput(windows.Renderer());
        home->Update();
    }));

    // 제목은 "Rocks Strata {주}.{부}"다(UE HomeScreenDialogTitle).
    const EngineVersion engine = build::CurrentEngineVersion();
    StringBuilder<> version(allocator);
    (void)version.TryAppendFormat("{}.{}", engine.majorVersion, engine.minorVersion);
    const Text title = Text::Format(HomeTitleText, {{"Version", Text::FromValue(version.View())}});
    platform::WindowDesc desc;
    desc.title = HomeInitialTitle;
    desc.width = HomeWindowWidth;
    desc.height = HomeWindowHeight;
    desc.centerInWorkArea = true;
    desc.initiallyMaximized = true;
    const bool splash = args.splash != nullptr;
    desc.visible = !headless && !splash;
    desc.icons = windowIcons.Images();
    desc.frame = platform::WindowFrame::Custom;
    auto window = platform::Window::Create(allocator, desc);
    if (!window && window.Error() == ErrorCode::Unsupported) {
        desc.frame = platform::WindowFrame::System;
        window = platform::Window::Create(allocator, desc);
    }

    if (!window) {
        Log::Error(LogEditorFramework, "The home window could not be created ({Error})",
                   ErrorCodeName(window.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    auto primary = windows.Add(Move(window.Value()), view.Value(), title);
    if (!primary) {
        Log::Error(LogEditorFramework, "The home window could not be assembled ({Error})",
                   ErrorCodeName(primary.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    projectSwitch.AttachWindow(*primary.Value());
    ROCKS_ON_SCOPE_EXIT {
        projectSwitch.DetachWindow();
    };
    if (auto attached = projectsWindow.Attach(windows, *primary.Value()); !attached) {
        Log::Error(LogEditorFramework, "The Project Browser could not be attached ({Error})",
                   ErrorCodeName(attached.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    ROCKS_ON_SCOPE_EXIT {
        projectsWindow.Detach();
    };
    // 홈 창 알림 목록을 달고 셸 알림 서비스에 붙인다(Show Log 없음 — 출력 로그 패널이 없다).
    primary.Value()->App().SetNotificationList(view.Value()->Notifications());
    notifications.Attach(view.Value()->Notifications(), EditorNotifications::ShowLogAction{});
    ROCKS_ON_SCOPE_EXIT {
        notifications.Detach();
    };
    // 처음 키 초점은 타일 줄(목록이 비면 My Projects)이다(43.4.1절 7).
    if (ui::Element* focus = view.Value()->InitialFocus(); focus != nullptr) {
        if (auto focused = primary.Value()->App().SetFocus(0, *focus); !focused) {
            Log::Warning(LogEditorFramework, "The home window could not focus its tiles ({Error})",
                         ErrorCodeName(focused.Error()));
        }
    }

    if (args.selfTest) {
        return RunHomeSelfTest(allocator, windows, *primary.Value(), *view.Value(), projectsWindow,
                               recent, projectSwitch, startup);
    }

    if (auto shown = ShowFirstFrame(args, windows, *primary.Value()); !shown) {
        return ExitCode(ShellExit::LoopFailed);
    }

    // 첫 화면까지 왔다 — 지난 자동 로드가 남긴 실패 표지를 지운다(다음 시작은 다시 자동 로드한다).
    startup.FinishStartup();
    if (auto ran = windows.Run(); !ran) {
        Log::Error(LogEditorFramework, "The home loop stopped ({Error})",
                   ErrorCodeName(ran.Error()));
        return ExitCode(ShellExit::LoopFailed);
    }

    return ExitCode(ShellExit::Success);
}

} // namespace rocks::editor
