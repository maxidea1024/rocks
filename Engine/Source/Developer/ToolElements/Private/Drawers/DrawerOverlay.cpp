#include <Core/Diagnostics/Log.h>
#include <Core/Math/Easing.h>
#include <Core/Math/MathUtility.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Layout/Frame.h>
#include <ToolElements/Drawers/DrawerOverlay.h>
#include <ToolElements/ToolElementsLog.h>

namespace rocks::ui {

namespace {

// UE QuadOut easing의 지수다(EaseOutAlpha(alpha, 2)).
constexpr float DrawerQuadExponent = 2.0f;

float DrawerEase(float progress) noexcept {
    return math::EaseOutAlpha(math::Clamp(progress, 0.0f, 1.0f), DrawerQuadExponent);
}

} // namespace

DrawerOverlay::DrawerOverlay(Allocator& allocator, const DrawerStyle& style) noexcept
    : Element(allocator), allocator_(allocator), style_(style), fraction_(style.initialFraction) {
    // 몸체 밖은 아래 부품이 입력을 받는다. 몸체는 몸체 사각형(그림자 여백 포함) 밖에서 잘린다.
    SetVisibility(Visibility::SelfHitTestInvisible);
    SetClipToBounds(true);
}

DrawerOverlay::~DrawerOverlay() noexcept = default;

Result<void> DrawerOverlay::Initialize(const SharedPtr<Element>& content) noexcept {
    if (body_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!content) {
        Log::Error(LogToolElements, "A drawer needs content");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto body = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    if (!body) {
        return Result<void>::Failure(body.Error());
    }

    Result<void> built = body.Value()->Construct({.content = content, .padding = style_.padding});
    if (built) {
        // 테마를 따르는 바탕이다(테마가 바뀌면 다시 풀린다).
        built = body.Value()->SetStyleBrush(style_.background);
    }

    if (built) {
        built = Element::TryAddChild(body.Value());
    }

    if (!built) {
        return built;
    }

    body_ = body.Value();
    return Result<void>::Success();
}

void DrawerOverlay::SetTargetFraction(float fraction) noexcept {
    if (!math::IsFinite(fraction)) {
        Log::Warning(LogToolElements, "A non-finite drawer height fraction was ignored");
        return;
    }

    const float clamped = math::Clamp(fraction, 0.0f, style_.maxFraction);
    if (clamped == fraction_) {
        return;
    }

    fraction_ = clamped;
    InvalidateLayout();
}

float DrawerOverlay::TargetFraction() const noexcept {
    return fraction_;
}

float DrawerOverlay::TargetHeight() const noexcept {
    return ResolveTargetHeight(GetGeometry().size.y);
}

float DrawerOverlay::CurrentHeight() const noexcept {
    return TargetHeight() * Openness();
}

float DrawerOverlay::Openness() const noexcept {
    return DrawerEase(progress_);
}

void DrawerOverlay::Open() noexcept {
    dismissing_ = false;
    Animate();
}

void DrawerOverlay::Dismiss() noexcept {
    dismissing_ = true;
    Animate();
}

void DrawerOverlay::SnapClosed() noexcept {
    timer_.Reset();
    dismissing_ = true;
    if (resizing_) {
        // 끌던 중이면 그 높이를 남기고 끝낸다(capture는 떼어진 요소에서 Application이 거둔다).
        resizing_ = false;
        onHeightChanged_.ExecuteIfBound(fraction_);
    }

    ApplyProgress(0.0f);
}

void DrawerOverlay::FinishAnimation() noexcept {
    if (!timer_) {
        return;
    }

    ApplyProgress(dismissing_ ? 0.0f : 1.0f);
    Arrive();
}

bool DrawerOverlay::IsAnimating() const noexcept {
    return static_cast<bool>(timer_);
}

bool DrawerOverlay::IsDismissing() const noexcept {
    return dismissing_;
}

bool DrawerOverlay::IsResizing() const noexcept {
    return resizing_;
}

Frame* DrawerOverlay::Body() const noexcept {
    return body_.Get();
}

Geometry DrawerOverlay::BodyGeometry() const noexcept {
    const Vec2 origin = BodyOrigin();
    const Vec2 size = BodySize();
    const float slide = size.y - CurrentHeight();
    return GetGeometry().MakeChild(size, {1, 0, 0, 1, origin.x, origin.y + slide}, {}, {});
}

void DrawerOverlay::SetOnDismissed(Delegate<void()>&& callback) noexcept {
    onDismissed_ = Move(callback);
}

void DrawerOverlay::SetOnDismissRequested(Delegate<void()>&& callback) noexcept {
    onDismissRequested_ = Move(callback);
}

void DrawerOverlay::SetOnHeightChanged(Delegate<void(float)>&& callback) noexcept {
    onHeightChanged_ = Move(callback);
}

Vec2 DrawerOverlay::ComputeDesiredSize(float) const noexcept {
    // 덮개는 들어간 층을 채운다(원하는 크기는 층 크기를 바꾸지 않는다).
    return {};
}

Result<void> DrawerOverlay::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!body_ || body_->GetVisibility() == Visibility::Collapsed) {
        return Result<void>::Success();
    }

    // 몸체는 늘 목표 높이로 두고 아래로 민다(UE SDrawerOverlay 렌더 offset — 내용 배치가 애니메이션
    // 중에 바뀌지 않는다).
    return body_->ArrangeInSlot(BodyGeometry());
}

Geometry DrawerOverlay::ClipGeometry() const noexcept {
    const Vec2 origin = BodyOrigin();
    const Vec2 size = BodySize();
    const float margin = style_.shadowMargin;
    const float left = math::Max(0.0f, origin.x - margin);
    const float top = math::Max(0.0f, origin.y - margin);
    const float right = math::Min(GetGeometry().size.x, origin.x + size.x + margin);
    // 아래로는 넓히지 않는다 — 미끄러지는 몸체가 덮개 아래(상태 표시줄)에 보이지 않게.
    const float bottom = origin.y + size.y;
    return GetGeometry().MakeChild({math::Max(0.0f, right - left), math::Max(0.0f, bottom - top)},
                                   {1, 0, 0, 1, left, top}, {}, {});
}

PointerReply DrawerOverlay::OnPreviewPointerDown(const PointerEvent& event) noexcept {
    const bool primary =
        event.source == PointerSource::Touch || event.button == input::MouseButton::Left;
    AffineTransform2D inverse;
    if (!primary || resizing_ || dismissing_ || !GetGeometry().render.TryInverse(inverse)) {
        return Element::OnPreviewPointerDown(event);
    }

    const Vec2 local = inverse.Apply(event.position);
    if (!IsOnHandle(local)) {
        return Element::OnPreviewPointerDown(event);
    }

    resizing_ = true;
    resizeSource_ = event.source;
    resizeUser_ = event.userId;
    resizePointer_ = event.pointerId;
    grabY_ = local.y;
    grabHeight_ = TargetHeight();
    InvalidatePaint();
    return {.handled = true, .capture = true};
}

PointerReply DrawerOverlay::OnPointerEvent(const PointerEvent& event) noexcept {
    const bool owner = resizing_ && event.source == resizeSource_ && event.userId == resizeUser_ &&
                       event.pointerId == resizePointer_;
    AffineTransform2D inverse;
    if (!owner || !GetGeometry().render.TryInverse(inverse)) {
        return Element::OnPointerEvent(event);
    }

    const float hostHeight = GetGeometry().size.y;
    switch (event.type) {
    case PointerEventType::Move:
        if (hostHeight > 0.0f) {
            // 위로 끌면 커진다. 목표 높이 규칙(최소·최대·위 여백)은 비율을 푸는 쪽이 자른다.
            // 잘린 높이로 비율을 다시 맞춰 둔다(끝 알림이 실제 높이의 비율을 준다).
            const float wanted = grabHeight_ + (grabY_ - inverse.Apply(event.position).y);
            fraction_ = math::Clamp(wanted / hostHeight, 0.0f, style_.maxFraction);
            fraction_ = ResolveTargetHeight(hostHeight) / hostHeight;
            InvalidateLayout();
        }

        return {.handled = true};
    case PointerEventType::Up:
    case PointerEventType::Cancel:
        resizing_ = false;
        InvalidatePaint();
        onHeightChanged_.ExecuteIfBound(fraction_);
        return {.handled = true, .releaseCapture = true};
    default:
        break;
    }

    return Element::OnPointerEvent(event);
}

void DrawerOverlay::OnPointerCaptureLost(PointerSource source, uint32 userId,
                                         uint32 pointerId) noexcept {
    if (resizing_ && source == resizeSource_ && userId == resizeUser_ &&
        pointerId == resizePointer_) {
        resizing_ = false;
        InvalidatePaint();
        onHeightChanged_.ExecuteIfBound(fraction_);
    }

    Element::OnPointerCaptureLost(source, userId, pointerId);
}

input::MouseCursor DrawerOverlay::QueryMouseCursor(Vec2 position) const noexcept {
    if (resizing_) {
        return input::MouseCursor::ResizeVertical;
    }

    AffineTransform2D inverse;
    if (!dismissing_ && GetGeometry().render.TryInverse(inverse) &&
        IsOnHandle(inverse.Apply(position))) {
        return input::MouseCursor::ResizeVertical;
    }

    return Element::QueryMouseCursor(position);
}

KeyReply DrawerOverlay::OnKeyEvent(const KeyEvent& key) noexcept {
    const bool modified = key.chord.shift || key.chord.control || key.chord.alt || key.chord.super;
    if (key.input.type == input::InputEventType::KeyDown && !key.input.repeat && !modified &&
        key.input.key == input::Key::Escape && !dismissing_ && onDismissRequested_.IsBound()) {
        // 내용이 Esc를 쓰지 않았다(이름 편집 취소 등은 먼저 받는다) — 닫기를 청한다(Rocks — UE에는
        // 없다, 20.10절 STD159).
        onDismissRequested_.Execute();
        return KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

bool DrawerOverlay::SupportsKeyboardFocus() const noexcept {
    // 내용에 초점 가능한 요소가 없을 때 Esc를 받을 자리다(UE SDrawerOverlay도 초점을 받는다).
    return true;
}

Result<void> DrawerOverlay::OnPaintOverlay(PaintList& list, int32 layer) const noexcept {
    if (!resizing_ || style_.handleHighlight.mode == BrushMode::None || !body_) {
        return Result<void>::Success();
    }

    const Geometry body = BodyGeometry();
    return list.TryAddBrush(body.MakeChild({body.size.x, style_.resizeHandle}, {}, {}, {}),
                            style_.handleHighlight.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

float DrawerOverlay::ResolveTargetHeight(float hostHeight) const noexcept {
    const float maximum = math::Min(hostHeight * style_.maxFraction, hostHeight - style_.topInset);
    if (!(maximum > 0.0f)) {
        return 0.0f;
    }

    return math::Clamp(hostHeight * fraction_, math::Min(style_.minHeight, maximum), maximum);
}

Vec2 DrawerOverlay::BodyOrigin() const noexcept {
    const Vec2 host = GetGeometry().size;
    return {style_.sideInset, host.y - ResolveTargetHeight(host.y)};
}

Vec2 DrawerOverlay::BodySize() const noexcept {
    const Vec2 host = GetGeometry().size;
    return {math::Max(0.0f, host.x - style_.sideInset * 2.0f), ResolveTargetHeight(host.y)};
}

bool DrawerOverlay::IsOnHandle(Vec2 local) const noexcept {
    const Vec2 origin = BodyOrigin();
    const Vec2 size = BodySize();
    // 다 열린 몸체의 위 가장자리 띠다(움직이는 동안은 끌지 않는다).
    return !timer_ && progress_ >= 1.0f && local.x >= origin.x && local.x < origin.x + size.x &&
           local.y >= origin.y && local.y < origin.y + style_.resizeHandle;
}

void DrawerOverlay::Animate() noexcept {
    const float goal = dismissing_ ? 0.0f : 1.0f;
    if (progress_ == goal || !math::IsFinite(style_.seconds) || style_.seconds <= 0) {
        ApplyProgress(goal);
        Arrive();
        return;
    }

    if (timer_) {
        // 진행 중인 타이머가 방향만 바꿔 이어 간다(UE Reverse — 그 자리에서 되돌린다).
        return;
    }

    // 트리 밖이거나 Application이 없으면 타이머 주인이 될 수 없다 — 끝값으로 간다(보이지 않는
    // 요소의 애니메이션은 뜻이 없다, RolloutBox와 같다).
    Application* app = Application::Find(*this);
    const SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (!app || !self) {
        ApplyProgress(goal);
        Arrive();
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double delta) noexcept { Step(delta); }));
    if (!timer) {
        Log::Warning(LogToolElements, "The drawer animation timer could not start ({Error})",
                     ErrorCodeName(timer.Error()));
        ApplyProgress(goal);
        Arrive();
        return;
    }

    timer_ = timer.Value();
}

void DrawerOverlay::Step(double delta) noexcept {
    const float step = static_cast<float>((delta > 0 ? delta : 0) / style_.seconds);
    const float goal = dismissing_ ? 0.0f : 1.0f;
    const float next =
        dismissing_ ? math::Max(goal, progress_ - step) : math::Min(goal, progress_ + step);
    ApplyProgress(next);
    if (next == goal) {
        Arrive();
    }
}

void DrawerOverlay::ApplyProgress(float progress) noexcept {
    if (progress == progress_) {
        return;
    }

    progress_ = progress;
    InvalidateLayout();
}

void DrawerOverlay::Arrive() noexcept {
    // 콜백 안에서 자기 타이머를 놓는다 — Application은 약한 참조로 들고 있다.
    timer_.Reset();
    if (dismissing_) {
        onDismissed_.ExecuteIfBound();
    }
}

} // namespace rocks::ui
