#include "OutlinerView.h"

#include "OutlinerRow.h"
#include "OutlinerViewWarnings.h"
#include "OutlinerVisibilityCell.h"

#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/TreeView.h>
#include <World/World.h>

// Outliner 보이기 눈 self-test다(Docs/Design/RocksStrata 44.4.2절 4 — self-test 프로젝트의 레벨
// 흐름 안): 실제 누름으로 부모의 눈을 끄면 자식도 숨고(기록 하나·revision 그대로·선택 그대로),
// 자식에서 부모를 지나 World 줄까지 끌면 둘만 한 기록으로 숨으며, World 줄의 눈은 모든 Actor를
// 바꾸고, 머리를 누르면 보임으로 정렬한다.
namespace rocks::editor {

namespace {

// 캡처 파일 이름이다(직접 화면 확인): 부모·자식이 숨은 모양, 보임으로 정렬한 머리다.
constexpr StringView VisibilitySelfTestHiddenCapture = "OutlinerVisibilityHidden.ppm";
constexpr StringView VisibilitySelfTestSortCapture = "OutlinerVisibilitySort.ppm";
// 눈 열(폭 24) 밖의 가로 거리다.
constexpr float VisibilitySelfTestOutsideOffset = 60.0f;

} // namespace

bool OutlinerView::CheckVisibility(ObjectHandle parent, ObjectHandle child,
                                   const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogLevelEditor, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };
    WorldDocument* document = session_.Document();
    World* world = session_.GetWorld();
    const uint32 parentIndex = model_.FindByActor(parent);
    const uint32 childIndex = model_.FindByActor(child);
    if (!expect(document != nullptr && world != nullptr && parentIndex != OutlinerNoItem &&
                    childIndex != OutlinerNoItem,
                "the self-test actors are listed before the visibility checks")) {
        return false;
    }

    ui::Application* application = ui::Application::Find(*this);
    if (application == nullptr || !context.capture.IsBound()) {
        Log::Info(LogLevelEditor,
                  "Shell self-test skipped the Outliner eye checks: no application or capture");
        return true;
    }

    const uint64 parentKey = model_.Item(parentIndex).key;
    const uint64 childKey = model_.Item(childIndex).key;
    WarnOutlinerFailure(tree_->SetExpanded(parentKey, true), "expand the self-test parent");
    const ObjectHandle only[] = {child};
    WarnOutlinerCommand(OutlinerActions::Select(Target(), only), "select the self-test child");

    // 캡처가 셸 프레임을 그려 행이 배치된다.
    const auto hidden = [world](ObjectHandle actor) noexcept {
        return world->IsActorTemporarilyHiddenInEditor(actor);
    };
    const auto eye = [this](uint64 key) noexcept {
        const OutlinerRow* row = RowFor(key);
        const auto bounds = row != nullptr ? row->VisibilityCell()->GetGeometry().WindowBounds()
                                           : Result<Box2<float>>::Failure(ErrorCode::NotFound);
        return bounds ? Optional<Vec2>(bounds.Value().Center()) : Optional<Vec2>();
    };
    const auto route = [application](ui::PointerEventType type, Vec2 at) noexcept {
        return application->RoutePointer({.type = type, .position = at}).IsOk();
    };
    expect(context.capture.Execute(VisibilitySelfTestHiddenCapture),
           "the Outliner rows are laid out before the eye checks");
    const Optional<Vec2> worldEye = eye(OutlinerWorldItemKey);
    const Optional<Vec2> parentEye = eye(parentKey);
    const Optional<Vec2> childEye = eye(childKey);
    if (!expect(worldEye && parentEye && childEye, "every Outliner row has an eye cell")) {
        return false;
    }

    const usize undoBefore = document->History().UndoCount();
    const uint64 revision = document->Revision();
    const bool dirty = session_.IsDirty();
    const auto selectionKept = [document, child]() noexcept {
        return document->Selection().Count() == 1 && document->Selection().Contains(child);
    };

    // 고르지 않은 부모의 눈: 그 항목과 자식이 숨고 선택은 그대로다.
    expect(route(ui::PointerEventType::Down, *parentEye) &&
               route(ui::PointerEventType::Up, *parentEye),
           "the parent eye takes a click");
    expect(hidden(parent) && hidden(child) && !IsRowVisible(parentKey) && !IsRowVisible(childKey) &&
               !IsRowVisible(OutlinerWorldItemKey),
           "clicking the parent eye hides the parent and its attached child");
    expect(selectionKept() && document->Revision() == revision && session_.IsDirty() == dirty &&
               document->History().UndoCount() == undoBefore + 1 && !paint_,
           "hiding keeps the selection, adds one undo step and does not dirty the level");
    expect(context.capture.Execute(VisibilitySelfTestHiddenCapture),
           "the hidden Outliner rows are captured");
    Step(true);
    expect(!hidden(parent) && !hidden(child) && IsRowVisible(parentKey),
           "undo shows the hidden actors again");

    // 자식 눈에서 눌러 부모를 지나 World 줄까지 끈다: 지나간 두 행이 한 기록으로 숨는다.
    expect(route(ui::PointerEventType::Down, *childEye) && hidden(child) && !hidden(parent),
           "pressing the child eye hides only the child");
    expect(route(ui::PointerEventType::Move, *worldEye) && hidden(parent),
           "dragging over the parent eye hides the parent");
    expect(route(ui::PointerEventType::Up, *worldEye) && !paint_ &&
               document->History().UndoCount() == undoBefore + 1,
           "releasing the drag closes one undo step");
    Step(true);
    expect(!hidden(parent) && !hidden(child), "undo shows every painted actor");

    // 눈 열을 벗어나면 칠하지 않는다(UE OnDragEnter — 눈 칸에 들어올 때만).
    const Vec2 label(parentEye->x + VisibilitySelfTestOutsideOffset, parentEye->y);
    expect(route(ui::PointerEventType::Down, *childEye) &&
               route(ui::PointerEventType::Move,
                     Vec2(childEye->x + VisibilitySelfTestOutsideOffset, childEye->y)) &&
               route(ui::PointerEventType::Move, label) && hidden(child) && !hidden(parent) &&
               route(ui::PointerEventType::Up, label),
           "dragging outside the eye column paints no row");
    Step(true);

    // 고른 행의 눈은 고른 항목 모두를 바꾼다.
    const ObjectHandle both[] = {parent, child};
    WarnOutlinerCommand(OutlinerActions::Select(Target(), both), "select both self-test actors");
    expect(route(ui::PointerEventType::Down, *childEye) &&
               route(ui::PointerEventType::Up, *childEye) && hidden(parent) && hidden(child),
           "clicking the eye of a selected row hides the whole selection");
    Step(true);
    WarnOutlinerCommand(OutlinerActions::Select(Target(), only), "select the self-test child");
    expect(!hidden(parent) && !hidden(child), "undo shows the whole selection again");

    // World 줄의 눈은 레벨의 모든 Actor를 숨기고, 다시 누르면 모두 보인다.
    expect(route(ui::PointerEventType::Down, *worldEye) &&
               route(ui::PointerEventType::Up, *worldEye) && hidden(parent) && hidden(child),
           "the World eye hides every actor");
    expect(route(ui::PointerEventType::Down, *worldEye) &&
               route(ui::PointerEventType::Up, *worldEye) && !hidden(parent) && !hidden(child),
           "the World eye shows every actor again");

    // 머리 누름과 같은 정렬 요청이다. 끝나면 기본 정렬로 되돌린다.
    header_->RequestSort(OutlinerVisibilityColumn);
    expect(model_.SortColumn() == OutlinerSortColumn::Visibility && model_.IsAscending() &&
               header_->GetSortMode(OutlinerVisibilityColumn) == ui::ColumnSortMode::Ascending &&
               header_->GetSortMode(OutlinerLabelColumn) == ui::ColumnSortMode::None,
           "the eye header sorts hidden actors first");
    expect(context.capture.Execute(VisibilitySelfTestSortCapture),
           "the visibility sort header is captured");
    ApplySort(OutlinerLabelColumn, ui::ColumnSortMode::Ascending);
    expect(selectionKept(), "the visibility checks keep the level selection");
    return passed;
}

} // namespace rocks::editor
