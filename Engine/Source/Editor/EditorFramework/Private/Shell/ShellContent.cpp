#include "ShellContent.h"

#include "ShellContentMargins.h"
#include "ShellOutputLogPreferences.h"
#include "ShellStatusBar.h"
#include "ToolPartsGallery.h"
#include "../Console/ConsoleExecutorCombo.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <EditorFramework/Style/StrataStyle.h>

#include <ConsoleUi/ConsoleSession.h>
#include <ConsoleUi/OutputLog.h>
#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Drawers/DrawerStyle.h>
#include <UiCore/Brush.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/OutputLogStyle.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Notifications/NotificationList.h>

namespace rocks::editor {

namespace {

// 루트 Overlay 층이다(셸 내용 위에 알림 목록 — 27장 STD92).
constexpr int32 ShellContentLayer = 0;
constexpr int32 ShellNotificationLayer = 1;
// 독 영역 칸 Overlay 층이다(독 영역 위에 서랍 몸체 — 20.10절 STD158).
constexpr int32 ShellAreaLayer = ShellDrawerCellContentLayer;
constexpr int32 ShellDrawerLayer = ShellDrawerCellDrawerLayer;
// 빈 패널 안내다.
constexpr TextLiteral OutputLogNameText = Loc("Shell.Panel.OutputLog.Name", "Output Log");
constexpr TextLiteral OutputLogUnavailableText =
    Loc("Shell.Panel.OutputLog.Unavailable", "Log output is not available in this run.");
constexpr TextLiteral ToolPartsNameText = Loc("Shell.Panel.ToolParts.Name", "Tool Parts");
constexpr TextLiteral ToolPartsHintText =
    Loc("Shell.Panel.ToolParts.Hint", "The tool parts gallery will appear here.");
constexpr TextLiteral ToolPartsPageFailedText =
    Loc("Shell.Panel.ToolParts.PageFailed", "The page could not be built.");

// content를 여백 Frame에 담는다.
Result<SharedPtr<ui::Frame>> MakeFrame(Allocator& allocator, SharedPtr<ui::Element> content,
                                       const ui::Brush& brush, Vec4 padding) noexcept {
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!frame) {
        return frame;
    }

    if (auto built = frame.Value()->Construct(
            {.content = Move(content), .brush = brush, .padding = padding});
        !built) {
        return Result<SharedPtr<ui::Frame>>::Failure(built.Error());
    }

    return frame;
}

// text 레이블을 만들어 여백 Frame에 담는다.
Result<SharedPtr<ui::Frame>> MakeFramedLabel(Allocator& allocator,
                                             const PanelLabelFactory& makeLabel, const Text& text,
                                             const ui::Brush& brush, Vec4 padding) noexcept {
    auto label = makeLabel.Execute(text, ui::FontStyle{});
    if (!label) {
        return Result<SharedPtr<ui::Frame>>::Failure(label.Error());
    }

    return MakeFrame(allocator, label.Value(), brush, padding);
}

ui::Brush NoBrush() noexcept {
    ui::Brush none;
    none.mode = ui::BrushMode::None;
    return none;
}

// 빈 패널 내용을 만드는 함수다(안내 글자 하나 — 레이블에 묶인다).
PanelContentFactory HintPanel(const PanelLabelFactory& makeLabel, TextLiteral hint,
                              Vec4 padding) noexcept {
    const PanelLabelFactory* labels = &makeLabel;
    return PanelContentFactory::CreateLambda(
        [labels, hint,
         padding](const PanelContext& context) noexcept -> Result<SharedPtr<ui::Element>> {
            auto frame = MakeFramedLabel(context.allocator, *labels, hint, NoBrush(), padding);
            if (!frame) {
                return Result<SharedPtr<ui::Element>>::Failure(frame.Error());
            }

            return Result<SharedPtr<ui::Element>>::Success(frame.Value());
        });
}

// 콘솔 입력은 첫 사용자의 초점만 옮긴다.
constexpr uint32 ConsoleUser = 0;

// Cmd를 고르면 그 탭의 입력 상자로 간다.
void FocusLogInput(const ui::OutputLog& log) noexcept {
    ui::Application* app = ui::Application::Find(log);
    if (app == nullptr || log.Input() == nullptr) {
        return;
    }

    if (auto focused = app->SetFocus(ConsoleUser, log.Input()->Box()->Editor()); !focused) {
        Log::Warning(LogEditorFramework,
                     "The console input could not take keyboard focus ({Error})",
                     ErrorCodeName(focused.Error()));
    }
}

// Output Log 패널 내용을 만드는 함수다(21.3절 3): 고리를 읽는 OutputLog다. 콘솔 입력 줄은 독 탭에만
// 있다(서랍은 바로 아래 상태 표시줄에 입력이 있다 — 44.4.3 2, UE MakeOutputLogDrawerWidget). 만든
// 부품은 log.view가 약하게 기억한다.
PanelContentFactory OutputLogPanel(ShellOutputLog& log) noexcept {
    ShellOutputLog* source = &log;
    return PanelContentFactory::CreateLambda(
        [source](const PanelContext& context) noexcept -> Result<SharedPtr<ui::Element>> {
            Allocator& allocator = context.allocator;
            const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                         .writeClipboardText = &platform::WriteClipboardText};
            auto view =
                SharedPtr<ui::OutputLog>::TryMake(allocator, allocator, source->shaper, clipboard);
            if (!view) {
                return Result<SharedPtr<ui::Element>>::Failure(view.Error());
            }

            ui::OutputLog::Args args{.sink = source->sink, .barEnd = context.barEnd};
            ui::ConsoleSession* console = source->console;
            if (context.panel == ShellOutputLogPanelId && console != nullptr &&
                console->IsAvailable()) {
                args.onCommand =
                    Delegate<void(StringView)>::CreateRaw(console, &ui::ConsoleSession::Execute);
                args.onSuggestions = ui::SuggestionTextBox::SuggestionFactory::CreateRaw(
                    console, &ui::ConsoleSession::Suggest);
                args.onHistory = ui::SuggestionTextBox::HistoryFactory::CreateRaw(
                    console, &ui::ConsoleSession::ListHistory);
                ui::OutputLog* const shown = view.Value().Get();
                auto executor = MakeConsoleExecutorCombo(
                    allocator, source->shaper, ui::OutputLogStyle{}.barGap,
                    Delegate<void()>::CreateLambda([shown]() noexcept { FocusLogInput(*shown); }));
                if (!executor) {
                    return Result<SharedPtr<ui::Element>>::Failure(executor.Error());
                }

                args.commandStart = executor.Value();
            }

            if (source->menus != nullptr) {
                args.fillRowMenu =
                    Delegate<Result<void>(ui::MenuBuilder&, ui::OutputLog&)>::CreateLambda(
                        [menus = source->menus](ui::MenuBuilder& menu,
                                                ui::OutputLog& shown) noexcept {
                            MenuFillContext fill;
                            Result<void> filled = fill.Add(shown);
                            return filled ? menus->Fill(ShellOutputLogContextMenuName, menu, fill)
                                          : Move(filled);
                        });
            }

            if (ShellOutputLogPreferences* preferences = source->preferences) {
                args.fillSettingsMenu =
                    Delegate<Result<void>(ui::MenuBuilder&, ui::OutputLog&)>::CreateRaw(
                        preferences, &ShellOutputLogPreferences::FillMenu);
                args.onFiltersChanged = Delegate<void(ui::OutputLog&)>::CreateRaw(
                    preferences, &ShellOutputLogPreferences::SaveFilters);
                if (auto shown = preferences->Show(view.Value()); !shown) {
                    return Result<SharedPtr<ui::Element>>::Failure(shown.Error());
                }
            }

            if (auto ready = view.Value()->Initialize(Move(args)); !ready) {
                Log::Error(LogEditorFramework, "The Output Log panel could not be built ({Error})",
                           ErrorCodeName(ready.Error()));
                return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
            }

            // 독 탭 것만 기억한다(서랍 인스턴스는 기억하지 않는다 — 20.10절 STD161, self-test는
            // 탭을 본다).
            if (context.panel == ShellOutputLogPanelId) {
                source->view = WeakPtr<ui::OutputLog>(view.Value());
            }

            return Result<SharedPtr<ui::Element>>::Success(view.Value());
        });
}

// Tool Parts 패널 내용을 만드는 함수다(29장 ST6e1): 기능 모듈 갤러리 쪽을 고르는 ToolPartsGallery.
// 안내 글은 이 파일의 Loc 상수다.
PanelContentFactory ToolPartsPanel(ShellExtensions& extensions, const PanelLabelFactory& makeLabel,
                                   Vec4 padding) noexcept {
    ShellExtensions* source = &extensions;
    const PanelLabelFactory* labels = &makeLabel;
    return PanelContentFactory::CreateLambda(
        [source, labels,
         padding](const PanelContext& context) noexcept -> Result<SharedPtr<ui::Element>> {
            auto gallery = SharedPtr<ToolPartsGallery>::TryMake(
                context.allocator, context.allocator, *source, context, *labels, padding,
                ToolPartsHintText, ToolPartsPageFailedText);
            if (!gallery) {
                return Result<SharedPtr<ui::Element>>::Failure(gallery.Error());
            }

            if (auto ready = gallery.Value()->Initialize(); !ready) {
                Log::Error(LogEditorFramework, "The Tool Parts panel could not be built ({Error})",
                           ErrorCodeName(ready.Error()));
                return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
            }

            return Result<SharedPtr<ui::Element>>::Success(gallery.Value());
        });
}

} // namespace

Result<ShellContent> BuildShellContent(Allocator& allocator, const PanelLabelFactory& makeLabel,
                                       const ShellResources& resources,
                                       SharedPtr<ui::TextShaper> shaper) noexcept {
    ShellContent content;
    auto area = SharedPtr<ui::DockManager>::TryMake(allocator, allocator);
    if (!area) {
        return Result<ShellContent>::Failure(area.Error());
    }

    // 탭 오른쪽 클릭 메뉴·사이드바 단추·닫기 툴팁의 글자다(없으면 그 셋이 모두 꺼진다).
    area.Value()->SetTextShaper(shaper);

    // 진행 창 모양이다(28장 STD102).
    auto windowBackground =
        FindShellStyle<ui::StyleBrush>(resources, StrataStyleKeys::ProgressWindowBackground);
    auto windowWidth = FindShellStyle<float>(resources, StrataStyleKeys::ProgressWindowWidth);
    auto windowPadding = FindShellStyle<Vec4>(resources, StrataStyleKeys::ProgressWindowPadding);
    auto windowMainBar =
        FindShellStyle<float>(resources, StrataStyleKeys::ProgressWindowMainBarHeight);
    auto windowSecondaryBar =
        FindShellStyle<float>(resources, StrataStyleKeys::ProgressWindowSecondaryBarHeight);
    if (!windowBackground || !windowWidth || !windowPadding || !windowMainBar ||
        !windowSecondaryBar) {
        return Result<ShellContent>::Failure(ErrorCode::NotFound);
    }

    content.progressWindowStyle =
        ProgressWindowStyle{.background = windowBackground.Value(),
                            .padding = windowPadding.Value(),
                            .width = windowWidth.Value(),
                            .mainBarHeight = windowMainBar.Value(),
                            .secondaryBarHeight = windowSecondaryBar.Value()};
    // 상태 표시줄 한 줄이다(왼쪽 서랍 단추 줄 — 서랍 몸체는 아래 독 영역 칸 위에 겹친다).
    auto drawerStyle = MakeShellDrawerStyle(resources);
    if (!drawerStyle) {
        return Result<ShellContent>::Failure(drawerStyle.Error());
    }

    auto drawers =
        SharedPtr<ui::DrawerBar>::TryMake(allocator, allocator, shaper, drawerStyle.Value());
    if (!drawers) {
        return Result<ShellContent>::Failure(drawers.Error());
    }

    auto status = BuildShellStatusBar(allocator, makeLabel, resources, shaper, drawers.Value());
    if (!status) {
        return Result<ShellContent>::Failure(status.Error());
    }

    content.statusText = status.Value().statusText;
    content.statusToolBar = status.Value().toolBar;
    content.progress = status.Value().progress;
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator, allocator);
    if (!stack) {
        return Result<ShellContent>::Failure(stack.Error());
    }

    // 독 영역 칸은 독 영역 위에 서랍 층을 겹친다(서랍 아래 끝 = 상태 표시줄 위 끝 — STD158).
    auto areaLayer = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    // 독 영역 위 주 툴바 줄 자리다(20.11절 STD164 — UE 툴바는 탭이 아닌 고정 줄).
    auto toolBar = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    // 옆 칸은 독 영역만 나눈다. 서랍은 옆 칸까지 덮는다(20.13절 1).
    auto side = SharedPtr<ui::SideDrawerArea>::TryMake(allocator, allocator);
    if (!areaLayer || !toolBar || !side) {
        return Result<ShellContent>::Failure(!areaLayer ? areaLayer.Error()
                                             : !toolBar ? toolBar.Error()
                                                        : side.Error());
    }

    auto added = stack.Value()->TryAddSlot(toolBar.Value(), ui::Auto);
    if (added) {
        auto placed = PlaceShellContent(allocator, area.Value(), side.Value());
        added = placed ? areaLayer.Value()->TryAddSlot(placed.Value(), ShellAreaLayer)
                       : Result<void>::Failure(placed.Error());
    }

    if (added) {
        added = drawers.Value()->Attach(areaLayer.Value(), ShellDrawerLayer);
    }

    if (added) {
        added = stack.Value()->TryAddSlot(areaLayer.Value(), ui::Fill(1));
    }

    if (added) {
        added = stack.Value()->TryAddSlot(status.Value().root, ui::Auto);
    }

    if (!added) {
        return Result<ShellContent>::Failure(added.Error());
    }

    // 알림 목록은 맨 위에 겹친다(27장 STD92 — 목록도 여백 틀도 입력을 받지 않는다). 알림이 상태
    // 표시줄을 덮지 않게 그 높이만큼 올린다(UE FRegionalNotificationList::Arrange —
    // StatusBar.Height).
    auto statusHeight = FindShellStyle<float>(resources, StrataStyleKeys::StatusBarHeight);
    if (!statusHeight) {
        return Result<ShellContent>::Failure(statusHeight.Error());
    }

    const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                 .writeClipboardText = &platform::WriteClipboardText};
    auto notifications =
        SharedPtr<ui::NotificationList>::TryMake(allocator, allocator, Move(shaper), clipboard);
    auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    if (!notifications || !overlay) {
        return Result<ShellContent>::Failure(!notifications ? notifications.Error()
                                                            : overlay.Error());
    }

    auto notificationArea = MakeFrame(allocator, notifications.Value(), NoBrush(),
                                      Vec4{0.0f, 0.0f, 0.0f, statusHeight.Value()});
    if (!notificationArea) {
        return Result<ShellContent>::Failure(notificationArea.Error());
    }

    notificationArea.Value()->SetVisibility(ui::Visibility::SelfHitTestInvisible);
    // 제목 막대 아래 메이저 탭 줄이다(43.4.4절 — 끌기와 배치 저장이 없다).
    auto majorTabs = SharedPtr<ui::DockManager>::TryMake(
        allocator, allocator, ui::DockTabMode::Fixed, ui::DockTabLook::Major);
    if (!majorTabs) {
        return Result<ShellContent>::Failure(majorTabs.Error());
    }

    majorTabs.Value()->SetTextShaper(area.Value()->GetTextShaper());
    majorTabs.Value()->SetTabWellInset(ui::WindowLargeIconTabInset);
    added = overlay.Value()->TryAddSlot(majorTabs.Value(), ShellContentLayer);
    if (added) {
        added = overlay.Value()->TryAddSlot(notificationArea.Value(), ShellNotificationLayer);
    }

    if (!added) {
        return Result<ShellContent>::Failure(added.Error());
    }

    content.majorTabs = majorTabs.Value();
    content.level = stack.Value();
    content.toolBar = toolBar.Value();
    content.area = area.Value();
    content.drawers = drawers.Value();
    content.side = side.Value();
    content.statusBar = status.Value().root;
    content.notifications = notifications.Value();
    content.notificationArea = notificationArea.Value();
    content.notificationInset = statusHeight.Value();
    content.root = overlay.Value();
    return Result<ShellContent>::Success(Move(content));
}

Result<void> RegisterShellPanels(PanelRegistry& panels, const PanelLabelFactory& makeLabel,
                                 const ShellResources& resources, ShellOutputLog& log,
                                 ShellExtensions& extensions) noexcept {
    auto hintPadding = FindShellStyle<Vec4>(resources, StrataStyleKeys::PanelHintPadding);
    if (!hintPadding) {
        return Result<void>::Failure(hintPadding.Error());
    }

    // 고리가 없으면 안내 패널이다(STD40 — 조용히 빈 목록을 보이지 않는다).
    if (!log.sink) {
        Log::Warning(LogEditorFramework,
                     "The host gave no log ring; the Output Log panel shows a notice instead");
    }

    PanelDesc descs[] = {{.id = ShellOutputLogPanelId,
                          .displayName = OutputLogNameText,
                          .owner = ShellModuleName,
                          .makeContent = log.sink ? OutputLogPanel(log)
                                                  : HintPanel(makeLabel, OutputLogUnavailableText,
                                                              hintPadding.Value()),
                          .icon = ui::icons::OutputLog,
                          .menu = PanelMenuPlace::Log},
                         {.id = PartsPanelId,
                          .displayName = ToolPartsNameText,
                          .owner = ShellModuleName,
                          .makeContent = ToolPartsPanel(extensions, makeLabel, hintPadding.Value()),
                          .icon = panel_icons::Parts,
                          .menu = PanelMenuPlace::Debug}};
    for (PanelDesc& desc : descs) {
        const StringView id = desc.id;
        if (auto registered = panels.Register(Move(desc)); !registered) {
            Log::Error(LogEditorFramework,
                       "Shell panel '{Panel}' could not be registered ({Error})", id,
                       ErrorCodeName(registered.Error()));
            return registered;
        }
    }

    // 기본 배치다(20.9절 STD157 — UE LevelEditor_Layout_v1.8, 20.10절 STD163 판 7): 가운데는
    // 레벨 viewport다(LevelEditor 확장이 처음 열어 독 영역을 채운다 — 37.12절 5). Output Log·Asset
    // Browser는 닫아 두고 상태 표시줄 서랍으로 연다(UE 5와 같다 — Window 메뉴로 열면 viewport 아래
    // 닫힌 자리에 열린다, 20.12절 STD168 — 자리는 이름 기준이라 viewport 등록 전에 선언한다).
    // 오른쪽 기둥(Outliner·Inspector)은 확장이 가장자리에 붙인다. Tool Parts는 개발 도구라 배치에
    // 자리가 없다(새 창). 바꾸면 ShellLayoutVersion을 올린다(STD32).
    Result<void> placed = panels.SetClosedPlace(ShellOutputLogPanelId, ShellViewportPanelId,
                                                ui::DockSide::Bottom, ShellBottomPanelShare);
    if (!placed) {
        Log::Error(LogEditorFramework, "The Output Log place could not be declared ({Error})",
                   ErrorCodeName(placed.Error()));
    }

    return placed;
}

} // namespace rocks::editor
