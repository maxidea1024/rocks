#include "NetPlaceSearch.h"

#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::net {
namespace net_place_search_detail {

// child를 먼저, parent를 나중에 적용한다. 나타낼 수 없는 일그러짐은 버린다.
Transform ComposeTransforms(const Transform& child, const Transform& parent) noexcept {
    auto exact = Transform::TryMultiply(child, parent);
    return exact ? exact.Value()
                 : Transform3d::MultiplyDiscardShear(child.ToTransform3d(), parent.ToTransform3d())
                       .ToTransform();
}

// 부모를 따르지 않는 성분은 자기 값 그대로다.
void KeepAbsolute(Transform& place, const Transform& own, uint8 absolute) noexcept {
    if ((absolute & NetPlacement::AbsoluteLocation) != 0) {
        place.translation = own.translation;
    }

    if ((absolute & NetPlacement::AbsoluteRotation) != 0) {
        place.rotation = own.rotation;
    }

    if ((absolute & NetPlacement::AbsoluteScale) != 0) {
        place.scale = own.scale;
    }
}

// parent에서 본 place다. 오류: 나눌 수 없다(크기 0, 일그러짐).
Result<Transform> RelativeTo(const Transform& place, const Transform& parent) noexcept {
    auto inverse = parent.ToMatrix().TryInverse();
    return inverse ? Transform::TryFromMatrix(place.ToMatrix() * inverse.Value())
                   : Result<Transform>::Failure(inverse.Error());
}

// link가 붙은 socket의 자리다. space가 Component면 parent 기준이다.
Transform SocketOf(World& world, ObjectHandle link, ObjectHandle parent,
                   TransformSpace space) noexcept {
    Transform result;
    (void)world.With<SceneComponent>(link, [&](SceneComponent& child) noexcept {
        (void)world.With<SceneComponent>(parent, [&](SceneComponent& scene) noexcept {
            const StringView socket = child.AttachSocketName();
            if (space == TransformSpace::World) {
                result = scene.WorldTransformOfAttached(ReceivedPlacement{.socket = socket});
            } else if (auto local = scene.GetSocketTransform(socket, space); local) {
                result = local.Value();
            }
        });
    });
    return result;
}

} // namespace net_place_search_detail

Result<NetFoundPlace> FindNetPlace(World& world, ObjectHandle component,
                                   const NetComponentValues& own, NetPlaceRules& rules) noexcept {
    using namespace net_place_search_detail;
    using Found = Result<NetFoundPlace>;
    // link는 at 바로 아래의 것이고, place는 at의 socket에서 본 component의 자리다.
    NetFoundPlace result{.at = own.parent, .link = component, .place = own.attached};
    ObjectHandle& at = result.at;
    ObjectHandle& link = result.link;
    Transform& place = result.place;
    bool simple = true; // 사이의 것이 모두 부모를 따른다
    while (!at.IsNull()) {
        result.attachment = rules.NameOf(at, link);
        bool usable = result.attachment.found;
        if (usable) {
            auto named = rules.FindSocket(link, result.socket);
            if (!named) {
                return Found::Failure(named.Error());
            }

            usable = named.Value();
        }

        if (usable && !simple) {
            auto placed = world.With<SceneComponent>(component, [](SceneComponent& scene) noexcept {
                return scene.WorldTransformOrComponents();
            });
            auto relative = placed ? RelativeTo(placed.Value(),
                                                SocketOf(world, link, at, TransformSpace::World))
                                   : Result<Transform>::Failure(placed.Error());
            usable = static_cast<bool>(relative);
            if (usable) {
                place = relative.Value();
                KeepAbsolute(place, own.attached, own.absolute);
            }
        }

        if (usable) {
            return Found::Success(result);
        }

        auto above = NetPlacementSource::ReadValues(world, at);
        if (!above) {
            return Found::Failure(above.Error());
        }

        place = ComposeTransforms(
            ComposeTransforms(place, SocketOf(world, link, at, TransformSpace::Component)),
            above.Value().attached);
        KeepAbsolute(place, own.attached, own.absolute);
        simple = simple && above.Value().absolute == 0;
        link = at;
        at = above.Value().parent;
    }

    result.attachment = NetAttachment{};
    return Found::Success(result);
}

} // namespace rocks::net
