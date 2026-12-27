#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialAssetDropTarget.h"

#include "../EditorMaterialLog.h"
#include "../Functions/MaterialCallGuard.h"
#include "../MaterialNodeAssets.h"

#include <AssetDatabase/AssetIndex.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <GraphView/GraphViewModel.h>
#include <Localization/Loc.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphMenu.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraphTools/GraphActions.h>
#include <UiCore/DragEvent.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral DropOnGraphTitle =
    Loc("MaterialEditor.AssetDrop.EditGraph", "Drop Assets on Graph");
constexpr TextLiteral DropOnNodeTitle = Loc("MaterialEditor.AssetDrop.EditNode", "Replace Texture");

constexpr TextLiteral DropTypeReject =
    Loc("MaterialEditor.AssetDrop.Type", "Only textures, material functions and parameter "
                                         "collections can be placed in a material graph");
constexpr TextLiteral DropCircularReject =
    Loc("MaterialEditor.AssetDrop.Circular", "This would cause a circular dependency");
constexpr TextLiteral DropNodeReject =
    Loc("MaterialEditor.AssetDrop.Node", "This asset cannot be placed on this node");
constexpr TextLiteral DropUnreadableReject =
    Loc("MaterialEditor.AssetDrop.Unreadable", "The dragged assets could not be read");

// 여럿을 놓을 때 다음 노드를 비켜 놓는 거리다(UE LocOffsetBetweenNodes).
constexpr float NextNodeOffset = 32.0f;

// 놓은 자리의 노드다. 핀 위도 그 노드다.
Optional<Guid> NodeOfSpot(const GraphDropSpot& spot) noexcept {
    return spot.pin ? Optional<Guid>(spot.pin->node) : spot.node;
}

} // namespace

Result<void> MaterialAssetDropTarget::Start(MaterialAssetDropArgs&& args) noexcept {
    if (!args.model || args.assets == nullptr || args.index == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    return Result<void>::Success();
}

void MaterialAssetDropTarget::Stop() noexcept {
    args_ = {};
    judgedDrag_.Reset();
}

ui::DragOverReply MaterialAssetDropTarget::Judge(const GraphDropSpot& spot,
                                                 const ui::DragEvent& event) noexcept {
    auto* drag = ui::DragOperationCast<AssetDragOperation>(event.operation.Get());
    if (!args_.model || drag == nullptr) {
        return ui::DragOverReply::Unhandled;
    }

    const auto reject = [drag](const TextLiteral& reason) noexcept {
        drag->SetVerdict(ui::DragOverReply::Reject, Text(reason));
        return ui::DragOverReply::Reject;
    };
    switch (JudgeSpot(spot, event, *drag)) {
    case Block::None:
        drag->SetVerdict(ui::DragOverReply::Accept);
        return ui::DragOverReply::Accept;
    case Block::Type:
        return reject(DropTypeReject);
    case Block::Circular:
        return reject(DropCircularReject);
    case Block::Node:
        return reject(DropNodeReject);
    default:
        return reject(DropUnreadableReject);
    }
}

void MaterialAssetDropTarget::Leave(const ui::DragEvent& event) noexcept {
    if (auto* drag = ui::DragOperationCast<AssetDragOperation>(event.operation.Get())) {
        drag->SetVerdict(ui::DragOverReply::Unhandled);
    }
}

bool MaterialAssetDropTarget::Drop(const GraphDropSpot& spot, const ui::DragEvent& event) noexcept {
    const auto* drag = ui::DragOperationCast<AssetDragOperation>(event.operation.Get());
    // 끄는 사이 문서와 에셋이 바뀌었을 수 있어 다시 판정한다.
    judgedDrag_.Reset();
    if (!args_.model || drag == nullptr || JudgeSpot(spot, event, *drag) != Block::None) {
        return false;
    }

    judgedDrag_.Reset();
    const Optional<Guid> node = NodeOfSpot(spot);
    return node ? DropOnNode(spot.graph, *node, *drag)
                : DropOnGraph(spot, *drag, event.pointer.userId);
}

MaterialAssetDropTarget::Block
MaterialAssetDropTarget::JudgeSpot(const GraphDropSpot& spot, const ui::DragEvent& event,
                                   const AssetDragOperation& drag) noexcept {
    if (const Optional<Guid> node = NodeOfSpot(spot)) {
        return JudgeNode(spot.graph, *node, drag);
    }

    const uint64 revision = args_.index->Revision();
    if (judgedDrag_.Lock().Get() != event.operation.Get() || judgedRevision_ != revision) {
        judged_ = JudgeGraph(drag);
        judgedDrag_ = WeakPtr<ui::DragOperation>(event.operation);
        judgedRevision_ = revision;
    }

    return judged_;
}

MaterialAssetDropTarget::Block
MaterialAssetDropTarget::JudgeGraph(const AssetDragOperation& drag) noexcept {
    // 하나라도 넣을 수 있으면 받는다. 나머지는 놓을 때 건너뛴다(UE와 같다).
    bool isCircular = false;
    for (const AssetDragItem& item : drag.Items()) {
        const auto type = args_.assets->DroppedNodeType(item.asset);
        if (!type) {
            return Block::Unreadable;
        }

        if (type.Value().IsEmpty()) {
            continue;
        }

        if (args_.guard == nullptr || type.Value() != material::MaterialFunctionCallNodeTypeName) {
            return Block::None;
        }

        const auto back = args_.guard->CallsBack(item.asset);
        if (!back || !back.Value()) {
            return back ? Block::None : Block::Unreadable;
        }

        isCircular = true;
    }

    return isCircular ? Block::Circular : Block::Type;
}

MaterialAssetDropTarget::Block
MaterialAssetDropTarget::JudgeNode(Guid graph, Guid node, const AssetDragOperation& drag) noexcept {
    // 놓은 것이 여럿이면 첫 에셋이다(UE와 같다).
    const Span<const AssetDragItem> items = drag.Items();
    auto read = args_.model->Read();
    if (!read) {
        return Block::Unreadable;
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* in = view.FindGraph(graph);
    const nodegraph::GraphNode* found = in != nullptr ? view.FindNode(*in, node) : nullptr;
    if (found == nullptr || items.IsEmpty()) {
        return Block::Node;
    }

    const auto takes = args_.assets->TakesTexture(found->type, items[0].asset);
    return !takes ? Block::Unreadable : takes.Value() ? Block::None : Block::Node;
}

bool MaterialAssetDropTarget::DropOnGraph(const GraphDropSpot& spot, const AssetDragOperation& drag,
                                          uint32 user) noexcept {
    nodegraph::GraphCommandList list(allocator_);
    Array<Guid> made(allocator_);
    ErrorCode failure = ErrorCode::None;
    if (const auto built = BuildNodes(spot, drag, list, made, failure); !built) {
        Reject(built.Error());
        return false;
    }

    bool isPlaced = false;
    if (!made.IsEmpty()) {
        const GraphEditResult done = args_.model->Execute(list, Text(DropOnGraphTitle));
        isPlaced = done.IsSuccess();
        if (!isPlaced) {
            failure = done.error != ErrorCode::None ? done.error : ErrorCode::InvalidArgument;
        }
    }

    if (failure != ErrorCode::None) {
        Reject(failure);
    }

    if (isPlaced) {
        args_.placed.ExecuteIfBound(made.View(), user);
    }

    return isPlaced;
}

Result<void> MaterialAssetDropTarget::BuildNodes(const GraphDropSpot& spot,
                                                 const AssetDragOperation& drag,
                                                 nodegraph::GraphCommandList& list,
                                                 Array<Guid>& made, ErrorCode& failure) noexcept {
    nodegraph::GraphIdSource* ids = args_.model->Ids();
    auto read = args_.model->Read();
    if (!read || ids == nullptr) {
        return Result<void>::Failure(!read ? read.Error() : ErrorCode::NotReady);
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const auto prepare = nodegraph::GraphNodePrepare::CreateLambda(
        [assets = args_.assets](const nodegraph::GraphNodePrepareArgs& args,
                                Array<uint8>& properties) noexcept {
            return assets->FillNew(args, properties);
        });
    Vec2 position = spot.point;
    for (const AssetDragItem& item : drag.Items()) {
        const auto type = args_.assets->DroppedNodeType(item.asset);
        const auto name = type && !type.Value().IsEmpty()
                              ? view.Registry().Names().TryIntern(type.Value())
                              : Result<Name>::Success(Name{});
        if (!type || !name) {
            return Result<void>::Failure(!type ? type.Error() : name.Error());
        }

        if (type.Value().IsEmpty()) {
            continue;
        }

        const nodegraph::GraphMenuQuery query{.view = &view,
                                              .layout = &read.Value().Layout(),
                                              .graph = spot.graph,
                                              .position = position,
                                              .fromPins = {},
                                              .prepareNode = &prepare};
        nodegraph::GraphActionEntry entry;
        entry.nodeType = name.Value();
        entry.hostItem = item.asset.value;
        // 실패한 항목의 명령은 버린다.
        nodegraph::GraphCommandList added(allocator_);
        const auto built =
            nodegraph::BuildGraphActionCommands(query, entry, *ids, allocator_, added);
        if (!built) {
            if (built.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(built.Error());
            }

            failure = built.Error();
            continue;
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

        position = position + Vec2{NextNodeOffset, NextNodeOffset};
    }

    return Result<void>::Success();
}

bool MaterialAssetDropTarget::DropOnNode(Guid graph, Guid node,
                                         const AssetDragOperation& drag) noexcept {
    nodegraph::GraphCommandList list(allocator_);
    if (const auto built = BuildTexture(graph, node, drag.Items()[0].asset, list); !built) {
        Reject(built.Error());
        return false;
    }

    const GraphEditResult done = args_.model->Execute(list, Text(DropOnNodeTitle));
    if (!done.IsSuccess()) {
        Reject(done.error != ErrorCode::None ? done.error : ErrorCode::InvalidArgument);
    }

    return done.IsSuccess();
}

Result<void> MaterialAssetDropTarget::BuildTexture(Guid graph, Guid node, AssetId asset,
                                                   nodegraph::GraphCommandList& list) noexcept {
    auto read = args_.model->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* in = view.FindGraph(graph);
    const nodegraph::GraphNode* found = in != nullptr ? view.FindNode(*in, node) : nullptr;
    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Array<uint8> properties(allocator_);
    if (auto copied = properties.TryAppend(found->properties.bytes.View()); !copied) {
        return copied;
    }

    if (auto filled = args_.assets->SetAsset(found->type, asset, properties); !filled) {
        return filled;
    }

    return list.SetNodeProperties(graph, node, properties.View());
}

void MaterialAssetDropTarget::Reject(ErrorCode error) noexcept {
    Log::Error(LogEditorMaterial, "A dropped asset was not placed in the graph ({Error})",
               ErrorCodeName(error));
    args_.rejected.ExecuteIfBound(error);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
