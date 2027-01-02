#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureGraphExportDialog.h"

#include "EditorTextureGraphLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <ToolElements/Dialogs/CustomDialogButton.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

using texturegraph::TextureGraphOutput;
using texturegraph::TextureOutputKind;

constexpr int32 ExportButton = 0;
constexpr float ExportRowGap = 6.0f;

constexpr TextLiteral ExportDialogTitle =
    Loc("TextureGraph.Editor.ExportDialog.Title", "Export Textures");
constexpr TextLiteral ExportDialogText =
    Loc("TextureGraph.Editor.ExportDialog.Text",
        "Choose the outputs to export. The textures are placed next to the graph.");
constexpr TextLiteral ExportDialogExport = Loc("TextureGraph.Editor.ExportDialog.Export", "Export");
constexpr TextLiteral ExportDialogRow =
    Loc("TextureGraph.Editor.ExportDialog.Row", "{Name} ({Width} x {Height}, {Kind})");
constexpr TextLiteral ColorKindText = Loc("TextureGraph.Editor.Kind.Color", "Color");
constexpr TextLiteral MaskKindText = Loc("TextureGraph.Editor.Kind.Mask", "Mask");
constexpr TextLiteral NormalKindText = Loc("TextureGraph.Editor.Kind.NormalMap", "Normal Map");
constexpr TextLiteral GrayscaleKindText = Loc("TextureGraph.Editor.Kind.Grayscale", "Grayscale");
constexpr TextLiteral HdrKindText = Loc("TextureGraph.Editor.Kind.Hdr", "HDR");

TextLiteral KindTextOf(TextureOutputKind kind) noexcept {
    switch (kind) {
    case TextureOutputKind::Mask:
        return MaskKindText;
    case TextureOutputKind::NormalMap:
        return NormalKindText;
    case TextureOutputKind::Grayscale:
        return GrayscaleKindText;
    case TextureOutputKind::Hdr:
        return HdrKindText;
    case TextureOutputKind::Color:
        break;
    }

    return ColorKindText;
}

} // namespace

TextureGraphExportDialog::TextureGraphExportDialog(Allocator& allocator,
                                                   SharedPtr<ui::TextShaper> shaper) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), rows_(allocator) {
}

Result<SharedPtr<ui::CheckBox>> TextureGraphExportDialog::MakeRow(const TextureGraphOutput& output,
                                                                  bool checked) noexcept {
    using Made = Result<SharedPtr<ui::CheckBox>>;
    const Text text = Text::Format(ExportDialogRow, {{"Name", Text::FromValue(output.name.View())},
                                                     {"Width", static_cast<uint64>(output.width)},
                                                     {"Height", static_cast<uint64>(output.height)},
                                                     {"Kind", KindTextOf(output.kind)}});
    auto label = ui::MakePlainLabel(allocator_, shaper_, text, ui::NormalFontSize);
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    if (!label || !check) {
        return Made::Failure(!label ? label.Error() : check.Error());
    }

    if (auto added = check.Value()->AddLabel(label.Value()); !added) {
        return Made::Failure(added.Error());
    }

    if (auto set =
            check.Value()->SetState(checked ? ui::CheckState::Checked : ui::CheckState::Unchecked);
        !set) {
        return Made::Failure(set.Error());
    }

    check.Value()->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
        [weak = WeakFromThis()](ui::CheckState) noexcept {
            if (const SharedPtr<TextureGraphExportDialog> self = weak.Lock()) {
                self->UpdateButton();
            }
        }));
    return check;
}

Result<SharedPtr<ui::Element>>
TextureGraphExportDialog::MakeContent(Span<const TextureGraphOutput> outputs,
                                      Span<const Guid> skipped) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    rows_.Clear();
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto label =
        ui::MakePlainLabel(allocator_, shaper_, Text(ExportDialogText), ui::NormalFontSize);
    if (!column || !label) {
        return Made::Failure(!column ? column.Error() : label.Error());
    }

    if (auto added = column.Value()->TryAddSlot(label.Value(), {.after = ExportRowGap}); !added) {
        return Made::Failure(added.Error());
    }

    for (const TextureGraphOutput& output : outputs) {
        bool checked = true;
        for (const Guid node : skipped) {
            checked = checked && node != output.node;
        }

        auto check = MakeRow(output, checked);
        if (!check) {
            return Made::Failure(check.Error());
        }

        Result<void> added = column.Value()->TryAddSlot(check.Value(), {.before = ExportRowGap});
        if (added) {
            added = rows_.TryPushBack({.node = output.node, .check = check.Value()});
        }

        if (!added) {
            return Made::Failure(added.Error());
        }
    }

    return Made::Success(SharedPtr<ui::Element>(column.Value()));
}

Result<void> TextureGraphExportDialog::Open(const ui::Element& from,
                                            Span<const TextureGraphOutput> outputs,
                                            Span<const Guid> skipped, Chosen&& chosen) noexcept {
    if (outputs.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto content = MakeContent(outputs, skipped);
    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, shaper_);
    if (!content || !dialog) {
        return Result<void>::Failure(!content ? content.Error() : dialog.Error());
    }

    ui::CustomDialogButton buttons[] = {
        {.text = Text(ExportDialogExport),
         .role = ui::CustomDialogButtonRole::Confirm,
         .primary = true},
        {.text = Text(ui::CommonText::Cancel), .role = ui::CustomDialogButtonRole::Cancel}};
    if (auto made = dialog.Value()->Initialize({.title = Text(ExportDialogTitle),
                                                .content = content.Value(),
                                                .buttons = buttons,
                                                .uniformButtons = true});
        !made) {
        return made;
    }

    dialog_ = Move(dialog.Value());
    chosen_ = Move(chosen);
    UpdateButton();
    // 창이 열린 동안 이 객체가 산다.
    auto shown = dialog_->Show(
        from, ui::CustomDialog::ClosedCallback::CreateLambda(
                  [self = SharedFromThis()](int32 pressed) noexcept { self->Closed(pressed); }));
    if (!shown) {
        chosen_ = {};
    }

    return shown;
}

void TextureGraphExportDialog::Close() noexcept {
    chosen_ = {};
    if (dialog_ && dialog_->IsOpen()) {
        (void)dialog_->Close();
    }
}

ui::CheckBox* TextureGraphExportDialog::RowAt(usize at) const noexcept {
    return at < rows_.Size() ? rows_[at].check.Get() : nullptr;
}

void TextureGraphExportDialog::UpdateButton() noexcept {
    bool any = false;
    for (const Row& row : rows_) {
        any = any || row.check->GetState() == ui::CheckState::Checked;
    }

    if (auto set = dialog_->SetButtonEnabled(ExportButton, any); !set) {
        Log::Warning(LogEditorTextureGraph, "The export button could not be changed ({Error})",
                     ErrorCodeName(set.Error()));
    }
}

void TextureGraphExportDialog::Closed(int32 pressed) noexcept {
    const Chosen chosen = Move(chosen_);
    if (pressed != ExportButton || !chosen.IsBound()) {
        return;
    }

    Array<Guid> skipped(allocator_);
    for (const Row& row : rows_) {
        if (row.check->GetState() == ui::CheckState::Checked) {
            continue;
        }

        if (auto added = skipped.TryPushBack(row.node); !added) {
            Log::Error(LogEditorTextureGraph, "The textures could not be exported ({Error})",
                       ErrorCodeName(added.Error()));
            return;
        }
    }

    chosen.Execute(skipped.View());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
