#include <EditorBackend/GraphEditing/NewGraphDocument.h>

#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMutator.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/GraphSchema.h>

namespace rocks::editor {

namespace {

// 기본 노드 적용의 mutator 출처 번호다. 듣는 쪽이 없는 한 번 적용이라 값에 뜻이 없다.
constexpr uint64 NewGraphSource = 1;

Result<void> BuildNewGraph(const nodegraph::NodeTypeRegistry& registry,
                           const nodegraph::GraphSchema& schema, Name domain,
                           NewGraphContent content, nodegraph::GraphDocument& document,
                           nodegraph::GraphDocumentLayout& layout) noexcept {
    nodegraph::RandomGraphIdSource ids;
    auto mainId = ids.Next();
    if (!mainId) {
        return Result<void>::Failure(mainId.Error());
    }

    document.domain = domain;
    document.documentFormatVersion = nodegraph::GraphDocumentFormatVersion;
    document.mainGraph = mainId.Value();
    nodegraph::Graph mainGraph(document.graphs.GetAllocator());
    mainGraph.id = mainId.Value();
    mainGraph.role = nodegraph::GraphRole::Main;
    if (auto pushed = document.graphs.TryPushBack(Move(mainGraph)); !pushed) {
        return pushed;
    }

    nodegraph::GraphLayout mainLayout(layout.graphs.GetAllocator());
    mainLayout.graph = mainId.Value();
    if (auto pushed = layout.graphs.TryPushBack(Move(mainLayout)); !pushed) {
        return pushed;
    }

    if (content == NewGraphContent::Empty) {
        return Result<void>::Success();
    }

    nodegraph::GraphMutator mutator(document, layout, registry, ids);
    if (auto initialized = mutator.Initialize(); !initialized) {
        return initialized;
    }

    nodegraph::GraphCommandList commands(document.graphs.GetAllocator());
    if (auto made =
            schema.CreateDefaultNodes(nodegraph::GraphRole::Main, 0, mainId.Value(), ids, commands);
        !made) {
        return made;
    }

    // 기본 노드가 갖는 하위 그래프도 만든다(NodeGraph 10.2절). 목록이 늘며 옮겨지므로 값을 먼저
    // 꺼낸다.
    const usize defaults = commands.Size();
    for (usize index = 0; index < defaults; ++index) {
        const nodegraph::GraphCommand& command = commands.View()[index];
        if (command.kind != nodegraph::GraphCommandKind::AddNode &&
            command.kind != nodegraph::GraphCommandKind::InsertNode) {
            continue;
        }

        const nodegraph::NodeTypeId type = command.nodeData.type;
        const Guid node = command.nodeData.id;
        if (auto owned = nodegraph::AppendOwnedGraphs(mutator.View(), type, node, ids, commands);
            !owned) {
            return owned;
        }
    }

    auto applied = mutator.Execute(NewGraphSource, mutator.Revision(), commands);
    if (!applied) {
        return Result<void>::Failure(applied.Error());
    }

    return Result<void>::Success();
}

} // namespace

Result<void> FillNewGraphDocument(const nodegraph::NodeTypeRegistry& registry, StringView domain,
                                  NewGraphContent content, nodegraph::GraphDocument& document,
                                  nodegraph::GraphDocumentLayout& layout) noexcept {
    if (!document.graphs.IsEmpty() || document.mainGraph != Guid{} || !layout.graphs.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto name = registry.Names().TryIntern(domain);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    const nodegraph::GraphSchema* schema = registry.FindSchema(name.Value());
    if (schema == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto built = BuildNewGraph(registry, *schema, name.Value(), content, document, layout);
        !built) {
        document.graphs.Clear();
        document.mainGraph = Guid{};
        document.domain = Name{};
        document.documentFormatVersion = nodegraph::GraphDocumentFormatVersion;
        layout.graphs.Clear();
        return built;
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
