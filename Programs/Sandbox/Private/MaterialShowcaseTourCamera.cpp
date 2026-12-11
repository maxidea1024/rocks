#include "MaterialShowcaseTourCamera.h"
#include "MaterialShowcaseTour.h"

#include <Core/Diagnostics/Log.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <World/Actor.generated.h>
#include <World/Camera/CameraComponent.generated.h>
#include <World/Camera/CameraComponent.h>
#include <World/SceneComponent.generated.h>

namespace sandbox {

namespace {

inline constexpr rocks::LogCategory LogMaterialShowcaseTour{"Sandbox.Showcase"};

// 투어를 켤 때 view target을 넘겨받는 시간(초)이다(20.12절).
constexpr double TourBlendInSeconds = 1.0;
// 투어와 자유 이동을 바꾸는 키다.
constexpr rocks::input::Key TourToggleKey = rocks::input::Key::T;

// pawn의 root를 location으로 옮긴다. 오류: pawn·root 조회 오류, SetRelativeLocation 오류.
rocks::Result<void> MovePawnTo(rocks::World& world, rocks::ObjectHandle pawn,
                               const rocks::Vec3d& location) noexcept {
    auto root = world.With<rocks::Actor>(
        pawn, [](rocks::Actor& actor) noexcept { return actor.RootComponent(); });
    if (!root) {
        return rocks::Result<void>::Failure(root.Error());
    }

    return world.With<rocks::SceneComponent>(root.Value(),
                                             [&location](rocks::SceneComponent& scene) noexcept {
                                                 return scene.SetRelativeLocation(location);
                                             });
}

} // namespace

MaterialShowcaseTourCamera::MaterialShowcaseTourCamera(rocks::Allocator& allocator) noexcept
    : Actor(allocator) {
    PrimaryTick().tick = true;
    // pause 중에도 T 키를 받는다(투어 시간은 게임 시간이라 pause 동안 멈춘다 — OnTick).
    PrimaryTick().tickWhenPaused = true;
}

rocks::Result<void> MaterialShowcaseTourCamera::OnAwake() noexcept {
    auto camera = GetWorld().AddComponent<rocks::CameraComponent>(Handle());
    if (!camera) {
        return rocks::Result<void>::Failure(camera.Error());
    }

    if (auto root = SetRootComponent(camera.Value()); !root) {
        return root;
    }

    // 경로 첫 자세에 둔다(view target을 넘겨받기 전에도 같은 자리 — 첫 blend가 튀지 않는다).
    MoveTo(CurrentPose());
    return rocks::Result<void>::Success();
}

void MaterialShowcaseTourCamera::OnTick(const rocks::TickContext& context) noexcept {
    const rocks::ObjectHandle controller = FindLocalController();
    if (controller.IsNull()) {
        return;
    }

    struct ControllerState {
        bool hasPawn = false;
        bool togglePressed = false;
    };
    auto state = GetWorld().With<rocks::PlayerController>(
        controller, [](rocks::PlayerController& player) noexcept {
            return ControllerState{!player.PawnHandle().IsNull(),
                                   player.PlayerInput().WasPressed(TourToggleKey)};
        });
    if (!state || !state.Value().hasPawn) {
        return;
    }

    // 시작 상태는 pawn 빙의 뒤에 적용한다(빙의가 view target을 pawn으로 바꾸므로 — 37.3절).
    if (!startHandled_) {
        startHandled_ = true;
        if (startActive_) {
            // 시작부터 켠 투어는 바로 투어 화면이다.
            Activate(controller, 0.0);
        }
    } else if (state.Value().togglePressed) {
        if (active_) {
            Deactivate(controller);
        } else {
            // T로 켠 투어는 지금 화면에서 넘어온다.
            Activate(controller, TourBlendInSeconds);
        }
    }

    if (active_) {
        if (!GetWorld().Clock().IsPaused()) {
            if (introPlaying_) {
                introSeconds_ += context.deltaSeconds;
                const double introLength = MaterialShowcaseTourIntroSeconds();
                if (introSeconds_ >= introLength) {
                    // 넘친 시간은 되풀이로 넘긴다(도입 끝 자세 = 되풀이 시작 자세).
                    tourSeconds_ += introSeconds_ - introLength;
                    introPlaying_ = false;
                    rocks::Log::Info(LogMaterialShowcaseTour,
                                     "Material showcase tour intro done; the loop starts");
                }
            } else {
                tourSeconds_ += context.deltaSeconds;
            }
        }

        MoveTo(CurrentPose());
    }
}

rocks::ObjectHandle MaterialShowcaseTourCamera::FindLocalController() noexcept {
    if (!controller_.IsNull() && GetWorld().With<rocks::PlayerController>(
                                     controller_, [](rocks::PlayerController&) noexcept {})) {
        return controller_;
    }

    controller_ = {};
    rocks::World& world = GetWorld();
    world.ForEachActor([this, &world](rocks::ObjectHandle actor) noexcept {
        if (!controller_.IsNull()) {
            return;
        }

        auto local = world.With<rocks::PlayerController>(
            actor, [](rocks::PlayerController& player) noexcept {
                return player.IsLocalPlayerController();
            });
        if (local && local.Value()) {
            controller_ = actor;
        }
    });
    return controller_;
}

void MaterialShowcaseTourCamera::Activate(rocks::ObjectHandle controller,
                                          double blendSeconds) noexcept {
    rocks::ViewTargetBlend blend;
    blend.blendTime = blendSeconds;
    blend.blendFunction = rocks::ViewTargetBlendFunction::EaseInOut;
    const rocks::ObjectHandle self = Handle();
    auto switched = GetWorld().With<rocks::PlayerController>(
        controller, [self, &blend](rocks::PlayerController& player) noexcept {
            player.SetViewTargetWithBlend(self, blend);
        });
    if (!switched) {
        rocks::Log::Error(LogMaterialShowcaseTour,
                          "Material showcase tour could not take the view target ({Error}); the "
                          "tour stays off",
                          rocks::ErrorCodeName(switched.Error()));
        return;
    }

    active_ = true;
    rocks::Log::Info(LogMaterialShowcaseTour,
                     "Material showcase tour on at {Seconds} s of the {Phase}", CurrentSeconds(),
                     CurrentPhase());
}

void MaterialShowcaseTourCamera::Deactivate(rocks::ObjectHandle controller) noexcept {
    const MaterialShowcaseTourPose pose = CurrentPose();
    rocks::World& world = GetWorld();
    auto pawn = world.With<rocks::PlayerController>(
        controller, [&pose](rocks::PlayerController& player) noexcept {
            player.SetControlRotation(pose.rotation);
            return player.PawnHandle();
        });
    if (!pawn) {
        rocks::Log::Error(LogMaterialShowcaseTour,
                          "Material showcase tour could not reach the player controller ({Error}); "
                          "the tour stays on",
                          rocks::ErrorCodeName(pawn.Error()));
        return;
    }

    // pawn을 투어 자세로 옮긴다. 못 옮기면 원인을 남기고 그대로 돌려준다(자유 이동은 pawn이 있던
    // 자리에서 이어지고 화면이 그리로 넘어간다).
    const rocks::Result<void> moved = MovePawnTo(world, pawn.Value(), pose.location);
    if (!moved) {
        rocks::Log::Error(LogMaterialShowcaseTour,
                          "Material showcase tour could not move the pawn to the tour pose "
                          "({Error}); free movement continues from the pawn's own place",
                          rocks::ErrorCodeName(moved.Error()));
    }

    // view target을 pawn으로 바로 돌려준다(pawn이 지금 투어 자세에 있어 화면이 튀지 않는다).
    const rocks::ObjectHandle target = pawn.Value();
    auto returned = world.With<rocks::PlayerController>(
        controller, [target](rocks::PlayerController& player) noexcept {
            player.SetViewTargetWithBlend(target);
        });
    if (!returned) {
        rocks::Log::Error(LogMaterialShowcaseTour,
                          "Material showcase tour could not return the view target ({Error}); "
                          "the tour stays on",
                          rocks::ErrorCodeName(returned.Error()));
        return;
    }

    // 도입 중에 끄면 도입은 그 자리에서 멈추고 다시 켜면 이어 간다(20.14절).
    active_ = false;
    rocks::Log::Info(LogMaterialShowcaseTour,
                     "Material showcase tour off at {Seconds} s of the {Phase}", CurrentSeconds(),
                     CurrentPhase());
}

MaterialShowcaseTourPose MaterialShowcaseTourCamera::CurrentPose() const noexcept {
    return introPlaying_ ? MaterialShowcaseTourIntroPoseAt(introSeconds_)
                         : MaterialShowcaseTourPoseAt(tourSeconds_);
}

double MaterialShowcaseTourCamera::CurrentSeconds() const noexcept {
    return introPlaying_ ? introSeconds_ : tourSeconds_;
}

const char* MaterialShowcaseTourCamera::CurrentPhase() const noexcept {
    return introPlaying_ ? "tunnel intro" : "loop";
}

void MaterialShowcaseTourCamera::MoveTo(const MaterialShowcaseTourPose& pose) noexcept {
    const rocks::Result<void> result = GetWorld().With<rocks::CameraComponent>(
        RootComponent(), [&pose](rocks::CameraComponent& camera) noexcept {
            if (auto located = camera.SetRelativeLocation(pose.location); !located) {
                return located;
            }

            if (auto turned = camera.SetRelativeRotation(pose.rotation.ToQuaternion()); !turned) {
                return turned;
            }

            return camera.SetFieldOfView(pose.fieldOfView);
        });
    // 실패는 이어지는 동안 한 번만 남긴다(프레임마다 같은 줄을 쌓지 않는다).
    if (!result && !moveFailed_) {
        rocks::Log::Error(LogMaterialShowcaseTour,
                          "Material showcase tour camera could not move ({Error}); the view stays "
                          "where it is",
                          rocks::ErrorCodeName(result.Error()));
    }

    moveFailed_ = !result;
}

} // namespace sandbox
