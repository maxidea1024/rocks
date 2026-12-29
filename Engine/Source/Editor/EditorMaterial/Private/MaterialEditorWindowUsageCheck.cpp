#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "Instances/MaterialCheckGrid.h"
#include "MaterialUsageLayout.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <GraphView/GraphCanvas.h>
#include <Material/Material.generated.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Object/ObjectRegistry.h>
#include <RenderData/MaterialEnums.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>

// Details의 Usage 줄 self-check다(Docs/Design/MaterialEditor 7.6절 MED121).
namespace rocks::editor {

namespace {

constexpr StringView UsageCheckSearch = "Used with";
constexpr StringView UsageCheckRow = "Used with Spline Mesh";
constexpr StringView UsageCheckStaticRow = "Used with Static Mesh";
constexpr StringView UsageCheckDomainField = "traits.domain";
constexpr StringView UsageCheckCapture = "MaterialUsages.ppm";

} // namespace

bool MaterialEditorWindow::SelfCheckUsages(const PanelSelfCheckContext& context) noexcept {
    if (IsFunctionWindow() || !context.drawFrames.IsBound() || !context.capture.IsBound()) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "Material usage self check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    // 고른 노드가 없으면 Details는 머티리얼이다.
    canvas_->ClearSelection();
    FlushDetails();
    ui::PropertyGrid* grid = details_.element ? FindCheckGrid(*details_.element) : nullptr;
    auto splineMesh =
        document_->History().Registry().Names()->TryIntern(material::SplineMeshVertexInputName);
    if (!expect(grid != nullptr && usages_ && splineMesh, "Details shows the material")) {
        return false;
    }

    // 분류가 창보다 아래에 있으므로 검색으로 거른다.
    const auto shows = [grid](StringView row) noexcept {
        return FindCheckRow(grid->Source(), 0, row) != 0;
    };
    // 처음부터 UI 머티리얼이면 Static Mesh 줄만 있다.
    expect(grid->SetSearchText(UsageCheckSearch) && context.drawFrames.Execute() &&
               shows(UsageCheckRow) != usages_->IsUserInterface() && shows(UsageCheckStaticRow),
           "every usage has a row");

    const ui::CheckState before = usages_->StateOf(splineMesh.Value());
    const bool isUsed = before != ui::CheckState::Checked;
    if (expect(usages_->SetUsed(splineMesh.Value(), isUsed, UsageCheckRow).IsOk(),
               "a usage can be changed")) {
        expect(usages_->StateOf(splineMesh.Value()) != before && context.drawFrames.Execute() &&
                   context.capture.Execute(UsageCheckCapture),
               "the changed usage can be captured");
        expect(canvas_->UndoEdit() && usages_->StateOf(splineMesh.Value()) == before,
               "one undo brings the usage back");
    }

    FieldValue domain(allocator_);
    domain.kind = ValueKind::Enum;
    domain.type = GeneratedType<MaterialDomain>::Id();
    domain.signedInteger = static_cast<int64>(MaterialDomain::UserInterface);
    const CommandResult written = WriteMaterialField(UsageCheckDomainField, domain);
    if (expect(written.IsSuccess(), "the domain can become User Interface")) {
        expect(context.drawFrames.Execute() && !shows(UsageCheckRow) && shows(UsageCheckStaticRow),
               "a user interface material only shows Used with Static Mesh");
        // 이미 그 값이면 되돌릴 것이 없다.
        if (written.outcome.written > 0) {
            expect(canvas_->UndoEdit(), "the domain can be undone");
        }
    }

    expect(grid->SetSearchText({}) && context.drawFrames.Execute(), "Details can be drawn again");
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
