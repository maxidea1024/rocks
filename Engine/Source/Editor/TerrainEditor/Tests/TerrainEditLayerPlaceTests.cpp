// 도구가 쓰는 edit layer를 찾거나 만들고 자리를 고르는 것의 시험이다(Docs/Design/Terrain 8.11.4절 —
// 에디터 데이터 빌드): 있는 이름, 다른 종류, 만들 수 없을 때, 설정 끔, 창에서 옮기기, 그대로 닫기,
// 창이 열린 동안 모드가 끝나거나 layer가 사라짐, 창의 목록과 끌기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../../Developer/ToolElements/Tests/DialogTestBench.h"

#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/EditLayers/TerrainSplineLayer.generated.h>
#include <Terrain/EditLayers/TerrainStandardLayer.generated.h>
#include <Terrain/TerrainSettings.generated.h>
#include <Terrain/TerrainSettings.h>
#include <TestSupport/Test.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiCore/DragEvent.h>
#include <UiCore/DragOverReply.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/TextLabel.h>

#include "../Private/EditLayers/TerrainEditLayerEditing.h"
#include "../Private/EditLayers/TerrainEditLayerEntry.h"
#include "../Private/EditLayers/TerrainEditLayerList.h"
#include "../Private/Panel/EditLayers/TerrainEditLayerDragOperation.h"
#include "../Private/Panel/EditLayers/TerrainEditLayerPlaceDialog.h"
#include "../Private/Panel/EditLayers/TerrainEditLayerPlaceList.h"
#include "../Private/Panel/EditLayers/TerrainEditLayerPlaceRow.h"
#include "TerrainLayerRowsTestSupport.h"

namespace rocks::test::terrain_editor::edit_layer_place_tests_file {

using namespace layer_rows_support;

namespace {

constexpr ContextId PlaceSettingsContext{0x504c414345534554ull, 1};
constexpr StringView PlaceName = "Splines";

RegistryOptions PlaceRegistryOptions(NamePool& names) noexcept {
    RegistryOptions options;
    options.names = &names;
    return options;
}

// 새 layer의 자리를 묻지 않는 프로젝트 설정이다. 편집 모드보다 먼저 만들어 나중에 부순다.
struct PlaceSettings {
    explicit PlaceSettings(AssetEnv& env) noexcept
        : objects(env.allocator, env.types, PlaceSettingsContext, PlaceRegistryOptions(env.names)) {
    }

    ~PlaceSettings() {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }

    // 지형 타입을 등록한 뒤에 부른다.
    bool Make(Allocator& allocator) noexcept {
        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        if (!made) {
            return false;
        }

        config = Move(made.Value());
        return config->Initialize() && config->RegisterSettings<TerrainSettings>() &&
               config->AddAssignment(config::ConfigLayer::Project, "test",
                                     "Engine.Terrain.showDialogForAutomaticLayerCreation",
                                     "false") &&
               config->Sync();
    }

    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> config;
};

// 도구가 하듯 layer를 찾거나 만들고 답을 적는 장면이다.
struct PlaceScene : LayersScene {
    using LayersScene::LayersScene;

    void Find(StringView name, TypeId kind) noexcept {
        Mode()->FindOrCreateEditLayer(
            Layer(name), kind, *view,
            TerrainEditMode::EditLayerCallback::CreateLambda([this](const Guid& layer) noexcept {
                ++answers;
                answer = layer;
            }));
    }

    void FindSplines() noexcept {
        Find(PlaceName, ObjectTypeIdOf<TerrainSplineLayer>());
    }

    // 물은 창이 target을 고르고 닫혔다.
    void Answer(const Guid& target) noexcept {
        const Delegate<void(const Guid&)> placed = Move(editLayerQuestion.placed);
        placed.ExecuteIfBound(target);
    }

    // layer가 위에서 몇째인지다. 없으면 비어 있다.
    Optional<usize> IndexOf(const Guid& layer) noexcept {
        TerrainEditLayerList list(*tools.target);
        CHECK(list.Refresh(Mode()->LayerTargetType()));
        for (usize index = 0; index < list.Entries().Size(); ++index) {
            if (list.Entries()[index].layer == layer) {
                return index;
            }
        }

        return {};
    }

    int32 answers = 0;
    Guid answer{};
};

// layer 셋의 자리를 고르는 창을 연 장면이다. 새 layer는 맨 위의 "New"다.
struct PlaceBench {
    static constexpr usize Count = 3;
    static constexpr usize MaxCount = 12;

    // 열린 창은 닫힐 때까지 자신을 잡는다.
    ~PlaceBench() {
        if (dialog && dialog->Dialog() != nullptr && dialog->Dialog()->IsOpen()) {
            CHECK(dialog->Dialog()->Close());
        }
    }

    bool Open(usize layerCount = Count) noexcept {
        count = layerCount;
        if (!bench.Make()) {
            return false;
        }

        Allocator& allocator = bench.owner.allocator;
        const StringView names[Count] = {"New", "Detail", "Base"};
        for (usize index = 0; index < count; ++index) {
            entries[index].layer = Id(index);
            if (!entries[index].nameText.TryAssign(index < Count ? names[index] : "More")) {
                return false;
            }
        }

        auto made = SharedPtr<TerrainEditLayerPlaceDialog>::TryMake(allocator, allocator,
                                                                    bench.owner.shaper);
        if (!made) {
            return false;
        }

        dialog = made.Value();
        return TryOpen(Id(0)).IsOk() && bench.DialogFrame();
    }

    Result<void> TryOpen(const Guid& layer) noexcept {
        return dialog->Open(*bench.opener, Span<const TerrainEditLayerEntry>(entries, count), layer,
                            TerrainEditLayerPlaceDialog::PlacedCallback::CreateLambda(
                                [this](const Guid& chosen) noexcept {
                                    ++placed;
                                    target = chosen;
                                }));
    }

    static Guid Id(usize index) noexcept {
        return Guid{0x504c414345ull, index + 1};
    }

    TerrainEditLayerPlaceRow& Row(usize index) noexcept {
        return *dialog->List()->Rows()[index];
    }

    // 보이는 이름이 위부터 names인지다.
    bool Shows(const StringView (&names)[Count]) noexcept {
        for (usize index = 0; index < Count; ++index) {
            if (!(Row(index).Label()->GetText() == names[index])) {
                return false;
            }
        }

        return true;
    }

    // from 줄을 끌어 to 줄에 놓는다. below는 놓기 전에 보인 선이다.
    bool DragTo(usize from, usize to, Optional<bool> below) noexcept {
        const ui::DragEvent drag = LayerRowsScene::DragOver(Row(from), Row(to));
        const bool isShown = Row(to).DropsBelow() == below;
        return Row(to).OnDrop(drag) && isShown && !Row(to).DropsBelow() && bench.DialogFrame();
    }

    bool Pointer(ui::PointerEventType type, Vec2 at, float wheel = 0.0f) noexcept {
        ui::PointerEvent event;
        event.type = type;
        event.position = at;
        event.wheel = wheel;
        return bench.dialogApp.RoutePointer(event).IsOk() && bench.DialogFrame();
    }

    ui::DialogBench bench;
    TerrainEditLayerEntry entries[MaxCount];
    usize count = Count;
    SharedPtr<TerrainEditLayerPlaceDialog> dialog;
    Guid target = Id(Count);
    int32 placed = 0;
};

} // namespace

// 있는 layer는 만들지도 묻지도 않는다. 고른 layer는 그대로다.
TEST(TerrainEditLayerPlace_FindsExisting) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PlaceScene scene(env);
    REQUIRE(scene.StartLayers(env));
    const Guid bottom = scene.Mode()->EditLayer();
    const usize undo = scene.Level().UndoCount();
    // 이름은 대소문자를 가리지 않는다.
    scene.Find("LAYER", ObjectTypeIdOf<TerrainStandardLayer>());
    CHECK(scene.answers == 1 && scene.answer == bottom);
    // 바탕 종류로 물어도 된다.
    scene.Find("Layer", ObjectTypeIdOf<TerrainEditLayer>());
    CHECK(scene.answers == 2 && scene.answer == bottom);
    CHECK(scene.Level().UndoCount() == undo && scene.editLayerQuestion.placeCount == 0);
    CHECK(scene.editLayerQuestion.refusalCount == 0 && scene.HasNoLogs());
}

TEST(TerrainEditLayerPlace_RefusesOtherKind) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PlaceScene scene(env);
    REQUIRE(scene.StartLayers(env));
    const usize undo = scene.Level().UndoCount();
    scene.Find("Layer", ObjectTypeIdOf<TerrainSplineLayer>());
    CHECK(scene.answers == 1 && scene.answer == Guid{});
    CHECK(scene.editLayerQuestion.refusalCount == 1 && scene.Level().UndoCount() == undo);
    CHECK(PanelShowsAs(scene.editLayerQuestion.refusal,
                       "The edit layer 'Layer' is of type Standard, but this tool needs one of "
                       "type Splines. Rename or delete it, then try again."));
}

// 만들 수 없으면 까닭을 보이고 null로 답한다.
TEST(TerrainEditLayerPlace_ReportsFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PlaceScene scene(env);
    REQUIRE(scene.StartLayers(env));
    // 하나만 둘 수 있는 종류가 다른 이름으로 있다.
    REQUIRE(scene.Mode()->EditLayers().Create(ObjectTypeIdOf<TerrainSplineLayer>()) != Guid{});
    const usize undo = scene.Level().UndoCount();
    scene.Find("Rivers", ObjectTypeIdOf<TerrainSplineLayer>());
    CHECK(scene.answers == 1 && scene.answer == Guid{});
    CHECK(scene.editLayerQuestion.refusalCount == 1 && scene.Level().UndoCount() == undo);
    CHECK(!scene.Mode()->EditLayers().Notice());

    // Tryout 동안에는 만들 수 없지만 있는 것은 찾는다.
    scene.block = EditorModeBlock::Tryout;
    scene.Find("Rivers", ObjectTypeIdOf<TerrainStandardLayer>());
    CHECK(scene.answers == 2 && scene.answer == Guid{});
    CHECK(scene.editLayerQuestion.refusalCount == 2);
    scene.FindSplines();
    CHECK(scene.answers == 3 && !(scene.answer == Guid{}));
    CHECK(scene.Level().UndoCount() == undo);
}

// 만들기와 옮기기는 undo 둘이고, 고른 layer는 바뀌지 않는다.
TEST(TerrainEditLayerPlace_CreatesAndMoves) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PlaceScene scene(env);
    REQUIRE(scene.StartLayers(env));
    // 고르지 않아서 맨 아래 layer를 쓴다. 새 layer가 그 아래로 가도 그대로다.
    const Guid bottom = scene.Mode()->EditLayer();
    const usize undo = scene.Level().UndoCount();
    scene.FindSplines();
    EditLayerQuestion& question = scene.editLayerQuestion;
    CHECK(scene.answers == 0 && question.placeCount == 1);
    REQUIRE(question.placeLayers.Size() == 2);
    CHECK(question.placeLayers[0] == question.placeLayer && question.placeLayers[1] == bottom);
    CHECK(scene.IndexOf(question.placeLayer) == Optional<usize>(usize{0}));
    // 창이 열린 동안 Transaction은 닫혀 있다.
    CHECK(scene.Level().UndoCount() == undo + 1 && !scene.Level().IsOpen());

    scene.Answer(bottom);
    CHECK(scene.answers == 1 && scene.answer == question.placeLayer);
    CHECK(scene.IndexOf(scene.answer) == Optional<usize>(usize{1}));
    CHECK(scene.Level().UndoCount() == undo + 2 && scene.Mode()->EditLayer() == bottom);
    REQUIRE(scene.Level().Undo());
    CHECK(scene.IndexOf(scene.answer) == Optional<usize>(usize{0}));
    REQUIRE(scene.Level().Undo());
    CHECK(!scene.IndexOf(scene.answer) && scene.HasNoLogs());
}

// 그대로 닫거나 창을 열지 못하면 맨 위에 남는다.
TEST(TerrainEditLayerPlace_StaysOnTop) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PlaceScene scene(env);
    REQUIRE(scene.StartLayers(env));
    const usize undo = scene.Level().UndoCount();
    scene.FindSplines();
    scene.Answer(Guid{});
    CHECK(scene.answers == 1 && scene.IndexOf(scene.answer) == Optional<usize>(usize{0}));
    CHECK(scene.Level().UndoCount() == undo + 1);

    scene.editLayerQuestion.opensPlace = false;
    scene.Find("Rivers", ObjectTypeIdOf<TerrainStandardLayer>());
    CHECK(scene.editLayerQuestion.placeCount == 2 && scene.answers == 2);
    CHECK(scene.IndexOf(scene.answer) == Optional<usize>(usize{0}));
    CHECK(scene.Level().UndoCount() == undo + 2 && scene.HasNoLogs());
}

// 프로젝트 설정을 끄면 묻지 않는다.
TEST(TerrainEditLayerPlace_SettingSkipsDialog) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PlaceSettings settings(env);
    PlaceScene scene(env);
    REQUIRE(scene.StartLayers(env) && settings.Make(env.allocator));
    scene.services.settings = settings.config.Get();
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    REQUIRE(scene.modes.Activate(TerrainEditMode::Id) && scene.Settle());
    CHECK(!scene.Mode()->EditLayers().Settings().showDialogForAutomaticLayerCreation);
    scene.FindSplines();
    CHECK(scene.answers == 1 && scene.editLayerQuestion.placeCount == 0);
    CHECK(scene.IndexOf(scene.answer) == Optional<usize>(usize{0}));
}

// 창이 열린 동안 사라진 것에는 답하지 않거나 null로 답한다.
TEST(TerrainEditLayerPlace_LateAnswers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PlaceScene scene(env);
    REQUIRE(scene.StartLayers(env));
    const Guid bottom = scene.Mode()->EditLayer();
    scene.FindSplines();
    REQUIRE(scene.Level().Undo());
    scene.Answer(bottom);
    CHECK(scene.answers == 1 && scene.answer == Guid{});

    // 다시 물으면 앞의 물음은 그대로 둔 것으로 끝난다.
    scene.FindSplines();
    const Guid first = scene.editLayerQuestion.placeLayer;
    const Delegate<void(const Guid&)> stale = Move(scene.editLayerQuestion.placed);
    scene.Find("Rivers", ObjectTypeIdOf<TerrainStandardLayer>());
    CHECK(scene.answers == 2 && scene.answer == first);
    stale.ExecuteIfBound(bottom);
    CHECK(scene.answers == 2 && scene.IndexOf(first) == Optional<usize>(usize{1}));

    // 모드가 끝나면 답을 듣지 않는다. layer는 만든 자리에 남는다.
    const usize undo = scene.Level().UndoCount();
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    scene.Answer(bottom);
    CHECK(scene.answers == 2 && scene.Level().UndoCount() == undo);
}

// 앞의 done이 다시 물어도 done마다 한 번이다.
TEST(TerrainEditLayerPlace_AnswerAsksAgain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PlaceScene scene(env);
    REQUIRE(scene.StartLayers(env));
    int32 firstAnswers = 0;
    scene.Mode()->FindOrCreateEditLayer(
        scene.Layer(PlaceName), ObjectTypeIdOf<TerrainSplineLayer>(), *scene.view,
        TerrainEditMode::EditLayerCallback::CreateLambda([&](const Guid&) noexcept {
            ++firstAnswers;
            scene.Find("Roads", ObjectTypeIdOf<TerrainStandardLayer>());
        }));
    scene.Find("Rivers", ObjectTypeIdOf<TerrainStandardLayer>());
    // Rivers의 물음은 Roads의 요청이 끝냈고, Roads가 기다린다.
    CHECK(firstAnswers == 1 && scene.answers == 1 && scene.editLayerQuestion.placeCount == 3);
    scene.Answer(Guid{});
    CHECK(firstAnswers == 1 && scene.answers == 2);
    CHECK(scene.answer == scene.editLayerQuestion.placeLayer && scene.HasNoLogs());
}

// 앞의 done이 모드를 끝내도 된다.
TEST(TerrainEditLayerPlace_AnswerEndsMode) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PlaceScene scene(env);
    REQUIRE(scene.StartLayers(env));
    int32 firstAnswers = 0;
    scene.Mode()->FindOrCreateEditLayer(
        scene.Layer(PlaceName), ObjectTypeIdOf<TerrainSplineLayer>(), *scene.view,
        TerrainEditMode::EditLayerCallback::CreateLambda([&](const Guid& layer) noexcept {
            firstAnswers += layer == Guid{} ? 0 : 1;
            CHECK(scene.modes.Activate(editor::SelectionModeId));
        }));
    scene.Find("Rivers", ObjectTypeIdOf<TerrainStandardLayer>());
    CHECK(firstAnswers == 1 && scene.answers == 0);
    // 모드가 끝나 Rivers의 답은 오지 않는다.
    scene.Answer(Guid{});
    CHECK(scene.answers == 0 && scene.HasNoLogs());
}

// --- 창

TEST(TerrainEditLayerPlace_DialogShowsLayers) {
    PlaceBench bench;
    REQUIRE(bench.Open());
    CHECK(bench.bench.service->title.View() == StringView("Insert New Terrain Edit Layer"));
    CHECK(bench.Shows({"New", "Detail", "Base"}));
    CHECK(bench.TryOpen(PlaceBench::Id(0)).Error() == ErrorCode::AlreadyExists);

    // 손잡이는 끌 수 있는 줄에 올렸을 때만 보인다.
    CHECK(bench.Row(0).Handle()->GetVisibility() == ui::Visibility::Hidden);
    bench.Row(0).OnMouseEnter(0);
    CHECK(bench.Row(0).Handle()->GetVisibility() == ui::Visibility::Visible);
    bench.Row(0).OnMouseLeave(0);
    CHECK(bench.Row(0).Handle()->GetVisibility() == ui::Visibility::Hidden);
    bench.Row(1).OnMouseEnter(0);
    CHECK(bench.Row(1).Handle()->GetVisibility() == ui::Visibility::Hidden);
    CHECK(!bench.Row(1)
               .OnPointerEvent(LayerRowsScene::PointerAt(bench.Row(1), ui::PointerEventType::Down,
                                                         input::MouseButton::Left))
               .detectDrag);

    REQUIRE(bench.dialog->Dialog()->PressButton(0));
    CHECK(bench.placed == 1 && bench.target == Guid{});
}

// 여러 번 옮겨도 고른 자리는 처음 차례에서 그 자리에 있던 layer다.
TEST(TerrainEditLayerPlace_DialogDragsNewLayer) {
    PlaceBench bench;
    REQUIRE(bench.Open());
    REQUIRE(bench.DragTo(0, 2, true));
    CHECK(bench.Shows({"Detail", "Base", "New"}));
    CHECK(bench.dialog->List()->Target() == PlaceBench::Id(2));
    // 이제 맨 아래 줄을 끈다.
    REQUIRE(bench.DragTo(2, 1, false));
    CHECK(bench.Shows({"Detail", "New", "Base"}));
    CHECK(bench.dialog->List()->Target() == PlaceBench::Id(1));
    // 제자리에 놓으면 그대로다.
    REQUIRE(bench.DragTo(1, 1, {}));
    CHECK(bench.Shows({"Detail", "New", "Base"}) && bench.placed == 0);

    // 패널의 줄을 끈 것은 받지 않는다.
    auto foreign = SharedPtr<TerrainEditLayerDragOperation>::TryMake(
        bench.bench.owner.allocator, bench.bench.owner.shaper, Guid{1, 2}, PlaceBench::Id(0));
    REQUIRE(foreign);
    ui::DragEvent event;
    event.operation = foreign.Value();
    CHECK(bench.Row(0).OnDragOver(event) == ui::DragOverReply::Unhandled);
    CHECK(!bench.Row(0).OnDrop(event));

    REQUIRE(bench.bench.Key(input::Key::Enter));
    CHECK(bench.placed == 1 && bench.target == PlaceBench::Id(1));
}

// 창에 온 포인터로 끈다. 누르기만 하거나 조금 움직인 것은 끌기가 아니다.
TEST(TerrainEditLayerPlace_DialogRoutesPointer) {
    PlaceBench bench;
    REQUIRE(bench.Open());
    ui::Application& app = bench.bench.dialogApp;
    const Vec2 from = ui::BasicsBench::Center(bench.Row(0));
    const Vec2 to = ui::BasicsBench::Center(bench.Row(2));
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, from));
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, from + Vec2{1, 1}));
    CHECK(!app.IsDragging(0));
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, to));
    CHECK(app.IsDragging(0));
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, to + Vec2{1, 0}));
    CHECK(bench.Row(2).DropsBelow() == Optional<bool>(true));
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, to + Vec2{1, 0}));
    CHECK(!app.IsDragging(0) && bench.Shows({"Detail", "Base", "New"}));

    // 목록 밖에 놓으면 그대로다.
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, to));
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, Vec2{1, 1}));
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, Vec2{1, 1}));
    CHECK(!app.IsDragging(0) && bench.Shows({"Detail", "Base", "New"}));
}

// 넘치는 목록은 끄는 동안에도 휠로 스크롤한다.
TEST(TerrainEditLayerPlace_DialogScrollsWhileDragging) {
    PlaceBench bench;
    REQUIRE(bench.Open(PlaceBench::MaxCount));
    ui::Application& app = bench.bench.dialogApp;
    auto* scroll = Part<ui::ScrollView>(app.GetRoot());
    REQUIRE(scroll != nullptr && scroll->GetMaxScrollOffset() > 0.0f);
    const Vec2 from = ui::BasicsBench::Center(bench.Row(0));
    const Vec2 over = ui::BasicsBench::Center(bench.Row(2));
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, from));
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, over));
    REQUIRE(app.IsDragging(0));
    for (int32 step = 0; step < 20; ++step) {
        REQUIRE(bench.Pointer(ui::PointerEventType::Wheel, over, -1.0f));
    }

    CHECK(app.IsDragging(0) && scroll->GetScrollOffset() == scroll->GetMaxScrollOffset());
    // 스크롤로 드러난 맨 아래 줄에 놓는다.
    const Vec2 last = ui::BasicsBench::Center(bench.Row(PlaceBench::MaxCount - 1));
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, last));
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, last));
    CHECK(bench.dialog->List()->Target() == PlaceBench::Id(PlaceBench::MaxCount - 1));
}

// 취소는 없다. Esc와 창을 닫는 단추도 고른 자리를 알린다.
TEST(TerrainEditLayerPlace_DialogClosingCompletes) {
    for (const bool isEscape : {true, false}) {
        PlaceBench bench;
        REQUIRE(bench.Open() && bench.DragTo(0, 1, true));
        if (isEscape) {
            REQUIRE(bench.bench.Key(input::Key::Escape));
        } else {
            bench.bench.service->RequestClose();
        }

        CHECK(!bench.dialog->Dialog()->IsOpen());
        CHECK(bench.placed == 1 && bench.target == PlaceBench::Id(1));
    }
}

TEST(TerrainEditLayerPlace_DialogNeedsLayer) {
    PlaceBench bench;
    REQUIRE(bench.bench.Make());
    Allocator& allocator = bench.bench.owner.allocator;
    auto made = SharedPtr<TerrainEditLayerPlaceDialog>::TryMake(allocator, allocator,
                                                                bench.bench.owner.shaper);
    REQUIRE(made);
    bench.dialog = made.Value();
    CHECK(bench.TryOpen(PlaceBench::Id(7)).Error() == ErrorCode::NotFound);
    CHECK(bench.placed == 0 && bench.bench.service->opens == 0);
}

} // namespace rocks::test::terrain_editor::edit_layer_place_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
