#include "TextureGraphInterface.h"
#include "TexturePinValueCodec.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <Meta/GeneratedType.h>
#include <Object/NativeClass.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <TextureGraph/TextureGraph.generated.h>
#include <TextureGraph/TextureGraph.h>
#include <TextureGraph/TextureGraphCall.generated.h>
#include <TextureGraph/TextureGraphCall.h>
#include <TextureGraphTools/TextureGraphCatalog.h>
#include <TextureGraphTools/TextureGraphSchema.h>

// `Texture` 도메인 schema다(Docs/Design/TextureGraph.ko.md 4장).
namespace rocks::texturegraph {

namespace {

using nodegraph::GraphPinValue;
using nodegraph::GraphPinValueKind;

// 핀 타입 표다(색인 = TexturePinType 값).
constexpr nodegraph::PinTypeInfo TexturePinTypeInfos[] = {
    {"Image"}, {"Float"},   {"Color"},    {"Vector2"}, {"Integer"},  {"Enum"},
    {"Text"},  {"Texture"}, {"Settings"}, {"Graph"},   {"Material"}, {"MaterialFunction"}};
static_assert(sizeof(TexturePinTypeInfos) / sizeof(TexturePinTypeInfos[0]) == TexturePinTypeCount,
              "every texture pin type needs a name");

const nodegraph::PinTypeTable TexturePinTypes{
    Span<const nodegraph::PinTypeInfo>(TexturePinTypeInfos)};

// 새 그래프의 Output 노드가 놓이는 가로 위치(캔버스 단위)다.
constexpr float DefaultOutputX = 400.0f;

// CanConnect의 거부 사유다(0은 없음).
enum class ConnectReject : uint32 {
    None,
    Cycle,
    TypeMismatch
};

// EncodePinValue의 거부 사유다(0은 없음).
enum class ValueReject : uint32 {
    None,
    FloatRange,
    OutOfRange,
    UnknownEntry
};

// from 출력을 to 입력이 받는지다. 공통 층이 아는 같은 형식과 wildcard는 묻지 않는다.
bool AcceptsAsImage(nodegraph::PinTypeId from, nodegraph::PinTypeId to) noexcept {
    return to == static_cast<nodegraph::PinTypeId>(TexturePinType::Image) &&
           (from == static_cast<nodegraph::PinTypeId>(TexturePinType::Float) ||
            from == static_cast<nodegraph::PinTypeId>(TexturePinType::Color));
}

// 핀 값이 표의 범위와 항목 안인지다.
ValueReject CheckValue(const TextureNodePin& pin, const GraphPinValue& value) noexcept {
    if (value.kind == GraphPinValueKind::Enum) {
        for (const nodegraph::GraphPinEnumEntry& entry : pin.entries) {
            if (entry.value == value.enumValue) {
                return ValueReject::None;
            }
        }

        return ValueReject::UnknownEntry;
    }

    const auto minimum = static_cast<double>(pin.minValue);
    const auto maximum = static_cast<double>(pin.maxValue);
    if (value.kind == GraphPinValueKind::Integer) {
        const auto number = static_cast<double>(value.integer);
        return number >= minimum && number <= maximum ? ValueReject::None : ValueReject::OutOfRange;
    }

    for (uint32 at = 0; at < nodegraph::GraphPinValueComponentCount(value.kind); ++at) {
        const double component = value.components[at];
        // NaN도 막게 범위 안인지를 본다.
        if (!(math::Abs(component) <= static_cast<double>(NumericLimits<float>::Max()))) {
            return ValueReject::FloatRange;
        }

        if (pin.HasRange() && !(component >= minimum && component <= maximum)) {
            return ValueReject::OutOfRange;
        }
    }

    return ValueReject::None;
}

bool IsTexturePinType(nodegraph::PinTypeId type) noexcept {
    return type < TexturePinTypeCount;
}

} // namespace

TextureGraphSchema::TextureGraphSchema(const TextureGraphCatalog& catalog,
                                       Allocator& scratch) noexcept
    : catalog_(catalog), scratch_(scratch) {
}

Name TextureGraphSchema::Domain() const noexcept {
    return catalog_.Domain();
}

const nodegraph::PinTypeTable& TextureGraphSchema::PinTypes() const noexcept {
    return TexturePinTypes;
}

nodegraph::ConnectVerdict
TextureGraphSchema::CanConnect(const nodegraph::GraphReadView& view,
                               const nodegraph::ConnectQuery& query) const noexcept {
    nodegraph::ConnectVerdict verdict;
    if (query.graph == nullptr || query.fromPin == nullptr || query.toPin == nullptr) {
        return verdict;
    }

    auto cycle = nodegraph::WouldCreateCycle(*query.graph, query.from, query.to, scratch_);
    if (!cycle || cycle.Value()) {
        verdict.reasonCode = static_cast<uint32>(ConnectReject::Cycle);
        return verdict;
    }

    if (query.fromPin->kind == query.toPin->kind &&
        AcceptsAsImage(query.fromPin->type, query.toPin->type)) {
        verdict.action = query.toEdgeCount >= query.toPin->maxEdges
                             ? nodegraph::ConnectAction::MakeReplacingInput
                             : nodegraph::ConnectAction::Make;
        return verdict;
    }

    verdict = GraphSchema::CanConnect(view, query);
    if (verdict.action == nodegraph::ConnectAction::Deny) {
        verdict.reasonCode = static_cast<uint32>(ConnectReject::TypeMismatch);
    }

    return verdict;
}

StringView TextureGraphSchema::ConnectReasonMessage(uint32 reasonCode) const noexcept {
    switch (static_cast<ConnectReject>(reasonCode)) {
    case ConnectReject::Cycle:
        return "The connection would create a loop";
    case ConnectReject::TypeMismatch:
        return "The input does not accept this type";
    default:
        return StringView();
    }
}

Result<void>
TextureGraphSchema::CreateDefaultNodes(nodegraph::GraphRole role, uint32 /*domainRole*/, Guid graph,
                                       nodegraph::GraphIdSource& ids,
                                       nodegraph::GraphCommandList& out) const noexcept {
    if (role != nodegraph::GraphRole::Main) {
        return Result<void>::Success();
    }

    if (catalog_.OutputType().IsNone()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto id = ids.Next();
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    nodegraph::GraphNode node(scratch_);
    node.id = id.Value();
    node.type = catalog_.OutputType();
    node.typeSchemaVersion = TextureNodeVersion;
    nodegraph::NodeLayout layout(scratch_);
    layout.node = node.id;
    layout.position = Vec2(DefaultOutputX, 0.0f);
    return out.AddNode(graph, node, layout);
}

Result<void> TextureGraphSchema::DescribeNodeTitle(const nodegraph::GraphReadView& /*view*/,
                                                   const nodegraph::GraphNode& node,
                                                   Allocator& allocator,
                                                   nodegraph::GraphNodeTitle& out) const noexcept {
    if (node.type.IsNone() || node.type != catalog_.OutputType()) {
        return Result<void>::Success();
    }

    const nodegraph::PinValueEntry* stored =
        nodegraph::FindInputDefault(node, catalog_.InputKey(node.type, TextureOutputNamePin));
    if (stored == nullptr) {
        return Result<void>::Success();
    }

    GraphPinValue value;
    auto read =
        ReadTexturePinValue(allocator, TexturePinType::Text, stored->value.bytes.View(), value);
    if (!read) {
        // 읽을 수 없는 이름은 오류가 아니라 종류 이름이다.
        return read.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(read.Error())
                                                      : Result<void>::Success();
    }

    return out.name.TryAssign(value.text);
}

Result<void>
TextureGraphSchema::DescribePinValue(const nodegraph::GraphPinValueQuery& query,
                                     nodegraph::GraphPinValueInfo& out) const noexcept {
    if (query.node == nullptr || !IsTexturePinType(query.type)) {
        return Result<void>::Success();
    }

    const auto type = static_cast<TexturePinType>(query.type);
    out.kind = TexturePinValueKind(type);
    out.defaultValue.kind = out.kind;
    if (type == TexturePinType::Texture) {
        out.assetType = ObjectTypeIdOf<Texture2D>();
    } else if (type == TexturePinType::Graph) {
        out.assetType = ObjectTypeIdOf<TextureGraph>();
    } else if (type == TexturePinType::Material) {
        out.assetType = ObjectTypeIdOf<MaterialBase>();
    } else if (type == TexturePinType::MaterialFunction) {
        out.assetType = ObjectTypeIdOf<MaterialFunction>();
    }

    // 고아 핀과 하위 그래프 경계 핀은 형식의 0이다.
    const TextureNodePin* pin = catalog_.FindInput(query.node->type, query.pin);
    if (pin == nullptr) {
        return DescribeCallPin(query, out);
    }

    out.defaultValue = DefaultTexturePinValue(*pin);
    out.enumEntries = pin->entries;
    if (pin->HasRange()) {
        out.minValue = static_cast<double>(pin->minValue);
        out.maxValue = static_cast<double>(pin->maxValue);
    }

    return Result<void>::Success();
}

Result<void> TextureGraphSchema::DescribeCallPin(const nodegraph::GraphPinValueQuery& query,
                                                 nodegraph::GraphPinValueInfo& out) const noexcept {
    const TextureNodeType* type = catalog_.Find(query.node->type);
    if (type == nullptr || type->op != TextureNodeOp::Graph || query.view == nullptr) {
        return Result<void>::Success();
    }

    auto read = ReadTextureGraphCallDefault(scratch_, query.view->Registry().Names(), *query.node,
                                            query.pin, out.defaultValue);
    return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
}

Result<void> TextureGraphSchema::WriteNewNodeProperties(const nodegraph::GraphReadView& /*view*/,
                                                        const nodegraph::NodeTypeDescriptor& type,
                                                        nodegraph::GraphIdSource* /*ids*/,
                                                        Allocator& allocator,
                                                        Array<uint8>& out) const noexcept {
    out.Clear();
    if (type.propertiesStruct == Guid{}) {
        return Result<void>::Success();
    }

    nodegraph::NodePropertyWriter writer(allocator,
                                         GeneratedType<TextureGraphCallProperties>::Schema());
    auto bytes = writer.Finish();
    return bytes ? out.TryAppend(bytes.Value().View()) : Result<void>::Failure(bytes.Error());
}

Result<void> TextureGraphSchema::DecodePinValue(const nodegraph::GraphPinValueQuery& query,
                                                Span<const uint8> record,
                                                GraphPinValue& out) const noexcept {
    if (!IsTexturePinType(query.type)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (query.allocator == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return ReadTexturePinValue(*query.allocator, static_cast<TexturePinType>(query.type), record,
                               out);
}

Result<void>
TextureGraphSchema::EncodePinValue(const nodegraph::GraphPinValueQuery& query,
                                   const GraphPinValue& value, Array<uint8>& out,
                                   nodegraph::GraphPinValueReject& reject) const noexcept {
    if (!IsTexturePinType(query.type)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const auto type = static_cast<TexturePinType>(query.type);
    if (query.allocator == nullptr || query.node == nullptr ||
        value.kind != TexturePinValueKind(type)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (const TextureNodePin* pin = catalog_.FindInput(query.node->type, query.pin);
        pin != nullptr) {
        if (const ValueReject reason = CheckValue(*pin, value); reason != ValueReject::None) {
            reject.reasonCode = static_cast<uint32>(reason);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return WriteTexturePinValue(*query.allocator, type, value, out);
}

StringView TextureGraphSchema::PinValueRejectMessage(uint32 reasonCode) const noexcept {
    switch (static_cast<ValueReject>(reasonCode)) {
    case ValueReject::FloatRange:
        return "The value is outside the range of a float";
    case ValueReject::OutOfRange:
        return "The value is outside the range of this input";
    case ValueReject::UnknownEntry:
        return "The value is not one of the choices of this input";
    default:
        return StringView();
    }
}

} // namespace rocks::texturegraph
