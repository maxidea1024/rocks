#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphDisplayName.h>
#include <GraphView/GraphTabs.h>
#include <GraphView/GraphTitleBar.h>
#include <GraphView/GraphViewModel.h>
#include <NodeGraph/GraphDocument.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 창 하나의 그래프 탭들이다(Docs/Design/NodeGraph 11.4.23절 GD-V177).
namespace rocks::editor {

namespace graph_tabs {

// 도구 창의 초점은 첫 사용자의 것이다.
constexpr uint32 TabsUser = 0;

// 활성 캔버스의 GraphEditor 명령 목록이다. 없으면 비었다.
SharedPtr<ui::CommandList> CommandsOf(const SharedPtr<GraphActiveCanvas>& active) noexcept {
    const SharedPtr<GraphCanvas> canvas = active->canvas.Lock();
    return canvas ? canvas->GraphEditorCommandList() : SharedPtr<ui::CommandList>();
}

// 활성 캔버스의 id 명령으로 넘기는 동작이다. 글과 아이콘과 체크는 source의 것이 그럴 때만 묶는다.
ui::CommandAction ForwardedAction(const SharedPtr<GraphActiveCanvas>& active,
                                  const ui::CommandList& source, Guid id) noexcept {
    ui::CommandAction action{.execute = Delegate<void()>::CreateLambda([active, id]() noexcept {
                                 if (const SharedPtr<ui::CommandList> commands =
                                         CommandsOf(active)) {
                                     (void)commands->Execute(id);
                                 }
                             }),
                             .canExecute = Delegate<bool()>::CreateLambda([active, id]() noexcept {
                                 const SharedPtr<ui::CommandList> commands = CommandsOf(active);
                                 return commands && commands->IsEnabled(id);
                             }),
                             .isVisible = Delegate<bool()>::CreateLambda([active, id]() noexcept {
                                 const SharedPtr<ui::CommandList> commands = CommandsOf(active);
                                 return !commands || commands->IsVisible(id);
                             }),
                             .describe = Delegate<Text()>::CreateLambda([active, id]() noexcept {
                                 const SharedPtr<ui::CommandList> commands = CommandsOf(active);
                                 return commands ? commands->Describe(id) : Text();
                             })};
    if (source.IsCheckable(id)) {
        action.isChecked = Delegate<bool()>::CreateLambda([active, id]() noexcept {
            const SharedPtr<ui::CommandList> commands = CommandsOf(active);
            return commands && commands->IsChecked(id);
        });
    }

    if (source.HasLiveLabel(id)) {
        action.label = Delegate<Text()>::CreateLambda([active, id]() noexcept {
            const SharedPtr<ui::CommandList> commands = CommandsOf(active);
            return commands ? commands->LabelOf(id) : Text();
        });
    }

    if (source.HasLiveIcon(id)) {
        action.icon = Delegate<ui::VectorImageKey()>::CreateLambda([active, id]() noexcept {
            const SharedPtr<ui::CommandList> commands = CommandsOf(active);
            return commands ? commands->IconOf(id) : ui::VectorImageKey();
        });
    }

    return action;
}

} // namespace graph_tabs

GraphTabs::GraphTabs(Allocator& allocator) noexcept
    : allocator_(allocator), firstTab_(allocator), tabs_(allocator) {
}

GraphTabs::~GraphTabs() noexcept {
    Stop();
    if (shared_) {
        shared_->navigator = nullptr;
    }
}

// ---- 시작과 끝 ----

Result<void> GraphTabs::Start(GraphTabsArgs&& args) noexcept {
    if (active_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.shaper || !args.model || args.firstTab.IsEmpty() || !args.equip.IsBound() ||
        !args.strip.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto copied = firstTab_.TryAssign(args.firstTab); !copied) {
        return copied;
    }

    auto shared = SharedPtr<GraphActiveCanvas>::TryMake(allocator_);
    if (!shared) {
        return Result<void>::Failure(shared.Error());
    }

    if (auto added = args.model->AddListener(*this); !added) {
        return added;
    }

    args_ = Move(args);
    args_.firstTab = firstTab_.View();
    isStarted_ = true;
    auto first = MakeTab(firstTab_.View(), {});
    if (!first) {
        Stop();
        return Result<void>::Failure(first.Error());
    }

    active_ = first.Value();
    active_->activated_ = ++activations_;
    shared_ = Move(shared.Value());
    shared_->canvas = WeakPtr<GraphCanvas>(active_->canvas_);
    shared_->navigator = &active_->navigator_;
    if (auto made = MakeElementCommands(); !made) {
        Stop();
        return made;
    }

    return Result<void>::Success();
}

void GraphTabs::Stop() noexcept {
    if (!isStarted_) {
        return;
    }

    isStarted_ = false;
    focusPending_ = false;
    lostPending_ = false;
    for (const UniquePtr<GraphTab>& tab : tabs_) {
        TearDown(*tab);
    }

    args_.model->RemoveListener(*this);
    args_ = {};
    docks_ = {};
}

Result<GraphTab*> GraphTabs::MakeTab(StringView dockId, Guid graph) noexcept {
    using Made = Result<GraphTab*>;
    auto made = UniquePtr<GraphTab>::TryMake(allocator_, allocator_);
    if (!made) {
        return Made::Failure(made.Error());
    }

    GraphTab& tab = *made.Value();
    Result<void> ready = tab.dockId_.TryAssign(dockId);
    if (ready) {
        ready = Fill(tab, graph);
    }

    if (ready) {
        ready = tabs_.TryPushBack(Move(made.Value()));
    }

    if (!ready) {
        TearDown(tab);
        return Made::Failure(ready.Error());
    }

    return Made::Success(&tab);
}

Result<void> GraphTabs::Fill(GraphTab& tab, Guid graph) noexcept {
    auto canvas = SharedPtr<GraphCanvas>::TryMake(allocator_, allocator_, args_.shaper);
    auto bar = SharedPtr<GraphTitleBar>::TryMake(allocator_, allocator_, args_.shaper);
    if (!canvas || !bar) {
        return Result<void>::Failure(!canvas ? canvas.Error() : bar.Error());
    }

    tab.canvas_ = Move(canvas.Value());
    Result<void> ready = tab.canvas_->SetModel(args_.model);
    if (ready) {
        ready = args_.equip.Execute(tab);
    }

    if (ready && !(graph == Guid{})) {
        ready = tab.canvas_->SetGraph(graph);
    }

    if (ready) {
        ready = tab.navigator_.Start(tab.canvas_);
    }

    if (ready) {
        ready = bar.Value()->Initialize();
    }

    if (!ready) {
        return ready;
    }

    // 처리기가 쥐는 탭의 주소는 TearDown까지 산다.
    GraphTab* const self = &tab;
    tab.navigator_.SetOnOpenInNewTab(
        GraphNavigator::OpenInNewTabHandler::CreateRaw(this, &GraphTabs::OpenInNewTab));
    tab.canvas_->SetOnFocusEntered(
        Delegate<void()>::CreateLambda([this, self]() noexcept { OnFocusEntered(*self); }));
    tab.canvas_->SetOnSelectionChanged(
        GraphCanvas::SelectionChangedHandler::CreateLambda([this, self]() noexcept {
            if (self == active_) {
                args_.selectionChanged.ExecuteIfBound();
            }
        }));
    tab.titleBar_ = Move(bar.Value());
    tab.titleBar_->SetNavigator(&tab.navigator_);
    tab.titleBar_->SetDocumentName(documentName_);
    return MakeContent(tab);
}

Result<void> GraphTabs::MakeContent(GraphTab& tab) noexcept {
    auto label = ui::MakeDockTabLabel(allocator_, args_.shaper, args_.title);
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!label || !stack) {
        return Result<void>::Failure(!label ? label.Error() : stack.Error());
    }

    Result<void> ready = stack.Value()->TryAddSlot(SharedPtr<ui::Element>(tab.titleBar_), ui::Auto);
    if (ready) {
        ready = stack.Value()->TryAddSlot(SharedPtr<ui::Element>(tab.canvas_), ui::Fill(1.0f));
    }

    if (ready) {
        tab.label_ = Move(label.Value());
        tab.content_ = SharedPtr<ui::Element>(stack.Value());
    }

    return ready;
}

Result<void> GraphTabs::MakeElementCommands() noexcept {
    const SharedPtr<ui::CommandList> source = active_->canvas_->GraphEditorCommandList();
    if (args_.graphEditor == nullptr || args_.bindings == nullptr || !source) {
        return Result<void>::Success();
    }

    auto list = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *args_.graphEditor,
                                                    *args_.bindings);
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    for (const ui::CommandInfo& command : args_.graphEditor->Commands()) {
        if (!source->IsMapped(command.id)) {
            continue;
        }

        if (auto mapped = list.Value()->Map(
                command.id, graph_tabs::ForwardedAction(shared_, *source, command.id));
            !mapped) {
            return mapped;
        }
    }

    elementCommands_ = Move(list.Value());
    return Result<void>::Success();
}

void GraphTabs::TearDown(GraphTab& tab) noexcept {
    if (!tab.canvas_) {
        return;
    }

    tab.canvas_->SetOnFocusEntered({});
    tab.canvas_->SetOnSelectionChanged({});
    args_.strip.Execute(tab);
    if (tab.titleBar_) {
        tab.titleBar_->SetNavigator(nullptr);
    }

    tab.navigator_.SetOnOpenInNewTab({});
    tab.navigator_.Stop();
    (void)tab.canvas_->SetModel({});
}

// ---- 도킹 ----

Result<void> GraphTabs::Register(const SharedPtr<ui::DockManager>& docks) noexcept {
    if (!isStarted_ || !docks) {
        return Result<void>::Failure(!docks ? ErrorCode::InvalidArgument : ErrorCode::NotReady);
    }

    if (docks_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto added = AddToDocks(*tabs_[0], *docks, true); !added) {
        return added;
    }

    docks_ = docks;
    return Result<void>::Success();
}

Result<void> GraphTabs::AddToDocks(GraphTab& tab, ui::DockManager& area, bool isFirst) noexcept {
    // 첫 탭의 등록 이름은 창 메뉴에 보이므로 그래프를 따라 바꾸지 않는다.
    const Text name =
        isFirst || tab.title_.IsEmpty() ? args_.title.Clone() : Text::FromValue(tab.title_.View());
    auto added = area.RegisterSpawner(
        tab.DockId(), name, {}, ui::DockRole::Panel, isFirst, !isFirst,
        ui::DockTabSpawner::CreateLambda(
            [label = tab.label_, content = tab.content_](Allocator&) noexcept {
                return Result<ui::DockTabViews>::Success(
                    {.header = SharedPtr<ui::Element>(label), .content = content});
            }));
    if (added && !args_.icon.IsNull()) {
        added = area.SetTabIcon(tab.DockId(), args_.icon);
    }

    return added && !isFirst ? area.SetTabPersistent(tab.DockId(), false) : Move(added);
}

Result<void> GraphTabs::DockBeside(GraphTab& tab) noexcept {
    const GraphTab& beside = docks_->IsOpenInGroup(active_->DockId()) ? *active_ : *tabs_[0];
    ui::DockManager* area = docks_->FindAreaInGroup(beside.DockId());
    if (area == nullptr) {
        area = docks_.Get();
    }

    Result<void> docked = AddToDocks(tab, *area, false);
    if (docked) {
        docked = area->Dock(tab.DockId(), beside.DockId(), ui::DockSide::Center);
        if (!docked && docked.Error() == ErrorCode::NotFound) {
            // 첫 탭도 닫혀 있다.
            docked = area->OpenTab(tab.DockId());
        }
    }

    if (!docked) {
        (void)area->UnregisterTab(tab.DockId());
    }

    return docked;
}

bool GraphTabs::IsShown(const GraphTab& tab) const noexcept {
    return docks_ && docks_->IsActiveInGroup(tab.DockId());
}

void GraphTabs::BringForward(GraphTab& tab) noexcept {
    if (!docks_ || IsShown(tab)) {
        return;
    }

    if (auto shown = docks_->InvokeTab(tab.DockId()); !shown) {
        Log::Error(LogGraphView, "A graph tab could not be shown ({Error})",
                   ErrorCodeName(shown.Error()));
    }
}

// ---- 여는 길 ----

GraphTab* GraphTabs::FindShowing(Guid graph) const noexcept {
    if (active_->canvas_->Graph() == graph) {
        return active_;
    }

    GraphTab* found = nullptr;
    for (const UniquePtr<GraphTab>& tab : tabs_) {
        if (tab->canvas_->Graph() == graph &&
            (found == nullptr || tab->activated_ > found->activated_)) {
            found = tab.Get();
        }
    }

    return found;
}

bool GraphTabs::OpenInNewTab(Guid graph) noexcept {
    if (!isStarted_ || !docks_ || isModelClosed_ || graph == Guid{}) {
        return false;
    }

    GraphTab* tab = FindShowing(graph);
    if (tab == nullptr) {
        StringBuilder<> id(allocator_);
        Result<void> ready = id.TryAppendFormat("{}.{}", firstTab_.View(), nextNumber_);
        if (ready) {
            ++nextNumber_;
            auto made = MakeTab(id.View(), graph);
            ready = made ? Result<void>::Success() : Result<void>::Failure(made.Error());
            tab = made ? made.Value() : nullptr;
        }

        if (ready) {
            // 이름을 읽지 못해도 연다. 문서의 이름이 보인다.
            RefreshTitles();
            ready = DockBeside(*tab);
            if (!ready) {
                TearDown(*tab);
                (void)tabs_.TryPopBack();
            }
        }

        if (!ready) {
            Log::Warning(LogGraphView, "Graph {Graph} could not be opened in a new tab ({Error})",
                         graph, ErrorCodeName(ready.Error()));
            return false;
        }
    }

    Activate(*tab);
    BringForward(*tab);
    NoteShown();
    FocusActive();
    return true;
}

SharedPtr<GraphCanvas> GraphTabs::Reveal(Guid graph) noexcept {
    if (active_ == nullptr) {
        return {};
    }

    if (isStarted_) {
        GraphTab* const showing = FindShowing(graph);
        GraphTab& tab = showing != nullptr ? *showing : *active_;
        Activate(tab);
        BringForward(tab);
        NoteShown();
    }

    return active_->canvas_;
}

bool GraphTabs::Open(Guid graph, bool inNewTab) noexcept {
    if (inNewTab) {
        return OpenInNewTab(graph);
    }

    if (!isStarted_) {
        return false;
    }

    (void)Reveal(graph);
    return active_->navigator_.Open(graph);
}

// ---- 활성 ----

void GraphTabs::Activate(GraphTab& tab) noexcept {
    if (!isStarted_ || &tab == active_) {
        return;
    }

    active_ = &tab;
    tab.activated_ = ++activations_;
    shared_->canvas = WeakPtr<GraphCanvas>(tab.canvas_);
    shared_->navigator = &tab.navigator_;
    args_.activeChanged.ExecuteIfBound();
}

void GraphTabs::OnFocusEntered(GraphTab& tab) noexcept {
    // 탭을 옮기는 사이 가려진 캔버스가 잠시 초점을 받을 수 있다.
    if (IsShown(tab)) {
        Activate(tab);
    }
}

GraphTab* GraphTabs::LatestExcept(const GraphTab* except) const noexcept {
    GraphTab* found = nullptr;
    for (const UniquePtr<GraphTab>& tab : tabs_) {
        if (tab.Get() != except && (found == nullptr || tab->activated_ > found->activated_)) {
            found = tab.Get();
        }
    }

    return found;
}

void GraphTabs::FocusActive() noexcept {
    // 막 연 탭은 누름의 처리가 끝나며 초점을 잃을 수 있어 다음 갱신에서 다시 본다.
    focusPending_ = true;
    TryFocusActive();
}

void GraphTabs::TryFocusActive() noexcept {
    // 떠 있는 창의 캔버스는 그 창의 Application이 쥔다.
    ui::Application* const app = ui::Application::Find(*active_->canvas_);
    if (app == nullptr || app->IsFocusWithin(*active_->canvas_)) {
        return;
    }

    if (auto focused = app->SetFocus(graph_tabs::TabsUser, *active_->canvas_); !focused) {
        Log::Info(LogGraphView, "A graph tab could not take the focus ({Error})",
                  ErrorCodeName(focused.Error()));
    }
}

void GraphTabs::NoteShown() noexcept {
    for (const UniquePtr<GraphTab>& tab : tabs_) {
        tab->wasShown_ = IsShown(*tab);
    }
}

void GraphTabs::FollowShown() noexcept {
    if (!IsShown(*active_)) {
        GraphTab* next = nullptr;
        for (const UniquePtr<GraphTab>& tab : tabs_) {
            if (IsShown(*tab) && !tab->wasShown_ &&
                (next == nullptr || tab->activated_ > next->activated_)) {
                next = tab.Get();
            }
        }

        if (next != nullptr) {
            // 다른 칸을 쓰던 중이면 초점을 뺏지 않는다.
            const ui::Application* const app = ui::Application::Find(*next->canvas_);
            const bool takesFocus = app != nullptr && (!app->GetFocus(graph_tabs::TabsUser) ||
                                                       app->IsFocusWithin(*active_->canvas_));
            Activate(*next);
            if (takesFocus) {
                FocusActive();
            }
        }
    }

    NoteShown();
}

// ---- 없애기 ----

void GraphTabs::OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool) noexcept {
    // 통지 안에서는 문서를 읽지 않는다. 다음 갱신이 확인한다.
    for (const nodegraph::GraphChange& change : batch.changes) {
        const bool isReload = change.kind == nodegraph::GraphChangeKind::DocumentReloaded;
        if (!isReload && change.kind != nodegraph::GraphChangeKind::GraphRemoved) {
            continue;
        }

        for (const UniquePtr<GraphTab>& tab : tabs_) {
            const Guid graph = tab->canvas_ ? tab->canvas_->Graph() : Guid{};
            if (tab->lost_ == Guid{} && !(graph == Guid{}) && (isReload || change.graph == graph)) {
                tab->lost_ = graph;
                lostPending_ = true;
            }
        }
    }
}

void GraphTabs::OnModelClosed() noexcept {
    isModelClosed_ = true;
}

void GraphTabs::Remove(usize index) noexcept {
    GraphTab& tab = *tabs_[index];
    const bool wasActive = &tab == active_;
    // 떠 있는 창에 있을 수 있어 저마다 자기 창의 초점을 본다.
    const ui::Application* const closing = ui::Application::Find(*tab.canvas_);
    const bool hadFocus = closing != nullptr && closing->IsFocusWithin(*tab.canvas_);
    if (wasActive) {
        Activate(*LatestExcept(&tab));
    }

    TearDown(tab);
    if (auto removed = docks_->UnregisterInGroup(tab.DockId()); !removed) {
        Log::Warning(LogGraphView, "A closed graph tab could not be removed ({Error})",
                     ErrorCodeName(removed.Error()));
    }

    (void)tabs_.TryRemoveAt(index);
    if (!wasActive) {
        return;
    }

    // 옆 서랍에 접힌 탭이면 나오지 않는다. 그 자리에 새로 나온 캔버스가 있으면 FollowShown이
    // 따른다.
    if (auto shown = docks_->ShowInGroup(active_->DockId()); !shown) {
        Log::Warning(LogGraphView, "The previous graph tab could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }

    const ui::Application* const next = ui::Application::Find(*active_->canvas_);
    if (hadFocus || (next != nullptr && !next->GetFocus(graph_tabs::TabsUser))) {
        FocusActive();
    }
}

void GraphTabs::RemoveClosed() noexcept {
    for (usize index = tabs_.Size(); index-- > 1;) {
        if (!docks_->IsOpenInGroup(tabs_[index]->DockId())) {
            Remove(index);
        }
    }
}

void GraphTabs::RemoveLost() noexcept {
    if (!lostPending_ || isModelClosed_) {
        return;
    }

    {
        const auto read = args_.model->Read();
        if (!read) {
            // 다른 쪽이 문서를 잡고 있다. 다음 갱신에 다시 본다.
            return;
        }

        const nodegraph::GraphReadView view = read.Value().View();
        for (const UniquePtr<GraphTab>& tab : tabs_) {
            if (view.FindGraph(tab->lost_) != nullptr) {
                tab->lost_ = {};
            }
        }
    }

    lostPending_ = false;
    for (usize index = tabs_.Size(); index-- > 1;) {
        if (!(tabs_[index]->lost_ == Guid{})) {
            Remove(index);
        }
    }

    // 첫 탭은 닫지 않는다. 가려져 있으면 배치하지 않으므로 여기서 옮긴다.
    if (GraphTab& first = *tabs_[0]; !(first.lost_ == Guid{})) {
        first.lost_ = {};
        first.canvas_->SyncGraph();
    }
}

// ---- 갱신 ----

void GraphTabs::SetDocumentName(const Text& name) noexcept {
    documentName_ = name.Clone();
    for (const UniquePtr<GraphTab>& tab : tabs_) {
        tab->named_ = 0;
        tab->titleBar_->SetDocumentName(documentName_);
    }
}

Result<void> GraphTabs::RefreshTitle(GraphTab& tab) noexcept {
    String name(allocator_);
    {
        const auto read = args_.model->Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        const nodegraph::GraphReadView view = read.Value().View();
        const nodegraph::Graph* const graph = view.FindGraph(tab.canvas_->Graph());
        if (graph == nullptr) {
            // 캔버스가 곧 다른 그래프로 옮긴다. 그때까지 앞의 이름을 둔다.
            return Result<void>::Success();
        }

        if (auto named = ReadGraphDisplayName(view, read.Value().Layout(), *graph,
                                              tab.canvas_->PinPresenter().Get(), allocator_, name);
            !named) {
            return named;
        }
    }

    // 주 그래프의 이름은 비었다. 문서의 이름은 달라졌을 수 있으므로 늘 다시 묶는다.
    if (!name.IsEmpty() && tab.title_.View() == name.View()) {
        return Result<void>::Success();
    }

    const Text shown = !name.IsEmpty()            ? Text::FromValue(name.View())
                       : !documentName_.IsEmpty() ? documentName_.Clone()
                                                  : args_.title.Clone();
    if (auto bound = ui::BindPlainLabel(*tab.label_, args_.shaper, shown, ui::FontStyle{}.size);
        !bound) {
        return bound;
    }

    tab.title_ = Move(name);
    ui::DockManager* const area =
        docks_ && &tab != tabs_[0].Get() ? docks_->FindAreaInGroup(tab.DockId()) : nullptr;
    return area != nullptr ? area->SetTabDisplayName(tab.DockId(), shown) : Result<void>::Success();
}

void GraphTabs::RefreshTitles() noexcept {
    for (const UniquePtr<GraphTab>& tab : tabs_) {
        const uint64 revision = tab->navigator_.Revision();
        if (isModelClosed_ || tab->named_ == revision) {
            continue;
        }

        // 실패해도 다음 변경까지 다시 하지 않는다(같은 까닭으로 프레임마다 실패한다).
        tab->named_ = revision;
        if (auto named = RefreshTitle(*tab); !named) {
            Log::Warning(LogGraphView, "The name of a graph tab could not be shown ({Error})",
                         ErrorCodeName(named.Error()));
        }
    }
}

bool GraphTabs::NeedsUpdate() const noexcept {
    if (!isStarted_) {
        return false;
    }

    if (focusPending_ || (lostPending_ && !isModelClosed_)) {
        return true;
    }

    for (usize index = 1; docks_ && index < tabs_.Size(); ++index) {
        if (!docks_->IsOpenInGroup(tabs_[index]->DockId())) {
            return true;
        }
    }

    return false;
}

void GraphTabs::Update() noexcept {
    if (!isStarted_) {
        return;
    }

    if (docks_) {
        RemoveClosed();
        RemoveLost();
        FollowShown();
    }

    if (focusPending_) {
        focusPending_ = false;
        TryFocusActive();
    }

    for (const UniquePtr<GraphTab>& tab : tabs_) {
        tab->canvas_->SyncReadOnly();
        tab->titleBar_->Update();
    }

    RefreshTitles();
}

} // namespace rocks::editor
