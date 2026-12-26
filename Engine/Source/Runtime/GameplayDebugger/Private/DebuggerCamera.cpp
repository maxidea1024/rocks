#include "DebuggerCamera.h"

#include "ReadFlyCameraInput.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Move.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Debug/LineBatcher.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/Streaming/StreamingSource.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

constexpr double OrbitTraceDistance = 100000.0;
// UE UDrawFrustumComponent의 기본값이다.
constexpr double FrustumNear = 100.0;
constexpr double FrustumFar = 1000.0;
constexpr Color FrustumColor(255, 0, 255, 255);
constexpr float FrustumThickness = 1.0f;
constexpr float FrustumLifeTime = 0.0f;
constexpr usize FrustumCorners = 4;

// controller의 CameraDirector로 run을 부른다. 없으면 아무 일도 하지 않는다.
template <class Run>
void WithDirector(World& world, ObjectHandle controller, const Run& run) noexcept {
    const auto director = world.With<PlayerController>(
        controller, [](PlayerController& value) noexcept { return value.CameraDirectorHandle(); });
    if (director && !director.Value().IsNull()) {
        (void)world.With<CameraDirector>(director.Value(), run);
    }
}

// 보이는 컴포넌트를 모두 담은 상자의 가운데다. 없으면 Actor의 자리다. Actor가 없으면 거짓이다.
bool FindActorCenter(World& world, ObjectHandle actor, Vec3d& out) noexcept {
    Vec3d low;
    Vec3d high;
    bool hasBounds = false;
    const auto found = world.With<Actor>(actor, [&](Actor& value) noexcept {
        out = value.ActorLocation();
        for (const ObjectHandle component : value.Components()) {
            (void)world.With<PrimitiveComponent>(
                component, [&](PrimitiveComponent& primitive) noexcept {
                    if (!primitive.IsVisible()) {
                        return;
                    }

                    const ComponentBounds& bounds = primitive.Bounds();
                    const Vec3d nearCorner = bounds.origin - bounds.boxExtent;
                    const Vec3d farCorner = bounds.origin + bounds.boxExtent;
                    low = hasBounds ? ComponentMin(low, nearCorner) : nearCorner;
                    high = hasBounds ? ComponentMax(high, farCorner) : farCorner;
                    hasBounds = true;
                });
        }
    });
    if (hasBounds) {
        out = (low + high) * 0.5;
    }

    return found.IsOk();
}

void DrawFrustum(const CameraView& view, LineBatcher& out) noexcept {
    const double slope = math::Tan(math::DegreesToRadians(view.fov * 0.5));
    const double aspect = math::Max(view.aspectRatio, 0.01);
    const Quatd rotation = view.rotation.ToQuaternion();
    const auto corner = [&](usize index, double distance) noexcept {
        const double halfWidth = view.projection == CameraProjection::Orthographic
                                     ? view.orthoWidth * 0.5
                                     : slope * distance;
        const double right = index == 1 || index == 2 ? halfWidth : -halfWidth;
        const double up = (index < 2 ? halfWidth : -halfWidth) / aspect;
        return view.location + rotation.RotateVector(Vec3d(distance, right, up));
    };
    const auto draw = [&](const Vec3d& start, const Vec3d& end) noexcept {
        out.DrawLine(start, end, FrustumColor, DebugDepthGroup::World, FrustumThickness,
                     FrustumLifeTime);
    };
    for (usize index = 0; index < FrustumCorners; ++index) {
        const usize next = (index + 1) % FrustumCorners;
        draw(corner(index, FrustumNear), corner(next, FrustumNear));
        draw(corner(index, FrustumFar), corner(next, FrustumFar));
        draw(corner(index, FrustumNear), corner(index, FrustumFar));
    }
}

} // namespace

Result<void> DebuggerCamera::Start(World& world, ObjectHandle controller) noexcept {
    if (isOn_) {
        return Result<void>::Success();
    }

    CameraView view;
    bool hasView = false;
    WithDirector(world, controller, [&](CameraDirector& director) noexcept {
        hasView = director.HasView();
        view = director.View();
    });
    if (!hasView) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto added = world.AddStreamingSourceProvider(*this); !added) {
        return added;
    }

    camera_.Place(view.location, view.rotation, view.fov);
    move_ = {};
    orbitRequest_ = OrbitRequest::None;
    followsTarget_ = false;
    mustReleaseHeld_ = true;
    isOn_ = true;
    Show(world, controller);
    return Result<void>::Success();
}

void DebuggerCamera::Stop(World& world, ObjectHandle controller) noexcept {
    if (!isOn_) {
        return;
    }

    (void)world.RemoveStreamingSourceProvider(*this);
    Leave(world, controller);
    isOn_ = false;
}

void DebuggerCamera::Leave(World& world, ObjectHandle controller) noexcept {
    // 켜지 않은 카메라가 다른 도구의 화면용 시점을 지우면 안 된다.
    if (!isOn_) {
        return;
    }

    mustReleaseHeld_ = true;
    WithDirector(world, controller,
                 [](CameraDirector& director) noexcept { director.ClearOutputOverride(); });
}

void DebuggerCamera::ReadInput(input::InputState& input, uint32 gamepad) noexcept {
    if (!isOn_) {
        input.HideHeld(held_);
        return;
    }

    held_ = input;
    move_ = ReadFlyCameraInput(input, gamepad);
    if (input.WasPressed(input::Key::O)) {
        const bool hasControl =
            input.IsDown(input::Key::LeftControl) || input.IsDown(input::Key::RightControl);
        orbitRequest_ = hasControl ? OrbitRequest::ViewedPoint : OrbitRequest::Target;
    }

    if (mustReleaseHeld_) {
        mustReleaseHeld_ = false;
        input.ReleaseHeld();
    } else {
        input.HideAll();
    }
}

void DebuggerCamera::Tick(World& world, ObjectHandle controller, ObjectHandle target,
                          double unscaledDeltaSeconds) noexcept {
    if (!isOn_) {
        return;
    }

    if (orbitRequest_ != OrbitRequest::None) {
        ToggleOrbit(world, target, orbitRequest_);
        orbitRequest_ = OrbitRequest::None;
    }

    // 대상이 사라지면 마지막 자리를 돈다.
    Vec3d center;
    if (followsTarget_ && !target.IsNull() && FindActorCenter(world, target, center)) {
        camera_.MoveOrbitCenter(center);
    }

    camera_.Move(move_, unscaledDeltaSeconds);
    move_ = {};
    Show(world, controller);
}

void DebuggerCamera::ToggleOrbit(World& world, ObjectHandle target, OrbitRequest request) noexcept {
    if (camera_.IsOrbiting()) {
        camera_.StopOrbit();
        followsTarget_ = false;
        return;
    }

    if (request == OrbitRequest::Target) {
        Vec3d center;
        followsTarget_ = !target.IsNull() && FindActorCenter(world, target, center);
        if (followsTarget_) {
            camera_.StartOrbit(center);
        }

        return;
    }

    HitResult hit;
    const Vec3d end = camera_.Location() + camera_.Rotation().Vector() * OrbitTraceDistance;
    if (LineTraceFirst(world, camera_.Location(), end,
                       QueryFilter::ByChannel(CollisionChannel::Visibility), {}, hit)) {
        camera_.StartOrbit(hit.impactPoint);
    }
}

void DebuggerCamera::Show(World& world, ObjectHandle controller) const noexcept {
    CameraView view;
    view.location = camera_.Location();
    view.rotation = camera_.Rotation();
    view.fov = camera_.Fov();
    // 카메라의 후처리는 없다. 볼륨의 것은 그대로 보인다.
    view.postProcessBlendWeight = 0.0f;
    WithDirector(world, controller,
                 [&](CameraDirector& director) noexcept { director.SetOutputOverride(view); });
}

void DebuggerCamera::DrawGameCamera(World& world, ObjectHandle controller,
                                    LineBatcher& out) const noexcept {
    if (!isOn_) {
        return;
    }

    WithDirector(world, controller, [&](CameraDirector& director) noexcept {
        if (director.HasView()) {
            DrawFrustum(director.View(), out);
        }
    });
}

Result<void> DebuggerCamera::AppendStreamingSources(Array<StreamingSource>& out) const noexcept {
    StreamingSource source(out.GetAllocator());
    source.location = camera_.Location();
    source.rotation = camera_.Rotation().ToQuaternion();
    return out.TryPushBack(Move(source));
}

ObjectHandle DebuggerCamera::StreamingSourceOwner() const noexcept {
    return {};
}

} // namespace rocks::detail
