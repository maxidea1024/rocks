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

StringView NameOfSeverity(editor::MessageLogSeverity severity) noexcept {
    return severity == editor::MessageLogSeverity::Error ? "Error" : "Warning";
}

} // namespace

PlantGraphMessages::PlantGraphMessages(Allocator& allocator,
                                       WeakPtr<editor::GraphCanvas> canvas) noexcept
    : allocator_(allocator), canvas_(Move(canvas)), lines_(allocator) {
}

Result<void> PlantGraphMessages::Show(Span<const nodegraph::GraphDiagnostic> items) noexcept {
    Array<Line> lines(allocator_);
    if (!items.IsEmpty()) {
        const SharedPtr<editor::GraphCanvas> canvas = editor::LockOpenGraphCanvas(canvas_);
        if (!canvas) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        auto read = canvas->Model()->Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        for (const nodegraph::GraphDiagnostic& item : items) {
            Line line(allocator_);
            line.severity = item.severity == nodegraph::GraphDiagnosticSeverity::Error
                                ? editor::MessageLogSeverity::Error
                                : editor::MessageLogSeverity::Warning;
            line.graphId = item.graph;
            line.nodeId = item.node;
            if (auto copied = line.text.TryAssign(item.message.View()); !copied) {
                return copied;
            }

            if (auto named = ReadNodeName(read.Value(), *canvas, item, line.node); !named) {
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

Result<void> PlantGraphMessages::ReadNodeName(const editor::GraphViewRead& read,
                                              const editor::GraphCanvas& canvas,
                                              const nodegraph::GraphDiagnostic& item,
                                              String& out) const noexcept {
    const nodegraph::GraphReadView view = read.View();
    const nodegraph::Graph* const graph = view.FindGraph(item.graph);
    const nodegraph::GraphNode* const node =
        graph != nullptr ? view.FindNode(*graph, item.node) : nullptr;
    return node != nullptr ? editor::ReadGraphNodeDisplayName(
                                 view, *node, canvas.PinPresenter().Get(), allocator_, out)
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
    return lines_[index].nodeId != Guid{} && editor::LockOpenGraphCanvas(canvas_);
}

void PlantGraphMessages::Open(usize index) noexcept {
    const SharedPtr<editor::GraphCanvas> canvas = editor::LockOpenGraphCanvas(canvas_);
    if (canvas && lines_[index].nodeId != Guid{}) {
        const Guid nodes[] = {lines_[index].nodeId};
        // 그래프가 없으면 캔버스가 Warning을 남긴다.
        (void)canvas->ShowNodes(lines_[index].graphId, nodes);
    }
}

Text PlantGraphMessages::OpenLabel(usize index) const noexcept {
    return lines_[index].nodeId != Guid{} ? Text(GoToNodeText) : Text();
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
