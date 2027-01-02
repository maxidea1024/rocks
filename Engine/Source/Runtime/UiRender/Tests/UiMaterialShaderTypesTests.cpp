#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <ShaderCore/ShaderLibrary.h>
#include <ShaderCore/ShaderLibraryContents.h>
#include <ShaderCore/ShaderPermutation.h>
#include <ShaderCore/ShaderType.h>
#include <TestSupport/Test.h>
#include <UiRender/UiShaderTypes.h>

// UI 머티리얼 pass 타입 거르기·열거 시험이다(Docs/Design/UiToolkit 41.4절 b1).
using namespace rocks;

namespace ui_material_shader_types_tests_file {

namespace {

using material::MaterialCapabilityTier;
using material::MaterialShaderTraits;

SystemAllocator& TestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

shader::ShaderFormatFacts Facts(shader::ShaderCapabilityTier tier) noexcept {
    shader::ShaderFormatFacts facts;
    CHECK(shader::SetShaderFormatFactsId(facts, "TEST_UI"));
    facts.capabilityTier = tier;
    return facts;
}

struct TraitsOptions {
    MaterialDomain domain = MaterialDomain::UserInterface;
    bool engineDefaultMaterial = false;
    MaterialCapabilityTier minimumTier = MaterialCapabilityTier::Mobile;
};

Array<uint8> TraitsBytes(const TraitsOptions& options) noexcept {
    MaterialShaderTraits traits(TestAllocator());
    traits.domain = options.domain;
    traits.engineDefaultMaterial = options.engineDefaultMaterial;
    traits.minimumTier = options.minimumTier;
    traits.shadingModels = 1u << static_cast<uint32>(ShadingModel::Unlit);
    Array<uint8> bytes(TestAllocator());
    CHECK(material::WriteMaterialShaderTraits(traits, bytes));
    return bytes;
}

bool Compiles(const TraitsOptions& options, shader::ShaderCapabilityTier tier) noexcept {
    const Array<uint8> bytes = TraitsBytes(options);
    return ui::UiMaterialPassShouldCompile(bytes.View(), shader::NoVertexInputType, 0, Facts(tier));
}

const shader::ShaderTypeDesc* FindType(const shader::ShaderTypeName& name) noexcept {
    for (const shader::ShaderTypeDesc* type : ui::UiShaderTypes()) {
        if (type->nameHash == name.hash) {
            return type;
        }
    }

    return nullptr;
}

} // namespace

TEST(UiRender_MaterialPassFilter) {
    using Tier = shader::ShaderCapabilityTier;
    // UserInterface 영역은 컴파일하고, 엔진 기본 머티리얼은 영역과 상관없이 컴파일한다(결정 2).
    CHECK(Compiles({}, Tier::Mobile));
    CHECK(
        Compiles({.domain = MaterialDomain::Surface, .engineDefaultMaterial = true}, Tier::Mobile));
    // 그 밖의 영역은 컴파일하지 않는다(UE MD_UI 필터).
    CHECK(!Compiles({.domain = MaterialDomain::Surface}, Tier::Sm6));
    CHECK(!Compiles({.domain = MaterialDomain::PostProcess}, Tier::Sm6));
    // 형식 능력 등급이 minimumTier보다 낮으면 컴파일하지 않는다.
    CHECK(!Compiles({.minimumTier = MaterialCapabilityTier::Sm5}, Tier::Mobile));
    CHECK(Compiles({.minimumTier = MaterialCapabilityTier::Sm5}, Tier::Sm5));
    CHECK(!Compiles({.minimumTier = MaterialCapabilityTier::Sm6}, Tier::Sm5));
    CHECK(Compiles({.minimumTier = MaterialCapabilityTier::Sm6}, Tier::Sm6));
    // 기본 머티리얼도 등급 조건은 지킨다.
    CHECK(!Compiles({.domain = MaterialDomain::Surface,
                     .engineDefaultMaterial = true,
                     .minimumTier = MaterialCapabilityTier::Sm6},
                    Tier::Sm5));
}

TEST(UiRender_MaterialPassFilterRejectsCorruptTraits) {
    // 읽지 못하는 traits는 계약 위반이다(Error 로그와 false).
    const uint8 corrupt[] = {0xFF, 0xFF, 0xFF};
    CHECK(!ui::UiMaterialPassShouldCompile(Span<const uint8>(corrupt), shader::NoVertexInputType, 0,
                                           Facts(shader::ShaderCapabilityTier::Sm6)));
    // 뒤에 남는 byte도 손상이다.
    Array<uint8> bytes = TraitsBytes({});
    REQUIRE(bytes.TryPushBack(0));
    CHECK(!ui::UiMaterialPassShouldCompile(bytes.View(), shader::NoVertexInputType, 0,
                                           Facts(shader::ShaderCapabilityTier::Sm6)));
}

TEST(UiRender_MaterialPassTypeDescs) {
    const shader::ShaderTypeDesc* vertex = FindType(ui::UiMaterialVertexType);
    const shader::ShaderTypeDesc* pixel = FindType(ui::UiMaterialPixelType);
    REQUIRE(vertex != nullptr);
    REQUIRE(pixel != nullptr);
    // 머티리얼 셰이더 타입이고 정점 입력 축이 없다(UE FSlateMaterialShaderVS·PS — 결정 1).
    CHECK(vertex->flags == shader::ShaderTypeMaterialShader);
    CHECK(pixel->flags == shader::ShaderTypeMaterialShader);
    CHECK(vertex->materialShouldCompile == &ui::UiMaterialPassShouldCompile);
    CHECK(pixel->materialShouldCompile == &ui::UiMaterialPassShouldCompile);
    CHECK(vertex->permutation.dimensions.IsEmpty());
    // 모양 × 대상 공간이고(53.8절 4항), 순열 id 함수가 도메인 부호화와 같다.
    REQUIRE(pixel->permutation.dimensions.Size() == 2);
    CHECK(shader::ValidateShaderPermutationDomain(pixel->permutation).Value() ==
          ui::UiMaterialPixelPermutationCount);
    for (const ui::UiMaterialShape shape :
         {ui::UiMaterialShape::Default, ui::UiMaterialShape::RoundedBox}) {
        for (const bool gamma : {false, true}) {
            const uint32 values[] = {static_cast<uint32>(shape), gamma ? 1u : 0u};
            CHECK(shader::EncodeShaderPermutation(pixel->permutation, values).Value() ==
                  ui::UiMaterialPixelPermutation(shape, gamma));
        }
    }
}

// 이미지·보관·둥근 이미지 픽셀 셰이더는 대상의 공간과 읽는 텍스처를(보관 표면은 렌더 타깃
// 둘만), 나머지 그림 셰이더는 대상 공간만 순열로 갖는다. UiPixelPermutation이 두 도메인 부호화와
// 같다(53.8절 4항).
TEST(UiRender_PixelPermutationsFollowTheBlendSpace) {
    for (const shader::ShaderTypeName& name :
         {ui::UiImagePixelType, ui::UiRetainedPixelType, ui::UiRoundedImagePixelType}) {
        const shader::ShaderTypeDesc* type = FindType(name);
        REQUIRE(type != nullptr);
        REQUIRE(type->permutation.dimensions.Size() == 2);
        const bool retained = name.hash == ui::UiRetainedPixelType.hash;
        const uint32 sources = retained ? 2u : ui::UiPictureSourceCount;
        CHECK(shader::ShaderPermutationValueCount(type->permutation.dimensions[1]) == sources);
        for (const bool output : {false, true}) {
            for (uint32 source = 0; source < sources; ++source) {
                const uint32 values[] = {output ? 1u : 0u, source};
                CHECK(shader::EncodeShaderPermutation(type->permutation, values).Value() ==
                      ui::UiPixelPermutation(output, static_cast<ui::UiPictureSource>(source)));
            }
        }
    }

    for (const shader::ShaderTypeName& name :
         {ui::UiSolidPixelType, ui::UiMaskPixelType, ui::UiAlphaMaskPixelType,
          ui::UiRoundedBoxPixelType, ui::UiLinePixelType, ui::UiSdfTextPixelType,
          ui::UiMsdfTextPixelType}) {
        const shader::ShaderTypeDesc* type = FindType(name);
        REQUIRE(type != nullptr);
        REQUIRE(type->permutation.dimensions.Size() == 1);
        const uint32 gamma[] = {1u};
        CHECK(shader::EncodeShaderPermutation(type->permutation, gamma).Value() ==
              ui::UiPixelPermutation(true));
    }
}

// 섞는 방법을 고르는 이미지 셰이더의 순열 번호가 도메인 부호화와 같다(Docs/Design/ScreenCanvas
// 5.3절).
TEST(UiRender_ImageBlendPermutationsMatchTheDomain) {
    const shader::ShaderTypeDesc* type = FindType(ui::UiImageBlendPixelType);
    REQUIRE(type != nullptr);
    REQUIRE(type->permutation.dimensions.Size() == 3);
    for (uint32 output = 0; output < ui::UiBlendOutputCount; ++output) {
        for (const bool gamma : {false, true}) {
            for (uint32 source = 0; source < ui::UiPictureSourceCount; ++source) {
                const uint32 values[] = {gamma ? 1u : 0u, source, output};
                CHECK(shader::EncodeShaderPermutation(type->permutation, values).Value() ==
                      ui::UiImageBlendPermutation(gamma, static_cast<ui::UiPictureSource>(source),
                                                  static_cast<ui::UiBlendOutput>(output)));
            }
        }
    }

    CHECK(FindType(ui::UiSolidPremultipliedPixelType) != nullptr);
}

TEST(UiRender_MaterialPassEnumeration) {
    const shader::ShaderFormatFacts facts = Facts(shader::ShaderCapabilityTier::Sm6);
    ContentHash setId{};
    setId.bytes[0] = 0x5A;
    const uint64 bundle = shader::MaterialShaderBundleId(setId);
    const auto count = [&](const TraitsOptions& options, const shader::ShaderTypeName& type,
                           usize& total) noexcept {
        const Array<uint8> bytes = TraitsBytes(options);
        Array<shader::ShaderLibraryCombination> plans(TestAllocator());
        CHECK(shader::EnumerateMaterialShaderCombinations(
            ui::UiShaderTypes(), Span<const shader::ShaderVertexInputType>(), facts, bytes.View(),
            bundle, false, plans));
        total = plans.Size();
        usize matching = 0;
        for (const shader::ShaderLibraryCombination& plan : plans) {
            if (plan.type->nameHash == type.hash) {
                CHECK(plan.vertexInputType == shader::NoVertexInputType);
                ++matching;
            }
        }

        return matching;
    };

    // UserInterface 머티리얼은 정점 하나·픽셀 순열 넷(모양 × 대상 공간)이다.
    usize total = 0;
    CHECK(count({}, ui::UiMaterialVertexType, total) == 1);
    CHECK(count({}, ui::UiMaterialPixelType, total) == ui::UiMaterialPixelPermutationCount);
    CHECK(total == 1 + ui::UiMaterialPixelPermutationCount);
    // Surface 머티리얼에는 UI pass가 없다.
    CHECK(count({.domain = MaterialDomain::Surface}, ui::UiMaterialPixelType, total) == 0);
    CHECK(total == 0);
    // 엔진 기본 머티리얼은 UI pass도 컴파일한다.
    CHECK(count({.domain = MaterialDomain::Surface, .engineDefaultMaterial = true},
                ui::UiMaterialPixelType, total) == ui::UiMaterialPixelPermutationCount);
}

} // namespace ui_material_shader_types_tests_file
