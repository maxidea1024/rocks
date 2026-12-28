#include "BuiltInRigNodes.h"
#include "RigElementBuild.h"
#include "RigNodeTable.h"
#include "RigScratch.h"

#include <ControlRig/ControlRigBones.h>
#include <ControlRig/RigElementRef.h>

// 만들기 이벤트에서 메시의 본을 rig에 더하는 노드다(Docs/Design/ControlRig 11.6절).
namespace rocks::rig_nodes {

namespace import_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr uint32 NoElement = RigHierarchy::NoElement;

constexpr RigNodePin ImportPins[] = {
    RigExecuteInputPin(),
    Labeled(RigInputPin("IncludeCurves", Type::Bool, true), "Include Curves"),
    RigExecuteOutputPin(),
    RigArrayPin(RigOutputPin("Items", Type::Element)),
};

// 메시의 본과 커브를 차례로 더한다. 더한 요소의 번호를 added에 담고 그 수를 돌려준다.
uint32 AddMissing(RigExecutionContext& context, RigHierarchyBuilder& builder,
                  const ControlRigBones& bones, Span<const Name> curves, Span<uint32> elements,
                  Span<uint32> added) noexcept {
    uint32 count = 0;
    const RigHierarchy& hierarchy = context.Hierarchy();
    const Span<const ControlRigBone> list = bones.Bones();
    for (usize index = 0; index < list.Size(); ++index) {
        const ControlRigBone& bone = list[index];
        const RigElementKey key{RigElementKind::Bone, bone.name};
        elements[index] = hierarchy.Find(key);
        if (elements[index] != NoElement) {
            continue;
        }

        const uint32 parent =
            bone.parent < 0 ? NoElement : elements[static_cast<usize>(bone.parent)];
        const auto made = builder.AddBone(bone.name, parent, bone.local);
        if (!made) {
            // 자식은 이 본의 자리를 알아야 하므로 이어 가지 않는다.
            ReportBuild(context, key, made.Error());
            return count;
        }

        elements[index] = made.Value();
        added[count++] = made.Value();
    }

    for (const Name curve : curves) {
        const RigElementKey key{RigElementKind::Curve, curve};
        if (hierarchy.Find(key) != NoElement) {
            continue;
        }

        const auto made = builder.AddCurve(curve);
        if (!made) {
            ReportBuild(context, key, made.Error());
            return count;
        }

        added[count++] = made.Value();
    }

    return count;
}

void ExecuteImport(RigExecutionContext& context, const void*, Inputs inputs,
                   Outputs outputs) noexcept {
    RigHierarchyBuilder* const builder = context.Builder();
    const ControlRigBones* const bones = context.Bones();
    if (builder == nullptr || bones == nullptr) {
        return;
    }

    const Span<const Name> curves = inputs[0].Get<bool>() ? bones->Curves() : Span<const Name>();
    const usize boneCount = bones->Bones().Size();
    const usize count = boneCount + curves.Size();
    Span<uint32> elements;
    Span<uint32> added;
    if (count == 0 || !context.Spend(count) ||
        !SplitScratch(context, RigScratchPart{elements, boneCount}, RigScratchPart{added, count})) {
        return;
    }

    const uint32 addedCount = AddMissing(context, *builder, *bones, curves, elements, added);
    if (!context.Resize(outputs[0], addedCount)) {
        return;
    }

    const Span<RigElementRef> items = outputs[0].Values<RigElementRef>();
    for (uint32 index = 0; index < addedCount; ++index) {
        items[index] = RigElementRef{context.Hierarchy().Key(added[index]), added[index]};
    }
}

constexpr RigNodeType Nodes[] = {
    ExecutionNode("Rig.ImportBones", "Import Bones", "Hierarchy|Construction", ImportPins,
                  &ExecuteImport, "Skeleton Mesh Sockets Curves Hierarchy Construction",
                  "Adds the bones and sockets of the mesh that the rig does not have yet, in the "
                  "reference pose of the mesh. Bones that are already in the rig stay as they are. "
                  "Does nothing when the rig runs without a mesh. Works only in the construction "
                  "event."),
};

} // namespace

} // namespace import_rig_nodes_file

Span<const RigNodeType> ImportNodes() noexcept {
    return import_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
