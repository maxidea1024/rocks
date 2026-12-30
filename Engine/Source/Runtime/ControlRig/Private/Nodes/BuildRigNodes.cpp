#include "BuiltInRigNodes.h"
#include "RigElementAccess.h"
#include "RigElementBuild.h"
#include "RigNodeTable.h"
#include "RigParentAccess.h"

#include <ControlRig/RigSpace.generated.h>
#include <Core/Math/MathUtility.h>

// 만들기 이벤트에서 요소를 더하고 빼고 부모를 정하는 노드다(Docs/Design/ControlRig 9.9절).
namespace rocks::rig_nodes {

namespace build_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr uint32 NoElement = RigHierarchy::NoElement;
constexpr uint32 NoModule = RigHierarchy::NoModule;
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
constexpr RigNodePin AddSocketPins[] = {
    RigExecuteInputPin(),
    ParentPin,
    NamePin,
    RigInputPin("Transform", Type::Transform),
    RigEnumPin("Space", RigSpace::Local),
    RigInputPin("Color", Type::Color, LinearColor::White()),
    RigInputPin("Description", Type::Name),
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

Result<uint32> AddPlaced(RigHierarchyBuilder& builder, const RigElementKey& key, uint32 parent,
                         const Transform3d& local) noexcept {
    switch (key.kind) {
    case RigElementKind::Bone:
        return builder.AddBone(key.name, parent, local);
    case RigElementKind::Socket:
        return builder.AddSocket(key.name, parent, local);
    default:
        return builder.AddPivot(key.name, parent, local);
    }
}

// Parent, Name, Transform, Space의 순서다. 만들지 못했으면 NoElement이고 까닭을 알렸다.
template <RigElementKind Kind>
uint32 BuildPlaced(RigExecutionContext& context, Inputs inputs) noexcept {
    RigHierarchyBuilder* const builder = context.Builder();
    RigElementKey key{Kind, inputs[1].Get<Name>()};
    Transform3d transform = inputs[2].Get<Transform3d>();
    uint32 parent = NoElement;
    if (builder == nullptr || !ReadBuildParent(context, inputs[0], parent) ||
        !NormalizeTarget(context, key, transform)) {
        return NoElement;
    }

    RigNewName name;
    if (!FindFreeName(context, key, name)) {
        return NoElement;
    }

    key.name = name.full;
    const bool isGlobal = ReadSpace(inputs[3]) == RigSpace::Global;
    const auto added = AddPlaced(*builder, key, parent, isGlobal ? Transform3d() : transform);
    if (!added) {
        ReportBuild(context, key, added.Error());
        return NoElement;
    }

    if (!FinishBuild(context, *builder, added.Value(), name)) {
        return NoElement;
    }

    if (isGlobal) {
        for (const RigPoseKind pose : BothPoses) {
            (void)context.Hierarchy().SetTransform(added.Value(), transform, RigSpace::Global,
                                                   pose);
        }
    }

    return added.Value();
}

template <RigElementKind Kind>
void ExecuteAddPlaced(RigExecutionContext& context, const void*, Inputs inputs,
                      Outputs outputs) noexcept {
    if (const uint32 added = BuildPlaced<Kind>(context, inputs); added != NoElement) {
        outputs[0].Get<RigElementRef>() = context.Hierarchy().Reference(added);
    }
}

// text의 이름으로 value를 단다(18.4절). 어느 모듈에서나 읽게 모듈에 딸리지 않은 것으로 단다.
// 거짓이면 까닭을 알렸다.
template <typename T>
bool AddSocketNote(RigExecutionContext& context, uint32 socket, StringView text, Type type,
                   const T& value) noexcept {
    const RigElementKey key = context.Hierarchy().Key(socket);
    const Name name = context.MakeName(text, key);
    if (name.IsNone()) {
        return false;
    }

    const auto slot = context.Hierarchy().EnsureMetadata(socket, name, type, false);
    if (!slot) {
        ReportBuild(context, key, slot.Error());
        return false;
    }

    slot.Value().Get<T>() = value;
    return true;
}

// AddPlaced의 핀 뒤에 Color, Description이 온다.
void ExecuteAddSocket(RigExecutionContext& context, const void*, Inputs inputs,
                      Outputs outputs) noexcept {
    const LinearColor& color = inputs[4].Get<LinearColor>();
    if (!math::IsFinite(color.r) || !math::IsFinite(color.g) || !math::IsFinite(color.b) ||
        !math::IsFinite(color.a)) {
        context.Fail(RigNodeError::NotFinite,
                     RigElementKey{RigElementKind::Socket, inputs[1].Get<Name>()});
        return;
    }

    const uint32 socket = BuildPlaced<RigElementKind::Socket>(context, inputs);
    if (socket == NoElement) {
        return;
    }

    const Name description = inputs[5].Get<Name>();
    if (!AddSocketNote(context, socket, "Color", Type::Color, color) ||
        (!description.IsNone() &&
         !AddSocketNote(context, socket, "Description", Type::Name, description))) {
        context.Builder()->Remove(socket);
        return;
    }

    outputs[0].Get<RigElementRef>() = context.Hierarchy().Reference(socket);
}

void ExecuteAddCurve(RigExecutionContext& context, const void*, Inputs inputs,
                     Outputs outputs) noexcept {
    RigHierarchyBuilder* const builder = context.Builder();
    RigElementKey key{RigElementKind::Curve, inputs[0].Get<Name>()};
    if (builder == nullptr) {
        return;
    }

    RigNewName name;
    if (!FindFreeName(context, key, name)) {
        return;
    }

    key.name = name.full;
    const auto added = builder->AddCurve(key.name);
    if (!added) {
        ReportBuild(context, key, added.Error());
    } else if (FinishBuild(context, *builder, added.Value(), name)) {
        outputs[0].Get<RigElementRef>() = context.Hierarchy().Reference(added.Value());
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

    const Result<void> added =
        builder->AddParent(child, parent, RigParentWeight(weight), RigParentChange::KeepGlobal);
    // 이미 있는 부모면 그대로 둔다. 따르던 부모를 기본값 0으로 다시 더해도 따르기를 멈추지 않는다.
    if (added || added.Error() != ErrorCode::AlreadyExists) {
        ReportParentChange(context, child, added);
    }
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

// 모듈은 자기 요소만 뺀다. 다른 모듈의 요소가 따르는 것은 빼지 않는다: 그 모듈이 까닭 없이 몸을
// 따라가지 않게 된다(18.7절). 요소를 모두 훑으므로 부르는 쪽이 명령을 센다.
bool CanRemove(const RigExecutionContext& context, uint32 element) noexcept {
    const uint32 module = context.Module();
    if (module == NoModule) {
        return true;
    }

    const RigHierarchy& hierarchy = context.Hierarchy();
    if (hierarchy.ModuleOf(element) != module) {
        return false;
    }

    for (uint32 other = 0; other < hierarchy.ElementCount(); ++other) {
        if (hierarchy.ModuleOf(other) == module) {
            continue;
        }

        for (uint32 parent = 0; parent < hierarchy.ParentCount(other); ++parent) {
            if (hierarchy.Parent(other, parent) == element) {
                return false;
            }
        }
    }

    return true;
}

void ExecuteRemove(RigExecutionContext& context, const void*, Inputs inputs,
                   Outputs outputs) noexcept {
    RigHierarchyBuilder* const builder = context.Builder();
    if (builder == nullptr || !context.Spend(context.Hierarchy().ElementCount())) {
        return;
    }

    if (const uint32 element = context.FindElement(inputs[0]); element != NoElement) {
        if (!CanRemove(context, element)) {
            context.Fail(RigNodeError::NotAllowed, context.Hierarchy().Key(element));
            return;
        }

        builder->Remove(element);
        outputs[0].Get<bool>() = true;
    }
}

void ExecuteRemoveAll(RigExecutionContext& context, const void*, Inputs, Outputs) noexcept {
    RigHierarchyBuilder* const builder = context.Builder();
    const RigHierarchy& hierarchy = context.Hierarchy();
    if (builder == nullptr || !context.Spend(hierarchy.ElementCount())) {
        return;
    }

    if (context.Module() == NoModule) {
        builder->Clear();
        return;
    }

    // 혼자 돌면 rig에 단 메타데이터도 함께 비운다.
    context.Hierarchy().ClearModuleMetadata(context.Module());
    // 뒤에서부터 빼면 앞의 번호가 그대로다.
    for (uint32 element = hierarchy.ElementCount(); element-- != 0;) {
        if (hierarchy.ModuleOf(element) != context.Module()) {
            continue;
        }

        if (!CanRemove(context, element)) {
            context.Fail(RigNodeError::NotAllowed, hierarchy.Key(element));
        } else if (context.Spend(hierarchy.ElementCount())) {
            builder->Remove(element);
        } else {
            return;
        }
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
    ExecutionNode("Rig.AddSocket", "Add Socket", Category, AddSocketPins, &ExecuteAddSocket,
                  "Create Spawn New Attach Module Connector Construction",
                  "Adds a socket, a place where other modules can attach. The color and the "
                  "description help people choose a socket in the editor. Leave Parent empty to "
                  "add a socket without a parent. When the rig already has a socket with the "
                  "name, a number is added to the name and Item returns the new name. Works only "
                  "in the construction event."),
    ExecutionNode("Rig.AddCurve", "Add Curve", Category, AddCurvePins, &ExecuteAddCurve,
                  "Create Spawn New Morph Construction",
                  "Adds a curve without a value. Set its value in the forward event. Works only in "
                  "the construction event."),
    ExecutionNode("Rig.AddParent", "Add Parent", Category, AddParentPins, &ExecuteAddParent,
                  "Space Constraint Weight Construction",
                  "Adds a parent to the list of parents of a pivot or control. With a weight of 0, "
                  "the item does not follow the parent until Switch Parent or Set Parent Weights "
                  "selects it. Does nothing when the parent is already in the list. "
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

} // namespace build_rig_nodes_file

Span<const RigNodeType> BuildNodes() noexcept {
    return build_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
