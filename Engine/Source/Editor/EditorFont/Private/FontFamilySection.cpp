#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontFamilySection.h"

#include "CharacterRangeTile.h"
#include "FontIssueMarker.h"
#include "FontIssueNotes.h"
#include "FontScalingBox.h"
#include "TypefaceEntryTile.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/IconButton.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/Styles/StyleMetrics.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// Docs/Design/Font 17.5절.
namespace rocks::editor {

namespace {

namespace font_family_section_file {

constexpr TextLiteral DefaultTitleText = Loc("FontEditor.Family.Default", "Default Font Family");
constexpr TextLiteral DefaultToolTipText =
    Loc("FontEditor.Family.DefaultToolTip",
        "The font family that will be used as the primary font source. All sub-font families "
        "should match the size and style of this one.");
constexpr TextLiteral FallbackTitleText = Loc("FontEditor.Family.Fallback", "Fallback Font Family");
constexpr TextLiteral FallbackToolTipText =
    Loc("FontEditor.Family.FallbackToolTip",
        "The font family that will be used for characters that neither the default font family nor "
        "any sub-font family supports.");
constexpr TextLiteral SubTitleText =
    Loc("FontEditor.Family.Sub", "Sub-Font Family #{Number, number}");
constexpr TextLiteral SubToolTipText =
    Loc("FontEditor.Family.SubToolTip", "The name of this font family (click to edit)");
constexpr TextLiteral CulturesText = Loc("FontEditor.Family.Cultures", "Cultures:");
constexpr TextLiteral CulturesToolTipText =
    Loc("FontEditor.Family.CulturesToolTip",
        "An optional list of cultures that this sub-font family should be used with, separated by "
        "semicolons. Those cultures favor it and the others ignore it.");
constexpr TextLiteral OverrideText = Loc("FontEditor.Family.AddOverride", "Add Font Override");
constexpr TextLiteral OverrideToolTipText =
    Loc("FontEditor.Family.AddOverrideToolTip",
        "Overrides a font of the default font family, so that the characters of this font family "
        "use the font chosen here");
constexpr TextLiteral RemoveToolTipText =
    Loc("FontEditor.Family.RemoveToolTip", "Remove this sub-font family from the composite font");
constexpr TextLiteral AddEntryText = Loc("FontEditor.Family.AddFont", "Add Font");
constexpr TextLiteral AddEntryToolTipText =
    Loc("FontEditor.Family.AddFontToolTip", "Add a new font to this font family");
constexpr TextLiteral AddRangeText = Loc("FontEditor.Family.AddRange", "Add Character Range");
constexpr TextLiteral AddRangeToolTipText =
    Loc("FontEditor.Family.AddRangeToolTip", "Add a new character range to this sub-font family");
constexpr TextLiteral FaceErrorsText =
    Loc("FontEditor.Issues.FaceErrors", "This font face has errors. Open it to fix them.");

// "더하기" 칸의 크기다. 옆의 칸과 폭이 같다.
constexpr Vec2 AddEntryTileSize{180.0f, 120.0f};
constexpr Vec2 AddRangeTileSize{180.0f, 160.0f};
constexpr float CulturesMinWidth = 80.0f;
constexpr ui::StackSlot CenteredSlot{.alignment = ui::StackAlignment::Center};

// 칸들이 폭에 맞춰 줄을 바꾸는 상자다.
Result<SharedPtr<ui::WrapStack>> MakeTileLines(Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<ui::WrapStack>>;
    auto lines = SharedPtr<ui::WrapStack>::TryMake(allocator, allocator);
    if (!lines) {
        return lines;
    }

    const float gap = ui::DefaultStyleMetrics().spacing.medium;
    lines.Value()->SetUseAllottedSize(true);
    const auto spaced = lines.Value()->SetSpacing({gap, gap});
    return spaced ? Move(lines) : Made::Failure(spaced.Error());
}

} // namespace font_family_section_file

} // namespace

using namespace font_family_section_file;

FontFamilySection::FontFamilySection(Allocator& allocator,
                                     SharedPtr<CompositeFontPanelContext> context,
                                     FontFamilyKind kind) noexcept
    : Frame(allocator), allocator_(allocator), context_(Move(context)), family_{.kind = kind},
      shownCultures_(allocator), ranges_(allocator), entries_(allocator) {
}

Result<void> FontFamilySection::Initialize() noexcept {
    if (entryTiles_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    if (!column) {
        return Result<void>::Failure(column.Error());
    }

    auto header = BuildHeader();
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    const ui::StyleSpacing spacing = ui::DefaultStyleMetrics().spacing;
    Result<void> built = column.Value()->SetSpacing(spacing.medium);
    if (built) {
        built = column.Value()->TryAddSlot(header.Value(), ui::Auto);
    }

    if (built) {
        built = BuildTiles(*column.Value());
    }

    if (built) {
        built = SetPadding({spacing.medium, spacing.medium, spacing.medium, spacing.medium});
    }

    if (built) {
        built = SetStyleBrush(FontIssueBrush(ui::ThemeSlot::Recessed, {}));
    }

    return built ? TryAddChild(SharedPtr<ui::Element>(column.Value())) : Move(built);
}

Result<SharedPtr<ui::Element>> FontFamilySection::BuildHeader() noexcept {
    using Built = Result<SharedPtr<ui::Element>>;
    auto header =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto line = MakeTileLines(allocator_);
    if (!header || !line) {
        return Built::Failure(!header ? header.Error() : line.Error());
    }

    const ui::StyleSpacing spacing = ui::DefaultStyleMetrics().spacing;
    line.Value()->SetLineAlignment(ui::StackAlignment::Start);
    Result<void> built = line.Value()->SetSpacing({spacing.xLarge, spacing.small});
    if (built) {
        built = BuildTitle(*line.Value());
    }

    if (built && family_.kind == FontFamilyKind::Sub) {
        built = BuildCultures(*line.Value());
    }

    if (built && family_.kind != FontFamilyKind::Default) {
        built = BuildControls(*line.Value());
    }

    if (built) {
        built = header.Value()->TryAddSlot(
            SharedPtr<ui::Element>(line.Value()),
            {.rule = ui::StackSizeRule::Fill, .alignment = ui::StackAlignment::Center});
    }

    if (built && family_.kind == FontFamilyKind::Sub) {
        built = BuildRemove(*header.Value());
    }

    return built ? Built::Success(SharedPtr<ui::Element>(header.Value()))
                 : Built::Failure(built.Error());
}

Result<void> FontFamilySection::BuildTitle(ui::WrapStack& line) noexcept {
    const SharedPtr<ui::TextShaper>& shaper = context_->ui.shaper;
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto marker = SharedPtr<FontIssueMarker>::TryMake(allocator_, allocator_, shaper);
    if (!row || !marker) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Result<void> built = row.Value()->SetSpacing(ui::DefaultStyleMetrics().spacing.small);
    if (built) {
        built = row.Value()->TryAddSlot(SharedPtr<ui::Element>(marker.Value()), CenteredSlot);
    }

    if (!built) {
        return built;
    }

    SharedPtr<ui::Element> title;
    TextLiteral toolTip = SubToolTipText;
    if (family_.kind == FontFamilyKind::Sub) {
        auto name = SharedPtr<ui::InlineEditableText>::TryMake(allocator_, allocator_, shaper,
                                                               context_->ui.platform);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        FontFamilySection* self = this;
        built = name.Value()->Initialize(
            {.fontSize = context_->ui.fontSize,
             .typeface = ui::Typeface::Bold,
             .onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
                 [self](StringView text, ui::TextCommitReason) noexcept {
                     self->CommitName(text);
                 })});
        name_ = Move(name.Value());
        title = SharedPtr<ui::Element>(name_);
    } else {
        const bool isDefault = family_.kind == FontFamilyKind::Default;
        auto label = ui::MakeStyledLabel(
            allocator_, shaper, Text(isDefault ? DefaultTitleText : FallbackTitleText),
            {.typeface = ui::Typeface::Bold, .size = context_->ui.fontSize});
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        toolTip = isDefault ? DefaultToolTipText : FallbackToolTipText;
        title_ = Move(label.Value());
        title = SharedPtr<ui::Element>(title_);
    }

    if (built) {
        built = ui::SetTextToolTip(*title, allocator_, shaper, Text(toolTip));
    }

    if (built) {
        built = row.Value()->TryAddSlot(title, CenteredSlot);
    }

    if (built) {
        built = line.TryAddSlot(SharedPtr<ui::Element>(row.Value()), {.shrinksToLine = true});
    }

    marker_ = Move(marker.Value());
    return built;
}

Result<void> FontFamilySection::BuildCultures(ui::WrapStack& line) noexcept {
    const SharedPtr<ui::TextShaper>& shaper = context_->ui.shaper;
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto marker = SharedPtr<FontIssueMarker>::TryMake(allocator_, allocator_, shaper);
    auto label = ui::MakePlainLabel(allocator_, shaper, Text(CulturesText), context_->ui.fontSize);
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto box = SharedPtr<ui::EditableTextBox>::TryMake(allocator_, allocator_, shaper,
                                                       context_->ui.platform, false);
    if (!row || !marker || !label || !frame || !box) {
        return Result<void>::Failure(!label ? label.Error() : ErrorCode::OutOfMemory);
    }

    FontFamilySection* self = this;
    Result<void> built = box.Value()->Initialize({}, context_->ui.fontSize);
    if (built) {
        box.Value()->Editor().SetOnTextCommitted(
            Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
                [self](StringView text, ui::TextCommitReason) noexcept {
                    self->CommitCultures(text);
                }));
        built = ui::SetTextToolTip(*box.Value(), allocator_, shaper, Text(CulturesToolTipText));
    }

    if (built) {
        built = frame.Value()->TryAddChild(SharedPtr<ui::Element>(box.Value()));
    }

    if (built) {
        built = row.Value()->SetSpacing(ui::DefaultStyleMetrics().spacing.small);
    }

    if (built) {
        built = row.Value()->TryAddSlot(SharedPtr<ui::Element>(marker.Value()), CenteredSlot);
    }

    if (built) {
        built = row.Value()->TryAddSlot(SharedPtr<ui::Element>(label.Value()), CenteredSlot);
    }

    if (built) {
        built = row.Value()->TryAddSlot(
            SharedPtr<ui::Element>(frame.Value()),
            {.minSize = CulturesMinWidth, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = line.TryAddSlot(SharedPtr<ui::Element>(row.Value()), {.shrinksToLine = true});
    }

    if (built) {
        culturesRow_ = Move(row.Value());
        culturesMarker_ = Move(marker.Value());
        culturesFrame_ = Move(frame.Value());
        cultures_ = Move(box.Value());
    }

    return built;
}

Result<void> FontFamilySection::BuildControls(ui::WrapStack& line) noexcept {
    auto scaling = SharedPtr<FontScalingBox>::TryMake(allocator_, allocator_, context_);
    auto button = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, context_->ui.shaper);
    if (!scaling || !button) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Result<void> built = scaling.Value()->Initialize();
    if (built) {
        built = button.Value()->Initialize({.text = Text(OverrideText),
                                            .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                                this, &FontFamilySection::MakeOverrideMenu),
                                            .fontSize = context_->ui.fontSize});
    }

    if (built) {
        built = ui::SetTextToolTip(*button.Value(), allocator_, context_->ui.shaper,
                                   Text(OverrideToolTipText));
    }

    if (built) {
        built = line.TryAddSlot(SharedPtr<ui::Element>(scaling.Value()), {});
    }

    if (built) {
        built = line.TryAddSlot(SharedPtr<ui::Element>(button.Value()), {});
    }

    if (built) {
        scaling_ = Move(scaling.Value());
        override_ = Move(button.Value());
    }

    return built;
}

Result<void> FontFamilySection::BuildRemove(ui::StackPanel& header) noexcept {
    FontFamilySection* self = this;
    auto remove = ui::MakeIconButton(
        allocator_, context_->ui.shaper, ui::icons::Delete, Text(RemoveToolTipText),
        Delegate<void()>::CreateLambda([self]() noexcept {
            CompositeFontPanelContext& context = *self->context_;
            if (context.CanEdit()) {
                (void)context.Accept(context.edits->RemoveSubFamily(self->family_));
            }
        }));
    if (!remove) {
        return Result<void>::Failure(remove.Error());
    }

    if (auto added = header.TryAddSlot(SharedPtr<ui::Element>(remove.Value()), CenteredSlot);
        !added) {
        return added;
    }

    remove_ = Move(remove.Value());
    return Result<void>::Success();
}

Result<void> FontFamilySection::BuildTiles(ui::StackPanel& column) noexcept {
    // 눌러서 칸을 하나 더하는 칸이다.
    const auto makeAddTile = [this](const TextLiteral& text, const TextLiteral& toolTip, Vec2 size,
                                    Delegate<void()>&& add,
                                    SharedPtr<ui::ActionButton>& button) noexcept {
        using Made = Result<SharedPtr<ui::Element>>;
        auto tile = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
        auto card = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
        auto made =
            SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, context_->ui.shaper);
        if (!tile || !card || !made) {
            return Made::Failure(ErrorCode::OutOfMemory);
        }

        Result<void> built = made.Value()->Initialize({.text = Text(text),
                                                       .icon = ui::icons::PlusCircle,
                                                       .onClicked = Move(add),
                                                       .fontSize = context_->ui.fontSize});
        if (built) {
            built =
                ui::SetTextToolTip(*made.Value(), allocator_, context_->ui.shaper, Text(toolTip));
        }

        if (built) {
            card.Value()->SetContentAlignment(ui::StackAlignment::Center,
                                              ui::StackAlignment::Center);
            built = card.Value()->TryAddChild(SharedPtr<ui::Element>(made.Value()));
        }

        if (built) {
            built = card.Value()->SetStyleBrush(FontIssueBrush(ui::ThemeSlot::Panel, {}));
        }

        if (built) {
            built = tile.Value()->SetSizeRange(size, {size.x, NumericLimits<float>::Max()});
        }

        if (built) {
            built = tile.Value()->TryAddChild(SharedPtr<ui::Element>(card.Value()));
        }

        if (!built) {
            return Made::Failure(built.Error());
        }

        button = Move(made.Value());
        return Made::Success(SharedPtr<ui::Element>(tile.Value()));
    };

    FontFamilySection* self = this;
    if (family_.kind == FontFamilyKind::Sub) {
        auto lines = MakeTileLines(allocator_);
        auto add = makeAddTile(AddRangeText, AddRangeToolTipText, AddRangeTileSize,
                               Delegate<void()>::CreateLambda([self]() noexcept {
                                   CompositeFontPanelContext& context = *self->context_;
                                   if (context.CanEdit()) {
                                       (void)context.Accept(context.edits->AddRange(self->family_));
                                   }
                               }),
                               addRange_);
        if (!lines || !add) {
            return Result<void>::Failure(!lines ? lines.Error() : add.Error());
        }

        rangeTiles_ = Move(lines.Value());
        addRangeTile_ = Move(add.Value());
        if (auto added = rangeTiles_->TryAddSlot(addRangeTile_, {}); !added) {
            return added;
        }

        if (auto added = column.TryAddSlot(SharedPtr<ui::Element>(rangeTiles_), ui::Auto); !added) {
            return added;
        }
    }

    auto lines = MakeTileLines(allocator_);
    auto add = makeAddTile(AddEntryText, AddEntryToolTipText, AddEntryTileSize,
                           Delegate<void()>::CreateLambda([self]() noexcept { self->AddEntry(); }),
                           addEntry_);
    if (!lines || !add) {
        return Result<void>::Failure(!lines ? lines.Error() : add.Error());
    }

    entryTiles_ = Move(lines.Value());
    addEntryTile_ = Move(add.Value());
    if (auto added = entryTiles_->TryAddSlot(addEntryTile_, {}); !added) {
        return added;
    }

    return column.TryAddSlot(SharedPtr<ui::Element>(entryTiles_), ui::Auto);
}

SharedPtr<ui::Element> FontFamilySection::EntryElement(usize index) const noexcept {
    return SharedPtr<ui::Element>(entries_[index]);
}

Result<void> FontFamilySection::Sync(const FontFamilyView& family,
                                     Span<const FontIssue> issues) noexcept {
    if (!entryTiles_ || family.ref.kind != family_.kind) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!family_.IsSame(family.ref)) {
        culturesShown_ = false;
        if (name_) {
            name_->CancelEditMode();
        }
    }

    family_ = family.ref;
    Result<void> synced = SyncHeader(family, issues);
    if (synced) {
        synced = SyncRanges(family, issues);
    }

    return synced ? SyncEntries(family, issues) : Move(synced);
}

Result<void> FontFamilySection::SyncHeader(const FontFamilyView& family,
                                           Span<const FontIssue> issues) noexcept {
    const bool canEdit = context_->CanEdit();
    // 목록의 빈 자리에는 고칠 것이 없다. 지우는 단추만 있다.
    const bool isVacant = family_.kind == FontFamilyKind::Sub && family_.sub.IsNull();
    const auto show = [](ui::Element* element, bool isShown) noexcept {
        if (element != nullptr) {
            element->SetVisibility(isShown ? ui::Visibility::Visible : ui::Visibility::Collapsed);
        }
    };
    show(culturesRow_.Get(), !isVacant);
    show(scaling_.Get(), !isVacant);
    show(override_.Get(), !isVacant && canEdit);
    show(remove_.Get(), canEdit);
    Result<void> shown = marker_->Show(CollectFontIssues(issues, family_, FontIssueCell::Family));
    if (shown && name_ && !name_->IsInEditMode()) {
        name_->SetReadOnly(!canEdit || isVacant);
        String name(allocator_);
        shown = family.displayName.IsEmpty() ? WriteDefaultName(name)
                                             : name.TryAssign(family.displayName.View());
        if (shown && name.View() != name_->GetText()) {
            shown = name_->SetText(name.View());
        }
    }

    if (shown && scaling_) {
        shown = scaling_->Sync(family, CollectFontIssues(issues, family_, FontIssueCell::Scaling));
    }

    if (override_) {
        override_->SetEnabled(HasOverridableName());
    }

    if (!shown || !cultures_) {
        return shown;
    }

    String text(allocator_);
    String name(allocator_);
    for (usize index = 0; shown && index < family.cultures.Size(); ++index) {
        shown = context_->WriteName(family.cultures[index], name);
        if (shown && index != 0) {
            shown = text.TryAppend(";");
        }

        if (shown) {
            shown = text.TryAppend(name.View());
        }
    }

    const FontIssueNotes notes = CollectFontIssues(issues, family_, FontIssueCell::Cultures);
    if (shown && (!culturesShown_ || !(shownCultures_.View() == text.View()))) {
        shown = cultures_->Editor().SetText(text.View());
        culturesShown_ = static_cast<bool>(shown);
        shownCultures_ = Move(text);
    }

    cultures_->Editor().SetReadOnly(!canEdit);
    if (shown) {
        shown = culturesMarker_->Show(notes);
    }

    if (!shown) {
        return shown;
    }

    // 잘못이 없으면 칸 자신의 모양만 보인다.
    return culturesFrame_->SetStyleBrush(
        notes.IsEmpty() ? ui::StyleBrush::None() : FontIssueBrush(ui::ThemeSlot::Recessed, notes));
}

template <class Tile>
Result<void> FontFamilySection::MatchTiles(ui::WrapStack& lines,
                                           const SharedPtr<ui::Element>& addTile,
                                           Array<SharedPtr<Tile>>& tiles, usize count) noexcept {
    while (tiles.Size() > count) {
        (void)lines.RemoveChild(*tiles[tiles.Size() - 1]);
        (void)tiles.TryRemoveAt(tiles.Size() - 1);
    }

    if (tiles.Size() == count) {
        return Result<void>::Success();
    }

    // "더하기" 칸이 늘 끝에 있게 뺐다가 다시 넣는다.
    (void)lines.RemoveChild(*addTile);
    Result<void> added = Result<void>::Success();
    while (added && tiles.Size() < count) {
        auto tile = SharedPtr<Tile>::TryMake(allocator_, allocator_, context_);
        added = tile ? tile.Value()->Initialize() : Result<void>::Failure(tile.Error());
        if (added) {
            added = lines.TryAddSlot(SharedPtr<ui::Element>(tile.Value()), {});
        }

        if (added) {
            added = tiles.TryPushBack(tile.Value());
            if (!added) {
                (void)lines.RemoveChild(*tile.Value());
            }
        }
    }

    auto restored = lines.TryAddSlot(addTile, {});
    return added ? Move(restored) : Move(added);
}

Result<void> FontFamilySection::SyncRanges(const FontFamilyView& family,
                                           Span<const FontIssue> issues) noexcept {
    if (!rangeTiles_) {
        return Result<void>::Success();
    }

    const bool isVacant = family_.sub.IsNull();
    rangeTiles_->SetVisibility(isVacant ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    addRangeTile_->SetVisibility(context_->CanEdit() ? ui::Visibility::Visible
                                                     : ui::Visibility::Collapsed);
    if (auto matched = MatchTiles(*rangeTiles_, addRangeTile_, ranges_, family.ranges.Size());
        !matched) {
        return matched;
    }

    for (usize index = 0; index < ranges_.Size(); ++index) {
        const uint32 at = static_cast<uint32>(index);
        if (auto synced = ranges_[index]->Sync(
                family, at, CollectFontIssues(issues, family_, FontIssueCell::Range, at));
            !synced) {
            return synced;
        }
    }

    return Result<void>::Success();
}

Result<void> FontFamilySection::SyncEntries(const FontFamilyView& family,
                                            Span<const FontIssue> issues) noexcept {
    const bool isVacant = family_.kind == FontFamilyKind::Sub && family_.sub.IsNull();
    entryTiles_->SetVisibility(isVacant ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    addEntryTile_->SetVisibility(context_->CanEdit() ? ui::Visibility::Visible
                                                     : ui::Visibility::Collapsed);
    if (auto matched = MatchTiles(*entryTiles_, addEntryTile_, entries_, family.entries.Size());
        !matched) {
        return matched;
    }

    for (usize index = 0; index < entries_.Size(); ++index) {
        const uint32 at = static_cast<uint32>(index);
        FontIssueNotes notes = CollectFontIssues(issues, family_, FontIssueCell::Entry, at);
        const ObjectHandle face = family.entries[index].face;
        if (!face.IsNull() && context_->hasFaceErrors.IsBound() &&
            context_->hasFaceErrors.Execute(face)) {
            notes.Add(Text(FaceErrorsText), true);
        }

        if (auto synced = entries_[index]->Sync(family, at, notes); !synced) {
            return synced;
        }
    }

    return Result<void>::Success();
}

Result<void> FontFamilySection::WriteDefaultName(String& out) const noexcept {
    return ResolveDisplayText(
        Text::Format(SubTitleText,
                     {{"Number", Text::Integer(static_cast<int64>(family_.subIndex) + 1)}}),
        out);
}

bool FontFamilySection::HasOverridableName() const noexcept {
    const FontFamilyView* const own = context_->view.Find(family_);
    if (own == nullptr || !context_->CanEdit()) {
        return false;
    }

    for (const TypefaceEntryView& entry : context_->view.families[0].entries) {
        if (own->IndexOfName(entry.name) == own->entries.Size()) {
            return true;
        }
    }

    return false;
}

Result<SharedPtr<ui::Element>> FontFamilySection::MakeOverrideMenu() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    const FontFamilyView* const own = context_->view.Find(family_);
    if (own == nullptr || !HasOverridableName()) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto context =
        ui::MenuContext::ForElement(allocator_, *override_, context_->ui.shaper, *override_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), override_.Get());
    FontFamilySection* self = this;
    String shown(allocator_);
    for (const TypefaceEntryView& entry : context_->view.families[0].entries) {
        if (own->IndexOfName(entry.name) != own->entries.Size()) {
            continue;
        }

        if (auto written = context_->WriteName(entry.name, shown); !written) {
            return Made::Failure(written.Error());
        }

        const Name name = entry.name;
        menu.AddEntry(Text::FromValue(shown.View()),
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, name]() noexcept { self->AddOverride(name); })});
    }

    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Made::Failure(panel.Error());
}

void FontFamilySection::AddEntry() noexcept {
    CompositeFontPanelContext& context = *context_;
    if (!context.CanEdit()) {
        return;
    }

    const auto added = context.edits->AddEntry(family_);
    if (context.Accept(added ? Result<void>::Success() : Result<void>::Failure(added.Error()))) {
        context.renameEntry.ExecuteIfBound(family_, added.Value());
    }
}

void FontFamilySection::AddOverride(Name name) noexcept {
    CompositeFontPanelContext& context = *context_;
    if (context.CanEdit()) {
        const auto added = context.edits->AddOverride(family_, name);
        (void)context.Accept(added ? Result<void>::Success()
                                   : Result<void>::Failure(added.Error()));
    }
}

void FontFamilySection::CommitName(StringView text) noexcept {
    CompositeFontPanelContext& context = *context_;
    if (!context.CanEdit()) {
        return;
    }

    // 보이던 기본 이름을 그대로 확정하면 이름을 비운 채 둔다.
    String fallback(allocator_);
    if (!context.Accept(WriteDefaultName(fallback))) {
        return;
    }

    const bool isDefault = text.IsEmpty() || text == fallback.View();
    if (context.Accept(context.edits->SetDisplayName(family_, isDefault ? StringView{} : text))) {
        (void)context.Accept(name_->SetText(isDefault ? fallback.View() : text));
    }
}

void FontFamilySection::CommitCultures(StringView text) noexcept {
    CompositeFontPanelContext& context = *context_;
    if (context.CanEdit()) {
        // 같은 목록을 다르게 적은 글도 다음에 맞출 때 정한 모양으로 돌아온다.
        culturesShown_ = false;
        if (context.Accept(context.edits->SetCultures(family_, text))) {
            context.requestSync.ExecuteIfBound();
        }
    }
}

void FontFamilySection::BeginRenameEntry(uint32 index) noexcept {
    if (index < entries_.Size()) {
        entries_[index]->BeginRename();
    }
}

void FontFamilySection::BeginRenameFamily() noexcept {
    if (name_) {
        name_->EnterEditingMode();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
