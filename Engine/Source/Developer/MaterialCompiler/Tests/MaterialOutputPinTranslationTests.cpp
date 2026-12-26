#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/MaterialOutputPins.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>
#include <MaterialSchema/Nodes/MaterialAttributes/ShadingModelProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/ShadingModelProperties.h>
#include <MaterialSchema/Nodes/Math/OperatorProperties.generated.h>
#include <MaterialSchema/Nodes/Math/OperatorProperties.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromShadingModelProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromShadingModelProperties.h>
#include <MaterialSchema/Nodes/Surface/SurfaceSlabProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceSlabProperties.h>

#include "MaterialGraphFixture.h"

// 결과 노드 고전 핀 번역 시험이다(Docs/Design/MaterialSystem 5.6.1절 MS11b): Surface 미연결이면
// 고전 핀이 숨은 변환 고전 표면이고(같은 값의 SurfaceFromShadingModel 그래프와 같은 결과), 비활성
// 핀은 V5 경고, Surface 연결이면 고전 핀은 V5, 속성 집합은 Surface 핀을 쓴다. 영역별
// 대응(PostProcess 알파, DeferredDecal 블렌드 모드·쓰기 마스크, Volume extinction), Normal 규칙,
// FromMaterialExpression ShadingModel 핀, 편집기용 그래프 shading model 수집을 본다.
using namespace rocks;
using namespace rocks::material;
namespace material_output_pin_translation_tests_file {

using namespace material_graph_fixture;

namespace {

constexpr StringView InactiveMessage =
    "Output pin is not used by this domain, blend mode and shading model; it is ignored";
constexpr StringView SurfaceConnectedMessage =
    "Output pin is not used when the Surface input is connected; it is ignored";

uint64 ContextIndex(StringView name) noexcept {
    const Span<const MaterialContextValue> table = MaterialContextValues();
    for (usize index = 0; index < table.Size(); ++index) {
        if (table[index].name == name) {
            return index;
        }
    }

    return table.Size();
}

const IrResult* FindEntry(const MaterialTranslation& out, IrEntry entry, StringView slot) noexcept {
    for (const IrResult& result : out.module.Results()) {
        if (result.entry == entry && result.slot == slot) {
            return &result;
        }
    }

    return nullptr;
}

usize CountMessage(const MaterialTranslation& out, StringView message) noexcept {
    usize count = 0;
    for (const nodegraph::GraphDiagnostic& diagnostic : out.diagnostics.items) {
        count += diagnostic.message.View() == message ? 1 : 0;
    }

    return count;
}

bool IsVertexNormal(const MaterialTranslation& out) noexcept {
    const IrResult* normal = FindEntry(out, IrEntry::Normal, "Normal");
    return normal != nullptr && ValueOf(out, normal->value).op == IrOp::Extern &&
           ValueOf(out, normal->value).immediate[0] == ContextIndex("VertexNormal");
}

bool IsVertexTangent(const MaterialTranslation& out) noexcept {
    const IrResult* tangent = FindEntry(out, IrEntry::Surface, "Tangent");
    return tangent != nullptr && ValueOf(out, tangent->value).op == IrOp::Extern &&
           ValueOf(out, tangent->value).immediate[0] == ContextIndex("VertexTangent");
}

uint32 ModelBit(rocks::ShadingModel model) noexcept {
    return 1u << static_cast<uint32>(model);
}

Guid AddPreset(GraphFixture& fixture, ShadingModelPreset model) noexcept {
    SurfaceFromShadingModelProperties properties;
    properties.shadingModelOverride = model;
    return fixture.Add("Material.SurfaceFromShadingModel", fixture.env.Save(properties));
}

Guid AddShadingModel(GraphFixture& fixture, ShadingModelPreset model) noexcept {
    ShadingModelProperties properties;
    properties.shadingModel = model;
    return fixture.Add("Material.ShadingModel", fixture.env.Save(properties));
}

// 번역 때 TypeMismatch인 노드(float2 + float3 — UE도 컴파일 오류)다.
Guid AddMismatchedAdd(GraphFixture& fixture) noexcept {
    Constant2Properties pair;
    pair.r = 1.0f;
    pair.g = 2.0f;
    Constant3Properties triple;
    triple.constant = LinearColor(1.0f, 2.0f, 3.0f, 0.0f);
    const Guid two = fixture.Add("Material.Constant2", fixture.env.Save(pair));
    const Guid three = fixture.Add("Material.Constant3", fixture.env.Save(triple));
    const Guid add = fixture.Add("Material.Add");
    fixture.Connect(two, "Result", add, "A");
    fixture.Connect(three, "Result", add, "B");
    return add;
}

// Bool 값 노드(비교)다. Float 핀에 이으면 그 핀의 TypeMismatch다(Bool은 수로 바뀌지 않는다).
Guid AddBoolean(GraphFixture& fixture) noexcept {
    OperatorProperties greater(fixture.env.allocator);
    greater.operatorKind = OperatorKind::GreaterThan;
    fixture.ready = greater.dynamicInputs.TryPushBack(OperatorInput{}).IsOk() && fixture.ready;
    fixture.ready = greater.dynamicInputs.TryPushBack(OperatorInput{}).IsOk() && fixture.ready;
    return fixture.Add("Material.Operator", fixture.env.Save(greater));
}

// node의 pin마다 TypeMismatch 오류가 하나씩이고 그 밖의 오류가 없는가다.
bool MismatchesAt(TranslatorEnv& env, const MaterialTranslation& out, Guid node,
                  Span<const StringView> pins) noexcept {
    for (StringView pin : pins) {
        usize count = 0;
        for (const nodegraph::GraphDiagnostic& item : out.diagnostics.items) {
            count += item.severity == nodegraph::GraphDiagnosticSeverity::Error &&
                             item.code == ToDiagnosticCode(MaterialDiagnosticCode::TypeMismatch) &&
                             item.node == node && item.pin == env.Intern(pin)
                         ? 1
                         : 0;
        }

        if (count != 1) {
            return false;
        }
    }

    return CountErrors(out) == pins.Size();
}

bool TranslateOk(GraphFixture& fixture, const MaterialTraitsDesc& traits,
                 MaterialTranslation& out) noexcept {
    return fixture.ready && Translate(fixture, traits, out).IsOk() && out.succeeded;
}

} // namespace

// 고전 핀만 이은 그래프는 같은 값을 SurfaceFromShadingModel로 이은 그래프와 같은 결과다.
TEST(MaterialOutputPins_ClassicPinsMatchPresetGraph) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture classic(env);
    classic.Connect(AddVarying(classic, 0.3f), "Result", OutputNodeId, "BaseColor");
    classic.Connect(AddVarying(classic, 0.7f), "Result", OutputNodeId, "Roughness");
    GraphFixture preset(env);
    const Guid node = AddPreset(preset, ShadingModelPreset::DefaultLit);
    preset.Connect(AddVarying(preset, 0.3f), "Result", node, "BaseColor");
    preset.Connect(AddVarying(preset, 0.7f), "Result", node, "Roughness");
    preset.Connect(node, "Result", OutputNodeId, "Surface");
    MaterialTranslation fromPins(env.allocator);
    MaterialTranslation fromPreset(env.allocator);
    REQUIRE(TranslateOk(classic, Traits(), fromPins));
    REQUIRE(TranslateOk(preset, Traits(), fromPreset));
    CHECK(fromPins.diagnostics.items.Size() == 0);
    CHECK(fromPins.shadingModels == fromPreset.shadingModels);
    CHECK(fromPins.module.Results().Size() == fromPreset.module.Results().Size());
    for (const IrResult& result : fromPreset.module.Results()) {
        const IrResult* same = FindEntry(fromPins, result.entry, result.slot);
        REQUIRE(same != nullptr);
        CHECK(ValueOf(fromPins, same->value).op == ValueOf(fromPreset, result.value).op);
        CHECK(ValueOf(fromPins, same->value).type == ValueOf(fromPreset, result.value).type);
    }

    CHECK(IsVertexNormal(fromPins));
}

// 아무것도 잇지 않으면 고전 기본값(DefaultLit, 검은 표면, 정점 노멀)이다(UE 새 머티리얼).
TEST(MaterialOutputPins_EmptyGraphIsClassicDefault) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateOk(fixture, Traits(), out));
    CHECK(out.shadingModels == ModelBit(rocks::ShadingModel::DefaultLit));
    CHECK(FindEntry(out, IrEntry::Surface, "BaseColor") != nullptr);
    CHECK(FindEntry(out, IrEntry::Surface, "Specular") != nullptr);
    CHECK(IsVertexNormal(out));
    // 기본 그래프의 Opaque에서 Opacity 진입점은 없다.
    CHECK(FindEntry(out, IrEntry::Opacity, "Opacity") == nullptr);
}

// 연결 없는 활성 핀은 작성자가 바꾼 핀 값이다(UE UseConstant).
TEST(MaterialOutputPins_UnconnectedPinValue) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    fixture.SetValue(OutputNodeId, "Metallic", PinValue(0.75f, 1));
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateOk(fixture, Traits(), out));
    const IrResult* metallic = FindEntry(out, IrEntry::Surface, "Metallic");
    REQUIRE(metallic != nullptr);
    // saturate(0.75) — 상수 접기 여부와 무관하게 0.75가 남는다.
    const IrValue& value = ValueOf(out, metallic->value);
    const bool folded = value.op == IrOp::Constant && FloatOf(value, 0) == 0.75f;
    const bool saturated = value.op == IrOp::Saturate &&
                           ValueOf(out, value.operands[0]).op == IrOp::Constant &&
                           FloatOf(ValueOf(out, value.operands[0]), 0) == 0.75f;
    CHECK(folded || saturated);
}

// shading model이 쓰지 않는 고전 핀 연결은 V5 경고이고 값은 버린다(Unlit의 BaseColor).
TEST(MaterialOutputPins_InactiveClassicPinWarns) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    MaterialTraitsDesc traits = Traits();
    traits.shadingModel = ShadingModelPreset::Unlit;
    GraphFixture fixture(env);
    fixture.Connect(AddVarying(fixture, 0.3f), "Result", OutputNodeId, "BaseColor");
    fixture.Connect(AddVarying(fixture, 0.6f), "Result", OutputNodeId, "EmissiveColor");
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", OutputNodeId, "AmbientOcclusion");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateOk(fixture, traits, out));
    CHECK(out.shadingModels == ModelBit(rocks::ShadingModel::Unlit));
    // BaseColor·AO 둘이 비활성이다. Emissive는 쓰인다.
    CHECK(CountMessage(out, InactiveMessage) == 2);
    CHECK(FindEntry(out, IrEntry::Surface, "AmbientOcclusion") == nullptr);
    const IrResult* emissive = FindEntry(out, IrEntry::Surface, "Emissive");
    REQUIRE(emissive != nullptr);
    CHECK(ValueOf(out, emissive->value).op != IrOp::Constant);
}

// 비활성 핀 아래 노드는 번역하지 않는다(UE는 활성 속성만 컴파일한다 — 그 아래 오류도 없다).
// shading model을 정하는 핀(ShadingModel·Surface)을 먼저 번역해 집합을 정한 뒤 활성 핀만 번역한다.
TEST(MaterialOutputPins_InactiveSubgraphIsNotTranslated) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    MaterialTraitsDesc traits = Traits();
    traits.shadingModel = ShadingModelPreset::FromMaterialExpression;
    GraphFixture classic(env);
    classic.Connect(AddShadingModel(classic, ShadingModelPreset::Unlit), "Result", OutputNodeId,
                    "ShadingModel");
    classic.Connect(AddMismatchedAdd(classic), "Result", OutputNodeId, "BaseColor");
    MaterialTranslation unlit(env.allocator);
    REQUIRE(TranslateOk(classic, traits, unlit));
    CHECK(unlit.shadingModels == ModelBit(rocks::ShadingModel::Unlit));
    CHECK(CountErrors(unlit) == 0);
    CHECK(CountMessage(unlit, InactiveMessage) == 1);
    // Surface + Unlit BSDF의 AO 아래도 같다.
    GraphFixture layered(env);
    layered.Connect(layered.Add("Material.SurfaceUnlit"), "Result", OutputNodeId, "Surface");
    layered.Connect(AddMismatchedAdd(layered), "Result", OutputNodeId, "AmbientOcclusion");
    MaterialTranslation surface(env.allocator);
    REQUIRE(TranslateOk(layered, Traits(), surface));
    CHECK(CountErrors(surface) == 0);
    CHECK(CountMessage(surface, InactiveMessage) == 1);
    // 활성 핀이면 같은 노드가 오류다.
    GraphFixture active(env);
    const Guid add = AddMismatchedAdd(active);
    active.Connect(add, "Result", OutputNodeId, "BaseColor");
    MaterialTranslation failed(env.allocator);
    REQUIRE(Translate(active, Traits(), failed));
    CHECK(!failed.succeeded);
    CHECK(HasOnlyErrorAt(failed, MaterialDiagnosticCode::TypeMismatch, add));
}

// 번호표에 없는 preset(PreintegratedSkin — Renderer 14.2절이 SubsurfaceProfile로 대신)은 고전 핀
// 숨은 변환에서도 InvalidProperty다(SurfaceFromShadingModel·속성 집합 변환과 같은 규칙 — 조용히
// DefaultLit로 바꾸지 않는다).
TEST(MaterialOutputPins_UnsupportedPresetIsError) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    MaterialTraitsDesc traits = Traits();
    traits.shadingModel = ShadingModelPreset::PreintegratedSkin;
    GraphFixture fixture(env);
    REQUIRE(fixture.ready);
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, traits, out));
    CHECK(!out.succeeded);
    CHECK(CountErrors(out) == 1);
    CHECK(CountMessage(out, "Shading model is not supported: PreintegratedSkin") == 1);
}

// Surface가 연결되면 고전 핀 연결은 V5 경고이고 표면은 BSDF 트리다.
TEST(MaterialOutputPins_SurfaceConnectedIgnoresClassicPins) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid preset = AddPreset(fixture, ShadingModelPreset::ClearCoat);
    fixture.Connect(preset, "Result", OutputNodeId, "Surface");
    fixture.Connect(AddVarying(fixture, 0.3f), "Result", OutputNodeId, "BaseColor");
    fixture.Connect(AddVarying(fixture, 0.3f), "Result", OutputNodeId, "CustomData0");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateOk(fixture, Traits(), out));
    CHECK(CountMessage(out, SurfaceConnectedMessage) == 2);
    CHECK(out.shadingModels == ModelBit(rocks::ShadingModel::ClearCoat));
}

// Surface + Unlit BSDF: shading model이 Unlit이라 AO는 비활성이다(표면 번역 뒤 판정).
TEST(MaterialOutputPins_UnlitSurfaceDropsOcclusion) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid unlit = fixture.Add("Material.SurfaceUnlit");
    fixture.Connect(unlit, "Result", OutputNodeId, "Surface");
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", OutputNodeId, "AmbientOcclusion");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateOk(fixture, Traits(), out));
    CHECK(FindEntry(out, IrEntry::Surface, "AmbientOcclusion") == nullptr);
    CHECK(CountMessage(out, InactiveMessage) == 1);
}

// 속성 집합이어도 Surface 핀이 이긴다(UE CompilePropertyEx).
TEST(MaterialOutputPins_AttributesUseSurfacePin) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    MaterialTraitsDesc traits = Traits();
    traits.useMaterialAttributes = true;
    GraphFixture fixture(env);
    const Guid make = fixture.Add("Material.MakeAttributes");
    fixture.Connect(AddConstant(fixture, 0.3f), "Result", make, "Metallic");
    fixture.Connect(make, "Result", OutputNodeId, "Attributes");
    const Guid preset = AddPreset(fixture, ShadingModelPreset::Cloth);
    fixture.Connect(preset, "Result", OutputNodeId, "Surface");
    fixture.Connect(AddConstant(fixture, 0.3f), "Result", OutputNodeId, "BaseColor");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateOk(fixture, traits, out));
    CHECK(out.shadingModels == ModelBit(rocks::ShadingModel::Cloth));
    // 개별 고전 핀은 속성 집합에서 숨김(V5)이다. Surface 핀은 경고가 없다.
    CHECK(CountDiagnostics(out, MaterialDiagnosticCode::InactiveOutput,
                           nodegraph::GraphDiagnosticSeverity::Warning) == 1);
}

// PostProcess: 알파 출력이면 Opacity가 쓰이고, 아니면 V5다. 표면은 Unlit이다.
TEST(MaterialOutputPins_PostProcessAlpha) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    MaterialTraitsDesc traits = Traits(BlendMode::Opaque, MaterialDomain::PostProcess);
    GraphFixture fixture(env);
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", OutputNodeId, "EmissiveColor");
    fixture.Connect(AddVarying(fixture, 0.25f), "Result", OutputNodeId, "Opacity");
    MaterialTranslation plain(env.allocator);
    REQUIRE(TranslateOk(fixture, traits, plain));
    CHECK(plain.shadingModels == ModelBit(rocks::ShadingModel::Unlit));
    CHECK(FindEntry(plain, IrEntry::Opacity, "Opacity") == nullptr);
    CHECK(CountDiagnostics(plain, MaterialDiagnosticCode::InactiveOutput,
                           nodegraph::GraphDiagnosticSeverity::Warning) == 1);
    traits.postProcess.outputAlpha = true;
    MaterialTranslation alpha(env.allocator);
    REQUIRE(TranslateOk(fixture, traits, alpha));
    CHECK(FindEntry(alpha, IrEntry::Opacity, "Opacity") != nullptr);
    CHECK(CountDiagnostics(alpha, MaterialDiagnosticCode::InactiveOutput,
                           nodegraph::GraphDiagnosticSeverity::Warning) == 0);
}

// DeferredDecal 고전: 블렌드 모드별 활성 핀, 쓰기 마스크는 실제로 이은 핀만이다.
TEST(MaterialOutputPins_DecalBlendModesAndWriteMask) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", OutputNodeId, "BaseColor");
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", OutputNodeId, "Normal");
    MaterialTranslation translucent(env.allocator);
    REQUIRE(TranslateOk(fixture, Traits(BlendMode::Translucent, MaterialDomain::DeferredDecal),
                        translucent));
    CHECK(translucent.decalWrites == (MaterialDecalWriteBaseColor | MaterialDecalWriteNormal));
    CHECK(translucent.shadingModels == ModelBit(rocks::ShadingModel::DefaultLit));
    CHECK(CountMessage(translucent, InactiveMessage) == 0);
    // AlphaComposite decal은 노멀을 쓰지 않는다.
    MaterialTranslation composite(env.allocator);
    REQUIRE(TranslateOk(fixture, Traits(BlendMode::AlphaComposite, MaterialDomain::DeferredDecal),
                        composite));
    CHECK(composite.decalWrites == MaterialDecalWriteBaseColor);
    CHECK(CountMessage(composite, InactiveMessage) == 1);
    // 아무 핀도 잇지 않으면 쓰는 속성이 없다(기본값으로 채운 칸은 연결이 아니다).
    GraphFixture empty(env);
    MaterialTranslation none(env.allocator);
    REQUIRE(
        TranslateOk(empty, Traits(BlendMode::Translucent, MaterialDomain::DeferredDecal), none));
    CHECK(none.decalWrites == 0);
}

// Volume 고전: extinction(SubsurfaceColor)은 saturate하지 않고 albedo(BaseColor)는 한다.
TEST(MaterialOutputPins_VolumeExtinctionRaw) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", OutputNodeId, "SubsurfaceColor");
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", OutputNodeId, "BaseColor");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateOk(fixture, Traits(BlendMode::Additive, MaterialDomain::Volume), out));
    const IrResult* extinction = FindEntry(out, IrEntry::Surface, "SubsurfaceColor");
    const IrResult* albedo = FindEntry(out, IrEntry::Surface, "BaseColor");
    REQUIRE(extinction != nullptr);
    REQUIRE(albedo != nullptr);
    CHECK(ValueOf(out, extinction->value).op != IrOp::Saturate);
    CHECK(ValueOf(out, albedo->value).op == IrOp::Saturate);
    CHECK(CountMessage(out, InactiveMessage) == 0);
}

// Volume 영역 숨은 변환은 VolumetricFogCloud다(UE CompileWithDefaultFloat3): 연결 없는 Extinction은
// 결과 노드 핀 값이다(UE 에디터가 연결 없는 결과 핀을 UseConstant로 둔다 — 기본 1, 작성자 값이면 그
// 값).
TEST(MaterialOutputPins_VolumeUsesPinValues) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const MaterialTraitsDesc traits = Traits(BlendMode::Additive, MaterialDomain::Volume);
    GraphFixture plain(env);
    MaterialTranslation defaults(env.allocator);
    REQUIRE(TranslateOk(plain, traits, defaults));
    const IrResult* one = FindEntry(defaults, IrEntry::Surface, "SubsurfaceColor");
    REQUIRE(one != nullptr);
    CHECK(ValueOf(defaults, one->value).op == IrOp::Constant);
    CHECK(FloatOf(ValueOf(defaults, one->value), 0) == 1.0f);
    GraphFixture authored(env);
    authored.SetValue(OutputNodeId, "SubsurfaceColor", PinValue(2.0f, 3));
    MaterialTranslation set(env.allocator);
    REQUIRE(TranslateOk(authored, traits, set));
    const IrResult* two = FindEntry(set, IrEntry::Surface, "SubsurfaceColor");
    REQUIRE(two != nullptr);
    CHECK(ValueOf(set, two->value).op == IrOp::Constant);
    CHECK(FloatOf(ValueOf(set, two->value), 0) == 2.0f);
}

// UI 영역 숨은 변환은 SurfaceUserInterface와 같다(UE SubstrateUI::CompileCommon — Additive는
// emissive × saturate(opacity)).
TEST(MaterialOutputPins_UserInterfaceMatchesSurfaceNode) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const MaterialTraitsDesc traits = Traits(BlendMode::Additive, MaterialDomain::UserInterface);
    GraphFixture classic(env);
    classic.Connect(AddVarying(classic, 0.5f), "Result", OutputNodeId, "EmissiveColor");
    classic.Connect(AddVarying(classic, 0.25f), "Result", OutputNodeId, "Opacity");
    GraphFixture node(env);
    const Guid ui = node.Add("Material.SurfaceUserInterface");
    node.Connect(AddVarying(node, 0.5f), "Result", ui, "Color");
    node.Connect(AddVarying(node, 0.25f), "Result", ui, "Opacity");
    node.Connect(ui, "Result", OutputNodeId, "Surface");
    MaterialTranslation fromPins(env.allocator);
    MaterialTranslation fromNode(env.allocator);
    REQUIRE(TranslateOk(classic, traits, fromPins));
    REQUIRE(TranslateOk(node, traits, fromNode));
    CHECK(fromPins.diagnostics.items.Size() == 0);
    CHECK(fromPins.module.Results().Size() == fromNode.module.Results().Size());
    // Opacity 진입점은 고전 경로면 Opacity 핀 슬롯 결과, Surface 경로면 saturate한 표면 coverage다
    // (생성 원문은 둘 다 saturate한 SurfaceOpacity — UE GetMaterialOpacity). 있는지만 본다.
    for (const IrResult& result : fromNode.module.Results()) {
        const IrResult* same = FindEntry(fromPins, result.entry, result.slot);
        REQUIRE(same != nullptr);
        if (result.entry == IrEntry::Opacity) {
            continue;
        }

        CHECK(ValueOf(fromPins, same->value).op == ValueOf(fromNode, result.value).op);
        CHECK(ValueOf(fromPins, same->value).type == ValueOf(fromNode, result.value).type);
    }

    const IrResult* emissive = FindEntry(fromPins, IrEntry::Surface, "Emissive");
    REQUIRE(emissive != nullptr);
    CHECK(ValueOf(fromPins, emissive->value).op == IrOp::Multiply);
}

// Normal: tangent 공간이 아니면 연결 없는 Normal은 정점 노멀이고, tangent 공간에서 바꾼 핀 값은
// 변환된다.
TEST(MaterialOutputPins_NormalRules) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    MaterialTraitsDesc world = Traits();
    world.tangentSpaceNormal = false;
    GraphFixture plain(env);
    plain.SetValue(OutputNodeId, "Normal", PinValue(0.5f, 3));
    MaterialTranslation worldOut(env.allocator);
    REQUIRE(TranslateOk(plain, world, worldOut));
    CHECK(IsVertexNormal(worldOut));
    MaterialTranslation tangentOut(env.allocator);
    REQUIRE(TranslateOk(plain, Traits(), tangentOut));
    CHECK(!IsVertexNormal(tangentOut));
}

// Tangent: 연결이 없으면 world 공간에서도 핀 값 (1, 0, 0)이다. Normal과 달리 정점 기저 예외가
// 없다(UE CompilePropertyEx — Material.cpp:7237·7245). tangent 공간이면 같은 값이 정점 tangent다.
TEST(MaterialOutputPins_TangentRules) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    MaterialTraitsDesc world = Traits();
    world.tangentSpaceNormal = false;
    GraphFixture fixture(env);
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", OutputNodeId, "Anisotropy");
    MaterialTranslation worldOut(env.allocator);
    REQUIRE(TranslateOk(fixture, world, worldOut));
    CHECK(IsVertexNormal(worldOut));
    REQUIRE(FindEntry(worldOut, IrEntry::Surface, "Tangent") != nullptr);
    CHECK(!IsVertexTangent(worldOut));
    MaterialTranslation tangentOut(env.allocator);
    REQUIRE(TranslateOk(fixture, Traits(), tangentOut));
    CHECK(IsVertexTangent(tangentOut));
}

// 인스턴스 덮어쓰기 traits(블렌드 모드)가 활성을 정한다: 부모 Opaque면 Opacity는 V5, 덮어쓴
// Translucent면 Opacity 진입점이다.
TEST(MaterialOutputPins_OverriddenTraitsDecideActivity) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    fixture.Connect(AddVarying(fixture, 0.4f), "Result", OutputNodeId, "Opacity");
    MaterialTranslation parent(env.allocator);
    REQUIRE(TranslateOk(fixture, Traits(), parent));
    CHECK(FindEntry(parent, IrEntry::Opacity, "Opacity") == nullptr);
    CHECK(CountMessage(parent, InactiveMessage) == 1);
    MaterialTranslation instance(env.allocator);
    REQUIRE(TranslateOk(fixture, Traits(BlendMode::Translucent), instance));
    CHECK(FindEntry(instance, IrEntry::Opacity, "Opacity") != nullptr);
    CHECK(CountDiagnostics(instance, MaterialDiagnosticCode::InactiveOutput,
                           nodegraph::GraphDiagnosticSeverity::Warning) == 0);
}

// FromMaterialExpression: ShadingModel 핀이 shading model을 정하고 그 모델이 쓰는 핀이 활성이다.
TEST(MaterialOutputPins_ShadingModelPin) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    MaterialTraitsDesc traits = Traits();
    traits.shadingModel = ShadingModelPreset::FromMaterialExpression;
    GraphFixture fixture(env);
    fixture.Connect(AddShadingModel(fixture, ShadingModelPreset::Cloth), "Result", OutputNodeId,
                    "ShadingModel");
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", OutputNodeId, "SubsurfaceColor");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateOk(fixture, traits, out));
    CHECK(out.shadingModels == ModelBit(rocks::ShadingModel::Cloth));
    CHECK(CountMessage(out, InactiveMessage) == 0);
    // 연결이 없으면 DefaultLit이고 SubsurfaceColor는 비활성이다.
    GraphFixture plain(env);
    plain.Connect(AddVarying(plain, 0.5f), "Result", OutputNodeId, "SubsurfaceColor");
    MaterialTranslation fallback(env.allocator);
    REQUIRE(TranslateOk(plain, traits, fallback));
    CHECK(fallback.shadingModels == ModelBit(rocks::ShadingModel::DefaultLit));
    CHECK(CountMessage(fallback, InactiveMessage) == 1);
    // FromMaterialExpression이 아니면 ShadingModel 핀은 비활성이다.
    MaterialTranslation preset(env.allocator);
    REQUIRE(TranslateOk(fixture, Traits(), preset));
    CHECK(preset.shadingModels == ModelBit(rocks::ShadingModel::DefaultLit));
    CHECK(CountMessage(preset, InactiveMessage) == 2);
}

// 편집기용 수집: 문서 안 ShadingModel 노드의 모델 합집합이다.
TEST(MaterialOutputPins_GraphShadingModels) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    (void)AddShadingModel(fixture, ShadingModelPreset::Hair);
    (void)AddShadingModel(fixture, ShadingModelPreset::Eye);
    (void)AddShadingModel(fixture, ShadingModelPreset::Hair);
    REQUIRE(fixture.ready);
    auto models = MaterialGraphShadingModels(fixture.document, env.Intern("Material.ShadingModel"),
                                             env.allocator);
    REQUIRE(models);
    MaterialShadingModelSet expected;
    expected.Add(ShadingModelPreset::Hair);
    expected.Add(ShadingModelPreset::Eye);
    CHECK(models.Value() == expected);
    GraphFixture empty(env);
    auto none = MaterialGraphShadingModels(empty.document, env.Intern("Material.ShadingModel"),
                                           env.allocator);
    REQUIRE(none);
    CHECK(none.Value().IsEmpty());
}

// 한 핀의 오류가 다른 핀의 오류를 가리지 않는다(UE는 속성마다 컴파일해 오류를 모두 낸다).
TEST(MaterialOutputPins_EveryPinErrorIsReported) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const auto rejects = [&env](const MaterialTraitsDesc& traits,
                                Span<const StringView> pins) noexcept {
        GraphFixture fixture(env);
        const Guid boolean = AddBoolean(fixture);
        for (StringView pin : pins) {
            fixture.Connect(boolean, "Result", OutputNodeId, pin);
        }

        MaterialTranslation out(env.allocator);
        return fixture.ready && Translate(fixture, traits, out).IsOk() && !out.succeeded &&
               MismatchesAt(env, out, OutputNodeId, pins);
    };

    const StringView surface[] = {"BaseColor", "Roughness", "EmissiveColor", "Normal"};
    CHECK(rejects(Traits(), surface));
    MaterialTraitsDesc overlay = Traits();
    overlay.domain = MaterialDomain::UserInterface;
    overlay.blendMode = BlendMode::Additive;
    const StringView userInterface[] = {"EmissiveColor", "Opacity"};
    CHECK(rejects(overlay, userInterface));
    MaterialTraitsDesc volume = Traits();
    volume.domain = MaterialDomain::Volume;
    volume.blendMode = BlendMode::Additive;
    const StringView fog[] = {"EmissiveColor", "BaseColor", "SubsurfaceColor", "AmbientOcclusion"};
    CHECK(rejects(volume, fog));
}

// ShadingModel 핀이 실패해도 나머지 핀의 오류를 낸다.
TEST(MaterialOutputPins_ShadingModelErrorKeepsPinErrors) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    MaterialTraitsDesc traits = Traits();
    traits.shadingModel = ShadingModelPreset::FromMaterialExpression;
    GraphFixture fixture(env);
    const Guid add = AddMismatchedAdd(fixture);
    fixture.Connect(add, "Result", OutputNodeId, "ShadingModel");
    fixture.Connect(AddBoolean(fixture), "Result", OutputNodeId, "EmissiveColor");
    REQUIRE(fixture.ready);
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, traits, out));
    CHECK(!out.succeeded);
    CHECK(CountErrors(out) == 2);
    CHECK(HasErrorAt(out, MaterialDiagnosticCode::TypeMismatch, add));
    CHECK(HasErrorAt(out, MaterialDiagnosticCode::TypeMismatch, OutputNodeId));
}

// 모델을 모르면 한 모델에서만 쓰는 핀도 읽는다. DefaultLit으로 짐작하면 그 핀의 오류를 놓치고
// 쓰지 않는 핀이라는 경고를 잘못 낸다. BaseColor는 Unlit이 섞이면 쓰지 않는 핀이 되므로, 모으는
// 모델에서 Unlit을 빼는 것도 본다.
TEST(MaterialOutputPins_UnknownShadingModelReadsModelPins) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    MaterialTraitsDesc traits = Traits();
    traits.shadingModel = ShadingModelPreset::FromMaterialExpression;
    const auto inactive = [](const MaterialTranslation& out) noexcept {
        usize count = 0;
        for (const nodegraph::GraphDiagnostic& item : out.diagnostics.items) {
            count += item.code == ToDiagnosticCode(MaterialDiagnosticCode::InactiveOutput) ? 1 : 0;
        }

        return count;
    };
    const StringView pins[] = {"BaseColor", "SubsurfaceColor", "CustomData0", "CustomData1"};
    GraphFixture broken(env);
    const Guid add = AddMismatchedAdd(broken);
    broken.Connect(add, "Result", OutputNodeId, "ShadingModel");
    const Guid boolean = AddBoolean(broken);
    for (StringView pin : pins) {
        broken.Connect(boolean, "Result", OutputNodeId, pin);
    }

    REQUIRE(broken.ready);
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(broken, traits, out));
    CHECK(!out.succeeded);
    CHECK(CountErrors(out) == 1 + sizeof(pins) / sizeof(pins[0]));
    CHECK(HasErrorAt(out, MaterialDiagnosticCode::TypeMismatch, add));
    CHECK(inactive(out) == 0);

    // 모델을 알면 그 모델이 쓰지 않는 핀은 읽지 않고 경고한다.
    GraphFixture known(env);
    known.Connect(AddShadingModel(known, ShadingModelPreset::DefaultLit), "Result", OutputNodeId,
                  "ShadingModel");
    known.Connect(AddBoolean(known), "Result", OutputNodeId, "SubsurfaceColor");
    REQUIRE(known.ready);
    MaterialTranslation resolved(env.allocator);
    REQUIRE(Translate(known, traits, resolved));
    CHECK(resolved.succeeded);
    CHECK(inactive(resolved) == 1);
}

// 표면 노드도 입력을 끝까지 읽는다. 묶음·기저·따로 읽는 입력이 모두 진단된다.
TEST(MaterialOutputPins_SurfaceNodeInputErrorsAreAllReported) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const auto rejects = [&env](StringView type, Span<const StringView> pins) noexcept {
        GraphFixture fixture(env);
        const Guid boolean = AddBoolean(fixture);
        const Guid node = fixture.Add(type);
        for (StringView pin : pins) {
            fixture.Connect(boolean, "Result", node, pin);
        }

        fixture.Connect(node, "Result", OutputNodeId, "Surface");
        MaterialTranslation out(env.allocator);
        return fixture.ready && Translate(fixture, Traits(), out).IsOk() && !out.succeeded &&
               MismatchesAt(env, out, node, pins);
    };

    const StringView slab[] = {"DiffuseAlbedo", "EmissiveColor", "SSSMFP",    "FuzzRoughness",
                               "Normal",        "Tangent",       "GlintValue"};
    CHECK(rejects("Material.SurfaceSlab", slab));
    const StringView classic[] = {"BaseColor", "EmissiveColor", "Normal", "ClearCoatNormal",
                                  "WaterPhaseG"};
    CHECK(rejects("Material.SurfaceFromShadingModel", classic));
    const StringView coat[] = {"F0", "EmissiveColor", "Normal", "BottomNormal"};
    CHECK(rejects("Material.SurfaceSimpleClearCoat", coat));
    const StringView hair[] = {"BaseColor", "EmissiveColor", "Tangent"};
    CHECK(rejects("Material.SurfaceHair", hair));
    const StringView eye[] = {"DiffuseColor", "CorneaNormal", "IrisPlaneNormal", "IrisNormal"};
    CHECK(rejects("Material.SurfaceEye", eye));
    const StringView water[] = {"BaseColor", "Normal", "WaterAlbedo", "WaterPhaseG"};
    CHECK(rejects("Material.SurfaceSingleLayerWater", water));
    const StringView toon[] = {"BaseColor", "Normal", "PatternUVs"};
    CHECK(rejects("Material.SurfaceToon", toon));
    const StringView unlit[] = {"EmissiveColor", "Normal"};
    CHECK(rejects("Material.SurfaceUnlit", unlit));
}

// 영역 전용 표면 노드와 표면 연산도 입력을 끝까지 읽는다.
TEST(MaterialOutputPins_DomainNodeAndOperatorErrorsAreAllReported) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const auto rejects = [&env](StringView type, const MaterialTraitsDesc& traits,
                                Span<const StringView> pins) noexcept {
        GraphFixture fixture(env);
        const Guid boolean = AddBoolean(fixture);
        const Guid node = fixture.Add(type);
        for (StringView pin : pins) {
            fixture.Connect(boolean, "Result", node, pin);
        }

        fixture.Connect(node, "Result", OutputNodeId, "Surface");
        MaterialTranslation out(env.allocator);
        return fixture.ready && Translate(fixture, traits, out).IsOk() && !out.succeeded &&
               MismatchesAt(env, out, node, pins);
    };

    MaterialTraitsDesc overlay = Traits();
    overlay.domain = MaterialDomain::UserInterface;
    overlay.blendMode = BlendMode::Additive;
    const StringView colorOpacity[] = {"Color", "Opacity"};
    CHECK(rejects("Material.SurfaceUserInterface", overlay, colorOpacity));
    MaterialTraitsDesc post = Traits();
    post.domain = MaterialDomain::PostProcess;
    CHECK(rejects("Material.SurfacePostProcess", post, colorOpacity));
    MaterialTraitsDesc volume = Traits();
    volume.domain = MaterialDomain::Volume;
    volume.blendMode = BlendMode::Additive;
    const StringView fog[] = {"Albedo", "Extinction", "EmissiveColor", "AmbientOcclusion"};
    CHECK(rejects("Material.SurfaceVolumetricFogCloud", volume, fog));

    // 자식 표면의 오류는 자식 노드에, 매개변수의 오류는 연산 노드에 난다.
    struct Operator {
        StringView type;
        StringView children[2];
        StringView operand;
        MaterialDomain domain;
        BlendMode blendMode;
    };
    const Operator operators[] = {{"Material.SurfaceHorizontalMix",
                                   {"Background", "Foreground"},
                                   "Mix",
                                   MaterialDomain::Surface,
                                   BlendMode::Opaque},
                                  {"Material.SurfaceVerticalLayer",
                                   {"Top", "Base"},
                                   "Thickness",
                                   MaterialDomain::Surface,
                                   BlendMode::Opaque},
                                  {"Material.SurfaceWeight",
                                   {"A", StringView()},
                                   "Weight",
                                   MaterialDomain::Surface,
                                   BlendMode::Opaque},
                                  {"Material.SurfaceSelect",
                                   {"A", "B"},
                                   "SelectValue",
                                   MaterialDomain::Surface,
                                   BlendMode::Opaque},
                                  {"Material.SurfaceToDecal",
                                   {"DecalMaterial", StringView()},
                                   "Coverage",
                                   MaterialDomain::DeferredDecal,
                                   BlendMode::Translucent}};
    for (const Operator& item : operators) {
        GraphFixture fixture(env);
        const Guid boolean = AddBoolean(fixture);
        const Guid node = fixture.Add(item.type);
        Guid slabs[2] = {};
        usize expected = 1;
        for (usize index = 0; index < 2; ++index) {
            if (item.children[index].IsEmpty()) {
                continue;
            }

            slabs[index] = fixture.Add("Material.SurfaceSlab");
            fixture.Connect(boolean, "Result", slabs[index], "EmissiveColor");
            fixture.Connect(slabs[index], "Result", node, item.children[index]);
            ++expected;
        }

        fixture.Connect(boolean, "Result", node, item.operand);
        fixture.Connect(node, "Result", OutputNodeId, "Surface");
        REQUIRE(fixture.ready);
        MaterialTraitsDesc traits = Traits();
        traits.domain = item.domain;
        traits.blendMode = item.blendMode;
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, traits, out));
        CHECK(!out.succeeded);
        CHECK(CountErrors(out) == expected);
        CHECK(HasErrorAt(out, MaterialDiagnosticCode::TypeMismatch, node));
        for (usize index = 0; index < 2; ++index) {
            CHECK((item.children[index].IsEmpty() ||
                   HasErrorAt(out, MaterialDiagnosticCode::TypeMismatch, slabs[index])));
        }
    }
}

// 연산은 입력 하나가 실패해도 나머지 입력이 내는 오류를 잃지 않는다: 선행 없는 표면의 늦은 진단,
// 표면이 아닌 입력, 받지 않는 종류의 자식.
TEST(MaterialOutputPins_OperatorKeepsOtherInputErrors) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    // specular profile이 선행이라 결과에 닿으면 PrerequisiteMissing인 slab이다.
    const auto addPending = [&env](GraphFixture& fixture) noexcept {
        SurfaceSlabProperties properties;
        properties.specularProfile.assetId = AssetId{Guid{7, 7}};
        return fixture.Add("Material.SurfaceSlab", env.Save(properties));
    };
    const auto addBroken = [](GraphFixture& fixture, Guid boolean) noexcept {
        const Guid slab = fixture.Add("Material.SurfaceSlab");
        fixture.Connect(boolean, "Result", slab, "EmissiveColor");
        return slab;
    };

    GraphFixture mix(env);
    const Guid pending = addPending(mix);
    const Guid broken = addBroken(mix, AddBoolean(mix));
    const Guid mixed = mix.Add("Material.SurfaceHorizontalMix");
    mix.Connect(pending, "Result", mixed, "Background");
    mix.Connect(broken, "Result", mixed, "Foreground");
    mix.Connect(mixed, "Result", OutputNodeId, "Surface");
    REQUIRE(mix.ready);
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(mix, Traits(), out));
    CHECK(CountErrors(out) == 2);
    CHECK(HasErrorAt(out, MaterialDiagnosticCode::PrerequisiteMissing, pending));
    CHECK(HasErrorAt(out, MaterialDiagnosticCode::TypeMismatch, broken));

    MaterialTraitsDesc decalTraits = Traits();
    decalTraits.domain = MaterialDomain::DeferredDecal;
    decalTraits.blendMode = BlendMode::Translucent;
    GraphFixture decal(env);
    const Guid decalPending = addPending(decal);
    const Guid toDecal = decal.Add("Material.SurfaceToDecal");
    decal.Connect(decalPending, "Result", toDecal, "DecalMaterial");
    decal.Connect(AddBoolean(decal), "Result", toDecal, "Coverage");
    decal.Connect(toDecal, "Result", OutputNodeId, "Surface");
    REQUIRE(decal.ready);
    MaterialTranslation decalOut(env.allocator);
    REQUIRE(Translate(decal, decalTraits, decalOut));
    CHECK(CountErrors(decalOut) == 2);
    CHECK(HasErrorAt(decalOut, MaterialDiagnosticCode::PrerequisiteMissing, decalPending));
    CHECK(HasErrorAt(decalOut, MaterialDiagnosticCode::TypeMismatch, toDecal));

    // 첫 자식이 실패해도 둘째 자식이 표면이 아니라는 오류가 난다.
    GraphFixture values(env);
    const Guid boolean = AddBoolean(values);
    const Guid first = addBroken(values, boolean);
    const Guid layer = values.Add("Material.SurfaceVerticalLayer");
    values.Connect(first, "Result", layer, "Top");
    values.Connect(boolean, "Result", layer, "Base");
    values.Connect(layer, "Result", OutputNodeId, "Surface");
    REQUIRE(values.ready);
    MaterialTranslation valueOut(env.allocator);
    REQUIRE(Translate(values, Traits(), valueOut));
    CHECK(CountErrors(valueOut) == 2);
    CHECK(HasErrorAt(valueOut, MaterialDiagnosticCode::TypeMismatch, first));
    CHECK(HasErrorAt(valueOut, MaterialDiagnosticCode::TypeMismatch, layer));

    // 매개변수가 실패해도 받지 않는 종류의 자식을 진단한다.
    GraphFixture nested(env);
    const Guid inner = nested.Add("Material.SurfaceToDecal");
    nested.Connect(nested.Add("Material.SurfaceSlab"), "Result", inner, "DecalMaterial");
    const Guid outer = nested.Add("Material.SurfaceHorizontalMix");
    nested.Connect(inner, "Result", outer, "Background");
    nested.Connect(nested.Add("Material.SurfaceSlab"), "Result", outer, "Foreground");
    nested.Connect(AddBoolean(nested), "Result", outer, "Mix");
    nested.Connect(outer, "Result", OutputNodeId, "Surface");
    REQUIRE(nested.ready);
    MaterialTranslation nestedOut(env.allocator);
    REQUIRE(Translate(nested, decalTraits, nestedOut));
    CHECK(CountErrors(nestedOut) == 2);
    CHECK(HasErrorAt(nestedOut, MaterialDiagnosticCode::TypeMismatch, outer));
    CHECK(HasErrorAt(nestedOut, MaterialDiagnosticCode::UnsupportedCapability, outer));
}

} // namespace material_output_pin_translation_tests_file
