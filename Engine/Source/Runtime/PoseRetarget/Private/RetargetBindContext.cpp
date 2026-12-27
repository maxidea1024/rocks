#include <Core/Move.h>
#include <PoseRetarget/RetargetBindContext.h>
#include <PoseRetarget/RetargetBinding.h>

namespace rocks {

namespace {

// rig를 mesh에 연결한 것이 rigs에 있으면 그것이고, 없으면 nullptr이다.
const SharedPtr<const IkRigBinding>* FindIkRig(Span<const SharedPtr<const IkRigBinding>> rigs,
                                               const IkRigTemplate& rig,
                                               const IkHierarchyInput& mesh) noexcept {
    for (const SharedPtr<const IkRigBinding>& bound : rigs) {
        if (&bound->Template() == &rig && bound->Hierarchy().Matches(mesh)) {
            return &bound;
        }
    }

    return nullptr;
}

} // namespace

const char* DescribeRetargetBindIssue(RetargetBindIssue::Kind kind) noexcept {
    switch (kind) {
    case RetargetBindIssue::Kind::MissingBone:
        return "the bone is not in the mesh";
    case RetargetBindIssue::Kind::NotAnAncestor:
        return "the start bone of the chain is not an ancestor of its end bone";
    case RetargetBindIssue::Kind::VirtualBone:
        return "a virtual bone cannot be moved";
    case RetargetBindIssue::Kind::MissingChain:
        return "the chain is not in the rig";
    case RetargetBindIssue::Kind::SharedBone:
        return "the bone is in two chains, and the later one wins";
    case RetargetBindIssue::Kind::NoChains:
        return "no chain of the target is mapped to a chain of the source";
    case RetargetBindIssue::Kind::PelvisOnFloor:
        return "the pelvis of the retarget pose is on the floor, so its motion is not scaled";
    case RetargetBindIssue::Kind::InvalidSetting:
        return "a value is not finite or cannot be used";
    case RetargetBindIssue::Kind::MissingGoal:
        return "the goal of the chain is not in the IK rig, or its bone is not in the mesh";
    case RetargetBindIssue::Kind::GoalNotOnChainEnd:
        return "the goal is not on the end bone of the chain";
    case RetargetBindIssue::Kind::ShortChain:
        return "the chain has one bone or no length, so its goal stays on the bone";
    case RetargetBindIssue::Kind::ChainWithoutGoal:
        return "the chain has no IK goal or no source chain, so its settings are not used";
    case RetargetBindIssue::Kind::HandWithoutGoal:
        return "no IK goal is on the hand bone";
    case RetargetBindIssue::Kind::ToeWithoutChain:
        return "the chain of the toe is not in the chains of the floor step, so it is off";
    case RetargetBindIssue::Kind::UnmappedChain:
        return "the chain is not in the rig or the mesh, or has no source chain";
    case RetargetBindIssue::Kind::ChainTooShort:
        return "the chain has one bone or no length, so the step cannot use it";
    case RetargetBindIssue::Kind::NoSharedBones:
        return "no bone to copy has the same name in both meshes";
    case RetargetBindIssue::Kind::NoGoals:
        return "the mesh has no bone for any goal of the IK rig";
    case RetargetBindIssue::Kind::IkRig:
        return "the IK rig cannot use a goal or a solver in this mesh";
    }

    return "";
}

Result<SharedPtr<const IkRigBinding>>
RetargetBindContext::ShareIkRig(const SharedPtr<const IkRigTemplate>& rig) noexcept {
    using Made = Result<SharedPtr<const IkRigBinding>>;
    if (const auto* const found = FindIkRig(ikRigs_.View(), *rig, targetMesh_); found != nullptr) {
        return Made::Success(SharedPtr<const IkRigBinding>(*found));
    }

    const SharedPtr<const IkRigBinding>* shared = nullptr;
    for (const SharedPtr<const RetargetBinding>& sibling : siblings_) {
        shared = shared != nullptr ? shared : FindIkRig(sibling->IkRigs(), *rig, targetMesh_);
    }

    auto bound = shared != nullptr ? Made::Success(SharedPtr<const IkRigBinding>(*shared))
                                   : BindIkRig(SharedPtr<const IkRigTemplate>(rig), targetMesh_,
                                               ikRigs_.GetAllocator());
    if (!bound) {
        return bound;
    }

    if (auto added = ikRigs_.TryPushBack(bound.Value()); !added) {
        return Made::Failure(added.Error());
    }

    return bound;
}

void RetargetBindContext::Report(RetargetBindIssue::Kind kind, Name name,
                                 RetargetSide side) noexcept {
    RetargetBindIssue issue;
    issue.kind = kind;
    issue.side = side;
    issue.name = name;
    Report(issue);
}

void RetargetBindContext::Report(RetargetBindIssue issue) noexcept {
    issue.step = step_;
    if (auto added = issues_.TryPushBack(issue); !added) {
        isOutOfMemory_ = true;
    }
}

void RetargetBindContext::MarkResting(usize first) noexcept {
    for (RetargetBindIssue& issue : issues_.View().Mid(firstIssue_ + first)) {
        issue.isResting = true;
    }
}

int32 RetargetBindContext::FindBone(Name name, RetargetSide side) noexcept {
    const IkHierarchy& hierarchy = (side == RetargetSide::Source ? source_ : target_).Hierarchy();
    const int32 bone = hierarchy.FindBone(name);
    if (bone < 0) {
        Report(RetargetBindIssue::Kind::MissingBone, name, side);
        return -1;
    }

    if (side == RetargetSide::Target && hierarchy.IsVirtual(static_cast<uint32>(bone))) {
        Report(RetargetBindIssue::Kind::VirtualBone, name, side);
        return -1;
    }

    return bone;
}

} // namespace rocks
