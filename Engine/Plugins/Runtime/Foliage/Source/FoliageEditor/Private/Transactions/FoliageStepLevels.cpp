#include "FoliageStepLevels.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <EditorBackend/Transactions/ObjectRemapTable.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/World.h>

namespace rocks {

Result<void> FoliageStepLevels::Add(World& world, ObjectHandle cell) noexcept {
    auto owner = world.With<Component>(
        cell, [](const Component& component) noexcept { return component.GetOwner(); });
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    auto level = world.GetActorLevel(owner.Value());
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    for (const ObjectHandle known : levels_) {
        if (known == level.Value()) {
            return Result<void>::Success();
        }
    }

    return levels_.TryPushBack(level.Value());
}

void FoliageStepLevels::Visit(editor::PackageAnchorVisitor& visitor) const noexcept {
    for (const ObjectHandle level : levels_) {
        visitor.Visit(level);
    }
}

Result<bool> FoliageStepLevels::Remap(const editor::ObjectRemapTable& table) noexcept {
    for (const ObjectHandle level : levels_) {
        if (table.IsEnded(level)) {
            return Result<bool>::Failure(ErrorCode::Destroyed);
        }
    }

    bool isChanged = false;
    for (ObjectHandle& level : levels_) {
        const ObjectHandle mapped = table.Map(level);
        isChanged = isChanged || mapped != level;
        level = mapped;
    }

    return Result<bool>::Success(isChanged);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
