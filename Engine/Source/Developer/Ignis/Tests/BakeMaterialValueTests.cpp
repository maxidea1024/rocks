// 조합 값 시험이다(Docs/Design/Ignis 14.9.3절 "시험(IG4a3b)"): 에디터 패키지의 파라미터 표·인스턴스
// 사슬 override(Scalar·Vector·DoubleVector·텍스처), 같은 번역을 나눠 쓰는 조합의 다른 값, 컬렉션
// 기본값과 base override, 공급이 컬렉션 값과 상수 블록을 줌, profile 근사 판정. 조합의 상수 블록이
// 쿠킹과 같은 길의 값과 같은 bit인지도 본다(IG4a3c).
#include "../Private/Material/BakeMaterialScan.h"
#include "../Private/Material/BakeMaterialValueBuild.h"
#include "BakeMaterialEvalFixture.h"
#include "BakeMaterialSupplyFixture.h"
#include "IgnisExtractFixture.h"
#include "SavedAssetFixture.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialReferenceTables.h>
#include <Material/ParameterCollection.generated.h>
#include <Material/ParameterCollection.h>
#include <Material/SubsurfaceProfile.generated.h>
#include <Material/SubsurfaceProfile.h>
#include <MaterialCompiler/MaterialConstants.h>
#include <MaterialCompiler/MaterialShaderTraitsBuilder.h>
#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialCompiler/MaterialTranslation.h>
#include <MaterialCompiler/MaterialTranslator.h>
#include <MaterialCook/MaterialArtifactBuild.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialCookTarget.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <MaterialCook/MaterialTranslationLinker.h>
#include <MaterialCook/MaterialTranslationNugget.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <MaterialRuntime/MaterialRuntime.h>
#include <MaterialSchema/MaterialGuidPinKey.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallProperties.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallProperties.h>
#include <MaterialSchema/Nodes/Functions/FunctionOutputProperties.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionOutputProperties.h>
#include <MaterialSchema/Nodes/Math/ComponentMaskProperties.generated.h>
#include <MaterialSchema/Nodes/Math/ComponentMaskProperties.h>
#include <MaterialSchema/Nodes/Parameters/DoubleVectorParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/DoubleVectorParameterProperties.h>
#include <MaterialSchema/Nodes/Parameters/ParameterCollectionValueProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/ParameterCollectionValueProperties.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.h>
#include <MaterialSchema/Nodes/Parameters/VectorParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/VectorParameterProperties.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameter2DProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameter2DProperties.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

using namespace rocks;
namespace bake_material_value_tests_file {

using namespace rocks::bake_material;
using namespace rocks::bake_material_test;
using namespace rocks::ignis_test;
using rocks::ignis_extract_test::Fixture;

namespace {

constexpr uint64 ValueHigh = 0x49474e5641000000ull;
constexpr AssetId RootId{Guid{ValueHigh, 1}};
constexpr AssetId MiddleId{Guid{ValueHigh, 2}};
constexpr AssetId LeafId{Guid{ValueHigh, 3}};
constexpr AssetId BrickId{Guid{ValueHigh, 4}};
constexpr AssetId StoneId{Guid{ValueHigh, 5}};
constexpr AssetId BaseCollectionId{Guid{ValueHigh, 6}};
constexpr AssetId CollectionId{Guid{ValueHigh, 7}};
constexpr AssetId ProfileId{Guid{ValueHigh, 8}};
constexpr AssetId FunctionId{Guid{ValueHigh, 9}};
constexpr Guid GlossId{ValueHigh, 0x11};
constexpr Guid TintId{ValueHigh, 0x12};
constexpr Guid OffsetId{ValueHigh, 0x13};
constexpr Guid TextureId{ValueHigh, 0x14};
constexpr Guid FogId{ValueHigh, 0x21};
constexpr Guid SkyId{ValueHigh, 0x22};
constexpr Guid FunctionGraphId{ValueHigh, 0x31};
constexpr Guid FunctionOutputId{ValueHigh, 0x32};
constexpr float RootGloss = 0.25f;
constexpr float MiddleGloss = 0.5f;
constexpr float LeafGloss = 0.75f;
// float 하나로 정확하지 않은 값이다(tile·offset 두 word가 필요하다).
constexpr double LeafOffsetX = 40000000.25;

// 조합 하나를 번역하고 값을 만든 결과다.
struct BuiltValues {
    explicit BuiltValues(Allocator& allocator) noexcept
        : translation(allocator), values(allocator) {
    }

    material::MaterialTranslation translation;
    BakeMaterialValues values;
    BakeMaterialValueStatus status = BakeMaterialValueStatus::LinkFailed;
    ContentHash variantHash;
};

struct ValueScene {
    ValueScene() noexcept
        : opener(fixture.set, opens), catalog(fixture.env.allocator, *Registry().Names()) {
        ready = fixture.ready && catalog.Initialize().IsOk();
    }

    ObjectRegistry& Registry() noexcept {
        return fixture.set.Registry();
    }

    MaterialCookGatherContext Gather() noexcept {
        return MaterialCookGatherContext{&Registry(), fixture.set.Access(), &opener,
                                         &catalog.Nodes()};
    }

    ObjectHandle Representative(AssetId id) noexcept {
        auto package = fixture.set.Open(id);
        auto found = package ? Registry().FindChild(fixture.set.Access(), package.Value(), "")
                             : Result<ObjectHandle>::Failure(package.Error());
        return found ? found.Value() : ObjectHandle{};
    }

    // T 에셋 패키지를 만들고 edit(T&)로 채운다.
    template <typename T, typename Edit>
    bool MakeAsset(AssetId id, StringView path, Edit&& edit) noexcept {
        auto logical = ParseLogicalPath(fixture.env.allocator, path);
        if (!logical || !fixture.set.Create(logical.Value(), GeneratedType<T>::Id(), id)) {
            return false;
        }

        auto borrowed = Registry().ResolveForWrite<T>(fixture.set.Access(), Representative(id));
        auto value = borrowed ? borrowed.Value().Get() : Result<T*>::Failure(borrowed.Error());
        return value && edit(*value.Value());
    }

    Name Intern(StringView text) noexcept {
        auto name = Registry().Names()->TryIntern(text);
        return name ? name.Value() : Name{};
    }

    // 그래프 참조를 참조 필드에 맞춘다(저장이 하는 일).
    bool Sync(AssetId id) noexcept {
        bool changed = false;
        return SyncMaterialReferences(Gather(), Representative(id), changed).IsOk();
    }

    // id 조합을 번역하고 값을 만든다. shared가 있으면 값은 그 모듈로 만든다(추출이 variantHash가
    // 같은 조합의 번역을 나눠 쓰는 길).
    bool Build(AssetId id, BuiltValues& out, const BuiltValues* shared = nullptr) noexcept {
        Allocator& allocator = fixture.env.allocator;
        const ObjectHandle representative = Representative(id);
        MaterialTranslationPrepared prepared(allocator);
        if (!prepared.Prepare(Gather(), catalog, representative)) {
            return false;
        }

        material::MaterialTranslationTarget target = MakeMaterialTranslationTarget(
            material::MaterialQualityLevel::None, fixture.Formats()[0]);
        target.lightBake = true;
        auto key = prepared.TranslationKey(Registry(), fixture.set.Access(), catalog, nullptr,
                                           target, Guid{});
        if (!key ||
            !material::TranslateMaterial(
                allocator, prepared.Input(catalog, *Registry().Names(), nullptr, target),
                out.translation) ||
            !out.translation.succeeded) {
            return false;
        }

        out.variantHash = key.Value();
        BakeMaterialValueInputs inputs;
        inputs.registry = &Registry();
        inputs.access = fixture.set.Access();
        inputs.catalog = &catalog;
        inputs.prepared = &prepared;
        inputs.module = shared != nullptr ? &shared->translation.module : &out.translation.module;
        inputs.representative = representative;
        inputs.asset = id;
        auto status = BuildBakeMaterialValues(allocator, inputs, out.values);
        if (!status) {
            return false;
        }

        out.status = status.Value();
        return true;
    }

    // built(id 조합)의 상수 블록을 쿠킹과 같은 길로 계산한다: 생성 원문 → 번역 값 → 연결 →
    // artifact 전체 → 런타임 평가. 텍스처 slot이 없는 머티리얼만 받는다.
    bool CookConstants(AssetId id, const BuiltValues& built, Array<float>& out) noexcept {
        Allocator& allocator = fixture.env.allocator;
        NamePool& names = *Registry().Names();
        const ObjectHandle representative = Representative(id);
        MaterialTranslationPrepared prepared(allocator);
        if (!prepared.Prepare(Gather(), catalog, representative)) {
            return false;
        }

        const material::IrModule& module = built.translation.module;
        const Guid root = prepared.RootId().value;
        material::MaterialGeneratedSource source(allocator);
        material::MaterialConstants constants(allocator);
        material::MaterialShaderTraits traits(allocator);
        MaterialTranslationValue value(allocator);
        if (!material::WriteMaterialSource(allocator, module, prepared.Traits(), root, Guid{},
                                           source) ||
            !source.succeeded || !material::BuildMaterialConstants(module, constants) ||
            !material::MakeMaterialShaderTraits(built.translation, prepared.Traits(),
                                                material::MaterialQualityLevel::None, traits) ||
            !MakeMaterialTranslationValue(names, built.translation, source, constants, Move(traits),
                                          root, value)) {
            return false;
        }

        MaterialTranslationLinkSource linkSource;
        linkSource.origins = value.origins.View();
        linkSource.parameters = value.parameters.View();
        linkSource.textures = value.textures.View();
        linkSource.collections = value.collections.View();
        linkSource.steps = value.steps.View();
        MaterialTranslationLinker linker(allocator, prepared.LinkInputs(catalog, id));
        Array<material::MaterialParameterInfo> table(allocator);
        if (!linker.AddOrigins(linkSource.origins)) {
            return false;
        }

        auto conflict = linker.Finish(names, table);
        if (!conflict || conflict.Value()) {
            return false;
        }

        auto links = linker.Link(linkSource);
        material::MaterialArtifact artifact(allocator);
        if (!links || !MakeMaterialArtifact(value, names, links.Value(), artifact) ||
            !out.TryResize(static_cast<usize>(artifact.floatVectors) *
                           material::MaterialConstantWorkspace::ComponentsPerValue)) {
            return false;
        }

        material::MaterialConstantInputs inputs;
        inputs.parameters = built.values.parameters.View();
        material::MaterialConstantWorkspace workspace(allocator);
        return material::EvaluateMaterialConstants(artifact, inputs, workspace,
                                                   Span<float>(out.Data(), out.Size()))
            .IsOk();
    }

    Fixture fixture;
    uint64 opens = 0;
    EditorDependencyOpener opener;
    MaterialCookCatalog catalog;
    bool ready = false;
};

// 번역 모듈의 파라미터 identity가 가리키는 조합 표 항목이다. 없으면 null이다.
const material::MaterialParameterInfo* ParameterOf(const BakeMaterialValues& values,
                                                   const material::IrModule& module,
                                                   Guid identity) noexcept {
    const Span<const material::IrParameter> parameters = module.Parameters();
    for (usize index = 0; index < parameters.Size(); ++index) {
        if (parameters[index].id == identity && index < values.program.parameters.Size() &&
            values.program.parameters[index] < values.parameters.Size()) {
            return &values.parameters[values.program.parameters[index]];
        }
    }

    return nullptr;
}

// 파라미터 노드 id로 찾는다(함수 scope가 하나인 모듈).
const material::MaterialParameterInfo* ParameterNamed(const BakeMaterialValues& values,
                                                      const material::IrModule& module,
                                                      Guid parameterId) noexcept {
    for (const material::IrParameterOrigin& origin : module.ParameterOrigins()) {
        if (origin.parameterId == parameterId) {
            return ParameterOf(values, module, origin.identity);
        }
    }

    return nullptr;
}

// Tint.RGB + Gloss + Offset.X + Texture.RGB → BaseColor인 머티리얼이다.
Result<void> BuildParameterGraph(ValueScene& scene, TestMaterialGraph& graph) noexcept {
    material::VectorParameterProperties tint(graph.registry.ObjectAllocator());
    tint.parameterName = scene.Intern("Tint");
    tint.parameterId = TintId;
    tint.defaultValue = LinearColor(0.1f, 0.2f, 0.3f, 1.0f);
    material::ScalarParameterProperties gloss;
    gloss.parameterName = scene.Intern("Gloss");
    gloss.parameterId = GlossId;
    gloss.defaultValue = RootGloss;
    material::DoubleVectorParameterProperties offset;
    offset.parameterName = scene.Intern("Offset");
    offset.parameterId = OffsetId;
    offset.defaultValue = Vec4d(1.0, 2.0, 3.0, 4.0);
    material::TextureSampleParameter2DProperties sample(graph.registry.ObjectAllocator());
    sample.texture.assetId = BrickId;
    sample.parameterName = scene.Intern("Surface");
    sample.parameterId = TextureId;
    const Guid tintNode = TestMaterialNode(1);
    const Guid glossNode = TestMaterialNode(2);
    const Guid offsetNode = TestMaterialNode(3);
    const Guid sampleNode = TestMaterialNode(4);
    const Guid sums[] = {TestMaterialNode(5), TestMaterialNode(6), TestMaterialNode(7)};
    const Result<void> steps[] = {
        graph.Add(tintNode, "Material.VectorParameter", tint),
        graph.Add(glossNode, "Material.ScalarParameter", gloss),
        graph.Add(offsetNode, "Material.DoubleVectorParameter", offset),
        graph.Add(sampleNode, "Material.TextureSampleParameter2D", sample),
        graph.Add(sums[0], "Material.Add"),
        graph.Add(sums[1], "Material.Add"),
        graph.Add(sums[2], "Material.Add"),
        graph.Connect(tintNode, "RGB", sums[0], "A"),
        graph.Connect(glossNode, "Result", sums[0], "B"),
        graph.Connect(sums[0], "Result", sums[1], "A"),
        graph.Connect(sampleNode, "RGB", sums[1], "B"),
        graph.Connect(sums[1], "Result", sums[2], "A"),
        graph.Connect(offsetNode, "X", sums[2], "B"),
        graph.ToSurface(sums[2], "BaseColor")};
    for (const Result<void>& step : steps) {
        if (!step) {
            return Result<void>::Failure(step.Error());
        }
    }

    return Result<void>::Success();
}

void SetKey(material::ParameterKey& key, Guid id) noexcept {
    key.ownerAssetId = RootId;
    key.parameterId = id;
}

// Gloss 하나를 내는 함수를 부르는 노드들이다.
constexpr Guid CallNodes[] = {TestMaterialNode(1), TestMaterialNode(2)};

// 함수를 두 번 불러 더하는 루트와, 둘째 호출의 Gloss만 바꾸는 인스턴스(LeafId)를 만든다.
bool MakeFunctionCalls(ValueScene& scene) noexcept {
    ObjectRegistry& registry = scene.Registry();
    if (!scene.MakeAsset<MaterialFunction>(
            FunctionId, "/Game/Ignis/MF_Gloss", [&](MaterialFunction& value) noexcept {
                value.graph.domain = scene.Intern("MaterialFunction");
                value.graph.mainGraph = FunctionGraphId;
                nodegraph::Graph main(registry.ObjectAllocator());
                main.id = FunctionGraphId;
                if (!value.graph.graphs.TryPushBack(Move(main))) {
                    return false;
                }

                material::ScalarParameterProperties gloss;
                gloss.parameterName = scene.Intern("Gloss");
                gloss.parameterId = GlossId;
                gloss.defaultValue = RootGloss;
                material::FunctionOutputProperties output(registry.ObjectAllocator());
                output.outputName = scene.Intern("Result");
                output.id = FunctionOutputId;
                TestMaterialGraph graph{registry, scene.fixture.set.Access(), value.graph};
                return graph.Add(TestMaterialNode(1), "Material.ScalarParameter", gloss).IsOk() &&
                       graph.Add(TestMaterialNode(2), "Material.FunctionOutput", output).IsOk() &&
                       graph.Connect(TestMaterialNode(1), "Result", TestMaterialNode(2), "A")
                           .IsOk();
            })) {
        return false;
    }

    const auto pin = material::MaterialGuidPinKey(*registry.Names(), "P_", FunctionOutputId);
    if (!pin.IsOk()) {
        return false;
    }

    if (!MakeTestMaterial(
            scene.fixture.set, RootId, "/Game/Ignis/M_Calls",
            [&](TestMaterialGraph& graph, Material&) noexcept {
                const Guid sum = TestMaterialNode(3);
                if (auto added = graph.Add(sum, "Material.Add"); !added) {
                    return added;
                }

                const StringView inputs[] = {"A", "B"};
                for (usize index = 0; index < 2; ++index) {
                    material::FunctionCallProperties call(registry.ObjectAllocator());
                    call.materialFunction.assetId = FunctionId;
                    material::FunctionCallOutput output;
                    output.id = FunctionOutputId;
                    output.outputName = scene.Intern("Result");
                    if (auto pushed = call.outputs.TryPushBack(output); !pushed) {
                        return pushed;
                    }

                    if (auto added = graph.Add(CallNodes[index], "Material.FunctionCall", call);
                        !added) {
                        return added;
                    }

                    nodegraph::GraphEdge edge;
                    edge.fromNode = CallNodes[index];
                    edge.fromPin = pin.Value();
                    edge.toNode = sum;
                    edge.toPin = scene.Intern(inputs[index]);
                    if (auto pushed = graph.document.graphs[0].edges.TryPushBack(edge); !pushed) {
                        return pushed;
                    }
                }

                return graph.ToSurface(sum, "BaseColor");
            })) {
        return false;
    }

    if (!scene.Sync(RootId)) {
        return false;
    }

    return MakeTestInstance(
               scene.fixture.set, LeafId, "/Game/Ignis/MI_Calls", RootId,
               [&](ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                   MaterialInstance& value) noexcept {
                   material::ScalarParameterOverride gloss(registry.ObjectAllocator());
                   gloss.key.ownerAssetId = FunctionId;
                   gloss.key.parameterId = GlossId;
                   gloss.key.scope.kind = material::ParameterScopeKind::FunctionCall;
                   gloss.value = LeafGloss;
                   if (auto pushed = gloss.key.scope.callPath.TryPushBack(CallNodes[1]); !pushed) {
                       return pushed;
                   }

                   return value.scalarOverrides.TryPushBack(Move(gloss));
               })
        .IsOk();
}

} // namespace

// 루트 ← middle(Gloss·텍스처) ← leaf(Gloss·Tint·Offset): 세 조합은 같은 번역 키이고 값은 다르다.
// 상수 프로그램의 파라미터 번호는 조합 표의 그 값을 가리킨다.
TEST(BakeMaterialValues_InstanceChainOverrides) {
    ValueScene scene;
    REQUIRE(scene.ready);
    EditorPackageSet& set = scene.fixture.set;
    const auto untouched = [](Texture2D&) noexcept { return true; };
    REQUIRE(scene.MakeAsset<Texture2D>(BrickId, "/Game/Ignis/T_Brick", untouched));
    REQUIRE(scene.MakeAsset<Texture2D>(StoneId, "/Game/Ignis/T_Stone", untouched));
    REQUIRE(MakeTestMaterial(set, RootId, "/Game/Ignis/M_Values",
                             [&](TestMaterialGraph& graph, Material&) noexcept {
                                 return BuildParameterGraph(scene, graph);
                             }));
    REQUIRE(scene.Sync(RootId));
    const ObjectHandle stone = scene.Representative(StoneId);
    REQUIRE(MakeTestInstance(
        set, MiddleId, "/Game/Ignis/MI_Middle", RootId,
        [&](ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle self,
            MaterialInstance& value) noexcept {
            material::ScalarParameterOverride gloss(registry.ObjectAllocator());
            SetKey(gloss.key, GlossId);
            gloss.value = MiddleGloss;
            if (auto pushed = value.scalarOverrides.TryPushBack(Move(gloss)); !pushed) {
                return pushed;
            }

            auto index = registry.AddElement(access, self, value.textureOverrides);
            if (!index) {
                return Result<void>::Failure(index.Error());
            }

            auto& item = value.textureOverrides[index.Value()];
            SetKey(item.key, TextureId);
            return registry.SetElementReference(access, self, value.textureOverrides, index.Value(),
                                                item.value, stone);
        }));
    REQUIRE(MakeTestInstance(
        set, LeafId, "/Game/Ignis/MI_Leaf", MiddleId,
        [](ObjectRegistry& registry, const ObjectAccessContext&, ObjectHandle,
           MaterialInstance& value) noexcept {
            material::ScalarParameterOverride gloss(registry.ObjectAllocator());
            SetKey(gloss.key, GlossId);
            gloss.value = LeafGloss;
            material::VectorParameterOverride tint(registry.ObjectAllocator());
            SetKey(tint.key, TintId);
            tint.value = LinearColor(0.5f, 0.625f, 0.75f, 0.875f);
            material::DoubleVectorParameterOverride offset(registry.ObjectAllocator());
            SetKey(offset.key, OffsetId);
            offset.x = LeafOffsetX;
            if (auto pushed = value.scalarOverrides.TryPushBack(Move(gloss)); !pushed) {
                return pushed;
            }

            if (auto pushed = value.vectorOverrides.TryPushBack(Move(tint)); !pushed) {
                return pushed;
            }

            return value.doubleVectorOverrides.TryPushBack(Move(offset));
        }));

    Allocator& allocator = scene.fixture.env.allocator;
    BuiltValues root(allocator);
    BuiltValues middle(allocator);
    BuiltValues leaf(allocator);
    REQUIRE(scene.Build(RootId, root) && scene.Build(MiddleId, middle) &&
            scene.Build(LeafId, leaf, &root));
    CHECK(root.status == BakeMaterialValueStatus::Ready);
    CHECK(middle.status == BakeMaterialValueStatus::Ready);
    CHECK(leaf.status == BakeMaterialValueStatus::Ready);
    CHECK(middle.variantHash == root.variantHash);
    CHECK(leaf.variantHash == root.variantHash);
    CHECK(leaf.values.overriddenProfile.IsNull());

    const material::IrModule& module = root.translation.module;
    const auto* rootGloss = ParameterNamed(root.values, module, GlossId);
    const auto* middleGloss = ParameterNamed(middle.values, module, GlossId);
    const auto* leafGloss = ParameterNamed(leaf.values, module, GlossId);
    REQUIRE(rootGloss != nullptr && middleGloss != nullptr && leafGloss != nullptr);
    CHECK(rootGloss->defaults[0] == RootGloss);
    CHECK(middleGloss->defaults[0] == MiddleGloss);
    CHECK(leafGloss->defaults[0] == LeafGloss);

    const auto* rootTint = ParameterNamed(root.values, module, TintId);
    const auto* leafTint = ParameterNamed(leaf.values, module, TintId);
    REQUIRE(rootTint != nullptr && leafTint != nullptr);
    CHECK(static_cast<float>(rootTint->defaults[0]) == 0.1f && rootTint->defaults[3] == 1.0);
    CHECK(leafTint->defaults[0] == 0.5 && leafTint->defaults[3] == 0.875);

    const auto* leafOffset = ParameterNamed(leaf.values, module, OffsetId);
    REQUIRE(leafOffset != nullptr);
    CHECK(leafOffset->defaults[0] == LeafOffsetX);
    CHECK(leafOffset->defaults[1] == 0.0);

    // 텍스처 slot은 override를 반영한다(leaf는 middle 것을 물려받는다).
    REQUIRE(root.values.slotTextures.Size() == 1 && leaf.values.slotTextures.Size() == 1);
    CHECK(root.values.slotTextures[0] == BrickId);
    CHECK(middle.values.slotTextures[0] == StoneId);
    CHECK(leaf.values.slotTextures[0] == StoneId);
}

// 그래프가 같고 파라미터 기본값만 다른 두 루트는 번역을 나누고 값은 각자 것이다. 다른 그래프의
// 모듈을 주면 연결할 수 없다(LinkFailed — 추출은 IGN033 detail 3으로 낸다).
TEST(BakeMaterialValues_SharedModule) {
    ValueScene scene;
    REQUIRE(scene.ready);
    const auto makeGloss = [&](AssetId id, StringView path, Guid parameter, float value) noexcept {
        return MakeTestMaterial(
            scene.fixture.set, id, path, [&](TestMaterialGraph& graph, Material&) noexcept {
                material::ScalarParameterProperties gloss;
                gloss.parameterName = scene.Intern("Gloss");
                gloss.parameterId = parameter;
                gloss.defaultValue = value;
                if (auto added = graph.Add(TestMaterialNode(1), "Material.ScalarParameter", gloss);
                    !added) {
                    return added;
                }

                return graph.ToSurface(TestMaterialNode(1), "BaseColor");
            });
    };
    REQUIRE(makeGloss(RootId, "/Game/Ignis/M_GlossA", GlossId, RootGloss));
    REQUIRE(makeGloss(MiddleId, "/Game/Ignis/M_GlossB", GlossId, MiddleGloss));
    REQUIRE(makeGloss(LeafId, "/Game/Ignis/M_Other", TintId, LeafGloss));
    Allocator& allocator = scene.fixture.env.allocator;
    BuiltValues first(allocator);
    BuiltValues second(allocator);
    BuiltValues other(allocator);
    REQUIRE(scene.Build(RootId, first) && scene.Build(MiddleId, second, &first) &&
            scene.Build(LeafId, other, &first));
    CHECK(second.variantHash == first.variantHash);
    CHECK(first.status == BakeMaterialValueStatus::Ready);
    CHECK(second.status == BakeMaterialValueStatus::Ready);
    CHECK(other.status == BakeMaterialValueStatus::LinkFailed);

    const material::IrModule& module = first.translation.module;
    const auto* firstGloss = ParameterNamed(first.values, module, GlossId);
    const auto* secondGloss = ParameterNamed(second.values, module, GlossId);
    REQUIRE(firstGloss != nullptr && secondGloss != nullptr);
    CHECK(firstGloss->defaults[0] == RootGloss);
    CHECK(secondGloss->defaults[0] == MiddleGloss);
}

// 같은 함수를 두 번 부르면 같은 parameterId가 호출 scope마다 다른 파라미터다. 한 호출의 override는
// 그 호출 값만 바꾼다.
TEST(BakeMaterialValues_FunctionCallScopes) {
    ValueScene scene;
    REQUIRE(scene.ready);
    REQUIRE(MakeFunctionCalls(scene));
    BuiltValues leaf(scene.fixture.env.allocator);
    REQUIRE(scene.Build(LeafId, leaf));
    REQUIRE(leaf.status == BakeMaterialValueStatus::Ready);
    CHECK(leaf.values.parameters.Size() == 2);
    const material::IrModule& module = leaf.translation.module;
    uint32 matched = 0;
    for (const material::IrParameterOrigin& origin : module.ParameterOrigins()) {
        REQUIRE(origin.callPath.Size() == 1);
        const auto* info = ParameterOf(leaf.values, module, origin.identity);
        REQUIRE(info != nullptr);
        CHECK(info->defaults[0] == (origin.callPath[0] == CallNodes[1] ? LeafGloss : RootGloss));
        ++matched;
    }

    CHECK(matched == 2);
}

// 보관(14.20.9절): 함수를 고치면 그것을 부르는 조합만 다시 준비한다. 번역은 함수의 그래프가 바뀔
// 때만 다시 한다.
TEST(BakeMaterialValues_FunctionEditsRemakeCallers) {
    using ignis_extract_test::MatchesFresh;
    ValueScene scene;
    REQUIRE(scene.ready);
    REQUIRE(MakeFunctionCalls(scene));
    Fixture& fixture = scene.fixture;
    REQUIRE(fixture.Build());
    SoftObjectRef<MaterialBase> leaf(fixture.env.allocator);
    REQUIRE(leaf.TryAssign(LeafId, "").IsOk());
    REQUIRE(fixture.EditPart(CornellPart::Floor, [&](StaticMeshComponent& component) noexcept {
        return component.SetMaterial(0, leaf);
    }));
    const auto remakes = [&](const bake_extract::ExtractMadeCounts& expected) noexcept {
        return ignis_extract_test::RemakesOnly(fixture.GetWorld(), fixture.Options(), fixture.cache,
                                               expected);
    };
    BakeExtractResult first;
    REQUIRE(MatchesFresh(fixture.GetWorld(), fixture.Options(), fixture.cache, first));
    REQUIRE(first.status == BakeExtractStatus::Ok);
    CHECK(remakes({}));
    REQUIRE(fixture.set.MarkDirty(FunctionId).IsOk());
    CHECK(remakes({.materials = 1}));
    REQUIRE(EditAsset<MaterialFunction>(fixture, FunctionId, [](MaterialFunction& value) noexcept {
        // 출력에 이은 선을 끊는다.
        value.graph.graphs[0].edges.Clear();
    }));
    BakeExtractResult cut;
    CHECK(MatchesFresh(fixture.GetWorld(), fixture.Options(), fixture.cache, cut));
    CHECK(fixture.cache.made.materials == 1 && fixture.cache.made.translations == 1);
}

// 보관(14.20.9절): 덮어쓴 profile이 사라지면 인스턴스를 다시 준비한다. 고치기만 하면 그대로 쓴다.
TEST(BakeMaterialValues_LostProfileRemakesInstance) {
    ignis_extract_test::SavedAssetFixture saved("ignis-profile");
    REQUIRE(saved.ready);
    Fixture& fixture = saved.fixture;
    REQUIRE(fixture.Build());
    auto path = ParseLogicalPath(fixture.env.allocator, "/Game/Ignis/SP_Lost");
    REQUIRE((path &&
             fixture.set.Create(path.Value(), GeneratedType<SubsurfaceProfile>::Id(), ProfileId)));
    auto package = fixture.set.Open(ProfileId);
    REQUIRE(static_cast<bool>(package));
    auto profile = fixture.set.Registry().FindChild(fixture.set.Access(), package.Value(), "");
    REQUIRE(static_cast<bool>(profile));
    REQUIRE(MakeConstantLitMaterial(fixture.set, RootId, "/Game/Ignis/M_Profile", CornellWhite));
    REQUIRE(MakeTestInstance(fixture.set, LeafId, "/Game/Ignis/MI_Profile", RootId,
                             [&](ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle self, MaterialInstance& value) noexcept {
                                 value.overrideSubsurfaceProfile = true;
                                 return registry.SetReference(access, self,
                                                              value.subsurfaceProfileOverride,
                                                              profile.Value());
                             }));
    const AssetId assets[] = {LeafId, RootId, ProfileId};
    REQUIRE(saved.Store(assets));
    SoftObjectRef<MaterialBase> instance(fixture.env.allocator);
    REQUIRE(instance.TryAssign(LeafId, "").IsOk());
    REQUIRE(fixture.EditPart(CornellPart::Floor, [&](StaticMeshComponent& component) noexcept {
        return component.SetMaterial(0, instance);
    }));
    const auto remakes = [&](const bake_extract::ExtractMadeCounts& expected) noexcept {
        return ignis_extract_test::RemakesOnly(fixture.GetWorld(), fixture.Options(), fixture.cache,
                                               expected);
    };
    BakeExtractResult first;
    REQUIRE(ignis_extract_test::MatchesFresh(fixture.GetWorld(), fixture.Options(), fixture.cache,
                                             first));
    REQUIRE(first.status == BakeExtractStatus::Ok);
    REQUIRE((fixture.set.Open(ProfileId) && fixture.set.MarkDirty(ProfileId)));
    CHECK(remakes({}));
    REQUIRE((fixture.set.Close(ProfileId) && saved.RemoveFile("SP_Lost")));
    CHECK(remakes({.materials = 1}));
}

// 컬렉션: base 상속을 펼친 기본값에 가까운 base override가 이기고, 공급이 벡터 번호로 읽는다.
TEST(BakeMaterialValues_Collection) {
    ValueScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.MakeAsset<ParameterCollection>(BaseCollectionId, "/Game/Ignis/PC_Base",
                                                 [](ParameterCollection& value) noexcept {
                                                     material::ScalarCollectionParameter fog;
                                                     fog.id = FogId;
                                                     fog.defaultValue = 0.25f;
                                                     return value.scalars.TryPushBack(fog).IsOk();
                                                 }));
    const ObjectHandle base = scene.Representative(BaseCollectionId);
    REQUIRE(scene.MakeAsset<ParameterCollection>(
        CollectionId, "/Game/Ignis/PC_Child", [&](ParameterCollection& value) noexcept {
            material::VectorCollectionParameter sky;
            sky.id = SkyId;
            sky.defaultValue = LinearColor(0.5f, 0.625f, 0.75f, 0.875f);
            material::ScalarCollectionBaseOverride fog;
            fog.parameterId = FogId;
            fog.value = 0.375f;
            return value.vectors.TryPushBack(sky).IsOk() &&
                   value.scalarBaseOverrides.TryPushBack(fog).IsOk() &&
                   scene.Registry()
                       .SetReference(scene.fixture.set.Access(), scene.Representative(CollectionId),
                                     value.base, base)
                       .IsOk();
        }));
    REQUIRE(MakeTestMaterial(
        scene.fixture.set, RootId, "/Game/Ignis/M_Collection",
        [&](TestMaterialGraph& graph, Material&) noexcept {
            const Guid nodes[] = {TestMaterialNode(1), TestMaterialNode(2)};
            const Guid ids[] = {FogId, SkyId};
            for (usize index = 0; index < 2; ++index) {
                material::ParameterCollectionValueProperties properties;
                properties.collection.assetId = CollectionId;
                properties.parameterId = ids[index];
                if (auto added =
                        graph.Add(nodes[index], "Material.ParameterCollectionValue", properties);
                    !added) {
                    return added;
                }
            }

            material::ComponentMaskProperties mask;
            mask.r = true;
            mask.g = true;
            mask.b = true;
            const Guid maskNode = TestMaterialNode(3);
            const Guid sum = TestMaterialNode(4);
            const Result<void> steps[] = {graph.Add(maskNode, "Material.ComponentMask", mask),
                                          graph.Add(sum, "Material.Add"),
                                          graph.Connect(nodes[1], "Result", maskNode, "Input"),
                                          graph.Connect(maskNode, "Result", sum, "A"),
                                          graph.Connect(nodes[0], "Result", sum, "B"),
                                          graph.ToSurface(sum, "BaseColor")};
            for (const Result<void>& step : steps) {
                if (!step) {
                    return Result<void>::Failure(step.Error());
                }
            }

            return Result<void>::Success();
        }));
    REQUIRE(scene.Sync(RootId));
    BuiltValues built(scene.fixture.env.allocator);
    REQUIRE(scene.Build(RootId, built));
    REQUIRE(built.status == BakeMaterialValueStatus::Ready);
    REQUIRE(built.values.collections.Size() == 1);
    CHECK(built.values.collections[0].asset == CollectionId.value);
    CHECK(built.values.collections[0].vectorCount == 2);

    SupplyFixture f;
    BakeMaterialSupply supply(f.table, built.values, f.view);
    bool seen[2] = {};
    for (const material::IrValue& value : built.translation.module.Values()) {
        if (value.op != material::IrOp::CollectionValue) {
            continue;
        }

        uint32 words[material::MaxIrComponents] = {};
        const BakeMaterialSlot slot{words, material::MaxIrComponents, false};
        REQUIRE(supply.Collection(value, slot).IsOk());
        REQUIRE(value.immediate[2] < 2);
        seen[value.immediate[2]] = true;
        if (value.immediate[2] == 0) {
            CHECK(FloatOf(words[0]) == 0.375f && FloatOf(words[1]) == 0.0f);
        } else {
            CHECK(FloatOf(words[0]) == 0.5f && FloatOf(words[3]) == 0.875f);
        }

        // 다른 컬렉션·범위 밖 벡터·폭 불일치는 오류다.
        material::IrValue wrong = value;
        wrong.immediate[2] = 2;
        CHECK(supply.Collection(wrong, slot).Error() == ErrorCode::InvalidArgument);
        wrong = value;
        wrong.immediate[1] ^= 1;
        CHECK(supply.Collection(wrong, slot).Error() == ErrorCode::InvalidArgument);
        CHECK(supply.Collection(value, BakeMaterialSlot{words, 1, false}).Error() ==
              ErrorCode::TypeMismatch);
    }

    CHECK(seen[0] && seen[1]);
}

// 조합의 상수 블록은 쿠킹과 같은 길(생성 원문 → 번역 값 → artifact → 런타임 평가)의 값과 같은
// bit다. 식은 Tint.RGB / Gloss + Offset.X이고, 인스턴스는 Gloss를 0으로 덮는다(런타임의 안전 제수
// 규칙 — 셰이더 나누기면 무한대). 공급은 그 float를 그대로 준다.
TEST(BakeMaterialValues_ConstantsMatchCook) {
    ValueScene scene;
    REQUIRE(scene.ready);
    REQUIRE(MakeTestMaterial(
        scene.fixture.set, RootId, "/Game/Ignis/M_Expression",
        [&](TestMaterialGraph& graph, Material&) noexcept {
            material::VectorParameterProperties tint(graph.registry.ObjectAllocator());
            tint.parameterName = scene.Intern("Tint");
            tint.parameterId = TintId;
            tint.defaultValue = LinearColor(0.1f, 0.2f, 0.3f, 1.0f);
            material::ScalarParameterProperties gloss;
            gloss.parameterName = scene.Intern("Gloss");
            gloss.parameterId = GlossId;
            gloss.defaultValue = RootGloss;
            material::DoubleVectorParameterProperties offset;
            offset.parameterName = scene.Intern("Offset");
            offset.parameterId = OffsetId;
            // BaseColor는 saturate하므로 루트 값(0.1 / 0.25 + 0.0625)은 1보다 작게 둔다. 1을 넘는
            // 인스턴스 값과 달라야 override를 볼 수 있다.
            offset.defaultValue = Vec4d(0.0625, 2.0, 3.0, 4.0);
            const Guid tintNode = TestMaterialNode(1);
            const Guid glossNode = TestMaterialNode(2);
            const Guid offsetNode = TestMaterialNode(3);
            const Guid divideNode = TestMaterialNode(4);
            const Guid sumNode = TestMaterialNode(5);
            const Result<void> steps[] = {
                graph.Add(tintNode, "Material.VectorParameter", tint),
                graph.Add(glossNode, "Material.ScalarParameter", gloss),
                graph.Add(offsetNode, "Material.DoubleVectorParameter", offset),
                graph.Add(divideNode, "Material.Divide"),
                graph.Add(sumNode, "Material.Add"),
                graph.Connect(tintNode, "RGB", divideNode, "A"),
                graph.Connect(glossNode, "Result", divideNode, "B"),
                graph.Connect(divideNode, "Result", sumNode, "A"),
                graph.Connect(offsetNode, "X", sumNode, "B"),
                graph.ToSurface(sumNode, "BaseColor")};
            for (const Result<void>& step : steps) {
                if (!step) {
                    return Result<void>::Failure(step.Error());
                }
            }

            return Result<void>::Success();
        }));
    REQUIRE(MakeTestInstance(
        scene.fixture.set, LeafId, "/Game/Ignis/MI_Expression", RootId,
        [](ObjectRegistry& registry, const ObjectAccessContext&, ObjectHandle,
           MaterialInstance& value) noexcept {
            material::ScalarParameterOverride gloss(registry.ObjectAllocator());
            SetKey(gloss.key, GlossId);
            gloss.value = 0.0f;
            material::DoubleVectorParameterOverride offset(registry.ObjectAllocator());
            SetKey(offset.key, OffsetId);
            offset.x = LeafOffsetX;
            if (auto pushed = value.scalarOverrides.TryPushBack(Move(gloss)); !pushed) {
                return pushed;
            }

            return value.doubleVectorOverrides.TryPushBack(Move(offset));
        }));

    Allocator& allocator = scene.fixture.env.allocator;
    const AssetId assets[] = {RootId, LeafId};
    Array<float> cooked[] = {Array<float>(allocator), Array<float>(allocator)};
    for (usize index = 0; index < 2; ++index) {
        BuiltValues built(allocator);
        REQUIRE(scene.Build(assets[index], built));
        REQUIRE(built.status == BakeMaterialValueStatus::Ready);
        // 평가는 번역 단계가 아니라 텍스처 크기를 안 뒤다.
        CHECK(built.values.constants.Size() == 0);
        BakeMaterialConstantInputs inputs;
        inputs.program = &built.values.program;
        inputs.parameters = built.values.parameters.View();
        REQUIRE(EvaluateBakeMaterialConstants(allocator, inputs, built.values.constants).IsOk());
        REQUIRE(scene.CookConstants(assets[index], built, cooked[index]));
        const Array<float>& constants = built.values.constants;
        REQUIRE(constants.Size() > 0 && constants.Size() == cooked[index].Size());
        for (usize at = 0; at < constants.Size(); ++at) {
            CHECK(Bits(constants[at]) == Bits(cooked[index][at]));
            // 안전 제수라 무한대·NaN이 없다.
            CHECK(constants[at] - constants[at] == 0.0f);
        }

        SupplyFixture f;
        const BakeMaterialSupply supply(f.table, built.values, f.view);
        CHECK(supply.Constants().Data() == constants.Data());
        CHECK(supply.Constants().Size() == constants.Size());
    }

    // override가 값에 들어간다.
    REQUIRE(cooked[0].Size() == cooked[1].Size());
    bool differs = false;
    for (usize at = 0; at < cooked[0].Size(); ++at) {
        differs = differs || Bits(cooked[0][at]) != Bits(cooked[1][at]);
    }

    CHECK(differs);
}

// profile 근사(IGD53): 저장 결과에서 닿고, 번역에 null 아닌 profile이 있거나 인스턴스 override가
// 있을 때만이다.
TEST(BakeMaterialValues_ProfileApproximation) {
    const struct {
        Guid reached;
        Guid other;
        bool stored;
        bool approximate;
        bool approximateOverridden;
    } cases[] = {{Guid{}, Guid{}, true, false, true},
                 {ProfileId.value, Guid{}, true, true, true},
                 // 닿은 연산은 null이지만 다른 연산이 첫 profile을 정한다.
                 {Guid{}, ProfileId.value, true, true, true},
                 {ProfileId.value, Guid{}, false, false, false}};
    for (const auto& item : cases) {
        EvalFixture f;
        const material::IrValueId reached = f.Take(f.builder.SubsurfaceProfile(item.reached));
        const material::IrValueId other = f.Take(f.builder.SubsurfaceProfile(item.other));
        f.Extra(material::IrEntry::Surface, item.stored ? "ShadingModel" : "SubsurfaceProfile",
                reached);
        f.Extra(material::IrEntry::Surface, "Unused", other);
        REQUIRE(f.BuildModule(Span<const material::IrValueId>()));
        BakeMaterialScan scan(f.allocator);
        REQUIRE(ScanBakeMaterial(f.module, material::MaterialTraitsDesc{}, f.table, scan).IsOk());
        CHECK(scan.profile.HasValue() == item.stored);
        CHECK(scan.ProfileApproximate(false) == item.approximate);
        CHECK(scan.ProfileApproximate(true) == item.approximateOverridden);
    }
}

// 인스턴스의 변환에 기대는 값은 결과에 닿을 때만 적는다. 정점 색은 인스턴스 공간이지만 아니다.
TEST(BakeMaterialValues_TransformDependence) {
    const struct {
        StringView name;
        material::IrType type;
        bool isStored;
        bool dependsOnTransform;
    } cases[] = {{"VertexNormal", material::IrFloat(3), true, true},
                 {"VertexNormal", material::IrFloat(3), false, false},
                 {"VertexColor", material::IrFloat(4), true, false}};
    for (const auto& item : cases) {
        EvalFixture f;
        const material::IrValueId value =
            f.Input(item.name, item.type, material::IrFrequency::Pixel);
        const material::IrValueId constant = f.Float(0.5f);
        f.Extra(material::IrEntry::Surface, "BaseColor", item.isStored ? value : constant);
        f.Extra(material::IrEntry::Surface, "Unused", value);
        REQUIRE(f.BuildModule(Span<const material::IrValueId>()));
        BakeMaterialScan scan(f.allocator);
        REQUIRE(ScanBakeMaterial(f.module, material::MaterialTraitsDesc{}, f.table, scan).IsOk());
        CHECK(scan.readsInstance == item.isStored);
        CHECK(scan.transform.HasValue() == item.dependsOnTransform);
        if (item.dependsOnTransform) {
            CHECK(scan.transform.Value().context == ContextIndex(item.name));
        }
    }
}

// 근사 진단 위치의 순서: 근사 값 → profile → 정점에서 평가하는 채널의 미분이다.
TEST(BakeMaterialValues_ApproximateSiteOrder) {
    BakeScanSite time;
    time.op = material::IrOp::Extern;
    BakeScanSite profile;
    profile.op = material::IrOp::SubsurfaceProfile;
    BakeScanSite derivative;
    derivative.op = material::IrOp::Ddx;
    EvalFixture f;
    BakeMaterialScan scan(f.allocator);
    CHECK(scan.ApproximateSite(true, nullptr) == nullptr);
    CHECK(scan.ApproximateSite(true, &derivative) == &derivative);
    scan.profile = profile;
    CHECK(scan.ApproximateSite(false, &derivative) == &derivative);
    CHECK(scan.ApproximateSite(true, &derivative) == &scan.profile.Value());
    scan.approximate = time;
    CHECK(scan.ApproximateSite(true, &derivative) == &scan.approximate.Value());
}

// 인스턴스 사슬의 profile override는 조합 값에 남는다(번역 키는 같다).
TEST(BakeMaterialValues_ProfileOverride) {
    ValueScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.MakeAsset<SubsurfaceProfile>(ProfileId, "/Game/Ignis/SP_Skin",
                                               [](SubsurfaceProfile&) noexcept { return true; }));
    const ObjectHandle profile = scene.Representative(ProfileId);
    REQUIRE(
        MakeConstantLitMaterial(scene.fixture.set, RootId, "/Game/Ignis/M_Profile", CornellWhite));
    REQUIRE(MakeTestInstance(scene.fixture.set, LeafId, "/Game/Ignis/MI_Profile", RootId,
                             [&](ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle self, MaterialInstance& value) noexcept {
                                 value.overrideSubsurfaceProfile = true;
                                 return registry.SetReference(
                                     access, self, value.subsurfaceProfileOverride, profile);
                             }));
    BuiltValues root(scene.fixture.env.allocator);
    BuiltValues leaf(scene.fixture.env.allocator);
    REQUIRE(scene.Build(RootId, root) && scene.Build(LeafId, leaf));
    CHECK(root.status == BakeMaterialValueStatus::Ready && root.values.overriddenProfile.IsNull());
    CHECK(leaf.status == BakeMaterialValueStatus::Ready &&
          leaf.values.overriddenProfile == ProfileId);
    CHECK(leaf.variantHash == root.variantHash);
}

} // namespace bake_material_value_tests_file
