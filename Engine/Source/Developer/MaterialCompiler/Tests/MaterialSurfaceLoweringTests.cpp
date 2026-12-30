#include <Base/InitializerList.h>
#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialCompiler/MaterialShaderTraitsBuilder.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/Nodes/MaterialAttributes/ShadingModelProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/ShadingModelProperties.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromShadingModelProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromShadingModelProperties.h>
#include <MaterialSchema/Nodes/Surface/SurfaceVolumetricFogCloudProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceVolumetricFogCloudProperties.h>

#include "MaterialGraphFixture.h"

// MS2d1 시험이다(Docs/Design/MaterialSystem 6.11절 표면 기반): 표면이 없을 때의 기본(정점 노멀·
// DefaultLit), 고전 preset의 칸·shading model 집합 정의, 대표 노멀(tangent 공간 변환·정규화)과 순환
// 검사, Unlit의 AO 비활성, 영역 표면과 영역 검사, ToDecal coverage, VolumetricFogCloud AO, 반투명
// opacity, 번호표 밖 shading model, TODO 속성·노드의 늦은 진단을 본다.
using namespace rocks;
using namespace rocks::material;
namespace material_surface_lowering_tests_file {

using namespace material_graph_fixture;

namespace {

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

bool HasText(StringView text, StringView part) noexcept {
    for (usize at = 0; at + part.ByteCount() <= text.ByteCount(); ++at) {
        if (StringView(text.Data() + at, part.ByteCount()) == part) {
            return true;
        }
    }

    return false;
}

bool HasMessage(const MaterialTranslation& out, StringView message) noexcept {
    for (const nodegraph::GraphDiagnostic& diagnostic : out.diagnostics.items) {
        if (diagnostic.message.View() == message) {
            return true;
        }
    }

    return false;
}

bool Generate(GraphFixture& fixture, const MaterialTraitsDesc& traits, MaterialTranslation& out,
              MaterialGeneratedSource& source) noexcept {
    return fixture.ready && Translate(fixture, traits, out).IsOk() && out.succeeded &&
           WriteMaterialSource(fixture.env.allocator, out.module, traits, TestAssetId, MainGraphId,
                               source)
               .IsOk() &&
           source.succeeded;
}

// 모듈에 name 문맥 값(현재 변형)이 있는가.
bool HasExtern(const MaterialTranslation& out, StringView name) noexcept {
    for (const IrValue& value : out.module.Values()) {
        if (value.op == IrOp::Extern && value.immediate[0] == ContextIndex(name) &&
            value.immediate[1] == static_cast<uint64>(IrExternVariant::Current)) {
            return true;
        }
    }

    return false;
}

Guid AddPreset(GraphFixture& fixture, ShadingModelPreset model) noexcept {
    SurfaceFromShadingModelProperties properties;
    properties.shadingModelOverride = model;
    return fixture.Add("Material.SurfaceFromShadingModel", fixture.env.Save(properties));
}

// 반투명 Surface(Opacity 출력 핀이 쓰이지 않는 Translucent)다.
MaterialTraitsDesc Translucent() noexcept {
    return Traits(BlendMode::Translucent);
}

} // namespace

// 표면이 없으면 대표 노멀은 정점 노멀이고 shading model은 DefaultLit 하나다.
TEST(MaterialSurface_DefaultWithoutSurface) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    MaterialTranslation out(env.allocator);
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(Generate(fixture, Traits(), out, source));
    const IrResult* normal = FindEntry(out, IrEntry::Normal, "Normal");
    REQUIRE(normal != nullptr);
    CHECK(ValueOf(out, normal->value).op == IrOp::Extern);
    CHECK(ValueOf(out, normal->value).immediate[0] == ContextIndex("VertexNormal"));
    CHECK(out.shadingModels == (1u << static_cast<uint32>(rocks::ShadingModel::DefaultLit)));
    CHECK(HasText(source.text.View(), "float3 EvaluateMaterialNormal(in MaterialInputs c) {"));
    CHECK(HasText(source.text.View(), "#define MATERIAL_SHADING_MODELS 2u\n"));
    CHECK(HasText(source.text.View(), "#define MATERIAL_SINGLE_SHADING_MODEL 1\n"));
}

// 고전 preset: 입력이 칸으로 지나가고(saturate), shading model 속성이 집합·하나 정의가 된다.
TEST(MaterialSurface_ClassicPreset) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid preset = AddPreset(fixture, ShadingModelPreset::ClearCoat);
    fixture.Connect(AddConstant(fixture, 0.25f), "Result", preset, "Metallic");
    fixture.Connect(AddConstant(fixture, 0.75f), "Result", preset, "ClearCoat");
    fixture.Connect(preset, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(Generate(fixture, Traits(), out, source));
    CHECK(out.shadingModels == (1u << static_cast<uint32>(rocks::ShadingModel::ClearCoat)));
    const IrResult* metallic = FindEntry(out, IrEntry::Surface, "Metallic");
    REQUIRE(metallic != nullptr);
    CHECK(FloatOf(ValueOf(out, metallic->value), 0) == 0.25f);
    const IrResult* clearCoat = FindEntry(out, IrEntry::Surface, "CustomData0");
    REQUIRE(clearCoat != nullptr);
    CHECK(FloatOf(ValueOf(out, clearCoat->value), 0) == 0.75f);
    CHECK(HasText(source.text.View(), "#define MATERIAL_SINGLE_SHADING_MODEL 4\n"));
    CHECK(HasText(source.text.View(), "    s.shadingModel = 4u;\n"));
    CHECK(HasText(source.text.View(), "    s.customData0 = 0.75;\n"));
}

// ClearCoat 아래 법선 설정(Renderer 32.4절 RS9a2): ClearCoat를 내는 번역만 번역 대상 칸을 읽고(번역
// 키·결과 공유), 그 값을 생성 정의 CLEAR_COAT_BOTTOM_NORMAL·번역 결과·traits로 낸다. ClearCoat가
// 없는 번역은 칸을 읽지 않고 정의도 내지 않는다(엔진 셰이더 기본 0).
TEST(MaterialSurface_ClearCoatBottomNormalSetting) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const MaterialTargetFieldMask field = ToMask(MaterialTargetField::ClearCoatBottomNormal);
    for (uint32 setting = 0; setting < 2; ++setting) {
        MaterialTranslationTarget target;
        target.clearCoatBottomNormal = setting == 1;
        {
            GraphFixture fixture(env);
            const Guid preset = AddPreset(fixture, ShadingModelPreset::ClearCoat);
            fixture.Connect(preset, "Result", OutputNodeId, "Surface");
            MaterialTranslation out(env.allocator);
            REQUIRE(Translate(fixture, Traits(), out, target));
            REQUIRE(out.succeeded);
            CHECK((out.consultedTarget & field) != 0);
            CHECK(out.clearCoatBottomNormal == target.clearCoatBottomNormal);
            MaterialGeneratedSource source(env.allocator);
            REQUIRE(WriteMaterialSource(env.allocator, out.module, Traits(), TestAssetId,
                                        MainGraphId, source));
            CHECK(HasText(source.text.View(),
                          setting == 1 ? StringView("#define CLEAR_COAT_BOTTOM_NORMAL 1\n")
                                       : StringView("#define CLEAR_COAT_BOTTOM_NORMAL 0\n")));
            MaterialShaderTraits traits(env.allocator);
            REQUIRE(MakeMaterialShaderTraits(out, Traits(), MaterialQualityLevel::None, traits));
            CHECK(traits.clearCoatBottomNormal == target.clearCoatBottomNormal);
        }

        GraphFixture fixture(env);
        const Guid preset = AddPreset(fixture, ShadingModelPreset::DefaultLit);
        fixture.Connect(preset, "Result", OutputNodeId, "Surface");
        MaterialTranslation out(env.allocator);
        MaterialGeneratedSource source(env.allocator);
        REQUIRE(Translate(fixture, Traits(), out, target));
        REQUIRE(out.succeeded);
        CHECK((out.consultedTarget & field) == 0);
        CHECK(!out.clearCoatBottomNormal);
        REQUIRE(WriteMaterialSource(env.allocator, out.module, Traits(), TestAssetId, MainGraphId,
                                    source));
        CHECK(!HasText(source.text.View(), "CLEAR_COAT_BOTTOM_NORMAL"));
    }
}

// Forward+ screen-space 반사 설정(Renderer 34.2절 RS10d — UE MOBILE_USE_SSR): Surface 불투명·
// masked이고 fully rough가 아니며 Unlit 밖 모델을 내는 번역만 칸을 읽고 정의
// FORWARD_SCREEN_SPACE_REFLECTIONS·traits(Off·On)를 낸다. Unlit·반투명·fully rough는 읽지 않는다
// (traits None).
TEST(MaterialSurface_ForwardScreenSpaceReflectionsSetting) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const MaterialTargetFieldMask field =
        ToMask(MaterialTargetField::ForwardScreenSpaceReflections);
    for (uint32 setting = 0; setting < 2; ++setting) {
        MaterialTranslationTarget target;
        target.forwardScreenSpaceReflections = setting == 1;
        const BlendMode blends[] = {BlendMode::Opaque, BlendMode::Masked};
        for (const BlendMode blend : blends) {
            GraphFixture fixture(env);
            const Guid preset = AddPreset(fixture, ShadingModelPreset::DefaultLit);
            fixture.Connect(preset, "Result", OutputNodeId, "Surface");
            MaterialTranslation out(env.allocator);
            REQUIRE(Translate(fixture, Traits(blend), out, target));
            REQUIRE(out.succeeded);
            CHECK((out.consultedTarget & field) != 0);
            CHECK(out.forwardScreenSpaceReflections ==
                  (setting == 1 ? ForwardScreenSpaceReflectionUse::On
                                : ForwardScreenSpaceReflectionUse::Off));
            MaterialGeneratedSource source(env.allocator);
            REQUIRE(WriteMaterialSource(env.allocator, out.module, Traits(blend), TestAssetId,
                                        MainGraphId, source));
            CHECK(HasText(source.text.View(),
                          setting == 1
                              ? StringView("#define FORWARD_SCREEN_SPACE_REFLECTIONS 1\n")
                              : StringView("#define FORWARD_SCREEN_SPACE_REFLECTIONS 0\n")));
            MaterialShaderTraits traits(env.allocator);
            REQUIRE(
                MakeMaterialShaderTraits(out, Traits(blend), MaterialQualityLevel::None, traits));
            CHECK(traits.forwardScreenSpaceReflections == out.forwardScreenSpaceReflections);
        }

        MaterialTraitsDesc rough = Traits();
        rough.fullyRough = true;
        const struct {
            ShadingModelPreset preset;
            MaterialTraitsDesc traits;
        } skipped[] = {{ShadingModelPreset::Unlit, Traits()},
                       {ShadingModelPreset::DefaultLit, Traits(BlendMode::Translucent)},
                       {ShadingModelPreset::DefaultLit, rough}};
        for (const auto& entry : skipped) {
            GraphFixture fixture(env);
            const Guid preset = AddPreset(fixture, entry.preset);
            fixture.Connect(preset, "Result", OutputNodeId, "Surface");
            MaterialTranslation out(env.allocator);
            REQUIRE(Translate(fixture, entry.traits, out, target));
            REQUIRE(out.succeeded);
            CHECK((out.consultedTarget & field) == 0);
            CHECK(out.forwardScreenSpaceReflections == ForwardScreenSpaceReflectionUse::None);
            MaterialGeneratedSource source(env.allocator);
            REQUIRE(WriteMaterialSource(env.allocator, out.module, entry.traits, TestAssetId,
                                        MainGraphId, source));
            CHECK(!HasText(source.text.View(), "FORWARD_SCREEN_SPACE_REFLECTIONS"));
        }
    }
}

// 반투명 contact shadow(Renderer 34.2절 RS10f — UE MATERIAL_CONTACT_SHADOWS): traits
// contactShadows인 반투명 blend(Translucent·Additive·Modulate)만 정의 MATERIAL_CONTACT_SHADOWS 1을
// 내고, 불투명·masked나 끈 반투명은 정의하지 않는다(원문이 전과 같다).
TEST(MaterialSurface_TranslucentContactShadowsDefine) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const struct {
        BlendMode blend;
        bool contactShadows;
        bool defined;
    } cases[] = {{BlendMode::Translucent, true, true}, {BlendMode::Additive, true, true},
                 {BlendMode::Modulate, true, true},    {BlendMode::Translucent, false, false},
                 {BlendMode::Opaque, true, false},     {BlendMode::Masked, true, false}};
    for (const auto& entry : cases) {
        MaterialTraitsDesc traits = Traits(entry.blend);
        traits.contactShadows = entry.contactShadows;
        GraphFixture fixture(env);
        const Guid preset = AddPreset(fixture, ShadingModelPreset::DefaultLit);
        fixture.Connect(preset, "Result", OutputNodeId, "Surface");
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, traits, out, MaterialTranslationTarget{}));
        REQUIRE(out.succeeded);
        MaterialGeneratedSource source(env.allocator);
        REQUIRE(WriteMaterialSource(env.allocator, out.module, traits, TestAssetId, MainGraphId,
                                    source));
        CHECK(HasText(source.text.View(), "#define MATERIAL_CONTACT_SHADOWS 1\n") == entry.defined);
        CHECK(entry.defined || !HasText(source.text.View(), "MATERIAL_CONTACT_SHADOWS"));
        CHECK(out.contactShadows == entry.defined);
        MaterialShaderTraits shaderTraits(env.allocator);
        REQUIRE(MakeMaterialShaderTraits(out, traits, MaterialQualityLevel::None, shaderTraits));
        CHECK(shaderTraits.contactShadows == entry.defined);
    }
}

// 반투명 위 구름(Renderer 44.5f절 VC6h2 — UE MATERIAL_ENABLE_TRANSLUCENCY_CLOUD_FOGGING): traits
// applyCloudFogging인 반투명 blend(Translucent·Additive·Modulate·AlphaComposite)만 정의
// MATERIAL_CLOUD_FOGGING 1을 내고, 불투명·masked나 끈 반투명은 정의하지 않는다(원문이 전과 같다).
// 셰이더 traits는 바뀌지 않는다(렌더러가 늘 묶는다).
TEST(MaterialSurface_TranslucentCloudFoggingDefine) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const struct {
        BlendMode blend;
        bool cloudFogging;
        bool defined;
    } cases[] = {{BlendMode::Translucent, true, true},   {BlendMode::Additive, true, true},
                 {BlendMode::Modulate, true, true},      {BlendMode::AlphaComposite, true, true},
                 {BlendMode::Translucent, false, false}, {BlendMode::Opaque, true, false},
                 {BlendMode::Masked, true, false}};
    for (const auto& entry : cases) {
        MaterialTraitsDesc traits = Traits(entry.blend);
        traits.applyCloudFogging = entry.cloudFogging;
        GraphFixture fixture(env);
        const Guid preset = AddPreset(fixture, ShadingModelPreset::DefaultLit);
        fixture.Connect(preset, "Result", OutputNodeId, "Surface");
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, traits, out, MaterialTranslationTarget{}));
        REQUIRE(out.succeeded);
        MaterialGeneratedSource source(env.allocator);
        REQUIRE(WriteMaterialSource(env.allocator, out.module, traits, TestAssetId, MainGraphId,
                                    source));
        CHECK(HasText(source.text.View(), "#define MATERIAL_CLOUD_FOGGING 1\n") == entry.defined);
        CHECK(entry.defined || !HasText(source.text.View(), "MATERIAL_CLOUD_FOGGING"));
        CHECK(out.cloudFogging == entry.defined);
        CHECK(!out.contactShadows);
    }
}

// 반투명 조명 방식 정의(Renderer 52.12절 TLV6a — UE TRANSLUCENCY_LIGHTING_*): 반투명 blend ∧ lit
// 모델이면 TRANSLUCENCY_LIGHTING_MODE(방식 값)를, Directional·PerVertex Directional·Surface면 방향
// 세기 float bit(MATERIAL_TRANSLUCENCY_DIRECTIONAL_LIGHTING_INTENSITY_BITS)를 낸다. Unlit·불투명은
// 둘 다 없고 번역 결과·셰이더 traits의 방식은 SurfacePerPixelLighting이다.
// 반투명 blend 번역은 조명 모델과 무관하게 반투명 그림자 밀도 배율·시작 offset을 float bit 정의로
// 낸다(Renderer 52.12절 TLV6c2). 불투명은 내지 않는다.
TEST(MaterialSurface_TranslucentShadowDefines) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const struct {
        BlendMode blend;
        ShadingModelPreset preset;
        bool expected;
    } cases[] = {{BlendMode::Translucent, ShadingModelPreset::DefaultLit, true},
                 {BlendMode::Additive, ShadingModelPreset::Unlit, true},
                 {BlendMode::Opaque, ShadingModelPreset::DefaultLit, false}};
    for (const auto& entry : cases) {
        MaterialTraitsDesc traits = Traits(entry.blend);
        traits.translucency.shadowDensityScale = 2.0f;
        traits.translucency.shadowStartOffset = 0.5f;
        GraphFixture fixture(env);
        const Guid preset = AddPreset(fixture, entry.preset);
        fixture.Connect(preset, "Result", OutputNodeId, "Surface");
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, traits, out, MaterialTranslationTarget{}));
        REQUIRE(out.succeeded);
        MaterialGeneratedSource source(env.allocator);
        REQUIRE(WriteMaterialSource(env.allocator, out.module, traits, TestAssetId, MainGraphId,
                                    source));
        const StringView text = source.text.View();
        // 2.0f = 0x40000000, 0.5f = 0x3f000000이다.
        CHECK(
            HasText(text, "#define MATERIAL_TRANSLUCENT_SHADOW_DENSITY_SCALE_BITS 1073741824\n") ==
            entry.expected);
        CHECK(HasText(text, "#define MATERIAL_TRANSLUCENT_SHADOW_START_OFFSET_BITS 1056964608\n") ==
              entry.expected);
    }
}

TEST(MaterialSurface_TranslucencyLightingModeDefine) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const struct {
        BlendMode blend;
        ShadingModelPreset preset;
        TranslucencyLightingMode mode;
        float intensity;
        const char* modeDefine;
        const char* bitsDefine;
    } cases[] = {{BlendMode::Translucent, ShadingModelPreset::DefaultLit,
                  TranslucencyLightingMode::VolumetricNonDirectional, 1.0f,
                  "#define TRANSLUCENCY_LIGHTING_MODE 0\n", nullptr},
                 {BlendMode::Translucent, ShadingModelPreset::DefaultLit,
                  TranslucencyLightingMode::VolumetricDirectional, 1.0f,
                  "#define TRANSLUCENCY_LIGHTING_MODE 1\n",
                  "#define MATERIAL_TRANSLUCENCY_DIRECTIONAL_LIGHTING_INTENSITY_BITS 1065353216\n"},
                 {BlendMode::Translucent, ShadingModelPreset::DefaultLit,
                  TranslucencyLightingMode::VolumetricPerVertexNonDirectional, 1.0f,
                  "#define TRANSLUCENCY_LIGHTING_MODE 2\n", nullptr},
                 {BlendMode::Additive, ShadingModelPreset::DefaultLit,
                  TranslucencyLightingMode::VolumetricPerVertexDirectional, 2.0f,
                  "#define TRANSLUCENCY_LIGHTING_MODE 3\n",
                  "#define MATERIAL_TRANSLUCENCY_DIRECTIONAL_LIGHTING_INTENSITY_BITS 1073741824\n"},
                 {BlendMode::Translucent, ShadingModelPreset::Subsurface,
                  TranslucencyLightingMode::Surface, 0.5f, "#define TRANSLUCENCY_LIGHTING_MODE 4\n",
                  "#define MATERIAL_TRANSLUCENCY_DIRECTIONAL_LIGHTING_INTENSITY_BITS 1056964608\n"},
                 {BlendMode::Modulate, ShadingModelPreset::DefaultLit,
                  TranslucencyLightingMode::SurfacePerPixelLighting, 1.0f,
                  "#define TRANSLUCENCY_LIGHTING_MODE 5\n", nullptr},
                 {BlendMode::Translucent, ShadingModelPreset::Unlit,
                  TranslucencyLightingMode::VolumetricDirectional, 1.0f, nullptr, nullptr},
                 {BlendMode::Opaque, ShadingModelPreset::DefaultLit,
                  TranslucencyLightingMode::VolumetricDirectional, 1.0f, nullptr, nullptr}};
    for (const auto& entry : cases) {
        MaterialTraitsDesc traits = Traits(entry.blend);
        traits.translucency.lightingMode = entry.mode;
        traits.translucency.directionalLightingIntensity = entry.intensity;
        GraphFixture fixture(env);
        const Guid preset = AddPreset(fixture, entry.preset);
        fixture.Connect(preset, "Result", OutputNodeId, "Surface");
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, traits, out, MaterialTranslationTarget{}));
        REQUIRE(out.succeeded);
        MaterialGeneratedSource source(env.allocator);
        REQUIRE(WriteMaterialSource(env.allocator, out.module, traits, TestAssetId, MainGraphId,
                                    source));
        const StringView text = source.text.View();
        if (entry.modeDefine != nullptr) {
            CHECK(HasText(text, entry.modeDefine));
        } else {
            CHECK(!HasText(text, "TRANSLUCENCY_LIGHTING_MODE"));
        }

        if (entry.bitsDefine != nullptr) {
            CHECK(HasText(text, entry.bitsDefine));
        } else {
            CHECK(!HasText(text, "MATERIAL_TRANSLUCENCY_DIRECTIONAL_LIGHTING_INTENSITY_BITS"));
        }

        const TranslucencyLightingMode expected =
            entry.modeDefine != nullptr ? entry.mode
                                        : TranslucencyLightingMode::SurfacePerPixelLighting;
        CHECK(out.translucencyLightingMode == expected);
        MaterialShaderTraits shaderTraits(env.allocator);
        REQUIRE(MakeMaterialShaderTraits(out, traits, MaterialQualityLevel::None, shaderTraits));
        CHECK(shaderTraits.translucencyLightingMode == expected);
    }
}

// ThinTranslucent 머티리얼 설정(Translucent·Surface ForwardShading — UE 규칙을 지킨다)이다.
MaterialTraitsDesc ThinTranslucentTraits() noexcept {
    MaterialTraitsDesc traits = Traits(BlendMode::Translucent);
    traits.translucency.lightingMode = TranslucencyLightingMode::SurfacePerPixelLighting;
    return traits;
}

// 형식 dual-source 블렌드(Renderer 32.12절 RS9d2): ThinTranslucent를 내는 번역만 번역 대상 칸을
// 읽고 생성 정의 DUAL_SOURCE_COLOR_BLENDING_ENABLED로 낸다. 다른 모델은 칸을 읽지 않는다.
TEST(MaterialSurface_ThinTranslucentDualSourceSetting) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const MaterialTargetFieldMask field = ToMask(MaterialTargetField::DualSourceBlending);
    for (uint32 setting = 0; setting < 2; ++setting) {
        MaterialTranslationTarget target;
        target.dualSourceBlending = setting == 1;
        {
            GraphFixture fixture(env);
            const Guid preset = AddPreset(fixture, ShadingModelPreset::ThinTranslucent);
            fixture.Connect(preset, "Result", OutputNodeId, "Surface");
            MaterialTranslation out(env.allocator);
            REQUIRE(Translate(fixture, ThinTranslucentTraits(), out, target));
            REQUIRE(out.succeeded);
            CHECK((out.consultedTarget & field) != 0);
            MaterialGeneratedSource source(env.allocator);
            REQUIRE(WriteMaterialSource(env.allocator, out.module, ThinTranslucentTraits(),
                                        TestAssetId, MainGraphId, source));
            CHECK(HasText(source.text.View(),
                          setting == 1
                              ? StringView("#define DUAL_SOURCE_COLOR_BLENDING_ENABLED 1\n")
                              : StringView("#define DUAL_SOURCE_COLOR_BLENDING_ENABLED 0\n")));
        }

        GraphFixture fixture(env);
        const Guid preset = AddPreset(fixture, ShadingModelPreset::DefaultLit);
        fixture.Connect(preset, "Result", OutputNodeId, "Surface");
        MaterialTranslation out(env.allocator);
        MaterialGeneratedSource source(env.allocator);
        REQUIRE(Translate(fixture, Traits(BlendMode::Translucent), out, target));
        REQUIRE(out.succeeded);
        CHECK((out.consultedTarget & field) == 0);
        REQUIRE(WriteMaterialSource(env.allocator, out.module, Traits(BlendMode::Translucent),
                                    TestAssetId, MainGraphId, source));
        CHECK(!HasText(source.text.View(), "DUAL_SOURCE_COLOR_BLENDING_ENABLED"));
    }
}

// ThinTranslucent 규칙(Renderer 32.12절 RS9d2 — UE MaterialShared.cpp:6451–6475): 불투명 블렌드,
// Surface ForwardShading이 아닌 조명 방식, AfterMotionBlur pass는 출력 노드 위치의 오류 하나다.
// Substrate thin slab(thinSurface)은 고전 규칙 밖이다.
TEST(MaterialSurface_ThinTranslucentRules) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const auto translate = [&](const MaterialTraitsDesc& traits,
                               MaterialTranslation& out) noexcept {
        GraphFixture fixture(env);
        const Guid preset = AddPreset(fixture, ShadingModelPreset::ThinTranslucent);
        fixture.Connect(preset, "Result", OutputNodeId, "Surface");
        return Translate(fixture, traits, out).IsOk();
    };

    {
        MaterialTranslation out(env.allocator);
        REQUIRE(translate(ThinTranslucentTraits(), out));
        CHECK(out.succeeded && CountErrors(out) == 0);
    }

    MaterialTraitsDesc broken[3] = {ThinTranslucentTraits(), ThinTranslucentTraits(),
                                    ThinTranslucentTraits()};
    broken[0].blendMode = BlendMode::Masked;
    broken[1].translucency.lightingMode = TranslucencyLightingMode::VolumetricNonDirectional;
    broken[2].translucency.pass = TranslucencyPass::AfterMotionBlur;
    for (const MaterialTraitsDesc& traits : broken) {
        MaterialTranslation out(env.allocator);
        REQUIRE(translate(traits, out));
        CHECK(!out.succeeded);
        CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::ShadingModelRule, OutputNodeId));
    }
}

// SingleLayerWater 규칙(Renderer 32.13절 RS9d3a — UE MaterialShared.cpp:6433–6448): 불투명·Masked는
// 통과하고 투명 블렌드는 출력 노드 위치의 오류 하나다.
TEST(MaterialSurface_SingleLayerWaterRules) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const auto translate = [&](BlendMode blend, MaterialTranslation& out) noexcept {
        GraphFixture fixture(env);
        const Guid preset = AddPreset(fixture, ShadingModelPreset::SingleLayerWater);
        fixture.Connect(preset, "Result", OutputNodeId, "Surface");
        return Translate(fixture, Traits(blend), out).IsOk();
    };

    for (BlendMode blend : {BlendMode::Opaque, BlendMode::Masked}) {
        MaterialTranslation out(env.allocator);
        REQUIRE(translate(blend, out));
        CHECK(out.succeeded && CountErrors(out) == 0);
    }

    for (BlendMode blend : {BlendMode::Translucent, BlendMode::Additive}) {
        MaterialTranslation out(env.allocator);
        REQUIRE(translate(blend, out));
        CHECK(!out.succeeded);
        CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::ShadingModelRule, OutputNodeId));
    }
}

// 하늘 규칙(Renderer 53.2절 FU2 — UE MaterialShared.cpp:6427): Unlit이고 불투명·Masked만 통과한다.
TEST(MaterialSurface_SkyRules) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const auto translate = [&](ShadingModelPreset preset, BlendMode blend,
                               MaterialTranslation& out) noexcept {
        GraphFixture fixture(env);
        const Guid node = AddPreset(fixture, preset);
        fixture.Connect(node, "Result", OutputNodeId, "Surface");
        MaterialTraitsDesc traits = Traits(blend);
        traits.isSky = true;
        return Translate(fixture, traits, out).IsOk();
    };

    for (BlendMode blend : {BlendMode::Opaque, BlendMode::Masked}) {
        MaterialTranslation out(env.allocator);
        REQUIRE(translate(ShadingModelPreset::Unlit, blend, out));
        CHECK(out.succeeded && CountErrors(out) == 0);
        MaterialShaderTraits traits(env.allocator);
        MaterialTraitsDesc desc = Traits(blend);
        desc.isSky = true;
        REQUIRE(MakeMaterialShaderTraits(out, desc, MaterialQualityLevel::None, traits));
        CHECK(traits.isSky);
    }

    struct Case {
        ShadingModelPreset preset;
        BlendMode blend;
    };

    const Case broken[] = {{ShadingModelPreset::DefaultLit, BlendMode::Opaque},
                           {ShadingModelPreset::Unlit, BlendMode::Translucent},
                           {ShadingModelPreset::DefaultLit, BlendMode::Translucent}};
    for (const Case& entry : broken) {
        MaterialTranslation out(env.allocator);
        REQUIRE(translate(entry.preset, entry.blend, out));
        CHECK(!out.succeeded);
        CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::ShadingModelRule, OutputNodeId));
    }
}

// AlphaHoldout 규칙(Renderer 46.7절 HO4 — UE MaterialShared.cpp:6378–6396): Unlit·BeforeDOF는
// 통과하고, DefaultLit이나 AfterDOF·AfterMotionBlur pass는 출력 노드 위치의 오류 하나다.
TEST(MaterialSurface_AlphaHoldoutRules) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const auto translate = [&](ShadingModelPreset preset, TranslucencyPass pass,
                               MaterialTranslation& out) noexcept {
        GraphFixture fixture(env);
        const Guid node = AddPreset(fixture, preset);
        fixture.Connect(node, "Result", OutputNodeId, "Surface");
        MaterialTraitsDesc traits = Traits(BlendMode::AlphaHoldout);
        traits.translucency.pass = pass;
        return Translate(fixture, traits, out).IsOk();
    };

    {
        MaterialTranslation out(env.allocator);
        REQUIRE(translate(ShadingModelPreset::Unlit, TranslucencyPass::BeforeDepthOfField, out));
        CHECK(out.succeeded && CountErrors(out) == 0);
    }

    struct BrokenCase {
        ShadingModelPreset preset;
        TranslucencyPass pass;
    };
    const BrokenCase broken[] = {
        {ShadingModelPreset::DefaultLit, TranslucencyPass::BeforeDepthOfField},
        {ShadingModelPreset::Unlit, TranslucencyPass::AfterDepthOfField},
        {ShadingModelPreset::Unlit, TranslucencyPass::AfterMotionBlur},
    };
    for (const BrokenCase& testCase : broken) {
        MaterialTranslation out(env.allocator);
        REQUIRE(translate(testCase.preset, testCase.pass, out));
        CHECK(!out.succeeded);
        CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::ShadingModelRule, OutputNodeId));
    }
}

// 머티리얼 설정 규칙(6.8절 — UE FinalCompileValidation): 규칙마다 통과하는 조합과 출력 노드 위치의
// 오류 하나인 조합이다.
TEST(MaterialSurface_SettingsRules) {
    using Code = MaterialDiagnosticCode;
    using Preset = ShadingModelPreset;
    using Domain = MaterialDomain;
    TranslatorEnv env;
    REQUIRE(env.ready);
    struct SettingsCase {
        Domain domain;
        BlendMode blend;
        Preset preset;
        bool isSky;
        bool negativeEmissive;
        TranslucencyPass pass;
        // 비어 있으면 통과하는 조합이다.
        StringView error;
    };
    constexpr TranslucencyPass Before = TranslucencyPass::BeforeDepthOfField;
    constexpr TranslucencyPass AfterBlur = TranslucencyPass::AfterMotionBlur;
    constexpr StringView Sky =
        "Sky materials must be opaque or masked, and unlit, because they replace the background";
    constexpr StringView Negative = "Only unlit materials can output negative emissive color";
    constexpr StringView Modulate =
        "Modulate materials are not supported in the After Motion Blur translucency pass";
    constexpr StringView Decal =
        "Deferred decal materials can only use the Translucent, Translucent - Colored "
        "Transmittance, AlphaComposite or Modulate blend mode";
    const SettingsCase cases[] = {
        // sky: Opaque·Masked이면서 Unlit이다.
        {Domain::Surface, BlendMode::Opaque, Preset::Unlit, true, false, Before, {}},
        {Domain::Surface, BlendMode::Masked, Preset::Unlit, true, false, Before, {}},
        {Domain::Surface, BlendMode::Opaque, Preset::DefaultLit, true, false, Before, Sky},
        {Domain::Surface, BlendMode::Translucent, Preset::Unlit, true, false, Before, Sky},
        {Domain::Surface, BlendMode::Additive, Preset::DefaultLit, true, false, Before, Sky},
        // 음수 emissive는 Unlit만이다.
        {Domain::Surface, BlendMode::Opaque, Preset::Unlit, false, true, Before, {}},
        {Domain::Surface, BlendMode::Opaque, Preset::DefaultLit, false, true, Before, Negative},
        // Modulate는 AfterMotionBlur가 안 된다. decal은 pass를 보지 않는다. lit Modulate는 UE
        // Substrate처럼 막지 않는다.
        {Domain::Surface, BlendMode::Modulate, Preset::DefaultLit, false, false, Before, {}},
        {Domain::Surface, BlendMode::Modulate, Preset::Unlit, false, false, AfterBlur, Modulate},
        {Domain::Surface, BlendMode::Translucent, Preset::Unlit, false, false, AfterBlur, {}},
        {Domain::DeferredDecal,
         BlendMode::Modulate,
         Preset::DefaultLit,
         false,
         false,
         AfterBlur,
         {}},
        // decal 블렌드 모드다.
        {Domain::DeferredDecal,
         BlendMode::Translucent,
         Preset::DefaultLit,
         false,
         false,
         Before,
         {}},
        {Domain::DeferredDecal,
         BlendMode::AlphaComposite,
         Preset::DefaultLit,
         false,
         false,
         Before,
         {}},
        {Domain::DeferredDecal, BlendMode::Opaque, Preset::DefaultLit, false, false, Before, Decal},
        {Domain::DeferredDecal, BlendMode::Masked, Preset::DefaultLit, false, false, Before, Decal},
        {Domain::DeferredDecal, BlendMode::Additive, Preset::DefaultLit, false, false, Before,
         Decal},
    };
    for (const SettingsCase& testCase : cases) {
        GraphFixture fixture(env);
        const Guid node = AddPreset(fixture, testCase.preset);
        fixture.Connect(node, "Result", OutputNodeId, "Surface");
        MaterialTraitsDesc traits = Traits(testCase.blend, testCase.domain);
        traits.isSky = testCase.isSky;
        traits.allowNegativeEmissive = testCase.negativeEmissive;
        traits.translucency.pass = testCase.pass;
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, traits, out));
        const bool valid = testCase.error.IsEmpty();
        CHECK(out.succeeded == valid);
        if (valid) {
            CHECK(CountErrors(out) == 0);
            continue;
        }

        const bool blendRule = testCase.error == Modulate || testCase.error == Decal;
        CHECK(HasOnlyErrorAt(out, blendRule ? Code::DomainBlendRule : Code::ShadingModelRule,
                             OutputNodeId));
        CHECK(HasMessage(out, testCase.error));
    }

    // Unlit과 lit을 함께 내는 동적 shading model은 sky·음수 emissive를 쓸 수 있다(UE IsUnlit은
    // Unlit이 들어 있는지만 본다).
    {
        GraphFixture fixture(env);
        ShadingModelProperties unlit;
        unlit.shadingModel = Preset::Unlit;
        ShadingModelProperties lit;
        lit.shadingModel = Preset::DefaultLit;
        const Guid choice = fixture.Add("Material.ShadowPassSwitch");
        fixture.Connect(fixture.Add("Material.ShadingModel", env.Save(unlit)), "Result", choice,
                        "Default");
        fixture.Connect(fixture.Add("Material.ShadingModel", env.Save(lit)), "Result", choice,
                        "Shadow");
        const Guid preset = AddPreset(fixture, Preset::DefaultLit);
        fixture.Connect(choice, "Result", preset, "ShadingModel");
        fixture.Connect(preset, "Result", OutputNodeId, "Surface");
        MaterialTraitsDesc traits = Traits();
        traits.isSky = true;
        traits.allowNegativeEmissive = true;
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, traits, out));
        CHECK(out.succeeded);
        CHECK(out.shadingModels == ((1u << static_cast<uint32>(ShadingModel::Unlit)) |
                                    (1u << static_cast<uint32>(ShadingModel::DefaultLit))));
    }

    // Volume은 Additive, LightFunction은 Opaque만이다. Modulate + AfterMotionBlur는 UI를 빼고
    // PostProcess는 빼지 않는다. 표면 연결 없이도 검사한다.
    const struct {
        Domain domain;
        BlendMode blend;
        bool valid;
        TranslucencyPass pass = TranslucencyPass::BeforeDepthOfField;
    } domains[] = {{Domain::Volume, BlendMode::Additive, true},
                   {Domain::Volume, BlendMode::Opaque, false},
                   {Domain::Volume, BlendMode::Translucent, false},
                   {Domain::LightFunction, BlendMode::Opaque, true},
                   {Domain::LightFunction, BlendMode::Masked, false},
                   {Domain::LightFunction, BlendMode::Translucent, false},
                   {Domain::UserInterface, BlendMode::Modulate, true, AfterBlur},
                   {Domain::PostProcess, BlendMode::Modulate, false, AfterBlur}};
    for (const auto& testCase : domains) {
        GraphFixture fixture(env);
        MaterialTranslation out(env.allocator);
        MaterialTraitsDesc traits = Traits(testCase.blend, testCase.domain);
        traits.translucency.pass = testCase.pass;
        REQUIRE(Translate(fixture, traits, out));
        CHECK(out.succeeded == testCase.valid);
        CHECK((testCase.valid ? CountErrors(out) == 0
                              : HasOnlyErrorAt(out, Code::DomainBlendRule, OutputNodeId)));
    }
}

// AbsorptionMedium 출력은 DefaultLit과 IOR 굴절 방식이 함께 있어야 한다. 둘 다 어긋나면 오류
// 둘이다.
TEST(MaterialSurface_AbsorptionMediumRules) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const struct {
        ShadingModelPreset preset;
        RefractionMethod method;
        uint32 errors;
    } cases[] = {{ShadingModelPreset::DefaultLit, RefractionMethod::IndexOfRefraction, 0},
                 {ShadingModelPreset::DefaultLit, RefractionMethod::IndexOfRefractionFromF0, 0},
                 {ShadingModelPreset::DefaultLit, RefractionMethod::None, 1},
                 {ShadingModelPreset::DefaultLit, RefractionMethod::PixelNormalOffset, 1},
                 {ShadingModelPreset::Unlit, RefractionMethod::IndexOfRefraction, 1},
                 {ShadingModelPreset::Unlit, RefractionMethod::Offset2D, 2}};
    for (const auto& testCase : cases) {
        GraphFixture fixture(env);
        const Guid node = AddPreset(fixture, testCase.preset);
        fixture.Connect(node, "Result", OutputNodeId, "Surface");
        fixture.Add("Material.AbsorptionMediumOutput");
        MaterialTraitsDesc traits = Traits();
        traits.refractionMethod = testCase.method;
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, traits, out));
        CHECK(out.succeeded == (testCase.errors == 0));
        CHECK(CountErrors(out) == testCase.errors);
        CHECK((testCase.errors == 0 ||
               HasErrorAt(out, MaterialDiagnosticCode::ShadingModelRule, OutputNodeId)));
        CHECK(HasMessage(out, "Absorption Medium output requires the Default Lit shading model") ==
              (testCase.preset == ShadingModelPreset::Unlit));
        CHECK(HasMessage(out, "Absorption Medium output requires an Index Of Refraction refraction "
                              "method") ==
              (testCase.method != RefractionMethod::IndexOfRefraction &&
               testCase.method != RefractionMethod::IndexOfRefractionFromF0));
    }
}

// 연결된 Normal은 tangent 공간이면 world로 바꿔 정규화한 대표 노멀이고, Surface normal 칸도 같은
// 값이다.
TEST(MaterialSurface_RepresentativeNormal) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid preset = AddPreset(fixture, ShadingModelPreset::DefaultLit);
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", preset, "Normal");
    fixture.Connect(preset, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out));
    REQUIRE(out.succeeded);
    const IrResult* normal = FindEntry(out, IrEntry::Normal, "Normal");
    const IrResult* field = FindEntry(out, IrEntry::Surface, "Normal");
    REQUIRE(normal != nullptr);
    REQUIRE(field != nullptr);
    CHECK(normal->value == field->value);
    // tangent 공간 노멀은 UE TransformTangentNormalToWorld(정규화 포함) 하나다(Renderer 30.5절 개정
    // 136 — decal pass가 decal 법선 변환으로 공급한다).
    const IrValue& world = ValueOf(out, normal->value);
    CHECK(world.op == IrOp::Extern);
    CHECK(world.immediate[0] == ContextIndex("TransformTangentNormalToWorld"));

    // world 공간 노멀은 정규화다. DeferredDecal은 tangentSpaceNormal이 거짓이어도 tangent
    // 공간이다(UE IsTangentSpaceNormal).
    MaterialTraitsDesc worldSpace = Traits();
    worldSpace.tangentSpaceNormal = false;
    MaterialTranslation worldOut(env.allocator);
    REQUIRE(Translate(fixture, worldSpace, worldOut));
    REQUIRE(worldOut.succeeded);
    const IrResult* worldNormal = FindEntry(worldOut, IrEntry::Normal, "Normal");
    REQUIRE(worldNormal != nullptr);
    CHECK(ValueOf(worldOut, worldNormal->value).op == IrOp::Normalize);
    MaterialTraitsDesc decal = Traits(BlendMode::Translucent, MaterialDomain::DeferredDecal);
    decal.tangentSpaceNormal = false;
    GraphFixture decalFixture(env);
    const Guid decalPreset = AddPreset(decalFixture, ShadingModelPreset::DefaultLit);
    decalFixture.Connect(AddVarying(decalFixture, 0.5f), "Result", decalPreset, "Normal");
    decalFixture.Connect(decalPreset, "Result", OutputNodeId, "Surface");
    MaterialTranslation decalOut(env.allocator);
    REQUIRE(Translate(decalFixture, decal, decalOut));
    REQUIRE(decalOut.succeeded);
    const IrResult* decalNormal = FindEntry(decalOut, IrEntry::Normal, "Normal");
    REQUIRE(decalNormal != nullptr);
    CHECK(ValueOf(decalOut, decalNormal->value).immediate[0] ==
          ContextIndex("TransformTangentNormalToWorld"));
}

// 조명 굽기 대상의 표면 기저는 UE 내보내기 캔버스 값이다(6.9절 "표면 노멀 입력" 개정 149 —
// Docs/Design/Ignis 14.9.1절 "표면 기저"). 노멀 미연결은 상수 (0, 0, 1), tangent 노멀은 정규화만,
// world 노멀은 정규화 뒤 TransformWorldVectorToTangent, slab export NoV는 문맥 값을 읽지 않는다.
// 사용자 VertexNormal 노드는 그대로 문맥 값이다.
TEST(MaterialSurface_LightBakeCanvasBasis) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    MaterialTranslationTarget bake;
    bake.lightBake = true;
    const float up[] = {0.0f, 0.0f, 1.0f};
    {
        GraphFixture fixture(env);
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, Traits(), out, bake));
        REQUIRE(out.succeeded);
        CHECK(IsFloatResult(out, "Normal", Span<const float>(up)));
        CHECK(!HasExtern(out, "VertexNormal"));
        CHECK(!HasExtern(out, "VertexTangent"));
        CHECK((out.consultedTarget & ToMask(MaterialTargetField::LightBake)) != 0);
    }

    GraphFixture fixture(env);
    const Guid preset = AddPreset(fixture, ShadingModelPreset::DefaultLit);
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", preset, "Normal");
    fixture.Connect(preset, "Result", OutputNodeId, "Surface");
    {
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, Traits(), out, bake));
        REQUIRE(out.succeeded);
        const IrResult* normal = FindEntry(out, IrEntry::Normal, "Normal");
        REQUIRE(normal != nullptr);
        CHECK(ValueOf(out, normal->value).op == IrOp::Normalize);
        CHECK(!HasExtern(out, "TransformTangentNormalToWorld"));
    }

    {
        MaterialTraitsDesc worldSpace = Traits();
        worldSpace.tangentSpaceNormal = false;
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, worldSpace, out, bake));
        REQUIRE(out.succeeded);
        const IrResult* normal = FindEntry(out, IrEntry::Surface, "Normal");
        REQUIRE(normal != nullptr);
        const IrValue& tangent = ValueOf(out, normal->value);
        CHECK(tangent.op == IrOp::Extern);
        CHECK(tangent.immediate[0] == ContextIndex("TransformWorldVectorToTangent"));
        REQUIRE(tangent.operandCount == 1);
        CHECK(ValueOf(out, tangent.operands[0]).op == IrOp::Normalize);
    }

    {
        GraphFixture slabFixture(env);
        const Guid slab = slabFixture.Add("Material.SurfaceSlab");
        // F90을 연결하고 거칠기가 낮아야 slab export가 NoV를 쓴다(거칠기 0.5부터는 페이드가 0이다).
        slabFixture.Connect(AddConstant(slabFixture, 0.5f), "Result", slab, "F90");
        slabFixture.Connect(AddConstant(slabFixture, 0.1f), "Result", slab, "Roughness");
        slabFixture.Connect(slab, "Result", OutputNodeId, "Surface");
        MaterialTranslation baked(env.allocator);
        REQUIRE(Translate(slabFixture, Traits(), baked, bake));
        REQUIRE(baked.succeeded);
        CHECK(!HasExtern(baked, "VertexNormal"));
        CHECK(!HasExtern(baked, "CameraVector"));
        MaterialTranslation realtime(env.allocator);
        REQUIRE(Translate(slabFixture, Traits(), realtime));
        REQUIRE(realtime.succeeded);
        CHECK(HasExtern(realtime, "VertexNormal"));
        CHECK(HasExtern(realtime, "CameraVector"));
    }

    {
        // 사용자 노드는 바꾸지 않는다(인스턴스 공간에서 정확 — Ignis IGD19).
        GraphFixture userFixture(env);
        const Guid vertex = userFixture.Add("Material.VertexNormal");
        userFixture.Connect(vertex, "Result", OutputNodeId, "BaseColor");
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(userFixture, Traits(), out, bake));
        REQUIRE(out.succeeded);
        CHECK(HasExtern(out, "VertexNormal"));
    }
}

// 대표 노멀 경로에 PixelNormal이 닿으면 UE 문구의 순환 오류다. 다른 칸에서 읽는 것은 된다.
TEST(MaterialSurface_PixelNormalCycle) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid preset = AddPreset(fixture, ShadingModelPreset::DefaultLit);
    const Guid pixel = fixture.Add("Material.PixelNormal");
    fixture.Connect(pixel, "Result", preset, "Normal");
    fixture.Connect(preset, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out));
    CHECK(!out.succeeded);
    CHECK(HasErrorAt(out, MaterialDiagnosticCode::Cycle, pixel));
    CHECK(HasMessage(out, "Invalid node PixelNormalWS used for Normal input."));

    GraphFixture fine(env);
    const Guid other = AddPreset(fine, ShadingModelPreset::DefaultLit);
    fine.Connect(fine.Add("Material.PixelNormal"), "Result", other, "BaseColor");
    fine.Connect(other, "Result", OutputNodeId, "Surface");
    MaterialTranslation allowed(env.allocator);
    REQUIRE(Translate(fine, Traits(), allowed));
    CHECK(allowed.succeeded);
}

// Unlit 표면: shading model Unlit 하나, 연결된 AO는 비활성 경고로 버린다.
TEST(MaterialSurface_UnlitDropsAmbientOcclusion) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid unlit = fixture.Add("Material.SurfaceUnlit");
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", unlit, "EmissiveColor");
    fixture.Connect(unlit, "Result", OutputNodeId, "Surface");
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", OutputNodeId, "AmbientOcclusion");
    MaterialTranslation out(env.allocator);
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(Generate(fixture, Traits(), out, source));
    CHECK(out.shadingModels == (1u << static_cast<uint32>(rocks::ShadingModel::Unlit)));
    CHECK(FindEntry(out, IrEntry::Surface, "AmbientOcclusion") == nullptr);
    CHECK(CountDiagnostics(out, MaterialDiagnosticCode::InactiveOutput,
                           nodegraph::GraphDiagnosticSeverity::Warning) == 1);
    CHECK(HasText(source.text.View(), "#define MATERIAL_SINGLE_SHADING_MODEL 0\n"));
}

// 영역 표면: 영역과 맞지 않으면 V6, 맞으면 emissive·opacity 칸이다.
TEST(MaterialSurface_DomainSurfaces) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture wrong(env);
    const Guid post = wrong.Add("Material.SurfacePostProcess");
    wrong.Connect(post, "Result", OutputNodeId, "Surface");
    MaterialTranslation rejected(env.allocator);
    REQUIRE(Translate(wrong, Traits(), rejected));
    CHECK(HasOnlyErrorAt(rejected, MaterialDiagnosticCode::UnsupportedCapability, post));
    CHECK(HasMessage(rejected, "Surface node is not valid for the material domain"));

    GraphFixture fixture(env);
    const Guid node = fixture.Add("Material.SurfacePostProcess");
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", node, "Color");
    fixture.Connect(AddConstant(fixture, 0.25f), "Result", node, "Opacity");
    fixture.Connect(node, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(BlendMode::Opaque, MaterialDomain::PostProcess), out));
    REQUIRE(out.succeeded);
    CHECK(FindEntry(out, IrEntry::Surface, "Emissive") != nullptr);
    const IrResult* opacity = FindEntry(out, IrEntry::Surface, "SurfaceOpacity");
    REQUIRE(opacity != nullptr);
    CHECK(FloatOf(ValueOf(out, opacity->value), 0) == 0.25f);
}

// ToDecal: 자식 slab(고전 preset)의 opacity에 saturate(coverage)를 곱한다. Unlit 자식은 UE 문구
// 오류다.
TEST(MaterialSurface_ToDecal) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid preset = AddPreset(fixture, ShadingModelPreset::DefaultLit);
    const Guid decal = fixture.Add("Material.SurfaceToDecal");
    fixture.Connect(preset, "Result", decal, "DecalMaterial");
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", decal, "Coverage");
    fixture.Connect(decal, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(BlendMode::Translucent, MaterialDomain::DeferredDecal), out));
    REQUIRE(out.succeeded);
    const IrResult* opacity = FindEntry(out, IrEntry::Surface, "SurfaceOpacity");
    REQUIRE(opacity != nullptr);
    CHECK(ValueOf(out, opacity->value).op == IrOp::Saturate);

    GraphFixture unlit(env);
    const Guid child = unlit.Add("Material.SurfaceUnlit");
    const Guid wrapper = unlit.Add("Material.SurfaceToDecal");
    unlit.Connect(child, "Result", wrapper, "DecalMaterial");
    unlit.Connect(wrapper, "Result", OutputNodeId, "Surface");
    MaterialTranslation rejected(env.allocator);
    REQUIRE(
        Translate(unlit, Traits(BlendMode::Translucent, MaterialDomain::DeferredDecal), rejected));
    CHECK(HasOnlyErrorAt(rejected, MaterialDiagnosticCode::UnsupportedCapability, wrapper));
    CHECK(HasMessage(rejected,
                     "Surface To Decal node must receive a parameter blended surface sub tree."));
}

// VolumetricFogCloud: Volume 영역에서 albedo·extinction 칸과 표면 AO가 출력 노드 AO를 대신한다.
TEST(MaterialSurface_VolumetricFogCloud) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    SurfaceVolumetricFogCloudProperties properties;
    GraphFixture fixture(env);
    const Guid node = fixture.Add("Material.SurfaceVolumetricFogCloud", env.Save(properties));
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", node, "Albedo");
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", node, "AmbientOcclusion");
    fixture.Connect(node, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(BlendMode::Additive, MaterialDomain::Volume), out));
    REQUIRE(out.succeeded);
    CHECK(FindEntry(out, IrEntry::Surface, "BaseColor") != nullptr);
    CHECK(FindEntry(out, IrEntry::Surface, "SubsurfaceColor") != nullptr);
}

// 반투명(Translucent)은 Opacity 출력 핀이 쓰이지 않으므로 표면 opacity가 Opacity 진입점이다.
TEST(MaterialSurface_TranslucentOpacity) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid preset = AddPreset(fixture, ShadingModelPreset::DefaultLit);
    fixture.Connect(AddVarying(fixture, 0.3f), "Result", preset, "Opacity");
    fixture.Connect(preset, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Translucent(), out));
    REQUIRE(out.succeeded);
    const IrResult* opacity = FindEntry(out, IrEntry::Opacity, "Opacity");
    REQUIRE(opacity != nullptr);
    CHECK(ValueOf(out, opacity->value).op == IrOp::Saturate);
}

// UI Additive: emissive는 color × saturate(opacity)다(UE SubstrateCreateUIMaterial — opacity를 먼저
// 0..1로 자른다, UiToolkit 41.4절 결정 3).
TEST(MaterialSurface_UserInterfaceAdditiveSaturatesOpacity) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid node = fixture.Add("Material.SurfaceUserInterface");
    const Guid opacity = AddVarying(fixture, 1.5f);
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", node, "Color");
    fixture.Connect(opacity, "Result", node, "Opacity");
    fixture.Connect(node, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(BlendMode::Additive, MaterialDomain::UserInterface), out));
    REQUIRE(out.succeeded);
    const IrResult* emissive = FindEntry(out, IrEntry::Surface, "Emissive");
    REQUIRE(emissive != nullptr);
    // emissive 식(곱과 그 성분 넓히기) 안에 opacity의 saturate가 있다(전에는 opacity를 그대로
    // 곱했다).
    bool clamped = false;
    IrValueId pending[] = {emissive->value, NoIrValue, NoIrValue, NoIrValue,
                           NoIrValue,       NoIrValue, NoIrValue, NoIrValue};
    usize count = 1;
    for (usize at = 0; at < count; ++at) {
        const IrValue& value = ValueOf(out, pending[at]);
        clamped = clamped || value.op == IrOp::Saturate;
        for (uint8 operand = 0; operand < value.operandCount && value.op != IrOp::Saturate;
             ++operand) {
            if (count < sizeof(pending) / sizeof(pending[0])) {
                pending[count++] = value.operands[operand];
            }
        }
    }

    CHECK(clamped);
}

// 번호표에 없는 shading model(PreintegratedSkin)은 UE 이름의 InvalidProperty다.
TEST(MaterialSurface_UnsupportedShadingModel) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    ShadingModelProperties model;
    model.shadingModel = ShadingModelPreset::PreintegratedSkin;
    const Guid node = fixture.Add("Material.ShadingModel", env.Save(model));
    const Guid preset = AddPreset(fixture, ShadingModelPreset::DefaultLit);
    fixture.Connect(node, "Result", preset, "ShadingModel");
    fixture.Connect(preset, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out));
    CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::InvalidProperty, node));
    CHECK(HasMessage(out, "Shading model is not supported: PreintegratedSkin"));
}

// 고전 subsurface profile(Renderer 32.6.5절): SubsurfaceProfile 모델은 노드 profile, 비었으면
// 머티리얼 기본(null asset id — UE bSupportDefaultSSSProfile)이고, profile을 읽지 않는 모델은
// profile 칸을 내지 않는다.
TEST(MaterialSurface_ClassicSubsurfaceProfile) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const Guid asset{0x50524f46ull, 1};
    const ShadingModelPreset presets[] = {ShadingModelPreset::SubsurfaceProfile,
                                          ShadingModelPreset::SubsurfaceProfile,
                                          ShadingModelPreset::DefaultLit};
    const Guid profiles[] = {asset, Guid{}, asset};
    for (usize index = 0; index < 3; ++index) {
        GraphFixture fixture(env);
        SurfaceFromShadingModelProperties properties;
        properties.shadingModelOverride = presets[index];
        properties.subsurfaceProfile.assetId = AssetId{profiles[index]};
        const Guid preset = fixture.Add("Material.SurfaceFromShadingModel", env.Save(properties));
        fixture.Connect(preset, "Result", OutputNodeId, "Surface");
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, Traits(), out));
        REQUIRE(out.succeeded);
        const IrResult* result = FindEntry(out, IrEntry::Surface, "SubsurfaceProfile");
        if (presets[index] == ShadingModelPreset::DefaultLit) {
            CHECK(result == nullptr);
            continue;
        }

        REQUIRE(result != nullptr);
        const IrValue& value = ValueOf(out, result->value);
        CHECK(value.op == IrOp::SubsurfaceProfile);
        CHECK(value.immediate[0] == profiles[index].high);
        CHECK(value.immediate[1] == profiles[index].low);
    }

    // 생성 원문은 profile 칸을 SurfaceAttributes에 쓴다.
    GraphFixture written(env);
    SurfaceFromShadingModelProperties properties;
    properties.shadingModelOverride = ShadingModelPreset::SubsurfaceProfile;
    const Guid preset = written.Add("Material.SurfaceFromShadingModel", env.Save(properties));
    written.Connect(preset, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(Generate(written, Traits(), out, source));
    CHECK(HasText(source.text.View(), "s.subsurfaceProfile = "));
}

// Unlit 노드의 투과 색이다(LayeredSurface 10.3절). 반투명만 Transmittance 진입점을 내고, 잇지
// 않으면 1이며, AlphaComposite는 Opacity 핀으로 가리므로 내지 않는다.
TEST(MaterialSurface_UnlitTransmittance) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const struct {
        BlendMode blend;
        bool connected;
        bool composes;
        bool exported;
    } cases[] = {{BlendMode::Opaque, true, false, false},
                 {BlendMode::Masked, true, false, false},
                 {BlendMode::Translucent, true, true, true},
                 {BlendMode::Translucent, false, true, true},
                 {BlendMode::Additive, true, true, true},
                 {BlendMode::Modulate, true, true, true},
                 {BlendMode::TranslucentColoredTransmittance, true, true, true},
                 {BlendMode::AlphaComposite, true, true, false},
                 {BlendMode::AlphaHoldout, true, false, false}};
    for (const auto& item : cases) {
        GraphFixture fixture(env);
        const Guid unlit = fixture.Add("Material.SurfaceUnlit");
        if (item.connected) {
            fixture.Connect(AddConstant(fixture, 0.25f), "Result", unlit, "TransmittanceColor");
        }

        fixture.Connect(unlit, "Result", OutputNodeId, "Surface");
        MaterialTranslation out(env.allocator);
        MaterialGeneratedSource source(env.allocator);
        // AlphaHoldout은 피사계 심도 앞에서만 그린다.
        MaterialTraitsDesc traits = Traits(item.blend);
        traits.translucency.pass = TranslucencyPass::BeforeDepthOfField;
        REQUIRE(Generate(fixture, traits, out, source));
        REQUIRE(out.succeeded);
        CHECK(out.composesTransmittance == item.composes);
        CHECK(HasText(source.text.View(), "#define MATERIAL_COMPOSES_TRANSMITTANCE 1\n") ==
              item.composes);
        CHECK(HasText(source.text.View(), "float3 EvaluateMaterialTransmittance(") ==
              item.exported);
        CHECK(HasText(source.text.View(), "#define DUAL_SOURCE_COLOR_BLENDING_ENABLED ") ==
              (item.blend == BlendMode::TranslucentColoredTransmittance));
        bool found = false;
        for (const IrResult& result : out.module.Results()) {
            if (result.entry != IrEntry::Transmittance) {
                continue;
            }

            found = true;
            const IrValue& value = ValueOf(out, result.value);
            REQUIRE(value.op == IrOp::Constant);
            CHECK(FloatOf(value, 0) == (item.connected ? 0.25f : 1.0f));
        }

        CHECK(found == item.exported);
    }
}

} // namespace material_surface_lowering_tests_file
