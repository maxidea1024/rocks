#include <UiWorld/WorldWidgetInteractionComponent.generated.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Engine/Engine.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/PlayerController.generated.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/WorldWidgetComponent.generated.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <World/Actor.generated.h>
#include <World/Debug/DebugDraw.h>
#include <World/Physics/HitResult.generated.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/World.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogWorldWidgetInteraction{"UiWorld.WorldWidget"};
// 디버그 그림이다(UE DebugSphereLineThickness 등 기본값).
constexpr Color InteractionDebugColor{255, 0, 0, 255};
constexpr float InteractionDebugRadius = 2.5f;
constexpr int32 InteractionDebugSegments = 12;

uint8 ButtonBit(input::MouseButton button) noexcept {
    return static_cast<uint8>(1u << static_cast<uint32>(button));
}

} // namespace

WorldWidgetInteractionComponent::WorldWidgetInteractionComponent(Allocator& allocator) noexcept
    : SceneComponent(allocator), hoveredWidgetChanged(allocator) {
    PrimaryTick().tick = true;
    PrimaryTick().phase = TickPhase::PrePhysics;
}

void WorldWidgetInteractionComponent::SetSource(WidgetInteractionSource source) noexcept {
    source_ = source;
}

WidgetInteractionSource WorldWidgetInteractionComponent::Source() const noexcept {
    return source_;
}

Result<void> WorldWidgetInteractionComponent::SetInteractionDistance(double centimeters) noexcept {
    if (!math::IsFinite(centimeters) || centimeters <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    interactionDistance_ = centimeters;
    return Result<void>::Success();
}

double WorldWidgetInteractionComponent::InteractionDistance() const noexcept {
    return interactionDistance_;
}

void WorldWidgetInteractionComponent::SetTraceChannel(CollisionChannel channel) noexcept {
    traceChannel_ = channel;
}

CollisionChannel WorldWidgetInteractionComponent::TraceChannel() const noexcept {
    return traceChannel_;
}

void WorldWidgetInteractionComponent::SetVirtualUser(uint32 userIndex,
                                                     uint32 pointerIndex) noexcept {
    if (virtualUserIndex_ == userIndex && pointerIndex_ == pointerIndex) {
        return;
    }

    ReleaseInput();
    virtualUserIndex_ = userIndex;
    pointerIndex_ = pointerIndex;
}

uint32 WorldWidgetInteractionComponent::VirtualUser() const noexcept {
    return FirstVirtualUser + virtualUserIndex_;
}

uint32 WorldWidgetInteractionComponent::PointerIndex() const noexcept {
    return pointerIndex_;
}

void WorldWidgetInteractionComponent::SetHitTesting(bool enabled) noexcept {
    hitTesting_ = enabled;
}

bool WorldWidgetInteractionComponent::IsHitTesting() const noexcept {
    return hitTesting_;
}

void WorldWidgetInteractionComponent::SetCustomHitResult(const HitResult& hit) noexcept {
    customHit_ = hit;
}

ObjectHandle WorldWidgetInteractionComponent::HoveredWidget() const noexcept {
    return hovered_;
}

ObjectHandle WorldWidgetInteractionComponent::FocusedWidget() const noexcept {
    return focused_;
}

bool WorldWidgetInteractionComponent::IsOverInteractable() const noexcept {
    return overInteractable_;
}

bool WorldWidgetInteractionComponent::IsOverFocusable() const noexcept {
    return overFocusable_;
}

bool WorldWidgetInteractionComponent::IsOverHitTestVisible() const noexcept {
    return overHitTestVisible_;
}

const HitResult& WorldWidgetInteractionComponent::LastHitResult() const noexcept {
    return lastHit_;
}

Vec2 WorldWidgetInteractionComponent::LocalHitLocation() const noexcept {
    return localHit_;
}

void WorldWidgetInteractionComponent::OnTick(const TickContext&) noexcept {
    if (auto updated = UpdatePointer(); !updated) {
        Log::Warning(LogWorldWidgetInteraction,
                     "World widget interaction component #{Slot} could not update its pointer: "
                     "{Error}",
                     Handle().slot, ErrorCodeName(updated.Error()));
    }
}

void WorldWidgetInteractionComponent::OnDisable() noexcept {
    ReleaseInput();
}

void WorldWidgetInteractionComponent::OnDestroy(EndPlayReason) noexcept {
    ReleaseInput();
}

const WorldWidgetPlayerView* WorldWidgetInteractionComponent::OwnerPlayerView() const noexcept {
    World& world = GetWorld();
    auto* widgets = world.GetSubsystem<WorldWidgetSubsystem>();
    auto* viewports = GetEngineSubsystem<GameViewportUiSubsystem>(world);
    if (widgets == nullptr || viewports == nullptr) {
        return nullptr;
    }

    auto& objects = world.Objects();
    const auto access = world.Access();
    // 소유 Actor가 컨트롤러이거나, 컨트롤러가 조종하는 Pawn이다.
    ObjectHandle controller = GetOwner();
    if (auto pawn = objects.Resolve<Pawn>(access, controller)) {
        controller = pawn.Value().Get().Value()->ControllerHandle();
    }

    auto player = objects.Resolve<PlayerController>(access, controller);
    if (!player) {
        return nullptr;
    }

    const ObjectHandle local = player.Value().Get().Value()->PlayerHandle();
    const auto players = viewports->Players();
    for (usize index = 0; index < players.Size(); ++index) {
        if (players[index] == local) {
            return widgets->PlayerView(static_cast<uint32>(index));
        }
    }

    return nullptr;
}

bool WorldWidgetInteractionComponent::MakeRay(Vec3d& origin, Vec3d& direction) noexcept {
    if (source_ == WidgetInteractionSource::World) {
        const Mat4d transform = WorldMatrix();
        origin = transform.TransformPoint({});
        direction = transform.TransformVector({1, 0, 0}).NormalizedOr({1, 0, 0});
        return true;
    }

    const WorldWidgetPlayerView* view = OwnerPlayerView();
    if (view == nullptr) {
        if (!missingPlayerNoted_) {
            Log::Warning(
                LogWorldWidgetInteraction,
                "World widget interaction component #{Slot} needs an owner controlled by a "
                "local player with a view",
                Handle().slot);
        }

        missingPlayerNoted_ = true;
        return false;
    }

    missingPlayerNoted_ = false;
    if (source_ == WidgetInteractionSource::Mouse && !view->hasPointer) {
        return false;
    }

    const Vec2 center = view->rectMin + view->rectSize * 0.5f;
    return view->RayThrough(source_ == WidgetInteractionSource::Mouse ? view->pointer : center,
                            origin, direction);
}

Result<void>
WorldWidgetInteractionComponent::CollectIgnored(Array<ObjectHandle>& ignored) const noexcept {
    auto& objects = GetWorld().Objects();
    const auto access = GetWorld().Access();
    ObjectHandle root;
    if (auto owner = objects.Resolve<Actor>(access, GetOwner())) {
        root = owner.Value().Get().Value()->RootComponent();
    }

    // 다른 Actor에 붙었으면 그 뿌리부터다.
    while (true) {
        auto component = objects.Resolve<SceneComponent>(access, root);
        if (!component || component.Value().Get().Value()->Parent().IsNull()) {
            break;
        }

        root = component.Value().Get().Value()->Parent();
    }

    Array<ObjectHandle> open(GetWorld().Objects().ObjectAllocator());
    if (auto pushed = open.TryPushBack(root); !pushed) {
        return pushed;
    }

    while (open.Size() != 0) {
        const ObjectHandle handle = open[open.Size() - 1];
        (void)open.TryPopBack();
        auto component = objects.Resolve<SceneComponent>(access, handle);
        if (!component) {
            continue;
        }

        for (const ObjectHandle child : component.Value().Get().Value()->Children()) {
            if (auto pushed = open.TryPushBack(child); !pushed) {
                return pushed;
            }
        }

        if (objects.Resolve<PrimitiveComponent>(access, handle) &&
            !objects.Resolve<WorldWidgetComponent>(access, handle)) {
            if (auto pushed = ignored.TryPushBack(handle); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

bool WorldWidgetInteractionComponent::CanInteract(
    const WorldWidgetComponent& component) const noexcept {
    return component.IsEnabled() && component.IsVisible() && !component.IsScreenSpace() &&
           !component.GetWidget().IsNull() &&
           (!GetWorld().IsFramePaused() || component.GetTickSettings().tickWhenPaused);
}

Result<ObjectHandle> WorldWidgetInteractionComponent::Trace() noexcept {
    World& world = GetWorld();
    auto& objects = world.Objects();
    const auto access = world.Access();
    lastHit_ = {};
    if (source_ == WidgetInteractionSource::Custom) {
        lastHit_ = customHit_;
        auto component = objects.Resolve<WorldWidgetComponent>(access, customHit_.component);
        if (!component) {
            return Result<ObjectHandle>::Success({});
        }

        const Vec3d along = customHit_.traceEnd - customHit_.traceStart;
        if (along.LengthSquared() > 0) {
            rayOrigin_ = customHit_.traceStart;
            rayDirection_ = along.NormalizedOr({1, 0, 0});
        } else {
            // 방향을 모르면 맞은 점으로 면을 곧게 본다.
            const Vec3d forward = component.Value()
                                      .Get()
                                      .Value()
                                      ->WorldMatrix()
                                      .TransformVector({1, 0, 0})
                                      .NormalizedOr({1, 0, 0});
            rayOrigin_ = customHit_.impactPoint + forward;
            rayDirection_ = -forward;
        }

        const bool usable = CanInteract(*component.Value().Get().Value());
        return Result<ObjectHandle>::Success(usable ? customHit_.component : ObjectHandle{});
    }

    Vec3d origin, direction;
    if (!MakeRay(origin, direction)) {
        return Result<ObjectHandle>::Success({});
    }

    rayOrigin_ = origin;
    rayDirection_ = direction;
    Array<ObjectHandle> ignored(world.Objects().ObjectAllocator());
    if (auto collected = CollectIgnored(ignored); !collected) {
        return Result<ObjectHandle>::Failure(collected.Error());
    }

    QueryParams params;
    params.ignoreComponents = ignored.View();
    Array<HitResult> hits(world.Objects().ObjectAllocator());
    auto traced = LineTraceAll(world, origin, origin + direction * interactionDistance_,
                               QueryFilter::ByChannel(traceChannel_), params, hits);
    if (!traced) {
        return Result<ObjectHandle>::Failure(traced.Error());
    }

    lastHit_.traceStart = origin;
    lastHit_.traceEnd = origin + direction * interactionDistance_;
    for (const HitResult& hit : hits) {
        auto component = objects.Resolve<WorldWidgetComponent>(access, hit.component);
        if (component) {
            if (!component.Value().Get().Value()->IsVisible()) {
                continue;
            }

            lastHit_ = hit;
            const bool usable = CanInteract(*component.Value().Get().Value());
            return Result<ObjectHandle>::Success(usable ? hit.component : ObjectHandle{});
        }

        // 위젯이 아닌 것이 막았다.
        if (hit.blockingHit) {
            lastHit_ = hit;
            break;
        }
    }

    return Result<ObjectHandle>::Success({});
}

void WorldWidgetInteractionComponent::SetHovered(ObjectHandle component) noexcept {
    if (hovered_ == component) {
        return;
    }

    World& world = GetWorld();
    const ObjectHandle previous = hovered_;
    hovered_ = component;
    if (auto old =
            world.Objects().ResolveForWrite<WorldWidgetComponent>(world.Access(), previous)) {
        auto& widget = *old.Value().Get().Value();
        widget.WindowApplication().ClearHover(VirtualUser());
        widget.WindowApplication().ForgetPointer(VirtualUser());
        widget.RequestRedraw();
    }

    hoveredWidgetChanged.Broadcast({world.Objects(), world.Access(), Handle()},
                                   WeakObjectRef<WorldWidgetComponent>(component),
                                   WeakObjectRef<WorldWidgetComponent>(previous));
}

void WorldWidgetInteractionComponent::ReadHoverState() noexcept {
    overInteractable_ = false;
    overFocusable_ = false;
    overHitTestVisible_ = false;
    World& world = GetWorld();
    auto hovered = world.Objects().ResolveForWrite<WorldWidgetComponent>(world.Access(), hovered_);
    if (!hovered) {
        return;
    }

    auto& app = hovered.Value().Get().Value()->WindowApplication();
    const Element* element = app.HitTest(localHit_);
    overHitTestVisible_ = element != nullptr;
    for (; element != nullptr; element = element->Parent()) {
        if (element->IsEnabled()) {
            overInteractable_ = overInteractable_ || element->IsInteractable();
            overFocusable_ = overFocusable_ || element->SupportsKeyboardFocus();
        }
    }
}

ObjectHandle WorldWidgetInteractionComponent::PointerTarget() noexcept {
    if (pressed_.IsNull()) {
        return hovered_;
    }

    World& world = GetWorld();
    auto pressed = world.Objects().ResolveForWrite<WorldWidgetComponent>(world.Access(), pressed_);
    if (!pressed || !pressed.Value().Get().Value()->WindowApplication().HasPointerCapture(
                        PointerSource::Mouse, VirtualUser(), pointerIndex_)) {
        pressed_ = {};
        return hovered_;
    }

    return pressed_;
}

Result<bool> WorldWidgetInteractionComponent::RoutePointer(ObjectHandle target,
                                                           PointerEventType type,
                                                           input::MouseButton button,
                                                           float wheel) noexcept {
    if (target.IsNull()) {
        return Result<bool>::Success(false);
    }

    World& world = GetWorld();
    auto component = world.Objects().ResolveForWrite<WorldWidgetComponent>(world.Access(), target);
    if (!component) {
        return Result<bool>::Failure(component.Error());
    }

    auto& widget = *component.Value().Get().Value();
    widget.RequestRedraw();
    return widget.RoutePointerRay(
        rayOrigin_, rayDirection_,
        {type, {}, pointerIndex_, VirtualUser(), PointerSource::Mouse, button, wheel});
}

Result<void> WorldWidgetInteractionComponent::UpdatePointer() noexcept {
    if (!hitTesting_ || !IsEnabled() || !HasWorld()) {
        return Result<void>::Success();
    }

    ObjectAccessScope scope(GetWorld().Access());
    auto traced = Trace();
    if (!traced) {
        SetHovered({});
        ReadHoverState();
        return Result<void>::Failure(traced.Error());
    }

    if (!traced.Value().IsNull()) {
        auto component =
            GetWorld().Objects().Resolve<WorldWidgetComponent>(GetWorld().Access(), traced.Value());
        if (component) {
            if (auto local =
                    component.Value().Get().Value()->RayToLocal(rayOrigin_, rayDirection_)) {
                localHit_ = local.Value();
            }
        }
    }

    SetHovered(traced.Value());
    if (showDebug_ &&
        (source_ == WidgetInteractionSource::World || source_ == WidgetInteractionSource::Custom)) {
        DrawDebugLine(GetWorld(), rayOrigin_,
                      hovered_.IsNull() ? rayOrigin_ + rayDirection_ * interactionDistance_
                                        : lastHit_.impactPoint,
                      InteractionDebugColor);
    }

    if (showDebug_ && !hovered_.IsNull()) {
        DrawDebugSphere(GetWorld(), lastHit_.impactPoint, InteractionDebugRadius,
                        InteractionDebugSegments, InteractionDebugColor);
    }

    auto moved = RoutePointer(PointerTarget(), PointerEventType::Move, input::MouseButton::Left, 0);
    ReadHoverState();
    // 위젯이 아직 준비되지 않은 것(NotReady)은 다음 Tick에 다시 본다.
    return moved || moved.Error() == ErrorCode::NotReady ? Result<void>::Success()
                                                         : Result<void>::Failure(moved.Error());
}

Result<bool> WorldWidgetInteractionComponent::PressPointerKey(input::MouseButton button) noexcept {
    if (button >= input::MouseButton::Count) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (!HasWorld() || !IsEnabled()) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    if ((pressedButtons_ & ButtonBit(button)) != 0) {
        return Result<bool>::Success(false);
    }

    ObjectAccessScope scope(GetWorld().Access());
    pressedButtons_ |= ButtonBit(button);
    // 아직 가리킨 것이 없으면(터치처럼 누르면서 닿음) 지금 찾는다.
    if (hovered_.IsNull()) {
        if (auto updated = UpdatePointer(); !updated) {
            return Result<bool>::Failure(updated.Error());
        }
    }

    const ObjectHandle target = PointerTarget();
    auto routed = RoutePointer(target, PointerEventType::Down, button, 0);
    if (!routed || target.IsNull()) {
        return routed;
    }

    World& world = GetWorld();
    auto component = world.Objects().ResolveForWrite<WorldWidgetComponent>(world.Access(), target);
    if (component) {
        auto& app = component.Value().Get().Value()->WindowApplication();
        if (app.HasPointerCapture(PointerSource::Mouse, VirtualUser(), pointerIndex_)) {
            pressed_ = target;
        }

        // 초점을 받는 것이 없는 자리를 누르면 이 포인터의 focus는 없어진다.
        MoveFocusTo(app.GetFocus(VirtualUser()) ? target : ObjectHandle{});
    }

    return routed;
}

Result<bool>
WorldWidgetInteractionComponent::ReleasePointerKey(input::MouseButton button) noexcept {
    if (button >= input::MouseButton::Count) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (!HasWorld() || (pressedButtons_ & ButtonBit(button)) == 0) {
        return Result<bool>::Success(false);
    }

    ObjectAccessScope scope(GetWorld().Access());
    pressedButtons_ &= static_cast<uint8>(~ButtonBit(button));
    auto routed = RoutePointer(PointerTarget(), PointerEventType::Up, button, 0);
    // 놓음으로 capture가 풀렸으면 잊는다.
    (void)PointerTarget();
    return routed;
}

Result<bool> WorldWidgetInteractionComponent::ScrollWheel(float delta) noexcept {
    if (!math::IsFinite(delta)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (!HasWorld()) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    ObjectAccessScope scope(GetWorld().Access());
    return RoutePointer(PointerTarget(), PointerEventType::Wheel, input::MouseButton::Left, delta);
}

Result<bool>
WorldWidgetInteractionComponent::RouteKeyEvent(const input::InputEvent& event) noexcept {
    if (!HasWorld() || focused_.IsNull()) {
        return Result<bool>::Success(false);
    }

    World& world = GetWorld();
    ObjectAccessScope scope(world.Access());
    auto component =
        world.Objects().ResolveForWrite<WorldWidgetComponent>(world.Access(), focused_);
    if (!component) {
        focused_ = {};
        return Result<bool>::Success(false);
    }

    auto& widget = *component.Value().Get().Value();
    widget.RequestRedraw();
    return widget.RouteVirtualKey(VirtualUser(), event);
}

Result<bool> WorldWidgetInteractionComponent::PressKey(input::Key key, bool repeat) noexcept {
    return RouteKeyEvent(input::InputEvent::KeyDown(key, repeat));
}

Result<bool> WorldWidgetInteractionComponent::ReleaseKey(input::Key key) noexcept {
    return RouteKeyEvent(input::InputEvent::KeyUp(key));
}

Result<bool> WorldWidgetInteractionComponent::PressAndReleaseKey(input::Key key) noexcept {
    auto pressed = PressKey(key, false);
    auto released = ReleaseKey(key);
    if (!pressed || !released) {
        return Result<bool>::Failure(!pressed ? pressed.Error() : released.Error());
    }

    return Result<bool>::Success(pressed.Value() || released.Value());
}

Result<bool> WorldWidgetInteractionComponent::SendText(StringView text) noexcept {
    auto points = text.TryCodePoints();
    if (!points) {
        return Result<bool>::Failure(points.Error());
    }

    bool handled = false;
    for (const char32_t point : points.Value()) {
        auto routed = RouteKeyEvent(input::InputEvent::Text(static_cast<uint32>(point)));
        if (!routed) {
            return routed;
        }

        handled = handled || routed.Value();
    }

    return Result<bool>::Success(handled);
}

void WorldWidgetInteractionComponent::MoveFocusTo(ObjectHandle component) noexcept {
    if (focused_ == component) {
        return;
    }

    World& world = GetWorld();
    if (auto old =
            world.Objects().ResolveForWrite<WorldWidgetComponent>(world.Access(), focused_)) {
        auto& widget = *old.Value().Get().Value();
        (void)widget.WindowApplication().SetFocus(VirtualUser(), SharedPtr<Element>{});
        widget.RequestRedraw();
    }

    focused_ = component;
}

Result<void> WorldWidgetInteractionComponent::SetFocus(ObjectHandle component,
                                                       ObjectHandle widget) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    World& world = GetWorld();
    ObjectAccessScope scope(world.Access());
    if (widget.IsNull()) {
        MoveFocusTo({});
        return Result<void>::Success();
    }

    auto target = world.Objects().ResolveForWrite<WorldWidgetComponent>(world.Access(), component);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    if (auto ready = target.Value().Get().Value()->PrepareWindow(); !ready) {
        return ready;
    }

    auto content = world.Objects().Resolve<Widget>(world.Access(), widget);
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    auto element = content.Value().Get().Value()->CachedElement();
    if (!element) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto focused =
        target.Value().Get().Value()->WindowApplication().SetFocus(VirtualUser(), element);
    if (focused) {
        MoveFocusTo(component);
    }

    return focused;
}

void WorldWidgetInteractionComponent::ReleaseInput() noexcept {
    if (!HasWorld()) {
        return;
    }

    ObjectAccessScope scope(GetWorld().Access());
    if (const ObjectHandle target = PointerTarget(); !pressed_.IsNull()) {
        (void)RoutePointer(target, PointerEventType::Cancel, input::MouseButton::Left, 0);
    }

    pressed_ = {};
    pressedButtons_ = 0;
    MoveFocusTo({});
    SetHovered({});
    ReadHoverState();
}

} // namespace rocks::ui
