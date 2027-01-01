#include <EditorBackend/WorldEditing/PlacedPrefab.h>

#include <Object/ObjectRegistry.h>
#include <World/World.h>

namespace rocks::editor {

bool IsPlacedPrefabObject(World& world, ObjectHandle object) noexcept {
    // 하위 객체는 장부에 없으므로 Outer를 따라 Actor나 Component까지 올라간다.
    ObjectHandle at = object;
    while (!at.IsNull()) {
        if (const ObjectHandle actor = world.GetOwningActor(at); !actor.IsNull()) {
            return world.GetActorLedgerEntry(actor) != 0;
        }

        auto outer = world.Objects().GetOuter(world.Access(), at);
        at = outer ? outer.Value() : ObjectHandle{};
    }

    return false;
}

} // namespace rocks::editor
