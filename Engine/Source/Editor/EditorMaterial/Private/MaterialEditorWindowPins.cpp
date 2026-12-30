#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "MaterialPinPresenter.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <MaterialSchema/MaterialOutputPins.h>
#include <Object/PropertyPath.h>

// 결과 노드 핀 self-check다(Docs/Design/MaterialEditor 8.4절).
namespace rocks::editor {

namespace {

constexpr StringView MaterialPinsSelfCheckSlab = "Surface Slab";
constexpr StringView MaterialPinsSelfCheckAttributes = "traits.useMaterialAttributes";
constexpr StringView MaterialPinsSelfCheckCapture = "MaterialOutputPins.ppm";

} // namespace

CommandResult MaterialEditorWindow::WriteMaterialField(StringView field,
                                                       const FieldValue& value) noexcept {
    ObjectRegistry& objects = document_->History().Registry();
    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(objects, objects.OwnerAccess(), material_, field, path);
        !parsed) {
        return {.status = CommandStatus::Failed, .error = parsed.Error()};
    }

    CommandHeader header;
    header.document = document_->Id();
    header.expectedRevision = AnyRevision;
    const ObjectHandle targets[] = {material_};
    return edits_->SetProperty(header, targets, path.View(), value);
}

bool MaterialEditorWindow::ResultPinsFollowRules(Guid result) const noexcept {
    const GraphNodeElement* element = canvas_->FindNodeElement(result);
    if (element == nullptr) {
        return false;
    }

    usize visible = 0;
    for (const material::MaterialOutputPinInfo& info : material::MaterialOutputPins()) {
        const Name key = pins_->OutputKey(info.pin);
        bool present = false;
        for (const GraphNodePinContent& pin : element->Content().inputs) {
            present = present || pin.key == key;
        }

        const bool expected = pins_->Look(info.pin).visible;
        if (present != expected) {
            Log::Error(LogEditorMaterial, "The result node pin {Pin} is shown {Shown}, not {Rule}",
                       info.key, present, expected);
            return false;
        }

        visible += present ? 1u : 0u;
    }

    return visible > 0;
}

bool MaterialEditorWindow::SelfCheckOutputPins(const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound()) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "Material output pin self check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    using material::MaterialOutputPin;
    const Optional<GraphPinRef> input = ResultFirstInput();
    if (!expect(input.HasValue() && pins_ && document_ != nullptr && edits_ != nullptr,
                "the material graph has a result node and its settings")) {
        return false;
    }

    const Guid result = input->node;
    canvas_->ClearSelection();
    expect(context.drawFrames.Execute() && ResultPinsFollowRules(result),
           "the result node shows only the pins its settings use");

    const auto shows = [this](MaterialOutputPin pin) noexcept { return pins_->Look(pin).visible; };
    const GraphPinRef surface[] = {
        {result, pins_->OutputKey(MaterialOutputPin::Surface), nodegraph::PinDirection::Input}};
    // Surface가 이어진 채 열렸으면(엔진 기본 머티리얼) 끊어 새 머티리얼과 같은 핀으로 만든다. 그
    // 모양을 캡처하고, 끝에서 되돌린다.
    const bool unwired = shows(MaterialOutputPin::Surface) && !shows(MaterialOutputPin::BaseColor);
    if (unwired) {
        expect(canvas_->BreakPinLinks(surface[0]) && context.drawFrames.Execute() &&
                   shows(MaterialOutputPin::BaseColor) && ResultPinsFollowRules(result),
               "breaking the Surface link shows the material pins on the result node");
        if (context.capture.IsBound()) {
            const GraphViewTransform view = canvas_->View();
            expect(canvas_->FitAll() && context.drawFrames.Execute() &&
                       context.capture.Execute(MaterialPinsSelfCheckCapture),
                   "the result node pins can be captured");
            canvas_->SetView(view);
        }
    }

    // Surface를 이으면 재질 핀이 사라지고 undo 하나로 돌아온다.
    if (shows(MaterialOutputPin::Surface) && shows(MaterialOutputPin::BaseColor)) {
        if (expect(AddNodeFromMenu(surface, MaterialPinsSelfCheckSlab),
                   "a Surface Slab node can be wired to the result node")) {
            expect(context.drawFrames.Execute() && !shows(MaterialOutputPin::BaseColor) &&
                       shows(MaterialOutputPin::Surface) && ResultPinsFollowRules(result),
                   "a wired Surface hides Base Color on the result node");
            expect(canvas_->UndoEdit() && context.drawFrames.Execute() &&
                       shows(MaterialOutputPin::BaseColor) && ResultPinsFollowRules(result),
                   "one undo shows Base Color again");
        }

        canvas_->ClearSelection();
    }

    // Use Material Attributes를 켜면 Attributes 핀 하나로 바뀌고 undo 하나로 돌아온다.
    if (!shows(MaterialOutputPin::Attributes) && shows(MaterialOutputPin::BaseColor)) {
        FieldValue value(allocator_);
        value.kind = ValueKind::Bool;
        value.boolean = true;
        const CommandResult written = WriteMaterialField(MaterialPinsSelfCheckAttributes, value);
        // 후처리 머티리얼처럼 이 설정이 꺼져 있으면 켠 모양은 보지 않는다.
        const bool disabled = written.issue == CommandIssue::Disabled;
        expect(written.IsSuccess() || disabled, "Use Material Attributes can be turned on");
        if (written.IsSuccess()) {
            expect(context.drawFrames.Execute() && shows(MaterialOutputPin::Attributes) &&
                       !shows(MaterialOutputPin::BaseColor) && ResultPinsFollowRules(result),
                   "Use Material Attributes leaves the Attributes pin instead of Base Color");
            expect(canvas_->UndoEdit() && context.drawFrames.Execute() &&
                       !shows(MaterialOutputPin::Attributes) &&
                       shows(MaterialOutputPin::BaseColor) && ResultPinsFollowRules(result),
                   "one undo brings the material pins back");
        }
    }

    if (unwired) {
        expect(canvas_->UndoEdit() && context.drawFrames.Execute() &&
                   !shows(MaterialOutputPin::BaseColor) && ResultPinsFollowRules(result),
               "one undo wires the Surface again");
    }

    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
