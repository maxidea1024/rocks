#include <Core/Math/MathUtility.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/ClippingRow.h>

namespace rocks::ui {

namespace {

// 넘침 판정 반올림이다(UE PrioritizedResize — CeilToInt(폭 − KINDA_SMALL_NUMBER) 비교).
bool ExceedsWidth(float total, float allotted) noexcept {
    return math::CeilToInt32(total - math::KindaSmallNumber<float>) >
           math::CeilToInt32(allotted - math::KindaSmallNumber<float>);
}

// 키보드 초점을 옮길 사용자다(메뉴 막대와 같다 — 툴바·메뉴 막대 키보드는 사용자 0).
constexpr uint32 FocusUser = 0;

} // namespace

ClippingRow::ClippingRow(Allocator& allocator) noexcept
    : Element(allocator), active_(allocator), items_(allocator) {
}

Result<void> ClippingRow::TryAddItem(const SharedPtr<Element>& item) noexcept {
    if (!item) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 상태 자리를 먼저 잡아 자식을 넣은 뒤에는 실패하지 않는다. 새 항목은 보이는 쪽에 두고 다음
    // 배치가 다시 판정한다.
    const usize count = ItemCount();
    auto inserted = items_.TryPushBack(ItemState{});
    if (!inserted) {
        return inserted;
    }

    inserted = TryInsertChild(count, item);
    if (!inserted) {
        (void)items_.TryRemoveAt(count);
        return inserted;
    }

    auto rebuilt = RebuildActive();
    InvalidateLayout();
    return rebuilt;
}

Result<void> ClippingRow::TryAddChild(const SharedPtr<Element>& child) noexcept {
    return TryAddItem(child);
}

Result<void> ClippingRow::SetOverflowButton(const SharedPtr<Element>& button, Vec4 padding,
                                            const SharedPtr<Element>& focusTarget) noexcept {
    if (overflow_ == button) {
        overflowFocus_ = focusTarget ? focusTarget : button;
        overflowPadding_ = padding;
        InvalidateLayout();
        return Result<void>::Success();
    }

    // 새 버튼을 먼저 넣는다 — 넣기가 실패하면 옛 버튼·초점 대상·여백이 그대로다. 넣은 뒤 옛 버튼을
    // 떼면 새 버튼이 마지막 자식이 된다.
    if (button) {
        auto inserted = TryInsertChild(ChildCount(), button);
        if (!inserted) {
            return inserted;
        }
    }

    if (overflow_) {
        SharedPtr<Element> old = Move(overflow_);
        (void)Element::RemoveChild(*old);
    }

    overflow_ = button;
    overflowFocus_ = button ? (focusTarget ? focusTarget : button) : SharedPtr<Element>{};
    overflowPadding_ = padding;
    auto rebuilt = RebuildActive();
    InvalidateLayout();
    return rebuilt;
}

bool ClippingRow::RemoveChild(Element& child) noexcept {
    const bool isOverflow = overflow_.Get() == &child;
    usize index = IndexNone;
    for (usize i = 0; i < ItemCount(); ++i) {
        if (ChildAt(i) == &child) {
            index = i;
            break;
        }
    }

    if (!Element::RemoveChild(child)) {
        return false;
    }

    if (isOverflow) {
        overflow_.Reset();
        overflowFocus_.Reset();
    } else if (index != IndexNone) {
        (void)items_.TryRemoveAt(index);
    }

    // 목록을 못 만들면(메모리 부족) 다음 배치가 다시 만든다.
    (void)RebuildActive();
    InvalidateLayout();
    return true;
}

Result<void> ClippingRow::ReplaceItem(usize index, const SharedPtr<Element>& item) noexcept {
    if (index >= ItemCount() || !item) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 새 항목을 앞에 넣으면 옛 항목은 한 칸 뒤로 밀린다(넘침 버튼은 늘 마지막 자식이다). 넣기가
    // 실패하면 옛 항목이 그대로 남는다.
    auto inserted = TryInsertChild(index, item);
    if (!inserted) {
        return inserted;
    }

    (void)Element::RemoveChild(*ChildAt(index + 1));
    auto rebuilt = RebuildActive();
    InvalidateLayout();
    return rebuilt;
}

Result<void> ClippingRow::SetItemRule(usize index, const ClippingRowRule& rule) noexcept {
    if (index >= items_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!(items_[index].rule == rule)) {
        items_[index].rule = rule;
        InvalidateLayout();
    }

    return Result<void>::Success();
}

ClippingRowRule ClippingRow::ItemRule(usize index) const noexcept {
    return index < items_.Size() ? items_[index].rule : ClippingRowRule{};
}

usize ClippingRow::ItemCount() const noexcept {
    return ChildCount() - (overflow_ ? 1 : 0);
}

Element* ClippingRow::ItemAt(usize index) const noexcept {
    return index < ItemCount() ? ChildAt(index) : nullptr;
}

Element* ClippingRow::OverflowButton() const noexcept {
    return overflow_.Get();
}

bool ClippingRow::IsClipped(usize index) const noexcept {
    return index < items_.Size() && items_[index].clipped;
}

bool ClippingRow::IsOverflowing() const noexcept {
    for (const ItemState& item : items_) {
        if (item.clipped && item.rule.appearsInOverflow) {
            return true;
        }
    }

    return false;
}

void ClippingRow::SetOnClippedCleanup(Delegate<void(usize)>&& callback) noexcept {
    onClippedCleanup_ = Move(callback);
}

Vec2 ClippingRow::ComputeDesiredSize(float) const noexcept {
    // 잘린 항목도 넣는다(넘침 버튼은 빼고) — 넓혀지면 다시 보인다.
    Vec2 size{};
    for (usize i = 0; i < ItemCount(); ++i) {
        const Vec2 desired = ChildAt(i)->SlotDesiredSize();
        size.x += desired.x;
        size.y = math::Max(size.y, desired.y);
    }

    return size;
}

Result<void> ClippingRow::MeasureInactive() noexcept {
    const float scale = MeasuredLayoutScale() * RelativeLayoutScale();
    bool changed = false;
    const auto measure = [&](Element& child) noexcept -> Result<void> {
        const Vec2 before = child.SlotDesiredSize();
        // 활성 목록 밖이라 속성 갱신 단계도 건너뛰었다 — 보이기 묶음을 여기서 푼다.
        child.UpdateBoundAttributes();
        auto measured = child.Prepass(scale);
        if (measured && child.SlotDesiredSize() != before) {
            changed = true;
        }

        return measured;
    };

    for (usize i = 0; i < ItemCount(); ++i) {
        if (!IsClipped(i)) {
            continue;
        }

        auto measured = measure(*ChildAt(i));
        if (!measured) {
            return measured;
        }
    }

    if (overflow_ && !IsOverflowing()) {
        auto measured = measure(*overflow_);
        if (!measured) {
            return measured;
        }
    }

    if (changed) {
        // 잘린 항목 크기가 바뀌면 원하는 크기도 바뀐다 — 다음 프레임에 다시 잰다.
        InvalidateLayout();
    }

    return Result<void>::Success();
}

usize ClippingRow::NextByPriority() const noexcept {
    usize best = IndexNone;
    for (usize i = 0; i < items_.Size(); ++i) {
        if (!items_[i].visited &&
            (best == IndexNone || items_[i].rule.priority > items_[best].rule.priority)) {
            best = i;
        }
    }

    return best;
}

void ClippingRow::ChooseClipped(float allotted, float overflowSpace) noexcept {
    // UE PrioritizedResize: 잘리지 않는 항목의 폭을 먼저 세고, 넘침 메뉴에 나올 것이 잘리면 넘침
    // 버튼 자리를 세어 처음부터 한 번 더 고른다.
    float fixedWidth = 0;
    for (usize i = 0; i < items_.Size(); ++i) {
        fixedWidth += items_[i].rule.allowClipping ? 0.0f : ChildAt(i)->SlotDesiredSize().x;
    }

    bool reserveOverflow = false;
    for (bool again = true; again;) {
        again = false;
        for (ItemState& item : items_) {
            item.clipped = false;
            item.visited = false;
        }

        float used = fixedWidth + (reserveOverflow ? overflowSpace : 0.0f);
        for (usize i = NextByPriority(); i != IndexNone; i = NextByPriority()) {
            ItemState& item = items_[i];
            item.visited = true;
            // 접힌 항목은 자리도 없고 넘침 메뉴에도 나오지 않는다.
            if (!item.rule.allowClipping || ChildAt(i)->GetVisibility() == Visibility::Collapsed) {
                continue;
            }

            used += ChildAt(i)->SlotDesiredSize().x;
            if (used <= allotted) {
                continue;
            }

            item.clipped = true;
            if (item.rule.appearsInOverflow && !reserveOverflow) {
                reserveOverflow = true;
                again = true;
                break;
            }
        }
    }
}

Result<void> ClippingRow::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    auto measured = MeasureInactive();
    if (!measured) {
        return measured;
    }

    const usize count = ItemCount();
    float total = 0;
    for (usize i = 0; i < count; ++i) {
        total += ChildAt(i)->SlotDesiredSize().x;
    }

    const float overflowWidth = overflow_ ? overflow_->SlotDesiredSize().x : 0.0f;
    // 넘침 버튼 자리는 폭 + 왼·오른 여백이다(UE PaddedWidthOfWrapButton). 버튼이 없으면 남기지
    // 않는다.
    const float overflowSpace =
        overflow_ ? overflowWidth + overflowPadding_.x + overflowPadding_.z : 0.0f;
    if (ExceedsWidth(total, geometry.size.x)) {
        ChooseClipped(geometry.size.x, overflowSpace);
    } else {
        for (ItemState& item : items_) {
            item.clipped = false;
        }
    }

    const bool wasOverflowing = overflowShown_;
    const bool overflowing = IsOverflowing();
    float used = overflowing ? overflowSpace : 0.0f;
    usize stretchCount = 0;
    for (usize i = 0; i < count; ++i) {
        if (items_[i].clipped) {
            continue;
        }

        used += ChildAt(i)->SlotDesiredSize().x;
        stretchCount += items_[i].rule.stretch ? 1 : 0;
    }

    const float extra = stretchCount > 0 && geometry.size.x > used
                            ? (geometry.size.x - used) / static_cast<float>(stretchCount)
                            : 0.0f;
    float x = 0;
    for (usize i = 0; i < count; ++i) {
        if (items_[i].clipped) {
            continue;
        }

        Element& item = *ChildAt(i);
        const float width = item.SlotDesiredSize().x + (items_[i].rule.stretch ? extra : 0.0f);
        auto placed = item.ArrangeInSlot(
            GetGeometry().MakeChild({width, geometry.size.y}, {1, 0, 0, 1, x, 0}, {}, {}));
        if (!placed) {
            return placed;
        }

        x += width;
    }

    overflowShown_ = overflowing;
    const bool newlyClipped = HasNewlyClipped();
    auto rebuilt = RebuildActive();
    if (!rebuilt) {
        return rebuilt;
    }

    if (overflowing && overflow_) {
        // UE SClippingHorizontalBox 364–398행: 오른쪽 끝(배정 폭 − 폭 − 여백 오른쪽)에 줄 높이로
        // 두고, 음수 여백만 경계를 밖으로 넓힌다(양수 위·아래 여백은 쓰지 않는다).
        Vec2 size{overflowWidth, geometry.size.y};
        Vec2 at{geometry.size.x - overflowWidth - overflowPadding_.z, 0.0f};
        if (overflowPadding_.x < 0) {
            size.x -= overflowPadding_.x;
            at.x -= overflowPadding_.x;
        }

        if (overflowPadding_.z < 0) {
            size.x -= overflowPadding_.z;
        }

        if (overflowPadding_.y < 0) {
            size.y -= overflowPadding_.y;
            at.y += overflowPadding_.y;
        }

        if (overflowPadding_.w < 0) {
            size.y -= overflowPadding_.w;
        }

        auto placed = overflow_->ArrangeInSlot(
            GetGeometry().MakeChild(size, {1, 0, 0, 1, at.x, at.y}, {}, {}));
        if (!placed) {
            return placed;
        }
    }

    // 새로 잘린 항목이 있거나 잘린 항목이 초점을 들었거나 넘침 버튼이 사라졌으면 다음 프레임에
    // 정리한다(배치 중에는 초점·메뉴를 바꾸지 않는다).
    bool needsCleanup = newlyClipped || cleanupLost_;
    if (!overflowing && wasOverflowing) {
        overflowHidden_ = true;
        needsCleanup = true;
    }

    if (Application* app = Application::Find(*this); app && !needsCleanup) {
        const auto focus = app->GetFocus(FocusUser);
        for (usize i = 0; focus && i < count; ++i) {
            if (IsClipped(i) && focus->IsWithin(*ChildAt(i))) {
                needsCleanup = true;
                break;
            }
        }
    }

    if (needsCleanup) {
        ScheduleCleanup();
    }

    return Result<void>::Success();
}

Span<const SharedPtr<Element>> ClippingRow::ActiveChildren() const noexcept {
    return active_.View();
}

bool ClippingRow::HasNewlyClipped() const noexcept {
    // 활성 목록은 앞 배치의 것이라, 거기 있던 항목이 잘렸으면 이번에 잘린 것이다.
    for (const SharedPtr<Element>& shown : active_) {
        for (usize i = 0; i < ItemCount(); ++i) {
            if (items_[i].clipped && ChildAt(i) == shown.Get()) {
                return true;
            }
        }
    }

    return false;
}

Result<void> ClippingRow::RebuildActive() noexcept {
    const usize count = ItemCount();
    const bool showOverflow = overflow_ && IsOverflowing();
    // 배치마다 부르므로 활성 집합이 실제로 바뀔 때만 다시 짓고 알린다.
    usize at = 0;
    bool same = true;
    for (usize i = 0; i < count && same; ++i) {
        if (!items_[i].clipped) {
            same = at < active_.Size() && active_[at].Get() == ChildAt(i);
            ++at;
        }
    }

    if (same && showOverflow) {
        same = at < active_.Size() && active_[at].Get() == overflow_.Get();
        ++at;
    }

    if (same && at == active_.Size()) {
        return Result<void>::Success();
    }

    active_.Clear();
    auto reserved = active_.TryReserve(count + 1);
    if (!reserved) {
        return reserved;
    }

    for (usize i = 0; i < count; ++i) {
        if (!items_[i].clipped) {
            (void)active_.TryPushBack(ChildRefAt(i));
        }
    }

    if (showOverflow) {
        (void)active_.TryPushBack(overflow_);
    }

    // 넘쳐 빠진 자식은 그리기와 입력 경로에서도 빠진다(36.10절 DT2).
    InvalidatePaintPlan();
    NoteInputPathChanged();
    return Result<void>::Success();
}

void ClippingRow::OnUiHostServicesChanged() noexcept {
    // 같은 앱에 다시 붙어도 알림이 온다. 버린 예약은 표지로 남겨 다음 배치가 다시 건다(Arrange의
    // 바뀜 판정은 한 번만 보므로).
    if (cleanup_) {
        cleanup_.Reset();
        cleanupLost_ = true;
        InvalidateLayout();
    }

    Element::OnUiHostServicesChanged();
}

void ClippingRow::ScheduleCleanup() noexcept {
    if (cleanup_) {
        return;
    }

    Application* app = Application::Find(*this);
    if (!app) {
        return;
    }

    SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : app->GetRoot();
    if (self.Get() != this) {
        return;
    }

    // 다음 프레임 시작에 한 번 정리한다(Cleanup이 토큰을 놓는다). 타이머를 못 만들면(메모리 부족)
    // 다음 배치가 다시 시도한다.
    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { Cleanup(); }));
    cleanup_ = timer ? Move(timer.Value()) : SharedPtr<UiTimer>{};
    if (cleanup_) {
        cleanupLost_ = false;
    }
}

void ClippingRow::Cleanup() noexcept {
    cleanup_.Reset();
    if (overflowHidden_) {
        overflowHidden_ = false;
        onClippedCleanup_.ExecuteIfBound(IndexNone);
    }

    const usize count = ItemCount();
    Application* app = Application::Find(*this);
    for (usize i = 0; i < count; ++i) {
        if (!IsClipped(i)) {
            continue;
        }

        onClippedCleanup_.ExecuteIfBound(i);
        if (!app || !overflowFocus_) {
            continue;
        }

        // 잘린 항목이 든 초점은 넘침 버튼으로 옮긴다(넘침 메뉴에서 다시 고른다).
        const auto focus = app->GetFocus(FocusUser);
        if (focus && focus->IsWithin(*ChildAt(i))) {
            (void)app->SetFocus(FocusUser, overflowFocus_, app->GetFocusCause(FocusUser));
        }
    }
}

} // namespace rocks::ui
