#include "ControlRigAnyResolver.h"

#include <Base/NumericLimits.h>
#include <ControlRig/RigValueTraits.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigGraphSchema.h>
#include <ControlRigTools/ControlRigPinPath.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <ControlRigTools/ControlRigValueRecord.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/GraphReadView.h>
#include <Platform/PlatformMath.h>

// 잇지 않은 입력 핀의 값 편집이다. 저장하는 값은 컴파일러가 읽는 ControlRigValue다. 사원수, 변환,
// 요소, 배열은 핀에서 고치지 않고 세부 패널에서 고친다(CTR11).
namespace rocks {

namespace {

using nodegraph::GraphPinValue;
using nodegraph::GraphPinValueKind;

// EncodePinValue가 거부한 까닭이다.
enum class PinValueReject : uint32 {
    None,
    IntegerRange,
    ColorRange,
    UnknownEnumerator
};

constexpr StringView RotatorComponents[] = {"Pitch", "Yaw", "Roll"};

GraphPinValueKind PinValueKind(nodegraph::PinTypeId type) noexcept {
    if (!IsRigValuePinType(type) || IsRigArrayPinType(type) || IsRigUnknownEnumPinType(type)) {
        return GraphPinValueKind::None;
    }

    switch (RigPinValueType(type)) {
    case RigValueType::Bool:
        return GraphPinValueKind::Bool;
    case RigValueType::Int:
        return GraphPinValueKind::Integer;
    case RigValueType::Float:
        return GraphPinValueKind::Float;
    case RigValueType::Name:
        return GraphPinValueKind::Text;
    case RigValueType::Vec2:
        return GraphPinValueKind::Vector2;
    case RigValueType::Vec3:
    case RigValueType::Rotator:
        return GraphPinValueKind::Vector3;
    case RigValueType::Color:
        return GraphPinValueKind::Color;
    case RigValueType::Enum:
        return GraphPinValueKind::Enum;
    case RigValueType::Quaternion:
    case RigValueType::Transform:
    case RigValueType::Element:
    case RigValueType::PoseItem:
        break;
    }

    return GraphPinValueKind::None;
}

bool IsInt32(double value) noexcept {
    return value >= static_cast<double>(NumericLimits<int32>::Min()) &&
           value <= static_cast<double>(NumericLimits<int32>::Max()) &&
           value == static_cast<double>(static_cast<int64>(value));
}

// 적힌 수를 화면의 값으로 바꾼다. numbers가 비어 있으면 0이다. 타입의 값이 될 수 없으면 거짓이다.
bool ReadNumbers(GraphPinValueKind kind, Span<const double> numbers, GraphPinValue& out) noexcept {
    out.kind = kind;
    for (const double number : numbers) {
        if (!platform::PlatformMath::IsFinite(number)) {
            return false;
        }
    }

    const double first = numbers.IsEmpty() ? 0.0 : numbers[0];
    switch (kind) {
    case GraphPinValueKind::Bool:
        out.boolean = first != 0.0;
        return first == 0.0 || first == 1.0;
    case GraphPinValueKind::Integer:
    case GraphPinValueKind::Enum:
        if (!IsInt32(first)) {
            return false;
        }

        (kind == GraphPinValueKind::Enum ? out.enumValue : out.integer) = static_cast<int64>(first);
        return true;
    default:
        break;
    }

    for (usize index = 0; index < numbers.Size() && index < nodegraph::MaxGraphPinValueComponents;
         ++index) {
        out.components[index] = numbers[index];
    }

    return true;
}

} // namespace

Result<nodegraph::PinTypeId>
ControlRigGraphSchema::ValueTypeOf(const nodegraph::GraphPinValueQuery& query) const noexcept {
    using Found = Result<nodegraph::PinTypeId>;
    if (!IsRigAnyPinType(query.type)) {
        return Found::Success(nodegraph::PinTypeId(query.type));
    }

    const nodegraph::Graph* graph =
        query.view != nullptr ? query.view->FindGraph(query.graph) : nullptr;
    if (graph == nullptr || query.node == nullptr) {
        return Found::Success(nodegraph::PinTypeId(nodegraph::UnresolvedPinType));
    }

    ControlRigAnyType type(scratch_);
    const Optional<ControlRigPendingEdge> none{};
    if (auto resolved = ResolveControlRigAnyType(*query.view, *graph, catalog_, query.node->id,
                                                 none, scratch_, type);
        !resolved) {
        return Found::Failure(resolved.Error());
    }

    return Found::Success(type.PinType(query.node->id, query.type));
}

Result<void>
ControlRigGraphSchema::DescribePinValue(const nodegraph::GraphPinValueQuery& query,
                                        nodegraph::GraphPinValueInfo& out) const noexcept {
    if (query.node == nullptr) {
        return Result<void>::Success();
    }

    auto type = ValueTypeOf(query);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const GraphPinValueKind kind = PinValueKind(type.Value());
    if (kind == GraphPinValueKind::None) {
        return Result<void>::Success();
    }

    out.kind = kind;
    out.defaultValue.kind = kind;
    if (kind == GraphPinValueKind::Integer) {
        out.minValue = static_cast<double>(NumericLimits<int32>::Min());
        out.maxValue = static_cast<double>(NumericLimits<int32>::Max());
    } else if (kind == GraphPinValueKind::Enum) {
        out.enumEntries = catalog_.PinTypes().Enum(type.Value())->entries.View();
    } else if (RigPinValueType(type.Value()) == RigValueType::Rotator) {
        out.componentNames = RotatorComponents;
    }

    // 고아 핀과 접힌 그래프의 경계는 타입의 0이다.
    if (query.descriptor == nullptr || query.view == nullptr ||
        catalog_.Find(query.node->type) == nullptr) {
        return Result<void>::Success();
    }

    ControlRigNodePinList pins(scratch_, catalog_.PinTypes());
    if (auto collected = catalog_.CollectPins(*query.node, scratch_, pins); !collected) {
        return collected;
    }

    auto key = query.view->Registry().Names().Acquire(query.pin);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    ControlRigPinPath path;
    if (!FindControlRigPin(pins.View(), key.Value().View(), path) ||
        path.component != RigValueComponent::Whole) {
        return Result<void>::Success();
    }

    // 이름의 기본값은 노드 모듈의 정적 자료다.
    const RigValueType valueType = RigPinValueType(type.Value());
    const RigPinDefault preset = RigPinDefaultAs(pins.View()[path.pin].pin, valueType);
    const uint32 count = RigValueLayoutOf(valueType).numberCount;
    (void)ReadNumbers(kind, Span<const double>(preset.numbers, count), out.defaultValue);
    out.defaultValue.text = preset.name;
    return Result<void>::Success();
}

Result<void> ControlRigGraphSchema::DecodePinValue(const nodegraph::GraphPinValueQuery& query,
                                                   Span<const uint8> record,
                                                   GraphPinValue& out) const noexcept {
    auto type = ValueTypeOf(query);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const GraphPinValueKind kind = PinValueKind(type.Value());
    if (kind == GraphPinValueKind::None) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (query.allocator == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<double> numbers(*query.allocator);
    Array<StringView> names(*query.allocator);
    if (auto read = ReadControlRigValueRecord(record, *query.allocator, numbers, names); !read) {
        return read;
    }

    // 둘 다 비어 있으면 타입의 기본값이다.
    const bool isText = kind == GraphPinValueKind::Text;
    const usize width = isText ? 0 : RigValueLayoutOf(RigPinValueType(type.Value())).numberCount;
    const bool isEmpty = numbers.IsEmpty() && names.IsEmpty();
    if (!isEmpty && (numbers.Size() != width || names.Size() != (isText ? 1 : 0))) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (!ReadNumbers(kind, numbers.View(), out)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    out.text = names.IsEmpty() ? StringView() : names[0];
    return Result<void>::Success();
}

Result<void>
ControlRigGraphSchema::EncodePinValue(const nodegraph::GraphPinValueQuery& query,
                                      const GraphPinValue& value, Array<uint8>& out,
                                      nodegraph::GraphPinValueReject& reject) const noexcept {
    auto type = ValueTypeOf(query);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const GraphPinValueKind kind = PinValueKind(type.Value());
    if (kind == GraphPinValueKind::None) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (query.allocator == nullptr || value.kind != kind) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto refuse = [&reject](PinValueReject reason) noexcept {
        reject.reasonCode = static_cast<uint32>(reason);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    };
    double numbers[nodegraph::MaxGraphPinValueComponents] = {};
    usize count = 1;
    switch (kind) {
    case GraphPinValueKind::Bool:
        numbers[0] = value.boolean ? 1.0 : 0.0;
        break;
    case GraphPinValueKind::Integer:
        if (value.integer < NumericLimits<int32>::Min() ||
            value.integer > NumericLimits<int32>::Max()) {
            return refuse(PinValueReject::IntegerRange);
        }

        numbers[0] = static_cast<double>(value.integer);
        break;
    case GraphPinValueKind::Enum: {
        bool isFound = false;
        for (const nodegraph::GraphPinEnumEntry& entry :
             catalog_.PinTypes().Enum(type.Value())->entries) {
            isFound = isFound || entry.value == value.enumValue;
        }

        if (!isFound) {
            return refuse(PinValueReject::UnknownEnumerator);
        }

        numbers[0] = static_cast<double>(value.enumValue);
        break;
    }
    case GraphPinValueKind::Text:
        count = 0;
        break;
    default:
        count = nodegraph::GraphPinValueComponentCount(kind);
        for (usize index = 0; index < count; ++index) {
            numbers[index] = value.components[index];
            // 색은 float로 읽는다.
            if (kind == GraphPinValueKind::Color &&
                math::Abs(numbers[index]) > static_cast<double>(NumericLimits<float>::Max())) {
                return refuse(PinValueReject::ColorRange);
            }
        }

        break;
    }

    const Span<const StringView> names(&value.text, kind == GraphPinValueKind::Text ? 1 : 0);
    auto bytes =
        WriteControlRigValueRecord(Span<const double>(numbers, count), names, *query.allocator);
    return bytes ? out.TryAppend(bytes.Value().View()) : Result<void>::Failure(bytes.Error());
}

StringView ControlRigGraphSchema::PinValueRejectMessage(uint32 reasonCode) const noexcept {
    switch (static_cast<PinValueReject>(reasonCode)) {
    case PinValueReject::IntegerRange:
        return "The value is outside the range of a 32-bit integer";
    case PinValueReject::ColorRange:
        return "The color is outside the range of a float";
    case PinValueReject::UnknownEnumerator:
        return "The enumeration does not have this value";
    case PinValueReject::None:
        break;
    }

    return StringView();
}

} // namespace rocks
