#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <ToolElements/Drawers/BarSection.h>
#include <ToolElements/Drawers/DrawerBar.h>
#include <ToolElements/Drawers/DrawerOverlay.h>
#include <ToolElements/ToolElementsLog.h>

namespace rocks::ui {

// 서랍 하나다. desc.id는 id 문자열을 가리킨다(Register가 복사한다).
struct DrawerBar::Entry {
    explicit Entry(Allocator& allocator) noexcept : id(allocator) {
    }

    String id;
    DrawerDesc desc;
    SharedPtr<Button> button;
    SharedPtr<Element> barContent;
    // 줄에 놓은 칸이다(구획이 없으면 단추·곁 요소 자신). 곁 요소가 없으면 뒤 칸은 null이다.
    SharedPtr<Element> buttonCell;
    SharedPtr<Element> barContentCell;
    SharedPtr<Element> content;
    SharedPtr<DrawerOverlay> overlay;
    float fraction = DrawerInitialFraction;
};

DrawerBar::DrawerBar(Allocator& allocator, SharedPtr<TextShaper> shaper,
                     const DrawerStyle& style) noexcept
    : StackPanel(allocator, StackDirection::Horizontal), allocator_(allocator),
      shaper_(Move(shaper)), style_(style), entries_(allocator) {
}

DrawerBar::~DrawerBar() noexcept {
    presses_.Stop();
    // host는 이 줄보다 오래 살 수 있다 — 붙인 몸체를 뗀다.
    for (UniquePtr<Entry>& entry : entries_) {
        Detach(*entry);
    }
}

Result<void> DrawerBar::Attach(const SharedPtr<Overlay>& host, int32 layer) noexcept {
    if (host_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!host) {
        Log::Error(LogToolElements, "A drawer bar needs a layer to place drawers on");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    host_ = host;
    layer_ = layer;
    return Result<void>::Success();
}

Result<void> DrawerBar::Register(DrawerDesc&& desc) noexcept {
    if (desc.id.IsEmpty() || desc.buttonText.IsEmpty() || !desc.makeContent.IsBound()) {
        Log::Error(LogToolElements,
                   "Drawer '{Drawer}' needs an id, button text and a content factory", desc.id);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(desc.id) != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto entry = UniquePtr<Entry>::TryMake(allocator_, allocator_);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    Entry& made = *entry.Value();
    if (auto named = made.id.TryAssign(desc.id); !named) {
        return named;
    }

    made.fraction = style_.initialFraction;
    auto button = MakeButton(desc);
    if (!button) {
        return Result<void>::Failure(button.Error());
    }

    made.button = button.Value();
    auto buttonCell = MakeCell(made.button, {}, StackAlignment::Fill);
    if (!buttonCell) {
        return Result<void>::Failure(buttonCell.Error());
    }

    made.buttonCell = Move(buttonCell.Value());
    if (desc.makeBarContent.IsBound()) {
        auto content = desc.makeBarContent.Execute();
        if (!content) {
            return Result<void>::Failure(content.Error());
        }

        if (!content.Value()) {
            Log::Error(LogToolElements, "Drawer '{Drawer}' bar content factory returned nothing",
                       desc.id);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        made.barContent = Move(content.Value());
        auto cell = MakeCell(made.barContent, style_.sectionPadding, StackAlignment::Center);
        if (!cell) {
            return Result<void>::Failure(cell.Error());
        }

        made.barContentCell = Move(cell.Value());
    }

    made.desc = Move(desc);
    made.desc.id = made.id.View();
    usize at = entries_.Size();
    while (at > 0 && entries_[at - 1]->desc.order > made.desc.order) {
        --at;
    }

    Result<void> added = TryAddSlot(made.buttonCell, StackSlot{});
    if (added && made.barContentCell) {
        added = TryAddSlot(made.barContentCell, StackSlot{});
    }

    if (!added) {
        RemoveCells(made);
        return added;
    }

    if (auto stored = entries_.TryInsert(Move(entry.Value()), at); !stored) {
        RemoveCells(made);
        return stored;
    }

    ArrangeButtons();
    return Result<void>::Success();
}

Result<void> DrawerBar::Unregister(StringView id) noexcept {
    for (usize i = 0; i < entries_.Size(); ++i) {
        Entry& entry = *entries_[i];
        if (entry.id.View() != id) {
            continue;
        }

        if (opened_ == &entry) {
            opened_ = nullptr;
            presses_.Stop();
        }

        Detach(entry);
        RemoveCells(entry);
        auto removed = entries_.TryRemoveAt(i);
        ArrangeButtons();
        return removed;
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> DrawerBar::Open(StringView id) noexcept {
    Entry* entry = Find(id);
    if (entry == nullptr) {
        Log::Warning(LogToolElements, "Drawer '{Drawer}' is not registered", id);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!host_) {
        Log::Error(LogToolElements, "Drawer '{Drawer}' cannot open before the bar is attached", id);
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (opened_ == entry) {
        return Result<void>::Success();
    }

    if (auto ready = EnsureOverlay(*entry); !ready) {
        Log::Error(LogToolElements, "Drawer '{Drawer}' could not be opened ({Error})", id,
                   ErrorCodeName(ready.Error()));
        return ready;
    }

    // 한 번에 하나다 — 앞 서랍은 내려 보낸다(UE OpenDrawer가 DismissDrawer를 먼저 부른다).
    (void)Dismiss();
    DrawerOverlay& overlay = *entry->overlay;
    if (overlay.Parent() == nullptr) {
        if (auto added = host_->TryAddSlot(entry->overlay, layer_); !added) {
            Log::Error(LogToolElements, "Drawer '{Drawer}' could not be placed ({Error})", id,
                       ErrorCodeName(added.Error()));
            return added;
        }
    }

    opened_ = entry;
    overlay.Open();
    StartObserving();
    FocusOpened(*entry);
    entry->desc.onOpened.ExecuteIfBound();
    return Result<void>::Success();
}

Result<void> DrawerBar::Toggle(StringView id) noexcept {
    if (IsOpen(id)) {
        (void)Dismiss();
        return Result<void>::Success();
    }

    return Open(id);
}

bool DrawerBar::Dismiss() noexcept {
    if (opened_ == nullptr) {
        return false;
    }

    Entry& entry = *opened_;
    opened_ = nullptr;
    presses_.Stop();
    // 몸체가 떨어지며 초점이 비기 전에 돌린다(닫기가 바로 끝나면 층에서 떨어진다).
    focus_.Restore(*this, *entry.overlay, entry.id.View());
    entry.overlay->Dismiss();
    entry.desc.onDismissed.ExecuteIfBound();
    return true;
}

void DrawerBar::CloseImmediately() noexcept {
    Entry* closing = opened_;
    opened_ = nullptr;
    presses_.Stop();
    for (UniquePtr<Entry>& entry : entries_) {
        Detach(*entry);
    }

    if (closing != nullptr) {
        closing->desc.onDismissed.ExecuteIfBound();
    }
}

void DrawerBar::ReleaseContents() noexcept {
    CloseImmediately();
    for (UniquePtr<Entry>& entry : entries_) {
        entry->overlay.Reset();
        entry->content.Reset();
    }
}

bool DrawerBar::IsOpen(StringView id) const noexcept {
    return opened_ != nullptr && opened_->id.View() == id;
}

StringView DrawerBar::OpenedId() const noexcept {
    return opened_ != nullptr ? opened_->id.View() : StringView();
}

usize DrawerBar::DrawerCount() const noexcept {
    return entries_.Size();
}

Button* DrawerBar::FindButton(StringView id) const noexcept {
    const Entry* entry = Find(id);
    return entry != nullptr ? entry->button.Get() : nullptr;
}

DrawerOverlay* DrawerBar::FindOverlay(StringView id) const noexcept {
    const Entry* entry = Find(id);
    return entry != nullptr ? entry->overlay.Get() : nullptr;
}

SharedPtr<Element> DrawerBar::FindContent(StringView id) const noexcept {
    const Entry* entry = Find(id);
    return entry != nullptr ? entry->content : SharedPtr<Element>();
}

SharedPtr<Element> DrawerBar::FindBarContent(StringView id) const noexcept {
    const Entry* entry = Find(id);
    return entry != nullptr ? entry->barContent : SharedPtr<Element>();
}

float DrawerBar::Fraction(StringView id) const noexcept {
    const Entry* entry = Find(id);
    return entry != nullptr ? entry->fraction : 0.0f;
}

Result<void> DrawerBar::SetFraction(StringView id, float fraction) noexcept {
    Entry* entry = Find(id);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!math::IsFinite(fraction)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    entry->fraction = math::Clamp(fraction, 0.0f, style_.maxFraction);
    if (entry->overlay) {
        entry->overlay->SetTargetFraction(entry->fraction);
    }

    return Result<void>::Success();
}

void DrawerBar::SetOnHeightChanged(Delegate<void(StringView, float)>&& callback) noexcept {
    onHeightChanged_ = Move(callback);
}

DrawerBar::Entry* DrawerBar::Find(StringView id) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->id.View() == id) {
            return entry.Get();
        }
    }

    return nullptr;
}

Result<SharedPtr<Button>> DrawerBar::MakeButton(const DrawerDesc& desc) noexcept {
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto label = MakeStyledLabel(allocator_, shaper_, desc.buttonText, FontStyle{});
    auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
    if (!row || !label || !button) {
        return Result<SharedPtr<Button>>::Failure(!row     ? row.Error()
                                                  : !label ? label.Error()
                                                           : button.Error());
    }

    // 아이콘(있으면)·간격·글자다(UE MakeStatusBarDrawerButton — 아이콘 16, 여백 2).
    Result<void> built = Result<void>::Success();
    if (desc.icon) {
        auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
        if (!icon) {
            return Result<SharedPtr<Button>>::Failure(icon.Error());
        }

        icon.Value()->SetDesiredSize({style_.iconSize, style_.iconSize});
        built = icon.Value()->SetStyleBrush(
            StyleBrush::SvgForeground(desc.icon.Value(), {style_.iconSize, style_.iconSize}));
        if (built) {
            built = row.Value()->TryAddSlot(icon.Value(),
                                            StackSlot{.alignment = StackAlignment::Center});
        }
    }

    if (built) {
        built = row.Value()->TryAddSlot(label.Value(),
                                        StackSlot{.before = desc.icon ? style_.iconGap : 0.0f,
                                                  .alignment = StackAlignment::Center});
    }

    if (built) {
        const Button* pressed = button.Value().Get();
        built = button.Value()->Construct(
            {.content = row.Value(),
             .style = style_.button,
             .verticalAlignment = StackAlignment::Center,
             .onClicked = Delegate<void()>::CreateLambda([this, pressed]() noexcept {
                 // 눌린 단추의 서랍을 찾는다(등록 순서가 바뀌어도 단추는 그 서랍 것이다).
                 for (UniquePtr<Entry>& entry : entries_) {
                     if (entry->button.Get() != pressed) {
                         continue;
                     }

                     if (auto toggled = Toggle(entry->id.View()); !toggled) {
                         Log::Warning(LogToolElements, "Drawer '{Drawer}' did not open ({Error})",
                                      entry->id.View(), ErrorCodeName(toggled.Error()));
                     }

                     return;
                 }
             }),
             .focusable = false});
    }

    if (built && !desc.toolTip.IsEmpty()) {
        built = SetTextToolTip(*button.Value(), allocator_, shaper_, desc.toolTip);
    }

    if (!built) {
        return Result<SharedPtr<Button>>::Failure(built.Error());
    }

    return button;
}

Result<void> DrawerBar::EnsureOverlay(Entry& entry) noexcept {
    if (entry.overlay) {
        return Result<void>::Success();
    }

    if (!entry.content) {
        auto content = entry.desc.makeContent.Execute();
        if (!content) {
            return Result<void>::Failure(content.Error());
        }

        if (!content.Value()) {
            Log::Error(LogToolElements, "Drawer '{Drawer}' content factory returned nothing",
                       entry.id.View());
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        entry.content = content.Value();
    }

    auto overlay = SharedPtr<DrawerOverlay>::TryMake(allocator_, allocator_, style_);
    if (!overlay) {
        return Result<void>::Failure(overlay.Error());
    }

    if (auto ready = overlay.Value()->Initialize(entry.content); !ready) {
        return ready;
    }

    Entry* target = &entry;
    overlay.Value()->SetTargetFraction(entry.fraction);
    overlay.Value()->SetOnDismissed(
        Delegate<void()>::CreateLambda([this, target]() noexcept { OnOverlayDismissed(*target); }));
    overlay.Value()->SetOnDismissRequested(Delegate<bool()>::CreateLambda(
        [this, target]() noexcept { return opened_ == target && Dismiss(); }));
    overlay.Value()->SetOnExtentChanged(
        Delegate<void(float)>::CreateLambda([this, target](float fraction) noexcept {
            target->fraction = fraction;
            onHeightChanged_.ExecuteIfBound(target->id.View(), fraction);
        }));
    entry.overlay = overlay.Value();
    return Result<void>::Success();
}

void DrawerBar::FinishAnimations() noexcept {
    // 닫기 끝 알림이 몸체를 층에서 뗀다(항목 목록은 바뀌지 않는다).
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->overlay) {
            entry->overlay->FinishAnimation();
        }
    }
}

Result<SharedPtr<Element>> DrawerBar::MakeCell(const SharedPtr<Element>& content, Vec4 padding,
                                               StackAlignment alignment) noexcept {
    if (!style_.section) {
        return Result<SharedPtr<Element>>::Success(content);
    }

    auto section = SharedPtr<BarSection>::TryMake(allocator_, allocator_);
    if (!section) {
        return Result<SharedPtr<Element>>::Failure(section.Error());
    }

    if (auto ready = section.Value()->Initialize({.content = content,
                                                  .background = *style_.section,
                                                  .margin = style_.sectionMargin,
                                                  .padding = padding,
                                                  .verticalAlignment = alignment});
        !ready) {
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<Element>>::Success(section.Value());
}

void DrawerBar::RemoveCells(Entry& entry) noexcept {
    (void)RemoveSlot(*entry.buttonCell);
    if (entry.barContentCell) {
        (void)RemoveSlot(*entry.barContentCell);
    }
}

void DrawerBar::ArrangeButtons() noexcept {
    // 슬롯을 모두 떼고 순서대로 다시 단다(뗀 만큼이라 할당하지 않는다).
    for (const UniquePtr<Entry>& entry : entries_) {
        RemoveCells(*entry);
    }

    // 구획은 줄 높이를 채우고 사이 간격은 구획 여백이 만든다.
    const float spacing = style_.section ? 0.0f : style_.buttonSpacing;
    const StackAlignment alignment = style_.section ? StackAlignment::Fill : StackAlignment::Center;
    bool first = true;
    const auto place = [&](const Entry& entry, const SharedPtr<Element>& cell) noexcept {
        const StackSlot slot{.before = first ? 0.0f : spacing, .alignment = alignment};
        first = false;
        if (auto added = TryAddSlot(cell, slot); !added) {
            Log::Error(LogToolElements, "Drawer '{Drawer}' button could not be placed ({Error})",
                       entry.id.View(), ErrorCodeName(added.Error()));
        }
    };
    for (const UniquePtr<Entry>& entry : entries_) {
        place(*entry, entry->buttonCell);
        if (entry->barContentCell) {
            place(*entry, entry->barContentCell);
        }
    }
}

void DrawerBar::FocusOpened(Entry& entry) noexcept {
    SharedPtr<Element> target =
        entry.desc.focus.IsBound() ? entry.desc.focus.Execute(entry.content) : SharedPtr<Element>();
    if (!target) {
        target = entry.overlay;
    }

    focus_.Take(*this, target, entry.id.View());
}

void DrawerBar::OnOverlayDismissed(Entry& entry) noexcept {
    // 닫힌 몸체는 층에서 뗀다(내용은 쥔다 — 다음에 다시 쓴다). 다시 열린 서랍이면 그대로 둔다.
    if (opened_ != &entry) {
        Detach(entry);
    }
}

void DrawerBar::Detach(Entry& entry) noexcept {
    if (!entry.overlay) {
        return;
    }

    entry.overlay->SnapClosed();
    if (Element* parent = entry.overlay->Parent()) {
        (void)parent->RemoveChild(*entry.overlay);
    }
}

void DrawerBar::DismissIfOutside(Span<const SharedPtr<Element>> path) noexcept {
    if (opened_ == nullptr) {
        return;
    }

    // 누름 경로(라우팅 전에 잡음 — 팝업 층은 연 요소로 건너감)에 서랍이나 막대가 있으면 안이다.
    // 서랍에서 연 메뉴(하위 메뉴 포함) 안 누름도 안이다 — 항목이 그 누름에서 메뉴를 닫아도 같다.
    // 그 밖의 메뉴 안 누름은 서랍 밖이다(UE는 초점이 서랍을 떠나 닫힌다).
    for (const SharedPtr<Element>& element : path) {
        if (element.Get() == this || element.Get() == opened_->overlay.Get()) {
            return;
        }
    }

    // 누름은 이미 아래 부품에 갔다(UE 초점 이동 닫기와 같은 결과).
    (void)Dismiss();
}

void DrawerBar::StartObserving() noexcept {
    presses_.Start(*this,
                   OutsidePressWatcher::Handler::CreateRaw(this, &DrawerBar::DismissIfOutside));
}

} // namespace rocks::ui
