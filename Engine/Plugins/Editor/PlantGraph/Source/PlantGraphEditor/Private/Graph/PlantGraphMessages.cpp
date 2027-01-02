#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantGraphMessages.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphDisplayName.h>
#include <GraphView/GraphEditorActions.h>
#include <GraphView/GraphViewModel.h>
#include <GraphView/GraphViewRead.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphDiagnostic.h>

namespace rocks::plant {

namespace {

constexpr TextLiteral GoToNodeText = Loc("PlantGraphEditor.Messages.GoToNode", "Go to Node");
constexpr TextLiteral OpenGraphText =
    Loc("PlantGraphEditor.Messages.OpenGraph", "Open Plant Graph");

StringView NameOfSeverity(editor::MessageLogSeverity severity) noexcept {
    return severity == editor::MessageLogSeverity::Error ? "Error" : "Warning";
}

} // namespace

PlantGraphMessages::PlantGraphMessages(Allocator& allocator, WeakPtr<editor::GraphCanvas> canvas,
                                       const PlantGraphNavigator* navigator) noexcept
    : allocator_(allocator), canvas_(Move(canvas)), navigator_(navigator), lines_(allocator) {
}

Result<void> PlantGraphMessages::Show(Span<const nodegraph::GraphDiagnostic> items,
                                      Span<const PlantGraphPlace> places) noexcept {
    Array<Line> lines(allocator_);
    if (!items.IsEmpty()) {
        for (const nodegraph::GraphDiagnostic& item : items) {
            Line line(allocator_);
            line.severity = item.severity == nodegraph::GraphDiagnosticSeverity::Error
                                ? editor::MessageLogSeverity::Error
                                : editor::MessageLogSeverity::Warning;
            line.graphId = item.graph;
            line.nodeId = item.node;
            if (lines.Size() < places.Size()) {
                line.place = places[lines.Size()];
            }

            if (auto copied = line.text.TryAssign(item.message.View()); !copied) {
                return copied;
            }

            if (auto named = ReadNodeName(item, line.node); !named) {
                return named;
            }

            if (auto added = lines.TryPushBack(Move(line)); !added) {
                return added;
            }
        }
    }

    lines_ = Move(lines);
    ++version_;
    return Result<void>::Success();
}

Result<void> PlantGraphMessages::ReadNodeName(const nodegraph::GraphDiagnostic& item,
                                              String& out) const noexcept {
    const SharedPtr<editor::GraphCanvas> canvas = editor::LockOpenGraphCanvas(canvas_);
    if (!canvas) {
        return Result<void>::Success();
    }

    auto read = canvas->Model()->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* const graph = view.FindGraph(item.graph);
    const nodegraph::GraphNode* const node =
        graph != nullptr ? view.FindNode(*graph, item.node) : nullptr;
    return node != nullptr ? editor::ReadGraphNodeDisplayName(
                                 view, *node, canvas->PinPresenter().Get(), allocator_, out)
                           : Result<void>::Success();
}

editor::MessageLogMessageView PlantGraphMessages::At(usize index) const noexcept {
    const Line& line = lines_[index];
    return {.severity = line.severity,
            .text = line.text.View(),
            .location = {.name = line.node.View()}};
}

Result<void> PlantGraphMessages::AppendCopyText(usize index,
                                                StringBuilderBase& out) const noexcept {
    const Line& line = lines_[index];
    const StringView severity = NameOfSeverity(line.severity);
    return line.node.IsEmpty()
               ? out.TryAppendFormat("{}: {}", severity, line.text.View())
               : out.TryAppendFormat("{}: {}: {}", severity, line.node.View(), line.text.View());
}

bool PlantGraphMessages::CanOpen(usize index) const noexcept {
    const Line& line = lines_[index];
    return line.place.asset.IsNull()
               ? line.nodeId != Guid{} && editor::LockOpenGraphCanvas(canvas_)
               : navigator_ != nullptr && navigator_->CanOpen(line.place.asset);
}

void PlantGraphMessages::Open(usize index) noexcept {
    if (!lines_[index].place.asset.IsNull()) {
        // 여는 동안 이 목록이 바뀔 수 있다.
        const PlantGraphPlace place = lines_[index].place;
        if (navigator_ != nullptr) {
            navigator_->Open(place);
        }

        return;
    }

    const SharedPtr<editor::GraphCanvas> canvas = editor::LockOpenGraphCanvas(canvas_);
    if (canvas && lines_[index].nodeId != Guid{}) {
        const Guid nodes[] = {lines_[index].nodeId};
        // 그래프가 없으면 캔버스가 Warning을 남긴다.
        (void)canvas->ShowNodes(lines_[index].graphId, nodes);
    }
}

Text PlantGraphMessages::OpenLabel(usize index) const noexcept {
    if (!lines_[index].place.asset.IsNull()) {
        return Text(OpenGraphText);
    }

    return lines_[index].nodeId != Guid{} ? Text(GoToNodeText) : Text();
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
