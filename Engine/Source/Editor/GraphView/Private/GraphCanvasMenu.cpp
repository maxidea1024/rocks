#include <GraphView/GraphCanvas.h>

#include "GraphCanvasActions.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphCommentAction.h>
#include <Localization/Loc.h>
#include <NodeGraphTools/GraphActions.h>
#include <UiFramework/Popups/MenuAnchor.h>

// 캔버스의 노드 생성 메뉴다(Docs/Design/NodeGraph 11.4.7절 GD-V49 — UE SGraphEditorActionMenu를
// SGraphPanel이 띄우는 길): 빈 곳·연결선 오른쪽 클릭과 핀 밖 연결 drop에서 메뉴를 열고, 고른 항목의
// 명령을 Execute 하나로 보낸 뒤 새 노드를 선택한다.
namespace rocks::editor {

namespace {

// 여기에 붙이기 항목이다(UE "Paste Here"). 항목 글은 StringView라 번역 문구를 담지 못한다(등록 노드
// 이름과 같은 원문이다).
constexpr StringView PasteHereAction = "Paste Here";
constexpr StringView PasteHereToolTip = "Pastes copied items at this location.";

Result<void> ToGraphMenuPins(Span<const GraphPinRef> pins,
                             Array<nodegraph::GraphMenuPin>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(pins.Size()); !reserved) {
        return reserved;
    }

    for (const GraphPinRef& pin : pins) {
        (void)out.TryPushBack(ToGraphMenuPin(pin));
    }

    return Result<void>::Success();
}

} // namespace

Result<void> GraphCanvas::OpenActionMenu(Vec2 graphPoint, Span<const GraphPinRef> fromPins,
                                         uint32 user) noexcept {
    return OpenMenu(graphPoint, fromPins, {}, user);
}

Result<void> GraphCanvas::OpenNodeTypeMenu(Vec2 graphPoint, GraphNodeTypeMenu&& menu,
                                           uint32 user) noexcept {
    if (!menu.chosen.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return OpenMenu(graphPoint, {}, Move(menu), user);
}

Result<void> GraphCanvas::OpenMenu(Vec2 graphPoint, Span<const GraphPinRef> fromPins,
                                   GraphNodeTypeMenu&& host, uint32 user) noexcept {
    if (actionAnchor_.Get() == nullptr || model_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (model_->IsReadOnly()) {
        Log::Info(LogGraphView, "A graph canvas node menu was not opened; the graph is read-only");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    CloseActionMenu();
    CloseContextMenu();
    hostMenu_ = Move(host);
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
                if (collected && !hostMenu_.chosen.IsBound()) {
                    collected = AppendSourceEntries(query);
                }
            }
        }
    }

    if (collected) {
        FilterMenuEntries();
        collected = AppendCanvasActions();
    }

    if (!collected) {
        menuEntries_.Clear();
        Log::Warning(LogGraphView, "A graph canvas could not collect its node menu ({Error})",
                     ErrorCodeName(collected.Error()));
        return collected;
    }

    menuGraphPoint_ = graphPoint;
    menuUser_ = user;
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

Result<void> GraphCanvas::AppendSourceEntries(const nodegraph::GraphMenuQuery& query) noexcept {
    if (!menuEntrySource_.IsBound()) {
        return Result<void>::Success();
    }

    const usize own = menuEntries_.Size();
    if (auto added = menuEntrySource_.Execute(query, menuEntries_); !added) {
        return added;
    }

    // 정렬의 마지막 기준이다(모은 순서).
    for (usize at = own; at < menuEntries_.Size(); ++at) {
        menuEntries_[at].order = static_cast<uint32>(at);
    }

    return Result<void>::Success();
}

Result<void> GraphCanvas::AppendCanvasActions() noexcept {
    // 핀에서 연 메뉴와 호스트 메뉴는 노드만 고른다.
    if (!menuPins_.IsEmpty() || hostMenu_.chosen.IsBound()) {
        return Result<void>::Success();
    }

    const bool wraps = !selection_.IsEmpty() || !commentSelection_.IsEmpty();
    nodegraph::GraphActionEntry entry = MakeCommentAction(wraps);
    entry.order = static_cast<uint32>(menuEntries_.Size());
    if (auto added = menuEntries_.TryPushBack(entry); !added || !CanPasteClipboard()) {
        return added;
    }

    nodegraph::GraphActionEntry paste;
    paste.kind = nodegraph::GraphActionKind::Paste;
    paste.displayName = PasteHereAction;
    paste.tooltip = PasteHereToolTip;
    paste.order = static_cast<uint32>(menuEntries_.Size());
    return menuEntries_.TryPushBack(paste);
}

void GraphCanvas::FilterMenuEntries() noexcept {
    const bool host = hostMenu_.chosen.IsBound();
    if (!host && !menuTypeFilter_.IsBound()) {
        return;
    }

    // 항목 차례는 그대로 둔다(정렬은 메뉴가 한다).
    usize kept = 0;
    for (usize at = 0; at < menuEntries_.Size(); ++at) {
        const nodegraph::GraphActionEntry entry = menuEntries_[at];
        const bool shown =
            entry.kind == nodegraph::GraphActionKind::NodeType
                ? (!menuTypeFilter_.IsBound() || menuTypeFilter_.Execute(entry.nodeType)) &&
                      (!host || !hostMenu_.accepts.IsBound() ||
                       hostMenu_.accepts.Execute(entry.nodeType))
                : !host;
        if (shown) {
            menuEntries_[kept++] = entry;
        }
    }

    while (menuEntries_.Size() > kept) {
        (void)menuEntries_.TryPopBack();
    }
}

void GraphCanvas::SetMenuEntrySource(MenuEntrySource&& source) noexcept {
    menuEntrySource_ = Move(source);
}

void GraphCanvas::SetMenuTypeFilter(MenuTypeFilter&& filter) noexcept {
    menuTypeFilter_ = Move(filter);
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
    auto menu = SharedPtr<GraphActionMenu>::TryMake(allocator_, allocator_, shaper_, platform_);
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
    const GraphNodeTypeMenu host = Move(hostMenu_);
    hostMenu_ = {};
    // 메뉴를 닫으면 항목이 없어질 수 있다.
    const nodegraph::GraphActionEntry chosen = entry;
    CloseActionMenu();
    if (host.chosen.IsBound()) {
        if (model_.Get() == nullptr || model_->IsReadOnly()) {
            Log::Info(LogGraphView, "A graph canvas node menu entry was not run; the graph is "
                                    "closed or read-only");
            return;
        }

        host.chosen.Execute(chosen.nodeType, graph_, menuGraphPoint_);
        return;
    }

    (void)PlaceAction(chosen, menuGraphPoint_, fromPins.View(), menuUser_);
}

bool GraphCanvas::PlaceAction(const nodegraph::GraphActionEntry& entry, Vec2 point,
                              Span<const GraphPinRef> fromPins, uint32 user) noexcept {
    const SharedPtr<GraphViewModel> model = model_;
    if (model.Get() == nullptr || model->IsReadOnly()) {
        Log::Info(LogGraphView,
                  "A graph canvas node entry was not run; the graph is closed or read-only");
        return false;
    }

    if (entry.kind == nodegraph::GraphActionKind::Comment) {
        return CreateCommentAt(point, user);
    }

    if (entry.kind == nodegraph::GraphActionKind::Paste) {
        return PasteClipboardAt(point);
    }

    nodegraph::GraphCommandList list(allocator_);
    if (!BuildPlaceCommands(model, entry, point, fromPins, list)) {
        return false;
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
    const Guid graph = graph_;
    const GraphEditResult result = model->Execute(list, title);
    if (!result.IsSuccess()) {
        // 원인을 알 수 있게 거부 종류와 mutator 사유·실패 명령 번호를 남긴다(NodeGraph 개정 40).
        Log::Warning(LogGraphView,
                     "A graph canvas could not run node entry '{Name}' ({Issue}, reason "
                     "{Reason} at command {Command}, {Error}); the graph is unchanged",
                     entry.displayName, CommandIssueName(result.issue),
                     StringView(nodegraph::GraphCommandReasonName(result.failure.reason)),
                     result.failure.command, ErrorCodeName(result.error));
        return false;
    }

    if (model_.Get() == model.Get()) {
        SetSelection(added.View());
    }

    // 사람이 붙이는 이름이 있으면 바로 고친다(11.4.21절 GD-V162). 통지와 선택 처리기가 모델이나
    // 그래프를 바꿨을 수 있다.
    if (model_.Get() == model.Get() && graph_ == graph) {
        RenameNewNode(added.View(), user);
    }

    return true;
}

bool GraphCanvas::BuildPlaceCommands(const SharedPtr<GraphViewModel>& model,
                                     const nodegraph::GraphActionEntry& entry, Vec2 point,
                                     Span<const GraphPinRef> fromPins,
                                     nodegraph::GraphCommandList& list) noexcept {
    nodegraph::GraphIdSource* ids = model->Ids();
    if (ids == nullptr) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not add a node; its model has no id source");
        return false;
    }

    Result<void> built = Result<void>::Success();
    {
        // 읽기는 Execute 전에 놓는다(세션 Borrow).
        auto read = model->Read();
        if (!read) {
            built = Result<void>::Failure(read.Error());
        } else {
            Array<nodegraph::GraphMenuPin> pins(allocator_);
            built = ToGraphMenuPins(fromPins, pins);
            if (built) {
                const nodegraph::GraphReadView view = read.Value().View();
                const nodegraph::GraphMenuQuery query{.view = &view,
                                                      .layout = &read.Value().Layout(),
                                                      .graph = graph_,
                                                      .position = point,
                                                      .fromPins = pins.View(),
                                                      .prepareNode = &prepareNode_};
                built = nodegraph::BuildGraphActionCommands(query, entry, *ids, allocator_, list);
            }
        }
    }

    if (!built) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not build the commands for node entry '{Name}' "
                     "({Error}); the graph is unchanged",
                     entry.displayName, ErrorCodeName(built.Error()));
        return false;
    }

    return true;
}

} // namespace rocks::editor
