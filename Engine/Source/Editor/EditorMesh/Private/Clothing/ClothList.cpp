#include "ClothList.h"

#include "../EditorMeshLog.h"
#include "ClothListRow.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <Localization/Loc.h>
#include <Meta/TypeSchema.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ClothMenuActionsText = Loc("MeshEditor.Clothing.Menu.Actions", "Actions");
constexpr TextLiteral ClothMenuRenameText = Loc("MeshEditor.Clothing.Menu.Rename", "Rename");
constexpr TextLiteral ClothMenuDeleteText = Loc("MeshEditor.Clothing.Menu.Delete", "Delete");

// 목록 최소 높이다(UE SBox MinDesiredHeight 100).
constexpr float ClothListMinHeight = 100.0f;
constexpr float ClothListEmptyInset = 4.0f;
// 새 행이 배치되기를 기다리는 프레임 수다(접힌 영역이면 생기지 않는다).
constexpr uint32 ClothRenameMaxFrames = 8;

} // namespace

ClothList::ClothList(Allocator& allocator, Args&& args) noexcept
    : Element(allocator), allocator_(allocator), args_(Move(args)) {
}

ClothList::~ClothList() noexcept {
    frameTimer_.Reset();
    if (header_) {
        header_->SetOnColumnsChanged({});
    }

    if (contextMenu_) {
        contextMenu_->DisconnectMenu();
    }
}

Result<void> ClothList::Initialize() noexcept {
    if (list_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args_.state || !args_.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto header = MakeHeader();
    auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_,
                                                 static_cast<ui::TableRowSource&>(*this));
    if (!header || !list) {
        return Result<void>::Failure(!header ? header.Error() : list.Error());
    }

    auto ready = list.Value()->SetRowHeight(ClothListRowHeight);
    if (ready && header.Value()) {
        ready = TryAddChild(header.Value());
    }

    if (ready) {
        ready = TryAddChild(list.Value());
    }

    if (!ready) {
        return ready;
    }

    header_ = header.Value();
    list_ = list.Value();
    if (header_) {
        list_->SetHeaderRow(header_);
        header_->SetOnColumnsChanged(
            Delegate<void()>::CreateLambda([this]() noexcept { InvalidateRows(); }));
    }

    // 행이 모두 보이므로 휠은 바깥 스크롤 상자가 받는다.
    list_->SetPointerScrolling(false);
    list_->SetOnSelectionChanged(Delegate<void(ui::SelectionCause)>::CreateLambda(
        [this](ui::SelectionCause cause) noexcept { HandleSelectionChanged(cause); }));
    ready = BuildEmptyLabel();
    if (ready) {
        ready = BuildContextMenu();
    }

    if (ready) {
        ready = MapCommands();
    }

    if (ready) {
        Sync();
    }

    return ready;
}

Result<void> ClothList::BuildEmptyLabel() noexcept {
    auto label =
        ui::MakePlainLabel(allocator_, args_.shaper, Text(EmptyText()), ui::NormalFontSize);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    label.Value()->SetVisibility(ui::Visibility::Collapsed);
    label.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    if (auto added = TryAddChild(label.Value()); !added) {
        return added;
    }

    empty_ = label.Value();
    return Result<void>::Success();
}

Result<void> ClothList::BuildContextMenu() noexcept {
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

Result<void> ClothList::MapCommands() noexcept {
    const EditorCommands* shell = args_.commands;
    const ui::CommandSet* generic =
        shell != nullptr ? shell->FindSet(GenericCommandSetName) : nullptr;
    if (generic == nullptr) {
        Log::Warning(LogEditorMesh, "The clothing lists have no Generic command set; the Rename "
                                    "and Delete keys are unavailable");
        return Result<void>::Success();
    }

    auto commands =
        SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *generic, shell->Bindings());
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    auto mapped = commands.Value()->Map(
        GenericRenameCommand,
        {.execute = Delegate<void()>::CreateLambda(
             [this]() noexcept { BeginRename(SelectedItem(), InputUser()); }),
         .canExecute = Delegate<bool()>::CreateLambda([this]() noexcept { return CanRename(); })});
    if (mapped) {
        mapped = commands.Value()->Map(
            GenericDeleteCommand,
            {.execute = Delegate<void()>::CreateLambda([this]() noexcept { DeleteSelected(); }),
             .canExecute =
                 Delegate<bool()>::CreateLambda([this]() noexcept { return CanDelete(); })});
    }

    if (mapped) {
        commands_ = Move(commands.Value());
    }

    return mapped;
}

// ---- 상태 맞춤 ----

void ClothList::Sync() noexcept {
    if (!list_) {
        return;
    }

    const uint32 count = ItemCount();
    const uint64 owner = Owner();
    syncing_ = true;
    if (count != shownCount_ || owner != shownOwner_) {
        // 행을 반납하면 초점을 잃은 칸이 옛 번호로 확정한다. 먼저 버린다.
        StopPendingRename();
        CancelEditing();
        shownCount_ = count;
        shownOwner_ = owner;
        list_->Refresh();
    } else if (!list_->IsRefreshPending()) {
        // 다시 만들기를 기다리는 행은 없는 번호를 쥐고 있을 수 있다. 그 행은 배치 때 묶인다.
        for (usize index = 0; index < list_->ChildCount(); ++index) {
            if (auto* row = ui::ElementCast<ClothListRow>(list_->ChildAt(index)); row != nullptr) {
                // 실패는 행이 Warning으로 남긴다.
                (void)row->Bind(row->Item());
            }
        }
    }

    SyncSelection();
    syncing_ = false;
    empty_->SetVisibility(count == 0 ? ui::Visibility::HitTestInvisible
                                     : ui::Visibility::Collapsed);
    InvalidateLayout();
}

void ClothList::SyncSelection() noexcept {
    const uint32 selected = SelectedItem();
    if (selected >= ItemCount()) {
        list_->ClearSelection();
        return;
    }

    if (auto set = list_->SetItemSelection(RootKey(selected), true); !set) {
        Log::Warning(LogEditorMesh, "A clothing list could not show its selection: {Error}",
                     ErrorCodeName(set.Error()));
    }
}

void ClothList::HandleSelectionChanged(ui::SelectionCause cause) noexcept {
    if (syncing_) {
        return;
    }

    // 초점을 옮기면 확정된 편집이 목록의 선택을 되돌릴 수 있어 먼저 읽는다.
    const Optional<uint64> key = list_->SelectedKey();
    const uint32 item = key ? static_cast<uint32>(*key - 1) : ClothingState::None;
    if (cause == ui::SelectionCause::Direct) {
        SelectItem(item);
    } else {
        SelectByUser(item);
    }
}

void ClothList::SelectByUser(uint32 item) noexcept {
    // Application은 누름을 다 전달한 뒤 초점을 옮긴다. 그때 확정하면 옛 항목에 넣던 값이 새로 고른
    // 항목에 쓰인다.
    if (ui::Application* application = ui::Application::Find(*this); application != nullptr) {
        if (auto focused = application->SetFocus(InputUser(), *list_, ui::FocusCause::Pointer);
            !focused) {
            Log::Warning(LogEditorMesh, "A clothing list could not take the focus: {Error}",
                         ErrorCodeName(focused.Error()));
        }
    }

    SelectItem(item);
}

void ClothList::CancelEditing() noexcept {
    for (usize index = 0; index < list_->ChildCount(); ++index) {
        if (auto* row = ui::ElementCast<ClothListRow>(list_->ChildAt(index)); row != nullptr) {
            row->CancelEditing();
        }
    }
}

void ClothList::InvalidateRows() noexcept {
    for (usize index = 0; index < list_->ChildCount(); ++index) {
        if (auto* row = ui::ElementCast<ClothListRow>(list_->ChildAt(index)); row != nullptr) {
            row->InvalidateArrangement();
        }
    }
}

ClothListRow* ClothList::FindRow(uint32 row) const noexcept {
    for (usize index = 0; list_ && index < list_->ChildCount(); ++index) {
        auto* found = ui::ElementCast<ClothListRow>(list_->ChildAt(index));
        if (found != nullptr && found->Item().key == RootKey(row)) {
            return found;
        }
    }

    return nullptr;
}

// ---- 이름 바꾸기와 지우기 ----

uint32 ClothList::InputUser() const noexcept {
    const ui::Application* application = ui::Application::Find(*this);
    return application != nullptr ? application->LastInputUser() : 0;
}

bool ClothList::CanRename() const noexcept {
    return State().CanEdit() && SelectedItem() < ItemCount();
}

bool ClothList::CanDelete() const noexcept {
    return State().CanEdit() && SelectedItem() < ItemCount();
}

void ClothList::DeleteSelected() noexcept {
    if (CanDelete()) {
        Delete(SelectedItem());
    }
}

void ClothList::BeginRename(uint32 row, uint32 user) noexcept {
    if (!list_ || row >= ItemCount() || !State().CanEdit()) {
        return;
    }

    pendingRename_ = row;
    pendingUser_ = user;
    pendingFrames_ = 0;
    if (frameTimer_) {
        return;
    }

    ui::Application* application = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self =
        Parent() ? Parent()->FindChild(this) : SharedPtr<ui::Element>{};
    auto timer = application != nullptr && self
                     ? application->StartFrameTimer(
                           self, Delegate<void(double)>::CreateLambda(
                                     [this](double) noexcept { RunPendingRename(); }))
                     : Result<SharedPtr<ui::UiTimer>>::Failure(ErrorCode::NotReady);
    if (!timer) {
        Log::Warning(LogEditorMesh, "The clothing name could not be opened for editing: {Error}",
                     ErrorCodeName(timer.Error()));
        pendingRename_.Reset();
        return;
    }

    frameTimer_ = Move(timer.Value());
}

void ClothList::StopPendingRename() noexcept {
    pendingRename_.Reset();
    // 타이머 콜백 안에서 놓아도 된다(다음 프레임부터 멈춘다).
    frameTimer_.Reset();
}

void ClothList::RunPendingRename() noexcept {
    if (!pendingRename_ || *pendingRename_ >= ItemCount()) {
        StopPendingRename();
        return;
    }

    const uint32 item = *pendingRename_;
    ClothListRow* row = list_->IsRefreshPending() ? nullptr : FindRow(item);
    if (row != nullptr) {
        const uint32 user = pendingUser_;
        StopPendingRename();
        // 이름 칸은 끝날 때 초점을 앞 요소로 되돌린다. 더하기 단추가 아니라 목록으로 돌아와야
        // Delete·F2가 이 항목에 이어진다.
        if (ui::Application* application = ui::Application::Find(*this); application != nullptr) {
            if (auto focused = application->SetFocus(user, *list_, ui::FocusCause::Direct);
                !focused) {
                Log::Warning(LogEditorMesh, "A clothing list could not take the focus: {Error}",
                             ErrorCodeName(focused.Error()));
            }
        }

        row->Editor()->EnterEditingMode(user);
        return;
    }

    if (++pendingFrames_ > ClothRenameMaxFrames) {
        Log::Warning(LogEditorMesh, "Clothing list row {Row} is not visible and cannot be renamed",
                     item);
        StopPendingRename();
    }
}

void ClothList::SetEnabledFlag(uint32, bool) noexcept {
}

uint64 ClothList::Owner() const noexcept {
    return 0;
}

Result<SharedPtr<ui::HeaderRow>> ClothList::MakeHeader() noexcept {
    return Result<SharedPtr<ui::HeaderRow>>::Success({});
}

// ---- 문맥 메뉴와 입력 ----

bool ClothList::IsMenuCurrent() const noexcept {
    if (menuGeneration_ == State().Generation()) {
        return true;
    }

    Log::Warning(LogEditorMesh, "The clothing changed while its menu was open; the menu command "
                                "was not run");
    return false;
}

bool ClothList::IsNoneName(StringView text) noexcept {
    return EqualsIgnoringAsciiCase(Span<const char>(text.Data(), text.ByteCount()),
                                   Span<const char>("None", 4));
}

void ClothList::AddRenameEntry(ui::MenuBuilder& menu) noexcept {
    menu.AddEntry(
        Text(ClothMenuRenameText),
        {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
             if (IsMenuCurrent()) {
                 BeginRename(SelectedItem(), InputUser());
             }
         }),
         .canExecute = Delegate<bool()>::CreateLambda([this]() noexcept { return CanRename(); })},
        commands_ ? CommandShortcut(*commands_, GenericRenameCommand) : ui::KeyChord{});
}

void ClothList::AddDeleteEntry(ui::MenuBuilder& menu) noexcept {
    menu.AddEntry(
        Text(ClothMenuDeleteText),
        {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
             if (IsMenuCurrent()) {
                 DeleteSelected();
             }
         }),
         .canExecute = Delegate<bool()>::CreateLambda([this]() noexcept { return CanDelete(); })},
        commands_ ? CommandShortcut(*commands_, GenericDeleteCommand) : ui::KeyChord{});
}

Result<SharedPtr<ui::Element>> ClothList::MakeContextMenu() noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, *this, args_.shaper, *contextMenu_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    menuGeneration_ = State().Generation();
    ui::MenuBuilder menu(context.Value(), contextMenu_.Get());
    menu.BeginSection(Text(ClothMenuActionsText));
    FillMenu(menu);
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(panel.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

ui::KeyReply ClothList::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    if (commands_ && key.input.type == input::InputEventType::KeyDown &&
        commands_->Process(key.chord, key.input.repeat)) {
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

ui::PointerReply ClothList::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (!contextMenu_ || event.source != ui::PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != ui::PointerEventType::Down && event.type != ui::PointerEventType::Up)) {
        return Element::OnPointerEvent(event);
    }

    // 행이 아닌 자리에서는 메뉴를 열지 않는다(UE는 고른 항목이 있어야 연다).
    uint32 hit = ClothingState::None;
    for (uint32 row = 0; row < ItemCount(); ++row) {
        const ClothListRow* found = FindRow(row);
        if (found != nullptr && found->GetGeometry().Contains(event.position)) {
            hit = row;
            break;
        }
    }

    if (hit == ClothingState::None) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == ui::PointerEventType::Up) {
        SelectByUser(hit);
        ui::AffineTransform2D inverse;
        if (GetGeometry().render.TryInverse(inverse)) {
            if (auto opened = contextMenu_->OpenAt(inverse.Apply(event.position), event.userId,
                                                   ui::FocusCause::Pointer);
                !opened) {
                Log::Warning(LogEditorMesh, "The clothing menu could not be opened: {Error}",
                             ErrorCodeName(opened.Error()));
            }
        }
    }

    return {.handled = true};
}

// ---- 배치 ----

float ClothList::ListHeight() const noexcept {
    return math::Max(ClothListMinHeight, static_cast<float>(shownCount_) * ClothListRowHeight);
}

Vec2 ClothList::ComputeDesiredSize(float scale) const noexcept {
    const float header = header_ ? header_->ComputeDesiredSize(scale).y : 0.0f;
    return {0, header + ListHeight()};
}

Result<void> ClothList::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!list_) {
        return Result<void>::Success();
    }

    // 메뉴 자리는 열 때 준 점이다(크기 없는 anchor).
    auto arranged =
        contextMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
    // 행이 열 자리를 읽으므로 머리를 먼저 놓는다.
    float y = 0;
    if (arranged && header_) {
        y = header_->GetDesiredSize().y;
        arranged = header_->ArrangeIfNeeded(
            geometry.MakeChild({geometry.size.x, y}, {1, 0, 0, 1, 0, 0}, {}, {}));
    }

    const Vec2 rest{geometry.size.x, math::Max(0.0f, geometry.size.y - y)};
    if (arranged) {
        arranged = list_->ArrangeIfNeeded(geometry.MakeChild(rest, {1, 0, 0, 1, 0, y}, {}, {}));
    }

    if (arranged && empty_->GetVisibility() != ui::Visibility::Collapsed) {
        arranged = empty_->ArrangeIfNeeded(
            geometry.MakeChild(empty_->GetDesiredSize(),
                               {1, 0, 0, 1, ClothListEmptyInset, y + ClothListEmptyInset}, {}, {}));
    }

    return arranged;
}

// ---- 행 원본 ----

uint32 ClothList::RootCount() const noexcept {
    return shownCount_;
}

uint64 ClothList::RootKey(uint32 index) const noexcept {
    return static_cast<uint64>(index) + 1;
}

Optional<uint32> ClothList::FindRootIndex(uint64 key) const noexcept {
    return key != 0 && key <= shownCount_ ? Optional<uint32>(static_cast<uint32>(key - 1))
                                          : Optional<uint32>{};
}

Result<SharedPtr<ui::Element>> ClothList::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<ClothListRow>::TryMake(allocator, allocator, *this);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    if (auto ready = row.Value()->Initialize(); !ready) {
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(row.Value());
}

Result<void> ClothList::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return static_cast<ClothListRow&>(row).Bind(item);
}

void ClothList::SetRowSelected(ui::Element& row, ui::TableItem, bool selected) noexcept {
    static_cast<ClothListRow&>(row).SetSelected(selected);
}

ui::ListView* ClothList::List() const noexcept {
    return list_.Get();
}

ui::HeaderRow* ClothList::Header() const noexcept {
    return header_.Get();
}

ui::MenuAnchor* ClothList::ContextMenu() const noexcept {
    return contextMenu_.Get();
}

ui::TextLabel* ClothList::EmptyLabel() const noexcept {
    return empty_.Get();
}

} // namespace rocks::editor
