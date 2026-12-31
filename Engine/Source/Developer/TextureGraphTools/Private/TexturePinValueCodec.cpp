#include "TexturePinValueCodec.h"

#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <TextureGraph/TexturePinValue.generated.h>
#include <TextureGraph/TexturePinValue.h>

// 핀 값과 저장 Record 사이의 변환이다(Docs/Design/TextureGraph.ko.md 4.3절).
namespace rocks::texturegraph {

namespace {

using nodegraph::GraphPinValue;
using nodegraph::GraphPinValueKind;

constexpr StringView ComponentFields[nodegraph::MaxGraphPinValueComponents] = {"x", "y", "z", "w"};
constexpr StringView IntegerField = "integerValue";
constexpr StringView TextField = "textValue";
constexpr StringView AssetField = "textureAsset";

Result<void> ReadFields(nodegraph::NodePropertyReader& reader, GraphPinValue& out) noexcept {
    switch (out.kind) {
    case GraphPinValueKind::Integer:
    case GraphPinValueKind::Enum: {
        auto read = reader.ReadInteger(IntegerField, 0);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        (out.kind == GraphPinValueKind::Integer ? out.integer : out.enumValue) = read.Value();
        return Result<void>::Success();
    }
    case GraphPinValueKind::Text: {
        auto read = reader.ReadText(TextField);
        out.text = read ? read.Value() : StringView();
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }
    case GraphPinValueKind::Asset: {
        auto read = reader.ReadGuid(AssetField, Guid{});
        out.asset = read ? read.Value() : Guid{};
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }
    default:
        break;
    }

    for (uint32 at = 0; at < nodegraph::GraphPinValueComponentCount(out.kind); ++at) {
        auto read = reader.ReadFloat(ComponentFields[at], 0.0f);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        out.components[at] = static_cast<double>(read.Value());
    }

    return Result<void>::Success();
}

} // namespace

GraphPinValueKind TexturePinValueKind(TexturePinType type) noexcept {
    switch (type) {
    case TexturePinType::Image:
    case TexturePinType::Color:
        return GraphPinValueKind::Color;
    case TexturePinType::Float:
        return GraphPinValueKind::Float;
    case TexturePinType::Vector2:
        return GraphPinValueKind::Vector2;
    case TexturePinType::Integer:
        return GraphPinValueKind::Integer;
    case TexturePinType::Enum:
        return GraphPinValueKind::Enum;
    case TexturePinType::Text:
        return GraphPinValueKind::Text;
    case TexturePinType::Texture:
    case TexturePinType::Graph:
    case TexturePinType::Material:
    case TexturePinType::MaterialFunction:
        return GraphPinValueKind::Asset;
    case TexturePinType::Settings:
        break;
    }

    return GraphPinValueKind::None;
}

GraphPinValue DefaultTexturePinValue(const TextureNodePin& pin) noexcept {
    GraphPinValue value;
    value.kind = TexturePinValueKind(pin.type);
    value.integer = pin.integer;
    value.enumValue = pin.integer;
    value.text = pin.text;
    value.components[0] = static_cast<double>(pin.value.r);
    value.components[1] = static_cast<double>(pin.value.g);
    value.components[2] = static_cast<double>(pin.value.b);
    value.components[3] = static_cast<double>(pin.value.a);
    return value;
}

Result<void> ReadTexturePinFields(nodegraph::NodePropertyReader& reader, TexturePinType type,
                                  GraphPinValue& out) noexcept {
    out = GraphPinValue{};
    out.kind = TexturePinValueKind(type);
    return ReadFields(reader, out);
}

Result<GraphPinValue> ReadTextureNodePin(Allocator& allocator, const TextureGraphCatalog& catalog,
                                         const nodegraph::GraphNode& node, usize pin) noexcept {
    using Read = Result<GraphPinValue>;
    const Name key = catalog.InputKey(node.type, pin);
    const TextureNodePin& description = *catalog.FindInput(node.type, key);
    GraphPinValue value = DefaultTexturePinValue(description);
    const nodegraph::PinValueEntry* stored = nodegraph::FindInputDefault(node, key);
    if (stored == nullptr) {
        return Read::Success(value);
    }

    auto read = ReadTexturePinValue(allocator, description.type, stored->value.bytes.View(), value);
    return read ? Read::Success(value) : Read::Failure(read.Error());
}

Result<void> ReadTexturePinValue(Allocator& allocator, TexturePinType type,
                                 Span<const uint8> record, GraphPinValue& out) noexcept {
    auto reader = nodegraph::NodePropertyReader::Open(allocator, record,
                                                      GeneratedType<TexturePinValue>::Schema());
    Result<void> read = reader ? ReadTexturePinFields(reader.Value(), type, out)
                               : Result<void>::Failure(reader.Error());
    if (!read && read.Error() != ErrorCode::OutOfMemory) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return read;
}

Result<void> WriteTexturePinValue(Allocator& allocator, TexturePinType type,
                                  const GraphPinValue& value, Array<uint8>& out) noexcept {
    nodegraph::NodePropertyWriter writer(allocator, GeneratedType<TexturePinValue>::Schema());
    const GraphPinValueKind kind = TexturePinValueKind(type);
    Result<void> written = Result<void>::Success();
    switch (kind) {
    case GraphPinValueKind::Integer:
        written = writer.WriteInteger(IntegerField, value.integer);
        break;
    case GraphPinValueKind::Enum:
        written = writer.WriteInteger(IntegerField, value.enumValue);
        break;
    case GraphPinValueKind::Text:
        written = writer.WriteText(TextField, value.text);
        break;
    case GraphPinValueKind::Asset:
        written = writer.WriteGuid(AssetField, value.asset);
        break;
    default:
        for (uint32 at = 0; at < nodegraph::GraphPinValueComponentCount(kind) && written; ++at) {
            written =
                writer.WriteFloat(ComponentFields[at], static_cast<float>(value.components[at]));
        }
        break;
    }

    if (!written) {
        return written;
    }

    auto bytes = writer.Finish();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    // 결과의 allocator는 부르는 쪽 배열의 것이다.
    return out.TryAppend(bytes.Value().View());
}

} // namespace rocks::texturegraph
