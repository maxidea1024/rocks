#include "AssistantChangesCard.h"

#include "AssistantCard.h"
#include "AssistantDiffView.h"
#include "AssistantStyle.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr Vec4 BodyPadding{14, 10, 14, 12};
constexpr Vec4 FootPadding{14, 0, 14, 12};
constexpr Vec4 NamePadding{4, 2, 4, 2};
// 바뀐 필드는 Actor의 이름보다 안쪽에 둔다.
constexpr Vec4 FieldPadding{26, 0, 0, 0};
constexpr float GroupGap = 9.0f;
constexpr float LineGap = 3.0f;
constexpr float NameGap = 6.0f;
constexpr usize MaxShownActors = 40;
constexpr usize MaxShownFields = 12;

struct Counts {
    usize actors = 0;
    usize fields = 0;
    usize files = 0;
};

// 한 Actor를 바꾼 것들이다. changes는 대화의 것을 가리키므로 짓는 동안만 쓴다.
struct Group {
    uint32 actor = 0;
    const AgentLevelChange* first = nullptr;
    AgentLevelChangeKind kind = AgentLevelChangeKind::Edited;
};

Result<void> MakeGroups(const AgentChatEntry& entry, Array<Group>& groups,
                        Counts& counts) noexcept {
    for (const AgentLevelEditRecord& edit : entry.edits) {
        for (const AgentLevelChange& change : edit.changes) {
            counts.fields += change.kind == AgentLevelChangeKind::Edited ? 1 : 0;
            Group* group = nullptr;
            for (Group& known : groups) {
                if (known.actor == change.actor) {
                    group = &known;
                    break;
                }
            }

            if (group == nullptr) {
                if (auto added = groups.TryPushBack({.actor = change.actor, .first = &change});
                    !added) {
                    return added;
                }

                group = &groups[groups.Size() - 1];
            }

            // Actor 자신을 만들거나 지웠으면 그것이 이 묶음의 뜻이다.
            if (change.object == change.actor && change.kind != AgentLevelChangeKind::Edited) {
                group->kind = change.kind;
            }
        }
    }

    counts.actors = groups.Size();
    counts.files = entry.files.Size();
    return Result<void>::Success();
}

Text Title(const Counts& counts) noexcept {
    const Text actors =
        Text::Format(Loc("EditorAgent.Changes.Actors",
                         "{Count, plural, one {# actor} other {# actors}}"),
                     {{"Count", counts.actors}});
    const Text files = Text::Format(
        Loc("EditorAgent.Changes.Files", "{Count, plural, one {# file} other {# files}}"),
        {{"Count", counts.files}});
    if (counts.actors == 0) {
        return Text::Format(Loc("EditorAgent.Changes.FilesOnly", "Changed {Files}"),
                            {{"Files", files}});
    }

    if (counts.files == 0) {
        return Text::Format(Loc("EditorAgent.Changes.ActorsOnly", "Changed {Actors}"),
                            {{"Actors", actors}});
    }

    return Text::Format(Loc("EditorAgent.Changes.Both", "Changed {Actors} and {Files}"),
                        {{"Actors", actors}, {"Files", files}});
}

Text FieldText(const AgentLevelChange& change) noexcept {
    const Text part = Text::FromValue(change.part.View());
    const Text field = Text::FromValue(change.field.View());
    switch (change.kind) {
    case AgentLevelChangeKind::Edited:
        if (change.part.IsEmpty()) {
            return Text::Format(Loc("EditorAgent.Changes.Field", "{Field}: {Before} → {After}"),
                                {{"Field", field},
                                 {"Before", Text::FromValue(change.before.View())},
                                 {"After", Text::FromValue(change.after.View())}});
        }

        return Text::Format(
            Loc("EditorAgent.Changes.PartField", "{Part} / {Field}: {Before} → {After}"),
            {{"Part", part},
             {"Field", field},
             {"Before", Text::FromValue(change.before.View())},
             {"After", Text::FromValue(change.after.View())}});
    case AgentLevelChangeKind::Created:
        return Text::Format(Loc("EditorAgent.Changes.PartAdded", "Added {Part}"),
                            {{"Part", part}});
    case AgentLevelChangeKind::Deleted:
        return Text::Format(Loc("EditorAgent.Changes.PartRemoved", "Removed {Part}"),
                            {{"Part", part}});
    case AgentLevelChangeKind::Attached:
        break;
    }

    return change.part.IsEmpty()
               ? Text(Loc("EditorAgent.Changes.Attached", "Moved to another parent"))
               : Text::Format(Loc("EditorAgent.Changes.PartAttached",
                                  "Moved {Part} to another parent"),
                              {{"Part", part}});
}

Text KindText(AgentLevelChangeKind kind) noexcept {
    switch (kind) {
    case AgentLevelChangeKind::Created:
        return Loc("EditorAgent.Changes.Created", "New");
    case AgentLevelChangeKind::Deleted:
        return Loc("EditorAgent.Changes.Deleted", "Deleted");
    case AgentLevelChangeKind::Edited:
    case AgentLevelChangeKind::Attached:
        break;
    }

    return Text();
}

} // namespace

AssistantChangesCard::AssistantChangesCard(Allocator& allocator, AssistantView& view,
                                           uint64 entry) noexcept
    : AssistantBlock(allocator, view), entry_(entry) {
}

AssistantChangesCard::~AssistantChangesCard() noexcept = default;

Result<void> AssistantChangesCard::Build() noexcept {
    AssistantParts& parts = view_.parts;
    card_ = parts.Make<AssistantCard>(parts);
    if (card_) {
        parts.Check(card_->Build(Delegate<void()>::CreateLambda([this]() noexcept {
            view_.actions.SetFold(entry_, card_->IsOpen() ? AgentChatFold::Closed
                                                          : AgentChatFold::Open);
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
    Array<Group> groups(parts.GetAllocator());
    Counts counts;
    if (!parts.Check(MakeGroups(*entry, groups, counts))) {
        return parts.Take();
    }

    const bool open = entry->fold == AgentChatFold::Open;
    card_->SetHead(assistant_icons::Changes, AssistantStyle::Dim(), Title(counts),
                   entry->reverted ? Text(Loc("EditorAgent.Changes.Undone", "Undone")) : Text());
    if (body_) {
        card_->Body()->RemoveSlot(*body_);
        body_ = {};
    }

    if (foot_) {
        card_->Foot()->RemoveSlot(*foot_);
        foot_ = {};
    }

    if (open) {
        FillBody(*entry);
    }

    if (counts.actors > 0) {
        FillFoot(*entry);
    }

    card_->SetOpen(open);
    return parts.Take();
}

void AssistantChangesCard::FillBody(const AgentChatEntry& entry) noexcept {
    AssistantParts& parts = view_.parts;
    auto list = parts.Column(GroupGap);
    AddLevel(entry, list);
    AddFiles(entry, list);
    body_ = parts.Pad(BodyPadding, list);
    parts.Add(card_->Body(), body_);
}

void AssistantChangesCard::AddLevel(const AgentChatEntry& entry,
                                    const SharedPtr<ui::VerticalStack>& list) noexcept {
    AssistantParts& parts = view_.parts;
    Array<Group> groups(parts.GetAllocator());
    Counts counts;
    if (!parts.Check(MakeGroups(entry, groups, counts))) {
        return;
    }

    usize hidden = 0;
    for (const AgentLevelEditRecord& edit : entry.edits) {
        hidden += edit.more;
    }

    for (usize index = 0; index < groups.Size(); ++index) {
        const Group& group = groups[index];
        if (index >= MaxShownActors) {
            hidden += groups.Size() - index;
            break;
        }

        auto lines = parts.Column(LineGap);
        auto row = parts.Row(NameGap);
        const ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
        parts.Add(row,
                  parts.Icon(assistant_icons::Object, AssistantStyle::SmallIconSize,
                             AssistantStyle::Dim()),
                  middle);
        parts.Add(row,
                  parts.Label(Text::FromValue(group.first->name.View()), AssistantStyle::Strong(),
                              ui::ColorRef{ui::ColorSource::Foreground}),
                  middle);
        parts.Add(row,
                  parts.Label(Text::FromValue(group.first->type.View()), AssistantStyle::Small(),
                              AssistantStyle::Dim()),
                  middle);
        const Text kind = KindText(group.kind);
        if (!kind.IsEmpty()) {
            parts.Add(row,
                      parts.Label(kind, AssistantStyle::Small(),
                                  AssistantStyle::Slot(group.kind == AgentLevelChangeKind::Created
                                                           ? ui::ThemeSlot::Success
                                                           : ui::ThemeSlot::Error)),
                      middle);
        }

        ui::StackSlot start;
        start.alignment = ui::StackAlignment::Start;
        if (group.kind == AgentLevelChangeKind::Deleted) {
            parts.Add(lines, parts.Pad(NamePadding, row), start);
        } else {
            auto name = parts.ButtonOf(row,
                                       AssistantStyle::PlainButton(AssistantStyle::ChipRadius),
                                       Delegate<void()>::CreateLambda(
                                           [this, actor = group.actor]() noexcept {
                                               view_.actions.ShowObject(actor);
                                           }));
            if (name) {
                parts.Check(name->SetContentPadding(NamePadding));
            }

            parts.Name(name, Text::FromValue(group.first->name.View()));
            parts.ToolTip(name, Loc("EditorAgent.Changes.Show",
                                    "Select this actor and move the camera to it"));
            parts.Add(lines, name, start);
        }

        // 만들거나 지운 Actor의 필드는 말하지 않아도 안다.
        usize shown = 0;
        usize more = 0;
        for (const AgentLevelEditRecord& edit : entry.edits) {
            for (const AgentLevelChange& change : edit.changes) {
                if (change.actor != group.actor || group.kind != AgentLevelChangeKind::Edited) {
                    continue;
                }

                if (shown == MaxShownFields) {
                    ++more;
                    continue;
                }

                ++shown;
                parts.Add(lines,
                          parts.Pad(FieldPadding,
                                    parts.Paragraph(FieldText(change), AssistantStyle::Small(),
                                                    ui::ColorRef{ui::ColorSource::Foreground})));
            }
        }

        if (more > 0) {
            parts.Add(lines,
                      parts.Pad(FieldPadding,
                                parts.Label(Text::Format(Loc("EditorAgent.Changes.MoreFields",
                                                             "{Count, plural, one {# more field} "
                                                             "other {# more fields}}"),
                                                         {{"Count", more}}),
                                            AssistantStyle::Small(), AssistantStyle::Dim())));
        }

        parts.Add(list, lines);
    }

    if (hidden > 0) {
        parts.Add(list, parts.Label(Text::Format(Loc("EditorAgent.Changes.More",
                                                     "{Count, plural, one {# more change} other "
                                                     "{# more changes}}"),
                                                 {{"Count", hidden}}),
                                    AssistantStyle::Small(), AssistantStyle::Dim()));
    }
}

void AssistantChangesCard::AddFiles(const AgentChatEntry& entry,
                                    const SharedPtr<ui::VerticalStack>& list) noexcept {
    AssistantParts& parts = view_.parts;
    for (usize index = 0; index < entry.files.Size(); ++index) {
        auto diff = parts.Make<AssistantDiffView>(view_);
        if (!diff) {
            return;
        }

        SharedPtr<ui::Button> revert;
        if (view_.actions.CanRevertFile(entry_, index)) {
            revert = parts.TextButton(Loc("EditorAgent.Changes.Revert", "Revert"), false,
                                      Delegate<void()>::CreateLambda([this, index]() noexcept {
                                          view_.actions.RevertFile(entry_, index);
                                      }));
        }

        parts.Check(diff->Build(entry.files[index], revert));
        parts.Add(list, diff);
    }
}

void AssistantChangesCard::FillFoot(const AgentChatEntry& entry) noexcept {
    AssistantParts& parts = view_.parts;
    auto row = parts.Row(NameGap);
    const bool can = !entry.reverted && view_.actions.CanUndoChanges(entry_);
    auto undo = parts.TextButton(Loc("EditorAgent.Changes.Undo", "Undo Level Changes"), false,
                                 Delegate<void()>::CreateLambda([this]() noexcept {
                                     view_.actions.UndoChanges(entry_);
                                 }));
    if (undo) {
        undo->SetEnabled(can);
        parts.ToolTip(undo, can ? Loc("EditorAgent.Changes.UndoToolTip",
                                      "Takes back what this answer did to the level. Your own "
                                      "changes stay, and Ctrl+Z brings it back.")
                                : Loc("EditorAgent.Changes.UndoOffToolTip",
                                      "These changes can no longer be undone here: they are "
                                      "undone, the level was opened again, or the agent is "
                                      "working."));
    }

    const ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
    parts.Add(row, undo, middle);
    foot_ = parts.Pad(card_->IsOpen() ? FootPadding
                                      : Vec4{FootPadding.x, FootPadding.x * 0.5f, FootPadding.z,
                                             FootPadding.w},
                      row);
    parts.Add(card_->Foot(), foot_);
}

} // namespace rocks::editor
