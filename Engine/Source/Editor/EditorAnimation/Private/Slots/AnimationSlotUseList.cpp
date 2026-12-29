#include "AnimationSlotUseList.h"

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

#include <Base/InitializerList.h>

namespace rocks::editor {

namespace animation_slot_use_list {

constexpr float RowHeight = 22.0f;
constexpr float Gap = 4.0f;
// 이름, 종류, 까닭의 칸이 나누는 몫이다.
constexpr float NameShare = 2.0f;
constexpr float KindShare = 1.0f;
constexpr float ReasonShare = 1.0f;

constexpr TextLiteral StepsText =
    Loc("AnimationSlots.Uses.Steps",
        "Add the new slot, change these assets to use it, and then change or delete the old slot. "
        "Double-click an asset to open it.",
        {.note = "Shown above the assets that keep an animation slot from being renamed or "
                 "deleted."});
constexpr TextLiteral NoneLeftText =
    Loc("AnimationSlots.Uses.NoneLeft",
        "None of these assets uses the slot any more. Click Retry to make the change.");
constexpr TextLiteral ContentText = Loc("AnimationSlots.Uses.Content", "Uses the slot");
constexpr TextLiteral SavedFileText =
    Loc("AnimationSlots.Uses.SavedFile", "Needs saving",
        {.note = "The asset no longer uses the slot, but its saved file still does."});
constexpr TextLiteral SaveText = Loc("AnimationSlots.Uses.Save", "Save Listed",
                                     {.note = "Button. It saves the assets that need saving."});
constexpr TextLiteral RetryText =
    Loc("AnimationSlots.Uses.Retry", "Retry",
        {.note = "Button. It tries the blocked change of the animation slots again."});
constexpr TextLiteral CloseText = Loc("AnimationSlots.Uses.Close", "Close");

ui::StackSlot Cell(float share) noexcept {
    ui::StackSlot slot = ui::Fill(share);
    slot.before = Gap;
    slot.after = Gap;
    slot.alignment = ui::StackAlignment::Center;
    return slot;
}

} // namespace animation_slot_use_list

AnimationSlotUseList::AnimationSlotUseList(Allocator& allocator,
                                           SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), rows_(allocator) {
}

AnimationSlotUseList::~AnimationSlotUseList() noexcept = default;

Result<void> AnimationSlotUseList::Initialize(Calls&& calls) noexcept {
    using namespace animation_slot_use_list;
    if (list_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !calls.onOpened.IsBound() || !calls.onSaved.IsBound() ||
        !calls.onRetried.IsBound() || !calls.onClosed.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto title =
        ui::MakePlainLabel(allocator_, shaper_, ui::BlankIfEmpty(Text()), ui::NormalFontSize);
    auto steps = ui::MakePlainLabel(allocator_, shaper_, Text(StepsText), ui::NormalFontSize);
    auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_,
                                                 static_cast<ui::TableRowSource&>(*this));
    auto buttons = MakeButtons();
    if (!column || !title || !steps || !list || !buttons) {
        return Result<void>::Failure(!title     ? title.Error()
                                     : !steps   ? steps.Error()
                                     : !buttons ? buttons.Error()
                                                : ErrorCode::OutOfMemory);
    }

    steps.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    auto ready = title.Value()->SetLayoutOptions(0, text::TextAlignment::Left, true);
    ready =
        ready ? steps.Value()->SetLayoutOptions(0, text::TextAlignment::Left, true) : Move(ready);
    ready = ready ? list.Value()->SetRowHeight(RowHeight) : Move(ready);
    const ui::StackSlot text{.before = Gap, .after = Gap, .crossBefore = Gap, .crossAfter = Gap};
    ready = ready ? column.Value()->TryAddSlot(title.Value(), text) : Move(ready);
    ready = ready ? column.Value()->TryAddSlot(steps.Value(), text) : Move(ready);
    ready = ready ? column.Value()->TryAddSlot(list.Value(), ui::Fill(1.0f)) : Move(ready);
    ready = ready ? column.Value()->TryAddSlot(buttons.Value(), text) : Move(ready);
    ready = ready ? TryAddChild(column.Value()) : Move(ready);
    if (!ready) {
        return ready;
    }

    calls_ = Move(calls);
    column_ = Move(column.Value());
    title_ = Move(title.Value());
    steps_ = Move(steps.Value());
    list_ = Move(list.Value());
    list_->SetSelectionMode(ui::ListSelectionMode::Single);
    list_->SetOnItemDoubleClicked(Delegate<void(uint64)>::CreateLambda([this](uint64 key) noexcept {
        if (key != 0 && key <= rows_.Size()) {
            // 여는 동안 줄이 바뀔 수 있다.
            const AssetId asset = rows_[key - 1].asset;
            const TypeId type = rows_[key - 1].type;
            calls_.onOpened.ExecuteIfBound(asset, type);
        }
    }));
    SetVisibility(ui::Visibility::Collapsed);
    return ready;
}

Result<SharedPtr<ui::StackPanel>> AnimationSlotUseList::MakeButtons() noexcept {
    using namespace animation_slot_use_list;
    using Made = Result<SharedPtr<ui::StackPanel>>;
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    if (!row) {
        return row;
    }

    struct Button {
        SharedPtr<ui::ActionButton>& button;
        const TextLiteral& text;
        Delegate<void()> Calls::* call;
    };
    const Button buttons[] = {{save_, SaveText, &Calls::onSaved},
                              {retry_, RetryText, &Calls::onRetried},
                              {close_, CloseText, &Calls::onClosed}};
    for (const Button& made : buttons) {
        auto button = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper_);
        if (!button) {
            return Made::Failure(button.Error());
        }

        made.button = Move(button.Value());
        auto ready = made.button->Initialize(
            {.text = Text(made.text),
             .onClicked = Delegate<void()>::CreateLambda(
                 [this, call = made.call]() noexcept { (calls_.*call).ExecuteIfBound(); })});
        ready = ready ? row.Value()->TryAddSlot(made.button, {.after = Gap}) : Move(ready);
        if (!ready) {
            return Made::Failure(ready.Error());
        }
    }

    return row;
}

void AnimationSlotUseList::Release() noexcept {
    if (list_) {
        list_->SetOnItemDoubleClicked({});
        Hide();
    }

    calls_ = {};
}

Result<void> AnimationSlotUseList::Show(const Text& title, Array<Row>&& rows,
                                        bool canSave) noexcept {
    using namespace animation_slot_use_list;
    if (!list_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto shown = ui::BindPlainLabel(*title_, shaper_, title, ui::NormalFontSize);
    shown = shown ? ui::BindPlainLabel(*steps_, shaper_,
                                       Text(rows.IsEmpty() ? NoneLeftText : StepsText),
                                       ui::NormalFontSize)
                  : Move(shown);
    if (!shown) {
        return shown;
    }

    bool needsSaving = false;
    for (const Row& row : rows) {
        needsSaving = needsSaving || row.reason == AnimationSlotUseReason::SavedFile;
    }

    rows_ = Move(rows);
    save_->SetEnabled(canSave && needsSaving);
    list_->Refresh();
    SetVisibility(ui::Visibility::Visible);
    return Result<void>::Success();
}

void AnimationSlotUseList::Hide() noexcept {
    rows_.Clear();
    list_->Refresh();
    SetVisibility(ui::Visibility::Collapsed);
}

bool AnimationSlotUseList::IsShown() const noexcept {
    return list_ && GetVisibility() == ui::Visibility::Visible;
}

// ---- 줄 ----

uint32 AnimationSlotUseList::RootCount() const noexcept {
    return static_cast<uint32>(rows_.Size());
}

uint64 AnimationSlotUseList::RootKey(uint32 index) const noexcept {
    // 0은 빈 키다.
    return static_cast<uint64>(index) + 1;
}

Result<SharedPtr<ui::Element>> AnimationSlotUseList::CreateRow(Allocator& allocator) noexcept {
    using namespace animation_slot_use_list;
    using Made = Result<SharedPtr<ui::Element>>;
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    if (!row) {
        return Made::Failure(row.Error());
    }

    for (const float share : {NameShare, KindShare, ReasonShare}) {
        auto label = SharedPtr<ui::TextLabel>::TryMake(allocator, allocator);
        if (!label) {
            return Made::Failure(label.Error());
        }

        auto ready = ui::EnableEllipsis(*label.Value(), allocator, shaper_, ui::NormalFontSize);
        ready = ready ? row.Value()->TryAddSlot(label.Value(), Cell(share)) : Move(ready);
        if (!ready) {
            return Made::Failure(ready.Error());
        }
    }

    return Made::Success(SharedPtr<ui::Element>(row.Value()));
}

Result<void> AnimationSlotUseList::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    using namespace animation_slot_use_list;
    if (item.key == 0 || item.key > rows_.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const Row& shown = rows_[item.key - 1];
    const Text reason(shown.reason == AnimationSlotUseReason::Content ? ContentText
                                                                      : SavedFileText);
    const Text* const cells[] = {&shown.name, &shown.kind, &reason};
    for (usize at = 0; at < row.ChildCount(); ++at) {
        auto bound = ui::BindPlainLabel(ui::StaticElementCast<ui::TextLabel>(*row.ChildAt(at)),
                                        shaper_, ui::BlankIfEmpty(*cells[at]), ui::NormalFontSize);
        if (!bound) {
            return bound;
        }
    }

    return Result<void>::Success();
}

// ---- 배치 ----

Vec2 AnimationSlotUseList::ComputeDesiredSize(float) const noexcept {
    return column_ ? column_->GetDesiredSize() : Vec2{};
}

Result<void> AnimationSlotUseList::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return column_ ? column_->ArrangeIfNeeded(
                         geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                   : Result<void>::Success();
}

} // namespace rocks::editor
