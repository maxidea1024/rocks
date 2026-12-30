#pragma once

#include "../Private/ControlPatchCurveEditor.h"
#include "../Private/EditorAssetRead.h"
#include "ControlPatchEditorTestSupport.h"

#include <Base/Compiler.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <ToolElements/Curves/CurveKeyFields.h>
#include <ToolElements/Curves/CurveSource.h>
#include <ToolElements/Curves/CurveView.h>
#include <UiFramework/Controls/EditableTextBox.h>

// Patch 곡선의 키 편집 시험이 함께 쓰는 장면이다(Docs/Design/AudioSystem 3.66절).
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::control_mix_test {

inline constexpr uint64 ShapeId = 3663;
// 가운데 키의 번호다.
inline constexpr usize Middle = 1;

inline bool Near(double value, double expected, double tolerance = 1e-4) noexcept {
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

    // (0, 0.8) (1, 0.2)인 커브 에셋 Shape를 만들어 연다. 외부 곡선으로 연결할 것이다.
    bool OpenShape() noexcept {
        return preview.sounds.Make<FloatCurveAsset>(
                   "/Game/Sounds/Shape", ShapeId,
                   [](ObjectRegistry&, ObjectHandle, FloatCurveAsset& shape) noexcept {
                       const TangentCurveKey keys[] = {
                           {.time = 0.0f, .value = 0.8f, .interp = CurveInterp::Linear},
                           {.time = 1.0f, .value = 0.2f, .interp = CurveInterp::Linear}};
                       return shape.curve.TrySetKeys(keys).IsOk();
                   }) &&
               Packages().Open(FixedId(ShapeId)).IsOk();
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

} // namespace rocks::control_mix_test

#endif // ROCKS_WITH_EDITOR_DATA
