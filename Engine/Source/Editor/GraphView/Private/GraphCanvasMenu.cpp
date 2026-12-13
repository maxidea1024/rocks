#include <GraphView/GraphCanvas.h>

#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphActionMenu.h>
#include <Localization/Loc.h>
#include <NodeGraphTools/GraphActions.h>
#include <PlatformWindow/Clipboard.h>
#include <UiFramework/Popups/MenuAnchor.h>

// 캔버스의 노드 생성 메뉴다(Docs/Design/NodeGraph 11.4.7절 GD-V49 — UE SGraphEditorActionMenu를
// SGraphPanel이 띄우는 길): 빈 곳·연결선 오른쪽 클릭과 핀 밖 연결 drop에서 메뉴를 열고, 고른 항목의
// 명령을 Execute 하나로 보낸 뒤 새 노드를 선택한다.
namespace rocks::editor {

namespace {

// 메뉴 검색 상자의 클립보드다(OS 클립보드).
ui::Platform GraphCanvasMenuClipboard() noexcept {
    return ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                        .writeClipboardText = &platform::WriteClipboardText};
}

Result<void> ToGraphMenuPins(Span<const GraphPinRef> pins,
                             Array<nodegraph::GraphMenuPin>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(pins.Size()); !reserved) {
        return reserved;
    }

    for (const GraphPinRef& pin : pins) {
        (void)out.TryPushBack(
            nodegraph::GraphMenuPin{nodegraph::PinRef{pin.node, pin.pin}, pin.direction});
    }

    return Result<void>::Success();
}

} // namespace

Result<void> GraphCanvas::OpenActionMenu(Vec2 graphPoint, Span<const GraphPinRef> fromPins,
                                         uint32 user) noexcept {
    if (actionAnchor_.Get() == nullptr || model_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (model_->IsReadOnly()) {
        Log::Info(LogGraphView, "A graph canvas node menu was not opened; the graph is read-only");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    CloseActionMenu();
    menuPins_.Clear();
    if (auto copied = menuPins_.TryAppend(fromPins); !copied) {
        Log::Warning(LogGraphView, "A graph canvas could not open its node menu ({Error})",
                     ErrorCodeName(copied.Error()));
        return copied;
    }

    Result<void> collected = Result<void>::Success();
    {
        auto read = model_->Read();
        if (!read) {
            collected = Result<void>::Failure(read.Error());
        } else {
            Array<nodegraph::GraphMenuPin> pins(allocator_);
            collected = ToGraphMenuPins(fromPins, pins);
            if (collected) {
                const nodegraph::GraphReadView view = read.Value().View();
                const nodegraph::GraphMenuQuery query{.view = &view,
                                                      .layout = &read.Value().Layout(),
                                                      .graph = graph_,
                                                      .position = graphPoint,
                                                      .fromPins = pins.View()};
                collected = nodegraph::CollectGraphActions(query, allocator_, menuEntries_);
            }
        }
    }

    if (!collected) {
        menuEntries_.Clear();
        Log::Warning(LogGraphView, "A graph canvas could not collect its node menu ({Error})",
                     ErrorCodeName(collected.Error()));
        return collected;
    }

    menuGraphPoint_ = graphPoint;
    // 메뉴는 그 그래프 점의 패널 자리에서 연다(anchor는 원점에 크기 0 — UiToolkit 26.9절).
    // factory가 모은 항목을 복사해 간다.
    auto opened =
        actionAnchor_->OpenAt(view_.GraphToPanel(graphPoint), user, ui::FocusCause::Pointer);
    menuEntries_.Clear();
    if (!opened) {
        Log::Warning(LogGraphView, "A graph canvas could not open its node menu ({Error})",
                     ErrorCodeName(opened.Error()));
    }

    return opened;
}

void GraphCanvas::CloseActionMenu() noexcept {
    if (actionAnchor_.Get() != nullptr) {
        actionAnchor_->Close();
    }
}

bool GraphCanvas::ActionMenuOpen() const noexcept {
    return actionAnchor_.Get() != nullptr && actionAnchor_->IsOpen();
}

GraphActionMenu* GraphCanvas::OpenedActionMenu() const noexcept {
    if (!ActionMenuOpen()) {
        return nullptr;
    }

    ui::Element* content = actionAnchor_->MenuContent();
    return content != nullptr && content->IsA<GraphActionMenu>()
               ? &ui::StaticElementCast<GraphActionMenu>(*content)
               : nullptr;
}

bool GraphCanvas::ActionMenuAvailable() const noexcept {
    return actionAnchor_.Get() != nullptr && model_.Get() != nullptr && !model_->IsReadOnly();
}

bool GraphCanvas::CanPlaceNode() const noexcept {
    return onConnectionDrop_.IsBound() || ActionMenuAvailable();
}

Result<SharedPtr<ui::Element>> GraphCanvas::MakeActionMenu() noexcept {
    auto menu = SharedPtr<GraphActionMenu>::TryMake(allocator_, allocator_, shaper_,
                                                    GraphCanvasMenuClipboard());
    if (!menu) {
        return Result<SharedPtr<ui::Element>>::Failure(menu.Error());
    }

    if (auto ready = menu.Value()->Initialize(
            menuEntries_.View(),
            GraphActionMenu::ChooseHandler::CreateRaw(this, &GraphCanvas::ChooseAction));
        !ready) {
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(menu.Value());
}

void GraphCanvas::ChooseAction(const nodegraph::GraphActionEntry& entry) noexcept {
    // UE처럼 메뉴를 닫은 뒤 실행한다(SGraphEditorActionMenu OnActionSelected — DismissAllMenus).
    // 끈 핀은 닫기 전에 옮겨 둔다.
    // 옮긴 원본은 같은 allocator로 빈 채다(다음 열기가 채운다).
    const Array<GraphPinRef> fromPins(Move(menuPins_));
    CloseActionMenu();
    const SharedPtr<GraphViewModel> model = model_;
    if (model.Get() == nullptr || model->IsReadOnly()) {
        Log::Info(LogGraphView,
                  "A graph canvas node menu entry was not run; the graph is closed or read-only");
        return;
    }

    nodegraph::GraphIdSource* ids = model->Ids();
    if (ids == nullptr) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not add a node; its model has no id source");
        return;
    }

    nodegraph::GraphCommandList list(allocator_);
    Result<void> built = Result<void>::Success();
    {
        // 읽기는 Execute 전에 놓는다(세션 Borrow).
        auto read = model->Read();
        if (!read) {
            built = Result<void>::Failure(read.Error());
        } else {
            Array<nodegraph::GraphMenuPin> pins(allocator_);
            built = ToGraphMenuPins(fromPins.View(), pins);
            if (built) {
                const nodegraph::GraphReadView view = read.Value().View();
                const nodegraph::GraphMenuQuery query{.view = &view,
                                                      .layout = &read.Value().Layout(),
                                                      .graph = graph_,
                                                      .position = menuGraphPoint_,
                                                      .fromPins = pins.View()};
                built = nodegraph::BuildGraphActionCommands(query, entry, *ids, allocator_, list);
            }
        }
    }

    if (!built) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not build the commands for node menu entry '{Name}' "
                     "({Error}); the graph is unchanged",
                     entry.displayName, ErrorCodeName(built.Error()));
        return;
    }

    Array<Guid> added(allocator_);
    for (const nodegraph::GraphCommand& command : list.View()) {
        if (command.kind == nodegraph::GraphCommandKind::AddNode) {
            if (auto pushed = added.TryPushBack(command.nodeData.id); !pushed) {
                Log::Warning(LogGraphView,
                             "A graph canvas could not keep the new node selection ({Error})",
                             ErrorCodeName(pushed.Error()));
                break;
            }
        }
    }

    // 도메인 항목은 그 이름을 undo 제목으로 쓴다(UE FEdGraphSchemaAction 이름 — 원문 그대로).
    const Text title = entry.kind == nodegraph::GraphActionKind::Domain
                           ? Text::FromValue(entry.displayName)
                           : Text(Loc("GraphView.AddNode", "Add Node"));
    const GraphEditResult result = model->Execute(list, title);
    if (!result.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not run node menu entry '{Name}' (issue {Issue}, "
                     "{Error}); the graph is unchanged",
                     entry.displayName, static_cast<uint32>(result.issue),
                     ErrorCodeName(result.error));
        return;
    }

    if (model_.Get() == model.Get()) {
        SetSelection(added.View());
    }
}

} // namespace rocks::editor
