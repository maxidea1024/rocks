#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigEdits.h"

#include "../EditorAnimationLog.h"
#include "IkRigLookup.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/IkRig.h>
#include <IkRigTools/IkRigEdit.h>
#include <IkRigTools/IkSolverLinkEditor.h>

// 목표와 본의 편집이다. 사슬은 IkRigChainEdits.cpp, 솔버와 자동 만들기는 IkRigSolverEdits.cpp다.
namespace rocks::editor {

using namespace ik_rig_lookup;

Result<void> IkRigEdits::RunBody(StringView title, const Body& body) noexcept {
    IkRigRecord record(args_);
    auto done = record.Begin(title);
    if (done) {
        done = body.Execute(record);
    }

    done = record.Finish(Move(done));
    if (!done) {
        Log::Warning(LogEditorAnimation, "{Action} failed: {Error}", title,
                     ErrorCodeName(done.Error()));
        (void)onFailed_.ExecuteIfBound(title, done.Error());
    }

    return done;
}

Result<Name> IkRigEdits::BoneOfGoal(Name goal) const noexcept {
    Name bone;
    const auto read = ReadObject<IkRig>(args_.packages->Registry(), args_.packages->Access(),
                                        args_.rig, [&](const IkRig& rig) noexcept {
                                            const usize index = FindGoal(rig, goal);
                                            if (index == NoIkRigItem) {
                                                return Result<void>::Failure(ErrorCode::NotFound);
                                            }

                                            bone = rig.goals[index].bone;
                                            return Result<void>::Success();
                                        });
    return read ? Result<Name>::Success(bone) : Result<Name>::Failure(read.Error());
}

Result<Array<ObjectHandle>> IkRigEdits::Solvers() const noexcept {
    Array<ObjectHandle> solvers(args_.packages->Registry().ObjectAllocator());
    const auto read = ReadObject<IkRig>(
        args_.packages->Registry(), args_.packages->Access(), args_.rig,
        [&](const IkRig& rig) noexcept { return solvers.TryAppend(rig.solvers.View()); });
    return read ? Result<Array<ObjectHandle>>::Success(Move(solvers))
                : Result<Array<ObjectHandle>>::Failure(read.Error());
}

Result<void> IkRigEdits::PrepareTargets(IkRigRecord& record, const IkRigGoalTargets& targets,
                                        Array<ObjectHandle>& out) noexcept {
    Result<void> ready = out.TryAppend(targets.solvers);
    if (!ready || targets.newSolver == TypeId{}) {
        return ready;
    }

    const auto added = record.AddSolver(targets.newSolver);
    return added ? out.TryPushBack(added.Value()) : Result<void>::Failure(added.Error());
}

Result<void> IkRigEdits::FindSolversOf(IkRigRecord& record, Name goal,
                                       Array<ObjectHandle>& out) const noexcept {
    const auto solvers = Solvers();
    if (!solvers) {
        return Result<void>::Failure(solvers.Error());
    }

    const ObjectAccessContext access = record.Access();
    for (const ObjectHandle solver : solvers.Value()) {
        // 목록의 빈 칸이다.
        if (solver.IsNull()) {
            continue;
        }

        IkSolverLinkEditor links(record.Registry(), access, solver);
        if (auto opened = links.Open(); !opened) {
            return opened;
        }

        const auto uses = links.UsesGoal(goal);
        if (!uses) {
            return Result<void>::Failure(uses.Error());
        }

        if (uses.Value() && links.Has(IkSolverLinkKind::Goals)) {
            if (auto added = out.TryPushBack(solver); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<Name> IkRigEdits::AddGoal(IkRigRecord& record, StringView name, Name bone,
                                 Span<const ObjectHandle> solvers) noexcept {
    NamePool& names = *record.Registry().Names();
    Name made;
    const StringView fields[] = {"goals"};
    auto done = record.EditRig(fields, [&](IkRig& rig) noexcept {
        const auto added = AddIkRigGoal(rig, name, bone, names);
        if (!added) {
            return Result<bool>::Failure(added.Error());
        }

        made = added.Value();
        return Result<bool>::Success(true);
    });
    for (const ObjectHandle solver : solvers) {
        if (done) {
            done = record.EditSolver(solver, [&](IkSolverLinkEditor& editor) noexcept {
                return editor.ConnectGoal(made, bone);
            });
        }
    }

    return done ? Result<Name>::Success(made) : Result<Name>::Failure(done.Error());
}

Result<void> IkRigEdits::AddGoals(Span<const IkRigGoalRequest> goals,
                                  const IkRigGoalTargets& targets, Array<Name>& out) noexcept {
    const usize before = out.Size();
    auto done = Run("Add New Goals", [&](IkRigRecord& record) noexcept -> Result<void> {
        Array<ObjectHandle> solvers(record.Registry().ObjectAllocator());
        if (auto ready = PrepareTargets(record, targets, solvers); !ready) {
            return ready;
        }

        for (const IkRigGoalRequest& goal : goals) {
            const auto made = AddGoal(record, goal.name, goal.bone, solvers.View());
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            if (auto kept = out.TryPushBack(made.Value()); !kept) {
                return kept;
            }

            if (goal.chain.IsNone()) {
                continue;
            }

            const StringView fields[] = {"chains"};
            auto assigned = record.EditRig(fields, [&](IkRig& rig) noexcept {
                // 묻는 사이 사슬이 없어졌으면 목표만 만든다.
                const usize index = FindChain(rig, goal.chain);
                if (index == NoIkRigItem) {
                    return Result<bool>::Success(false);
                }

                rig.chains[index].goal = made.Value();
                return Result<bool>::Success(true);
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

Result<Name> IkRigEdits::RenameGoal(Name goal, StringView name) noexcept {
    Name made = goal;
    auto done = Run("Rename Goal", [&](IkRigRecord& record) noexcept -> Result<void> {
        NamePool& names = *record.Registry().Names();
        bool isOwner = false;
        const StringView fields[] = {"goals", "chains"};
        auto renamed = record.EditRig(fields, [&](IkRig& rig) noexcept {
            const usize index = FindGoal(rig, goal);
            if (index == NoIkRigItem) {
                return Result<bool>::Failure(ErrorCode::NotFound);
            }

            const auto chosen = ChooseIkGoalName(rig, name, names, index);
            if (!chosen) {
                return Result<bool>::Failure(chosen.Error());
            }

            isOwner = OwnsIkGoalName(rig, index);
            made = chosen.Value();
            return Result<bool>::Success(RenameIkRigGoal(rig, index, made));
        });
        if (!renamed || !isOwner) {
            return renamed;
        }

        return EditEverySolver(record, args_, [&](IkSolverLinkEditor& editor) noexcept {
            return editor.RenameGoal(goal, made);
        });
    });
    return done ? Result<Name>::Success(made) : Result<Name>::Failure(done.Error());
}

Result<void> IkRigEdits::SetGoalBone(Name goal, Name bone) noexcept {
    return Run("Set Goal Bone", [&](IkRigRecord& record) noexcept -> Result<void> {
        const auto from = BoneOfGoal(goal);
        if (!from) {
            return Result<void>::Failure(from.Error());
        }

        const StringView fields[] = {"goals"};
        auto moved = record.EditRig(fields, [&](IkRig& rig) noexcept {
            return Result<bool>::Success(SetIkRigGoalBone(rig, FindGoal(rig, goal), bone));
        });
        if (!moved) {
            return moved;
        }

        return EditEverySolver(record, args_, [&](IkSolverLinkEditor& editor) noexcept {
            return editor.MoveGoal(goal, from.Value(), bone);
        });
    });
}

Result<void> IkRigEdits::ConnectGoals(Span<const Name> goals,
                                      Span<const ObjectHandle> solvers) noexcept {
    return Run("Connect Goals to Solver", [&](IkRigRecord& record) noexcept {
        auto done = Result<void>::Success();
        for (const Name goal : goals) {
            const auto bone = BoneOfGoal(goal);
            if (!bone) {
                return Result<void>::Failure(bone.Error());
            }

            for (const ObjectHandle solver : solvers) {
                if (done) {
                    done = record.EditSolver(solver, [&](IkSolverLinkEditor& editor) noexcept {
                        return editor.ConnectGoal(goal, bone.Value());
                    });
                }
            }
        }

        return done;
    });
}

Result<void> IkRigEdits::DisconnectGoals(Span<const Name> goals,
                                         Span<const ObjectHandle> solvers) noexcept {
    return Run("Disconnect Goals from Solver", [&](IkRigRecord& record) noexcept {
        auto done = Result<void>::Success();
        for (const Name goal : goals) {
            const auto bone = BoneOfGoal(goal);
            if (!bone) {
                return Result<void>::Failure(bone.Error());
            }

            for (const ObjectHandle solver : solvers) {
                if (done) {
                    done = record.EditSolver(solver, [&](IkSolverLinkEditor& editor) noexcept {
                        return editor.DisconnectGoal(goal, bone.Value());
                    });
                }
            }
        }

        return done;
    });
}

Result<void> IkRigEdits::WriteGoals(Span<const Name> goals, StringView title,
                                    const GoalWrite& write) noexcept {
    return Run(title, [&](IkRigRecord& record) noexcept {
        const StringView fields[] = {"goals"};
        return record.EditRig(fields, [&](IkRig& rig) noexcept {
            bool isChanged = false;
            for (const Name goal : goals) {
                const usize index = FindGoal(rig, goal);
                if (index == NoIkRigItem) {
                    continue;
                }

                const auto edited = write.Execute(rig.goals[index]);
                if (!edited) {
                    return Result<bool>::Failure(edited.Error());
                }

                isChanged = isChanged || edited.Value();
            }

            return Result<bool>::Success(isChanged);
        });
    });
}

Result<void> IkRigEdits::Remove(const IkRigRemoval& removal) noexcept {
    return Run(
        "Delete Selected IK Rig Elements", [&](IkRigRecord& record) noexcept -> Result<void> {
            auto done = Result<void>::Success();
            for (const IkRigSettingKey& key : removal.boneSettings) {
                if (done) {
                    done = record.EditSolver(key.solver, [&](IkSolverLinkEditor& editor) noexcept {
                        return editor.RemoveBone(key.name);
                    });
                }
            }

            for (const IkRigSettingKey& key : removal.goalSettings) {
                const auto bone = BoneOfGoal(key.name);
                // 목표가 없는 잇기도 풀 수 있다.
                const Name goalBone = bone ? bone.Value() : Name{};
                if (done) {
                    done = record.EditSolver(key.solver, [&](IkSolverLinkEditor& editor) noexcept {
                        return editor.DisconnectGoal(key.name, goalBone);
                    });
                }
            }

            for (const Name goal : removal.goals) {
                if (done) {
                    done = RemoveGoal(record, args_, goal);
                }
            }

            return done;
        });
}

Result<void> IkRigEdits::SetStartBone(Span<const ObjectHandle> solvers, Name bone) noexcept {
    return Run("Set Start Bone", [&](IkRigRecord& record) noexcept {
        return EditSolvers(record, solvers, [&](IkSolverLinkEditor& editor) noexcept {
            return editor.SetStartBone(bone);
        });
    });
}

Result<void> IkRigEdits::SetEndBone(Span<const ObjectHandle> solvers, Name bone) noexcept {
    return Run("Set End Bone", [&](IkRigRecord& record) noexcept {
        return EditSolvers(record, solvers, [&](IkSolverLinkEditor& editor) noexcept {
            return editor.SetEndBone(bone);
        });
    });
}

Result<void> IkRigEdits::AddBoneSettings(Span<const Name> bones,
                                         Span<const ObjectHandle> solvers) noexcept {
    return Run("Add Bone Setting", [&](IkRigRecord& record) noexcept {
        return EditSolvers(record, solvers, [&](IkSolverLinkEditor& editor) noexcept {
            return ForEveryName(bones, [&](Name bone) noexcept { return editor.AddBone(bone); });
        });
    });
}

Result<void> IkRigEdits::RemoveBoneSettings(Span<const Name> bones,
                                            Span<const ObjectHandle> solvers) noexcept {
    return Run("Remove Bone Settings", [&](IkRigRecord& record) noexcept {
        return EditSolvers(record, solvers, [&](IkSolverLinkEditor& editor) noexcept {
            return ForEveryName(bones, [&](Name bone) noexcept { return editor.RemoveBone(bone); });
        });
    });
}

Result<void> IkRigEdits::SetBonesExcluded(Span<const Name> bones, bool isExcluded) noexcept {
    return Run("Set Bone Excluded", [&](IkRigRecord& record) noexcept {
        const StringView fields[] = {"excludedBones"};
        return record.EditRig(fields, [&](IkRig& rig) noexcept {
            return ForEveryName(bones, [&](Name bone) noexcept {
                return SetIkRigBoneExcluded(rig, bone, isExcluded);
            });
        });
    });
}

Result<void> IkRigEdits::SetPelvisBone(Name bone) noexcept {
    return Run("Set Pelvis Bone", [&](IkRigRecord& record) noexcept {
        const StringView fields[] = {"pelvisBone"};
        return record.EditRig(
            fields, [&](IkRig& rig) noexcept { return ReplaceName(rig.pelvisBone, bone); });
    });
}

Result<void> IkRigEdits::SetRootBone(Name bone) noexcept {
    return Run("Set Root Bone", [&](IkRigRecord& record) noexcept {
        const StringView fields[] = {"rootBone"};
        return record.EditRig(fields,
                              [&](IkRig& rig) noexcept { return ReplaceName(rig.rootBone, bone); });
    });
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
