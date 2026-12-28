#include "BuiltInRigNodes.h"
#include "RigElementAccess.h"
#include "RigElementBuild.h"
#include "RigNodeTable.h"
#include "RigParentAccess.h"

#include <ControlRig/RigSpace.generated.h>
#include <Core/Math/MathUtility.h>

// 만들기 이벤트에서 요소를 더하고 빼고 부모를 정하는 노드다(Docs/Design/ControlRig 9.9절).
namespace rocks::rig_nodes {

namespace {

using Type = RigValueType;

constexpr uint32 NoElement = RigHierarchy::NoElement;
constexpr RigPoseKind BothPoses[] = {RigPoseKind::Initial, RigPoseKind::Current};

constexpr RigNodePin ParentPin = RigInputPin("Parent", Type::Element);
constexpr RigNodePin ChildPin =
    RigInputPin("Child", Type::Element, {RigElementKind::Control, StringView()});
constexpr RigNodePin NamePin = RigInputPin("Name", Type::Name);
constexpr RigNodePin KeepGlobalPin =
    Labeled(RigInputPin("KeepGlobal", Type::Bool, true), "Keep Global");
constexpr RigNodePin ItemOutputPin = RigOutputPin("Item", Type::Element);

constexpr RigNodePin AddPlacedPins[] = {
    RigExecuteInputPin(),
    ParentPin,
    NamePin,
    RigInputPin("Transform", Type::Transform),
    RigEnumPin("Space", RigSpace::Local),
    RigExecuteOutputPin(),
    ItemOutputPin,
};
constexpr RigNodePin AddCurvePins[] = {RigExecuteInputPin(), NamePin, RigExecuteOutputPin(),
                                       ItemOutputPin};
constexpr RigNodePin AddParentPins[] = {RigExecuteInputPin(), ChildPin, ParentPin,
                                        RigInputPin("Weight", Type::Float), RigExecuteOutputPin()};
constexpr RigNodePin ChangeParentPins[] = {RigExecuteInputPin(), ChildPin, ParentPin, KeepGlobalPin,
                                           RigExecuteOutputPin()};
constexpr RigNodePin RemovePins[] = {RigExecuteInputPin(), RigInputPin("Item", Type::Element),
                                     RigExecuteOutputPin(), RigOutputPin("Removed", Type::Bool)};
constexpr RigNodePin RemoveAllPins[] = {RigExecuteInputPin(), RigExecuteOutputPin()};

// Parent, Name, Transform, Space의 순서다.
template <RigElementKind Kind>
void ExecuteAddPlaced(RigExecutionContext& context, const void*, Inputs inputs,
                      Outputs outputs) noexcept {
    RigHierarchyBuilder* const builder = context.Builder();
    RigElementKey key{Kind, inputs[1].Get<Name>()};
    Transform3d transform = inputs[2].Get<Transform3d>();
    uint32 parent = NoElement;
    if (builder == nullptr || !ReadBuildParent(context, inputs[0], parent) ||
        !NormalizeTarget(context, key, transform)) {
        return;
    }

    key.name = FindFreeName(context, key);
    if (key.name.IsNone()) {
        return;
    }

    const bool isGlobal = ReadSpace(inputs[3]) == RigSpace::Global;
    const Transform3d local = isGlobal ? Transform3d() : transform;
    const auto added = Kind == RigElementKind::Bone ? builder->AddBone(key.name, parent, local)
                                                    : builder->AddPivot(key.name, parent, local);
    if (!added) {
        ReportBuild(context, key, added.Error());
        return;
    }

    if (isGlobal) {
        for (const RigPoseKind pose : BothPoses) {
            (void)context.Hierarchy().SetTransform(added.Value(), transform, RigSpace::Global,
                                                   pose);
        }
    }

    outputs[0].Get<RigElementRef>() = RigElementRef{key, added.Value()};
}

void ExecuteAddCurve(RigExecutionContext& context, const void*, Inputs inputs,
                     Outputs outputs) noexcept {
    RigHierarchyBuilder* const builder = context.Builder();
    RigElementKey key{RigElementKind::Curve, inputs[0].Get<Name>()};
    if (builder == nullptr) {
        return;
    }

    key.name = FindFreeName(context, key);
    if (key.name.IsNone()) {
        return;
    }

    if (const auto added = builder->AddCurve(key.name); added) {
        outputs[0].Get<RigElementRef>() = RigElementRef{key, added.Value()};
    } else {
        ReportBuild(context, key, added.Error());
    }
}

// Child, Parent, Weight의 순서다.
void ExecuteAddParent(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    RigHierarchyBuilder* const builder = context.Builder();
    if (builder == nullptr) {
        return;
    }

    const uint32 child = FindParentedElement(context, inputs[0]);
    const uint32 parent =
        child != NoElement ? RequireParent(context, context.FindElement(inputs[1])) : NoElement;
    if (parent == NoElement) {
        return;
    }

    RigHierarchy& hierarchy = context.Hierarchy();
    const double weight = inputs[2].Get<double>();
    if (!math::IsFinite(weight)) {
        context.Fail(RigNodeError::NotFinite, hierarchy.Key(child));
        return;
    }

    for (uint32 index = 0; index < hierarchy.ParentCount(child); ++index) {
        if (hierarchy.Parent(child, index) != parent) {
            continue;
        }

        // 이미 있는 부모면 가중만 바꾼다. 만들기를 다시 돌려도 같은 rig가 된다.
        for (const RigPoseKind pose : BothPoses) {
            ReportParentChange(context, child,
                               hierarchy.SetParentWeight(child, parent, RigParentWeight(weight),
                                                         RigParentChange::KeepGlobal, pose));
        }

        return;
    }

    ReportParentChange(
        context, child,
        builder->AddParent(child, parent, RigParentWeight(weight), RigParentChange::KeepGlobal));
}

// Child, Parent, Keep Global의 순서다.
void ExecuteSetParent(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    RigHierarchyBuilder* const builder = context.Builder();
    if (builder == nullptr || !context.Spend(context.Hierarchy().ElementCount())) {
        return;
    }

    const uint32 child = FindPlacedElement(context, inputs[0]);
    uint32 parent = NoElement;
    if (child != NoElement && ReadBuildParent(context, inputs[1], parent)) {
        ReportParentChange(context, child,
                           builder->SetParent(child, parent, ReadParentChange(inputs[2])));
    }
}

void ExecuteRemoveParent(RigExecutionContext& context, const void*, Inputs inputs,
                         Outputs) noexcept {
    RigHierarchyBuilder* const builder = context.Builder();
    if (builder == nullptr || !context.Spend(context.Hierarchy().ElementCount())) {
        return;
    }

    const uint32 child = FindPlacedElement(context, inputs[0]);
    const uint32 parent = child != NoElement ? context.FindElement(inputs[1]) : NoElement;
    if (parent != NoElement) {
        ReportParentChange(context, child,
                           builder->RemoveParent(child, parent, ReadParentChange(inputs[2])));
    }
}

void ExecuteRemove(RigExecutionContext& context, const void*, Inputs inputs,
                   Outputs outputs) noexcept {
    RigHierarchyBuilder* const builder = context.Builder();
    if (builder == nullptr || !context.Spend(context.Hierarchy().ElementCount())) {
        return;
    }

    if (const uint32 element = context.FindElement(inputs[0]); element != NoElement) {
        builder->Remove(element);
        outputs[0].Get<bool>() = true;
    }
}

void ExecuteRemoveAll(RigExecutionContext& context, const void*, Inputs, Outputs) noexcept {
    RigHierarchyBuilder* const builder = context.Builder();
    if (builder != nullptr && context.Spend(context.Hierarchy().ElementCount())) {
        builder->Clear();
    }
}

constexpr StringView Category = "Hierarchy|Construction";

constexpr RigNodeType Nodes[] = {
    ExecutionNode("Rig.AddBone", "Add Bone", Category, AddPlacedPins,
                  &ExecuteAddPlaced<RigElementKind::Bone>, "Create Spawn New Joint Construction",
                  "Adds a bone. Leave Parent empty to add a bone without a parent. When the rig "
                  "already has a bone with the name, a number is added to the name and Item "
                  "returns the new name. Works only in the construction event."),
    ExecutionNode("Rig.AddPivot", "Add Pivot", Category, AddPlacedPins,
                  &ExecuteAddPlaced<RigElementKind::Pivot>,
                  "Create Spawn New Null Group Space Construction",
                  "Adds a pivot. Leave Parent empty to add a pivot without a parent. When the rig "
                  "already has a pivot with the name, a number is added to the name and Item "
                  "returns the new name. Works only in the construction event."),
    ExecutionNode("Rig.AddCurve", "Add Curve", Category, AddCurvePins, &ExecuteAddCurve,
                  "Create Spawn New Morph Construction",
                  "Adds a curve without a value. Set its value in the forward event. Works only in "
                  "the construction event."),
    ExecutionNode("Rig.AddParent", "Add Parent", Category, AddParentPins, &ExecuteAddParent,
                  "Space Constraint Weight Construction",
                  "Adds a parent to the list of parents of a pivot or control. With a weight of 0, "
                  "the item does not follow the parent until Switch Parent or Set Parent Weights "
                  "selects it. When the parent is already in the list, only its weight changes. "
                  "Works only in the construction event."),
    ExecutionNode("Rig.SetParent", "Set Parent", Category, ChangeParentPins, &ExecuteSetParent,
                  "Attach Reparent Hierarchy Construction",
                  "Replaces all parents of an item with one parent. Leave Parent empty to remove "
                  "all parents. Works only in the construction event. Use Switch Parent to change "
                  "the parent while the rig is running."),
    ExecutionNode("Rig.RemoveParent", "Remove Parent", Category, ChangeParentPins,
                  &ExecuteRemoveParent, "Detach Delete Hierarchy Construction",
                  "Removes one parent from the list of parents of an item. Works only in the "
                  "construction event."),
    ExecutionNode("Rig.RemoveItem", "Remove Item", Category, RemovePins, &ExecuteRemove,
                  "Delete Destroy Element Construction",
                  "Removes an item from the rig. Its children stay in place and lose this parent. "
                  "Works only in the construction event."),
    ExecutionNode("Rig.RemoveAllItems", "Remove All Items", Category, RemoveAllPins,
                  &ExecuteRemoveAll, "Delete Destroy Clear Elements Construction",
                  "Removes every item, including the bones. Works only in the construction event."),
};

} // namespace

Span<const RigNodeType> BuildNodes() noexcept {
    return Nodes;
}

} // namespace rocks::rig_nodes
