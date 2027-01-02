#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantSubgraphEditing.h"

#include "../PlantGraphEditorLog.h"
#include "PlantSubgraphPins.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <GraphView/GraphSessionModel.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphReadView.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphRecord.h>

namespace rocks::plant {

namespace {

constexpr TextLiteral SetSubgraphValueTitle =
    Loc("PlantGraphEditor.Transaction.SetSubgraphValue", "Set Parameter");

Result<void> RefuseSubgraphEdit(const editor::GraphEditResult& result, StringView title) noexcept {
    Log::Warning(LogPlantGraphEditor,
                 "The Subgraph node edit '{Title}' was not made: {Status} ({Issue}, {Error})",
                 title, editor::CommandStatusName(result.status),
                 editor::CommandIssueName(result.issue), ErrorCodeName(result.error));
    return Result<void>::Failure(result.error == ErrorCode::None ? ErrorCode::PermissionDenied
                                                                 : result.error);
}

} // namespace

void PlantSubgraphEditing::Connect(Args&& args) noexcept {
    args_ = Move(args);
}

void PlantSubgraphEditing::Release() noexcept {
    CancelDrag();
    args_ = {};
    place_ = {};
}

void PlantSubgraphEditing::Show(const editor::GraphNodePlace& place) noexcept {
    if (place_ == place) {
        return;
    }

    CancelDrag();
    place_ = place;
    seenRevision_ = 0;
    // 줄은 부른 쪽이 지금 짓는다.
    (void)Poll();
}

bool PlantSubgraphEditing::CanEdit() const noexcept {
    return args_.model && !args_.model->IsReadOnly();
}

Result<void> PlantSubgraphEditing::Load(PlantSubgraphSettings& out) const noexcept {
    if (!args_.model) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto read = args_.model->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* const graph = view.FindGraph(place_.graph);
    const nodegraph::GraphNode* const node =
        graph != nullptr ? view.FindNode(*graph, place_.node) : nullptr;
    EditorPackageSet& packages = args_.assets->Packages();
    return node != nullptr ? LoadPlantSubgraph(packages.Registry(), packages.Access(), *node, out)
                           : Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> PlantSubgraphEditing::ReadValues(const ValuesReader& reader) const noexcept {
    PlantSubgraphSettings settings(allocator_);
    if (auto loaded = Load(settings); !loaded) {
        return loaded;
    }

    PlantOverrideValues values;
    values.overrides = settings.overrides.View();
    values.hasGraph = !settings.graph.IsNull();
    if (values.hasGraph) {
        auto read = args_.pins->Graphs().Read(
            settings.graph, PlantSubgraphSource::Reader::CreateLambda(
                                [&](const nodegraph::GraphDocument&,
                                    Span<const PlantGraphParameter> parameters) noexcept {
                                    values.parameters = parameters;
                                    values.isOpened = true;
                                    return reader.Execute(values);
                                }));
        if (values.isOpened) {
            return read;
        }
    }

    return reader.Execute(values);
}

// ---- 고치기 ----

Result<void> PlantSubgraphEditing::Change(const TextLiteral& title, const Edit& edit) noexcept {
    PlantSubgraphSettings settings(allocator_);
    if (auto loaded = Load(settings); !loaded) {
        return loaded;
    }

    auto changed = edit.Execute(settings.overrides);
    if (!changed || !changed.Value()) {
        return changed ? Result<void>::Success() : Result<void>::Failure(changed.Error());
    }

    EditorPackageSet& packages = args_.assets->Packages();
    Array<uint8> properties(allocator_);
    nodegraph::GraphCommandList list(allocator_);
    auto made = SavePlantSubgraph(packages.Registry(), packages.Access(), settings, properties);
    made = made ? list.SetNodeProperties(place_.graph, place_.node, properties.View()) : Move(made);
    if (!made) {
        return made;
    }

    const editor::GraphEditResult done = isDragging_ ? args_.model->UpdateInteraction(this, list)
                                                     : args_.model->Execute(list, Text(title));
    if (done.IsSuccess()) {
        return Result<void>::Success();
    }

    if (isDragging_ && done.issue == editor::CommandIssue::TransactionMismatch) {
        // 밖에서 끌기를 끝냈다(문서를 닫는 중 등).
        isDragging_ = false;
        return Result<void>::Success();
    }

    return RefuseSubgraphEdit(done, title.Source());
}

Result<void> PlantSubgraphEditing::Put(const PlantParameterOverride& value) noexcept {
    return Change(SetSubgraphValueTitle,
                  Edit::CreateLambda([&value](Array<PlantParameterOverride>& overrides) noexcept {
                      return PutPlantOverride(overrides, value);
                  }));
}

Result<void> PlantSubgraphEditing::SetNumber(const Guid& id, PlantParameterType type,
                                             double number) noexcept {
    PlantParameterOverride value(allocator_);
    value.id = id;
    value.type = type;
    value.number = number;
    return Put(value);
}

Result<void> PlantSubgraphEditing::SetObject(const Guid& id, PlantParameterType type,
                                             AssetId asset) noexcept {
    PlantParameterOverride value(allocator_);
    value.id = id;
    value.type = type;
    auto assigned = value.object.TryAssign(asset, StringView());
    return assigned ? Put(value) : Move(assigned);
}

Result<void> PlantSubgraphEditing::Remove(const Guid& id, const TextLiteral& title) noexcept {
    return Change(title,
                  Edit::CreateLambda([&id](Array<PlantParameterOverride>& overrides) noexcept {
                      return RemovePlantOverride(overrides, id);
                  }));
}

// ---- 끌기 ----

void PlantSubgraphEditing::BeginDrag(const Guid& id, PlantParameterType type,
                                     double number) noexcept {
    if (isDragging_) {
        EndDrag(number);
    }

    if (!CanEdit()) {
        return;
    }

    const editor::GraphEditResult begun =
        args_.model->BeginInteraction(Text(SetSubgraphValueTitle), this);
    if (!begun.IsSuccess()) {
        (void)RefuseSubgraphEdit(begun, SetSubgraphValueTitle.Source());
        return;
    }

    isDragging_ = true;
    draggedId_ = id;
    draggedType_ = type;
}

void PlantSubgraphEditing::EndDrag(double number) noexcept {
    if (!isDragging_) {
        return;
    }

    const bool isSet = static_cast<bool>(SetNumber(draggedId_, draggedType_, number));
    if (!isDragging_) {
        return;
    }

    if (!isSet) {
        CancelDrag();
        return;
    }

    isDragging_ = false;
    const editor::GraphEditResult done = args_.model->CommitInteraction(this);
    if (!done.IsSuccess()) {
        (void)RefuseSubgraphEdit(done, SetSubgraphValueTitle.Source());
        // 확정하지 못한 끌기를 두면 다른 편집을 모두 막는다.
        (void)args_.model->CancelInteraction(this);
    }
}

void PlantSubgraphEditing::CancelDrag() noexcept {
    if (isDragging_) {
        isDragging_ = false;
        (void)args_.model->CancelInteraction(this);
    }
}

// ---- 따라가기 ----

bool PlantSubgraphEditing::NeedsPoll() const noexcept {
    return args_.model && place_.node != Guid{} &&
           (args_.document->Revision() != seenRevision_ ||
            args_.pins->GraphRevision() != seenGraphs_);
}

PlantOverrideEditing::Seen PlantSubgraphEditing::Poll() noexcept {
    if (!NeedsPoll()) {
        return Seen::Nothing;
    }

    seenRevision_ = args_.document->Revision();
    seenGraphs_ = args_.pins->GraphRevision();
    PlantSubgraphSettings settings(allocator_);
    ContentHash rows{};
    ContentHash values{};
    // 지운 노드는 읽지 못한다. 되돌리면 다시 읽힌다.
    if (Load(settings)) {
        (void)ReadValues(ValuesReader::CreateLambda([&](const PlantOverrideValues& read) noexcept {
            rows = HashPlantOverrideRows(settings.graph.asset, read);
            values = HashPlantOverrideValues(read.overrides);
            return Result<void>::Success();
        }));
    }

    const Seen seen = rows != seenRows_       ? Seen::Rows
                      : values != seenValues_ ? Seen::Values
                                              : Seen::Nothing;
    seenRows_ = rows;
    seenValues_ = values;
    return seen;
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
