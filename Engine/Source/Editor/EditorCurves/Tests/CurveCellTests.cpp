#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/CurveCell.h"
#include "../Private/CurveCellRegistration.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <CurveAssets/CurveAssetsModule.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <CurveAssetsTestFixtures/CurveAssetsTestFixtures.module.generated.h>
#include <CurveAssetsTestFixtures/CurveSourceHolder.generated.h>
#include <CurveAssetsTestFixtures/CurveSourceHolder.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/Curves/CurveView.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/TextLabel.h>

// Inspector 행 안의 곡선 화면 시험이다(Docs/Design/RocksStrata 29.8절 ST6d18 CC2): 끌기와 되돌리기,
// 외부 곡선, 여러 대상, 읽기 전용, 벡터와 색, 보는 범위.
namespace curve_cell_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using asset_test::FixedId;
using curve_fixture::CurveSourceHolder;
using editor::CurveCell;
using editor::InspectorView;
using editor_session_test::SessionScene;
using editor_set_test::RepresentativeOf;

namespace {

constexpr uint64 HolderId = 8301;
constexpr uint64 RampId = 8302;
constexpr Vec2 ViewArea{900, 1200};
constexpr float ViewScale = 1.0f;
constexpr usize Middle = 1;
constexpr usize FloatCell = 0;
constexpr usize VectorCell = 1;
constexpr usize ColorCell = 2;
constexpr StringView FloatRow = "CurveSourceHolder/Curves/floatSource";

bool Near(double value, double expected, double tolerance = 1e-3) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

// (0, 0) (0.5, middle) (1, 1)로 채운다.
bool FillKeys(TangentCurve& curve, float middle) noexcept {
    const TangentCurveKey keys[] = {{.time = 0.0f, .value = 0.0f, .interp = CurveInterp::Linear},
                                    {.time = 0.5f, .value = middle, .interp = CurveInterp::Linear},
                                    {.time = 1.0f, .value = 1.0f, .interp = CurveInterp::Linear}};
    return curve.TrySetKeys(keys).IsOk();
}

// 곡선 원천 셋을 가진 에셋 하나를 Inspector로 보는 장면이다. 곡선 에셋(Ramp)도 하나 있다.
// 소멸: 화면 → 편집 기반 → 명령 → 문서 표 → 세션.
struct Scene {
    Scene(const char* projectTag, const char* engineTag) noexcept
        : allocator(env.allocator), assets(env, projectTag, engineTag), documents(allocator),
          commands(allocator, documents), editors(allocator), app(allocator) {
        ready = env.Ready() && RegisterCurveAssetsTypes(env.modules).IsOk() &&
                generated::CurveAssetsTestFixtures::RegisterModuleTypes(env.modules).IsOk() &&
                assets.Prepare(env, nullptr) && assets.Open(env) &&
                Create("/Game/Holder", GeneratedType<CurveSourceHolder>::Id(), HolderId) &&
                Create("/Game/Ramp", GeneratedType<FloatCurveAsset>::Id(), RampId);
        if (!ready) {
            return;
        }

        holder = RepresentativeOf(Packages(), HolderId);
        ramp = RepresentativeOf(Packages(), RampId);
        auto made =
            UniquePtr<editor::AssetEditing>::TryMake(allocator, allocator, Packages(), documents);
        auto madeShaper =
            SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
        ready = made && madeShaper && made.Value()->Start().IsOk() &&
                editor::RegisterDefaultValueEditors(editors).IsOk() &&
                editor::RegisterCurveCells(editors).IsOk();
        if (!ready) {
            return;
        }

        editing = Move(made.Value());
        shaper = madeShaper.Value();
        auto opened = editing->OpenDocument(FixedId(HolderId));
        ready = opened.IsOk();
        document = ready ? opened.Value() : nullptr;
    }

    ~Scene() {
        app.SetRoot({});
        view.Reset();
        editing.Reset();
    }

    EditorPackageSet& Packages() noexcept {
        return assets.session.Packages();
    }

    bool Create(StringView text, TypeId type, uint64 id) noexcept {
        auto path = ParseLogicalPath(allocator, text);
        return path && Packages().Create(path.Value(), type, FixedId(id)).IsOk();
    }

    // 문서를 거치지 않고 객체를 고친다(열기 전의 준비와 다른 문서의 편집).
    template <class T, class Fill>
    bool Edit(ObjectHandle object, const Fill& fill) noexcept {
        auto writable = Packages().Registry().ResolveForWrite<T>(Packages().Access(), object);
        auto value = writable ? writable.Value().Get() : Result<T*>::Failure(writable.Error());
        return value && fill(*value.Value());
    }

    bool SetMiddle(float middle) noexcept {
        return Edit<CurveSourceHolder>(holder, [middle](CurveSourceHolder& value) noexcept {
            return FillKeys(value.floatSource.curve, middle);
        });
    }

    bool SetRamp(float middle) noexcept {
        return Edit<FloatCurveAsset>(ramp, [middle](FloatCurveAsset& value) noexcept {
            return FillKeys(value.MutableChannel(0), middle);
        });
    }

    // Inspector를 연다. objects가 비면 holder 하나다.
    bool Open(Span<const ObjectHandle> objects = {}, bool writes = true,
              bool withAssets = true) noexcept {
        app.SetRoot({});
        auto made = SharedPtr<InspectorView>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper), ui::Platform{});
        if (!made) {
            return false;
        }

        view = made.Value();
        if (withAssets) {
            view->SetAssetContext({.assets = &assets.session});
        }

        if (!view->Initialize({.editors = &editors})) {
            return false;
        }

        targets[0] = holder;
        shown = {.document = document,
                 .commands = writes ? &commands : nullptr,
                 .objects = objects.IsEmpty() ? Span<const ObjectHandle>(targets) : objects};
        if (!view->SetTargets(shown)) {
            return false;
        }

        app.SetRoot(view);
        return Step() && Step();
    }

    // 셸 프레임 하나다. 화면의 타이머도 돈다.
    bool Step() noexcept {
        app.BeginFrame();
        return app.UpdatePaintCache(ui::Geometry::Root(ViewArea, {}), ViewScale).IsOk();
    }

    // 화면 위의 at번째 곡선 칸이다(행 차례).
    CurveCell* Cell(usize at) noexcept {
        usize left = at;
        return Find(view.Get(), left);
    }

    static CurveCell* Find(ui::Element* element, usize& left) noexcept {
        if (element == nullptr) {
            return nullptr;
        }

        if (auto* cell = ui::ElementCast<CurveCell>(element)) {
            return left-- == 0 ? cell : nullptr;
        }

        for (usize child = 0; child < element->ChildCount(); ++child) {
            if (CurveCell* cell = Find(element->ChildAt(child), left)) {
                return cell;
            }
        }

        return nullptr;
    }

    const CurveSourceHolder& Stored(ObjectHandle object) noexcept {
        auto borrowed =
            Packages().Registry().Resolve<CurveSourceHolder>(Packages().Access(), object);
        CHECK(borrowed.IsOk());
        return *borrowed.Value().Get().Value();
    }

    Span<const TangentCurveKey> Keys() noexcept {
        return Stored(holder).floatSource.curve.Keys();
    }

    static Vec2 At(CurveCell& cell, double time, double value) noexcept {
        const ui::CurveView& curves = *cell.View();
        return curves.GetGeometry().render.Apply(curves.Space().ToPixel(time, value));
    }

    bool Send(ui::PointerEventType type, Vec2 at) noexcept {
        ui::PointerEvent event{type, at};
        event.button = input::MouseButton::Left;
        return app.RoutePointer(event).IsOk() && Step();
    }

    bool Press(input::Key key) noexcept {
        return app.RouteKey(0, input::InputEvent::KeyDown(key)).IsOk() &&
               app.RouteKey(0, input::InputEvent::KeyUp(key)).IsOk() && Step();
    }

    editor::CommandHeader Header() noexcept {
        return {.document = document->Id()};
    }

    bool Undo() noexcept {
        return commands.Undo(Header()).IsSuccess() && Step() && Step();
    }

    bool Redo() noexcept {
        return commands.Redo(Header()).IsSuccess() && Step() && Step();
    }

    usize Undos() noexcept {
        return document->History().UndoCount();
    }

    bool SetExternal(ObjectHandle asset) noexcept {
        auto set = view->FindField(FloatRow).Child("asset").SetReference(asset);
        return set && set.Value().IsSuccess() && Step() && Step();
    }

    AssetEnv env;
    Allocator& allocator;
    SessionScene assets;
    editor::EditDocuments documents;
    editor::EditCommands commands;
    editor::InspectorValueEditors editors;
    ui::Application app;
    UniquePtr<editor::AssetEditing> editing;
    SharedPtr<editor::test::GraphViewTestShaper> shaper;
    SharedPtr<InspectorView> view;
    editor::AssetDocument* document = nullptr;
    editor::InspectorTargets shown{};
    ObjectHandle targets[1];
    ObjectHandle holder;
    ObjectHandle ramp;
    bool ready = false;
};

bool ShowsCurves(const CurveCell& cell) noexcept {
    return cell.Notice()->GetVisibility() == ui::Visibility::Collapsed;
}

} // namespace

// 끌기 한 번은 되돌리기 하나다. 초점이 곡선에 있어도 되돌리면 화면이 따라온다.
TEST(EditorCurves_CellDragIsOneUndo) {
    Scene scene("CurveCellDrag", "CurveCellDragEngine");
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
    Scene scene("CurveCellCancel", "CurveCellCancelEngine");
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
    Scene scene("CurveCellRebuild", "CurveCellRebuildEngine");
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
    Scene scene("CurveCellKeep", "CurveCellKeepEngine");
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
    Scene scene("CurveCellEmpty", "CurveCellEmptyEngine");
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
    Scene scene("CurveCellExternal", "CurveCellExternalEngine");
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
    Scene scene("CurveCellMissing", "CurveCellMissingEngine");
    REQUIRE(scene.ready && scene.SetMiddle(0.5f) && scene.Open());
    REQUIRE(scene.SetExternal(scene.ramp));
    REQUIRE(scene.Open({}, true, false));
    CurveCell* cell = scene.Cell(FloatCell);
    REQUIRE(cell != nullptr);
    CHECK(!ShowsCurves(*cell) && cell->SourceAt(0).IsReadOnly());
    CHECK(cell->Notice()->GetText() == StringView("External curve is not available"));
}

// 대상이 둘이면 곡선 대신 글이고, 다시 하나가 되면 곡선이다.
TEST(EditorCurves_CellRefusesManyTargets) {
    Scene scene("CurveCellMany", "CurveCellManyEngine");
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
    Scene scene("CurveCellReadOnly", "CurveCellReadOnlyEngine");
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
    Scene scene("CurveCellChannels", "CurveCellChannelsEngine");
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
    Scene scene("CurveCellSize", "CurveCellSizeEngine");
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
