#include "AssistantChangesCard.h"

#include "AssistantCard.h"
#include "AssistantChangesText.h"
#include "AssistantDiffView.h"
#include "AssistantStyle.h"

#include <Base/InitializerList.h>
#include <Core/Hash/TypeHash.h>
#include <Localization/Loc.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr float Side = AssistantStyle::CardPadding;
constexpr Vec4 BodyPadding{Side, 10, Side, 12};
constexpr Vec4 FootPadding{Side, 0, Side, 12};
constexpr Vec4 ClosedFootPadding{Side, 7, Side, 12};
constexpr Vec4 NamePadding{4, 2, 4, 2};
// 바뀐 필드는 Actor의 이름보다 안쪽에 둔다.
constexpr Vec4 FieldPadding{22, 0, 0, 0};
constexpr Vec4 LinePadding{4, 1, 4, 1};
constexpr float GroupGap = 9.0f;
constexpr float LineGap = 3.0f;
constexpr float NameGap = 6.0f;
constexpr float CheckWidth = 20.0f;
// Review에서는 모두 보인다.
constexpr usize MaxShownActors = 40;
constexpr usize MaxShownFields = 12;
constexpr ui::StackSlot Middle{.alignment = ui::StackAlignment::Center};

// 그 이름을 눌러 보일 Actor가 지금 레벨에 있는지다.
bool IsInLevel(const AgentChangeGroup& group) noexcept {
    if (!group.IsWhole()) {
        return true;
    }

    const AgentChangeState state = group.lines[0].state;
    const bool isUndone = state == AgentChangeState::Reversed || state == AgentChangeState::Undone;
    return group.kind == AgentLevelChangeKind::Deleted
               ? isUndone
               : !isUndone && state != AgentChangeState::RemovedLater;
}

bool RanCommand(const AgentChat& chat, uint64 turn) noexcept {
    for (const AgentChatEntry& entry : chat.Entries()) {
        if (entry.turn == turn && entry.tool && entry.tool->kind == AgentChatToolKind::Command) {
            return true;
        }
    }

    return false;
}

} // namespace

AssistantChangesCard::AssistantChangesCard(Allocator& allocator, AssistantView& view,
                                           uint64 entry) noexcept
    : AssistantBlock(allocator, view), entry_(entry), files_(allocator), choices_(allocator),
      excluded_(allocator) {
}

AssistantChangesCard::~AssistantChangesCard() noexcept = default;

Result<void> AssistantChangesCard::Build() noexcept {
    AssistantParts& parts = view_.parts;
    card_ = parts.Make<AssistantCard>(parts);
    if (card_) {
        parts.Check(card_->Build(Delegate<void()>::CreateLambda([this]() noexcept {
            view_.actions.SetFold(entry_,
                                  card_->IsOpen() ? AgentChatFold::Closed : AgentChatFold::Open);
        })));
        parts.Check(SetStyleBrush(ui::StyleBrush::None()));
        parts.Check(TryAddChild(card_));
    }

    return parts.Take();
}

Result<void> AssistantChangesCard::Refresh(const AgentChat& chat) noexcept {
    const AgentChatEntry* const entry = chat.Entry(entry_);
    if (entry == nullptr) {
        return Result<void>::Success();
    }

    AssistantParts& parts = view_.parts;
    AgentChangeSummary summary(parts.GetAllocator());
    if (!parts.Check(summary.Build(entry->edits.View()))) {
        return parts.Take();
    }

    const bool open = entry->fold == AgentChatFold::Open;
    const AgentReversalBlock block = summary.LineCount() > 0
                                         ? view_.actions.JudgeChanges(entry_, summary)
                                         : AgentReversalBlock::None;
    if (block == AgentReversalBlock::UserEditing && isBuilt_ && open == card_->IsOpen()) {
        // 끄는 동안에는 기록이 답하지 않는다. 카드를 깜박이지 않게 하고, 끝나면 다시 불린다.
        return parts.Take();
    }

    isReviewing_ = isReviewing_ && open && summary.Count(AgentChangeState::Applied) > 0;
    isWorking_ = chat.IsWorking();
    ReadFiles(chat, *entry);
    const uint64 shape = Shape(*entry, summary, block, open);
    if (isBuilt_ && shape == shape_) {
        return parts.Take();
    }

    shape_ = shape;
    choices_.Clear();
    undoSelected_ = {};
    selectedText_ = {};
    if (body_) {
        card_->Body()->RemoveSlot(*body_);
        body_ = {};
    }

    if (foot_) {
        card_->Foot()->RemoveSlot(*foot_);
        foot_ = {};
    }

    card_->SetHead(assistant_icons::Changes, AssistantStyle::Dim(),
                   ChangesTitle(summary, entry->files.Size()),
                   ChangesDetail(summary, entry->reverted));
    ShowCounts(*entry, open);
    card_->SetOpen(open);
    if (open) {
        Fill(chat, *entry, summary);
    }

    if (summary.LineCount() > 0 || AppliedFiles() > 1) {
        FillFoot(summary, block);
    }

    isBuilt_ = parts.IsGood();
    return parts.Take();
}

void AssistantChangesCard::ShowCounts(const AgentChatEntry& entry, bool open) noexcept {
    AssistantParts& parts = view_.parts;
    const SharedPtr<ui::HorizontalStack>& row = card_->HeadEnd();
    while (row->ChildCount() > 0) {
        row->RemoveSlot(*row->ChildAt(row->ChildCount() - 1));
    }

    AssistantDiffCounts total;
    Array<AssistantDiffRun> runs(parts.GetAllocator());
    for (usize index = 0; index < entry.files.Size() && !open; ++index) {
        const AgentChatFileChange& file = entry.files[index];
        runs.Clear();
        if (!parts.Check(MakeAssistantDiff(file.before.View(), file.after.View(), runs))) {
            return;
        }

        const AssistantDiffCounts counts = CountAssistantDiff(runs.View());
        total.added += counts.added;
        total.removed += counts.removed;
    }

    AddAssistantDiffCounts(parts, row, total);
    row->SetVisibility(row->ChildCount() > 0 ? ui::Visibility::HitTestInvisible
                                             : ui::Visibility::Collapsed);
}

void AssistantChangesCard::ReadFiles(const AgentChat& chat, const AgentChatEntry& entry) noexcept {
    // 레벨을 고칠 때마다 디스크를 읽지 않는다. 단추를 누를 때 파일을 다시 보므로 틀려도 안전하다.
    const uint64 seen =
        HashCombine(HashCombine(entry.revision, chat.Turns().Size()), chat.IsWorking() ? 1 : 0);
    if (files_.Size() == entry.files.Size() && filesSeen_ == seen) {
        return;
    }

    filesSeen_ = seen;
    files_.Clear();
    for (usize index = 0; index < entry.files.Size(); ++index) {
        view_.parts.Check(files_.TryPushBack(view_.actions.FileState(entry_, index)));
    }
}

usize AssistantChangesCard::AppliedFiles() const noexcept {
    usize count = 0;
    for (const AgentFileState state : files_) {
        count += state == AgentFileState::Applied ? 1 : 0;
    }

    return count;
}

uint64 AssistantChangesCard::Shape(const AgentChatEntry& entry, const AgentChangeSummary& summary,
                                   AgentReversalBlock block, bool open) const noexcept {
    uint64 shape = HashCombine(static_cast<uint64>(block),
                               (open ? 1u : 0u) | (isReviewing_ ? 2u : 0u) |
                                   (entry.reverted ? 4u : 0u) | (isWorking_ ? 8u : 0u));
    for (const AgentChangeGroup& group : summary.Groups()) {
        shape = HashCombine(shape, group.actor);
        for (const AgentChangeLine& line : group.lines) {
            shape = HashCombine(shape, static_cast<uint64>(line.state));
        }
    }

    shape = HashCombine(shape, entry.files.Size());
    for (usize index = 0; index < entry.files.Size(); ++index) {
        shape = HashCombine(shape, entry.files[index].ContentBytes());
        shape = HashCombine(shape, index < files_.Size() ? static_cast<uint64>(files_[index]) : 0);
    }

    return shape;
}

// ---- 몸 ----

void AssistantChangesCard::Fill(const AgentChat& chat, const AgentChatEntry& entry,
                                const AgentChangeSummary& summary) noexcept {
    AssistantParts& parts = view_.parts;
    auto list = parts.Column(GroupGap);
    AddLevel(summary, list);
    if (!isReviewing_) {
        AddFiles(entry, summary, list);
        if (RanCommand(chat, entry.turn)) {
            parts.Add(list,
                      parts.Paragraph(Loc("EditorAgent.Changes.Commands",
                                          "This answer also ran commands. Files that a command "
                                          "changed are not listed here."),
                                      AssistantStyle::Small(), AssistantStyle::Dim()));
        }
    }

    body_ = parts.Pad(BodyPadding, list);
    parts.Add(card_->Body(), body_);
}

void AssistantChangesCard::AddLevel(const AgentChangeSummary& summary, const List& list) noexcept {
    AssistantParts& parts = view_.parts;
    usize hidden = summary.More();
    const Span<const AgentChangeGroup> groups = summary.Groups();
    for (usize index = 0; index < groups.Size(); ++index) {
        if (index < MaxShownActors || isReviewing_) {
            AddActor(summary, groups[index], list);
        } else {
            hidden += groups[index].lines.Size();
        }
    }

    if (hidden > 0) {
        parts.Add(list, parts.Label(Text::Format(Loc("EditorAgent.Changes.More",
                                                     "{Count, plural, one {# more change} other "
                                                     "{# more changes}}"),
                                                 {{"Count", hidden}}),
                                    AssistantStyle::Small(), AssistantStyle::Dim()));
    }
}

void AssistantChangesCard::AddActor(const AgentChangeSummary& summary,
                                    const AgentChangeGroup& group, const List& list) noexcept {
    AssistantParts& parts = view_.parts;
    const Text name = Text::FromValue(group.named->name.View());
    auto content = parts.Row(NameGap);
    parts.Add(
        content,
        parts.Icon(assistant_icons::Object, AssistantStyle::SmallIconSize, AssistantStyle::Dim()),
        Middle);
    parts.Add(
        content,
        parts.Label(name, AssistantStyle::Strong(), ui::ColorRef{ui::ColorSource::Foreground}),
        Middle);
    parts.Add(content,
              parts.Label(Text::FromValue(group.named->type.View()), AssistantStyle::Small(),
                          AssistantStyle::Dim()),
              Middle);
    if (group.IsWhole()) {
        parts.Add(content,
                  parts.Label(ChangeKindText(group.kind), AssistantStyle::Small(),
                              AssistantStyle::Slot(group.kind == AgentLevelChangeKind::Created
                                                       ? ui::ThemeSlot::Success
                                                       : ui::ThemeSlot::Error)),
                  Middle);
    }

    auto row = parts.Row();
    if (isReviewing_) {
        bool canChoose = false;
        for (const AgentChangeLine& line : group.lines) {
            if (line.state == AgentChangeState::Applied) {
                canChoose = true;
                parts.Check(choices_.TryPushBack(Choice{group.actor, line.Key()}));
            }
        }

        parts.Add(row,
                  CheckSpace(canChoose ? ActorCheck(group.actor, name) : SharedPtr<ui::CheckBox>()),
                  Middle);
    }

    if (IsInLevel(group)) {
        auto show =
            parts.ButtonOf(content, AssistantStyle::PlainButton(AssistantStyle::ChipRadius),
                           Delegate<void()>::CreateLambda([this, actor = group.actor]() noexcept {
                               view_.actions.ShowObject(actor);
                           }));
        if (show) {
            parts.Check(show->SetContentPadding(NamePadding));
        }

        parts.Name(show, name);
        parts.ToolTip(
            show, Loc("EditorAgent.Changes.Show", "Select this actor and move the camera to it"));
        parts.Add(row, show, Middle);
    } else {
        parts.Add(row, parts.Pad(NamePadding, content), Middle);
    }

    auto lines = parts.Column(LineGap);
    if (group.IsWhole()) {
        // 만들거나 지운 Actor의 필드는 말하지 않아도 안다.
        const AgentChangeState state = group.lines[0].state;
        if (state != AgentChangeState::Applied && summary.Count(state) < summary.LineCount()) {
            parts.Add(
                row,
                parts.Label(ChangeStateText(state), AssistantStyle::Small(), AssistantStyle::Dim()),
                Middle);
        }

        parts.Add(lines, row);
        parts.Add(list, lines);
        return;
    }

    parts.Add(lines, row);
    usize shown = 0;
    for (const AgentChangeLine& line : group.lines) {
        if (shown == MaxShownFields && !isReviewing_) {
            break;
        }

        ++shown;
        AddLine(summary, line, IsInLevel(group) ? group.actor : 0, lines);
    }

    if (const usize more = group.lines.Size() - shown; more > 0) {
        parts.Add(lines, parts.Pad(FieldPadding,
                                   parts.Label(Text::Format(Loc("EditorAgent.Changes.MoreFields",
                                                                "{Count, plural, one {# more "
                                                                "field} other {# more fields}}"),
                                                            {{"Count", more}}),
                                               AssistantStyle::Small(), AssistantStyle::Dim())));
    }

    parts.Add(list, lines);
}

void AssistantChangesCard::AddLine(const AgentChangeSummary& summary, const AgentChangeLine& line,
                                   uint32 actor, const List& list) noexcept {
    AssistantParts& parts = view_.parts;
    const Text text = ChangeText(line);
    const bool canUndo = line.state == AgentChangeState::Applied;
    auto row = parts.Row(NameGap);
    if (isReviewing_) {
        parts.Add(row,
                  CheckSpace(canUndo ? LineCheck(line.Key(), text) : SharedPtr<ui::CheckBox>()));
    }

    // 고칠 수 없는 것은 흐리게 보인다.
    auto words =
        parts.Paragraph(text, AssistantStyle::Small(),
                        canUndo || !isReviewing_ ? ui::ColorRef{ui::ColorSource::Foreground}
                                                 : AssistantStyle::Dim());
    // Review에서는 줄을 고르는 중이라 누를 것을 하나만 둔다.
    if (actor != 0 && !isReviewing_) {
        const uint32 object = line.last->object != 0 ? line.last->object : actor;
        auto show = parts.ButtonOf(words, AssistantStyle::PlainButton(AssistantStyle::ChipRadius),
                                   Delegate<void()>::CreateLambda([this, object]() noexcept {
                                       view_.actions.ShowObject(object);
                                   }));
        if (show) {
            parts.Check(show->SetContentPadding(LinePadding));
        }

        parts.Name(show, text);
        parts.ToolTip(show, Loc("EditorAgent.Changes.ShowLine",
                                "Select what was changed and move the camera to it"));
        parts.Add(row, show, ui::Fill(1));
    } else {
        parts.Add(row, parts.Pad(isReviewing_ ? Vec4{} : LinePadding, words), ui::Fill(1));
    }

    // 모두 같으면 머리나 단추가 이미 말한다.
    if (!canUndo && summary.Count(line.state) < summary.LineCount()) {
        parts.Add(row, parts.Label(ChangeStateText(line.state), AssistantStyle::Small(),
                                   AssistantStyle::Dim()));
    }

    parts.Add(list, parts.Pad(FieldPadding, row));
}

void AssistantChangesCard::AddFiles(const AgentChatEntry& entry, const AgentChangeSummary& summary,
                                    const List& list) noexcept {
    AssistantParts& parts = view_.parts;
    for (usize index = 0; index < entry.files.Size() && index < files_.Size(); ++index) {
        const AgentFileState state = files_[index];
        const bool reapplies = state == AgentFileState::Reverted;
        auto end = parts.Row(NameGap);
        if (state != AgentFileState::Applied) {
            parts.Add(end,
                      parts.Label(ChangedFileStateText(state), AssistantStyle::Small(),
                                  AssistantStyle::Dim()),
                      Middle);
        }

        auto revert = parts.TextButton(
            reapplies ? Loc("EditorAgent.Changes.Reapply", "Reapply")
                      : Loc("EditorAgent.Changes.Revert", "Revert"),
            false, Delegate<void()>::CreateLambda([this, index, reapplies]() noexcept {
                view_.actions.RevertFile(entry_, index, reapplies);
            }));
        if (revert) {
            revert->SetEnabled(!isWorking_ && (state == AgentFileState::Applied || reapplies));
        }

        parts.ToolTip(revert, isWorking_
                                  ? ChangesBlockText(AgentReversalBlock::ChatWorking, summary)
                                  : ChangedFileToolTip(state));
        parts.Add(end, revert, Middle);
        auto diff = parts.Make<AssistantDiffView>(view_);
        if (!diff) {
            return;
        }

        parts.Check(diff->Build(entry.files[index], end));
        parts.Add(list, diff);
    }
}

// ---- 단추 ----

void AssistantChangesCard::FillFoot(const AgentChangeSummary& summary,
                                    AgentReversalBlock block) noexcept {
    AssistantParts& parts = view_.parts;
    auto row = parts.Row(NameGap);
    if (isReviewing_) {
        AddSelected(summary, block, row);
    } else {
        if (summary.LineCount() > 0) {
            AddUndo(summary, block, row);
        }

        AddUndoAll(summary, block, row);
    }

    foot_ = parts.Pad(card_->IsOpen() ? FootPadding : ClosedFootPadding, row);
    parts.Add(card_->Foot(), foot_);
}

void AssistantChangesCard::AddUndo(const AgentChangeSummary& summary, AgentReversalBlock block,
                                   const SharedPtr<ui::HorizontalStack>& row) noexcept {
    AssistantParts& parts = view_.parts;
    const usize lines = summary.LineCount();
    const usize applied = summary.Count(AgentChangeState::Applied);
    const usize reversed = summary.Count(AgentChangeState::Reversed);
    const Text why = ChangesBlockText(block, summary);
    if (applied > 0 || reversed == 0) {
        auto undo = parts.TextButton(
            applied == lines || applied == 0
                ? Text(Loc("EditorAgent.Changes.Undo", "Undo Level Changes"))
                : Text::Format(Loc("EditorAgent.Changes.UndoSome", "Undo {Count} of {Total}"),
                               {{"Count", applied}, {"Total", lines}}),
            false, Delegate<void()>::CreateLambda([this]() noexcept {
                view_.actions.UndoChanges(entry_, {});
            }));
        if (undo) {
            undo->SetEnabled(why.IsEmpty());
        }

        parts.ToolTip(undo, why.IsEmpty() ? Loc("EditorAgent.Changes.UndoToolTip",
                                                "Take back what this answer did to the level. "
                                                "Later edits stay, and this is one step in the "
                                                "undo history.")
                                          : why.Clone());
        parts.Add(row, undo, Middle);
    }

    if (applied > 0 && lines > 1) {
        auto review = parts.TextButton(
            Loc("EditorAgent.Changes.Review", "Review"), false,
            Delegate<void()>::CreateLambda([this]() noexcept { SetReviewing(true); }));
        if (review) {
            review->SetEnabled(why.IsEmpty());
        }

        parts.ToolTip(review, why.IsEmpty() ? Loc("EditorAgent.Changes.ReviewToolTip",
                                                  "See every change and choose which ones to undo")
                                            : why.Clone());
        parts.Add(row, review, Middle);
    }

    if (reversed > 0) {
        const bool can = block == AgentReversalBlock::None;
        auto redo = parts.TextButton(Loc("EditorAgent.Changes.Redo", "Redo Level Changes"), false,
                                     Delegate<void()>::CreateLambda(
                                         [this]() noexcept { view_.actions.RedoChanges(entry_); }));
        if (redo) {
            redo->SetEnabled(can);
        }

        parts.ToolTip(redo, can ? Loc("EditorAgent.Changes.RedoToolTip",
                                      "Apply again what was undone here. Later edits stay.")
                                : ChangesBlockText(block, summary));
        parts.Add(row, redo, Middle);
    }
}

void AssistantChangesCard::AddUndoAll(const AgentChangeSummary& summary, AgentReversalBlock block,
                                      const SharedPtr<ui::HorizontalStack>& row) noexcept {
    const usize files = AppliedFiles();
    const bool level = summary.Count(AgentChangeState::Applied) > 0;
    if (level ? files == 0 : files < 2) {
        return;
    }

    AssistantParts& parts = view_.parts;
    const AgentReversalBlock blocked = isWorking_ ? AgentReversalBlock::ChatWorking
                                       : level    ? block
                                                  : AgentReversalBlock::None;
    auto undo = parts.TextButton(level ? Loc("EditorAgent.Changes.UndoAll", "Undo Level and Files")
                                       : Loc("EditorAgent.Changes.RevertAll", "Revert All Files"),
                                 false, Delegate<void()>::CreateLambda([this]() noexcept {
                                     view_.actions.UndoAll(entry_);
                                 }));
    if (undo) {
        undo->SetEnabled(blocked == AgentReversalBlock::None);
    }

    parts.ToolTip(undo, blocked != AgentReversalBlock::None ? ChangesBlockText(blocked, summary)
                        : level ? Text(Loc("EditorAgent.Changes.UndoAllToolTip",
                                           "Take back what this answer did to the level, and put "
                                           "the files it changed back. A file that was changed "
                                           "again later stays as it is."))
                                : Text(Loc("EditorAgent.Changes.RevertAllToolTip",
                                           "Put back every file this answer changed. A file that "
                                           "was changed again later stays as it is.")));
    parts.Add(row, undo, Middle);
}

void AssistantChangesCard::AddSelected(const AgentChangeSummary& summary, AgentReversalBlock block,
                                       const SharedPtr<ui::HorizontalStack>& row) noexcept {
    AssistantParts& parts = view_.parts;
    canUndoSelected_ = block == AgentReversalBlock::None;
    selectedText_ =
        parts.Label(Text(), AssistantStyle::Small(), ui::ColorRef{ui::ColorSource::Foreground});
    undoSelected_ = parts.ButtonOf(selectedText_, AssistantStyle::CardButton(true),
                                   Delegate<void()>::CreateLambda([this]() noexcept {
                                       // 누른 단추는 다음 프레임에 사라진다.
                                       isReviewing_ = false;
                                       view_.actions.UndoChanges(entry_, excluded_.View());
                                       view_.actions.SetFold(entry_, AgentChatFold::Open);
                                   }));
    if (!canUndoSelected_) {
        parts.ToolTip(undoSelected_, ChangesBlockText(block, summary));
    }

    parts.Add(row, undoSelected_, Middle);
    parts.Add(row,
              parts.TextButton(
                  Loc("EditorAgent.Changes.Cancel", "Cancel"), false,
                  Delegate<void()>::CreateLambda([this]() noexcept { SetReviewing(false); })),
              Middle);
    ShowSelected();
}

// ---- 고르기 ----

SharedPtr<ui::Element>
AssistantChangesCard::CheckSpace(const SharedPtr<ui::CheckBox>& check) noexcept {
    return view_.parts.Sized(CheckWidth, 0, check);
}

SharedPtr<ui::CheckBox> AssistantChangesCard::ActorCheck(uint32 actor, const Text& name) noexcept {
    AssistantParts& parts = view_.parts;
    auto check = parts.Make<ui::CheckBox>();
    if (check) {
        check->BindState(Delegate<ui::CheckState()>::CreateLambda(
            [this, actor]() noexcept { return ActorState(actor); }));
        check->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
            [this, actor](ui::CheckState state) noexcept {
                for (const Choice& choice : choices_) {
                    if (choice.actor == actor) {
                        Exclude(choice.key, state != ui::CheckState::Checked);
                    }
                }

                ShowSelected();
            }));
        parts.Name(check, name);
    }

    return check;
}

SharedPtr<ui::CheckBox> AssistantChangesCard::LineCheck(const AgentChangeKey& key,
                                                        const Text& name) noexcept {
    AssistantParts& parts = view_.parts;
    auto check = parts.Make<ui::CheckBox>();
    if (check) {
        check->BindState(Delegate<ui::CheckState()>::CreateLambda(
            [this, key]() noexcept { return ui::ToCheckState(!IsExcluded(key)); }));
        check->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
            [this, key](ui::CheckState state) noexcept {
                Exclude(key, state != ui::CheckState::Checked);
                ShowSelected();
            }));
        parts.Name(check, name);
    }

    return check;
}

ui::CheckState AssistantChangesCard::ActorState(uint32 actor) const noexcept {
    bool some = false;
    bool all = true;
    for (const Choice& choice : choices_) {
        if (choice.actor == actor) {
            const bool chosen = !IsExcluded(choice.key);
            some = some || chosen;
            all = all && chosen;
        }
    }

    return some && !all ? ui::CheckState::Indeterminate : ui::ToCheckState(some);
}

bool AssistantChangesCard::IsExcluded(const AgentChangeKey& key) const noexcept {
    for (const AgentChangeKey& known : excluded_) {
        if (known == key) {
            return true;
        }
    }

    return false;
}

void AssistantChangesCard::Exclude(const AgentChangeKey& key, bool excluded) noexcept {
    if (excluded == IsExcluded(key)) {
        return;
    }

    if (excluded) {
        view_.parts.Check(excluded_.TryPushBack(key));
        return;
    }

    for (usize index = excluded_.Size(); index > 0; --index) {
        if (excluded_[index - 1] == key) {
            static_cast<void>(excluded_.TryRemoveAt(index - 1, 1));
        }
    }
}

void AssistantChangesCard::ShowSelected() noexcept {
    if (!undoSelected_) {
        return;
    }

    usize chosen = 0;
    for (const Choice& choice : choices_) {
        chosen += IsExcluded(choice.key) ? 0 : 1;
    }

    const Text text = Text::Format(
        Loc("EditorAgent.Changes.UndoSelected", "Undo Selected ({Count})"), {{"Count", chosen}});
    view_.parts.SetText(selectedText_, text, AssistantStyle::Small());
    view_.parts.Name(undoSelected_, text);
    undoSelected_->SetEnabled(canUndoSelected_ && chosen > 0);
}

void AssistantChangesCard::SetReviewing(bool reviewing) noexcept {
    isReviewing_ = reviewing;
    excluded_.Clear();
    view_.actions.SetFold(entry_, AgentChatFold::Open);
}

} // namespace rocks::editor
