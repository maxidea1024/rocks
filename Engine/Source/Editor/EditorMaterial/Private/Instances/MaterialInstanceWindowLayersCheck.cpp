#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceWindow.h"

#include "../EditorMaterialLog.h"
#include "../Functions/MaterialFunctionCreate.h"
#include "../Layers/MaterialLayerEdits.h"
#include "../Layers/MaterialLayerNode.h"
#include "../MaterialEditorCreate.h"
#include "../MaterialSelfCheckMenus.h"
#include "MaterialCheckGraph.h"
#include "MaterialCheckGrid.h"
#include "MaterialInstanceDetails.h"
#include "MaterialInstanceEditing.h"
#include "MaterialInstancePreview.h"
#include "MaterialInstanceRow.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Color.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiFramework/Controls/ComboButton.h>

// 레이어 탭의 self-check다(Docs/Design/MaterialEditor 15.8절).
namespace rocks::editor {

namespace {

using material::MaterialFunctionUsage;

constexpr StringView LayersCheckParentPath = "/Game/SelfTest/M_SelfTestLayers";
constexpr StringView LayersCheckBasePath = "/Game/SelfTest/ML_SelfTestRock";
constexpr StringView LayersCheckTopPath = "/Game/SelfTest/ML_SelfTestMoss";
constexpr StringView LayersCheckBlendPath = "/Game/SelfTest/MLB_SelfTestCoverage";
constexpr StringView LayersCheckTopName = "Moss";
constexpr StringView LayersCheckGroup = "Surface";
constexpr StringView LayersCheckCoverage = "Coverage";
constexpr StringView LayersCheckCapture = "MaterialLayerParameters.ppm";
constexpr StringView LayersCheckMenuCapture = "MaterialLayerMenu.ppm";

constexpr LinearColor RockColor{0.22f, 0.2f, 0.18f, 1.0f};
constexpr LinearColor MossColor{0.12f, 0.3f, 0.07f, 1.0f};
constexpr float RockRoughness = 0.55f;
constexpr float MossRoughness = 0.9f;
constexpr float MossCoverage = 0.65f;

constexpr Guid MossLayerId{0x4d4c4348, 1};
constexpr Guid ColorNodeId{0x4d4c4348, 2};
constexpr Guid RoughnessNodeId{0x4d4c4348, 3};
constexpr Guid AttributesNodeId{0x4d4c4348, 4};
constexpr Guid LayersNodeId{0x4d4c4348, 5};

MaterialCheckGraph::PropertyWrite WriteScalar(float value) noexcept {
    return MaterialCheckGraph::PropertyWrite::CreateLambda(
        [value](nodegraph::NodePropertyWriter& out) noexcept {
            Result<void> written = out.WriteText("group", LayersCheckGroup);
            if (written) {
                written = out.WriteFloat("defaultValue", value);
            }

            if (written) {
                written = out.WriteFloat("sliderMax", 1.0f);
            }

            return written;
        });
}

// 색과 거칠기의 파라미터가 있는 레이어다.
Result<void> BuildCheckLayer(MaterialCheckGraph& graph, const LinearColor& color,
                             float roughness) noexcept {
    Result<void> built =
        graph.AddParameter("Material.VectorParameter", "Tint", ColorNodeId, {-700, 100},
                           MaterialCheckGraph::PropertyWrite::CreateLambda(
                               [&graph, &color](nodegraph::NodePropertyWriter& out) noexcept {
                                   const Result<void> written =
                                       out.WriteText("group", LayersCheckGroup);
                                   return written ? graph.WriteColor(out, "defaultValue", color)
                                                  : Result<void>::Failure(written.Error());
                               }));
    if (built) {
        built = graph.AddParameter("Material.ScalarParameter", "Roughness", RoughnessNodeId,
                                   {-700, 420}, WriteScalar(roughness));
    }

    if (built) {
        built = graph.AddNode("Material.MakeAttributes", AttributesNodeId, {-250, 100}, {});
    }

    if (built) {
        built = graph.Connect(ColorNodeId, "RGB", AttributesNodeId, "BaseColor");
    }

    if (built) {
        built = graph.Connect(RoughnessNodeId, "Result", AttributesNodeId, "Roughness");
    }

    if (built) {
        built = graph.Connect(AttributesNodeId, "Result",
                              graph.FindNode(material::MaterialLayerOutputNodeTypeName), "A");
    }

    return built ? graph.Finish() : Result<void>::Failure(built.Error());
}

// 스칼라 하나로 섞는 혼합이다. 새 혼합의 입력은 위에 놓인 것이 아래 레이어다.
Result<void> BuildCheckBlend(MaterialCheckGraph& graph) noexcept {
    const Guid bottom = graph.FindNode(material::MaterialFunctionInputNodeTypeName);
    const Guid top = graph.FindNode(material::MaterialFunctionInputNodeTypeName, true);
    Result<void> built =
        graph.AddParameter("Material.ScalarParameter", LayersCheckCoverage, RoughnessNodeId,
                           {-300, 560}, WriteScalar(MossCoverage));
    if (built) {
        built = graph.AddNode("Material.BlendAttributes", AttributesNodeId, {-40, 300}, {});
    }

    if (built) {
        built = graph.Connect(bottom, "Result", AttributesNodeId, "A");
    }

    if (built) {
        built = graph.Connect(top, "Result", AttributesNodeId, "B");
    }

    if (built) {
        built = graph.Connect(RoughnessNodeId, "Result", AttributesNodeId, "Alpha");
    }

    if (built) {
        built = graph.Connect(AttributesNodeId, "Result",
                              graph.FindNode(material::MaterialLayerOutputNodeTypeName), "A");
    }

    return built ? graph.Finish() : Result<void>::Failure(built.Error());
}

// 새 T를 채운 뒤 그 그래프에 build(MaterialCheckGraph&, T&)를 부른다.
template <class T, class Build>
Result<void> FillCheckAsset(Allocator& allocator, const MaterialCookCatalog& catalog,
                            const AssetCreateInitArgs& args, const Build& build) noexcept {
    ObjectRegistry& objects = args.packages.Registry();
    auto borrowed = objects.ResolveForWrite<T>(args.packages.Access(), args.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    MaterialCheckGraph graph(allocator, catalog, *objects.Names(), pointer.Value()->graph,
                             pointer.Value()->layout);
    return build(graph, *pointer.Value());
}

Result<AssetId> MakeCheckFunction(EditorAssetSession& assets, Allocator& allocator,
                                  const MaterialCookCatalog& catalog, StringView path,
                                  MaterialFunctionUsage usage, const LinearColor& color,
                                  float roughness) noexcept {
    // 만드는 동안만 불린다.
    const auto fill = [&](const AssetCreateInitArgs& args) noexcept {
        if (auto filled = FillNewMaterialFunction(catalog, usage, args); !filled) {
            return filled;
        }

        return FillCheckAsset<MaterialFunction>(
            allocator, catalog, args, [&](MaterialCheckGraph& graph, MaterialFunction&) noexcept {
                return usage == MaterialFunctionUsage::Layer
                           ? BuildCheckLayer(graph, color, roughness)
                           : BuildCheckBlend(graph);
            });
    };
    AssetOperationReport report(allocator);
    auto made = assets.CreateAsset(
        path, ObjectTypeIdOf<MaterialFunction>(),
        AssetCreateInitializer::CreateLambda(
            [&fill](const AssetCreateInitArgs& args) noexcept { return fill(args); }),
        report);
    return made ? Result<AssetId>::Success(report.id) : Result<AssetId>::Failure(made.Error());
}

// 배경과 이끼의 스택이다.
Result<void> FillCheckStack(MaterialLayerStackView& stack, AssetId base, AssetId top,
                            AssetId blend) noexcept {
    Result<void> added = AddMaterialLayer(stack, MossLayerId);
    if (!added) {
        return added;
    }

    (void)SetMaterialLayerFunction(stack, 0, MaterialLayerSlot::Layer, base.value);
    (void)SetMaterialLayerFunction(stack, 1, MaterialLayerSlot::Layer, top.value);
    (void)SetMaterialLayerFunction(stack, 1, MaterialLayerSlot::Blend, blend.value);
    const auto named = RenameMaterialLayer(stack, 1, LayersCheckTopName);
    return named ? Result<void>::Success() : Result<void>::Failure(named.Error());
}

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

ui::ComboButton* FindFirstCombo(ui::Element& root) noexcept {
    if (auto* combo = ui::ElementCast<ui::ComboButton>(&root)) {
        return combo;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        ui::Element* child = root.ChildAt(index);
        ui::ComboButton* found = child != nullptr ? FindFirstCombo(*child) : nullptr;
        if (found != nullptr) {
            return found;
        }
    }

    return nullptr;
}

} // namespace

Result<AssetId> MaterialInstanceWindow::MakeCheckLayersParent() noexcept {
    const Result<AssetId> base =
        MakeCheckFunction(*assets_, allocator_, *catalog_, LayersCheckBasePath,
                          MaterialFunctionUsage::Layer, RockColor, RockRoughness);
    const Result<AssetId> top =
        MakeCheckFunction(*assets_, allocator_, *catalog_, LayersCheckTopPath,
                          MaterialFunctionUsage::Layer, MossColor, MossRoughness);
    const Result<AssetId> blend =
        MakeCheckFunction(*assets_, allocator_, *catalog_, LayersCheckBlendPath,
                          MaterialFunctionUsage::LayerBlend, MossColor, MossRoughness);
    if (!base || !top || !blend) {
        return Result<AssetId>::Failure(!base ? base.Error() : !top ? top.Error() : blend.Error());
    }

    MaterialLayerStackView stack(allocator_);
    if (auto filled = FillCheckStack(stack, base.Value(), top.Value(), blend.Value()); !filled) {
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

                return FillCheckAsset<Material>(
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
    if (!before || grid == nullptr || !SetCheckParent(parent.Value()) ||
        editing_->Layers().own.layers.Size() != 2 ||
        !docks_->ActivateTab(MaterialInstanceEditorLayersTab)) {
        return false;
    }

    // 이끼의 레이어를 펼쳐 값 하나를 켠다. 메뉴는 그 레이어의 에셋 칸이다.
    bool passed = context.drawFrames.Execute();
    for (const StringView name : {LayersCheckTopName, StringView("Layer Parameters"),
                                  StringView("Blend Parameters"), LayersCheckGroup}) {
        const uint64 key = FindCheckRow(grid->Source(), 0, name);
        passed = key != 0 && grid->SetExpanded(key, true) && passed;
    }

    const Span<const MaterialInstanceRow> rows = editing_->Rows();
    usize coverage = 0;
    while (coverage < rows.Size() &&
           !(rows[coverage].parameter.name.View() == LayersCheckCoverage)) {
        ++coverage;
    }

    FieldValue isOverridden(allocator_);
    isOverridden.kind = ValueKind::Bool;
    isOverridden.boolean = true;
    passed = coverage < rows.Size() &&
             SetCheckValue(editing_->RowObject(coverage), "isOverridden", isOverridden) && passed;
    passed = preview_->SelfCheckPicture(context, LayersCheckCapture, false) &&
             preview_->Notice() == MaterialPreviewNotice::None && passed;
    passed = CaptureTextMenu(FindFirstCombo(*layerDetails_->Element()), LayersCheckMenuCapture,
                             context) &&
             passed;
    return docks_->ActivateTab(MaterialInstanceEditorDetailsTab).IsOk() &&
           SetCheckParent(before.Value()) && context.drawFrames.Execute() && passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
