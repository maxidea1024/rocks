#include "ShellContent.h"

#include "ToolPartsGallery.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Style/StrataStyle.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Logs/OutputLog.h>
#include <UiCore/Brush.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/MenuStyle.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Notifications/NotificationList.h>

namespace rocks::editor {

namespace {

// 루트 Overlay 층이다(셸 내용 위에 알림 목록 — 27장 STD92).
constexpr int32 ShellContentLayer = 0;
constexpr int32 ShellNotificationLayer = 1;
// 기본 배치에서 아래 Output Log가 차지하는 높이 비율이다.
constexpr float ShellLogPanelShare = 0.3f;
// 진행 펼침 목록의 작업 사이 간격이다(UE SStatusBarProgressArea 목록 줄 사이 여백).
constexpr float StatusBarProgressListRowSpacing = 8.0f;

// 상태 표시줄 글과 빈 패널 안내다.
constexpr TextLiteral StatusReadyText = Loc("Shell.Status.Ready", "Ready");
constexpr TextLiteral OutputLogNameText = Loc("Shell.Panel.OutputLog.Name", "Output Log");
constexpr TextLiteral OutputLogUnavailableText =
    Loc("Shell.Panel.OutputLog.Unavailable", "Log output is not available in this run.");
// 레벨 뷰포트 자리다(20.9절 STD157 — UE 탭 이름 "Viewport 1", 장면 그리기는 ST9b).
constexpr TextLiteral ViewportNameText = Loc("Shell.Panel.Viewport.Name", "Viewport 1");
constexpr TextLiteral ViewportHintText =
    Loc("Shell.Panel.Viewport.Hint", "The level viewport will appear here.");
constexpr TextLiteral ToolPartsNameText = Loc("Shell.Panel.ToolParts.Name", "Tool Parts");
constexpr TextLiteral ToolPartsHintText =
    Loc("Shell.Panel.ToolParts.Hint", "The tool parts gallery will appear here.");
constexpr TextLiteral ToolPartsPageFailedText =
    Loc("Shell.Panel.ToolParts.PageFailed", "The page could not be built.");

// StrataStyle 값을 찾는다(부모 EditorStyle까지). 없으면 계약 위반이라 Error와 NotFound다.
template <typename T>
Result<T> FindShellStyle(const ShellResources& resources, StringView key) noexcept {
    const T* found = resources.styles.FindStyle<T>(resources.strata, key);
    if (!found) {
        Log::Error(LogEditorFramework, "Shell style '{Key}' is missing from {Set}", key,
                   StrataStyleName);
        return Result<T>::Failure(ErrorCode::NotFound);
    }

    return Result<T>::Success(*found);
}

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

// 레벨 뷰포트 자리 내용이다(20.9절 STD157): 안내 글자를 가운데에 둔다(ST9b가 장면 그리기로
// 바꾼다).
PanelContentFactory ViewportPanel(const PanelLabelFactory& makeLabel, Vec4 padding) noexcept {
    const PanelLabelFactory* labels = &makeLabel;
    return PanelContentFactory::CreateLambda(
        [labels, padding](const PanelContext& context) noexcept -> Result<SharedPtr<ui::Element>> {
            auto frame =
                MakeFramedLabel(context.allocator, *labels, ViewportHintText, NoBrush(), padding);
            if (!frame) {
                return Result<SharedPtr<ui::Element>>::Failure(frame.Error());
            }

            frame.Value()->SetContentAlignment(ui::StackAlignment::Center,
                                               ui::StackAlignment::Center);
            return Result<SharedPtr<ui::Element>>::Success(frame.Value());
        });
}

// Output Log 패널 내용을 만드는 함수다(21.3절 3): 고리를 읽는 OutputLog(콘솔 입력 없음 — STD39).
// 만든 부품은 log.view가 약하게 기억한다.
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

            if (auto ready = view.Value()->Initialize({.sink = source->sink}); !ready) {
                Log::Error(LogEditorFramework, "The Output Log panel could not be built ({Error})",
                           ErrorCodeName(ready.Error()));
                return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
            }

            source->view = WeakPtr<ui::OutputLog>(view.Value());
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

    auto statusBrush =
        FindShellStyle<ui::StyleBrush>(resources, StrataStyleKeys::StatusBarBackground);
    auto statusPadding = FindShellStyle<Vec4>(resources, StrataStyleKeys::StatusBarPadding);
    if (!statusBrush || !statusPadding) {
        return Result<ShellContent>::Failure(ErrorCode::NotFound);
    }

    auto progressWidth = FindShellStyle<float>(resources, StrataStyleKeys::StatusBarProgressWidth);
    auto progressBarHeight =
        FindShellStyle<float>(resources, StrataStyleKeys::StatusBarProgressBarHeight);
    auto progressSpacing =
        FindShellStyle<float>(resources, StrataStyleKeys::StatusBarProgressSpacing);
    if (!progressWidth || !progressBarHeight || !progressSpacing) {
        return Result<ShellContent>::Failure(ErrorCode::NotFound);
    }

    // 상태 표시줄 한 줄: 왼쪽 상태 글, 오른쪽 진행 영역(28장 STD100 — 보일 작업이 없으면 접힌다).
    auto statusLabel = makeLabel.Execute(StatusReadyText, ui::FontStyle{});
    if (!statusLabel) {
        return Result<ShellContent>::Failure(statusLabel.Error());
    }

    // 펼침 목록은 메뉴 패널 모양을 따른다(UE 진행 펼침 목록도 메뉴 바탕 — 28.5절 4).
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
    auto menuStyle = FindShellStyle<ui::MenuStyle>(resources, ui::MenuStyleName);
    if (!menuStyle) {
        return Result<ShellContent>::Failure(menuStyle.Error());
    }

    auto progress = SharedPtr<StatusBarProgressArea>::TryMake(allocator, allocator, shaper);
    if (!progress) {
        return Result<ShellContent>::Failure(progress.Error());
    }

    const StatusBarProgressListStyle listStyle{.background = menuStyle.Value().background,
                                               .padding = menuStyle.Value().panelPadding,
                                               .width = progressWidth.Value(),
                                               .barHeight = progressBarHeight.Value(),
                                               .rowSpacing = StatusBarProgressListRowSpacing};
    if (auto built = progress.Value()->Build({.width = progressWidth.Value(),
                                              .barHeight = progressBarHeight.Value(),
                                              .spacing = progressSpacing.Value()},
                                             listStyle, ProgressCancelText);
        !built) {
        return Result<ShellContent>::Failure(built.Error());
    }

    auto statusRow = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    if (!statusRow) {
        return Result<ShellContent>::Failure(statusRow.Error());
    }

    Result<void> rowAdded = statusRow.Value()->TryAddSlot(statusLabel.Value(), ui::Fill(1));
    if (rowAdded) {
        rowAdded = statusRow.Value()->TryAddSlot(progress.Value()->Root(), ui::Auto);
    }

    if (!rowAdded) {
        return Result<ShellContent>::Failure(rowAdded.Error());
    }

    auto status = MakeFrame(allocator, statusRow.Value(), NoBrush(), statusPadding.Value());
    if (!status) {
        return Result<ShellContent>::Failure(status.Error());
    }

    content.statusText = statusLabel.Value();
    content.progress = progress.Value();

    // 테마를 따르는 바탕이다(테마가 바뀌면 다시 풀린다).
    if (auto styled = status.Value()->SetStyleBrush(statusBrush.Value()); !styled) {
        return Result<ShellContent>::Failure(styled.Error());
    }

    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator, allocator);
    if (!stack) {
        return Result<ShellContent>::Failure(stack.Error());
    }

    auto added = stack.Value()->TryAddSlot(area.Value(), ui::Fill(1));
    if (added) {
        added = stack.Value()->TryAddSlot(status.Value(), ui::Auto);
    }

    if (!added) {
        return Result<ShellContent>::Failure(added.Error());
    }

    // 알림 목록은 맨 위에 겹친다(27장 STD92 — 목록 자신은 입력을 받지 않는다).
    const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                 .writeClipboardText = &platform::WriteClipboardText};
    auto notifications =
        SharedPtr<ui::NotificationList>::TryMake(allocator, allocator, Move(shaper), clipboard);
    auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    if (!notifications || !overlay) {
        return Result<ShellContent>::Failure(!notifications ? notifications.Error()
                                                            : overlay.Error());
    }

    added = overlay.Value()->TryAddSlot(stack.Value(), ShellContentLayer);
    if (added) {
        added = overlay.Value()->TryAddSlot(notifications.Value(), ShellNotificationLayer);
    }

    if (!added) {
        return Result<ShellContent>::Failure(added.Error());
    }

    content.area = area.Value();
    content.statusBar = status.Value();
    content.notifications = notifications.Value();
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

    PanelDesc descs[] = {
        {.id = ViewportPanelId,
         .displayName = ViewportNameText,
         .owner = ShellModuleName,
         .makeContent = ViewportPanel(makeLabel, hintPadding.Value())},
        {.id = LogPanelId,
         .displayName = OutputLogNameText,
         .owner = ShellModuleName,
         .makeContent = log.sink
                            ? OutputLogPanel(log)
                            : HintPanel(makeLabel, OutputLogUnavailableText, hintPadding.Value())},
        {.id = PartsPanelId,
         .displayName = ToolPartsNameText,
         .owner = ShellModuleName,
         .makeContent = ToolPartsPanel(extensions, makeLabel, hintPadding.Value())}};
    for (PanelDesc& desc : descs) {
        const StringView id = desc.id;
        if (auto registered = panels.Register(Move(desc)); !registered) {
            Log::Error(LogEditorFramework,
                       "Shell panel '{Panel}' could not be registered ({Error})", id,
                       ErrorCodeName(registered.Error()));
            return registered;
        }
    }

    // 기본 배치다(20.9절 STD157 — UE LevelEditor_Layout_v1.8): 가운데 레벨 뷰포트 자리, 그 아래
    // Output Log(Asset Browser가 같은 묶음에 붙는다). 오른쪽 기둥(Outliner·Inspector)은 확장이
    // 가장자리에 붙인다. Tool Parts는 개발 도구라 닫아 둔다(Window 메뉴로 연다). 바꾸면
    // ShellLayoutVersion을 올린다(STD32).
    Result<void> placed = panels.Open(ViewportPanelId);
    if (placed) {
        placed = panels.Dock(LogPanelId, ViewportPanelId, ui::DockSide::Bottom, ShellLogPanelShare);
    }

    if (!placed) {
        Log::Error(LogEditorFramework, "The default shell panel layout could not be made ({Error})",
                   ErrorCodeName(placed.Error()));
    }

    return placed;
}

} // namespace rocks::editor
