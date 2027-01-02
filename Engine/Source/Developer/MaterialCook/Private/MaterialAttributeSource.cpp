#include <Core/Text/NamePool.h>
#include <MaterialCook/MaterialAttributeSource.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialPinValue.generated.h>
#include <MaterialSchema/MaterialPinValue.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks {

namespace {

constexpr StringView AttributesPinName = "Attributes";
constexpr StringView SurfacePinName = "Surface";

const nodegraph::GraphNode* FindOutputNode(const nodegraph::Graph& graph,
                                           const NamePool& names) noexcept {
    auto type = names.TryFind(material::MaterialOutputNodeTypeName);
    for (const nodegraph::GraphNode& node : graph.nodes) {
        if (type && node.type == type.Value()) {
            return &node;
        }
    }

    return nullptr;
}

bool HasEdge(const nodegraph::Graph& graph, Guid node, const NamePool& names,
             StringView pin) noexcept {
    auto name = names.TryFind(pin);
    for (const nodegraph::GraphEdge& edge : graph.edges) {
        if (name && edge.toNode == node && edge.toPin == name.Value()) {
            return true;
        }
    }

    return false;
}

LinearColor ColorOfValues(const float (&values)[4], usize count) noexcept {
    // 수 하나는 세 채널에 되풀이한다(노드 그림의 색 규칙과 같다).
    return count == 1 ? LinearColor{values[0], values[0], values[0], 1.0f}
                      : LinearColor{values[0], values[1], count > 2 ? values[2] : 0.0f, 1.0f};
}

// 핀에 적은 값이다. 읽을 수 없으면 기본값을 그대로 둔다(번역이 그 핀을 진단한다).
Result<void> ReadStoredValue(Allocator& allocator, const nodegraph::GraphNode& node,
                             const NamePool& names, StringView pin, LinearColor& out) noexcept {
    auto name = names.TryFind(pin);
    for (const nodegraph::PinValueEntry& entry : node.inputDefaults) {
        if (!name || entry.pin != name.Value()) {
            continue;
        }

        auto reader = nodegraph::NodePropertyReader::Open(
            allocator, entry.value.bytes.View(),
            GeneratedType<material::MaterialPinValue>::Schema());
        if (!reader) {
            return reader.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(reader.Error())
                                                            : Result<void>::Success();
        }

        auto x = reader.Value().ReadFloat("x", 0.0f);
        auto y = reader.Value().ReadFloat("y", 0.0f);
        auto z = reader.Value().ReadFloat("z", 0.0f);
        auto count = reader.Value().ReadInteger("componentCount", 1);
        if (x && y && z && count && count.Value() > 0) {
            const float values[4] = {x.Value(), y.Value(), z.Value(), 0.0f};
            out = ColorOfValues(values, static_cast<usize>(count.Value()));
        }

        return Result<void>::Success();
    }

    return Result<void>::Success();
}

} // namespace

Result<MaterialAttributeSource>
FindMaterialAttributeSource(Allocator& allocator, const nodegraph::GraphDocument& document,
                            const material::MaterialTraitsDesc& traits,
                            const material::MaterialNodeCatalog& catalog, const NamePool& names,
                            StringView attribute) noexcept {
    using Found = Result<MaterialAttributeSource>;
    const nodegraph::Graph* graph = nullptr;
    for (const nodegraph::Graph& each : document.graphs) {
        graph = each.id == document.mainGraph ? &each : graph;
    }

    const nodegraph::GraphNode* output = graph != nullptr ? FindOutputNode(*graph, names) : nullptr;
    const material::MaterialNodeDefinition* definition =
        output != nullptr ? catalog.Find(output->type) : nullptr;
    const material::MaterialPinDefinition* pin = nullptr;
    if (definition != nullptr) {
        for (const material::MaterialPinDefinition& each : definition->pins) {
            pin = StringView(each.key) == attribute ? &each : pin;
        }
    }

    if (pin == nullptr) {
        return Found::Failure(ErrorCode::InvalidArgument);
    }

    MaterialAttributeSource source;
    source.output = output->id;
    source.constant = ColorOfValues(pin->defaultValue.values, pin->defaultValue.componentCount);
    if (HasEdge(*graph, output->id, names, SurfacePinName)) {
        source.pin = SurfacePinName;
        return Found::Success(source);
    }

    if (traits.useMaterialAttributes) {
        source.pin = HasEdge(*graph, output->id, names, AttributesPinName) ? AttributesPinName
                                                                           : StringView();
        return Found::Success(source);
    }

    if (HasEdge(*graph, output->id, names, pin->key)) {
        source.pin = pin->key;
        return Found::Success(source);
    }

    if (auto stored = ReadStoredValue(allocator, *output, names, pin->key, source.constant);
        !stored) {
        return Found::Failure(stored.Error());
    }

    return Found::Success(source);
}

} // namespace rocks
