#include "CurveInfoList.h"

#include "../EditorMeshLog.h"
#include "CurveInfoRow.h"
#include "CurveNameEntry.h"

#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorMesh/MeshEditorIds.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace curve_info_list_file {

namespace {

constexpr TextLiteral ActionsHeading = Loc("AnimCurves.Menu.Actions", "Curve Actions");
constexpr TextLiteral RenameText = Loc("AnimCurves.Menu.Rename", "Rename Curve");
constexpr TextLiteral RenameToolTip =
    Loc("AnimCurves.Menu.RenameToolTip", "Rename the selected curve");
constexpr TextLiteral DeleteText = Loc("AnimCurves.Menu.Delete", "Delete Curve");
constexpr TextLiteral DeleteToolTip =
    Loc("AnimCurves.Menu.DeleteToolTip", "Delete the selected curve");
constexpr TextLiteral CopyText = Loc("AnimCurves.Menu.Copy", "Copy");
constexpr TextLiteral PasteText = Loc("AnimCurves.Menu.Paste", "Paste");
constexpr TextLiteral AddText = Loc("AnimCurves.Add", "Add Curve");
constexpr TextLiteral AddToolTip = Loc("AnimCurves.AddToolTip", "Add a new curve metadata entry");
constexpr TextLiteral NewNameText = Loc("AnimCurves.NewName", "New Name");

constexpr TextLiteral TypeColumnToolTip =
    Loc("AnimCurves.Column.TypeToolTip", "The type of the curve (e.g. morph target, material).");
constexpr TextLiteral BonesColumnToolTip =
    Loc("AnimCurves.Column.BonesToolTip", "The number of bones linked to this curve.");
constexpr TextLiteral MaxLodColumnToolTip =
    Loc("AnimCurves.Column.MaxLodToolTip", "The max LOD this curve is used with.");

struct ColumnText {
    StringView id;
    TextLiteral label;
    // null이면 도움말이 없다.
    const TextLiteral* toolTip = nullptr;
    ui::HeaderColumnSizing sizing = ui::HeaderColumnSizing::Fill;
    float width = 1.0f;
};

// CurveInfo…Column의 차례다.
constexpr ColumnText Columns[] = {
    {"Name", Loc("AnimCurves.Column.Name", "Curve Name"), nullptr, ui::HeaderColumnSizing::Fill,
     0.65f},
    {"Type", Loc("AnimCurves.Column.Type", "Type"), &TypeColumnToolTip,
     ui::HeaderColumnSizing::Fixed, 48.0f},
    {"Bones", Loc("AnimCurves.Column.Bones", "Bones"), &BonesColumnToolTip,
     ui::HeaderColumnSizing::Fill, 0.17f},
    {"MaxLod", Loc("AnimCurves.Column.MaxLod", "Max LOD"), &MaxLodColumnToolTip,
     ui::HeaderColumnSizing::Fill, 0.17f},
};

constexpr uint8 BitOf(CurveInfoFlag flag) noexcept {
    return static_cast<uint8>(1u << static_cast<uint8>(flag));
}

void WarnList(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogEditorMesh, "The curve list could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

} // namespace curve_info_list_file

using namespace curve_info_list_file;

CurveInfoList::CurveInfoList(Allocator& allocator, Args&& args) noexcept
    : Element(allocator), allocator_(allocator), args_(Move(args)),
      rename_(PendingRowRename::FindEditor::CreateLambda(
          [this](uint32 row) noexcept -> ui::InlineEditableText* {
              CurveInfoRow* const found =
                  row < shown_.Size() ? FindRow(shown_[row].curve) : nullptr;
              return found != nullptr ? found->Editor() : nullptr;
          })),
      searchText_(allocator), serials_(allocator), shown_(allocator) {
}

CurveInfoList::~CurveInfoList() noexcept {
    Disconnect();
    if (list_) {
        list_->SetOnSelectionChanged({});
        list_->SetOnItemClicked({});
    }

    if (header_) {
        header_->SetOnColumnsChanged({});
    }

    if (contextMenu_) {
        contextMenu_->DisconnectMenu();
    }

    if (addMenu_) {
        addMenu_->DisconnectMenu();
    }
}

void CurveInfoList::Disconnect() noexcept {
    if (args_.state) {
        (void)args_.state->OnCurvesChanged().RemoveAll(this);
        (void)args_.state->OnPicked().RemoveAll(this);
    }

    args_.findUses.Unbind();
    if (list_) {
        rename_.Cancel();
        ForEachRow([](CurveInfoRow& row) noexcept { row.CancelEditing(); });
    }
}

Result<void> CurveInfoList::Initialize() noexcept {
    if (list_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args_.state || !args_.edits || !args_.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_,
                                                 static_cast<ui::TableRowSource&>(*this));
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    auto ready = BuildHeader();
    if (ready) {
        ready = list.Value()->SetRowHeight(CurveInfoRowHeight);
    }

    if (ready) {
        ready = TryAddChild(list.Value());
    }

    if (ready) {
        ready = BuildMenus();
    }

    if (ready) {
        ready = MapCommands();
    }

    if (ready) {
        ready = MapFindUses();
    }

    if (!ready) {
        return ready;
    }

    auto heard = args_.state->OnCurvesChanged().TryAddRaw(this, &CurveInfoList::Sync);
    if (heard) {
        heard = args_.state->OnPicked().TryAddRaw(this, &CurveInfoList::HandlePicked);
    }

    if (!heard) {
        Disconnect();
        return Result<void>::Failure(heard.Error());
    }

    list_ = Move(list.Value());
    // 스크롤 막대의 칸만큼 머리글 줄의 오른쪽을 비운다.
    list_->SetHeaderRow(header_);
    list_->SetSelectionMode(ui::ListSelectionMode::Multi);
    list_->SetOnSelectionChanged(
        Delegate<void(ui::SelectionCause)>::CreateRaw(this, &CurveInfoList::HandleListSelection));
    // 이미 고른 행을 누르면 고른 것이 그대로라 위의 알림이 오지 않는다. Details는 다시 이 커브를
    // 보인다.
    list_->SetOnItemClicked(
        Delegate<void(uint64)>::CreateLambda([this](uint64) noexcept { PickShown(); }));
    Sync();
    return Result<void>::Success();
}

Result<void> CurveInfoList::BuildHeader() noexcept {
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, args_.shaper);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    auto ready = header.Value()->Initialize(ui::NormalFontSize);
    for (const ColumnText& column : Columns) {
        if (!ready) {
            return ready;
        }

        const auto added = header.Value()->AddColumn(
            {.id = column.id,
             .label = Text(column.label),
             .toolTip = column.toolTip != nullptr ? Text(*column.toolTip) : Text(),
             .sizing = column.sizing,
             .width = column.width,
             .sortable = false,
             .hideable = false});
        ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    if (ready) {
        ready = TryAddChild(header.Value());
    }

    if (ready) {
        header_ = Move(header.Value());
        header_->SetOnColumnsChanged(
            Delegate<void()>::CreateRaw(this, &CurveInfoList::HandleColumnsChanged));
    }

    return ready;
}

Result<void> CurveInfoList::BuildMenus() noexcept {
    auto context = ui::MenuAnchor::MakeContextAnchor(allocator_);
    auto add = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!context || !add) {
        return Result<void>::Failure(!context ? context.Error() : add.Error());
    }

    context.Value()->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &CurveInfoList::MakeContextMenu));
    add.Value()->SetMenuFactory(ui::MenuAnchor::MenuFactory::CreateLambda(
        [this]() noexcept { return MakeAddMenu(addMenu_); }));
    auto ready = TryAddChild(context.Value());
    if (ready) {
        contextMenu_ = Move(context.Value());
        ready = TryAddChild(add.Value());
    }

    if (ready) {
        addMenu_ = Move(add.Value());
    }

    return ready;
}

Result<void> CurveInfoList::MapCommands() noexcept {
    const EditorCommands* const shell = args_.commands;
    const ui::CommandSet* const generic =
        shell != nullptr ? shell->FindSet(GenericCommandSetName) : nullptr;
    if (generic == nullptr) {
        Log::Warning(LogEditorMesh, "The curve list has no Generic command set; its keys are "
                                    "unavailable");
        return Result<void>::Success();
    }

    auto commands =
        SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *generic, shell->Bindings());
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    ui::CommandList& mapped = *commands.Value();
    auto ready = mapped.Map(
        GenericRenameCommand,
        {.execute = Delegate<void()>::CreateRaw(this, &CurveInfoList::RenameSelected),
         .canExecute = Delegate<bool()>::CreateRaw(this, &CurveInfoList::CanRenameSelected)});
    if (ready) {
        ready = mapped.Map(
            GenericDeleteCommand,
            {.execute = Delegate<void()>::CreateRaw(this, &CurveInfoList::DeleteSelected),
             .canExecute = Delegate<bool()>::CreateRaw(this, &CurveInfoList::CanDeleteSelected)});
    }

    if (ready) {
        ready = mapped.Map(
            GenericCopyCommand,
            {.execute = Delegate<void()>::CreateRaw(this, &CurveInfoList::CopySelected),
             .canExecute = Delegate<bool()>::CreateRaw(this, &CurveInfoList::CanCopySelected)});
    }

    if (ready) {
        ready =
            mapped.Map(GenericPasteCommand,
                       {.execute = Delegate<void()>::CreateRaw(this, &CurveInfoList::Paste),
                        .canExecute = Delegate<bool()>::CreateRaw(this, &CurveInfoList::CanPaste)});
    }

    if (ready) {
        commands_ = Move(commands.Value());
    }

    return ready;
}

// ---- 거르기와 항목 ----

Result<void> CurveInfoList::SetSearchText(StringView text) noexcept {
    String next(allocator_);
    if (auto copied = next.TryAssign(text.TrimAscii()); !copied) {
        return copied;
    }

    searchText_ = Move(next);
    Sync();
    return Result<void>::Success();
}

void CurveInfoList::SetFlagFilter(CurveInfoFlag flag, bool on) noexcept {
    const uint8 next = static_cast<uint8>(on ? flagFilters_ | BitOf(flag)
                                             : flagFilters_ & ~static_cast<uint32>(BitOf(flag)));
    if (next != flagFilters_) {
        flagFilters_ = next;
        Sync();
    }
}

bool CurveInfoList::IsFlagFiltered(CurveInfoFlag flag) const noexcept {
    return (flagFilters_ & BitOf(flag)) != 0;
}

void CurveInfoList::ClearFlagFilters() noexcept {
    if (flagFilters_ != 0) {
        flagFilters_ = 0;
        Sync();
    }
}

bool CurveInfoList::Passes(const CurveInfoItem& curve) const noexcept {
    const uint32 flags = (curve.info.isMorphTarget ? BitOf(CurveInfoFlag::MorphTarget) : 0u) |
                         (curve.info.isMaterial ? BitOf(CurveInfoFlag::Material) : 0u);
    return (flagFilters_ == 0 || (flagFilters_ & flags) != 0) &&
           (searchText_.IsEmpty() || curve.text.View().Contains(searchText_.View()));
}

Result<void> CurveInfoList::CollectShown(Array<Shown>& out) noexcept {
    const Span<const CurveInfoItem> curves = State().Curves();
    if (auto reserved = out.TryReserve(curves.Size()); !reserved) {
        return reserved;
    }

    for (const CurveInfoItem& curve : curves) {
        if (!Passes(curve)) {
            continue;
        }

        const uint32 next = static_cast<uint32>(serials_.Count()) + 1;
        const auto serial = serials_.FindOrAdd(curve.info.name, next);
        if (!serial) {
            return Result<void>::Failure(serial.Error());
        }

        (void)out.TryPushBack({.key = *serial.Value().value, .curve = curve.info.name});
    }

    return Result<void>::Success();
}

void CurveInfoList::Sync() noexcept {
    if (!list_) {
        return;
    }

    Array<Shown> next(allocator_);
    if (auto collected = CollectShown(next); !collected) {
        WarnList(collected, "read the curves");
        next.Clear();
    }

    bool same = next.Size() == shown_.Size();
    for (usize index = 0; same && index < next.Size(); ++index) {
        same = next[index].key == shown_[index].key;
    }

    shown_ = Move(next);
    if (!same) {
        // 기다리던 이름 칸은 행 번호로 찾는다.
        rename_.Cancel();
        list_->Refresh();
    } else if (!list_->IsRefreshPending()) {
        ForEachRow(
            [](CurveInfoRow& row) noexcept { WarnList(row.Bind(row.Item()), "show a curve"); });
    }

    ShowPicked();
    InvalidateLayout();
}

void CurveInfoList::HandleColumnsChanged() noexcept {
    ForEachRow([](CurveInfoRow& row) noexcept { row.InvalidateArrangement(); });
}

template <class Fn>
void CurveInfoList::ForEachRow(Fn&& fn) const noexcept {
    for (usize index = 0; list_ && index < list_->RowCount(); ++index) {
        if (auto* row = ui::ElementCast<CurveInfoRow>(list_->ChildAt(index)); row != nullptr) {
            fn(*row);
        }
    }
}

const CurveInfoItem* CurveInfoList::ItemOf(uint64 key) const noexcept {
    const Optional<uint32> index = FindRootIndex(key);
    return index.HasValue() ? State().Find(shown_[index.Value()].curve) : nullptr;
}

CurveInfoRow* CurveInfoList::FindRow(Name curve) const noexcept {
    CurveInfoRow* found = nullptr;
    ForEachRow([&](CurveInfoRow& row) noexcept {
        if (row.Curve() == curve) {
            found = &row;
        }
    });
    return found;
}

bool CurveInfoList::IsRefreshPending() const noexcept {
    return list_ && list_->IsRefreshPending();
}

// ---- 고르기 ----

void CurveInfoList::ShowPicked() noexcept {
    const bool before = syncing_;
    syncing_ = true;
    for (const Shown& shown : shown_) {
        const bool picked = State().IsSelected(shown.curve);
        if (list_->IsSelected(shown.key) != picked) {
            WarnList(list_->SetItemSelection(shown.key, picked), "show the selected curves");
        }
    }

    syncing_ = before;
}

void CurveInfoList::HandlePicked() noexcept {
    if (list_ && !syncing_) {
        ShowPicked();
    }
}

void CurveInfoList::HandleListSelection(ui::SelectionCause cause) noexcept {
    // Direct는 상태를 따라간 것이거나, 걸러져 없어진 행을 목록이 뺀 것이다.
    if (!syncing_ && cause != ui::SelectionCause::Direct) {
        PickShown();
    }
}

void CurveInfoList::PickShown() noexcept {
    // Ctrl은 고른 것에 더하고 빼는 것이라 걸러져 숨은 것도 고른 채로 둔다. 그냥 누르면 버린다.
    Array<Name> picked(allocator_);
    Result<void> read = IsControlHeld() ? CollectHidden(picked) : Result<void>::Success();
    for (const Shown& shown : shown_) {
        if (read && list_->IsSelected(shown.key)) {
            read = picked.TryPushBack(shown.curve);
        }
    }

    if (!read) {
        WarnList(read, "read its selection");
        ShowPicked();
        return;
    }

    // 상태가 알려도 목록은 이미 그것을 보인다.
    syncing_ = true;
    State().Select(Move(picked));
    syncing_ = false;
}

bool CurveInfoList::IsShown(Name curve) const noexcept {
    for (const Shown& shown : shown_) {
        if (shown.curve == curve) {
            return true;
        }
    }

    return false;
}

Result<void> CurveInfoList::CollectHidden(Array<Name>& out) const noexcept {
    for (const Name picked : State().Selected()) {
        if (IsShown(picked)) {
            continue;
        }

        if (auto added = out.TryPushBack(picked); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool CurveInfoList::IsControlHeld() const noexcept {
    const ui::Application* const app = ui::Application::Find(*this);
    return app != nullptr && app->IsControlDown(app->LastInputUser());
}

void CurveInfoList::Reveal(Span<const Name> curves) noexcept {
    if (curves.IsEmpty()) {
        return;
    }

    bool hidden = false;
    const Name last = curves[curves.Size() - 1];
    for (const Name name : curves) {
        const CurveInfoItem* const curve = State().Find(name);
        hidden = hidden || (curve != nullptr && !Passes(*curve));
    }

    if (hidden && args_.clearFilters.IsBound()) {
        args_.clearFilters.Execute();
    } else if (hidden) {
        ClearFlagFilters();
        WarnList(SetSearchText({}), "clear its search text");
    }

    for (uint32 index = 0; index < shown_.Size(); ++index) {
        if (shown_[index].curve == last) {
            WarnList(list_->ScrollIndexIntoView(index), "scroll to a curve");
        }
    }
}

Result<void> CurveInfoList::CollectSelected(Array<Name>& out) const noexcept {
    for (const Shown& shown : shown_) {
        if (State().IsSelected(shown.curve)) {
            if (auto added = out.TryPushBack(shown.curve); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Name CurveInfoList::OnlySelected() const noexcept {
    Name only;
    for (const Shown& shown : shown_) {
        if (!State().IsSelected(shown.curve)) {
            continue;
        }

        if (!only.IsNone()) {
            return {};
        }

        only = shown.curve;
    }

    return only;
}

bool CurveInfoList::IsOnlySelected(Name curve) const noexcept {
    return !curve.IsNone() && OnlySelected() == curve;
}

// ---- 명령 ----

bool CurveInfoList::CanRenameSelected() const noexcept {
    return list_ && !OnlySelected().IsNone() && Edits().CanEdit();
}

void CurveInfoList::RenameSelected() noexcept {
    if (!CanRenameSelected()) {
        return;
    }

    const Name curve = OnlySelected();
    for (uint32 index = 0; index < shown_.Size(); ++index) {
        if (shown_[index].curve == curve) {
            WarnList(list_->ScrollIndexIntoView(index), "scroll to a curve");
            const ui::Application* const application = ui::Application::Find(*this);
            rename_.Begin(list_, index, application != nullptr ? application->LastInputUser() : 0);
            return;
        }
    }
}

bool CurveInfoList::CanCopySelected() const noexcept {
    bool visible = false;
    for (const Shown& shown : shown_) {
        visible = visible || State().IsSelected(shown.curve);
    }

    return visible && Edits().CanCopy();
}

bool CurveInfoList::CanDeleteSelected() const noexcept {
    bool visible = false;
    for (const Shown& shown : shown_) {
        visible = visible || State().IsSelected(shown.curve);
    }

    return visible && Edits().CanEdit();
}

void CurveInfoList::DeleteSelected() noexcept {
    Array<Name> selected(allocator_);
    if (auto collected = CollectSelected(selected); !collected) {
        WarnList(collected, "delete the curves");
        return;
    }

    if (!selected.IsEmpty()) {
        // 실패는 편집이 알린다. 아래도 같다.
        const Array<Name>& curves = selected;
        (void)Edits().Delete(curves.View());
    }
}

void CurveInfoList::CopySelected() noexcept {
    Array<Name> selected(allocator_);
    if (auto collected = CollectSelected(selected); !collected) {
        WarnList(collected, "copy the curves");
        return;
    }

    if (!selected.IsEmpty()) {
        const Array<Name>& curves = selected;
        (void)Edits().Copy(curves.View());
    }
}

bool CurveInfoList::CanPaste() const noexcept {
    return Edits().CanPaste();
}

void CurveInfoList::Paste() noexcept {
    if (Edits().Paste()) {
        Reveal(State().Selected());
    }
}

void CurveInfoList::Rename(Name curve, StringView typed) noexcept {
    // 바꾼 이름은 고른 것에서 같은 자리에 있다.
    usize place = 0;
    while (place < State().Selected().Size() && State().Selected()[place] != curve) {
        ++place;
    }

    if (Edits().Rename(curve, typed) && place < State().Selected().Size()) {
        const Name renamed = State().Selected()[place];
        Reveal(Span<const Name>(&renamed, 1));
    }
}

void CurveInfoList::AddCurve(StringView typed) noexcept {
    if (Edits().Add(typed)) {
        Reveal(State().Selected());
    }
}

// ---- 메뉴와 키 ----

Result<SharedPtr<ui::Element>>
CurveInfoList::MakeAddMenu(const SharedPtr<ui::MenuAnchor>& anchor) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!anchor) {
        return ElementResult::Failure(ErrorCode::InvalidArgument);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *anchor, args_.shaper, *anchor);
    auto entry = SharedPtr<CurveNameEntry>::TryMake(allocator_, allocator_);
    if (!context || !entry) {
        return ElementResult::Failure(!context ? context.Error() : entry.Error());
    }

    auto ready = entry.Value()->Initialize(
        {.shaper = args_.shaper,
         .platform = args_.platform,
         .check = Delegate<Text(StringView)>::CreateLambda(
             [this](StringView text) noexcept { return Edits().NameProblem({}, text); }),
         .entered = Delegate<void(StringView)>::CreateLambda(
             [this, weak = WeakPtr<ui::MenuAnchor>(anchor)](StringView text) noexcept {
                 if (!text.IsEmpty()) {
                     AddCurve(text);
                 }

                 if (const SharedPtr<ui::MenuAnchor> open = weak.Lock()) {
                     open->Close();
                 }
             })});
    if (!ready) {
        return ElementResult::Failure(ready.Error());
    }

    ui::MenuBuilder menu(context.Value(), anchor.Get());
    menu.AddWidget(Text(NewNameText), entry.Value());
    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

void CurveInfoList::OpenAddMenu() noexcept {
    // 문맥 메뉴가 열렸던 자리다(UE는 마우스의 자리에 연다).
    WarnList(addMenu_->OpenAt(menuPoint_, menuUser_, ui::FocusCause::Pointer),
             "ask the name of a new curve");
}

Result<void> CurveInfoList::MapFindUses() noexcept {
    if (!args_.findUses.IsBound()) {
        return Result<void>::Success();
    }

    const EditorCommands* const shell = args_.commands;
    const ui::CommandSet* const set =
        shell != nullptr ? shell->FindSet(SkeletalMeshEditorCommandSetName) : nullptr;
    if (set == nullptr) {
        Log::Warning(LogEditorMesh, "The curve list has no skeletal mesh editor command set; its "
                                    "Find Curve Uses key is unavailable");
        return Result<void>::Success();
    }

    auto commands =
        SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *set, shell->Bindings());
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    auto mapped = commands.Value()->Map(
        SkeletalMeshFindCurveUsesCommand,
        {.execute = Delegate<void()>::CreateRaw(this, &CurveInfoList::FindUses),
         .canExecute = Delegate<bool()>::CreateRaw(this, &CurveInfoList::CanFindUses)});
    if (mapped) {
        meshCommands_ = Move(commands.Value());
    }

    return mapped;
}

bool CurveInfoList::CanFindUses() const noexcept {
    return args_.findUses.IsBound() && !OnlySelected().IsNone();
}

void CurveInfoList::FindUses() noexcept {
    if (const Name curve = OnlySelected(); !curve.IsNone() && args_.findUses.IsBound()) {
        args_.findUses.Execute(curve);
    }
}

Result<SharedPtr<ui::Element>> CurveInfoList::MakeContextMenu() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *this, args_.shaper, *contextMenu_);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), contextMenu_.Get());
    const auto shortcut = [this](const Guid& command) noexcept {
        return commands_ ? CommandShortcut(*commands_, command) : ui::KeyChord{};
    };
    menu.BeginSection(Text(ActionsHeading));
    menu.AddEntry(
        Text(RenameText),
        {.execute = Delegate<void()>::CreateRaw(this, &CurveInfoList::RenameSelected),
         .canExecute = Delegate<bool()>::CreateRaw(this, &CurveInfoList::CanRenameSelected),
         .toolTip = Text(RenameToolTip)},
        shortcut(GenericRenameCommand));
    menu.AddEntry(
        Text(DeleteText),
        {.execute = Delegate<void()>::CreateRaw(this, &CurveInfoList::DeleteSelected),
         .canExecute = Delegate<bool()>::CreateRaw(this, &CurveInfoList::CanDeleteSelected),
         .toolTip = Text(DeleteToolTip)},
        shortcut(GenericDeleteCommand));
    menu.AddEntry(
        Text(CopyText),
        {.execute = Delegate<void()>::CreateRaw(this, &CurveInfoList::CopySelected),
         .canExecute = Delegate<bool()>::CreateRaw(this, &CurveInfoList::CanCopySelected)},
        shortcut(GenericCopyCommand));
    menu.AddEntry(Text(PasteText),
                  {.execute = Delegate<void()>::CreateRaw(this, &CurveInfoList::Paste),
                   .canExecute = Delegate<bool()>::CreateRaw(this, &CurveInfoList::CanPaste)},
                  shortcut(GenericPasteCommand));
    menu.AddEntry(Text(AddText),
                  {.execute = Delegate<void()>::CreateRaw(this, &CurveInfoList::OpenAddMenu),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [this]() noexcept { return Edits().CanEdit(); }),
                   .toolTip = Text(AddToolTip)});
    if (meshCommands_) {
        menu.AddCommand(SkeletalMeshFindCurveUsesCommand, *meshCommands_);
    }

    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

bool CurveInfoList::IsEditingName() const noexcept {
    bool editing = false;
    ForEachRow([&](const CurveInfoRow& row) noexcept {
        editing = editing || (row.Editor() != nullptr && row.Editor()->IsInEditMode());
    });
    return editing;
}

ui::KeyReply CurveInfoList::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // 이름을 고치는 동안의 키는 글의 것이다.
    if (key.input.type == input::InputEventType::KeyDown && !IsEditingName()) {
        const SharedPtr<ui::CommandList>* const lists[] = {&commands_, &meshCommands_};
        for (const SharedPtr<ui::CommandList>* const list : lists) {
            if (*list && (*list)->Process(key.chord, key.input.repeat)) {
                return ui::KeyReply::Handled();
            }
        }
    }

    return Element::OnKeyEvent(key);
}

ui::PointerReply CurveInfoList::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (!list_ || event.source != ui::PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != ui::PointerEventType::Down && event.type != ui::PointerEventType::Up)) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == ui::PointerEventType::Down) {
        return {.handled = true};
    }

    // 고르지 않은 행이면 그것만 고른다. 고른 행이면 여럿을 그대로 둔다. 빈 곳에서도 메뉴는 열린다.
    Name hit;
    ForEachRow([&](const CurveInfoRow& row) noexcept {
        if (row.GetGeometry().Contains(event.position)) {
            hit = row.Curve();
        }
    });
    if (!hit.IsNone() && !State().IsSelected(hit)) {
        WarnList(State().SelectOne(hit), "select the row under the pointer");
    }

    ui::AffineTransform2D inverse;
    if (GetGeometry().render.TryInverse(inverse)) {
        menuPoint_ = inverse.Apply(event.position);
        menuUser_ = event.userId;
        WarnList(contextMenu_->OpenAt(menuPoint_, event.userId, ui::FocusCause::Pointer),
                 "open its menu");
    }

    return {.handled = true};
}

// ---- 배치 ----

Vec2 CurveInfoList::ComputeDesiredSize(float) const noexcept {
    // 남는 자리를 채우고 안에서 스크롤한다.
    return {};
}

Result<void> CurveInfoList::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!list_) {
        return Result<void>::Success();
    }

    // 메뉴 자리는 열 때 준 점이다(크기 없는 anchor).
    const ui::Geometry origin = geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {});
    auto placed = contextMenu_->ArrangeIfNeeded(origin);
    if (placed) {
        placed = addMenu_->ArrangeIfNeeded(origin);
    }

    // 열의 자리는 머리글 줄을 놓은 뒤에 정해지므로 행보다 먼저 놓는다.
    const float top = math::Min(header_->GetDesiredSize().y, geometry.size.y);
    if (placed) {
        placed = header_->ArrangeIfNeeded(
            geometry.MakeChild({geometry.size.x, top}, {1, 0, 0, 1, 0, 0}, {}, {}));
    }

    return placed ? list_->ArrangeIfNeeded(geometry.MakeChild(
                        {geometry.size.x, geometry.size.y - top}, {1, 0, 0, 1, 0, top}, {}, {}))
                  : Move(placed);
}

// ---- 행 소스 ----

uint32 CurveInfoList::RootCount() const noexcept {
    return static_cast<uint32>(shown_.Size());
}

uint64 CurveInfoList::RootKey(uint32 index) const noexcept {
    return shown_[index].key;
}

Optional<uint32> CurveInfoList::FindRootIndex(uint64 key) const noexcept {
    for (uint32 index = 0; index < shown_.Size(); ++index) {
        if (shown_[index].key == key) {
            return index;
        }
    }

    return {};
}

Result<SharedPtr<ui::Element>> CurveInfoList::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<CurveInfoRow>::TryMake(allocator, allocator, *this);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    if (auto ready = row.Value()->Initialize(); !ready) {
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(row.Value());
}

Result<void> CurveInfoList::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return static_cast<CurveInfoRow&>(row).Bind(item);
}

ui::HeaderRow* CurveInfoList::Header() const noexcept {
    return header_.Get();
}

ui::ListView* CurveInfoList::List() const noexcept {
    return list_.Get();
}

ui::MenuAnchor* CurveInfoList::ContextMenu() const noexcept {
    return contextMenu_.Get();
}

ui::MenuAnchor* CurveInfoList::AddMenu() const noexcept {
    return addMenu_.Get();
}

} // namespace rocks::editor
