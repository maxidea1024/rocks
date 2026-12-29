#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "InputCellScene.h"

#include <Inspector/InspectorAssetEntryBox.h>
#include <TestSupport/Test.h>

// Chord Action 칸 시험이다(Docs/Design/InputActions 9.6절 — IA6c5): 고른 액션의 실효 id를 쓰고,
// 에셋이 아닌 액션과 없는 액션을 칸 아래에 알린다.
using namespace rocks;
using namespace rocks::input_cell_test;
using editor::InspectorAssetEntryBox;

namespace chord_action_cell_tests_file {

namespace {

constexpr StringView Row = "Chord Action";

// Jump의 첫 매핑에 Chord 트리거를 단 컨텍스트의 창이다.
struct ChordScene : CellScene {
    explicit ChordScene(AssetEnv& testEnv) noexcept : CellScene(testEnv) {
        ready = ready && ShowContext() && SetChord({});
    }

    // 다른 화면이 고친 것처럼 id를 적는다.
    bool SetChord(const Guid& action) noexcept {
        return EditObject<input::InputContext>(
            *shown, target.context, "data", [&](input::InputContext& value) noexcept {
                input::InputTrigger trigger;
                trigger.type = input::InputTriggerType::ChordAction;
                trigger.chordActionId = action;
                value.data.bindings[0].triggers.Clear();
                return value.data.bindings[0].triggers.TryPushBack(trigger);
            });
    }

    Guid Chord() noexcept {
        return Bindings()[0].triggers[0].chordActionId;
    }
};

} // namespace

// 고르기와 비우기는 undo 하나씩이고 에셋 이름을 보인다.
TEST(ChordActionCell_WritesTheAction) {
    AssetEnv env;
    ChordScene scene(env);
    REQUIRE(scene.ready);
    auto* box = scene.Cell<InspectorAssetEntryBox>(Row);
    REQUIRE(box != nullptr);
    CHECK(ShowsText(box->Menu()->Label(), "None") && scene.Note().IsEmpty());
    box->Menu()->Pick(AssetId{scene.aim});
    CHECK(scene.Chord() == scene.aim);

    // 액션이 아닌 에셋은 받지 않는다.
    const AssetId curve = scene.Create<FloatCurveAsset>("/Game/Curve");
    box = scene.Cell<InspectorAssetEntryBox>(Row);
    REQUIRE(box != nullptr);
    CHECK(ShowsText(box->Menu()->Label(), "Aim") && scene.Note().IsEmpty());
    box->Menu()->Pick(curve);
    CHECK(scene.Chord() == scene.aim);

    box->Menu()->Clear();
    CHECK(scene.Chord() == Guid{});
    REQUIRE(scene.UndoDocument());
    CHECK(scene.Chord() == scene.aim);
}

// 색인에 없는 액션은 까닭을 알린다.
TEST(ChordActionCell_TellsMissingAction) {
    AssetEnv env;
    ChordScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.SetChord(Guid{7, 7}));
    auto* box = scene.Cell<InspectorAssetEntryBox>(Row);
    REQUIRE(box != nullptr);
    CHECK(ShowsText(box->Menu()->Label(), "Missing Asset"));
    CHECK(scene.Note().StartsWith("The action ") &&
          scene.Note().EndsWith(" cannot be found. Choose another action."));
    box->Menu()->Pick(AssetId{scene.fire});
    CHECK(scene.Chord() == scene.fire);
    // 칸을 다시 만들지 않아도 알림이 사라진다.
    CHECK(scene.Note().IsEmpty());
}

// 컨텍스트 안에 담긴 액션은 에셋이 아니라고 알린다.
TEST(ChordActionCell_TellsEmbeddedAction) {
    AssetEnv env;
    ChordScene scene(env);
    REQUIRE(scene.ready);
    const Guid embedded{5, 5};
    REQUIRE(scene.EmbedAction(embedded, {}));
    REQUIRE(scene.SetChord(embedded));
    REQUIRE(scene.Cell<InspectorAssetEntryBox>(Row) != nullptr);
    CHECK(scene.Note().StartsWith("This is an action stored inside the context"));
}

// 고칠 수 없는 문서에는 쓰지 않는다.
TEST(ChordActionCell_ReadOnly) {
    AssetEnv env;
    ChordScene scene(env);
    REQUIRE(scene.ready && scene.ShowContext(true));
    auto* box = scene.Cell<InspectorAssetEntryBox>(Row);
    REQUIRE(box != nullptr);
    box->Menu()->Pick(AssetId{scene.aim});
    CHECK(scene.Chord() == Guid{});
}

} // namespace chord_action_cell_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
