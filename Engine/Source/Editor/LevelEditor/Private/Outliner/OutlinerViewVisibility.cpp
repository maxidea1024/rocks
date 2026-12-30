#include "OutlinerView.h"

#include "OutlinerRow.h"
#include "OutlinerViewWarnings.h"
#include "OutlinerVisibilityCell.h"

#include <Core/Math/MathUtility.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <UiFramework/Lists/TreeView.h>

// Outliner 본체의 보이기 눈 부분이다(Docs/Design/RocksStrata 44.4.2절 4 — UE SVisibilityWidget·
// FVisibilityDragDropOp): 누른 항목(고른 행이면 고른 항목 모두)과 그 자손의 임시 숨김을 뒤집고,
// 누른 채 지나가는 행에 같은 값을 칠하며, 숨김이 바뀌면 눈 칸과 보임 정렬을 다시 맞춘다.
namespace rocks::editor {

namespace {

// 끌어 칠하기 기록 제목이다(UE SVisibilityWidget::HandleClick).
constexpr StringView VisibilityTitle = "Set Item Visibility";
// 앞 자리와 지금 자리 사이를 살피는 간격이다(행 높이의 절반 — 빠르게 끌어도 행을 건너뛰지 않는다).
constexpr float VisibilityPaintStep = OutlinerRowHeight * 0.5f;

} // namespace

bool OutlinerView::IsRowVisible(uint64 key) const noexcept {
    if (key == OutlinerWorldItemKey) {
        return model_.IsWorldVisible();
    }

    const uint32 index = model_.FindByKey(key);
    return index == OutlinerNoItem || !model_.Item(index).hidden;
}

bool OutlinerView::HasRowEye(uint64 key) const noexcept {
    // 게임 World에는 편집기 숨김이 없다(54.4절).
    const uint32 index = model_.FindByKey(key);
    // 레벨 스크립트는 보일 것이 없다(LevelScript 11.10절).
    return !ShowsTryout() && !model_.IsLevelScript(index) &&
           (!model_.IsFolder(index) || model_.Item(index).containsActors);
}

Result<void> OutlinerView::AppendRowActors(uint64 key, Array<ObjectHandle>& out) const noexcept {
    if (key != OutlinerWorldItemKey) {
        return model_.AppendSubtree(model_.FindByKey(key), out);
    }

    for (uint32 i = 0; i < model_.RootCount(); ++i) {
        if (auto appended = model_.AppendSubtree(model_.RootAt(i), out); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

bool OutlinerView::BeginVisibilityPaint(uint64 key, Vec2 window) noexcept {
    EndVisibilityPaint();
    const OutlinerEditTarget target = Target();
    if (!tree_ || !target.AllowsStructure()) {
        return false;
    }

    // 누른 행이 고른 것이면 고른 항목 모두, 아니면 그 항목이다. 이미 그 값인 항목은 건너뛴다(UE
    // HandleClick — 그 자손도 그대로다).
    const bool visible = !IsRowVisible(key);
    Array<ObjectHandle> actors(allocator_);
    Result<void> collected = Result<void>::Success();
    if (tree_->IsSelected(key)) {
        for (const uint64 selected : tree_->SelectedKeys()) {
            if (collected && IsRowVisible(selected) != visible) {
                collected = AppendRowActors(selected, actors);
            }
        }
    } else {
        collected = AppendRowActors(key, actors);
    }

    if (!collected) {
        WarnOutlinerFailure(collected, "list the actors to show or hide");
        return false;
    }

    // 빈 레벨의 World 줄이다.
    if (actors.IsEmpty()) {
        return false;
    }

    const OutlinerRow* row = RowFor(key);
    const auto cell = row != nullptr ? row->VisibilityCell()->GetGeometry().WindowBounds()
                                     : Result<Box2<float>>::Failure(ErrorCode::NotFound);
    if (!cell) {
        WarnOutlinerFailure(Result<void>::Failure(cell.Error()), "find the pressed eye cell");
        return false;
    }

    CommandHeader header;
    header.document = target.document->Id();
    const CommandResult begun = target.commands->BeginTransaction(header, VisibilityTitle);
    if (!begun.IsSuccess()) {
        WarnOutlinerCommand(begun, "show or hide the actors");
        return false;
    }

    paint_ = OutlinerVisibilityPaint{.document = header.document,
                                     .transaction = begun.transactionId,
                                     .visible = visible,
                                     .left = cell.Value().min.x,
                                     .right = cell.Value().max.x,
                                     .last = window};
    ApplyVisibilityPaint(actors.View());
    return true;
}

void OutlinerView::PaintVisibility(Vec2 window) noexcept {
    if (!paint_ || !tree_) {
        return;
    }

    const auto area = tree_->GetGeometry().WindowBounds();
    if (!area) {
        return;
    }

    const float top = area.Value().min.y;
    const float bottom = area.Value().max.y;
    Vec2 from = paint_->last;
    Vec2 to = window;
    paint_->last = window;
    // 트리 높이 밖의 몫은 잘라 내고 남은 선을 행 높이의 절반씩 살핀다(아무리 빨라도 행을 건너뛰지
    // 않는다).
    if (math::Max(from.y, to.y) < top || math::Min(from.y, to.y) > bottom) {
        return;
    }

    const Vec2 whole = to - from;
    if (whole.y != 0.0f) {
        const auto clip = [&from, &whole, top, bottom](Vec2 point) noexcept {
            const float y = math::Clamp(point.y, top, bottom);
            return Vec2(from.x + whole.x * ((y - from.y) / whole.y), y);
        };
        const Vec2 start = clip(from);
        to = clip(to);
        from = start;
    }

    const Vec2 delta = to - from;
    const auto steps =
        static_cast<uint32>(math::Max(math::Ceil(math::Abs(delta.y) / VisibilityPaintStep), 1.0f));
    uint64 previous = OutlinerNoItem;
    for (uint32 step = 1; step <= steps; ++step) {
        const Vec2 point = from + delta * (static_cast<float>(step) / static_cast<float>(steps));
        const bool inColumn = point.x >= paint_->left && point.x < paint_->right;
        const uint64 key = inColumn ? RowKeyAt(point) : OutlinerNoItem;
        // World 줄은 지나가며 칠하지 않는다(위로 조금 더 끌면 레벨 전체가 숨는다).
        if (key == previous || key == OutlinerNoItem || key == OutlinerWorldItemKey) {
            continue;
        }

        previous = key;
        // 눈이 없는 줄(빈 폴더, 레벨 스크립트)에는 숨길 것이 없다.
        if (!HasRowEye(key) || IsRowVisible(key) == paint_->visible) {
            continue;
        }

        Array<ObjectHandle> actors(allocator_);
        if (auto collected = AppendRowActors(key, actors); !collected) {
            WarnOutlinerFailure(collected, "list the actors to show or hide");
            return;
        }

        ApplyVisibilityPaint(actors.View());
    }
}

void OutlinerView::ApplyVisibilityPaint(Span<const ObjectHandle> actors) noexcept {
    const OutlinerEditTarget target = Target();
    if (!target.IsValid()) {
        return;
    }

    CommandHeader header;
    header.document = paint_->document;
    header.transactionId = paint_->transaction;
    WarnOutlinerCommand(target.structure->SetActorsHidden(header, actors, !paint_->visible),
                        paint_->visible ? "show the actors" : "hide the actors");
}

void OutlinerView::EndVisibilityPaint() noexcept {
    if (!paint_) {
        return;
    }

    const OutlinerVisibilityPaint paint = *paint_;
    paint_.Reset();
    // 레벨이 바뀌었으면 그 문서의 기록은 문서와 함께 사라졌다.
    const OutlinerEditTarget target = Target();
    if (target.IsValid() && target.document->Id() == paint.document) {
        CommandHeader header;
        header.document = paint.document;
        header.transactionId = paint.transaction;
        WarnOutlinerCommand(target.commands->EndTransaction(header),
                            "finish showing or hiding the actors");
    }

    if (visibilitySortPending_) {
        ResortByVisibility();
    }
}

void OutlinerView::OnVisibilityChanged(const EditDocument&) noexcept {
    World* world = worldSource_.GetWorld();
    // 다시 만들기가 밀려 있으면 그때 함께 읽는다.
    if (rebuildPending_ || !tree_ || world == nullptr || !model_.RefreshVisibility(*world)) {
        return;
    }

    for (usize i = 0; i < tree_->ChildCount(); ++i) {
        if (auto* row = ui::ElementCast<OutlinerRow>(tree_->ChildAt(i))) {
            row->VisibilityCell()->InvalidatePaint();
        }
    }

    if (model_.SortColumn() != OutlinerSortColumn::Visibility) {
        return;
    }

    // 칠하는 동안에는 행이 포인터 아래에서 움직이지 않게 놓을 때 한 번 정렬한다.
    if (paint_) {
        visibilitySortPending_ = true;
    } else {
        ResortByVisibility();
    }
}

void OutlinerView::ResortByVisibility() noexcept {
    visibilitySortPending_ = false;
    if (!tree_ || model_.SortColumn() != OutlinerSortColumn::Visibility) {
        return;
    }

    WarnOutlinerFailure(model_.SetSort(OutlinerSortColumn::Visibility, model_.IsAscending()),
                        "sort the actors");
    tree_->Refresh();
}

} // namespace rocks::editor
