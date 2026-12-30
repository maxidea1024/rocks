#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialCheckLayers.h"

#include "../Functions/MaterialFunctionCreate.h"
#include "../Instances/MaterialCheckAsset.h"
#include "MaterialLayerEdits.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Math/Color.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <UiFramework/Controls/ComboButton.h>

namespace rocks::editor {

namespace {

using material::MaterialFunctionUsage;

constexpr StringView RockLayerPath = "/Game/SelfTest/ML_SelfTestRock";
constexpr StringView MossLayerPath = "/Game/SelfTest/ML_SelfTestMoss";
constexpr StringView CoverageBlendPath = "/Game/SelfTest/MLB_SelfTestCoverage";

constexpr LinearColor RockColor{0.22f, 0.2f, 0.18f, 1.0f};
constexpr LinearColor MossColor{0.12f, 0.3f, 0.07f, 1.0f};
constexpr float RockRoughness = 0.55f;
constexpr float MossRoughness = 0.9f;
constexpr float MossCoverage = 0.65f;

constexpr Guid MossLayerId{0x4d4c4348, 1};
constexpr Guid ColorNodeId{0x4d4c4348, 2};
constexpr Guid RoughnessNodeId{0x4d4c4348, 3};
constexpr Guid AttributesNodeId{0x4d4c4348, 4};

MaterialCheckGraph::PropertyWrite WriteScalar(float value) noexcept {
    return MaterialCheckGraph::PropertyWrite::CreateLambda(
        [value](nodegraph::NodePropertyWriter& out) noexcept {
            Result<void> written = out.WriteText("group", MaterialCheckLayerGroup);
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
                                       out.WriteText("group", MaterialCheckLayerGroup);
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
        graph.AddParameter("Material.ScalarParameter", MaterialCheckCoverageName, RoughnessNodeId,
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

Result<AssetId> MakeCheckFunction(EditorAssetSession& assets, Allocator& allocator,
                                  const MaterialCookCatalog& catalog, StringView path,
                                  MaterialFunctionUsage usage, const LinearColor& color,
                                  float roughness) noexcept {
    const auto parsed = ParseLogicalPath(allocator, path);
    if (!parsed) {
        return Result<AssetId>::Failure(parsed.Error());
    }

    if (const auto entry = assets.Service().Index().FindByPath(parsed.Value()); entry) {
        return Result<AssetId>::Success(entry.Value()->id);
    }

    // 만드는 동안만 불린다.
    const auto fill = [&](const AssetCreateInitArgs& args) noexcept {
        if (auto filled = FillNewMaterialFunction(catalog, usage, args); !filled) {
            return filled;
        }

        return FillMaterialCheckAsset<MaterialFunction>(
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

} // namespace

Result<MaterialCheckLayers> MakeMaterialCheckLayers(Allocator& allocator,
                                                    EditorAssetSession& assets,
                                                    const MaterialCookCatalog& catalog) noexcept {
    using Out = Result<MaterialCheckLayers>;
    const auto rock = MakeCheckFunction(assets, allocator, catalog, RockLayerPath,
                                        MaterialFunctionUsage::Layer, RockColor, RockRoughness);
    const auto moss = MakeCheckFunction(assets, allocator, catalog, MossLayerPath,
                                        MaterialFunctionUsage::Layer, MossColor, MossRoughness);
    const auto coverage =
        MakeCheckFunction(assets, allocator, catalog, CoverageBlendPath,
                          MaterialFunctionUsage::LayerBlend, MossColor, MossRoughness);
    if (!rock || !moss || !coverage) {
        return Out::Failure(!rock ? rock.Error() : !moss ? moss.Error() : coverage.Error());
    }

    return Out::Success({.rock = rock.Value(), .moss = moss.Value(), .coverage = coverage.Value()});
}

Result<void> FillMaterialCheckStack(const MaterialCheckLayers& layers,
                                    MaterialLayerStackView& stack) noexcept {
    Result<void> added = AddMaterialLayer(stack, MossLayerId);
    if (!added) {
        return added;
    }

    (void)SetMaterialLayerFunction(stack, 0, MaterialLayerSlot::Layer, layers.rock.value);
    (void)SetMaterialLayerFunction(stack, 1, MaterialLayerSlot::Layer, layers.moss.value);
    (void)SetMaterialLayerFunction(stack, 1, MaterialLayerSlot::Blend, layers.coverage.value);
    const auto named = RenameMaterialLayer(stack, 1, MaterialCheckMossName);
    return named ? Result<void>::Success() : Result<void>::Failure(named.Error());
}

ui::ComboButton* FindCheckCombo(ui::Element& root) noexcept {
    if (auto* combo = ui::ElementCast<ui::ComboButton>(&root)) {
        return combo;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        ui::Element* child = root.ChildAt(index);
        ui::ComboButton* found = child != nullptr ? FindCheckCombo(*child) : nullptr;
        if (found != nullptr) {
            return found;
        }
    }

    return nullptr;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
