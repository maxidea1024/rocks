#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ControlPatchCurveTestSupport.h"

#include <EditorBackend/Transactions/UnrecordedEditScope.h>
#include <UiFramework/Menus/MenuRow.h>

// Patch 곡선을 손잡이·메뉴·가운데 단추로 고치는 시험과, 다른 트랜잭션이나 외부 곡선 연결과 겹친
// 편집의 시험이다(Docs/Design/AudioSystem 3.66.4·3.66.6절).
namespace control_patch_curve_gesture_tests_file {

using namespace rocks;
using namespace rocks::control_mix_test;

// 접선 0인 키의 손잡이가 키에서 떨어진 거리(픽셀)다.
constexpr Vec2 HandleOffset{60, 0};

struct GestureScene : CurveScene {
    using CurveScene::CurveScene;

    // 가운데 키를 접선 0의 곡선 보간으로 바꾸고 고른다. 앞 키도 곡선이어야 도착 손잡이가 있다.
    bool MakeCubic(CurveTangentMode mode) noexcept {
        return EditInputs([mode](ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                                 ControlPatch& patch) noexcept {
                   const TangentCurveKey keys[] = {{.time = 0.0f,
                                                    .value = 0.0f,
                                                    .interp = CurveInterp::Cubic,
                                                    .tangentMode = mode},
                                                   {.time = 0.5f,
                                                    .value = 0.5f,
                                                    .interp = CurveInterp::Cubic,
                                                    .tangentMode = mode},
                                                   {.time = 1.0f,
                                                    .value = 1.0f,
                                                    .interp = CurveInterp::Cubic,
                                                    .tangentMode = mode}};
                   return patch.inputs[0].custom.curve.TrySetKeys(keys).IsOk();
               }) &&
               SelectKey(Middle);
    }

    // 가운데 키의 손잡이 자리다.
    Vec2 Handle(ui::CurveKeyPart part) const noexcept {
        const Vec2 key = View().Space().ToPixel(0.5, 0.5);
        return View().GetGeometry().render.Apply(
            part == ui::CurveKeyPart::Arrive ? key - HandleOffset : key + HandleOffset);
    }

    static ui::MenuRow* FindRow(ui::Element& element, StringView label) noexcept {
        if (auto* row = ui::ElementCast<ui::MenuRow>(&element)) {
            return row->LabelText() == label ? row : nullptr;
        }

        for (usize at = 0; at < element.ChildCount(); ++at) {
            if (ui::MenuRow* row = FindRow(*element.ChildAt(at), label)) {
                return row;
            }
        }

        return nullptr;
    }

    // at을 오른쪽으로 눌러 연 메뉴에서 label을 고른다.
    bool Choose(Vec2 at, StringView label) noexcept {
        if (!Send(ui::PointerEventType::Down, at, input::MouseButton::Right) ||
            !Send(ui::PointerEventType::Up, at, input::MouseButton::Right) ||
            View().ContextMenuContent() == nullptr) {
            return false;
        }

        ui::MenuRow* row = FindRow(*View().ContextMenuContent(), label);
        if (row == nullptr) {
            return false;
        }

        row->Invoke();
        return Step();
    }

    // at을 오른쪽으로 눌러 연 메뉴에서 하위 메뉴 parent의 label을 찾는다.
    ui::MenuRow* OpenSubMenu(Vec2 at, StringView parent, StringView label) noexcept {
        if (!Send(ui::PointerEventType::Down, at, input::MouseButton::Right) ||
            !Send(ui::PointerEventType::Up, at, input::MouseButton::Right) ||
            View().ContextMenuContent() == nullptr) {
            return nullptr;
        }

        ui::MenuRow* row = FindRow(*View().ContextMenuContent(), parent);
        if (row == nullptr) {
            return nullptr;
        }

        row->Invoke();
        return Step() && row->MenuContent() != nullptr ? FindRow(*row->MenuContent(), label)
                                                       : nullptr;
    }

    // 에셋이 가진 곡선이다.
    const TangentCurve* StoredCurve() noexcept {
        auto patch = editor::ReadAs<ControlPatch>(Packages().Registry(), Packages().Access(),
                                                  RepresentativeOf(Packages(), ControlPatchId));
        return patch && patch.Value() != nullptr ? &patch.Value()->inputs[0].custom.curve : nullptr;
    }

    bool IsUntouched() noexcept {
        const Span<const TangentCurveKey> keys = Stored();
        return keys.Size() == 3 && keys[Middle].time == 0.5f && keys[Middle].value == 0.5f;
    }
};

TEST(EditorAudio_ControlPatchCurveTangentDragIsOneUndo) {
    GestureScene scene("PatchCurveTangent", "PatchCurveTangentEngine");
    REQUIRE(scene.opened && scene.MakeCubic(CurveTangentMode::User));
    const usize before = scene.Undos();
    const Vec2 leave = scene.Handle(ui::CurveKeyPart::Leave);
    REQUIRE(scene.View().HitTest(leave).part == ui::CurveKeyPart::Leave);
    REQUIRE(scene.Send(ui::PointerEventType::Down, leave));
    REQUIRE(scene.Send(ui::PointerEventType::Move, leave + Vec2(0, -20)));
    // 끄는 동안에도 에셋에 쓴다. 위로 끌면 기울기가 커진다.
    const float during = scene.Stored()[Middle].leaveTangent;
    CHECK(during > 0.0f && !scene.IsIdle());
    REQUIRE(scene.Send(ui::PointerEventType::Move, leave + Vec2(0, -40)));
    REQUIRE(scene.Send(ui::PointerEventType::Up, leave + Vec2(0, -40)));
    const TangentCurveKey dragged = scene.Stored()[Middle];
    CHECK(dragged.leaveTangent > during && dragged.arriveTangent == dragged.leaveTangent);
    CHECK(scene.IsUntouched());
    CHECK(scene.Undos() == before + 1 && scene.IsIdle());
    CHECK(scene.Document().History().NextUndoTitle() == "Edit Tangents");

    REQUIRE(scene.Undo(ControlPatchId) && scene.Step());
    CHECK(scene.Stored()[Middle].leaveTangent == 0.0f &&
          scene.Stored()[Middle].arriveTangent == 0.0f);
    REQUIRE(scene.Redo());
    CHECK(scene.Stored()[Middle].leaveTangent == dragged.leaveTangent);
}

// 꺾은 접선은 끈 쪽만 에셋에서 바뀌고, 취소하면 처음 값이다.
TEST(EditorAudio_ControlPatchCurveBrokenTangentAndCancel) {
    GestureScene scene("PatchCurveBreak", "PatchCurveBreakEngine");
    REQUIRE(scene.opened && scene.MakeCubic(CurveTangentMode::Break));
    const usize before = scene.Undos();
    const Vec2 arrive = scene.Handle(ui::CurveKeyPart::Arrive);
    REQUIRE(scene.View().HitTest(arrive).part == ui::CurveKeyPart::Arrive);
    REQUIRE(scene.Send(ui::PointerEventType::Down, arrive));
    REQUIRE(scene.Send(ui::PointerEventType::Move, arrive + Vec2(0, 30)));
    CHECK(scene.Stored()[Middle].arriveTangent > 0.0f &&
          scene.Stored()[Middle].leaveTangent == 0.0f);
    REQUIRE(scene.Press(input::Key::Escape));
    CHECK(scene.Stored()[Middle].arriveTangent == 0.0f &&
          scene.Stored()[Middle].leaveTangent == 0.0f);
    CHECK(scene.Undos() == before && scene.IsIdle());
    REQUIRE(scene.Send(ui::PointerEventType::Up, arrive + Vec2(0, 30)));

    REQUIRE(scene.Send(ui::PointerEventType::Down, arrive));
    REQUIRE(scene.Send(ui::PointerEventType::Move, arrive + Vec2(0, 30)));
    REQUIRE(scene.Send(ui::PointerEventType::Up, arrive + Vec2(0, 30)));
    CHECK(scene.Stored()[Middle].arriveTangent > 0.0f &&
          scene.Stored()[Middle].leaveTangent == 0.0f);
    CHECK(scene.Undos() == before + 1 && scene.IsIdle());
}

TEST(EditorAudio_ControlPatchCurveMenuWritesTheAsset) {
    GestureScene scene("PatchCurveMenu", "PatchCurveMenuEngine");
    REQUIRE(scene.opened);
    const usize before = scene.Undos();
    REQUIRE(scene.Choose(scene.At(0.5, 0.5), "Constant"));
    CHECK(scene.Stored()[Middle].interp == CurveInterp::Constant);
    CHECK(scene.Undos() == before + 1 && scene.IsIdle());
    CHECK(scene.Document().History().NextUndoTitle() == "Set Key Interpolation");
    REQUIRE(scene.Choose(scene.At(0.5, 0.5), "Break"));
    CHECK(scene.Stored()[Middle].interp == CurveInterp::Cubic &&
          scene.Stored()[Middle].tangentMode == CurveTangentMode::Break);
    REQUIRE(scene.Undo(ControlPatchId) && scene.Step());
    CHECK(scene.Stored()[Middle].interp == CurveInterp::Constant);

    // 곡선 위의 메뉴는 누른 시간에 키를 넣는다.
    REQUIRE(scene.Undo(ControlPatchId) && scene.Step());
    REQUIRE(scene.Choose(scene.At(0.25, 0.25), "Add Key"));
    REQUIRE(scene.Stored().Size() == 4);
    CHECK(Near(scene.Stored()[1].time, 0.25, 0.01) && Near(scene.Stored()[1].value, 0.25, 0.01));
    CHECK(scene.Undos() == before + 1 && scene.IsIdle());

    REQUIRE(scene.Choose(scene.At(0.5, 0.5), "Delete"));
    REQUIRE(scene.Stored().Size() == 3);
    CHECK(Near(scene.Stored()[1].time, 0.25, 0.01) && scene.Undos() == before + 2);
}

// 키 밖의 모양은 키 편집과 다른 길로 쓴다. 그것도 에셋에 쓰이고 되돌리기는 하나다.
TEST(EditorAudio_ControlPatchCurveExtrapolationWritesTheAsset) {
    GestureScene scene("PatchCurveExtrapolation", "PatchCurveExtrapolationEngine");
    REQUIRE(scene.opened);
    const auto after = [&]() noexcept -> CurveExtrapolation {
        auto patch =
            editor::ReadAs<ControlPatch>(scene.Packages().Registry(), scene.Packages().Access(),
                                         RepresentativeOf(scene.Packages(), ControlPatchId));
        CHECK(patch && patch.Value() != nullptr);
        return patch.Value()->inputs[0].custom.curve.postExtrapolation;
    };
    const usize before = scene.Undos();
    const CurveExtrapolation first = after();
    REQUIRE(first != CurveExtrapolation::Linear);
    REQUIRE(scene.View().SetExtrapolation(ui::CurveSide::After, CurveExtrapolation::Linear,
                                          scene.Curve()->Curve()) &&
            scene.Step());
    CHECK(after() == CurveExtrapolation::Linear && scene.IsUntouched());
    CHECK(scene.Undos() == before + 1 && scene.IsIdle());
    REQUIRE(scene.Undo(ControlPatchId) && scene.Step());
    CHECK(after() == first);
}

// 키 밖의 모양은 하위 메뉴에서 고른다. 누른 쪽만 바뀌고, 다시 열면 고른 값에 표시가 있다.
TEST(EditorAudio_ControlPatchCurveExtrapolationMenu) {
    GestureScene scene("PatchCurveInfinity", "PatchCurveInfinityEngine");
    REQUIRE(scene.opened && scene.StoredCurve() != nullptr);
    const Vec2 onCurve = scene.At(0.25, 0.25);
    const usize undos = scene.Undos();
    const CurveExtrapolation before = scene.StoredCurve()->preExtrapolation;
    const CurveExtrapolation after = scene.StoredCurve()->postExtrapolation;
    REQUIRE(before != CurveExtrapolation::Oscillate && after != CurveExtrapolation::Linear);

    ui::MenuRow* row = scene.OpenSubMenu(onCurve, "Post-Infinity", "Linear");
    REQUIRE(row != nullptr);
    CHECK(!row->IsChecked());
    row->Invoke();
    REQUIRE(scene.Step());
    CHECK(scene.View().ContextMenuContent() == nullptr);
    CHECK(scene.StoredCurve()->postExtrapolation == CurveExtrapolation::Linear &&
          scene.StoredCurve()->preExtrapolation == before);
    CHECK(scene.Undos() == undos + 1 && scene.IsIdle() && scene.IsUntouched());

    row = scene.OpenSubMenu(onCurve, "Pre-Infinity", "Oscillate (Ping Pong)");
    REQUIRE(row != nullptr);
    row->Invoke();
    REQUIRE(scene.Step());
    CHECK(scene.StoredCurve()->preExtrapolation == CurveExtrapolation::Oscillate &&
          scene.StoredCurve()->postExtrapolation == CurveExtrapolation::Linear);
    CHECK(scene.Undos() == undos + 2 && scene.IsIdle());

    row = scene.OpenSubMenu(onCurve, "Post-Infinity", "Linear");
    REQUIRE(row != nullptr);
    CHECK(row->IsChecked());
    REQUIRE(scene.Press(input::Key::Escape) && scene.Press(input::Key::Escape));
    REQUIRE(scene.Undo(ControlPatchId) && scene.Undo(ControlPatchId) && scene.Step());
    CHECK(scene.StoredCurve()->preExtrapolation == before &&
          scene.StoredCurve()->postExtrapolation == after);
}

// 가운데 단추로 넣고 이어 끈 키는 넣기와 옮기기가 한 묶음이다. 취소하면 넣은 키도 없다.
TEST(EditorAudio_ControlPatchCurveMiddleDragCancel) {
    GestureScene scene("PatchCurveMiddle", "PatchCurveMiddleEngine");
    REQUIRE(scene.opened);
    const usize before = scene.Undos();
    constexpr input::MouseButton Button = input::MouseButton::Middle;
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(0.25, 0.25), Button));
    CHECK(scene.Stored().Size() == 4 && !scene.IsIdle());
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(0.3, 0.8), Button));
    REQUIRE(scene.Stored().Size() == 4);
    CHECK(Near(scene.Stored()[1].time, 0.3, 0.01) && Near(scene.Stored()[1].value, 0.8, 0.01));
    REQUIRE(scene.Press(input::Key::Escape));
    CHECK(scene.IsUntouched() && scene.Undos() == before && scene.IsIdle());
    REQUIRE(scene.Send(ui::PointerEventType::Up, scene.At(0.3, 0.8), Button));
    CHECK(scene.IsUntouched() && scene.Undos() == before);

    // 끌지 않고 누른 채 취소해도 같다.
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(0.25, 0.25), Button));
    REQUIRE(scene.Press(input::Key::Escape));
    CHECK(scene.IsUntouched() && scene.Undos() == before && scene.IsIdle());
    REQUIRE(scene.Send(ui::PointerEventType::Up, scene.At(0.25, 0.25), Button));

    // 끝까지 끌면 되돌리기 하나다.
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(0.25, 0.25), Button));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(0.3, 0.8), Button));
    REQUIRE(scene.Send(ui::PointerEventType::Up, scene.At(0.3, 0.8), Button));
    REQUIRE(scene.Stored().Size() == 4);
    CHECK(Near(scene.Stored()[1].time, 0.3, 0.01) && Near(scene.Stored()[1].value, 0.8, 0.01));
    CHECK(scene.Undos() == before + 1 && scene.IsIdle());
    CHECK(scene.Document().History().NextUndoTitle() == "Add Key");
    REQUIRE(scene.Undo(ControlPatchId) && scene.Step());
    CHECK(scene.IsUntouched());
}

TEST(EditorAudio_ControlPatchCurveCloseWhileMiddleDragging) {
    GestureScene scene("PatchCurveMiddleClose", "PatchCurveMiddleCloseEngine");
    REQUIRE(scene.opened);
    const usize before = scene.Undos();
    constexpr input::MouseButton Button = input::MouseButton::Middle;
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(0.25, 0.25), Button));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(0.3, 0.8), Button));
    CHECK(!scene.IsIdle());
    scene.content.release.Execute();
    CHECK(scene.IsUntouched() && scene.IsIdle() && scene.Undos() == before);
    REQUIRE(scene.Paint());
}

// 바깥에서 연 트랜잭션 안의 편집은 그 안에 든다. 취소는 자기 것만 되돌리고 바깥을 닫지 않는다.
TEST(EditorAudio_ControlPatchCurveInsideAnotherTransaction) {
    GestureScene scene("PatchCurveOuter", "PatchCurveOuterEngine");
    REQUIRE(scene.opened);
    const usize before = scene.Undos();
    const editor::CommandResult outer =
        scene.edits.BeginTransaction(scene.HeaderOf(scene.Document()), "Outer");
    REQUIRE(outer.IsSuccess());
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(0.5, 0.5)));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(0.6, 0.7)));
    REQUIRE(scene.Send(ui::PointerEventType::Up, scene.At(0.6, 0.7)));
    CHECK(scene.Document().History().Depth() == 1);
    CHECK(Near(scene.Stored()[Middle].time, 0.6) && Near(scene.Stored()[Middle].value, 0.7));

    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(0.6, 0.7)));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(0.8, 0.1)));
    CHECK(Near(scene.Stored()[Middle].time, 0.8));
    REQUIRE(scene.Press(input::Key::Escape));
    REQUIRE(scene.Send(ui::PointerEventType::Up, scene.At(0.8, 0.1)));
    CHECK(scene.Document().History().Depth() == 1);
    CHECK(Near(scene.Stored()[Middle].time, 0.6) && Near(scene.Stored()[Middle].value, 0.7));

    editor::CommandHeader header = scene.HeaderOf(scene.Document());
    header.transactionId = outer.transactionId;
    REQUIRE(scene.edits.EndTransaction(header).IsSuccess());
    CHECK(scene.Undos() == before + 1 && scene.IsIdle());
    CHECK(scene.Document().History().NextUndoTitle() == "Outer");
    REQUIRE(scene.Undo(ControlPatchId) && scene.Step());
    CHECK(scene.IsUntouched());
}

// 바깥 묶음 안에서 (0.6, 0.9)까지 끈 장면이다. 끄는 도중에 쓸 수 없게 되면 처음 값도 쓸 수 없어
// 끌던 값이 바깥 묶음에 남는다. 바깥 묶음을 취소하거나, 닫고 되돌리면 처음 값이다.
struct OuterScene : GestureScene {
    using GestureScene::GestureScene;

    bool DragInside() noexcept {
        // 칸이 차트에서 곡선 화면으로 돌아왔으면 한 번 더 그려야 자리가 잡힌다.
        if (!Step() || !Step() || !IsUntouched()) {
            return false;
        }

        undos = Undos();
        // 끄는 동안 화면이 없어질 수 있어 자리를 먼저 적는다.
        release = At(0.7, 0.2);
        outer = edits.BeginTransaction(HeaderOf(Document()), "Outer");
        return outer.IsSuccess() && Send(ui::PointerEventType::Down, At(0.5, 0.5)) &&
               Send(ui::PointerEventType::Move, At(0.6, 0.9)) && IsDragged() &&
               Document().History().Depth() == 2;
    }

    // 조금 더 끌고 놓는다. 이제는 쓰지 않는다.
    bool Release() noexcept {
        return Send(ui::PointerEventType::Move, release) && Send(ui::PointerEventType::Up, release);
    }

    bool IsDragged() noexcept {
        const Span<const TangentCurveKey> keys = Stored();
        return keys.Size() == 3 && Near(keys[Middle].time, 0.6) && Near(keys[Middle].value, 0.9);
    }

    // 끌기의 묶음만 닫히고 바깥 묶음은 열려 있는지다.
    bool IsOnlyOuterOpen() noexcept {
        return Document().History().Depth() == 1 && Undos() == undos;
    }

    bool CancelOuter() noexcept {
        return edits.CancelTransaction(OuterHeader()).IsSuccess() && Step() && IsIdle() &&
               Undos() == undos;
    }

    bool EndOuter() noexcept {
        return edits.EndTransaction(OuterHeader()).IsSuccess() && Step() && IsIdle() &&
               Undos() == undos + 1 && Document().History().NextUndoTitle() == "Outer";
    }

    editor::CommandHeader OuterHeader() noexcept {
        editor::CommandHeader header = HeaderOf(Document());
        header.transactionId = outer.transactionId;
        return header;
    }

    // 묶음을 거치지 않고 patch를 바꾼다.
    template <class Fill>
    bool WritePatch(const Fill& fill) noexcept {
        return preview.sounds.Write<ControlPatch>(ControlPatchId, fill) && Step();
    }

    editor::CommandResult outer;
    Vec2 release;
    usize undos = 0;
};

TEST(EditorAudio_ControlPatchCurveReadOnlyInsideOuter) {
    OuterScene scene("PatchCurveOuterReadOnly", "PatchCurveOuterReadOnlyEngine");
    REQUIRE(scene.opened && scene.DragInside());
    scene.Document().SetReadOnly(true);
    REQUIRE(scene.Step() && scene.Release());
    CHECK(scene.IsDragged() && scene.IsOnlyOuterOpen());
    // 화면도 에셋에 남은 값을 보인다.
    REQUIRE(scene.Step());
    CHECK(scene.View().HitTest(scene.At(0.6, 0.9)).IsKey());
    REQUIRE(scene.CancelOuter());
    CHECK(scene.IsUntouched());
    scene.Document().SetReadOnly(false);

    REQUIRE(scene.DragInside());
    scene.Document().SetReadOnly(true);
    REQUIRE(scene.Step() && scene.Release() && scene.EndOuter());
    // 읽기 전용이 풀려야 되돌릴 수 있다.
    CHECK(!scene.Undo(ControlPatchId) && scene.IsDragged());
    scene.Document().SetReadOnly(false);
    REQUIRE(scene.Undo(ControlPatchId) && scene.Step());
    CHECK(scene.IsUntouched());
}

TEST(EditorAudio_ControlPatchCurveConnectedInsideOuter) {
    OuterScene scene("PatchCurveOuterConnect", "PatchCurveOuterConnectEngine");
    REQUIRE(scene.opened && scene.OpenShape());
    const ObjectHandle shape = RepresentativeOf(scene.Packages(), ShapeId);
    const ObjectAccessContext access = scene.Packages().Access();
    const auto connect = [&](ObjectRegistry& objects, ObjectHandle handle,
                             ControlPatch& patch) noexcept {
        return objects
            .SetElementReference(access, handle, patch.inputs, 0, patch.inputs[0].custom.asset,
                                 shape)
            .IsOk();
    };
    REQUIRE(scene.DragInside() && scene.WritePatch(connect) && scene.Release());
    CHECK(scene.IsDragged() && scene.IsOnlyOuterOpen());
    REQUIRE(scene.Step());
    CHECK(scene.Curve()->Source()->IsReadOnly());
    REQUIRE(scene.CancelOuter());
    CHECK(scene.IsUntouched() && !scene.Curve()->Source()->IsReadOnly());

    REQUIRE(scene.DragInside() && scene.WritePatch(connect) && scene.Release());
    REQUIRE(scene.EndOuter());
    CHECK(scene.IsDragged());
    REQUIRE(scene.Undo(ControlPatchId) && scene.Step());
    CHECK(scene.IsUntouched() && !scene.Curve()->Source()->IsReadOnly());
}

// 종류가 바뀌면 곡선 화면이 없어지며 끌기가 끝난다.
TEST(EditorAudio_ControlPatchCurveKindChangedInsideOuter) {
    OuterScene scene("PatchCurveOuterKind", "PatchCurveOuterKindEngine");
    REQUIRE(scene.opened);
    const auto change = [](ObjectRegistry&, ObjectHandle, ControlPatch& patch) noexcept {
        patch.inputs[0].curve = ControlCurveType::Linear;
        return true;
    };
    REQUIRE(scene.DragInside() && scene.WritePatch(change));
    CHECK(scene.Curve() == nullptr && scene.IsDragged() && scene.IsOnlyOuterOpen());
    REQUIRE(scene.Release());
    CHECK(scene.IsDragged() && scene.IsOnlyOuterOpen());
    REQUIRE(scene.CancelOuter());
    REQUIRE(scene.Curve() != nullptr);
    CHECK(scene.IsUntouched());

    REQUIRE(scene.DragInside() && scene.WritePatch(change) && scene.Release());
    REQUIRE(scene.EndOuter());
    CHECK(scene.Curve() == nullptr && scene.IsDragged());
    REQUIRE(scene.Undo(ControlPatchId) && scene.Step());
    CHECK(scene.Curve() != nullptr && scene.IsUntouched());
}

TEST(EditorAudio_ControlPatchCurveInputRemovedInsideOuter) {
    OuterScene scene("PatchCurveOuterRemove", "PatchCurveOuterRemoveEngine");
    REQUIRE(scene.opened);
    const ObjectAccessContext access = scene.Packages().Access();
    const auto remove = [&](ObjectRegistry& objects, ObjectHandle handle,
                            ControlPatch& patch) noexcept {
        return objects.RemoveElementAt(access, handle, patch.inputs, 0).IsOk();
    };
    REQUIRE(scene.DragInside() && scene.WritePatch(remove));
    CHECK(scene.curves->Count() == 0 && scene.IsOnlyOuterOpen());
    REQUIRE(scene.Release());
    CHECK(scene.IsOnlyOuterOpen());
    REQUIRE(scene.CancelOuter());
    REQUIRE(scene.curves->Count() == 1 && scene.Curve() != nullptr);
    CHECK(scene.IsUntouched());

    REQUIRE(scene.DragInside() && scene.WritePatch(remove) && scene.Release());
    REQUIRE(scene.EndOuter());
    CHECK(scene.curves->Count() == 0);
    REQUIRE(scene.Undo(ControlPatchId) && scene.Step());
    REQUIRE(scene.curves->Count() == 1 && scene.Curve() != nullptr);
    CHECK(scene.IsUntouched());
}

// 묶음을 열지 못하면 에셋에 쓰지 않고, 화면은 에셋 값으로 돌아온다.
TEST(EditorAudio_ControlPatchCurveRefusedStart) {
    GestureScene scene("PatchCurveRefused", "PatchCurveRefusedEngine");
    REQUIRE(scene.opened);
    const usize before = scene.Undos();
    {
        auto busy = scene.Document().History().BeginUnrecorded();
        REQUIRE(busy);
        CHECK(
            !scene.edits.BeginTransaction(scene.HeaderOf(scene.Document()), "Refused").IsSuccess());
        REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(0.5, 0.5)));
        REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(0.6, 0.9)));
        CHECK(scene.View().IsDraggingKeys() && scene.IsIdle() && scene.IsUntouched());
        REQUIRE(scene.Send(ui::PointerEventType::Up, scene.At(0.6, 0.9)));
    }

    REQUIRE(scene.Step());
    CHECK(scene.IsUntouched() && scene.Undos() == before && scene.IsIdle());
    CHECK(scene.View().HitTest(scene.At(0.5, 0.5)).IsKey());
    CHECK(!scene.View().HitTest(scene.At(0.6, 0.9)).IsKey());

    // 다음 편집은 다시 된다.
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(0.5, 0.5)));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(0.6, 0.9)));
    REQUIRE(scene.Send(ui::PointerEventType::Up, scene.At(0.6, 0.9)));
    CHECK(Near(scene.Stored()[Middle].value, 0.9) && scene.Undos() == before + 1);
}

// 끄는 중에 외부 곡선이 연결되면 더 쓰지 않고, 놓을 때 취소한다. inputs는 끌기 앞의 값이 된다.
TEST(EditorAudio_ControlPatchCurveConnectedWhileDragging) {
    GestureScene scene("PatchCurveConnect", "PatchCurveConnectEngine");
    REQUIRE(scene.opened && scene.OpenShape());
    const usize before = scene.Undos();
    REQUIRE(scene.Send(ui::PointerEventType::Down, scene.At(0.5, 0.5)));
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(0.6, 0.9)));
    const ObjectHandle shape = RepresentativeOf(scene.Packages(), ShapeId);
    const ObjectAccessContext access = scene.Packages().Access();
    REQUIRE(scene.preview.sounds.Write<ControlPatch>(
        ControlPatchId,
        [&](ObjectRegistry& objects, ObjectHandle handle, ControlPatch& patch) noexcept {
            return objects
                .SetElementReference(access, handle, patch.inputs, 0, patch.inputs[0].custom.asset,
                                     shape)
                .IsOk();
        }));
    REQUIRE(scene.Step());
    REQUIRE(scene.Send(ui::PointerEventType::Move, scene.At(0.7, 0.2)));
    CHECK(Near(scene.Stored()[Middle].time, 0.6) && Near(scene.Stored()[Middle].value, 0.9));
    REQUIRE(scene.Send(ui::PointerEventType::Up, scene.At(0.7, 0.2)));
    CHECK(scene.IsIdle() && scene.Undos() == before && scene.IsUntouched());
    REQUIRE(scene.Step());
    REQUIRE(scene.Curve() != nullptr);
    CHECK(!scene.Curve()->Source()->IsReadOnly());
    CHECK(scene.View().HitTest(scene.At(0.5, 0.5)).IsKey());
}

} // namespace control_patch_curve_gesture_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
