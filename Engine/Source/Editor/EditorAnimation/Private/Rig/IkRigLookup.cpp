#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigLookup.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <IkRig/IkRig.generated.h>
#include <IkRigTools/IkSolverLinkEditor.h>

namespace rocks::editor::ik_rig_lookup {

Result<void> ReadSolvers(IkRigRecord& record, const IkRigRecordArgs& args,
                         Array<ObjectHandle>& out) noexcept {
    return ReadObject<IkRig>(record.Registry(), record.Access(), args.rig,
                             [&](const IkRig& rig) noexcept {
                                 for (const ObjectHandle solver : rig.solvers.View()) {
                                     if (solver.IsNull() || out.Contains(solver)) {
                                         continue;
                                     }

                                     if (auto added = out.TryPushBack(solver); !added) {
                                         return added;
                                     }
                                 }

                                 return Result<void>::Success();
                             });
}

Result<void> RemoveGoal(IkRigRecord& record, const IkRigRecordArgs& args, Name goal) noexcept {
    Name bone;
    bool isLast = false;
    const StringView fields[] = {"goals", "chains"};
    auto removed = record.EditRig(fields, [&](IkRig& rig) noexcept {
        const usize index = FindGoal(rig, goal);
        if (index == NoIkRigItem) {
            return Result<bool>::Success(false);
        }

        bone = rig.goals[index].bone;
        isLast = OwnsIkGoalName(rig, index);
        return Result<bool>::Success(RemoveIkRigGoal(rig, index));
    });
    if (!removed || !isLast) {
        return removed;
    }

    return EditEverySolver(record, args, [&](IkSolverLinkEditor& editor) noexcept {
        return editor.DisconnectGoal(goal, bone);
    });
}

} // namespace rocks::editor::ik_rig_lookup

#endif // ROCKS_WITH_EDITOR_DATA
