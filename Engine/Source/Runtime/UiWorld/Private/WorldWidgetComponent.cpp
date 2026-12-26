#include <Base/Compiler.h>
#include <UiWorld/WorldWidgetComponent.generated.h>
#include <UiWorld/UiWorld.module.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <Collision/CollisionShape.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Engine/Engine.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogWorldWidget{"UiWorld.WorldWidget"};

// 충돌 상자의 로컬 x 반폭과 중심이다(UE UpdateBodySetup — 두께 0.01 cm, 중심 0.5 cm).
constexpr double WidgetBodyHalfDepth = 0.005;
constexpr double WidgetBodyCenterX = 0.5;
// bounds의 로컬 x 반폭이다(UE CalcBounds).
constexpr double WidgetBoundsHalfDepth = 1.0;
constexpr float MinimumArcAngle = 1.0f;
constexpr float MaximumArcAngle = 180.0f;
#if ROCKS_WITH_EDITOR_DATA
// 편집한 창 크기의 상한이다(픽셀 — GPU 텍스처 한 변의 상한).
constexpr float MaxDrawSize = 16384.0f;
#endif

// 원통 조각의 값이다. 원의 중심은 로컬 x = apothem이고 호는 x ≤ 0 쪽으로 휜다.
struct CylinderArc {
    double angle = 0.0;
    double radius = 0.0;
    double apothem = 0.0;
    double chord = 0.0;
};

CylinderArc MakeCylinderArc(double arcLength, double degrees) noexcept {
    CylinderArc arc;
    arc.angle = math::DegreesToRadians(degrees);
    arc.radius = arcLength / arc.angle;
    arc.apothem = arc.radius * math::Cos(arc.angle * 0.5);
    arc.chord = 2.0 * arc.radius * math::Sin(arc.angle * 0.5);
    return arc;
}

} // namespace

Result<void> RegisterUiWorldTypes(ModuleRegistration& registration) noexcept {
    return generated::UiWorld::RegisterModuleTypes(registration);
}

WorldWidgetComponent::WorldWidgetComponent(Allocator& allocator) noexcept
    : MeshComponent(allocator), widgetAsset_(allocator), window_(allocator) {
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
        // 준비하던 위젯 에셋이 있으면 그만둔다.
        if (widget.IsNull()) {
            NotifyWidgetChanged();
        }

        return Result<void>::Success();
    }

    auto& objects = GetWorld().Objects();
    const ObjectHandle previous = widget_.Handle();
    auto result = objects.SetReference(objects.OwnerAccess(), Handle(), widget_, widget);
    if (result) {
        NotifyWidgetChanged();
        ResetWindow(previous);
        // 앞 위젯의 크기와 그림을 남기지 않는다. 수동 다시 그리기여도 새 위젯은 한 번 그린다.
        redrawRequested_ = true;
        if (drawAtDesiredSize_) {
            ApplyDrawSize({});
        }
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

    ChangeFieldNow(EditEffect::Rebuild, &WorldWidgetComponent::AssignDrawSize, pixels);
    if (!drawAtDesiredSize_) {
        ApplyDrawSize(drawSize_);
    }

    return Result<void>::Success();
}

Vec2 WorldWidgetComponent::CurrentDrawSize() const noexcept {
    return currentDrawSize_;
}

void WorldWidgetComponent::SetDrawAtDesiredSize(bool enabled) noexcept {
    if (drawAtDesiredSize_ == enabled) {
        return;
    }

    ChangeFieldNow(EditEffect::Rebuild, &WorldWidgetComponent::AssignDrawAtDesiredSize, enabled);
    // 켜면 다음 배치가 크기를 정한다.
    if (!enabled) {
        ApplyDrawSize(drawSize_);
    }
}

bool WorldWidgetComponent::DrawsAtDesiredSize() const noexcept {
    return drawAtDesiredSize_;
}

void WorldWidgetComponent::SetGeometryMode(WidgetGeometryMode mode) noexcept {
    if (geometryMode_ != mode) {
        ChangeFieldNow(EditEffect::Rebuild, &WorldWidgetComponent::AssignGeometryMode, mode);
        RefreshShape();
    }
}

WidgetGeometryMode WorldWidgetComponent::GeometryMode() const noexcept {
    return geometryMode_;
}

Result<void> WorldWidgetComponent::SetCylinderArcAngle(float degrees) noexcept {
    if (!math::IsFinite(degrees) || degrees < MinimumArcAngle || degrees > MaximumArcAngle) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (cylinderArcAngle_ != degrees) {
        ChangeFieldNow(EditEffect::Rebuild, &WorldWidgetComponent::AssignCylinderArcAngle, degrees);
        if (geometryMode_ == WidgetGeometryMode::Cylinder) {
            RefreshShape();
        }
    }

    return Result<void>::Success();
}

float WorldWidgetComponent::CylinderArcAngle() const noexcept {
    return cylinderArcAngle_;
}

void WorldWidgetComponent::ApplyDrawSize(Vec2 size) noexcept {
    if (currentDrawSize_ != size) {
        currentDrawSize_ = size;
        RefreshShape();
    }
}

void WorldWidgetComponent::RefreshShape() noexcept {
    InvalidateBounds();
    if (!IsRegistered()) {
        return;
    }

    MarkRenderStateDirtyIfPresent();
    // 상자가 생기거나 없어지면 물리 상태를 만들거나 지운다(실패는 그 함수가 Warning으로 남긴다).
    if (WantsSystemState(SystemStateKind::Physics) != HasSystemState(SystemStateKind::Physics)) {
        (void)RecreateSystemStateNow(SystemStateKind::Physics);
    } else {
        UpdateBodyGeometry();
    }
}

double WorldWidgetComponent::PlaneWidth() const noexcept {
    return geometryMode_ == WidgetGeometryMode::Cylinder
               ? MakeCylinderArc(currentDrawSize_.x, cylinderArcAngle_).chord
               : static_cast<double>(currentDrawSize_.x);
}

Result<void> WorldWidgetComponent::BuildBodyGeometry(BodyGeometry& geometry) const noexcept {
    if (IsScreenSpace() || currentDrawSize_.x <= 0 || currentDrawSize_.y <= 0) {
        return Result<void>::Success();
    }

    const double width = PlaneWidth(), height = currentDrawSize_.y;
    BodyShapeElement box = BodyShapeElement::Box({WidgetBodyHalfDepth, width * 0.5, height * 0.5});
    box.center = {WidgetBodyCenterX, width * (pivot_.x - 0.5), height * (pivot_.y - 0.5)};
    return geometry.Add(box);
}

CollisionShape WorldWidgetComponent::GetCollisionShape(double inflation) const noexcept {
    if (IsScreenSpace()) {
        return CollisionShape::Box(Vec3d::Zero());
    }

    const Vec3d half(WidgetBodyHalfDepth, PlaneWidth() * 0.5, currentDrawSize_.y * 0.5);
    return CollisionShape::Box(half * WorldScale3D()).Inflate(inflation);
}

bool WorldWidgetComponent::TryLocalBounds(ComponentBounds& local) const noexcept {
    local = ComponentBounds{};
    if (IsScreenSpace()) {
        return true;
    }

    // 원통은 호가 휜 깊이만큼 뒤로 늘린다(UE는 평면 깊이만 본다 — 가장자리가 일찍 잘린다).
    double back = 0.0;
    if (geometryMode_ == WidgetGeometryMode::Cylinder) {
        const CylinderArc arc = MakeCylinderArc(currentDrawSize_.x, cylinderArcAngle_);
        back = arc.radius - arc.apothem;
    }

    const double width = PlaneWidth(), height = currentDrawSize_.y;
    local.origin = {WidgetBodyCenterX - back * 0.5, width * (pivot_.x - 0.5),
                    height * (pivot_.y - 0.5)};
    local.boxExtent = {WidgetBoundsHalfDepth + back * 0.5, width * 0.5, height * 0.5};
    local.sphereRadius = local.boxExtent.Length();
    return true;
}

Result<void> WorldWidgetComponent::OnRegister() noexcept {
    // 역직렬화는 setter를 거치지 않는다. 물리 상태를 만들기 전에 크기를 맞춘다.
    currentDrawSize_ = drawAtDesiredSize_ ? Vec2{} : drawSize_;
    InvalidateBounds();
    if (auto registered = MeshComponent::OnRegister(); !registered) {
        return registered;
    }

    // Subsystem이 없는 World(시험·도구)에서는 호출자가 직접 그린다.
    auto* widgets = GetWorld().GetSubsystem<WorldWidgetSubsystem>();
    if (widgets == nullptr) {
        return Result<void>::Success();
    }

    auto added = widgets->AddComponent(Handle());
    if (!added) {
        MeshComponent::OnUnregister();
    }

    return added;
}

void WorldWidgetComponent::OnUnregister() noexcept {
    if (auto* widgets = GetWorld().GetSubsystem<WorldWidgetSubsystem>()) {
        widgets->RemoveComponent(Handle());
    }

    MeshComponent::OnUnregister();
}

void WorldWidgetComponent::OnStart() noexcept {
    MeshComponent::OnStart();
    started_ = true;
    if (auto created = CreateConfiguredWidget(); !created) {
        Log::Error(LogWorldWidget,
                   "World widget component #{Slot} could not create its widget (widget asset "
                   "{Asset}): {Error}",
                   Handle().slot, widgetAsset_.asset, ErrorCodeName(created.Error()));
    }
}

Result<void> WorldWidgetComponent::SetWidgetClass(ClassRef<UserWidget> type) noexcept {
    if (widgetClass_ == type) {
        return Result<void>::Success();
    }

    ChangeField(&WorldWidgetComponent::AssignWidgetClass, type);
    // 위젯 에셋이 있으면 클래스는 쓰이지 않는다.
    if (!started_ || !widgetAsset_.asset.IsNull()) {
        return Result<void>::Success();
    }

    auto cleared = SetWidget({});
    return cleared ? CreateConfiguredWidget() : Move(cleared);
}

ClassRef<UserWidget> WorldWidgetComponent::WidgetClass() const noexcept {
    return widgetClass_;
}

Result<void>
WorldWidgetComponent::SetWidgetAsset(const SoftObjectRef<WidgetAsset>& asset) noexcept {
    if (asset.objectPath.ByteCount() != 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (widgetAsset_ == asset) {
        return Result<void>::Success();
    }

    // 통지를 낼 수 없으면 아무것도 바꾸지 않는다.
    if (auto ready = CheckNotifyAccess(); !ready) {
        return ready;
    }

    if (auto assigned = AssignWidgetAsset(asset); !assigned) {
        return assigned;
    }

    if (!started_) {
        return Result<void>::Success();
    }

    auto cleared = SetWidget({});
    return cleared ? CreateConfiguredWidget() : Move(cleared);
}

const SoftObjectRef<WidgetAsset>& WorldWidgetComponent::GetWidgetAsset() const noexcept {
    return widgetAsset_;
}

void WorldWidgetComponent::NotifyWidgetChanged() noexcept {
    if (auto* widgets = GetWorld().GetSubsystem<WorldWidgetSubsystem>()) {
        widgets->OnWidgetChanged(Handle());
    }
}

Result<void> WorldWidgetComponent::ProvideTextShaper(ObjectRegistry& objects,
                                                     UserWidget& widget) noexcept {
    auto* viewports = GetEngineSubsystem<GameViewportUiSubsystem>(GetWorld());
    if (viewports == nullptr || !viewports->TextShaper()) {
        return Result<void>::Success();
    }

    // 트리는 초기화할 때 생긴다.
    if (auto ready = widget.Initialize(objects); !ready) {
        return ready;
    }

    auto tree = objects.ResolveForWrite<WidgetTree>(objects.OwnerAccess(), widget.Tree());
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    WidgetTree& widgets = *tree.Value().Get().Value();
    if (!widgets.GetTextShaper()) {
        widgets.SetTextShaper(viewports->TextShaper());
    }

    return Result<void>::Success();
}

Result<void> WorldWidgetComponent::CreateConfiguredWidget() noexcept {
    if (!widget_.Handle().IsNull()) {
        return Result<void>::Success();
    }

    if (widgetAsset_.asset.IsNull()) {
        return CreateWidgetFromClass();
    }

    // 저장된 값은 setter를 거치지 않는다.
    if (widgetAsset_.objectPath.ByteCount() != 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto* widgets = GetWorld().GetSubsystem<WorldWidgetSubsystem>();
    return widgets != nullptr ? widgets->RequestWidget(Handle(), widgetAsset_.asset)
                              : Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> WorldWidgetComponent::CreateWidgetFromClass() noexcept {
    if (widgetClass_.IsNull()) {
        return Result<void>::Success();
    }

    auto& objects = GetWorld().Objects();
    const auto access = objects.OwnerAccess();
    auto made = objects.NewObject<UserWidget>(access, widgetClass_.Id());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    {
        auto widget = objects.ResolveForWrite<UserWidget>(access, made.Value().Handle());
        if (!widget) {
            return Result<void>::Failure(widget.Error());
        }

        if (auto ready = widget.Value().Get().Value()->Initialize(objects); !ready) {
            return ready;
        }
    }

    return SetWidget(made.Value().Handle());
}

Result<void> WorldWidgetComponent::SetPivot(Vec2 pivot) noexcept {
    if (!pivot.IsFinite() || pivot.x < 0 || pivot.x > 1 || pivot.y < 0 || pivot.y > 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (pivot_ != pivot) {
        ChangeFieldNow(EditEffect::Rebuild, &WorldWidgetComponent::AssignPivot, pivot);
        RefreshShape();
    }

    return Result<void>::Success();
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
        RefreshShape();
    }
}

void WorldWidgetComponent::RefreshLayer() noexcept {
    DetachLayer();
    window_.SetRoot({});
    if (!IsScreenSpace() && root_) {
        window_.SetRoot(root_);
    }
}

void WorldWidgetComponent::OnLayoutFieldAssigned() noexcept {
    DeferEditEffect(EditEffect::Rebuild);
}

void WorldWidgetComponent::ApplyEditEffects(uint16 effects) noexcept {
    if ((effects & EditEffectBit(EditEffect::Rebuild)) != 0) {
        // 원하는 크기를 쓰면 다음 배치가 크기를 정한다. 충돌은 기반이 새 크기로 다시 만든다.
        if (!drawAtDesiredSize_) {
            currentDrawSize_ = drawSize_;
        }

        InvalidateBounds();
        MarkRenderStateDirtyIfPresent();
        RefreshLayer();
    }

    MeshComponent::ApplyEditEffects(effects);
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

    if (field == Type::NotifyId<&WorldWidgetComponent::cylinderArcAngle_>()) {
        return AssignCylinderArcAngle(
            math::Clamp(cylinderArcAngle_, MinimumArcAngle, MaximumArcAngle));
    }

    return MeshComponent::SettleEditedField(field);
}
#endif

bool WorldWidgetComponent::IsWidgetActive() const noexcept {
    if (!IsEnabled() || !HasWorld()) {
        return false;
    }

    auto& objects = GetWorld().Objects();
    auto owner = objects.Resolve<Actor>(objects.OwnerAccess(), GetOwner());
    return owner && owner.Value().Get().Value()->IsEnabled();
}

Result<void> WorldWidgetComponent::EnsureRoot() noexcept {
    if (!IsWidgetActive() || widget_.Handle().IsNull()) {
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

    UserWidget& user = *widget.Value().Get().Value();
    if (auto provided = ProvideTextShaper(objects, user); !provided) {
        return provided;
    }

    auto built = user.TakeElement(objects);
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

    if (!drawAtDesiredSize_) {
        return window_.PrepareLayout(Geometry::Root(currentDrawSize_, {}), 1);
    }

    // 지금 크기로 재고, 원하는 크기가 다르면 그 크기로 다시 배치한다.
    if (auto measured = window_.PrepareLayout(Geometry::Root(currentDrawSize_, {}), 1); !measured) {
        return measured;
    }

    const Vec2 desired = root_->GetDesiredSize();
    const Vec2 size(math::Round(desired.x), math::Round(desired.y));
    if (size == currentDrawSize_) {
        return Result<void>::Success();
    }

    // 한 축이라도 0이면 보일 것이 없다.
    ApplyDrawSize(size.x > 0 && size.y > 0 ? size : Vec2{});
    return window_.PrepareLayout(Geometry::Root(currentDrawSize_, {}), 1);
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

void WorldWidgetComponent::ReleaseElements() noexcept {
    ResetWindow(widget_.Handle());
}

void WorldWidgetComponent::OnDisable() noexcept {
    ReleaseElements();
}

void WorldWidgetComponent::OnDestroy(EndPlayReason reason) noexcept {
    ResetWindow(widget_.Handle());
    window_.Shutdown();
    started_ = false;
    MeshComponent::OnDestroy(reason);
}

void WorldWidgetComponent::PlaneCorners(Vec3d& topLeft, Vec3d& topRight,
                                        Vec3d& bottomLeft) const noexcept {
    const Mat4d transform = WorldMatrix();
    const Vec2 size = currentDrawSize_;
    const double y = double(pivot_.x) * size.x, z = double(pivot_.y) * size.y;
    topLeft = transform.TransformPoint({0, y, z});
    topRight = transform.TransformPoint({0, y - size.x, z});
    bottomLeft = transform.TransformPoint({0, y, z - size.y});
}

Result<Vec2> WorldWidgetComponent::RayToLocal(Vec3d origin, Vec3d direction,
                                              double* distance) const noexcept {
    if (!origin.IsFinite() || !direction.IsFinite()) {
        return Result<Vec2>::Failure(ErrorCode::InvalidArgument);
    }

    auto inverse = WorldMatrix().TryInverse();
    if (!inverse) {
        return Result<Vec2>::Failure(inverse.Error());
    }

    const auto at = inverse.Value().TransformPoint(origin);
    const auto ray = inverse.Value().TransformVector(direction);
    if (geometryMode_ == WidgetGeometryMode::Cylinder) {
        return CylinderRayToLocal(at, ray, distance);
    }

    if (ray.x == 0) {
        return Result<Vec2>::Failure(ErrorCode::NotFound);
    }

    const double along = -at.x / ray.x;
    if (along < 0 || !math::IsFinite(along)) {
        return Result<Vec2>::Failure(ErrorCode::NotFound);
    }

    const auto hit = at + ray * along;
    Vec2 local{static_cast<float>(double(pivot_.x) * currentDrawSize_.x - hit.y),
               static_cast<float>(double(pivot_.y) * currentDrawSize_.y - hit.z)};
    if (!local.IsFinite()) {
        return Result<Vec2>::Failure(ErrorCode::InvalidArgument);
    }

    if (distance != nullptr) {
        *distance = along;
    }

    return Result<Vec2>::Success(local);
}

Result<Vec2> WorldWidgetComponent::CylinderRayToLocal(const Vec3d& at, const Vec3d& ray,
                                                      double* distance) const noexcept {
    if (currentDrawSize_.x <= 0) {
        return Result<Vec2>::Failure(ErrorCode::NotFound);
    }

    // 원 공간은 중심이 0이고 x가 -X, y가 UI 오른쪽(-Y)이다. 호는 각 -angle/2(왼쪽)부터
    // +angle/2까지다.
    const CylinderArc arc = MakeCylinderArc(currentDrawSize_.x, cylinderArcAngle_);
    const double pivotOffset = arc.chord * (0.5 - pivot_.x);
    const double x = arc.apothem - at.x, y = -at.y - pivotOffset;
    const double a = ray.x * ray.x + ray.y * ray.y;
    const double halfB = -(x * ray.x + y * ray.y);
    const double discriminant = halfB * halfB - a * (x * x + y * y - arc.radius * arc.radius);
    if (a == 0 || !(discriminant >= 0)) {
        return Result<Vec2>::Failure(ErrorCode::NotFound);
    }

    const double root = math::Sqrt(discriminant);
    const double distances[] = {(-halfB + root) / a, (-halfB - root) / a};
    bool found = false;
    Vec2 local;
    for (const double along : distances) {
        if (along < 0 || !math::IsFinite(along)) {
            continue;
        }

        const double angle = math::Atan2(y - ray.y * along, x - ray.x * along);
        const double ratio = angle / arc.angle + 0.5;
        const Vec2 candidate(
            static_cast<float>(ratio * currentDrawSize_.x),
            static_cast<float>(double(pivot_.y) * currentDrawSize_.y - at.z - ray.z * along));
        if (!found || (ratio >= 0 && ratio <= 1)) {
            local = candidate;
            found = true;
            if (distance != nullptr) {
                *distance = along;
            }

            // 먼 교점이 호 위면 가까운 교점은 원의 열린 쪽이거나, 180도 원통의 반대쪽 끝이다.
            if (ratio >= 0 && ratio <= 1) {
                break;
            }
        }
    }

    if (!found) {
        return Result<Vec2>::Failure(ErrorCode::NotFound);
    }

    return local.IsFinite() ? Result<Vec2>::Success(local)
                            : Result<Vec2>::Failure(ErrorCode::InvalidArgument);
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

    if (event.type == input::InputEventType::GamepadState) {
        return window_.RouteGamepadState(userId, event.gamepadIndex, event.gamepad);
    }

    return window_.RouteKey(userId, event);
}

Result<bool> WorldWidgetComponent::ProjectToPlayer(uint32 playerId,
                                                   const WorldWidgetPlayerView& view, float scale,
                                                   bool orderByDistance,
                                                   const SharedPtr<AnchorCanvas>& layer) noexcept {
    if (!IsScreenSpace() || !layer || !view.IsValid() || !math::IsFinite(scale) || scale <= 0) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (playerId != playerId_) {
        return Result<bool>::Success(false);
    }

    const auto position = WorldMatrix().TransformPoint({});
    const auto clip = view.viewProjection.TransformVector4({position.x, position.y, position.z, 1});
    if (!clip.IsFinite()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (!IsWidgetActive() || !IsVisible() || clip.w <= 0) {
        DetachLayer();
        return Result<bool>::Success(false);
    }

    auto ready = EnsureRoot();
    if (!ready) {
        return Result<bool>::Failure(ready.Error());
    }

    Vec2 pixel{view.rectMin.x + static_cast<float>((clip.x / clip.w + 1) * 0.5) * view.rectSize.x,
               view.rectMin.y + static_cast<float>((1 - clip.y / clip.w) * 0.5) * view.rectSize.y};
    if (root_->GetPixelSnapping() != PixelSnapping::Disabled) {
        pixel = {math::Round(pixel.x), math::Round(pixel.y)};
    }

    if (!pixel.IsFinite()) {
        DetachLayer();
        return Result<bool>::Success(false);
    }

    CanvasSlot slot;
    slot.offset = {pixel.x / scale, pixel.y / scale, drawSize_.x, drawSize_.y};
    slot.alignment = pivot_;
    slot.autoSize = drawAtDesiredSize_;
    slot.zOrder = orderByDistance ? -static_cast<float>((position - view.origin).Length()) : 0.0f;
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

void WorldWidgetComponent::RemoveFromScreen() noexcept {
    DetachLayer();
}

uint32 WorldWidgetComponent::PlayerId() const noexcept {
    return playerId_;
}

void WorldWidgetComponent::SetReceiveHardwareInput(bool enabled) noexcept {
    ChangeField(&WorldWidgetComponent::AssignReceiveHardwareInput, enabled);
}

bool WorldWidgetComponent::ReceivesHardwareInput() const noexcept {
    return receiveHardwareInput_;
}

void WorldWidgetComponent::SetWindowFocusable(bool focusable) noexcept {
    ChangeField(&WorldWidgetComponent::AssignWindowFocusable, focusable);
}

bool WorldWidgetComponent::IsWindowFocusable() const noexcept {
    return windowFocusable_;
}

void WorldWidgetComponent::SetRedrawInterval(uint32 milliseconds) noexcept {
    ChangeField(&WorldWidgetComponent::AssignRedrawInterval, milliseconds);
}

uint32 WorldWidgetComponent::RedrawInterval() const noexcept {
    return redrawInterval_;
}

void WorldWidgetComponent::SetManualRedraw(bool enabled) noexcept {
    ChangeField(&WorldWidgetComponent::AssignManualRedraw, enabled);
}

bool WorldWidgetComponent::IsManualRedraw() const noexcept {
    return manualRedraw_;
}

void WorldWidgetComponent::SetTickWhenOffscreen(bool enabled) noexcept {
    ChangeField(&WorldWidgetComponent::AssignTickWhenOffscreen, enabled);
}

bool WorldWidgetComponent::TicksWhenOffscreen() const noexcept {
    return tickWhenOffscreen_;
}

void WorldWidgetComponent::SetTimingPolicy(WidgetTimingPolicy policy) noexcept {
    ChangeField(&WorldWidgetComponent::AssignTimingPolicy, policy);
}

WidgetTimingPolicy WorldWidgetComponent::TimingPolicy() const noexcept {
    return timingPolicy_;
}

void WorldWidgetComponent::RequestRedraw() noexcept {
    redrawRequested_ = true;
}

bool WorldWidgetComponent::IsRedrawRequested() const noexcept {
    return redrawRequested_;
}

void WorldWidgetComponent::TakeRedrawRequest() noexcept {
    redrawRequested_ = false;
}

} // namespace rocks::ui
