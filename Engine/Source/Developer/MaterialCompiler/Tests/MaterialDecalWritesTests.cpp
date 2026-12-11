#include <MaterialCompiler/MaterialShaderTraitsBuilder.h>
#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromShadingModelProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromShadingModelProperties.h>
#include <MaterialSchema/Nodes/Surface/SurfaceSlabProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceSlabProperties.h>
#include <MaterialSchema/Nodes/Surface/SurfaceSelectProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceSelectProperties.h>

#include "MaterialGraphFixture.h"

// DeferredDecal이 쓰는 속성 시험이다(Docs/Design/Renderer 30.5절 개정 133 — UE
// AddPropertyConnected·ComputeDecalBlendDesc Substrate 갈래): 표면 노드 핀 연결이 속성으로 남고
// 연산·decal 변환이 자식을 합하며, traits·생성 원문이 같은 값을 갖는다.
using namespace rocks;
using namespace rocks::material;
namespace material_decal_writes_tests_file {

using namespace material_graph_fixture;

namespace {

Guid AddPreset(GraphFixture& fixture) noexcept {
    SurfaceFromShadingModelProperties properties;
    properties.shadingModelOverride = ShadingModelPreset::DefaultLit;
    return fixture.Add("Material.SurfaceFromShadingModel", fixture.env.Save(properties));
}

Guid AddSlab(GraphFixture& fixture) noexcept {
    SurfaceSlabProperties properties;
    return fixture.Add("Material.SurfaceSlab", fixture.env.Save(properties));
}

// child를 ToDecal에 잇고 출력 Surface에 잇는다.
void WrapInDecal(GraphFixture& fixture, Guid child) noexcept {
    const Guid decal = fixture.Add("Material.SurfaceToDecal");
    fixture.Connect(child, "Result", decal, "DecalMaterial");
    fixture.Connect(decal, "Result", OutputNodeId, "Surface");
}

MaterialTraitsDesc DecalTraits() noexcept {
    return Traits(BlendMode::Translucent, MaterialDomain::DeferredDecal);
}

// 번역해 decalWrites를 준다(실패면 0xff).
uint8 DecalWritesOf(GraphFixture& fixture, const MaterialTraitsDesc& traits) noexcept {
    MaterialTranslation out(fixture.env.allocator);
    if (!Translate(fixture, traits, out).IsOk() || !out.succeeded) {
        return 0xff;
    }

    return out.decalWrites;
}

bool HasText(StringView text, StringView part) noexcept {
    for (usize at = 0; at + part.ByteCount() <= text.ByteCount(); ++at) {
        if (StringView(text.Data() + at, part.ByteCount()) == part) {
            return true;
        }
    }

    return false;
}

} // namespace

// 고전 preset: 연결된 핀만 속성이다(BaseColor·Normal·Roughness·Emissive 각각, 없으면 0).
TEST(MaterialDecalWrites_ClassicPinsOnly) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    struct Case {
        StringView pin;
        uint8 writes;
    };

    const Case cases[] = {
        {StringView(), 0},
        {"BaseColor", MaterialDecalWriteBaseColor},
        {"Normal", MaterialDecalWriteNormal},
        {"Roughness", MaterialDecalWriteRoughness},
        {"Metallic", MaterialDecalWriteRoughness},
        {"Specular", MaterialDecalWriteRoughness},
        {"EmissiveColor", MaterialDecalWriteEmissive},
    };
    for (const Case& item : cases) {
        GraphFixture fixture(env);
        const Guid preset = AddPreset(fixture);
        if (!item.pin.IsEmpty()) {
            fixture.Connect(AddConstant(fixture, 0.5f), "Result", preset, item.pin);
        }

        WrapInDecal(fixture, preset);
        CHECK(DecalWritesOf(fixture, DecalTraits()) == item.writes);
    }
}

// 출력 노드 AO 핀은 AO 속성이다(UE AO는 root 접근자). 영역 직결(ToDecal 없음)도 같다.
TEST(MaterialDecalWrites_OutputOcclusionAndDirectSurface) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid preset = AddPreset(fixture);
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", preset, "BaseColor");
    fixture.Connect(preset, "Result", OutputNodeId, "Surface");
    fixture.Connect(AddConstant(fixture, 0.25f), "Result", OutputNodeId, "AmbientOcclusion");
    CHECK(DecalWritesOf(fixture, DecalTraits()) ==
          (MaterialDecalWriteBaseColor | MaterialDecalWriteAmbientOcclusion));
    // Surface 영역은 decal 속성이 없다.
    CHECK(DecalWritesOf(fixture, Traits()) == 0);
}

// Slab: DiffuseAlbedo·F0는 base color와 roughness 묶음 둘이다(UE bUseDiffuseAlbedoAndF0).
TEST(MaterialDecalWrites_SlabAlbedoAndF0) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const StringView pins[] = {"DiffuseAlbedo", "F0"};
    for (StringView pin : pins) {
        GraphFixture fixture(env);
        const Guid slab = AddSlab(fixture);
        fixture.Connect(AddConstant(fixture, 0.5f), "Result", slab, pin);
        WrapInDecal(fixture, slab);
        CHECK(DecalWritesOf(fixture, DecalTraits()) ==
              (MaterialDecalWriteBaseColor | MaterialDecalWriteRoughness));
    }

    GraphFixture plain(env);
    WrapInDecal(plain, AddSlab(plain));
    CHECK(DecalWritesOf(plain, DecalTraits()) == 0);
}

// SimpleClearCoat는 Metallic을 늘 연결로 본다(UE MES:1493).
TEST(MaterialDecalWrites_SimpleClearCoatMetallic) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    WrapInDecal(fixture, fixture.Add("Material.SurfaceSimpleClearCoat"));
    CHECK(DecalWritesOf(fixture, DecalTraits()) == MaterialDecalWriteRoughness);
}

// 연산은 자식 속성의 합이다(UE IsPropertyConnected 트리 순회).
TEST(MaterialDecalWrites_OperatorUnion) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid background = AddSlab(fixture);
    const Guid foreground = AddSlab(fixture);
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", foreground, "EmissiveColor");
    const Guid normal = fixture.Add("Material.VertexNormal");
    fixture.Connect(normal, "Result", background, "Normal");
    const Guid mix = fixture.Add("Material.SurfaceHorizontalMix");
    fixture.Connect(background, "Result", mix, "Background");
    fixture.Connect(foreground, "Result", mix, "Foreground");
    WrapInDecal(fixture, mix);
    CHECK(DecalWritesOf(fixture, DecalTraits()) ==
          (MaterialDecalWriteNormal | MaterialDecalWriteEmissive));
}

// traits·생성 원문: decalWrites는 DeferredDecal만, decalResponse는 Surface만 값이 있다.
TEST(MaterialDecalWrites_TraitsAndSource) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid preset = AddPreset(fixture);
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", preset, "Roughness");
    WrapInDecal(fixture, preset);
    MaterialTraitsDesc decal = DecalTraits();
    decal.decalResponse = DecalResponse::Color;
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, decal, out));
    REQUIRE(out.succeeded);
    MaterialShaderTraits traits(env.allocator);
    REQUIRE(MakeMaterialShaderTraits(out, decal, MaterialQualityLevel::None, traits));
    CHECK(traits.decalWrites == MaterialDecalWriteRoughness);
    CHECK(traits.decalResponse == DecalResponse::None);
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(
        WriteMaterialSource(env.allocator, out.module, decal, TestAssetId, MainGraphId, source));
    REQUIRE(source.succeeded);
    CHECK(HasText(source.text.View(), "#define MATERIAL_DECAL_WRITE_ROUGHNESS 1\n"));
    CHECK(HasText(source.text.View(), "#define MATERIAL_DECAL_WRITE_BASE_COLOR 0\n"));
    CHECK(HasText(source.text.View(), "#define MATERIAL_DECAL_RESPONSE_COLOR 0\n"));

    GraphFixture surface(env);
    MaterialTraitsDesc lit = Traits();
    lit.decalResponse = DecalResponse::NormalRoughness;
    MaterialTranslation litOut(env.allocator);
    REQUIRE(Translate(surface, lit, litOut));
    REQUIRE(litOut.succeeded);
    MaterialShaderTraits litTraits(env.allocator);
    REQUIRE(MakeMaterialShaderTraits(litOut, lit, MaterialQualityLevel::None, litTraits));
    CHECK(litTraits.decalWrites == 0);
    CHECK(litTraits.decalResponse == DecalResponse::NormalRoughness);
    MaterialGeneratedSource litSource(env.allocator);
    REQUIRE(WriteMaterialSource(env.allocator, litOut.module, lit, TestAssetId, MainGraphId,
                                litSource));
    REQUIRE(litSource.succeeded);
    CHECK(HasText(litSource.text.View(), "#define MATERIAL_DECAL_RESPONSE_COLOR 0\n"));
    CHECK(HasText(litSource.text.View(), "#define MATERIAL_DECAL_RESPONSE_NORMAL 1\n"));
    CHECK(HasText(litSource.text.View(), "#define MATERIAL_DECAL_RESPONSE_ROUGHNESS 1\n"));

    // 응답 비트 표는 UE MATERIALDECALRESPONSEMASK와 같다.
    CHECK(MaterialDecalResponseMask(DecalResponse::None) == 0);
    CHECK(MaterialDecalResponseMask(DecalResponse::ColorNormalRoughness) == 7);
    CHECK(MaterialDecalResponseMask(DecalResponse::Color) == 1);
    CHECK(MaterialDecalResponseMask(DecalResponse::ColorNormal) == 3);
    CHECK(MaterialDecalResponseMask(DecalResponse::ColorRoughness) == 5);
    CHECK(MaterialDecalResponseMask(DecalResponse::Normal) == 2);
    CHECK(MaterialDecalResponseMask(DecalResponse::NormalRoughness) == 6);
    CHECK(MaterialDecalResponseMask(DecalResponse::Roughness) == 4);
}

// 전용 BSDF 노드의 핀 대응(UE MES:2102·2200–2204·2307–2314·2445–2450): Unlit EmissiveColor, Hair
// BaseColor·Specular, Eye DiffuseColor → base color·CorneaNormal → 법선, SingleLayerWater Metallic·
// Normal. decal 영역에 바로 이은 표면으로 본다.
TEST(MaterialDecalWrites_SpecialBsdfPins) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    struct Case {
        StringView node;
        StringView pin;
        uint8 writes;
    };

    const Case cases[] = {
        {"Material.SurfaceUnlit", "EmissiveColor", MaterialDecalWriteEmissive},
        {"Material.SurfaceHair", "BaseColor", MaterialDecalWriteBaseColor},
        {"Material.SurfaceHair", "Specular", MaterialDecalWriteRoughness},
        {"Material.SurfaceEye", "DiffuseColor", MaterialDecalWriteBaseColor},
        {"Material.SurfaceEye", "CorneaNormal", MaterialDecalWriteNormal},
        {"Material.SurfaceEye", "IrisMask", 0},
        {"Material.SurfaceSingleLayerWater", "Metallic", MaterialDecalWriteRoughness},
        {"Material.SurfaceSingleLayerWater", "Normal", MaterialDecalWriteNormal},
    };
    for (const Case& item : cases) {
        GraphFixture fixture(env);
        const Guid node = fixture.Add(item.node);
        const Guid value =
            item.pin == StringView("CorneaNormal") || item.pin == StringView("Normal")
                ? fixture.Add("Material.VertexNormal")
                : AddConstant(fixture, 0.5f);
        fixture.Connect(value, "Result", node, item.pin);
        fixture.Connect(node, "Result", OutputNodeId, "Surface");
        CHECK(DecalWritesOf(fixture, DecalTraits()) == item.writes);
    }
}

// 속성 집합 경로: 숨은 변환은 칸이 있을 때만 속성이고 AO는 속성 집합의 칸이다.
TEST(MaterialDecalWrites_MaterialAttributes) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    MaterialTraitsDesc traits = DecalTraits();
    traits.useMaterialAttributes = true;
    GraphFixture fixture(env);
    const Guid make = fixture.Add("Material.MakeAttributes");
    fixture.Connect(AddConstant(fixture, 0.3f), "Result", make, "Metallic");
    fixture.Connect(make, "Result", OutputNodeId, "Attributes");
    CHECK(DecalWritesOf(fixture, traits) == MaterialDecalWriteRoughness);

    GraphFixture occluded(env);
    const Guid withAo = occluded.Add("Material.MakeAttributes");
    occluded.Connect(AddConstant(occluded, 0.5f), "Result", withAo, "BaseColor");
    occluded.Connect(AddConstant(occluded, 0.25f), "Result", withAo, "AmbientOcclusion");
    occluded.Connect(withAo, "Result", OutputNodeId, "Attributes");
    CHECK(DecalWritesOf(occluded, traits) ==
          (MaterialDecalWriteBaseColor | MaterialDecalWriteAmbientOcclusion));
}

// Select(값이 변하면 두 자식을 남긴다)와 Weight(자식 하나)도 자식 속성을 전한다.
TEST(MaterialDecalWrites_SelectAndWeight) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid a = AddSlab(fixture);
    const Guid b = AddSlab(fixture);
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", a, "Roughness");
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", b, "EmissiveColor");
    SurfaceSelectProperties properties;
    properties.threshold = 0.25f;
    const Guid select = fixture.Add("Material.SurfaceSelect", env.Save(properties));
    fixture.Connect(a, "Result", select, "A");
    fixture.Connect(b, "Result", select, "B");
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", select, "SelectValue");
    WrapInDecal(fixture, select);
    CHECK(DecalWritesOf(fixture, DecalTraits()) ==
          (MaterialDecalWriteRoughness | MaterialDecalWriteEmissive));

    GraphFixture weighted(env);
    const Guid slab = AddSlab(weighted);
    weighted.Connect(AddConstant(weighted, 0.5f), "Result", slab, "F0");
    const Guid weight = weighted.Add("Material.SurfaceWeight");
    weighted.Connect(slab, "Result", weight, "A");
    weighted.Connect(AddConstant(weighted, 0.5f), "Result", weight, "Weight");
    WrapInDecal(weighted, weight);
    CHECK(DecalWritesOf(weighted, DecalTraits()) ==
          (MaterialDecalWriteBaseColor | MaterialDecalWriteRoughness));
}

} // namespace material_decal_writes_tests_file
