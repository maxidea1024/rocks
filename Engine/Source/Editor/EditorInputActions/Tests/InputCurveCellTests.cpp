#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/InputCurveAssets.h"
#include "InputCellScene.h"

#include <Inspector/InspectorObjectEntryBox.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>

// 커브 에셋 칸과 쓰지 않는 커브의 정리 시험이다(Docs/Design/InputActions 9.6절 — IA6c5): 목록과
// 번호를 함께 쓰기, 되쓰기·비우기·되돌리기, 칸 밖의 편집이 놓은 커브, 알림, 잘못된 자리.
using namespace rocks;
using namespace rocks::input_cell_test;
using editor::InspectorObjectEntryBox;

namespace input_curve_cell_tests_file {

namespace {

constexpr StringView AxisX = "Response X";
constexpr StringView AxisY = "Response Y";
constexpr StringView ChannelCurve = "Curve";

// 커브 에셋 둘과, 응답 커브 모디파이어를 단 Jump의 창이다.
struct ActionCurveScene : CellScene {
    explicit ActionCurveScene(AssetEnv& testEnv) noexcept : CellScene(testEnv) {
        first = Create<FloatCurveAsset>("/Game/First");
        second = Create<FloatCurveAsset>("/Game/Second");
        action = ObjectOf(AssetId{jump});
        ready =
            ready && !first.IsNull() && !second.IsNull() && Show(AssetId{jump}) && AddModifiers(2);
    }

    bool AddModifiers(uint32 count) noexcept {
        return EditSettings([&](input::InputAction& value) noexcept {
            Result<void> added = Result<void>::Success();
            for (uint32 index = 0; added && index < count; ++index) {
                input::InputModifier modifier(env.allocator);
                modifier.kind = input::InputModifierKind::ResponseCurveUser;
                added = value.settings.modifiers.TryPushBack(Move(modifier));
            }

            return added;
        });
    }

    template <class Change>
    bool EditSettings(const Change& change) noexcept {
        return EditObject<input::InputAction>(*shown, action, "settings", change);
    }

    bool Pick(StringView row, usize number, AssetId curve) noexcept {
        auto* box = Cell<InspectorObjectEntryBox>(row, number);
        if (box == nullptr) {
            return false;
        }

        if (curve.IsNull()) {
            box->Menu()->Clear();
        } else {
            box->Menu()->Pick(curve);
        }

        return true;
    }

    const input::InputAction& Action() noexcept {
        return *Read<input::InputAction>(action);
    }

    const input::InputModifier& Modifier(usize index) noexcept {
        return Action().settings.modifiers[index];
    }

    // 커브 목록이 이 차례인지다.
    bool CurvesAre(std::initializer_list<AssetId> expected) noexcept {
        const auto& curves = Action().curveAssets;
        usize index = 0;
        for (const AssetId id : expected) {
            if (index >= curves.Size() || curves[index] != ObjectOf(id)) {
                return false;
            }

            ++index;
        }

        return index == curves.Size();
    }

    AssetId first;
    AssetId second;
    ObjectHandle action;
};

} // namespace

// 고르면 목록에 더하고 번호를 쓴다. 이미 든 커브는 그 번호를 되쓴다. undo 하나다.
TEST(InputCurveCell_PicksAndReuses) {
    AssetEnv env;
    ActionCurveScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.Pick(AxisX, 0, scene.first));
    CHECK(scene.CurvesAre({scene.first}));
    CHECK(scene.Modifier(0).responseXAsset == 0);
    REQUIRE(scene.Pick(AxisY, 0, scene.second));
    REQUIRE(scene.Pick(AxisX, 1, scene.second));
    CHECK(scene.CurvesAre({scene.first, scene.second}));
    CHECK(scene.Modifier(0).responseYAsset == 1 && scene.Modifier(1).responseXAsset == 1);
    CHECK(scene.Cell<InspectorObjectEntryBox>(AxisX, 1) != nullptr);
    CHECK(
        ShowsText(ui::ElementCast<InspectorObjectEntryBox>(scene.cell->ChildAt(0))->Menu()->Label(),
                  "Second"));

    REQUIRE(scene.UndoDocument());
    CHECK(scene.Modifier(1).responseXAsset == NoCurveAssetSlot);
    REQUIRE(scene.UndoDocument());
    CHECK(scene.CurvesAre({scene.first}));
    REQUIRE(scene.UndoDocument());
    CHECK(scene.CurvesAre({}) && scene.Modifier(0).responseXAsset == NoCurveAssetSlot);
    REQUIRE(scene.RedoDocument());
    CHECK(scene.CurvesAre({scene.first}) && scene.Modifier(0).responseXAsset == 0);
}

// 놓은 커브는 같은 편집에서 목록을 떠나고 남은 번호가 당겨진다. 되돌리면 함께 돌아온다.
TEST(InputCurveCell_ClearsWithCleanup) {
    AssetEnv env;
    ActionCurveScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.Pick(AxisX, 0, scene.first) && scene.Pick(AxisY, 0, scene.second));
    const usize before = scene.shown->History().UndoCount();
    REQUIRE(scene.Pick(AxisX, 0, {}));
    CHECK(scene.CurvesAre({scene.second}));
    CHECK(scene.Modifier(0).responseXAsset == NoCurveAssetSlot);
    CHECK(scene.Modifier(0).responseYAsset == 0);
    CHECK(scene.shown->History().UndoCount() == before + 1);

    REQUIRE(scene.UndoDocument());
    CHECK(scene.CurvesAre({scene.first, scene.second}));
    CHECK(scene.Modifier(0).responseXAsset == 0 && scene.Modifier(0).responseYAsset == 1);
    REQUIRE(scene.RedoDocument());
    CHECK(scene.CurvesAre({scene.second}) && scene.Modifier(0).responseYAsset == 0);

    // 바꾸어도 앞의 커브가 남지 않는다.
    REQUIRE(scene.Pick(AxisY, 0, scene.first));
    CHECK(scene.CurvesAre({scene.first}) && scene.Modifier(0).responseYAsset == 0);
}

// 커브 칸 밖의 편집(모디파이어 지우기)이 놓은 커브도 그 편집에서 떠난다. 창을 닫은 뒤에는 정리하지
// 않는다.
TEST(InputCurveCell_CleansAfterOtherEdits) {
    AssetEnv env;
    ActionCurveScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.Pick(AxisX, 0, scene.first) && scene.Pick(AxisX, 1, scene.second));
    const usize before = scene.shown->History().UndoCount();
    const auto removeFirst = [](input::InputAction& value) noexcept {
        return value.settings.modifiers.TryRemoveAt(0);
    };
    REQUIRE(scene.EditSettings(removeFirst));
    CHECK(scene.CurvesAre({scene.second}) && scene.Modifier(0).responseXAsset == 0);
    CHECK(scene.shown->History().UndoCount() == before + 1);
    REQUIRE(scene.UndoDocument());
    CHECK(scene.CurvesAre({scene.first, scene.second}));
    CHECK(scene.Modifier(0).responseXAsset == 0 && scene.Modifier(1).responseXAsset == 1);

    CHECK(scene.cleanup
              .Start({.packages = &scene.Packages(),
                      .document = scene.shown,
                      .commands = &scene.edits,
                      .object = scene.action})
              .Error() == ErrorCode::AlreadyExists);
    scene.Hide();
    REQUIRE(scene.EditSettings(removeFirst));
    CHECK(scene.CurvesAre({scene.first, scene.second}));
    CHECK(scene.cleanup.Start({}).Error() == ErrorCode::InvalidArgument);
}

// 진동 채널과 컨텍스트의 프로필 바인딩도 같은 칸이다.
TEST(InputCurveCell_EveryOwner) {
    AssetEnv env;
    ActionCurveScene scene(env);
    REQUIRE(scene.ready);
    const AssetId haptic = scene.Create<input::HapticEffectAsset>("/Game/Rumble");
    const ObjectHandle effect = scene.ObjectOf(haptic);
    REQUIRE(scene.Show(haptic));
    REQUIRE(scene.EditObject<input::HapticEffectAsset>(
        *scene.shown, effect, "effect", [&env](input::HapticEffectAsset& value) noexcept {
            return value.effect.channels.TryPushBack(input::HapticChannel(env.allocator));
        }));
    REQUIRE(scene.Pick(ChannelCurve, 0, scene.first));
    const auto* rumble = scene.Read<input::HapticEffectAsset>(effect);
    CHECK(rumble->curveAssets.Size() == 1 && rumble->effect.channels[0].curveAsset == 0);

    REQUIRE(scene.ShowContext());
    REQUIRE(scene.EditObject<input::InputContext>(
        *scene.shown, scene.target.context, "data", [&env](input::InputContext& value) noexcept {
            input::InputModifier modifier(env.allocator);
            modifier.kind = input::InputModifierKind::ResponseCurveUser;
            return value.data.bindings[1].modifiers.TryPushBack(Move(modifier));
        }));
    REQUIRE(scene.Pick(AxisX, 0, scene.second));
    CHECK(scene.Context()->curveAssets.Size() == 1);
    CHECK(scene.Bindings()[1].modifiers[0].responseXAsset == 0);
}

// 에셋이 없는데 적힌 커브가 있으면 칸 아래에 알리고, 목록 밖의 번호도 알린다. 에셋을 고르면
// 사라진다.
TEST(InputCurveCell_Notes) {
    AssetEnv env;
    ActionCurveScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.Cell<InspectorObjectEntryBox>(AxisX) != nullptr);
    CHECK(scene.Note().IsEmpty());
    REQUIRE(scene.EditSettings([](input::InputAction& value) noexcept {
        auto& curve = value.settings.modifiers[0].responseX;
        return curve.TryAddKey(0.0f, 0.0f) && curve.TryAddKey(1.0f, 2.0f)
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::OutOfMemory);
    }));
    REQUIRE(scene.Cell<InspectorObjectEntryBox>(AxisX) != nullptr);
    CHECK(scene.Note() == "Uses the curve stored in this asset (2 keys).");
    REQUIRE(scene.Pick(AxisX, 0, scene.first));
    REQUIRE(scene.Cell<InspectorObjectEntryBox>(AxisX) != nullptr);
    CHECK(scene.Note().IsEmpty());

    scene.cleanup.Release();
    REQUIRE(scene.EditSettings([](input::InputAction& value) noexcept {
        value.settings.modifiers[1].responseXAsset = 9;
        return Result<void>::Success();
    }));
    REQUIRE(scene.Cell<InspectorObjectEntryBox>(AxisX, 1) != nullptr);
    CHECK(scene.Note().StartsWith("The curve asset is not valid"));
    REQUIRE(scene.Pick(AxisX, 1, scene.first));
    CHECK(scene.Modifier(1).responseXAsset == 0 && scene.CurvesAre({scene.first}));
}

// 목록 밖을 가리키는 slot은 "Missing Asset"이고 비울 수 있다. 빈 목록의 0번처럼 새 원소가 앉을
// 번호를 가리키던 slot을 다시 골라도 기록에 남는다.
TEST(InputCurveCell_RepairsBrokenSlots) {
    AssetEnv env;
    ActionCurveScene scene(env);
    REQUIRE(scene.ready);
    const auto breakSlot = [&scene](usize index, uint32 slot) noexcept {
        return scene.EditSettings([index, slot](input::InputAction& value) noexcept {
            value.settings.modifiers[index].responseXAsset = slot;
            return Result<void>::Success();
        });
    };
    REQUIRE(breakSlot(0, 0));
    auto* box = scene.Cell<InspectorObjectEntryBox>(AxisX);
    REQUIRE(box != nullptr);
    CHECK(ShowsText(box->Menu()->Label(), "Missing Asset"));
    const usize before = scene.shown->History().UndoCount();
    box->Menu()->Pick(scene.first);
    CHECK(scene.CurvesAre({scene.first}) && scene.Modifier(0).responseXAsset == 0);
    CHECK(scene.shown->History().UndoCount() == before + 1);
    REQUIRE(scene.UndoDocument());
    CHECK(scene.CurvesAre({}) && scene.Modifier(0).responseXAsset == 0);

    REQUIRE(scene.Pick(AxisX, 0, {}));
    CHECK(scene.Modifier(0).responseXAsset == NoCurveAssetSlot);

    // 다른 칸이 더한 커브를 깨진 slot이 가리키지 않는다.
    REQUIRE(scene.Pick(AxisX, 0, scene.first) && breakSlot(1, 1));
    REQUIRE(scene.Pick(AxisY, 0, scene.second));
    CHECK(scene.CurvesAre({scene.first, scene.second}));
    CHECK(scene.Modifier(0).responseYAsset == 1);
    CHECK(scene.Modifier(1).responseXAsset == NoCurveAssetSlot);
}

// 칸으로 고른 뒤에는 칸을 다시 만들지 않아도 이름과 알림이 새 값을 말한다.
TEST(InputCurveCell_UpdatesInPlace) {
    AssetEnv env;
    ActionCurveScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.EditSettings([](input::InputAction& value) noexcept {
        value.settings.modifiers[0].responseXAsset = 9;
        return Result<void>::Success();
    }));
    auto* box = scene.Cell<InspectorObjectEntryBox>(AxisX);
    REQUIRE(box != nullptr && !scene.Note().IsEmpty());
    box->Menu()->Pick(scene.first);
    CHECK(scene.Note().IsEmpty());
    CHECK(FindText(*scene.cell, "First") && !FindText(*scene.cell, "Missing Asset"));
}

// 앞에서 남은 커브는 이 에셋을 실제로 바꾸는 편집에서만 빠진다. 남의 편집, 취소, 바꾼 것 없는
// Transaction, 읽기 전용 창은 목록을 건드리지 않는다.
TEST(InputCurveCell_CleansOnlyOwnEdits) {
    AssetEnv env;
    ActionCurveScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.Pick(AxisX, 0, scene.first) && scene.Pick(AxisX, 1, scene.second));
    scene.Hide();
    REQUIRE(scene.EditSettings([](input::InputAction& value) noexcept {
        value.settings.modifiers[0].responseXAsset = NoCurveAssetSlot;
        return Result<void>::Success();
    }));
    REQUIRE(scene.Show(AssetId{scene.jump}));
    REQUIRE(scene.CurvesAre({scene.first, scene.second}));
    editor::TransactionHistory& history = scene.shown->History();

    auto other = scene.editing.OpenDocument(AssetId{scene.fire});
    REQUIRE(other);
    REQUIRE(scene.EditObject<input::InputAction>(
        *other.Value(), scene.ObjectOf(AssetId{scene.fire}), "settings",
        [&env](input::InputAction& value) noexcept {
            return value.settings.modifiers.TryPushBack(input::InputModifier(env.allocator));
        }));
    CHECK(scene.CurvesAre({scene.first, scene.second}));

    // 아무것도 바꾸지 않은 Transaction은 버려지고 redo가 남는다.
    REQUIRE(scene.UndoDocument());
    REQUIRE(history.RedoCount() == 1);
    auto empty = history.Begin("Empty");
    REQUIRE(empty && history.End(empty.Value()));
    CHECK(history.RedoCount() == 1 && scene.CurvesAre({scene.first, scene.second}));

    const auto touch = [](input::InputAction& value) noexcept {
        value.settings.modifiers[0].negateX = !value.settings.modifiers[0].negateX;
        return Result<void>::Success();
    };
    auto canceled = history.Begin("Canceled");
    REQUIRE(canceled && scene.EditSettings(touch) && history.Cancel(canceled.Value()));
    CHECK(scene.CurvesAre({scene.first, scene.second}));

    REQUIRE(scene.EditSettings(touch));
    CHECK(scene.CurvesAre({scene.second}) && scene.Modifier(1).responseXAsset == 0);
}

// 끌기는 끝낼 때 정리한다. 같은 에셋의 창이 둘이어도 한 번만 정리하고, undo 하나로 돌아온다.
TEST(InputCurveCell_CleansAfterDrag) {
    AssetEnv env;
    ActionCurveScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.Pick(AxisX, 0, scene.first) && scene.Pick(AxisX, 1, scene.second));
    scene.Hide();
    REQUIRE(scene.EditSettings([](input::InputAction& value) noexcept {
        value.settings.modifiers[0].responseXAsset = NoCurveAssetSlot;
        return Result<void>::Success();
    }));
    REQUIRE(scene.Show(AssetId{scene.jump}));
    editor::InputCurveCleanup second;
    REQUIRE(second.Start({.packages = &scene.Packages(),
                          .document = scene.shown,
                          .commands = &scene.edits,
                          .object = scene.action}));

    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(scene.Packages().Registry(), scene.Packages().Access(), scene.action,
                              "settings.modifiers[0].lowerThreshold", path));
    editor::CommandHeader header;
    header.document = scene.shown->Id();
    const usize before = scene.shown->History().UndoCount();
    const auto begun = scene.edits.BeginInteractive(
        header, Span<const ObjectHandle>(&scene.action, 1), path.View());
    REQUIRE(begun.IsSuccess());
    header.transactionId = begun.transactionId;
    FieldValue value(env.allocator);
    value.kind = ValueKind::Float32;
    value.float32 = 0.5f;
    REQUIRE(scene.edits.UpdateInteractive(header, value).IsSuccess());
    CHECK(scene.CurvesAre({scene.first, scene.second}));
    REQUIRE(scene.edits.CommitInteractive(header, value).IsSuccess());
    CHECK(scene.CurvesAre({scene.second}) && scene.Modifier(1).responseXAsset == 0);
    CHECK(scene.shown->History().UndoCount() == before + 1);
    REQUIRE(scene.UndoDocument());
    CHECK(scene.CurvesAre({scene.first, scene.second}));
    CHECK(scene.Modifier(1).responseXAsset == 1);
    second.Release();
}

// 고칠 수 없는 문서의 칸은 아무것도 쓰지 않는다.
TEST(InputCurveCell_ReadOnly) {
    AssetEnv env;
    ActionCurveScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.Show(AssetId{scene.jump}, true));
    REQUIRE(scene.Pick(AxisX, 0, scene.first));
    CHECK(scene.CurvesAre({}) && scene.Modifier(0).responseXAsset == NoCurveAssetSlot);
}

// 커브 필드가 아닌 경로와 입력 에셋이 아닌 객체다.
TEST(InputCurveAssets_RefusesOthers) {
    AssetEnv env;
    ActionCurveScene scene(env);
    REQUIRE(scene.ready);
    ObjectRegistry& registry = scene.Packages().Registry();
    const ObjectAccessContext access = scene.Packages().Access();
    PropertyPathBuffer path;
    REQUIRE(
        ParsePropertyPath(registry, access, scene.action, "settings.modifiers[0].scalar", path));
    CHECK(editor::InputCurveSlotOf(path.View()).Error() == ErrorCode::InvalidArgument);
    CHECK(editor::InputCurveSlotOf({}).Error() == ErrorCode::InvalidArgument);
    const ObjectHandle curve = scene.ObjectOf(scene.first);
    CHECK(editor::InputCurveFieldsOf(registry, access, curve).Error() == ErrorCode::TypeMismatch);
    CHECK(editor::HasUnusedInputCurves(registry, access, curve).Error() == ErrorCode::TypeMismatch);
}

} // namespace input_curve_cell_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
