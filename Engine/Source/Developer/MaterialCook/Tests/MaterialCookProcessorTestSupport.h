#pragma once

#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "../../ShaderCompiler/Tests/ShaderManagerTestSupport.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetCacheSettings.h>
#include <AssetNugget/NuggetFileSystemBackend.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/PackageWriter.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/Compiler.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Material/Material.generated.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunctionBase.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/Material.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <Material/MaterialAssetHooks.h>
#include <Material/MaterialStaticVariantRule.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialReferenceTables.h>
#include <Material/MaterialModule.h>
#include <MaterialCompiler/MaterialDiagnosticCode.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialCookProcessor.h>
#include <MaterialCook/MaterialInstanceCookProcessor.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <MaterialCook/MaterialEditorShaderSetRebuilder.h>
#include <MaterialCook/MaterialShaderBundleRecord.h>
#include <MaterialCook/MaterialShaderBundleTable.h>
#include <MaterialCook/MaterialShaderBundles.h>
#include <MaterialCook/MaterialShaderJobCounts.h>
#include <MaterialCook/MaterialSourceImporter.h>
#include <MaterialCook/MaterialStaticVariant.h>
#include <MaterialCook/MaterialUsageDerivation.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <MeshTools/MeshTypeHooks.h>
#include <AssetTestFixtures/TestAssets.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <NodeGraph/GraphSemantic.h>
#include <Material/EngineMaterialIds.h>
#include <Core/FileRead.h>
#include <Core/Text/Json.h>
#include <NodeGraphTools/GraphText.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <UiRender/UiShaderTypes.h>
#include <ShaderCompiler/ShaderCompileManager.h>
#include <ShaderCompiler/ShaderLibraryCook.h>
#include <ShaderCompiler/ShaderSourceTree.h>
#include <ShaderCompilerCommon/ShaderFormatDefinition.h>
#include <ShaderCore/ShaderLibrary.h>
#include <ShaderCore/ShaderType.h>
#include <ShaderCore/ShaderTypeRegistry.h>
#include <MaterialCook/MaterialTranslationNugget.h>
#include <MaterialSchema/MaterialArtifactValidation.h>
#include <MaterialSchema/MaterialConstantProgram.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromShadingModelProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromShadingModelProperties.h>
#include <MaterialSchema/Nodes/Surface/SurfaceSlabProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceSlabProperties.h>
#include <MaterialSchema/Nodes/Surface/SurfaceToonProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceToonProperties.h>
#include <Material/SpecularProfile.generated.h>
#include <Material/SpecularProfile.h>
#include <Material/SubsurfaceProfile.generated.h>
#include <Material/SubsurfaceProfile.h>
#include <Material/ToonProfile.generated.h>
#include <Material/ToonProfile.h>
#include <MaterialSchema/MaterialGuidPinKey.h>
#include <MaterialSchema/Nodes/Constants/ConstantProperties.generated.h>
#include <MaterialSchema/Nodes/Constants/ConstantProperties.h>
#include <MaterialSchema/Nodes/Math/ComponentMaskProperties.generated.h>
#include <MaterialSchema/Nodes/Math/ComponentMaskProperties.h>
#include <MaterialSchema/Nodes/Math/SineProperties.generated.h>
#include <MaterialSchema/Nodes/Math/SineProperties.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallProperties.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallProperties.h>
#include <MaterialSchema/Nodes/Functions/FunctionOutputProperties.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionOutputProperties.h>
#include <MaterialSchema/Nodes/Functions/LayerOutputProperties.generated.h>
#include <MaterialSchema/Nodes/Functions/LayerOutputProperties.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AttributeLayersProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AttributeLayersProperties.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Switches/SamplerBudgetSwitchProperties.generated.h>
#include <MaterialSchema/Nodes/Switches/SamplerBudgetSwitchProperties.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.h>
#include <MaterialSchema/Nodes/Parameters/StaticSwitchParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/StaticSwitchParameterProperties.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureObjectProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureObjectProperties.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureSampleParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureSampleParameterProperties.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureSampleProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureSampleProperties.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameter2DProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameter2DProperties.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.h>
#include <MaterialSchema/StaticComponentMaskOverride.h>
#include <MaterialSchema/StaticEnumOverride.h>
#include <MaterialSchema/StaticSwitchOverride.h>
#include <ObjectSerialization/StructRecord.h>
#include <Platform/File.h>
#include <TargetProfiles/TargetProfile.h>
#include <TestSupport/Test.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/SparseVolumeTexture.h>
#include <MaterialSchema/Nodes/VirtualTexture/RuntimeVirtualTextureSampleParameterProperties.generated.h>
#include <MaterialSchema/Nodes/VirtualTexture/RuntimeVirtualTextureSampleParameterProperties.h>
#include <MaterialSchema/Nodes/VirtualTexture/RuntimeVirtualTextureSampleProperties.generated.h>
#include <MaterialSchema/Nodes/VirtualTexture/RuntimeVirtualTextureSampleProperties.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <ContentHashing/ContentHasher.h>

// Material 쿠킹 처리기 시험의 공용 도우미다(장면·sink·rebuilder·형식 사실 —
// MaterialCookProcessorTests.cpp에서 옮겼다, 내용 변경 없음). 시험 파일이 포함하고 namespace
// rocks::material_cook_test 안에서 쓴다.
namespace rocks::material_cook_test {

namespace manager_test = rocks::shader_manager_test;

inline constexpr uint64 MaterialIdValue = 0x9c0;
inline constexpr uint64 BrickIdValue = 0x9c1;
inline constexpr uint64 FunctionIdValue = 0x9c3;
inline constexpr uint64 RebuiltIdValue = 0x9c4;
inline constexpr Guid MainGraphId{0x10, 1};
inline constexpr Guid OutputNodeId{0x11, 1};
inline constexpr Guid ParameterNodeId{0x11, 2};
inline constexpr Guid SampleNodeId{0x11, 3};
inline constexpr Guid DuplicateNodeId{0x11, 4};
inline constexpr Guid UnlitNodeId{0x11, 5};
inline constexpr Guid CallNodeId{0x11, 6};
inline constexpr Guid SwitchNodeId{0x11, 7};
inline constexpr Guid DoubleNodeId{0x11, 8};
inline constexpr Guid TripleNodeId{0x11, 9};
inline constexpr Guid TwoNodeId{0x11, 10};
inline constexpr Guid ThreeNodeId{0x11, 11};
inline constexpr Guid FunctionGraphId{0x12, 1};
inline constexpr Guid InnerNodeId{0x12, 2};
inline constexpr Guid FunctionOutputNodeId{0x12, 3};
inline constexpr Guid FunctionOutputId{0x68, 1};
inline constexpr Guid GlossId{0x67, 1};
inline constexpr Guid InnerId{0x67, 2};
inline constexpr float GlossDefault = 0.25f;
inline constexpr float InnerDefault = 0.5f;
inline constexpr float OtherDefault = 0.75f;
inline constexpr uint32 TestSamplers = 16;
// 두 번째 형식만 sampler 상한을 낮춰 Sampler Budget Switch가 형식마다 갈리게 한다.
inline constexpr uint32 LowSamplers = 8;
// 시험 형식 수(사실이 같은 PC 형식 둘 — 번역 결과를 공유한다)다.
inline constexpr usize TestFormats = 2;

// 시험용 의존 열기다(AssetId → 패키지 handle).
class TestOpener final : public CookDependencyOpener {
public:
    explicit TestOpener(Allocator& allocator) noexcept : ids_(allocator), packages_(allocator) {
    }

    bool Add(AssetId id, ObjectHandle package) noexcept {
        return ids_.TryPushBack(id).IsOk() && packages_.TryPushBack(package).IsOk();
    }

    Result<ObjectHandle> Open(AssetId id, AssetDiagnostic*) noexcept override {
        for (usize index = 0; index < ids_.Size(); ++index) {
            if (ids_[index] == id) {
                return Result<ObjectHandle>::Success(packages_[index]);
            }
        }

        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

private:
    Array<AssetId> ids_;
    Array<ObjectHandle> packages_;
};

struct CookOut {
    explicit CookOut(Allocator& allocator) noexcept : sink(allocator), warnings(allocator) {
    }

    MemoryPackageSink sink;
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings;
};

inline shader::ShaderFormatFacts Facts(StringView id, uint32 classes) noexcept {
    shader::ShaderFormatFacts facts;
    (void)shader::SetShaderFormatFactsId(facts, id);
    facts.platformClasses = classes;
    facts.limits.samplers = TestSamplers;
    return facts;
}

struct ProcessorScene {
    ProcessorScene() noexcept
        : opener(env.allocator), bulk(env.allocator), profile(env.allocator), entry(env.allocator) {
        formats[0] = Facts("TEST_PC", shader::ShaderPlatformClassPc);
        formats[1] = Facts("TEST_PC_ALT", shader::ShaderPlatformClassPc);
        ready = env.Ready() && RegisterMaterialTypes(env.modules).IsOk() && BuildProfile();
        material = ready ? MakeAsset<Material>(MaterialIdValue, 0) : ObjectHandle{};
        brick = ready ? MakeAsset<Texture2D>(BrickIdValue, 1) : ObjectHandle{};
        ready =
            ready && !material.IsNull() && !brick.IsNull() && BuildGraph(material, true) && Sync();
    }

    // 그래프를 만드는 Registry다(기본 원본 — 에디터 패키지 집합 시험은 집합의 Registry를 준다).
    ObjectRegistry& Editing() noexcept {
        return editing != nullptr ? *editing : *env.source;
    }

    bool BuildProfile() noexcept {
        String backend(env.allocator);
        ShaderFormatList list(env.allocator);
        String pc(env.allocator);
        String other(env.allocator);
        if (!profile.id.TryAssign("Test") || !backend.TryAssign("D3D11") ||
            !pc.TryAssign("TEST_PC") || !other.TryAssign("TEST_PC_ALT") ||
            !list.formats.TryPushBack(Move(pc)) || !list.formats.TryPushBack(Move(other))) {
            return false;
        }

        String key(env.allocator);
        if (!key.TryAssign("D3D11") || !profile.graphicsBackends.TryPushBack(Move(backend))) {
            return false;
        }

        return profile.shaderFormats.FindOrAdd(Move(key), Move(list)).IsOk();
    }

    template <typename T>
    ObjectHandle MakeAsset(uint64 id, usize slot) noexcept {
        return MakeAsset<T>(asset_test::FixedId(id), slot);
    }

    template <typename T>
    ObjectHandle MakeAsset(AssetId id, usize slot) noexcept {
        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(), id, PackageKind::Editor);
        if (!made) {
            return ObjectHandle{};
        }

        packages[slot] = Move(made.Value());
        if (!opener.Add(id, packages[slot].Handle())) {
            return ObjectHandle{};
        }

        return asset_test::Make<T>(registry, GeneratedType<T>::Id(), packages[slot].Handle(), "");
    }

    template <typename Properties>
    bool Save(const Properties& properties, Array<uint8>& out) noexcept {
        ObjectRegistry& registry = Editing();
        auto lease = env.types.AcquireValueType(GeneratedType<Properties>::Id(), TypeKind::Struct);
        if (!lease) {
            return false;
        }

        auto saved = SaveStructRecord(env.allocator, registry, registry.OwnerAccess(),
                                      lease.Value(), &properties);
        return saved && out.TryAppend(saved.Value().View()).IsOk();
    }

    template <typename Properties>
    bool AddNode(nodegraph::GraphDocument& document, Guid id, StringView type,
                 const Properties* properties) noexcept {
        ObjectRegistry& registry = Editing();
        nodegraph::GraphNode node(registry.ObjectAllocator());
        node.id = id;
        auto name = registry.Names()->TryIntern(type);
        if (!name) {
            return false;
        }

        node.type = name.Value();
        node.typeSchemaVersion = 1;
        if (properties != nullptr && !Save(*properties, node.properties.bytes)) {
            return false;
        }

        return document.graphs[0].nodes.TryPushBack(Move(node)).IsOk();
    }

    bool Connect(nodegraph::GraphDocument& document, Guid from, StringView fromPin, Guid to,
                 StringView toPin) noexcept {
        NamePool& names = *Editing().Names();
        auto fromName = names.TryIntern(fromPin);
        auto toName = names.TryIntern(toPin);
        if (!fromName || !toName) {
            return false;
        }

        nodegraph::GraphEdge edge;
        edge.fromNode = from;
        edge.fromPin = fromName.Value();
        edge.toNode = to;
        edge.toPin = toName.Value();
        return document.graphs[0].edges.TryPushBack(edge).IsOk();
    }

    material::ScalarParameterProperties Parameter(StringView name, Guid id, float value) noexcept {
        material::ScalarParameterProperties properties;
        properties.parameterName = Editing().Names()->TryIntern(name).Value();
        properties.parameterId = id;
        properties.defaultValue = value;
        return properties;
    }

    material::ScalarParameterProperties Gloss(float value) noexcept {
        return Parameter("Gloss", GlossId, value);
    }

    // 출력 노드 하나, Gloss → PixelDepthOffset(첫 간선), Unlit 표면 → Surface다. texture면 벽돌
    // 샘플 RGB → Unlit Emissive다.
    bool BuildGraph(ObjectHandle target, bool texture) noexcept {
        return asset_test::WithBorrow<Material>(Editing(), target, [&](Material& value) noexcept {
            ObjectRegistry& registry = Editing();
            value.graph.domain = registry.Names()->TryIntern("Material").Value();
            value.graph.mainGraph = MainGraphId;
            nodegraph::Graph main(registry.ObjectAllocator());
            main.id = MainGraphId;
            if (!value.graph.graphs.TryPushBack(Move(main))) {
                return false;
            }

            const material::ScalarParameterProperties gloss = Gloss(GlossDefault);
            material::TextureSampleProperties sample(registry.ObjectAllocator());
            sample.texture.assetId = asset_test::FixedId(BrickIdValue);
            if (!AddNode<material::ScalarParameterProperties>(value.graph, OutputNodeId,
                                                              "Material.Output", nullptr) ||
                !AddNode(value.graph, ParameterNodeId, "Material.ScalarParameter", &gloss) ||
                !Connect(value.graph, ParameterNodeId, "Result", OutputNodeId,
                         "PixelDepthOffset") ||
                !AddNode<material::ScalarParameterProperties>(value.graph, UnlitNodeId,
                                                              "Material.SurfaceUnlit", nullptr) ||
                !Connect(value.graph, UnlitNodeId, "Result", OutputNodeId, "Surface")) {
                return false;
            }

            return !texture ||
                   (AddNode(value.graph, SampleNodeId, "Material.TextureSample", &sample) &&
                    Connect(value.graph, SampleNodeId, "RGB", UnlitNodeId, "EmissiveColor"));
        });
    }

    // 텍스처 예산 그래프(12.8절 MS3f2): Unlit EmissiveColor = 텍스처 파라미터 count개(같은 Brick,
    // 공유 Wrap 샘플러 — 자기 샘플러 상한 밖, 이름이 달라 slot도 count개)의 RGB 합이다. 기존
    // 그래프는 지운다.
    bool BuildBudgetGraph(ObjectHandle target, uint32 count) noexcept {
        constexpr uint64 BudgetSampleBase = 0x200;
        constexpr uint64 BudgetAddBase = 0x300;
        return asset_test::WithBorrow<Material>(Editing(), target, [&](Material& value) noexcept {
            ObjectRegistry& registry = Editing();
            value.graph.graphs.Clear();
            value.graph.domain = registry.Names()->TryIntern("Material").Value();
            value.graph.mainGraph = MainGraphId;
            nodegraph::Graph main(registry.ObjectAllocator());
            main.id = MainGraphId;
            if (!value.graph.graphs.TryPushBack(Move(main)) ||
                !AddNode<material::ScalarParameterProperties>(value.graph, OutputNodeId,
                                                              "Material.Output", nullptr) ||
                !AddNode<material::ScalarParameterProperties>(value.graph, UnlitNodeId,
                                                              "Material.SurfaceUnlit", nullptr) ||
                !Connect(value.graph, UnlitNodeId, "Result", OutputNodeId, "Surface")) {
                return false;
            }

            Guid sum{};
            for (uint32 index = 0; index < count; ++index) {
                material::TextureSampleParameter2DProperties sample(registry.ObjectAllocator());
                sample.texture.assetId = asset_test::FixedId(BrickIdValue);
                sample.samplerSource = material::SamplerSourceMode::WrapWorldGroupSettings;
                StringBuilder<32> name(env.allocator);
                auto interned = name.TryAppendFormat("Layer{}", index)
                                    ? registry.Names()->TryIntern(name.View())
                                    : Result<Name>::Failure(ErrorCode::OutOfMemory);
                if (!interned) {
                    return false;
                }

                sample.parameterName = interned.Value();
                sample.parameterId = Guid{BudgetSampleBase, index + 1};
                const Guid node{BudgetSampleBase, index};
                if (!AddNode(value.graph, node, "Material.TextureSampleParameter2D", &sample)) {
                    return false;
                }

                if (index == 0) {
                    sum = node;
                    continue;
                }

                const Guid add{BudgetAddBase, index};
                if (!AddNode<material::ScalarParameterProperties>(value.graph, add, "Material.Add",
                                                                  nullptr) ||
                    !Connect(value.graph, sum, index == 1 ? "RGB" : "Result", add, "A") ||
                    !Connect(value.graph, node, "RGB", add, "B")) {
                    return false;
                }

                sum = add;
            }

            return count > 0 && Connect(value.graph, sum, count == 1 ? "RGB" : "Result",
                                        UnlitNodeId, "EmissiveColor");
        });
    }

    // 첫 간선(Gloss → PixelDepthOffset)을 Sampler Budget Switch(필요 sampler TestSamplers) →
    // PixelDepthOffset으로 바꾼다. 상한 안이면 Gloss × 2, 넘으면 Gloss × 3이다.
    bool SwitchOnSamplers() noexcept {
        ObjectRegistry& registry = *env.source;
        return asset_test::WithBorrow<Material>(registry, material, [&](Material& value) noexcept {
            material::SamplerBudgetSwitchProperties budget;
            budget.requiredSamplers = TestSamplers;
            material::ConstantProperties two;
            two.r = 2.0f;
            material::ConstantProperties three;
            three.r = 3.0f;
            auto result = registry.Names()->TryIntern("Result");
            if (!result ||
                !AddNode(value.graph, SwitchNodeId, "Material.SamplerBudgetSwitch", &budget) ||
                !AddNode(value.graph, TwoNodeId, "Material.Constant", &two) ||
                !AddNode(value.graph, ThreeNodeId, "Material.Constant", &three) ||
                !AddNode<material::ConstantProperties>(value.graph, DoubleNodeId,
                                                       "Material.Multiply", nullptr) ||
                !AddNode<material::ConstantProperties>(value.graph, TripleNodeId,
                                                       "Material.Multiply", nullptr) ||
                !Connect(value.graph, ParameterNodeId, "Result", DoubleNodeId, "A") ||
                !Connect(value.graph, TwoNodeId, "Result", DoubleNodeId, "B") ||
                !Connect(value.graph, ParameterNodeId, "Result", TripleNodeId, "A") ||
                !Connect(value.graph, ThreeNodeId, "Result", TripleNodeId, "B") ||
                !Connect(value.graph, DoubleNodeId, "Result", SwitchNodeId, "InputTrue") ||
                !Connect(value.graph, TripleNodeId, "Result", SwitchNodeId, "InputFalse")) {
                return false;
            }

            nodegraph::GraphEdge& edge = value.graph.graphs[0].edges[0];
            edge.fromNode = SwitchNodeId;
            edge.fromPin = result.Value();
            return true;
        });
    }

    // 함수 그래프 Inner(ScalarParameter) → FunctionOutput(출력 id FunctionOutputId)을 만들고,
    // 머티리얼의 첫 간선(Gloss → PixelDepthOffset)을 호출 출력 → PixelDepthOffset으로
    // 바꾼다(Gloss는 연결 없이 남는다).
    bool CallFunction(ObjectHandle function) noexcept {
        ObjectRegistry& registry = *env.source;
        NamePool& names = *registry.Names();
        const bool built = asset_test::WithBorrow<MaterialFunction>(
            registry, function, [&](MaterialFunction& value) noexcept {
                value.graph.domain = names.TryIntern("MaterialFunction").Value();
                value.graph.mainGraph = FunctionGraphId;
                nodegraph::Graph main(registry.ObjectAllocator());
                main.id = FunctionGraphId;
                if (!value.graph.graphs.TryPushBack(Move(main))) {
                    return false;
                }

                const material::ScalarParameterProperties inner =
                    Parameter("Inner", InnerId, InnerDefault);
                material::FunctionOutputProperties output(registry.ObjectAllocator());
                output.outputName = names.TryIntern("Result").Value();
                output.id = FunctionOutputId;
                return AddNode(value.graph, InnerNodeId, "Material.ScalarParameter", &inner) &&
                       AddNode(value.graph, FunctionOutputNodeId, "Material.FunctionOutput",
                               &output) &&
                       Connect(value.graph, InnerNodeId, "Result", FunctionOutputNodeId, "A");
            });
        auto pin = material::MaterialGuidPinKey(names, "P_", FunctionOutputId);
        if (!built || !pin) {
            return false;
        }

        return asset_test::WithBorrow<Material>(
                   registry, material,
                   [&](Material& value) noexcept {
                       material::FunctionCallProperties call(registry.ObjectAllocator());
                       call.materialFunction.assetId = asset_test::FixedId(FunctionIdValue);
                       material::FunctionCallOutput output;
                       output.id = FunctionOutputId;
                       output.outputName = names.TryIntern("Result").Value();
                       if (!call.outputs.TryPushBack(output) ||
                           !AddNode(value.graph, CallNodeId, "Material.FunctionCall", &call)) {
                           return false;
                       }

                       nodegraph::GraphEdge& edge = value.graph.graphs[0].edges[0];
                       edge.fromNode = CallNodeId;
                       edge.fromPin = pin.Value();
                       return true;
                   }) &&
               Sync();
    }

    bool Sync() noexcept {
        auto nodes = material::MaterialNodeLibrary::Get().Current();
        if (!nodes) {
            return false;
        }

        const MaterialCookGatherContext gather{env.source.Get(), env.source->OwnerAccess(), &opener,
                                               nodes.Value().Get()};
        bool changed = false;
        return static_cast<bool>(SyncMaterialReferences(gather, material, changed));
    }

    CookContext Context(ObjectHandle package, uint64 id, CookOut& out) noexcept {
        entry.id = asset_test::FixedId(id);
        CookContext context;
        context.allocator = &env.allocator;
        context.registry = env.source.Get();
        context.access = env.source->OwnerAccess();
        context.package = package;
        context.entry = &entry;
        // 보는 노드는 쿠킹 키에 든다(MaterialCookProcessor::WriteDerivedKey).
        const Guid viewed = entry.copyUse.previewNode;
        context.cookKey = ContentHasher::Hash(
            viewed == Guid{}
                ? Span<const uint8>()
                : Span<const uint8>(reinterpret_cast<const uint8*>(&viewed), sizeof(viewed)));
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = &bulk;
        context.sink = &out.sink;
        context.failure = &out.failure;
        context.warnings = &out.warnings;
        context.dependencies = &opener;
        return context;
    }

    // 번역 대상 형식을 실제 형식 하나로 바꾼다(프로필 = backend 하나·형식 하나).
    bool UseFormat(const shader::ShaderFormatFacts& facts, StringView backendName) noexcept {
        for (shader::ShaderFormatFacts& slot : formats) {
            slot = facts;
        }

        profile.graphicsBackends.Clear();
        profile.shaderFormats.Clear();
        String backend(env.allocator);
        String key(env.allocator);
        String format(env.allocator);
        ShaderFormatList list(env.allocator);
        return backend.TryAssign(backendName).IsOk() && key.TryAssign(backendName).IsOk() &&
               format.TryAssign(facts.FormatId()).IsOk() &&
               list.formats.TryPushBack(Move(format)).IsOk() &&
               profile.graphicsBackends.TryPushBack(Move(backend)).IsOk() &&
               profile.shaderFormats.FindOrAdd(Move(key), Move(list)).IsOk();
    }

    Result<void> Cook(CookOut& out, NuggetCache* nuggets = nullptr, bool verify = false,
                      MaterialShaderBundleTable* table = nullptr) noexcept {
        MaterialCookProcessor processor(env.allocator,
                                        Span<const shader::ShaderFormatFacts>(formats), nullptr);
        processor.SetBundleTable(table);
        CookContext context = Context(packages[0].Handle(), MaterialIdValue, out);
        context.nuggets = nuggets;
        context.verifyNuggets = verify;
        return processor.Cook(context);
    }

    asset_test::AssetEnv env;
    TestOpener opener;
    MemoryBulkSource bulk;
    TargetProfile profile;
    AssetIndexEntry entry;
    shader::ShaderFormatFacts formats[TestFormats];
    RootRef<Package> packages[4];
    ObjectRegistry* editing = nullptr;
    ObjectHandle material{};
    ObjectHandle brick{};
    bool ready = false;
};

// 디스크 너겟 캐시다(임시 프로젝트).
struct NuggetScene {
    explicit NuggetScene(Allocator& sceneAllocator) noexcept
        : allocator(sceneAllocator), project("material_cook_nuggets"), settings(sceneAllocator) {
        ready = project.made &&
                static_cast<bool>(settings.localPath.TryAssign(NuggetDefaultLocalPath)) && Reopen();
    }

    bool Reopen() noexcept {
        cache.Reset();
        auto made = UniquePtr<NuggetCache>::TryMake(allocator, allocator,
                                                    platform::PhysicalFileSystem(), clock);
        if (!made) {
            return false;
        }

        cache = Move(made.Value());
        return static_cast<bool>(cache->Open(settings, project.Root()));
    }

    Allocator& allocator;
    asset_database_test::TempProject project;
    NuggetCacheSettings settings;
    NuggetSystemClock clock;
    UniquePtr<NuggetCache> cache;
    bool ready = false;
};

// 소스 sink다(넘긴 묶음의 형식·집합 id와 Report 코드를 모은다).
class TestBundleSink final : public shader::MaterialShaderBundleSink {
public:
    explicit TestBundleSink(Allocator& allocator) noexcept
        : formats(allocator), sets(allocator), reports(allocator), warnings(allocator) {
    }

    Result<void> Add(const shader::MaterialShaderBundle& bundle) noexcept override {
        String format(formats.GetAllocator());
        if (auto assigned = format.TryAssign(bundle.formatId); !assigned) {
            return assigned;
        }

        if (auto pushed = formats.TryPushBack(Move(format)); !pushed) {
            return pushed;
        }

        return sets.TryPushBack(bundle.shaderSetId);
    }

    Result<void> Report(const CookDiagnostic& diagnostic) noexcept override {
        if (auto pushed = warnings.TryPushBack(diagnostic.warning); !pushed) {
            return pushed;
        }

        return reports.TryPushBack(diagnostic.code);
    }

    Array<String> formats;
    Array<ContentHash> sets;
    Array<AssetDiagnosticCode> reports;
    Array<bool> warnings;
};

// 넘긴 묶음을 그대로 모은다(가리키는 값은 실행 안 테이블·프로필이 쥔다).
class KeepBundleSink final : public shader::MaterialShaderBundleSink {
public:
    explicit KeepBundleSink(Allocator& allocator) noexcept : bundles(allocator), inputs(allocator) {
    }

    // 정점 입력은 Add 동안만 빌린 값이라 복사한다(계약 — 원문·traits는 실행 안 테이블이 쥔다).
    Result<void> Add(const shader::MaterialShaderBundle& bundle) noexcept override {
        if (auto copied = inputs.TryAppend(bundle.vertexInputTypes); !copied) {
            return copied;
        }

        return bundles.TryPushBack(bundle);
    }

    Result<void> Report(const CookDiagnostic&) noexcept override {
        ++reports;
        return Result<void>::Success();
    }

    Array<shader::MaterialShaderBundle> bundles;
    Array<shader::VertexInputTypeId> inputs;
    uint32 reports = 0;
};

// 시험 다시 만들기 hook이다(record를 그대로, 또는 집합 id 하나를 바꿔 돌려준다).
class TestRebuilder final : public MaterialShaderSetRebuilder {
public:
    explicit TestRebuilder(const MaterialShaderBundleRecord& source) noexcept : source_(&source) {
    }

    Result<bool> Rebuild(const CookArtifactRequest&, const CookedManifestEntry&,
                         MaterialShaderBundleRecord& out) noexcept override {
        ++calls;
        Array<NuggetValue> parts(out.sets.GetAllocator());
        if (auto written = WriteMaterialShaderBundleRecord(*source_, parts); !written) {
            return Result<bool>::Failure(written.Error());
        }

        if (auto read = ReadMaterialShaderBundleRecord(parts.View(), out); !read) {
            return Result<bool>::Failure(read.Error());
        }

        if (differ) {
            out.sets[0].shaderSetId.bytes[0] ^= 0xffu;
        }

        return Result<bool>::Success(true);
    }

    uint64 NodeRevision() const noexcept override {
        return nodeRevision;
    }

    bool differ = false;
    uint32 calls = 0;
    uint64 nodeRevision = 1;

private:
    const MaterialShaderBundleRecord* source_;
};

// 머티리얼 텍스트 원본 임포트의 가짜 문맥이다(출력은 장면의 새 Material 패키지, OpenAsset은 장면
// 의존 열기의 대표 객체).
class SourceImportContext final : public AssetImportContext {
public:
    SourceImportContext(ProcessorScene& scene, StringView text, uint64 outputId) noexcept
        : scene_(scene), access_(scene.env.source->OwnerAccess()),
          source_{DefaultImportSourceRole, "Test.rmaterial",
                  Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount())},
          outputId_(outputId) {
    }

    Span<const AssetImportSource> Sources() const noexcept override {
        return Span<const AssetImportSource>(&source_, 1);
    }

    const void* Options() const noexcept override {
        return nullptr;
    }

    bool IsReimport() const noexcept override {
        return !existing.IsNull();
    }

    ObjectRegistry& Registry() noexcept override {
        return *scene_.env.source;
    }

    const ObjectAccessContext& Access() const noexcept override {
        return access_;
    }

    Result<ObjectHandle> Output(StringView key, TypeId) noexcept override {
        if (!key.IsEmpty() || !output.IsNull()) {
            return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
        }

        output = existing.IsNull() ? scene_.MakeAsset<Material>(outputId_, 3) : existing;
        return output.IsNull() ? Result<ObjectHandle>::Failure(ErrorCode::OutOfMemory)
                               : Result<ObjectHandle>::Success(output);
    }

    Result<BulkDataRef> AddBulk(ObjectHandle, Array<uint8>&&) noexcept override {
        return Result<BulkDataRef>::Failure(ErrorCode::Unsupported);
    }

    Result<void> Warn(AssetDiagnosticCode, uint64) noexcept override {
        return Result<void>::Success();
    }

    Result<void> Fail(AssetDiagnosticCode code, ErrorCode error, uint64 detail) noexcept override {
        failCode = code;
        failDetail = detail;
        return Result<void>::Failure(error);
    }

    Result<void> AddTag(StringView, StringView) noexcept override {
        return Result<void>::Success();
    }

    Span<const ImportTag> PreviousTags() const noexcept override {
        return {};
    }

    Result<ObjectHandle> OpenAsset(AssetId id) noexcept override {
        auto package = scene_.opener.Open(id, nullptr);
        if (!package) {
            return package;
        }

        return scene_.env.source->FindChild(access_, package.Value(), "");
    }

    Result<ObjectHandle> EditAsset(AssetId) noexcept override {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    usize GroupSize() const noexcept override {
        return 1;
    }

    usize GroupIndex() const noexcept override {
        return 0;
    }

    AssetId MemberAsset(usize) const noexcept override {
        return AssetId{};
    }

    ObjectHandle output{};
    // 재임포트가 돌려줄 기존 출력이다(null이면 새 임포트).
    ObjectHandle existing{};
    AssetDiagnosticCode failCode = AssetDiagnosticCode::None;
    uint64 failDetail = 0;

private:
    ProcessorScene& scene_;
    ObjectAccessContext access_;
    AssetImportSource source_;
    uint64 outputId_;
};

inline bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::material_cook_test
