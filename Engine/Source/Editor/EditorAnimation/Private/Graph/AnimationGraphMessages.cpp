#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphMessages.h"

#include "../EditorAnimationLog.h"
#include "AnimationGraphChecker.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <GraphView/GraphActiveCanvas.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphDisplayName.h>
#include <GraphView/GraphViewModel.h>
#include <GraphView/GraphViewRead.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphDiagnostic.h>

namespace rocks::editor {

namespace animation_graph_messages {

constexpr TextLiteral ErrorCountText =
    Loc("AnimationGraphEditor.Messages.Errors", "{Errors, plural, one {# error} other {# errors}}");
constexpr TextLiteral WarningCountText =
    Loc("AnimationGraphEditor.Messages.Warnings",
        "{Warnings, plural, one {# warning} other {# warnings}}");
constexpr TextLiteral ErrorAndWarningCountText =
    Loc("AnimationGraphEditor.Messages.ErrorsAndWarnings",
        "{Errors, plural, one {# error} other {# errors}}, {Warnings, plural, one {# warning} "
        "other {# warnings}}");
constexpr TextLiteral ProblemText =
    Loc("AnimationGraphEditor.Messages.NotChecked",
        "This graph could not be checked ({Error}). See the Output Log for details.");
constexpr TextLiteral GoToNodeText = Loc("AnimationGraphEditor.Messages.GoToNode", "Go to Node");
constexpr TextLiteral GoToGraphText = Loc("AnimationGraphEditor.Messages.GoToGraph", "Go to Graph");

StringView NameOf(MessageLogSeverity severity) noexcept {
    return severity == MessageLogSeverity::Error ? "Error" : "Warning";
}

} // namespace animation_graph_messages

AnimationGraphMessages::AnimationGraphMessages(Allocator& allocator,
                                               SharedPtr<GraphActiveCanvas> active,
                                               RevealHandler&& reveal) noexcept
    : allocator_(allocator), active_(Move(active)), reveal_(Move(reveal)), lines_(allocator) {
}

Result<void> AnimationGraphMessages::Show(const AnimationGraphChecker& checker) noexcept {
    const ErrorCode problem = checker.Error();
    Array<Line> lines(allocator_);
    if (problem == ErrorCode::None) {
        if (auto read = ReadLines(checker, lines); !read) {
            return read;
        }
    }

    if (problem == problem_ && SameLines(lines, lines_)) {
        return Result<void>::Success();
    }

    problem_ = problem;
    lines_ = Move(lines);
    errors_ = problem == ErrorCode::None ? checker.ErrorCount() : 0;
    ++version_;
    return Result<void>::Success();
}

bool AnimationGraphMessages::SameLines(const Array<Line>& left, const Array<Line>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        const Line& a = left[index];
        const Line& b = right[index];
        if (a.severity != b.severity || a.graphId != b.graphId || a.nodeId != b.nodeId ||
            a.text.View() != b.text.View() || a.node.View() != b.node.View()) {
            return false;
        }
    }

    return true;
}

Result<void> AnimationGraphMessages::ReadLines(const AnimationGraphChecker& checker,
                                               Array<Line>& out) const noexcept {
    const Span<const nodegraph::GraphDiagnostic> items = checker.Diagnostics();
    if (items.IsEmpty()) {
        return Result<void>::Success();
    }

    const SharedPtr<GraphCanvas> canvas = active_->canvas.Lock();
    if (!canvas || !canvas->Model()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto read = canvas->Model()->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    for (usize index = 0; index < items.Size(); ++index) {
        const nodegraph::GraphDiagnostic& item = items[index];
        Line line(allocator_);
        line.severity =
            index < checker.ErrorCount() ? MessageLogSeverity::Error : MessageLogSeverity::Warning;
        line.graphId = item.graph;
        line.nodeId = item.node;
        if (auto copied = line.text.TryAssign(item.message.View()); !copied) {
            return copied;
        }

        if (auto named = ReadNodeName(read.Value(), item, line.node); !named) {
            return named;
        }

        if (auto added = out.TryPushBack(Move(line)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphMessages::ReadNodeName(const GraphViewRead& read,
                                                  const nodegraph::GraphDiagnostic& item,
                                                  String& out) const noexcept {
    const nodegraph::GraphReadView view = read.View();
    const nodegraph::Graph* const graph = view.FindGraph(item.graph);
    const nodegraph::GraphNode* const node =
        graph != nullptr ? view.FindNode(*graph, item.node) : nullptr;
    const SharedPtr<GraphCanvas> canvas = active_->canvas.Lock();
    if (node == nullptr || !canvas) {
        return Result<void>::Success();
    }

    return ReadGraphNodeDisplayName(view, *node, canvas->PinPresenter().Get(), allocator_, out);
}

MessageLogMessageView AnimationGraphMessages::At(usize index) const noexcept {
    const Line& line = lines_[index];
    return {.severity = line.severity,
            .text = line.text.View(),
            .location = {.name = line.node.View()}};
}

Result<void> AnimationGraphMessages::AppendCopyText(usize index,
                                                    StringBuilderBase& out) const noexcept {
    const Line& line = lines_[index];
    const StringView severity = animation_graph_messages::NameOf(line.severity);
    return line.node.IsEmpty()
               ? out.TryAppendFormat("{}: {}", severity, line.text.View())
               : out.TryAppendFormat("{}: {}: {}", severity, line.node.View(), line.text.View());
}

Text AnimationGraphMessages::StatusText() const noexcept {
    using namespace animation_graph_messages;
    if (problem_ != ErrorCode::None) {
        return Text::Format(ProblemText, {{"Error", Text::FromValue(ErrorCodeName(problem_))}});
    }

    const uint64 errors = errors_;
    const uint64 warnings = lines_.Size() - errors_;
    if (errors != 0 && warnings != 0) {
        return Text::Format(ErrorAndWarningCountText, {{"Errors", errors}, {"Warnings", warnings}});
    }

    if (errors != 0) {
        return Text::Format(ErrorCountText, {{"Errors", errors}});
    }

    return warnings != 0 ? Text::Format(WarningCountText, {{"Warnings", warnings}}) : Text();
}

bool AnimationGraphMessages::CanOpen(usize index) const noexcept {
    return lines_[index].graphId != Guid{} && active_->canvas.Lock();
}

void AnimationGraphMessages::Open(usize index) noexcept {
    const Guid graph = lines_[index].graphId;
    const Guid node = lines_[index].nodeId;
    const SharedPtr<GraphCanvas> canvas =
        graph != Guid{} ? reveal_.Execute(graph) : SharedPtr<GraphCanvas>();
    if (!canvas) {
        return;
    }

    if (node != Guid{}) {
        const Guid nodes[] = {node};
        // 그래프가 없으면 캔버스가 Warning을 남긴다.
        (void)canvas->ShowNodes(graph, nodes);
        return;
    }

    if (auto shown = canvas->SetGraph(graph); !shown) {
        Log::Warning(LogEditorAnimation, "The graph of a message could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

Text AnimationGraphMessages::OpenLabel(usize index) const noexcept {
    return Text(lines_[index].nodeId != Guid{} ? animation_graph_messages::GoToNodeText
                                               : animation_graph_messages::GoToGraphText);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
