#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorFramework/Tests/ScriptedAssetDialogs.h"
#include "CurveCellScene.h"

#include <CurveAssets/ColorCurveAsset.generated.h>
#include <CurveAssets/ColorCurveAsset.h>
#include <UiFramework/Controls/Button.h>

// External Curve 행의 두 단추 시험이다(Docs/Design/RocksStrata 29.8절 ST6d23 CC3): 켜짐과 숨김,
// 안으로 옮기기의 되돌리기, 새 에셋 만들기와 처음 경로, 쓰는 경로의 오류, 사라진 칸의 답.
namespace external_curve_cell_tests_file {

using namespace rocks;
using namespace rocks::curve_cell_test;
using editor::test::ScriptedAssetDialogs;

namespace {

constexpr uint64 TintId = 8303;
constexpr usize Blue = 2;

// 칸의 창을 답을 정해 둔 것으로 바꾼다. 실패하면 null이다.
SharedPtr<ScriptedAssetDialogs> Script(CurveCellScene& scene, ExternalCurveCell& cell) noexcept {
    auto made = SharedPtr<ScriptedAssetDialogs>::TryMake(scene.allocator, scene.allocator);
    if (!made) {
        return {};
    }

    cell.SetDialogs(made.Value());
    return made.Value();
}

} // namespace

// 에셋의 곡선을 안에 복사하고 참조를 비우는 것이 되돌리기 하나다. 단추에 초점이 있어도 켜짐이
// 따라온다.
TEST(EditorCurves_ExternalConvertIsOneUndo) {
    CurveCellScene scene("CurveConvert", "CurveConvertEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f) && scene.SetRamp(4.0f) && scene.Open());
    REQUIRE(scene.Expand(FloatRow));
    ExternalCurveCell* row = scene.External(0);
    REQUIRE(row != nullptr);
    CHECK(!row->ConvertButton()->IsEnabled());
    // 셸이 없으면 경로를 물을 수 없다.
    CHECK(!row->CreateButton()->IsEnabled());

    REQUIRE(scene.SetExternal(scene.ramp));
    REQUIRE(scene.External(0) == row);
    CHECK(row->ConvertButton()->IsEnabled());
    const usize before = scene.Undos();
    REQUIRE(scene.Click(*row->ConvertButton()));
    CHECK(scene.ExternalOf(FloatRow).IsNull());
    CHECK(scene.Keys().Size() == 3 && scene.Keys()[Middle].value == 4.0f);
    CHECK(scene.Undos() == before + 1 && scene.document->History().Depth() == 0);
    CHECK(scene.document->History().NextUndoTitle() == "Convert to Internal Curve");
    CHECK(!row->ConvertButton()->IsEnabled());
    CurveCell* cell = scene.Cell(FloatCell);
    REQUIRE(cell != nullptr);
    CHECK(!cell->SourceAt(0).IsReadOnly());
    CHECK(cell->SourceAt(0).curve.Keys()[Middle].value == 4.0f);

    REQUIRE(scene.Undo());
    CHECK(scene.ExternalOf(FloatRow) == scene.ramp);
    CHECK(scene.Keys()[Middle].value == 0.5f);
    CHECK(row->ConvertButton()->IsEnabled());
    REQUIRE(scene.Redo());
    CHECK(scene.ExternalOf(FloatRow).IsNull() && scene.Keys()[Middle].value == 4.0f);
}

// 색 곡선은 네 성분을 모두 옮긴다.
TEST(EditorCurves_ExternalConvertCopiesEachChannel) {
    CurveCellScene scene("CurveConvertColor", "CurveConvertColorEngine");
    REQUIRE(scene.ready &&
            scene.Create("/Game/Tint", GeneratedType<ColorCurveAsset>::Id(), TintId));
    const ObjectHandle tint = RepresentativeOf(scene.Packages(), TintId);
    REQUIRE(scene.Edit<ColorCurveAsset>(tint, [](ColorCurveAsset& asset) noexcept {
        for (usize channel = 0; channel < asset.ChannelCount(); ++channel) {
            if (!FillKeys(asset.MutableChannel(channel), static_cast<float>(channel) + 2.0f)) {
                return false;
            }
        }

        return true;
    }));
    REQUIRE(scene.Open() && scene.Expand(ColorRow));
    ExternalCurveCell* row = scene.External(0);
    REQUIRE(row != nullptr);
    auto set = scene.view->FindField(ColorRow).Child("asset").SetReference(tint);
    REQUIRE(set && set.Value().IsSuccess() && scene.Step() && scene.Step());

    const usize before = scene.Undos();
    REQUIRE(scene.Click(*row->ConvertButton()));
    CHECK(scene.ExternalOf(ColorRow).IsNull() && scene.Undos() == before + 1);
    const ColorCurveSource& source = scene.Stored(scene.holder).colorSource;
    REQUIRE(source.r.KeyCount() == 3 && source.b.KeyCount() == 3 && source.a.KeyCount() == 3);
    CHECK(source.r.Keys()[Middle].value == 2.0f);
    CHECK(source.b.Keys()[Middle].value == static_cast<float>(Blue) + 2.0f);
    CHECK(source.a.Keys()[Middle].value == 5.0f);
    REQUIRE(scene.Undo());
    CHECK(scene.ExternalOf(ColorRow) == tint && source.r.KeyCount() == 0);
}

// 고른 경로에 곡선을 담은 에셋을 만들고 참조로 넣는다. 안의 곡선은 그대로다.
TEST(EditorCurves_ExternalCreateAssignsTheAsset) {
    CurveCellScene scene("CurveCreate", "CurveCreateEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.75f) && scene.Open() && scene.Expand(FloatRow));
    ExternalCurveCell* row = scene.External(0);
    REQUIRE(row != nullptr);
    const SharedPtr<ScriptedAssetDialogs> dialogs = Script(scene, *row);
    REQUIRE(dialogs);
    CHECK(row->CreateButton()->IsEnabled());
    CHECK(row->CreateButton()->GetVisibility() == ui::Visibility::Visible);

    REQUIRE(scene.Click(*row->CreateButton()));
    CHECK(dialogs->asked == 1 && dialogs->mode == editor::PathPickerMode::AssetName);
    CHECK(dialogs->title.View() == "Choose Location for External Curve Asset");
    CHECK(dialogs->folder.View() == "/Game");
    CHECK(dialogs->name.View() == "Holder_ExternalCurve");
    // 묻기만 했다.
    CHECK(scene.assets.Entry("/Game/HolderCurve") == nullptr);

    const usize before = scene.Undos();
    dialogs->Confirm("/Game/HolderCurve");
    REQUIRE(scene.Step() && scene.Step());
    CHECK(dialogs->errors == 0);
    const AssetIndexEntry* entry = scene.assets.Entry("/Game/HolderCurve");
    REQUIRE(entry != nullptr);
    CHECK(entry->type == GeneratedType<FloatCurveAsset>::Id());
    const ObjectHandle asset = scene.ExternalOf(FloatRow);
    REQUIRE(!asset.IsNull());
    auto made =
        scene.Packages().Registry().Resolve<FloatCurveAsset>(scene.Packages().Access(), asset);
    REQUIRE(made);
    CHECK(made.Value().Get().Value()->curve.Keys()[Middle].value == 0.75f);
    CHECK(scene.Keys()[Middle].value == 0.75f && scene.Undos() == before + 1);
    CHECK(!row->CreateButton()->IsEnabled() && row->ConvertButton()->IsEnabled());
    CHECK(scene.Cell(FloatCell)->SourceAt(0).IsReadOnly());

    REQUIRE(scene.Undo());
    CHECK(scene.ExternalOf(FloatRow).IsNull());
    CHECK(row->CreateButton()->IsEnabled());
    // 되돌려도 에셋은 남는다. 다음 이름은 그것을 피한다.
    CHECK(scene.assets.Entry("/Game/HolderCurve") != nullptr);
}

// 이미 쓰는 경로면 만들지 않고 알린다. 다른 이름을 붙이지 않는다.
TEST(EditorCurves_ExternalCreateRefusesATakenPath) {
    CurveCellScene scene("CurveCreateTaken", "CurveCreateTakenEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f) && scene.Open() && scene.Expand(FloatRow));
    ExternalCurveCell* row = scene.External(0);
    REQUIRE(row != nullptr);
    const SharedPtr<ScriptedAssetDialogs> dialogs = Script(scene, *row);
    REQUIRE(dialogs && scene.Click(*row->CreateButton()));
    const usize before = scene.Undos();
    dialogs->Confirm("/Game/Ramp");
    REQUIRE(scene.Step());
    CHECK(dialogs->errors == 1);
    CHECK(dialogs->error.View() == "The path ''{Path}'' is already in use.");
    CHECK(scene.ExternalOf(FloatRow).IsNull() && scene.Undos() == before);
    CHECK(scene.assets.Entry("/Game/Ramp1") == nullptr);

    // 창을 열지 못한 것도 알린다.
    dialogs->askError = ErrorCode::NotReady;
    REQUIRE(scene.Click(*row->CreateButton()));
    CHECK(dialogs->errors == 2);
}

// 에셋 안의 다른 객체는 형식 이름으로 시작한다.
TEST(EditorCurves_ExternalPathOfAnInnerObject) {
    CurveCellScene scene("CurveCreateInner", "CurveCreateInnerEngine");
    REQUIRE(scene.ready);
    const EditorPackageInfo* info = scene.Packages().Find(FixedId(HolderId));
    REQUIRE(info != nullptr);
    auto inner = scene.Packages().Registry().NewObject<CurveSourceHolder>(
        scene.Packages().Access(), GeneratedType<CurveSourceHolder>::Id(), info->package, "Inner");
    REQUIRE(inner);
    const ObjectHandle objects[] = {inner.Value().Handle()};
    REQUIRE(scene.Open(objects));
    String folder(scene.allocator);
    String name(scene.allocator);
    const editor::FieldHandle row = scene.view->FindField(FloatRow).Child("asset");
    CHECK(row.Parent().Key() == scene.view->FindField(FloatRow).Key());
    CHECK(!row.Parent().Parent().IsValid());
    REQUIRE(row.SuggestAssetPath("_ExternalCurve", folder, name));
    CHECK(folder.View() == "/Game" && name.View() == "CurveSourceHolder_ExternalCurve");
}

// 대상이 둘이면 만들기 단추가 숨고 옮기기도 꺼진다. 고칠 수 없는 행은 둘 다 꺼진다.
TEST(EditorCurves_ExternalButtonsNeedOneEditableTarget) {
    CurveCellScene scene("CurveExternalMany", "CurveExternalManyEngine");
    REQUIRE(scene.ready && scene.SetRamp(4.0f) && scene.Open());
    REQUIRE(scene.SetExternal(scene.ramp));
    REQUIRE(scene.Open({}, false) && scene.Expand(FloatRow));
    ExternalCurveCell* row = scene.External(0);
    REQUIRE(row != nullptr);
    REQUIRE(Script(scene, *row));
    CHECK(!row->ConvertButton()->IsEnabled() && !row->CreateButton()->IsEnabled());
    CHECK(row->CreateButton()->GetVisibility() == ui::Visibility::Visible);

    const EditorPackageInfo* info = scene.Packages().Find(FixedId(HolderId));
    REQUIRE(info != nullptr);
    auto second = scene.Packages().Registry().NewObject<CurveSourceHolder>(
        scene.Packages().Access(), GeneratedType<CurveSourceHolder>::Id(), info->package, "Second");
    REQUIRE(second);
    const ObjectHandle both[] = {scene.holder, second.Value().Handle()};
    REQUIRE(scene.Open(both) && scene.Expand(FloatRow));
    row = scene.External(0);
    REQUIRE(row != nullptr);
    CHECK(scene.view->FindField(FloatRow).TargetCount() == 2);
    CHECK(!row->ConvertButton()->IsEnabled());
    CHECK(row->CreateButton()->GetVisibility() == ui::Visibility::Collapsed);
}

// 경로를 묻는 동안 칸이 사라지면 그 답은 아무것도 만들지 않는다.
TEST(EditorCurves_ExternalAnswerAfterTheRowIsGone) {
    CurveCellScene scene("CurveCreateLate", "CurveCreateLateEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f) && scene.Open() && scene.Expand(FloatRow));
    ExternalCurveCell* row = scene.External(0);
    REQUIRE(row != nullptr);
    const SharedPtr<ScriptedAssetDialogs> dialogs = Script(scene, *row);
    REQUIRE(dialogs && scene.Click(*row->CreateButton()));
    CHECK(dialogs->asked == 1);
    REQUIRE(scene.Open());
    dialogs->Confirm("/Game/Late");
    CHECK(scene.assets.Entry("/Game/Late") == nullptr);
    CHECK(scene.ExternalOf(FloatRow).IsNull());
}

} // namespace external_curve_cell_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
