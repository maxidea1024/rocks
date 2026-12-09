#include <MaterialCompiler/MaterialShaderTraitsBuilder.h>
#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromShadingModelProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromShadingModelProperties.h>
#include <MaterialSchema/Nodes/Surface/SurfaceSlabProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceSlabProperties.h>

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

} // namespace material_decal_writes_tests_file
