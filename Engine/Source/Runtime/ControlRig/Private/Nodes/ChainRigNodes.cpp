#include "BuiltInRigNodes.h"
#include "RigChain.h"
#include "RigElementAccess.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigScratch.h"

#include <ControlRig/RigExecutionContext.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <IkRig/BranchedIk.h>
#include <IkRig/CcdIk.h>
#include <IkRig/ChainIk.h>
#include <IkRig/IkMath.h>

// 긴 사슬을 목표로 끌고 가는 노드다(Docs/Design/ControlRig 13.7절).
namespace rocks::rig_nodes {

namespace chain_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr RigNodePin ItemsPin = RigArrayPin(RigInputPin("Items", Type::Element));
constexpr RigNodePin TargetPin = RigInputPin("Target", Type::Transform);
constexpr RigNodePin PrecisionPin = RigInputPin("Precision", Type::Float, 1.0);
constexpr RigNodePin SetEndPin = Labeled(RigInputPin("SetEnd", Type::Bool, true), "Set End");
constexpr RigNodePin WeightPin = RigInputPin("Weight", Type::Float, 1.0);
constexpr RigNodePin MoveChildrenPin =
    Labeled(RigInputPin("MoveChildren", Type::Bool, true), "Move Children");

constexpr RigNodePin IterationsPin(int32 count) noexcept {
    return Labeled(RigInputPin("MaxIterations", Type::Int, count), "Max Iterations");
}

constexpr RigNodePin FabrikPins[] = {
    RigExecuteInputPin(),  ItemsPin,  TargetPin, PrecisionPin,
    IterationsPin(10),     SetEndPin, WeightPin, MoveChildrenPin,
    RigExecuteOutputPin(),
};
constexpr RigNodePin CcdPins[] = {
    RigExecuteInputPin(),
    ItemsPin,
    TargetPin,
    PrecisionPin,
    IterationsPin(10),
    Labeled(RigInputPin("StartFromTail", Type::Bool, true), "Start From Tail"),
    Labeled(RigInputPin("StepLimit", Type::Float, 30.0), "Step Limit (deg)"),
    Labeled(RigArrayPin(RigInputPin("TurnLimits", Type::Float)), "Turn Limits (deg)"),
    Labeled(RigArrayPin(RigInputPin("LimitItems", Type::Element)), "Limit Items"),
    SetEndPin,
    WeightPin,
    MoveChildrenPin,
    RigExecuteOutputPin(),
};
constexpr RigNodePin BranchPins[] = {
    RigExecuteInputPin(),
    RigInputPin("Root", Type::Element),
    RigArrayPin(RigInputPin("Ends", Type::Element)),
    RigArrayPin(RigInputPin("Targets", Type::Vec3)),
    PrecisionPin,
    IterationsPin(4),
    WeightPin,
    MoveChildrenPin,
    RigExecuteOutputPin(),
};

// Precision과 Max Iterations를 읽고, 되풀이하는 동안 할 일을 미리 센다. perIteration은 한 번의
// 몫이다. 거짓이면 오류를 알렸다.
bool ReadIterations(RigNodeContext& context, const RigValueView& precision,
                    const RigValueView& iterations, usize perIteration,
                    ChainIkOptions& out) noexcept {
    if (!ReadFinite(context, precision, out.precision)) {
        return false;
    }

    out.precision = math::Max(out.precision, 0.0);
    out.maxIterations = math::Max(iterations.Get<int32>(), 1);
    return context.Spend(static_cast<uint64>(out.maxIterations) * perIteration);
}

// 사슬 하나를 목표로 끄는 노드들의 처음이다. 거짓이면 할 일이 없거나 오류를 알렸다.
bool BeginChain(RigExecutionContext& context, Span<const RigElementRef> items, RigChain& chain,
                Transform3d& target) noexcept {
    if (!FindChain(context, items, chain.elements) ||
        !NormalizeTarget(context, items.Last().key, target)) {
        return false;
    }

    chain.Load(context.Hierarchy());
    return true;
}

// 마디의 방향이 바뀐 만큼 요소를 돌린다. 마지막 요소의 회전은 그대로다.
void TurnToSegments(RigChain& chain) noexcept {
    for (usize index = 0; index + 1 < chain.elements.Size(); ++index) {
        chain.after[index].rotation =
            ik_math::RotationBetween(
                chain.before[index + 1].translation - chain.before[index].translation,
                chain.after[index + 1].translation - chain.after[index].translation) *
            chain.before[index].rotation;
    }
}

void ExecuteFabrik(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    double weight = 0.0;
    ChainIkOptions options;
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    const usize count = items.Size();
    if (!ReadWeight(context, inputs[5], weight) || !HasEnoughItems(context, items, 2) ||
        !ReadIterations(context, inputs[2], inputs[3], count, options)) {
        return;
    }

    RigChain chain;
    Span<Vec3d> joints;
    Span<Vec3d> work;
    Span<double> lengths;
    Transform3d target = inputs[1].Get<Transform3d>();
    if (!SplitScratch(context, RigScratchPart{chain.elements, count},
                      RigScratchPart{chain.before, count}, RigScratchPart{chain.after, count},
                      RigScratchPart{chain.blended, count}, RigScratchPart{joints, count},
                      RigScratchPart{work, count}, RigScratchPart{lengths, count}) ||
        !BeginChain(context, items, chain, target)) {
        return;
    }

    for (usize index = 0; index < count; ++index) {
        joints[index] = chain.before[index].translation;
        lengths[index] = index == 0 ? 0.0 : Distance(joints[index], joints[index - 1]);
    }

    (void)SolveChainIk(joints, lengths, target.translation, chain.before[0].rotation, options,
                       work);
    for (usize index = 1; index < count; ++index) {
        chain.after[index].translation = joints[index];
    }

    TurnToSegments(chain);
    if (inputs[4].Get<bool>()) {
        chain.after.Last() = target;
    }

    chain.Write(context, weight, ReadChildMotion(inputs[6]));
}

// 관절마다의 한도를 라디안으로 읽는다. 비어 있으면 out도 비어 있다. 음수는 0이다.
bool ReadTurnLimits(RigNodeContext& context, Span<const double> limits, Span<double> out) noexcept {
    for (usize index = 0; index < limits.Size(); ++index) {
        if (!math::IsFinite(limits[index])) {
            context.Fail(RigNodeError::NotFinite);
            return false;
        }

        out[index] = math::DegreesToRadians(math::Max(limits[index], 0.0));
    }

    return true;
}

// limits는 limitItems의 한도다. 사슬의 관절마다의 한도로 바꿔 out에 둔다. 적지 않은 관절은
// stepLimit이다. 사슬에 없는 요소의 한도는 쓰지 않고, 같은 요소가 여럿이면 뒤의 것이다.
void SpreadTurnLimits(RigNodeContext& context, Span<const uint32> elements,
                      Span<const RigElementRef> limitItems, Span<const double> limits,
                      double stepLimit, Span<double> out) noexcept {
    for (double& limit : out) {
        limit = stepLimit;
    }

    for (usize item = 0; item < limitItems.Size(); ++item) {
        const uint32 element = context.FindElement(limitItems[item]);
        for (usize index = 0; index < elements.Size(); ++index) {
            out[index] = elements[index] == element ? limits[item] : out[index];
        }
    }
}

void ExecuteCcd(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    double weight = 0.0;
    CcdIkOptions options;
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    const Span<const double> given = inputs[6].Values<double>();
    const Span<const RigElementRef> limitItems = inputs[7].Values<RigElementRef>();
    const usize count = items.Size();
    if (!ReadWeight(context, inputs[9], weight) || !HasEnoughItems(context, items, 2) ||
        !ReadFinite(context, inputs[5], options.stepLimit)) {
        return;
    }

    const bool isByItem = !limitItems.IsEmpty();
    if (isByItem ? given.Size() != limitItems.Size() : !given.IsEmpty() && given.Size() != count) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    options.startsFromTail = inputs[4].Get<bool>();
    options.stepLimit = math::DegreesToRadians(math::Clamp(options.stepLimit, 0.0, 180.0));
    // 관절 하나를 돌릴 때마다 그 아래를 모두 옮긴다.
    if (!ReadIterations(context, inputs[2], inputs[3], count * (count + 1) / 2, options) ||
        !context.Spend(limitItems.Size() * count)) {
        return;
    }

    RigChain chain;
    Span<CcdIkJoint> joints;
    Span<double> read;
    Span<double> spread;
    Transform3d target = inputs[1].Get<Transform3d>();
    if (!SplitScratch(context, RigScratchPart{chain.elements, count},
                      RigScratchPart{chain.before, count}, RigScratchPart{chain.after, count},
                      RigScratchPart{chain.blended, count}, RigScratchPart{joints, count},
                      RigScratchPart{read, given.Size()},
                      RigScratchPart{spread, isByItem ? count : 0}) ||
        !ReadTurnLimits(context, given, read) || !BeginChain(context, items, chain, target)) {
        return;
    }

    for (usize index = 0; index < count; ++index) {
        joints[index] = CcdIkJoint{chain.before[index].translation, chain.before[index].rotation};
    }

    if (isByItem) {
        SpreadTurnLimits(context, chain.elements, limitItems, read, options.stepLimit, spread);
    }

    (void)SolveCcdIk(joints, target.translation, options, isByItem ? spread : read);
    for (usize index = 0; index < count; ++index) {
        chain.after[index].translation = joints[index].position;
        if (index + 1 < count) {
            chain.after[index].rotation = joints[index].rotation;
        }
    }

    if (inputs[8].Get<bool>()) {
        chain.after.Last() = target;
    }

    chain.Write(context, weight, ReadChildMotion(inputs[10]));
}

// 뿌리에서 끝들까지의 요소로 만든 나무다.
struct BranchScratch {
    RigChain chain;
    Span<uint32> parents;
    Span<Vec3d> joints;
    Span<double> lengths;
    Span<BranchIkWork> work;
    Span<BranchIkGoal> goals;
    // 요소의 번호에서 나무의 번호로 간다. 나무에 없으면 NoElement다.
    Span<uint32> nodes;
    // 한 요소의 자식들을 모으는 자리다.
    Span<Vec3d> from;
    Span<Vec3d> to;
    Span<uint32> childStarts;
    usize count = 0;
    usize goalCount = 0;
};

// element에서 위로 나무에 닿을 때까지의 요소를 나무에 더한다. 뿌리의 아래가 아니면 거짓이고
// 아무것도 더하지 않는다.
bool AddBranch(RigNodeContext& context, uint32 element, BranchScratch& tree) noexcept {
    const RigHierarchy& hierarchy = context.Hierarchy();
    usize added = 0;
    uint32 above = element;
    while (above != RigHierarchy::NoElement && tree.nodes[above] == RigHierarchy::NoElement) {
        above = hierarchy.FirstParent(above);
        ++added;
    }

    if (above == RigHierarchy::NoElement) {
        return false;
    }

    // 끝에서부터 적으므로 위의 것이 앞에 온다.
    tree.count += added;
    uint32 current = element;
    for (usize index = tree.count; added > 0; --added) {
        --index;
        tree.chain.elements[index] = current;
        tree.parents[index] = added > 1 ? static_cast<uint32>(index - 1) : tree.nodes[above];
        tree.nodes[current] = static_cast<uint32>(index);
        current = hierarchy.FirstParent(current);
    }

    return true;
}

bool IsGoal(const BranchScratch& tree, uint32 node) noexcept {
    for (const BranchIkGoal& goal : tree.goals.Slice(0, tree.goalCount)) {
        if (goal.joint == node) {
            return true;
        }
    }

    return false;
}

// 끝마다 나무에 가지를 더하고 목표를 적는다. 틀린 끝은 알리고 뺀다.
void AddGoals(RigNodeContext& context, Span<const RigElementRef> ends, Span<const Vec3d> targets,
              uint32 root, BranchScratch& tree) noexcept {
    for (usize index = 0; index < ends.Size(); ++index) {
        const uint32 element = FindPlacedElement(context, ends[index]);
        if (element == RigHierarchy::NoElement) {
            continue;
        }

        if (!targets[index].IsFinite()) {
            context.Fail(RigNodeError::NotFinite, ends[index].key);
            continue;
        }

        if (element == root || !AddBranch(context, element, tree) ||
            IsGoal(tree, tree.nodes[element])) {
            context.Fail(RigNodeError::InvalidValue, ends[index].key);
            continue;
        }

        tree.goals[tree.goalCount++] = BranchIkGoal{tree.nodes[element], targets[index]};
    }
}

// 자식들의 자리가 바뀐 만큼 요소를 돌린다. 끝은 그대로다.
void TurnToChildren(BranchScratch& tree) noexcept {
    const usize count = tree.count;
    // 자식을 부모마다 이어 놓는다. starts[i]에서 starts[i + 1]까지가 i의 자식이다.
    const Span<uint32> starts = tree.childStarts.Slice(0, count + 1);
    for (uint32& start : starts) {
        start = 0;
    }

    for (usize node = 1; node < count; ++node) {
        ++starts[tree.parents[node]];
    }

    uint32 total = 0;
    for (uint32& start : starts) {
        total += start;
        start = total;
    }

    for (usize node = count - 1; node > 0; --node) {
        const uint32 place = --starts[tree.parents[node]];
        tree.from[place] = tree.chain.before[node].translation;
        tree.to[place] = tree.chain.after[node].translation;
    }

    for (usize node = 0; node < count; ++node) {
        const usize childCount = starts[node + 1] - starts[node];
        tree.chain.after[node].rotation =
            FitChildRotation(
                tree.from.Slice(starts[node], childCount), tree.to.Slice(starts[node], childCount),
                tree.chain.before[node].translation, tree.chain.after[node].translation) *
            tree.chain.before[node].rotation;
    }
}

void ExecuteBranches(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    const Span<const RigElementRef> ends = inputs[1].Values<RigElementRef>();
    const Span<const Vec3d> targets = inputs[2].Values<Vec3d>();
    if (ends.Size() != targets.Size()) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    double weight = 0.0;
    if (ends.IsEmpty() || !ReadWeight(context, inputs[5], weight)) {
        return;
    }

    const uint32 root = FindPlacedElement(context, inputs[0]);
    const RigHierarchy& hierarchy = context.Hierarchy();
    const usize most = hierarchy.ElementCount();
    BranchScratch tree;
    if (root == RigHierarchy::NoElement || !context.Spend(ends.Size() * ends.Size() / 8) ||
        !SplitScratch(context, RigScratchPart{tree.chain.elements, most},
                      RigScratchPart{tree.chain.before, most},
                      RigScratchPart{tree.chain.after, most},
                      RigScratchPart{tree.chain.blended, most}, RigScratchPart{tree.parents, most},
                      RigScratchPart{tree.joints, most}, RigScratchPart{tree.lengths, most},
                      RigScratchPart{tree.work, most}, RigScratchPart{tree.goals, ends.Size()},
                      RigScratchPart{tree.nodes, most}, RigScratchPart{tree.from, most},
                      RigScratchPart{tree.to, most}, RigScratchPart{tree.childStarts, most + 1})) {
        return;
    }

    for (uint32& node : tree.nodes) {
        node = RigHierarchy::NoElement;
    }

    tree.chain.elements[0] = root;
    tree.parents[0] = 0;
    tree.nodes[root] = 0;
    tree.count = 1;
    AddGoals(context, ends, targets, root, tree);
    ChainIkOptions options;
    if (tree.goalCount == 0 ||
        !ReadIterations(context, inputs[3], inputs[4], tree.count, options)) {
        return;
    }

    const usize count = tree.count;
    RigChain& chain = tree.chain;
    chain = RigChain{chain.elements.Slice(0, count), chain.before.Slice(0, count),
                     chain.after.Slice(0, count), chain.blended.Slice(0, count),
                     tree.parents.Slice(0, count)};
    chain.Load(hierarchy);
    for (usize node = 0; node < count; ++node) {
        tree.joints[node] = chain.before[node].translation;
        tree.lengths[node] = Distance(tree.joints[node], tree.joints[tree.parents[node]]);
    }

    (void)SolveBranchedIk(tree.joints.Slice(0, count), chain.parents, tree.lengths.Slice(0, count),
                          tree.goals.Slice(0, tree.goalCount), chain.before[0].rotation, options,
                          tree.work.Slice(0, count));
    for (usize node = 1; node < count; ++node) {
        chain.after[node].translation = tree.joints[node];
    }

    TurnToChildren(tree);
    chain.Write(context, weight, ReadChildMotion(inputs[6]));
}

constexpr StringView Category = "Solvers";

constexpr RigNodeType Nodes[] = {
    ExecutionNode("Rig.FABRIK", "FABRIK", Category, FabrikPins, &ExecuteFabrik,
                  "IK Chain Spine Tail Tentacle Reach",
                  "Bends a chain of items from its root so that the last one reaches Target. A "
                  "nearly straight chain can stay farther than Precision after Max Iterations. "
                  "Set End puts the last item at Target even when the chain cannot reach it."),
    ExecutionNode(
        "Rig.CCDIK", "CCDIK", Category, CcdPins, &ExecuteCcd,
        "IK Chain Spine Tail Tentacle Reach Cyclic Coordinate Descent",
        "Turns the items of a chain one by one so that the last one reaches Target. Step "
        "Limit is how far an item turns at a time, and Turn Limits is how far each item "
        "turns in all. To limit only some items, list them in Limit Items and give a turn "
        "limit for each of them. The other items then turn up to Step Limit in all. A "
        "long chain can stay farther than Precision after Max "
        "Iterations."),
    ExecutionNode("Rig.MultiFABRIK", "Multi FABRIK", Category, BranchPins, &ExecuteBranches,
                  "IK Chain Branch Spine Arms Tree Full Body",
                  "Bends the items between Root and several Ends so that every end reaches its "
                  "target. Where the chain splits, the branches share the pull. Root turns but "
                  "stays in place."),
};

} // namespace

} // namespace chain_rig_nodes_file

Span<const RigNodeType> ChainNodes() noexcept {
    return chain_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
