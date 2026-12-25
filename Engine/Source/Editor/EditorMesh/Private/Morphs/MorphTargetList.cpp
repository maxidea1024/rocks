#include "MorphTargetList.h"

#include "../EditorMeshLog.h"
#include "MorphTargetEdits.h"
#include "MorphTargetImport.h"
#include "MorphTargetRow.h"
#include "MorphTargetState.h"

#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace morph_target_list_file {

namespace {

constexpr TextLiteral ActionsHeading = Loc("MorphTargets.Menu.Actions", "Selected Item Actions");
constexpr TextLiteral RenameText = Loc("MorphTargets.Menu.Rename", "Rename");
constexpr TextLiteral RenameToolTip =
    Loc("MorphTargets.Menu.RenameToolTip", "Rename the selected morph targets");
constexpr TextLiteral DeleteText = Loc("MorphTargets.Menu.Delete", "Delete");
constexpr TextLiteral DeleteToolTip =
    Loc("MorphTargets.Menu.DeleteToolTip", "Deletes the selected morph targets.");
constexpr TextLiteral CopyNamesText = Loc("MorphTargets.CopyNames", "Copy Names");
constexpr TextLiteral CopyNamesToolTip =
    Loc("MorphTargets.CopyNamesToolTip", "Copy the names of selected morph targets to clipboard");

constexpr TextLiteral LodMenuText = Loc("MorphTargets.Menu.Lod", "LOD {Lod}");
constexpr TextLiteral ImportText = Loc("MorphTargets.Menu.Import", "Import");
constexpr TextLiteral ImportToolTip =
    Loc("MorphTargets.Menu.ImportToolTip", "Import all selected custom imported morph target");
constexpr TextLiteral ReimportText = Loc("MorphTargets.Menu.Reimport", "Reimport");
constexpr TextLiteral ReimportToolTip =
    Loc("MorphTargets.Menu.ReimportToolTip", "Reimport all selected custom imported morph target");
constexpr TextLiteral NewFileText =
    Loc("MorphTargets.Menu.ReimportNewFile", "Reimport With New File");
constexpr TextLiteral NewFileToolTip = Loc("MorphTargets.Menu.ReimportNewFileToolTip",
                                           "Ask a file and re-import every selected morph target.");

struct ColumnText {
    StringView id;
    TextLiteral label;
    float weight = 1.0f;
};

// MorphTarget…Column의 차례다.
constexpr ColumnText Columns[] = {
    {"Name", Loc("MorphTargets.Column.Name", "Morph Target Name"), 0.45f},
    {"Weight", Loc("MorphTargets.Column.Weight", "Weight"), 0.25f},
    {"Auto", Loc("MorphTargets.Column.Auto", "Auto"), 0.12f},
    {"Vertices", Loc("MorphTargets.Column.Vertices", "Vert Count"), 0.18f},
};

void WarnList(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogEditorMesh, "The morph target list could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

} // namespace morph_target_list_file

using namespace morph_target_list_file;

MorphTargetList::MorphTargetList(Allocator& allocator, Args&& args) noexcept
    : Element(allocator), allocator_(allocator), args_(Move(args)), searchText_(allocator),
      serials_(allocator), shown_(allocator) {
}

MorphTargetList::~MorphTargetList() noexcept {
    Disconnect();
    if (header_) {
        header_->SetOnColumnsChanged({});
    }

    if (contextMenu_) {
        contextMenu_->DisconnectMenu();
    }
}

void MorphTargetList::Disconnect() noexcept {
    if (args_.state) {
        (void)args_.state->OnTargetsChanged().RemoveAll(this);
        (void)args_.state->OnWeightsChanged().RemoveAll(this);
    }

    // 짓지 못한 목록은 편집을 듣지 않았다.
    if (list_) {
        args_.edits->SetOnRenamed({});
        args_.import->SetOnImported({});
    }
}

Result<void> MorphTargetList::Initialize() noexcept {
    if (list_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args_.state || !args_.edits || !args_.import || !args_.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_,
                                                 static_cast<ui::TableRowSource&>(*this));
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    auto ready = BuildHeader();
    if (ready) {
        ready = list.Value()->SetRowHeight(MorphTargetRowHeight);
    }

    if (ready) {
        ready = TryAddChild(list.Value());
    }

    if (ready) {
        ready = BuildContextMenu();
    }

    if (ready) {
        ready = MapCommands();
    }

    if (!ready) {
        return ready;
    }

    auto heard = args_.state->OnTargetsChanged().TryAddRaw(this, &MorphTargetList::Sync);
    if (heard) {
        heard = args_.state->OnWeightsChanged().TryAddRaw(this, &MorphTargetList::SyncWeights);
    }

    if (!heard) {
        Disconnect();
        return Result<void>::Failure(heard.Error());
    }

    list_ = Move(list.Value());
    // 스크롤 막대의 칸만큼 머리글 줄의 오른쪽을 비운다.
    list_->SetHeaderRow(header_);
    list_->SetSelectionMode(ui::ListSelectionMode::Multi);
    args_.edits->SetOnRenamed(
        MorphTargetEdits::Renamed::CreateRaw(this, &MorphTargetList::HandleRenamed));
    args_.import->SetOnImported(
        MorphTargetImport::ImportedCallback::CreateRaw(this, &MorphTargetList::HandleImported));
    Sync();
    return Result<void>::Success();
}

Result<void> MorphTargetList::BuildHeader() noexcept {
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, args_.shaper);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    auto ready = header.Value()->Initialize(ui::NormalFontSize);
    for (const ColumnText& column : Columns) {
        if (!ready) {
            return ready;
        }

        const auto added = header.Value()->AddColumn({.id = column.id,
                                                      .label = Text(column.label),
                                                      .width = column.weight,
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
            Delegate<void()>::CreateRaw(this, &MorphTargetList::HandleColumnsChanged));
    }

    return ready;
}

Result<void> MorphTargetList::BuildContextMenu() noexcept {
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!menu) {
        return Result<void>::Failure(menu.Error());
    }

    menu.Value()->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &MorphTargetList::MakeContextMenu));
    if (auto added = TryAddChild(menu.Value()); !added) {
        return added;
    }

    contextMenu_ = Move(menu.Value());
    return Result<void>::Success();
}

Result<void> MorphTargetList::MapCommands() noexcept {
    const EditorCommands* const shell = args_.commands;
    const ui::CommandSet* const generic =
        shell != nullptr ? shell->FindSet(GenericCommandSetName) : nullptr;
    if (generic == nullptr) {
        Log::Warning(LogEditorMesh, "The morph target list has no Generic command set; the Rename "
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
        {.execute = Delegate<void()>::CreateRaw(this, &MorphTargetList::RenameSelected),
         .canExecute = Delegate<bool()>::CreateRaw(this, &MorphTargetList::CanEditSelected)});
    if (mapped) {
        mapped = commands.Value()->Map(
            GenericDeleteCommand,
            {.execute = Delegate<void()>::CreateRaw(this, &MorphTargetList::DeleteSelected),
             .canExecute = Delegate<bool()>::CreateRaw(this, &MorphTargetList::CanEditSelected)});
    }

    if (mapped) {
        commands_ = Move(commands.Value());
    }

    return mapped;
}

// ---- 항목 ----

Result<void> MorphTargetList::SetSearchText(StringView text) noexcept {
    String next(allocator_);
    if (auto copied = next.TryAssign(text.TrimAscii()); !copied) {
        return copied;
    }

    searchText_ = Move(next);
    Sync();
    return Result<void>::Success();
}

Result<void> MorphTargetList::CollectShown(Array<Shown>& out) noexcept {
    const Span<const MorphTargetInfo> targets = State().Targets();
    if (auto reserved = out.TryReserve(targets.Size()); !reserved) {
        return reserved;
    }

    String name(allocator_);
    for (const MorphTargetInfo& info : targets) {
        name.Clear();
        // 읽지 못한 이름은 보인다. 없는 것처럼 숨기지 않는다.
        if (!searchText_.IsEmpty() && State().AppendName(info.entry.name, name) &&
            !name.View().Contains(searchText_.View())) {
            continue;
        }

        const uint32 next = static_cast<uint32>(serials_.Count()) + 1;
        const auto serial = serials_.FindOrAdd(info.entry.name, next);
        if (!serial) {
            return Result<void>::Failure(serial.Error());
        }

        (void)out.TryPushBack({.key = *serial.Value().value, .target = info.entry.name});
    }

    return Result<void>::Success();
}

void MorphTargetList::Sync() noexcept {
    if (!list_) {
        return;
    }

    Array<Shown> next(allocator_);
    if (auto collected = CollectShown(next); !collected) {
        WarnList(collected, "read the morph targets");
        next.Clear();
    }

    bool same = next.Size() == shown_.Size();
    for (usize index = 0; same && index < next.Size(); ++index) {
        same = next[index].key == shown_[index].key;
    }

    shown_ = Move(next);
    if (!same) {
        list_->Refresh();
    } else if (!list_->IsRefreshPending()) {
        ForEachRow([](MorphTargetRow& row) noexcept {
            WarnList(row.Bind(row.Item()), "show a morph target");
        });
    }

    InvalidateLayout();
}

void MorphTargetList::SyncWeights() noexcept {
    ForEachRow([](MorphTargetRow& row) noexcept { row.SyncWeight(); });
}

void MorphTargetList::HandleColumnsChanged() noexcept {
    ForEachRow([](MorphTargetRow& row) noexcept { row.InvalidateArrangement(); });
}

template <class Fn>
void MorphTargetList::ForEachRow(Fn&& fn) const noexcept {
    for (usize index = 0; list_ && index < list_->RowCount(); ++index) {
        if (auto* row = ui::ElementCast<MorphTargetRow>(list_->ChildAt(index)); row != nullptr) {
            fn(*row);
        }
    }
}

const MorphTargetInfo* MorphTargetList::InfoOf(uint64 key) const noexcept {
    const Optional<uint32> index = FindRootIndex(key);
    return index.HasValue() ? State().Find(shown_[index.Value()].target) : nullptr;
}

MorphTargetRow* MorphTargetList::FindRow(Name target) const noexcept {
    MorphTargetRow* found = nullptr;
    ForEachRow([&](MorphTargetRow& row) noexcept {
        if (row.Target() == target) {
            found = &row;
        }
    });
    return found;
}

// ---- 가중치 ----

Result<void> MorphTargetList::CollectSelected(Array<Name>& out) const noexcept {
    for (const Shown& shown : shown_) {
        if (list_ && list_->IsSelected(shown.key)) {
            if (auto added = out.TryPushBack(shown.target); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> MorphTargetList::CollectWritten(Name target, Array<Name>& out) const noexcept {
    Array<Name> selected(allocator_);
    if (auto collected = CollectSelected(selected); !collected) {
        return collected;
    }

    bool chosen = false;
    for (const Name name : selected) {
        chosen = chosen || name == target;
    }

    if (!chosen) {
        return out.TryPushBack(target);
    }

    for (const Name name : selected) {
        // 꺼진 칸의 morph는 화면에 없어 쓸 값이 없다.
        const MorphTargetInfo* const info = State().Find(name);
        if (info != nullptr && info->drawn) {
            if (auto added = out.TryPushBack(name); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

void MorphTargetList::WriteWeight(Name target, float weight) noexcept {
    Array<Name> targets(allocator_);
    if (auto collected = CollectWritten(target, targets); !collected) {
        WarnList(collected, "change the weights");
        return;
    }

    const Array<Name>& written = targets;
    State().SetWeight(written.View(), weight);
}

void MorphTargetList::WriteAutomatic(Name target, bool automatic) noexcept {
    Array<Name> targets(allocator_);
    if (auto collected = CollectWritten(target, targets); !collected) {
        WarnList(collected, "change the weights");
        // 체크는 이미 바뀌었다. 상태의 값으로 되돌린다.
        SyncWeights();
        return;
    }

    const Array<Name>& written = targets;
    State().SetAutomatic(written.View(), automatic);
}

// ---- 이름 바꾸기와 지우기 ----

bool MorphTargetList::CanEditSelected() const noexcept {
    return list_ && !list_->SelectedKeys().IsEmpty() && args_.edits->CanEdit();
}

void MorphTargetList::RenameSelected() noexcept {
    Array<Name> selected(allocator_);
    if (auto collected = CollectSelected(selected); !collected) {
        WarnList(collected, "rename the morph targets");
        return;
    }

    const Array<Name>& targets = selected;
    args_.edits->BeginRename(targets.View(), list_);
}

void MorphTargetList::DeleteSelected() noexcept {
    Array<Name> selected(allocator_);
    if (auto collected = CollectSelected(selected); !collected) {
        WarnList(collected, "delete the morph targets");
        return;
    }

    if (!selected.IsEmpty()) {
        // 실패는 편집이 알린다.
        const Array<Name>& targets = selected;
        (void)args_.edits->Delete(targets.View());
    }
}

void MorphTargetList::HandleRenamed(Name from, Name to) noexcept {
    const uint32* const before = serials_.Find(from);
    const uint32* const after = serials_.Find(to);
    // 찾는 글에 걸리지 않는 새 이름은 보이지 않아 고르지 않는다.
    if (before == nullptr || after == nullptr || before == after || !list_->IsSelected(*before) ||
        !FindRootIndex(*after).HasValue()) {
        return;
    }

    WarnList(list_->SetItemSelection(*after, true), "select the renamed morph target");
}

// ---- 임포트 ----

bool MorphTargetList::CanImport() const noexcept {
    return list_ && args_.edits->CanEdit() && args_.import->CanImport();
}

bool MorphTargetList::CanImportNew() const noexcept {
    return CanImport() && State().HasSource(0);
}

void MorphTargetList::ImportNew() noexcept {
    WarnList(args_.import->Import({}, 0, AssetReimportMode::NewFile), "import a morph target");
}

void MorphTargetList::ImportSelected(uint32 lod, AssetReimportMode mode) noexcept {
    Array<Name> selected(allocator_);
    auto done = CollectSelected(selected);
    if (done && !selected.IsEmpty()) {
        const Array<Name>& targets = selected;
        done = args_.import->Import(targets.View(), lod, mode);
    }

    WarnList(done, "import the morph targets");
}

void MorphTargetList::HandleImported(Name target) noexcept {
    const uint32* const serial = serials_.Find(target);
    const Optional<uint32> index = serial != nullptr ? FindRootIndex(*serial) : Optional<uint32>();
    // 찾는 글에 걸리지 않는 이름은 보이지 않아 고르지 않는다.
    if (!index.HasValue()) {
        return;
    }

    auto chosen = list_->SelectIndex(index.Value());
    if (chosen) {
        chosen = list_->ScrollIndexIntoView(index.Value());
    }

    WarnList(chosen, "select the imported morph target");
}

Result<void> MorphTargetList::AddImportMenus(ui::MenuBuilder& menu) noexcept {
    Array<Name> selected(allocator_);
    if (auto collected = CollectSelected(selected); !collected) {
        return collected;
    }

    const auto countFiles = [&](uint32 lod) noexcept {
        usize count = 0;
        for (const Name target : selected) {
            count += State().FindFile(target, lod) != nullptr ? 1 : 0;
        }

        return count;
    };
    if (selected.IsEmpty() || countFiles(0) != selected.Size()) {
        return Result<void>::Success();
    }

    const bool single = selected.Size() == 1;
    for (uint32 lod = 0; lod < SkeletalMeshMaxLods; ++lod) {
        const bool imported = countFiles(lod) == selected.Size();
        if (!State().HasSource(lod) || (!imported && !single)) {
            continue;
        }

        menu.AddSubMenu(
            LodMenuText.Format({{"Lod", static_cast<int64>(lod)}}),
            ui::MenuFill::CreateLambda([this, lod, imported,
                                        single](ui::MenuBuilder& sub) noexcept {
                const auto add = [&](const TextLiteral& label, const TextLiteral& toolTip,
                                     AssetReimportMode mode) noexcept {
                    sub.AddEntry(Text(label),
                                 {.execute = Delegate<void()>::CreateLambda(
                                      [this, lod, mode]() noexcept { ImportSelected(lod, mode); }),
                                  .canExecute = Delegate<bool()>::CreateRaw(
                                      this, &MorphTargetList::CanImport),
                                  .toolTip = Text(toolTip)});
                };
                if (!imported) {
                    add(ImportText, ImportToolTip, AssetReimportMode::NewFile);
                    return Result<void>::Success();
                }

                add(ReimportText, ReimportToolTip, AssetReimportMode::Recorded);
                if (single) {
                    add(NewFileText, NewFileToolTip, AssetReimportMode::NewFile);
                }

                return Result<void>::Success();
            }));
    }

    menu.AddSeparator();
    return Result<void>::Success();
}

// ---- 문맥 메뉴와 키 ----

void MorphTargetList::CopyNames() noexcept {
    if (args_.platform.writeClipboardText == nullptr) {
        WarnList(Result<void>::Failure(ErrorCode::Unsupported), "copy the names");
        return;
    }

    Array<Name> selected(allocator_);
    String text(allocator_);
    auto copied = CollectSelected(selected);
    for (usize index = 0; copied && index < selected.Size(); ++index) {
        copied = State().AppendName(selected[index], text);
        if (copied) {
            copied = text.TryAppend("\r\n");
        }
    }

    if (copied) {
        copied = args_.platform.writeClipboardText(text.View());
    }

    WarnList(copied, "copy the names");
}

Result<SharedPtr<ui::Element>> MorphTargetList::MakeContextMenu() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *this, args_.shaper, *contextMenu_);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), contextMenu_.Get());
    menu.BeginSection(Text(ActionsHeading));
    if (auto added = AddImportMenus(menu); !added) {
        return ElementResult::Failure(added.Error());
    }

    menu.AddEntry(
        Text(RenameText),
        {.execute = Delegate<void()>::CreateRaw(this, &MorphTargetList::RenameSelected),
         .canExecute = Delegate<bool()>::CreateRaw(this, &MorphTargetList::CanEditSelected),
         .toolTip = Text(RenameToolTip)},
        commands_ ? CommandShortcut(*commands_, GenericRenameCommand) : ui::KeyChord{});
    menu.AddEntry(
        Text(DeleteText),
        {.execute = Delegate<void()>::CreateRaw(this, &MorphTargetList::DeleteSelected),
         .canExecute = Delegate<bool()>::CreateRaw(this, &MorphTargetList::CanEditSelected),
         .toolTip = Text(DeleteToolTip)},
        commands_ ? CommandShortcut(*commands_, GenericDeleteCommand) : ui::KeyChord{});
    menu.AddEntry(Text(CopyNamesText),
                  {.execute = Delegate<void()>::CreateRaw(this, &MorphTargetList::CopyNames),
                   .toolTip = Text(CopyNamesToolTip)});
    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

bool MorphTargetList::IsChangingWeight() const noexcept {
    bool changing = false;
    ForEachRow([&](const MorphTargetRow& row) noexcept {
        changing = changing || row.Weight()->IsEditing() || row.Weight()->IsDragging();
    });
    return changing;
}

ui::KeyReply MorphTargetList::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    if (commands_ && key.input.type == input::InputEventType::KeyDown && !IsChangingWeight() &&
        commands_->Process(key.chord, key.input.repeat)) {
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

ui::PointerReply MorphTargetList::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (!list_ || event.source != ui::PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != ui::PointerEventType::Down && event.type != ui::PointerEventType::Up)) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == ui::PointerEventType::Down) {
        return {.handled = true};
    }

    // 고르지 않은 행이면 그것만 고른다. 고른 행이면 여럿을 그대로 둔다.
    uint64 hit = 0;
    ForEachRow([&](const MorphTargetRow& row) noexcept {
        if (row.GetGeometry().Contains(event.position)) {
            hit = row.Item().key;
        }
    });
    if (hit != 0 && !list_->IsSelected(hit)) {
        list_->ClearSelection();
        WarnList(list_->SetItemSelection(hit, true), "select the row under the pointer");
    }

    ui::AffineTransform2D inverse;
    if (!list_->SelectedKeys().IsEmpty() && GetGeometry().render.TryInverse(inverse)) {
        WarnList(contextMenu_->OpenAt(inverse.Apply(event.position), event.userId,
                                      ui::FocusCause::Pointer),
                 "open its menu");
    }

    return {.handled = true};
}

// ---- 배치 ----

Vec2 MorphTargetList::ComputeDesiredSize(float) const noexcept {
    // 남는 자리를 채우고 안에서 스크롤한다.
    return {};
}

Result<void> MorphTargetList::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!list_) {
        return Result<void>::Success();
    }

    // 메뉴 자리는 열 때 준 점이다(크기 없는 anchor).
    if (auto placed =
            contextMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
        !placed) {
        return placed;
    }

    // 열의 자리는 머리글 줄을 놓은 뒤에 정해지므로 행보다 먼저 놓는다.
    const float top = math::Min(header_->GetDesiredSize().y, geometry.size.y);
    if (auto placed = header_->ArrangeIfNeeded(
            geometry.MakeChild({geometry.size.x, top}, {1, 0, 0, 1, 0, 0}, {}, {}));
        !placed) {
        return placed;
    }

    return list_->ArrangeIfNeeded(
        geometry.MakeChild({geometry.size.x, geometry.size.y - top}, {1, 0, 0, 1, 0, top}, {}, {}));
}

// ---- 행 소스 ----

uint32 MorphTargetList::RootCount() const noexcept {
    return static_cast<uint32>(shown_.Size());
}

uint64 MorphTargetList::RootKey(uint32 index) const noexcept {
    return shown_[index].key;
}

Optional<uint32> MorphTargetList::FindRootIndex(uint64 key) const noexcept {
    for (uint32 index = 0; index < shown_.Size(); ++index) {
        if (shown_[index].key == key) {
            return index;
        }
    }

    return {};
}

Result<SharedPtr<ui::Element>> MorphTargetList::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<MorphTargetRow>::TryMake(allocator, allocator, *this);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    if (auto ready = row.Value()->Initialize(); !ready) {
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(row.Value());
}

Result<void> MorphTargetList::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return static_cast<MorphTargetRow&>(row).Bind(item);
}

ui::HeaderRow* MorphTargetList::Header() const noexcept {
    return header_.Get();
}

ui::ListView* MorphTargetList::List() const noexcept {
    return list_.Get();
}

ui::MenuAnchor* MorphTargetList::ContextMenu() const noexcept {
    return contextMenu_.Get();
}

} // namespace rocks::editor
