#include "AssistantTranscript.h"

#include "AssistantActionsCard.h"
#include "AssistantAnswer.h"
#include "AssistantBubble.h"
#include "AssistantChangesCard.h"
#include "AssistantChatList.h"
#include "AssistantDecisionRow.h"
#include "AssistantNoticeCard.h"
#include "AssistantPlanCard.h"
#include "AssistantStyle.h"
#include "AssistantThought.h"
#include "AssistantTranscriptRow.h"
#include "AssistantTurnTools.h"
#include "AssistantWorking.h"

#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Geometry.h>
#include <UiCore/SlotPlacement.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/RichText/RichText.h>

namespace rocks::editor {

namespace {

constexpr float TurnToolsGap = 8.0f;
constexpr float ToEndSize = 30.0f;
constexpr float ToEndMargin = 10.0f;
// 찾은 글이 보이는 자리의 위아래 여백이다(위쪽에는 찾기 칸이 떠 있다). 밖이면 창의 이 몫만큼 아래로
// 옮긴다.
constexpr float FoundMargin = 56.0f;
constexpr float FoundPlace = 0.35f;
// 옮긴 자리에 새로 만든 행이 놓인 뒤 다시 맞추는 수다.
constexpr uint32 RevealPasses = 4;
// 키의 아래쪽 bit에 블록의 종류를 담는다. 항목 번호는 1부터라 블록의 키는 WorkingKey보다 크다.
constexpr uint32 KindBits = 4;
constexpr uint64 WorkingKey = 0;

} // namespace

uint64 AssistantTranscript::Block::Key() const noexcept {
    return (first << KindBits) | static_cast<uint64>(kind);
}

AssistantTranscript::AssistantTranscript(Allocator& allocator, AssistantView& view) noexcept
    : Element(allocator), view_(view), plan_(allocator), next_(allocator), kept_(allocator),
      finder_(allocator) {
}

AssistantTranscript::~AssistantTranscript() noexcept = default;

Result<void> AssistantTranscript::Build() noexcept {
    AssistantParts& parts = view_.parts;
    root_ = parts.Make<ui::Overlay>();
    list_ = parts.Make<AssistantChatList>(static_cast<ui::TableRowSource&>(*this));
    working_ = parts.Make<AssistantWorking>(view_);
    // 바탕은 유리가 될 수 있도록 단추 밖의 틀이 그린다.
    ui::ButtonStyle toEndStyle = AssistantStyle::FilledButton(
        ui::ThemeSlot::Dropdown, ui::ThemeSlot::Hover, ToEndSize * 0.5f);
    toEndStyle.normal = ui::StyleBrush::None();
    auto toEnd =
        parts.ButtonOf(parts.Icon(assistant_icons::ToEnd, AssistantStyle::IconSize,
                                  ui::ColorRef{ui::ColorSource::Foreground}),
                       toEndStyle, Delegate<void()>::CreateRaw(this, &AssistantTranscript::Follow));
    toEnd_ =
        parts.Box(ui::StyleBrush::RoundedBox(ui::ThemeSlot::Dropdown, ToEndSize * 0.5f), {}, toEnd);
    const Text toEndName = Loc("EditorAgent.Transcript.ToEnd", "Go to the newest message");
    parts.Name(toEnd, toEndName);
    parts.ToolTip(toEnd, toEndName);
    if (!parts.IsGood()) {
        return parts.Take();
    }

    toEnd->SetDesiredSize({ToEndSize, ToEndSize});
    PlaceToEnd();
    ApplyLook();
    parts.Check(working_->Build());
    working_->SetVisibility(ui::Visibility::Collapsed);
    parts.Check(list_->Build());
    parts.Check(root_->TryAddSlot(list_, 0));
    parts.Check(root_->TryAddSlot(toEnd_, 1));
    parts.Check(TryAddChild(root_));
    ShowToEnd();
    return parts.Take();
}

void AssistantTranscript::Clear() noexcept {
    list_->ReleaseAllRows();
    // 항목 번호는 대화마다 1부터라 다른 대화의 높이를 쓰면 안 된다.
    list_->InvalidateRowHeights();
    plan_.Clear();
    kept_.Clear();
    finder_.SetText({});
    place_.Reset();
    holds_ = false;
    reveals_ = false;
    working_->SetVisibility(ui::Visibility::Collapsed);
    list_->SetPlace({});
    Follow();
}

Result<void> AssistantTranscript::PlanBlocks(const AgentChat& chat,
                                             Array<Block>& out) const noexcept {
    const Span<const AgentChatEntry> entries = chat.Entries();
    Result<void> planned = Result<void>::Success();
    // 차례는 항목과 같은 순서라 나란히 걷는다. 대화가 길면 차례마다 처음부터 찾는 비용이 크다.
    const Span<const AgentChatTurn> turns = chat.Turns();
    usize walked = 0;
    bool answered = false;
    // 다시 보내는 단추들이 켜지고 꺼지는 때다.
    const uint64 may = view_.actions.MaySend() ? 1 : 0;
    // 다시 잇는 단추가 말하는 상태다.
    const uint64 link = static_cast<uint64>(view_.actions.EditorLink());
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
            block.signature = HashCombine(HashCombine(entry.revision, may), link);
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

        while (walked < turns.Size() && turns[walked].number < turn) {
            ++walked;
        }

        const AgentChatTurn* const done =
            walked < turns.Size() && turns[walked].number == turn ? &turns[walked] : nullptr;
        // 답이 오기 전에 멈췄거나 에디터가 닫힌 차례도 왜 답이 없는지 말하고 다시 보낼 수 있다.
        const bool cut = done != nullptr && (done->state == AgentChatTurnState::Stopped ||
                                             done->state == AgentChatTurnState::Interrupted);
        if (planned && done != nullptr && !done->IsOpen() && (answered || cut)) {
            Block tools;
            tools.kind = Kind::TurnTools;
            tools.first = turn;
            tools.signature = may;
            planned = out.TryPushBack(Move(tools));
        }

        answered = false;
    }

    // 도구 사이의 짧은 틈에 접혔다 펴지지 않도록 카드가 차례가 도는지를 본다.
    if (planned && !out.IsEmpty() && out.Last().kind == Kind::Actions && chat.IsWorking()) {
        out.Last().signature = HashCombine(out.Last().signature, 1);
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

Optional<usize> AssistantTranscript::FindBlock(uint64 key) const noexcept {
    // 최근 것을 찾는 일이 많다.
    for (usize index = plan_.Size(); index > 0; --index) {
        if (plan_[index - 1].Key() == key) {
            return index - 1;
        }
    }

    return {};
}

AssistantTranscript::Kept* AssistantTranscript::FindKept(uint64 key) noexcept {
    for (Kept& kept : kept_) {
        if (kept.key == key) {
            return &kept;
        }
    }

    return nullptr;
}

AssistantBlock* AssistantTranscript::BlockAt(usize index) const noexcept {
    for (const Kept& kept : kept_) {
        if (kept.key == plan_[index].Key()) {
            return kept.element.Get();
        }
    }

    return nullptr;
}

Result<SharedPtr<AssistantBlock>> AssistantTranscript::Prepare(const Block& block,
                                                               const AgentChat& chat) noexcept {
    using Prepared = Result<SharedPtr<AssistantBlock>>;
    Kept* kept = FindKept(block.Key());
    if (kept != nullptr && kept->signature == block.signature) {
        return Prepared::Success(kept->element);
    }

    SharedPtr<AssistantBlock> element = kept != nullptr ? kept->element : Make(block);
    if (kept == nullptr) {
        if (!element) {
            return Prepared::Failure(view_.parts.Take().Error());
        }

        if (auto built = element->Build(); !built) {
            return Prepared::Failure(built.Error());
        }
    }

    if (auto shown = element->Refresh(chat); !shown) {
        return Prepared::Failure(shown.Error());
    }

    if (kept != nullptr) {
        kept->signature = block.signature;
    } else {
        // 만들다 실패한 것은 남기지 않는다. 다음에 처음부터 다시 만든다.
        auto stored = kept_.TryPushBack(
            Kept{.key = block.Key(), .signature = block.signature, .element = element});
        if (!stored) {
            return Prepared::Failure(stored.Error());
        }

        kept = &kept_[kept_.Size() - 1];
    }

    // 바뀐 글은 칠한 것이 지워졌다.
    if (finder_.IsFinding()) {
        Paint(*kept);
    }

    return Prepared::Success(Move(element));
}

void AssistantTranscript::TrimKept() noexcept {
    usize away = 0;
    for (const Kept& kept : kept_) {
        away += kept.left != 0 ? 1 : 0;
    }

    for (; away > KeptBlocks; --away) {
        usize oldest = kept_.Size();
        for (usize index = 0; index < kept_.Size(); ++index) {
            if (kept_[index].left != 0 &&
                (oldest == kept_.Size() || kept_[index].left < kept_[oldest].left)) {
                oldest = index;
            }
        }

        static_cast<void>(kept_.TryRemoveAt(oldest));
    }
}

Result<void> AssistantTranscript::Refresh(const AgentChat& chat) noexcept {
    AssistantParts& parts = view_.parts;
    next_.Clear();
    if (auto made = PlanBlocks(chat, next_); !made) {
        return made;
    }

    bool isSame = next_.Size() == plan_.Size();
    for (usize index = 0; isSame && index < next_.Size(); ++index) {
        isSame = next_[index].Key() == plan_[index].Key();
    }

    Array<Block> before = Move(plan_);
    plan_ = Move(next_);
    next_ = Move(before);
    if (!isSame) {
        list_->RefreshItems();
    }

    // 화면에 있는 것만 고친다. 나머지는 화면에 들어올 때 맞춘다(BindRow).
    for (usize index = kept_.Size(); index > 0; --index) {
        const uint64 key = kept_[index - 1].key;
        const Optional<usize> block = FindBlock(key);
        if (!block) {
            static_cast<void>(kept_.TryRemoveAt(index - 1));
        } else if (kept_[index - 1].left == 0) {
            if (auto shown = Prepare(plan_[*block], chat); !shown) {
                return Result<void>::Failure(shown.Error());
            }
        }
    }

    const bool works = chat.IsWorking();
    working_->SetVisibility(works ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    if (works) {
        parts.Check(working_->Refresh(chat));
    }

    if (place_) {
        ShowPlace(*place_);
        place_.Reset();
    }

    if (holds_) {
        list_->HoldPlace();
        holds_ = false;
    }

    // 새로 온 말도 센다. 사용자가 보는 자리는 옮기지 않는다.
    if (finder_.IsFinding()) {
        auto found = finder_.Update(chat.Entries(), FirstShownEntry());
        parts.Check(found ? Result<void>::Success() : Result<void>::Failure(found.Error()));
        PaintAll();
    }

    return parts.Take();
}

// ---- 자리 ----

Optional<ui::ListPlace> AssistantTranscript::Here() const noexcept {
    if (IsFollowing() || plan_.IsEmpty()) {
        return {};
    }

    ui::ListPlace place = list_->GetPlace();
    // 첫 행은 가려진 높이를 제 안에 여백으로 가진다.
    if (place.key && *place.key != RootKey(0)) {
        place.offset += insetTop_;
    }

    return place;
}

void AssistantTranscript::ShowPlace(ui::ListPlace place) noexcept {
    if (place.key && *place.key != RootKey(0)) {
        place.offset -= insetTop_;
    }

    list_->SetPlace(place);
}

ui::PointerReply AssistantTranscript::TakeWheel(const ui::PointerEvent& event) noexcept {
    return list_->OnPointerEvent(event);
}

void AssistantTranscript::GoTo(const ui::ListPlace& place) noexcept {
    place_ = place;
}

bool AssistantTranscript::IsFollowing() const noexcept {
    return list_->IsFollowingEnd();
}

void AssistantTranscript::Follow() noexcept {
    reveals_ = false;
    list_->SetFollowsEnd(true);
    // 따라가는 목록이라 실패하지 않는다.
    static_cast<void>(list_->ScrollToEnd());
    ShowToEnd();
}

void AssistantTranscript::HoldPlace() noexcept {
    holds_ = true;
}

void AssistantTranscript::ScrollPage(bool down) noexcept {
    list_->ScrollPage(down, insetTop_ + insetBottom_);
}

void AssistantTranscript::ScrollToStart() noexcept {
    static_cast<void>(list_->SetScrollOffset(0));
}

void AssistantTranscript::ShowToEnd() noexcept {
    const bool isAtEnd = IsFollowing() || list_->ScrollDistanceRemaining() < 1.0;
    toEnd_->SetVisibility(isAtEnd ? ui::Visibility::Collapsed : ui::Visibility::Visible);
}

void AssistantTranscript::PlaceToEnd() noexcept {
    view_.parts.Check(toEnd_->SetSlotPlacement({.padding = {0, 0, 0, ToEndMargin + insetBottom_},
                                                .horizontal = ui::StackAlignment::Center,
                                                .vertical = ui::StackAlignment::End}));
}

void AssistantTranscript::ApplyLook() noexcept {
    view_.parts.ApplyLook(*toEnd_, AssistantStyle::MenuGlass());
}

void AssistantTranscript::SetInsets(float top, float bottom, float find) noexcept {
    const float bar = top;
    top += find;
    if (top == insetTop_ && bottom == insetBottom_) {
        return;
    }

    // 목록의 위 끝이 가려진 만큼 창의 위로 옮겨 간다. 첫 행은 그만큼 커져 따로 맞출 것이 없다.
    const Optional<ui::ListPlace> here = top != insetTop_ ? Here() : Optional<ui::ListPlace>{};
    insetTop_ = top;
    insetBottom_ = bottom;
    if (here && here->key && *here->key != RootKey(0)) {
        ShowPlace(*here);
    }

    list_->SetRevealInsets(top, bottom);
    AssistantParts& parts = view_.parts;
    parts.Check(list_->SetScrollbarPadding({}));
    if (bar > 0 || bottom > 0) {
        Vec4 padding = list_->GetScrollbarPadding();
        padding.y += bar;
        padding.w += bottom;
        parts.Check(list_->SetScrollbarPadding(padding));
    }

    PlaceToEnd();
    // 화면에 없는 행은 들어올 때 이 여백을 받는다.
    for (usize row = 0; row < list_->RowCount(); ++row) {
        const ui::TableItem item = list_->ItemAtRow(row);
        if (item.key == WorkingKey || item.key == RootKey(0)) {
            parts.Check(BindRow(*list_->ChildAt(row), item));
        }
    }
}

// ---- 찾기 ----

uint64 AssistantTranscript::FirstShownEntry() const noexcept {
    if (list_->RowCount() == 0) {
        return 0;
    }

    // 답의 단추들은 차례의 번호를 가지므로 그 뒤의 항목을 본다.
    const Optional<usize> first = FindBlock(list_->ItemAtRow(0).key);
    for (usize index = first.ValueOr(plan_.Size()); index < plan_.Size(); ++index) {
        if (plan_[index].kind != Kind::TurnTools) {
            return plan_[index].first;
        }
    }

    return 0;
}

void AssistantTranscript::Paint(const Kept& kept) noexcept {
    Array<AssistantSaid::Part> parts(view_.parts.GetAllocator());
    // 칠하기는 꾸밈이라 못 해도 글은 보인다.
    if (kept.element->CollectSaid(parts)) {
        finder_.Paint(kept.key >> KindBits, parts.View());
    }
}

void AssistantTranscript::PaintAll() noexcept {
    for (const Kept& kept : kept_) {
        // 떼어 둔 것은 다시 붙일 때 칠한다(Prepare). 찾기를 그만두면 그때 칠하지 않으므로 모두
        // 지운다.
        if (kept.left == 0 || !finder_.IsFinding()) {
            Paint(kept);
        }
    }
}

Result<void> AssistantTranscript::Find(StringView text, const AgentChat& chat) noexcept {
    if (text == finder_.GetText()) {
        return Result<void>::Success();
    }

    finder_.SetText(text);
    const uint64 first = FirstShownEntry();
    auto found = finder_.Update(chat.Entries(), first);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    for (const Kept& kept : kept_) {
        Array<AssistantSaid::Part> parts(view_.parts.GetAllocator());
        if (found.Value() && kept.key >> KindBits == first && kept.element->CollectSaid(parts)) {
            finder_.SkipAbove(first, parts.View(),
                              list_->GetGeometry().render.Apply(Vec2{0, insetTop_}).y);
        }
    }

    PaintAll();
    if (finder_.CurrentEntry() != 0) {
        StartReveal();
    } else {
        // 그만뒀거나 없다. 맨 아래를 보고 있으면 다시 따라간다.
        list_->SetFollowsEnd(true);
    }

    return Result<void>::Success();
}

void AssistantTranscript::StepFind(bool forward) noexcept {
    if (finder_.Step(forward)) {
        PaintAll();
        StartReveal();
    }
}

void AssistantTranscript::StartReveal() noexcept {
    // 찾은 것을 보는 동안 새 글이 밀어내지 않는다.
    list_->SetFollowsEnd(false);
    reveals_ = true;
    InvalidateArrangement();
}

Optional<float> AssistantTranscript::FromTop(float y) const noexcept {
    ui::AffineTransform2D inverse;
    return list_->GetGeometry().render.TryInverse(inverse)
               ? Optional<float>(inverse.Apply(Vec2{0, y}).y)
               : Optional<float>{};
}

Result<bool> AssistantTranscript::RevealFound() noexcept {
    using Revealed = Result<bool>;
    const uint64 entry = finder_.CurrentEntry();
    for (const Kept& kept : kept_) {
        if (kept.left != 0 || kept.key >> KindBits != entry) {
            continue;
        }

        Array<AssistantSaid::Part> parts(view_.parts.GetAllocator());
        if (auto collected = kept.element->CollectSaid(parts); !collected) {
            return Revealed::Failure(collected.Error());
        }

        const Optional<Box2<float>> found = finder_.CurrentBounds(entry, parts.View());
        if (!found && !parts.IsEmpty()) {
            // 블록은 보이는데 자리를 모른다. 여기까지 데려온 것으로 충분하다.
            return Revealed::Success(false);
        }

        if (!found) {
            continue;
        }

        // 떠 있는 것에 가려지지 않은 자리에서 잰다.
        const float height =
            math::Max(0.0f, list_->GetGeometry().size.y - insetTop_ - insetBottom_);
        const float top = FromTop(found->min.y).ValueOr(0.0f) - insetTop_;
        const float bottom = FromTop(found->max.y).ValueOr(0.0f) - insetTop_;
        if (top >= FoundMargin && bottom <= height - FoundMargin) {
            return Revealed::Success(false);
        }

        const double before = list_->ScrollOffset();
        const double next =
            math::Clamp(before + top - height * FoundPlace, 0.0, list_->MaxScrollOffset());
        auto moved = list_->SetScrollOffset(next);
        return moved ? Revealed::Success(math::Abs(next - before) >= 1.0)
                     : Revealed::Failure(moved.Error());
    }

    // 화면에 없다. 그 블록으로 간 뒤 다시 맞춘다.
    for (usize index = 0; index < plan_.Size(); ++index) {
        if (plan_[index].kind != Kind::TurnTools && plan_[index].first == entry) {
            auto asked = list_->ScrollIndexIntoView(static_cast<uint32>(index),
                                                    ui::ScrollIntoViewAlignment::Start);
            return asked ? Revealed::Success(true) : Revealed::Failure(asked.Error());
        }
    }

    return Revealed::Success(false);
}

// ---- 배치 ----

Vec2 AssistantTranscript::ComputeDesiredSize(float) const noexcept {
    return root_ ? root_->GetDesiredSize() : Vec2{};
}

Result<void> AssistantTranscript::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!root_) {
        return Result<void>::Success();
    }

    ui::Application* const application = ui::Application::Find(*this);
    const bool hadFocus = application != nullptr && application->IsFocusWithin(*list_);
    const uint32 user = hadFocus ? application->LastInputUser() : 0;
    const SharedPtr<ui::Element> focused =
        hadFocus ? application->GetFocus(user) : SharedPtr<ui::Element>();
    const ui::Geometry area = geometry.MakeChild(geometry.size, {}, {}, {});
    auto arranged = root_->ArrangeIfNeeded(area);
    for (uint32 pass = 0; arranged && reveals_ && pass < RevealPasses; ++pass) {
        auto moved = RevealFound();
        if (!moved) {
            return Result<void>::Failure(moved.Error());
        }

        reveals_ = moved.Value();
        if (reveals_) {
            arranged = root_->ArrangeIfNeeded(area);
        }
    }

    // 다 맞추지 못했어도 그만둔다. 남겨 두면 사용자가 스크롤할 때마다 되돌린다.
    reveals_ = false;
    if (!arranged) {
        return arranged;
    }

    ShowToEnd();
    // 누르고 있던 블록이 화면 밖으로 나가면 초점이 사라진다. 그러면 Esc로 멈출 수 없고 Ctrl+End가
    // 듣지 않으므로 대화가 받는다.
    if (hadFocus && !application->GetFocus(user)) {
        list_->TakeFocus(user, focused);
    }

    list_->ReturnFocus();

    return Result<void>::Success();
}

// ---- TableRowSource ----

uint32 AssistantTranscript::RootCount() const noexcept {
    // 마지막 행은 일하는 중이라는 표시와 아래 여백이다.
    return static_cast<uint32>(plan_.Size()) + 1;
}

uint64 AssistantTranscript::RootKey(uint32 index) const noexcept {
    return index < plan_.Size() ? plan_[index].Key() : WorkingKey;
}

Result<SharedPtr<ui::Element>> AssistantTranscript::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<AssistantTranscriptRow>::TryMake(allocator, allocator);
    return row ? Result<SharedPtr<ui::Element>>::Success(Move(row.Value()))
               : Result<SharedPtr<ui::Element>>::Failure(row.Error());
}

Result<void> AssistantTranscript::BindRow(ui::Element& element, ui::TableItem item) noexcept {
    auto& row = static_cast<AssistantTranscriptRow&>(element);
    if (item.key == WorkingKey) {
        return row.Show(working_, AssistantStyle::BlockGap,
                        AssistantStyle::ChatMargin + insetBottom_);
    }

    const AgentChat* const chat = view_.actions.ShownChat();
    const Optional<usize> index = FindBlock(item.key);
    if (!index || chat == nullptr) {
        return row.Show({}, 0, 0);
    }

    const Block& block = plan_[*index];
    auto prepared = Prepare(block, *chat);
    if (!prepared) {
        return Result<void>::Failure(prepared.Error());
    }

    const float before = *index == 0                     ? AssistantStyle::ChatMargin + insetTop_
                         : block.kind == Kind::Bubble    ? AssistantStyle::TurnGap
                         : block.kind == Kind::TurnTools ? TurnToolsGap
                                                         : AssistantStyle::BlockGap;
    const auto* const content = ui::ElementCast<AssistantBlock>(prepared.Value().Get());
    auto shown =
        row.Show(prepared.Value(), before, 0, content != nullptr ? content->Outdent() : 0.0f);
    if (Kept* const kept = FindKept(item.key); shown && kept != nullptr) {
        kept->left = 0;
    }

    return shown;
}

void AssistantTranscript::ReleaseRow(ui::Element& element, ui::TableItem item) noexcept {
    // 떼기는 실패하지 않는다.
    static_cast<void>(static_cast<AssistantTranscriptRow&>(element).Show({}, 0, 0));
    if (Kept* const kept = FindKept(item.key); kept != nullptr) {
        kept->left = ++leaves_;
        TrimKept();
    }
}

} // namespace rocks::editor
