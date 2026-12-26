#include "AnimationValueRecord.h"

#include <AnimationGraph/AnimationGraphValue.generated.h>
#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationGraphSchema.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/Name.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyWriter.h>

// 잇지 않은 입력 핀의 값 편집이다. 저장하는 값은 컴파일러가 읽는 AnimationGraphValue다.
namespace rocks {

namespace {

using nodegraph::GraphPinValue;
using nodegraph::GraphPinValueKind;

// EncodePinValue가 거부한 까닭이다.
enum class AnimationPinValueReject : uint32 {
    None,
    FloatRange,
    IntegerRange
};

GraphPinValueKind AnimationPinValueKind(nodegraph::PinTypeId type) noexcept {
    if (type >= AnimationPinTypeCount) {
        return GraphPinValueKind::None;
    }

    switch (static_cast<AnimationPinType>(type)) {
    case AnimationPinType::Bool:
        return GraphPinValueKind::Bool;
    case AnimationPinType::Int:
        return GraphPinValueKind::Integer;
    case AnimationPinType::Float:
        return GraphPinValueKind::Float;
    case AnimationPinType::Vec2:
        return GraphPinValueKind::Vector2;
    case AnimationPinType::Vec3:
        return GraphPinValueKind::Vector3;
    case AnimationPinType::Name:
        return GraphPinValueKind::Text;
    case AnimationPinType::Pose:
    case AnimationPinType::State:
    case AnimationPinType::Transition:
        return GraphPinValueKind::None;
    }

    return GraphPinValueKind::None;
}

// 노드의 서술에 있는 핀의 기본값이다. 컴파일러가 이어지지 않은 핀에 쓰는 값과 같다.
Result<AnimationValueSlot> FindPinDefault(const AnimationNodeType& type,
                                          const nodegraph::GraphNode& node, Name pin,
                                          NamePool& names, Allocator& allocator) noexcept {
    using Found = Result<AnimationValueSlot>;
    AnimationNodePinList pins(allocator);
    if (auto collected =
            CollectAnimationNodePins(type, node.properties.bytes.View(), allocator, pins);
        !collected) {
        return Found::Failure(collected.Error());
    }

    auto key = names.Acquire(pin);
    if (!key) {
        return Found::Failure(key.Error());
    }

    for (const AnimationNodePin& each : pins.View()) {
        if (NameTextEquals(each.key, key.Value().View())) {
            return Found::Success(each.defaultValue);
        }
    }

    return Found::Success(AnimationValueSlot());
}

} // namespace

Result<void>
AnimationGraphSchema::DescribePinValue(const nodegraph::GraphPinValueQuery& query,
                                       nodegraph::GraphPinValueInfo& out) const noexcept {
    const GraphPinValueKind kind = AnimationPinValueKind(query.type);
    if (query.node == nullptr || kind == GraphPinValueKind::None) {
        return Result<void>::Success();
    }

    out.kind = kind;
    out.defaultValue.kind = kind;
    if (kind == GraphPinValueKind::Integer) {
        out.minValue = static_cast<double>(NumericLimits<int32>::Min());
        out.maxValue = static_cast<double>(NumericLimits<int32>::Max());
    }

    // 고아 핀과 접힌 그래프의 경계는 타입의 0이다.
    const AnimationNodeType* type = catalog_.Find(query.node->type);
    if (query.descriptor == nullptr || type == nullptr || query.view == nullptr) {
        return Result<void>::Success();
    }

    auto value =
        FindPinDefault(*type, *query.node, query.pin, query.view->Registry().Names(), scratch_);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    out.defaultValue.boolean = kind == GraphPinValueKind::Bool && value.Value().AsBool();
    out.defaultValue.integer = kind == GraphPinValueKind::Integer ? value.Value().AsInt() : 0;
    for (uint32 index = 0; index < nodegraph::GraphPinValueComponentCount(kind); ++index) {
        out.defaultValue.components[index] = static_cast<double>(value.Value().Component(index));
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphSchema::DecodePinValue(const nodegraph::GraphPinValueQuery& query,
                                                  Span<const uint8> record,
                                                  GraphPinValue& out) const noexcept {
    const GraphPinValueKind kind = AnimationPinValueKind(query.type);
    if (kind == GraphPinValueKind::None) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (query.allocator == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto fields = ReadAnimationValueFields(static_cast<AnimationValueType>(query.type), record,
                                           *query.allocator);
    if (!fields) {
        return Result<void>::Failure(fields.Error());
    }

    out.kind = kind;
    out.boolean = fields.Value().boolValue;
    out.integer = fields.Value().intValue;
    out.text = fields.Value().name;
    for (uint32 index = 0; index < nodegraph::GraphPinValueComponentCount(kind); ++index) {
        out.components[index] = static_cast<double>(fields.Value().components[index]);
    }

    return Result<void>::Success();
}

Result<void>
AnimationGraphSchema::EncodePinValue(const nodegraph::GraphPinValueQuery& query,
                                     const GraphPinValue& value, Array<uint8>& out,
                                     nodegraph::GraphPinValueReject& reject) const noexcept {
    const GraphPinValueKind kind = AnimationPinValueKind(query.type);
    if (kind == GraphPinValueKind::None) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (query.allocator == nullptr || value.kind != kind) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto refuse = [&reject](AnimationPinValueReject reason) noexcept {
        reject.reasonCode = static_cast<uint32>(reason);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    };
    nodegraph::NodePropertyWriter writer(*query.allocator,
                                         GeneratedType<AnimationGraphValue>::Schema());
    Result<void> written = Result<void>::Success();
    if (kind == GraphPinValueKind::Bool) {
        written = writer.WriteBool("boolValue", value.boolean);
    } else if (kind == GraphPinValueKind::Integer) {
        if (value.integer < NumericLimits<int32>::Min() ||
            value.integer > NumericLimits<int32>::Max()) {
            return refuse(AnimationPinValueReject::IntegerRange);
        }

        written = writer.WriteInteger("intValue", value.integer);
    } else if (kind == GraphPinValueKind::Text) {
        written = writer.WriteText("name", value.text);
    } else {
        constexpr StringView Fields[AnimationValueSlot::ComponentCount] = {"x", "y", "z"};
        for (uint32 index = 0; written && index < nodegraph::GraphPinValueComponentCount(kind);
             ++index) {
            const double component = value.components[index];
            // NaN도 막게 범위 안인지를 본다.
            if (!(math::Abs(component) <= static_cast<double>(NumericLimits<float>::Max()))) {
                return refuse(AnimationPinValueReject::FloatRange);
            }

            written = writer.WriteFloat(Fields[index], static_cast<float>(component));
        }
    }

    if (!written) {
        return written;
    }

    auto bytes = writer.Finish();
    return bytes ? out.TryAppend(bytes.Value().View()) : Result<void>::Failure(bytes.Error());
}

StringView AnimationGraphSchema::PinValueRejectMessage(uint32 reasonCode) const noexcept {
    switch (static_cast<AnimationPinValueReject>(reasonCode)) {
    case AnimationPinValueReject::FloatRange:
        return "The value is outside the range of a float";
    case AnimationPinValueReject::IntegerRange:
        return "The value is outside the range of a 32-bit integer";
    case AnimationPinValueReject::None:
        break;
    }

    return StringView();
}

} // namespace rocks
