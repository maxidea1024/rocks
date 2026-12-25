#include "GraphViewLog.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <UiFramework/Application/Commands.h>

// 보기 북마크다(Docs/Design/NodeGraph 11.4.14절 GD-V120 — UE FGraphEditorCommands Quick Jump). 값은
// 그래프마다 문서의 배치에 있다.
namespace rocks::editor {

namespace {

constexpr TextLiteral QuickJumpSetTitle =
    Loc("GraphView.QuickJump.SetTitle", "Set Quick Jump", {.note = "Undo history entry"});
constexpr TextLiteral QuickJumpClearTitle =
    Loc("GraphView.QuickJump.ClearTitle", "Clear Quick Jump", {.note = "Undo history entry"});
constexpr TextLiteral QuickJumpClearAllTitle = Loc(
    "GraphView.QuickJump.ClearAllTitle", "Clear All Quick Jumps", {.note = "Undo history entry"});

const nodegraph::GraphLayout* FindQuickJumpLayout(const nodegraph::GraphDocumentLayout& layout,
                                                  Guid graph) noexcept {
    for (const nodegraph::GraphLayout& entry : layout.graphs) {
        if (entry.graph == graph) {
            return &entry;
        }
    }

    return nullptr;
}

} // namespace

Optional<nodegraph::Bookmark> GraphCanvas::QuickJump(uint32 number) const noexcept {
    if (model_.Get() == nullptr) {
        return {};
    }

    auto read = model_->Read();
    if (!read) {
        Log::Warning(LogGraphView, "A graph canvas could not read its quick jumps ({Error})",
                     ErrorCodeName(read.Error()));
        return {};
    }

    const nodegraph::GraphLayout* layout = FindQuickJumpLayout(read.Value().Layout(), graph_);
    if (layout == nullptr) {
        return {};
    }

    for (const nodegraph::Bookmark& bookmark : layout->bookmarks) {
        if (bookmark.number == number) {
            return bookmark;
        }
    }

    return {};
}

bool GraphCanvas::ExecuteQuickJumpEdit(const nodegraph::GraphCommandList& list,
                                       const Text& title) noexcept {
    // 통지 처리기가 모델을 바꿀 수 있어 쥐고 실행한다.
    const SharedPtr<GraphViewModel> model = model_;
    const GraphEditResult executed = model->Execute(list, title);
    if (!executed.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not change its quick jumps ({Error}, issue {Issue})",
                     ErrorCodeName(executed.error), static_cast<uint32>(executed.issue));
    }

    return executed.IsSuccess();
}

bool GraphCanvas::SetQuickJump(uint32 number) noexcept {
    const Vec2 size = GetGeometry().size;
    if (number >= GraphQuickJumpCount || !EditReady("set a quick jump", true, false) ||
        size.x <= 0.0f || size.y <= 0.0f) {
        return false;
    }

    const nodegraph::Bookmark bookmark{
        .number = number, .viewCenter = view_.Center(size), .zoom = view_.Zoom()};
    // 같은 보기를 다시 적으면 undo 항목을 남기지 않는다.
    const Optional<nodegraph::Bookmark> kept = QuickJump(number);
    if (kept && kept->viewCenter == bookmark.viewCenter && kept->zoom == bookmark.zoom) {
        return true;
    }

    nodegraph::GraphCommandList list(allocator_);
    if (auto added = list.SetBookmark(graph_, bookmark); !added) {
        Log::Warning(LogGraphView, "A graph canvas could not build a quick jump ({Error})",
                     ErrorCodeName(added.Error()));
        return false;
    }

    return ExecuteQuickJumpEdit(list, Text(QuickJumpSetTitle));
}

bool GraphCanvas::GoToQuickJump(uint32 number) noexcept {
    const Vec2 size = GetGeometry().size;
    const Optional<nodegraph::Bookmark> kept = QuickJump(number);
    if (!kept || EditBusy() || size.x <= 0.0f || size.y <= 0.0f) {
        return false;
    }

    GraphViewTransform view = view_;
    view.SetZoomAmount(kept->zoom);
    view.SetCenter(kept->viewCenter, size);
    SetView(view);
    return true;
}

bool GraphCanvas::ClearQuickJump(uint32 number) noexcept {
    if (!EditReady("clear a quick jump", true, false) || !QuickJump(number)) {
        return false;
    }

    nodegraph::GraphCommandList list(allocator_);
    if (auto added = list.ClearBookmark(graph_, number); !added) {
        Log::Warning(LogGraphView, "A graph canvas could not clear a quick jump ({Error})",
                     ErrorCodeName(added.Error()));
        return false;
    }

    return ExecuteQuickJumpEdit(list, Text(QuickJumpClearTitle));
}

bool GraphCanvas::ClearAllQuickJumps() noexcept {
    if (!EditReady("clear its quick jumps", true, false)) {
        return false;
    }

    nodegraph::GraphCommandList list(allocator_);
    bool any = false;
    for (uint32 number = 0; number < GraphQuickJumpCount; ++number) {
        if (!QuickJump(number)) {
            continue;
        }

        any = true;
        if (auto added = list.ClearBookmark(graph_, number); !added) {
            Log::Warning(LogGraphView, "A graph canvas could not clear its quick jumps ({Error})",
                         ErrorCodeName(added.Error()));
            return false;
        }
    }

    return any && ExecuteQuickJumpEdit(list, Text(QuickJumpClearAllTitle));
}

Result<void> GraphCanvas::MapQuickJumpCommands(const ui::CommandSet& graphEditor,
                                               ui::CommandList& list) noexcept {
    GraphCanvas* self = this;
    // 셋은 DefineGraphEditorCommands가 한꺼번에 채운다. 없는 셋(시험의 작은 셋)이면 잇지 않는다.
    if (graphEditor.Find(GraphClearAllQuickJumpsCommand) == nullptr) {
        Log::Warning(LogGraphView, "A graph canvas found no graph editor command {Command} to map",
                     GraphClearAllQuickJumpsCommand);
        return Result<void>::Success();
    }

    const auto canEdit = [self]() noexcept {
        return Delegate<bool()>::CreateLambda([self]() noexcept { return self->EditIdle(); });
    };
    for (uint32 number = 0; number < GraphQuickJumpCount; ++number) {
        auto mapped =
            list.Map(GraphQuickJumpCommand(number),
                     {.execute = Delegate<void()>::CreateLambda(
                          [self, number]() noexcept { (void)self->GoToQuickJump(number); }),
                      .canExecute = Delegate<bool()>::CreateLambda([self]() noexcept {
                          return self->model_.Get() != nullptr && !self->EditBusy();
                      })});
        if (mapped) {
            mapped = list.Map(GraphSetQuickJumpCommand(number),
                              {.execute = Delegate<void()>::CreateLambda(
                                   [self, number]() noexcept { (void)self->SetQuickJump(number); }),
                               .canExecute = canEdit()});
        }

        if (mapped) {
            mapped = list.Map(GraphClearQuickJumpCommand(number),
                              {.execute = Delegate<void()>::CreateLambda([self, number]() noexcept {
                                   (void)self->ClearQuickJump(number);
                               }),
                               .canExecute = canEdit()});
        }

        if (!mapped) {
            return mapped;
        }
    }

    return list.Map(GraphClearAllQuickJumpsCommand,
                    {.execute = Delegate<void()>::CreateLambda(
                         [self]() noexcept { (void)self->ClearAllQuickJumps(); }),
                     .canExecute = canEdit()});
}

} // namespace rocks::editor
