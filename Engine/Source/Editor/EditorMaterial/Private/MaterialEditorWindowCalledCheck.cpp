#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "Functions/MaterialFunctionCreate.h"
#include "Instances/MaterialCheckAsset.h"
#include "Instances/MaterialCheckGraph.h"
#include "Parameters/MaterialCalledParameterList.h"
#include "Parameters/MaterialParametersTab.h"
#include "Preview/MaterialPreview.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphViewModel.h>
#include <Localization/Loc.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <Object/NativeClass.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/DragEvent.h>

// 부르는 함수 안의 파라미터가 Parameters 탭에 보이는지 확인하는 부분이다(Docs/Design/MaterialEditor
// 15.9절).
namespace rocks::editor {

namespace {

constexpr StringView CalledCheckPath = "/Game/SelfTest/MF_SelfTestCalled";
constexpr TextLiteral CalledCheckName = Invariant("MF_SelfTestCalled");
constexpr StringView CalledCheckCapture = "MaterialCalledParameters.ppm";
constexpr StringView CalledCheckScalar = "Inner Roughness";
constexpr StringView CalledCheckVector = "Inner Tint";
constexpr Guid CalledCheckScalarNode{0x43414c4c, 1};
constexpr Guid CalledCheckVectorNode{0x43414c4c, 2};
constexpr LinearColor CalledCheckColor{0.25f, 0.5f, 0.75f, 1.0f};
constexpr float CalledCheckRoughness = 0.35f;
constexpr usize CalledCheckCount = 2;

Result<void> FillCalledFunction(Allocator& allocator, const MaterialCookCatalog& catalog,
                                const AssetCreateInitArgs& args) noexcept {
    if (auto filled =
            FillNewMaterialFunction(catalog, material::MaterialFunctionUsage::General, args);
        !filled) {
        return filled;
    }

    return FillMaterialCheckAsset<MaterialFunction>(
        allocator, catalog, args, [](MaterialCheckGraph& graph, MaterialFunction&) noexcept {
            Result<void> built = graph.AddParameter(
                "Material.ScalarParameter", CalledCheckScalar, CalledCheckScalarNode, {-420, 160},
                MaterialCheckGraph::PropertyWrite::CreateLambda(
                    [](nodegraph::NodePropertyWriter& out) noexcept {
                        return out.WriteFloat("defaultValue", CalledCheckRoughness);
                    }));
            if (built) {
                built = graph.AddParameter(
                    "Material.VectorParameter", CalledCheckVector, CalledCheckVectorNode,
                    {-420, -160},
                    MaterialCheckGraph::PropertyWrite::CreateLambda(
                        [&graph](nodegraph::NodePropertyWriter& out) noexcept {
                            return graph.WriteColor(out, "defaultValue", CalledCheckColor);
                        }));
            }

            return built ? graph.Finish() : Move(built);
        });
}

} // namespace

bool MaterialEditorWindow::SelfCheckCalledParameters(
    const PanelSelfCheckContext& context) noexcept {
    // 에셋을 만들므로 버려도 되는 프로젝트에서만 한다.
    if (!context.scratchProject || cookCatalog_ == nullptr || !parameters_ ||
        !preview_->CanSelfCheck(context) || canvas_->Model()->IsReadOnly()) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "Called parameters self check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    const auto draw = [&]() noexcept {
        Update();
        return context.drawFrames.Execute();
    };
    AssetOperationReport report(allocator_);
    const auto made = assets_->CreateAsset(
        CalledCheckPath, ObjectTypeIdOf<MaterialFunction>(),
        AssetCreateInitializer::CreateLambda([this](const AssetCreateInitArgs& args) noexcept {
            return FillCalledFunction(allocator_, *cookCatalog_, args);
        }),
        report);
    auto drag = SharedPtr<AssetDragOperation>::TryMake(allocator_, allocator_,
                                                       SharedPtr<ui::TextShaper>(dropShaper_));
    const AssetDragItem item{
        .path = CalledCheckPath, .asset = report.id, .type = ObjectTypeIdOf<MaterialFunction>()};
    canvas_->ClearSelection();
    const Optional<Vec2> spot = EmptyGraphPoint();
    if (!expect(made.IsOk() && drag && spot.HasValue() &&
                    drag.Value()->Initialize({&item, 1}, Text(CalledCheckName)),
                "a function with parameters can be dragged")) {
        return false;
    }

    const MaterialCalledParameterList& list = *parameters_->Called();
    const usize before = list.Parameters().Size();
    const ui::DragEvent event{
        .pointer = {ui::PointerEventType::Move, *spot}, .modifiers = {}, .operation = drag.Value()};
    if (expect(canvas_->OnDragOver(event) == ui::DragOverReply::Accept && canvas_->OnDrop(event),
               "dropping the function adds a call")) {
        // 놓은 노드를 고르면 다음 프레임에 Details가 앞에 선다. 먼저 끝낸다.
        FlushDetails();
        expect(docks_->ActivateTab(MaterialEditorParametersTab).IsOk() && draw() &&
                   list.Parameters().Size() == before + CalledCheckCount &&
                   list.GetVisibility() == ui::Visibility::Visible,
               "the Parameters tab lists the parameters of the function");
        // 새 줄이 다 놓인 다음 프레임을 남긴다.
        expect(draw() && IsShowingParameters() && context.capture.Execute(CalledCheckCapture),
               "the parameters of the function can be captured");
        expect(canvas_->UndoEdit() && draw() && list.Parameters().Size() == before,
               "undoing the call removes its parameters");
    }

    canvas_->OnDragLeave(event);
    canvas_->ClearSelection();
    FlushDetails();
    expect(docks_->ActivateTab(MaterialEditorDetailsTab).IsOk() && draw(),
           "Details comes back to the front");
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
