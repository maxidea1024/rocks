#include <Core/Diagnostics/Log.h>
#include <Core/Math/Easing.h>
#include <Core/Math/MathUtility.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Layout/Frame.h>
#include <ToolElements/Drawers/DrawerOverlay.h>
#include <ToolElements/Drawers/DrawerResizeBand.h>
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

    auto band =
        SharedPtr<DrawerResizeBand>::TryMake(allocator_, allocator_, style_.handleHighlight);
    if (!band) {
        return Result<void>::Failure(band.Error());
    }

    Result<void> built = body.Value()->Construct({.content = content, .padding = style_.padding});
    if (built) {
        // 테마를 따르는 바탕이다(테마가 바뀌면 다시 풀린다).
        built = body.Value()->SetStyleBrush(style_.background);
    }

    if (built) {
        built = Element::TryAddChild(body.Value());
    }

    if (built) {
        built = Element::TryAddChild(band.Value());
    }

    if (!built) {
        return built;
    }

    body_ = body.Value();
    band_ = band.Value();
    return Result<void>::Success();
}

void DrawerOverlay::ReleaseContent() noexcept {
    if (!body_) {
        return;
    }

    if (Element* content = body_->ChildAt(0)) {
        (void)body_->RemoveChild(*content);
    }
}

void DrawerOverlay::SetTargetFraction(float fraction) noexcept {
    if (!math::IsFinite(fraction)) {
        Log::Warning(LogToolElements, "A non-finite drawer extent fraction was ignored");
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

float DrawerOverlay::TargetExtent() const noexcept {
    return ResolveTargetExtent(Along(GetGeometry().size));
}

float DrawerOverlay::CurrentExtent() const noexcept {
    return TargetExtent() * Openness();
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
        // 끌던 중이면 그 길이를 남기고 끝낸다(capture는 떼어진 요소에서 Application이 거둔다).
        SetResizing(false);
        onExtentChanged_.ExecuteIfBound(fraction_);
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

DrawerResizeBand* DrawerOverlay::ResizeBand() const noexcept {
    return band_.Get();
}

void DrawerOverlay::SetResizing(bool resizing) noexcept {
    resizing_ = resizing;
    if (band_) {
        band_->SetResizing(resizing);
    }
}

Frame* DrawerOverlay::Body() const noexcept {
    return body_.Get();
}

Geometry DrawerOverlay::BodyGeometry() const noexcept {
    const Vec2 origin = BodyOrigin();
    const Vec2 size = BodySize();
    const float hidden = Along(size) - CurrentExtent();
    Vec2 slide{};
    switch (style_.edge) {
    case DrawerEdge::Bottom:
        slide.y = hidden;
        break;
    case DrawerEdge::Left:
        slide.x = -hidden;
        break;
    case DrawerEdge::Right:
        slide.x = hidden;
        break;
    }

    return GetGeometry().MakeChild(size, {1, 0, 0, 1, origin.x + slide.x, origin.y + slide.y}, {},
                                   {});
}

void DrawerOverlay::SetOnDismissed(Delegate<void()>&& callback) noexcept {
    onDismissed_ = Move(callback);
}

void DrawerOverlay::SetOnDismissRequested(Delegate<bool()>&& callback) noexcept {
    onDismissRequested_ = Move(callback);
}

void DrawerOverlay::SetOnExtentChanged(Delegate<void(float)>&& callback) noexcept {
    onExtentChanged_ = Move(callback);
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

    // 몸체는 늘 목표 길이로 두고 가장자리 밖으로 민다(UE SDrawerOverlay 렌더 offset — 내용 배치가
    // 애니메이션 중에 바뀌지 않는다).
    const Geometry body = BodyGeometry();
    auto arranged = body_->ArrangeInSlot(body);
    if (!arranged) {
        return arranged;
    }

    const Box2<float> handle = HandleRect();
    return band_->ArrangeInSlot(
        body.MakeChild(handle.max - handle.min, {1, 0, 0, 1, handle.min.x, handle.min.y}, {}, {}));
}

Geometry DrawerOverlay::ClipGeometry() const noexcept {
    const Vec2 origin = BodyOrigin();
    const Vec2 far = origin + BodySize();
    const Vec2 host = GetGeometry().size;
    const float margin = style_.shadowMargin;
    // 가장자리 쪽으로는 넓히지 않는다 — 미끄러지는 몸체가 덮개 밖(상태 표시줄·사이드바)에 보이지
    // 않게.
    const float left = style_.edge == DrawerEdge::Left ? origin.x : origin.x - margin;
    const float right = style_.edge == DrawerEdge::Right ? far.x : far.x + margin;
    const float bottom = style_.edge == DrawerEdge::Bottom ? far.y : far.y + margin;
    const Vec2 low{math::Max(0.0f, left), math::Max(0.0f, origin.y - margin)};
    const Vec2 high{math::Min(host.x, right), math::Min(host.y, bottom)};
    return GetGeometry().MakeChild(
        {math::Max(0.0f, high.x - low.x), math::Max(0.0f, high.y - low.y)},
        {1, 0, 0, 1, low.x, low.y}, {}, {});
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

    SetResizing(true);
    resizeSource_ = event.source;
    resizeUser_ = event.userId;
    resizePointer_ = event.pointerId;
    grabPosition_ = Along(local);
    grabExtent_ = TargetExtent();
    return {.handled = true, .capture = true};
}

PointerReply DrawerOverlay::OnPointerEvent(const PointerEvent& event) noexcept {
    const bool owner = resizing_ && event.source == resizeSource_ && event.userId == resizeUser_ &&
                       event.pointerId == resizePointer_;
    AffineTransform2D inverse;
    if (!owner || !GetGeometry().render.TryInverse(inverse)) {
        return Element::OnPointerEvent(event);
    }

    const float hostExtent = Along(GetGeometry().size);
    switch (event.type) {
    case PointerEventType::Move:
        if (hostExtent > 0.0f) {
            // 가장자리에서 멀어지게 끌면 커진다. 목표 길이 규칙(최소·최대·맞은편 여백)은 비율을
            // 푸는 쪽이 자른다. 잘린 길이로 비율을 다시 맞춰 둔다(끝 알림이 실제 길이의 비율을
            // 준다).
            const float moved = Along(inverse.Apply(event.position)) - grabPosition_;
            const float wanted = grabExtent_ + (style_.edge == DrawerEdge::Left ? moved : -moved);
            fraction_ = math::Clamp(wanted / hostExtent, 0.0f, style_.maxFraction);
            fraction_ = ResolveTargetExtent(hostExtent) / hostExtent;
            InvalidateLayout();
        }

        return {.handled = true};
    case PointerEventType::Up:
    case PointerEventType::Cancel:
        SetResizing(false);
        onExtentChanged_.ExecuteIfBound(fraction_);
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
        SetResizing(false);
        onExtentChanged_.ExecuteIfBound(fraction_);
    }

    Element::OnPointerCaptureLost(source, userId, pointerId);
}

input::MouseCursor DrawerOverlay::QueryMouseCursor(Vec2 position) const noexcept {
    const input::MouseCursor resize =
        IsHorizontal() ? input::MouseCursor::ResizeHorizontal : input::MouseCursor::ResizeVertical;
    if (resizing_) {
        return resize;
    }

    AffineTransform2D inverse;
    if (!dismissing_ && GetGeometry().render.TryInverse(inverse) &&
        IsOnHandle(inverse.Apply(position))) {
        return resize;
    }

    return Element::QueryMouseCursor(position);
}

KeyReply DrawerOverlay::OnKeyEvent(const KeyEvent& key) noexcept {
    const bool modified = key.chord.shift || key.chord.control || key.chord.alt || key.chord.super;
    if (key.input.type == input::InputEventType::KeyDown && !key.input.repeat && !modified &&
        key.input.key == input::Key::Escape && !dismissing_ && onDismissRequested_.IsBound() &&
        onDismissRequested_.Execute()) {
        // 내용이 Esc를 쓰지 않았다(이름 편집 취소 등은 먼저 받는다) — 닫기를 청한다(Rocks — UE에는
        // 없다, 20.10절 STD159).
        return KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

bool DrawerOverlay::SupportsKeyboardFocus() const noexcept {
    // 내용에 초점 가능한 요소가 없을 때 Esc를 받을 자리다(UE SDrawerOverlay도 초점을 받는다).
    return true;
}

Result<void> DrawerOverlay::OnPaintOverlay(PaintList& list, int32 layer) const noexcept {
    // 외곽선은 내용 위에 그린다(UE Docking.Sidebar.Border).
    if (!body_ || CurrentExtent() <= 0.0f || style_.outline.mode == BrushMode::None) {
        return Result<void>::Success();
    }

    return list.TryAddBrush(BodyGeometry(),
                            style_.outline.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

bool DrawerOverlay::IsHorizontal() const noexcept {
    return style_.edge != DrawerEdge::Bottom;
}

float DrawerOverlay::Along(Vec2 value) const noexcept {
    return IsHorizontal() ? value.x : value.y;
}

float DrawerOverlay::ResolveTargetExtent(float hostExtent) const noexcept {
    const float maximum = math::Min(hostExtent * style_.maxFraction, hostExtent - style_.farInset);
    if (!(maximum > 0.0f)) {
        return 0.0f;
    }

    return math::Clamp(hostExtent * fraction_, math::Min(style_.minExtent, maximum), maximum);
}

Vec2 DrawerOverlay::BodyOrigin() const noexcept {
    const Vec2 host = GetGeometry().size;
    switch (style_.edge) {
    case DrawerEdge::Bottom:
        return {style_.sideInset, host.y - TargetExtent()};
    case DrawerEdge::Left:
        return {0.0f, style_.sideInset};
    case DrawerEdge::Right:
        return {host.x - TargetExtent(), style_.sideInset};
    }

    return {};
}

Vec2 DrawerOverlay::BodySize() const noexcept {
    const Vec2 host = GetGeometry().size;
    const float across =
        math::Max(0.0f, (IsHorizontal() ? host.y : host.x) - style_.sideInset * 2.0f);
    return IsHorizontal() ? Vec2{TargetExtent(), across} : Vec2{across, TargetExtent()};
}

Box2<float> DrawerOverlay::HandleRect() const noexcept {
    const Vec2 size = BodySize();
    switch (style_.edge) {
    case DrawerEdge::Bottom:
        return {{0.0f, -style_.resizeHandle}, {size.x, 0.0f}};
    case DrawerEdge::Left:
        return {{size.x, 0.0f}, {size.x + style_.resizeHandle, size.y}};
    case DrawerEdge::Right:
        return {{-style_.resizeHandle, 0.0f}, {0.0f, size.y}};
    }

    return {};
}

bool DrawerOverlay::IsOnHandle(Vec2 local) const noexcept {
    const Box2<float> handle = HandleRect();
    const Vec2 point = local - BodyOrigin();
    // 다 열린 몸체의 바깥 가장자리 띠다(움직이는 동안은 끌지 않는다).
    return !timer_ && progress_ >= 1.0f && point.x >= handle.min.x && point.x < handle.max.x &&
           point.y >= handle.min.y && point.y < handle.max.y;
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
