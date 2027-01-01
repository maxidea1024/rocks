#include "../../MaterialCompiler/Tests/MaterialGraphFixture.h"
#include "../../MaterialCompiler/Tests/MaterialLayerWeightTestNodes.h"
#include "../../MaterialCompiler/Tests/MaterialMathGraph.h"
#include "../../MaterialCompiler/Tests/MaterialNodeTestSupport.h"
#include "../../MaterialCompiler/Tests/MaterialRegisteredEnv.h"

#include <MaterialCompiler/MaterialConstants.h>
#include <MaterialCompiler/MaterialShaderTraitsBuilder.h>
#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialCompiler/MaterialStaticLayerWeight.h>
#include <MaterialCook/MaterialArtifactBuild.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookSources.h>
#include <MaterialCook/MaterialTranslationKey.h>
#include <MaterialCook/MaterialTranslationNugget.h>
#include <MaterialSchema/MaterialArtifactValidation.h>
#include <MaterialSchema/MaterialAttributeTable.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>
#include <Base/InitializerList.h>
#include <ShaderCore/ShaderLibrary.h>

// 번역 너겟 시험이다(Docs/Design/MaterialSystem 12.8절 MS3c "번역 너겟", MS-T1·MS-T5 번역 부분):
// 같은 그래프는 같은 키(노드 저장 순서와 무관), 그래프·기본 속성·static 값·번역 대상·custom 속성
// 테이블을 바꾸면 다른 키, 파라미터 기본값·static 값의 정규형 밖 칸만 바꾸면 같은 키다. static
// parameterId가 겹치거나 NamePool이 다르면 InvalidArgument다. 값은 왕복이 같은 byte이고 손상(헤더·
// part id·잘린 part·의미 범위)은 CorruptData, 셰이더 집합 id는 같은 값에서 같고 IR 값 번호에
// 무관하며 layout 모양에 따라 바뀌고 묶음 id는 0이 아니다.
using namespace rocks;
using namespace rocks::material;
namespace material_translation_nugget_tests_file {

using namespace material_graph_fixture;

namespace {

// 시험 static 파라미터 id다.
constexpr Guid StaticParameterId{0x53544154ull, 1};
// 기본값만 바꿔 보는 파라미터 기본값 둘이다.
constexpr float FirstDefault = 0.25f;
constexpr float SecondDefault = 0.75f;

// 두 artifact의 상수 부분(floatVectors·constants·program·parameters·textures)이 같은가다.
bool SameConstantPart(const MaterialArtifact& left, const MaterialArtifact& right) noexcept {
    if (left.floatVectors != right.floatVectors ||
        left.constants.Size() != right.constants.Size() ||
        left.program.Size() != right.program.Size() ||
        left.parameters.Size() != right.parameters.Size() ||
        left.textures.Size() != right.textures.Size()) {
        return false;
    }

    bool same = true;
    for (usize index = 0; index < left.constants.Size(); ++index) {
        const MaterialConstantSlot& a = left.constants[index];
        const MaterialConstantSlot& b = right.constants[index];
        same = same && a.kind == b.kind && a.vector == b.vector &&
               a.firstComponent == b.firstComponent && a.components == b.components &&
               a.instruction == b.instruction;
    }

    for (usize index = 0; index < left.program.Size(); ++index) {
        const MaterialConstantInstruction& a = left.program[index];
        const MaterialConstantInstruction& b = right.program[index];
        same = same && a.op == b.op && a.scalar == b.scalar && a.components == b.components &&
               a.operandCount == b.operandCount;
        for (usize at = 0; at < MaterialConstantOperands; ++at) {
            same = same && a.operands[at] == b.operands[at];
        }

        for (usize at = 0; at < MaterialConstantImmediates; ++at) {
            same = same && a.immediates[at] == b.immediates[at];
        }
    }

    for (usize index = 0; index < left.parameters.Size(); ++index) {
        same = same && left.parameters[index] == right.parameters[index];
    }

    for (usize index = 0; index < left.textures.Size(); ++index) {
        const MaterialTextureSlot& a = left.textures[index];
        const MaterialTextureSlot& b = right.textures[index];
        same = same && a.source == b.source && a.kind == b.kind && a.sampler == b.sampler &&
               a.parameter == b.parameter && a.texture == b.texture &&
               a.logicalSize == b.logicalSize && a.wholeResident == b.wholeResident;
    }

    return same;
}

struct KeyEnv {
    explicit KeyEnv(TranslatorEnv& env) noexcept
        : KeyEnv(env, SharedPtr<const MaterialNodeSnapshot>()) {
    }

    // nodes의 노드로 키를 만든다.
    KeyEnv(TranslatorEnv& env, SharedPtr<const MaterialNodeSnapshot> nodes) noexcept
        : catalog(env.allocator, env.names, Move(nodes)), sources(env.allocator),
          ready(catalog.Initialize().IsOk()) {
    }

    MaterialCookCatalog catalog;
    MaterialCookSources sources;
    bool ready;
};

Result<ContentHash> KeyOf(TranslatorEnv& env, KeyEnv& keys, const nodegraph::GraphDocument& root,
                          const MaterialTraitsDesc& traits,
                          Span<const MaterialStaticParameterValue> statics = {},
                          MaterialTranslationTarget target = {}) noexcept {
    MaterialTranslationKeyDesc desc;
    desc.catalog = &keys.catalog;
    desc.registry = &env.objects;
    desc.access = env.objects.OwnerAccess();
    desc.root = &root;
    desc.traits = &traits;
    desc.statics = statics;
    desc.target = target;
    desc.sources = &keys.sources;
    return ComputeMaterialTranslationKey(desc);
}

// 값을 해석해 고친 뒤 다시 써서 해석한 결과다(의미 검사 시험).
template <typename Edit>
ErrorCode ReadEdited(TranslatorEnv& env, Span<const NuggetValue> parts, Edit edit) noexcept {
    MaterialTranslationValue probe(env.allocator);
    if (!ReadMaterialTranslationNugget(parts, probe)) {
        return ErrorCode::InvalidArgument;
    }

    edit(probe);
    Array<NuggetValue> written(env.allocator);
    if (!WriteMaterialTranslationNugget(probe, written)) {
        return ErrorCode::InvalidArgument;
    }

    MaterialTranslationValue sink(env.allocator);
    auto read = ReadMaterialTranslationNugget(written.View(), sink);
    return read ? ErrorCode::None : read.Error();
}

// 파라미터 하나를 PDO에 잇는 그래프다(기본값만 다르게).
void BuildParameterGraph(GraphFixture& fixture, float value) noexcept {
    ScalarParameterProperties properties;
    properties.parameterName = fixture.env.Intern("Gloss");
    properties.parameterId = Guid{0x504152ull, 1};
    properties.defaultValue = value;
    const Guid parameter = fixture.Add("Material.ScalarParameter", fixture.env.Save(properties));
    fixture.Connect(parameter, "Result", OutputNodeId, "PixelDepthOffset");
}

} // namespace

namespace {

// 등록부 변경 알림을 센다(편집기 그래프 세션 구독 대역).
class CatalogListenerProbe final : public nodegraph::NodeTypeRegistryListener {
public:
    void OnNodeTypesChanged(Span<const nodegraph::NodeTypeKey>) noexcept override {
        ++changes;
    }

    int changes = 0;
};

} // namespace

// 편집기용 등록부 접근이다(Docs/Design/MaterialEditor 5.8절 — 머티리얼 세션 조건):
// MutableRegistry는 Registry와 같은 객체이고, 구독을 붙였다 뗀 뒤에도 번역 키(Catalog 번역)가 같다.
TEST(MaterialCook_CatalogMutableRegistry) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    KeyEnv keys(env);
    REQUIRE(keys.ready);
    CHECK(&keys.catalog.MutableRegistry() == &keys.catalog.Registry());

    const MaterialTraitsDesc masked = Traits(BlendMode::Masked);
    GraphFixture graph(env);
    BuildMathGraph(graph);
    auto before = KeyOf(env, keys, graph.document, masked);
    REQUIRE(before);
    CatalogListenerProbe probe;
    REQUIRE(keys.catalog.MutableRegistry().AddListener(probe));
    keys.catalog.MutableRegistry().RemoveListener(probe);
    auto after = KeyOf(env, keys, graph.document, masked);
    REQUIRE(after);
    CHECK(before.Value() == after.Value());
    CHECK(probe.changes == 0);
}

// MS-T1·MS-T5 번역 키다.
TEST(MaterialCook_TranslationKeyInvalidation) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    KeyEnv keys(env);
    REQUIRE(keys.ready);
    const MaterialTraitsDesc masked = Traits(BlendMode::Masked);

    GraphFixture first(env);
    BuildMathGraph(first);
    GraphFixture second(env);
    BuildMathGraph(second);
    auto key = KeyOf(env, keys, first.document, masked);
    auto same = KeyOf(env, keys, second.document, masked);
    REQUIRE(key);
    REQUIRE(same);
    CHECK(key.Value() == same.Value());

    // 노드 저장 순서만 섞어도 같다(MS-T1 (b)).
    Array<nodegraph::GraphNode>& nodes = second.document.graphs[0].nodes;
    for (usize index = 0; index < nodes.Size() / 2; ++index) {
        nodegraph::GraphNode swap = Move(nodes[index]);
        nodes[index] = Move(nodes[nodes.Size() - 1 - index]);
        nodes[nodes.Size() - 1 - index] = Move(swap);
    }

    auto shuffled = KeyOf(env, keys, second.document, masked);
    REQUIRE(shuffled);
    CHECK(shuffled.Value() == key.Value());

    // 기본 속성·번역 대상·static 값·그래프를 바꾸면 다르다.
    auto opaque = KeyOf(env, keys, first.document, Traits());
    MaterialTranslationTarget high;
    high.quality = MaterialQualityLevel::High;
    auto quality = KeyOf(env, keys, first.document, masked, {}, high);
    // 프로젝트 셰이더 설정(Renderer 32.4절 RS9a2 — 키 layout 6)도 번역 대상 칸이다.
    MaterialTranslationTarget bottomNormal;
    bottomNormal.clearCoatBottomNormal = true;
    auto setting = KeyOf(env, keys, first.document, masked, {}, bottomNormal);
    MaterialStaticParameterValue flag;
    flag.parameterId = StaticParameterId;
    flag.value = true;
    auto statics = KeyOf(env, keys, first.document, masked,
                         Span<const MaterialStaticParameterValue>(&flag, 1));
    GraphFixture larger(env);
    BuildMathGraph(larger);
    (void)larger.Add("Material.Sine");
    auto graph = KeyOf(env, keys, larger.document, masked);
    REQUIRE(opaque);
    REQUIRE(quality);
    REQUIRE(setting);
    REQUIRE(statics);
    REQUIRE(graph);
    CHECK(!(opaque.Value() == key.Value()));
    CHECK(!(quality.Value() == key.Value()));
    CHECK(!(setting.Value() == key.Value()));
    CHECK(!(statics.Value() == key.Value()));
    CHECK(!(graph.Value() == key.Value()));

    // 파라미터 기본값만 바꾸면 같다(semantic hash 밖 — 5.5절).
    GraphFixture low(env);
    BuildParameterGraph(low, FirstDefault);
    GraphFixture highDefault(env);
    BuildParameterGraph(highDefault, SecondDefault);
    auto lowKey = KeyOf(env, keys, low.document, Traits());
    auto highKey = KeyOf(env, keys, highDefault.document, Traits());
    REQUIRE(lowKey);
    REQUIRE(highKey);
    CHECK(lowKey.Value() == highKey.Value());

    // static 정규형: Bool은 mask를, ComponentMask는 value를 보지 않는다. 같은 parameterId 둘은
    // 오류다.
    MaterialStaticParameterValue noisy = flag;
    noisy.mask[0] = true;
    auto normalized = KeyOf(env, keys, first.document, masked,
                            Span<const MaterialStaticParameterValue>(&noisy, 1));
    REQUIRE(normalized);
    CHECK(normalized.Value() == statics.Value());
    MaterialStaticParameterValue channels;
    channels.parameterId = StaticParameterId;
    channels.kind = MaterialStaticParameterKind::ComponentMask;
    channels.mask[1] = true;
    MaterialStaticParameterValue channelsNoisy = channels;
    channelsNoisy.value = true;
    auto maskKey = KeyOf(env, keys, first.document, masked,
                         Span<const MaterialStaticParameterValue>(&channels, 1));
    auto maskNoisy = KeyOf(env, keys, first.document, masked,
                           Span<const MaterialStaticParameterValue>(&channelsNoisy, 1));
    REQUIRE(maskKey);
    REQUIRE(maskNoisy);
    CHECK(maskKey.Value() == maskNoisy.Value());
    const MaterialStaticParameterValue twice[] = {flag, channels};
    CHECK(
        KeyOf(env, keys, first.document, masked, Span<const MaterialStaticParameterValue>(twice, 2))
            .Error() == ErrorCode::InvalidArgument);

    // custom 속성 테이블: 넘기면 내장 테이블("builtin")와 다른 키다.
    MaterialAttributeTable attributes(env.allocator);
    MaterialTranslationKeyDesc withTable;
    withTable.catalog = &keys.catalog;
    withTable.registry = &env.objects;
    withTable.access = env.objects.OwnerAccess();
    withTable.root = &first.document;
    withTable.traits = &masked;
    withTable.sources = &keys.sources;
    withTable.attributes = &attributes;
    auto tableKey = ComputeMaterialTranslationKey(withTable);
    REQUIRE(tableKey);
    CHECK(!(tableKey.Value() == key.Value()));

    // 노드를 보이는 번역은 전체와도, 다른 노드와도 다른 키다(MaterialEditor 12.5b절 MED49).
    MaterialTranslationKeyDesc viewed = withTable;
    viewed.attributes = nullptr;
    viewed.previewNode = Guid{1, 1};
    auto firstView = ComputeMaterialTranslationKey(viewed);
    viewed.previewNode = Guid{1, 2};
    auto secondView = ComputeMaterialTranslationKey(viewed);
    REQUIRE(firstView);
    REQUIRE(secondView);
    CHECK(!(firstView.Value() == key.Value()));
    CHECK(!(firstView.Value() == secondView.Value()));

    // 카탈로그 NamePool이 Registry의 것과 다르면 InvalidArgument다(카탈로그를 쓰기 전에 거른다 —
    // 초기화하지 않은 카탈로그로 충분하다).
    NamePool other(env.allocator);
    MaterialCookCatalog foreign(env.allocator, other);
    MaterialTranslationKeyDesc mismatched = withTable;
    mismatched.catalog = &foreign;
    mismatched.attributes = nullptr;
    CHECK(ComputeMaterialTranslationKey(mismatched).Error() == ErrorCode::InvalidArgument);
}

// 등록한 사용자 출력의 정의가 바뀌면 그 노드를 쓰는 그래프의 키만 바뀐다(지형 14.6.1절).
TEST(MaterialCook_TranslationKeyFollowsOutputDefinition) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture glowing(env);
    glowing.Add(material_node_test_support::GlowOutputType);
    GraphFixture other(env);
    AddConstant(other, 0.5f);
    REQUIRE(glowing.ready && other.ready);
    const auto keyWith = [&](const MaterialCustomOutputKind& glow, GraphFixture& fixture) noexcept {
        const MaterialCustomOutputKind outputs[] = {
            material_node_test_support::TestWeightsKind(MaterialCustomOutputMissing::Zero), glow};
        MaterialNodeLibrary library(env.allocator);
        MaterialNodeModuleDesc desc = material_node_test_support::TestNodeModule();
        desc.customOutputs = outputs;
        auto registered = RegisterMaterialNodes(Move(desc), library);
        auto nodes = library.Current();
        if (!registered || !nodes) {
            return ContentHash{};
        }

        KeyEnv keys(env, nodes.Value());
        auto key = keys.ready ? KeyOf(env, keys, fixture.document, Traits())
                              : Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
        return key ? key.Value() : ContentHash{};
    };
    const MaterialCustomOutputKind base = material_node_test_support::TestGlowKind();
    const ContentHash first = keyWith(base, glowing);
    CHECK(!(first == ContentHash{}));
    CHECK(keyWith(base, glowing) == first);
    const ContentHash unrelated = keyWith(base, other);
    CHECK(!(unrelated == ContentHash{}));

    MaterialCustomOutputKind variants[] = {base, base, base, base, base};
    variants[0].name = "TestGlare";
    variants[1].defineName = "TESTGLARE";
    variants[2].frequency = MaterialCustomOutputFrequency::Vertex;
    MaterialCustomOutputInput narrow[3];
    MaterialCustomOutputInput brighter[3];
    for (usize index = 0; index < 3; ++index) {
        narrow[index] = base.inputs[index];
        brighter[index] = base.inputs[index];
    }

    narrow[2].width = 1;
    brighter[1].fallback[0] = 2.0f;
    variants[3].inputs = narrow;
    variants[4].inputs = brighter;
    for (const MaterialCustomOutputKind& variant : variants) {
        const ContentHash changed = keyWith(variant, glowing);
        CHECK(!(changed == ContentHash{}));
        CHECK(!(changed == first));
        CHECK(keyWith(variant, other) == unrelated);
    }
}

// 출력마다의 물리 재질을 읽는 경로가 바뀌면 그 노드를 쓰는 그래프의 키만 바뀐다(21.5절). 재질을
// 바꾸거나 순서를 바꾸면 그래프가 바뀐 것이다.
TEST(MaterialCook_TranslationKeyFollowsPhysicalMaterials) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    constexpr Guid Soil{0x5048ull, 1};
    constexpr Guid Rock{0x5048ull, 2};
    const auto keyWith = [&](Span<const Guid> assets, bool listed) noexcept {
        material_node_test_support::LayerStackDefaults properties(env.allocator);
        GraphFixture fixture(env);
        if (!material_node_test_support::MakePhysicalProperties(env.allocator, assets,
                                                                properties)) {
            return ContentHash{};
        }

        fixture.Add(material_node_test_support::PhysicalOutputType, env.Save(properties));
        MaterialCustomOutputKind kind = material_node_test_support::TestPhysicalKind();
        kind.assetField = listed ? kind.assetField : StringView();
        MaterialNodeLibrary library(env.allocator);
        auto registered = RegisterMaterialNodes(material_node_test_support::PhysicalOutputModule(
                                                    Span<const MaterialCustomOutputKind>(&kind, 1)),
                                                library);
        auto nodes = library.Current();
        if (!registered || !nodes || !fixture.ready) {
            return ContentHash{};
        }

        KeyEnv keys(env, nodes.Value());
        auto key = keys.ready ? KeyOf(env, keys, fixture.document, Traits())
                              : Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
        return key ? key.Value() : ContentHash{};
    };
    const Guid ordered[] = {Soil, Rock};
    const Guid swapped[] = {Rock, Soil};
    const ContentHash first = keyWith(ordered, true);
    const ContentHash other = keyWith(swapped, true);
    const ContentHash plain = keyWith(ordered, false);
    CHECK((first != ContentHash{} && other != ContentHash{} && plain != ContentHash{}));
    CHECK(keyWith(ordered, true) == first);
    CHECK(!(other == first));
    CHECK(!(plain == first));
}

// 등록한 노드의 loweringVersion을 올리면 그 노드를 쓰는 그래프의 키만 바뀐다(지형 14.6.1절).
TEST(MaterialCook_TranslationKeyFollowsLoweringVersion) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture checker(env);
    checker.Add(material_node_test_support::CheckerType);
    GraphFixture other(env);
    AddConstant(other, 0.5f);
    REQUIRE(checker.ready && other.ready);
    const auto keyWith = [&](uint32 raise, GraphFixture& fixture) noexcept {
        MaterialNodeModuleDesc desc = material_node_test_support::TestNodeModule();
        Array<MaterialNodeDefinition> definitions(env.allocator);
        for (const Span<const MaterialNodeDefinition> list : desc.definitions) {
            if (!definitions.TryAppend(list)) {
                return ContentHash{};
            }
        }

        for (MaterialNodeDefinition& definition : definitions) {
            definition.loweringVersion += raise;
        }

        const Span<const MaterialNodeDefinition> lists[] = {definitions.View()};
        desc.definitions = lists;
        MaterialNodeLibrary library(env.allocator);
        auto registered = RegisterMaterialNodes(Move(desc), library);
        auto nodes = library.Current();
        if (!registered || !nodes) {
            return ContentHash{};
        }

        KeyEnv keys(env, nodes.Value());
        auto key = keys.ready ? KeyOf(env, keys, fixture.document, Traits())
                              : Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
        return key ? key.Value() : ContentHash{};
    };
    const ContentHash first = keyWith(0, checker);
    CHECK(!(first == ContentHash{}));
    CHECK(keyWith(0, checker) == first);
    CHECK(!(keyWith(1, checker) == ContentHash{}));
    CHECK(!(keyWith(1, checker) == first));
    CHECK(keyWith(1, other) == keyWith(0, other));
}

// 값 왕복·손상·셰이더 집합 id다.
TEST(MaterialCook_TranslationValueRoundTrip) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    BuildMathGraph(fixture);
    const MaterialTraitsDesc masked = Traits(BlendMode::Masked);
    MaterialTranslation translation(env.allocator);
    REQUIRE(Translate(fixture, masked, translation));
    REQUIRE(translation.succeeded);
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(WriteMaterialSource(env.allocator, translation.module, masked, TestAssetId, MainGraphId,
                                source));
    REQUIRE(source.succeeded);
    MaterialConstants constants(env.allocator);
    REQUIRE(BuildMaterialConstants(translation.module, constants));
    MaterialShaderTraits traits(env.allocator);
    REQUIRE(MakeMaterialShaderTraits(translation, masked, MaterialQualityLevel::None, traits));

    MaterialTranslationValue value(env.allocator);
    REQUIRE(MakeMaterialTranslationValue(env.names, translation, source, constants, Move(traits),
                                         TestAssetId, value));
    CHECK(value.source.View() == source.text.View());
    CHECK(value.irHash == translation.module.Hash());

    Array<NuggetValue> parts(env.allocator);
    REQUIRE(WriteMaterialTranslationNugget(value, parts));
    REQUIRE(parts.Size() == MaterialTranslationValueParts);
    MaterialTranslationValue read(env.allocator);
    REQUIRE(ReadMaterialTranslationNugget(parts.View(), read));
    Array<NuggetValue> again(env.allocator);
    REQUIRE(WriteMaterialTranslationNugget(read, again));
    REQUIRE(again.Size() == parts.Size());
    for (usize index = 0; index < parts.Size(); ++index) {
        CHECK(again[index].bytes.Size() == parts[index].bytes.Size());
        bool equal = again[index].bytes.Size() == parts[index].bytes.Size();
        for (usize at = 0; equal && at < parts[index].bytes.Size(); ++at) {
            equal = again[index].bytes[at] == parts[index].bytes[at];
        }

        CHECK(equal);
    }

    auto set = MaterialShaderSetId(value);
    auto readSet = MaterialShaderSetId(read);
    REQUIRE(set);
    REQUIRE(readSet);
    CHECK(set.Value() == readSet.Value());
    CHECK(shader::MaterialShaderBundleId(set.Value()) != 0);

    // 셰이더 집합 id: 상수 멤버의 IR 값 번호는 넣지 않고 float4 번호(모양)는 넣는다.
    {
        MaterialTranslationValue shaped(env.allocator);
        REQUIRE(ReadMaterialTranslationNugget(parts.View(), shaped));
        MaterialConstantMember member;
        member.value = 7;
        member.components = 1;
        shaped.floatVectors = shaped.floatVectors + 2;
        REQUIRE(shaped.members.TryPushBack(member));
        auto base = MaterialShaderSetId(shaped);
        shaped.members[shaped.members.Size() - 1].value = 99;
        auto renumbered = MaterialShaderSetId(shaped);
        shaped.members[shaped.members.Size() - 1].vector = 1;
        auto moved = MaterialShaderSetId(shaped);
        REQUIRE(base);
        REQUIRE(renumbered);
        REQUIRE(moved);
        CHECK(base.Value() == renumbered.Value());
        CHECK(!(moved.Value() == base.Value()));
    }

    // 의미 손상: 멤버 명령·float4 범위, 성분 넘침, 앞 아닌 피연산자, 텍스처 slot, 성분 수 5.
    CHECK(ReadEdited(env, parts.View(), [](MaterialTranslationValue& probe) noexcept {
              MaterialConstantMember member;
              member.step = static_cast<uint32>(probe.steps.Size());
              member.components = 1;
              probe.floatVectors = probe.floatVectors + 1;
              (void)probe.members.TryPushBack(member);
          }) == ErrorCode::CorruptData);
    CHECK(ReadEdited(env, parts.View(), [](MaterialTranslationValue& probe) noexcept {
              IrValue constant;
              (void)probe.steps.TryPushBack(constant);
              MaterialConstantMember member;
              member.step = static_cast<uint32>(probe.steps.Size() - 1);
              member.vector = probe.floatVectors;
              member.components = 1;
              (void)probe.members.TryPushBack(member);
          }) == ErrorCode::CorruptData);
    CHECK(ReadEdited(env, parts.View(), [](MaterialTranslationValue& probe) noexcept {
              IrValue constant;
              (void)probe.steps.TryPushBack(constant);
              MaterialConstantMember member;
              member.step = static_cast<uint32>(probe.steps.Size() - 1);
              member.firstComponent = 3;
              member.components = 2;
              probe.floatVectors = probe.floatVectors + 1;
              member.vector = probe.floatVectors - 1;
              (void)probe.members.TryPushBack(member);
          }) == ErrorCode::CorruptData);
    CHECK(ReadEdited(env, parts.View(), [](MaterialTranslationValue& probe) noexcept {
              IrValue forward;
              forward.operandCount = 1;
              forward.operands[0] = static_cast<IrValueId>(probe.steps.Size());
              (void)probe.steps.TryPushBack(forward);
          }) == ErrorCode::CorruptData);
    CHECK(ReadEdited(env, parts.View(), [](MaterialTranslationValue& probe) noexcept {
              IrValue texture;
              texture.op = IrOp::Texture;
              texture.immediate[3] = probe.textures.Size();
              (void)probe.steps.TryPushBack(texture);
          }) == ErrorCode::CorruptData);
    CHECK(ReadEdited(env, parts.View(), [](MaterialTranslationValue& probe) noexcept {
              IrValue wide;
              wide.type.components = MaxIrComponents + 1;
              (void)probe.steps.TryPushBack(wide);
          }) == ErrorCode::CorruptData);
    // 고치지 않으면 그대로 읽힌다(위 검사가 정상 값을 거부하지 않는다).
    CHECK(ReadEdited(env, parts.View(), [](MaterialTranslationValue&) noexcept {}) ==
          ErrorCode::None);

    // part 0 id.
    parts[0].id = MaterialTranslationValueParts;
    CHECK(ReadMaterialTranslationNugget(parts.View(), read).Error() == ErrorCode::CorruptData);
    parts[0].id = 0;

    // 손상: 헤더 버전, 잘린 part, part 수.
    parts[0].bytes[0] ^= 0xffu;
    CHECK(ReadMaterialTranslationNugget(parts.View(), read).Error() == ErrorCode::CorruptData);
    parts[0].bytes[0] ^= 0xffu;
    REQUIRE(parts[2].bytes.TryResize(parts[2].bytes.Size() - 1));
    CHECK(ReadMaterialTranslationNugget(parts.View(), read).Error() == ErrorCode::CorruptData);
    CHECK(ReadMaterialTranslationNugget(Span<const NuggetValue>(parts.Data(), 3), read).Error() ==
          ErrorCode::CorruptData);
}

// 값 v2(12.8절 MS3d2): 파라미터 출처·컬렉션 part 왕복, 출처 누락·scope 범위 밖은 손상, artifact
// 변환(명령 연산·파라미터 번호·칸·셰이더 집합 id·layout 서명), links 길이 불일치는 InvalidArgument.
TEST(MaterialCook_TranslationValueOriginsAndArtifact) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    BuildParameterGraph(fixture, FirstDefault);
    const MaterialTraitsDesc traits = Traits();
    MaterialTranslation translation(env.allocator);
    REQUIRE(Translate(fixture, traits, translation));
    REQUIRE(translation.succeeded);
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(WriteMaterialSource(env.allocator, translation.module, traits, TestAssetId, MainGraphId,
                                source));
    MaterialConstants constants(env.allocator);
    REQUIRE(BuildMaterialConstants(translation.module, constants));
    MaterialShaderTraits shaderTraits(env.allocator);
    REQUIRE(
        MakeMaterialShaderTraits(translation, traits, MaterialQualityLevel::None, shaderTraits));
    MaterialTranslationValue value(env.allocator);
    REQUIRE(MakeMaterialTranslationValue(env.names, translation, source, constants,
                                         Move(shaderTraits), TestAssetId, value));
    REQUIRE(value.parameters.Size() == 1);
    REQUIRE(value.origins.Size() == 1);
    CHECK(value.origins[0].identity == value.parameters[0].id);
    CHECK(value.origins[0].name.View() == StringView("Gloss"));
    CHECK(value.origins[0].scope == ParameterScopeKind::Global);

    Array<NuggetValue> parts(env.allocator);
    REQUIRE(WriteMaterialTranslationNugget(value, parts));
    REQUIRE(parts.Size() == MaterialTranslationValueParts);
    MaterialTranslationValue read(env.allocator);
    REQUIRE(ReadMaterialTranslationNugget(parts.View(), read));
    REQUIRE(read.origins.Size() == 1);
    CHECK(read.origins[0].parameterId == value.origins[0].parameterId);
    CHECK(read.origins[0].name.View() == StringView("Gloss"));

    // 출처 없는 파라미터와 범위 밖 scope는 손상이다.
    CHECK(ReadEdited(env, parts.View(), [](MaterialTranslationValue& probe) noexcept {
              probe.origins.Clear();
          }) == ErrorCode::CorruptData);
    Array<NuggetValue> badScope(env.allocator);
    {
        MaterialTranslationValue probe(env.allocator);
        REQUIRE(ReadMaterialTranslationNugget(parts.View(), probe));
        probe.origins[0].scope = static_cast<ParameterScopeKind>(0xff);
        REQUIRE(WriteMaterialTranslationNugget(probe, badScope));
    }

    MaterialTranslationValue sink(env.allocator);
    CHECK(ReadMaterialTranslationNugget(badScope.View(), sink).Error() == ErrorCode::CorruptData);

    // artifact: 파라미터 하나를 Material::parameters 3번에 잇는다(명령 [3]은 artifact 번호 0
    // 그대로).
    constexpr uint32 ParameterSlot = 3;
    const uint32 parameterLinks[] = {ParameterSlot};
    MaterialArtifactLinks links;
    links.parameters = parameterLinks;
    MaterialArtifact artifact(env.allocator);
    REQUIRE(MakeMaterialArtifact(read, env.names, links, artifact));
    REQUIRE(artifact.program.Size() == read.steps.Size());
    REQUIRE(artifact.constants.Size() == read.members.Size());
    CHECK(artifact.floatVectors == read.floatVectors);
    bool parameterSeen = false;
    for (const MaterialConstantInstruction& instruction : artifact.program) {
        if (instruction.op == MaterialConstantOp::Parameter) {
            parameterSeen = true;
            CHECK(instruction.immediates[MaterialConstantTableImmediate] == 0);
            CHECK(instruction.scalar == MaterialConstantScalar::Float);
        }
    }

    CHECK(parameterSeen);
    REQUIRE(artifact.parameters.Size() == 1);
    CHECK(artifact.parameters[0] == ParameterSlot);
    auto setId = MaterialShaderSetId(read);
    auto layout = MaterialLayoutSignature(read);
    REQUIRE(setId);
    REQUIRE(layout);
    CHECK(artifact.shaderSetId == setId.Value());
    CHECK(artifact.layoutSignature == layout.Value());
    CHECK(!artifact.traits.IsEmpty());

    // 구조 검증: 테이블 크기 안이면 통과, 파라미터 테이블이 작으면 CorruptData다.
    CHECK(ValidateMaterialArtifact(artifact, MaterialArtifactTables{ParameterSlot + 1, 0, 0, 0}));
    CHECK(ValidateMaterialArtifact(artifact, MaterialArtifactTables{ParameterSlot, 0, 0, 0})
              .Error() == ErrorCode::CorruptData);

    // 프로그램 밖 연산(Select)은 해석이 손상으로 본다(artifact 변환까지 가지 않는다).
    CHECK(ReadEdited(env, parts.View(), [](MaterialTranslationValue& probe) noexcept {
              IrValue select;
              select.op = IrOp::Select;
              (void)probe.steps.TryPushBack(select);
          }) == ErrorCode::CorruptData);

    // links에 없음 마커가 있으면 InvalidArgument다.
    const uint32 missingLinks[] = {NoMaterialReference};
    MaterialArtifactLinks missing;
    missing.parameters = missingLinks;
    MaterialArtifact unlinked(env.allocator);
    CHECK(MakeMaterialArtifact(read, env.names, missing, unlinked).Error() ==
          ErrorCode::InvalidArgument);

    // links 길이가 값과 다르면 InvalidArgument다.
    MaterialArtifactLinks empty;
    MaterialArtifact rejected(env.allocator);
    CHECK(MakeMaterialArtifact(read, env.names, empty, rejected).Error() ==
          ErrorCode::InvalidArgument);
}

// 출력마다의 물리 재질(part 15): 순서와 되풀이가 왕복하고 셰이더 집합 id는 그대로다. 상한을 넘거나
// 빈 재질은 손상이다. artifact에는 연결한 번호가 같은 순서로 들어가고 수가 다르면
// InvalidArgument다.
TEST(MaterialCook_TranslationNuggetPhysicalMaterials) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    constexpr Guid Soil{0x5048ull, 1};
    constexpr Guid Rock{0x5048ull, 2};
    MaterialTranslationValue value(env.allocator);
    const Guid assets[] = {Rock, Soil, Rock};
    REQUIRE(value.physicalMaterialOutputs.TryAppend(assets));
    Array<NuggetValue> parts(env.allocator);
    MaterialTranslationValue read(env.allocator);
    REQUIRE(WriteMaterialTranslationNugget(value, parts));
    REQUIRE(ReadMaterialTranslationNugget(parts.View(), read));
    // 다시 읽으면 앞 내용은 남지 않는다.
    REQUIRE(ReadMaterialTranslationNugget(parts.View(), read));
    REQUIRE(read.physicalMaterialOutputs.Size() == 3);
    for (usize index = 0; index < 3; ++index) {
        CHECK(read.physicalMaterialOutputs[index] == assets[index]);
    }

    auto shared = MaterialShaderSetId(value);
    read.physicalMaterialOutputs[0] = Soil;
    auto changed = MaterialShaderSetId(read);
    REQUIRE((shared && changed));
    CHECK(shared.Value() == changed.Value());

    const auto resized = [&](usize count) noexcept {
        return ReadEdited(env, parts.View(), [count](MaterialTranslationValue& probe) noexcept {
            while (probe.physicalMaterialOutputs.Size() < count) {
                CHECK(probe.physicalMaterialOutputs.TryPushBack(Guid{0x5048ull, 9}));
            }
        });
    };
    CHECK(resized(MaxPhysicalMaterialOutputs) == ErrorCode::None);
    CHECK(resized(MaxPhysicalMaterialOutputs + 1) == ErrorCode::CorruptData);
    CHECK(ReadEdited(env, parts.View(), [](MaterialTranslationValue& probe) noexcept {
              probe.physicalMaterialOutputs[1] = Guid{};
          }) == ErrorCode::CorruptData);
    Array<uint8>& bytes = parts[MaterialTranslationValueParts - 1].bytes;
    REQUIRE(bytes.TryResize(bytes.Size() - 1));
    CHECK(ReadMaterialTranslationNugget(parts.View(), read).Error() == ErrorCode::CorruptData);

    const uint32 linked[] = {4, 2, 4};
    MaterialArtifactLinks links;
    links.physicalMaterialOutputs = linked;
    MaterialArtifact artifact(env.allocator);
    REQUIRE(MakeMaterialArtifact(value, env.names, links, artifact));
    REQUIRE(artifact.physicalMaterialOutputs.Size() == 3);
    for (usize index = 0; index < 3; ++index) {
        CHECK(artifact.physicalMaterialOutputs[index] == linked[index]);
    }

    MaterialArtifact rejected(env.allocator);
    links.physicalMaterialOutputs = Span<const uint32>(linked, 2);
    CHECK(MakeMaterialArtifact(value, env.names, links, rejected).Error() ==
          ErrorCode::InvalidArgument);
    const uint32 missing[] = {4, NoMaterialReference, 4};
    links.physicalMaterialOutputs = missing;
    CHECK(MakeMaterialArtifact(value, env.names, links, rejected).Error() ==
          ErrorCode::InvalidArgument);

    // 구조 검사는 수만 본다. 번호의 범위는 번호를 푸는 쪽이 본다.
    CHECK(ValidateMaterialArtifact(artifact, MaterialArtifactTables{}));
    REQUIRE(artifact.physicalMaterialOutputs.TryResize(MaxPhysicalMaterialOutputs));
    CHECK(ValidateMaterialArtifact(artifact, MaterialArtifactTables{}));
    REQUIRE(artifact.physicalMaterialOutputs.TryPushBack(0));
    CHECK(ValidateMaterialArtifact(artifact, MaterialArtifactTables{}).Error() ==
          ErrorCode::CorruptData);
}

// 전체 상주 표시가 왕복한다. 스트리밍하지 않는 종류에 표시가 있으면 손상이다.
TEST(MaterialCook_TranslationNuggetWholeResident) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    // 종류마다 표시가 있는 것과 없는 것이다. 스트리밍하지 않는 종류에는 표시가 없다.
    constexpr IrTextureKind Kinds[] = {IrTextureKind::Texture2D, IrTextureKind::Texture2DArray,
                                       IrTextureKind::Texture3D, IrTextureKind::TextureCube};
    MaterialTranslationValue value(env.allocator);
    for (const IrTextureKind kind : Kinds) {
        for (const bool whole : {false, true}) {
            if (whole && !StreamsTextureMips(kind)) {
                continue;
            }

            IrTexture texture;
            texture.id = Guid{0x57484f4cull, value.textures.Size() + 1};
            texture.defaultAsset = texture.id;
            texture.kind = kind;
            texture.wholeResident = whole;
            MaterialTextureSample sample;
            sample.texture = static_cast<uint32>(value.textures.Size());
            sample.kind = MaterialTextureSampleKind::Unmeasured;
            REQUIRE(
                (value.textures.TryPushBack(texture) && value.textureSamples.TryPushBack(sample)));
        }
    }

    Array<NuggetValue> parts(env.allocator);
    MaterialTranslationValue read(env.allocator);
    REQUIRE(WriteMaterialTranslationNugget(value, parts));
    REQUIRE(ReadMaterialTranslationNugget(parts.View(), read));
    REQUIRE(read.textures.Size() == value.textures.Size());
    for (usize index = 0; index < read.textures.Size(); ++index) {
        CHECK(read.textures[index].id == value.textures[index].id);
        CHECK(read.textures[index].kind == value.textures[index].kind);
        CHECK(read.textures[index].wholeResident == value.textures[index].wholeResident);
    }

    // 표시는 텍스처를 올리는 방법이고 셰이더에 들지 않는다: 셰이더 집합 id는 그대로다.
    auto shared = MaterialShaderSetId(value);
    read.textures[0].wholeResident = !read.textures[0].wholeResident;
    auto changed = MaterialShaderSetId(read);
    REQUIRE((shared && changed));
    CHECK(shared.Value() == changed.Value());

    // cube에는 표시가 있을 수 없다.
    CHECK(ReadEdited(env, parts.View(), [](MaterialTranslationValue&) noexcept {}) ==
          ErrorCode::None);
    CHECK(ReadEdited(env, parts.View(), [](MaterialTranslationValue& probe) noexcept {
              probe.textures[probe.textures.Size() - 1].wholeResident = true;
          }) == ErrorCode::CorruptData);
}

// 텍스처를 읽는 배율(part 6): 그래프에서 구한 값이 왕복하고, 범위를 벗어난 항목은 손상이다.
TEST(MaterialCook_TranslationNuggetTextureSamples) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    MaterialTranslationValue value(env.allocator);
    IrTexture texture;
    texture.id = Guid{0x54455854ull, 1};
    texture.kind = IrTextureKind::Texture2D;
    texture.defaultAsset = texture.id;
    IrTexture volume = texture;
    volume.id = Guid{0x54455854ull, 2};
    volume.defaultAsset = volume.id;
    volume.kind = IrTextureKind::SparseVolumeTexture;
    REQUIRE((value.textures.TryPushBack(texture) && value.textures.TryPushBack(volume)));
    IrParameter tiling;
    tiling.id = Guid{0x54494c45ull, 1};
    tiling.kind = IrParameterKind::Vector;
    tiling.type = IrFloat(MaxIrComponents);
    REQUIRE(value.parameters.TryPushBack(tiling));
    IrParameterOrigin origin(env.allocator);
    origin.identity = tiling.id;
    REQUIRE((origin.name.TryAssign("Tiling") && value.origins.TryPushBack(Move(origin))));

    MaterialTextureSample measured;
    measured.kind = MaterialTextureSampleKind::Measured;
    measured.uvChannel = 3;
    measured.slopes[0] = 2.5f;
    measured.slopes[1] = -0.125f;
    measured.slopes[3] = 7.0f;
    measured.slopes[5] = 1.0f / 3.0f;
    MaterialTextureSample factored = measured;
    factored.uvChannel = 0;
    factored.factorCount = 2;
    MaterialTextureSample unread;
    unread.texture = 1;
    unread.kind = MaterialTextureSampleKind::NotSampled;
    MaterialTextureSampleFactor factors[2];
    factors[0].component = 3;
    factors[1].row = 2;
    factors[1].divides = true;
    REQUIRE((
        value.textureSamples.TryPushBack(measured) && value.textureSamples.TryPushBack(factored) &&
        value.textureSamples.TryPushBack(unread) && value.textureSampleFactors.TryAppend(factors)));

    Array<NuggetValue> parts(env.allocator);
    MaterialTranslationValue read(env.allocator);
    REQUIRE(WriteMaterialTranslationNugget(value, parts));
    REQUIRE(ReadMaterialTranslationNugget(parts.View(), read));
    REQUIRE((read.textureSamples.Size() == 3 && read.textureSampleFactors.Size() == 2));
    for (usize index = 0; index < 3; ++index) {
        const MaterialTextureSample& a = value.textureSamples[index];
        const MaterialTextureSample& b = read.textureSamples[index];
        CHECK(a.texture == b.texture && a.kind == b.kind && a.uvChannel == b.uvChannel);
        CHECK(a.firstFactor == b.firstFactor && a.factorCount == b.factorCount);
        for (uint32 slope = 0; slope < MaterialTextureSampleSlopes; ++slope) {
            CHECK(a.slopes[slope] == b.slopes[slope]);
        }
    }

    for (usize index = 0; index < 2; ++index) {
        const MaterialTextureSampleFactor& a = value.textureSampleFactors[index];
        const MaterialTextureSampleFactor& b = read.textureSampleFactors[index];
        CHECK(a.parameter == b.parameter && a.component == b.component && a.row == b.row &&
              a.divides == b.divides);
    }

    // 다시 읽으면 앞 내용은 남지 않는다.
    REQUIRE(ReadMaterialTranslationNugget(parts.View(), read));
    CHECK(read.textureSamples.Size() == 3 && read.textureSampleFactors.Size() == 2);

    // 배율은 그래프에서 나온 정보이고 셰이더에 들지 않는다: 셰이더 집합 id는 그대로다.
    auto shared = MaterialShaderSetId(value);
    MaterialTranslationValue plain(env.allocator);
    REQUIRE(ReadMaterialTranslationNugget(parts.View(), plain));
    plain.textureSamples[0].slopes[0] = 9.0f;
    auto changed = MaterialShaderSetId(plain);
    REQUIRE((shared && changed));
    CHECK(shared.Value() == changed.Value());

    CHECK(ReadEdited(env, parts.View(), [](MaterialTranslationValue&) noexcept {}) ==
          ErrorCode::None);
    CHECK(ReadEdited(env, parts.View(), [](MaterialTranslationValue& probe) noexcept {
              probe.textureSamples[1].kind = static_cast<MaterialTextureSampleKind>(3);
          }) == ErrorCode::CorruptData);
    CHECK(ReadEdited(env, parts.View(), [](MaterialTranslationValue& probe) noexcept {
              probe.textureSampleFactors[0].parameter = 1;
          }) == ErrorCode::CorruptData);
    // slot의 항목이 없다. SVT나 런타임 가상 텍스처를 읽는다고 적혀 있다.
    CHECK(ReadEdited(env, parts.View(), [](MaterialTranslationValue& probe) noexcept {
              CHECK(probe.textureSamples.TryResize(2));
          }) == ErrorCode::CorruptData);
    CHECK(ReadEdited(env, parts.View(), [](MaterialTranslationValue& probe) noexcept {
              probe.textureSamples[2].kind = MaterialTextureSampleKind::Unmeasured;
          }) == ErrorCode::CorruptData);
    for (const MaterialTextureSampleKind kind :
         {MaterialTextureSampleKind::NotSampled, MaterialTextureSampleKind::Unmeasured,
          MaterialTextureSampleKind::Measured}) {
        CHECK(ReadEdited(env, parts.View(),
                         [kind](MaterialTranslationValue& probe) noexcept {
                             probe.textures[1].kind = IrTextureKind::RuntimeVirtualTexture;
                             probe.textureSamples[2].kind = kind;
                         }) == (kind == MaterialTextureSampleKind::NotSampled
                                    ? ErrorCode::None
                                    : ErrorCode::CorruptData));
    }

    // 잘린 part와 참·거짓이 아닌 byte다.
    constexpr usize SamplePart = 6;
    REQUIRE(parts[SamplePart].id == SamplePart);
    const Span<const uint8> whole = parts[SamplePart].bytes.View();
    Array<uint8> broken(env.allocator);
    REQUIRE(broken.TryAppend(whole));
    broken[broken.Size() - 1] = 2;
    const auto readDamaged = [&](Span<const uint8> bytes) noexcept {
        Array<NuggetValue> copy(env.allocator);
        for (const NuggetValue& part : parts) {
            auto added = copy.TryEmplaceBack(env.allocator);
            if (!added) {
                return ErrorCode::OutOfMemory;
            }

            added.Value()->id = part.id;
            if (!added.Value()->bytes.TryAppend(part.id == SamplePart ? bytes
                                                                      : part.bytes.View())) {
                return ErrorCode::OutOfMemory;
            }
        }

        MaterialTranslationValue sink(env.allocator);
        auto parsed = ReadMaterialTranslationNugget(copy.View(), sink);
        return parsed ? ErrorCode::None : parsed.Error();
    };
    CHECK(readDamaged(whole) == ErrorCode::None);
    CHECK(readDamaged(broken.View()) == ErrorCode::CorruptData);
    CHECK(readDamaged(whole.Slice(0, whole.Size() - 1)) == ErrorCode::CorruptData);
    CHECK(readDamaged(whole.Slice(0, sizeof(uint32) - 1)) == ErrorCode::CorruptData);
}

// 런타임 가상 텍스처 slot의 내용 종류와 adaptive는 번역 값과 artifact로 옮겨진다(VirtualTexture
// 7.6절). 열거 범위 밖은 손상이고, 셰이더 집합 id는 배치가 다르면 다르다.
TEST(MaterialCook_TranslationValueVirtualTextureSlot) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    BuildParameterGraph(fixture, FirstDefault);
    const MaterialTraitsDesc traits = Traits();
    MaterialTranslation translation(env.allocator);
    REQUIRE(Translate(fixture, traits, translation) && translation.succeeded);
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(WriteMaterialSource(env.allocator, translation.module, traits, TestAssetId, MainGraphId,
                                source));
    MaterialConstants constants(env.allocator);
    REQUIRE(BuildMaterialConstants(translation.module, constants));
    MaterialShaderTraits shaderTraits(env.allocator);
    REQUIRE(
        MakeMaterialShaderTraits(translation, traits, MaterialQualityLevel::None, shaderTraits));
    MaterialTranslationValue value(env.allocator);
    REQUIRE(MakeMaterialTranslationValue(env.names, translation, source, constants,
                                         Move(shaderTraits), TestAssetId, value));
    IrTexture ground;
    ground.id = Guid{0x5654ull, 1};
    ground.defaultAsset = ground.id;
    ground.kind = IrTextureKind::RuntimeVirtualTexture;
    ground.virtualTextureContent = VirtualTextureContent::BaseColorNormalSpecularMaskYCoCg;
    ground.isAdaptive = true;
    MaterialTextureSample unread;
    unread.texture = static_cast<uint32>(value.textures.Size());
    unread.kind = MaterialTextureSampleKind::NotSampled;
    REQUIRE((value.textures.TryPushBack(ground) && value.textureSamples.TryPushBack(unread)));

    Array<NuggetValue> parts(env.allocator);
    REQUIRE(WriteMaterialTranslationNugget(value, parts));
    MaterialTranslationValue read(env.allocator);
    REQUIRE(ReadMaterialTranslationNugget(parts.View(), read));
    REQUIRE(read.textures.Size() == value.textures.Size());
    const IrTexture& slot = read.textures[read.textures.Size() - 1];
    CHECK(slot.kind == IrTextureKind::RuntimeVirtualTexture);
    CHECK(slot.virtualTextureContent == VirtualTextureContent::BaseColorNormalSpecularMaskYCoCg);
    CHECK(slot.isAdaptive);
    CHECK(ReadEdited(env, parts.View(), [](MaterialTranslationValue& probe) noexcept {
              probe.textures[probe.textures.Size() - 1].virtualTextureContent =
                  static_cast<VirtualTextureContent>(8);
          }) == ErrorCode::CorruptData);

    constexpr uint32 GroundIndex = 5;
    REQUIRE(read.textures.Size() == 1 && read.parameters.Size() == 1);
    const uint32 parameterLinks[] = {0};
    const uint32 textureLinks[] = {GroundIndex};
    const uint32 textureParameterLinks[] = {NoMaterialReference};
    MaterialArtifactLinks links;
    links.parameters = parameterLinks;
    links.textures = textureLinks;
    links.textureParameters = textureParameterLinks;
    MaterialArtifact artifact(env.allocator);
    REQUIRE(MakeMaterialArtifact(read, env.names, links, artifact));
    REQUIRE(artifact.textures.Size() == 1);
    CHECK(artifact.textures[0].kind == MaterialTextureKind::RuntimeVirtualTexture);
    CHECK(artifact.textures[0].texture == GroundIndex);
    CHECK(artifact.textures[0].virtualTextureContent ==
          VirtualTextureContent::BaseColorNormalSpecularMaskYCoCg);
    CHECK(artifact.textures[0].isAdaptive);
    MaterialArtifactTables tables;
    tables.parameters = 1;
    tables.virtualTextures = GroundIndex + 1;
    CHECK(ValidateMaterialArtifact(artifact, tables));
    tables.virtualTextures = GroundIndex;
    CHECK(ValidateMaterialArtifact(artifact, tables).Error() == ErrorCode::CorruptData);
}

// 손으로 만든 값의 artifact 변환(12.8절 MS3d2): 파라미터 텍스처 slot(출처·종류·샘플러·번호)과
// TextureSize의 logicalSize, Double 파라미터의 tile·offset 칸, 구조 검증의 손상 판정, IR 연산
// 대응표의 완전성(상수 프로그램 연산이면 변환되고 아니면 InvalidArgument).
TEST(MaterialCook_ArtifactFromHandValue) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    constexpr Guid TextureParameterId{0x54505241ull, 1};
    constexpr uint32 MaterialTextureIndex = 2;
    constexpr uint32 MaterialParameterIndex = 4;
    constexpr uint32 DoubleParameterIndex = 5;
    constexpr uint8 SizeComponents = 2;

    MaterialTranslationValue value(env.allocator);
    IrTexture texture;
    texture.source = IrTextureSource::Parameter;
    texture.id = TextureParameterId;
    texture.kind = IrTextureKind::Texture2D;
    texture.sampler = IrTextureSampler::SharedWrap;
    texture.wholeResident = true;
    REQUIRE(value.textures.TryPushBack(texture));
    IrParameter wide;
    wide.id = Guid{0x44424c45ull, 1};
    wide.kind = IrParameterKind::DoubleVector;
    wide.type = IrDouble(MaxIrComponents);
    REQUIRE(value.parameters.TryPushBack(wide));
    MaterialTextureSample sample;
    sample.kind = MaterialTextureSampleKind::Measured;
    sample.slopes[0] = 3.0f;
    sample.slopes[3] = 3.0f;
    sample.factorCount = 1;
    REQUIRE((value.textureSamples.TryPushBack(sample) &&
             value.textureSampleFactors.TryPushBack(MaterialTextureSampleFactor{})));

    IrValue textureStep;
    textureStep.op = IrOp::Texture;
    textureStep.type.scalar = IrScalar::Texture;
    textureStep.type.components = 0;
    textureStep.type.texture = IrTextureKind::Texture2D;
    textureStep.immediate[MaterialConstantTableImmediate] = 0;
    IrValue size;
    size.op = IrOp::TextureSize;
    size.type = IrFloat(SizeComponents);
    size.operandCount = 1;
    size.operands[0] = 0;
    IrValue parameter;
    parameter.op = IrOp::Parameter;
    parameter.type = IrDouble(MaxIrComponents);
    parameter.immediate[MaterialConstantTableImmediate] = 0;
    REQUIRE(value.steps.TryPushBack(textureStep));
    REQUIRE(value.steps.TryPushBack(size));
    REQUIRE(value.steps.TryPushBack(parameter));

    MaterialConstantMember tile;
    tile.step = 2;
    tile.kind = MaterialConstantSlotKind::DoubleTile;
    tile.vector = 0;
    tile.components = MaxIrComponents;
    MaterialConstantMember offset = tile;
    offset.kind = MaterialConstantSlotKind::DoubleOffset;
    offset.vector = 1;
    MaterialConstantMember sizeMember;
    sizeMember.step = 1;
    sizeMember.vector = 2;
    sizeMember.components = SizeComponents;
    REQUIRE(value.members.TryPushBack(tile));
    REQUIRE(value.members.TryPushBack(offset));
    REQUIRE(value.members.TryPushBack(sizeMember));
    value.floatVectors = 3;

    const uint32 parameterLinks[] = {DoubleParameterIndex};
    const uint32 textureLinks[] = {MaterialTextureIndex};
    const uint32 textureParameterLinks[] = {MaterialParameterIndex};
    MaterialArtifactLinks links;
    links.parameters = parameterLinks;
    links.textures = textureLinks;
    links.textureParameters = textureParameterLinks;
    MaterialArtifact artifact(env.allocator);
    REQUIRE(MakeMaterialArtifact(value, env.names, links, artifact));
    REQUIRE(artifact.textures.Size() == 1);
    const MaterialTextureSlot& slot = artifact.textures[0];
    CHECK(slot.source == MaterialTextureSource::Parameter);
    CHECK(slot.kind == MaterialTextureKind::Texture2D);
    CHECK(slot.sampler == MaterialSamplerSource::SharedWrap);
    CHECK(slot.parameter == MaterialParameterIndex);
    CHECK(slot.texture == MaterialTextureIndex);
    CHECK(slot.logicalSize);
    CHECK(slot.wholeResident);
    // 배율은 그대로 옮긴다. 인수의 파라미터는 artifact 번호다(머티리얼 표의 번호가 아니다).
    REQUIRE((artifact.textureSamples.Size() == 1 && artifact.textureSampleFactors.Size() == 1));
    CHECK(artifact.textureSamples[0].slopes[3] == 3.0f);
    CHECK(artifact.textureSamples[0].kind == MaterialTextureSampleKind::Measured);
    CHECK(artifact.textureSampleFactors[0].parameter == 0);
    REQUIRE(artifact.program.Size() == 3);
    CHECK(artifact.program[0].scalar == MaterialConstantScalar::Texture);
    CHECK(artifact.program[0].components == 0);
    CHECK(artifact.program[1].operands[0] == 0);
    CHECK(artifact.program[1].operands[1] == 0);
    CHECK(artifact.program[2].scalar == MaterialConstantScalar::Double);
    REQUIRE(artifact.constants.Size() == 3);
    CHECK(artifact.constants[0].kind == MaterialConstantSlotKind::DoubleTile);
    CHECK(artifact.constants[1].kind == MaterialConstantSlotKind::DoubleOffset);
    CHECK(artifact.constants[2].instruction == 1);

    // 상수 부분만 만드는 함수는 전체 함수와 같은 다섯 필드를 내고 다른 필드는 건드리지 않는다.
    MaterialArtifactConstantSource constantSource;
    constantSource.steps = value.steps.View();
    constantSource.members = value.members.View();
    constantSource.floatVectors = value.floatVectors;
    constantSource.textures = value.textures.View();
    MaterialArtifact constantPart(env.allocator);
    constexpr uint8 KeptByte = 7;
    REQUIRE(constantPart.traits.TryPushBack(KeptByte));
    // 앞 내용은 지운다(두 번 만들어도 같다).
    REQUIRE(MakeMaterialArtifactConstants(constantSource, links, constantPart));
    REQUIRE(MakeMaterialArtifactConstants(constantSource, links, constantPart));
    CHECK(SameConstantPart(constantPart, artifact));
    CHECK(constantPart.traits.Size() == 1 && constantPart.traits[0] == KeptByte);
    CHECK(constantPart.shaderSetId == ContentHash{});
    CHECK(constantPart.collections.IsEmpty() && constantPart.userSceneTextures.IsEmpty());
    CHECK(constantPart.textureSamples.IsEmpty() && constantPart.textureSampleFactors.IsEmpty());
    MaterialArtifactLinks shortLinks = links;
    shortLinks.textures = {};
    CHECK(MakeMaterialArtifactConstants(constantSource, shortLinks, constantPart).Error() ==
          ErrorCode::InvalidArgument);

    const MaterialArtifactTables tables{DoubleParameterIndex + 1, MaterialTextureIndex + 1, 0, 0};
    CHECK(ValidateMaterialArtifact(artifact, tables));
    // 손상: Double 명령의 칸이 Value, TextureSize 아닌 명령이 Texture를 읽음, 텍스처 번호가 테이블
    // 밖.
    artifact.constants[0].kind = MaterialConstantSlotKind::Value;
    CHECK(ValidateMaterialArtifact(artifact, tables).Error() == ErrorCode::CorruptData);
    artifact.constants[0].kind = MaterialConstantSlotKind::DoubleTile;
    artifact.program[1].op = MaterialConstantOp::Abs;
    CHECK(ValidateMaterialArtifact(artifact, tables).Error() == ErrorCode::CorruptData);
    artifact.program[1].op = MaterialConstantOp::TextureSize;
    // 텍스처 slot에 표본 항목이 없다.
    MaterialArtifact unsampled(env.allocator);
    REQUIRE(MakeMaterialArtifact(value, env.names, links, unsampled));
    REQUIRE(ValidateMaterialArtifact(unsampled, tables));
    unsampled.textureSamples.Clear();
    CHECK(ValidateMaterialArtifact(unsampled, tables).Error() == ErrorCode::CorruptData);
    CHECK(ValidateMaterialArtifact(artifact, MaterialArtifactTables{DoubleParameterIndex + 1,
                                                                    MaterialTextureIndex, 0, 0})
              .Error() == ErrorCode::CorruptData);

    // 파라미터 텍스처 slot인데 파라미터 번호가 없으면 InvalidArgument다.
    const uint32 noParameter[] = {NoMaterialReference};
    MaterialArtifactLinks broken = links;
    broken.textureParameters = noParameter;
    MaterialArtifact rejected(env.allocator);
    CHECK(MakeMaterialArtifact(value, env.names, broken, rejected).Error() ==
          ErrorCode::InvalidArgument);

    // 대응표 완전성: 명령 하나짜리 값으로 IR 연산마다 변환 성공 여부가 상수 프로그램 연산 집합과
    // 같다(Texture는 위에서 본다).
    for (uint32 code = 0; code < IrOpCount; ++code) {
        const IrOp op = static_cast<IrOp>(code);
        if (op == IrOp::Texture) {
            continue;
        }

        MaterialTranslationValue single(env.allocator);
        REQUIRE(single.parameters.TryPushBack(wide));
        IrValue step;
        step.op = op;
        step.type = IrFloat(1);
        REQUIRE(single.steps.TryPushBack(step));
        const uint32 singleParameter[] = {0};
        MaterialArtifactLinks singleLinks;
        singleLinks.parameters = singleParameter;
        // profile 연산 셋의 단계는 단계마다 profile 번호 하나를 받는다.
        const uint32 singleProfile[] = {0};
        if (op == IrOp::SubsurfaceProfile) {
            singleLinks.subsurfaceProfiles = singleProfile;
        } else if (op == IrOp::ToonProfile) {
            singleLinks.toonProfiles = singleProfile;
        } else if (op == IrOp::SpecularProfile) {
            singleLinks.specularProfiles = singleProfile;
        }

        MaterialArtifact converted(env.allocator);
        const bool expected = op == IrOp::Constant || IsMaterialConstantProgramOp(op);
        CHECK(MakeMaterialArtifact(single, env.names, singleLinks, converted).IsOk() == expected);
    }
}

// 파라미터 키 순서(12.8절 MS3d3 리뷰 반영): 소유 → parameterId → scope 종류 → layer → callPath
// 사전 순(앞부분이 같으면 짧은 쪽 먼저). 부품 비교는 키 비교와 같고, 테이블 검증은 정렬·유일을
// 본다.
TEST(MaterialCook_ParameterKeyOrder) {
    SystemAllocator allocator;
    const auto make = [&](uint8 owner, uint8 parameter, ParameterScopeKind kind,
                          std::initializer_list<uint8> path) noexcept {
        MaterialParameterInfo info(allocator);
        info.key.ownerAssetId = AssetId{Guid{owner, 0}};
        info.key.parameterId = Guid{parameter, 0};
        info.key.scope.kind = kind;
        for (uint8 call : path) {
            (void)info.key.scope.callPath.TryPushBack(Guid{call, 0});
        }

        return info;
    };

    Array<MaterialParameterInfo> table(allocator);
    REQUIRE(table.TryPushBack(make(1, 1, ParameterScopeKind::Global, {})));
    REQUIRE(table.TryPushBack(make(1, 1, ParameterScopeKind::FunctionCall, {3})));
    REQUIRE(table.TryPushBack(make(1, 1, ParameterScopeKind::FunctionCall, {3, 1})));
    REQUIRE(table.TryPushBack(make(1, 1, ParameterScopeKind::FunctionCall, {4})));
    REQUIRE(table.TryPushBack(make(1, 2, ParameterScopeKind::Global, {})));
    REQUIRE(table.TryPushBack(make(2, 1, ParameterScopeKind::Global, {})));
    for (usize index = 1; index < table.Size(); ++index) {
        CHECK(CompareParameterKeys(table[index - 1].key, table[index].key) < 0);
        CHECK(CompareParameterKeys(table[index].key, table[index - 1].key) > 0);
        const ParameterKey& key = table[index].key;
        CHECK(CompareParameterKeyParts(table[index - 1].key, key.ownerAssetId, key.parameterId,
                                       key.scope.kind, key.scope.layer,
                                       key.scope.callPath.View()) < 0);
    }

    CHECK(CompareParameterKeys(table[2].key, table[2].key) == 0);
    CHECK(ValidateMaterialParameterTable(table.View()));
    CHECK(ValidateMaterialParameterTable(Span<const MaterialParameterInfo>()));

    // 순서가 뒤집히거나 같은 키가 두 번이면 CorruptData다.
    Array<MaterialParameterInfo> reversed(allocator);
    REQUIRE(reversed.TryPushBack(make(2, 1, ParameterScopeKind::Global, {})));
    REQUIRE(reversed.TryPushBack(make(1, 1, ParameterScopeKind::Global, {})));
    CHECK(ValidateMaterialParameterTable(reversed.View()).Error() == ErrorCode::CorruptData);
    Array<MaterialParameterInfo> repeated(allocator);
    REQUIRE(repeated.TryPushBack(make(1, 1, ParameterScopeKind::Global, {})));
    REQUIRE(repeated.TryPushBack(make(1, 1, ParameterScopeKind::Global, {})));
    CHECK(ValidateMaterialParameterTable(repeated.View()).Error() == ErrorCode::CorruptData);

    // 쿠킹 표에는 Font 종류가 없다. 글꼴 파라미터는 isFont가 켜진 Texture 항목이다(6.15절 5항).
    const struct {
        MaterialParameterType type;
        bool isFont;
        bool valid;
    } kinds[] = {{MaterialParameterType::Texture, true, true},
                 {MaterialParameterType::Texture, false, true},
                 {MaterialParameterType::Font, false, false},
                 {MaterialParameterType::Font, true, false},
                 {MaterialParameterType::Scalar, true, false}};
    for (const auto& kind : kinds) {
        Array<MaterialParameterInfo> single(allocator);
        REQUIRE(single.TryPushBack(make(1, 1, ParameterScopeKind::Global, {})));
        single[0].type = kind.type;
        single[0].isFont = kind.isFont;
        auto valid = ValidateMaterialParameterTable(single.View());
        CHECK(valid.IsOk() == kind.valid);
        CHECK(kind.valid || valid.Error() == ErrorCode::CorruptData);
    }
}

// 노드 없이 만들어진 출처(지형 14.6.2절)의 왕복이다. 이름·키·종류가 정해진 모양과 다르거나, 그
// 종류가 쓰지 않는 칸이 차 있으면 손상이다.
TEST(MaterialCook_TranslationValueGeneratedOrigins) {
    using namespace material_node_test_support;
    RegisteredEnv scene(TestLayerWeightModule());
    REQUIRE(scene.ready);
    TranslatorEnv& env = scene.env;
    GraphFixture fixture(env);
    const Guid weight = fixture.Add(LayerWeightType, env.Save(LayerWeightProperties(GrassLayer)));
    fixture.Connect(weight, "Result", OutputNodeId, "PixelDepthOffset");
    Array<MaterialStaticLayerWeight> weights(env.allocator);
    REQUIRE(AddStaticLayerWeight("Grass", 0, weights));
    REQUIRE(NormalizeStaticLayerWeights(weights));
    MaterialTextureFacts facts;
    facts.asset = EmptyWeightmapTextureId.value;
    const MaterialTraitsDesc traits = Traits();
    MaterialTranslationInput input = scene.InputOf(fixture, traits);
    input.layerWeights = weights.View();
    input.textures = Span<const MaterialTextureFacts>(&facts, 1);
    MaterialTranslation translation(env.allocator);
    REQUIRE(TranslateMaterial(env.allocator, input, translation));
    REQUIRE(translation.succeeded);
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(WriteMaterialSource(env.allocator, translation.module, traits, TestAssetId, MainGraphId,
                                source));
    MaterialConstants constants(env.allocator);
    REQUIRE(BuildMaterialConstants(translation.module, constants));
    MaterialShaderTraits shaderTraits(env.allocator);
    REQUIRE(
        MakeMaterialShaderTraits(translation, traits, MaterialQualityLevel::None, shaderTraits));
    MaterialTranslationValue value(env.allocator);
    REQUIRE(MakeMaterialTranslationValue(env.names, translation, source, constants,
                                         Move(shaderTraits), TestAssetId, value));
    Array<NuggetValue> parts(env.allocator);
    REQUIRE(WriteMaterialTranslationNugget(value, parts));
    MaterialTranslationValue read(env.allocator);
    REQUIRE(ReadMaterialTranslationNugget(parts.View(), read));
    REQUIRE(read.origins.Size() == 2);
    usize mask = read.origins.Size();
    usize texture = read.origins.Size();
    for (usize index = 0; index < read.origins.Size(); ++index) {
        const IrParameterOrigin& origin = read.origins[index];
        CHECK(origin.generated);
        CHECK(origin.owner == GeneratedMaterialParameterOwner.value);
        CHECK(origin.name.View() == value.origins[index].name.View());
        usize& slot = origin.type == MaterialParameterType::Vector ? mask : texture;
        slot = index;
    }

    REQUIRE(mask < read.origins.Size() && texture < read.origins.Size());
    CHECK(read.origins[mask].defaults[0] == 1.0 && read.origins[mask].defaults[1] == 0.0);
    CHECK(read.origins[mask].texture == Guid{});
    CHECK(read.origins[texture].type == MaterialParameterType::Texture);
    CHECK(read.origins[texture].texture == EmptyWeightmapTextureId.value);

    const auto edited = [&](usize index, void (*change)(IrParameterOrigin&) noexcept) noexcept {
        return ReadEdited(env, parts.View(), [&](MaterialTranslationValue& probe) noexcept {
            change(probe.origins[index]);
        });
    };
    CHECK(edited(mask, [](IrParameterOrigin&) noexcept {}) == ErrorCode::None);
    CHECK(edited(mask, [](IrParameterOrigin& origin) noexcept { origin.owner = Guid{1, 1}; }) ==
          ErrorCode::CorruptData);
    CHECK(edited(mask, [](IrParameterOrigin& origin) noexcept { origin.generated = false; }) ==
          ErrorCode::CorruptData);
    CHECK(edited(mask, [](IrParameterOrigin& origin) noexcept {
              origin.type = MaterialParameterType::Scalar;
          }) == ErrorCode::CorruptData);
    CHECK(edited(mask, [](IrParameterOrigin& origin) noexcept { origin.texture = Guid{1, 1}; }) ==
          ErrorCode::CorruptData);
    CHECK(edited(mask, [](IrParameterOrigin& origin) noexcept {
              (void)origin.name.TryAssign("LayerMask_rock");
          }) == ErrorCode::CorruptData);
    CHECK(edited(texture, [](IrParameterOrigin& origin) noexcept { origin.defaults[2] = 1.0; }) ==
          ErrorCode::CorruptData);
    CHECK(edited(texture, [](IrParameterOrigin& origin) noexcept { origin.texture = Guid{}; }) ==
          ErrorCode::CorruptData);
    CHECK(edited(texture, [](IrParameterOrigin& origin) noexcept {
              origin.scope = ParameterScopeKind::FunctionCall;
              (void)origin.callPath.TryPushBack(Guid{1, 1});
          }) == ErrorCode::CorruptData);
}

} // namespace material_translation_nugget_tests_file
