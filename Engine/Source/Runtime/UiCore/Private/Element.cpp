#include "FlowDirectionRevision.h"

#include <UiCore/Element.h>
#include <UiCore/NavigationConfig.h>
#include <UiCore/CacheRoot.h>
#include <UiCore/Styles/CoreStyles.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Platform/Fatal.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogElementText{"UiCore.ElementText"};
constexpr LogCategory LogElementPaint{"UiCore.ElementPaint"};
// OnDemand가 자르는 넘침의 최소 폭이다(UE SWidget::CalculateCullingAndClippingRules의
// OverflowEpsilon).
constexpr float ClipOverflowEpsilon = 1.0f;

} // namespace

Element::Element(Allocator& allocator) noexcept : children_(allocator) {
}

const ElementType& Element::StaticType() noexcept {
    static const ElementType type{"Element", nullptr};
    return type;
}

const ElementType& Element::GetType() const noexcept {
    return StaticType();
}

Element::~Element() noexcept {
    // 보이기 묶음은 이 요소의 묶음 목록에 걸려 있다 — 목록이 살아 있을 때 푼다.
    UnbindVisibility();
    for (usize i = 0; i < children_.Size(); ++i) {
        children_[i]->parent_ = nullptr;
        // 밖에서 쥔 팝업 층(툴팁 루트 등)이 다음 호스트에 표시를 남기지 않게 끈다(48.3절).
        children_[i]->SetHostedPopupLayer(false);
    }

    if (!children_.IsEmpty()) {
        AdvanceFlowDirectionRevision();
    }
}

Result<void> Element::TryAddChild(const SharedPtr<Element>& child) noexcept {
    return TryInsertChild(children_.Size(), child);
}

void Element::MoveChildWithin(usize from, usize to) noexcept {
    if (from == to || from >= children_.Size() || to >= children_.Size()) {
        return;
    }

    auto held = Move(children_[from]);
    while (from != to) {
        const usize next = from < to ? from + 1 : from - 1;
        children_[from] = Move(children_[next]);
        from = next;
    }

    children_[to] = Move(held);
    InvalidateLayout();
}

Result<void> Element::TryInsertChild(usize index, const SharedPtr<Element>& child) noexcept {
    if (index > children_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!child || child->parent_ != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (Element* current = this; current != nullptr; current = current->parent_) {
        if (current == child.Get()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto added = children_.TryInsert(child, index);
    if (!added) {
        return added;
    }

    child->parent_ = this;
    // 새 부모의 흐름 방향을 물려받는다(계산값 cache 무효 — 47.3.2절).
    AdvanceFlowDirectionRevision();
    if (child->subtreeBindings_) {
        for (auto* ancestor = this; ancestor; ancestor = ancestor->parent_) {
            ancestor->subtreeBindings_ += child->subtreeBindings_;
        }
    }

    if (child->subtreeWithoutIntersecting_ || child->subtreeDeferred_ || child->subtreeListRows_) {
        for (auto* ancestor = this; ancestor; ancestor = ancestor->parent_) {
            ancestor->subtreeWithoutIntersecting_ += child->subtreeWithoutIntersecting_;
            ancestor->subtreeDeferred_ += child->subtreeDeferred_;
            ancestor->subtreeListRows_ += child->subtreeListRows_;
        }
    }

    // 묶음 있는 트리에 들어가면 하위 트리에 알린다(측정되지 않는 페이지도 — 21.4절).
    if (const UiHostServices* host = FindUiHostServices()) {
        child->NotifyUiHostAttached();
        host->NoteInputPathChanged();
    }

    InvalidateLayout();
    return Result<void>::Success();
}

void Element::NotifyUiHostAttached() noexcept {
    styleHost_ = nullptr;
    styleRevision_ = 0;
    textRevision_ = NotAppliedTextRevision;
    if (watchesHostAttachment_) {
        if (const UiHostServices* host = FindUiHostServices()) {
            host->NotifyAttached(*this);
        }
    }

    OnUiHostServicesChanged();
    for (usize i = 0; i < children_.Size(); ++i) {
        children_[i]->NotifyUiHostAttached();
    }
}

Result<void> Element::AttachPopupLayer(const PopupRequest& popup) noexcept {
    return parent_ ? parent_->AttachPopupLayer(popup) : Result<void>::Failure(ErrorCode::NotFound);
}

SharedPtr<Element> Element::HostedPopupOwner(const Element&) const noexcept {
    return {};
}

bool Element::IsHostedPopupLayer(const Element&) const noexcept {
    return false;
}

bool Element::HasOpenMenuLayers() const noexcept {
    return false;
}

Optional<Vec2> Element::PopupWorkAreaPoint() const noexcept {
    return {};
}

void Element::SetPopupArea(const Optional<Box2<float>>&) noexcept {
}

void Element::DismissHostedPopups() noexcept {
}

void Element::OnDescendantDetached(const Element&) noexcept {
}

bool Element::RemoveChild(Element& child) noexcept {
    for (usize i = 0; i < children_.Size(); ++i) {
        if (children_[i].Get() == &child) {
            if (child.subtreeBindings_) {
                for (auto* ancestor = this; ancestor; ancestor = ancestor->parent_) {
                    ancestor->subtreeBindings_ -= child.subtreeBindings_;
                }
            }

            if (child.subtreeWithoutIntersecting_ || child.subtreeDeferred_ ||
                child.subtreeListRows_) {
                for (auto* ancestor = this; ancestor; ancestor = ancestor->parent_) {
                    ancestor->subtreeWithoutIntersecting_ -= child.subtreeWithoutIntersecting_;
                    ancestor->subtreeDeferred_ -= child.subtreeDeferred_;
                    ancestor->subtreeListRows_ -= child.subtreeListRows_;
                }
            }

            auto detached = Move(children_[i]);
            child.parent_ = nullptr;
            // 팝업 층 표시는 붙어 있는 동안만이다(48.3절). 떼인 뒤 끄므로 지연 수는 자기 것만
            // 바뀐다.
            child.SetHostedPopupLayer(false);
            AdvanceFlowDirectionRevision();
            (void)children_.TryRemoveAt(i);
            InvalidateLayout();
            NoteInputPathChanged();
            for (auto* host = this; host; host = host->parent_) {
                host->OnDescendantDetached(*detached);
            }

            return true;
        }
    }

    return false;
}

Result<void> Element::WrapAttachedChild(Element& child,
                                        const SharedPtr<Element>& wrapper) noexcept {
    auto* parent = child.parent_;
    // 호스트가 팝업 층으로 표시한 child는 감싸지 않는다 — 호스트의 층 기록(Overlay 팝업 목록)이
    // child를 직접 가리키므로 wrapper를 끼우면 기록과 트리가 어긋난다(48.3절).
    if (!parent || !wrapper || wrapper->parent_ || wrapper->ChildCount() ||
        parent->IsWithin(*wrapper) || wrapper.Get() == &child || child.hostedPopup_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (auto& entry : parent->children_) {
        if (entry.Get() != &child) {
            continue;
        }

        auto attached = wrapper->children_.TryPushBack(entry);
        if (!attached) {
            return attached;
        }

        for (auto* ancestor = parent; ancestor; ancestor = ancestor->parent_) {
            ancestor->subtreeBindings_ += wrapper->subtreeBindings_;
            ancestor->subtreeWithoutIntersecting_ += wrapper->subtreeWithoutIntersecting_;
            ancestor->subtreeDeferred_ += wrapper->subtreeDeferred_;
            ancestor->subtreeListRows_ += wrapper->subtreeListRows_;
        }

        wrapper->subtreeBindings_ += child.subtreeBindings_;
        wrapper->subtreeWithoutIntersecting_ += child.subtreeWithoutIntersecting_;
        wrapper->subtreeDeferred_ += child.subtreeDeferred_;
        wrapper->subtreeListRows_ += child.subtreeListRows_;
        child.parent_ = wrapper.Get();
        wrapper->parent_ = parent;
        AdvanceFlowDirectionRevision();
        entry = wrapper;
        parent->InvalidateLayout();
        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

bool Element::IsWithin(const Element& root) const noexcept {
    for (const auto* current = this; current; current = current->Parent()) {
        if (current == &root) {
            return true;
        }
    }

    return false;
}

bool Element::IsInputPathActive(const Element& root, bool pointer,
                                bool requireEnabled) const noexcept {
    for (const Element* current = this; current; current = current->parent_) {
        const auto visibility = current->visibility_;
        if ((requireEnabled && !current->enabled_) || visibility == Visibility::Hidden ||
            visibility == Visibility::Collapsed ||
            (pointer && visibility == Visibility::HitTestInvisible)) {
            return false;
        }

        if (current == &root) {
            return true;
        }

        const auto* parent = current->parent_;
        if (parent) {
            // 포인터 경로는 hit 판정이 걷는 자식(그리기 자식 — 20.4절), 키 경로는 활성 자식이다.
            const auto active = pointer ? parent->HitTestChildren() : parent->ActiveChildren();
            if (active.Size() != parent->ChildCount()) {
                bool found = false;
                for (const auto& child : active) {
                    if (child.Get() == current) {
                        found = true;
                        break;
                    }
                }

                if (!found) {
                    return false;
                }
            }
        }
    }

    return false;
}

Element* Element::Parent() const noexcept {
    return parent_;
}

usize Element::ChildCount() const noexcept {
    return children_.Size();
}

Element* Element::ChildAt(usize index) const noexcept {
    return index < children_.Size() ? children_[index].Get() : nullptr;
}

Span<const SharedPtr<Element>> Element::ActiveChildren() const noexcept {
    return children_.View();
}

float Element::RelativeLayoutScale() const noexcept {
    return 1.0f;
}

float Element::MeasuredLayoutScale() const noexcept {
    return measuredScale_;
}

SharedPtr<Element> Element::ChildRefAt(usize index) const noexcept {
    return index < children_.Size() ? children_[index] : SharedPtr<Element>();
}

SharedPtr<Element> Element::FindChild(const Element* child) const noexcept {
    for (usize i = 0; i < children_.Size(); ++i) {
        if (children_[i].Get() == child) {
            return children_[i];
        }
    }

    return {};
}

PointerReply Element::OnTouchPan(const PointerEvent&, Vec2) noexcept {
    return {};
}

void Element::OnPointerReleaseInPath(const PointerEvent&) noexcept {
}

PointerReply Element::OnPreviewPointerDown(const PointerEvent&) noexcept {
    return {};
}

input::WindowRegion Element::GetWindowRegion() const noexcept {
    return input::WindowRegion::Client;
}

void Element::SetCursorOverride(input::MouseCursor cursor) noexcept {
    cursorOverride_ = static_cast<uint8>(cursor);
}

void Element::ResetCursorOverride() noexcept {
    cursorOverride_ = NoCursorOverride;
}

input::MouseCursor Element::ResolveMouseCursor(Vec2 position) const noexcept {
    for (auto* node = this; node; node = node->Parent()) {
        if (node->cursorOverride_ != NoCursorOverride) {
            return static_cast<input::MouseCursor>(node->cursorOverride_);
        }

        auto cursor = node->QueryMouseCursor(position);
        if (cursor != input::MouseCursor::Arrow) {
            return cursor;
        }
    }

    return input::MouseCursor::Arrow;
}

void Element::OnMouseEnter(uint32) noexcept {
}

void Element::OnMouseLeave(uint32) noexcept {
}

void Element::OnChildHoverChanged(Element&) noexcept {
}

input::MouseCursor Element::QueryMouseCursor(Vec2) const noexcept {
    return input::MouseCursor::Arrow;
}

PointerReply Element::OnPointerEvent(const PointerEvent&) noexcept {
    return {};
}

void Element::OnPointerCaptureLost(PointerSource, uint32, uint32) noexcept {
}

bool Element::IsInteractable() const noexcept {
    return false;
}

bool Element::SupportsKeyboardFocus() const noexcept {
    return false;
}

PointerReply Element::OnDragDetected(const PointerEvent&) noexcept {
    return {};
}

void Element::OnDragEnter(const DragEvent&) noexcept {
}

void Element::OnDragLeave(const DragEvent&) noexcept {
}

DragOverReply Element::OnDragOver(const DragEvent&) noexcept {
    return DragOverReply::Unhandled;
}

bool Element::OnDrop(const DragEvent&) noexcept {
    return false;
}

bool Element::CanAcceptDragCandidate(const DragOperation&) const noexcept {
    return false;
}

void Element::OnDropHintChanged(DropHintState) noexcept {
}

bool Element::IsTabStop() const noexcept {
    return true;
}

SharedPtr<Element> Element::FocusDelegate() const noexcept {
    return {};
}

bool Element::OnPreviewKeyChord(uint32 user, const input::InputEvent& event, KeyChord) noexcept {
    return OnPreviewKeyDown(user, event);
}

bool Element::OnPreviewKeyDown(uint32, const input::InputEvent&) noexcept {
    return false;
}

KeyReply Element::OnKeyEvent(const KeyEvent& key) noexcept {
    // UE SWidget::OnKeyDown(415–427행): 초점 받을 수 있는 요소는 navigation 키를 navigation으로
    // 바꾼다.
    if (key.input.type == input::InputEventType::KeyDown && key.navigation &&
        SupportsKeyboardFocus()) {
        return KeyReply::Navigate(*key.navigation);
    }

    return KeyReply::Unhandled();
}

void Element::ApplyStyles(const UiHostServices&) noexcept {
}

void Element::ApplyTextContext(const UiHostServices&) noexcept {
}

Result<void> Element::ResolveDisplayText(const Text& text, String& out) const noexcept {
    if (!text.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const UiHostServices* host = FindUiHostServices();
    if (host != nullptr && !host->TextContext().IsValid()) {
        platform::Fatal("A display text was resolved under a UI host without a text context "
                        "provider");
    }

    auto resolved =
        ResolveText(text, host != nullptr ? host->TextContext() : TextContextSnapshot::Source());
    if (resolved) {
        return out.TryAssign(resolved.Value().value.View());
    }

    // 실패를 숨기지 않는다: Error를 남기고 원문 패턴을 담는다(9.2절 — `{Count}`가 보이는 상태).
    Log::Error(LogElementText, "A display text could not be resolved: {Error}",
               ErrorCodeName(resolved.Error()));
    auto stored = out.TryAssign(text.SourcePattern());
    if (!stored) {
        return stored;
    }

    return Result<void>::Failure(resolved.Error());
}

void Element::OnUiHostServicesChanged() noexcept {
}

void Element::WatchHostAttachment() noexcept {
    watchesHostAttachment_ = true;
}

NavigationBoundary Element::OnNavigation(uint32, FocusDirection direction) noexcept {
    return GetNavigationRule(direction);
}

KeyReply Element::SendGamepadButton(uint32 user, input::GamepadButton button,
                                    bool pressed) noexcept {
    const auto& config = NavigationConfig::Default();
    const auto event = pressed ? input::InputEvent::KeyDown(input::Key::None)
                               : input::InputEvent::KeyUp(input::Key::None);
    KeyChord chord;
    chord.gamepad = button;
    const KeyEvent key{user, event, chord,
                       pressed ? config.DirectionFromGamepad(button) : Optional<FocusDirection>{},
                       config.ActionFromGamepad(button)};
    return OnKeyEvent(key);
}

KeyReply Element::SendKey(uint32 user, const input::InputEvent& event,
                          const KeyChord& chord) noexcept {
    const auto& config = NavigationConfig::Default();
    const KeyEvent key{user, event, chord, config.DirectionFromKey(event, chord),
                       config.ActionFromKey(event)};
    return OnKeyEvent(key);
}

void Element::OnKeyCancelled(uint32, input::Key) noexcept {
}

void Element::OnFocusReceived(uint32) noexcept {
}

void Element::OnFocusLost(uint32) noexcept {
}

void Element::OnFocusWithinChanged(uint32, bool) noexcept {
}

void Element::OnFocusMovedWithin(uint32, const Element&) noexcept {
}

void Element::OnFocusHolderEnabledChanged(uint32, bool) noexcept {
}

void Element::OnTextInputOwnerChanged(uint32, bool) noexcept {
}

bool Element::OnTextInputRecord(uint32, uint32) noexcept {
    return false;
}

Result<void> Element::OnPaint(PaintList&, int32) const noexcept {
    return Result<void>::Success();
}

void Element::SetFocusOutlineVisible(bool visible) noexcept {
    const bool before = focusOutlines_ != 0;
    if (visible) {
        focusOutlines_ = focusOutlines_ == NumericLimits<uint8>::Max()
                             ? focusOutlines_
                             : static_cast<uint8>(focusOutlines_ + 1);
    } else if (focusOutlines_ != 0) {
        --focusOutlines_;
    }

    if (before != (focusOutlines_ != 0)) {
        InvalidatePaint();
    }
}

Vec2 Element::MeasureForWidth(float) noexcept {
    return GetDesiredSize();
}

Vec2 Element::MeasureFillingWidth(float width) noexcept {
    return MeasureForWidth(width);
}

Optional<bool> Element::OnQueryShowFocus(FocusCause) const noexcept {
    return {};
}

bool Element::IsFocusOutlineVisible() const noexcept {
    return focusOutlines_ != 0;
}

const StyleBrush* Element::FocusOutlineBrush() const noexcept {
    return &FocusOutlineStyle();
}

Result<void> Element::PaintOverlayPass(PaintList& list, int32 layer) const noexcept {
    auto overlay = OnPaintOverlay(list, layer);
    if (!overlay || focusOutlines_ == 0) {
        return overlay;
    }

    const StyleBrush* brush = FocusOutlineBrush();
    if (!brush || brush->mode == BrushMode::None) {
        return overlay;
    }

    // 내용 위에 요소 크기 그대로 그린다(UE SWidget::Paint의 초점 brush).
    return list.TryAddBrush(geometry_, brush->Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

Result<void> Element::OnPaintOverlay(PaintList&, int32) const noexcept {
    return Result<void>::Success();
}

Result<void> Element::Paint(PaintList& list, int32 layer) const noexcept {
    // 이 그리기 전에 들어온 지연 항목은 바깥 진입이 푼다(UE BeginDeferredGroup).
    const usize firstContent = list.deferred_.Size();
    const usize firstPopup = list.deferredPopups_.Size();
    const InheritedPaint base{list.opacity_, list.foreground_, list.disabled_, false,
                              list.pixelSnap_};
    int32 highest = layer;
    auto painted = PaintSubtree(list, layer, highest, nullptr, false);
    if (!painted) {
        // 다음 그리기에 이 그리기의 항목이 남지 않게 되돌린다(48.3절).
        (void)list.deferred_.TryResize(firstContent);
        (void)list.deferredPopups_.TryResize(firstPopup);
        return painted;
    }

    return PaintDeferredQueue(list, firstContent, firstPopup, highest, nullptr, base);
}

bool Element::IsPaintDeferred() const noexcept {
    return GetPaintDeferral() != PaintDeferral::None;
}

PaintDeferral Element::GetPaintDeferral() const noexcept {
    return hostedPopup_ ? PaintDeferral::Popup : paintDeferral_;
}

void Element::SetPaintDeferral(PaintDeferral deferral) noexcept {
    const PaintDeferral before = GetPaintDeferral();
    paintDeferral_ = deferral;
    NotePaintDeferralChanged(before);
}

void Element::SetHostedPopupLayer(bool hosted) noexcept {
    const PaintDeferral before = GetPaintDeferral();
    hostedPopup_ = hosted;
    NotePaintDeferralChanged(before);
}

void Element::NotePaintDeferralChanged(PaintDeferral before) noexcept {
    const PaintDeferral after = GetPaintDeferral();
    if (before == after) {
        return;
    }

    if ((before == PaintDeferral::None) != (after == PaintDeferral::None)) {
        AdjustDeferredCount(after != PaintDeferral::None);
    }

    InvalidatePaintPlan();
    NoteInputPathChanged();
}

void Element::AdjustDeferredCount(bool added) noexcept {
    for (auto* current = this; current; current = current->parent_) {
        if (added) {
            ++current->subtreeDeferred_;
        } else {
            --current->subtreeDeferred_;
        }
    }
}

usize Element::SubtreeListRows() const noexcept {
    return subtreeListRows_;
}

void Element::NoteListRow(bool attached) noexcept {
    for (auto* current = this; current; current = current->parent_) {
        if (attached) {
            ++current->subtreeListRows_;
        } else {
            --current->subtreeListRows_;
        }
    }
}

Result<void> Element::QueueDeferredDescendants(PaintList& list) const noexcept {
    for (const auto& child : DeferredPaintChildren()) {
        const Visibility visibility = child->visibility_;
        if (child->subtreeDeferred_ == 0 || visibility == Visibility::Hidden ||
            visibility == Visibility::Collapsed) {
            continue;
        }

        auto queued = child->IsPaintDeferred() ? list.QueueDeferredPaint(*child)
                                               : child->QueueDeferredDescendants(list);
        if (!queued) {
            return queued;
        }
    }

    return Result<void>::Success();
}

Result<Element::InheritedPaint>
Element::InheritedPaintFrom(const Element& root, const InheritedPaint& base,
                            const ThemeColors& theme) const noexcept {
    if (!parent_ || this == &root) {
        return Result<InheritedPaint>::Failure(ErrorCode::InvalidArgument);
    }

    InheritedPaint state = base;
    if (parent_ != &root) {
        auto above = parent_->InheritedPaintFrom(root, base, theme);
        if (!above) {
            return above;
        }

        state = above.Value();
    }

    // 부모가 자식에게 물려주는 값이다(PaintSubtree와 같은 규칙).
    const Element& parent = *parent_;
    state.opacity *= parent.renderOpacity_;
    state.disabled = state.disabled || !parent.enabled_;
    state.foreground = parent.ResolveForeground(theme, state.foreground, state.disabled);
    state.everyFrame = state.everyFrame || parent.IsVolatile();
    state.pixelSnap = parent.ResolvePixelSnap(state.pixelSnap);
    return Result<InheritedPaint>::Success(state);
}

Result<void> Element::PaintDeferredQueue(PaintList& list, usize firstContent, usize firstPopup,
                                         int32& highest, CacheRoot* cache,
                                         const InheritedPaint& base) const noexcept {
    // 두 단계다(48.3절): 내용 항목을 먼저 다 풀고, 비었을 때만 다음 팝업 층 하나를 푼다. 크기를
    // 매 회 다시 읽는다 — 풀다가 들어온 지연이 끝에 붙어 이어 풀린다(UE PaintDeferred).
    usize content = firstContent;
    usize popup = firstPopup;
    Result<void> result = Result<void>::Success();
    while (result) {
        const Element* element = nullptr;
        if (content < list.deferred_.Size()) {
            element = list.deferred_[content++];
        } else if (popup < list.deferredPopups_.Size()) {
            element = list.deferredPopups_[popup++];
        } else {
            break;
        }

        result = PaintDeferredEntry(list, *element, highest, cache, base);
    }

    // 성공·실패 모두 진입 길이로 되돌린다 — 다음 그리기에 옛 항목이 남지 않는다.
    (void)list.deferred_.TryResize(firstContent);
    (void)list.deferredPopups_.TryResize(firstPopup);
    return result;
}

Result<void> Element::PaintDeferredEntry(PaintList& list, const Element& element, int32& highest,
                                         CacheRoot* cache,
                                         const InheritedPaint& base) const noexcept {
    // 진입 요소 자신이 지연 요소면 위에서 받은 상태 그대로다.
    auto inherited = &element == this ? Result<InheritedPaint>::Success(base)
                                      : element.InheritedPaintFrom(*this, base, list.Theme());
    if (!inherited) {
        Log::Error(LogElementPaint,
                   "Deferred paint of a {Type} element is not inside the painted tree",
                   element.GetType().name);
        return Result<void>::Failure(inherited.Error());
    }

    if (highest == NumericLimits<int32>::Max()) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    const InheritedPaint& state = inherited.Value();
    const float opacity = list.opacity_;
    const LinearColor foreground = list.foreground_;
    const bool disabled = list.disabled_;
    const bool pixelSnap = list.pixelSnap_;
    list.opacity_ = state.opacity;
    list.foreground_ = state.foreground;
    list.disabled_ = state.disabled;
    list.pixelSnap_ = state.pixelSnap;
    list.resolvingDeferred_ = &element;
    const usize entry = cache ? cache->next_.Size() : 0;
    int32 painted = highest + 1;
    auto result = element.PaintSubtree(list, highest + 1, painted, cache, state.everyFrame);
    list.resolvingDeferred_ = nullptr;
    list.opacity_ = opacity;
    list.foreground_ = foreground;
    list.disabled_ = disabled;
    list.pixelSnap_ = pixelSnap;
    if (!result) {
        return result;
    }

    // 지연 뿌리 항목은 부모 본문이 없다 — CacheRoot가 상속 상태를 조상 사슬로 다시 구한다.
    if (cache && cache->next_.Size() > entry) {
        cache->MarkDeferredRoot(entry);
    }

    highest = highest > painted ? highest : painted;
    return Result<void>::Success();
}

bool Element::StartsPaintLayer(usize, usize) const noexcept {
    return false;
}

CacheRoot* Element::LocalPaintCache() const noexcept {
    return nullptr;
}

Result<void> Element::PaintSubtree(PaintList& list, int32 layer, int32& highest, CacheRoot* cache,
                                   bool inheritedVolatile) const noexcept {
    highest = layer;
    if (visibility_ == Visibility::Hidden || visibility_ == Visibility::Collapsed) {
        return Result<void>::Success();
    }

    // 지연 요소는 자리에서 넣기만 하고, 창 그리기 진입이 풀 때 그린다(48.3절).
    if (IsPaintDeferred()) {
        if (list.resolvingDeferred_ != this) {
            return list.QueueDeferredPaint(*this);
        }

        list.resolvingDeferred_ = nullptr;
    }

    // 지역 캐시는 창 좌표(항등 기록 공간) 목록에서만 쓴다. 보관 표면 공간 기록(45.7절 SH-F2)은
    // 자식을 직접 기록한다: 한 지역 캐시가 창과 표면 공간을 오가며 매 프레임 다시 만들어지지
    // 않게(Content 그림자는 자식을 창과 마스크에 둘 다 그린다).
    if (!cache && !inheritedVolatile && list.recordSpace_ == AffineTransform2D{}) {
        if (auto* local = LocalPaintCache()) {
            // 지역 캐시도 바깥 테마·전경색으로 기록한다(달라지면 Update가 전체를 다시 만든다).
            if (&local->scratch_.Theme() != &list.Theme() ||
                local->scratch_.ThemeRevision() != list.ThemeRevision()) {
                local->SetTheme(&list.Theme(), list.ThemeRevision());
            }

            // 벡터 brush resolver도 바깥 목록의 것을 쓴다(바뀌면 지역 기록을 다시 만든다 — 17.2절).
            if (local->scratch_.GetVectorImageResolver() != list.GetVectorImageResolver()) {
                local->SetVectorImageResolver(list.GetVectorImageResolver());
            }

            // 프레임 시각도 바깥 목록의 것이다(20.3절).
            local->SetFrameTime(list.GetFrameTime());

            // 지역 cache는 지연을 풀지 않는다. 기록을 붙인 뒤 하위 트리의 지연 요소를 받는 목록에
            // 넣는다(48.3절 — cache를 재사용하는 프레임에도).
            local->SetResolvesDeferred(false);
            auto updated =
                local->Update(*this, layer, list.foreground_, list.disabled_, list.pixelSnap_);
            if (!updated) {
                return updated;
            }

            highest = local->HighestLayer();
            auto appended = list.TryAppendRecorded(local->List().Boxes(), local->List().Pools());
            if (!appended || subtreeDeferred_ == 0) {
                return appended;
            }

            return QueueDeferredDescendants(list);
        }
    }

    const ElementClipping clipping = GetEffectiveClipping();
    const bool clips = clipping != ElementClipping::Inherit;
    if (clips) {
        PaintList::ClipOptions options;
        options.intersect = clipping != ElementClipping::ClipToBoundsWithoutIntersecting;
        options.always = clipping == ElementClipping::ClipToBoundsAlways;
        auto clipped = list.PushClip(ClipGeometry(), options);
        if (!clipped) {
            return clipped;
        }
    }

    const usize entry = cache ? cache->next_.Size() : 0;
    const float parentOpacity = list.opacity_;
    const LinearColor parentForeground = list.foreground_;
    const bool parentDisabled = list.disabled_;
    const bool parentPixelSnap = list.pixelSnap_;
    list.opacity_ *= renderOpacity_;
    list.disabled_ = parentDisabled || !enabled_;
    list.foreground_ = ResolveForeground(list.Theme(), parentForeground, list.disabled_);
    // 맞춤은 자기 그림부터 받는다(UE SWidget::Paint가 OnPaint 전에 Push한다).
    list.pixelSnap_ = ResolvePixelSnap(parentPixelSnap);
    // 창 cache를 다시 만드는 중이면 바뀌지 않은 CachePanel 가지는 앞 기록을 옮겨 쓴다(53.10.2절).
    // 물려받은 값과 clip을 모두 쌓은 뒤라 기록해 둔 값과 바로 비교할 수 있다.
    CacheRoot* panel = cache ? LocalPaintCache() : nullptr;
    bool reused = false;
    auto result = Result<void>::Success();
    if (panel) {
        auto moved = cache->ReuseBranch(*this, *panel, layer, inheritedVolatile, highest);
        if (moved) {
            reused = moved.Value();
        } else {
            result = Result<void>::Failure(moved.Error());
        }
    }

    if (result && !reused) {
        result = PaintContents(list, layer, highest, cache, inheritedVolatile || IsVolatile());
    }

    list.opacity_ = parentOpacity;
    list.foreground_ = parentForeground;
    list.disabled_ = parentDisabled;
    list.pixelSnap_ = parentPixelSnap;
    if (cache && result) {
        cache->next_[entry].subtreeEnd = cache->next_.Size();
        if (panel) {
            cache->PlaceBranch(*this, *panel, entry);
        }
    }

    if (clips) {
        list.PopClip();
    }

    return result;
}

Span<const SharedPtr<Element>> Element::PaintChildren() const noexcept {
    return ActiveChildren();
}

Span<const SharedPtr<Element>> Element::DeferredPaintChildren() const noexcept {
    return PaintChildren();
}

Span<const SharedPtr<Element>> Element::HitTestChildren() const noexcept {
    return PaintChildren();
}

Result<void> Element::PaintContents(PaintList& list, int32 layer, int32& highest, CacheRoot* cache,
                                    bool inheritedVolatile) const noexcept {
    auto includeLayers = [&](usize first) noexcept {
        const auto boxes = list.Boxes();
        for (usize i = first; i < boxes.Size(); ++i) {
            highest = highest > boxes[i].layer ? highest : boxes[i].layer;
        }
    };

    const usize body = cache ? cache->next_.Size() : 0;
    const usize first = list.Boxes().Size();
    auto painted = cache ? cache->Record(*this, layer, false, inheritedVolatile, highest)
                         : OnPaint(list, layer);
    if (!painted) {
        return painted;
    }

    if (!cache) {
        includeLayers(first);
        if (list.Boxes().Size() > first) {
            ++list.paintingElements_;
        }
    }

    const auto children = PaintChildren();
    usize previous = children.Size();
    for (usize i = 0; i < children.Size(); ++i) {
        const Visibility visibility = children[i]->GetVisibility();
        if (visibility == Visibility::Hidden || visibility == Visibility::Collapsed) {
            continue;
        }

        int32 childLayer = highest;
        if (previous != children.Size() && StartsPaintLayer(previous, i)) {
            if (childLayer == NumericLimits<int32>::Max()) {
                return Result<void>::Failure(ErrorCode::Overflow);
            }

            ++childLayer;
        }

        const usize childBody = cache ? cache->next_.Size() : 0;
        auto result =
            children[i]->PaintSubtree(list, childLayer, highest, cache, inheritedVolatile);
        if (!result) {
            return result;
        }

        // 지연한 자식은 항목을 남기지 않는다(풀 때 기록된다).
        if (cache && cache->next_.Size() > childBody) {
            cache->next_[childBody].parentBody = body;
            cache->next_[cache->next_.Size() - 1].parentBody = body;
        }

        previous = i;
    }

    const usize overlayStart = list.Boxes().Size();
    auto overlay = cache ? cache->Record(*this, highest, true, inheritedVolatile, highest)
                         : PaintOverlayPass(list, highest);
    if (!overlay) {
        return overlay;
    }

    if (!cache) {
        includeLayers(overlayStart);
    }

    return Result<void>::Success();
}

uint64 Element::PaintPlanRevision() const noexcept {
    return planRevision_;
}

uint64 Element::SubtreePaintRevision() const noexcept {
    return subtreePaintRevision_;
}

void Element::NoteInputPathChanged() const noexcept {
    // 호스트가 없는 떨어진 트리는 끄는 세션과 무관하다(아무것도 하지 않는다).
    if (const UiHostServices* host = FindUiHostServices()) {
        host->NoteInputPathChanged();
    }
}

WidgetSurface* Element::GetWidgetSurface() noexcept {
    return nullptr;
}

void Element::SetGeometry(const Geometry& geometry) noexcept {
    const auto resolved =
        hasRenderTransform_ ? geometry.MakeChild(geometry.size, {}, renderTransform_, renderPivot_)
                            : geometry;
    if (geometry_ != resolved) {
        geometry_ = resolved;
        (void)MarkPaintPlanDirty();
    }

    // OnDemand 넘침 판정(48.2.1절): 원하는 크기와 할당 크기 모두 로컬 배치 단위다.
    const Vec2 desired = GetDesiredSize();
    const bool overflow = desired.x - ClipOverflowEpsilon > geometry.size.x ||
                          desired.y - ClipOverflowEpsilon > geometry.size.y;
    if (overflow != clipOverflow_) {
        clipOverflow_ = overflow;
        if (clipping_ == ElementClipping::OnDemand) {
            (void)MarkPaintPlanDirty();
            NoteInputPathChanged();
        }
    }

    arrangeDirty_ = true;
}

Result<void> Element::SetRenderTransform(const AffineTransform2D& transform, Vec2 pivot) noexcept {
    if (!pivot.IsFinite() || !math::IsFinite(transform.m00) || !math::IsFinite(transform.m01) ||
        !math::IsFinite(transform.m10) || !math::IsFinite(transform.m11) ||
        !math::IsFinite(transform.tx) || !math::IsFinite(transform.ty)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (hasRenderTransform_ && transform == renderTransform_ && pivot == renderPivot_) {
        return Result<void>::Success();
    }

    InvalidateArrangement();
    renderTransform_ = transform;
    renderPivot_ = pivot;
    hasRenderTransform_ = true;
    return Result<void>::Success();
}

void Element::ClearRenderTransform() noexcept {
    if (!hasRenderTransform_) {
        return;
    }

    hasRenderTransform_ = false;
    InvalidateArrangement();
}

Result<void> Element::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return Result<void>::Success();
}

Result<void> Element::Prepass(float scale) noexcept {
    if (!math::IsFinite(scale) || scale <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 스타일이 바뀌었거나 처음 측정이면 활성 집합의 스타일을 받는다(20.11절). 측정이 깨끗해도 먼저
    // 본다 — 깨끗한 하위 트리가 다른 집합의 앱으로 옮겨지거나(창 사이 탭 이동) 루트로 다시 붙을 수
    // 있다. 받으면 자기와 자식을 다시 측정한다(자식도 같은 확인을 한다).
    if (const UiHostServices* host = FindUiHostServices()) {
        const uint64 revision = host->StyleRevision();
        if (revision != styleRevision_ || host != styleHost_) {
            styleRevision_ = revision;
            styleHost_ = host;
            ApplyStyles(*host);
            layoutDirty_ = true;
            measureChildren_ = true;
        }

        // 해석 문맥도 같은 규칙이다(Docs/Design/Localization 9.2a절 — 언어가 바뀌면 문구를 다시
        // 풀고 다시 잰다). 문맥이 그대로여도 글꼴 언어가 바뀌면 표지가 오른다(9.3절 LZ3f1).
        const uint64 textEpoch = host->TextEpoch();
        if (textEpoch != textRevision_) {
            textRevision_ = textEpoch;
            ApplyTextContext(*host);
            layoutDirty_ = true;
            measureChildren_ = true;
        }
    }

    if (!layoutDirty_ && !measureChildren_ && measuredScale_ == scale) {
        return Result<void>::Success();
    }

    arrangeDirty_ = true;
    ForgetMeasurements();
    if (scale != measuredScale_) {
        layoutDirty_ = true;
        (void)MarkPaintPlanDirty();
    }

    if (visibility_ == Visibility::Collapsed) {
        desiredSize_ = {};
        measuredScale_ = scale;
        layoutDirty_ = false;
        measureChildren_ = false;
        return Result<void>::Success();
    }

    const float childScale = scale * RelativeLayoutScale();
    for (const auto& child : ActiveChildren()) {
        auto measured = child->Prepass(childScale);
        if (!measured) {
            return measured;
        }

        // FitBox처럼 자식을 다른 배율로도 측정하는 경우가 있어 부모가 마지막으로 본 값과 비교한다.
        if (child->desiredSeenByParent_ != child->desiredSize_) {
            child->desiredSeenByParent_ = child->desiredSize_;
            layoutDirty_ = true;
        }
    }

    measureChildren_ = false;
    if (!layoutDirty_) {
        return Result<void>::Success();
    }

    const Vec2 desired = ComputeDesiredSize(scale);
    if (!desired.IsFinite() || desired.x < 0 || desired.y < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    desiredSize_ = desired;
    measuredScale_ = scale;
    layoutDirty_ = false;
    return Result<void>::Success();
}

Element& Element::MarkLayoutDirty() noexcept {
    layoutDirty_ = true;
    for (Element* current = parent_; current; current = current->parent_) {
        current->measureChildren_ = true;
    }

    (void)MarkArrangementDirty();
    return MarkPaintPlanDirty();
}

void Element::InvalidateLayout() noexcept {
    MarkLayoutDirty().CountInvalidation(InvalidationReason::Layout);
}

void Element::CountInvalidation(InvalidationReason reason) const noexcept {
    if (const UiHostServices* host = GetUiHostServices()) {
        host->NoteInvalidation(reason);
    }
}

void Element::InvalidateStyles() noexcept {
    styleHost_ = nullptr;
    InvalidateLayout();
}

Result<void> Element::ArrangeIfNeeded(const Geometry& geometry) noexcept {
    // 흐름 방향이 바뀌면(조상 선호·부모 바뀜·culture) 기하가 같아도 자식 자리가 달라진다(47.3.2절).
    const FlowDirection flow = ComputeFlowDirection();
    if (!arrangeDirty_ && allotted_ == geometry && arrangedFlow_ == flow) {
        return Result<void>::Success();
    }

    auto result = Arrange(geometry);
    if (result) {
        allotted_ = geometry;
        arrangeDirty_ = false;
        arrangedFlow_ = flow;
    }

    return result;
}

Element& Element::MarkPaintDirty() noexcept {
    ++paintRevision_;
    Element* root = this;
    for (auto* p = this; p; p = p->parent_) {
        ++p->subtreePaintRevision_;
        root = p;
    }

    return *root;
}

void Element::InvalidatePaint() noexcept {
    MarkPaintDirty().CountInvalidation(InvalidationReason::Paint);
}

Element& Element::MarkPaintPlanDirty() noexcept {
    Element* root = this;
    for (auto* p = this; p; p = p->parent_) {
        ++p->planRevision_;
        root = p;
    }

    return *root;
}

void Element::InvalidatePaintPlan() noexcept {
    MarkPaintPlanDirty().CountInvalidation(InvalidationReason::PaintPlan);
}

Element& Element::MarkArrangementDirty() noexcept {
    for (auto* p = this; p; p = p->parent_) {
        p->arrangeDirty_ = true;
        p->ForgetMeasurements();
    }

    return MarkPaintDirty();
}

void Element::InvalidateArrangement() noexcept {
    MarkArrangementDirty().CountInvalidation(InvalidationReason::Arrangement);
}

void Element::InvalidateVolatility() noexcept {
    Element* root = this;
    for (auto* p = this; p; p = p->parent_) {
        ++p->volatilityRevision_;
        root = p;
    }

    root->CountInvalidation(InvalidationReason::Volatility);
}

// volatile 여부 변경은 그 Element만 Paint로 무효화한다(UE SWidget::Invalidate — Volatility는
// PaintAndVolatility, SWidget.cpp 1317–1359행). 형제를 다시 그리지 않도록 그리기 계획은 그대로
// 둔다(Docs/Design/UiToolkit 20.12절 UV2).
void Element::SetVolatile(bool enabled) noexcept {
    if (volatile_ != enabled) {
        volatile_ = enabled;
        InvalidateVolatility();
        (void)MarkPaintDirty();
    }
}

Result<void> Element::SetRenderOpacity(float opacity) noexcept {
    if (!math::IsFinite(opacity) || opacity < 0 || opacity > 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (renderOpacity_ != opacity) {
        renderOpacity_ = opacity;
        // 캐시는 부모 본문을 통해 누적 알파가 달라진 자식만 다시 기록한다.
        InvalidatePaint();
    }

    return Result<void>::Success();
}

float Element::GetRenderOpacity() const noexcept {
    return renderOpacity_;
}

Result<void> Element::SetForegroundColor(ColorRef color) noexcept {
    if (!color.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (foregroundColor_ != color) {
        foregroundColor_ = color;
        // 캐시는 부모 본문을 통해 상속 전경색이 달라진 자식만 다시 기록한다.
        InvalidatePaint();
    }

    return Result<void>::Success();
}

ColorRef Element::GetForegroundColor() const noexcept {
    return foregroundColor_;
}

Result<void> Element::SetInheritedForeground(ColorRef color) noexcept {
    if (!color.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (inheritedForeground_ != color) {
        inheritedForeground_ = color;
        InvalidatePaint();
    }

    return Result<void>::Success();
}

ColorRef Element::GetInheritedForeground() const noexcept {
    return inheritedForeground_;
}

ColorRef Element::PaintForegroundColor(bool) const noexcept {
    return GetForegroundColor();
}

LinearColor Element::ResolveForeground(const ThemeColors& theme, LinearColor inherited,
                                       bool disabled) const noexcept {
    const LinearColor given = inheritedForeground_.Resolve(theme, {inherited, inherited});
    return PaintForegroundColor(disabled).Resolve(theme, {given, given});
}

void Element::SetForceVolatile(bool enabled) noexcept {
    if (forceVolatile_ != enabled) {
        forceVolatile_ = enabled;
        InvalidateVolatility();
        (void)MarkPaintDirty();
    }
}

bool Element::IsVolatile() const noexcept {
    return volatile_ || forceVolatile_;
}

Vec2 Element::GetDesiredSize() const noexcept {
    return desiredSize_;
}

Vec2 Element::ComputeDesiredSize(float) const noexcept {
    return {};
}

const Geometry& Element::GetGeometry() const noexcept {
    return geometry_;
}

void Element::SetVisibility(Visibility visibility) noexcept {
    UnbindVisibility();
    ApplyVisibility(visibility);
}

void Element::ApplyVisibility(Visibility visibility) noexcept {
    if (visibility_ == visibility) {
        return;
    }

    const bool collapsedChanged =
        (visibility_ == Visibility::Collapsed) != (visibility == Visibility::Collapsed);
    visibility_ = visibility;
    if (collapsedChanged && parent_) {
        // 크기가 0인 자식도 접으면 슬롯 간격과 줄바꿈에서 빠진다.
        (void)parent_->MarkLayoutDirty();
    }

    if (collapsedChanged) {
        InvalidateLayout();
    } else {
        // 숨긴 요소도 보일 때와 같이 잰다. 다시 재지 않고 배치와 그리기만 다시 한다.
        (void)MarkPaintPlanDirty();
        InvalidateArrangement();
    }

    NoteInputPathChanged();
}

Visibility Element::GetVisibility() const noexcept {
    return visibility_;
}

void Element::SetEnabled(bool enabled) noexcept {
    UnbindEnabled();
    ApplyEnabled(enabled);
}

void Element::ApplyEnabled(bool enabled) noexcept {
    if (enabled_ == enabled) {
        return;
    }

    enabled_ = enabled;
    InvalidatePaintPlan();
    NoteInputPathChanged();
}

bool Element::IsEnabled() const noexcept {
    return enabled_;
}

void Element::SetClipping(ElementClipping clipping) noexcept {
    if (clipping_ == clipping) {
        return;
    }

    const bool onDemand =
        clipping_ == ElementClipping::OnDemand || clipping == ElementClipping::OnDemand;
    const bool counted = CountsWithoutIntersecting();
    clipping_ = clipping;
    if (counted != CountsWithoutIntersecting()) {
        AdjustWithoutIntersectingCount(!counted);
    }

    if (onDemand) {
        (void)MarkArrangementDirty();
    }

    InvalidatePaintPlan();
    NoteInputPathChanged();
}

ElementClipping Element::GetClipping() const noexcept {
    return clipping_;
}

bool Element::HasClipWithoutIntersectingInSubtree() const noexcept {
    return subtreeWithoutIntersecting_ != 0;
}

bool Element::CountsWithoutIntersecting() const noexcept {
    return !clipBarrier_ && clipping_ == ElementClipping::ClipToBoundsWithoutIntersecting;
}

void Element::AdjustWithoutIntersectingCount(bool added) noexcept {
    for (auto* current = this; current; current = current->parent_) {
        if (added) {
            ++current->subtreeWithoutIntersecting_;
        } else {
            --current->subtreeWithoutIntersecting_;
        }
    }
}

ElementClipping Element::GetEffectiveClipping() const noexcept {
    if (clipBarrier_) {
        return ElementClipping::ClipToBoundsAlways;
    }

    if (clipping_ != ElementClipping::OnDemand) {
        return clipping_;
    }

    return clipOverflow_ ? ElementClipping::ClipToBounds : ElementClipping::Inherit;
}

void Element::SetClipBarrier(bool barrier) noexcept {
    if (clipBarrier_ == barrier) {
        return;
    }

    const bool counted = CountsWithoutIntersecting();
    clipBarrier_ = barrier;
    if (counted != CountsWithoutIntersecting()) {
        AdjustWithoutIntersectingCount(!counted);
    }

    InvalidatePaintPlan();
    NoteInputPathChanged();
}

void Element::SetClipToBounds(bool enabled) noexcept {
    SetClipping(enabled ? ElementClipping::ClipToBounds : ElementClipping::Inherit);
}

void Element::SetFlowDirectionPreference(FlowDirectionPreference preference) noexcept {
    if (flowPreference_ == preference) {
        return;
    }

    flowPreference_ = preference;
    // 계산값이 바뀐 자손은 ArrangeIfNeeded가 흐름 방향을 비교해 다시 배치한다.
    AdvanceFlowDirectionRevision();
    InvalidateArrangement();
}

FlowDirectionPreference Element::GetFlowDirectionPreference() const noexcept {
    return flowPreference_;
}

FlowDirection Element::ComputeFlowDirection() const noexcept {
    const uint32 revision = CurrentFlowDirectionRevision();
    if (flowCacheRevision_ == revision) {
        return flowCache_;
    }

    FlowDirection flow = FlowDirection::LeftToRight;
    switch (flowPreference_) {
    case FlowDirectionPreference::LeftToRight:
        flow = FlowDirection::LeftToRight;
        break;
    case FlowDirectionPreference::RightToLeft:
        flow = FlowDirection::RightToLeft;
        break;
    case FlowDirectionPreference::Culture:
        flow = GetLocalizedLayoutDirection();
        break;
    case FlowDirectionPreference::Inherit:
        // 부모 계산값도 cache되므로 배치 전체에서 Element마다 한 번만 계산한다.
        flow = parent_ ? parent_->ComputeFlowDirection() : RootFlowDirection();
        break;
    }

    flowCache_ = flow;
    flowCacheRevision_ = revision;
    return flow;
}

FlowDirection Element::SlotFlowDirection() const noexcept {
    return ComputeFlowDirection();
}

Geometry Element::ClipGeometry() const noexcept {
    return geometry_;
}

bool Element::ClipsToBounds() const noexcept {
    return GetEffectiveClipping() != ElementClipping::Inherit;
}

void Element::SetPixelSnapping(PixelSnapping snapping) noexcept {
    if (pixelSnapping_ == snapping) {
        return;
    }

    // 활성 상태처럼 상속 그리기 상태라 캐시 기록을 다시 만든다(CacheRoot 항목이 기록 때 값을 든다).
    pixelSnapping_ = snapping;
    InvalidatePaintPlan();
}

PixelSnapping Element::GetPixelSnapping() const noexcept {
    return pixelSnapping_;
}

bool Element::ResolvePixelSnap(bool inherited) const noexcept {
    return pixelSnapping_ == PixelSnapping::Inherit ? inherited
                                                    : pixelSnapping_ == PixelSnapping::SnapToPixel;
}

Element* Element::HitTest(Vec2 position, bool ignoreEnabled) noexcept {
    Element* hit = HitTestVisible(position);
    if (!hit || ignoreEnabled) {
        return hit;
    }

    // 이 요소에서 맞은 요소로 내려가는 경로의 첫 비활성 요소 앞에서 자른다(UE GetBubblePath
    // 235–246행). 올라가며 마지막에 본 비활성 요소가 이 요소에 가장 가깝다.
    Element* highest = nullptr;
    for (Element* current = hit; current; current = current->parent_) {
        if (!current->enabled_) {
            highest = current;
        }

        if (current == this) {
            break;
        }
    }

    if (!highest) {
        return hit;
    }

    return highest == this ? nullptr : highest->parent_;
}

Result<void> Element::PushDeferredHit(Element& element, Array<Element*>& content,
                                      Array<Element*>& popups) noexcept {
    return element.GetPaintDeferral() == PaintDeferral::Popup ? popups.TryPushBack(&element)
                                                              : content.TryPushBack(&element);
}

Result<void> Element::CollectDeferredHits(Array<Element*>& content,
                                          Array<Element*>& popups) const noexcept {
    for (const auto& child : HitTestChildren()) {
        const Visibility visibility = child->visibility_;
        if (child->subtreeDeferred_ == 0 || visibility == Visibility::Hidden ||
            visibility == Visibility::Collapsed || visibility == Visibility::HitTestInvisible) {
            continue;
        }

        auto collected = child->IsPaintDeferred() ? PushDeferredHit(*child, content, popups)
                                                  : child->CollectDeferredHits(content, popups);
        if (!collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

Element* Element::HitTestVisible(Vec2 position) noexcept {
    // 지연 요소는 창 내용 위에 그린 순서대로 그려진다(48.3절). 그리기와 같은 두 단계 대기열(내용
    // 항목을 먼저 다, 비면 다음 팝업 층 하나 — 그 안에서 만난 것은 단계별 끝에)로 그린 순서를
    // 만들어 뒤에서부터(위부터) 시험한 뒤 보통 재귀를 한다. 보통 재귀는 지연 요소를 제자리에서
    // 건너뛴다.
    if (subtreeDeferred_ != 0) {
        Allocator& allocator = children_.GetAllocator();
        Array<Element*> content(allocator);
        Array<Element*> popups(allocator);
        Array<Element*> queue(allocator);
        auto collected = IsPaintDeferred() ? PushDeferredHit(*this, content, popups)
                                           : CollectDeferredHits(content, popups);
        usize nextContent = 0;
        usize nextPopup = 0;
        while (collected) {
            Element* next = nullptr;
            if (nextContent < content.Size()) {
                next = content[nextContent++];
            } else if (nextPopup < popups.Size()) {
                next = popups[nextPopup++];
            } else {
                break;
            }

            collected = queue.TryPushBack(next);
            if (collected) {
                collected = next->CollectDeferredHits(content, popups);
            }
        }

        if (!collected) {
            Log::Error(LogElementPaint,
                       "Deferred elements are not hit tested; the hit queue failed: {Error}",
                       ErrorCodeName(collected.Error()));
        } else {
            for (usize i = queue.Size(); i > 0; --i) {
                HitClip clip;
                clip.deferredRoot = queue[i - 1];
                if (Element* hit = queue[i - 1]->HitTestWithin(position, clip)) {
                    return hit;
                }
            }
        }
    }

    return HitTestWithin(position, HitClip{});
}

Element* Element::HitTestWithin(Vec2 position, const HitClip& clip) noexcept {
    if (visibility_ == Visibility::Hidden || visibility_ == Visibility::Collapsed ||
        visibility_ == Visibility::HitTestInvisible) {
        return nullptr;
    }

    // 지연 요소는 제자리가 아니라 대기열에서 시험한다(HitTestVisible — 48.3절).
    if (IsPaintDeferred() && clip.deferredRoot != this) {
        return nullptr;
    }

    // 장벽 밖의 점은 이 하위 트리 어디에도 맞지 않는다(들어온 clip은 장벽 안이다).
    if (!clip.insideBarrier) {
        return nullptr;
    }

    // HitGrid::Record와 같은 규칙이다(48.2.4절). 요소 자신은 들어온 clip으로 판정하고, 자기 clip은
    // 자식에게만 건다.
    const ElementClipping clipping = GetEffectiveClipping();
    HitClip inner = clip;
    if (clipping != ElementClipping::Inherit) {
        const bool inside = ClipGeometry().Contains(position);
        if (clipping == ElementClipping::ClipToBoundsWithoutIntersecting) {
            inner.insideClip = clip.insideBarrier && inside;
        } else {
            inner.insideClip = clip.insideClip && inside;
        }

        if (clipping == ElementClipping::ClipToBoundsAlways) {
            inner.insideBarrier = inner.insideClip;
        }
    }

    // hit grid와 같은 자식·순서다(20.4절 — 뒤에 그린 것이 위). 점이 자식 clip 밖이어도 장벽 안이면
    // 교차 없는 자손이 그려진 자리에서 맞을 수 있어 내려간다(하위 트리에 그런 요소가 없으면 버린다
    // — HitGrid의 culling과 같다).
    const bool descend =
        inner.insideClip || (inner.insideBarrier && subtreeWithoutIntersecting_ != 0);
    if (descend) {
        const auto children = HitTestChildren();
        for (usize i = children.Size(); i > 0; --i) {
            if (Element* hit = children[i - 1]->HitTestWithin(position, inner)) {
                return hit;
            }
        }
    }

    return clip.insideClip && visibility_ == Visibility::Visible && geometry_.Contains(position)
               ? this
               : nullptr;
}

} // namespace rocks::ui
