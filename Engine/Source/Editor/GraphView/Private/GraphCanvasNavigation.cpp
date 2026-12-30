#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <UiFramework/Application/Commands.h>

// 그래프 사이를 옮기는 키와 알림이다(Docs/Design/NodeGraph 11.4.20절). 어디로 갈지는 처리기
// (GraphNavigator)가 정한다.
namespace rocks::editor {

void GraphCanvas::SetOnGraphSwitched(GraphSwitchedHandler&& handler) noexcept {
    onGraphSwitched_ = Move(handler);
}

void GraphCanvas::SetOnNavigate(NavigateHandler&& handler,
                                CanNavigateHandler&& canHandle) noexcept {
    onNavigate_ = Move(handler);
    canNavigate_ = Move(canHandle);
}

void GraphCanvas::SetOnPresentationChanged(Delegate<void()>&& handler) noexcept {
    onPresentationChanged_ = Move(handler);
}

bool GraphCanvas::TakesNavigation() const noexcept {
    return onNavigate_.IsBound() && model_.Get() != nullptr && !EditBusy();
}

bool GraphCanvas::CanNavigate(GraphNavigation where) const noexcept {
    return TakesNavigation() && (!canNavigate_.IsBound() || canNavigate_.Execute(where));
}

bool GraphCanvas::Navigate(GraphNavigation where) noexcept {
    return TakesNavigation() && onNavigate_.Execute(where);
}

Result<void> GraphCanvas::MapNavigationCommands(const ui::CommandSet& graphEditor,
                                                ui::CommandList& list) noexcept {
    GraphCanvas* self = this;
    const struct {
        Guid id;
        GraphNavigation where;
    } commands[] = {{GraphGoToParentCommand, GraphNavigation::Parent},
                    {GraphGoToChildCommand, GraphNavigation::Child}};
    for (const auto& command : commands) {
        if (graphEditor.Find(command.id) == nullptr) {
            Log::Warning(LogGraphView,
                         "A graph canvas found no graph editor command {Command} to map",
                         command.id);
            continue;
        }

        auto mapped = list.Map(
            command.id,
            {.execute = Delegate<void()>::CreateLambda(
                 [self, where = command.where]() noexcept { (void)self->Navigate(where); }),
             .canExecute = Delegate<bool()>::CreateLambda(
                 [self, where = command.where]() noexcept { return self->CanNavigate(where); })});
        if (!mapped) {
            return mapped;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
