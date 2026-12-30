#pragma once

#include "../Private/GraphTools/MaterialNodeDraft.h"
#include "../Private/GraphTools/MaterialUnusedNodes.h"
#include "MaterialNodeAssetsTestBench.h"

#include <Base/Compiler.h>
#include <Core/Memory/SharedPtr.h>
#include <GraphView/GraphMutatorModel.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/Nodes/Utility/NamedRerouteUsageProperties.generated.h>
#include <MaterialSchema/Nodes/Utility/NamedRerouteUsageProperties.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <TestSupport/Test.h>

// 머티리얼 그래프 도구 시험의 문서와 모델이다(Docs/Design/MaterialEditor 13장).
#if ROCKS_WITH_EDITOR_DATA

namespace material_graph_tools_test {

using namespace material_node_assets_test;
using editor::BuildMaterialCleanUp;
using editor::GraphMutatorModel;
using editor::GraphViewModel;

inline constexpr StringView ColorType = "Material.Constant3";
inline constexpr StringView SumType = "Material.Add";
inline constexpr StringView TangentType = "Material.TangentOutput";
inline constexpr StringView DeclarationType = "Material.NamedRerouteDeclaration";
inline constexpr StringView UsageType = "Material.NamedRerouteUsage";
inline constexpr StringView SampleType = "Material.TextureSample";
inline constexpr StringView ObjectType = "Material.TextureObject";
inline constexpr StringView AbsentType = "Material.NoSuchNode";
inline constexpr StringView TextureField = "texture";

inline constexpr Guid ToolNode(uint64 id) noexcept {
    return Guid{0x4754, id};
}

inline constexpr Guid InnerGraph{0x4755, 1};
inline constexpr Guid SecondInnerGraph{0x4755, 2};
inline constexpr Guid ThirdInnerGraph{0x4755, 3};

// 문서를 바로 채운 뒤 모델로 연다. 그래프 0이 주 그래프다.
struct GraphToolsBench {
    GraphToolsBench() noexcept : document(nodes.env.allocator), layout(nodes.env.allocator) {
        document.domain = nodes.Intern(rocks::material::MaterialDomainName);
        document.mainGraph = NodeAssetsGraph;
        ok = nodes.ok && AddGraph(NodeAssetsGraph, GraphRole::Main, Guid{});
    }

    bool AddGraph(Guid id, GraphRole role, Guid owner) noexcept {
        Graph graph(nodes.env.allocator);
        graph.id = id;
        graph.role = role;
        graph.ownerNode = owner;
        GraphLayout place(nodes.env.allocator);
        place.graph = id;
        return document.graphs.TryPushBack(Move(graph)) && layout.graphs.TryPushBack(Move(place));
    }

    bool Add(usize graph, Guid id, Name type, Span<const uint8> properties) noexcept {
        GraphNode node(nodes.env.allocator);
        node.id = id;
        node.type = type;
        node.typeSchemaVersion = 1;
        NodeLayout place(nodes.env.allocator);
        place.node = id;
        return node.properties.bytes.TryAppend(properties) &&
               document.graphs[graph].nodes.TryPushBack(Move(node)) &&
               layout.graphs[graph].nodes.TryPushBack(Move(place));
    }

    // 속성이 기본값인 노드를 더한다.
    bool Add(usize graph, Guid id, StringView type) noexcept {
        const Name name = nodes.Intern(type);
        const bool isMaterial = nodes.catalog.Catalog().Find(name) != nullptr;
        const Array<uint8> properties =
            isMaterial ? nodes.Record(type) : Array<uint8>(nodes.env.allocator);
        return Add(graph, id, name, properties.View());
    }

    // 접은 노드 owner와 그 안의 경계 노드 둘(입력 In, 출력 Out)을 더한다.
    bool AddCollapsed(Guid graphId, Guid owner, Guid input, Guid output) noexcept {
        const NodeTypeRegistry& registry = nodes.catalog.Registry();
        GraphBoundaryPin in;
        in.key = nodes.Intern("In");
        in.type = nodes.Intern("Float3");
        GraphBoundaryPin out = in;
        out.key = nodes.Intern("Out");
        const usize graph = document.graphs.Size();
        return Add(0, owner, registry.CollapsedType(), {}) &&
               AddGraph(graphId, GraphRole::Collapsed, owner) &&
               document.graphs[graph].inputs.TryPushBack(in) &&
               document.graphs[graph].outputs.TryPushBack(out) &&
               Add(graph, input, registry.GraphInputType(), {}) &&
               Add(graph, output, registry.GraphOutputType(), {});
    }

    bool AddUsage(usize graph, Guid id, Guid declaration) noexcept {
        NodePropertyWriter writer(
            nodes.env.allocator,
            GeneratedType<rocks::material::NamedRerouteUsageProperties>::Schema());
        auto bytes = writer.WriteGuid("declaration", declaration)
                         ? writer.Finish()
                         : Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
        return bytes && Add(graph, id, nodes.Intern(UsageType), bytes.Value().View());
    }

    bool Wire(usize graph, Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        return document.graphs[graph]
            .edges
            .TryPushBack(
                NodeAssetsBench::Edge(from, nodes.Intern(fromPin), to, nodes.Intern(toPin)))
            .IsOk();
    }

    // 주 그래프다. Open이 그래프를 id의 차례로 놓으므로 번호는 접은 그래프가 있으면 0이 아니다.
    const Graph& Main() const noexcept {
        for (const Graph& graph : document.graphs) {
            if (graph.id == NodeAssetsGraph) {
                return graph;
            }
        }

        return document.graphs[0];
    }

    // id 노드에 종류에서 사라진 key 핀을 남긴다. 그 핀에 연결 하나를 이어야 문서가 맞다.
    bool Retain(Guid id, StringView key, PinDirection direction) noexcept {
        for (GraphNode& node : document.graphs[0].nodes) {
            if (node.id == id) {
                RetainedPin pin(nodes.env.allocator);
                pin.key = nodes.Intern(key);
                pin.direction = direction;
                return node.retainedPins.TryPushBack(Move(pin)).IsOk();
            }
        }

        return false;
    }

    bool Open() noexcept {
        Allocator& allocator = nodes.env.allocator;
        if (!CanonicalizeGraphDocument(document, &layout, nodes.env.names, allocator)) {
            return false;
        }

        auto made = GraphMutatorModel::TryMake(allocator, document, layout,
                                               nodes.catalog.MutableRegistry(), nodes.ids);
        CHECK(made);
        if (!made) {
            return false;
        }

        model = Move(made.Value());
        return true;
    }

    // 쓰이지 않는 노드를 지우고 그 수를 준다(실패는 IndexNone).
    usize CleanUp() noexcept {
        GraphCommandList list(nodes.env.allocator);
        usize count = IndexNone;
        {
            auto read = model->Read();
            const Result<usize> removed =
                read ? BuildMaterialCleanUp(read.Value().View(), nodes.catalog, nodes.env.allocator,
                                            list)
                     : Result<usize>::Failure(read.Error());
            count = removed ? removed.Value() : IndexNone;
        }

        const bool runs = count != 0 && count != IndexNone;
        return !runs || model->Execute(list, Text(Invariant("Clean"))).IsSuccess() ? count
                                                                                   : IndexNone;
    }

    bool Has(Guid id) const noexcept {
        for (const Graph& graph : document.graphs) {
            for (const GraphNode& node : graph.nodes) {
                if (node.id == id) {
                    return true;
                }
            }
        }

        return false;
    }

    usize Count() const noexcept {
        usize count = 0;
        for (const Graph& graph : document.graphs) {
            count += graph.nodes.Size();
        }

        return count;
    }

    // 주 그래프의 노드다(없으면 null).
    const GraphNode* Find(Guid id) const noexcept {
        for (const GraphNode& node : Main().nodes) {
            if (node.id == id) {
                return &node;
            }
        }

        return nullptr;
    }

    // 주 그래프에 그 연결이 있는지다.
    bool HasWire(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        const Name output = nodes.Intern(fromPin);
        const Name input = nodes.Intern(toPin);
        for (const GraphEdge& edge : Main().edges) {
            if (edge.fromNode == from && edge.fromPin == output && edge.toNode == to &&
                edge.toPin == input) {
                return true;
            }
        }

        return false;
    }

    // 그래프를 고치는 명령을 만들어 실행한다. build(context, commands)는 Result<void>를 준다.
    template <typename Build>
    bool Edit(Build&& build) noexcept {
        GraphCommandList list(nodes.env.allocator);
        {
            auto read = model->Read();
            if (!read) {
                return false;
            }

            const editor::MaterialGraphEditContext context{.view = read.Value().View(),
                                                           .layout = read.Value().Layout(),
                                                           .catalog = nodes.catalog.Catalog(),
                                                           .ids = nodes.ids,
                                                           .allocator = nodes.env.allocator,
                                                           .graph = NodeAssetsGraph};
            if (!build(context, list)) {
                return false;
            }
        }

        return model->Execute(list, Text(Invariant("Edit"))).IsSuccess();
    }

    Span<const uint8> Stored(Guid id) const noexcept {
        for (const GraphNode& node : Main().nodes) {
            if (node.id == id) {
                return node.properties.bytes.View();
            }
        }

        return {};
    }

    // Mask 텍스처에 맞춘 뒤 텍스처만 바꾼 TextureSample이다(샘플러 종류는 Masks로 남는다).
    bool AddMismatched(Guid id, uint64 texture) noexcept {
        const Array<uint8> masks = nodes.Filled(SampleType, {FixedId(MaskTextureId), AssetId{}});
        Array<uint8> changed(nodes.env.allocator);
        return nodes.WithReference(nodes.Intern(SampleType), masks.View(), TextureField,
                                   FixedId(texture), changed) &&
               Add(0, id, nodes.Intern(SampleType), changed.View());
    }

    NodeAssetsBench nodes;
    GraphDocument document;
    GraphDocumentLayout layout;
    SharedPtr<GraphMutatorModel> model;
    bool ok = false;
};

} // namespace material_graph_tools_test

#endif // ROCKS_WITH_EDITOR_DATA
