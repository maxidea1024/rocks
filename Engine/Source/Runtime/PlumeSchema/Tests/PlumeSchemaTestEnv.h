#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/StructRecord.h>
#include <Platform/Fatal.h>
#include <PlumeSchema/PlumeGraphPin.generated.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <PlumeSchema/PlumeSchemaCatalog.h>
#include <PlumeSchema/PlumeSchemaModule.h>
#include <TestSupport/Test.h>

// PU3b PlumeSchema 시험 환경이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.11.6절):
// PlumeSchema 타입을 등록한 Registry(속성 Record 쓰기), NamePool, 노드 등록표와 등록한 catalog,
// 주 그래프 하나인 문서를 만드는 도우미.
namespace plume_schema_test_env {

using namespace rocks;

inline constexpr ContextId PlumeSchemaRegistryContext{0x504c554d45534348ull, 1};
inline constexpr Guid PlumeSchemaMainGraphId{0x504c554d45475248ull, 1};
// 노드 id 상위 값이다(하위는 1부터 차례).
inline constexpr uint64 PlumeSchemaNodeIdHigh = 0x504c554d454e4f44ull;

// 타입 등록 Registry·NamePool·노드 등록표·catalog다(멤버 선언 순서가 수명 순서).
struct PlumeSchemaEnv {
    explicit PlumeSchemaEnv(bool registerCatalog = true) noexcept
        : types(allocator), modules(types, allocator), names(allocator),
          namesReady(names.Initialize().IsOk()),
          objects(allocator, types, PlumeSchemaRegistryContext, Options()),
          registry(allocator, names), catalog(allocator) {
        ready = namesReady && RegisterPlumeSchemaTypes(modules).IsOk() &&
                registry.Initialize().IsOk() &&
                (!registerCatalog || catalog.Register(registry, ModuleLease()).IsOk());
    }

    ~PlumeSchemaEnv() {
        if (catalog.IsRegistered()) {
            CHECK(catalog.Unregister(registry).IsOk());
        }

        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(modules.Unregister().IsOk());
    }

    RegistryOptions Options() noexcept {
        RegistryOptions options;
        options.names = &names;
        return options;
    }

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name();
    }

    // 핀 목록 속성 원소다.
    PlumeGraphPin Pin(StringView name, StringView type, bool isStatic = false) noexcept {
        PlumeGraphPin pin;
        pin.name = Intern(name);
        pin.type = Intern(type);
        pin.isStatic = isStatic;
        return pin;
    }

    template <class S>
    Array<uint8> Save(const S& value) noexcept {
        auto lease = types.AcquireValueType(GeneratedType<S>::Id(), TypeKind::Struct);
        if (!lease) {
            platform::Fatal("Plume schema test type is not registered");
        }

        auto saved =
            SaveStructRecord(allocator, objects, objects.OwnerAccess(), lease.Value(), &value);
        if (!saved) {
            platform::Fatal("Plume schema test properties were not saved");
        }

        return Move(saved.Value());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    bool namesReady = false;
    ObjectRegistry objects;
    nodegraph::NodeTypeRegistry registry;
    PlumeSchemaCatalog catalog;
    bool ready = false;
};

// 주 그래프 하나인 Plume 문서다.
struct PlumeSchemaDocument {
    explicit PlumeSchemaDocument(PlumeSchemaEnv& environment) noexcept
        : env(environment), document(environment.allocator) {
        document.domain = env.Intern(PlumeSchemaDomainName);
        document.mainGraph = PlumeSchemaMainGraphId;
        nodegraph::Graph graph(env.allocator);
        graph.id = PlumeSchemaMainGraphId;
        ready = document.graphs.TryPushBack(Move(graph)).IsOk();
    }

    nodegraph::Graph& Main() noexcept {
        return document.graphs[0];
    }

    Guid Add(PlumeNodeKind kind, const Array<uint8>& properties) noexcept {
        const Guid id{PlumeSchemaNodeIdHigh, ++nextId};
        nodegraph::GraphNode node(env.allocator);
        node.id = id;
        node.type = env.Intern(PlumeNodeTypeName(kind));
        node.typeSchemaVersion = 1;
        ready = node.properties.bytes.TryAppend(properties.View()).IsOk() &&
                Main().nodes.TryPushBack(Move(node)).IsOk() && ready;
        return id;
    }

    Guid Add(PlumeNodeKind kind) noexcept {
        return Add(kind, Array<uint8>(env.allocator));
    }

    template <class S>
    Guid Add(PlumeNodeKind kind, const S& properties) noexcept {
        return Add(kind, env.Save(properties));
    }

    nodegraph::GraphNode* Find(Guid id) noexcept {
        for (nodegraph::GraphNode& node : Main().nodes) {
            if (node.id == id) {
                return &node;
            }
        }

        return nullptr;
    }

    void Connect(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        nodegraph::GraphEdge edge;
        edge.fromNode = from;
        edge.fromPin = env.Intern(fromPin);
        edge.toNode = to;
        edge.toPin = env.Intern(toPin);
        ready = Main().edges.TryPushBack(edge).IsOk() && ready;
    }

    // 노드 핀을 모은다. 실패하면 오류다.
    Result<void> Pins(Guid node, nodegraph::PinList& out) noexcept {
        nodegraph::GraphNode* found = Find(node);
        if (found == nullptr) {
            platform::Fatal("Plume schema test node is missing");
        }

        return env.registry.CollectPins(document, Main(), *found, out);
    }

    PlumeSchemaEnv& env;
    nodegraph::GraphDocument document;
    uint64 nextId = 0;
    bool ready = false;
};

// 두 노드 핀 사이 연결 판정이다(from 출력 → to 입력).
inline nodegraph::ConnectVerdict JudgeConnect(PlumeSchemaDocument& doc, Guid from,
                                              StringView fromPin, Guid to,
                                              StringView toPin) noexcept {
    nodegraph::PinList fromPins(doc.env.allocator);
    nodegraph::PinList toPins(doc.env.allocator);
    if (!doc.Pins(from, fromPins) || !doc.Pins(to, toPins)) {
        platform::Fatal("Plume schema test pins were not collected");
    }

    nodegraph::ConnectQuery query;
    query.graph = &doc.Main();
    query.from = nodegraph::PinRef{from, doc.env.Intern(fromPin)};
    query.to = nodegraph::PinRef{to, doc.env.Intern(toPin)};
    query.fromPin = fromPins.Find(query.from.pin);
    query.toPin = toPins.Find(query.to.pin);
    if (query.fromPin == nullptr || query.toPin == nullptr) {
        platform::Fatal("Plume schema test pin is missing");
    }

    for (const nodegraph::GraphEdge& edge : doc.Main().edges) {
        if (edge.toNode == to && edge.toPin == query.to.pin) {
            ++query.toEdgeCount;
        }

        if (edge.fromNode == from && edge.fromPin == query.from.pin) {
            ++query.fromEdgeCount;
        }
    }

    const nodegraph::GraphReadView view(doc.document, doc.env.registry);
    return doc.env.catalog.Schema().CanConnect(view, query);
}

} // namespace plume_schema_test_env
