#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CharacterRangeTile.h"

#include "CharacterBlockChoices.h"
#include "CharacterRangeText.h"
#include "FontIssueMarker.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <Core/Text/NumberText.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/IconButton.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/StyleMetrics.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// Docs/Design/Font 17.5절.
namespace rocks::editor {

namespace {

namespace character_range_tile_file {

constexpr TextLiteral CustomBlockText = Loc("FontEditor.Range.Custom", "Custom");
constexpr TextLiteral RemoveToolTipText =
    Loc("FontEditor.Range.RemoveToolTip", "Remove this character range from the sub-font family");
constexpr TextLiteral FirstToolTips[] = {
    Loc("FontEditor.Range.FirstCharacterToolTip",
        "The first character of this range, as the character itself.\nFor A-Z, enter A."),
    Loc("FontEditor.Range.FirstHexToolTip",
        "The first character of this range, as a hexadecimal number.\nFor A-Z, enter 0x41."),
    Loc("FontEditor.Range.FirstDecimalToolTip",
        "The first character of this range, as a decimal number.\nFor A-Z, enter 65."),
};
constexpr TextLiteral LastToolTips[] = {
    Loc("FontEditor.Range.LastCharacterToolTip",
        "The last character of this range, as the character itself.\nFor A-Z, enter Z."),
    Loc("FontEditor.Range.LastHexToolTip",
        "The last character of this range, as a hexadecimal number.\nFor A-Z, enter 0x5A."),
    Loc("FontEditor.Range.LastDecimalToolTip",
        "The last character of this range, as a decimal number.\nFor A-Z, enter 90."),
};

// 칸의 크기다(UE의 180 × 160).
constexpr Vec2 TileSize{180.0f, 160.0f};

Result<void> WriteCodePoint(uint32 codePoint, CodePointNotation notation, String& out) noexcept {
    switch (notation) {
    case CodePointNotation::Character:
        return WriteCodePointCharacter(codePoint, out);
    case CodePointNotation::Hexadecimal:
        return WriteCodePointHex(codePoint, out);
    case CodePointNotation::Decimal:
    case CodePointNotation::Count:
        break;
    }

    StringBuilder<16> text(out.GetAllocator());
    if (auto written = text.TryAppendFormat("{}", codePoint); !written) {
        return Result<void>::Failure(written.Error());
    }

    return out.TryAssign(text.View());
}

Optional<uint32> ReadCodePoint(StringView text, CodePointNotation notation) noexcept {
    switch (notation) {
    case CodePointNotation::Character:
        return ReadCodePointCharacter(text);
    case CodePointNotation::Hexadecimal:
        return ReadCodePointHex(text);
    case CodePointNotation::Decimal:
    case CodePointNotation::Count:
        break;
    }

    const auto value = TryParseUInt32(text.TrimAscii(), 10);
    return value && value.Value() <= MaxFontCodePoint ? Optional<uint32>(value.Value())
                                                      : Optional<uint32>{};
}

} // namespace character_range_tile_file

} // namespace

using namespace character_range_tile_file;

CharacterRangeTile::CharacterRangeTile(Allocator& allocator,
                                       SharedPtr<CompositeFontPanelContext> context) noexcept
    : SizeBox(allocator), allocator_(allocator), context_(Move(context)) {
}

Result<void> CharacterRangeTile::Initialize() noexcept {
    if (card_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto card = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    if (!card || !column) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const ui::StyleSpacing spacing = ui::DefaultStyleMetrics().spacing;
    Result<void> built = column.Value()->SetSpacing(spacing.small);
    if (built) {
        built = BuildBlocks(*column.Value());
    }

    if (built) {
        built = BuildBounds(*column.Value());
    }

    if (built) {
        built = BuildRemove(*column.Value());
    }

    if (built) {
        built = card.Value()->SetPadding(
            {spacing.medium, spacing.medium, spacing.medium, spacing.medium});
    }

    if (built) {
        built = card.Value()->TryAddChild(SharedPtr<ui::Element>(column.Value()));
    }

    if (built) {
        built = SetSizeRange(TileSize, {TileSize.x, NumericLimits<float>::Max()});
    }

    if (built) {
        built = TryAddChild(SharedPtr<ui::Element>(card.Value()));
    }

    if (built) {
        card_ = Move(card.Value());
    }

    return built;
}

Result<void> CharacterRangeTile::BuildBlocks(ui::StackPanel& column) noexcept {
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto marker = SharedPtr<FontIssueMarker>::TryMake(allocator_, allocator_, context_->ui.shaper);
    auto combo = SharedPtr<ui::SearchableComboBox>::TryMake(
        allocator_, allocator_, context_->ui.shaper, context_->ui.platform);
    if (!row || !marker || !combo) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    CharacterRangeTile* self = this;
    Result<void> built = combo.Value()->Construct(
        {.fontSize = context_->ui.fontSize,
         .onSelectionChanged = Delegate<void(int32, ui::SelectionCause)>::CreateLambda(
             [self](int32 index, ui::SelectionCause cause) noexcept {
                 if (cause != ui::SelectionCause::Direct) {
                     self->PickBlock(index);
                 }
             }),
         .onOpening = Delegate<void()>::CreateLambda([self]() noexcept { self->FillBlocks(); }),
         .emptyText = Text(CustomBlockText)});
    if (built) {
        built = row.Value()->SetSpacing(ui::DefaultStyleMetrics().spacing.small);
    }

    if (built) {
        built = row.Value()->TryAddSlot(SharedPtr<ui::Element>(marker.Value()),
                                        {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(SharedPtr<ui::Element>(combo.Value()), ui::Fill(1.0f));
    }

    if (built) {
        built = column.TryAddSlot(SharedPtr<ui::Element>(row.Value()), ui::Auto);
    }

    if (built) {
        marker_ = Move(marker.Value());
        blocks_ = Move(combo.Value());
    }

    return built;
}

Result<void> CharacterRangeTile::BuildBounds(ui::StackPanel& column) noexcept {
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto first = BuildBound(false);
    auto last = BuildBound(true);
    auto dash = ui::MakePlainLabel(allocator_, context_->ui.shaper, Text(Invariant("-")),
                                   context_->ui.fontSize);
    if (!row || !first || !last || !dash) {
        return Result<void>::Failure(!row     ? row.Error()
                                     : !first ? first.Error()
                                     : !last  ? last.Error()
                                              : dash.Error());
    }

    Result<void> built = row.Value()->SetSpacing(ui::DefaultStyleMetrics().spacing.small);
    if (built) {
        built = row.Value()->TryAddSlot(SharedPtr<ui::Element>(first.Value()), ui::Fill(1.0f));
    }

    if (built) {
        built = row.Value()->TryAddSlot(SharedPtr<ui::Element>(dash.Value()),
                                        {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(SharedPtr<ui::Element>(last.Value()), ui::Fill(1.0f));
    }

    return built ? column.TryAddSlot(SharedPtr<ui::Element>(row.Value()), ui::Auto) : Move(built);
}

Result<SharedPtr<ui::StackPanel>> CharacterRangeTile::BuildBound(bool isLast) noexcept {
    using Built = Result<SharedPtr<ui::StackPanel>>;
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    if (!column) {
        return column;
    }

    if (auto spaced = column.Value()->SetSpacing(ui::DefaultStyleMetrics().spacing.xxSmall);
        !spaced) {
        return Built::Failure(spaced.Error());
    }

    CharacterRangeTile* self = this;
    for (usize index = 0; index < NotationCount; ++index) {
        const CodePointNotation notation = static_cast<CodePointNotation>(index);
        auto box = SharedPtr<ui::EditableTextBox>::TryMake(
            allocator_, allocator_, context_->ui.shaper, context_->ui.platform, false);
        if (!box) {
            return Built::Failure(box.Error());
        }

        Result<void> ready = box.Value()->Initialize({}, context_->ui.fontSize);
        if (ready) {
            box.Value()->SetSelectAllTextWhenFocused(true);
            box.Value()->Editor().SetOnTextCommitted(
                Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
                    [self, isLast, notation](StringView text, ui::TextCommitReason) noexcept {
                        self->CommitBound(isLast, notation, text);
                    }));
            ready = ui::SetTextToolTip(*box.Value(), allocator_, context_->ui.shaper,
                                       Text(isLast ? LastToolTips[index] : FirstToolTips[index]));
        }

        if (ready) {
            ready = column.Value()->TryAddSlot(SharedPtr<ui::Element>(box.Value()), ui::Auto);
        }

        if (!ready) {
            return Built::Failure(ready.Error());
        }

        boxes_[isLast ? 1 : 0][index] = Move(box.Value());
    }

    return column;
}

Result<void> CharacterRangeTile::BuildRemove(ui::StackPanel& column) noexcept {
    CharacterRangeTile* self = this;
    auto remove = ui::MakeIconButton(allocator_, context_->ui.shaper, ui::icons::Delete,
                                     Text(RemoveToolTipText),
                                     Delegate<void()>::CreateLambda([self]() noexcept {
                                         CompositeFontPanelContext& context = *self->context_;
                                         if (context.CanEdit()) {
                                             (void)context.Accept(context.edits->RemoveRange(
                                                 self->family_, self->index_, self->range_));
                                         }
                                     }));
    if (!remove) {
        return Result<void>::Failure(remove.Error());
    }

    if (auto added = column.TryAddSlot(SharedPtr<ui::Element>(remove.Value()),
                                       {.rule = ui::StackSizeRule::Fill,
                                        .alignment = ui::StackAlignment::Center,
                                        .mainAlignment = ui::StackAlignment::End});
        !added) {
        return added;
    }

    remove_ = Move(remove.Value());
    return Result<void>::Success();
}

Result<void> CharacterRangeTile::Sync(const FontFamilyView& family, uint32 index,
                                      const FontIssueNotes& notes) noexcept {
    if (!card_ || index >= family.ranges.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const FontCodePointRange range = family.ranges[index];
    const bool isSame = bound_ && family_.IsSame(family.ref) && index_ == index && range_ == range;
    const bool canEdit = context_->CanEdit();
    bound_ = true;
    family_ = family.ref;
    index_ = index;
    range_ = range;
    blocks_->SetEnabled(canEdit);
    remove_->SetVisibility(canEdit ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    for (auto& bound : boxes_) {
        for (const SharedPtr<ui::EditableTextBox>& box : bound) {
            box->Editor().SetReadOnly(!canEdit);
        }
    }

    Result<void> shown = isSame ? Result<void>::Success() : ShowBounds();
    if (shown && !isSame) {
        shown = ShowBlock();
    }

    if (shown && hasFocus_) {
        FillBlocks();
    }

    if (shown) {
        shown = marker_->Show(notes);
    }

    return shown ? card_->SetStyleBrush(FontIssueBrush(ui::ThemeSlot::Panel, notes)) : Move(shown);
}

Result<void> CharacterRangeTile::ShowBounds() noexcept {
    String text(allocator_);
    for (usize bound = 0; bound < 2; ++bound) {
        const uint32 codePoint = bound == 0 ? range_.first : range_.last;
        for (usize index = 0; index < NotationCount; ++index) {
            if (auto written =
                    WriteCodePoint(codePoint, static_cast<CodePointNotation>(index), text);
                !written) {
                return written;
            }

            if (auto set = boxes_[bound][index]->Editor().SetText(text.View()); !set) {
                return set;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> CharacterRangeTile::ShowBlock() noexcept {
    const int32 block = context_->blocks != nullptr ? context_->blocks->IndexOf(range_) : -1;
    const StringView name =
        block >= 0 ? context_->blocks->Names()[static_cast<usize>(block)] : StringView{};
    // 구간이 수십 개일 수 있으므로 목록은 펼치거나 초점이 들어올 때 채운다.
    listsBlocks_ = false;
    Result<void> shown = blocks_->SetOptions(block >= 0 ? Span<const StringView>(&name, 1)
                                                        : Span<const StringView>{},
                                             block >= 0 ? 0 : -1);
    if (!shown) {
        return shown;
    }

    String toolTip(allocator_);
    if (auto written = WriteCharacterRangeToolTip(name, range_, toolTip); !written) {
        return written;
    }

    return ui::SetTextToolTip(*blocks_, allocator_, context_->ui.shaper,
                              Text::FromValue(toolTip.View()));
}

void CharacterRangeTile::OnFocusWithinChanged(uint32 user, bool within) noexcept {
    SizeBox::OnFocusWithinChanged(user, within);
    hasFocus_ = within;
    if (within) {
        // 알림 안에서는 트리를 바꿀 수 없다. 다음에 맞출 때 목록을 채운다.
        (void)context_->requestSync.ExecuteIfBound();
    }
}

void CharacterRangeTile::FillBlocks() noexcept {
    if (listsBlocks_ || context_->blocks == nullptr) {
        return;
    }

    const auto filled =
        blocks_->SetOptions(context_->blocks->Names(), context_->blocks->IndexOf(range_));
    listsBlocks_ = context_->Accept(filled);
}

void CharacterRangeTile::PickBlock(int32 index) noexcept {
    if (!listsBlocks_ || index < 0 || context_->blocks == nullptr) {
        return;
    }

    // 고르는 중인 콤보의 목록은 여기서 바꾸지 않고 다음에 맞출 때 바꾼다.
    bound_ = false;
    CommitRange(context_->blocks->RangeAt(static_cast<usize>(index)));
}

void CharacterRangeTile::CommitBound(bool isLast, CodePointNotation notation,
                                     StringView text) noexcept {
    FontCodePointRange range = range_;
    if (const Optional<uint32> typed = ReadCodePoint(text, notation); typed) {
        (isLast ? range.last : range.first) = *typed;
    }

    CommitRange(range);
}

void CharacterRangeTile::CommitRange(const FontCodePointRange& range) noexcept {
    CompositeFontPanelContext& context = *context_;
    if (context.edits == nullptr) {
        return;
    }

    if (context.CanEdit() && !(range == range_) &&
        context.Accept(context.edits->SetRange(family_, index_, range_, range))) {
        range_ = range;
        bound_ = false;
    }

    // 읽지 못한 글과 다르게 적은 같은 값(AC00)도 정한 모양으로 돌린다.
    (void)context.Accept(ShowBounds());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
