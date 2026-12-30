#include "BuiltInRigNodes.h"
#include "FullBodyRigSettings.h"
#include "RigBoneTree.h"
#include "RigChain.h"
#include "RigElementAccess.h"
#include "RigNodeTable.h"
#include "RigScratch.h"

#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigFullBodyIkProperties.generated.h>
#include <Core/Math/MathUtility.h>
#include <IkRig/FullBodyIk.h>

// 몸 전체를 여러 목표로 끄는 노드다(Docs/Design/ControlRig 13.8절).
namespace rocks::rig_nodes {

namespace full_body_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr RigNodePin BodyPins[] = {
    RigExecuteInputPin(),
    RigInputPin("Root", Type::Element),
    RigArrayPin(RigInputPin("Items", Type::Element)),
    RigArrayPin(RigInputPin("Targets", Type::Transform)),
    Labeled(RigArrayPin(RigInputPin("PositionWeights", Type::Float)), "Position Weights"),
    Labeled(RigArrayPin(RigInputPin("RotationWeights", Type::Float)), "Rotation Weights"),
    RigInputPin("Weight", Type::Float, 1.0),
    Labeled(RigInputPin("MoveChildren", Type::Bool, true), "Move Children"),
    RigExecuteOutputPin(),
};

struct alignas(FullBodyIkWorkspaceAlignment) WorkspaceBlock {
    uint8 bytes[FullBodyIkWorkspaceAlignment];
};

// 목표 하나다. 쓸 수 없는 것은 element가 NoElement다.
struct BodyGoal {
    uint32 element = RigHierarchy::NoElement;
    Transform3d target;
    double positionWeight = 1.0;
    double rotationWeight = 1.0;
};

struct BodyScratch {
    RigBoneTree tree;
    RigChain chain;
    Span<BodyGoal> goals;
    Span<FullBodyIkNode> nodes;
    Span<FullBodyIkPull> pulls;
    Span<WorkspaceBlock> workspace;
};

bool IsPlacedBone(const RigHierarchy& hierarchy, uint32 element) noexcept {
    return element != RigHierarchy::NoElement && hierarchy.Kind(element) == RigElementKind::Bone;
}

// 본의 번호다. 없거나 본이 아니면 알리고 NoElement다.
uint32 FindBone(RigNodeContext& context, const RigElementRef& element) noexcept {
    const uint32 found = context.FindElement(element);
    if (found != RigHierarchy::NoElement && !IsPlacedBone(context.Hierarchy(), found)) {
        context.Fail(RigNodeError::WrongElementKind, element.key);
        return RigHierarchy::NoElement;
    }

    return found;
}

// 설정에 적은 본의 번호다. 이 계층에 없으면 알린다.
uint32 FindSettingBone(RigNodeContext& context, Name name) noexcept {
    RigElementRef element;
    element.key = RigElementKey{RigElementKind::Bone, name};
    return context.FindElement(element);
}

// 목표들이 만들 수 있는 노드의 수의 상한이다. 아직 아무것도 알리지 않는다.
usize MostNodes(const RigNodeContext& context, Span<const RigElementRef> items) noexcept {
    const RigHierarchy& hierarchy = context.Hierarchy();
    const usize elementCount = hierarchy.ElementCount();
    usize count = 1;
    for (const RigElementRef& item : items) {
        for (uint32 element = context.TryFindElement(item);
             element != RigHierarchy::NoElement && count < elementCount;
             element = hierarchy.FirstParent(element)) {
            ++count;
        }
    }

    return math::Min(count, elementCount);
}

bool IsBelow(const RigHierarchy& hierarchy, uint32 element, uint32 root) noexcept {
    while (element != RigHierarchy::NoElement && element != root) {
        element = hierarchy.FirstParent(element);
    }

    return element == root;
}

// 목표의 정도다. 배열이 비어 있으면 1이다. 거짓이면 NotFinite를 알렸다.
bool ReadGoalWeight(RigNodeContext& context, Span<const double> weights, usize index,
                    const RigElementKey& key, double& out) noexcept {
    if (weights.IsEmpty()) {
        return true;
    }

    if (!math::IsFinite(weights[index])) {
        context.Fail(RigNodeError::NotFinite, key);
        return false;
    }

    out = math::Clamp(weights[index], 0.0, 1.0);
    return true;
}

// 목표를 읽는다. 틀린 것은 알리고 뺀다. 같은 본이 앞에도 있으면 앞의 것을 뺀다.
void ReadGoals(RigNodeContext& context, Inputs inputs, uint32 root, Span<BodyGoal> goals) noexcept {
    const Span<const RigElementRef> items = inputs[1].Values<RigElementRef>();
    const Span<const Transform3d> targets = inputs[2].Values<Transform3d>();
    const RigHierarchy& hierarchy = context.Hierarchy();
    for (usize index = 0; index < items.Size(); ++index) {
        const RigElementKey& key = items[index].key;
        BodyGoal goal;
        goal.target = targets[index];
        const uint32 element = FindBone(context, items[index]);
        if (element != RigHierarchy::NoElement && !IsBelow(hierarchy, element, root)) {
            context.Fail(RigNodeError::InvalidValue, key);
        } else if (element != RigHierarchy::NoElement &&
                   NormalizeTarget(context, key, goal.target) &&
                   ReadGoalWeight(context, inputs[3].Values<double>(), index, key,
                                  goal.positionWeight) &&
                   ReadGoalWeight(context, inputs[4].Values<double>(), index, key,
                                  goal.rotationWeight)) {
            goal.element = element;
            for (BodyGoal& before : goals.Left(index)) {
                if (before.element == element) {
                    before.element = RigHierarchy::NoElement;
                }
            }
        }

        goals[index] = goal;
    }
}

// 노드를 모은다. 거짓이면 풀 것이 없다.
bool BuildTree(RigNodeContext& context, const FullBodyRigSettings& settings, uint32 root,
               BodyScratch& body) noexcept {
    const RigHierarchy& hierarchy = context.Hierarchy();
    RigBoneTree& tree = body.tree;
    for (uint32 element = 0; element < hierarchy.ElementCount(); ++element) {
        tree.isSkipped[element] = hierarchy.Kind(element) != RigElementKind::Bone;
    }

    for (const Name name : settings.excluded) {
        const uint32 element = FindSettingBone(context, name);
        if (element == root) {
            context.Fail(RigNodeError::InvalidValue, hierarchy.Key(root));
        } else if (element != RigHierarchy::NoElement) {
            tree.isSkipped[element] = true;
        }
    }

    tree.Begin(root);
    bool hasGoal = false;
    for (const BodyGoal& goal : body.goals) {
        if (goal.element != RigHierarchy::NoElement) {
            tree.AddPath(hierarchy, goal.element);
            hasGoal = true;
        }
    }

    tree.Order();
    return hasGoal;
}

// 노드에 지금 자세와 본의 설정을 넣는다.
void FillNodes(RigNodeContext& context, const FullBodyRigSettings& settings,
               BodyScratch& body) noexcept {
    for (usize node = 0; node < body.nodes.Size(); ++node) {
        FullBodyIkNode filled;
        filled.parent = node == 0 ? -1 : static_cast<int32>(body.chain.parents[node]);
        filled.position = body.chain.before[node].translation;
        filled.rotation = body.chain.before[node].rotation;
        body.nodes[node] = filled;
    }

    for (const FullBodyIkBone& setting : settings.bones) {
        const uint32 element = FindSettingBone(context, setting.bone);
        if (element != RigHierarchy::NoElement &&
            body.tree.nodeOf[element] != RigBoneTree::NoNode) {
            body.nodes[body.tree.nodeOf[element]].settings = setting;
        }
    }
}

// 목표를 풀이의 것으로 바꾸고 그 수를 준다.
usize FillPulls(RigNodeContext& context, const FullBodyRigSettings& settings,
                BodyScratch& body) noexcept {
    usize count = 0;
    for (const BodyGoal& goal : body.goals) {
        if (goal.element == RigHierarchy::NoElement) {
            continue;
        }

        FullBodyIkPull pull;
        pull.node = body.tree.nodeOf[goal.element];
        const Transform3d& before = body.chain.before[pull.node];
        pull.position = BlendTransforms(before, goal.target, goal.positionWeight).translation;
        pull.rotation = BlendTransforms(before, goal.target, goal.rotationWeight).rotation;
        body.pulls[count++] = pull;
    }

    for (const FullBodyIkGoal& setting : settings.goals) {
        const uint32 element = FindSettingBone(context, setting.goal);
        for (FullBodyIkPull& pull : body.pulls.Left(count)) {
            if (element == body.chain.elements[pull.node]) {
                pull.settings = setting;
            }
        }
    }

    return count;
}

// 되풀이하는 만큼을 명령으로 센다.
bool SpendSolve(RigNodeContext& context, const FullBodyIkTuning& tuning, usize count) noexcept {
    constexpr int32 Most = FullBodyIkTuning::MaxIterations;
    const int32 iterations =
        math::Clamp(tuning.iterations, 0, Most) + math::Clamp(tuning.subIterations, 0, Most);
    return context.Spend((static_cast<uint64>(iterations) + 1) * count);
}

void ExecuteFullBody(RigExecutionContext& context, const void* state, Inputs inputs,
                     Outputs) noexcept {
    const FullBodyRigSettings& settings = *static_cast<const FullBodyRigSettings*>(state);
    const Span<const RigElementRef> items = inputs[1].Values<RigElementRef>();
    const auto isWeightCount = [&](const RigValueView& weights) noexcept {
        const usize count = weights.Values<double>().Size();
        return count == 0 || count == items.Size();
    };
    if (inputs[2].Values<Transform3d>().Size() != items.Size() || !isWeightCount(inputs[3]) ||
        !isWeightCount(inputs[4])) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    double weight = 0.0;
    if (items.IsEmpty() || !ReadWeight(context, inputs[5], weight)) {
        return;
    }

    const uint32 root = FindBone(context, inputs[0].Get<RigElementRef>());
    const RigHierarchy& hierarchy = context.Hierarchy();
    const usize elementCount = hierarchy.ElementCount();
    const usize most = MostNodes(context, items);
    const usize goalCount = items.Size();
    const usize blocks = (FullBodyIkWorkspaceBytes(most, goalCount) + sizeof(WorkspaceBlock) - 1) /
                         sizeof(WorkspaceBlock);
    BodyScratch body;
    RigBoneTree& tree = body.tree;
    RigChain& chain = body.chain;
    if (root == RigHierarchy::NoElement ||
        !context.Spend(elementCount / 8 + most + goalCount * goalCount / 8) ||
        !SplitScratch(
            context, RigScratchPart{tree.elements, most}, RigScratchPart{tree.parents, most},
            RigScratchPart{tree.found, most}, RigScratchPart{tree.foundParents, most},
            RigScratchPart{tree.firstChildren, most}, RigScratchPart{tree.nextSiblings, most},
            RigScratchPart{tree.nodeOf, elementCount}, RigScratchPart{tree.isSkipped, elementCount},
            RigScratchPart{chain.before, most}, RigScratchPart{chain.after, most},
            RigScratchPart{chain.blended, most}, RigScratchPart{body.goals, goalCount},
            RigScratchPart{body.nodes, most}, RigScratchPart{body.pulls, goalCount},
            RigScratchPart{body.workspace, blocks})) {
        return;
    }

    ReadGoals(context, inputs, root, body.goals);
    if (!BuildTree(context, settings, root, body)) {
        return;
    }

    const usize count = tree.count;
    chain = RigChain{tree.elements.Slice(0, count), chain.before.Slice(0, count),
                     chain.after.Slice(0, count), chain.blended.Slice(0, count),
                     tree.parents.Slice(0, count)};
    chain.Load(hierarchy);
    body.nodes = body.nodes.Slice(0, count);
    FillNodes(context, settings, body);
    const usize pullCount = FillPulls(context, settings, body);
    if (!SpendSolve(context, settings.tuning, count + pullCount)) {
        return;
    }

    const IkSolveOutcome outcome =
        SolveFullBodyIk(settings.tuning, body.nodes, body.pulls.Left(pullCount),
                        Span<uint8>(body.workspace[0].bytes, blocks * sizeof(WorkspaceBlock)));
    if (outcome == IkSolveOutcome::Rejected) {
        context.Fail(RigNodeError::NotFinite);
    }

    if (outcome != IkSolveOutcome::Changed) {
        return;
    }

    for (usize node = 0; node < count; ++node) {
        chain.after[node].translation = body.nodes[node].position;
        chain.after[node].rotation = body.nodes[node].rotation;
    }

    chain.Write(context, weight, ReadChildMotion(inputs[6]));
}

constexpr RigNodeType Nodes[] = {
    WithSettings<FullBodyRigSettings, &ReadFullBodySettings>(WithProperties(
        ExecutionNode("Rig.FullBodyIK", "Full Body IK", "Solvers", BodyPins, &ExecuteFullBody,
                      "IK FBIK PBIK Hands Feet Reach Crawl Climb Position Based",
                      "Moves every bone between Root and Items so that all of them reach their "
                      "targets together. Reaching far with a hand bends the spine and moves the "
                      "hips. Weight blends the whole pose, so a foot can leave the floor when it "
                      "is below 1. To keep the feet in place, lower the weights of the other "
                      "targets instead."),
        &GeneratedType<RigFullBodyIkProperties>::Schema, nullptr)),
};

} // namespace

} // namespace full_body_rig_nodes_file

Span<const RigNodeType> FullBodyNodes() noexcept {
    return full_body_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
