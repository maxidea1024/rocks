#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigChainList.h"

#include "../../AssetName.h"
#include "../../EditorAnimationLog.h"
#include "../IkRigBoneSource.h"
#include "../IkRigEdits.h"
#include "../IkRigIssueTexts.h"
#include "../IkRigState.h"
#include "IkRigChainRow.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rect.h>
#include <Core/Move.h>
#include <Input/InputTypes.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Lists/HeaderColumnArgs.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace ik_rig_chain_list {

constexpr TextLiteral NameColumnText = Loc("IkRigEditor.Chains.Column.Name", "Chain Name");
constexpr TextLiteral StartColumnText = Loc("IkRigEditor.Chains.Column.StartBone", "Start Bone");
constexpr TextLiteral EndColumnText = Loc("IkRigEditor.Chains.Column.EndBone", "End Bone");
constexpr TextLiteral GoalColumnText = Loc("IkRigEditor.Chains.Column.Goal", "IK Goal");
constexpr TextLiteral RemoveColumnText = Loc("IkRigEditor.Chains.Column.Remove", "Delete Chain");

constexpr TextLiteral MenuText = Loc("IkRigEditor.Chains.Menu", "Chains");
constexpr TextLiteral MirrorText = Loc("IkRigEditor.Chains.Mirror", "Mirror Chain");
constexpr TextLiteral MirrorToolTip =
    Loc("IkRigEditor.Chains.MirrorToolTip",
        "Create a new, duplicate chain on the opposite side of the skeleton.");
constexpr TextLiteral SortText = Loc("IkRigEditor.Chains.Sort", "Sort Chains");
constexpr TextLiteral SortToolTip =
    Loc("IkRigEditor.Chains.SortToolTip", "Sort chain list in hierarchical order. This does not "
                                          "affect the retargeting behavior.");

constexpr float RowHeight = 26.0f;

void WarnList(const Result<void>& done, StringView action) noexcept {
    if (!done) {
        Log::Warning(LogEditorAnimation, "The retarget chains could not {Action} ({Error})", action,
                     ErrorCodeName(done.Error()));
    }
}

} // namespace ik_rig_chain_list

IkRigChainList::IkRigChainList(Allocator& allocator) noexcept
    : ui::Element(allocator), allocator_(allocator), cells_(allocator), searchText_(allocator),
      shown_(allocator) {
}

IkRigChainList::~IkRigChainList() noexcept {
    if (header_) {
        header_->SetOnColumnsChanged({});
    }
}

// ---- 짓기 ----

Result<void> IkRigChainList::Initialize(Args&& args) noexcept {
    if (list_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.state == nullptr || args.edits == nullptr || !args.bones || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    Result<void> ready = BuildHeader();
    return ready ? BuildList() : Move(ready);
}

Result<void> IkRigChainList::BuildHeader() noexcept {
    using namespace ik_rig_chain_list;
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, args_.shaper);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    // IkRigChain…Column의 차례다.
    const ui::HeaderColumnArgs columns[] = {
        {.id = "Name", .label = Text(NameColumnText), .sortable = false, .hideable = false},
        {.id = "StartBone", .label = Text(StartColumnText), .sortable = false, .hideable = false},
        {.id = "EndBone", .label = Text(EndColumnText), .sortable = false, .hideable = false},
        {.id = "Goal", .label = Text(GoalColumnText), .sortable = false, .hideable = false},
        {.id = "Remove", .label = Text(RemoveColumnText), .sortable = false, .hideable = false}};
    Result<void> ready = header.Value()->Initialize(ui::NormalFontSize);
    for (const ui::HeaderColumnArgs& column : columns) {
        if (ready) {
            const auto added = header.Value()->AddColumn(column);
            ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }
    }

    ready = ready ? TryAddChild(header.Value()) : Move(ready);
    if (ready) {
        header_ = Move(header.Value());
        header_->SetOnColumnsChanged(Delegate<void()>::CreateLambda([this]() noexcept {
            ForEachRow([](IkRigChainRow& row) noexcept { row.InvalidateArrangement(); });
        }));
    }

    return ready;
}

Result<void> IkRigChainList::BuildList() noexcept {
    auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_,
                                                 static_cast<ui::TableRowSource&>(*this));
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!list || !menu) {
        return Result<void>::Failure(!list ? list.Error() : menu.Error());
    }

    Result<void> ready = list.Value()->SetRowHeight(ik_rig_chain_list::RowHeight);
    ready = ready ? TryAddChild(list.Value()) : Move(ready);
    ready = ready ? TryAddChild(menu.Value()) : Move(ready);
    if (!ready) {
        return ready;
    }

    menu_ = Move(menu.Value());
    menu_->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &IkRigChainList::MakeContextMenu));
    list_ = Move(list.Value());
    // 스크롤 막대의 칸만큼 머리글 줄의 오른쪽을 비운다.
    list_->SetHeaderRow(header_);
    list_->SetSelectionMode(ui::ListSelectionMode::Multi);
    list_->SetOnSelectionChanged(
        Delegate<void(ui::SelectionCause)>::CreateLambda([this](ui::SelectionCause cause) noexcept {
            if (cause != ui::SelectionCause::Direct) {
                PushSelection();
            }
        }));
    // 이미 고른 것을 다시 누르면 세부 창이 사슬로 돌아온다.
    list_->SetOnItemClicked(
        Delegate<void(uint64)>::CreateLambda([this](uint64) noexcept { PushSelection(); }));
    return ready;
}

void IkRigChainList::Release() noexcept {
    if (args_.state == nullptr) {
        return;
    }

    args_.state = nullptr;
    args_.edits = nullptr;
    args_.onMirror.Unbind();
    cells_.Clear();
    shown_.Clear();
    if (list_) {
        menu_->DisconnectMenu();
        list_->SetOnSelectionChanged({});
        list_->SetOnItemClicked({});
        list_->Refresh();
    }
}

// ---- 맞추기 ----

void IkRigChainList::Update() noexcept {
    if (args_.state == nullptr || !list_) {
        return;
    }

    // 메시가 바뀌어도 rig를 다시 읽은 번호가 는다.
    if (seenRig_ != args_.state->Revision()) {
        seenRig_ = args_.state->Revision();
        // 메시가 없으면 고를 본도 없다(UE).
        list_->SetEnabled(static_cast<bool>(args_.state->Mesh()));
        Sync();
    }

    if (seenSelection_ != args_.state->Selection().Revision()) {
        PullSelection();
    }
}

bool IkRigChainList::Matches(Name name) const noexcept {
    return ReadNameText(*args_.state->Args().packages, name)
        .SourcePattern()
        .Contains(searchText_.View());
}

bool IkRigChainList::Shows(usize chain) const noexcept {
    const IkRigSnapshot& rig = args_.state->Snapshot();
    const Name start = rig.chainStartBones[chain];
    const Name end = rig.chainEndBones[chain];
    const Name goal = rig.chainGoals[chain];
    return (!filter_.hidesSingleBone || start != end) && (!filter_.showsOnlyIk || !goal.IsNone()) &&
           (!filter_.showsOnlyMissingBone || start.IsNone() || end.IsNone()) &&
           (searchText_.IsEmpty() || Matches(rig.chains[chain]) || Matches(start) || Matches(end) ||
            Matches(goal));
}

void IkRigChainList::Sync() noexcept {
    using namespace ik_rig_chain_list;
    if (args_.state == nullptr || !list_) {
        return;
    }

    Array<uint32> next(allocator_);
    for (usize chain = 0; chain < args_.state->Snapshot().chains.Size(); ++chain) {
        if (!Shows(chain)) {
            continue;
        }

        if (auto added = next.TryPushBack(static_cast<uint32>(chain)); !added) {
            WarnList(added, "be listed");
            return;
        }
    }

    shown_ = Move(next);
    list_->RefreshItems();
    ForEachRow([this](IkRigChainRow& row) noexcept {
        // 사라진 사슬의 행은 목록이 다음 배치에 거둔다.
        if (ChainOf(row.Item().key)) {
            WarnList(row.Bind(row.Item()), "be shown");
        }
    });
    cells_.Refresh();
    seenSelection_ = 0;
}

Result<void> IkRigChainList::SetSearchText(StringView text) noexcept {
    String next(allocator_);
    if (auto copied = next.TryAssign(text.TrimAscii()); !copied) {
        return copied;
    }

    searchText_ = Move(next);
    Sync();
    return Result<void>::Success();
}

void IkRigChainList::SetFilter(const IkRigChainFilter& filter) noexcept {
    if (!(filter_ == filter)) {
        filter_ = filter;
        Sync();
    }
}

void IkRigChainList::PushSelection() noexcept {
    if (args_.state == nullptr) {
        return;
    }

    Array<Name> picked(allocator_);
    for (const uint64 key : list_->SelectedKeys()) {
        const Optional<usize> chain = ChainOf(key);
        if (chain && !picked.TryPushBack(args_.state->Snapshot().chains[*chain])) {
            return;
        }
    }

    ik_rig_chain_list::WarnList(args_.state->Selection().SetChains(picked.View()), "be selected");
    seenSelection_ = args_.state->Selection().Revision();
}

void IkRigChainList::PullSelection() noexcept {
    seenSelection_ = args_.state->Selection().Revision();
    const Array<Name>& chains = args_.state->Snapshot().chains;
    for (uint32 index = 0; index < shown_.Size(); ++index) {
        const uint64 key = RootKey(index);
        const bool isWanted = args_.state->Selection().IsChainSelected(chains[shown_[index]]);
        if (list_->IsSelected(key) != isWanted) {
            ik_rig_chain_list::WarnList(list_->SetItemSelection(key, isWanted), "be selected");
        }
    }
}

template <class Fn>
void IkRigChainList::ForEachRow(Fn&& fn) const noexcept {
    for (usize index = 0; list_ && index < list_->RowCount(); ++index) {
        if (auto* const row = ui::ElementCast<IkRigChainRow>(list_->ChildAt(index))) {
            fn(*row);
        }
    }
}

// ---- 편집 ----

bool IkRigChainList::CanEdit() const noexcept {
    return args_.state != nullptr && args_.state->CanEdit();
}

void IkRigChainList::RemoveSelected() noexcept {
    if (!CanEdit() || args_.state->Selection().Chains().IsEmpty()) {
        return;
    }

    // 지우는 동안 고른 것이 바뀌지 않게 복사한다.
    Array<Name> removed(allocator_);
    if (auto copied = removed.TryAppend(args_.state->Selection().Chains()); !copied) {
        ik_rig_chain_list::WarnList(copied, "be removed");
        return;
    }

    (void)args_.edits->RemoveChains(removed.View());
}

bool IkRigChainList::CanSort() const noexcept {
    return CanEdit() && args_.state->Mesh() && args_.state->Snapshot().chains.Size() > 1;
}

void IkRigChainList::SortChains() noexcept {
    if (CanSort()) {
        (void)args_.edits->SortChains(args_.state->Mesh()->Hierarchy());
    }
}

bool IkRigChainList::CanMirror() const noexcept {
    return CanEdit() && args_.state->Mesh() && args_.onMirror.IsBound() &&
           !args_.state->Selection().Chains().IsEmpty();
}

void IkRigChainList::MirrorSelected() noexcept {
    if (CanMirror()) {
        args_.onMirror.Execute(args_.state->Selection().Chains());
    }
}

Text IkRigChainList::BoneProblem(usize chain, BoneField field) const noexcept {
    const SharedPtr<const IkRigMesh>& mesh = args_.state->Mesh();
    const IkRigSnapshot& rig = args_.state->Snapshot();
    const Name start = rig.chainStartBones[chain];
    const Name end = rig.chainEndBones[chain];
    const Name shown = field == BoneField::Start ? start : end;
    if (!mesh || shown.IsNone()) {
        return Text();
    }

    const IkHierarchy& bones = mesh->Hierarchy();
    if (bones.FindBone(shown) < 0) {
        return IkBindIssueText(IkBindIssue::MissingBone);
    }

    const int32 top = bones.FindBone(start);
    const int32 tip = bones.FindBone(end);
    return top >= 0 && tip >= 0 &&
                   !bones.IsAncestorOrSelf(static_cast<uint32>(top), static_cast<uint32>(tip))
               ? IkBindIssueText(IkBindIssue::NotAnAncestor)
               : Text();
}

// ---- 메뉴와 키 ----

Result<SharedPtr<ui::Element>> IkRigChainList::MakeContextMenu() noexcept {
    using namespace ik_rig_chain_list;
    using Made = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *this, args_.shaper, *menu_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), menu_.Get());
    menu.BeginSection(Text(MenuText));
    menu.AddEntry(Text(MirrorText),
                  {.execute = Delegate<void()>::CreateRaw(this, &IkRigChainList::MirrorSelected),
                   .canExecute = Delegate<bool()>::CreateRaw(this, &IkRigChainList::CanMirror),
                   .toolTip = Text(MirrorToolTip)});
    menu.AddSeparator();
    menu.AddEntry(Text(SortText),
                  {.execute = Delegate<void()>::CreateRaw(this, &IkRigChainList::SortChains),
                   .canExecute = Delegate<bool()>::CreateRaw(this, &IkRigChainList::CanSort),
                   .toolTip = Text(SortToolTip)});
    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Made::Failure(panel.Error());
}

void IkRigChainList::SelectRowAt(Vec2 window) noexcept {
    for (usize at = 0; at < list_->RowCount(); ++at) {
        const uint64 key = list_->ItemAtRow(at).key;
        if (!list_->ChildAt(at)->GetGeometry().Contains(window) || list_->IsSelected(key)) {
            continue;
        }

        // 고른 줄 밖을 누르면 그 줄만 고른다. 고른 줄 안이면 여럿이 그대로 남는다.
        list_->ClearSelection();
        ik_rig_chain_list::WarnList(list_->SetItemSelection(key, true), "be selected");
        PushSelection();
        return;
    }
}

ui::PointerReply IkRigChainList::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    const bool isMenuButton =
        event.source == ui::PointerSource::Mouse && event.button == input::MouseButton::Right &&
        (event.type == ui::PointerEventType::Down || event.type == ui::PointerEventType::Up);
    if (!isMenuButton || args_.state == nullptr || !list_ ||
        !list_->GetGeometry().Contains(event.position)) {
        return Element::OnPointerEvent(event);
    }

    ui::AffineTransform2D inverse;
    if (event.type == ui::PointerEventType::Down) {
        SelectRowAt(event.position);
    } else if (GetGeometry().render.TryInverse(inverse)) {
        ik_rig_chain_list::WarnList(menu_->OpenAt(inverse.Apply(event.position), event.userId),
                                    "open their menu");
    }

    return {.handled = true};
}

ui::KeyReply IkRigChainList::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    if (key.input.key == input::Key::Delete && key.input.type == input::InputEventType::KeyDown &&
        args_.state != nullptr && !args_.state->Selection().Chains().IsEmpty()) {
        RemoveSelected();
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

// ---- 행 ----

Optional<usize> IkRigChainList::ChainOf(uint64 key) const noexcept {
    const Optional<uint32> index = FindRootIndex(key);
    return index ? Optional<usize>(shown_[*index]) : Optional<usize>();
}

uint32 IkRigChainList::RootCount() const noexcept {
    return static_cast<uint32>(shown_.Size());
}

uint64 IkRigChainList::RootKey(uint32 index) const noexcept {
    return uint64{shown_[index]} + 1;
}

Optional<uint32> IkRigChainList::FindRootIndex(uint64 key) const noexcept {
    for (uint32 index = 0; index < shown_.Size(); ++index) {
        if (RootKey(index) == key) {
            return index;
        }
    }

    return {};
}

Result<SharedPtr<ui::Element>> IkRigChainList::CreateRow(Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto row = SharedPtr<IkRigChainRow>::TryMake(allocator, allocator, *this);
    if (!row) {
        return Made::Failure(row.Error());
    }

    const Result<void> ready = row.Value()->Initialize();
    return ready ? Made::Success(Move(row.Value())) : Made::Failure(ready.Error());
}

Result<void> IkRigChainList::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    Result<void> bound = static_cast<IkRigChainRow&>(row).Bind(item);
    // 스크롤해 다른 사슬을 받은 행의 이름과 목표를 맞춘다.
    cells_.Refresh();
    return bound;
}

IkRigChainRow* IkRigChainList::FindRow(Name chain) const noexcept {
    IkRigChainRow* found = nullptr;
    ForEachRow([&](IkRigChainRow& row) noexcept {
        if (row.Chain() == chain) {
            found = &row;
        }
    });
    return found;
}

ui::HeaderRow* IkRigChainList::Header() const noexcept {
    return header_.Get();
}

ui::ListView* IkRigChainList::List() const noexcept {
    return list_.Get();
}

// ---- 배치 ----

Vec2 IkRigChainList::ComputeDesiredSize(float) const noexcept {
    // 남는 자리를 채우고 안에서 스크롤한다.
    return {};
}

Result<void> IkRigChainList::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!list_) {
        return Result<void>::Success();
    }

    // 열의 자리는 머리글 줄을 놓은 뒤에 정해지므로 행보다 먼저 놓는다.
    const float top = math::Min(header_->GetDesiredSize().y, geometry.size.y);
    const Vec2 rest{geometry.size.x, geometry.size.y - top};
    Result<void> placed = header_->ArrangeIfNeeded(
        geometry.MakeChild({geometry.size.x, top}, {1, 0, 0, 1, 0, 0}, {}, {}));
    placed = placed ? list_->ArrangeIfNeeded(geometry.MakeChild(rest, {1, 0, 0, 1, 0, top}, {}, {}))
                    : Move(placed);
    return placed ? menu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}))
                  : Move(placed);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
