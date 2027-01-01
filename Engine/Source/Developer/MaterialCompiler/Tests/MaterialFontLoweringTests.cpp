#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialCompiler/MaterialFontFacts.h>
#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialCompiler/MaterialTextureSamplerType.h>
#include <MaterialSchema/Nodes/Font/FontSampleParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Font/FontSampleParameterProperties.h>
#include <MaterialSchema/Nodes/Font/FontSampleProperties.generated.h>
#include <MaterialSchema/Nodes/Font/FontSampleProperties.h>

#include "MaterialFunctionFixture.h"

// 글꼴 노드의 번역 시험이다(Docs/Design/MaterialSystem 6.15절 4항): 페이지를 고르지 못하는 다섯
// 경우의 진단, 페이지 텍스처로 정하는 샘플러 셋과 맞지 않는 텍스처, 출력 다섯, 한 글꼴의 두 페이지,
// 파라미터 slot과 함수 인스턴스의 글꼴 값.
using namespace rocks;
using namespace rocks::material;
namespace material_font_lowering_tests_file {

using namespace material_function_fixture;

namespace {

constexpr Guid PrebakedId{0x464f4e54ull, 1};
constexpr Guid OnDemandId{0x464f4e54ull, 2};
constexpr Guid OtherFontId{0x464f4e54ull, 3};
constexpr Guid UnknownFontId{0x464f4e54ull, 9};
constexpr Guid MaskPageId{0x50414745ull, 1};
constexpr Guid DistancePageId{0x50414745ull, 2};
constexpr Guid LinearPageId{0x50414745ull, 3};
constexpr Guid NormalPageId{0x50414745ull, 4};
constexpr Guid UnknownPageId{0x50414745ull, 9};
constexpr Guid CaptionId{0x50415254ull, 7};
constexpr Guid FunctionId{0x46554e43ull, 1};
constexpr Guid FunctionOutputId{0x46554e43ull, 2};
// 페이지 번호다. 빈 칸과 사실이 없는 텍스처도 하나씩 있다.
constexpr int32 MaskPage = 0;
constexpr int32 DistancePage = 1;
constexpr int32 LinearPage = 2;
constexpr int32 NormalPage = 3;
constexpr int32 EmptyPage = 4;
constexpr int32 UnknownPage = 5;
constexpr int32 PageCount = 6;

constexpr Guid FontPages[] = {MaskPageId,   DistancePageId, LinearPageId,
                              NormalPageId, Guid{},         UnknownPageId};
constexpr Guid OtherPages[] = {LinearPageId};

const MaterialFontFacts TestFonts[] = {
    {.asset = PrebakedId, .isPrebaked = true, .pages = FontPages},
    {.asset = OnDemandId},
    {.asset = OtherFontId, .isPrebaked = true, .pages = OtherPages},
};

MaterialTextureFacts PageFacts(Guid asset, TextureCompressionSettings compression,
                               bool srgb) noexcept {
    MaterialTextureFacts facts;
    facts.asset = asset;
    facts.compression = compression;
    facts.srgb = srgb;
    return facts;
}

const MaterialTextureFacts TestPages[] = {
    PageFacts(MaskPageId, TextureCompressionSettings::Default, true),
    PageFacts(DistancePageId, TextureCompressionSettings::DistanceFieldFont, false),
    PageFacts(LinearPageId, TextureCompressionSettings::Default, false),
    PageFacts(NormalPageId, TextureCompressionSettings::Normalmap, false),
};

bool TranslateFonts(GraphFixture& fixture, MaterialTranslation& out,
                    const MaterialSourceProvider* sources = nullptr) noexcept {
    const MaterialTraitsDesc traits = Traits();
    MaterialTranslationInput input{fixture.document, fixture.env.catalog, fixture.env.names,
                                   traits,           TestAssetId,         {}};
    input.textures = TestPages;
    input.fonts = TestFonts;
    input.sources = sources;
    return fixture.ready && TranslateMaterial(fixture.env.allocator, input, out).IsOk();
}

bool HasMessage(const MaterialTranslation& out, StringView message) noexcept {
    for (const nodegraph::GraphDiagnostic& diagnostic : out.diagnostics.items) {
        if (diagnostic.message.View() == message) {
            return true;
        }
    }

    return false;
}

bool HasText(StringView text, StringView part) noexcept {
    for (usize at = 0; at + part.ByteCount() <= text.ByteCount(); ++at) {
        if (StringView(text.Data() + at, part.ByteCount()) == part) {
            return true;
        }
    }

    return false;
}

Guid AddFont(GraphFixture& fixture, Guid font, int32 page) noexcept {
    FontSampleProperties properties;
    properties.font.assetId = AssetId{font};
    properties.fontTexturePage = page;
    return fixture.Add("Material.FontSample", fixture.env.Save(properties));
}

Guid AddFontParameter(GraphFixture& fixture, Guid font, int32 page,
                      StringView name = "Caption") noexcept {
    FontSampleParameterProperties properties;
    properties.font.assetId = AssetId{font};
    properties.fontTexturePage = page;
    properties.parameterId = CaptionId;
    if (!name.IsEmpty()) {
        properties.parameterName = fixture.env.Intern(name);
    }

    return fixture.Add("Material.FontSampleParameter", fixture.env.Save(properties));
}

void ToAo(GraphFixture& fixture, Guid node, StringView pin = "A") noexcept {
    fixture.Connect(node, pin, OutputNodeId, "AmbientOcclusion");
}

const IrValue* FindSample(const MaterialTranslation& out) noexcept {
    for (const IrValue& value : out.module.Values()) {
        if (value.op == IrOp::TextureSample) {
            return &value;
        }
    }

    return nullptr;
}

} // namespace

// 고른 페이지를 읽는다. slot은 그 페이지의 텍스처이고 다른 페이지는 들지 않는다. mip은 하드웨어
// 미분이고 view mip bias를 더하지 않는다.
TEST(MaterialFont_SamplesChosenPage) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const struct {
        int32 page;
        Guid texture;
        SamplerType sampler;
        StringView text;
    } cases[] = {
        {MaskPage, MaskPageId, SamplerType::Color,
         "MaterialProcessColorLookup(MaterialSample2D(MaterialTexture0, MaterialTexture0Sampler, "},
        {DistancePage, DistancePageId, SamplerType::DistanceFieldFont,
         "MaterialSample2D(MaterialTexture0, MaterialTexture0Sampler, "},
        {LinearPage, LinearPageId, SamplerType::LinearColor,
         "MaterialSample2D(MaterialTexture0, MaterialTexture0Sampler, "},
    };
    for (const auto& testCase : cases) {
        GraphFixture fixture(env);
        ToAo(fixture, AddFont(fixture, PrebakedId, testCase.page));
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateFonts(fixture, out));
        REQUIRE(out.succeeded);
        REQUIRE(out.module.Textures().Size() == 1);
        const IrTexture& texture = out.module.Textures()[0];
        CHECK(texture.source == IrTextureSource::Asset);
        CHECK(texture.id == testCase.texture);
        CHECK(MaterialFontPageSamplerType(TestPages[testCase.page]) == testCase.sampler);
        const IrValue* sample = FindSample(out);
        REQUIRE(sample != nullptr);
        CHECK(sample->immediate[1] == static_cast<uint64>(IrTextureMipMode::Implicit));
        MaterialGeneratedSource source(env.allocator);
        REQUIRE(WriteMaterialSource(env.allocator, out.module, Traits(), TestAssetId, MainGraphId,
                                    source));
        REQUIRE(source.succeeded);
        CHECK(HasText(source.text.View(), testCase.text));
    }
}

// 페이지를 고르지 못하면 까닭을 그 노드의 오류 하나로 낸다. 다른 페이지로 바꾸지 않는다.
TEST(MaterialFont_ReportsMissingPages) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    SystemAllocator scratch;
    StringBuilder<> unresolved(scratch);
    unresolved << "Could not resolve referenced font '" << AssetId{UnknownFontId} << "'.";
    StringBuilder<> onDemand(scratch);
    onDemand << "Font " << AssetId{OnDemandId}
             << " draws its glyphs on demand, but only prebaked fonts can be sampled";
    REQUIRE(unresolved.Status() && onDemand.Status());
    const struct {
        Guid font;
        int32 page;
        MaterialDiagnosticCode code;
        StringView message;
    } cases[] = {
        {Guid{}, 0, MaterialDiagnosticCode::MissingInput, "Missing input Font"},
        {UnknownFontId, 0, MaterialDiagnosticCode::InvalidProperty, unresolved.View()},
        {OnDemandId, 0, MaterialDiagnosticCode::InvalidProperty, onDemand.View()},
        {PrebakedId, -1, MaterialDiagnosticCode::InvalidProperty,
         "Font page -1 does not exist; the font has 6 pages"},
        {PrebakedId, PageCount, MaterialDiagnosticCode::InvalidProperty,
         "Font page 6 does not exist; the font has 6 pages"},
        {PrebakedId, EmptyPage, MaterialDiagnosticCode::InvalidProperty,
         "Font page 4 has no texture; reimport the font"},
    };
    for (const auto& testCase : cases) {
        for (const bool parameter : {false, true}) {
            GraphFixture fixture(env);
            const Guid node = parameter ? AddFontParameter(fixture, testCase.font, testCase.page)
                                        : AddFont(fixture, testCase.font, testCase.page);
            ToAo(fixture, node);
            MaterialTranslation out(env.allocator);
            REQUIRE(TranslateFonts(fixture, out));
            CHECK(HasOnlyErrorAt(out, testCase.code, node));
            CHECK(HasMessage(out, testCase.message));
        }
    }
}

// 페이지 텍스처가 샘플러와 맞지 않거나 사실이 없으면 텍스처 샘플과 같은 오류다.
TEST(MaterialFont_ReportsUnusablePageTexture) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture mismatched(env);
    const Guid normal = AddFont(mismatched, PrebakedId, NormalPage);
    ToAo(mismatched, normal);
    MaterialTranslation wrong(env.allocator);
    REQUIRE(TranslateFonts(mismatched, wrong));
    CHECK(HasOnlyErrorAt(wrong, MaterialDiagnosticCode::SamplerMismatch, normal));

    GraphFixture unknown(env);
    const Guid stray = AddFont(unknown, PrebakedId, UnknownPage);
    ToAo(unknown, stray);
    MaterialTranslation unresolved(env.allocator);
    REQUIRE(TranslateFonts(unknown, unresolved));
    CHECK(HasOnlyErrorAt(unresolved, MaterialDiagnosticCode::InvalidProperty, stray));
}

// 출력 다섯: Result는 RGB이고 R·G·B·A는 성분 하나다. 다섯을 함께 써도 샘플은 하나다.
TEST(MaterialFont_Outputs) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    for (const StringView pin :
         {StringView("R"), StringView("G"), StringView("B"), StringView("A")}) {
        GraphFixture fixture(env);
        ToAo(fixture, AddFont(fixture, PrebakedId, MaskPage), pin);
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateFonts(fixture, out));
        CHECK(out.succeeded);
    }

    GraphFixture fixture(env);
    const Guid font = AddFont(fixture, PrebakedId, MaskPage);
    Guid sum = fixture.Add("Material.DotProduct");
    fixture.Connect(font, "Result", sum, "A");
    fixture.Connect(font, "Result", sum, "B");
    for (const StringView pin :
         {StringView("R"), StringView("G"), StringView("B"), StringView("A")}) {
        const Guid next = fixture.Add("Material.Add");
        fixture.Connect(sum, "Result", next, "A");
        fixture.Connect(font, pin, next, "B");
        sum = next;
    }

    fixture.Connect(sum, "Result", OutputNodeId, "AmbientOcclusion");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateFonts(fixture, out));
    REQUIRE(out.succeeded);
    usize samples = 0;
    for (const IrValue& value : out.module.Values()) {
        samples += value.op == IrOp::TextureSample ? 1 : 0;
    }

    CHECK(samples == 1);
    CHECK(out.module.Textures().Size() == 1);
}

// 한 글꼴의 두 페이지는 텍스처 slot 둘이다. 같은 페이지는 하나다.
TEST(MaterialFont_TwoPagesOfOneFont) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid first = AddFont(fixture, PrebakedId, MaskPage);
    const Guid second = AddFont(fixture, PrebakedId, DistancePage);
    const Guid again = AddFont(fixture, PrebakedId, MaskPage);
    const Guid pair = fixture.Add("Material.Add");
    fixture.Connect(first, "A", pair, "A");
    fixture.Connect(second, "A", pair, "B");
    const Guid all = fixture.Add("Material.Add");
    fixture.Connect(pair, "Result", all, "A");
    fixture.Connect(again, "A", all, "B");
    fixture.Connect(all, "Result", OutputNodeId, "AmbientOcclusion");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateFonts(fixture, out));
    REQUIRE(out.succeeded);
    REQUIRE(out.module.Textures().Size() == 2);
    CHECK(out.module.Textures()[0].id != out.module.Textures()[1].id);
    for (const IrTexture& texture : out.module.Textures()) {
        CHECK(texture.id == MaskPageId || texture.id == DistancePageId);
    }
}

// 파라미터는 페이지 텍스처가 기본값인 파라미터 slot이다. 이름이 없으면 보통 샘플이다. 같은 키의
// 기본 페이지가 다르면 ParameterConflict다.
TEST(MaterialFont_ParameterSlot) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture named(env);
    ToAo(named, AddFontParameter(named, PrebakedId, DistancePage));
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateFonts(named, out));
    REQUIRE(out.succeeded);
    REQUIRE(out.module.Textures().Size() == 1);
    CHECK(out.module.Textures()[0].source == IrTextureSource::Parameter);
    CHECK(out.module.Textures()[0].id == CaptionId);
    CHECK(out.module.Textures()[0].defaultAsset == DistancePageId);
    const IrParameterOrigin* origin = out.module.FindParameterOrigin(CaptionId);
    REQUIRE(origin != nullptr);
    CHECK(origin->parameterId == CaptionId);
    CHECK(origin->name.View() == StringView("Caption"));

    GraphFixture unnamed(env);
    ToAo(unnamed, AddFontParameter(unnamed, PrebakedId, DistancePage, ""));
    MaterialTranslation plain(env.allocator);
    REQUIRE(TranslateFonts(unnamed, plain));
    REQUIRE(plain.succeeded);
    REQUIRE(plain.module.Textures().Size() == 1);
    CHECK(plain.module.Textures()[0].source == IrTextureSource::Asset);
    CHECK(plain.module.Textures()[0].id == DistancePageId);

    GraphFixture differing(env);
    const Guid first = AddFontParameter(differing, PrebakedId, MaskPage);
    const Guid second = AddFontParameter(differing, PrebakedId, LinearPage);
    const Guid sum = differing.Add("Material.Add");
    differing.Connect(first, "A", sum, "A");
    differing.Connect(second, "A", sum, "B");
    differing.Connect(sum, "Result", OutputNodeId, "AmbientOcclusion");
    MaterialTranslation conflict(env.allocator);
    REQUIRE(TranslateFonts(differing, conflict));
    CHECK(!conflict.succeeded);
    CHECK(HasError(conflict, MaterialDiagnosticCode::ParameterConflict));
}

// 함수 인스턴스의 글꼴 값은 기본 페이지를 바꾼다. 텍스처 값은 글꼴 파라미터에 걸리지 않는다. 쓸 수
// 없는 값은 그 파라미터를 읽는 자리의 오류다.
TEST(MaterialFont_FunctionInstanceValue) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const Guid outputs[] = {FunctionOutputId};
    FunctionFixture function(env, FunctionId, "F");
    const Guid font = AddFontParameter(function.graph, PrebakedId, MaskPage);
    const Guid output = AddFunctionOutput(function.graph, FunctionOutputId);
    function.graph.Connect(font, "A", output, "A");
    REQUIRE(function.graph.ready);
    const auto translate = [&](const MaterialFunctionParameterOverride& value,
                               MaterialTranslation& out) noexcept {
        function.snapshot.overrides = Span<const MaterialFunctionParameterOverride>(&value, 1);
        MemorySources sources(env.allocator);
        GraphFixture main(env);
        EmitEmissive(main, AddCall(main, FunctionId, {}, outputs), PinKey(env, FunctionOutputId));
        return sources.AddFunction(function.snapshot) && TranslateFonts(main, out, &sources);
    };

    MaterialFunctionParameterOverride value;
    value.parameterId = CaptionId;
    value.type = MaterialParameterType::Font;
    value.texture = OtherFontId;
    value.fontPage = 0;
    MaterialTranslation replaced(env.allocator);
    REQUIRE(translate(value, replaced));
    REQUIRE(replaced.succeeded);
    REQUIRE(replaced.module.Textures().Size() == 1);
    CHECK(replaced.module.Textures()[0].defaultAsset == LinearPageId);

    value.texture = PrebakedId;
    value.fontPage = DistancePage;
    MaterialTranslation paged(env.allocator);
    REQUIRE(translate(value, paged));
    REQUIRE(paged.succeeded);
    REQUIRE(paged.module.Textures().Size() == 1);
    CHECK(paged.module.Textures()[0].defaultAsset == DistancePageId);

    value.fontPage = PageCount;
    MaterialTranslation outside(env.allocator);
    REQUIRE(translate(value, outside));
    CHECK(!outside.succeeded);
    // 함수 안의 진단에는 함수와 노드의 이름이 앞에 붙는다.
    CHECK(HasMessage(outside, "(Function F) (Node FontSampleParameter) "
                              "Font page 6 does not exist; the font has 6 pages"));

    value.type = MaterialParameterType::Texture;
    value.texture = LinearPageId;
    value.fontPage = 0;
    MaterialTranslation ignored(env.allocator);
    REQUIRE(translate(value, ignored));
    REQUIRE(ignored.succeeded);
    REQUIRE(ignored.module.Textures().Size() == 1);
    CHECK(ignored.module.Textures()[0].defaultAsset == MaskPageId);
}

// 닿지 않는 글꼴 노드는 글꼴이 잘못돼도 진단이 없다.
TEST(MaterialFont_DeadNodesAreSilent) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    (void)AddFont(fixture, OnDemandId, 0);
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", OutputNodeId, "AmbientOcclusion");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateFonts(fixture, out));
    CHECK(out.succeeded);
    CHECK(out.diagnostics.items.IsEmpty());
}

} // namespace material_font_lowering_tests_file
