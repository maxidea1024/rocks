#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/Nodes/Surface/SurfaceEyeProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceEyeProperties.h>
#include <MaterialSchema/Nodes/Surface/SurfaceSlabProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceSlabProperties.h>
#include <MaterialSchema/Nodes/Surface/SurfaceSelectProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceSelectProperties.h>

#include "MaterialGraphFixture.h"

// MS2d2a 시험이다(Docs/Design/MaterialSystem 6.11절 MS2d2): Slab 기본값과 내보내기 식, 값으로
// 정하는 표지(상수면 shading model 하나, 값이면 합집합), Wrap SSS 계산 공간, 기능 충돌 경고, F90
// 굽기, glint 굽기, SimpleClearCoat·Hair·Eye·SingleLayerWater 칸, 반투명 coverage, profile
// 둘을 본다.
using namespace rocks;
using namespace rocks::material;
namespace material_surface_bsdf_tests_file {

using namespace material_graph_fixture;

namespace {

uint32 ModelBit(rocks::ShadingModel model) noexcept {
    return 1u << static_cast<uint32>(model);
}

const IrResult* FindEntry(const MaterialTranslation& out, IrEntry entry, StringView slot) noexcept {
    for (const IrResult& result : out.module.Results()) {
        if (result.entry == entry && result.slot == slot) {
            return &result;
        }
    }

    return nullptr;
}

bool HasMessage(const MaterialTranslation& out, StringView message) noexcept {
    for (const nodegraph::GraphDiagnostic& diagnostic : out.diagnostics.items) {
        if (diagnostic.message.View() == message) {
            return true;
        }
    }

    return false;
}

uint64 ContextIndex(StringView name) noexcept {
    const Span<const MaterialContextValue> table = MaterialContextValues();
    for (usize index = 0; index < table.Size(); ++index) {
        if (table[index].name == name) {
            return index;
        }
    }

    return table.Size();
}

// 결과가 float 상수면 첫 성분을, 아니면 −1을 돌려준다.
float ConstantResult(const MaterialTranslation& out, StringView slot) noexcept {
    const IrResult* result = FindEntry(out, IrEntry::Surface, slot);
    if (result == nullptr || ValueOf(out, result->value).op != IrOp::Constant) {
        return -1.0f;
    }

    return FloatOf(ValueOf(out, result->value), 0);
}

bool Near(float value, float expected) noexcept {
    const float difference = value - expected;
    return difference < 1e-5f && difference > -1e-5f;
}

Guid AddSlab(GraphFixture& fixture, SubsurfaceType type = SubsurfaceType::Diffusion) noexcept {
    SurfaceSlabProperties properties;
    properties.subSurfaceType = type;
    return fixture.Add("Material.SurfaceSlab", fixture.env.Save(properties));
}

} // namespace

// 기본 slab은 DefaultLit 하나이고, 내보낸 칸은 UE 식의 상수다(DiffuseAlbedo 0.18, F0 0.04 → 금속
// 0·specular 0.5 — 기본값 칸은 쓰지 않는다).
TEST(MaterialSurfaceBsdf_SlabDefaults) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid slab = AddSlab(fixture);
    fixture.Connect(slab, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out));
    REQUIRE(out.succeeded);
    CHECK(out.shadingModels == ModelBit(rocks::ShadingModel::DefaultLit));
    CHECK(Near(ConstantResult(out, "BaseColor"), 0.18f));
    CHECK(FindEntry(out, IrEntry::Surface, "Metallic") == nullptr);
    CHECK(FindEntry(out, IrEntry::Surface, "Specular") == nullptr);
    CHECK(FindEntry(out, IrEntry::Surface, "CustomData0") == nullptr);
    CHECK(FindEntry(out, IrEntry::Surface, "SubsurfaceColor") == nullptr);
    const IrResult* model = FindEntry(out, IrEntry::Surface, "ShadingModel");
    REQUIRE(model != nullptr);
    CHECK(ValueOf(out, model->value).op == IrOp::Constant);
    CHECK(ValueOf(out, model->value).immediate[0] ==
          static_cast<uint64>(rocks::ShadingModel::DefaultLit));
}

// 금속 F0: metal = saturate((max3(F0) − 0.08)/0.32), baseColor = lerp(DA, F0, metal).
TEST(MaterialSurfaceBsdf_SlabMetalExport) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid slab = AddSlab(fixture);
    fixture.Connect(AddConstant(fixture, 0.24f), "Result", slab, "F0");
    fixture.Connect(slab, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out));
    REQUIRE(out.succeeded);
    CHECK(Near(ConstantResult(out, "Metallic"), 0.5f));
    CHECK(Near(ConstantResult(out, "Specular"), 1.0f));
    // baseColor = lerp(0.18, 0.24, 0.5)다(상수 lerp는 접는다).
    CHECK(Near(ConstantResult(out, "BaseColor"), 0.18f + (0.24f - 0.18f) * 0.5f));
}

// 상수 fuzz는 Cloth 하나(customData0 = FuzzAmount, subsurfaceColor = FuzzColor), 값 fuzz는 픽셀마다
// 골라 DefaultLit·Cloth 합집합이다.
TEST(MaterialSurfaceBsdf_FuzzFlag) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid slab = AddSlab(fixture);
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", slab, "FuzzAmount");
    fixture.Connect(AddConstant(fixture, 0.25f), "Result", slab, "FuzzColor");
    fixture.Connect(slab, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out));
    REQUIRE(out.succeeded);
    CHECK(out.shadingModels == ModelBit(rocks::ShadingModel::Cloth));
    CHECK(Near(ConstantResult(out, "CustomData0"), 0.5f));
    CHECK(Near(ConstantResult(out, "SubsurfaceColor"), 0.25f));

    GraphFixture varying(env);
    const Guid dynamic = AddSlab(varying);
    varying.Connect(AddVarying(varying, 0.5f), "Result", dynamic, "FuzzAmount");
    varying.Connect(dynamic, "Result", OutputNodeId, "Surface");
    MaterialTranslation mixed(env.allocator);
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(Translate(varying, Traits(), mixed));
    REQUIRE(mixed.succeeded);
    CHECK(mixed.shadingModels ==
          (ModelBit(rocks::ShadingModel::DefaultLit) | ModelBit(rocks::ShadingModel::Cloth)));
    REQUIRE(
        WriteMaterialSource(env.allocator, mixed.module, Traits(), TestAssetId, MainGraphId, source)
            .IsOk());
    REQUIRE(source.succeeded);
    const StringView text = source.text.View();
    bool single = false;
    const StringView define = "MATERIAL_SINGLE_SHADING_MODEL";
    for (usize at = 0; at + define.ByteCount() <= text.ByteCount(); ++at) {
        single = single || StringView(text.Data() + at, define.ByteCount()) == define;
    }

    CHECK(!single);
}

// Wrap SSS: MFP를 계산 공간(× 100/0.01)으로 바꿔 subsurfaceColor = exp(−1/(MFP·0.01)), opacity =
// 1 − PhaseAnisotropy, shading model Subsurface다. subSurfaceType None이면 SSS가 없다.
TEST(MaterialSurfaceBsdf_WrapSubsurface) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid slab = AddSlab(fixture, SubsurfaceType::Wrap);
    fixture.Connect(AddConstant(fixture, 0.01f), "Result", slab, "SSSMFP");
    fixture.Connect(AddConstant(fixture, 0.25f), "Result", slab, "SSSPhaseAnisotropy");
    fixture.Connect(slab, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out));
    REQUIRE(out.succeeded);
    CHECK(out.shadingModels == ModelBit(rocks::ShadingModel::Subsurface));
    // MFP 0.01 cm → 계산 공간 100 cm → exp(−1/1)(exp는 상수로 접지 않는다).
    const IrResult* color = FindEntry(out, IrEntry::Surface, "SubsurfaceColor");
    REQUIRE(color != nullptr);
    const IrValue& transmitted = ValueOf(out, ValueOf(out, color->value).operands[0]);
    CHECK(transmitted.op == IrOp::Exponential);
    CHECK(Near(FloatOf(ValueOf(out, transmitted.operands[0]), 0), -1.0f));
    CHECK(Near(ConstantResult(out, "SurfaceOpacity"), 0.75f));

    GraphFixture foliage(env);
    const Guid twoSided = AddSlab(foliage, SubsurfaceType::TwoSidedWrap);
    foliage.Connect(AddConstant(foliage, 0.01f), "Result", twoSided, "SSSMFP");
    foliage.Connect(twoSided, "Result", OutputNodeId, "Surface");
    MaterialTranslation foliageOut(env.allocator);
    REQUIRE(Translate(foliage, Traits(), foliageOut));
    CHECK(foliageOut.shadingModels == ModelBit(rocks::ShadingModel::TwoSidedFoliage));

    GraphFixture none(env);
    const Guid plain = AddSlab(none, SubsurfaceType::None);
    none.Connect(AddConstant(none, 0.01f), "Result", plain, "SSSMFP");
    none.Connect(plain, "Result", OutputNodeId, "Surface");
    MaterialTranslation noneOut(env.allocator);
    REQUIRE(Translate(none, Traits(), noneOut));
    CHECK(noneOut.shadingModels == ModelBit(rocks::ShadingModel::DefaultLit));

    // Diffusion(MFP만)은 UE Blendable처럼 DefaultLit다.
    GraphFixture diffusion(env);
    const Guid diffused = AddSlab(diffusion);
    diffusion.Connect(AddConstant(diffusion, 0.01f), "Result", diffused, "SSSMFP");
    diffusion.Connect(diffused, "Result", OutputNodeId, "Surface");
    MaterialTranslation diffusionOut(env.allocator);
    REQUIRE(Translate(diffusion, Traits(), diffusionOut));
    CHECK(diffusionOut.shadingModels == ModelBit(rocks::ShadingModel::DefaultLit));
}

// 상수 참 조건 둘(Wrap과 fuzz)은 우선순위(Subsurface)로 고르고 경고한다(10.3절).
TEST(MaterialSurfaceBsdf_FeatureConflictWarning) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid slab = AddSlab(fixture, SubsurfaceType::Wrap);
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", slab, "SSSMFP");
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", slab, "FuzzAmount");
    fixture.Connect(slab, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out));
    REQUIRE(out.succeeded);
    CHECK(out.shadingModels == ModelBit(rocks::ShadingModel::Subsurface));
    CHECK(CountDiagnostics(out, MaterialDiagnosticCode::UnsupportedCapability,
                           nodegraph::GraphDiagnosticSeverity::Warning) == 1);
    CHECK(HasMessage(out, "Surface combines features of several shading models; lower-priority "
                          "features are ignored"));
}

// 연결된 F90(< 1)은 정점 노멀·CameraVector의 NoV로 F0에 굽는다(baseColor가 시야에 따라 바뀐다).
TEST(MaterialSurfaceBsdf_F90Bake) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid slab = AddSlab(fixture);
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", slab, "F90");
    fixture.Connect(AddConstant(fixture, 0.6f), "Result", slab, "F0");
    fixture.Connect(AddConstant(fixture, 0.1f), "Result", slab, "Roughness");
    fixture.Connect(slab, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out));
    REQUIRE(out.succeeded);
    const IrResult* base = FindEntry(out, IrEntry::Surface, "BaseColor");
    REQUIRE(base != nullptr);
    CHECK(ValueOf(out, base->value).op != IrOp::Constant);
    bool camera = false;
    for (const IrValue& value : out.module.Values()) {
        camera = camera ||
                 (value.op == IrOp::Extern && value.immediate[0] == ContextIndex("CameraVector"));
    }

    CHECK(camera);
    CHECK(out.shadingModels == ModelBit(rocks::ShadingModel::DefaultLit));
}

// 표면 하나로 내보내면 글린트를 F0에 saturate(GlintValue)로 굽는다(UE 미지원 경로와 같다).
TEST(MaterialSurfaceBsdf_GlintBake) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid slab = AddSlab(fixture);
    fixture.Connect(AddConstant(fixture, 0.24f), "Result", slab, "F0");
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", slab, "GlintValue");
    fixture.Connect(slab, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out));
    REQUIRE(out.succeeded);
    // F0 0.12 → metal 0.125, specular 1.
    CHECK(Near(ConstantResult(out, "Metallic"), 0.125f));
}

// SimpleClearCoat: ClearCoat 하나, customData0 = coverage, customData1 = clear coat 거칠기,
// 거칠기는 굽지 않는다.
TEST(MaterialSurfaceBsdf_SimpleClearCoat) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid coat = fixture.Add("Material.SurfaceSimpleClearCoat");
    fixture.Connect(AddConstant(fixture, 0.6f), "Result", coat, "ClearCoatCoverage");
    fixture.Connect(AddConstant(fixture, 0.3f), "Result", coat, "ClearCoatRoughness");
    fixture.Connect(AddConstant(fixture, 0.7f), "Result", coat, "Roughness");
    fixture.Connect(coat, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out));
    REQUIRE(out.succeeded);
    CHECK(out.shadingModels == ModelBit(rocks::ShadingModel::ClearCoat));
    CHECK(Near(ConstantResult(out, "CustomData0"), 0.6f));
    CHECK(Near(ConstantResult(out, "CustomData1"), 0.3f));
    CHECK(Near(ConstantResult(out, "Roughness"), 0.7f));
}

// slab의 non-simple haze(SecondRoughness)는 거칠기에 굽는다(lerp(R, R2, W)).
TEST(MaterialSurfaceBsdf_HazeBake) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid slab = AddSlab(fixture);
    fixture.Connect(AddConstant(fixture, 0.2f), "Result", slab, "Roughness");
    fixture.Connect(AddConstant(fixture, 0.6f), "Result", slab, "SecondRoughness");
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", slab, "SecondRoughnessWeight");
    fixture.Connect(slab, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out));
    REQUIRE(out.succeeded);
    CHECK(out.shadingModels == ModelBit(rocks::ShadingModel::DefaultLit));
    CHECK(Near(ConstantResult(out, "Roughness"), 0.4f));
}

// Hair·Eye·SingleLayerWater 칸이다.
TEST(MaterialSurfaceBsdf_DedicatedBsdfs) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture hair(env);
    const Guid hairNode = hair.Add("Material.SurfaceHair");
    hair.Connect(AddConstant(hair, 0.3f), "Result", hairNode, "Scatter");
    hair.Connect(AddConstant(hair, 0.4f), "Result", hairNode, "Backlit");
    hair.Connect(hairNode, "Result", OutputNodeId, "Surface");
    MaterialTranslation hairOut(env.allocator);
    REQUIRE(Translate(hair, Traits(), hairOut));
    REQUIRE(hairOut.succeeded);
    CHECK(hairOut.shadingModels == ModelBit(rocks::ShadingModel::Hair));
    CHECK(Near(ConstantResult(hairOut, "Metallic"), 0.3f));
    CHECK(Near(ConstantResult(hairOut, "CustomData0"), 0.4f));
    const IrResult* hairNormal = FindEntry(hairOut, IrEntry::Normal, "Normal");
    REQUIRE(hairNormal != nullptr);
    CHECK(ValueOf(hairOut, hairNormal->value).immediate[0] == ContextIndex("VertexTangent"));

    GraphFixture eye(env);
    SurfaceEyeProperties eyeProperties;
    const Guid eyeNode = eye.Add("Material.SurfaceEye", env.Save(eyeProperties));
    eye.Connect(AddConstant(eye, 0.8f), "Result", eyeNode, "IrisMask");
    eye.Connect(eyeNode, "Result", OutputNodeId, "Surface");
    MaterialTranslation eyeOut(env.allocator);
    REQUIRE(Translate(eye, Traits(), eyeOut));
    REQUIRE(eyeOut.succeeded);
    CHECK(eyeOut.shadingModels == ModelBit(rocks::ShadingModel::Eye));
    CHECK(Near(ConstantResult(eyeOut, "Specular"), 0.35f));
    CHECK(Near(ConstantResult(eyeOut, "CustomData0"), 0.8f));

    GraphFixture water(env);
    const Guid waterNode = water.Add("Material.SurfaceSingleLayerWater");
    water.Connect(AddConstant(water, 0.9f), "Result", waterNode, "Metallic");
    water.Connect(AddConstant(water, 0.3f), "Result", waterNode, "TopMaterialOpacity");
    water.Connect(waterNode, "Result", OutputNodeId, "Surface");
    MaterialTranslation waterOut(env.allocator);
    REQUIRE(Translate(water, Traits(), waterOut));
    REQUIRE(waterOut.succeeded);
    CHECK(waterOut.shadingModels == ModelBit(rocks::ShadingModel::SingleLayerWater));
    CHECK(Near(ConstantResult(waterOut, "Metallic"), 0.0f));
    CHECK(Near(ConstantResult(waterOut, "SurfaceOpacity"), 0.3f));
}

// 반투명 slab은 coverage(1)가 Opacity 진입점이다.
TEST(MaterialSurfaceBsdf_TranslucentCoverage) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid slab = AddSlab(fixture);
    fixture.Connect(slab, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(BlendMode::Translucent), out));
    REQUIRE(out.succeeded);
    const IrResult* opacity = FindEntry(out, IrEntry::Opacity, "Opacity");
    REQUIRE(opacity != nullptr);
    CHECK(Near(FloatOf(ValueOf(out, opacity->value), 0), 1.0f));
}

// UXR17(06-IR Surface "opacity" — UE IsPropertyActive_Internal Substrate 분기 Material.cpp:7798·
// 7830): 표면 트리에서 Opacity 출력 핀은 AlphaComposite에서만 읽는다. Translucent에서는 연결해도
// 비활성(InactiveOutput 경고)이고 Opacity 진입점은 coverage(1)다. AlphaComposite면 핀 값이다.
TEST(MaterialSurfaceBsdf_OpacityPinAlphaCompositeOnly) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid slab = AddSlab(fixture);
    fixture.Connect(slab, "Result", OutputNodeId, "Surface");
    fixture.Connect(AddConstant(fixture, 0.25f), "Result", OutputNodeId, "Opacity");
    MaterialTranslation translucent(env.allocator);
    REQUIRE(Translate(fixture, Traits(BlendMode::Translucent), translucent));
    REQUIRE(translucent.succeeded);
    CHECK(CountDiagnostics(translucent, MaterialDiagnosticCode::InactiveOutput,
                           nodegraph::GraphDiagnosticSeverity::Warning) == 1);
    const IrResult* coverage = FindEntry(translucent, IrEntry::Opacity, "Opacity");
    REQUIRE(coverage != nullptr);
    CHECK(Near(FloatOf(ValueOf(translucent, coverage->value), 0), 1.0f));

    MaterialTranslation composite(env.allocator);
    REQUIRE(Translate(fixture, Traits(BlendMode::AlphaComposite), composite));
    REQUIRE(composite.succeeded);
    const IrResult* pinned = FindEntry(composite, IrEntry::Opacity, "Opacity");
    REQUIRE(pinned != nullptr);
    CHECK(Near(FloatOf(ValueOf(composite, pinned->value), 0), 0.25f));
}

// thinSurface 속성의 바닥 slab에 MFP가 있으면 ThinTranslucent다.
TEST(MaterialSurfaceBsdf_ThinSurface) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid slab = AddSlab(fixture, SubsurfaceType::SimpleVolume);
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", slab, "SSSMFP");
    fixture.Connect(slab, "Result", OutputNodeId, "Surface");
    MaterialTraitsDesc traits = Traits(BlendMode::Translucent);
    traits.thinSurface = true;
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, traits, out));
    REQUIRE(out.succeeded);
    CHECK(out.shadingModels == ModelBit(rocks::ShadingModel::ThinTranslucent));
}

// Surface SubsurfaceProfile 결과가 profile asset id의 IR SubsurfaceProfile 값(Float 스칼라,
// Uniform)인가.
bool IsProfileResult(const MaterialTranslation& out, Guid profile) noexcept {
    const IrResult* result = FindEntry(out, IrEntry::Surface, "SubsurfaceProfile");
    if (result == nullptr) {
        return false;
    }

    const IrValue& value = ValueOf(out, result->value);
    return value.op == IrOp::SubsurfaceProfile && value.type == IrFloat(1) &&
           value.frequency == IrFrequency::Uniform && value.immediate[0] == profile.high &&
           value.immediate[1] == profile.low;
}

// subsurface profile(Renderer 32.6.5절): 꽂힌 slab profile은 SubsurfaceProfile 모델과 그 profile
// 값이고, 빈 slab profile은 Profile이 되지 않는다(UE bSSSProfilePlugged). Eye는 노드 profile,
// 비었으면 머티리얼 기본(null asset id)이다. specular profile은 F0에 굽는다.
TEST(MaterialSurfaceBsdf_SubsurfaceProfiles) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const Guid profile{0x50524f46ull, 2};
    GraphFixture subsurface(env);
    SurfaceSlabProperties withSubsurface;
    withSubsurface.subsurfaceProfile.assetId = AssetId{profile};
    const Guid first = subsurface.Add("Material.SurfaceSlab", env.Save(withSubsurface));
    subsurface.Connect(first, "Result", OutputNodeId, "Surface");
    MaterialTranslation firstOut(env.allocator);
    REQUIRE(Translate(subsurface, Traits(), firstOut));
    REQUIRE(firstOut.succeeded);
    CHECK(firstOut.shadingModels == ModelBit(rocks::ShadingModel::SubsurfaceProfile));
    CHECK(IsProfileResult(firstOut, profile));

    GraphFixture plain(env);
    const Guid plainSlab = AddSlab(plain);
    plain.Connect(plainSlab, "Result", OutputNodeId, "Surface");
    MaterialTranslation plainOut(env.allocator);
    REQUIRE(Translate(plain, Traits(), plainOut));
    REQUIRE(plainOut.succeeded);
    CHECK(plainOut.shadingModels == ModelBit(rocks::ShadingModel::DefaultLit));
    CHECK(FindEntry(plainOut, IrEntry::Surface, "SubsurfaceProfile") == nullptr);

    GraphFixture specular(env);
    SurfaceSlabProperties withSpecular;
    withSpecular.specularProfile.assetId = AssetId{profile};
    const Guid second = specular.Add("Material.SurfaceSlab", env.Save(withSpecular));
    specular.Connect(second, "Result", OutputNodeId, "Surface");
    MaterialTranslation secondOut(env.allocator);
    REQUIRE(Translate(specular, Traits(), secondOut));
    REQUIRE(secondOut.succeeded);
    // 표면 하나로 내보내면 profile 색을 읽어 F0에 굽는다(LayeredSurface 12.3절).
    bool baked = false;
    for (const IrValue& value : secondOut.module.Values()) {
        baked = baked || (value.op == IrOp::Extern &&
                          value.immediate[0] == ContextIndex("SpecularProfileReflectance"));
    }

    CHECK(baked);
    CHECK(secondOut.shadingModels == ModelBit(rocks::ShadingModel::DefaultLit));
    CHECK(FindEntry(secondOut, IrEntry::Surface, "SubsurfaceProfile") == nullptr);

    GraphFixture eye(env);
    SurfaceEyeProperties withEye;
    withEye.subsurfaceProfile.assetId = AssetId{profile};
    const Guid third = eye.Add("Material.SurfaceEye", env.Save(withEye));
    eye.Connect(third, "Result", OutputNodeId, "Surface");
    MaterialTranslation thirdOut(env.allocator);
    REQUIRE(Translate(eye, Traits(), thirdOut));
    REQUIRE(thirdOut.succeeded);
    CHECK(thirdOut.shadingModels == ModelBit(rocks::ShadingModel::Eye));
    CHECK(IsProfileResult(thirdOut, profile));

    GraphFixture defaultEye(env);
    const Guid fourth = defaultEye.Add("Material.SurfaceEye");
    defaultEye.Connect(fourth, "Result", OutputNodeId, "Surface");
    MaterialTranslation fourthOut(env.allocator);
    REQUIRE(Translate(defaultEye, Traits(), fourthOut));
    REQUIRE(fourthOut.succeeded);
    CHECK(IsProfileResult(fourthOut, Guid{}));
}

// 두 Profile slab의 수평 병합은 saturate(Mix) > 0.5인 쪽 profile, 하나만 Profile이면 그쪽이다(UE
// S:2938–2952). Mix가 상수라 접혀 한 profile 값이 남는다.
TEST(MaterialSurfaceBsdf_HorizontalProfileChoice) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const Guid background{0x50524f46ull, 3};
    const Guid foreground{0x50524f46ull, 4};
    const float mixes[] = {0.75f, 0.25f};
    const Guid expected[] = {foreground, background};
    for (usize index = 0; index < 2; ++index) {
        GraphFixture fixture(env);
        SurfaceSlabProperties backProperties;
        backProperties.subsurfaceProfile.assetId = AssetId{background};
        SurfaceSlabProperties frontProperties;
        frontProperties.subsurfaceProfile.assetId = AssetId{foreground};
        const Guid back = fixture.Add("Material.SurfaceSlab", env.Save(backProperties));
        const Guid front = fixture.Add("Material.SurfaceSlab", env.Save(frontProperties));
        const Guid mix = fixture.Add("Material.SurfaceHorizontalMix");
        fixture.Connect(back, "Result", mix, "Background");
        fixture.Connect(front, "Result", mix, "Foreground");
        fixture.Connect(AddConstant(fixture, mixes[index]), "Result", mix, "Mix");
        fixture.Connect(mix, "Result", OutputNodeId, "Surface");
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, Traits(), out));
        REQUIRE(out.succeeded);
        CHECK(IsProfileResult(out, expected[index]));
    }

    // 한쪽만 Profile이면 Mix와 관계없이 그쪽이다.
    GraphFixture single(env);
    SurfaceSlabProperties backProperties;
    backProperties.subsurfaceProfile.assetId = AssetId{background};
    const Guid back = single.Add("Material.SurfaceSlab", env.Save(backProperties));
    const Guid front = AddSlab(single);
    const Guid mix = single.Add("Material.SurfaceHorizontalMix");
    single.Connect(back, "Result", mix, "Background");
    single.Connect(front, "Result", mix, "Foreground");
    single.Connect(AddConstant(single, 0.9f), "Result", mix, "Mix");
    single.Connect(mix, "Result", OutputNodeId, "Surface");
    MaterialTranslation singleOut(env.allocator);
    REQUIRE(Translate(single, Traits(), singleOut));
    REQUIRE(singleOut.succeeded);
    CHECK(IsProfileResult(singleOut, background));
}

// profile asset id를 단 Diffusion slab이다.
Guid AddProfileSlab(GraphFixture& fixture, Guid profile) noexcept {
    SurfaceSlabProperties properties;
    properties.subsurfaceProfile.assetId = AssetId{profile};
    return fixture.Add("Material.SurfaceSlab", fixture.env.Save(properties));
}

// slab을 Weight 노드로 감싸 coverage를 weight로 낮춘다.
Guid Weighted(GraphFixture& fixture, Guid slab, float weight) noexcept {
    const Guid node = fixture.Add("Material.SurfaceWeight");
    fixture.Connect(slab, "Result", node, "A");
    fixture.Connect(AddConstant(fixture, weight), "Result", node, "Weight");
    return node;
}

// 수평 병합의 profile 선택은 coverage를 섞은 무게가 아니라 saturate(Mix)다(UE
// ForegroundLightingMixFactor, S:2886–2887·2944–2952). 앞 coverage 0.1·Mix 0.51이면 무게는 0.1
// 근처지만 앞, 뒤 coverage 0.1·Mix 0.49면 무게는 0.9 근처지만 뒤다.
TEST(MaterialSurfaceBsdf_HorizontalProfileSafeMix) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const Guid background{0x50524f46ull, 5};
    const Guid foreground{0x50524f46ull, 6};
    struct Case {
        float mix;
        float backgroundWeight;
        float foregroundWeight;
        Guid expected;
    };

    const Case cases[] = {
        {0.51f, 1.0f, 0.1f, foreground},
        {0.49f, 0.1f, 1.0f, background},
    };
    for (const Case& item : cases) {
        GraphFixture fixture(env);
        const Guid back =
            Weighted(fixture, AddProfileSlab(fixture, background), item.backgroundWeight);
        const Guid front =
            Weighted(fixture, AddProfileSlab(fixture, foreground), item.foregroundWeight);
        const Guid mix = fixture.Add("Material.SurfaceHorizontalMix");
        fixture.Connect(back, "Result", mix, "Background");
        fixture.Connect(front, "Result", mix, "Foreground");
        fixture.Connect(AddConstant(fixture, item.mix), "Result", mix, "Mix");
        fixture.Connect(mix, "Result", OutputNodeId, "Surface");
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, Traits(), out));
        REQUIRE(out.succeeded);
        CHECK(IsProfileResult(out, item.expected));
    }
}

// Add는 A가 Profile이면 A, 아니면 B의 profile이다(UE S:3081–3087). Vertical은 SSS를 낮춰 profile을
// 끄므로 결과는 SubsurfaceProfile 모델이 아니고 profile 칸도 없다. Select는 slab 칸 전체를 고르므로
// profile도 고른 쪽을 따른다(SelectValue > 0.5면 B).
TEST(MaterialSurfaceBsdf_ProfileOperators) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const Guid first{0x50524f46ull, 7};
    const Guid second{0x50524f46ull, 8};

    GraphFixture both(env);
    const Guid bothAdd = both.Add("Material.SurfaceAdd");
    both.Connect(AddProfileSlab(both, first), "Result", bothAdd, "A");
    both.Connect(AddProfileSlab(both, second), "Result", bothAdd, "B");
    both.Connect(bothAdd, "Result", OutputNodeId, "Surface");
    MaterialTranslation bothOut(env.allocator);
    REQUIRE(Translate(both, Traits(), bothOut));
    REQUIRE(bothOut.succeeded);
    CHECK(bothOut.shadingModels == ModelBit(rocks::ShadingModel::SubsurfaceProfile));
    CHECK(IsProfileResult(bothOut, first));

    GraphFixture onlyB(env);
    const Guid onlyBAdd = onlyB.Add("Material.SurfaceAdd");
    onlyB.Connect(AddSlab(onlyB), "Result", onlyBAdd, "A");
    onlyB.Connect(AddProfileSlab(onlyB, second), "Result", onlyBAdd, "B");
    onlyB.Connect(onlyBAdd, "Result", OutputNodeId, "Surface");
    MaterialTranslation onlyBOut(env.allocator);
    REQUIRE(Translate(onlyB, Traits(), onlyBOut));
    REQUIRE(onlyBOut.succeeded);
    CHECK(IsProfileResult(onlyBOut, second));

    GraphFixture vertical(env);
    const Guid layer = vertical.Add("Material.SurfaceVerticalLayer");
    vertical.Connect(AddProfileSlab(vertical, first), "Result", layer, "Top");
    vertical.Connect(AddProfileSlab(vertical, second), "Result", layer, "Base");
    vertical.Connect(layer, "Result", OutputNodeId, "Surface");
    MaterialTranslation verticalOut(env.allocator);
    REQUIRE(Translate(vertical, Traits(), verticalOut));
    REQUIRE(verticalOut.succeeded);
    CHECK((verticalOut.shadingModels & ModelBit(rocks::ShadingModel::SubsurfaceProfile)) == 0);
    CHECK(FindEntry(verticalOut, IrEntry::Surface, "SubsurfaceProfile") == nullptr);

    const float selectValues[] = {0.25f, 0.75f};
    const Guid selected[] = {first, second};
    for (usize index = 0; index < 2; ++index) {
        GraphFixture select(env);
        SurfaceSelectProperties properties;
        const Guid chooser = select.Add("Material.SurfaceSelect", env.Save(properties));
        select.Connect(AddProfileSlab(select, first), "Result", chooser, "A");
        select.Connect(AddProfileSlab(select, second), "Result", chooser, "B");
        select.Connect(AddConstant(select, selectValues[index]), "Result", chooser, "SelectValue");
        select.Connect(chooser, "Result", OutputNodeId, "Surface");
        MaterialTranslation selectOut(env.allocator);
        REQUIRE(Translate(select, Traits(), selectOut));
        REQUIRE(selectOut.succeeded);
        CHECK(IsProfileResult(selectOut, selected[index]));
    }
}

} // namespace material_surface_bsdf_tests_file
