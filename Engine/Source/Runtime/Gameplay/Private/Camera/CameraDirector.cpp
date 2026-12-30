#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/VectorUtility.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/Camera/Shakes/CameraShakeModifier.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Platform/PlatformMath.h>
#include <World/Actor.generated.h>
#include <World/Camera/CameraComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// CameraDirector다(Docs/Design/EngineRuntime 20.6절·37장 — UE PlayerCameraManager.cpp).
namespace rocks {

namespace {

// view target hook 맞추기의 최대 반복이다. hook이 서로 대상을 끝없이 바꾸면 여기서 멈추고 Error를
// 남긴다(정상 흐름은 대상 둘의 End·Become 넷 안에 끝난다).
constexpr int MaxHookReconcilePasses = 64;
// UpdateCamera 시작 확인·맞추기의 최대 반복이다(hook이 대상을 바꾸면 다시 확인한다).
constexpr int MaxTargetCheckPasses = 16;
// UE StartCameraFade의 FMath::IsNearlyEqual(ToAlpha, 1) 기본 허용 오차(UE_SMALL_NUMBER)다.
constexpr double FadeOutNearlyOne = 1.0e-8;

// actor의 root SceneComponent 월드 Transform이다(root가 없으면 NotFound).
Result<Transform> ViewTargetRootTransform(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        return Result<Transform>::Failure(root.Error());
    }

    if (root.Value().IsNull()) {
        return Result<Transform>::Failure(ErrorCode::NotFound);
    }

    return world.With<SceneComponent>(
        root.Value(), [](SceneComponent& scene) noexcept { return scene.TryWorldTransform(); });
}

double LerpValue(double from, double to, double weight) noexcept {
    return from + weight * (to - from);
}

bool PositiveFinite(double value) noexcept {
    return math::IsFinite(value) && value > 0.0;
}

} // namespace

// --- CameraView·ViewTargetBlend ---

void CameraView::Blend(const CameraView& other, double weight) noexcept {
    location = Vec3d(LerpValue(location.x, other.location.x, weight),
                     LerpValue(location.y, other.location.y, weight),
                     LerpValue(location.z, other.location.z, weight));
    const Rotator<double> delta =
        Rotator<double>(other.rotation.pitch - rotation.pitch, other.rotation.yaw - rotation.yaw,
                        other.rotation.roll - rotation.roll)
            .GetNormalized();
    rotation =
        Rotator<double>(rotation.pitch + weight * delta.pitch, rotation.yaw + weight * delta.yaw,
                        rotation.roll + weight * delta.roll);
    fov = LerpValue(fov, other.fov, weight);
    orthoWidth = LerpValue(orthoWidth, other.orthoWidth, weight);
    aspectRatio = LerpValue(aspectRatio, other.aspectRatio, weight);
    offCenterProjectionOffset =
        Vec2d(LerpValue(offCenterProjectionOffset.x, other.offCenterProjectionOffset.x, weight),
              LerpValue(offCenterProjectionOffset.y, other.offCenterProjectionOffset.y, weight));
    perspectiveNearClipPlane =
        LerpValue(perspectiveNearClipPlane, other.perspectiveNearClipPlane, weight);
    constrainAspectRatio = constrainAspectRatio || other.constrainAspectRatio;
}

double ViewTargetBlend::Alpha(double t) const noexcept {
    switch (blendFunction) {
    case ViewTargetBlendFunction::Linear:
        return t;
    case ViewTargetBlendFunction::Cubic:
        // UE FMath::CubicInterp(0, 0, 1, 0, t) = (−2t³ + 3t²)·1.
        return (-2.0 * t * t * t) + (3.0 * t * t);
    case ViewTargetBlendFunction::EaseIn:
        return platform::PlatformMath::Pow(t, blendExp);
    case ViewTargetBlendFunction::EaseOut:
        // UE DoUpdateCamera는 InterpEaseOut이 아니라 t^(1/exp)다.
        return platform::PlatformMath::Pow(t, 1.0 / blendExp);
    case ViewTargetBlendFunction::EaseInOut:
        // UE FMath::InterpEaseInOut(0, 1, t, exp).
        if (t < 0.5) {
            return platform::PlatformMath::Pow(t * 2.0, blendExp) * 0.5;
        }

        return (1.0 - platform::PlatformMath::Pow(1.0 - (t * 2.0 - 1.0), blendExp)) * 0.5 + 0.5;
    case ViewTargetBlendFunction::PreBlended:
        return 1.0;
    }

    return 0.0;
}

// --- CameraDirector ---

CameraDirector::CameraDirector(Allocator& allocator) noexcept
    : Actor(allocator), blendCompleted(allocator), audioFadeChanged(allocator),
      modifierAllocator_(&allocator), postProcessLayers_(allocator), modifiers_(allocator),
      snapshot_(allocator), doomed_(allocator) {
    current_.view.aspectRatio = DefaultAspectRatio;
    current_.view.orthoWidth = DefaultOrthoWidth;
    pending_.view = current_.view;
    lockView_ = current_.view;
}

CameraDirector::~CameraDirector() noexcept = default;

bool CameraDirector::ActorAlive(ObjectHandle actor) noexcept {
    if (actor.IsNull()) {
        return false;
    }

    auto state = GetWorld().GetActorState(actor);
    return state && state.Value() != ActorState::PendingDestroy;
}

void CameraDirector::AssignViewTarget(ViewTargetSlot& slot, ObjectHandle target) noexcept {
    if (slot.target == target) {
        return;
    }

    slot.target = target;
    slot.view.fov = defaultFov_;
    slot.view.aspectRatio = defaultAspectRatio_;
    slot.view.constrainAspectRatio = defaultConstrainAspectRatio_;
    ++targetGeneration_;
}

void CameraDirector::CheckViewTarget(ViewTargetSlot& slot) noexcept {
    if (ActorAlive(slot.target)) {
        return;
    }

    // UE CheckViewTarget: 조종 Pawn(살아 있으면), 없으면 소유 PlayerController.
    World& world = GetWorld();
    const ObjectHandle owner = Owner();
    auto pawn = world.With<Controller>(
        owner, [](Controller& controller) noexcept { return controller.PawnHandle(); });
    if (pawn && ActorAlive(pawn.Value())) {
        AssignViewTarget(slot, pawn.Value());
    } else {
        AssignViewTarget(slot, owner);
    }
}

void CameraDirector::SetViewTarget(ObjectHandle target, const ViewTargetBlend& requested) noexcept {
    // 끝나는 중(EndPlay)에는 받지 않는다 — 받으면 Become의 짝 End를 낼 수 없다.
    if (ending_) {
        Log::Warning(LogGameplay,
                     "Camera director #{Slot} ignored SetViewTarget while it is ending",
                     Handle().slot);
        return;
    }

    // 지수가 양의 유한 값이 아니면 비율이 비유한이 된다 — 기본 지수로 두고 알린다.
    ViewTargetBlend blend = requested;
    if (!math::IsFinite(blend.blendExp) || blend.blendExp <= 0.0) {
        Log::Warning(LogGameplay,
                     "Camera director #{Slot} got blend exponent {Exp}; it uses {Default}",
                     Handle().slot, blend.blendExp, ViewTargetBlend::DefaultBlendExp);
        blend.blendExp = ViewTargetBlend::DefaultBlendExp;
    }

    // 1. null이면 소유자. 두 칸을 확인한다(상태만 — hook은 5에서).
    if (target.IsNull()) {
        target = Owner();
    }

    const uint64 checkedFrom = targetGeneration_;
    CheckViewTarget(current_);
    if (!pending_.target.IsNull()) {
        CheckViewTarget(pending_);
    }

    // 2. 진행 중 전환의 도착 대상과 같으면 아무것도 하지 않는다(확인이 칸을 바꿨으면 맞춘다).
    if (!pending_.target.IsNull() && target == pending_.target) {
        if (checkedFrom != targetGeneration_) {
            ReconcileViewTargetHooks();
        }

        return;
    }

    // 3. 진행 중 전환의 lockOutgoing은 앞 호출에서 저장한 인자다(UE BlendParams).
    const bool lockedBlend = !pending_.target.IsNull() && blend_.lockOutgoing;
    if (target != current_.target || lockedBlend) {
        // 비유한 시간은 바로 바꾼다(+inf는 비율이 NaN이 된다).
        if (math::IsFinite(blend.blendTime) && blend.blendTime > 0.0) {
            // 나가는 view는 직전 갱신의 고정용 view다(37.6절).
            current_.view = lockView_;
            blendTimeToGo_ = blend.blendTime;
            AssignViewTarget(pending_, target);
        } else {
            AssignViewTarget(current_, target);
            pending_.target = {};
            blendTimeToGo_ = 0.0;
        }
    } else {
        // 4. 지금 대상으로 되돌리면 전환만 버린다.
        pending_.target = {};
        blendTimeToGo_ = 0.0;
    }

    // 5. 인자 저장 → hook 맞추기(갱신·시점 처리 중이면 그 끝에서 맞춘다).
    blend_ = blend;
    ++targetGeneration_;
    ReconcileViewTargetHooks();
}

void CameraDirector::ReconcileViewTargetHooks() noexcept {
    // 바깥 맞추기가 진행 중이면 상태만 바뀐 채 돌아간다 — 바깥 반복이 바뀐 집합까지 맞춘다.
    // view 계산·시점 처리 중(modifier 안)이면 그 끝에서 맞춘다.
    if (reconcilingHooks_ || (busy_ && !reconcileWhileBusy_)) {
        return;
    }

    reconcilingHooks_ = true;
    World& world = GetWorld();
    const ObjectHandle controller = Owner();
    for (int pass = 0;; ++pass) {
        if (pass == MaxHookReconcilePasses) {
            Log::Error(LogGameplay,
                       "Camera director #{Slot} stopped reconciling view target hooks after "
                       "{Passes} passes; the hooks keep changing the view target",
                       Handle().slot, MaxHookReconcilePasses);
            break;
        }

        // 파괴된(파괴 대기 포함) Actor는 hook 없이 뺀다.
        for (ObjectHandle& notified : notified_) {
            if (!notified.IsNull() && !ActorAlive(notified)) {
                notified = {};
            }
        }

        if (notified_[0].IsNull() && !notified_[1].IsNull()) {
            notified_[0] = notified_[1];
            notified_[1] = {};
        }

        // 집합에서 빠진 것에 End(받은 순서 — 지금 칸이 먼저 받았다).
        bool called = false;
        for (ObjectHandle& notified : notified_) {
            if (notified.IsNull() || notified == current_.target || notified == pending_.target) {
                continue;
            }

            const ObjectHandle ended = notified;
            notified = {};
            auto hooked = world.With<Actor>(
                ended, [controller](Actor& actor) noexcept { actor.OnEndViewTarget(controller); });
            (void)hooked;
            called = true;
            break;
        }

        if (called) {
            continue;
        }

        // 새로 든 것에 Become(지금 → 도착 칸 순).
        for (const ObjectHandle target : {current_.target, pending_.target}) {
            if (target.IsNull() || target == notified_[0] || target == notified_[1] ||
                !ActorAlive(target)) {
                continue;
            }

            ObjectHandle& slot = notified_[0].IsNull() ? notified_[0] : notified_[1];
            slot = target;
            auto hooked = world.With<Actor>(target, [controller](Actor& actor) noexcept {
                actor.OnBecomeViewTarget(controller);
            });
            (void)hooked;
            called = true;
            break;
        }

        if (!called) {
            break;
        }
    }

    reconcilingHooks_ = false;
}

void CameraDirector::UpdateCamera(double deltaSeconds) noexcept {
    if (busy_) {
        Log::Error(LogGameplay,
                   "Camera director #{Slot} UpdateCamera was called from inside a camera "
                   "modifier or view rotation step; the call was ignored",
                   Handle().slot);
        return;
    }

    busy_ = true;
    // 0. 두 칸을 확인하고 hook을 맞춘다. hook이 대상을 바꾸면 다시 확인한다.
    for (int pass = 0; pass < MaxTargetCheckPasses; ++pass) {
        CheckViewTarget(current_);
        if (!pending_.target.IsNull()) {
            CheckViewTarget(pending_);
        }

        const uint64 before = targetGeneration_;
        reconcileWhileBusy_ = true;
        ReconcileViewTargetHooks();
        reconcileWhileBusy_ = false;
        if (before == targetGeneration_) {
            break;
        }

        if (pass + 1 == MaxTargetCheckPasses) {
            Log::Error(LogGameplay,
                       "Camera director #{Slot} view target hooks kept changing the view target; "
                       "the view uses the last state",
                       Handle().slot);
        }
    }

    // 1. 지금 대상(lockOutgoing 전환이면 고정 view 그대로).
    const bool blending = !pending_.target.IsNull();
    if (!blending || !blend_.lockOutgoing) {
        ComputeView(current_, deltaSeconds);
    }

    // 2. 전환. modifier가 1단계에서 대상을 바꿨을 수 있어 칸을 다시 본다.
    CameraView result = current_.view;
    bool completed = false;
    if (!pending_.target.IsNull()) {
        blendTimeToGo_ -= deltaSeconds;
        const uint64 before = targetGeneration_;
        ComputeView(pending_, deltaSeconds);
        if (before != targetGeneration_) {
            // 도착 대상 계산 중 modifier가 대상을 바꿨다 — 이번 결과는 지금 칸 view이고 바뀐
            // 상태는 다음 갱신부터다(완료 판정을 하지 않는다).
            result = current_.view;
        } else if (blendTimeToGo_ > 0.0) {
            const double t = (blend_.blendTime - blendTimeToGo_) / blend_.blendTime;
            const double alpha = blend_.Alpha(t);
            AddIncomingPostProcess(alpha);
            result.Blend(pending_.view, alpha);
        } else {
            current_ = pending_;
            pending_.target = {};
            blendTimeToGo_ = 0.0;
            ++targetGeneration_;
            result = current_.view;
            completed = true;
        }
    }

    // 3. fade → 4. 고정용 view·cut·사용자 hook·직전 프레임.
    UpdateFade(deltaSeconds);
    lockView_ = result;
    result.cameraCut = cameraCutPending_;
    cameraCutPending_ = false;
    OnUpdateView(result);
    const uint64 frame = GetWorld().Clock().FrameIndex();
    if (!viewCached_ || viewFrame_ != frame) {
        lastFrameView_ = view_;
    }

    view_ = result;
    viewFrame_ = frame;
    viewCached_ = true;
    FlushDoomedModifiers();
    busy_ = false;
    if (completed) {
        World& world = GetWorld();
        blendCompleted.Broadcast({world.Objects(), world.Access(), Handle()});
    }

    // 전환 완료·modifier 안 SetViewTarget이 바꾼 집합을 맞춘다.
    ReconcileViewTargetHooks();
}

void CameraDirector::ComputeView(ViewTargetSlot& slot, double deltaSeconds) noexcept {
    World& world = GetWorld();
    const ObjectHandle target = slot.target;
    // 기본값(UE UpdateViewTarget — 37.2절). 위치·회전은 root가 없을 때 직전 값이다.
    CameraView view;
    view.location = slot.view.location;
    view.rotation = slot.view.rotation;
    view.fov = defaultFov_;
    view.orthoWidth = defaultOrthoWidth_;
    view.aspectRatio = defaultAspectRatio_;
    view.constrainAspectRatio = defaultConstrainAspectRatio_;
    view.projection =
        orthographic_ ? CameraProjection::Orthographic : CameraProjection::Perspective;

    // 켜진 첫 CameraComponent(UE CalcCamera의 bFindCameraComponentWhenViewTarget — Actor.cpp:3688).
    bool fromCamera = false;
    CameraViewInfo info;
    // view target이 Pawn이면 control rotation을 먼저 풀어 Camera에 입력으로 준다(37.13.1절 —
    // 시네마틱 카메라의 추적 초점이 view 회전 기준이다).
    auto pawn =
        world.With<Pawn>(target, [](Pawn& value) noexcept { return value.GetControlRotation(); });
    if (pawn) {
        info.hasControlRotation = true;
        info.controlRotation = pawn.Value().ToQuaternion();
    }

    auto searched = world.With<Actor>(target, [&](Actor& actor) noexcept {
        for (ObjectHandle component : actor.Components()) {
            auto used =
                world.With<CameraComponent>(component, [&](CameraComponent& camera) noexcept {
                    if (!camera.IsEnabled() ||
                        camera.GetState() == ComponentState::PendingDestroy) {
                        return false;
                    }

                    camera.GetCameraView(deltaSeconds, info);
                    return true;
                });
            if (used && used.Value()) {
                fromCamera = true;
                return;
            }
        }
    });
    (void)searched;
    if (fromCamera) {
        view.location = info.location;
        view.fov = info.fieldOfView;
        view.projection = info.projection;
        view.orthoWidth = info.orthoWidth;
        view.aspectRatio = info.aspectRatio;
        view.constrainAspectRatio = info.constrainAspectRatio;
        view.offCenterProjectionOffset = info.offCenterProjectionOffset;
        view.perspectiveNearClipPlane = info.perspectiveNearClipPlane;
        view.postProcessSettings = info.postProcessSettings;
        view.postProcessBlendWeight = info.postProcessBlendWeight;
        view.postProcessSource = info.postProcessSource;
        if (info.usePawnControlRotation && pawn) {
            view.rotation = pawn.Value();
        } else if (auto rotator = Rotator<double>::TryFromQuaternion(info.rotation)) {
            view.rotation = rotator.Value();
        }
    } else {
        auto transform = ViewTargetRootTransform(world, target);
        if (transform) {
            view.location = transform.Value().translation;
        }

        // 회전: Controller면 controlRotation, Pawn이면 GetControlRotation(UE 기본 CalcCamera),
        // 그 밖은 root 회전.
        auto controller =
            world.With<Controller>(target, [](Controller& value) noexcept -> Rotator<double> {
                return value.ControlRotation();
            });
        if (controller) {
            view.rotation = controller.Value();
        } else if (pawn) {
            view.rotation = pawn.Value();
        } else if (transform) {
            auto rotator = Rotator<double>::TryFromQuaternion(transform.Value().rotation);
            if (rotator) {
                view.rotation = rotator.Value();
            }
        }
    }

    ApplyCameraModifiers(deltaSeconds, view);
    slot.view = view;
}

// --- modifier ---

Result<CameraModifier*>
CameraDirector::AddCameraModifier(UniquePtr<CameraModifier> modifier) noexcept {
    if (!modifier) {
        return Result<CameraModifier*>::Failure(ErrorCode::InvalidArgument);
    }

    // priority 자리(UE AddCameraModifierToList — 같은 priority면 이미 있는 것 앞).
    const usize count = modifiers_.Size();
    usize index = count;
    for (usize i = 0; i < count; ++i) {
        const CameraModifier& existing = *modifiers_[i];
        if (modifier->Priority() <= existing.Priority()) {
            if (modifier->Exclusive() && modifier->Priority() == existing.Priority()) {
                return Result<CameraModifier*>::Failure(ErrorCode::AlreadyExists);
            }

            index = i;
            break;
        }
    }

    // 순회 사본·파괴 대기 용량을 미리 잡아 순회 중 할당 실패가 없게 한다.
    if (auto reserved = snapshot_.TryReserve(count + 1); !reserved) {
        return Result<CameraModifier*>::Failure(reserved.Error());
    }

    if (auto reserved = doomed_.TryReserve(count + 1); !reserved) {
        return Result<CameraModifier*>::Failure(reserved.Error());
    }

    CameraModifier* const raw = modifier.Get();
    if (auto inserted = modifiers_.TryInsert(Move(modifier), index); !inserted) {
        return Result<CameraModifier*>::Failure(inserted.Error());
    }

    raw->Attach(*this);
    raw->OnAdded();
    return Result<CameraModifier*>::Success(raw);
}

bool CameraDirector::RemoveCameraModifier(CameraModifier* modifier) noexcept {
    if (modifier == nullptr) {
        return false;
    }

    for (usize i = 0; i < modifiers_.Size(); ++i) {
        if (modifiers_[i].Get() != modifier) {
            continue;
        }

        // 순회 중이면 사본이 아직 가리킬 수 있어 파괴를 순회 뒤로 미룬다 — 자리를 먼저 잡는다.
        // modifier 자신이 실행 중이어도 그것이 끝날 때까지 미룬다(37.8.4절).
        const bool defer = busy_ || modifier->IsInUse();
        if (defer) {
            if (auto reserved = doomed_.TryReserve(doomed_.Size() + 1); !reserved) {
                Log::Error(LogGameplay,
                           "Camera director #{Slot} could not remove a camera modifier during "
                           "iteration: {Error}",
                           Handle().slot, ErrorCodeName(reserved.Error()));
                return false;
            }
        }

        // shake modifier 캐시는 바로 비운다(파괴가 순회 뒤여도 — 37.8.4절).
        if (modifier == shakeModifier_) {
            shakeModifier_ = nullptr;
        }

        UniquePtr<CameraModifier> removed = Move(modifiers_[i]);
        (void)modifiers_.TryRemoveAt(i);
        if (defer) {
            (void)doomed_.TryPushBack(Move(removed));
        }

        return true;
    }

    return false;
}

void CameraDirector::SnapshotModifiers() noexcept {
    snapshot_.Clear();
    for (const UniquePtr<CameraModifier>& modifier : modifiers_) {
        (void)snapshot_.TryPushBack(modifier.Get());
    }
}

void CameraDirector::FlushDoomedModifiers() noexcept {
    for (usize i = doomed_.Size(); i > 0; --i) {
        if (!doomed_[i - 1]->IsInUse()) {
            (void)doomed_.TryRemoveAt(i - 1);
        }
    }
}

void CameraDirector::FlushAfterShakeCall() noexcept {
    if (!busy_) {
        FlushDoomedModifiers();
    }
}

void CameraDirector::ApplyCameraModifiers(double deltaSeconds, CameraView& view) noexcept {
    // 사본을 돈다(UE ForEachCameraModifier — 37.4절).
    // index로 돈다 — modifier가 순회 중 추가하면 사본 용량을 다시 잡을 수 있다.
    // 앞 계산의 후처리 층을 비운다(UE ApplyCameraModifiers의 ClearCachedPPBlends — 전환 중에는 도착
    // 대상 계산이 더한 층만 남는다).
    postProcessLayers_.Clear();
    SnapshotModifiers();
    for (usize i = 0; i < snapshot_.Size(); ++i) {
        CameraModifier* const modifier = snapshot_[i];
        if (modifier->IsDisabled()) {
            continue;
        }

        if (modifier->ModifyCamera(deltaSeconds, view)) {
            break;
        }
    }
}

// --- 후처리 층 ---

Result<void> CameraDirector::AddPostProcessLayer(const PostProcessSettings& settings, float weight,
                                                 PostProcessLayerOrder order,
                                                 ObjectHandle assetSource) noexcept {
    if (!math::IsFinite(weight) || weight <= 0.0f) {
        return Result<void>::Success();
    }

    AddedPostProcessLayer layer;
    layer.settings = settings;
    layer.assetSource = assetSource;
    layer.weight = math::Min(weight, 1.0f);
    layer.order = order;
    auto added = postProcessLayers_.TryPushBack(Move(layer));
    if (!added && !postProcessLayerReported_) {
        postProcessLayerReported_ = true;
        Log::Warning(LogGameplay,
                     "Camera director #{Slot} could not add a post process layer ({Error}); it is "
                     "skipped",
                     Handle().slot, ErrorCodeName(added.Error()));
    }

    return added;
}

void CameraDirector::AddIncomingPostProcess(double blendWeight) noexcept {
    const CameraView& incoming = pending_.view;
    // 실패는 AddPostProcessLayer가 알린다(그 프레임은 나가는 카메라 설정만 쓴다).
    (void)AddPostProcessLayer(incoming.postProcessSettings,
                              incoming.postProcessBlendWeight * static_cast<float>(blendWeight),
                              PostProcessLayerOrder::Override, incoming.postProcessSource);
}

Result<void>
CameraDirector::CollectPostProcessLayers(Array<PostProcessLayer>& layers) const noexcept {
    if (auto reserved = layers.TryReserve(layers.Size() + postProcessLayers_.Size() + 1);
        !reserved) {
        return reserved;
    }

    const auto append = [&](PostProcessLayerOrder order) noexcept {
        for (const AddedPostProcessLayer& layer : postProcessLayers_) {
            if (layer.order == order) {
                (void)layers.TryPushBack(
                    PostProcessLayer{layer.assetSource, layer.weight, &layer.settings});
            }
        }
    };
    const auto appendView = [&](const CameraView& view) noexcept {
        if (math::IsFinite(view.postProcessBlendWeight) && view.postProcessBlendWeight > 0.0f) {
            (void)layers.TryPushBack(PostProcessLayer{view.postProcessSource,
                                                      math::Min(view.postProcessBlendWeight, 1.0f),
                                                      &view.postProcessSettings});
        }
    };
    if (hasOutputOverride_) {
        appendView(outputOverride_);
        return Result<void>::Success();
    }

    append(PostProcessLayerOrder::Base);
    appendView(view_);
    append(PostProcessLayerOrder::Override);
    return Result<void>::Success();
}

// --- 시점 제한 ---

void CameraDirector::ProcessViewRotation(double deltaSeconds, Rotator<double>& rotation,
                                         Rotator<double>& deltaRotation) noexcept {
    if (busy_) {
        Log::Error(LogGameplay,
                   "Camera director #{Slot} ProcessViewRotation was called from inside a camera "
                   "modifier or view rotation step; the call was ignored",
                   Handle().slot);
        return;
    }

    busy_ = true;
    SnapshotModifiers();
    for (usize i = 0; i < snapshot_.Size(); ++i) {
        CameraModifier* const modifier = snapshot_[i];
        if (modifier->IsDisabled()) {
            continue;
        }

        if (modifier->ProcessViewRotation(current_.target, deltaSeconds, rotation, deltaRotation)) {
            break;
        }
    }

    FlushDoomedModifiers();
    busy_ = false;
    // modifier 안 SetViewTarget이 바꾼 집합을 맞춘다.
    ReconcileViewTargetHooks();
    rotation =
        Rotator<double>(rotation.pitch + deltaRotation.pitch, rotation.yaw + deltaRotation.yaw,
                        rotation.roll + deltaRotation.roll);
    deltaRotation = Rotator<double>();
    // UE LimitViewPitch·Yaw·Roll(PlayerCameraManager.cpp:1104–1120).
    rotation.pitch = Rotator<double>::ClampAxis(
        Rotator<double>::ClampAngle(rotation.pitch, viewPitchMin_, viewPitchMax_));
    rotation.yaw = Rotator<double>::ClampAxis(
        Rotator<double>::ClampAngle(rotation.yaw, viewYawMin_, viewYawMax_));
    rotation.roll = Rotator<double>::ClampAxis(
        Rotator<double>::ClampAngle(rotation.roll, viewRollMin_, viewRollMax_));
}

Result<void> CameraDirector::SetViewPitchLimits(double minDegrees, double maxDegrees) noexcept {
    if (!math::IsFinite(minDegrees) || !math::IsFinite(maxDegrees)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    viewPitchMin_ = minDegrees;
    viewPitchMax_ = maxDegrees;
    return Result<void>::Success();
}

Result<void> CameraDirector::SetViewYawLimits(double minDegrees, double maxDegrees) noexcept {
    if (!math::IsFinite(minDegrees) || !math::IsFinite(maxDegrees)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    viewYawMin_ = minDegrees;
    viewYawMax_ = maxDegrees;
    return Result<void>::Success();
}

Result<void> CameraDirector::SetViewRollLimits(double minDegrees, double maxDegrees) noexcept {
    if (!math::IsFinite(minDegrees) || !math::IsFinite(maxDegrees)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    viewRollMin_ = minDegrees;
    viewRollMax_ = maxDegrees;
    return Result<void>::Success();
}

// --- 기본값 ---

double CameraDirector::LodDistanceFactor() const noexcept {
    // UE LocalPlayer.cpp:1215의 하한이다.
    constexpr double MinDefaultFov = 0.01;
    const double fov = hasOutputOverride_ ? outputOverride_.fov : view_.fov;
    return fov / math::Max(MinDefaultFov, defaultFov_);
}

// --- 화면용 시점 ---

void CameraDirector::SetOutputOverride(const CameraView& view) noexcept {
    outputOverride_ = view;
    if (!hasOutputOverride_) {
        hasOutputOverride_ = true;
        outputSwitched_ = true;
        outputSwitchFrame_ = GetWorld().Clock().FrameIndex();
    }
}

void CameraDirector::ClearOutputOverride() noexcept {
    if (hasOutputOverride_) {
        hasOutputOverride_ = false;
        outputOverride_ = CameraView();
        outputSwitched_ = true;
        outputSwitchFrame_ = GetWorld().Clock().FrameIndex();
    }
}

CameraView CameraDirector::OutputView() const noexcept {
    CameraView output = hasOutputOverride_ ? outputOverride_ : view_;
    const uint64 frame = GetWorld().Clock().FrameIndex();
    // 멈춘 World는 카메라를 갱신하지 않는다. 이미 그린 끊김을 프레임마다 다시 알리지 않는다.
    if (!hasOutputOverride_ && frame != viewFrame_) {
        output.cameraCut = false;
    }

    if (outputSwitched_ && frame <= outputSwitchFrame_ + 1) {
        output.cameraCut = true;
    }

    return output;
}

Result<void> CameraDirector::SetDefaultFov(double degrees) noexcept {
    if (!PositiveFinite(degrees)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    defaultFov_ = degrees;
    return Result<void>::Success();
}

Result<void> CameraDirector::SetDefaultAspectRatio(double ratio) noexcept {
    if (!PositiveFinite(ratio)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    defaultAspectRatio_ = ratio;
    return Result<void>::Success();
}

Result<void> CameraDirector::SetDefaultOrthoWidth(double width) noexcept {
    if (!PositiveFinite(width)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    defaultOrthoWidth_ = width;
    return Result<void>::Success();
}

// --- fade ---

void CameraDirector::StartCameraFade(double fromAlpha, double toAlpha, double duration,
                                     const LinearColor& color, bool fadeAudio,
                                     bool holdWhenFinished) noexcept {
    fadeEnabled_ = true;
    fadeColor_ = color;
    fadeFrom_ = fromAlpha;
    fadeTo_ = toAlpha;
    fadeTime_ = duration;
    fadeTimeRemaining_ = duration;
    fadeAudio_ = fadeAudio;
    if (fadeAudio) {
        const bool fadeOut =
            fromAlpha < toAlpha || math::IsNearlyEqual(toAlpha, 1.0, FadeOutNearlyOne);
        World& world = GetWorld();
        audioFadeChanged.Broadcast({world.Objects(), world.Access(), Handle()}, fadeOut, duration);
    }

    autoAnimateFade_ = true;
    holdFadeWhenFinished_ = holdWhenFinished;
}

void CameraDirector::StopCameraFade() noexcept {
    if (fadeEnabled_) {
        fadeAmount_ = fadeTo_;
        fadeEnabled_ = false;
    }
}

void CameraDirector::SetManualCameraFade(double amount, const LinearColor& color,
                                         bool fadeAudio) noexcept {
    fadeEnabled_ = true;
    fadeColor_ = color;
    fadeAmount_ = amount;
    fadeAudio_ = fadeAudio;
    autoAnimateFade_ = false;
    fadeTimeRemaining_ = 0.0;
}

void CameraDirector::UpdateFade(double deltaSeconds) noexcept {
    if (!fadeEnabled_ || !autoAnimateFade_) {
        return;
    }

    // UE DoUpdateCamera(PlayerCameraManager.cpp:973–989).
    fadeTimeRemaining_ = math::Max(fadeTimeRemaining_ - deltaSeconds, 0.0);
    if (fadeTime_ > 0.0) {
        fadeAmount_ = fadeFrom_ + ((1.0 - fadeTimeRemaining_ / fadeTime_) * (fadeTo_ - fadeFrom_));
    }

    if (!holdFadeWhenFinished_ && fadeTimeRemaining_ <= 0.0) {
        StopCameraFade();
    }
}

// --- camera shake ---

Result<CameraShakeHandle>
CameraDirector::StartCameraShake(const CameraShakeDefinition& definition,
                                 const CameraShakeStartParams& params) noexcept {
    if (shakeModifier_ == nullptr || ending_) {
        return Result<CameraShakeHandle>::Failure(ErrorCode::WrongContext);
    }

    CameraShakeModifier* const shakes = shakeModifier_;
    auto started = shakes->Start(definition, params);
    FlushAfterShakeCall();
    return started;
}

Result<CameraShakeHandle>
CameraDirector::StartCameraShakePattern(UniquePtr<CameraShakePattern> root,
                                        const CameraShakeStartParams& params) noexcept {
    if (shakeModifier_ == nullptr || ending_) {
        return Result<CameraShakeHandle>::Failure(ErrorCode::WrongContext);
    }

    CameraShakeModifier* const shakes = shakeModifier_;
    auto started = shakes->StartPattern(Move(root), params);
    FlushAfterShakeCall();
    return started;
}

void CameraDirector::StopCameraShake(CameraShakeHandle handle, bool immediately) noexcept {
    if (shakeModifier_ != nullptr) {
        shakeModifier_->Stop(handle, immediately);
        FlushAfterShakeCall();
    }
}

void CameraDirector::StopAllInstancesOfCameraShake(const CameraShakeDefinition& definition,
                                                   bool immediately) noexcept {
    if (shakeModifier_ != nullptr) {
        shakeModifier_->StopAllOf(definition, immediately);
        FlushAfterShakeCall();
    }
}

void CameraDirector::StopAllCameraShakes(bool immediately) noexcept {
    if (shakeModifier_ != nullptr) {
        shakeModifier_->StopAll(immediately);
        FlushAfterShakeCall();
    }
}

void CameraDirector::StopAllInstancesOfCameraShakeFromSource(
    const CameraShakeDefinition& definition, ObjectHandle source, bool immediately) noexcept {
    if (shakeModifier_ != nullptr) {
        shakeModifier_->StopAllFromSource(&definition, source, immediately);
        FlushAfterShakeCall();
    }
}

void CameraDirector::StopAllCameraShakesFromSource(ObjectHandle source, bool immediately) noexcept {
    if (shakeModifier_ != nullptr) {
        shakeModifier_->StopAllFromSource(nullptr, source, immediately);
        FlushAfterShakeCall();
    }
}

bool CameraDirector::IsCameraShakeActive(CameraShakeHandle handle) const noexcept {
    return shakeModifier_ != nullptr && shakeModifier_->IsActive(handle);
}

Result<void> CameraDirector::SetCameraShakeScale(CameraShakeHandle handle, double scale) noexcept {
    if (shakeModifier_ == nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    return shakeModifier_->SetScale(handle, scale);
}

double CameraDirector::CalcRadialShakeScale(const CameraDirector& director, const Vec3d& epicenter,
                                            double innerRadius, double outerRadius,
                                            double falloff) noexcept {
    return CalcRadialShakeScale((epicenter - director.View().location).Length(), innerRadius,
                                outerRadius, falloff);
}

double CameraDirector::CalcRadialShakeScale(double distance, double innerRadius, double outerRadius,
                                            double falloff) noexcept {
    // UE CalcRadialShakeScale(PlayerCameraManager.cpp:1339–1356).
    if (innerRadius < outerRadius) {
        const double fraction =
            1.0 - math::Clamp((distance - innerRadius) / (outerRadius - innerRadius), 0.0, 1.0);
        return platform::PlatformMath::Pow(fraction, falloff);
    }

    return distance * distance < innerRadius * innerRadius ? 1.0 : 0.0;
}

void CameraDirector::PlayWorldCameraShake(World& world, const CameraShakeDefinition& definition,
                                          const Vec3d& epicenter, double innerRadius,
                                          double outerRadius, double falloff,
                                          bool orientTowardsEpicenter) noexcept {
    // UE PlayWorldCameraShake(PlayerCameraManager.cpp:1359–1379).
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        ObjectHandle director;
        ObjectHandle pawn;
        const bool controller = world
                                    .With<PlayerController>(actor,
                                                            [&](PlayerController& value) noexcept {
                                                                director =
                                                                    value.CameraDirectorHandle();
                                                                pawn = value.PawnHandle();
                                                            })
                                    .IsOk();
        if (!controller || director.IsNull()) {
            return;
        }

        (void)world.With<CameraDirector>(director, [&](CameraDirector& camera) noexcept {
            CameraShakeStartParams params;
            params.scale =
                CalcRadialShakeScale(camera, epicenter, innerRadius, outerRadius, falloff);
            if (orientTowardsEpicenter && !pawn.IsNull()) {
                params.playSpace = CameraShakePlaySpace::UserDefined;
                params.userPlaySpaceRotation =
                    math::ToOrientationRotator(epicenter - camera.View().location);
            }

            auto started = camera.StartCameraShake(definition, params);
            if (!started) {
                Log::Warning(LogGameplay,
                             "Camera director #{Slot} could not start a world camera shake: "
                             "{Error}",
                             director.slot, ErrorCodeName(started.Error()));
            }
        });
    });
}

// --- 수명 ---

Result<void> CameraDirector::OnFrameworkPostAwake() noexcept {
    // UE PostInitializeComponents의 DefaultModifiers(PlayerCameraManager.cpp:74·666).
    auto base = Actor::OnFrameworkPostAwake();
    if (!base) {
        return base;
    }

    auto shake = AddNewCameraModifier<CameraShakeModifier>(*modifierAllocator_);
    if (!shake) {
        Log::Error(LogGameplay,
                   "Camera director #{Slot} could not create its shake modifier: {Error}",
                   Handle().slot, ErrorCodeName(shake.Error()));
        return Result<void>::Failure(shake.Error());
    }

    shakeModifier_ = shake.Value();
    return Result<void>::Success();
}

void CameraDirector::OnFrameworkEndPlay(EndPlayReason reason) noexcept {
    // PlayerController 파괴·Logout이면 남은 대상에 End(짝 보장 — 37.3절). World·Level이 끝나면
    // 대상도 함께 끝나므로 내지 않는다.
    ending_ = true;
    if (reason == EndPlayReason::Destroyed && !reconcilingHooks_) {
        current_.target = {};
        pending_.target = {};
        ReconcileViewTargetHooks();
    }

    notified_[0] = {};
    notified_[1] = {};
    // modifier는 hook 없이 파괴한다(ERD98). 순회 중일 수 없다(EndPlay는 정리 단계다).
    shakeModifier_ = nullptr;
    modifiers_.Clear();
    snapshot_.Clear();
    doomed_.Clear();
    Actor::OnFrameworkEndPlay(reason);
}

} // namespace rocks
