#include "SocketList.h"

#include "../EditorMeshLog.h"
#include "MeshSocketEditing.h"
#include "SocketListRow.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

SocketList::SocketList(Allocator& allocator, Args&& args) noexcept
    : Element(allocator), allocator_(allocator), args_(Move(args)), filter_(allocator),
      shown_(allocator),
      rename_(PendingRowRename::FindEditor::CreateLambda([this](uint32 socket) noexcept {
          const SocketListRow* found = FindRow(socket);
          return found != nullptr ? found->Editor() : nullptr;
      })) {
}

SocketList::~SocketList() noexcept {
    rename_.Cancel();
    if (list_) {
        list_->SetOnSelectionChanged({});
    }

    if (contextMenu_) {
        contextMenu_->DisconnectMenu();
    }
}

Result<void> SocketList::Initialize() noexcept {
    if (list_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args_.editing || !args_.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_,
                                                 static_cast<ui::TableRowSource&>(*this));
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    auto ready = list.Value()->SetRowHeight(SocketListRowHeight);
    if (ready) {
        ready = TryAddChild(list.Value());
    }

    if (ready) {
        ready = BuildContextMenu();
    }

    if (!ready) {
        return ready;
    }

    list_ = list.Value();
    list_->SetSelectionMode(ui::ListSelectionMode::Multi);
    // 고른 바탕은 행이 칠한다.
    list_->SetSelectionOverlayEnabled(false);
    list_->SetOnSelectionChanged(Delegate<void(ui::SelectionCause)>::CreateLambda(
        [this](ui::SelectionCause cause) noexcept { HandleSelectionChanged(cause); }));
    Sync();
    return Result<void>::Success();
}

Result<void> SocketList::BuildContextMenu() noexcept {
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!menu) {
        return Result<void>::Failure(menu.Error());
    }

    menu.Value()->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateLambda([this]() noexcept { return MakeContextMenu(); }));
    if (auto added = TryAddChild(menu.Value()); !added) {
        return added;
    }

    contextMenu_ = menu.Value();
    return Result<void>::Success();
}

// ---- 거르기 ----

StringView SocketList::Filter() const noexcept {
    return filter_.View();
}

bool SocketList::Matches(uint32 socket) const noexcept {
    if (filter_.IsEmpty()) {
        return true;
    }

    // 읽지 못한 이름은 보인다. 없는 것처럼 숨기지 않는다.
    String name(allocator_);
    return !Editing().NameText(socket, name) || name.View().Contains(filter_.View());
}

Result<void> SocketList::CollectShown(Array<uint32>& out) const noexcept {
    const usize count = Editing().State().Entries().Size();
    if (auto reserved = out.TryReserve(count); !reserved) {
        return reserved;
    }

    for (uint32 socket = 0; socket < count; ++socket) {
        if (Matches(socket)) {
            (void)out.TryPushBack(socket);
        }
    }

    return Result<void>::Success();
}

bool SocketList::HidesSelection() const noexcept {
    for (const uint32 socket : Editing().State().Selected()) {
        if (!Matches(socket)) {
            return true;
        }
    }

    return false;
}

Result<void> SocketList::SetFilter(StringView text) noexcept {
    String next(allocator_);
    if (auto copied = next.TryAssign(text.TrimAscii()); !copied) {
        return copied;
    }

    SocketViewState& state = Editing().State();
    Array<uint32> kept(allocator_);
    if (auto reserved = kept.TryReserve(state.Selected().Size()); !reserved) {
        return reserved;
    }

    filter_ = Move(next);
    for (const uint32 socket : state.Selected()) {
        if (Matches(socket)) {
            (void)kept.TryPushBack(socket);
        }
    }

    state.Select(Move(kept));
    Sync();
    return Result<void>::Success();
}

// ---- 상태 맞춤 ----

void SocketList::Sync() noexcept {
    if (!list_) {
        return;
    }

    Array<uint32> shown(allocator_);
    if (auto collected = CollectShown(shown); !collected) {
        Log::Warning(LogEditorMesh, "The socket list could not read the sockets: {Error}",
                     ErrorCodeName(collected.Error()));
        shown.Clear();
    }

    syncing_ = true;
    if (!SameSockets(shown.View(), shown_.View())) {
        // 행을 반납하면 초점을 잃은 칸이 옛 번호로 확정한다. 먼저 버린다.
        rename_.Cancel();
        CancelEditing();
        shown_ = Move(shown);
        list_->Refresh();
    } else if (!list_->IsRefreshPending()) {
        // 다시 만들기를 기다리는 행은 없는 번호를 쥐고 있을 수 있다. 그 행은 배치 때 묶인다.
        for (usize index = 0; index < list_->RowCount(); ++index) {
            if (auto* row = ui::ElementCast<SocketListRow>(list_->ChildAt(index)); row != nullptr) {
                // 실패는 행이 Warning으로 남긴다.
                (void)row->Bind(row->Item());
            }
        }
    }

    if (!selecting_) {
        SyncSelection();
    }

    syncing_ = false;
    InvalidateLayout();
}

void SocketList::SyncSelection() noexcept {
    const Span<const uint32> selected = Editing().State().Selected();
    bool same = list_->SelectedKeys().Size() == selected.Size();
    for (usize index = 0; same && index < selected.Size(); ++index) {
        same = list_->IsSelected(static_cast<uint64>(selected[index]) + 1);
    }

    // 같으면 두어 Shift 범위의 기준을 지킨다.
    if (same) {
        return;
    }

    list_->ClearSelection();
    for (const uint32 socket : selected) {
        const uint64 key = static_cast<uint64>(socket) + 1;
        if (!FindRootIndex(key)) {
            continue;
        }

        if (auto set = list_->SetItemSelection(key, true); !set) {
            Log::Warning(LogEditorMesh, "The socket list could not show its selection: {Error}",
                         ErrorCodeName(set.Error()));
        }
    }
}

void SocketList::HandleSelectionChanged(ui::SelectionCause cause) noexcept {
    // Direct는 상태를 따라간 것이거나 없어진 행을 목록이 뺀 것이다.
    if (syncing_ || cause == ui::SelectionCause::Direct) {
        return;
    }

    // 초점을 옮기면 확정된 편집이 목록의 선택을 되돌릴 수 있어 먼저 읽는다.
    Array<uint32> sockets(allocator_);
    for (const uint64 key : list_->SelectedKeys()) {
        if (auto added = sockets.TryPushBack(static_cast<uint32>(key - 1)); !added) {
            Log::Warning(LogEditorMesh, "The socket selection could not be read: {Error}",
                         ErrorCodeName(added.Error()));
            return;
        }
    }

    SelectByUser(Move(sockets));
}

void SocketList::SelectByUser(Array<uint32>&& sockets) noexcept {
    // Application은 누름을 다 전달한 뒤 초점을 옮긴다. 그때 확정하면 옛 소켓에 넣던 값이 새로 고른
    // 소켓에 쓰인다.
    if (ui::Application* application = ui::Application::Find(*this); application != nullptr) {
        // 확정이 문서를 바꿔도 목록의 새 선택과 Shift 범위의 기준은 그대로 둔다.
        selecting_ = true;
        if (auto focused = application->SetFocus(InputUser(), *list_, ui::FocusCause::Pointer);
            !focused) {
            Log::Warning(LogEditorMesh, "The socket list could not take the focus: {Error}",
                         ErrorCodeName(focused.Error()));
        }

        selecting_ = false;
    }

    Editing().State().Select(Move(sockets));
    // 상태가 그대로였으면 알림이 없다. 확정이 소켓을 바꾼 뒤에도 목록이 상태를 따르게 한다.
    syncing_ = true;
    SyncSelection();
    syncing_ = false;
}

SocketListRow* SocketList::FindRow(uint32 socket) const noexcept {
    for (usize index = 0; list_ && index < list_->RowCount(); ++index) {
        auto* row = ui::ElementCast<SocketListRow>(list_->ChildAt(index));
        if (row != nullptr && row->Item().key == static_cast<uint64>(socket) + 1) {
            return row;
        }
    }

    return nullptr;
}

void SocketList::CancelEditing() noexcept {
    for (usize index = 0; index < list_->RowCount(); ++index) {
        if (auto* row = ui::ElementCast<SocketListRow>(list_->ChildAt(index)); row != nullptr) {
            row->CancelEditing();
        }
    }
}

bool SocketList::IsEditingName() const noexcept {
    for (usize index = 0; list_ && index < list_->RowCount(); ++index) {
        const auto* row = ui::ElementCast<SocketListRow>(list_->ChildAt(index));
        if (row != nullptr && row->Editor()->IsInEditMode()) {
            return true;
        }
    }

    return false;
}

// ---- 이름 바꾸기 ----

uint32 SocketList::InputUser() const noexcept {
    const ui::Application* application = ui::Application::Find(*this);
    return application != nullptr ? application->LastInputUser() : 0;
}

bool SocketList::CanRename() const noexcept {
    return Editing().CanEdit() && Editing().State().Selected().Size() == 1;
}

void SocketList::BeginRename(uint32 socket, uint32 user) noexcept {
    if (!list_ || !Editing().CanEdit()) {
        return;
    }

    const Optional<uint32> index = FindRootIndex(static_cast<uint64>(socket) + 1);
    if (!index) {
        // 걸러진 소켓을 고르면 패널이 거르기를 비우므로 여기 오지 않아야 한다.
        Log::Warning(LogEditorMesh, "Socket {Socket} is not in the list and cannot be renamed",
                     socket);
        return;
    }

    if (auto scrolled = list_->ScrollIndexIntoView(*index); !scrolled) {
        Log::Warning(LogEditorMesh, "The socket list could not scroll to a socket: {Error}",
                     ErrorCodeName(scrolled.Error()));
    }

    rename_.Begin(list_, socket, user);
}

// ---- 문맥 메뉴와 입력 ----

Result<SharedPtr<ui::Element>> SocketList::MakeContextMenu() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!args_.commands) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *this, args_.shaper, *contextMenu_);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), contextMenu_.Get());
    for (const Guid& command :
         {GenericDeleteCommand, GenericDuplicateCommand, GenericRenameCommand}) {
        menu.AddCommand(command, *args_.commands);
    }

    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

ui::KeyReply SocketList::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // 이름을 고치는 동안의 키는 글의 것이다.
    if (args_.commands && key.input.type == input::InputEventType::KeyDown && !IsEditingName() &&
        args_.commands->Process(key.chord, key.input.repeat)) {
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

ui::PointerReply SocketList::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (!args_.commands || !contextMenu_ || event.source != ui::PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != ui::PointerEventType::Down && event.type != ui::PointerEventType::Up)) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == ui::PointerEventType::Down) {
        return {.handled = true};
    }

    // 고르지 않은 행이면 그것만 고른다. 고른 행이면 여럿을 그대로 둔다.
    for (usize index = 0; index < list_->RowCount(); ++index) {
        const auto* row = ui::ElementCast<SocketListRow>(list_->ChildAt(index));
        if (row == nullptr || !row->GetGeometry().Contains(event.position) ||
            Editing().State().IsSelected(row->Socket())) {
            continue;
        }

        Array<uint32> hit(allocator_);
        if (auto added = hit.TryPushBack(row->Socket()); !added) {
            Log::Warning(LogEditorMesh,
                         "The socket under the pointer could not be selected: {Error}",
                         ErrorCodeName(added.Error()));
            return {.handled = true};
        }

        SelectByUser(Move(hit));
        break;
    }

    ui::AffineTransform2D inverse;
    if (!Editing().State().Selected().IsEmpty() && GetGeometry().render.TryInverse(inverse)) {
        if (auto opened = contextMenu_->OpenAt(inverse.Apply(event.position), event.userId,
                                               ui::FocusCause::Pointer);
            !opened) {
            Log::Warning(LogEditorMesh, "The socket menu could not be opened: {Error}",
                         ErrorCodeName(opened.Error()));
        }
    }

    return {.handled = true};
}

// ---- 배치 ----

Vec2 SocketList::ComputeDesiredSize(float) const noexcept {
    // 남는 자리를 채우고 안에서 스크롤한다.
    return {};
}

Result<void> SocketList::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!list_) {
        return Result<void>::Success();
    }

    // 메뉴 자리는 열 때 준 점이다(크기 없는 anchor).
    auto arranged =
        contextMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
    if (arranged) {
        arranged =
            list_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
    }

    return arranged;
}

// ---- 행 소스 ----

uint32 SocketList::RootCount() const noexcept {
    return static_cast<uint32>(shown_.Size());
}

uint64 SocketList::RootKey(uint32 index) const noexcept {
    return static_cast<uint64>(shown_[index]) + 1;
}

Optional<uint32> SocketList::FindRootIndex(uint64 key) const noexcept {
    for (uint32 index = 0; index < shown_.Size(); ++index) {
        if (RootKey(index) == key) {
            return index;
        }
    }

    return {};
}

Result<SharedPtr<ui::Element>> SocketList::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<SocketListRow>::TryMake(allocator, allocator, *this);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    if (auto ready = row.Value()->Initialize(); !ready) {
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(row.Value());
}

Result<void> SocketList::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return static_cast<SocketListRow&>(row).Bind(item);
}

void SocketList::SetRowSelected(ui::Element& row, ui::TableItem, bool selected) noexcept {
    static_cast<SocketListRow&>(row).SetSelected(selected);
}

ui::ListView* SocketList::List() const noexcept {
    return list_.Get();
}

ui::MenuAnchor* SocketList::ContextMenu() const noexcept {
    return contextMenu_.Get();
}

} // namespace rocks::editor
