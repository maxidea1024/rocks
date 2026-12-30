#include <EditorBackend/WorldEditing/LevelScriptActorCheck.h>
#include <EditorBackend/WorldEditing/LevelSelectionView.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// 조상을 따라 올라가는 최대 단계다(부착 고리를 끊는다 — 정상 World에는 고리가 없다).
constexpr uint32 LevelSelectionMaxAttachDepth = 1024;

// actor의 루트 컴포넌트다(없거나 읽지 못하면 null).
ObjectHandle LevelSelectionRootOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

} // namespace

LevelSelectionView::LevelSelectionView(Allocator& allocator) noexcept
    : actors_(allocator), components_(allocator), index_(allocator) {
}

void LevelSelectionView::Clear() noexcept {
    actors_.Clear();
    components_.Clear();
    index_.Clear();
}

Result<void> LevelSelectionView::Read(World& world, Span<const ObjectHandle> selection) noexcept {
    Clear();
    for (const ObjectHandle handle : selection) {
        if (handle.IsNull() || world.IsPendingDestroy(handle)) {
            continue;
        }

        // Actor는 자기 자신, 컴포넌트는 소유 Actor, 이 World의 것이 아니면 null이다(객체를 빌리지
        // 않는다).
        const ObjectHandle owner = world.GetOwningActor(handle);
        if (owner.IsNull()) {
            continue;
        }

        const bool actor = owner == handle;
        auto pushed = (actor ? actors_ : components_).TryPushBack(handle);
        if (pushed) {
            if (auto indexed = index_.Add(handle); !indexed) {
                pushed = Result<void>::Failure(indexed.Error());
            }
        }

        if (!pushed) {
            Clear();
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool LevelSelectionView::IsOnlyActor(ObjectHandle actor) const noexcept {
    return actors_.Size() == 1 && actors_[0] == actor;
}

bool LevelSelectionView::HasSelectedAncestor(World& world, ObjectHandle component) const noexcept {
    const ObjectHandle owner = world.GetOwningActor(component);
    const bool isRoot = LevelSelectionRootOf(world, owner) == component;
    ObjectHandle at = component;
    for (uint32 depth = 0; depth < LevelSelectionMaxAttachDepth; ++depth) {
        auto parent = world.With<SceneComponent>(
            at, [](SceneComponent& scene) noexcept { return scene.Parent(); });
        if (!parent || parent.Value().IsNull()) {
            return false;
        }

        at = parent.Value();
        if (index_.Contains(at)) {
            return true;
        }

        // 루트는 Actor를 대신하므로 조상 Actor도 본다. Actor의 다른 컴포넌트는 소유 Actor가 늘 함께
        // 골라져 있어 Actor로 보면 모두 빠진다.
        const ObjectHandle parentOwner = world.GetOwningActor(at);
        if (isRoot && parentOwner != owner && index_.Contains(parentOwner)) {
            // 레벨 스크립트는 옮기지 않으므로 붙은 Actor를 대신하지 못한다.
            const auto script = IsLevelScriptActor(world, parentOwner);
            if (!script || !script.Value()) {
                return true;
            }
        }
    }

    return false;
}

Result<void> LevelSelectionView::ManipulationRoots(World& world,
                                                   Array<ObjectHandle>& out) const noexcept {
    out.Clear();
    const bool components = !components_.IsEmpty();
    for (const ObjectHandle handle : components ? components_.View() : actors_.View()) {
        if (!components) {
            // 레벨 스크립트의 자리는 뜻이 없다 — Component를 더해 루트가 생겨도 옮기지 않는다
            // (LevelScript 4.1절). 형을 읽지 못하는 것은 아래에서 루트가 없어 빠진다.
            const auto script = IsLevelScriptActor(world, handle);
            if (script && script.Value()) {
                continue;
            }
        }

        const ObjectHandle root = components ? handle : LevelSelectionRootOf(world, handle);
        // SceneComponent가 아닌 컴포넌트는 자리가 없다.
        if (root.IsNull() ||
            !world.With<SceneComponent>(root, [](SceneComponent&) noexcept {}).IsOk() ||
            HasSelectedAncestor(world, root)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(root); !pushed) {
            out.Clear();
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
