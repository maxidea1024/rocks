#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialCheckGraph.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks::editor {

MaterialCheckGraph::MaterialCheckGraph(Allocator& allocator, const MaterialCookCatalog& catalog,
                                       NamePool& names, nodegraph::GraphDocument& graph,
                                       nodegraph::GraphDocumentLayout& layout) noexcept
    : allocator_(allocator), catalog_(catalog), names_(names), graph_(graph), layout_(layout) {
}

Result<void> MaterialCheckGraph::AddNode(StringView type, Guid id, Vec2 place,
                                         const PropertyWrite& write) noexcept {
    if (graph_.graphs.IsEmpty() || layout_.graphs.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto typeName = names_.TryIntern(type);
    if (!typeName) {
        return Result<void>::Failure(typeName.Error());
    }

    const material::MaterialNodeDefinition* definition = catalog_.Catalog().Find(typeName.Value());
    if (definition == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    nodegraph::GraphNode node(graph_.graphs.GetAllocator());
    node.id = id;
    node.type = typeName.Value();
    node.typeSchemaVersion = 1;
    if (definition->propertiesSchema != nullptr) {
        nodegraph::NodePropertyWriter writer(allocator_, definition->propertiesSchema());
        if (write.IsBound()) {
            if (auto written = write.Execute(writer); !written) {
                return written;
            }
        }

        auto bytes = writer.Finish();
        if (!bytes) {
            return Result<void>::Failure(bytes.Error());
        }

        if (auto copied = node.properties.bytes.TryAppend(bytes.Value().View()); !copied) {
            return copied;
        }
    }

    nodegraph::NodeLayout layout(layout_.graphs.GetAllocator());
    layout.node = id;
    layout.position = place;
    if (auto added = graph_.graphs[0].nodes.TryPushBack(Move(node)); !added) {
        return added;
    }

    return layout_.graphs[0].nodes.TryPushBack(Move(layout));
}

Result<void> MaterialCheckGraph::AddParameter(StringView type, StringView name, Guid id, Vec2 place,
                                              const PropertyWrite& write) noexcept {
    // 이 호출 동안만 불린다.
    const struct {
        StringView name;
        Guid id;
        const PropertyWrite& write;
    } parameter{name, id, write};
    return AddNode(
        type, id, place,
        PropertyWrite::CreateLambda([&parameter](nodegraph::NodePropertyWriter& out) noexcept {
            Result<void> written = out.WriteText("parameterName", parameter.name);
            if (written) {
                written = out.WriteGuid("parameterId", parameter.id);
            }

            return written && parameter.write.IsBound() ? parameter.write.Execute(out)
                                                        : Move(written);
        }));
}

Result<void> MaterialCheckGraph::Connect(Guid from, StringView fromPin, Guid to,
                                         StringView toPin) noexcept {
    auto fromName = names_.TryIntern(fromPin);
    auto toName = names_.TryIntern(toPin);
    if (!fromName || !toName) {
        return Result<void>::Failure(!fromName ? fromName.Error() : toName.Error());
    }

    if (graph_.graphs.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    nodegraph::GraphEdge edge;
    edge.fromNode = from;
    edge.fromPin = fromName.Value();
    edge.toNode = to;
    edge.toPin = toName.Value();
    return graph_.graphs[0].edges.TryPushBack(edge);
}

Result<void> MaterialCheckGraph::WriteColor(nodegraph::NodePropertyWriter& out, StringView field,
                                            const LinearColor& color) const noexcept {
    const TypeSchema& schema = GeneratedType<LinearColor>::Schema();
    nodegraph::NodePropertyWriter record(allocator_, schema);
    const struct {
        StringView field;
        float value;
    } channels[] = {{"r", color.r}, {"g", color.g}, {"b", color.b}, {"a", color.a}};
    for (const auto& channel : channels) {
        if (auto written = record.WriteFloat(channel.field, channel.value); !written) {
            return written;
        }
    }

    auto bytes = record.Finish();
    return bytes ? out.WriteRecord(field, schema, bytes.Value().View())
                 : Result<void>::Failure(bytes.Error());
}

Result<void> MaterialCheckGraph::WriteAsset(nodegraph::NodePropertyWriter& out, StringView field,
                                            AssetId asset) const noexcept {
    const TypeSchema& schema = GeneratedType<material::MaterialAssetReference>::Schema();
    nodegraph::NodePropertyWriter reference(allocator_, schema);
    if (auto written = reference.WriteGuid("assetId", asset.value); !written) {
        return written;
    }

    auto bytes = reference.Finish();
    return bytes ? out.WriteRecord(field, schema, bytes.Value().View())
                 : Result<void>::Failure(bytes.Error());
}

Guid MaterialCheckGraph::FindNode(StringView type, bool isLowest) const noexcept {
    const auto name = names_.TryIntern(type);
    if (!name || graph_.graphs.IsEmpty() || layout_.graphs.IsEmpty()) {
        return Guid{};
    }

    Guid found{};
    float place = 0;
    for (const nodegraph::GraphNode& node : graph_.graphs[0].nodes) {
        if (!(node.type == name.Value())) {
            continue;
        }

        float y = 0;
        for (const nodegraph::NodeLayout& at : layout_.graphs[0].nodes) {
            if (at.node == node.id) {
                y = at.position.y;
            }
        }

        if (found == Guid{} || (isLowest ? y > place : y < place)) {
            found = node.id;
            place = y;
        }
    }

    return found;
}

Result<void> MaterialCheckGraph::Finish() noexcept {
    return nodegraph::CanonicalizeGraphDocument(graph_, &layout_, names_, allocator_);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
