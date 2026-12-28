#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/ControlPatchCurveEditor.h"
#include "../Private/EditorAssetRead.h"
#include "ControlPatchEditorTestSupport.h"

#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <ToolElements/Curves/CurveKeyFields.h>
#include <ToolElements/Curves/CurveSource.h>
#include <ToolElements/Curves/CurveView.h>
#include <UiFramework/Controls/EditableTextBox.h>

// Patch 곡선의 키 편집 시험이다(Docs/Design/AudioSystem 3.66.6절): 끄는 동안의 쓰기와 되돌리기
// 하나, 취소, 넣기·지우기·숫자·접선, 밖에서 바뀐 값, 쓰지 못하는 곡선, 종류 바꾸기, 끄는 중 닫기.
namespace control_patch_curve_editor_tests_file {

using namespace rocks;
using namespace rocks::control_mix_test;

constexpr uint64 ShapeId = 3663;
constexpr usize Middle = 1;

bool Near(double value, double expected, double tolerance = 1e-4) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

// (0, 0) (0.5, 0.5) (1, 1)인 Custom 입력 하나가 있는 창이다.
struct CurveScene : PatchScene {
    CurveScene(const char* projectTag, const char* engineTag) noexcept
        : PatchScene(projectTag, engineTag) {
        opened = made && OpenEditor() && AddInput(ControlCurveType::Custom) && SetKeys(0.5f) &&
                 Curve() != nullptr && View().SampledPointCount(Curve()->Curve()) > 0;
    }

    bool SetKeys(float middle) noexcept {
        return EditInputs([middle](ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                                   ControlPatch& patch) noexcept {
            const TangentCurveKey keys[] = {
                {.time = 0.0f, .value = 0.0f, .interp = CurveInterp::Linear},
                {.time = 0.5f, .value = middle, .interp = CurveInterp::Linear},
                {.time = 1.0f, .value = 1.0f, .interp = CurveInterp::Linear}};
            return patch.inputs[0].custom.curve.TrySetKeys(keys).IsOk();
        });
    }

    const editor::ControlPatchCurveEditor* Curve() const noexcept {
        return curves->EditorAt(0);
    }

    ui::CurveView& View() const noexcept {
        return *Curve()->View();
    }

    // 에셋이 가진 키다.
    Span<const TangentCurveKey> Stored(usize at = 0) noexcept {
        auto patch = editor::ReadAs<ControlPatch>(Packages().Registry(), Packages().Access(),
                                                  RepresentativeOf(Packages(), ControlPatchId));
        CHECK(patch && patch.Value() != nullptr);
        return patch.Value()->inputs[at].custom.curve.Keys();
    }

    editor::AssetDocument& Document() noexcept {
        return *editing.OpenDocument(FixedId(ControlPatchId)).Value();
    }

    Vec2 At(double time, double value) const noexcept {
        return View().GetGeometry().render.Apply(View().Space().ToPixel(time, value));
    }

    bool Send(ui::PointerEventType type, Vec2 at,
              input::MouseButton button = input::MouseButton::Left) noexcept {
        ui::PointerEvent event{type, at};
        event.button = button;
        return app.RoutePointer(event).IsOk() && Step();
    }

    bool Press(input::Key key) noexcept {
        return app.RouteKey(0, input::InputEvent::KeyDown(key)).IsOk() &&
               app.RouteKey(0, input::InputEvent::KeyUp(key)).IsOk() && Step();
    }

    bool SelectKey(usize index) noexcept {
        Array<ui::CurveKeyView> keys(allocator);
        return Curve()->Source()->ReadKeys(keys) && index < keys.Size() &&
               View().Select({Curve()->Curve(), keys[index].handle}, ui::SelectMode::Replace) &&
               Step();
    }

    // 화면 위의 숫자 칸이다.
    const ui::CurveKeyFields* Fields() const noexcept {
        return FindFields(Curve()->Content().Get());
    }

    static const ui::CurveKeyFields* FindFields(ui::Element* element) noexcept {
        if (const auto* fields = ui::ElementCast<ui::CurveKeyFields>(element)) {
            return fields;
        }

        for (usize at = 0; at < element->ChildCount(); ++at) {
            if (const ui::CurveKeyFields* fields = FindFields(element->ChildAt(at))) {
                return fields;
            }
        }

        return nullptr;
    }

    bool Type(ui::NumericEntryBox* box, StringView text) noexcept {
        bool sent = app.SetFocus(0, box->TextBox()->Editor(), ui::FocusCause::Pointer).IsOk();
        for (usize i = 0; sent && i < text.ByteCount(); ++i) {
            sent =
                app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(text.Data()[i]))).IsOk();
        }

        return sent && Press(input::Key::Enter);
    }

    bool Redo() noexcept {
        return edits.Redo(HeaderOf(Document())).IsSuccess() && Step();
    }

    usize Undos() noexcept {
        return Document().History().UndoCount();
    }

    bool IsIdle() noexcept {
        return Document().History().Depth() == 0;
    }

    bool opened = false;
};

TEST(EditorAudio_ControlPatchCurveDragIsOneUndo) {
    CurveScene scene("PatchCurveDrag", "PatchCurveDragEngine");
    REQUIRE(scene.opened);
    const usize before = scene.Undos();
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(0.5, 0.5)));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(0.6, 0.7)));
    // 끄는 동안에도 에셋에 쓴다. 들리는 소리가 바로 따른다.
    CHECK(Near(scene.Stored()[Middle].time, 0.6) && Near(scene.Stored()[Middle].value, 0.7));
    CHECK(!scene.IsIdle());
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(0.7, 0.2)));
    CHECK(Near(scene.Stored()[Middle].time, 0.7) && Near(scene.Stored()[Middle].value, 0.2));
    REQUIRE(scene.Send(ui::PointerEventType::Up, scene.At(0.7, 0.2)));
    CHECK(scene.Undos() == before + 1 && scene.IsIdle());
    CHECK(scene.Document().History().NextUndoTitle() == "Move Keys");

    // 되돌리기 하나로 처음 값이고, 화면도 따른다.
    REQUIRE(scene.Undo(ControlPatchId) && scene.Step());
    CHECK(scene.Stored()[Middle].time == 0.5f && scene.Stored()[Middle].value == 0.5f);
    CHECK(scene.View().HitTest(scene.At(0.5, 0.5)).IsKey());
    REQUIRE(scene.Redo());
    CHECK(Near(scene.Stored()[Middle].time, 0.7) && Near(scene.Stored()[Middle].value, 0.2));
    CHECK(scene.View().HitTest(scene.At(0.7, 0.2)).IsKey());

    // 끝까지 끌어도 가만히 있던 끝 키를 지우지 않고 그 앞에 선다.
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(0.7, 0.2)));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(1.04, 0.4)));
    REQUIRE(scene.Send(ui::PointerEventType::Up, scene.At(1.04, 0.4)));
    REQUIRE(scene.Stored().Size() == 3);
    CHECK(scene.Stored()[Middle].time < 1.0f && scene.Stored()[Middle].time > 0.99f);
    CHECK(scene.Stored()[2].time == 1.0f && scene.Stored()[2].value == 1.0f);

    // 버스 값의 범위 밖으로는 가지 않는다.
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(0.0, 0.0)));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(-0.04, 0.3)));
    REQUIRE(scene.Send(ui::PointerEventType::Up, scene.At(-0.04, 0.3)));
    CHECK(scene.Stored()[0].time == 0.0f && Near(scene.Stored()[0].value, 0.3));
}

TEST(EditorAudio_ControlPatchCurveCancelLeavesNothing) {
    CurveScene scene("PatchCurveCancel", "PatchCurveCancelEngine");
    REQUIRE(scene.opened);
    const usize before = scene.Undos();
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(0.5, 0.5)));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(0.6, 0.9)));
    REQUIRE(scene.Press(input::Key::Escape));
    CHECK(scene.Stored()[Middle].time == 0.5f && scene.Stored()[Middle].value == 0.5f);
    CHECK(scene.Undos() == before && scene.IsIdle());
    REQUIRE(scene.Send(ui::PointerEventType::Up, scene.At(0.6, 0.9)));
    CHECK(scene.Undos() == before && scene.Stored()[Middle].time == 0.5f);
}

TEST(EditorAudio_ControlPatchCurveAddsDeletesAndTypes) {
    CurveScene scene("PatchCurveKeys", "PatchCurveKeysEngine");
    REQUIRE(scene.opened);
    const usize before = scene.Undos();
    REQUIRE(
        scene.Send(ui::PointerEventType::Down, scene.At(0.25, 0.25), input::MouseButton::Middle));
    REQUIRE(scene.Send(ui::PointerEventType::Up, scene.At(0.25, 0.25), input::MouseButton::Middle));
    REQUIRE(scene.Stored().Size() == 4);
    CHECK(Near(scene.Stored()[1].time, 0.25, 0.01) && scene.Undos() == before + 1);

    // 넣은 키가 골라져 있다. 숫자 칸으로 고친다.
    REQUIRE(scene.Fields() != nullptr);
    REQUIRE(scene.Type(scene.Fields()->TimeBox(), "0.125"));
    REQUIRE(scene.Type(scene.Fields()->ValueBox(), "0.875"));
    CHECK(scene.Stored()[1].time == 0.125f && scene.Stored()[1].value == 0.875f);
    REQUIRE(scene.View().SetSelectedInterp(CurveInterp::Cubic, CurveTangentMode::User) &&
            scene.Step());
    CHECK(scene.Stored()[1].interp == CurveInterp::Cubic &&
          scene.Stored()[1].tangentMode == CurveTangentMode::User);
    CHECK(scene.Undos() == before + 4);

    // 칸에 있던 초점을 화면으로 돌린다.
    REQUIRE(scene.app.SetFocus(0, scene.View(), ui::FocusCause::Pointer));
    REQUIRE(scene.Press(input::Key::Delete));
    REQUIRE(scene.Stored().Size() == 3);
    CHECK(scene.Stored()[Middle].time == 0.5f && scene.Undos() == before + 5);
    REQUIRE(scene.Undo(ControlPatchId) && scene.Step());
    REQUIRE(scene.Stored().Size() == 4);
    CHECK(scene.Stored()[1].tangentMode == CurveTangentMode::User);

    // 마지막 키까지 지울 수 있고 화면은 그대로 있다.
    REQUIRE(scene.View().SelectAll() && scene.View().DeleteSelected() && scene.Step());
    CHECK(scene.Stored().IsEmpty() && scene.Curve() != nullptr);
    REQUIRE(scene.Undo(ControlPatchId) && scene.Step());
    CHECK(scene.Stored().Size() == 4 && scene.curves->IsDrawn(0));
}

TEST(EditorAudio_ControlPatchCurveFollowsOutsideEdits) {
    CurveScene scene("PatchCurveOutside", "PatchCurveOutsideEngine");
    REQUIRE(scene.opened);
    const ui::CurveView* const view = &scene.View();
    REQUIRE(scene.SelectKey(Middle));
    REQUIRE(scene.SetKeys(0.9f));
    CHECK(&scene.View() == view);
    CHECK(scene.View().HitTest(scene.At(0.5, 0.9)).IsKey());
    // 같은 키가 골라져 있어 바로 고칠 수 있다.
    REQUIRE(scene.View().SetSelectedValue(0.25) && scene.Step());
    CHECK(scene.Stored()[Middle].value == 0.25f);

    // 입력이 늘어도 앞 칸은 그대로고, 새 칸은 따로 고친다.
    REQUIRE(scene.AddInput(ControlCurveType::Custom));
    REQUIRE(scene.curves->Count() == 2 && scene.curves->EditorAt(1) != nullptr);
    CHECK(&scene.View() == view && scene.Stored().Size() == 3);
    const editor::ControlPatchCurveEditor& second = *scene.curves->EditorAt(1);
    REQUIRE(second.View()->AddKey(second.Curve(), 0.5) && scene.Step());
    CHECK(scene.Stored().Size() == 3 && scene.Stored(1).Size() == 1);
}

TEST(EditorAudio_ControlPatchCurveRefusesReadOnly) {
    CurveScene scene("PatchCurveReadOnly", "PatchCurveReadOnlyEngine");
    REQUIRE(scene.opened);
    const usize before = scene.Undos();
    REQUIRE(scene.SelectKey(Middle));
    REQUIRE(scene.Fields() != nullptr);
    CHECK(scene.Fields()->TimeBox()->IsEnabled() && scene.Fields()->ValueBox()->IsEnabled());
    scene.Document().SetReadOnly(true);
    REQUIRE(scene.Step());
    CHECK(scene.Curve()->Source()->IsReadOnly());
    // 고른 채로 읽기 전용이 돼도 숫자 칸이 따른다.
    CHECK(!scene.Fields()->TimeBox()->IsEnabled() && !scene.Fields()->ValueBox()->IsEnabled());
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(0.5, 0.5)));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(0.6, 0.9)));
    REQUIRE(scene.Send(ui::PointerEventType::Up, scene.At(0.6, 0.9)));
    CHECK(scene.Stored()[Middle].time == 0.5f && scene.Undos() == before && scene.IsIdle());
    scene.Document().SetReadOnly(false);
    REQUIRE(scene.Step());
    CHECK(!scene.Curve()->Source()->IsReadOnly() && scene.Fields()->TimeBox()->IsEnabled());

    // 끄는 중에 읽기 전용이 되면 거절되고, 화면은 에셋 값으로 돌아온다.
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(0.5, 0.5)));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(0.6, 0.6)));
    scene.Document().SetReadOnly(true);
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(0.7, 0.9)));
    REQUIRE(scene.Send(ui::PointerEventType::Up, scene.At(0.7, 0.9)));
    scene.Document().SetReadOnly(false);
    REQUIRE(scene.Step());
    CHECK(scene.IsIdle());
    CHECK(scene.Stored()[Middle].time == 0.5f && scene.Stored()[Middle].value == 0.5f);
    CHECK(scene.Undos() == before && scene.View().HitTest(scene.At(0.5, 0.5)).IsKey());
}

TEST(EditorAudio_ControlPatchCurveShowsExternalCurve) {
    CurveScene scene("PatchCurveExternal", "PatchCurveExternalEngine");
    REQUIRE(scene.opened);
    REQUIRE(scene.preview.sounds.Make<FloatCurveAsset>(
        "/Game/Sounds/Shape", ShapeId,
        [](ObjectRegistry&, ObjectHandle, FloatCurveAsset& shape) noexcept {
            const TangentCurveKey keys[] = {
                {.time = 0.0f, .value = 0.8f, .interp = CurveInterp::Linear},
                {.time = 1.0f, .value = 0.2f, .interp = CurveInterp::Linear}};
            return shape.curve.TrySetKeys(keys).IsOk();
        }));
    REQUIRE(scene.Packages().Open(FixedId(ShapeId)));
    const auto connect = [&](ObjectHandle asset) noexcept {
        return scene.EditInputs([asset](ObjectRegistry& objects, const ObjectAccessContext& access,
                                        ObjectHandle handle, ControlPatch& patch) noexcept {
            return objects
                .SetElementReference(access, handle, patch.inputs, 0, patch.inputs[0].custom.asset,
                                     asset)
                .IsOk();
        });
    };
    REQUIRE(connect(RepresentativeOf(scene.Packages(), ShapeId)));
    REQUIRE(scene.Curve() != nullptr);
    CHECK(scene.Curve()->Source()->IsReadOnly());
    String title(scene.allocator);
    REQUIRE(scene.View().ResolveDisplayText(scene.Curve()->Source()->Name(), title));
    CHECK(title.View() == "Bus (Unset): Normalized to Normalized, External Curve 'Shape'");
    CHECK(scene.View().HitTest(scene.At(0.0, 0.8)).IsKey());

    // 끌어도 연결된 곡선과 안의 곡선 모두 그대로다.
    const usize before = scene.Undos();
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(0.0, 0.8)));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(0.5, 0.1)));
    REQUIRE(scene.Send(ui::PointerEventType::Up, scene.At(0.5, 0.1)));
    CHECK(scene.Undos() == before && scene.Stored().Size() == 3);
    CHECK(scene.View().HitTest(scene.At(0.0, 0.8)).IsKey());

    // 끊으면 안의 곡선으로 돌아와 다시 고친다.
    REQUIRE(connect(ObjectHandle{}));
    CHECK(!scene.Curve()->Source()->IsReadOnly());
    CHECK(scene.View().HitTest(scene.At(0.5, 0.5)).IsKey());
}

TEST(EditorAudio_ControlPatchCurveSwitchesWithTheKind) {
    CurveScene scene("PatchCurveKind", "PatchCurveKindEngine");
    REQUIRE(scene.opened);
    const auto setKind = [&](ControlCurveType kind) noexcept {
        return scene.EditInputs([kind](ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                                       ControlPatch& patch) noexcept {
            patch.inputs[0].curve = kind;
            return true;
        });
    };
    CHECK(scene.Chart(0).GetVisibility() == ui::Visibility::Collapsed);
    REQUIRE(setKind(ControlCurveType::Exp));
    CHECK(scene.Curve() == nullptr && scene.curves->IsDrawn(0));
    CHECK(scene.Chart(0).GetVisibility() == ui::Visibility::Visible);
    REQUIRE(setKind(ControlCurveType::Custom));
    REQUIRE(scene.Curve() != nullptr);
    CHECK(scene.curves->IsDrawn(0) && scene.Stored().Size() == 3);

    // 끄는 중에 다른 길로 종류가 바뀌면 그 끌기를 취소한다. inputs는 끌기 앞의 값이 된다.
    const usize before = scene.Undos();
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(0.5, 0.5)));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(0.6, 0.9)));
    REQUIRE(scene.preview.sounds.Write<ControlPatch>(
        ControlPatchId, [](ObjectRegistry&, ObjectHandle, ControlPatch& patch) noexcept {
            patch.inputs[0].curve = ControlCurveType::Exp;
            return true;
        }));
    REQUIRE(scene.Step());
    CHECK(scene.IsIdle() && scene.Undos() == before);
    REQUIRE(scene.Step());
    REQUIRE(scene.Curve() != nullptr);
    CHECK(scene.Stored()[Middle].time == 0.5f && scene.Stored()[Middle].value == 0.5f);
}

// 다음 프레임 전에 다른 길로 입력이 바뀐 자리의 편집은 기록도 남기지 않는다.
TEST(EditorAudio_ControlPatchCurveDropsStaleEdits) {
    CurveScene scene("PatchCurveStale", "PatchCurveStaleEngine");
    REQUIRE(scene.opened && scene.SelectKey(Middle));
    const usize before = scene.Undos();
    REQUIRE(scene.preview.sounds.Write<ControlPatch>(
        ControlPatchId, [](ObjectRegistry&, ObjectHandle, ControlPatch& patch) noexcept {
            patch.inputs[0].curve = ControlCurveType::Exp;
            return true;
        }));
    REQUIRE(scene.View().SetSelectedValue(0.9));
    CHECK(scene.Undos() == before && scene.IsIdle());
    CHECK(scene.Stored()[Middle].value == 0.5f);
    REQUIRE(scene.Step());
    CHECK(scene.Curve() == nullptr && scene.curves->IsDrawn(0));
}

// 끝에 있는 키를 더 옮기려 해도 바뀐 것 없는 되돌리기가 생기지 않는다.
TEST(EditorAudio_ControlPatchCurveKeepsNoEmptyUndo) {
    CurveScene scene("PatchCurveEmpty", "PatchCurveEmptyEngine");
    REQUIRE(scene.opened && scene.SelectKey(2));
    const usize before = scene.Undos();
    REQUIRE(scene.View().NudgeSelected(1) && scene.Step());
    REQUIRE(scene.View().SetSelectedTime(5) && scene.Step());
    CHECK(scene.Undos() == before && scene.IsIdle());
    CHECK(scene.Stored()[2].time == 1.0f);
}

// 끄는 동안의 되돌리기는 거절되고 끌기는 이어진다.
TEST(EditorAudio_ControlPatchCurveUndoWhileDraggingIsRefused) {
    CurveScene scene("PatchCurveBusy", "PatchCurveBusyEngine");
    REQUIRE(scene.opened);
    const usize before = scene.Undos();
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(0.5, 0.5)));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(0.6, 0.9)));
    CHECK(!scene.Undo(ControlPatchId));
    REQUIRE(scene.Send(ui::PointerEventType::Up, scene.At(0.6, 0.9)));
    CHECK(scene.Undos() == before + 1 && scene.IsIdle());
    CHECK(Near(scene.Stored()[Middle].time, 0.6) && Near(scene.Stored()[Middle].value, 0.9));
}

TEST(EditorAudio_ControlPatchCurveCloseWhileDragging) {
    CurveScene scene("PatchCurveClose", "PatchCurveCloseEngine");
    REQUIRE(scene.opened);
    const usize before = scene.Undos();
    // 셸이 요소를 창보다 오래 쥔 것이다.
    const SharedPtr<ui::CurveView> view = scene.Curve()->View();
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(0.5, 0.5)));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(0.6, 0.9)));
    CHECK(!scene.IsIdle());
    scene.content.release.Execute();
    CHECK(scene.IsIdle() && scene.Undos() == before);
    CHECK(scene.Stored()[Middle].time == 0.5f && scene.Stored()[Middle].value == 0.5f);
    CHECK(view->CurveCount() == 0 && !view->IsDraggingKeys());
    REQUIRE(scene.Paint());
    scene.editor.Tick();
    CHECK(scene.Stored().Size() == 3);
}

} // namespace control_patch_curve_editor_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
