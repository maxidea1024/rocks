#include <Core/Containers/Array.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <MaterialSchema/Nodes/MaterialAttributes/BlendAttributesProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/BlendAttributesProperties.h>
#include <MaterialSchema/Nodes/MaterialAttributes/ShadingModelProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/ShadingModelProperties.h>
#include <MaterialSchema/Nodes/Surface/SurfaceSlabProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceSlabProperties.h>

#include "MaterialGraphFixture.h"

// LS-G3 시험이다(Docs/Design/MaterialSystem 6.11절 개정 84): UE 예산 루프(SubstrateTranslatorCommon
// :624–1430)의 저장 배치 결과(종류·분류·closure 수·화소당 uint·기능·단순화)를 Blendable·Adaptive
// 예산으로 본다. 기대 byte는 UE 셈을 손으로 따른 값이다(LayeredSurface LS0 = UE 5.8 배치).
using namespace rocks;
using namespace rocks::material;
namespace material_surface_budget_tests_file {

using namespace material_graph_fixture;

namespace {

Guid BudgetSlab(GraphFixture& fixture) noexcept {
    SurfaceSlabProperties properties;
    return fixture.Add("Material.SurfaceSlab", fixture.env.Save(properties));
}

// key 입력마다 상수를 이은 slab이다.
Guid BudgetFeatureSlab(GraphFixture& fixture, Span<const StringView> keys) noexcept {
    const Guid slab = BudgetSlab(fixture);
    for (StringView key : keys) {
        fixture.Connect(AddConstant(fixture, 0.5f), "Result", slab, key);
    }

    return slab;
}

MaterialTranslationTarget Adaptive(uint32 bytes, uint32 closures) noexcept {
    MaterialTranslationTarget target;
    target.surfaceStorage = MaterialSurfaceStorage::Adaptive;
    target.surfaceBytesPerPixel = bytes;
    target.surfaceClosuresPerPixel = closures;
    return target;
}

// 두 slab을 type 연산으로 잇는다(blending 속성 기본값 — 끔).
Guid BudgetJoin(GraphFixture& fixture, StringView type, Guid first, StringView firstKey,
                Guid second, StringView secondKey) noexcept {
    const Guid node = fixture.Add(type);
    fixture.Connect(first, "Result", node, firstKey);
    fixture.Connect(second, "Result", node, secondKey);
    fixture.Connect(node, "Result", OutputNodeId, "Surface");
    return node;
}

constexpr uint16 EdgeAndFuzz = static_cast<uint16>(SurfaceFeatureBit(SurfaceFeature::EdgeColor) |
                                                   SurfaceFeatureBit(SurfaceFeature::Fuzz));
constexpr StringView EdgeFuzzKeys[] = {"F90", "FuzzAmount"};

// Adaptive 넉넉한 예산이다(UE 기본 80 byte·closure 4).
constexpr uint32 RoomyBytes = 80;
constexpr uint32 RoomyClosures = 4;

} // namespace

// Surface 미연결은 UE 기본 BSDF(기능 없는 slab 하나)다: SingleSlab·Simple·closure 1·uint 2.
TEST(MaterialSurfaceBudget_DefaultSlab) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out));
    REQUIRE(out.succeeded);
    CHECK(out.surfaceLayout.materialType == SurfaceMaterialType::SingleSlab);
    CHECK(out.surfaceLayout.complexity == SurfaceComplexity::Simple);
    CHECK(out.surfaceLayout.closureCount == 1);
    CHECK(out.surfaceLayout.uintPerPixel == 2);
    CHECK(out.surfaceLayout.features == 0);
    CHECK(!out.surfaceLayout.simplified);
}

// slab 기능(F90 → EdgeColor, FuzzAmount → Fuzz)은 Single 분류다. Blendable은 기능 byte를 세지
// 않아 4 + 8 = 12(uint 3), Adaptive는 EdgeColor 4·Fuzz 4를 더해 20(uint 5)이다.
TEST(MaterialSurfaceBudget_SlabFeatures) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const MaterialTranslationTarget targets[] = {MaterialTranslationTarget{},
                                                 Adaptive(RoomyBytes, RoomyClosures)};
    const uint8 uints[] = {3, 5};
    for (usize at = 0; at < 2; ++at) {
        GraphFixture fixture(env);
        fixture.Connect(BudgetFeatureSlab(fixture, EdgeFuzzKeys), "Result", OutputNodeId,
                        "Surface");
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, Traits(), out, targets[at]));
        REQUIRE(out.succeeded);
        CHECK(out.surfaceLayout.features == EdgeAndFuzz);
        CHECK(out.surfaceLayout.complexity == SurfaceComplexity::Single);
        CHECK(out.surfaceLayout.closureCount == 1);
        CHECK(out.surfaceLayout.uintPerPixel == uints[at]);
    }
}

// 글린트는 특수 복합이다: 머리 4 + 기저 4 + 상태 4 + 8 + 글린트 16 = 36(uint 9). Blendable은 F0에
// 구우므로 기능 없는 slab과 같다(uint 2).
TEST(MaterialSurfaceBudget_Glint) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const MaterialTranslationTarget targets[] = {MaterialTranslationTarget{},
                                                 Adaptive(RoomyBytes, RoomyClosures)};
    const uint8 uints[] = {2, 9};
    const SurfaceComplexity complexities[] = {SurfaceComplexity::Simple,
                                              SurfaceComplexity::ComplexSpecial};
    constexpr StringView GlintKeys[] = {"GlintValue"};
    for (usize at = 0; at < 2; ++at) {
        GraphFixture fixture(env);
        fixture.Connect(BudgetFeatureSlab(fixture, GlintKeys), "Result", OutputNodeId, "Surface");
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, Traits(), out, targets[at]));
        REQUIRE(out.succeeded);
        CHECK(out.surfaceLayout.features == SurfaceFeatureBit(SurfaceFeature::Glint));
        CHECK(out.surfaceLayout.complexity == complexities[at]);
        CHECK(out.surfaceLayout.closureCount == 1);
        CHECK(out.surfaceLayout.uintPerPixel == uints[at]);
    }
}

// Adaptive에서 섞지 않는 Horizontal은 closure 둘(MultipleSlabs·Complex): 머리 4 + 공유 기저 8 +
// slab마다 4 + 8 = 36(uint 9). Blendable은 closure 1로 섞어(단순화) Simple slab 8(uint 2)이다.
TEST(MaterialSurfaceBudget_HorizontalClosures) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture adaptive(env);
    BudgetJoin(adaptive, "Material.SurfaceHorizontalMix", BudgetSlab(adaptive), "Background",
               BudgetSlab(adaptive), "Foreground");
    MaterialTranslation adaptiveOut(env.allocator);
    REQUIRE(Translate(adaptive, Traits(), adaptiveOut, Adaptive(RoomyBytes, RoomyClosures)));
    REQUIRE(adaptiveOut.succeeded);
    CHECK(adaptiveOut.surfaceLayout.materialType == SurfaceMaterialType::MultipleSlabs);
    CHECK(adaptiveOut.surfaceLayout.complexity == SurfaceComplexity::Complex);
    CHECK(adaptiveOut.surfaceLayout.closureCount == 2);
    CHECK(adaptiveOut.surfaceLayout.uintPerPixel == 9);
    CHECK(!adaptiveOut.surfaceLayout.simplified);

    GraphFixture blendable(env);
    BudgetJoin(blendable, "Material.SurfaceHorizontalMix", BudgetSlab(blendable), "Background",
               BudgetSlab(blendable), "Foreground");
    MaterialTranslation blendableOut(env.allocator);
    REQUIRE(Translate(blendable, Traits(), blendableOut));
    REQUIRE(blendableOut.succeeded);
    CHECK(blendableOut.surfaceLayout.materialType == SurfaceMaterialType::SingleSlab);
    CHECK(blendableOut.surfaceLayout.complexity == SurfaceComplexity::Simple);
    CHECK(blendableOut.surfaceLayout.closureCount == 1);
    CHECK(blendableOut.surfaceLayout.uintPerPixel == 2);
    CHECK(blendableOut.surfaceLayout.simplified);
}

// Vertical의 아래층은 색 무게(12)다: 머리 4 + 기저 8 + 위 4 + 8 + 아래 12 + 8 = 44(uint 11).
TEST(MaterialSurfaceBudget_VerticalColoredWeight) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    BudgetJoin(fixture, "Material.SurfaceVerticalLayer", BudgetSlab(fixture), "Top",
               BudgetSlab(fixture), "Base");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out, Adaptive(RoomyBytes, RoomyClosures)));
    REQUIRE(out.succeeded);
    CHECK(out.surfaceLayout.closureCount == 2);
    CHECK(out.surfaceLayout.uintPerPixel == 11);
    CHECK(out.surfaceLayout.complexity == SurfaceComplexity::Complex);
}

// closure 예산 1이면 Vertical에 blending을 켜 closure 하나로 단순화한다.
TEST(MaterialSurfaceBudget_ClosureBudgetSimplifies) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    BudgetJoin(fixture, "Material.SurfaceVerticalLayer", BudgetSlab(fixture), "Top",
               BudgetSlab(fixture), "Base");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out, Adaptive(RoomyBytes, 1)));
    REQUIRE(out.succeeded);
    CHECK(out.surfaceLayout.closureCount == 1);
    CHECK(out.surfaceLayout.materialType == SurfaceMaterialType::SingleSlab);
    CHECK(out.surfaceLayout.simplified);
}

// byte 예산 20: 기능 slab 둘(각 4 + 8 + 4 + 4)과 머리·기저 12 = 52라 넘는다. Horizontal에
// blending을 켜면 기능 합의 single slab 4 + 8 + 4 + 4 = 20이라 맞는다(uint 5, Single).
TEST(MaterialSurfaceBudget_ByteBudgetSimplifies) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    BudgetJoin(fixture, "Material.SurfaceHorizontalMix", BudgetFeatureSlab(fixture, EdgeFuzzKeys),
               "Background", BudgetFeatureSlab(fixture, EdgeFuzzKeys), "Foreground");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out, Adaptive(20, RoomyClosures)));
    REQUIRE(out.succeeded);
    CHECK(out.surfaceLayout.closureCount == 1);
    CHECK(out.surfaceLayout.uintPerPixel == 5);
    CHECK(out.surfaceLayout.complexity == SurfaceComplexity::Single);
    CHECK(out.surfaceLayout.features == EdgeAndFuzz);
    CHECK(out.surfaceLayout.simplified);
}

// 접을 연산이 없는 slab 하나도 예산을 넘으면 기능을 끈다: 글린트 36(uint 9)이 20을 넘어 Simple
// slab 8(uint 2)이 된다.
TEST(MaterialSurfaceBudget_LoneSlabSimplifies) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    constexpr StringView GlintKeys[] = {"GlintValue"};
    GraphFixture fixture(env);
    fixture.Connect(BudgetFeatureSlab(fixture, GlintKeys), "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out, Adaptive(20, RoomyClosures)));
    REQUIRE(out.succeeded);
    CHECK(out.surfaceLayout.closureCount == 1);
    CHECK(out.surfaceLayout.uintPerPixel == 2);
    CHECK(out.surfaceLayout.complexity == SurfaceComplexity::Simple);
    CHECK(out.surfaceLayout.features == 0);
    CHECK(out.surfaceLayout.simplified);
}

// Hair는 전용 부호화(머리 없음): 4 + 8 = 12(uint 3), Complex, 종류 Hair, 기능 Hair.
TEST(MaterialSurfaceBudget_Hair) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    fixture.Connect(fixture.Add("Material.SurfaceHair"), "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out, Adaptive(RoomyBytes, RoomyClosures)));
    REQUIRE(out.succeeded);
    CHECK(out.surfaceLayout.materialType == SurfaceMaterialType::Hair);
    CHECK(out.surfaceLayout.complexity == SurfaceComplexity::Complex);
    CHECK(out.surfaceLayout.uintPerPixel == 3);
    CHECK(out.surfaceLayout.features == SurfaceFeatureBit(SurfaceFeature::Hair));
}

// 영역이 종류를 먼저 정한다(UE 순서 — LightFunction·PostProcess·UserInterface·Decal).
TEST(MaterialSurfaceBudget_DomainTypes) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid unlit = fixture.Add("Material.SurfacePostProcess");
    fixture.Connect(unlit, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(BlendMode::Opaque, MaterialDomain::PostProcess), out));
    REQUIRE(out.succeeded);
    CHECK(out.surfaceLayout.materialType == SurfaceMaterialType::PostProcess);
}

// 속성 집합의 ShadingModel 칸이 값으로 갈리는 고전 preset은 slab 최악 경우 BSDF 하나다(UE
// MES:632–662 — 연산 차단용 후보 비트는 종류에 넣지 않는다): {DefaultLit, Hair} → SingleSlab,
// {Unlit} 하나 → Unlit.
TEST(MaterialSurfaceBudget_DynamicClassicType) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const struct {
        ShadingModelPreset first;
        ShadingModelPreset second;
        SurfaceMaterialType expected;
    } cases[] = {
        {ShadingModelPreset::DefaultLit, ShadingModelPreset::Hair, SurfaceMaterialType::SingleSlab},
        {ShadingModelPreset::Unlit, ShadingModelPreset::Unlit, SurfaceMaterialType::Unlit},
    };
    for (const auto& item : cases) {
        GraphFixture fixture(env);
        const Guid a = fixture.Add("Material.MakeAttributes");
        const Guid b = fixture.Add("Material.MakeAttributes");
        ShadingModelProperties first;
        first.shadingModel = item.first;
        ShadingModelProperties second;
        second.shadingModel = item.second;
        fixture.Connect(fixture.Add("Material.ShadingModel", env.Save(first)), "Result", a,
                        "ShadingModel");
        fixture.Connect(fixture.Add("Material.ShadingModel", env.Save(second)), "Result", b,
                        "ShadingModel");
        BlendAttributesProperties properties;
        const Guid blend = fixture.Add("Material.BlendAttributes", env.Save(properties));
        fixture.Connect(a, "Result", blend, "A");
        fixture.Connect(b, "Result", blend, "B");
        fixture.Connect(AddVarying(fixture, 0.5f), "Result", blend, "Alpha");
        fixture.Connect(blend, "Result", OutputNodeId, "Attributes");
        MaterialTraitsDesc traits = Traits();
        traits.useMaterialAttributes = true;
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, traits, out));
        REQUIRE(out.succeeded);
        CHECK(out.surfaceLayout.materialType == item.expected);
        CHECK(out.surfaceLayout.closureCount == 1);
    }
}

// traits 정규 바이트가 저장 배치를 왕복하고, 범위 밖 값은 손상이다(traits 버전 2).
TEST(MaterialSurfaceBudget_TraitsRoundTrip) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    MaterialShaderTraits traits(env.allocator);
    traits.surface.materialType = SurfaceMaterialType::MultipleSlabs;
    traits.surface.complexity = SurfaceComplexity::Complex;
    traits.surface.closureCount = 2;
    traits.surface.uintPerPixel = 9;
    traits.surface.features = EdgeAndFuzz;
    traits.surface.simplified = true;
    traits.surface.layeredShadingModels = 0x8012;
    Array<uint8> bytes(env.allocator);
    REQUIRE(WriteMaterialShaderTraits(traits, bytes));
    MaterialShaderTraits read(env.allocator);
    usize consumed = 0;
    REQUIRE(ReadMaterialShaderTraits(bytes.View(), read, consumed));
    CHECK(read.surface.materialType == SurfaceMaterialType::MultipleSlabs);
    CHECK(read.surface.complexity == SurfaceComplexity::Complex);
    CHECK(read.surface.closureCount == 2);
    CHECK(read.surface.uintPerPixel == 9);
    CHECK(read.surface.features == EdgeAndFuzz);
    CHECK(read.surface.simplified);
    CHECK(read.surface.layeredShadingModels == 0x8012);

    // 없는 shading model 비트는 손상이다.
    traits.surface.layeredShadingModels = 0x10000;
    Array<uint8> unknown(env.allocator);
    REQUIRE(WriteMaterialShaderTraits(traits, unknown));
    CHECK(ReadMaterialShaderTraits(unknown.View(), read, consumed).Error() ==
          ErrorCode::CorruptData);
    traits.surface.layeredShadingModels = 0;

    // closure 0은 손상이다.
    traits.surface.closureCount = 0;
    Array<uint8> bad(env.allocator);
    REQUIRE(WriteMaterialShaderTraits(traits, bad));
    CHECK(ReadMaterialShaderTraits(bad.View(), read, consumed).Error() == ErrorCode::CorruptData);
}

} // namespace material_surface_budget_tests_file
