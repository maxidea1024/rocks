#include "SkeletonTree.h"

#include "../EditorMeshLog.h"
#include "MeshSkeletonTreeSource.h"
#include "SkeletonBlendHeader.h"
#include "SkeletonEditing.h"
#include "SkeletonState.h"
#include "SkeletonTreeRow.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <SkeletonView/SkeletonModel.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace skeleton_tree_file {

namespace {

constexpr TextLiteral RetargetColumnText =
    Loc("SkeletonTree.Column.Retargeting", "Translation Retargeting");
// 채움 열의 폭 비율이다(UE CreateTreeColumns).
constexpr float RetargetColumnWeight = 0.25f;

} // namespace

} // namespace skeleton_tree_file

using namespace skeleton_tree_file;

SkeletonTree::SkeletonTree(Allocator& allocator, Args&& args) noexcept
    : SkeletonTreeView(allocator), allocator_(allocator), args_(Move(args)),
      rename_(PendingRowRename::FindEditor::CreateLambda([this](uint32) noexcept {
          const SkeletonTreeRow* const row = FindRow(State().Model().Find(renaming_));
          return row != nullptr ? row->Editor() : nullptr;
      })),
      blendRename_(PendingRowRename::FindEditor::CreateLambda(
          [this](uint32) noexcept { return blendHeader_->Editor(); })) {
}

SkeletonTree::~SkeletonTree() noexcept {
    Disconnect();
    if (ui::TreeView* const list = List()) {
        list->SetOnItemDoubleClicked({});
        list->SetOnRowDragDetected({});
    }

    if (ui::HeaderRow* const header = Header()) {
        (void)header->SetColumnMenu(SkeletonBlendColumn, {});
    }
}

Result<void> SkeletonTree::Initialize() noexcept {
    if (List() != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args_.state || !args_.options || !args_.editing || !args_.commands || !args_.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto source =
        SharedPtr<MeshSkeletonTreeSource>::TryMake(allocator_, args_.state, args_.options);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    if (auto ready = SkeletonTreeView::Initialize(
            {.source = source.Value(), .shaper = args_.shaper, .platform = args_.platform});
        !ready) {
        return ready;
    }

    List()->SetOnItemDoubleClicked(
        Delegate<void(uint64)>::CreateRaw(this, &SkeletonTree::HandleDoubleClicked));
    List()->SetOnRowDragDetected(ui::ListView::RowDragHandler::CreateLambda(
        [this](uint64 key, const ui::PointerEvent&) noexcept { return BeginDrag(key); }));
    args_.editing->SetOnPicked(Delegate<void()>::CreateRaw(this, &SkeletonTree::HandleEditPicked));
    return Result<void>::Success();
}

void SkeletonTree::Disconnect() noexcept {
    SkeletonTreeView::Disconnect();
    if (List() != nullptr) {
        args_.editing->SetOnPicked({});
        rename_.Cancel();
        blendRename_.Cancel();
        CancelEditing();
        CancelBlendCells();
    }
}

// ---- 열과 행 ----

Result<void> SkeletonTree::AddColumns(ui::HeaderRow& row) noexcept {
    const auto retarget = row.AddColumn({.id = "Retargeting",
                                         .label = Text(RetargetColumnText),
                                         .width = RetargetColumnWeight,
                                         .sortable = false,
                                         .visible = false});
    if (!retarget) {
        return Result<void>::Failure(retarget.Error());
    }

    row.SetCanSelectColumns(true);
    return AddBlendColumn(row);
}

void SkeletonTree::SetRetargetingShown(bool shown) noexcept {
    if (auto set = Header()->SetColumnVisible(SkeletonRetargetColumn, shown); !set) {
        Log::Warning(LogEditorMesh, "The retargeting column could not be shown: {Error}",
                     ErrorCodeName(set.Error()));
    }
}

bool SkeletonTree::IsRetargetingShown() const noexcept {
    return Header() != nullptr && Header()->IsColumnVisible(SkeletonRetargetColumn);
}

Result<SharedPtr<SkeletonTreeRowView>> SkeletonTree::MakeRow(Allocator& allocator) noexcept {
    using RowResult = Result<SharedPtr<SkeletonTreeRowView>>;
    auto row = SharedPtr<SkeletonTreeRow>::TryMake(allocator, allocator, *this);
    return row ? RowResult::Success(Move(row.Value())) : RowResult::Failure(row.Error());
}

SkeletonTreeRow* SkeletonTree::FindRow(uint32 item) const noexcept {
    return ui::ElementCast<SkeletonTreeRow>(SkeletonTreeView::FindRow(item));
}

void SkeletonTree::PrepareRows() noexcept {
    // 고치던 소켓이나 본이 없어졌을 수도 있으므로 먼저 버린다.
    CancelEditing();
    CancelBlendCells();
    DropMissingBlendProfile();
    SyncBlendHeader();
}

} // namespace rocks::editor
