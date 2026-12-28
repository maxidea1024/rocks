#include "ControlRigCompileUnused.h"

#include "ControlRigCompileDocument.h"
#include "ControlRigCompileGraph.h"

#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigCompiler.h>
#include <ControlRigTools/ControlRigFunctionNodes.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphFlatten.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks {

namespace {

constexpr Guid ProbeGraphId{0x5249475f50524f42ull, 1};
constexpr Guid ProbeEventId{0x5249475f50524f42ull, 2};
constexpr Guid ProbeCallId{0x5249475f50524f42ull, 3};

Result<void> AddNode(const ControlRigCatalog& catalog, StringView key, Guid id,
                     Array<uint8>&& properties, nodegraph::Graph& graph) noexcept {
    nodegraph::GraphNode node(graph.nodes.GetAllocator());
    node.id = id;
    node.type = catalog.FindName(key);
    node.typeSchemaVersion = catalog.Find(node.type)->Version();
    node.properties.bytes = Move(properties);
    return graph.nodes.TryPushBack(Move(node));
}

// 이벤트 하나가 함수 하나를 부르는 문서다. 값 함수는 이벤트에 잇지 않는다.
Result<void> BuildProbe(const ControlRigCompileInput& input,
                        const ControlRigFunctionNodes& function, bool isPure, Allocator& allocator,
                        nodegraph::GraphDocument& out) noexcept {
    const ControlRigCatalog& catalog = input.catalog;
    auto call = RefreshControlRigFunctionCall(Span<const uint8>(), function, allocator);
    if (!call) {
        return Result<void>::Failure(call.Error());
    }

    nodegraph::Graph graph(allocator);
    graph.id = ProbeGraphId;
    // 찾기는 노드의 id 순서를 쓴다.
    auto event =
        AddNode(catalog, ControlRigForwardNodeKey, ProbeEventId, Array<uint8>(allocator), graph);
    auto added = event ? AddNode(catalog, ControlRigCallFunctionNodeKey, ProbeCallId,
                                 Move(call.Value()), graph)
                       : Move(event);
    if (!added) {
        return added;
    }

    if (!isPure) {
        auto from = input.registry.Names().TryIntern("Then");
        auto to = input.registry.Names().TryIntern("Execute");
        if (!from || !to) {
            return Result<void>::Failure(!from ? from.Error() : to.Error());
        }

        nodegraph::GraphEdge edge;
        edge.fromNode = ProbeEventId;
        edge.fromPin = from.Value();
        edge.toNode = ProbeCallId;
        edge.toPin = to.Value();
        if (auto connected = graph.edges.TryPushBack(edge); !connected) {
            return connected;
        }
    }

    out.domain = catalog.Domain();
    out.mainGraph = ProbeGraphId;
    return out.graphs.TryPushBack(Move(graph));
}

bool Contains(const Array<Guid>& ids, Guid id) noexcept {
    for (const Guid& each : ids) {
        if (each == id) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<void> ControlRigCompilation::CheckFunction(Guid function, Array<Guid>& checked) noexcept {
    const ControlRigCompileDocument& document = library_.Main();
    checked_ = FindControlRigFunction(document.Document(), function, input_.catalog);
    if (!checked_.isValid) {
        return AddDiagnostic(Code::FunctionInvalid, nodegraph::GraphDiagnosticSeverity::Warning,
                             function, Guid{}, Name(),
                             "The graph of the function needs one Function Input and at most one "
                             "Function Output");
    }

    nodegraph::FlattenProblem problem;
    auto graph = library_.OpenGraph(document, function, problem);
    if (!graph) {
        return Result<void>::Failure(graph.Error());
    }

    if (graph.Value() == nullptr) {
        return AddDiagnostic(Code::CollapsedInvalid, nodegraph::GraphDiagnosticSeverity::Warning,
                             function, problem.node, Name(),
                             "The collapsed graph cannot be expanded");
    }

    auto properties =
        OpenRigNodeProperties(input_.catalog.Find(checked_.input->type)->Properties()(),
                              checked_.input->properties.bytes.View(), allocator_);
    auto isPure = properties ? properties.Value().ReadBool("isPure", false)
                             : Result<bool>::Failure(properties.Error());
    nodegraph::GraphDocument source(allocator_);
    auto built = isPure ? BuildProbe(input_, checked_, isPure.Value(), allocator_, source)
                        : Result<void>::Failure(isPure.Error());
    if (!built) {
        return IsControlRigDocumentError(built.Error())
                   ? AddDiagnostic(Code::InvalidProperties,
                                   nodegraph::GraphDiagnosticSeverity::Warning, function,
                                   checked_.input->id, Name(),
                                   "The properties of the function cannot be read")
                   : Move(built);
    }

    // 핀은 이미 함수의 것이라 문서를 고칠 것이 없다.
    const ControlRigCompileDocument prepared(source, Guid{}, allocator_);
    ControlRigCompileGraph main(prepared, ProbeGraphId, allocator_);
    if (auto opened = main.Prepare(input_.registry, problem); !opened) {
        return opened;
    }

    if (auto added = AddScope(main); !added) {
        return added;
    }

    probe_ = main.IndexOf(ProbeCallId);
    constexpr Step Steps[] = {
        &ControlRigCompilation::CheckVariables,   &ControlRigCompilation::FindEvents,
        &ControlRigCompilation::Gather,           &ControlRigCompilation::SettleAnyTypes,
        &ControlRigCompilation::CheckConnections, &ControlRigCompilation::CheckVariableNodes,
        &ControlRigCompilation::CheckCycles,      &ControlRigCompilation::WalkEvents,
        &ControlRigCompilation::CheckEventCalls,  &ControlRigCompilation::WarnUnexecuted,
        &ControlRigCompilation::MarkLive,         &ControlRigCompilation::EmitEvents,
    };
    // 노드는 여기서 끝나는 probe의 그래프를 가리킨다.
    if (auto done = RunSteps(Steps); !done) {
        return done.Error() == ErrorCode::InvalidArgument ? Result<void>::Success() : Move(done);
    }

    for (const Scope& scope : scopes_) {
        if (&scope.graph->Document() != &document) {
            continue;
        }

        if (auto added = checked.TryPushBack(scope.graph->Id()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> CheckUnusedControlRigFunctions(ControlRigCompileLibrary& library,
                                            ControlRigCompilation::Reported& reported,
                                            Allocator& allocator,
                                            nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    const ControlRigCompileDocument& document = library.Main();
    // 이벤트에서 부른 함수는 컴파일이 성공했으므로 끝까지 본 것이다.
    Array<Guid> checked(allocator);
    for (const nodegraph::Graph& graph : document.Document().graphs) {
        if (!library.IsOpen(document, graph.id)) {
            continue;
        }

        if (auto added = checked.TryPushBack(graph.id); !added) {
            return added;
        }
    }

    for (const nodegraph::Graph& graph : document.Document().graphs) {
        // 앞에서 검사한 함수가 부른 것도 이미 보았다.
        if (!IsControlRigFunction(graph) || Contains(checked, graph.id)) {
            continue;
        }

        ControlRigCompilation compilation(library, reported, allocator, diagnostics);
        if (auto done = compilation.CheckFunction(graph.id, checked); !done) {
            return done;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
