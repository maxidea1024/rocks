#include "RigDebugText.h"

#include "RigNameText.h"
#include "RigNumbers.h"

#include <ControlRig/RigPoseItem.h>
#include <ControlRig/RigValueTraits.h>
#include <Core/Math/Rotator.h>
#include <Core/Text/NamePool.h>

namespace rocks::rig_nodes {

namespace {

// 수 하나는 그대로, 여럿은 괄호로 묶는다.
void AppendNumbers(const RigNumbers& numbers, StringBuilderBase& out) noexcept {
    const bool isGroup = numbers.count > 1;
    (void)out.TryAppend(isGroup ? StringView("(") : StringView());
    for (uint32 index = 0; index < numbers.count; ++index) {
        // 음수인 0이 -0으로 보이지 않게 한다.
        const double number = numbers.values[index] == 0.0 ? 0.0 : numbers.values[index];
        (void)out.TryAppendFormat("{}{:.6g}", index == 0 ? StringView() : StringView(", "), number);
    }

    (void)out.TryAppend(isGroup ? StringView(")") : StringView());
}

template <typename T>
void AppendPart(StringView label, const T& value, StringBuilderBase& out) noexcept {
    (void)out.TryAppend(label);
    AppendNumbers(ReadNumbers(RigValueTraits<T>::Type, &value), out);
}

// 사원수는 눈으로 읽을 수 없어 도로 적는다. 회전이 아닌 사원수는 Q를 붙여 그대로 보인다.
void AppendRotation(StringView label, const Quatd& value, StringBuilderBase& out) noexcept {
    if (const auto angles = Rotator<double>::TryFromQuaternion(value)) {
        AppendPart(label, angles.Value(), out);
    } else {
        AppendPart("Q ", value, out);
    }
}

void AppendTransform(const Transform3d& value, StringBuilderBase& out) noexcept {
    AppendPart("T ", value.translation, out);
    (void)out.TryAppend(" ");
    AppendRotation("R ", value.rotation, out);
    AppendPart(" S ", value.scale, out);
}

void AppendElement(RigNodeContext& context, const RigElementKey& key,
                   StringBuilderBase& out) noexcept {
    constexpr StringView Kinds[RigElementKeyKindCount] = {"Bone ",  "Pivot ",  "Control ",
                                                          "Curve ", "Socket ", "Connector "};
    const uint32 kind = static_cast<uint32>(key.kind);
    (void)out.TryAppend(kind < RigElementKeyKindCount ? Kinds[kind] : StringView("? "));
    AppendDebugName(context, key.name, out);
}

} // namespace

void AppendDebugName(RigNodeContext& context, Name name, StringBuilderBase& out) noexcept {
    if (name.IsNone()) {
        (void)out.TryAppend("None");
        return;
    }

    if (!context.Spend(NameWorkCost)) {
        return;
    }

    const auto text = context.NameText(name);
    if (text) {
        (void)out.TryAppend(text.Value().View());
    } else {
        context.Fail(RigNodeError::InvalidValue);
    }
}

void AppendDebugValue(RigNodeContext& context, const RigValueView& value,
                      StringBuilderBase& out) noexcept {
    switch (value.Type()) {
    case RigValueType::Bool:
        (void)out.TryAppend(value.Get<bool>() ? StringView("true") : StringView("false"));
        break;
    case RigValueType::Int:
    case RigValueType::Enum:
        (void)out.TryAppendFormat("{}", value.Get<int32>());
        break;
    case RigValueType::Name:
        AppendDebugName(context, value.Get<Name>(), out);
        break;
    case RigValueType::Quaternion:
        AppendRotation("", value.Get<Quatd>(), out);
        break;
    case RigValueType::Transform:
        AppendTransform(value.Get<Transform3d>(), out);
        break;
    case RigValueType::Element:
        AppendElement(context, value.Get<RigElementRef>().key, out);
        break;
    case RigValueType::PoseItem: {
        const auto& item = value.Get<RigPoseItem>();
        AppendElement(context, item.element.key, out);
        (void)out.TryAppend(" Local ");
        AppendTransform(item.local, out);
        (void)out.TryAppend(" Global ");
        AppendTransform(item.global, out);
        if (item.hasCurveValue) {
            AppendPart(" Value ", item.curveValue, out);
        }

        break;
    }
    default:
        AppendNumbers(ReadNumbers(value), out);
        break;
    }
}

} // namespace rocks::rig_nodes
