#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Layout/Splitter.h>

namespace rocks::ui {

namespace {

constexpr StringView SplitterStyleKey = "Splitter";

bool IsValidLength(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f;
}

// 주축(0 = x, 1 = y) 성분이다.
float Component(Vec2 value, usize axis) noexcept {
    return axis == 0 ? value.x : value.y;
}

void SetComponent(Vec2& value, usize axis, float component) noexcept {
    (axis == 0 ? value.x : value.y) = component;
}

} // namespace

Splitter::Splitter(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), slots_(allocator), lengths_(allocator),
      offsets_(allocator), style_(DefaultSplitterStyle()) {
}

void Splitter::SetOrientation(StackDirection orientation) noexcept {
    if (orientation_ != orientation) {
        orientation_ = orientation;
        hovered_.Reset();
        InvalidateLayout();
    }
}

StackDirection Splitter::GetOrientation() const noexcept {
    return orientation_;
}

void Splitter::SetResizeMode(SplitterResizeMode mode) noexcept {
    resizeMode_ = mode;
}

Result<void> Splitter::SetMinimumSlotSize(float size) noexcept {
    if (!IsValidLength(size)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    minimumSlotSize_ = size;
    InvalidateLayout();
    return Result<void>::Success();
}

Result<void> Splitter::SetStyle(const SplitterStyle& style) noexcept {
    if (!IsValidLength(style.handleSize) || !IsValidLength(style.hitSize)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    style_ = style;
    styleExplicit_ = true;
    InvalidateLayout();
    return Result<void>::Success();
}

const SplitterStyle& Splitter::GetStyle() const noexcept {
    return style_;
}

void Splitter::ApplyStyles(const UiHostServices& host) noexcept {
    if (styleExplicit_) {
        return;
    }

    const SplitterStyle* style = host.FindStyle<SplitterStyle>(SplitterStyleKey);
    const SplitterStyle& next = style ? *style : DefaultSplitterStyle();
    if (!(next == style_)) {
        style_ = next;
        InvalidateLayout();
    }
}

Result<void> Splitter::AddSlot(const SharedPtr<Element>& child, SplitterSlotArgs args) noexcept {
    if (!child || !IsValidLength(args.value) || !IsValidLength(args.minSize)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto reserved = slots_.TryEnsureCapacity(slots_.Size() + 1);
    if (reserved) {
        reserved = lengths_.TryPushBack(0.0f);
    }

    if (reserved) {
        reserved = offsets_.TryPushBack(0.0f);
    }

    if (reserved) {
        reserved = Element::TryAddChild(child);
    }

    if (!reserved) {
        (void)lengths_.TryResize(slots_.Size());
        (void)offsets_.TryResize(slots_.Size());
        return reserved;
    }

    (void)slots_.TryPushBack({.sizeRule = args.sizeRule,
                              .value = args.value,
                              .minSize = args.minSize,
                              .resizable = args.resizable,
                              .onResized = Move(args.onResized)});
    InvalidateLayout();
    return Result<void>::Success();
}

Result<void> Splitter::TryAddChild(const SharedPtr<Element>& child) noexcept {
    return AddSlot(child, {});
}

bool Splitter::RemoveChild(Element& child) noexcept {
    for (usize i = 0; i < ChildCount(); ++i) {
        if (ChildAt(i) != &child) {
            continue;
        }

        if (!Element::RemoveChild(child)) {
            return false;
        }

        (void)slots_.TryRemoveAt(i);
        (void)lengths_.TryRemoveAt(i);
        (void)offsets_.TryRemoveAt(i);
        hovered_.Reset();
        InvalidateLayout();
        return true;
    }

    return false;
}

usize Splitter::SlotCount() const noexcept {
    return slots_.Size();
}

float Splitter::SlotValue(usize index) const noexcept {
    return index < slots_.Size() ? slots_[index].value : 0.0f;
}

Result<void> Splitter::SetSlotValue(usize index, float value) noexcept {
    if (index >= slots_.Size() || !IsValidLength(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    slots_[index].value = value;
    InvalidateLayout();
    return Result<void>::Success();
}

float Splitter::SlotOffset(usize index) const noexcept {
    return index < offsets_.Size() ? offsets_[index] : 0.0f;
}

float Splitter::SlotLength(usize index) const noexcept {
    return index < lengths_.Size() ? lengths_[index] : 0.0f;
}

void Splitter::SetOnFinishedResizing(Delegate<void()>&& callback) noexcept {
    finished_ = Move(callback);
}

void Splitter::SetOnGetMaxSlotSize(MaxSlotSizeQuery&& query) noexcept {
    maxSlotSize_ = Move(query);
}

Optional<usize> Splitter::HoveredHandle() const noexcept {
    return hovered_;
}

bool Splitter::IsResizing() const noexcept {
    return resizing_;
}

usize Splitter::Axis() const noexcept {
    return orientation_ == StackDirection::Horizontal ? 0 : 1;
}

bool Splitter::IsCollapsed(usize index) const noexcept {
    return ChildAt(index)->GetVisibility() == Visibility::Collapsed;
}

bool Splitter::CanResize(usize index) const noexcept {
    // UE FSlot::CanBeResized — 내용 크기 칸은 크기 콜백이 있을 때만 끈다.
    const SlotState& slot = slots_[index];
    return slot.resizable &&
           (slot.sizeRule == SplitterSizeRule::FractionOfParent || slot.onResized.IsBound());
}

float Splitter::ClampSlot(usize index, float proposed) const noexcept {
    // 비율 칸은 max(최소 칸 길이, 칸 최소)다(UE ClampChild는 최소 칸 길이를 무시한다 — 26.4절).
    const SlotState& slot = slots_[index];
    const float floor = slot.sizeRule == SplitterSizeRule::FractionOfParent
                            ? math::Max(minimumSlotSize_, slot.minSize)
                            : slot.minSize;
    return math::Max(floor, proposed);
}

void Splitter::Layout(Vec2 size) noexcept {
    const usize axis = Axis();
    const usize count = slots_.Size();
    usize visible = 0;
    float coefficients = 0.0f;
    float contentSpace = 0.0f;
    float minimumSpace = 0.0f;
    for (usize i = 0; i < count; ++i) {
        if (IsCollapsed(i)) {
            continue;
        }

        ++visible;
        if (slots_[i].sizeRule == SplitterSizeRule::SizeToContent) {
            contentSpace += Component(ChildAt(i)->GetDesiredSize(), axis);
        } else {
            minimumSpace += math::Max(minimumSlotSize_, slots_[i].minSize);
            coefficients += slots_[i].value;
        }
    }

    // 비율 칸은 손잡이와 내용 칸을 뺀 나머지를 나눈다(UE 200–201행).
    const float handles = static_cast<float>(visible > 0 ? visible - 1 : 0) * style_.handleSize;
    const float space = Component(size, axis) - handles - contentSpace;
    float extra = 0.0f;
    for (usize i = 0; i < count; ++i) {
        if (IsCollapsed(i)) {
            lengths_[i] = 0.0f;
            continue;
        }

        float length = 0.0f;
        if (slots_[i].sizeRule == SplitterSizeRule::SizeToContent) {
            length = Component(ChildAt(i)->GetDesiredSize(), axis);
        } else {
            length = (coefficients > 0.0f ? space * slots_[i].value / coefficients : 0.0f) - extra;
            extra = 0.0f;
        }

        // 공간이 최소 합보다 크면 최소보다 작은 칸은 앞 비율 칸에서 빌리고, 모자라면 뒤 칸에서
        // 빌린다(UE 229–264행).
        if (space >= minimumSpace) {
            const float clamped = ClampSlot(i, length);
            float required = clamped - length;
            for (usize back = i; back > 0 && required > 0.0f; --back) {
                const usize previous = back - 1;
                if (slots_[previous].sizeRule != SplitterSizeRule::FractionOfParent ||
                    IsCollapsed(previous)) {
                    continue;
                }

                const float floor = math::Max(minimumSlotSize_, slots_[previous].minSize);
                const float available = lengths_[previous] - floor;
                if (available > 0.0f) {
                    const float steal = math::Min(available, required);
                    lengths_[previous] -= steal;
                    required -= steal;
                }
            }

            if (required > 0.0f) {
                extra = required;
            }

            length = clamped;
        }

        lengths_[i] = length;
    }

    float offset = 0.0f;
    for (usize i = 0; i < count; ++i) {
        offsets_[i] = offset;
        if (!IsCollapsed(i)) {
            offset += math::Floor(lengths_[i] + style_.handleSize + 0.5f);
        }
    }
}

Vec2 Splitter::ComputeDesiredSize(float) const noexcept {
    const usize axis = Axis();
    Vec2 desired{};
    usize visible = 0;
    for (usize i = 0; i < ChildCount(); ++i) {
        if (IsCollapsed(i)) {
            continue;
        }

        ++visible;
        const Vec2 child = ChildAt(i)->GetDesiredSize();
        SetComponent(desired, axis, Component(desired, axis) + Component(child, axis));
        SetComponent(desired, 1 - axis,
                     math::Max(Component(desired, 1 - axis), Component(child, 1 - axis)));
    }

    const float handles = static_cast<float>(visible > 0 ? visible - 1 : 0) * style_.handleSize;
    SetComponent(desired, axis, Component(desired, axis) + handles);
    return desired;
}

Result<void> Splitter::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    Layout(geometry.size);
    const usize axis = Axis();
    for (usize i = 0; i < slots_.Size(); ++i) {
        if (IsCollapsed(i)) {
            continue;
        }

        Vec2 at{};
        Vec2 size = geometry.size;
        SetComponent(at, axis, offsets_[i]);
        SetComponent(size, axis, math::Max(0.0f, lengths_[i]));
        auto arranged =
            ChildAt(i)->ArrangeIfNeeded(geometry.MakeChild(size, {1, 0, 0, 1, at.x, at.y}, {}, {}));
        if (!arranged) {
            return arranged;
        }
    }

    return Result<void>::Success();
}

Optional<usize> Splitter::HandleAt(Vec2 local) const noexcept {
    // 보이는 칸 쌍 사이 손잡이다(UE GetHandleBeingResizedFromMousePosition — 판정 두께가 손잡이보다
    // 크면 양쪽으로 넓힌다).
    const usize axis = Axis();
    const float grow = (style_.hitSize - style_.handleSize) * 0.5f;
    Optional<usize> previous{};
    for (usize i = 0; i < slots_.Size(); ++i) {
        if (IsCollapsed(i)) {
            continue;
        }

        if (previous) {
            const usize p = previous.Value();
            const float start = offsets_[p] + lengths_[p] - grow;
            const float end = offsets_[i] + grow;
            if (Component(local, axis) > start && Component(local, axis) < end) {
                return p;
            }
        }

        previous = i;
    }

    return {};
}

Optional<usize> Splitter::ResizableBefore(usize handle) const noexcept {
    // 손잡이 바로 앞의 보이는 칸만 끈다(Rocks — UE FindResizeableSlotBeforeHandle은 앞 칸이
    // 고정이면 더 앞 칸을 찾아 키워 손잡이 쪽 칸이 통째로 밀려난다: 열 머리
    // Name|Type(고정)|Path에서 Type 오른쪽 경계를 끌면 Name이 커졌다). 바로 앞 칸이 고정이면
    // 손잡이가 아니다(커서도 바뀌지 않는다).
    for (usize i = handle + 1; i > 0; --i) {
        if (IsCollapsed(i - 1)) {
            continue;
        }

        return CanResize(i - 1) ? Optional<usize>(i - 1) : Optional<usize>{};
    }

    return {};
}

Optional<usize> Splitter::ResizableAfter(usize handle) const noexcept {
    for (usize i = handle + 1; i < slots_.Size(); ++i) {
        if (!IsCollapsed(i) && CanResize(i)) {
            return i;
        }
    }

    return {};
}

void Splitter::SetSlotSize(usize index, float coefficients, float length, float total) noexcept {
    // 비율 칸은 몫을 화면 길이에 맞춰 다시 나누고, 내용 칸은 길이를 알린다(UE 794–816행).
    SlotState& slot = slots_[index];
    if (slot.sizeRule == SplitterSizeRule::FractionOfParent) {
        const float value = total > 0.0f ? coefficients * (length / total) : coefficients;
        if (slot.onResized.IsBound()) {
            slot.onResized.Execute(value);
        } else {
            slot.value = value;
        }

        return;
    }

    slot.onResized.ExecuteIfBound(length);
}

void Splitter::ResizeByDelta(usize handle, float delta) noexcept {
    // UE HandleResizingDelta(686–831행)다. 기준은 마지막 배치의 칸 길이다.
    const Optional<usize> before = ResizableBefore(handle);
    if (!before) {
        return;
    }

    Array<usize> after(allocator_);
    Array<float> sizes(allocator_);
    bool stored = true;
    if (resizeMode_ == SplitterResizeMode::FixedPosition) {
        if (const Optional<usize> next = ResizableAfter(handle)) {
            stored = after.TryPushBack(next.Value()).IsOk();
        }
    } else {
        for (usize i = handle + 1; stored && i < slots_.Size(); ++i) {
            if (!IsCollapsed(i) && CanResize(i)) {
                stored = after.TryPushBack(i).IsOk();
            }
        }
    }

    for (usize k = 0; stored && k < after.Size(); ++k) {
        stored = sizes.TryPushBack(ClampSlot(after[k], lengths_[after[k]])).IsOk();
    }

    // 할당에 실패한 끌기는 이 이동만 버린다(다음 이동이 다시 계산한다).
    if (!stored || after.IsEmpty()) {
        return;
    }

    const usize afterCount = after.Size();

    const usize previous = before.Value();
    const float previousLength = lengths_[previous];
    float newPrevious = ClampSlot(previous, previousLength + delta);
    delta = newPrevious - previousLength;
    // 뒤 칸에 나누고 최소에 막힌 몫은 다시 나눈다.
    float unused = delta;
    for (usize round = 0; round < afterCount && unused != 0.0f; ++round) {
        const float divided = resizeMode_ != SplitterResizeMode::FixedSize
                                  ? unused / static_cast<float>(afterCount)
                                  : unused;
        unused = 0.0f;
        const usize first = resizeMode_ == SplitterResizeMode::FixedSize ? afterCount - 1 : 0;
        for (usize k = first; k < afterCount; ++k) {
            const float current = sizes[k];
            sizes[k] = ClampSlot(after[k], current - divided);
            unused += sizes[k] - (current - divided);
        }
    }

    delta -= unused;
    newPrevious = ClampSlot(previous, previousLength + delta);
    float totalLength = 0.0f;
    float totalCoefficients = 0.0f;
    if (slots_[previous].sizeRule == SplitterSizeRule::FractionOfParent) {
        totalLength = newPrevious;
        totalCoefficients = slots_[previous].value;
    }

    for (usize k = 0; k < afterCount; ++k) {
        if (slots_[after[k]].sizeRule == SplitterSizeRule::FractionOfParent) {
            totalLength += sizes[k];
            totalCoefficients += slots_[after[k]].value;
        }
    }

    SetSlotSize(previous, totalCoefficients, newPrevious, totalLength);
    for (usize k = 0; k < afterCount; ++k) {
        SetSlotSize(after[k], totalCoefficients, sizes[k], totalLength);
    }

    InvalidateLayout();
}

void Splitter::ResizeByPointer(usize handle, Vec2 local) noexcept {
    // 손잡이 가운데와 포인터의 차이다(UE HandleResizingByMousePosition).
    Optional<usize> next{};
    for (usize i = handle + 1; i < slots_.Size(); ++i) {
        if (!IsCollapsed(i)) {
            next = i;
            break;
        }
    }

    if (!next) {
        return;
    }

    const usize axis = Axis();
    const float handleCenter = offsets_[next.Value()] - style_.handleSize * 0.5f;
    ResizeByDelta(handle, Component(local, axis) - grabOffset_ - handleCenter);
}

PointerReply Splitter::OnPreviewPointerDown(const PointerEvent& event) noexcept {
    const bool primary =
        event.source == PointerSource::Touch || event.button == input::MouseButton::Left;
    AffineTransform2D inverse;
    if (!primary || resizing_ || !GetGeometry().render.TryInverse(inverse)) {
        return Element::OnPreviewPointerDown(event);
    }

    // 커서(QueryMouseCursor)와 같은 판정이다 — 판정 띠가 이웃 칸과 겹쳐도 손잡이가 먼저 받는다.
    const Vec2 local = inverse.Apply(event.position);
    const Optional<usize> handle = HandleAt(local);
    if (!handle || !ResizableBefore(handle.Value()) || !ResizableAfter(handle.Value())) {
        return Element::OnPreviewPointerDown(event);
    }

    hovered_ = handle;
    // 두 번 누르기는 묶인 최대 크기로 앞 칸을 맞춘다(UE OnMouseButtonDoubleClick).
    if (event.clickCount >= 2 && maxSlotSize_.IsBound()) {
        if (const Optional<Vec2> wanted = maxSlotSize_.Execute(handle.Value())) {
            const Optional<usize> before = ResizableBefore(handle.Value());
            if (before) {
                ResizeByDelta(handle.Value(),
                              Component(wanted.Value(), Axis()) - lengths_[before.Value()]);
            }

            return {.handled = true};
        }
    }

    // 누른 자리와 손잡이 가운데의 차이를 기억한다(다음 보이는 칸 앞이 손잡이 끝이다).
    grabOffset_ = 0.0f;
    for (usize i = handle.Value() + 1; i < slots_.Size(); ++i) {
        if (!IsCollapsed(i)) {
            grabOffset_ = Component(local, Axis()) - (offsets_[i] - style_.handleSize * 0.5f);
            break;
        }
    }

    resizing_ = true;
    resizeSource_ = event.source;
    resizeUser_ = event.userId;
    resizePointer_ = event.pointerId;
    InvalidatePaint();
    return {.handled = true, .capture = true};
}

PointerReply Splitter::OnPointerEvent(const PointerEvent& event) noexcept {
    AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        return Element::OnPointerEvent(event);
    }

    const Vec2 local = inverse.Apply(event.position);
    const auto handleUnder = [&]() noexcept -> Optional<usize> {
        const Optional<usize> handle = HandleAt(local);
        // 앞이나 뒤에 끌 수 있는 칸이 없으면 손잡이가 아니다(UE 512–518행).
        if (!handle || !ResizableBefore(handle.Value()) || !ResizableAfter(handle.Value())) {
            return {};
        }

        return handle;
    };
    switch (event.type) {
    case PointerEventType::Move:
        if (resizing_) {
            if (event.source == resizeSource_ && event.userId == resizeUser_ &&
                event.pointerId == resizePointer_ && hovered_) {
                ResizeByPointer(hovered_.Value(), local);
            }

            return {.handled = true};
        }

        if (const Optional<usize> handle = handleUnder(); handle != hovered_) {
            hovered_ = handle;
            InvalidatePaint();
        }
        break;
    case PointerEventType::Up:
    case PointerEventType::Cancel:
        if (resizing_ && event.source == resizeSource_ && event.userId == resizeUser_ &&
            event.pointerId == resizePointer_) {
            EndResize();
            // 놓은 자리의 손잡이로 올림 표시를 다시 정한다(끄는 동안은 끌던 손잡이였다).
            hovered_ = event.type == PointerEventType::Up ? handleUnder() : Optional<usize>{};
            return {.handled = true, .releaseCapture = true};
        }
        break;
    default:
        break;
    }

    return Element::OnPointerEvent(event);
}

void Splitter::OnMouseLeave(uint32 user) noexcept {
    if (!resizing_ && hovered_) {
        hovered_.Reset();
        InvalidatePaint();
    }

    Element::OnMouseLeave(user);
}

void Splitter::OnPointerCaptureLost(PointerSource source, uint32 userId,
                                    uint32 pointerId) noexcept {
    if (resizing_ && source == resizeSource_ && userId == resizeUser_ &&
        pointerId == resizePointer_) {
        // 올림 표시는 그대로 둔다 — 포인터는 아직 그 자리일 수 있고 다음 이동이 다시 정한다.
        EndResize();
    }

    Element::OnPointerCaptureLost(source, userId, pointerId);
}

void Splitter::EndResize() noexcept {
    if (!resizing_) {
        return;
    }

    resizing_ = false;
    InvalidatePaint();
    finished_.ExecuteIfBound();
}

input::MouseCursor Splitter::QueryMouseCursor(Vec2 position) const noexcept {
    const input::MouseCursor resize = orientation_ == StackDirection::Horizontal
                                          ? input::MouseCursor::ResizeHorizontal
                                          : input::MouseCursor::ResizeVertical;
    if (resizing_) {
        return resize;
    }

    AffineTransform2D inverse;
    if (GetGeometry().render.TryInverse(inverse)) {
        const Optional<usize> handle = HandleAt(inverse.Apply(position));
        if (handle && ResizableBefore(handle.Value()) && ResizableAfter(handle.Value())) {
            return resize;
        }
    }

    return Element::QueryMouseCursor(position);
}

Result<void> Splitter::OnPaintOverlay(PaintList& list, int32 layer) const noexcept {
    // 손잡이는 자식 위에 그린다(UE OnPaint MaxLayerId + 1). 올린·끄는 손잡이는 강조 brush다.
    const usize axis = Axis();
    const Vec2 size = GetGeometry().size;
    Optional<usize> previous{};
    for (usize i = 0; i < slots_.Size(); ++i) {
        if (IsCollapsed(i)) {
            continue;
        }

        if (previous) {
            const bool highlighted = hovered_ && hovered_.Value() == previous.Value();
            const StyleBrush& brush = highlighted ? style_.handleHighlight : style_.handle;
            if (brush.mode != BrushMode::None && style_.handleSize > 0.0f) {
                Vec2 at{};
                Vec2 extent = size;
                SetComponent(at, axis, offsets_[i] - style_.handleSize);
                SetComponent(extent, axis, style_.handleSize);
                auto painted = list.TryAddBrush(
                    GetGeometry().MakeChild(extent, {1, 0, 0, 1, at.x, at.y}, {}, {}),
                    brush.Resolve(list.Theme(), list.ColorContext()), LinearColor{1, 1, 1, 1},
                    layer);
                if (!painted) {
                    return painted;
                }
            }
        }

        previous = i;
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
