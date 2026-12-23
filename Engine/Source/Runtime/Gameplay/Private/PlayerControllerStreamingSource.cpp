#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/PlayerController.generated.h>
#include <World/Actor.generated.h>
#include <World/Streaming/StreamingSource.h>
#include <World/World.h>

// 플레이어 눈 위치에서 셀을 고르는 스트리밍 소스다(UE APlayerController::GetStreamingSources —
// PlayerController.cpp:3733, Docs/Design/WorldStreaming 2.6.3절).
namespace rocks {

bool PlayerController::StreamingSourceViewPoint(Vec3d& location,
                                                Rotator<double>& rotation) const noexcept {
    // 카메라 갱신 전에도 맞도록 카메라가 아니라 보는 대상의 눈 시점을 쓴다.
    ObjectHandle target;
    if (!cameraDirector_.IsNull()) {
        auto viewed = GetWorld().With<CameraDirector>(
            cameraDirector_, [](CameraDirector& camera) noexcept { return camera.ViewTarget(); });
        target = viewed ? viewed.Value() : ObjectHandle{};
    }

    if (!target.IsNull() && target != Handle()) {
        auto seen = GetWorld().With<Actor>(target, [&](Actor& actor) noexcept {
            return actor.ActorEyesViewPoint(location, rotation);
        });
        if (seen && seen.Value()) {
            return true;
        }
    }

    return ActorEyesViewPoint(location, rotation);
}

bool PlayerController::PlayerViewPoint(Vec3d& location, Rotator<double>& rotation) const noexcept {
    if (!cameraDirector_.IsNull()) {
        auto viewed =
            GetWorld().With<CameraDirector>(cameraDirector_, [&](CameraDirector& camera) noexcept {
                if (!camera.HasView()) {
                    return false;
                }

                location = camera.View().location;
                rotation = camera.View().rotation;
                return true;
            });
        if (viewed && viewed.Value()) {
            return true;
        }
    }

    return StreamingSourceViewPoint(location, rotation);
}

Result<void> PlayerController::AppendStreamingSources(Array<StreamingSource>& out) const noexcept {
    if (!streamingSourceEnabled || !HasWorld()) {
        return Result<void>::Success();
    }

    const auto* gameplay = GetWorld().GetSubsystem<GameplayWorldSubsystem>();
    if (!IsLocalController() && (gameplay == nullptr || !gameplay->HasAuthority())) {
        return Result<void>::Success();
    }

    StreamingSource source(out.GetAllocator());
    Rotator<double> rotation;
    if (!StreamingSourceViewPoint(source.location, rotation)) {
        return Result<void>::Success();
    }

    source.rotation = rotation.ToQuaternion();
    source.targetState = streamingSourceShouldActivate ? StreamingSourceTargetState::Activated
                                                       : StreamingSourceTargetState::Loaded;
    source.blockOnSlowLoading = streamingSourceShouldBlockOnSlowStreaming;
    source.priority = streamingSourcePriority;
    if (auto copied = source.shapes.TryAppend(streamingSourceShapes.View()); !copied) {
        return copied;
    }

    return out.TryPushBack(Move(source)) ? Result<void>::Success()
                                         : Result<void>::Failure(ErrorCode::OutOfMemory);
}

} // namespace rocks
