#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantGraphDropTarget.h"

#include "../PlantGraphEditorLog.h"
#include "PlantSubgraphPins.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphViewModel.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphMenu.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraphTools/GraphActions.h>
#include <Object/NativeClass.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraph/PlantGraph.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphNodes.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphRecord.h>
#include <UiCore/DragEvent.h>

namespace rocks::plant {

namespace {

constexpr TextLiteral DropGraphTitle =
    Loc("PlantGraphEditor.Transaction.DropGraph", "Add Subgraph");
constexpr TextLiteral DropTypeText =
    Loc("PlantGraphEditor.Drop.Type", "Only plant graphs can be placed in a plant graph");
constexpr TextLiteral DropCircularText =
    Loc("PlantGraphEditor.Drop.Circular", "The plant graph would contain itself");
constexpr TextLiteral DropUnreadableText =
    Loc("PlantGraphEditor.Drop.Unreadable", "The dragged plant graph could not be read");

// 여럿을 놓을 때 다음 노드를 비켜 놓는 거리다.
constexpr float NextSubgraphOffset = 32.0f;

} // namespace

void PlantGraphDropTarget::Start(PlantGraphDropArgs&& args) noexcept {
    args_ = Move(args);
}

void PlantGraphDropTarget::Stop() noexcept {
    args_ = {};
    judgedDrag_.Reset();
}

Result<bool> PlantGraphDropTarget::ReachesSelf(AssetId from) noexcept {
    using Found = Result<bool>;
    EditorPackageSet& packages = args_.assets->Packages();
    const Name type = args_.nodes->Catalog().TypeName(PlantSubgraphNodeType);
    Array<AssetId> graphs(allocator_);
    if (auto added = graphs.TryPushBack(from); !added) {
        return Found::Failure(added.Error());
    }

    for (usize at = 0; at < graphs.Size(); ++at) {
        if (graphs[at] == args_.self) {
            return Found::Success(true);
        }

        SoftObjectRef<PlantGraph> graph(allocator_);
        auto read = graph.TryAssign(graphs[at], StringView());
        read = read ? args_.pins->Graphs().Read(
                          graph, PlantSubgraphSource::Reader::CreateLambda(
                                     [&](const nodegraph::GraphDocument& document,
                                         Span<const PlantGraphParameter>) noexcept {
                                         Result<void> listed = Result<void>::Success();
                                         for (const nodegraph::Graph& inner : document.graphs) {
                                             for (const nodegraph::GraphNode& node : inner.nodes) {
                                                 PlantSubgraphSettings settings(allocator_);
                                                 if (!listed || node.type != type ||
                                                     !LoadPlantSubgraph(packages.Registry(),
                                                                        packages.Access(), node,
                                                                        settings) ||
                                                     settings.graph.IsNull() ||
                                                     graphs.Contains(settings.graph.asset)) {
                                                     continue;
                                                 }

                                                 listed = graphs.TryPushBack(settings.graph.asset);
                                             }
                                         }

                                         return listed;
                                     }))
                    : Move(read);
        // 안쪽에서 끊긴 참조는 순환이 아니다. 놓은 것을 읽지 못하면 놓을 수 없다.
        if (!read && (at == 0 || read.Error() == ErrorCode::OutOfMemory)) {
            return Found::Failure(read.Error());
        }
    }

    return Found::Success(false);
}

PlantGraphDropTarget::Block PlantGraphDropTarget::JudgeAsset(AssetId asset) noexcept {
    const auto entry = args_.assets->Service().Index().FindById(asset);
    if (!entry) {
        return Block::Unreadable;
    }

    if (entry.Value()->type != ObjectTypeIdOf<PlantGraph>()) {
        return Block::Type;
    }

    const auto reaches = ReachesSelf(asset);
    return !reaches ? Block::Unreadable : reaches.Value() ? Block::Circular : Block::None;
}

PlantGraphDropTarget::Block
PlantGraphDropTarget::JudgeItems(const editor::AssetDragOperation& drag) noexcept {
    // 하나라도 넣을 수 있으면 받는다. 나머지는 놓을 때 건너뛴다.
    Block block = Block::Type;
    for (const editor::AssetDragItem& item : drag.Items()) {
        const Block found = JudgeAsset(item.asset);
        if (found == Block::None) {
            return found;
        }

        block = found == Block::Type ? block : found;
    }

    return block;
}

ui::DragOverReply PlantGraphDropTarget::Judge(const ui::DragEvent& event) noexcept {
    auto* const drag = ui::DragOperationCast<editor::AssetDragOperation>(event.operation.Get());
    if (!args_.model || drag == nullptr) {
        return ui::DragOverReply::Unhandled;
    }

    const uint64 revision = args_.assets->Revision();
    if (judgedDrag_.Lock().Get() != event.operation.Get() || judgedRevision_ != revision) {
        judged_ = JudgeItems(*drag);
        judgedDrag_ = WeakPtr<ui::DragOperation>(event.operation);
        judgedRevision_ = revision;
    }

    if (judged_ == Block::None) {
        drag->SetVerdict(ui::DragOverReply::Accept);
        return ui::DragOverReply::Accept;
    }

    drag->SetVerdict(ui::DragOverReply::Reject,
                     Text(judged_ == Block::Type       ? DropTypeText
                          : judged_ == Block::Circular ? DropCircularText
                                                       : DropUnreadableText));
    return ui::DragOverReply::Reject;
}

void PlantGraphDropTarget::Leave(const ui::DragEvent& event) noexcept {
    if (auto* const drag =
            ui::DragOperationCast<editor::AssetDragOperation>(event.operation.Get())) {
        drag->SetVerdict(ui::DragOverReply::Unhandled);
    }
}

bool PlantGraphDropTarget::Drop(const editor::GraphDropSpot& spot,
                                const ui::DragEvent& event) noexcept {
    const auto* const drag =
        ui::DragOperationCast<editor::AssetDragOperation>(event.operation.Get());
    judgedDrag_.Reset();
    if (!args_.model || drag == nullptr) {
        return false;
    }

    nodegraph::GraphCommandList list(allocator_);
    Array<Guid> made(allocator_);
    auto built = BuildNodes(spot, *drag, list, made);
    if (built && made.IsEmpty()) {
        return false;
    }

    if (built) {
        const editor::GraphEditResult done = args_.model->Execute(list, Text(DropGraphTitle));
        built = done.IsSuccess()
                    ? Result<void>::Success()
                    : Result<void>::Failure(
                          done.error == ErrorCode::None ? ErrorCode::InvalidArgument : done.error);
    }

    if (!built) {
        Log::Error(LogPlantGraphEditor,
                   "The dropped plant graphs could not be placed in the graph ({Error})",
                   ErrorCodeName(built.Error()));
        return false;
    }

    if (const SharedPtr<editor::GraphCanvas> canvas = args_.canvas.Lock()) {
        canvas->SetSelection(made.View());
    }

    return true;
}

Result<void> PlantGraphDropTarget::BuildNodes(const editor::GraphDropSpot& spot,
                                              const editor::AssetDragOperation& drag,
                                              nodegraph::GraphCommandList& list,
                                              Array<Guid>& made) noexcept {
    // 끄는 사이에 바뀌었을 수 있어 다시 판정한다. 판정이 에셋을 열 수 있어 먼저 한다.
    Array<AssetId> graphs(allocator_);
    for (const editor::AssetDragItem& item : drag.Items()) {
        if (JudgeAsset(item.asset) == Block::None) {
            if (auto added = graphs.TryPushBack(item.asset); !added) {
                return added;
            }
        }
    }

    nodegraph::GraphIdSource* const ids = args_.model->Ids();
    auto read = args_.model->Read();
    if (!read || ids == nullptr) {
        return Result<void>::Failure(!read ? read.Error() : ErrorCode::NotReady);
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const auto prepare = nodegraph::GraphNodePrepare::CreateLambda(
        [pins = args_.pins](const nodegraph::GraphNodePrepareArgs& args,
                            Array<uint8>& properties) noexcept {
            return pins->FillNew(AssetId{args.hostItem}, properties);
        });
    Vec2 position = spot.point;
    for (const AssetId graph : graphs) {
        const nodegraph::GraphMenuQuery query{.view = &view,
                                              .layout = &read.Value().Layout(),
                                              .graph = spot.graph,
                                              .position = position,
                                              .fromPins = {},
                                              .prepareNode = &prepare};
        nodegraph::GraphActionEntry entry;
        entry.nodeType = args_.nodes->Catalog().TypeName(PlantSubgraphNodeType);
        entry.hostItem = graph.value;
        nodegraph::GraphCommandList added(allocator_);
        if (auto built = nodegraph::BuildGraphActionCommands(query, entry, *ids, allocator_, added);
            !built) {
            return built;
        }

        for (const nodegraph::GraphCommand& command : added.View()) {
            if (command.kind == nodegraph::GraphCommandKind::AddNode) {
                if (auto kept = made.TryPushBack(command.nodeData.id); !kept) {
                    return kept;
                }
            }
        }

        if (auto joined = list.Append(added); !joined) {
            return joined;
        }

        position = position + Vec2{NextSubgraphOffset, NextSubgraphOffset};
    }

    return Result<void>::Success();
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
