#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialNodeControls.h"

#include "../EditorMaterialLog.h"
#include "MaterialGraphEdit.h"
#include "MaterialNodeDraft.h"
#include "MaterialOperatorEdit.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <Localization/Loc.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/Nodes/Math/MathNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Math/MathNodeEnums.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/EditorDisplayText.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace {

using material::ConvertValueType;
using material::OperatorKind;
using nodegraph::PinDirection;

constexpr TextLiteral AddPinTitle = Loc("MaterialEditor.NodeControls.AddPin", "Add Pin");
constexpr TextLiteral ChangeOperatorTitle =
    Loc("MaterialEditor.NodeControls.ChangeOperator", "Change Operator Kind");

} // namespace

MaterialNodeControls::MaterialNodeControls(Allocator& allocator,
                                           const material::MaterialNodeCatalog& catalog,
                                           WeakPtr<GraphCanvas> canvas) noexcept
    : allocator_(allocator), catalog_(catalog), canvas_(Move(canvas)) {
}

GraphNodeControlSet
MaterialNodeControls::ControlsOf(const nodegraph::GraphReadView&,
                                 const nodegraph::GraphNode& node) const noexcept {
    const material::MaterialNodeDefinition* definition = catalog_.Find(node.type);
    if (definition == nullptr) {
        return {};
    }

    const bool isOperator = definition->type == MaterialOperatorNodeType;
    if (!isOperator && !(definition->type == MaterialConvertNodeType)) {
        return {};
    }

    const auto adding = [&](PinDirection direction) noexcept {
        if (!CanAddMaterialPin(allocator_, catalog_, node, direction)) {
            return GraphNodeControl::None;
        }

        return isOperator ? GraphNodeControl::Press : GraphNodeControl::Menu;
    };
    return {.addInput = adding(PinDirection::Input),
            .addOutput = adding(PinDirection::Output),
            .title = isOperator ? GraphNodeControl::Menu : GraphNodeControl::None};
}

template <typename Build>
void MaterialNodeControls::Edit(const TextLiteral& title, StringView what,
                                Build&& build) const noexcept {
    const SharedPtr<GraphViewModel> model = EditableMaterialGraph(canvas_);
    if (!model) {
        return;
    }

    nodegraph::GraphCommandList list(allocator_);
    const Result<void> built = ReadMaterialGraph(
        canvas_, catalog_, allocator_,
        [&](const MaterialGraphEditContext& context) noexcept { return build(context, list); });
    if (!built) {
        Log::Error(LogEditorMaterial, "The material graph could not {What} ({Error})", what,
                   ErrorCodeName(built.Error()));
        return;
    }

    if (list.Size() > 0) {
        (void)RunMaterialGraphEdit(*model, list, Text(title), what);
    }
}

void MaterialNodeControls::AddPin(Guid node, PinDirection direction,
                                  ConvertValueType type) const noexcept {
    Edit(AddPinTitle, "add a pin to a node",
         [&](const MaterialGraphEditContext& context, nodegraph::GraphCommandList& list) noexcept {
             return BuildAddMaterialPin(context, node, direction, type, list);
         });
}

void MaterialNodeControls::SetKind(Guid node, OperatorKind kind) const noexcept {
    Edit(ChangeOperatorTitle, "change the operation of a node",
         [&](const MaterialGraphEditContext& context, nodegraph::GraphCommandList& list) noexcept {
             return BuildMaterialOperatorKind(context, node, kind, list);
         });
}

void MaterialNodeControls::Press(Guid node, GraphNodeButton) noexcept {
    // 바로 하는 단추는 Operator의 Add Input뿐이다. 타입은 쓰이지 않는다.
    AddPin(node, PinDirection::Input, ConvertValueType::Scalar);
}

Result<void> MaterialNodeControls::FillMenu(Guid node, GraphNodeButton button,
                                            ui::MenuBuilder& menu) noexcept {
    if (button == GraphNodeButton::Menu) {
        return FillKinds(node, menu);
    }

    return FillTypes(
        node, button == GraphNodeButton::AddInput ? PinDirection::Input : PinDirection::Output,
        menu);
}

Result<void> MaterialNodeControls::FillKinds(Guid node, ui::MenuBuilder& menu) noexcept {
    OperatorKind current = OperatorKind::Add;
    const Result<void> read = ReadMaterialGraph(
        canvas_, catalog_, allocator_, [&](const MaterialGraphEditContext& context) noexcept {
            const nodegraph::GraphNode* found = FindMaterialNode(context, node);
            const Result<OperatorKind> kind =
                found != nullptr ? ReadMaterialOperatorKind(allocator_, catalog_, *found)
                                 : Result<OperatorKind>::Failure(ErrorCode::NotFound);
            current = kind ? kind.Value() : current;
            return kind ? Result<void>::Success() : Result<void>::Failure(kind.Error());
        });
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const EnumSchema& kinds = GeneratedType<OperatorKind>::Schema();
    for (usize index = 0; index < kinds.values.Size(); ++index) {
        auto name = EnumeratorDisplayName(kinds, index);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        const auto kind = static_cast<OperatorKind>(kinds.values[index].value);
        const bool isCurrent = kind == current;
        menu.AddEntry(name.Value(), {.execute = Delegate<void()>::CreateLambda(
                                         [this, node, kind]() noexcept { SetKind(node, kind); }),
                                     .isChecked = Delegate<bool()>::CreateLambda(
                                         [isCurrent]() noexcept { return isCurrent; }),
                                     .check = ui::MenuCheckKind::Radio});
    }

    return Result<void>::Success();
}

Result<void> MaterialNodeControls::FillTypes(Guid node, PinDirection direction,
                                             ui::MenuBuilder& menu) noexcept {
    const EnumSchema& types = GeneratedType<ConvertValueType>::Schema();
    for (usize index = 0; index < types.values.Size(); ++index) {
        auto name = EnumeratorDisplayName(types, index);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        const auto type = static_cast<ConvertValueType>(types.values[index].value);
        menu.AddEntry(name.Value(), {.execute = Delegate<void()>::CreateLambda(
                                         [this, node, direction, type]() noexcept {
                                             AddPin(node, direction, type);
                                         })});
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
