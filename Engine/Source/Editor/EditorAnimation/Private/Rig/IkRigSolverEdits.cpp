#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigEdits.h"
#include "IkRigLookup.h"

#include <IkRig/FullBodyIkSolverDefinition.generated.h>
#include <IkRig/FullBodyIkSolverDefinition.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/IkSolverDefinition.generated.h>
#include <IkRigTools/IkRigAutoSetup.h>
#include <IkRigTools/IkSolverLinkEditor.h>
#include <IkRigTools/RigTemplateMatch.h>

// 솔버 목록과 자동 만들기의 편집이다.
namespace rocks::editor {

using namespace ik_rig_lookup;

Result<ObjectHandle> IkRigEdits::AddSolver(TypeId type) noexcept {
    ObjectHandle made;
    const auto done = Run("Add Solver", [&](IkRigRecord& record) noexcept {
        const auto added = record.AddSolver(type);
        made = added ? added.Value() : ObjectHandle{};
        return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    });
    return done ? Result<ObjectHandle>::Success(made) : Result<ObjectHandle>::Failure(done.Error());
}

Result<void> IkRigEdits::RemoveSolvers(Span<const ObjectHandle> solvers) noexcept {
    return Run("Remove Solver", [&](IkRigRecord& record) noexcept -> Result<void> {
        const auto listed = Solvers();
        if (!listed) {
            return Result<void>::Failure(listed.Error());
        }

        Array<uint32> indices(record.Registry().ObjectAllocator());
        for (usize index = 0; index < listed.Value().Size(); ++index) {
            for (const ObjectHandle solver : solvers) {
                if (listed.Value()[index] != solver) {
                    continue;
                }

                if (auto added = indices.TryPushBack(static_cast<uint32>(index)); !added) {
                    return added;
                }

                break;
            }
        }

        return indices.IsEmpty() ? Result<void>::Failure(ErrorCode::NotFound)
                                 : record.RemoveSolvers(indices.View());
    });
}

Result<void> IkRigEdits::MoveSolver(ObjectHandle solver, uint32 index) noexcept {
    return Run("Reorder Solvers", [&](IkRigRecord& record) noexcept {
        const StringView fields[] = {"solvers"};
        return record.EditRig(fields, [&](IkRig& rig) noexcept -> Result<bool> {
            usize from = rig.solvers.Size();
            for (usize at = 0; at < rig.solvers.Size(); ++at) {
                if (rig.solvers.View()[at] == solver) {
                    from = at;
                    break;
                }
            }

            if (from == rig.solvers.Size() || index >= rig.solvers.Size()) {
                return Result<bool>::Failure(ErrorCode::NotFound);
            }

            if (from == index) {
                return Result<bool>::Success(false);
            }

            // 먼저 넣어 목록이 잠시도 객체를 놓지 않게 한다.
            const usize insertAt = index > from ? index + 1 : index;
            auto moved = record.Registry().InsertReferenceAt(record.Access(), args_.rig,
                                                             rig.solvers, insertAt, solver);
            if (moved) {
                moved = record.Registry().RemoveReferenceAt(record.Access(), args_.rig, rig.solvers,
                                                            index > from ? from : from + 1);
            }

            return moved ? Result<bool>::Success(true) : Result<bool>::Failure(moved.Error());
        });
    });
}

Result<void> IkRigEdits::SetSolverEnabled(ObjectHandle solver, bool isEnabled) noexcept {
    return Run("Enable/Disable Solver", [&](IkRigRecord& record) noexcept {
        return record.EditObject<IkSolverDefinition>(
            solver, "isEnabled", [&](IkSolverDefinition& definition) noexcept {
                const bool isChanged = definition.isEnabled != isEnabled;
                definition.isEnabled = isEnabled;
                return Result<bool>::Success(isChanged);
            });
    });
}

Result<void> IkRigEdits::SetPreviewMesh(AssetId mesh) noexcept {
    return Run("Set Skeletal Mesh", [&](IkRigRecord& record) noexcept {
        const StringView fields[] = {"previewMesh"};
        return record.EditRig(fields, [&](IkRig& rig) noexcept -> Result<bool> {
            if (rig.previewMesh.asset == mesh) {
                return Result<bool>::Success(false);
            }

            const auto assigned = rig.previewMesh.TryAssign(mesh, {});
            return assigned ? Result<bool>::Success(true) : Result<bool>::Failure(assigned.Error());
        });
    });
}

Result<void> IkRigEdits::ResetGoalOffsets() noexcept {
    return Run("Reset All Goal Transforms", [&](IkRigRecord& record) noexcept {
        const StringView fields[] = {"goals"};
        return record.EditRig(fields, [&](IkRig& rig) noexcept {
            bool isChanged = false;
            for (IkRigGoal& goal : rig.goals) {
                IkRigGoalPreview& preview = goal.preview;
                isChanged = isChanged || preview.positionOffset != Vec3d::Zero() ||
                            preview.rotationOffset != Quatd::Identity();
                preview.positionOffset = Vec3d::Zero();
                preview.rotationOffset = Quatd::Identity();
            }

            return Result<bool>::Success(isChanged);
        });
    });
}

Result<void> IkRigEdits::ApplyAutoChains(const RigTemplateMatch& match) noexcept {
    return Run("Apply Auto Characterization", [&](IkRigRecord& record) noexcept {
        const StringView fields[] = {"chains", "pelvisBone", "rootBone"};
        return record.EditRig(fields, [&](IkRig& rig) noexcept {
            const auto applied = ApplyRigTemplateChains(rig, match);
            return applied ? Result<bool>::Success(true) : Result<bool>::Failure(applied.Error());
        });
    });
}

Result<ObjectHandle> IkRigEdits::FindOrAddFullBody(IkRigRecord& record, Name pelvis) noexcept {
    using Found = Result<ObjectHandle>;
    Array<ObjectHandle> solvers(record.Registry().ObjectAllocator());
    if (auto read = ReadSolvers(record, args_, solvers); !read) {
        return Found::Failure(read.Error());
    }

    for (const ObjectHandle solver : solvers) {
        auto type = record.Registry().AcquireType(record.Access(), solver);
        if (!type || !type.Value().IsNativeA(NativeTypeKey<FullBodyIkSolverDefinition>()) ||
            pelvis.IsNone()) {
            continue;
        }

        const ObjectAccessContext access = record.Access();
        IkSolverLinkEditor editor(record.Registry(), access, solver);
        if (auto opened = editor.Open(); !opened) {
            return Found::Failure(opened.Error());
        }

        const auto start = editor.StartBone();
        if (!start) {
            return Found::Failure(start.Error());
        }

        if (start.Value() == pelvis) {
            return Found::Success(solver);
        }
    }

    return record.AddSolver(ObjectTypeIdOf<FullBodyIkSolverDefinition>());
}

Result<void> IkRigEdits::ApplyAutoIk(const RigTemplateMatch& match,
                                     IkRigAutoIkResult& out) noexcept {
    return Run("Auto Setup FBIK", [&](IkRigRecord& record) noexcept -> Result<void> {
        Array<Name> goals(record.Registry().ObjectAllocator());
        const StringView fields[] = {"goals", "chains", "excludedBones"};
        auto added = record.EditRig(fields, [&](IkRig& rig) noexcept {
            const auto made =
                AddRigTemplateGoals(rig, match, *record.Registry().Names(), goals, out.looseChains);
            return made ? Result<bool>::Success(true) : Result<bool>::Failure(made.Error());
        });
        if (!added) {
            return added;
        }

        const auto solver = FindOrAddFullBody(record, match.pelvisBone);
        if (!solver) {
            return Result<void>::Failure(solver.Error());
        }

        return record.EditObject<FullBodyIkSolverDefinition>(
            solver.Value(), "settings",
            [&](FullBodyIkSolverDefinition& definition) noexcept -> Result<bool> {
                const auto applied =
                    ApplyRigTemplateSolver(definition.settings, match, goals.View());
                if (!applied) {
                    return Result<bool>::Failure(applied.Error());
                }

                out.hasStartBone = applied.Value();
                return Result<bool>::Success(true);
            });
    });
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
