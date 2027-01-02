#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigEdits.h"
#include "IkRigLookup.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <IkRig/IkRig.generated.h>
#include <IkRigTools/IkRigChainEdit.h>

// 리타깃 사슬의 편집이다.
namespace rocks::editor {

using namespace ik_rig_lookup;

namespace {

constexpr usize ChainGoalNameBytes = 128;

// `{사슬}_Goal`이다.
Result<void> AppendChainGoalName(NamePool& names, Name chain, StringBuilderBase& out) noexcept {
    const auto text = names.Acquire(chain);
    return text ? out.TryAppendFormat("{}_Goal", text.Value().View())
                : Result<void>::Failure(text.Error());
}

} // namespace

Result<void> IkRigEdits::AddChains(Span<const IkRigChainRequest> chains,
                                   const IkRigGoalTargets& targets, Array<Name>& out,
                                   bool isMirror) noexcept {
    const StringView title = isMirror             ? "Mirror Retarget Chains"
                             : chains.Size() == 1 ? "Add Retarget Chain"
                                                  : "Add Retarget Chain(s)";
    const usize before = out.Size();
    auto done = Run(title, [&](IkRigRecord& record) noexcept -> Result<void> {
        NamePool& names = *record.Registry().Names();
        Array<ObjectHandle> solvers(record.Registry().ObjectAllocator());
        if (auto ready = PrepareTargets(record, targets, solvers); !ready) {
            return ready;
        }

        const StringView fields[] = {"chains"};
        for (const IkRigChainRequest& chain : chains) {
            Name made;
            auto added = record.EditRig(fields, [&](IkRig& rig) noexcept {
                IkRigChain value;
                value.startBone = chain.startBone;
                value.endBone = chain.endBone;
                // 묻는 사이 없어진 목표는 적지 않는다.
                value.goal = !chain.addsGoal && FindGoal(rig, chain.goal) != NoIkRigItem
                                 ? chain.goal
                                 : Name{};
                const auto name = AddIkRigChain(rig, chain.name, value, names);
                if (!name) {
                    return Result<bool>::Failure(name.Error());
                }

                made = name.Value();
                return Result<bool>::Success(true);
            });
            if (added) {
                added = out.TryPushBack(made);
            }

            if (!added) {
                return added;
            }

            if (!chain.addsGoal) {
                continue;
            }

            StringBuilder<ChainGoalNameBytes> text(record.Registry().ObjectAllocator());
            if (auto written = AppendChainGoalName(names, made, text); !written) {
                return written;
            }

            Array<ObjectHandle> alike(record.Registry().ObjectAllocator());
            if (!chain.goalLike.IsNone()) {
                if (auto found = FindSolversOf(record, chain.goalLike, alike); !found) {
                    return found;
                }
            }

            const auto goal = AddGoal(record, text.View(), chain.endBone,
                                      chain.goalLike.IsNone() ? solvers.View() : alike.View());
            if (!goal) {
                return Result<void>::Failure(goal.Error());
            }

            auto assigned = record.EditRig(fields, [&](IkRig& rig) noexcept {
                return ReplaceName(rig.chains[FindChain(rig, made)].goal, goal.Value());
            });
            if (!assigned) {
                return assigned;
            }
        }

        return Result<void>::Success();
    });
    if (!done) {
        (void)out.TryResize(before);
    }

    return done;
}

template <class Edit>
Result<void> IkRigEdits::EditChain(Name chain, StringView title, Edit&& edit) noexcept {
    return Run(title, [&](IkRigRecord& record) noexcept {
        const StringView fields[] = {"chains"};
        return record.EditRig(fields, [&](IkRig& rig) noexcept -> Result<bool> {
            const usize index = FindChain(rig, chain);
            return index != NoIkRigItem ? edit(rig, index)
                                        : Result<bool>::Failure(ErrorCode::NotFound);
        });
    });
}

Result<Name> IkRigEdits::RenameChain(Name chain, StringView name) noexcept {
    Name made = chain;
    const auto done = EditChain(
        chain, "Rename Retarget Chain", [&](IkRig& rig, usize index) noexcept -> Result<bool> {
            const auto chosen =
                ChooseIkRigChainName(rig, name, *args_.packages->Registry().Names(), index);
            if (!chosen) {
                return Result<bool>::Failure(chosen.Error());
            }

            made = chosen.Value();
            return Result<bool>::Success(RenameIkRigChain(rig, index, made));
        });
    return done ? Result<Name>::Success(made) : Result<Name>::Failure(done.Error());
}

Result<void> IkRigEdits::SetChainStartBone(Name chain, Name bone) noexcept {
    return EditChain(chain, "Set Retarget Chain Start Bone", [&](IkRig& rig, usize index) noexcept {
        return ReplaceName(rig.chains[index].startBone, bone);
    });
}

Result<void> IkRigEdits::SetChainEndBone(Name chain, Name bone) noexcept {
    return EditChain(chain, "Set Retarget Chain End Bone", [&](IkRig& rig, usize index) noexcept {
        return ReplaceName(rig.chains[index].endBone, bone);
    });
}

Result<void> IkRigEdits::SetChainGoal(Name chain, Name goal) noexcept {
    return EditChain(chain, "Set Retarget Chain Goal", [&](IkRig& rig, usize index) noexcept {
        return ReplaceName(rig.chains[index].goal, goal);
    });
}

Result<void> IkRigEdits::RemoveChains(Span<const Name> chains) noexcept {
    return Run("Remove Retarget Chain", [&](IkRigRecord& record) noexcept {
        const StringView fields[] = {"chains"};
        return record.EditRig(fields, [&](IkRig& rig) noexcept {
            return ForEveryName(chains, [&](Name chain) noexcept -> Result<bool> {
                const usize index = FindChain(rig, chain);
                if (index == NoIkRigItem) {
                    return Result<bool>::Success(false);
                }

                const auto removed = rig.chains.TryRemoveAt(index);
                return removed ? Result<bool>::Success(true)
                               : Result<bool>::Failure(removed.Error());
            });
        });
    });
}

Result<void> IkRigEdits::SortChains(const IkHierarchy& hierarchy) noexcept {
    return Run("Sort Retarget Chains", [&](IkRigRecord& record) noexcept {
        const StringView fields[] = {"chains"};
        return record.EditRig(fields, [&](IkRig& rig) noexcept {
            return SortIkRigChains(rig, hierarchy, *record.Registry().Names());
        });
    });
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
