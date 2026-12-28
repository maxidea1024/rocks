#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CurveCellScene.h"

#include <Base/InitializerList.h>
#include <UiFramework/Text/TextLabel.h>

// Inspector 행 안의 곡선 화면 시험이다(Docs/Design/RocksStrata 29.8절 ST6d23 CC2): 끌기와 되돌리기,
// 외부 곡선, 여러 대상, 읽기 전용, 벡터와 색, 보는 범위.
namespace curve_cell_tests_file {

using namespace rocks;
using namespace rocks::curve_cell_test;

namespace {

bool ShowsCurves(const CurveCell& cell) noexcept {
    return cell.Notice()->GetVisibility() == ui::Visibility::Collapsed;
}

} // namespace

// 끌기 한 번은 되돌리기 하나다. 초점이 곡선에 있어도 되돌리면 화면이 따라온다.
TEST(EditorCurves_CellDragIsOneUndo) {
    CurveCellScene scene("CurveCellDrag", "CurveCellDragEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f) && scene.Open());
    CurveCell* cell = scene.Cell(FloatCell);
    REQUIRE(cell != nullptr);
    CHECK(ShowsCurves(*cell) && !cell->SourceAt(0).IsReadOnly());
    CHECK(cell->SourceAt(0).Name().SourcePattern() == StringView("Float Source"));

    const usize before = scene.Undos();
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(*cell, 0.5, 0.5)));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(*cell, 0.6, 0.7)));
    // 끄는 동안에도 에셋에 쓴다.
    CHECK(Near(scene.Keys()[Middle].time, 0.6) && Near(scene.Keys()[Middle].value, 0.7));
    CHECK(scene.document->History().Depth() == 1);
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(*cell, 0.7, 0.2)));
    REQUIRE(scene.Send(ui::PointerEventType::Up, scene.At(*cell, 0.7, 0.2)));
    CHECK(Near(scene.Keys()[Middle].time, 0.7) && Near(scene.Keys()[Middle].value, 0.2));
    CHECK(scene.Undos() == before + 1 && scene.document->History().Depth() == 0);
    CHECK(scene.document->History().NextUndoTitle() == "Move Keys");

    REQUIRE(scene.Undo());
    REQUIRE(scene.Cell(FloatCell) == cell);
    CHECK(scene.Keys()[Middle].time == 0.5f && scene.Keys()[Middle].value == 0.5f);
    CHECK(cell->View()->HitTest(scene.At(*cell, 0.5, 0.5)).IsKey());
    REQUIRE(scene.Redo());
    CHECK(Near(scene.Keys()[Middle].time, 0.7));
    CHECK(cell->View()->HitTest(scene.At(*cell, 0.7, 0.2)).IsKey());
}

// Esc는 처음 값으로 돌리고 되돌리기를 남기지 않는다.
TEST(EditorCurves_CellCancelLeavesNothing) {
    CurveCellScene scene("CurveCellCancel", "CurveCellCancelEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f) && scene.Open());
    CurveCell* cell = scene.Cell(FloatCell);
    REQUIRE(cell != nullptr);
    const usize before = scene.Undos();
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(*cell, 0.5, 0.5)));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(*cell, 0.6, 0.9)));
    CHECK(Near(scene.Keys()[Middle].value, 0.9));
    REQUIRE(scene.Press(input::Key::Escape));
    CHECK(scene.Keys()[Middle].time == 0.5f && scene.Keys()[Middle].value == 0.5f);
    CHECK(scene.Undos() == before && scene.document->History().Depth() == 0);
    CHECK(cell->View()->HitTest(scene.At(*cell, 0.5, 0.5)).IsKey());
}

// 끄는 중에 행을 다시 지으면 그 끌기를 취소한다.
TEST(EditorCurves_CellRebuildCancelsTheDrag) {
    CurveCellScene scene("CurveCellRebuild", "CurveCellRebuildEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f) && scene.Open());
    CurveCell* cell = scene.Cell(FloatCell);
    REQUIRE(cell != nullptr);
    const usize before = scene.Undos();
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(*cell, 0.5, 0.5)));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(*cell, 0.6, 0.9)));
    REQUIRE(scene.view->SetTargets(scene.shown));
    REQUIRE(scene.Step() && scene.Step());
    CHECK(scene.Keys()[Middle].time == 0.5f && scene.Keys()[Middle].value == 0.5f);
    CHECK(scene.Undos() == before && scene.document->History().Depth() == 0);
    CHECK(scene.Cell(FloatCell) != nullptr);
}

// 넣기와 지우기도 에셋에 닿는다. 값을 다시 읽어도 고른 키와 보는 범위가 남는다.
TEST(EditorCurves_CellKeepsSelectionAndRange) {
    CurveCellScene scene("CurveCellKeep", "CurveCellKeepEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f) && scene.Open());
    CurveCell* cell = scene.Cell(FloatCell);
    REQUIRE(cell != nullptr);
    ui::CurveView& curves = *cell->View();
    // 처음에는 키에 맞춘다.
    CHECK(curves.Space().Time().min <= 0.0 && curves.Space().Time().max >= 1.0);
    CHECK(curves.Space().Time().max < 2.0);

    REQUIRE(curves.SetView({-1.0, 3.0}, {-1.0, 2.0}));
    REQUIRE(curves.AddKey(cell->CurveAt(0), 0.25));
    CHECK(scene.Keys().Size() == 4 && Near(scene.Keys()[1].value, 0.25));
    CHECK(curves.Selection().KeyCount() == 1);
    REQUIRE(scene.Step() && scene.Step());
    CHECK(curves.Selection().KeyCount() == 1);
    CHECK(curves.Space().Time().min == -1.0 && curves.Space().Time().max == 3.0);

    REQUIRE(curves.DeleteSelected());
    CHECK(scene.Keys().Size() == 3);
    REQUIRE(scene.Undo());
    CHECK(scene.Keys().Size() == 4);
    CHECK(curves.Space().Time().min == -1.0 && curves.Space().Time().max == 3.0);
}

// 키가 없는 곡선은 UE와 같은 처음 범위다.
TEST(EditorCurves_CellEmptyCurveRange) {
    CurveCellScene scene("CurveCellEmpty", "CurveCellEmptyEngine");
    REQUIRE(scene.ready && scene.Open());
    CurveCell* cell = scene.Cell(FloatCell);
    REQUIRE(cell != nullptr);
    const ui::CurveSpace& space = cell->View()->Space();
    CHECK(space.Time().min == 0.0 && space.Time().max == 5.0);
    CHECK(space.Value().min == 0.0 && space.Value().max == 1.0);
    // 첫 키를 넣어도 화면이 뛰지 않는다.
    REQUIRE(cell->View()->AddKey(cell->CurveAt(0), 2.0));
    REQUIRE(scene.Step() && scene.Step());
    CHECK(scene.Keys().Size() == 1 && scene.Keys()[0].time == 2.0f);
    CHECK(space.Time().min == 0.0 && space.Time().max == 5.0);
}

// 외부 곡선은 흐리고 읽기 전용이다. 에셋이 바뀌면 따라가고, 지우면 인라인 곡선이 돌아온다.
TEST(EditorCurves_CellShowsTheExternalCurve) {
    CurveCellScene scene("CurveCellExternal", "CurveCellExternalEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f) && scene.SetRamp(4.0f) && scene.Open());
    CurveCell* cell = scene.Cell(FloatCell);
    REQUIRE(cell != nullptr);
    const LinearColor bright = cell->SourceAt(0).Color();
    REQUIRE(scene.SetExternal(scene.ramp));
    REQUIRE(scene.Cell(FloatCell) == cell);
    CHECK(ShowsCurves(*cell) && cell->SourceAt(0).IsReadOnly());
    CHECK(cell->SourceAt(0).curve.Keys()[Middle].value == 4.0f);
    CHECK(!(cell->SourceAt(0).Color() == bright));
    // 새 곡선에 다시 맞춘다.
    CHECK(cell->View()->Space().Value().max >= 4.0);

    const usize before = scene.Undos();
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(*cell, 0.5, 4.0)));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(*cell, 0.6, 3.0)));
    REQUIRE(scene.Send(ui::PointerEventType::Up, scene.At(*cell, 0.6, 3.0)));
    CHECK(scene.Undos() == before && scene.Keys()[Middle].value == 0.5f);

    // 다른 문서에서 에셋을 고쳐도 다음 프레임에 보인다.
    REQUIRE(scene.SetRamp(2.0f) && scene.Step());
    CHECK(cell->SourceAt(0).curve.Keys()[Middle].value == 2.0f);
    CHECK(cell->View()->HitTest(scene.At(*cell, 0.5, 2.0)).IsKey());

    REQUIRE(scene.SetExternal({}));
    CHECK(!cell->SourceAt(0).IsReadOnly() && cell->SourceAt(0).Color() == bright);
    CHECK(cell->SourceAt(0).curve.Keys()[Middle].value == 0.5f);
    CHECK(cell->View()->Space().Value().max < 2.0);
}

// 외부 곡선을 읽지 못하면 인라인 곡선으로 대신하지 않고 그렇다고 알린다.
TEST(EditorCurves_CellTellsAMissingAsset) {
    CurveCellScene scene("CurveCellMissing", "CurveCellMissingEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f) && scene.Open());
    REQUIRE(scene.SetExternal(scene.ramp));
    REQUIRE(scene.Open({}, true, false));
    CurveCell* cell = scene.Cell(FloatCell);
    REQUIRE(cell != nullptr);
    CHECK(!ShowsCurves(*cell) && cell->SourceAt(0).IsReadOnly());
    CHECK(cell->Notice()->GetText() == StringView("External curve is not available"));
}

// 보던 외부 곡선을 읽지 못하게 되거나 다시 읽게 되면 행을 다시 읽지 않아도 따라간다.
TEST(EditorCurves_CellFollowsAVanishingAsset) {
    CurveCellScene scene("CurveCellVanish", "CurveCellVanishEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f) && scene.SetRamp(4.0f) && scene.Open());
    REQUIRE(scene.SetExternal(scene.ramp));
    CurveCell* cell = scene.Cell(FloatCell);
    REQUIRE(cell != nullptr && ShowsCurves(*cell));
    scene.view->SetAssetContext({});
    REQUIRE(scene.Step());
    CHECK(!ShowsCurves(*cell));
    CHECK(cell->Notice()->GetText() == StringView("External curve is not available"));
    REQUIRE(scene.Step());
    CHECK(!ShowsCurves(*cell));

    scene.view->SetAssetContext({.assets = &scene.assets.session});
    REQUIRE(scene.Step());
    CHECK(ShowsCurves(*cell) && cell->SourceAt(0).IsReadOnly());
    CHECK(cell->SourceAt(0).curve.Keys()[Middle].value == 4.0f);
}

// 처음부터 읽지 못한 외부 곡선도 읽을 수 있게 되면 보인다.
TEST(EditorCurves_CellShowsAnAssetThatComesBack) {
    CurveCellScene scene("CurveCellReturn", "CurveCellReturnEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f) && scene.SetRamp(4.0f) && scene.Open());
    REQUIRE(scene.SetExternal(scene.ramp));
    REQUIRE(scene.Open({}, true, false));
    CurveCell* cell = scene.Cell(FloatCell);
    REQUIRE(cell != nullptr && !ShowsCurves(*cell));
    scene.view->SetAssetContext({.assets = &scene.assets.session});
    REQUIRE(scene.Step());
    CHECK(ShowsCurves(*cell) && cell->SourceAt(0).curve.Keys()[Middle].value == 4.0f);
}

// 대상이 둘이면 곡선 대신 글이고, 다시 하나가 되면 곡선이다.
TEST(EditorCurves_CellRefusesManyTargets) {
    CurveCellScene scene("CurveCellMany", "CurveCellManyEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f));
    const EditorPackageInfo* info = scene.Packages().Find(FixedId(HolderId));
    REQUIRE(info != nullptr);
    auto second = scene.Packages().Registry().NewObject<CurveSourceHolder>(
        scene.Packages().Access(), GeneratedType<CurveSourceHolder>::Id(), info->package, "Second");
    REQUIRE(second);
    const ObjectHandle both[] = {scene.holder, second.Value().Handle()};
    REQUIRE(scene.Open(both));
    for (const usize at : {FloatCell, VectorCell, ColorCell}) {
        CurveCell* cell = scene.Cell(at);
        REQUIRE(cell != nullptr);
        CHECK(!ShowsCurves(*cell) && cell->SourceAt(0).IsReadOnly());
        CHECK(cell->Notice()->GetText() == StringView("Multiple Curves - unable to modify"));
    }

    REQUIRE(scene.Open());
    REQUIRE(scene.Cell(FloatCell) != nullptr);
    CHECK(ShowsCurves(*scene.Cell(FloatCell)));
}

// 고칠 수 없는 행은 곡선을 보이기만 한다.
TEST(EditorCurves_CellIsReadOnlyWithoutCommands) {
    CurveCellScene scene("CurveCellReadOnly", "CurveCellReadOnlyEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f) && scene.Open({}, false));
    CurveCell* cell = scene.Cell(FloatCell);
    REQUIRE(cell != nullptr);
    CHECK(ShowsCurves(*cell) && cell->SourceAt(0).IsReadOnly());
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(*cell, 0.5, 0.5)));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(*cell, 0.6, 0.9)));
    REQUIRE(scene.Send(ui::PointerEventType::Up, scene.At(*cell, 0.6, 0.9)));
    CHECK(scene.Keys()[Middle].time == 0.5f && scene.Keys()[Middle].value == 0.5f);
}

// 벡터와 색은 성분마다 곡선 하나다. 한 성분을 고치면 그 성분만 바뀐다.
TEST(EditorCurves_CellEditsEachChannel) {
    CurveCellScene scene("CurveCellChannels", "CurveCellChannelsEngine");
    REQUIRE(scene.ready && scene.Open());
    CurveCell* vector = scene.Cell(VectorCell);
    CurveCell* color = scene.Cell(ColorCell);
    REQUIRE(vector != nullptr && color != nullptr);
    CHECK(vector->View()->CurveCount() == 3 && color->View()->CurveCount() == 4);
    CHECK(vector->SourceAt(2).Name().SourcePattern() == StringView("Z"));
    CHECK(color->SourceAt(3).Name().SourcePattern() == StringView("A"));

    REQUIRE(vector->View()->AddKey(vector->CurveAt(1), 1.0));
    REQUIRE(color->View()->AddKey(color->CurveAt(2), 2.0));
    REQUIRE(color->View()->AddKey(color->CurveAt(3), 3.0));
    const CurveSourceHolder& stored = scene.Stored(scene.holder);
    CHECK(stored.vectorSource.curves.x.KeyCount() == 0);
    CHECK(stored.vectorSource.curves.y.KeyCount() == 1);
    CHECK(stored.vectorSource.curves.z.KeyCount() == 0);
    CHECK(stored.colorSource.r.KeyCount() == 0 && stored.colorSource.g.KeyCount() == 0);
    CHECK(stored.colorSource.b.KeyCount() == 1 && stored.colorSource.b.Keys()[0].time == 2.0f);
    CHECK(stored.colorSource.a.KeyCount() == 1 && stored.colorSource.a.Keys()[0].time == 3.0f);
    REQUIRE(scene.Undo());
    CHECK(scene.Stored(scene.holder).colorSource.a.KeyCount() == 0);
    CHECK(color->SourceAt(3).curve.KeyCount() == 0);
    CHECK(scene.Stored(scene.holder).colorSource.b.KeyCount() == 1);
}

// 칸은 열을 채우고 높이는 UE와 같다.
TEST(EditorCurves_CellFillsTheColumn) {
    CurveCellScene scene("CurveCellSize", "CurveCellSizeEngine");
    REQUIRE(scene.ready && scene.Open());
    CurveCell* cell = scene.Cell(FloatCell);
    REQUIRE(cell != nullptr);
    const Vec2 curves = cell->View()->GetGeometry().size;
    CHECK(curves.y == 150.0f);
    CHECK(curves.x == cell->GetGeometry().size.x);
    CHECK(curves.x > 300.0f);
}

} // namespace curve_cell_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
