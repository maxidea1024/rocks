#include "LevelViewportFocus.h"

#include "../LevelEditorLog.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/WorldEditing/LevelSelectionView.h>
#include <World/Actor.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// actor의 컴포넌트 handle을 out에 담는다(추가 순서). 목록을 읽지 못하면 Warning 뒤 거짓이다(그
// Actor는 빠진다 — 루트 위치로 대신하지 않는다). 오류: 할당 실패.
Result<bool> LevelFocusComponentsOf(World& world, ObjectHandle actor,
                                    Array<ObjectHandle>& out) noexcept {
    out.Clear();
    auto count = world.GetComponents(actor, {});
    if (count) {
        if (auto resized = out.TryResize(count.Value()); !resized) {
            return Result<bool>::Failure(resized.Error());
        }

        count = world.GetComponents(actor, out.View());
    }

    if (!count) {
        out.Clear();
        Log::Warning(LogLevelEditor,
                     "Frame Selected skips an actor whose components could not be listed ({Error})",
                     ErrorCodeName(count.Error()));
        return Result<bool>::Success(false);
    }

    return Result<bool>::Success(true);
}

// component가 프리미티브면 merged에 그 상자를 합치고 참이다(아니면 거짓).
bool LevelFocusMergePrimitive(World& world, ObjectHandle component, Box<double>& merged) noexcept {
    // 프리미티브가 아니면(SceneComponent 등) With가 실패한다 — 건너뛴다.
    auto bounds = world.With<PrimitiveComponent>(
        component, [](PrimitiveComponent& value) noexcept { return value.Bounds(); });
    if (!bounds) {
        return false;
    }

    const ComponentBounds& value = bounds.Value();
    merged =
        merged.Union(Box<double>(value.origin - value.boxExtent, value.origin + value.boxExtent));
    return true;
}

// 고른 컴포넌트들의 상자다(자리가 있는 것이 없으면 비어 있다).
Box<double> LevelFocusComponentsBox(World& world, Span<const ObjectHandle> components) noexcept {
    Box<double> merged = Box<double>::Empty();
    for (const ObjectHandle component : components) {
        if (LevelFocusMergePrimitive(world, component, merged)) {
            continue;
        }

        // SceneComponent가 아니면 자리가 없다(UE도 맞추지 않는다).
        auto location = world.With<SceneComponent>(
            component, [](SceneComponent& value) noexcept { return value.WorldLocation(); });
        if (location) {
            merged = merged.ExpandedToInclude(location.Value());
        }
    }

    return merged;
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
    // 파괴 대기는 빠진다(화면에서 사라질 것이라 맞추지 않는다 — Outliner 행과 같다).
    LevelSelectionView selected(allocator);
    if (auto read = selected.Read(world, selection); !read) {
        return Result<Optional<Box<double>>>::Failure(read.Error());
    }

    if (!selected.Components().IsEmpty()) {
        const Box<double> box = LevelFocusComponentsBox(world, selected.Components());
        return Result<Optional<Box<double>>>::Success(box.IsValid() ? Optional<Box<double>>(box)
                                                                    : Optional<Box<double>>());
    }

    Box<double> merged = Box<double>::Empty();
    bool any = false;
    Array<ObjectHandle> components(allocator);
    for (const ObjectHandle actor : selected.Actors()) {
        auto root =
            world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        // 루트가 없으면 빠진다.
        if (!root || root.Value().IsNull()) {
            continue;
        }

        auto listed = LevelFocusComponentsOf(world, actor, components);
        if (!listed) {
            return Result<Optional<Box<double>>>::Failure(listed.Error());
        }

        if (!listed.Value()) {
            continue;
        }

        bool primitive = false;
        for (const ObjectHandle component : components) {
            // 파괴 대기 컴포넌트는 곧 빠진다(UE IsRegistered로 거른다).
            if (world.IsPendingDestroy(component)) {
                continue;
            }

            primitive = LevelFocusMergePrimitive(world, component, merged) || primitive;
        }

        if (!primitive) {
            auto location = world.With<SceneComponent>(
                root.Value(), [](SceneComponent& value) noexcept { return value.WorldLocation(); });
            if (!location) {
                Log::Warning(LogLevelEditor,
                             "Frame Selected skips an actor whose root location could not be read "
                             "({Error})",
                             ErrorCodeName(location.Error()));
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
