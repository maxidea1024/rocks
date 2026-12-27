#include "NewProjectFailureDialog.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 배치 값이다(UE SOutputLogDialog — 여백 12, 단추 최소 폭은 StandardDialog 80). UE 창은 출력에
// 맞추어 작업 영역의 0.8까지 넓어진다. 여기서는 출력 칸 크기를 고정한다.
constexpr float FailurePadding = 12.0f;
constexpr Vec2 FailureOutputSize{800, 400};
constexpr float FailureMinButtonWidth = 80.0f;

constexpr TextLiteral FailureTitleText = Loc("Shell.NewProject.FailedTitle", "Create Project");
constexpr TextLiteral FailureCopyToolTipText =
    Loc("Shell.NewProject.CopyFailure", "Copy the reason and the whole output to the clipboard");

// 까닭과 출력을 모두 복사하는 단추다(UE Icons.Clipboard SimpleButton).
Result<SharedPtr<ui::Element>> MakeCopyButton(Allocator& allocator,
                                              const SharedPtr<ui::TextShaper>& shaper,
                                              StringView reason, StringView output) noexcept {
    String all(allocator);
    Result<void> built = all.TryAssign(reason);
    if (built && !output.IsEmpty()) {
        built = all.TryAppend("\n\n");
    }

    if (built) {
        built = all.TryAppend(output);
    }

    if (!built) {
        return Result<SharedPtr<ui::Element>>::Failure(built.Error());
    }

    auto message = SharedPtr<String>::TryMake(allocator, Move(all));
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!message || !button || !icon) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::OutOfMemory);
    }

    icon.Value()->SetDesiredSize(ui::icons::Icon16);
    icon.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    built = icon.Value()->SetStyleBrush(
        ui::StyleBrush::SvgForeground(ui::icons::Copy, ui::icons::Icon16));
    if (built) {
        built = button.Value()->Construct(ui::Button::Args{
            .content = icon.Value(),
            .onClicked = Delegate<void()>::CreateLambda([kept = message.Value()]() noexcept {
                if (auto copied = platform::WriteClipboardText(kept->View()); !copied) {
                    Log::Warning(LogEditorFramework,
                                 "The project tool output could not be copied ({Error})",
                                 ErrorCodeName(copied.Error()));
                }
            })});
    }

    if (built) {
        built = button.Value()->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (built) {
        built = ui::SetTextToolTip(*button.Value(), allocator, shaper, FailureCopyToolTipText);
    }

    if (!built) {
        return Result<SharedPtr<ui::Element>>::Failure(built.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(button.Value());
}

// 도구 출력 칸이다. 끝의 빈 줄은 뺀다(UE FText::TrimTrailing).
Result<SharedPtr<ui::Element>> MakeOutputBox(Allocator& allocator,
                                             const SharedPtr<ui::TextShaper>& shaper,
                                             StringView output) noexcept {
    const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                 .writeClipboardText = &platform::WriteClipboardText};
    auto text =
        SharedPtr<ui::EditableTextBox>::TryMake(allocator, allocator, shaper, clipboard, true);
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator, allocator);
    if (!text || !box) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::OutOfMemory);
    }

    while (output.EndsWith("\n")) {
        output = output.SliceBytes(0, output.ByteCount() - 1);
    }

    Result<void> built = text.Value()->Initialize(output, ui::NormalFontSize);
    if (built) {
        text.Value()->Editor().SetReadOnly(true);
        built = box.Value()->SetWidthOverride(FailureOutputSize.x);
    }

    if (built) {
        built = box.Value()->SetHeightOverride(FailureOutputSize.y);
    }

    if (built) {
        built = box.Value()->TryAddChild(text.Value());
    }

    if (!built) {
        return Result<SharedPtr<ui::Element>>::Failure(built.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(box.Value());
}

} // namespace

Result<SharedPtr<ui::CustomDialog>>
OpenNewProjectFailure(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                      const ui::Element& from, StringView reason, StringView output) noexcept {
    using Shown = Result<SharedPtr<ui::CustomDialog>>;
    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator, allocator);
    auto label = ui::MakePlainLabel(allocator, shaper, ui::BlankIfEmpty(Text::FromValue(reason)),
                                    ui::NormalFontSize);
    auto copy = MakeCopyButton(allocator, shaper, reason, output);
    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator, allocator, shaper);
    if (!column || !label || !copy || !dialog) {
        return Shown::Failure(ErrorCode::OutOfMemory);
    }

    Result<void> built =
        label.Value()->SetLayoutOptions(FailureOutputSize.x, text::TextAlignment::Left, true);
    if (built) {
        built = column.Value()->TryAddSlot(label.Value(), ui::Auto);
    }

    if (built && !output.IsEmpty()) {
        auto box = MakeOutputBox(allocator, shaper, output);
        if (!box) {
            return Shown::Failure(box.Error());
        }

        built = column.Value()->TryAddSlot(box.Value(), {.before = FailurePadding});
    }

    if (built) {
        ui::CustomDialogButton buttons[] = {{.text = ui::CommonText::Ok,
                                             .role = ui::CustomDialogButtonRole::Confirm,
                                             .primary = true}};
        built = dialog.Value()->Initialize(
            {.title = FailureTitleText,
             .content = column.Value(),
             .buttons = buttons,
             .beforeButtons = copy.Value(),
             .rootPadding = Vec4{FailurePadding, FailurePadding, FailurePadding, FailurePadding},
             .buttonAreaPadding = Vec4{0, FailurePadding, 0, 0},
             .useScrollBox = false,
             .minButtonWidth = FailureMinButtonWidth});
    }

    if (built) {
        built = dialog.Value()->Show(from, {});
    }

    if (!built) {
        return Shown::Failure(built.Error());
    }

    return dialog;
}

} // namespace rocks::editor
