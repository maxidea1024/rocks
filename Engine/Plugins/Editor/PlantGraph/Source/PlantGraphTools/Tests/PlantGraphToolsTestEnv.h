// 식물 그래프 도구 시험의 환경이다(Docs/Design/Foliage 15.6절): 등록한 형식과 노드 종류, 문서를
// 만드는 도우미.
#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Mesh/MeshBuildSettings.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <PlantGraph/PlantGraphModule.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Graph/PlantGraphPlan.h>
#include <PlantGraphTools/Graph/PlantGraphRunner.h>
#include <TestSupport/Test.h>

namespace rocks::test::plant_graph_tools {

inline constexpr Guid PlantMainGraphId{0x504C414E54475230ull, 1};
// 노드 id의 상위 값이다(하위는 1부터 차례).
inline constexpr uint64 PlantNodeIdHigh = 0x504C414E544E4F44ull;

struct PlantToolsEnv {
    PlantToolsEnv() noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          areNamesReady(names.Initialize().IsOk()),
          objects(allocator, types, {0x504c414e54544f4full, 1}), nodes(allocator, names) {
        isReady = areNamesReady && RegisterMeshTypes(registration).IsOk() &&
                  RegisterPlantGraphTypes(registration).IsOk() && nodes.Initialize().IsOk();
    }

    ~PlantToolsEnv() noexcept {
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    bool areNamesReady = false;
    ObjectRegistry objects;
    plant::PlantGraphNodeRegistry nodes;
    bool isReady = false;
};

// 주 그래프 하나인 문서다. Build로 계획을 만든다.
struct PlantTestDocument {
    explicit PlantTestDocument(PlantToolsEnv& environment) noexcept
        : env(environment), document(environment.allocator), problems(environment.allocator),
          plan(environment.allocator) {
        document.domain = env.Intern(plant::PlantGraphDomainName);
        document.mainGraph = PlantMainGraphId;
        nodegraph::Graph graph(env.allocator);
        graph.id = PlantMainGraphId;
        isReady = document.graphs.TryPushBack(Move(graph)).IsOk();
    }

    nodegraph::Graph& Main() noexcept {
        return document.graphs[0];
    }

    Guid Add(StringView type, usize graph = 0) noexcept {
        nodegraph::GraphNode node(env.allocator);
        node.id = Guid{PlantNodeIdHigh, ++nodeCount};
        node.type = env.Intern(type);
        node.typeSchemaVersion = plant::PlantNodeVersion;
        const Guid id = node.id;
        isReady = document.graphs[graph].nodes.TryPushBack(Move(node)).IsOk() && isReady;
        return id;
    }

    // type 노드를 더하고 from의 출력을 그 입력 pin에 잇는다.
    Guid AddAfter(Guid from, StringView type, StringView pin = "Skeleton") noexcept {
        const Guid id = Add(type);
        Connect(from, "Out", id, pin);
        return id;
    }

    void Connect(Guid from, StringView fromPin, Guid to, StringView toPin,
                 usize graph = 0) noexcept {
        nodegraph::GraphEdge edge;
        edge.fromNode = from;
        edge.fromPin = env.Intern(fromPin);
        edge.toNode = to;
        edge.toPin = env.Intern(toPin);
        isReady = document.graphs[graph].edges.TryPushBack(edge).IsOk() && isReady;
    }

    // owner 노드의 안쪽 그래프다. 출력 하나(Plants)와 입력 하나(입력 형식이 있으면 Places)를
    // 갖는다.
    struct Inside {
        usize graph = 0;
        Guid id{};
        Guid entry{};
        Guid exit{};
    };

    Inside AddInside(Guid owner, StringView inputType = "Seeds") noexcept {
        Inside inside;
        inside.graph = document.graphs.Size();
        inside.id = Guid{PlantMainGraphId.high, PlantMainGraphId.low + inside.graph};
        nodegraph::Graph graph(env.allocator);
        graph.id = inside.id;
        graph.role = nodegraph::GraphRole::Collapsed;
        graph.ownerNode = owner;
        nodegraph::GraphBoundaryPin places;
        places.key = env.Intern("Places");
        places.type = env.Intern(inputType);
        nodegraph::GraphBoundaryPin plants;
        plants.key = env.Intern("Plants");
        plants.type = env.Intern("Skeleton");
        isReady = graph.inputs.TryPushBack(places).IsOk() &&
                  graph.outputs.TryPushBack(plants).IsOk() &&
                  document.graphs.TryPushBack(Move(graph)).IsOk() && isReady;
        inside.entry = Add(nodegraph::GraphInputNodeTypeName, inside.graph);
        inside.exit = Add(nodegraph::GraphOutputNodeTypeName, inside.graph);
        return inside;
    }

    void SetRecord(Guid id, Result<Array<uint8>> record) noexcept {
        for (nodegraph::Graph& graph : document.graphs) {
            for (nodegraph::GraphNode& node : graph.nodes) {
                if (node.id == id && record) {
                    node.properties.bytes = Move(record.Value());
                    return;
                }
            }
        }

        isReady = false;
    }

    // Settings의 실수 필드 하나를 정하고 나머지는 기본값으로 둔다.
    template <class Settings>
    void SetFloat(Guid id, StringView field, float value) noexcept {
        nodegraph::NodePropertyWriter writer(env.allocator, GeneratedType<Settings>::Schema());
        isReady = writer.WriteFloat(field, value).IsOk() && isReady;
        SetRecord(id, writer.Finish());
    }

    template <class Settings>
    void SetInteger(Guid id, StringView field, int64 value) noexcept {
        nodegraph::NodePropertyWriter writer(env.allocator, GeneratedType<Settings>::Schema());
        isReady = writer.WriteInteger(field, value).IsOk() && isReady;
        SetRecord(id, writer.Finish());
    }

    Result<void> Build(Span<const Guid> targets) noexcept {
        problems.Clear();
        return plan.Build(env.nodes, env.objects, env.objects.OwnerAccess(), document, targets,
                          problems, meshes, surfaces);
    }

    Result<void> Build(Guid target) noexcept {
        return Build(Span<const Guid>(&target, 1));
    }

    // 계획이 실패했고 알린 문제가 이것 하나인지다.
    bool FailsWith(Guid target, plant::PlantGraphProblemKind kind, Guid node) noexcept {
        auto built = Build(target);
        return !built && built.Error() == ErrorCode::InvalidArgument && problems.Size() == 1 &&
               problems[0].kind == kind && problems[0].node == node && plan.Steps().IsEmpty();
    }

    PlantToolsEnv& env;
    nodegraph::GraphDocument document;
    Array<plant::PlantGraphProblem> problems;
    plant::PlantGraphPlan plan;
    // 노드의 메시를 주는 곳이다. 없어도 된다.
    plant::PlantMeshSource* meshes = nullptr;
    plant::PlantSurfaceSource* surfaces = nullptr;
    uint64 nodeCount = 0;
    bool isReady = false;
};

} // namespace rocks::test::plant_graph_tools
