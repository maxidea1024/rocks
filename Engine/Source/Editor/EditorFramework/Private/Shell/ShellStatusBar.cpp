#include "ShellStatusBar.h"

#include "ProgressWindowView.h"

#include <Base/InitializerList.h>
#include <Localization/Loc.h>
#include <ToolElements/Drawers/BarSection.h>
#include <ToolElements/Drawers/DrawerBar.h>
#include <UiCore/Brush.h>
#include <UiCore/Styles/MenuStyle.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 진행 펼침 목록의 작업 사이 간격이다(UE SStatusBarProgressArea 목록 줄 사이 여백).
constexpr float StatusBarProgressListRowSpacing = 8.0f;
// 상태 표시줄 글이다.
constexpr TextLiteral StatusReadyText = Loc("Shell.Status.Ready", "Ready");

} // namespace

Result<ui::DrawerStyle> MakeShellDrawerStyle(const ShellResources& resources) noexcept {
    auto background =
        FindShellStyle<ui::StyleBrush>(resources, StrataStyleKeys::StatusBarSectionBackground);
    auto margin = FindShellStyle<Vec4>(resources, StrataStyleKeys::StatusBarSectionMargin);
    auto padding = FindShellStyle<Vec4>(resources, StrataStyleKeys::StatusBarSectionPadding);
    if (!background || !margin || !padding) {
        return Result<ui::DrawerStyle>::Failure(ErrorCode::NotFound);
    }

    ui::DrawerStyle style = ui::DefaultDrawerStyle();
    style.section = background.Value();
    style.sectionMargin = margin.Value();
    style.sectionPadding = padding.Value();
    // 서랍 단추의 옆 여백은 다른 구획과 같다(글자가 구분선에 붙지 않게 — UE는 2).
    for (Vec4* side : {&style.button.normalPadding, &style.button.pressedPadding}) {
        side->x = padding.Value().x;
        side->z = padding.Value().z;
    }

    return Result<ui::DrawerStyle>::Success(style);
}

Result<ShellStatusBar> BuildShellStatusBar(Allocator& allocator, const PanelLabelFactory& makeLabel,
                                           const ShellResources& resources,
                                           const SharedPtr<ui::TextShaper>& shaper,
                                           const SharedPtr<ui::DrawerBar>& drawers) noexcept {
    auto statusBrush =
        FindShellStyle<ui::StyleBrush>(resources, StrataStyleKeys::StatusBarBackground);
    auto height = FindShellStyle<float>(resources, StrataStyleKeys::StatusBarHeight);
    auto sectionBrush =
        FindShellStyle<ui::StyleBrush>(resources, StrataStyleKeys::StatusBarSectionBackground);
    auto sectionMargin = FindShellStyle<Vec4>(resources, StrataStyleKeys::StatusBarSectionMargin);
    auto sectionPadding = FindShellStyle<Vec4>(resources, StrataStyleKeys::StatusBarSectionPadding);
    auto progressWidth = FindShellStyle<float>(resources, StrataStyleKeys::StatusBarProgressWidth);
    auto progressBarHeight =
        FindShellStyle<float>(resources, StrataStyleKeys::StatusBarProgressBarHeight);
    auto progressSpacing =
        FindShellStyle<float>(resources, StrataStyleKeys::StatusBarProgressSpacing);
    // 펼침 목록은 메뉴 패널 모양을 따른다(UE 진행 펼침 목록도 메뉴 바탕 — 28.5절 4).
    auto menuStyle = FindShellStyle<ui::MenuStyle>(resources, ui::MenuStyleName);
    if (!statusBrush || !height || !sectionBrush || !sectionMargin || !sectionPadding ||
        !progressWidth || !progressBarHeight || !progressSpacing || !menuStyle) {
        return Result<ShellStatusBar>::Failure(ErrorCode::NotFound);
    }

    // 왼쪽 상태 글, 오른쪽 진행 영역이다(28장 STD100 — 보일 작업이 없으면 접힌다).
    auto statusLabel = makeLabel.Execute(StatusReadyText, ui::FontStyle{});
    if (!statusLabel) {
        return Result<ShellStatusBar>::Failure(statusLabel.Error());
    }

    auto progress = SharedPtr<StatusBarProgressArea>::TryMake(allocator, allocator, shaper);
    if (!progress) {
        return Result<ShellStatusBar>::Failure(progress.Error());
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
        return Result<ShellStatusBar>::Failure(built.Error());
    }

    auto statusRow = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto toolBar = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto heightBox = SharedPtr<ui::SizeBox>::TryMake(allocator, allocator);
    if (!statusRow || !toolBar || !frame || !heightBox) {
        return Result<ShellStatusBar>::Failure(!statusRow   ? statusRow.Error()
                                               : !toolBar   ? toolBar.Error()
                                               : !heightBox ? heightBox.Error()
                                                            : frame.Error());
    }

    // 부품마다 구획으로 두른다: 왼쪽 서랍 단추 줄(칸마다 자기 구획 — UE 상태 표시줄 Content Drawer·
    // Output Log), 상태 글, 도구 막대, 오른쪽 진행 영역이다.
    const auto addSection = [&](const SharedPtr<ui::Element>& content, Vec4 padding,
                                ui::StackAlignment alignment,
                                const ui::StackSlot& slot) noexcept -> Result<void> {
        auto section = SharedPtr<ui::BarSection>::TryMake(allocator, allocator);
        if (!section) {
            return Result<void>::Failure(section.Error());
        }

        if (auto ready = section.Value()->Initialize({.content = content,
                                                      .background = sectionBrush.Value(),
                                                      .margin = sectionMargin.Value(),
                                                      .padding = padding,
                                                      .verticalAlignment = alignment});
            !ready) {
            return ready;
        }

        return statusRow.Value()->TryAddSlot(section.Value(), slot);
    };
    Result<void> rowAdded = Result<void>::Success();
    if (drawers) {
        rowAdded = statusRow.Value()->TryAddSlot(drawers, ui::Auto);
    }

    if (rowAdded) {
        rowAdded = addSection(statusLabel.Value(), sectionPadding.Value(),
                              ui::StackAlignment::Center, ui::Fill(1));
    }

    if (rowAdded) {
        rowAdded = addSection(toolBar.Value(), {}, ui::StackAlignment::Center, ui::Auto);
    }

    if (rowAdded) {
        rowAdded = addSection(progress.Value()->Root(), sectionPadding.Value(),
                              ui::StackAlignment::Center, ui::Auto);
    }

    if (rowAdded) {
        rowAdded = heightBox.Value()->SetHeightOverride(height.Value());
    }

    if (rowAdded) {
        rowAdded = heightBox.Value()->TryAddChild(statusRow.Value());
    }

    if (!rowAdded) {
        return Result<ShellStatusBar>::Failure(rowAdded.Error());
    }

    ui::Brush none;
    none.mode = ui::BrushMode::None;
    if (auto built = frame.Value()->Construct({.content = heightBox.Value(), .brush = none});
        !built) {
        return Result<ShellStatusBar>::Failure(built.Error());
    }

    // 테마를 따르는 바탕이다(테마가 바뀌면 다시 풀린다).
    if (auto styled = frame.Value()->SetStyleBrush(statusBrush.Value()); !styled) {
        return Result<ShellStatusBar>::Failure(styled.Error());
    }

    return Result<ShellStatusBar>::Success({.root = Move(frame.Value()),
                                            .statusText = Move(statusLabel.Value()),
                                            .toolBar = Move(toolBar.Value()),
                                            .progress = Move(progress.Value())});
}

} // namespace rocks::editor
