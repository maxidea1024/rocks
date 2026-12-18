#include "LevelViewportFocus.h"

#include <Core/Containers/Array.h>
#include <World/Actor.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// actor의 컴포넌트 handle을 out에 담는다(추가 순서). 이 World의 Actor가 아니면 빈 채 성공이다.
Result<void> LevelFocusComponentsOf(World& world, ObjectHandle actor,
                                    Array<ObjectHandle>& out) noexcept {
    out.Clear();
    auto count = world.GetComponents(actor, {});
    if (!count) {
        return Result<void>::Success();
    }

    if (auto resized = out.TryResize(count.Value()); !resized) {
        return resized;
    }

    auto filled = world.GetComponents(actor, out.View());
    if (!filled) {
        out.Clear();
    }

    return Result<void>::Success();
}

} // namespace

Vec3d LevelViewportPlacementLocation(const EditorViewportCamera& camera) noexcept {
    if (!camera.IsPerspective()) {
        return camera.ortho.location;
    }

    const EditorViewportAxes axes = EditorViewportAxesOf(camera.perspective.rotation);
    return camera.perspective.location + axes.forward * LevelViewportPlacementDistance;
}

Result<Optional<Box<double>>> LevelSelectionFocusBox(World& world,
                                                     Span<const ObjectHandle> selection,
                                                     Allocator& allocator) noexcept {
    Box<double> merged = Box<double>::Empty();
    bool any = false;
    Array<ObjectHandle> components(allocator);
    for (const ObjectHandle actor : selection) {
        // 파괴 대기 Actor는 화면에서 사라질 것이라 맞추지 않는다(Outliner 행과 같다).
        if (world.IsPendingDestroy(actor)) {
            continue;
        }

        auto root =
            world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        // 이 World의 Actor가 아니거나(지워졌거나 다른 종류) 루트가 없으면 빠진다.
        if (!root || root.Value().IsNull()) {
            continue;
        }

        if (auto listed = LevelFocusComponentsOf(world, actor, components); !listed) {
            return Result<Optional<Box<double>>>::Failure(listed.Error());
        }

        bool primitive = false;
        for (const ObjectHandle component : components) {
            // 프리미티브가 아니면(SceneComponent 등) With가 실패한다 — 건너뛴다.
            auto bounds = world.With<PrimitiveComponent>(
                component, [](PrimitiveComponent& value) noexcept { return value.Bounds(); });
            if (!bounds) {
                continue;
            }

            const ComponentBounds& value = bounds.Value();
            merged = merged.Union(
                Box<double>(value.origin - value.boxExtent, value.origin + value.boxExtent));
            primitive = true;
        }

        if (!primitive) {
            auto location = world.With<SceneComponent>(
                root.Value(), [](SceneComponent& value) noexcept { return value.WorldLocation(); });
            if (!location) {
                continue;
            }

            merged = merged.ExpandedToInclude(location.Value());
        }

        any = true;
    }

    if (!any || !merged.IsValid()) {
        return Result<Optional<Box<double>>>::Success(Optional<Box<double>>());
    }

    return Result<Optional<Box<double>>>::Success(Optional<Box<double>>(merged));
}

} // namespace rocks::editor
