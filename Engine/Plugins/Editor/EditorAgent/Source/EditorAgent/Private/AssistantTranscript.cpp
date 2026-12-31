#include "AssistantTranscript.h"

#include "AssistantActionsCard.h"
#include "AssistantAnswer.h"
#include "AssistantBubble.h"
#include "AssistantChangesCard.h"
#include "AssistantDecisionRow.h"
#include "AssistantNoticeCard.h"
#include "AssistantPlanCard.h"
#include "AssistantStyle.h"
#include "AssistantThought.h"
#include "AssistantTurnTools.h"
#include "AssistantWorking.h"

#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Geometry.h>
#include <UiCore/SlotPlacement.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr Vec4 ListPadding{AssistantStyle::ChatMargin, AssistantStyle::ChatMargin,
                           AssistantStyle::ChatMargin, AssistantStyle::ChatMargin};
constexpr float TurnToolsGap = 8.0f;
constexpr float ToEndSize = 30.0f;
constexpr Vec4 ToEndPadding{0, 0, 0, 10};
// 남은 거리가 이 값 이하면 맨 아래를 보고 있는 것이다.
constexpr float FollowDistance = 4.0f;
// 찾은 글이 보이는 자리의 위아래 여백이다(위쪽에는 찾기 칸이 떠 있다). 밖이면 창의 이 몫만큼 아래로
// 옮긴다.
constexpr float FoundMargin = 56.0f;
constexpr float FoundPlace = 0.35f;
// 줄바꿈 글은 높이가 한 배치 늦게 정해지고 카드 안의 글은 그만큼 더 늦다.
constexpr uint32 SettlingArrangements = 4;

} // namespace

AssistantTranscript::AssistantTranscript(Allocator& allocator, AssistantView& view) noexcept
    : Element(allocator), view_(view), blocks_(allocator), finder_(allocator) {
}

AssistantTranscript::~AssistantTranscript() noexcept = default;

Result<void> AssistantTranscript::Build() noexcept {
    AssistantParts& parts = view_.parts;
    root_ = parts.Make<ui::Overlay>();
    scroll_ = parts.Make<ui::ScrollView>();
    auto column = parts.Column(AssistantStyle::BlockGap);
    list_ = parts.Column();
    working_ = parts.Make<AssistantWorking>(view_);
    if (working_) {
        parts.Check(working_->Build());
        working_->SetVisibility(ui::Visibility::Collapsed);
    }

    auto earlier =
        parts.TextButton(Loc("EditorAgent.Transcript.Earlier", "Show earlier messages"), false,
                         Delegate<void()>::CreateRaw(this, &AssistantTranscript::ShowEarlier));
    earlier_ = earlier;
    parts.Add(column, earlier_, {.alignment = ui::StackAlignment::Center});
    parts.Add(column, list_);
    parts.Add(column, working_);
    padded_ = parts.Pad(ListPadding, column);
    auto toEnd =
        parts.ButtonOf(parts.Icon(assistant_icons::ToEnd, AssistantStyle::IconSize,
                                  ui::ColorRef{ui::ColorSource::Foreground}),
                       AssistantStyle::FilledButton(ui::ThemeSlot::Dropdown, ui::ThemeSlot::Hover,
                                                    ToEndSize * 0.5f),
                       Delegate<void()>::CreateRaw(this, &AssistantTranscript::Follow));
    const Text toEndName = Loc("EditorAgent.Transcript.ToEnd", "Go to the newest message");
    parts.Name(toEnd, toEndName);
    parts.ToolTip(toEnd, toEndName);
    if (!parts.IsGood()) {
        return parts.Take();
    }

    toEnd_ = toEnd;
    toEnd->SetDesiredSize({ToEndSize, ToEndSize});
    parts.Check(toEnd->SetSlotPlacement({.padding = ToEndPadding,
                                         .horizontal = ui::StackAlignment::Center,
                                         .vertical = ui::StackAlignment::End}));
    earlier_->SetVisibility(ui::Visibility::Collapsed);
    scroll_->SetClipToBounds(true);
    scroll_->SetOnUserScrolled(
        Delegate<void(float)>::CreateRaw(this, &AssistantTranscript::OnScrolled));
    parts.Check(scroll_->TryAddChild(padded_));
    parts.Check(root_->TryAddSlot(scroll_, 0));
    parts.Check(root_->TryAddSlot(toEnd_, 1));
    parts.Check(TryAddChild(root_));
    ShowToEnd();
    return parts.Take();
}

void AssistantTranscript::RemoveFrom(usize index) noexcept {
    while (blocks_.Size() > index) {
        if (const SharedPtr<AssistantBlock>& element = blocks_[blocks_.Size() - 1].element;
            element) {
            list_->RemoveSlot(*element);
        }

        static_cast<void>(blocks_.TryPopBack());
    }
}

void AssistantTranscript::Clear() noexcept {
    RemoveFrom(0);
    from_ = 0;
    limit_ = BlockStep;
    keeps_ = 0;
    places_ = 0;
    reveals_ = 0;
    finder_.SetText({});
    follows_ = true;
    working_->SetVisibility(ui::Visibility::Collapsed);
    earlier_->SetVisibility(ui::Visibility::Collapsed);
    ShowToEnd();
}

Result<void> AssistantTranscript::Plan(const AgentChat& chat, Array<Block>& out) const noexcept {
    const Span<const AgentChatEntry> entries = chat.Entries();
    Result<void> planned = Result<void>::Success();
    bool answered = false;
    // 다시 보내는 단추들이 켜지고 꺼지는 때다.
    const uint64 may = view_.actions.MaySend() ? 1 : 0;
    for (usize index = 0; planned && index < entries.Size(); ++index) {
        const AgentChatEntry& entry = entries[index];
        Block block;
        block.first = entry.number;
        block.signature = entry.kind == AgentChatEntryKind::Answer
                              ? HashCombine(entry.revision, view_.actions.LinksStamp())
                              : entry.revision;
        bool shown = true;
        switch (entry.kind) {
        case AgentChatEntryKind::User:
            block.kind = Kind::Bubble;
            break;
        case AgentChatEntryKind::Answer:
            block.kind = Kind::Answer;
            shown = !entry.text.View().TrimAscii().IsEmpty();
            break;
        case AgentChatEntryKind::Thought:
            block.kind = Kind::Thought;
            break;
        case AgentChatEntryKind::Tool:
            block.kind = Kind::Actions;
            shown = static_cast<bool>(entry.tool);
            while (shown && index + 1 < entries.Size() && entries[index + 1].tool) {
                // 항목이 하나 늘어도 달라지게 1을 더한다.
                block.signature += uint64{entries[++index].revision} + 1;
            }
            break;
        case AgentChatEntryKind::Plan:
            block.kind = Kind::Plan;
            break;
        case AgentChatEntryKind::Changes:
            block.kind = Kind::Changes;
            block.signature = HashCombine(entry.revision, view_.actions.ChangesStamp());
            break;
        case AgentChatEntryKind::Notice:
            block.kind = Kind::Notice;
            block.signature = HashCombine(entry.revision, may);
            break;
        case AgentChatEntryKind::Request:
            block.kind = Kind::Decision;
            shown = static_cast<bool>(entry.decision);
            break;
        }

        answered = answered || (shown && entry.kind != AgentChatEntryKind::User &&
                                entry.kind != AgentChatEntryKind::Notice);
        if (shown) {
            planned = out.TryPushBack(Move(block));
        }

        const uint64 turn = entry.turn;
        const bool ends = index + 1 == entries.Size() || entries[index + 1].turn != turn;
        if (!ends) {
            continue;
        }

        const AgentChatTurn* const done = chat.Turn(turn);
        if (planned && answered && done != nullptr && !done->IsOpen()) {
            Block tools;
            tools.kind = Kind::TurnTools;
            tools.first = turn;
            tools.signature = may;
            planned = out.TryPushBack(Move(tools));
        }

        answered = false;
    }

    return planned;
}

SharedPtr<AssistantBlock> AssistantTranscript::Make(const Block& block) noexcept {
    AssistantParts& parts = view_.parts;
    switch (block.kind) {
    case Kind::Bubble:
        return parts.Make<AssistantBubble>(view_, block.first);
    case Kind::Answer:
        return parts.Make<AssistantAnswer>(view_, block.first);
    case Kind::Thought:
        return parts.Make<AssistantThought>(view_, block.first);
    case Kind::Actions:
        return parts.Make<AssistantActionsCard>(view_, block.first);
    case Kind::Plan:
        return parts.Make<AssistantPlanCard>(view_, block.first);
    case Kind::Changes:
        return parts.Make<AssistantChangesCard>(view_, block.first);
    case Kind::Notice:
        return parts.Make<AssistantNoticeCard>(view_, block.first);
    case Kind::Decision:
        return parts.Make<AssistantDecisionRow>(view_, block.first);
    case Kind::TurnTools:
        break;
    }

    return parts.Make<AssistantTurnTools>(view_, block.first);
}

Result<void> AssistantTranscript::Refresh(const AgentChat& chat) noexcept {
    AssistantParts& parts = view_.parts;
    Array<Block> planned(parts.GetAllocator());
    if (auto made = Plan(chat, planned); !made) {
        return made;
    }

    // 보일 첫 블록은 대화를 열 때 한 번 정한다. 글이 늘 때마다 옮기면 앞의 블록이 모두 바뀐다.
    usize start = 0;
    while (from_ != 0 && start < planned.Size() &&
           (planned[start].kind == Kind::TurnTools || planned[start].first != from_)) {
        ++start;
    }

    if (from_ != 0 && start == planned.Size()) {
        // 보던 항목이 없어졌다.
        from_ = 0;
    }

    if (from_ == 0 && !planned.IsEmpty()) {
        start = planned.Size() > limit_ ? planned.Size() - limit_ : 0;
        // 차례의 처음부터 보인다.
        while (start > 0 && planned[start].kind != Kind::Bubble) {
            --start;
        }

        from_ = planned[start].first;
    }

    earlier_->SetVisibility(start > 0 && start < planned.Size() ? ui::Visibility::Visible
                                                                : ui::Visibility::Collapsed);
    const usize count = planned.Size() - start;
    usize same = 0;
    while (same < blocks_.Size() && same < count && blocks_[same].IsSame(planned[start + same])) {
        ++same;
    }

    RemoveFrom(same);
    for (usize index = 0; index < count; ++index) {
        Block& next = planned[start + index];
        const bool isNew = index >= blocks_.Size();
        if (isNew) {
            next.element = Make(next);
            if (!next.element || !parts.Check(next.element->Build())) {
                return parts.Take();
            }

            ui::StackSlot slot;
            if (index > 0) {
                slot.before = next.kind == Kind::Bubble      ? AssistantStyle::TurnGap
                              : next.kind == Kind::TurnTools ? TurnToolsGap
                                                             : AssistantStyle::BlockGap;
            }

            parts.Add(list_, next.element, slot);
            parts.Check(blocks_.TryPushBack(Move(next)));
        } else if (blocks_[index].signature == next.signature) {
            continue;
        } else {
            blocks_[index].signature = next.signature;
        }

        if (!parts.IsGood() || !parts.Check(blocks_[index].element->Refresh(chat))) {
            return parts.Take();
        }
    }

    const bool works = chat.IsWorking();
    working_->SetVisibility(works ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    if (works) {
        parts.Check(working_->Refresh(chat));
    }

    // 새로 온 글도 칠한다. 사용자가 보는 자리는 옮기지 않는다.
    if (!finder_.GetText().IsEmpty()) {
        finder_.Update(*list_, ViewTop());
    }

    if (follows_) {
        scroll_->ScrollToEnd();
    }

    return parts.Take();
}

void AssistantTranscript::ShowEarlier() noexcept {
    keptFromEnd_ = scroll_->GetMaxScrollOffset() - scroll_->GetScrollOffset();
    keeps_ = SettlingArrangements;
    follows_ = false;
    limit_ = blocks_.Size() + BlockStep;
    from_ = 0;
    view_.actions.RefreshSoon();
}

Optional<float> AssistantTranscript::TopOf(const ui::Element& element) const noexcept {
    ui::AffineTransform2D inverse;
    if (!scroll_->GetGeometry().render.TryInverse(inverse)) {
        return {};
    }

    return inverse.Apply(element.GetGeometry().render.Apply(Vec2{})).y;
}

Optional<AgentChatPlace> AssistantTranscript::Here() const noexcept {
    if (follows_) {
        return {};
    }

    for (const Block& block : blocks_) {
        const Optional<float> top = TopOf(*block.element);
        if (top && *top + block.element->GetGeometry().size.y > 0) {
            return AgentChatPlace{.from = from_,
                                  .entry = block.first,
                                  .offset = -*top,
                                  .isTurn = block.kind == Kind::TurnTools};
        }
    }

    return {};
}

void AssistantTranscript::GoTo(const AgentChatPlace& place) noexcept {
    place_ = place;
    places_ = SettlingArrangements;
    from_ = place.from;
    follows_ = false;
    ShowToEnd();
}

Result<void> AssistantTranscript::ScrollToPlace() noexcept {
    for (const Block& block : blocks_) {
        if (block.first != place_.entry || (block.kind == Kind::TurnTools) != place_.isTurn) {
            continue;
        }

        const Optional<float> top = TopOf(*block.element);
        if (!top) {
            break;
        }

        const float offset = scroll_->GetScrollOffset() + *top + place_.offset;
        return scroll_->SetScrollOffset(math::Clamp(offset, 0.0f, scroll_->GetMaxScrollOffset()));
    }

    return Result<void>::Success();
}

float AssistantTranscript::ViewTop() const noexcept {
    return scroll_->GetGeometry().render.Apply(Vec2{}).y;
}

void AssistantTranscript::Find(StringView text, const AgentChat& chat) noexcept {
    if (text == finder_.GetText()) {
        return;
    }

    finder_.SetText(text);
    if (!text.IsEmpty()) {
        uint64 said = 0;
        for (const AgentChatEntry& entry : chat.Entries()) {
            if (entry.number >= from_) {
                break;
            }

            said = entry.kind == AgentChatEntryKind::User ? entry.number : said;
            const bool isSaid =
                entry.kind == AgentChatEntryKind::User || entry.kind == AgentChatEntryKind::Answer;
            if (said != 0 && isSaid && entry.text.View().Contains(text)) {
                // 차례의 처음부터 만든다. 만든 뒤 Refresh가 다시 찾는다.
                from_ = said;
                follows_ = false;
                if (!Refresh(chat)) {
                    view_.actions.RefreshSoon();
                }

                break;
            }
        }
    }

    finder_.Update(*list_, ViewTop());
    RevealFound();
}

void AssistantTranscript::StepFind(bool forward) noexcept {
    if (finder_.Step(forward)) {
        RevealFound();
    }
}

void AssistantTranscript::RevealFound() noexcept {
    const Optional<ui::SearchResultInfo> result = finder_.Result();
    if (result && result->total > 0) {
        follows_ = false;
        keeps_ = 0;
        places_ = 0;
        reveals_ = SettlingArrangements;
        ShowToEnd();
        InvalidateArrangement();
    }
}

Result<void> AssistantTranscript::ScrollToFound() noexcept {
    const Optional<Box2<float>> found = finder_.CurrentBounds();
    const ui::Geometry& view = scroll_->GetGeometry();
    ui::AffineTransform2D inverse;
    if (!found || !view.render.TryInverse(inverse)) {
        return Result<void>::Success();
    }

    const float top = inverse.Apply(found->min).y;
    const float bottom = inverse.Apply(found->max).y;
    if (top >= FoundMargin && bottom <= view.size.y - FoundMargin) {
        return Result<void>::Success();
    }

    const float offset = scroll_->GetScrollOffset() + top - view.size.y * FoundPlace;
    return scroll_->SetScrollOffset(math::Clamp(offset, 0.0f, scroll_->GetMaxScrollOffset()));
}

void AssistantTranscript::Follow() noexcept {
    follows_ = true;
    reveals_ = 0;
    keeps_ = 0;
    places_ = 0;
    scroll_->ScrollToEnd();
    ShowToEnd();
}

void AssistantTranscript::OnScrolled(float offset) noexcept {
    keeps_ = 0;
    places_ = 0;
    reveals_ = 0;
    follows_ = scroll_->GetMaxScrollOffset() - offset <= FollowDistance;
    ShowToEnd();
}

void AssistantTranscript::ShowToEnd() noexcept {
    toEnd_->SetVisibility(follows_ ? ui::Visibility::Collapsed : ui::Visibility::Visible);
}

Vec2 AssistantTranscript::ComputeDesiredSize(float) const noexcept {
    return root_ ? root_->GetDesiredSize() : Vec2{};
}

Result<void> AssistantTranscript::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!root_) {
        return Result<void>::Success();
    }

    // 스크롤 막대는 창 끝에 두고 글만 가운데로 모은다.
    const float side = math::Max(0.0f, (geometry.size.x - AssistantStyle::MaxColumnWidth) * 0.5f);
    if (side != side_) {
        auto moved = padded_->SetPadding(
            {ListPadding.x + side, ListPadding.y, ListPadding.z + side, ListPadding.w});
        if (!moved) {
            return moved;
        }

        side_ = side;
    }

    auto arranged = root_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}));
    if (!arranged) {
        return arranged;
    }

    const float end = scroll_->GetMaxScrollOffset();
    if (keeps_ > 0) {
        --keeps_;
        return scroll_->SetScrollOffset(math::Max(0.0f, end - keptFromEnd_));
    }

    if (places_ > 0) {
        --places_;
        // 줄바꿈이 자리 잡는 동안 다시 맞춘다.
        InvalidateArrangement();
        return ScrollToPlace();
    }

    if (reveals_ > 0) {
        --reveals_;
        return ScrollToFound();
    }

    if (follows_ && scroll_->GetScrollOffset() < end) {
        scroll_->ScrollToEnd();
    }

    return arranged;
}

} // namespace rocks::editor
