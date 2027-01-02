#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigSnapshot.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/IkRig.h>
#include <IkRig/IkSolverDefinition.generated.h>
#include <IkRigTools/IkSolverLinkEditor.h>
#include <Localization/Loc.h>
#include <Object/EditorDisplayText.h>

namespace rocks::editor {

namespace ik_rig_snapshot {

constexpr TextLiteral SolverTitleText =
    Loc("IkRigEditor.Solver.Title", "{Number} - {Solver}",
        {.note = "Title of a solver of an IK rig. Number is its place in the list."});

Text TitleOf(usize slot, const TypeSchema& type) noexcept {
    auto name = TypeDisplayName(type);
    const Span<const char> fallback = type.name;
    return Text::Format(SolverTitleText,
                        {{"Number", static_cast<uint64>(slot) + 1},
                         {"Solver", name ? Move(name.Value())
                                         : Text::FromValue({fallback.Data(), fallback.Size()})}});
}

Result<void> ReadRig(const IkRig& rig, IkRigSnapshot& out, Array<ObjectHandle>& solvers) noexcept {
    for (const IkRigGoal& goal : rig.goals) {
        if (!out.goals.TryPushBack(goal.name) || !out.goalBones.TryPushBack(goal.bone)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (const IkRigChain& chain : rig.chains) {
        if (!out.chains.TryPushBack(chain.name) ||
            !out.chainStartBones.TryPushBack(chain.startBone) ||
            !out.chainEndBones.TryPushBack(chain.endBone) ||
            !out.chainGoals.TryPushBack(chain.goal)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (const Name bone : rig.excludedBones) {
        if (auto added = out.excludedBones.TryPushBack(bone); !added) {
            return added;
        }
    }

    out.pelvisBone = rig.pelvisBone;
    out.rootBone = rig.rootBone;
    if (auto copied = out.solverSlots.TryAppend(rig.solvers.View()); !copied) {
        return copied;
    }

    for (const ObjectHandle solver : rig.solvers.View()) {
        if (solver.IsNull() || solvers.Contains(solver)) {
            continue;
        }

        if (auto added = solvers.TryPushBack(solver); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 빈 이름을 빼고 읽는다.
Result<void> ReadNames(const IkSolverLinkEditor& links, IkSolverLinkKind kind,
                       Array<Name>& out) noexcept {
    Array<Name> items(out.GetAllocator());
    Result<void> read = links.ReadItems(kind, items);
    for (const Name name : items) {
        if (read && !name.IsNone()) {
            read = out.TryPushBack(name);
        }
    }

    return read;
}

Result<void> ReadLinks(const IkSolverLinkEditor& links, Span<const Name> goals,
                       IkRigSolverSnapshot& out) noexcept {
    out.hasStartBone = links.Has(IkSolverLinkKind::StartBone);
    out.hasEndBone = links.Has(IkSolverLinkKind::EndBone);
    out.hasBoneSettings = links.Has(IkSolverLinkKind::Bones);
    out.takesManyGoals = links.Has(IkSolverLinkKind::Goals);
    out.takesGoals = out.takesManyGoals || links.Has(IkSolverLinkKind::Goal);
    for (const Name goal : goals) {
        if (goal.IsNone() || out.goals.Contains(goal)) {
            continue;
        }

        const Result<bool> uses = links.UsesGoal(goal);
        if (!uses) {
            return Result<void>::Failure(uses.Error());
        }

        if (uses.Value()) {
            if (auto added = out.goals.TryPushBack(goal); !added) {
                return added;
            }
        }
    }

    auto read = ReadNames(links, IkSolverLinkKind::Goals, out.goalSettings);
    return read ? ReadNames(links, IkSolverLinkKind::Bones, out.boneSettings) : Move(read);
}

} // namespace ik_rig_snapshot

IkRigSnapshot::IkRigSnapshot(Allocator& allocator) noexcept
    : goals(allocator), goalBones(allocator), chains(allocator), chainStartBones(allocator),
      chainEndBones(allocator), chainGoals(allocator), excludedBones(allocator), solvers(allocator),
      solverSlots(allocator) {
}

Result<void> IkRigSnapshot::Read(EditorPackageSet& packages, ObjectHandle rig) noexcept {
    using namespace ik_rig_snapshot;
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    Allocator& allocator = registry.ObjectAllocator();
    IkRigSnapshot made(allocator);
    Array<ObjectHandle> objects(allocator);
    Result<void> read = ReadObject<IkRig>(registry, access, rig, [&](const IkRig& value) noexcept {
        return ReadRig(value, made, objects);
    });
    for (const ObjectHandle object : objects) {
        if (!read) {
            break;
        }

        IkRigSolverSnapshot solver(allocator);
        solver.object = object;
        read = ReadObject<IkSolverDefinition>(registry, access, object,
                                              [&](const IkSolverDefinition& value) noexcept {
                                                  solver.isEnabled = value.isEnabled;
                                                  return Result<void>::Success();
                                              });
        if (read) {
            const auto type = registry.AcquireType(access, object);
            if (!type) {
                return Result<void>::Failure(type.Error());
            }

            solver.type = type.Value().Id();
            solver.title = TitleOf(made.solverSlots.Find(object), type.Value().Schema());
            IkSolverLinkEditor links(registry, access, object);
            read = links.Open();
            if (read) {
                read = ReadLinks(links, made.goals.View(), solver);
            }
        }

        if (read) {
            read = made.solvers.TryPushBack(Move(solver));
        }
    }

    if (read) {
        *this = Move(made);
    }

    return read;
}

const IkRigSolverSnapshot* IkRigSnapshot::FindSolver(ObjectHandle solver) const noexcept {
    for (const IkRigSolverSnapshot& item : solvers) {
        if (item.object == solver) {
            return &item;
        }
    }

    return nullptr;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
