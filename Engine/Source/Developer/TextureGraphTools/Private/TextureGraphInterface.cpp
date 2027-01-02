#include "TextureGraphInterface.h"

#include "TexturePinValueCodec.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphFlatten.h>
#include <NodeGraph/NodePropertyReader.h>
#include <TextureGraph/TextureGraphCall.generated.h>
#include <TextureGraph/TextureGraphCall.h>
#include <TextureGraph/TexturePinValue.generated.h>

// 그래프를 노드로 부를 때의 핀이다(Docs/Design/TextureGraph.ko.md 5.7절).
namespace rocks::texturegraph {

namespace {

// 핀 키의 앞부분이다. 저장하는 글이라 바꾸지 않는다.
StringView CallKeyPrefix(TexturePinType type, bool output) noexcept {
    if (output) {
        return "Out ";
    }

    switch (type) {
    case TexturePinType::Float:
        return "In Float ";
    case TexturePinType::Color:
        return "In Color ";
    default:
        return "In Image ";
    }
}

bool IsCallPinType(int64 type) noexcept {
    return type == static_cast<int64>(TexturePinType::Image) ||
           type == static_cast<int64>(TexturePinType::Float) ||
           type == static_cast<int64>(TexturePinType::Color);
}

// 속성을 읽을 수 없으면 InvalidArgument다(DynamicPinsFn 계약).
Result<void> CallPinsFailure(ErrorCode error) noexcept {
    return Result<void>::Failure(error == ErrorCode::OutOfMemory ? error
                                                                 : ErrorCode::InvalidArgument);
}

Result<void> AddCallPin(nodegraph::NodePropertyReader& copy, bool output, NamePool& names,
                        nodegraph::PinList& out) noexcept {
    auto name = copy.ReadText("name");
    auto type = copy.ReadInteger("type", 0);
    if (!name || !type) {
        return CallPinsFailure(!name ? name.Error() : type.Error());
    }

    if (name.Value().IsEmpty() || !IsCallPinType(type.Value())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto pinType = static_cast<TexturePinType>(type.Value());
    auto key = TextureGraphCallKey(names, pinType, output, name.Value());
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    const auto id = static_cast<nodegraph::PinTypeId>(pinType);
    return out.Add(output ? nodegraph::OutputPin(key.Value(), id, name.Value())
                          : nodegraph::InputPin(key.Value(), id, name.Value()));
}

} // namespace

Result<Name> TextureGraphCallKey(NamePool& names, TexturePinType type, bool output,
                                 StringView name) noexcept {
    SystemAllocator scratch;
    String text(scratch);
    if (auto assigned = text.TryAssign(CallKeyPrefix(type, output)); !assigned) {
        return Result<Name>::Failure(assigned.Error());
    }

    if (auto appended = text.TryAppend(name); !appended) {
        return Result<Name>::Failure(appended.Error());
    }

    return names.TryIntern(text.View());
}

Result<void> CollectTextureGraphInterface(Allocator& allocator,
                                          const TextureGraphNodeRegistry& nodes,
                                          const nodegraph::Graph& graph,
                                          Array<TextureGraphInterfacePin>& out) noexcept {
    out.Clear();
    const TextureGraphCatalog& catalog = nodes.Catalog();
    for (usize at = 0; at < graph.nodes.Size(); ++at) {
        const nodegraph::GraphNode& node = graph.nodes[at];
        const TextureNodeType* type = catalog.Find(node.type);
        const bool output = type != nullptr && type->op == TextureNodeOp::Output;
        if (type == nullptr || (!output && !IsTextureGraphInput(type->op))) {
            continue;
        }

        auto name = ReadTextureNodePin(allocator, catalog, node,
                                       output ? TextureOutputNamePin : TextureInputNamePin);
        if (!name && name.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(name.Error());
        }

        if (!name || name.Value().text.IsEmpty()) {
            continue;
        }

        TextureGraphInterfacePin pin;
        pin.name = name.Value().text;
        pin.type = output ? TexturePinType::Image : type->inputs[TextureInputDefaultPin].type;
        pin.output = output;
        pin.node = at;
        auto key = TextureGraphCallKey(nodes.Names(), pin.type, output, pin.name);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        pin.key = key.Value();
        if (auto added = out.TryPushBack(pin); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<const nodegraph::Graph*> OpenTextureGraph(Allocator& allocator,
                                                 const TextureGraphNodeRegistry& nodes,
                                                 const nodegraph::GraphDocument& document,
                                                 nodegraph::Graph& flat,
                                                 TextureGraphProblem& problem) noexcept {
    using Opened = Result<const nodegraph::Graph*>;
    const nodegraph::Graph* main = nullptr;
    for (const nodegraph::Graph& graph : document.graphs) {
        main = graph.id == document.mainGraph ? &graph : main;
    }

    if (main == nullptr || document.domain != nodes.Catalog().Domain()) {
        problem = {.kind = TextureGraphProblemKind::BadDocument};
        return Opened::Failure(ErrorCode::InvalidArgument);
    }

    Array<nodegraph::FlattenProblem> flatten(allocator);
    Array<nodegraph::FlattenedNodeOwner> owners(allocator);
    auto flattened =
        nodegraph::FlattenCollapsedGraphs(document, *main, nodes.Names(), flat, owners, flatten);
    if (!flattened) {
        return Opened::Failure(flattened.Error());
    }

    // 평가의 문제는 하나라 첫 문제의 자리를 쓴다.
    if (!flatten.IsEmpty()) {
        const nodegraph::FlattenProblem& first = flatten[0];
        problem = {.kind = first.kind == nodegraph::FlattenProblemKind::Loop
                               ? TextureGraphProblemKind::Cycle
                               : TextureGraphProblemKind::BadCollapsedNode,
                   .node = first.node};
        return Opened::Failure(ErrorCode::InvalidArgument);
    }

    return Opened::Success(flattened.Value() ? &flat : main);
}

Result<void> CollectTextureGraphCallPins(const nodegraph::DynamicPinsInput& input,
                                         nodegraph::PinList& out) noexcept {
    const Span<const uint8> bytes = input.node.properties.bytes.View();
    if (bytes.IsEmpty()) {
        return Result<void>::Success();
    }

    SystemAllocator scratch;
    auto reader = nodegraph::NodePropertyReader::Open(
        scratch, bytes, GeneratedType<TextureGraphCallProperties>::Schema());
    if (!reader) {
        return CallPinsFailure(reader.Error());
    }

    constexpr StringView Lists[] = {"inputs", "outputs"};
    for (usize list = 0; list < 2; ++list) {
        auto copies = reader.Value().OpenStructArray(Lists[list],
                                                     GeneratedType<TextureGraphCallPin>::Schema());
        if (!copies) {
            return CallPinsFailure(copies.Error());
        }

        for (usize at = 0; at < copies.Value().Count(); ++at) {
            auto copy = copies.Value().Element(at);
            if (!copy) {
                return CallPinsFailure(copy.Error());
            }

            if (auto added = AddCallPin(copy.Value(), list == 1, input.names, out); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<bool> ReadTextureGraphCallDefault(Allocator& allocator, NamePool& names,
                                         const nodegraph::GraphNode& node, Name key,
                                         nodegraph::GraphPinValue& out) noexcept {
    using Read = Result<bool>;
    // 읽을 수 없는 사본은 오류가 아니라 기본값이 없는 것이다.
    const auto missing = [](ErrorCode error) noexcept {
        return error == ErrorCode::OutOfMemory ? Read::Failure(error) : Read::Success(false);
    };
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator, node.properties.bytes.View(),
                                            GeneratedType<TextureGraphCallProperties>::Schema());
    if (!reader) {
        return missing(reader.Error());
    }

    auto copies =
        reader.Value().OpenStructArray("inputs", GeneratedType<TextureGraphCallPin>::Schema());
    if (!copies) {
        return missing(copies.Error());
    }

    for (usize at = 0; at < copies.Value().Count(); ++at) {
        auto copy = copies.Value().Element(at);
        if (!copy) {
            return missing(copy.Error());
        }

        auto name = copy.Value().ReadText("name");
        auto type = copy.Value().ReadInteger("type", 0);
        if (!name || !type) {
            return missing(!name ? name.Error() : type.Error());
        }

        const auto pinType = static_cast<TexturePinType>(type.Value());
        auto own = TextureGraphCallKey(names, pinType, false, name.Value());
        if (!own) {
            return Read::Failure(own.Error());
        }

        if (own.Value() != key) {
            continue;
        }

        auto value =
            copy.Value().OpenStruct("defaultValue", GeneratedType<TexturePinValue>::Schema());
        if (!value) {
            return missing(value.Error());
        }

        nodegraph::GraphPinValue read;
        if (auto done = ReadTexturePinFields(value.Value(), pinType, read); !done) {
            return missing(done.Error());
        }

        out = read;
        return Read::Success(true);
    }

    return Read::Success(false);
}

} // namespace rocks::texturegraph
