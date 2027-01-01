#include <MaterialCompiler/MaterialShaderTraitsBuilder.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <MaterialSchema/MaterialVirtualTextureOutput.h>

#include "MaterialGraphFixture.h"
#include "MaterialMathGraph.h"

// 머티리얼 셰이더 특성 시험이다(Docs/Design/MaterialSystem 8.3절 "유도 규칙"·"정규 바이트" — MS3c):
// Math 그래프(WPO·Masked·PDO)의 유도 값, 반투명 velocity·그림자 규칙, 정규 바이트 왕복과 손상
// 판정을 본다.
using namespace rocks;
using namespace rocks::material;
namespace material_shader_traits_tests_file {

using namespace material_graph_fixture;

// Math 그래프는 WPO·PDO·OpacityMask를 쓰고 Masked라 그림자를 드리운다. 정점 문맥 기능이 있다.
TEST(MaterialShaderTraits_DerivedFromMathGraph) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    BuildMathGraph(fixture);
    const MaterialTraitsDesc desc = Traits(BlendMode::Masked);
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, desc, out));
    REQUIRE(out.succeeded);
    MaterialShaderTraits traits(env.allocator);
    REQUIRE(MakeMaterialShaderTraits(out, desc, MaterialQualityLevel::High, traits));
    CHECK(traits.blendMode == BlendMode::Masked);
    // WPO가 옮긴 높이도 grass map이 읽는다.
    CHECK(traits.usesWpo && traits.usesTerrainGrass);
    CHECK(traits.usesPdo);
    CHECK(traits.usesOpacityMask);
    CHECK(traits.castsShadow);
    // 불투명 계열은 WPO가 있으면 velocity를 쓴다.
    CHECK(traits.writesVelocity);
    // Math 그래프는 품질 칸을 읽지 않으므로 품질은 None이다(8.3절 — 수준 공유).
    CHECK(traits.quality == MaterialQualityLevel::None);
    CHECK(traits.shadingModels == out.shadingModels);

    // 기본 표면(출력만)은 WPO·PDO가 없다(결과가 없거나 상수 0).
    GraphFixture plain(env);
    MaterialTranslation plainOut(env.allocator);
    REQUIRE(Translate(plain, Traits(), plainOut));
    REQUIRE(plainOut.succeeded);
    MaterialShaderTraits plainTraits(env.allocator);
    REQUIRE(MakeMaterialShaderTraits(plainOut, Traits(), MaterialQualityLevel::None, plainTraits));
    CHECK(!plainTraits.usesWpo);
    CHECK(!plainTraits.usesPdo);
    CHECK(!plainTraits.usesOpacityMask);
    CHECK(!plainTraits.writesVelocity);

    // 반투명은 velocity가 명시 표지, 그림자는 castDynamicShadowAsMasked일 때만이다.
    MaterialTraitsDesc translucent = Traits(BlendMode::Translucent);
    translucent.translucency.pass = TranslucencyPass::AfterMotionBlur;
    GraphFixture glass(env);
    MaterialTranslation glassOut(env.allocator);
    REQUIRE(Translate(glass, translucent, glassOut));
    REQUIRE(glassOut.succeeded);
    MaterialShaderTraits glassTraits(env.allocator);
    REQUIRE(
        MakeMaterialShaderTraits(glassOut, translucent, MaterialQualityLevel::None, glassTraits));
    CHECK(!glassTraits.writesVelocity);
    CHECK(!glassTraits.castsShadow);
    // 광선의 그림자는 따로다. 반투명도 끄지 않으면 드리운다.
    CHECK(glassTraits.castsRayTracedShadow);
    CHECK(!glassTraits.responsiveAntialiasing);
    CHECK(glassTraits.translucencyPass == TranslucencyPass::AfterMotionBlur);
    translucent.outputTranslucentVelocity = true;
    translucent.castDynamicShadowAsMasked = true;
    translucent.castRayTracedShadows = false;
    translucent.responsiveAntialiasing = true;
    REQUIRE(
        MakeMaterialShaderTraits(glassOut, translucent, MaterialQualityLevel::None, glassTraits));
    CHECK(glassTraits.writesVelocity);
    CHECK(glassTraits.castsShadow);
    CHECK(!glassTraits.castsRayTracedShadow);
    CHECK(glassTraits.responsiveAntialiasing);
    CHECK(!glassTraits.velocityFromDepth);
    // 깊이로만 구하는 velocity는 velocity를 켠 반투명만이다(Renderer 54.6절).
    translucent.translucencyVelocityFromDepth = true;
    REQUIRE(
        MakeMaterialShaderTraits(glassOut, translucent, MaterialQualityLevel::None, glassTraits));
    CHECK(glassTraits.velocityFromDepth);
    translucent.outputTranslucentVelocity = false;
    REQUIRE(
        MakeMaterialShaderTraits(glassOut, translucent, MaterialQualityLevel::None, glassTraits));
    CHECK(!glassTraits.velocityFromDepth);
    // 앞층 반사는 기본이 켬이고 머티리얼이 끌 수 있다.
    CHECK(glassTraits.frontLayerTranslucency);
    MaterialTraitsDesc noFrontLayer = translucent;
    noFrontLayer.frontLayerTranslucency = false;
    REQUIRE(
        MakeMaterialShaderTraits(glassOut, noFrontLayer, MaterialQualityLevel::None, glassTraits));
    CHECK(!glassTraits.frontLayerTranslucency);
    // 반투명이 아니면 값을 버린다.
    MaterialTraitsDesc opaqueResponsive = Traits();
    opaqueResponsive.responsiveAntialiasing = true;
    opaqueResponsive.translucencyVelocityFromDepth = true;
    REQUIRE(MakeMaterialShaderTraits(glassOut, opaqueResponsive, MaterialQualityLevel::None,
                                     glassTraits));
    CHECK(!glassTraits.responsiveAntialiasing && !glassTraits.frontLayerTranslucency);
    CHECK(!glassTraits.velocityFromDepth);
    CHECK(!glassTraits.writesVelocity && !glassTraits.usesTemporalResponsiveness &&
          !glassTraits.usesMotionVectorOffset);

    // temporal 반응성·motion vector offset 출력은 이름으로 안다. 불투명은 velocity를 쓴다.
    struct VelocityOutputCase {
        StringView name;
        bool responsiveness;
    };

    const VelocityOutputCase velocityOutputs[] = {{"TemporalResponsivenessOutput", true},
                                                  {"MotionVectorWorldOffsetOutput", false}};
    for (const VelocityOutputCase& output : velocityOutputs) {
        const IrCustomOutput written[] = {
            {output.name, output.name, MaterialCustomOutputFrequency::Pixel, 1, false}};
        REQUIRE(glassOut.module.SetCustomOutputs(written));
        REQUIRE(
            MakeMaterialShaderTraits(glassOut, Traits(), MaterialQualityLevel::None, glassTraits));
        CHECK(glassTraits.writesVelocity);
        CHECK(glassTraits.usesTemporalResponsiveness == output.responsiveness);
        CHECK(glassTraits.usesMotionVectorOffset == !output.responsiveness);
        // 반투명은 velocity를 켜야 쓴다.
        REQUIRE(MakeMaterialShaderTraits(glassOut, translucent, MaterialQualityLevel::None,
                                         glassTraits));
        CHECK(!glassTraits.writesVelocity);
    }

    // grass weight 출력도 이름으로 안다. 메시는 움직이지 않는다.
    CHECK(!glassTraits.usesTerrainGrass);
    const IrCustomOutput grass[] = {
        {"GrassWeight", "GRASS_WEIGHT", MaterialCustomOutputFrequency::Pixel, 1, false}};
    REQUIRE(glassOut.module.SetCustomOutputs(grass));
    REQUIRE(MakeMaterialShaderTraits(glassOut, Traits(), MaterialQualityLevel::None, glassTraits));
    CHECK(glassTraits.usesTerrainGrass && !glassTraits.writesVelocity);
    // 물리 머티리얼 출력만 있어도 지형 충돌이 읽는다.
    const IrCustomOutput physical[] = {
        {"PhysicalMaterial", "PHYSICAL_MATERIAL", MaterialCustomOutputFrequency::Pixel, 1, false}};
    REQUIRE(glassOut.module.SetCustomOutputs(physical));
    REQUIRE(MakeMaterialShaderTraits(glassOut, Traits(), MaterialQualityLevel::None, glassTraits));
    CHECK(glassTraits.usesTerrainGrass && !glassTraits.usesWpo);
    CHECK(!glassTraits.usesSurfaceMaterialTrace);
    // 광선이 읽는 물리 재질 출력은 지형의 것과 다르다. Surface 영역만 그린다.
    const IrCustomOutput traced[] = {{"RenderTracePhysicalMaterial",
                                      "RENDER_TRACE_PHYSICAL_MATERIAL",
                                      MaterialCustomOutputFrequency::Pixel, 1, false}};
    REQUIRE(glassOut.module.SetCustomOutputs(traced));
    REQUIRE(MakeMaterialShaderTraits(glassOut, Traits(), MaterialQualityLevel::None, glassTraits));
    CHECK(glassTraits.usesSurfaceMaterialTrace && !glassTraits.usesTerrainGrass);
    MaterialTraitsDesc decalDesc = Traits();
    decalDesc.domain = MaterialDomain::DeferredDecal;
    REQUIRE(MakeMaterialShaderTraits(glassOut, decalDesc, MaterialQualityLevel::None, glassTraits));
    CHECK(!glassTraits.usesSurfaceMaterialTrace);

    // 가상 텍스처에 내는 값은 번역이 모은 그대로다.
    CHECK(glassTraits.virtualTextureOutputs == 0);
    glassOut.virtualTextureOutputMask =
        VirtualTextureOutputBit(MaterialVirtualTextureOutput::Normal) |
        VirtualTextureOutputBit(MaterialVirtualTextureOutput::Displacement);
    REQUIRE(MakeMaterialShaderTraits(glassOut, Traits(), MaterialQualityLevel::None, glassTraits));
    CHECK(glassTraits.virtualTextureOutputs == 0x82);

    // 실패한 번역은 거부한다.
    MaterialTranslation failed(env.allocator);
    CHECK(MakeMaterialShaderTraits(failed, desc, MaterialQualityLevel::None, traits).Error() ==
          ErrorCode::InvalidArgument);
}

// 후처리 출력에 pre-exposure를 곱하는 조건이다(Renderer 51.9.6절 PP6c): tone map 앞 자리, 배율 켬,
// Modulate 아님.
TEST(MaterialShaderTraits_PostPreExposedOutput) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture plain(env);
    MaterialTranslation translation(env.allocator);
    REQUIRE(Translate(plain, Traits(), translation));
    REQUIRE(translation.succeeded);
    const auto exposed = [&](BlendableLocation location, BlendMode blend, bool disabled,
                             MaterialDomain domain) noexcept {
        MaterialTraitsDesc desc;
        desc.domain = domain;
        desc.blendMode = blend;
        desc.postProcess.location = location;
        desc.postProcess.disablePreExposureScale = disabled;
        MaterialShaderTraits traits(env.allocator);
        CHECK(MakeMaterialShaderTraits(translation, desc, MaterialQualityLevel::None, traits));
        return traits.postPreExposedOutput;
    };
    const BlendableLocation before[] = {BlendableLocation::SceneColorBeforeDepthOfField,
                                        BlendableLocation::SceneColorAfterDepthOfField,
                                        BlendableLocation::TranslucencyAfterDepthOfField,
                                        BlendableLocation::ScreenSpaceReflectionInput,
                                        BlendableLocation::SceneColorBeforeBloom};
    for (const BlendableLocation location : before) {
        CHECK(exposed(location, BlendMode::Opaque, false, MaterialDomain::PostProcess));
        CHECK(exposed(location, BlendMode::Translucent, false, MaterialDomain::PostProcess));
        CHECK(!exposed(location, BlendMode::Modulate, false, MaterialDomain::PostProcess));
        CHECK(!exposed(location, BlendMode::Opaque, true, MaterialDomain::PostProcess));
        CHECK(!exposed(location, BlendMode::Opaque, false, MaterialDomain::Surface));
    }

    CHECK(!exposed(BlendableLocation::SceneColorAfterTonemapping, BlendMode::Opaque, false,
                   MaterialDomain::PostProcess));
    CHECK(!exposed(BlendableLocation::ReplacingTonemapper, BlendMode::Opaque, false,
                   MaterialDomain::PostProcess));
}

// 정규 바이트 왕복과 손상(버전·열거 범위·불 값·길이) 판정이다.
TEST(MaterialShaderTraits_CanonicalBytes) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    MaterialShaderTraits traits(env.allocator);
    traits.domain = MaterialDomain::PostProcess;
    traits.blendMode = BlendMode::AlphaComposite;
    traits.twoSided = true;
    traits.shadingModels = 0x5;
    traits.translucencyPass = TranslucencyPass::BeforeDepthOfField;
    traits.usesPdo = true;
    traits.vertexFeatures = 0x3;
    traits.pixelFeatures = 0x10;
    traits.minimumTier = MaterialCapabilityTier::Sm6;
    traits.quality = MaterialQualityLevel::Epic;
    traits.decalWrites = MaterialDecalWriteNormal | MaterialDecalWriteAmbientOcclusion;
    traits.decalResponse = DecalResponse::NormalRoughness;
    traits.clearCoatBottomNormal = true;
    traits.irisNormal = true;
    traits.usedSceneTextures = 0x80000103u;
    traits.usesDBufferLookup = true;
    traits.lightFunctionAtlasCompatible = true;
    traits.forwardScreenSpaceReflections = ForwardScreenSpaceReflectionUse::On;
    traits.contactShadows = true;
    traits.translucencyLightingMode = TranslucencyLightingMode::Surface;
    traits.translucentCustomDepthWrites = true;
    traits.postPreExposedOutput = true;
    traits.isSky = true;
    traits.alwaysEvaluatesWpo = true;
    traits.responsiveAntialiasing = true;
    traits.hasPixelAnimation = true;
    traits.velocityFromDepth = true;
    traits.usesTemporalResponsiveness = true;
    traits.usesMotionVectorOffset = true;
    traits.frontLayerTranslucency = true;
    traits.composesTransmittance = true;
    traits.usesTerrainGrass = true;
    traits.usesDisplacement = true;
    traits.castsRayTracedShadow = false;
    traits.virtualTextureOutputs = 0xA5;
    traits.usesVirtualTexture = true;
    traits.usesSurfaceMaterialTrace = true;
    traits.animatesPixelShape = true;
    String bent(env.allocator);
    REQUIRE(bent.TryAssign("BentNormal"));
    REQUIRE(traits.customOutputs.TryPushBack(Move(bent)));

    Array<uint8> bytes(env.allocator);
    REQUIRE(WriteMaterialShaderTraits(traits, bytes));
    MaterialShaderTraits read(env.allocator);
    usize consumed = 0;
    REQUIRE(ReadMaterialShaderTraits(bytes.View(), read, consumed));
    CHECK(consumed == bytes.Size());
    Array<uint8> again(env.allocator);
    REQUIRE(WriteMaterialShaderTraits(read, again));
    CHECK(again.Size() == bytes.Size());
    for (usize at = 0; at < bytes.Size() && at < again.Size(); ++at) {
        CHECK(again[at] == bytes[at]);
    }

    REQUIRE(read.customOutputs.Size() == 1);
    CHECK(read.customOutputs[0].View() == StringView("BentNormal"));

    // 고정 부분 읽기(MSR20)는 같은 칸과 이름 수, 같은 consumed를 준다.
    MaterialShaderTraitsFixed fixed;
    usize fixedConsumed = 0;
    REQUIRE(ReadMaterialShaderTraitsFixed(bytes.View(), fixed, fixedConsumed));
    CHECK(fixedConsumed == bytes.Size());
    CHECK(fixed.domain == traits.domain);
    CHECK(fixed.blendMode == traits.blendMode);
    CHECK(fixed.twoSided == traits.twoSided);
    CHECK(fixed.shadingModels == traits.shadingModels);
    CHECK(fixed.translucencyPass == traits.translucencyPass);
    CHECK(fixed.castsShadow == traits.castsShadow);
    CHECK(fixed.usesPdo == traits.usesPdo);
    CHECK(fixed.vertexFeatures == traits.vertexFeatures);
    CHECK(fixed.pixelFeatures == traits.pixelFeatures);
    CHECK(fixed.minimumTier == traits.minimumTier);
    CHECK(fixed.quality == traits.quality);
    CHECK(fixed.customOutputCount == 1);
    CHECK(fixed.decalWrites == traits.decalWrites);
    CHECK(fixed.decalResponse == traits.decalResponse);
    CHECK(read.decalWrites == traits.decalWrites);
    CHECK(read.decalResponse == traits.decalResponse);
    CHECK(fixed.clearCoatBottomNormal && read.clearCoatBottomNormal);
    CHECK(fixed.irisNormal && read.irisNormal);
    CHECK(fixed.usedSceneTextures == traits.usedSceneTextures);
    CHECK(read.usedSceneTextures == traits.usedSceneTextures);
    CHECK(fixed.usesDBufferLookup && read.usesDBufferLookup);
    CHECK(fixed.lightFunctionAtlasCompatible && read.lightFunctionAtlasCompatible);
    CHECK(fixed.forwardScreenSpaceReflections == ForwardScreenSpaceReflectionUse::On &&
          read.forwardScreenSpaceReflections == ForwardScreenSpaceReflectionUse::On);
    CHECK(fixed.contactShadows && read.contactShadows);
    CHECK(fixed.translucencyLightingMode == TranslucencyLightingMode::Surface &&
          read.translucencyLightingMode == TranslucencyLightingMode::Surface);
    CHECK(fixed.translucentCustomDepthWrites && read.translucentCustomDepthWrites);
    CHECK(fixed.postPreExposedOutput && read.postPreExposedOutput);
    CHECK(fixed.isSky && read.isSky);
    CHECK(fixed.alwaysEvaluatesWpo && read.alwaysEvaluatesWpo);
    CHECK(fixed.responsiveAntialiasing && read.responsiveAntialiasing);
    CHECK(fixed.hasPixelAnimation && read.hasPixelAnimation);
    CHECK(fixed.velocityFromDepth && read.velocityFromDepth);
    CHECK(fixed.usesTemporalResponsiveness && read.usesTemporalResponsiveness);
    CHECK(fixed.usesMotionVectorOffset && read.usesMotionVectorOffset);
    CHECK(fixed.frontLayerTranslucency && read.frontLayerTranslucency);
    CHECK(fixed.composesTransmittance && read.composesTransmittance);
    CHECK(fixed.usesTerrainGrass && read.usesTerrainGrass);
    CHECK(fixed.usesDisplacement && read.usesDisplacement);
    CHECK(!fixed.castsRayTracedShadow && !read.castsRayTracedShadow);
    CHECK(fixed.virtualTextureOutputs == 0xA5 && read.virtualTextureOutputs == 0xA5);
    CHECK(fixed.usesVirtualTexture && read.usesVirtualTexture);
    CHECK(fixed.usesSurfaceMaterialTrace && read.usesSurfaceMaterialTrace);
    CHECK(fixed.animatesPixelShape && read.animatesPixelShape);

    // 버전(0번 byte)·domain(4번)·불 값(9번)·closure 표면의 모델
    // 집합(37–40번 — 버전 14)·decal 쓰기(41번)·decal 응답(42번 — 버전 4)·ClearCoat
    // 아래 법선(43번 — 버전 5, Renderer 32.4절 RS9a2)·Eye 홍채 법선(44번 — 버전 7, 32.10.4절
    // RS9b5b)·DBuffer 조회(49번 — 버전 6, scene texture 집합 45–48번 뒤)·광원 함수 atlas 호환(50번
    // — 버전 8, 32.14.7절 RS9e4)·Forward+ SSR 사용(51번 — 버전 9, 34.2절 RS10d, 3 이상)·반투명
    // contact shadow(52번 — 버전 10, 34.2절 RS10f)·반투명 조명 방식(53번 — 버전 11, 52.12절
    // TLV6a, 6 이상)·반투명 custom depth(54번 — 버전 12, 51.9.5절)·후처리 출력 pre-exposure(55번 —
    // 버전 13, 51.9.6절)·하늘(56번 — 버전 15, 53.2절)·늘
    // WPO 평가(57번 — 버전 16, 53.5절)·responsive AA(58번 — 버전 17, 53.8절)·화소 애니메이션(59번 —
    // 버전 18, 54.1절)·깊이로만 구하는 velocity·temporal 반응성·motion vector offset(60–62번 — 버전
    // 19, 54.6절)·앞층 반사(63번 — 버전 20, 37.5r절)·투과 합성(64번 — 버전 21, LayeredSurface
    // 10.3절)·grass weight(65번 — 버전 22, 55.7절)·변위(66번 — 버전 23, Polyte 9장)·광선의
    // 그림자(67번 — 버전 24, RayScene 1.4절)·가상 텍스처
    // 읽기(69번 — 버전 26, VirtualTexture 7.6절)·표면 물리 재질 trace(70번 — 버전 27, 21.6절)·
    // 달라지는 화소의 모양(71번 — 버전 28, VirtualShadows 9.7절)을 망가뜨리면 CorruptData, 잘린
    // 바이트도 같다. 가상 텍스처의 출력(68번 — 버전 25, VirtualTexture 6.3절)은 여덟 bit가 모두
    // 뜻이 있다.
    REQUIRE(bytes[41] == traits.decalWrites);
    REQUIRE(bytes[42] == static_cast<uint8>(traits.decalResponse));
    REQUIRE(bytes[43] == 1);
    REQUIRE(bytes[44] == 1);
    REQUIRE(bytes[45] == 0x03);
    REQUIRE(bytes[48] == 0x80);
    REQUIRE(bytes[49] == 1);
    REQUIRE(bytes[50] == 1);
    REQUIRE(bytes[51] == static_cast<uint8>(ForwardScreenSpaceReflectionUse::On));
    REQUIRE(bytes[52] == 1);
    REQUIRE(bytes[53] == static_cast<uint8>(TranslucencyLightingMode::Surface));
    REQUIRE(bytes[54] == 1);
    REQUIRE(bytes[55] == 1);
    REQUIRE(bytes[56] == 1);
    REQUIRE(bytes[57] == 1);
    REQUIRE(bytes[58] == 1);
    REQUIRE(bytes[59] == 1);
    REQUIRE(bytes[60] == 1);
    REQUIRE(bytes[61] == 1);
    REQUIRE(bytes[62] == 1);
    REQUIRE(bytes[63] == 1);
    REQUIRE(bytes[64] == 1);
    REQUIRE(bytes[65] == 1);
    REQUIRE(bytes[66] == 1);
    REQUIRE(bytes[67] == 0);
    REQUIRE(bytes[68] == 0xA5);
    REQUIRE(bytes[69] == 1);
    REQUIRE(bytes[70] == 1);
    REQUIRE(bytes[71] == 1);
    const usize corruptAt[] = {0,  4,  9,  40, 41, 42, 43, 44, 49, 50, 51, 52, 53, 54, 55,
                               56, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 69, 70, 71};
    for (usize at : corruptAt) {
        Array<uint8> broken(env.allocator);
        REQUIRE(broken.TryAppend(bytes.View()));
        broken[at] = 0xff;
        CHECK(ReadMaterialShaderTraits(broken.View(), read, consumed).Error() ==
              ErrorCode::CorruptData);
        CHECK(ReadMaterialShaderTraitsFixed(broken.View(), fixed, consumed).Error() ==
              ErrorCode::CorruptData);
    }

    CHECK(ReadMaterialShaderTraitsFixed(Span<const uint8>(bytes.Data(), bytes.Size() - 1), fixed,
                                        consumed)
              .Error() == ErrorCode::CorruptData);

    CHECK(
        ReadMaterialShaderTraits(Span<const uint8>(bytes.Data(), bytes.Size() - 1), read, consumed)
            .Error() == ErrorCode::CorruptData);
}

} // namespace material_shader_traits_tests_file
