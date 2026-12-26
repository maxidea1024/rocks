#include "FindCuePlace.h"
#include "LiveCueObject.h"
#include "QueuedAbilityCue.h"

#include <AbilityCues/CuePlacementTemplate.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

bool HasCueSocket(World& world, ObjectHandle component, StringView socket) noexcept {
    const auto has = world.With<SceneComponent>(
        component, [&](const SceneComponent& scene) noexcept { return scene.HasSocket(socket); });
    return has && has.Value();
}

// socket의 월드 자리다. socket이 비면 scene의 자리다. 크기가 0이거나 비틀려 Transform 하나로 정확히
// 쓸 수 없으면 위치는 맞고 회전과 크기는 성분별로 합친 값이다.
Transform CueTransformOf(const SceneComponent& scene, StringView socket) noexcept {
    // socket의 이름을 보지 않는 컴포넌트가 있다. SpringArmComponent는 늘 팔 끝이라고 답한다.
    if (socket.IsEmpty()) {
        const auto own = scene.TryWorldTransform();
        return own ? own.Value()
                   : Transform(scene.WorldQuaternion(), scene.WorldLocation(),
                               scene.WorldScale3D());
    }

    if (const auto exact = scene.GetSocketTransform(socket, TransformSpace::World)) {
        return exact.Value();
    }

    const auto local = scene.GetSocketTransform(socket, TransformSpace::Component);
    return Transform(scene.WorldQuaternion(),
                     local ? scene.WorldMatrix().TransformPoint(local.Value().translation)
                           : scene.WorldLocation(),
                     scene.WorldScale3D());
}

// 월드 자리를 지키며 붙을 수 있는 곳이다.
struct CueParent {
    ObjectHandle component;
    StringView socket;
};

// component의 socket이나, 그것이 안 되면 가장 가까운 조상이다. 비틀렸거나 크기가 0인 자리에 붙으면
// 지금 자리를 지키는 상대 값이 없다. 조상에도 없으면 비었다.
CueParent FindCueParent(World& world, ObjectHandle component, StringView socket) noexcept {
    CueParent found{component, socket};
    while (!found.component.IsNull()) {
        bool canAttach = false;
        ObjectHandle parent;
        (void)world.With<SceneComponent>(
            found.component, [&](const SceneComponent& scene) noexcept {
                const auto place = scene.GetSocketTransform(found.socket, TransformSpace::World);
                canAttach = place && place.Value().scale.x != 0.0 && place.Value().scale.y != 0.0 &&
                            place.Value().scale.z != 0.0;
                parent = scene.Parent();
            });
        if (canAttach) {
            return found;
        }

        found = {parent, StringView()};
    }

    return {};
}

// 연출이 붙을 SceneComponent다. attachComponent, target에서 socket을 가진 것, target의 뿌리의
// 차례다. 없으면 null이다.
ObjectHandle FindCueComponent(World& world, ObjectHandle attachComponent, ObjectHandle target,
                              StringView socket) noexcept {
    if (IsLiveCueObject(world, attachComponent) && world.Resolve<SceneComponent>(attachComponent)) {
        return attachComponent;
    }

    if (!IsLiveCueObject(world, target)) {
        return {};
    }

    ObjectHandle found;
    (void)world.With<Actor>(target, [&](const Actor& actor) noexcept {
        found = actor.RootComponent();
        if (socket.IsEmpty()) {
            return;
        }

        for (const ObjectHandle component : actor.Components()) {
            if (!world.IsDestroyRequested(component) && HasCueSocket(world, component, socket)) {
                found = component;
                return;
            }
        }
    });
    return found;
}

} // namespace

FoundCuePlace FindCuePlace(World& world, const QueuedAbilityCue& cue,
                           const CuePlacementTemplate& placement) noexcept {
    const AbilityCueParameters& parameters = cue.parameters;
    const StringView socket = placement.socket.View();
    const ObjectHandle component =
        FindCueComponent(world, parameters.attachComponent, cue.target, socket);
    const bool attaches = placement.attach == CueAttach::Target && !component.IsNull();
    const bool hasLocation = parameters.location.HasValue();
    const bool hasSocket =
        !socket.IsEmpty() && !component.IsNull() && HasCueSocket(world, component, socket);

    FoundCuePlace found;
    CuePlace place;
    if (hasLocation) {
        const Quatd rotation =
            parameters.normal.HasValue()
                ? Rotator<double>::FromDirection(parameters.normal.Value()).ToQuaternion()
                : Quatd::Identity();
        place.transform = Transform(rotation, parameters.location.Value(), Vec3d::One());
    } else if (!component.IsNull()) {
        const auto placed =
            world.With<SceneComponent>(component, [&](const SceneComponent& scene) noexcept {
                return CueTransformOf(scene, hasSocket ? socket : StringView());
            });
        if (!placed) {
            return found;
        }

        place.transform = placed.Value();
    } else if (cue.targetPlace.HasValue()) {
        place.transform = cue.targetPlace.Value();
    } else {
        return found;
    }

    if (placement.rotation.HasValue()) {
        place.transform.rotation = placement.rotation.Value();
        place.keepsRotation = true;
    }

    if (placement.scale.HasValue()) {
        place.transform.scale = placement.scale.Value();
        place.keepsScale = true;
    }

    // 크기가 0인 연출은 붙으면서 자리를 지킬 수 없다. 그 자리에 놓아둔다.
    const Vec3d& scale = place.transform.scale;
    if (attaches && scale.x != 0.0 && scale.y != 0.0 && scale.z != 0.0) {
        const CueParent parent = FindCueParent(world, component, hasSocket ? socket : StringView());
        place.parent = parent.component;
        place.socket = parent.socket;
    }

    found.missesSocket =
        !socket.IsEmpty() && !hasSocket && !component.IsNull() && (attaches || !hasLocation);
    found.place = place;
    return found;
}

Optional<Transform> FindCueTargetPlace(World& world, ObjectHandle attachComponent,
                                       ObjectHandle target) noexcept {
    const ObjectHandle component = FindCueComponent(world, attachComponent, target, {});
    const auto placed = world.With<SceneComponent>(
        component, [](const SceneComponent& scene) noexcept { return CueTransformOf(scene, {}); });
    return placed ? Optional<Transform>(placed.Value()) : Optional<Transform>();
}

} // namespace rocks::detail
