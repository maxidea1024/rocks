#include <Base/Compiler.h>
#include <UiWorld/WorldWidgetComponent.generated.h>
#include <UiWorld/UiWorld.module.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <World/World.h>

namespace rocks::ui {

Result<void> RegisterUiWorldTypes(ModuleRegistration& registration) noexcept {
    return generated::UiWorld::RegisterModuleTypes(registration);
}

namespace {

#if ROCKS_WITH_EDITOR_DATA
// 편집한 창 크기의 상한이다(픽셀 — GPU 텍스처 한 변의 상한).
constexpr float MaxDrawSize = 16384.0f;
#endif

} // namespace

WorldWidgetComponent::WorldWidgetComponent(Allocator& allocator) noexcept
    : SceneComponent(allocator), window_(allocator) {
}

ObjectHandle WorldWidgetComponent::GetWidget() const noexcept {
    return widget_.Handle();
}

Vec2 WorldWidgetComponent::DrawSize() const noexcept {
    return drawSize_;
}

Vec2 WorldWidgetComponent::Pivot() const noexcept {
    return pivot_;
}

bool WorldWidgetComponent::IsScreenSpace() const noexcept {
    return space_ == WidgetSpace::Screen;
}

Application& WorldWidgetComponent::WindowApplication() noexcept {
    return window_;
}

SharedPtr<Element> WorldWidgetComponent::WindowRoot() const noexcept {
    return root_;
}

Result<void> WorldWidgetComponent::SetWidget(ObjectHandle widget) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (widget == widget_.Handle()) {
        return Result<void>::Success();
    }

    auto& objects = GetWorld().Objects();
    const ObjectHandle previous = widget_.Handle();
    auto result = objects.SetReference(objects.OwnerAccess(), Handle(), widget_, widget);
    if (result) {
        ResetWindow(previous);
    }

    return result;
}

Result<void> WorldWidgetComponent::SetDrawSize(Vec2 pixels) noexcept {
    if (!pixels.IsFinite() || pixels.x < 1 || pixels.y < 1 ||
        double(pixels.x) > NumericLimits<uint32>::Max() ||
        double(pixels.y) > NumericLimits<uint32>::Max() || pixels.x != math::Floor(pixels.x) ||
        pixels.y != math::Floor(pixels.y)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return AssignDrawSize(pixels);
}

Result<void> WorldWidgetComponent::SetPivot(Vec2 pivot) noexcept {
    if (!pivot.IsFinite() || pivot.x < 0 || pivot.x > 1 || pivot.y < 0 || pivot.y > 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return AssignPivot(pivot);
}

void WorldWidgetComponent::DetachLayer() noexcept {
    if (auto canvas = layer_.Lock(); canvas && root_ && root_->Parent() == canvas.Get()) {
        canvas->RemoveChild(*root_);
    }

    layer_ = {};
}

void WorldWidgetComponent::SetScreenSpace(bool enabled, uint32 playerId) noexcept {
    if (IsScreenSpace() != enabled || playerId_ != playerId) {
        ChangeFieldNow(EditEffect::Rebuild, &WorldWidgetComponent::AssignSpace,
                       enabled ? WidgetSpace::Screen : WidgetSpace::World);
        ChangeFieldNow(EditEffect::Rebuild, &WorldWidgetComponent::AssignPlayerId, playerId);
        RefreshLayer();
    }
}

void WorldWidgetComponent::RefreshLayer() noexcept {
    DetachLayer();
    window_.SetRoot({});
    if (!IsScreenSpace() && root_) {
        window_.SetRoot(root_);
    }
}

void WorldWidgetComponent::OnLayerFieldAssigned() noexcept {
    DeferEditEffect(EditEffect::Rebuild);
}

void WorldWidgetComponent::ApplyEditEffects(uint8 effects) noexcept {
    SceneComponent::ApplyEditEffects(effects);
    if ((effects & EditEffectBit(EditEffect::Rebuild)) != 0) {
        RefreshLayer();
    }
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> WorldWidgetComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<WorldWidgetComponent>;
    if (field == Type::NotifyId<&WorldWidgetComponent::drawSize_>()) {
        // 창 크기는 1 이상인 정수 픽셀이다.
        return AssignDrawSize(Vec2(math::Clamp(math::Floor(drawSize_.x), 1.0f, MaxDrawSize),
                                   math::Clamp(math::Floor(drawSize_.y), 1.0f, MaxDrawSize)));
    }

    if (field == Type::NotifyId<&WorldWidgetComponent::pivot_>()) {
        return AssignPivot(
            Vec2(math::Clamp(pivot_.x, 0.0f, 1.0f), math::Clamp(pivot_.y, 0.0f, 1.0f)));
    }

    return SceneComponent::SettleEditedField(field);
}
#endif

Result<void> WorldWidgetComponent::EnsureRoot() noexcept {
    if (!IsEnabled() || !HasWorld() || widget_.Handle().IsNull()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (root_) {
        return Result<void>::Success();
    }

    auto& objects = GetWorld().Objects();
    auto widget = objects.ResolveForWrite<UserWidget>(objects.OwnerAccess(), widget_.Handle());
    if (!widget) {
        return Result<void>::Failure(widget.Error());
    }

    auto built = widget.Value().Get().Value()->TakeElement(objects);
    if (!built) {
        return Result<void>::Failure(built.Error());
    }

    if (built.Value()->Parent()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    root_ = Move(built.Value());
    if (!IsScreenSpace()) {
        window_.SetRoot(root_);
    }

    return Result<void>::Success();
}

Result<void> WorldWidgetComponent::PrepareWindow() noexcept {
    if (IsScreenSpace()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    auto root = EnsureRoot();
    if (!root) {
        return root;
    }

    return window_.PrepareLayout(Geometry::Root(drawSize_, {}), 1);
}

void WorldWidgetComponent::ResetWindow(ObjectHandle owner) noexcept {
    DetachLayer();
    window_.SetRoot({});
    if (root_ && !owner.IsNull() && HasWorld()) {
        auto& objects = GetWorld().Objects();
        if (auto widget = objects.ResolveForWrite<UserWidget>(objects.OwnerAccess(), owner)) {
            widget.Value().Get().Value()->ReleaseElements();
        }
    }

    root_ = {};
}

void WorldWidgetComponent::OnDisable() noexcept {
    ResetWindow(widget_.Handle());
}

void WorldWidgetComponent::OnDestroy(EndPlayReason) noexcept {
    ResetWindow(widget_.Handle());
    window_.Shutdown();
}

void WorldWidgetComponent::PlaneCorners(Vec3d& topLeft, Vec3d& topRight,
                                        Vec3d& bottomLeft) const noexcept {
    const Mat4d transform = WorldMatrix();
    const double y = double(pivot_.x) * drawSize_.x, z = double(pivot_.y) * drawSize_.y;
    topLeft = transform.TransformPoint({0, y, z});
    topRight = transform.TransformPoint({0, y - drawSize_.x, z});
    bottomLeft = transform.TransformPoint({0, y, z - drawSize_.y});
}

Result<Vec2> WorldWidgetComponent::RayToLocal(Vec3d origin, Vec3d direction) const noexcept {
    if (!origin.IsFinite() || !direction.IsFinite()) {
        return Result<Vec2>::Failure(ErrorCode::InvalidArgument);
    }

    auto inverse = WorldMatrix().TryInverse();
    if (!inverse) {
        return Result<Vec2>::Failure(inverse.Error());
    }

    const auto at = inverse.Value().TransformPoint(origin);
    const auto ray = inverse.Value().TransformVector(direction);
    if (ray.x == 0) {
        return Result<Vec2>::Failure(ErrorCode::NotFound);
    }

    const double distance = -at.x / ray.x;
    if (distance < 0 || !math::IsFinite(distance)) {
        return Result<Vec2>::Failure(ErrorCode::NotFound);
    }

    const auto hit = at + ray * distance;
    Vec2 local{static_cast<float>(double(pivot_.x) * drawSize_.x - hit.y),
               static_cast<float>(double(pivot_.y) * drawSize_.y - hit.z)};
    if (!local.IsFinite()) {
        return Result<Vec2>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<Vec2>::Success(local);
}

Result<bool> WorldWidgetComponent::RoutePointerRay(Vec3d origin, Vec3d direction,
                                                   PointerEvent event) noexcept {
    auto ready = PrepareWindow();
    if (!ready) {
        return Result<bool>::Failure(ready.Error());
    }

    auto cache = window_.UpdateArrangedPaintCache();
    if (!cache) {
        return Result<bool>::Failure(cache.Error());
    }

    auto local = RayToLocal(origin, direction);
    if (!local) {
        if (local.Error() != ErrorCode::NotFound) {
            return Result<bool>::Failure(local.Error());
        }

        event.type = PointerEventType::Cancel;
        event.position = {};
    } else {
        event.position = local.Value();
    }

    return window_.RoutePointer(event);
}

Result<bool> WorldWidgetComponent::RouteVirtualKey(uint32 userId,
                                                   const input::InputEvent& event) noexcept {
    auto ready = PrepareWindow();
    if (!ready) {
        return Result<bool>::Failure(ready.Error());
    }

    return window_.RouteKey(userId, event);
}

Result<bool> WorldWidgetComponent::ProjectToPlayer(uint32 playerId, const Mat4d& viewProjection,
                                                   Vec2 viewportSize,
                                                   const SharedPtr<AnchorCanvas>& layer) noexcept {
    if (!IsScreenSpace() || !layer || !viewportSize.IsFinite() || viewportSize.x <= 0 ||
        viewportSize.y <= 0) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (playerId != playerId_) {
        return Result<bool>::Success(false);
    }

    const auto position = WorldMatrix().TransformPoint({});
    const auto clip = viewProjection.TransformVector4({position.x, position.y, position.z, 1});
    if (!clip.IsFinite()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (!IsEnabled() || clip.w <= 0 || clip.z < 0 || clip.z > clip.w ||
        math::Abs(clip.x) > clip.w || math::Abs(clip.y) > clip.w) {
        DetachLayer();
        return Result<bool>::Success(false);
    }

    auto ready = EnsureRoot();
    if (!ready) {
        return Result<bool>::Failure(ready.Error());
    }

    const float x = static_cast<float>((clip.x / clip.w + 1) * 0.5) * viewportSize.x;
    const float y = static_cast<float>((1 - clip.y / clip.w) * 0.5) * viewportSize.y;
    CanvasSlot slot;
    slot.offset = {x, y, drawSize_.x, drawSize_.y};
    slot.alignment = pivot_;
    if (layer_.Lock().Get() != layer.Get()) {
        DetachLayer();
    }

    auto placed = root_->Parent() == layer.Get() ? layer->SetSlot(*root_, slot)
                                                 : layer->TryAddSlot(root_, slot);
    if (!placed) {
        return Result<bool>::Failure(placed.Error());
    }

    layer_ = layer;
    return Result<bool>::Success(true);
}

} // namespace rocks::ui
