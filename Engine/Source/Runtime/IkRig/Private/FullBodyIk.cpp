#include "FullBodyIkModel.h"
#include "FullBodyIkPose.h"
#include "IkSettingValues.h"
#include "IkStorableValue.h"

#include <Core/Assert.h>
#include <IkRig/FullBodyIk.h>

namespace rocks {

namespace {

// SolveFullBodyIk가 workspace를 나눠 쓰는 배열이다.
struct FullBodyIkArrays {
    Span<int32> parents;
    Span<FullBodyIkJoint> joints;
    Span<uint32> order;
    Span<int32> bodyOf;
    Span<FullBodyIkTarget> targets;
    FullBodyIkState state;
};

// 배열을 memory에 차례로 놓고 쓴 크기를 준다. memory가 nullptr이면 크기만 잰다.
usize PlaceArrays(uint8* memory, usize nodeCount, usize goalCount,
                  FullBodyIkArrays& arrays) noexcept {
    usize used = 0;
    const auto place = [&]<typename T>(Span<T>& out, usize count) noexcept {
        static_assert(alignof(T) <= FullBodyIkWorkspaceAlignment);
        used = (used + alignof(T) - 1) / alignof(T) * alignof(T);
        if (memory != nullptr) {
            out = Span<T>(static_cast<T*>(static_cast<void*>(memory + used)), count);
        }

        used += count * sizeof(T);
    };
    place(arrays.parents, nodeCount);
    place(arrays.joints, nodeCount);
    place(arrays.order, nodeCount);
    place(arrays.bodyOf, nodeCount);
    place(arrays.targets, goalCount);
    place(arrays.state.bodies, nodeCount);
    place(arrays.state.pins, goalCount);
    place(arrays.state.points, goalCount);
    place(arrays.state.movedPoints, goalCount);
    place(arrays.state.positions, nodeCount);
    place(arrays.state.rotations, nodeCount);
    place(arrays.state.isMoved, nodeCount);
    return used;
}

bool IsStorable(const Vec3d& position, const Quatd& rotation) noexcept {
    return ik_detail::IsStorableIkVector(position) && rotation.IsFinite();
}

bool IsUsable(const FullBodyIkTuning& tuning, Span<const FullBodyIkNode> nodes,
              Span<const FullBodyIkPull> goals) noexcept {
    if (!ik_detail::IsFiniteSetting(tuning)) {
        return false;
    }

    for (const FullBodyIkNode& node : nodes) {
        if (!IsStorable(node.position, node.rotation) ||
            !ik_detail::IsFiniteSetting(node.settings)) {
            return false;
        }
    }

    for (const FullBodyIkPull& goal : goals) {
        if (!IsStorable(goal.position, goal.rotation) ||
            !ik_detail::IsFiniteSetting(goal.settings)) {
            return false;
        }
    }

    return true;
}

} // namespace

usize FullBodyIkWorkspaceBytes(usize nodeCount, usize goalCount) noexcept {
    FullBodyIkArrays arrays;
    return PlaceArrays(nullptr, nodeCount, goalCount, arrays);
}

IkSolveOutcome SolveFullBodyIk(const FullBodyIkTuning& tuning, Span<FullBodyIkNode> nodes,
                               Span<const FullBodyIkPull> goals, Span<uint8> workspace) noexcept {
    if (goals.IsEmpty()) {
        return IkSolveOutcome::Unchanged;
    }

    ROCKS_ASSERT(!nodes.IsEmpty() &&
                 reinterpret_cast<usize>(workspace.Data()) % FullBodyIkWorkspaceAlignment == 0 &&
                 workspace.Size() >= FullBodyIkWorkspaceBytes(nodes.Size(), goals.Size()));
    if (!IsUsable(tuning, nodes, goals)) {
        return IkSolveOutcome::Rejected;
    }

    FullBodyIkArrays arrays;
    (void)PlaceArrays(workspace.Data(), nodes.Size(), goals.Size(), arrays);
    FullBodyIkState& state = arrays.state;
    for (usize node = 0; node < nodes.Size(); ++node) {
        arrays.parents[node] = nodes[node].parent;
        state.positions[node] = nodes[node].position;
        state.rotations[node] = nodes[node].rotation;
    }

    for (usize index = 0; index < goals.Size(); ++index) {
        FullBodyIkTarget target;
        target.node = goals[index].node;
        ReadTargetSettings(goals[index].settings, target);
        arrays.targets[index] = target;
        FullBodyIkPin pin;
        pin.isActive = true;
        pin.target = goals[index].position;
        pin.targetRotation = goals[index].rotation;
        state.pins[index] = pin;
    }

    const usize bodyCount = BuildFullBodyModel(arrays.parents, arrays.targets, arrays.joints,
                                               arrays.order, arrays.bodyOf);
    const Span<FullBodyIkJoint> joints = arrays.joints.Left(bodyCount);
    for (FullBodyIkJoint& joint : joints) {
        ReadJointSettings(nodes[joint.node].settings, joint);
    }

    state.bodies = state.bodies.Left(bodyCount);
    const FullBodyIkModel model{joints, arrays.order.Left(bodyCount - 1), arrays.targets,
                                arrays.bodyOf};
    if (!SolveFullBodyPose(ClampTuning(tuning), model, state)) {
        return IkSolveOutcome::Unchanged;
    }

    for (usize node = 0; node < nodes.Size(); ++node) {
        if (state.isMoved[node] && !IsStorable(state.positions[node], state.rotations[node])) {
            return IkSolveOutcome::Rejected;
        }
    }

    for (usize node = 0; node < nodes.Size(); ++node) {
        if (state.isMoved[node]) {
            nodes[node].position = state.positions[node];
            nodes[node].rotation = state.rotations[node];
        }
    }

    return IkSolveOutcome::Changed;
}

} // namespace rocks
