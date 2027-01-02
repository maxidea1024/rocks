#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantSubgraphPins.h"

#include "../PlantGraphEditorLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/GraphEditing/GraphNodePropertyEdit.h>
#include <GraphView/GraphViewModel.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphReadView.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Subgraph/PlantGraphPins.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphNodes.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphRecord.h>

namespace rocks::plant {

namespace {

constexpr TextLiteral UpdatePinsTitle =
    Loc("PlantGraphEditor.Transaction.UpdateSubgraphPins", "Update Subgraph Pins");

bool AreEqualPins(const Array<PlantSubgraphPin>& left,
                  const Array<PlantSubgraphPin>& right) noexcept {
    bool isSame = left.Size() == right.Size();
    for (usize at = 0; isSame && at < left.Size(); ++at) {
        isSame = left[at].id == right[at].id && left[at].type == right[at].type &&
                 left[at].name.View() == right[at].name.View();
    }

    return isSame;
}

void HashPins(ContentHasher& hasher, const Array<PlantSubgraphPin>& pins) noexcept {
    const auto add = [&hasher](const auto& value) noexcept {
        hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(&value), sizeof(value)));
    };
    add(static_cast<uint64>(pins.Size()));
    for (const PlantSubgraphPin& pin : pins) {
        add(pin.id);
        add(pin.type);
        add(static_cast<uint64>(pin.name.View().ByteCount()));
        hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(pin.name.View().Data()),
                                        pin.name.View().ByteCount()));
    }
}

} // namespace

PlantSubgraphPins::PlantSubgraphPins(Allocator& allocator, editor::EditorAssetSession& session,
                                     const PlantGraphNodeRegistry& nodes) noexcept
    : allocator_(allocator), session_(session), nodes_(nodes),
      graphs_(allocator, session.Packages()), handled_(allocator),
      assetRevision_(session.Revision()) {
}

void PlantSubgraphPins::Follow() noexcept {
    bool isChanged = graphs_.DropChanged();
    if (assetRevision_ != session_.Revision()) {
        assetRevision_ = session_.Revision();
        // 읽지 못하던 그래프가 생겼을 수 있다.
        for (const Handled& handled : handled_) {
            isChanged = isChanged || (handled.pins == ContentHash{} && !handled.graph.IsNull());
        }
    }

    if (isChanged) {
        isDue_ = true;
        ++graphRevision_;
    }
}

// 그래프의 지금 핀을 settings에 적는다. 그래프를 읽지 못하면 그대로 두고 pins가 0이다.
Result<void> PlantSubgraphPins::ReadPins(PlantSubgraphSettings& settings, bool& isChanged,
                                         ContentHash& pins) noexcept {
    PlantGraphPins now(allocator_);
    isChanged = false;
    pins = {};
    if (!settings.graph.IsNull()) {
        EditorPackageSet& packages = session_.Packages();
        auto read = graphs_.Read(settings.graph, PlantSubgraphSource::Reader::CreateLambda(
                                                     [&](const nodegraph::GraphDocument& document,
                                                         Span<const PlantGraphParameter>) noexcept {
                                                         return ListPlantGraphPins(
                                                             nodes_, packages.Registry(),
                                                             packages.Access(), document, now);
                                                     }));
        if (!read) {
            return read;
        }
    }

    ContentHasher hasher;
    HashPins(hasher, now.inputs);
    HashPins(hasher, now.outputs);
    pins = hasher.Finish();
    isChanged =
        !AreEqualPins(settings.inputs, now.inputs) || !AreEqualPins(settings.outputs, now.outputs);
    settings.inputs = Move(now.inputs);
    settings.outputs = Move(now.outputs);
    return Result<void>::Success();
}

Result<void> PlantSubgraphPins::FitNode(const nodegraph::GraphNode& node, Fit& out) noexcept {
    EditorPackageSet& packages = session_.Packages();
    PlantSubgraphSettings settings(allocator_);
    auto step = LoadPlantSubgraph(packages.Registry(), packages.Access(), node, settings);
    bool isChanged = false;
    if (step) {
        out.graph = settings.graph.asset;
        step = ReadPins(settings, isChanged, out.pins);
    }

    if (!step) {
        // 까닭은 계산이 문제로 알린다.
        return step.Error() == ErrorCode::OutOfMemory ? Move(step) : Result<void>::Success();
    }

    return isChanged
               ? SavePlantSubgraph(packages.Registry(), packages.Access(), settings, out.properties)
               : Result<void>::Success();
}

const PlantSubgraphPins::Handled* PlantSubgraphPins::FindHandled(const Guid& node) const noexcept {
    for (const Handled& handled : handled_) {
        if (handled.node == node) {
            return &handled;
        }
    }

    return nullptr;
}

Result<void> PlantSubgraphPins::Remember(const Guid& node, const Fit& fit) noexcept {
    for (Handled& handled : handled_) {
        if (handled.node == node) {
            handled.graph = fit.graph;
            handled.pins = fit.pins;
            return Result<void>::Success();
        }
    }

    return handled_.TryPushBack({node, fit.graph, fit.pins});
}

Result<usize> PlantSubgraphPins::Update(editor::GraphViewModel& model, uint64 revision) noexcept {
    using Outcome = Result<usize>;
    // 실패해도 문서나 그래프가 바뀔 때까지 되풀이하지 않는다.
    const bool wasDue = isDue_;
    const uint64 wasRevision = seenRevision_;
    isDue_ = false;
    seenRevision_ = revision;
    const Name type = nodes_.Catalog().TypeName(PlantSubgraphNodeType);
    nodegraph::GraphCommandList list(allocator_);
    Array<Handled> fixed(allocator_);
    {
        auto read = model.Read();
        if (!read) {
            return Outcome::Failure(read.Error());
        }

        for (const nodegraph::Graph& graph : read.Value().Document().graphs) {
            for (const nodegraph::GraphNode& node : graph.nodes) {
                if (node.type != type) {
                    continue;
                }

                Fit fit(allocator_);
                if (auto done = FitNode(node, fit); !done) {
                    return Outcome::Failure(done.Error());
                }

                const Handled* const handled = FindHandled(node.id);
                // 이미 이 핀에 맞춘 노드가 다르면 사용자가 되돌린 것이다.
                const bool isUndone =
                    handled != nullptr && handled->graph == fit.graph && handled->pins == fit.pins;
                const bool isSame = fit.properties.IsEmpty() || isUndone;
                auto step = isSame ? Remember(node.id, fit)
                                   : fixed.TryPushBack({node.id, fit.graph, fit.pins});
                step = step && !isSame
                           ? list.SetNodeProperties(graph.id, node.id, fit.properties.View())
                           : Move(step);
                if (!step) {
                    return Outcome::Failure(step.Error());
                }
            }
        }
    }

    if (fixed.IsEmpty()) {
        return Outcome::Success(0);
    }

    const editor::GraphEditResult done = model.Execute(list, Text(UpdatePinsTitle));
    if (!done.IsSuccess()) {
        if (done.issue == editor::CommandIssue::Busy || done.error == ErrorCode::Busy) {
            isDue_ = wasDue;
            seenRevision_ = wasRevision;
            return Outcome::Success(0);
        }

        return Outcome::Failure(done.error == ErrorCode::None ? ErrorCode::InvalidArgument
                                                              : done.error);
    }

    for (const Handled& handled : fixed) {
        Fit fit(allocator_);
        fit.graph = handled.graph;
        fit.pins = handled.pins;
        if (auto kept = Remember(handled.node, fit); !kept) {
            return Outcome::Failure(kept.Error());
        }
    }

    return Outcome::Success(fixed.Size());
}

Result<void> PlantSubgraphPins::Adjust(editor::GraphNodePropertyChange& change) noexcept {
    const Name type = nodes_.Catalog().TypeName(PlantSubgraphNodeType);
    for (editor::GraphNodePropertyEdit& edit : change.nodes) {
        const nodegraph::Graph* const graph = change.view.FindGraph(edit.place.graph);
        const nodegraph::GraphNode* const found =
            graph != nullptr ? change.view.FindNode(*graph, edit.place.node) : nullptr;
        if (found == nullptr || found->type != type) {
            continue;
        }

        nodegraph::GraphNode wanted(allocator_);
        wanted.id = found->id;
        wanted.type = found->type;
        if (auto copied = wanted.properties.bytes.TryAppend(edit.properties.View()); !copied) {
            return copied;
        }

        Fit fit(allocator_);
        if (auto done = FitNode(wanted, fit); !done) {
            return done;
        }

        if (!fit.properties.IsEmpty()) {
            edit.properties = Move(fit.properties);
        }
    }

    return Result<void>::Success();
}

Result<void> PlantSubgraphPins::FillNew(AssetId graph, Array<uint8>& properties) noexcept {
    EditorPackageSet& packages = session_.Packages();
    PlantSubgraphSettings settings(allocator_);
    bool isChanged = false;
    ContentHash pins{};
    auto step = settings.graph.TryAssign(graph, StringView());
    step = step ? ReadPins(settings, isChanged, pins) : Move(step);
    return step ? SavePlantSubgraph(packages.Registry(), packages.Access(), settings, properties)
                : Move(step);
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
