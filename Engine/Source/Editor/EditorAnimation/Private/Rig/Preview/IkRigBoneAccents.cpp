#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigBoneAccents.h"

#include "../../EditorAnimationLog.h"
#include "../IkRigLookup.h"
#include "../IkRigMesh.h"
#include "../IkRigSelection.h"
#include "../IkRigState.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Color.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <IkRig/IkHierarchy.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/IkRig.h>
#include <IkRig/IkRigChain.h>
#include <IkRig/IkRigGoal.h>
#include <IkRig/IkRigTemplate.h>
#include <IkRigTools/IkSolverLinkEditor.h>
#include <SkeletonView/SkeletonDraw.h>

namespace rocks::editor {

namespace ik_rig_bone_accents {

// UE의 FLinearColor::Blue와 Red다.
constexpr LinearColor HighlightColor{0.0f, 0.0f, 1.0f, 1.0f};
constexpr LinearColor ErrorColor{1.0f, 0.0f, 0.0f, 1.0f};

void Paint(Array<uint32>& bones, int32 bone, uint32 color) noexcept {
    if (bone >= 0) {
        bones[static_cast<usize>(bone)] = color;
    }
}

// UE UIKRigController::ValidateChain의 규칙이다. 끝 본이 메시에 없는 사슬은 시작 본 하나다.
Result<void> PaintChain(const IkHierarchy& hierarchy, const IkRigChain& chain, Allocator& allocator,
                        Array<uint32>& bones) noexcept {
    const uint32 highlight = SkeletonAccentColor(HighlightColor);
    const uint32 error = SkeletonAccentColor(ErrorColor);
    const int32 start = hierarchy.FindBone(chain.startBone);
    const int32 end = hierarchy.FindBone(chain.endBone);
    if (start < 0 || end < 0) {
        Paint(bones, start, highlight);
        Paint(bones, end, error);
        return Result<void>::Success();
    }

    const uint32 first = static_cast<uint32>(start);
    const uint32 last = static_cast<uint32>(end);
    if (!hierarchy.IsAncestorOrSelf(first, last)) {
        Paint(bones, start, error);
        Paint(bones, end, error);
        return Result<void>::Success();
    }

    Array<uint32> path(allocator);
    if (auto gathered = hierarchy.GatherPath(first, last, path); !gathered) {
        return gathered;
    }

    for (const uint32 bone : path) {
        bones[bone] = highlight;
    }

    return Result<void>::Success();
}

} // namespace ik_rig_bone_accents

void IkRigBoneAccents::Clear() noexcept {
    colors_.Clear();
    rig_ = 0;
    selection_ = 0;
    pose_ = {};
}

Span<const uint32> IkRigBoneAccents::Find(const IkRigState& state,
                                          const SkeletonPose& pose) noexcept {
    const uint64 selection = state.Selection().Revision();
    if (rig_ == state.Revision() && selection_ == selection && pose_ == pose.Key()) {
        return colors_.View();
    }

    rig_ = state.Revision();
    selection_ = selection;
    pose_ = pose.Key();
    if (auto read = Read(state, pose); !read) {
        colors_.Clear();
        Log::Warning(
            LogEditorAnimation,
            "The bones of the selected solver or chains could not be highlighted ({Error})",
            ErrorCodeName(read.Error()));
    }

    return colors_.View();
}

Result<void> IkRigBoneAccents::Read(const IkRigState& state, const SkeletonPose& pose) noexcept {
    colors_.Clear();
    const IkRigFocus focus = state.Selection().Focus();
    const bool isSolver = focus == IkRigFocus::Solvers && !state.Selection().Solvers().IsEmpty();
    const bool isChain = focus == IkRigFocus::Chains && !state.Selection().Chains().IsEmpty();
    if (!state.Mesh() || (!isSolver && !isChain)) {
        return Result<void>::Success();
    }

    const IkHierarchy& hierarchy = state.Mesh()->Hierarchy();
    Array<uint32> bones(allocator_);
    Result<void> done = bones.TryResize(hierarchy.BoneCount());
    done = done ? (isSolver ? ReadSolver(state, bones) : ReadChains(state, bones)) : Move(done);
    done = done ? colors_.TryResize(pose.Joints().Size()) : Move(done);
    if (!done) {
        return done;
    }

    for (uint32 bone = 0; bone < hierarchy.BoneCount(); ++bone) {
        if (bones[bone] == 0) {
            continue;
        }

        const SkeletonItemKind kind =
            hierarchy.IsVirtual(bone) ? SkeletonItemKind::VirtualBone : SkeletonItemKind::Bone;
        const uint32 joint = pose.Find({.kind = kind, .name = hierarchy.BoneName(bone)});
        if (joint != NoSkeletonJoint) {
            colors_[joint] = bones[bone];
        }
    }

    return Result<void>::Success();
}

Result<void> IkRigBoneAccents::ReadSolver(const IkRigState& state,
                                          Array<uint32>& bones) const noexcept {
    EditorPackageSet& packages = *state.Args().packages;
    IkSolverLinkEditor links(packages.Registry(), packages.Access(),
                             state.Selection().Solvers()[0]);
    Array<bool> affected(allocator_);
    Result<void> done = links.Open();
    done = done ? links.MarkAffectedBones(state.Mesh()->Hierarchy(), state.Template()->Goals(),
                                          affected)
                : Move(done);
    for (usize bone = 0; done && bone < affected.Size(); ++bone) {
        bones[bone] =
            affected[bone] ? SkeletonAccentColor(ik_rig_bone_accents::HighlightColor) : 0u;
    }

    return done;
}

Result<void> IkRigBoneAccents::ReadChains(const IkRigState& state,
                                          Array<uint32>& bones) const noexcept {
    // 본이 빈 사슬도 칠하므로 실행 사본이 아니라 에셋을 본다.
    EditorPackageSet& packages = *state.Args().packages;
    return ReadObject<IkRig>(
        packages.Registry(), packages.Access(), state.Args().rig,
        [&](const IkRig& rig) noexcept -> Result<void> {
            for (const Name name : state.Selection().Chains()) {
                const usize index = ik_rig_lookup::FindChain(rig, name);
                if (index == NoIkRigItem) {
                    continue;
                }

                if (auto painted = ik_rig_bone_accents::PaintChain(
                        state.Mesh()->Hierarchy(), rig.chains[index], allocator_, bones);
                    !painted) {
                    return painted;
                }
            }

            return Result<void>::Success();
        });
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
