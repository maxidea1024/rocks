#include "SkeletonSlots.h"

#include <Animation/Skeleton.generated.h>
#include <AnimationTools/AnimationSlotGroupDraft.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

Result<void> ReadSkeletonSlots(EditorPackageSet& packages, ObjectHandle skeleton,
                               Array<AnimationSlotGroup>& out) noexcept {
    out.Clear();
    NamePool* const names = packages.Registry().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    AnimationSlotGroupDraft draft(out.GetAllocator());
    auto read = ReadObject<Skeleton>(packages.Registry(), packages.Access(), skeleton,
                                     [&](const Skeleton& value) noexcept {
                                         return draft.Read(value.slotGroups.View(), *names);
                                     });
    return read ? draft.CopyTo(out) : Move(read);
}

} // namespace rocks::editor
