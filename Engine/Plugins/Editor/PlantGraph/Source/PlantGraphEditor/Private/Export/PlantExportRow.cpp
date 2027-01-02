#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantExportRow.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::plant {

namespace {

constexpr float ExportCheckWidth = 24.0f;
constexpr float ExportPathWidth = 340.0f;
constexpr float ExportContentWidth = 210.0f;
constexpr float ExportStateWidth = 100.0f;
constexpr float ExportColumnGap = 8.0f;
constexpr float ExportReasonGap = 2.0f;

constexpr TextLiteral ExportNewText = Loc("PlantGraphEditor.Export.New", "New");
constexpr TextLiteral ExportReplaceText = Loc("PlantGraphEditor.Export.Replace", "Replace");
constexpr TextLiteral ExportUnchangedText = Loc("PlantGraphEditor.Export.Unchanged", "Up to Date");
constexpr TextLiteral ExportSkippedText = Loc("PlantGraphEditor.Export.Skipped", "Skipped");
constexpr TextLiteral ExportBlockedText = Loc("PlantGraphEditor.Export.Blocked", "Blocked");
constexpr TextLiteral ExportCheckingText = Loc("PlantGraphEditor.Export.Checking", "Checking...");
constexpr TextLiteral ExportWritingText = Loc("PlantGraphEditor.Export.Writing", "Exporting...");
constexpr TextLiteral ExportWaitingText = Loc("PlantGraphEditor.Export.Waiting", "Waiting");
constexpr TextLiteral ExportWrittenText = Loc("PlantGraphEditor.Export.Written", "Exported");
constexpr TextLiteral ExportFailedText = Loc("PlantGraphEditor.Export.Failed", "Failed");
constexpr TextLiteral ExportNoPathText =
    Loc("PlantGraphEditor.Export.NoPath", "Export node without an asset path");
constexpr TextLiteral ExportEditedText =
    Loc("PlantGraphEditor.Export.Edited",
        "The mesh was saved after the last export. Its shape is replaced. Changed materials, "
        "collision, LODs and sockets are kept.");
constexpr TextLiteral ExportTexturesText =
    Loc("PlantGraphEditor.Export.Textures", "{Count} textures");
constexpr TextLiteral ExportTrianglesText =
    Loc("PlantGraphEditor.Export.Triangles", "{Triangles} triangles");
constexpr TextLiteral ExportBonesText =
    Loc("PlantGraphEditor.Export.TrianglesAndBones", "{Triangles} triangles, {Bones} bones");

Text CountText(usize count) noexcept {
    return Text::Integer(static_cast<int64>(count));
}

} // namespace

PlantExportRow::PlantExportRow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : allocator_(&allocator), shaper_(Move(shaper)) {
}

PlantExportRow::~PlantExportRow() noexcept = default;
PlantExportRow::PlantExportRow(PlantExportRow&&) noexcept = default;
PlantExportRow& PlantExportRow::operator=(PlantExportRow&&) noexcept = default;

Result<void> PlantExportRow::Build(const PlantExportItem& item, bool isWanted,
                                   Delegate<void(ui::CheckState)>&& onChanged) noexcept {
    node_ = item.node;
    isSheet_ = item.IsBarkSheet();
    isWanted_ = isWanted;
    auto root = SharedPtr<ui::VerticalStack>::TryMake(*allocator_, *allocator_);
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(*allocator_, *allocator_);
    auto check = SharedPtr<ui::CheckBox>::TryMake(*allocator_, *allocator_);
    auto place = SharedPtr<ui::SizeBox>::TryMake(*allocator_, *allocator_);
    if (!root || !line || !check || !place) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    root_ = Move(root.Value());
    check_ = Move(check.Value());
    check_->SetOnChanged(Move(onChanged));
    check_->SetEnabled(false);
    if (isSheet_) {
        // 시트는 그것을 쓰는 메시와 함께 나간다.
        check_->SetVisibility(ui::Visibility::Hidden);
    }

    Result<void> made = place.Value()->SetWidthOverride(ExportCheckWidth);
    if (made) {
        made = place.Value()->TryAddChild(SharedPtr<ui::Element>(check_));
    }

    if (made) {
        made = line.Value()->SetSpacing(ExportColumnGap);
    }

    if (made) {
        made = line.Value()->TryAddSlot(SharedPtr<ui::Element>(place.Value()), ui::Auto);
    }

    struct Column {
        SharedPtr<ui::TextLabel>& label;
        float width;
    };

    const Column columns[] = {
        {path_, ExportPathWidth}, {content_, ExportContentWidth}, {state_, ExportStateWidth}};
    for (const Column& column : columns) {
        if (made) {
            auto label = AddColumn(*line.Value(), Text::FromValue({}), column.width);
            if (label) {
                column.label = Move(label.Value());
            } else {
                made = Result<void>::Failure(label.Error());
            }
        }
    }

    if (made) {
        made = root_->TryAddSlot(SharedPtr<ui::Element>(line.Value()), ui::Auto);
    }

    if (made) {
        made = root_->SetSpacing(ExportReasonGap);
    }

    if (made) {
        made = ShowPath(item);
    }

    return made;
}

Result<SharedPtr<ui::TextLabel>> PlantExportRow::AddColumn(ui::HorizontalStack& line,
                                                           const Text& text, float width) noexcept {
    using Made = Result<SharedPtr<ui::TextLabel>>;
    auto label = ui::MakePlainLabel(*allocator_, shaper_, text, ui::NormalFontSize);
    if (!label) {
        return label;
    }

    auto place = SharedPtr<ui::SizeBox>::TryMake(*allocator_, *allocator_);
    if (!place) {
        return Made::Failure(place.Error());
    }

    auto made = ui::EnableEllipsis(*label.Value(), *allocator_, shaper_, ui::NormalFontSize);
    if (made) {
        made = place.Value()->SetWidthOverride(width);
    }

    if (made) {
        made = place.Value()->TryAddChild(SharedPtr<ui::Element>(label.Value()));
    }

    if (made) {
        made = line.TryAddSlot(SharedPtr<ui::Element>(place.Value()), ui::Auto);
    }

    return made ? Made::Success(Move(label.Value())) : Made::Failure(made.Error());
}

Result<void> PlantExportRow::ShowChecked(const PlantExportItem& item) noexcept {
    const bool isPlanned = item.state == PlantExportState::Planned;
    isUnchanged_ = item.state == PlantExportState::Unchanged;
    canChoose_ = (isPlanned || isUnchanged_) && !isSheet_;
    check_->SetEnabled(canChoose_);
    if (auto set =
            check_->SetState(canChoose_ && isPlanned && isWanted_ ? ui::CheckState::Checked
                                                                  : ui::CheckState::Unchecked);
        !set) {
        return set;
    }

    Result<void> shown = ShowPath(item);
    if (shown) {
        shown = ShowContent(item);
    }

    if (shown) {
        shown = ShowReason(item);
    }

    if (!shown) {
        return shown;
    }

    switch (item.state) {
    case PlantExportState::Planned:
        return ShowState(Text(item.mesh.IsNull() ? ExportNewText : ExportReplaceText), false);
    case PlantExportState::Unchanged:
        return ShowState(Text(ExportUnchangedText), false);
    case PlantExportState::Skipped:
        return ShowState(Text(ExportSkippedText), false);
    default:
        return ShowState(Text(ExportBlockedText), true);
    }
}

Result<void> PlantExportRow::ShowWritten(const PlantExportItem& item) noexcept {
    if (item.state == PlantExportState::NotChosen) {
        return Result<void>::Success();
    }

    Result<void> shown = ShowReason(item);
    if (!shown) {
        return shown;
    }

    switch (item.state) {
    case PlantExportState::Written:
        return ShowState(Text(ExportWrittenText), false);
    case PlantExportState::Unchanged:
        return ShowState(Text(ExportUnchangedText), false);
    case PlantExportState::Skipped:
        return ShowState(Text(ExportSkippedText), false);
    default:
        return ShowState(Text(ExportFailedText), true);
    }
}

Result<void> PlantExportRow::ShowBusy(bool isChecking) noexcept {
    return ShowState(Text(isChecking ? ExportCheckingText : ExportWritingText), false);
}

Result<void> PlantExportRow::ShowWaiting() noexcept {
    return ShowState(Text(ExportWaitingText), false);
}

void PlantExportRow::SetLocked(bool isLocked) noexcept {
    check_->SetEnabled(canChoose_ && !isLocked);
}

bool PlantExportRow::IsChosen() const noexcept {
    return canChoose_ && check_->GetState() == ui::CheckState::Checked;
}

SharedPtr<ui::Element> PlantExportRow::Root() const noexcept {
    return SharedPtr<ui::Element>(root_);
}

Result<void> PlantExportRow::ShowState(const Text& text, bool isProblem) noexcept {
    state_->SetColor(isProblem ? ui::ColorRef::FromTheme(ui::ThemeSlot::Error)
                               : ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
    return ui::BindPlainLabel(*state_, shaper_, text, ui::NormalFontSize);
}

Result<void> PlantExportRow::ShowReason(const PlantExportItem& item) noexcept {
    StringBuilder text(*allocator_);
    Result<void> written = text.TryAppend(item.problem.View());
    for (const String& warning : item.warnings) {
        if (written && !text.View().IsEmpty()) {
            written = text.TryAppend("\n");
        }

        if (written) {
            written = text.TryAppend(warning.View());
        }
    }

    if (!written) {
        return written;
    }

    const ui::ThemeSlot color =
        item.problem.IsEmpty() ? ui::ThemeSlot::Warning : ui::ThemeSlot::Error;
    if (auto shown = ShowNote(reason_, Text::FromValue(text.View()), !text.View().IsEmpty(), color);
        !shown) {
        return shown;
    }

    const bool isKept =
        item.state == PlantExportState::Planned || item.state == PlantExportState::Unchanged;
    return ShowNote(edited_, Text(ExportEditedText), item.isMeshEdited && isKept,
                    ui::ThemeSlot::Foreground);
}

Result<void> PlantExportRow::ShowNote(SharedPtr<ui::TextLabel>& label, const Text& text,
                                      bool isShown, ui::ThemeSlot color) noexcept {
    if (!isShown) {
        if (label) {
            label->SetVisibility(ui::Visibility::Collapsed);
        }

        return Result<void>::Success();
    }

    if (!label) {
        auto made = ui::MakePlainLabel(*allocator_, shaper_, text, ui::SmallFontSize);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        constexpr float NoteWidth =
            ExportPathWidth + ExportContentWidth + ExportStateWidth + ExportColumnGap * 2.0f;
        if (auto wrapped = made.Value()->SetWrapping(NoteWidth, text::TextAlignment::Left);
            !wrapped) {
            return wrapped;
        }

        if (auto added = root_->TryAddSlot(SharedPtr<ui::Element>(made.Value()),
                                           {.crossBefore = ExportCheckWidth + ExportColumnGap});
            !added) {
            return added;
        }

        label = Move(made.Value());
    } else if (auto bound = ui::BindPlainLabel(*label, shaper_, text, ui::SmallFontSize); !bound) {
        return bound;
    }

    label->SetVisibility(ui::Visibility::Visible);
    label->SetColor(ui::ColorRef::FromTheme(color));
    return Result<void>::Success();
}

Result<void> PlantExportRow::ShowContent(const PlantExportItem& item) noexcept {
    Text text = Text::FromValue({});
    if (isSheet_ && item.textures != 0) {
        text = Text::Format(Text(ExportTexturesText), {{"Count", CountText(item.textures)}});
    } else if (item.bones != 0) {
        text = Text::Format(Text(ExportBonesText), {{"Triangles", CountText(item.triangles)},
                                                    {"Bones", CountText(item.bones)}});
    } else if (item.triangles != 0) {
        text = Text::Format(Text(ExportTrianglesText), {{"Triangles", CountText(item.triangles)}});
    }

    return ui::BindPlainLabel(*content_, shaper_, text, ui::NormalFontSize);
}

Result<void> PlantExportRow::ShowPath(const PlantExportItem& item) noexcept {
    const StringView path = isSheet_ ? item.sheetPath.View() : item.meshPath.View();
    return ui::BindPlainLabel(*path_, shaper_,
                              path.IsEmpty() ? Text(ExportNoPathText) : Text::FromValue(path),
                              ui::NormalFontSize);
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
