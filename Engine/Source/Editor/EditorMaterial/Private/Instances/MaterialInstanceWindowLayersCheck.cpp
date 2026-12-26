#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceWindow.h"

#include "../EditorMaterialLog.h"
#include "../Layers/MaterialCheckLayers.h"
#include "../Layers/MaterialLayerEdits.h"
#include "../Layers/MaterialLayerNode.h"
#include "../MaterialEditorCreate.h"
#include "../MaterialSelfCheckMenus.h"
#include "MaterialCheckAsset.h"
#include "MaterialCheckGrid.h"
#include "MaterialInstanceDetails.h"
#include "MaterialInstanceEditing.h"
#include "MaterialInstancePreview.h"
#include "MaterialInstanceRow.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialCook/MaterialLayerNodePlace.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <Object/NativeClass.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiFramework/Controls/ComboButton.h>

// 레이어 탭의 self-check다(Docs/Design/MaterialEditor 15.8절).
namespace rocks::editor {

namespace {

constexpr StringView LayersCheckParentPath = "/Game/SelfTest/M_SelfTestLayers";
constexpr StringView LayersCheckCapture = "MaterialLayerParameters.ppm";
constexpr StringView LayersCheckMenuCapture = "MaterialLayerMenu.ppm";

constexpr Guid LayersNodeId{0x4d4c4348, 5};

// 레이어 노드의 결과가 머티리얼의 속성이다.
Result<void> BuildCheckMaterial(Allocator& allocator, MaterialCheckGraph& graph, Material& material,
                                const MaterialLayerStackView& stack) noexcept {
    material.traits.useMaterialAttributes = true;
    Result<void> built =
        graph.AddNode(AttributeLayersNodeTypeName, LayersNodeId, {-420, 0},
                      MaterialCheckGraph::PropertyWrite::CreateLambda(
                          [&allocator, &stack](nodegraph::NodePropertyWriter& out) noexcept {
                              return WriteMaterialNodeLayers(allocator, stack, out);
                          }));
    if (built) {
        built = graph.Connect(LayersNodeId, "Result",
                              graph.FindNode(material::MaterialOutputNodeTypeName),
                              "MaterialAttributes");
    }

    return built ? graph.Finish() : Result<void>::Failure(built.Error());
}

} // namespace

Result<AssetId> MaterialInstanceWindow::MakeCheckLayersParent() noexcept {
    const auto layers = MakeMaterialCheckLayers(allocator_, *assets_, *catalog_);
    if (!layers) {
        return Result<AssetId>::Failure(layers.Error());
    }

    MaterialLayerStackView stack(allocator_);
    if (auto filled = FillMaterialCheckStack(layers.Value(), stack); !filled) {
        return Result<AssetId>::Failure(filled.Error());
    }

    AssetOperationReport report(allocator_);
    auto made = assets_->CreateAsset(
        LayersCheckParentPath, ObjectTypeIdOf<Material>(),
        AssetCreateInitializer::CreateLambda(
            [this, &stack](const AssetCreateInitArgs& args) noexcept {
                if (auto filled = FillNewMaterial(catalog_->Registry(), args); !filled) {
                    return filled;
                }

                return FillMaterialCheckAsset<Material>(
                    allocator_, *catalog_, args,
                    [&](MaterialCheckGraph& graph, Material& material) noexcept {
                        return BuildCheckMaterial(allocator_, graph, material, stack);
                    });
            }),
        report);
    return made ? Result<AssetId>::Success(report.id) : Result<AssetId>::Failure(made.Error());
}

bool MaterialInstanceWindow::CheckLayers(const PanelSelfCheckContext& context) noexcept {
    const Result<AssetId> parent = MakeCheckLayersParent();
    if (!parent) {
        Log::Error(LogEditorMaterial, "The layered parent of the check could not be made ({Error})",
                   ErrorCodeName(parent.Error()));
        return false;
    }

    const Result<AssetId> before = ReadMaterialInstanceParent(assets_->Packages(), instance_);
    ui::PropertyGrid* grid = FindCheckGrid(*layerDetails_->Element());
    if (!before || grid == nullptr) {
        return false;
    }

    const bool passed =
        SetCheckParent(parent.Value()) && editing_->Layers().own.layers.Size() == 2 &&
        docks_->ActivateTab(MaterialInstanceEditorLayersTab) && CheckLayerRows(*grid, context);
    // 다음 검사는 앞의 부모와 세부 탭에서 한다. 실패해도 되돌린다.
    const bool isActive = docks_->ActivateTab(MaterialInstanceEditorDetailsTab).IsOk();
    return SetCheckParent(before.Value()) && context.drawFrames.Execute() && isActive && passed;
}

bool MaterialInstanceWindow::CheckLayerRows(ui::PropertyGrid& grid,
                                            const PanelSelfCheckContext& context) noexcept {
    // 이끼의 레이어를 펼쳐 값 하나를 켠다. 메뉴는 그 레이어의 에셋 칸이다.
    bool passed = context.drawFrames.Execute();
    for (const StringView name : {MaterialCheckMossName, StringView("Layer Parameters"),
                                  StringView("Blend Parameters"), MaterialCheckLayerGroup}) {
        const uint64 key = FindCheckRow(grid.Source(), 0, name);
        passed = key != 0 && grid.SetExpanded(key, true) && passed;
    }

    const Span<const MaterialInstanceRow> rows = editing_->Rows();
    usize coverage = 0;
    while (coverage < rows.Size() &&
           !(rows[coverage].parameter.name.View() == MaterialCheckCoverageName)) {
        ++coverage;
    }

    FieldValue isOverridden(allocator_);
    isOverridden.kind = ValueKind::Bool;
    isOverridden.boolean = true;
    const bool isFound = coverage < rows.Size();
    passed = isFound &&
             SetCheckValue(editing_->RowObject(coverage), "isOverridden", isOverridden) && passed;
    passed = preview_->SelfCheckPicture(context, LayersCheckCapture, false) &&
             preview_->Notice() == MaterialPreviewNotice::None && passed;
    passed = CaptureTextMenu(FindCheckCombo(*layerDetails_->Element()), LayersCheckMenuCapture,
                             context) &&
             passed;
    // 남기면 부모를 되돌린 뒤 쓰이지 않는 override로 보인다.
    isOverridden.boolean = false;
    return isFound && SetCheckValue(editing_->RowObject(coverage), "isOverridden", isOverridden) &&
           passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
