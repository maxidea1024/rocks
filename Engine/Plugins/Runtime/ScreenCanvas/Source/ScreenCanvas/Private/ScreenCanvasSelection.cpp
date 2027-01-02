#include <Core/Math/MathUtility.h>
#include <ScreenCanvas/ScreenCanvas.h>
#include <World/Actor.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/World.h>

#include "ScreenCanvasTarget.h"

// 화면의 사각형으로 Actor를 고른다(Docs/Design/ScreenCanvas 4장).
namespace rocks {

namespace {

constexpr usize CornerCount = 8;

// 점들을 모두 담는 상자다. 점이 없으면 비어 있다.
template <class V>
struct CornerBox {
    V min{};
    V max{};
    bool isEmpty = true;

    void Add(const V& low, const V& high) noexcept {
        min = isEmpty ? low : ComponentMin(min, low);
        max = isEmpty ? high : ComponentMax(max, high);
        isEmpty = false;
    }
};

// actor의 등록된 Primitive를 모두 담는 월드 상자다(UE GetComponentsBoundingBox).
CornerBox<Vec3d> ActorBoxOf(World& world, ObjectHandle actor, bool collidingOnly) noexcept {
    CornerBox<Vec3d> box;
    // 없어진 Actor는 빈 상자다.
    (void)world.With<Actor>(actor, [&](Actor& owner) noexcept {
        for (const ObjectHandle component : owner.Components()) {
            // Primitive가 아니거나 없어지는 중인 Component는 건너뛴다.
            (void)world.With<PrimitiveComponent>(component, [&](PrimitiveComponent& part) noexcept {
                if (part.IsRegistered() && (!collidingOnly || part.IsCollisionEnabled())) {
                    const ComponentBounds& bounds = part.Bounds();
                    box.Add(bounds.origin - bounds.boxExtent, bounds.origin + bounds.boxExtent);
                }
            });
        }
    });
    return box;
}

// 월드 상자가 화면에서 차지하는 사각형이다(플레이어 화면의 픽셀). 가까운 면보다 앞의 부분만 센다.
CornerBox<Vec2> ScreenBoxOf(const PlayerSceneView& view, const CornerBox<Vec3d>& box) noexcept {
    // 깊이는 가까운 면이 1이다(z <= w가 면의 앞이다). 원근과 직교에서 같다.
    Vec4d corners[CornerCount];
    for (usize index = 0; index < CornerCount; ++index) {
        corners[index] = view.viewProjection.TransformVector4(
            {(index & 1) != 0 ? box.max.x : box.min.x, (index & 2) != 0 ? box.max.y : box.min.y,
             (index & 4) != 0 ? box.max.z : box.min.z, 1.0});
    }

    CornerBox<Vec2> screen;
    const auto add = [&](const Vec4d& clip) noexcept {
        if (clip.w > 0.0) {
            const Vec2 pixel(static_cast<float>((clip.x / clip.w + 1.0) * 0.5 * view.rectSize.x),
                             static_cast<float>((1.0 - clip.y / clip.w) * 0.5 * view.rectSize.y));
            if (pixel.IsFinite()) {
                screen.Add(pixel, pixel);
            }
        }
    };
    for (usize index = 0; index < CornerCount; ++index) {
        const Vec4d& from = corners[index];
        const double fromDepth = from.w - from.z;
        if (fromDepth >= 0.0) {
            add(from);
        }

        // 면을 가로지르는 모서리는 면과 만나는 자리까지 센다.
        for (usize axis = 1; axis < CornerCount; axis <<= 1) {
            const Vec4d& to = corners[index | axis];
            const double toDepth = to.w - to.z;
            if ((index & axis) == 0 && (fromDepth < 0.0) != (toDepth < 0.0)) {
                add(from + (to - from) * (fromDepth / (fromDepth - toDepth)));
            }
        }
    }

    return screen;
}

} // namespace

Result<void>
ScreenCanvas::SelectActorsInRectangle(Vec2 from, Vec2 to, Array<ObjectHandle>& actors,
                                      const ScreenSelectOptions& options) const noexcept {
    actors.Clear();
    if (target_.drawing != nullptr) {
        // 시점이 없다.
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (target_.world == nullptr || !from.IsFinite() || !to.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    World& world = *target_.world;
    const Vec2 low = ComponentMin(from, to);
    const Vec2 high = ComponentMax(from, to);
    Result<void> result = Result<void>::Success();
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (!result || world.IsPendingDestroy(actor)) {
            return;
        }

        if (options.type != TypeId{}) {
            const auto type = world.Objects().AcquireType(world.Access(), actor);
            if (!type || !type.Value().IsA(options.type)) {
                return;
            }
        }

        const CornerBox<Vec3d> box = ActorBoxOf(world, actor, options.collidingOnly);
        if (box.isEmpty) {
            return;
        }

        const CornerBox<Vec2> screen = ScreenBoxOf(target_.view, box);
        if (screen.isEmpty) {
            return;
        }

        const bool inside = screen.min.x >= low.x && screen.min.y >= low.y &&
                            screen.max.x <= high.x && screen.max.y <= high.y;
        const bool touches = screen.min.x <= high.x && screen.min.y <= high.y &&
                             screen.max.x >= low.x && screen.max.y >= low.y;
        if (options.fullyEnclosed ? inside : touches) {
            result = actors.TryPushBack(actor);
        }
    });
    if (!result) {
        actors.Clear();
    }

    return result;
}

} // namespace rocks
