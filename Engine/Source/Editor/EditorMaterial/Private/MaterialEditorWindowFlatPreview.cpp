#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "MaterialPinPresenter.h"
#include "NodePreviews/MaterialNodeViewing.h"
#include "Preview/MaterialPreview.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <GraphView/GraphCanvas.h>
#include <Material/Material.generated.h>
#include <MaterialSchema/MaterialOutputPins.h>
#include <RenderData/MaterialEnums.h>

// 평면 화면 self-check다(Docs/Design/MaterialEditor 12.5c절 ME6e).
namespace rocks::editor {

namespace {

constexpr StringView FlatCheckDomainField = "traits.domain";
constexpr StringView FlatCheckBlendField = "traits.blendMode";
constexpr StringView FlatCheckEngineDefaultField = "traits.engineDefaultMaterial";
// 정점 색(흰색)이 왼쪽에서 오른쪽으로 진해져 뒤의 배경이 비친다.
constexpr StringView FlatCheckColorNode = "Vertex Color";
constexpr StringView FlatCheckOpacityNode = "Texture Coordinate";
constexpr Vec2 FlatCheckColorPlace{-160, -160};
constexpr Vec2 FlatCheckOpacityPlace{-160, 160};

} // namespace

bool MaterialEditorWindow::SelfCheckFlatPreview(const PanelSelfCheckContext& context) noexcept {
    using material::MaterialOutputPin;
    if (!viewing_->IsAvailable() || !preview_->CanSelfCheck(context) || !preview_->Flat()) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "Material flat preview self check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    const Optional<GraphPinRef> input = ResultFirstInput();
    if (!expect(input.HasValue() && pins_ && edits_ != nullptr,
                "the material graph has a result node and its settings")) {
        return false;
    }

    // 되돌릴 편집의 수다.
    usize edits = 0;
    const auto done = [&edits](bool isDone) noexcept {
        edits += isDone ? 1u : 0u;
        return isDone;
    };
    const auto choose = [&]<class T>(StringView field, T chosen) noexcept {
        FieldValue value(allocator_);
        value.kind = ValueKind::Enum;
        value.type = GeneratedType<T>::Id();
        value.signedInteger = static_cast<int64>(chosen);
        const CommandResult written = WriteMaterialField(field, value);
        // 이미 그 값이면 되돌릴 것이 없다.
        (void)done(written.IsSuccess() && written.outcome.written > 0);
        return written.IsSuccess();
    };
    // 시험하는 에셋은 엔진 기본 머티리얼의 사본일 수 있다. 그 표지가 있으면 Surface가 아닌 도메인을
    // 쿠킹하지 않는다.
    const auto dropEngineDefault = [&]() noexcept {
        FieldValue value(allocator_);
        value.kind = ValueKind::Bool;
        value.boolean = false;
        const CommandResult written = WriteMaterialField(FlatCheckEngineDefaultField, value);
        (void)done(written.IsSuccess() && written.outcome.written > 0);
        return written.IsSuccess();
    };
    const auto pinOf = [&](MaterialOutputPin pin) noexcept {
        return GraphPinRef{input->node, pins_->OutputKey(pin), nodegraph::PinDirection::Input};
    };
    const auto wire = [&](MaterialOutputPin pin, StringView node, Vec2 place) noexcept {
        const GraphPinRef pins[] = {pinOf(pin)};
        return done(AddNodeFromMenu(pins, node, place));
    };

    canvas_->ClearSelection();
    const bool changed = expect(dropEngineDefault(), "the engine default mark can be removed") &&
                         expect(choose(FlatCheckDomainField, MaterialDomain::UserInterface),
                                "the domain can become User Interface") &&
                         expect(choose(FlatCheckBlendField, BlendMode::Translucent),
                                "the blend mode can become Translucent") &&
                         context.drawFrames.Execute();
    if (changed && pins_->Look(MaterialOutputPin::Surface).visible) {
        // 이어진 Surface는 나머지 핀을 가린다.
        (void)done(canvas_->BreakPinLinks(pinOf(MaterialOutputPin::Surface)));
    }

    const bool wired =
        changed && context.drawFrames.Execute() &&
        expect(wire(MaterialOutputPin::EmissiveColor, FlatCheckColorNode, FlatCheckColorPlace),
               "a node can be wired to the color") &&
        expect(wire(MaterialOutputPin::Opacity, FlatCheckOpacityNode, FlatCheckOpacityPlace),
               "a node can be wired to the opacity");
    if (expect(wired, "the material can become a translucent User Interface material")) {
        canvas_->ClearSelection();
        Update();
        expect(preview_->SelfCheckFlat(context),
               "the flat preview shows the material and its menu");
    }

    bool undone = true;
    for (; edits > 0; --edits) {
        undone = canvas_->UndoEdit() && undone;
    }

    expect(undone, "the material can be undone");
    Update();
    expect(preview_->SelfCheckPicture(context, {}, true) && !preview_->IsFlatShown(),
           "the preview goes back to the mesh");
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
