#include <Base/NumericLimits.h>
#include <UiFramework/Layout/Overlay.h>

namespace rocks::ui {

Overlay::Overlay(Allocator& allocator) noexcept
    : Element(allocator), popups_(allocator), orders_(allocator) {
}

Result<void> Overlay::TryAddChild(const SharedPtr<Element>& child) noexcept {
    return TryAddSlot(child, orders_.IsEmpty() ? 0 : orders_[orders_.Size() - 1]);
}

Result<void> Overlay::TryAddSlot(const SharedPtr<Element>& child, int32 zOrder) noexcept {
    usize index = 0;
    while (index < orders_.Size() && orders_[index] <= zOrder) {
        ++index;
    }

    auto stored = orders_.TryInsert(zOrder, index);
    if (!stored) {
        return stored;
    }

    auto added = TryInsertChild(index, child);
    if (!added) {
        (void)orders_.TryRemoveAt(index);
    }

    return added;
}

Result<void> Overlay::AttachPopupLayer(const PopupRequest& popup) noexcept {
    if (dismissingPopups_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    auto outer = Element::AttachPopupLayer(popup);
    if (outer || outer.Error() != ErrorCode::NotFound) {
        return outer;
    }

    if (!popup.layer || !popup.anchor || !popup.close || !popup.anchor->IsWithin(*this)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto stored =
        popups_.TryPushBack({WeakPtr<Element>(popup.anchor), popup.layer.Get(), popup.close,
                             popup.layer->GetVisibility(), popup.keepWhileHidden, popup.dismissible,
                             popup.countsAsMenu});
    if (!stored) {
        return stored;
    }

    auto attached = TryAddSlot(popup.layer, NumericLimits<int32>::Max());
    if (!attached) {
        (void)popups_.TryRemoveAt(popups_.Size() - 1);
        return attached;
    }

    // 팝업 층은 창 내용의 지연 장식 위에 그리고 먼저 맞는다(Docs/Design/UiToolkit 48.3절 두
    // 단계). 표시는 층을 떼면 Element가 끈다.
    popup.layer->SetHostedPopupLayer(true);
    return attached;
}

bool Overlay::IsHostedPopupLayer(const Element& child) const noexcept {
    for (const OpenPopup& popup : popups_) {
        if (popup.layer == &child) {
            return true;
        }
    }

    return false;
}

SharedPtr<Element> Overlay::HostedPopupOwner(const Element& child) const noexcept {
    for (const OpenPopup& popup : popups_) {
        if (popup.layer == &child) {
            return popup.anchor.Lock();
        }
    }

    return {};
}

bool Overlay::HasOpenMenuLayers() const noexcept {
    for (const OpenPopup& popup : popups_) {
        if (popup.countsAsMenu) {
            return true;
        }
    }

    return false;
}

void Overlay::DismissHostedPopups() noexcept {
    if (dismissingPopups_) {
        return;
    }

    dismissingPopups_ = true;
    // 닫지 않는 층(끌기 장식)은 건너뛴다. 닫기가 다른 팝업을 함께 닫을 수 있어 뒤에서부터 보고
    // 크기를 다시 읽는다.
    usize index = popups_.Size();
    while (index > 0 && !popups_.IsEmpty()) {
        index = (index < popups_.Size() ? index : popups_.Size()) - 1;
        if (!popups_[index].dismissible) {
            continue;
        }

        const usize i = index;
        auto anchor = popups_[i].anchor.Lock();
        const auto close = popups_[i].close;
        (void)popups_.TryRemoveAt(i);
        if (anchor) {
            close(*anchor);
        }
    }

    dismissingPopups_ = false;
}

void Overlay::OnDescendantDetached(const Element& subtree) noexcept {
    // close가 중첩 메뉴를 함께 닫을 수 있으므로 현재 항목을 먼저 제거하고 크기를 다시 읽는다.
    usize limit = popups_.Size();
    while (limit && !popups_.IsEmpty()) {
        const usize i = (limit < popups_.Size() ? limit : popups_.Size()) - 1;
        limit = i;
        auto anchor = popups_[i].anchor.Lock();
        if (!anchor || popups_[i].layer == &subtree || anchor->IsWithin(subtree)) {
            const auto close = popups_[i].close;
            (void)popups_.TryRemoveAt(i);
            if (anchor) {
                close(*anchor);
            }
        }
    }
}

bool Overlay::RemoveChild(Element& child) noexcept {
    for (usize i = 0; i < ChildCount(); ++i) {
        if (ChildAt(i) == &child) {
            (void)orders_.TryRemoveAt(i);
            return Element::RemoveChild(child);
        }
    }

    return false;
}

bool Overlay::StartsPaintLayer(usize, usize) const noexcept {
    return true;
}

Vec2 Overlay::ComputeDesiredSize(float) const noexcept {
    Vec2 size{};
    for (usize i = 0; i < ChildCount(); ++i) {
        const Element* child = ChildAt(i);
        if (child->GetVisibility() != Visibility::Collapsed) {
            const Vec2 desired = child->SlotDesiredSize();
            size.x = math::Max(size.x, desired.x);
            size.y = math::Max(size.y, desired.y);
        }
    }

    return size;
}

Vec2 Overlay::MeasureForWidth(float width) noexcept {
    Vec2 size{};
    for (usize i = 0; i < ChildCount(); ++i) {
        Element* child = ChildAt(i);
        if (child->GetVisibility() != Visibility::Collapsed) {
            const Vec2 wanted =
                IsHostedPopupLayer(*child) ? child->SlotDesiredSize() : child->MeasureInSlot(width);
            size.x = math::Max(size.x, wanted.x);
            size.y = math::Max(size.y, wanted.y);
        }
    }

    return size;
}

void Overlay::SyncPopupVisibility() noexcept {
    // 닫기가 다른 팝업(하위 메뉴)을 함께 닫을 수 있어 뒤에서부터 보고, 닫은 뒤 크기를 다시 읽는다.
    usize index = popups_.Size();
    while (index > 0) {
        index = index <= popups_.Size() ? index - 1 : popups_.Size() - 1;
        const OpenPopup popup = popups_[index];
        // 키 경로(활성 자식 — 고르지 않은 탭은 빠진다)와 보이기만 본다. 비활성 anchor의 팝업은
        // 그대로 보인다(비활성 상자의 오류도 보인다).
        const SharedPtr<Element> anchor = popup.anchor.Lock();
        const bool shown = anchor && anchor->IsInputPathActive(*this, false, false);
        if (shown || popup.keepWhileHidden) {
            popup.layer->SetVisibility(shown ? popup.shown : Visibility::Collapsed);
            continue;
        }

        // 숨은 anchor의 보통 팝업(초점을 받는 메뉴)은 닫는다 — 접기만 하면 초점이 빈 층에 남는다
        // (리뷰 2026-11-28, UE는 탭 누름으로 메뉴 stack을 닫는다).
        (void)popups_.TryRemoveAt(index);
        if (anchor) {
            popup.close(*anchor);
        }
    }
}

Result<void> Overlay::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    // 배치는 트리 어디가 바뀌어도(탭 전환 포함) 루트까지 올라와 돈다 — 여기서 숨은 anchor를 본다.
    SyncPopupVisibility();
    for (usize i = 0; i < ChildCount(); ++i) {
        Element* child = ChildAt(i);
        if (child->GetVisibility() == Visibility::Collapsed) {
            continue;
        }

        // 팝업 층도 Overlay 전체를 덮는다(바깥 누름을 놓치지 않게). 화면 안 배치 경계는 따로
        // 알린다(UW7d R16).
        if (IsHostedPopupLayer(*child)) {
            child->SetPopupArea(PopupLayerArea(*child));
        }

        auto arranged = child->ArrangeInSlot(GetGeometry().MakeChild(geometry.size, {}, {}, {}));
        if (!arranged) {
            return arranged;
        }
    }

    return Result<void>::Success();
}

Optional<Box2<float>> Overlay::PopupLayerArea(const Element& child) const noexcept {
    // 팝업 층이 아니거나 허용 영역을 모르면 비운다(층 전체).
    const Geometry& host = GetGeometry();
    const Optional<Box2<float>> whole{};
    SharedPtr<Element> anchor;
    for (const OpenPopup& popup : popups_) {
        if (popup.layer == &child) {
            anchor = popup.anchor.Lock();
            break;
        }
    }

    if (!anchor) {
        return whole;
    }

    auto anchorBounds = anchor->GetGeometry().WindowBounds();
    auto hostBounds = host.WindowBounds();
    Box2<float> work;
    AffineTransform2D inverse;
    // 기준 지점은 층이 정하거나(커서 툴팁) 앵커의 왼쪽 위다 — 여러 모니터에 걸친 창에서 UE처럼
    // 앵커 왼쪽 위가 놓인 모니터를 고른다.
    const Optional<Vec2> declared = child.PopupWorkAreaPoint();
    if (!anchorBounds || !hostBounds || !host.render.TryInverse(inverse) ||
        !QueryPopupWorkArea(declared ? *declared : anchorBounds.Value().min, work)) {
        return whole;
    }

    // 시스템 규칙(Docs/Design/UiToolkit 9.1절 UW7d): 층은 Overlay ∩ 허용 영역이다. 층은 내용을
    // 자기 경계 안에 놓고(뒤집기·밀어 넣기) 자르므로 어떤 팝업도 모니터 작업 영역을 넘지 않는다.
    const Vec2 low{math::Max(work.min.x, hostBounds.Value().min.x),
                   math::Max(work.min.y, hostBounds.Value().min.y)};
    const Vec2 high{math::Min(work.max.x, hostBounds.Value().max.x),
                    math::Min(work.max.y, hostBounds.Value().max.y)};
    if (!(high.x > low.x && high.y > low.y)) {
        return whole;
    }

    // 창 좌표 → Overlay 로컬(팝업 호스트는 회전하지 않는다 — 축 정렬 가정). 층은 Overlay와 같은
    // 자리에 놓이므로 층 로컬도 같다.
    const Vec2 localLow = inverse.Apply(low);
    const Vec2 localHigh = inverse.Apply(high);
    return Box2<float>{{math::Min(localLow.x, localHigh.x), math::Min(localLow.y, localHigh.y)},
                       {math::Max(localLow.x, localHigh.x), math::Max(localLow.y, localHigh.y)}};
}

} // namespace rocks::ui
