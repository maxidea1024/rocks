#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <World/Actor.generated.h>
#include <World/Camera/CameraComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

// CameraDirector다(Docs/Design/EngineRuntime 20.6절·37장).
namespace rocks {

namespace {

// 이 World의 살아 있는(파괴 대기가 아닌) Actor인지다.
bool ViewTargetAlive(World& world, ObjectHandle actor) noexcept {
    auto state = world.GetActorState(actor);
    return state && state.Value() != ActorState::PendingDestroy;
}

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

} // namespace

CameraDirector::CameraDirector(Allocator& allocator) noexcept : Actor(allocator) {
}

CameraDirector::~CameraDirector() noexcept = default;

void CameraDirector::UpdateCamera(double deltaSeconds) noexcept {
    World& world = GetWorld();
    // 대상이 없거나 사라졌으면 소유 PlayerController로 되돌린다.
    if (viewTarget_.IsNull() || !ViewTargetAlive(world, viewTarget_)) {
        viewTarget_ = Owner();
    }

    const ObjectHandle target = viewTarget_;
    // 켜진 첫 CameraComponent(UE CalcCamera의 bFindCameraComponentWhenViewTarget — Actor.cpp:3688).
    bool fromCamera = false;
    CameraViewInfo info;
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
        view_.location = info.location;
        view_.fov = info.fieldOfView;
        view_.projection = info.projection;
        view_.orthoWidth = info.orthoWidth;
        view_.aspectRatio = info.aspectRatio;
        view_.constrainAspectRatio = info.constrainAspectRatio;
        auto pawn =
            info.usePawnControlRotation
                ? world.With<Pawn>(target,
                                   [](Pawn& value) noexcept { return value.GetControlRotation(); })
                : Result<Rotator<double>>::Failure(ErrorCode::NotFound);
        if (pawn) {
            view_.rotation = pawn.Value();
        } else if (auto rotator = Rotator<double>::TryFromQuaternion(info.rotation)) {
            view_.rotation = rotator.Value();
        }

        OnUpdateView(view_);
        return;
    }

    // 카메라 Component가 없으면 시야·투영은 기본이다.
    view_.fov = CameraView::DefaultFov;
    view_.projection = CameraProjection::Perspective;
    view_.orthoWidth = CameraComponent::DefaultOrthoWidth;
    view_.aspectRatio = CameraComponent::DefaultAspectRatio;
    view_.constrainAspectRatio = false;
    auto transform = ViewTargetRootTransform(world, target);
    if (transform) {
        view_.location = transform.Value().translation;
    }

    // 회전: Controller면 controlRotation, Pawn이면 GetControlRotation(UE 기본 CalcCamera), 그 밖은
    // root 회전.
    auto controller =
        world.With<Controller>(target, [](Controller& value) noexcept -> Rotator<double> {
            return value.ControlRotation();
        });
    if (controller) {
        view_.rotation = controller.Value();
    } else if (auto pawn = world.With<Pawn>(
                   target, [](Pawn& value) noexcept { return value.GetControlRotation(); })) {
        view_.rotation = pawn.Value();
    } else if (transform) {
        auto rotator = Rotator<double>::TryFromQuaternion(transform.Value().rotation);
        if (rotator) {
            view_.rotation = rotator.Value();
        }
    }

    OnUpdateView(view_);
}

} // namespace rocks
