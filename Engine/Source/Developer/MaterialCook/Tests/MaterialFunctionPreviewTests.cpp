#include "MaterialCookProcessorTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <MaterialCook/MaterialFunctionPreview.h>
#include <MaterialCook/MaterialOutputNode.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <TestSupport/Test.h>

// 함수를 보이는 임시 머티리얼의 시험이다(Docs/Design/MaterialEditor 15.6절): 그래프 사본과 결과
// 노드, 기본 속성, 용도, 참조 표, 그리고 함수의 출력을 보이는 쿠킹.

#if ROCKS_WITH_EDITOR_DATA
using namespace rocks;
using namespace rocks::material_cook_test;

namespace {

constexpr uint64 PreviewIdValue = 0xa90;
constexpr usize FunctionSlot = 2;
constexpr usize PreviewSlot = 3;
constexpr Guid SecondOutputNodeId{0x12, 4};
constexpr Guid SecondOutputId{0x68, 2};

// 함수: 벽돌 표본의 RGB → 첫 출력, Inner 파라미터 → 둘째 출력. 미리보기는 반투명이다.
struct FunctionPreviewScene {
    FunctionPreviewScene() noexcept {
        if (!scene.ready) {
            return;
        }

        function = scene.MakeAsset<MaterialFunction>(FunctionIdValue, FunctionSlot);
        preview = scene.MakeAsset<Material>(PreviewIdValue, PreviewSlot);
        ready = !function.IsNull() && !preview.IsNull() && WriteFunction(InnerNodeId);
    }

    bool AddOutput(MaterialFunction& value, Guid node, StringView name, Guid id) noexcept {
        material::FunctionOutputProperties output(scene.env.source->ObjectAllocator());
        output.outputName = scene.env.source->Names()->TryIntern(name).Value();
        output.id = id;
        return scene.AddNode(value.graph, node, "Material.FunctionOutput", &output);
    }

    // sample은 텍스처 표본 노드의 id다.
    bool WriteFunction(Guid sample) noexcept {
        return asset_test::WithBorrow<MaterialFunction>(
            *scene.env.source, function, [&](MaterialFunction& value) noexcept {
                ObjectRegistry& registry = *scene.env.source;
                value.previewBlendMode = BlendMode::Translucent;
                value.graph.graphs.Clear();
                value.graph.domain = registry.Names()->TryIntern("MaterialFunction").Value();
                value.graph.mainGraph = FunctionGraphId;
                nodegraph::Graph main(registry.ObjectAllocator());
                main.id = FunctionGraphId;
                material::TextureSampleProperties brick(registry.ObjectAllocator());
                brick.texture.assetId = asset_test::FixedId(BrickIdValue);
                const material::ScalarParameterProperties inner =
                    scene.Parameter("Inner", InnerId, InnerDefault);
                return value.graph.graphs.TryPushBack(Move(main)).IsOk() &&
                       scene.AddNode(value.graph, sample, "Material.TextureSample", &brick) &&
                       AddOutput(value, FunctionOutputNodeId, "Color", FunctionOutputId) &&
                       AddOutput(value, SecondOutputNodeId, "Value", SecondOutputId) &&
                       scene.AddNode(value.graph, ParameterNodeId, "Material.ScalarParameter",
                                     &inner) &&
                       scene.Connect(value.graph, sample, "RGB", FunctionOutputNodeId, "A") &&
                       scene.Connect(value.graph, ParameterNodeId, "Result", SecondOutputNodeId,
                                     "A");
            });
    }

    MaterialCookGatherContext Gather() noexcept {
        return {scene.env.source.Get(), scene.env.source->OwnerAccess(), &scene.opener,
                nodes ? nodes.Value().Get() : nullptr};
    }

    Result<void> Build() noexcept {
        return BuildFunctionPreviewMaterial(Gather(), function, preview);
    }

    Result<SharedPtr<const material::MaterialNodeSnapshot>> nodes =
        material::MaterialNodeLibrary::Get().Current();
    ProcessorScene scene;
    ObjectHandle function;
    ObjectHandle preview;
    bool ready = false;
};

} // namespace

TEST(MaterialFunctionPreview_FillsMaterial) {
    FunctionPreviewScene rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.Build());
    ObjectRegistry& registry = *rig.scene.env.source;
    NamePool& names = *registry.Names();
    CHECK(asset_test::WithBorrow<Material>(registry, rig.preview, [&](Material& value) noexcept {
        CHECK(HasMaterialOutput(value.graph, names));
        CHECK(IsFunctionPreviewGraph(value.graph, names));
        if (value.graph.graphs.Size() != 1 || value.usage.vertexInputs.Size() != 1) {
            return false;
        }

        const nodegraph::Graph& main = value.graph.graphs[0];
        CHECK(main.nodes.Size() == 5);
        CHECK(main.edges.Size() == 2);
        bool hasOutput = false;
        for (const nodegraph::GraphNode& node : main.nodes) {
            hasOutput = hasOutput || node.id == FunctionPreviewOutputNode;
        }

        CHECK(hasOutput);
        CHECK(value.traits.shadingModel == material::ShadingModelPreset::Unlit);
        CHECK(value.traits.domain == MaterialDomain::Surface);
        CHECK(value.traits.blendMode == BlendMode::Translucent);
        CHECK(names.TryFind(material::StaticMeshVertexInputName).Value() ==
              value.usage.vertexInputs[0]);
        CHECK(value.referencedTextures.Size() == 1);
        return true;
    }));

    // 함수는 그대로다.
    CHECK(asset_test::WithBorrow<MaterialFunction>(
        registry, rig.function, [&](MaterialFunction& value) noexcept {
            CHECK(!HasMaterialOutput(value.graph, names));
            return value.graph.graphs.Size() == 1 && value.graph.graphs[0].nodes.Size() == 4;
        }));
    // 보통 머티리얼의 그래프는 함수 미리보기가 아니다.
    CHECK(asset_test::WithBorrow<Material>(
        registry, rig.scene.material,
        [&](Material& value) noexcept { return !IsFunctionPreviewGraph(value.graph, names); }));
}

// 결과 노드의 id가 함수의 노드와 겹치면 다음 번호다.
TEST(MaterialFunctionPreview_KeepsNodeIdsUnique) {
    FunctionPreviewScene rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.WriteFunction(FunctionPreviewOutputNode));
    REQUIRE(rig.Build());
    ObjectRegistry& registry = *rig.scene.env.source;
    auto output = registry.Names()->TryFind(material::MaterialOutputNodeTypeName);
    REQUIRE(output);
    CHECK(asset_test::WithBorrow<Material>(registry, rig.preview, [&](Material& value) noexcept {
        usize outputs = 0;
        for (const nodegraph::GraphNode& node : value.graph.graphs[0].nodes) {
            if (node.type == output.Value()) {
                ++outputs;
                CHECK(!(node.id == FunctionPreviewOutputNode));
            }
        }

        return outputs == 1;
    }));
}

TEST(MaterialFunctionPreview_Rejects) {
    FunctionPreviewScene rig;
    REQUIRE(rig.ready);
    MaterialCookGatherContext broken = rig.Gather();
    broken.opener = nullptr;
    CHECK(BuildFunctionPreviewMaterial(broken, rig.function, rig.preview).Error() ==
          ErrorCode::InvalidArgument);
    broken = rig.Gather();
    broken.registry = nullptr;
    CHECK(BuildFunctionPreviewMaterial(broken, rig.function, rig.preview).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(BuildFunctionPreviewMaterial(rig.Gather(), rig.preview, rig.preview).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(BuildFunctionPreviewMaterial(rig.Gather(), rig.function, rig.function).Error() ==
          ErrorCode::TypeMismatch);
    REQUIRE(asset_test::WithBorrow<MaterialFunction>(*rig.scene.env.source, rig.function,
                                                     [](MaterialFunction& value) noexcept {
                                                         value.graph.graphs.Clear();
                                                         return true;
                                                     }));
    CHECK(rig.Build().Error() == ErrorCode::InvalidArgument);
}

// 고른 출력의 값만 Unlit으로 쿠킹하고, 함수가 정한 블렌드 모드를 지킨다. 출력 노드가 아닌 노드도
// 볼 수 있다.
TEST(MaterialFunctionPreview_CooksViewedOutput) {
    FunctionPreviewScene rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.Build());
    ProcessorScene& scene = rig.scene;
    DefaultCookProcessor textures;
    CookOut brick(scene.env.allocator);
    CookContext brickContext = scene.Context(scene.packages[1].Handle(), BrickIdValue, brick);
    REQUIRE(textures.Cook(brickContext));

    struct Case {
        Guid node;
        usize parameters;
        usize textures;
    };

    const Case cases[] = {
        {FunctionOutputNodeId, 0, 1}, {SecondOutputNodeId, 1, 0}, {InnerNodeId, 0, 1}};
    for (const Case& item : cases) {
        scene.entry.copyUse.previewNode = item.node;
        CookOut viewed(scene.env.allocator);
        MaterialCookProcessor processor(
            scene.env.allocator, Span<const shader::ShaderFormatFacts>(scene.formats), nullptr);
        CookContext context =
            scene.Context(scene.packages[PreviewSlot].Handle(), PreviewIdValue, viewed);
        REQUIRE(processor.Cook(context));

        Array<uint8> files[2] = {asset_test::Copy(scene.env.allocator, viewed.sink.Bytes()),
                                 asset_test::Copy(scene.env.allocator, brick.sink.Bytes())};
        asset_test::AssetEnv target;
        REQUIRE(target.Ready() && RegisterMaterialTypes(target.modules).IsOk());
        RootRef<Object> loaded[2];
        ObjectHandle handles[2];
        REQUIRE(asset_test::LoadAll(target, *target.target, files, PackageKind::Cooked, nullptr,
                                    loaded, handles));
        auto found =
            target.target->FindObject(target.target->OwnerAccess(), handles[0], StringView());
        REQUIRE(found);
        const Material* cooked = asset_test::Pointer<Material>(*target.target, found.Value());
        REQUIRE(cooked != nullptr);
        CHECK(cooked->parameters.Size() == item.parameters);
        REQUIRE(cooked->artifacts.Size() == 1);
        const material::MaterialArtifact& artifact = cooked->artifacts[0];
        CHECK(artifact.textures.Size() == item.textures);
        material::MaterialShaderTraits traits(scene.env.allocator);
        usize consumed = 0;
        REQUIRE(material::ReadMaterialShaderTraits(artifact.traits.View(), traits, consumed));
        CHECK(traits.blendMode == BlendMode::Translucent);
        CHECK(traits.shadingModels == (1u << static_cast<uint32>(ShadingModel::Unlit)));
    }
}
#endif
