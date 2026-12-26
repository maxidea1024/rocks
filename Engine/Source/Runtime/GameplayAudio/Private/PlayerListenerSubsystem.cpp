#include <GameplayAudio/PlayerListenerSubsystem.h>

#include <EngineAudio/AudioEngineSubsystem.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include "GameplayAudioLog.h"

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::PlayerListenerSubsystem)

namespace rocks {

namespace {

// 듣는 자리를 넣는 Tick 함수다. PreRender의 다른 일보다 먼저 돈다.
constexpr uint8 ListenerTick = 0;
constexpr int32 ListenerTickPriority = -100;
// 로그에 쓰는 이름이다.
constexpr const char* ListenerName = "listener";
constexpr const char* AttenuationName = "attenuation";

} // namespace

WorldSubsystemType PlayerListenerSubsystem::Type() noexcept {
    static const SubsystemKey after[] = {SubsystemKeyOf<AudioWorldSubsystem>()};
    WorldSubsystemType type =
        MakeSubsystemType<WorldSubsystem, PlayerListenerSubsystem>("PlayerListener");
    type.shouldCreate = &WorldSubsystemGameOnly;
    type.optionalDependencies = Span<const SubsystemKey>(after, 1);
    return type;
}

Result<void> PlayerListenerSubsystem::Initialize(World& world) noexcept {
    if (auto listening = world.AddRegenerationHandleListener(&Remap, this); !listening) {
        return listening;
    }

    world_ = &world;
    return Result<void>::Success();
}

void PlayerListenerSubsystem::PostInitialize(World& world) noexcept {
    if (world.GetSubsystem<AudioWorldSubsystem>() == nullptr ||
        GetEngineSubsystem<AudioEngineSubsystem>(world) == nullptr) {
        // 오디오가 없는 실행이다(전용 서버). 정한 자리는 받아 두지만 넣을 곳이 없다.
        return;
    }

    // 카메라 갱신(LateUpdate) 뒤, 오디오 스냅숏(프레임 끝) 앞이다. 화면용 시점은 pause 중에도
    // 움직인다.
    TickFunctionSettings settings;
    settings.phase = TickPhase::PreRender;
    settings.priority = ListenerTickPriority;
    settings.tickWhenPaused = true;
    if (auto registered = world.RegisterSubsystemTickFunction(*this, ListenerTick, settings);
        !registered) {
        Log::Error(LogGameplayAudio,
                   "The listener does not follow the player: its tick was not registered ({Error})",
                   ErrorCodeName(registered.Error()));
    }
}

void PlayerListenerSubsystem::Deinitialize(World& world) noexcept {
    if (world_ != nullptr) {
        (void)world.RemoveRegenerationHandleListener(&Remap, this);
        world_ = nullptr;
    }
}

uint32 PlayerListenerSubsystem::Remap(void* owner, ActorRegenerationRemap remap,
                                      void* user) noexcept {
    auto& self = *static_cast<PlayerListenerSubsystem*>(owner);
    uint32 moved = 0;
    struct Followed {
        Override* wanted;
        const char* name;
    };
    const Followed places[] = {{&self.listener_, ListenerName},
                               {&self.attenuation_, AttenuationName}};
    for (const Followed& place : places) {
        Override& wanted = *place.wanted;
        if (wanted.attachTo.IsNull()) {
            continue;
        }

        const ObjectHandle fresh = remap(user, wanted.attachTo);
        moved += fresh == wanted.attachTo ? 0u : 1u;
        wanted.attachTo = fresh;
        if (fresh.IsNull()) {
            // null로 두면 차이 값을 월드 값으로 읽는다.
            EndOverride(wanted, place.name);
        }
    }

    return moved;
}

Result<void> PlayerListenerSubsystem::MakeOverride(ObjectHandle attachTo, const Vec3d& location,
                                                   const Quatd& rotation,
                                                   Override& target) noexcept {
    const auto unit = rotation.TryNormalize();
    if (world_ == nullptr || !location.IsFinite() || !unit ||
        (!attachTo.IsNull() && !world_->Resolve<SceneComponent>(attachTo))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    target = {true, attachTo, location, unit.Value()};
    return Result<void>::Success();
}

Result<void>
PlayerListenerSubsystem::SetListenerOverride(ObjectHandle attachTo, const Vec3d& location,
                                             const Rotator<double>& rotation) noexcept {
    return MakeOverride(attachTo, location, rotation.ToQuaternion(), listener_);
}

void PlayerListenerSubsystem::ClearListenerOverride() noexcept {
    listener_ = {};
}

Result<void> PlayerListenerSubsystem::SetAttenuationOverride(ObjectHandle attachTo,
                                                             const Vec3d& location) noexcept {
    return MakeOverride(attachTo, location, Quatd::Identity(), attenuation_);
}

void PlayerListenerSubsystem::ClearAttenuationOverride() noexcept {
    attenuation_ = {};
}

bool PlayerListenerSubsystem::FindPlayerView(World& world, Place& place) noexcept {
    const auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay == nullptr) {
        return false;
    }

    for (const ObjectHandle controller : gameplay->Controllers()) {
        ObjectHandle director;
        bool hasView = false;
        const auto local =
            world.With<PlayerController>(controller, [&](const PlayerController& player) noexcept {
                if (!player.IsLocalPlayerController()) {
                    return false;
                }

                director = player.CameraDirectorHandle();
                Rotator<double> rotation;
                hasView = player.PlayerViewPoint(place.location, rotation);
                place.rotation = rotation.ToQuaternion();
                return true;
            });
        if (!local || !local.Value()) {
            continue;
        }

        // 화면에 그리는 시점이 있으면 그것이다.
        (void)world.With<CameraDirector>(director, [&](const CameraDirector& camera) noexcept {
            if (camera.HasView() || camera.HasOutputOverride()) {
                const CameraView view = camera.OutputView();
                place.location = view.location;
                place.rotation = view.rotation.ToQuaternion();
                hasView = true;
            }
        });
        return hasView;
    }

    return false;
}

bool PlayerListenerSubsystem::ResolveOverride(World& world, Override& wanted, bool rotates,
                                              const char* name, Place& place) noexcept {
    if (!wanted.isSet) {
        return false;
    }

    place = {wanted.location, wanted.rotation};
    if (wanted.attachTo.IsNull()) {
        return true;
    }

    const auto followed =
        world.With<SceneComponent>(wanted.attachTo, [&](const SceneComponent& component) noexcept {
            // 차이는 합친 회전으로 돌린다(UE GetAudioListenerPosition).
            place.rotation = component.WorldQuaternion() * wanted.rotation;
            place.location =
                component.WorldLocation() +
                (rotates ? place.rotation.RotateVector(wanted.location) : wanted.location);
        });
    if (followed) {
        return true;
    }

    // UE는 여기서 차이 값을 월드 값으로 읽어 듣는 자리가 원점 근처로 튄다(3.64.4절).
    EndOverride(wanted, name);
    return false;
}

void PlayerListenerSubsystem::EndOverride(Override& wanted, const char* name) noexcept {
    wanted = {};
    Log::Warning(LogGameplayAudio,
                 "The component that the {Override} override followed is gone; the player view is "
                 "used again",
                 StringView(name));
}

void PlayerListenerSubsystem::OnTickFunction(World& world, uint8, const TickContext&) noexcept {
    auto* const audio = world.GetSubsystem<AudioWorldSubsystem>();
    if (audio == nullptr) {
        return;
    }

    Place place;
    if (ResolveOverride(world, listener_, true, ListenerName, place) ||
        FindPlayerView(world, place)) {
        audio->SetListener(place.location, place.rotation);
    }

    // 감쇠 자리는 이 Subsystem이 정한 동안만 넣고, 지운 프레임에 한 번 비운다. 게임이 직접 넣은
    // 값을 프레임마다 지우지 않는다.
    if (ResolveOverride(world, attenuation_, false, AttenuationName, place)) {
        audio->SetListenerAttenuationPosition(place.location);
        sentAttenuation_ = true;
    } else if (sentAttenuation_) {
        audio->SetListenerAttenuationPosition({});
        sentAttenuation_ = false;
    }
}

} // namespace rocks
