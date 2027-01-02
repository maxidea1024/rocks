#include <EditorBackend/WorldEditing/PrefabPivot.h>

#include <EditorBackend/WorldEditing/LevelSelectionFocusBox.h>

#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

Result<Vec3d> ActorPivot(World& world, Span<const ObjectHandle> actors,
                         ObjectHandle pivotActor) noexcept {
    bool listed = false;
    for (const ObjectHandle actor : actors) {
        listed = listed || actor == pivotActor;
    }

    if (!listed) {
        return Result<Vec3d>::Failure(ErrorCode::InvalidArgument);
    }

    auto root =
        world.With<Actor>(pivotActor, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        return Result<Vec3d>::Failure(root.Error());
    }

    if (root.Value().IsNull()) {
        return Result<Vec3d>::Failure(ErrorCode::InvalidArgument);
    }

    return world.With<SceneComponent>(
        root.Value(), [](SceneComponent& value) noexcept { return value.WorldLocation(); });
}

} // namespace

Result<Vec3d> FindPrefabPivot(World& world, Span<const ObjectHandle> actors, PrefabPivotKind kind,
                              ObjectHandle pivotActor, Allocator& allocator) noexcept {
    for (const ObjectHandle actor : actors) {
        if (auto state = world.GetActorState(actor); !state) {
            return Result<Vec3d>::Failure(state.Error());
        }
    }

    if (kind == PrefabPivotKind::WorldOrigin) {
        return Result<Vec3d>::Success(Vec3d::Zero());
    }

    if (kind == PrefabPivotKind::Actor) {
        return ActorPivot(world, actors, pivotActor);
    }

    // 자식 Actor는 이 함수가 부모와 함께 담는다.
    auto box = LevelSelectionFocusBox(world, actors, allocator);
    if (!box) {
        return Result<Vec3d>::Failure(box.Error());
    }

    if (!box.Value()) {
        return Result<Vec3d>::Success(Vec3d::Zero());
    }

    Vec3d pivot = box.Value()->Center();
    if (kind == PrefabPivotKind::BottomCenter) {
        pivot.z -= box.Value()->HalfExtents().z;
    }

    return Result<Vec3d>::Success(pivot);
}

} // namespace rocks::editor
