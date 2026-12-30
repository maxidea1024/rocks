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

    if (ActorEyesViewPoint(location, rotation)) {
        return true;
    }

    location = streamingOrigin_;
    rotation = {};
    return hasStreamingOrigin_;
}

Result<void> PlayerController::SetStreamingOrigin(const Vec3d& location) noexcept {
    if (!GetWorld().HasAuthority() || !math::IsFinite(location.x) || !math::IsFinite(location.y) ||
        !math::IsFinite(location.z)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    hasStreamingOrigin_ = true;
    ROCKS_NET_DIRTY(hasStreamingOrigin_);
    streamingOrigin_ = location;
    ROCKS_NET_DIRTY(streamingOrigin_);
    ++streamingOriginCount_;
    return Result<void>::Success();
}

void PlayerController::NoteStreamingOrigin(ObjectHandle actor) noexcept {
    auto location = GetWorld().With<Actor>(actor, [](Actor& value) noexcept {
        return value.RootComponent().IsNull() ? Result<Vec3d>::Failure(ErrorCode::NotFound)
                                              : Result<Vec3d>::Success(value.ActorLocation());
    });
    if (location) {
        // 권한이 없으면 서버의 값이 온다.
        (void)SetStreamingOrigin(location.Value());
    }
}

bool PlayerController::PlayerViewPoint(Vec3d& location, Rotator<double>& rotation) const noexcept {
    ObjectHandle target;
    if (!cameraDirector_.IsNull()) {
        auto viewed =
            GetWorld().With<CameraDirector>(cameraDirector_, [&](CameraDirector& camera) noexcept {
                if (!camera.HasView()) {
                    target = camera.ViewTarget();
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

    // 카메라 갱신 전에는 보는 대상의 위치와 회전이다(UE PlayerController.cpp GetPlayerViewPoint).
    // 눈 높이를 더하지 않는 Actor의 기본 구현을 바로 부른다.
    if (!target.IsNull()) {
        auto seen = GetWorld().With<Actor>(target, [&](Actor& actor) noexcept {
            return actor.Actor::ActorEyesViewPoint(location, rotation);
        });
        if (seen && seen.Value()) {
            return true;
        }
    }

    return Controller::PlayerViewPoint(location, rotation);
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
