#include "BuiltInRigNodes.h"
#include "RigArrayOperation.h"
#include "RigNameText.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"

#include <Base/NumericLimits.h>
#include <ControlRig/ControlRigBones.h>
#include <ControlRig/RigAttributeAccess.h>
#include <ControlRig/RigAttributeProperties.generated.h>
#include <ControlRig/RigAttributeType.h>
#include <ControlRig/RigExecutionContext.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/NodePropertyReader.h>

// pose의 애니메이션 속성을 읽고 쓰는 노드다(Docs/Design/ControlRig 17.7절).
namespace rocks::rig_nodes {

namespace attribute_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr uint32 NoBone = ControlRigBones::NoBone;

constexpr RigNodePin NamePin = RigInputPin("Name", Type::Name);
constexpr RigNodePin BonePin = RigInputPin("Bone", Type::Name);

// 두 노드의 입력은 Name, Bone, 값의 순서다.
constexpr uint32 NameInput = 0;
constexpr uint32 BoneInput = 1;
constexpr uint32 ValueInput = 2;

// 속성이 고른 핀의 타입이다.
Result<Type> ReadPinType(nodegraph::NodePropertyReader& properties) noexcept {
    const auto type = properties.ReadInteger("type", static_cast<int64>(RigAttributeType::Float));
    if (!type) {
        return Result<Type>::Failure(type.Error());
    }

    return type.Value() >= 0 && type.Value() < RigAttributeTypeCount
               ? Result<Type>::Success(
                     RigPinValueTypeOf(static_cast<RigAttributeType>(type.Value())))
               : Result<Type>::Failure(ErrorCode::InvalidArgument);
}

Result<void> DescribeGetPins(nodegraph::NodePropertyReader& properties,
                             RigNodePinList& pins) noexcept {
    const auto type = ReadPinType(properties);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const RigNodePin added[] = {
        NamePin,
        BonePin,
        RigInputPin("Default", type.Value()),
        RigOutputPin("Value", type.Value()),
        RigOutputPin("Found", Type::Bool),
    };
    return AddPins(pins, added);
}

Result<void> DescribeSetPins(nodegraph::NodePropertyReader& properties,
                             RigNodePinList& pins) noexcept {
    const auto type = ReadPinType(properties);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const RigNodePin added[] = {
        RigExecuteInputPin(),
        NamePin,
        BonePin,
        RigInputPin("Value", type.Value()),
        RigExecuteOutputPin(),
        RigOutputPin("Success", Type::Bool),
    };
    return AddPins(pins, added);
}

RigElementKey BoneKey(Inputs inputs) noexcept {
    return RigElementKey{RigElementKind::Bone, inputs[BoneInput].Get<Name>()};
}

// 메시의 본이다. 이름이 비면 뿌리다. 소켓이거나 없으면 NoBone이다.
uint32 FindBone(const ControlRigBones& bones, Name name) noexcept {
    const uint32 bone = name.IsNone() ? 0 : bones.Find(name);
    return bone < bones.PoseBoneCount() ? bone : NoBone;
}

bool ReadTextValue(RigNodeContext& context, const RigAttributeAccess& attributes, uint32 bone,
                   Inputs inputs, Name& value) noexcept {
    StringView text;
    if (!attributes.ReadText(bone, inputs[NameInput].Get<Name>(), text)) {
        return false;
    }

    if (!text.IsEmpty() && !context.Spend(NameWorkCost)) {
        return false;
    }

    // 쓰는 노드로 다시 내보내도 글이 바뀌지 않는다.
    const Name made = context.MakeExactName(text, BoneKey(inputs));
    // 이름이 되지 못한 글은 이미 알렸다.
    if (made.IsNone() && !text.IsEmpty()) {
        return false;
    }

    value = made;
    return true;
}

void EvaluateGet(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const RigValueSlot& value = outputs[0];
    MoveItems(value.Type(), value.Data(), inputs[ValueInput].Data(), 1);
    const RigAttributeAccess* const attributes = context.Attributes();
    const Name name = inputs[NameInput].Get<Name>();
    if (attributes == nullptr || context.Bones() == nullptr || name.IsNone()) {
        return;
    }

    const uint32 bone = FindBone(*context.Bones(), inputs[BoneInput].Get<Name>());
    if (bone == NoBone) {
        return;
    }

    outputs[1].Get<bool>() = value.Type() == Type::Name ? ReadTextValue(context, *attributes, bone,
                                                                        inputs, value.Get<Name>())
                                                        : attributes->Read(bone, name, value);
}

// 속성은 float으로 적는다. 거짓이면 오류를 알렸다.
bool FitsFloats(RigNodeContext& context, const RigNumbers& numbers,
                const RigElementKey& bone) noexcept {
    for (uint32 index = 0; index < numbers.count; ++index) {
        const double number = numbers.values[index];
        if (!math::IsFinite(number)) {
            context.Fail(RigNodeError::NotFinite, bone);
            return false;
        }

        if (math::Abs(number) > static_cast<double>(NumericLimits<float>::Max())) {
            context.Fail(RigNodeError::InvalidValue, bone);
            return false;
        }
    }

    return true;
}

// 길이를 1로 맞춘다. 거짓이면 오류를 알렸다.
bool NormalizeRotation(RigNodeContext& context, Quatd& rotation,
                       const RigElementKey& bone) noexcept {
    const RigNumbers numbers = ReadNumbers(Type::Quaternion, &rotation);
    if (!FitsFloats(context, numbers, bone)) {
        return false;
    }

    const double length = LengthOf(numbers);
    if (!(length > NearlyZeroNumber)) {
        context.Fail(RigNodeError::InvalidValue, bone);
        return false;
    }

    rotation =
        Quatd(rotation.x / length, rotation.y / length, rotation.z / length, rotation.w / length);
    return true;
}

// 쓸 수 있는 값이면 attributes에 적는다. 못 쓰는 값은 알린다.
bool WriteValue(RigNodeContext& context, RigAttributeAccess& attributes, uint32 bone, Name name,
                const RigValueView& value, const RigElementKey& key) noexcept {
    Quatd rotation;
    Transform3d transform;
    RigValueView written = value;
    switch (value.Type()) {
    case Type::Quaternion:
        rotation = value.Get<Quatd>();
        if (!NormalizeRotation(context, rotation, key)) {
            return false;
        }

        written = RigValueView(Type::Quaternion, &rotation);
        break;
    case Type::Transform:
        transform = value.Get<Transform3d>();
        if (!FitsFloats(context, ReadNumbers(Type::Vec3, &transform.translation), key) ||
            !FitsFloats(context, ReadNumbers(Type::Vec3, &transform.scale), key) ||
            !NormalizeRotation(context, transform.rotation, key)) {
            return false;
        }

        written = RigValueView(Type::Transform, &transform);
        break;
    case Type::Int:
        break;
    default:
        if (!FitsFloats(context, ReadNumbers(value), key)) {
            return false;
        }

        break;
    }

    if (!attributes.Write(bone, name, written)) {
        context.Fail(RigNodeError::OutOfMemory, key);
        return false;
    }

    return true;
}

bool WriteTextValue(RigNodeContext& context, RigAttributeAccess& attributes, uint32 bone, Name name,
                    Name value, const RigElementKey& key) noexcept {
    if (!value.IsNone() && !context.Spend(NameWorkCost)) {
        return false;
    }

    const auto text = context.NameText(value);
    if (!text) {
        context.Fail(RigNodeError::InvalidValue, key);
        return false;
    }

    if (!attributes.WriteText(bone, name, text.Value().View())) {
        context.Fail(RigNodeError::OutOfMemory, key);
        return false;
    }

    return true;
}

void ExecuteSet(RigExecutionContext& context, const void*, Inputs inputs,
                Outputs outputs) noexcept {
    RigAttributeAccess* const attributes = context.Attributes();
    const Name name = inputs[NameInput].Get<Name>();
    if (attributes == nullptr || context.Bones() == nullptr || name.IsNone()) {
        return;
    }

    const RigElementKey key = BoneKey(inputs);
    const uint32 bone = FindBone(*context.Bones(), key.name);
    if (bone == NoBone) {
        context.Fail(RigNodeError::MissingElement, key);
        return;
    }

    const RigValueView& value = inputs[ValueInput];
    outputs[0].Get<bool>() =
        value.Type() == Type::Name
            ? WriteTextValue(context, *attributes, bone, name, value.Get<Name>(), key)
            : WriteValue(context, *attributes, bone, name, value, key);
}

constexpr StringView Category = "Hierarchy|Attributes";

constexpr RigNodeType Nodes[] = {
    WithProperties(
        PureNode("Rig.GetAnimationAttribute", "Get Animation Attribute", Category, {}, &EvaluateGet,
                 "Anim Bone Custom Data Value Load",
                 "Returns an animation attribute of the input pose, or the value that this rig "
                 "has already written in this frame. Bone is a bone of the mesh, and the root "
                 "bone when it is empty. Returns Default when there is no attribute with the "
                 "name and the type. Text comes as a name."),
        &GeneratedType<RigAttributeProperties>::Schema, &DescribeGetPins),
    WithProperties(
        ExecutionNode("Rig.SetAnimationAttribute", "Set Animation Attribute", Category, {},
                      &ExecuteSet, "Anim Bone Custom Data Value Save Store",
                      "Writes an animation attribute to the output pose. Bone is a bone of the "
                      "mesh, and the root bone when it is empty. The value does not stay for the "
                      "next frame. Success is false when the rig runs without a mesh."),
        &GeneratedType<RigAttributeProperties>::Schema, &DescribeSetPins),
};

} // namespace

} // namespace attribute_rig_nodes_file

Span<const RigNodeType> AttributeNodes() noexcept {
    return attribute_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
