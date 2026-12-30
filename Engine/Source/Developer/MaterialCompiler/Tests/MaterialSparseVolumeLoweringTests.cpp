#include <Base/InitializerList.h>
#include <MaterialCompiler/MaterialFunctionParameterOverride.h>
#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/Nodes/Custom/CustomHlslProperties.generated.h>
#include <MaterialSchema/Nodes/Custom/CustomHlslProperties.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureObjectParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureObjectParameterProperties.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureObjectProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureObjectProperties.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureSampleParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureSampleParameterProperties.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureSampleProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureSampleProperties.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.h>

#include "MaterialFunctionFixture.h"
#include "MaterialGraphFixture.h"

// MS12b 시험이다(Docs/Design/MaterialSystem 6.14절 10항): sparse volume texture 노드 넷의 오류
// 문구, mip 방식 넷의 IR 모양, 기본 좌표, 주소 모드, 두 출력의 값 공유, 정점 단계, 파라미터 slot,
// 다른 노드의 SVT 거부, 생성 원문의 선언·include·호출을 본다. 좌표 핀 형 맞춤, 샘플러 예산, 함수
// 인스턴스 override도 본다.
using namespace rocks;
using namespace rocks::material;
namespace material_sparse_volume_lowering_tests_file {

using namespace material_graph_fixture;
using namespace material_function_fixture;

namespace {

constexpr Guid SmokeId{0x535654ull, 1};
constexpr Guid MixedId{0x535654ull, 2};
constexpr Guid BorderId{0x535654ull, 3};
constexpr Guid UnknownId{0x535654ull, 9};
constexpr Guid SmokeParameterId{0x535650ull, 1};
constexpr Guid SmokeFunctionId{0x535646ull, 1};
constexpr Guid SmokeFunctionOutput{0x535646ull, 2};

MaterialSparseVolumeTextureFacts VolumeFacts(Guid asset, TextureAddress x, TextureAddress y,
                                             TextureAddress z) noexcept {
    MaterialSparseVolumeTextureFacts facts;
    facts.asset = asset;
    facts.address[0] = x;
    facts.address[1] = y;
    facts.address[2] = z;
    return facts;
}

const MaterialSparseVolumeTextureFacts TestVolumes[] = {
    VolumeFacts(SmokeId, TextureAddress::Wrap, TextureAddress::Wrap, TextureAddress::Wrap),
    VolumeFacts(MixedId, TextureAddress::Clamp, TextureAddress::Wrap, TextureAddress::Mirror),
    VolumeFacts(BorderId, TextureAddress::Wrap, TextureAddress::Border, TextureAddress::Wrap)};

bool TranslateVolumes(GraphFixture& fixture, MaterialTranslation& out,
                      const MaterialTraitsDesc& traits = Traits(),
                      const MaterialTranslationTarget& target = {},
                      const MaterialSourceProvider* sources = nullptr) noexcept {
    MaterialTranslationInput input{fixture.document, fixture.env.catalog, fixture.env.names,
                                   traits,           TestAssetId,         target};
    input.sparseVolumeTextures = TestVolumes;
    input.sources = sources;
    return fixture.ready && TranslateMaterial(fixture.env.allocator, input, out).IsOk();
}

bool GenerateVolumes(GraphFixture& fixture, MaterialTranslation& out,
                     MaterialGeneratedSource& source) noexcept {
    return TranslateVolumes(fixture, out) && out.succeeded &&
           WriteMaterialSource(fixture.env.allocator, out.module, Traits(), TestAssetId,
                               MainGraphId, source)
               .IsOk() &&
           source.succeeded;
}

bool HasPart(const MaterialGeneratedSource& source, StringView part) noexcept {
    return source.text.View().Contains(part, StringComparison::CaseSensitive);
}

// 문맥 값 name을 읽는 값인가다.
bool ReadsContext(const IrValue& value, StringView name) noexcept {
    const Span<const MaterialContextValue> table = MaterialContextValues();
    return value.op == IrOp::Extern && value.immediate[0] < table.Size() &&
           table[static_cast<usize>(value.immediate[0])].name == name;
}

usize CountOps(const MaterialTranslation& out, IrOp op) noexcept {
    usize count = 0;
    for (const IrValue& value : out.module.Values()) {
        count += value.op == op ? 1 : 0;
    }

    return count;
}

const IrValue* FindOp(const MaterialTranslation& out, IrOp op) noexcept {
    for (const IrValue& value : out.module.Values()) {
        if (value.op == op) {
            return &value;
        }
    }

    return nullptr;
}

SparseVolumeTextureSampleProperties
VolumeSample(Guid asset, TextureMipValueMode mode = TextureMipValueMode::None) noexcept {
    SparseVolumeTextureSampleProperties properties;
    properties.sparseVolumeTexture.assetId = AssetId{asset};
    properties.mipValueMode = mode;
    return properties;
}

// node 출력 pin의 첫 성분을 AO에 잇는다.
void VolumeToAo(GraphFixture& fixture, Guid node, StringView pin) noexcept {
    ComponentMaskProperties red;
    red.r = true;
    const Guid mask = fixture.Add("Material.ComponentMask", fixture.env.Save(red));
    fixture.Connect(node, pin, mask, "Input");
    fixture.Connect(mask, "Result", OutputNodeId, "AmbientOcclusion");
}

Guid AddFloat3(GraphFixture& fixture, float value) noexcept {
    Constant3Properties properties;
    properties.constant = LinearColor{value, value, value, 1.0f};
    return fixture.Add("Material.Constant3", fixture.env.Save(properties));
}

// 표본 노드 하나를 그린 그래프가 node 위치의 그 문구 오류 하나로 끝나는가.
bool RejectsSample(GraphFixture& fixture, Guid node, MaterialDiagnosticCode code,
                   StringView message) noexcept {
    VolumeToAo(fixture, node, "Attributes A");
    MaterialTranslation out(fixture.env.allocator);
    return TranslateVolumes(fixture, out) && HasOnlyErrorAt(out, code, node) &&
           HasMessage(out, message);
}

} // namespace

// 에셋 없음·찾지 못함·입력 없음·Border 문구다(UE ME:21972–21981, 22212–22230).
TEST(MaterialSparseVolume_AssetErrors) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    for (Guid asset : {Guid{}, UnknownId}) {
        GraphFixture fixture(env);
        SparseVolumeTextureObjectProperties object;
        object.sparseVolumeTexture.assetId = AssetId{asset};
        const Guid volume = fixture.Add("Material.SparseVolumeTextureObject", env.Save(object));
        const Guid sample = fixture.Add("Material.SparseVolumeTextureSample");
        fixture.Connect(volume, "Result", sample, "TextureObject");
        VolumeToAo(fixture, sample, "Attributes A");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateVolumes(fixture, out));
        CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::InvalidProperty, volume));
        CHECK(HasMessage(out, "Requires valid SparseVolumeTexture"));
    }

    GraphFixture parameter(env);
    const Guid object = parameter.Add("Material.SparseVolumeTextureObjectParameter");
    const Guid user = parameter.Add("Material.SparseVolumeTextureSample");
    parameter.Connect(object, "Result", user, "TextureObject");
    VolumeToAo(parameter, user, "Attributes A");
    MaterialTranslation rejected(env.allocator);
    REQUIRE(TranslateVolumes(parameter, rejected));
    CHECK(HasOnlyErrorAt(rejected, MaterialDiagnosticCode::InvalidProperty, object));

    GraphFixture empty(env);
    CHECK(RejectsSample(empty, empty.Add("Material.SparseVolumeTextureSample"),
                        MaterialDiagnosticCode::MissingInput, "Missing input texture"));
    GraphFixture unknown(env);
    const Guid stray =
        unknown.Add("Material.SparseVolumeTextureSample", env.Save(VolumeSample(UnknownId)));
    CHECK(RejectsSample(unknown, stray, MaterialDiagnosticCode::InvalidProperty,
                        "Requires valid SparseVolumeTexture"));

    SystemAllocator scratch;
    StringBuilder<> border(scratch);
    border << "sparse volume texture '" << AssetId{BorderId} << "' has an unsupported address mode";
    REQUIRE(border.Status());
    GraphFixture corrupt(env);
    const Guid bordered =
        corrupt.Add("Material.SparseVolumeTextureSample", env.Save(VolumeSample(BorderId)));
    CHECK(RejectsSample(corrupt, bordered, MaterialDiagnosticCode::InvalidProperty, border.View()));
}

// 명시 미분과 mip 값의 문구다(UE HT:16089–16131). Float2 미분은 0을 채우지 않고 거부한다.
TEST(MaterialSparseVolume_MipInputErrors) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const auto derivative = [&env]() noexcept {
        return env.Save(VolumeSample(SmokeId, TextureMipValueMode::Derivative));
    };

    GraphFixture noDdx(env);
    const Guid first = noDdx.Add("Material.SparseVolumeTextureSample", derivative());
    CHECK(RejectsSample(noDdx, first, MaterialDiagnosticCode::MissingInput,
                        "Missing DDX(UVs) parameter"));

    GraphFixture noDdy(env);
    const Guid second = noDdy.Add("Material.SparseVolumeTextureSample", derivative());
    noDdy.Connect(AddFloat3(noDdy, 0.1f), "Result", second, "CoordinatesDX");
    CHECK(RejectsSample(noDdy, second, MaterialDiagnosticCode::MissingInput,
                        "Missing DDY(UVs) parameter"));

    GraphFixture pairDdx(env);
    const Guid third = pairDdx.Add("Material.SparseVolumeTextureSample", derivative());
    pairDdx.Connect(pairDdx.Add("Material.Constant2"), "Result", third, "CoordinatesDX");
    pairDdx.Connect(AddFloat3(pairDdx, 0.1f), "Result", third, "CoordinatesDY");
    CHECK(RejectsSample(pairDdx, third, MaterialDiagnosticCode::TypeMismatch,
                        "Invalid DDX(UVs) parameter"));

    GraphFixture pairDdy(env);
    const Guid fourth = pairDdy.Add("Material.SparseVolumeTextureSample", derivative());
    pairDdy.Connect(AddFloat3(pairDdy, 0.1f), "Result", fourth, "CoordinatesDX");
    pairDdy.Connect(pairDdy.Add("Material.Constant2"), "Result", fourth, "CoordinatesDY");
    CHECK(RejectsSample(pairDdy, fourth, MaterialDiagnosticCode::TypeMismatch,
                        "Invalid DDY(UVs) parameter"));
}

// mip 방식 넷의 IR 모양이다: None·MipBias는 화면 미분, Derivative는 입력 미분, MipLevel은 mip 연산
// 없음이다. 정수 mip 둘을 읽어 Frac으로 섞는다.
TEST(MaterialSparseVolume_MipModes) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    constexpr int32 MipValue = 3;
    struct Case {
        TextureMipValueMode mode;
        bool computed;
        bool screen;
        float bias;
    };
    const Case cases[] = {{TextureMipValueMode::None, true, true, 0.0f},
                          {TextureMipValueMode::MipBias, true, true, 3.0f},
                          {TextureMipValueMode::MipLevel, false, false, 0.0f},
                          {TextureMipValueMode::Derivative, true, false, 0.0f}};
    for (const Case& item : cases) {
        GraphFixture fixture(env);
        SparseVolumeTextureSampleProperties properties = VolumeSample(SmokeId, item.mode);
        // None은 mip 값을 보지 않는다(bias 0).
        properties.constMipValue = MipValue;
        const Guid node = fixture.Add("Material.SparseVolumeTextureSample", env.Save(properties));
        if (item.mode == TextureMipValueMode::Derivative) {
            fixture.Connect(AddFloat3(fixture, 0.1f), "Result", node, "CoordinatesDX");
            fixture.Connect(AddConstant(fixture, 0.2f), "Result", node, "CoordinatesDY");
        }

        VolumeToAo(fixture, node, "Attributes A");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateVolumes(fixture, out));
        REQUIRE(out.succeeded);
        CHECK(CountOps(out, IrOp::SparseVolumeMipLevel) == (item.computed ? 1u : 0u));
        CHECK(CountOps(out, IrOp::Ddx) == (item.screen ? 1u : 0u));
        CHECK(CountOps(out, IrOp::Ddy) == (item.screen ? 1u : 0u));
        CHECK(CountOps(out, IrOp::SparseVolumeCombine) == 1);
        const IrValue* combine = FindOp(out, IrOp::SparseVolumeCombine);
        REQUIRE(combine != nullptr);
        // 빈도는 피연산자를 따른다(6.14절): 미분을 읽지 않는 MipLevel은 로컬 위치의 Vertex다.
        CHECK(combine->frequency == (item.computed ? IrFrequency::Pixel : IrFrequency::Vertex));
        const IrValue& lower = ValueOf(out, combine->operands[0]);
        const IrValue& upper = ValueOf(out, combine->operands[1]);
        REQUIRE(lower.op == IrOp::SparseVolumeTileData && upper.op == IrOp::SparseVolumeTileData);
        CHECK(lower.immediate[0] == 0 && upper.immediate[0] == 0);
        CHECK(lower.immediate[1] == 0 && upper.immediate[1] == 1);
        const IrValue& lowerPage = ValueOf(out, lower.operands[1]);
        const IrValue& upperPage = ValueOf(out, upper.operands[1]);
        REQUIRE(lowerPage.op == IrOp::SparseVolumePageTable &&
                upperPage.op == IrOp::SparseVolumePageTable);
        CHECK(lowerPage.immediate[1] == 0 && upperPage.immediate[1] == 1);
        CHECK(lowerPage.operands[1] == upperPage.operands[1]);
        if (!item.computed) {
            // 상수 mip 3: Floor·Ceil·Frac이 접힌다.
            CHECK(FloatOf(ValueOf(out, lowerPage.operands[2]), 0) == 3.0f);
            CHECK(FloatOf(ValueOf(out, upperPage.operands[2]), 0) == 3.0f);
            CHECK(FloatOf(ValueOf(out, combine->operands[2]), 0) == 0.0f);
            continue;
        }

        CHECK(ValueOf(out, lowerPage.operands[2]).op == IrOp::Floor);
        CHECK(ValueOf(out, upperPage.operands[2]).op == IrOp::Ceil);
        CHECK(ValueOf(out, combine->operands[2]).op == IrOp::Frac);
        // 넷째 피연산자의 첫 성분이 bias다(Append(Append(bias, SvPosition.xy), frame)).
        const IrValue* level = FindOp(out, IrOp::SparseVolumeMipLevel);
        REQUIRE(level != nullptr && level->operandCount == 4);
        const IrValue* extra = &ValueOf(out, level->operands[3]);
        while (extra->op == IrOp::Append) {
            extra = &ValueOf(out, extra->operands[0]);
        }

        CHECK(extra->op == IrOp::Constant);
        CHECK(FloatOf(*extra, 0) == item.bias);
    }
}

// 연결 없는 좌표는 로컬 경계로 정규화한 로컬 위치다. 로컬 경계가 없는 영역은 UE 문구를 함께 낸다.
TEST(MaterialSparseVolume_DefaultCoordinates) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid node =
        fixture.Add("Material.SparseVolumeTextureSample", env.Save(VolumeSample(SmokeId)));
    VolumeToAo(fixture, node, "Attributes A");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateVolumes(fixture, out));
    REQUIRE(out.succeeded);
    const IrValue* page = FindOp(out, IrOp::SparseVolumePageTable);
    REQUIRE(page != nullptr);
    const IrValue& uvw = ValueOf(out, page->operands[1]);
    CHECK(uvw.type == IrFloat(3));
    REQUIRE(uvw.op == IrOp::Divide);
    const IrValue& relative = ValueOf(out, uvw.operands[0]);
    REQUIRE(relative.op == IrOp::Subtract);
    CHECK(ReadsContext(ValueOf(out, relative.operands[1]), "ObjectLocalBoundsMin"));
    CHECK(ReadsContext(ValueOf(out, uvw.operands[1]), "ObjectLocalBoundsFull"));
    CHECK(ValueOf(out, relative.operands[0]).type == IrFloat(3));

    GraphFixture screen(env);
    const Guid stray =
        screen.Add("Material.SparseVolumeTextureSample", env.Save(VolumeSample(SmokeId)));
    screen.Connect(stray, "Attributes A", OutputNodeId, "EmissiveColor");
    MaterialTranslation rejected(env.allocator);
    REQUIRE(
        TranslateVolumes(screen, rejected, Traits(BlendMode::Opaque, MaterialDomain::PostProcess)));
    CHECK(!rejected.succeeded);
    CHECK(HasErrorAt(rejected, MaterialDiagnosticCode::UnsupportedCapability, stray));
    CHECK(HasMessage(rejected, "Failed to generate fallback UVW input for sparse volume texture"));
}

// 좌표 핀은 Float3이다: 스칼라는 복제하고 Float4는 앞 셋이고 Float2는 V1이다.
TEST(MaterialSparseVolume_CoordinatesFitPin) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    for (usize components : {usize{1}, usize{2}, usize{3}, usize{4}}) {
        GraphFixture fixture(env);
        const Guid node =
            fixture.Add("Material.SparseVolumeTextureSample", env.Save(VolumeSample(SmokeId)));
        const Guid source = components == 1   ? AddVarying(fixture, 0.25f)
                            : components == 2 ? fixture.Add("Material.Constant2")
                            : components == 3 ? AddFloat3(fixture, 0.25f)
                                              : fixture.Add("Material.Constant4");
        fixture.Connect(source, components == 4 ? "RGBA" : "Result", node, "Coordinates");
        VolumeToAo(fixture, node, "Attributes A");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateVolumes(fixture, out));
        if (components == 2) {
            CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::TypeMismatch, node));
            continue;
        }

        REQUIRE(out.succeeded);
        const IrValue* page = FindOp(out, IrOp::SparseVolumePageTable);
        REQUIRE(page != nullptr);
        CHECK(ValueOf(out, page->operands[1]).type == IrFloat(3));
    }
}

// SVT가 아닌 값·float가 아닌 mip 값의 문구다(UE ME:22222, HT:16119).
TEST(MaterialSparseVolume_InputTypeErrors) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture scalar(env);
    const Guid sample = scalar.Add("Material.SparseVolumeTextureSample");
    scalar.Connect(AddConstant(scalar, 1.0f), "Result", sample, "TextureObject");
    CHECK(RejectsSample(scalar, sample, MaterialDiagnosticCode::TypeMismatch,
                        "Tex input requires a sparse volume texture value, not float"));

    GraphFixture boolean(env);
    const Guid level = boolean.Add("Material.SparseVolumeTextureSample",
                                   env.Save(VolumeSample(SmokeId, TextureMipValueMode::MipLevel)));
    boolean.Connect(boolean.Add("Material.StaticBool"), "Result", level, "MipValue");
    CHECK(RejectsSample(boolean, level, MaterialDiagnosticCode::TypeMismatch,
                        "Invalid mip map parameter"));

    // 이름 있는 SampleParameter도 에셋 검사는 같다.
    struct Case {
        Guid asset;
        MaterialDiagnosticCode code;
        StringView message;
    };
    const Case cases[] = {
        {Guid{}, MaterialDiagnosticCode::MissingInput, "Missing input texture"},
        {UnknownId, MaterialDiagnosticCode::InvalidProperty, "Requires valid SparseVolumeTexture"}};
    for (const Case& item : cases) {
        GraphFixture fixture(env);
        SparseVolumeTextureSampleParameterProperties properties;
        properties.sparseVolumeTexture.assetId = AssetId{item.asset};
        properties.parameterName = env.Intern("Smoke");
        properties.parameterId = SmokeParameterId;
        const Guid node =
            fixture.Add("Material.SparseVolumeTextureSampleParameter", env.Save(properties));
        CHECK(RejectsSample(fixture, node, item.code, item.message));
    }
}

// V9: SVT slot은 샘플러 둘이고 같은 slot은 한 번 센다(6.14절 7항).
TEST(MaterialSparseVolume_SamplerBudget) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    constexpr uint32 SlotSamplers = 2;
    const auto draw = [&env](GraphFixture& fixture, Guid second) noexcept {
        const Guid a =
            fixture.Add("Material.SparseVolumeTextureSample", env.Save(VolumeSample(SmokeId)));
        const Guid b =
            fixture.Add("Material.SparseVolumeTextureSample", env.Save(VolumeSample(second)));
        const Guid sum = fixture.Add("Material.Add");
        fixture.Connect(a, "Attributes A", sum, "A");
        fixture.Connect(b, "Attributes B", sum, "B");
        VolumeToAo(fixture, sum, "Result");
        return b;
    };

    MaterialTranslationTarget target;
    target.maxSamplers = SlotSamplers;
    GraphFixture shared(env);
    (void)draw(shared, SmokeId);
    MaterialTranslation fits(env.allocator);
    REQUIRE(TranslateVolumes(shared, fits, Traits(), target));
    CHECK(fits.succeeded);

    GraphFixture distinct(env);
    const Guid over = draw(distinct, MixedId);
    MaterialTranslation tooMany(env.allocator);
    REQUIRE(TranslateVolumes(distinct, tooMany, Traits(), target));
    CHECK(HasOnlyErrorAt(tooMany, MaterialDiagnosticCode::BudgetExceeded, over));
    CHECK(HasMessage(tooMany, "Material uses too many samplers (4, limit 2)"));

    target.maxSamplers = SlotSamplers - 1;
    GraphFixture single(env);
    const Guid node =
        single.Add("Material.SparseVolumeTextureSample", env.Save(VolumeSample(SmokeId)));
    VolumeToAo(single, node, "Attributes A");
    MaterialTranslation refused(env.allocator);
    REQUIRE(TranslateVolumes(single, refused, Traits(), target));
    CHECK(HasOnlyErrorAt(refused, MaterialDiagnosticCode::BudgetExceeded, node));
    CHECK(HasMessage(refused, "Material uses too many samplers (2, limit 1)"));
}

// 함수 인스턴스의 SVT override가 파라미터 기본 에셋과 주소 모드를 정한다(9.2절).
TEST(MaterialSparseVolume_FunctionInstanceOverride) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const Guid outputs[] = {SmokeFunctionOutput};
    for (bool overridden : {false, true}) {
        FunctionFixture function(env, SmokeFunctionId, "Smoke");
        SparseVolumeTextureSampleParameterProperties properties;
        properties.sparseVolumeTexture.assetId = AssetId{SmokeId};
        properties.parameterName = env.Intern("Smoke");
        properties.parameterId = SmokeParameterId;
        const Guid sample =
            function.graph.Add("Material.SparseVolumeTextureSampleParameter", env.Save(properties));
        const Guid output = AddFunctionOutput(function.graph, SmokeFunctionOutput);
        function.graph.Connect(sample, "Attributes A", output, "A");
        MaterialFunctionParameterOverride replacement;
        replacement.parameterId = SmokeParameterId;
        replacement.type = MaterialParameterType::SparseVolumeTexture;
        replacement.texture = MixedId;
        if (overridden) {
            function.snapshot.overrides =
                Span<const MaterialFunctionParameterOverride>(&replacement, 1);
        }

        MemorySources sources(env.allocator);
        REQUIRE(function.graph.ready);
        REQUIRE(sources.AddFunction(function.snapshot));
        GraphFixture main(env);
        const Guid call = AddCall(main, SmokeFunctionId, {}, outputs);
        VolumeToAo(main, call, PinKey(env, SmokeFunctionOutput));
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateVolumes(main, out, Traits(), {}, &sources));
        REQUIRE(out.succeeded);
        REQUIRE(out.module.Textures().Size() == 1);
        CHECK(out.module.Textures()[0].source == IrTextureSource::Parameter);
        CHECK(out.module.Textures()[0].defaultAsset == (overridden ? MixedId : SmokeId));
        const uint64 wrap = IrAddressModeWrap | (IrAddressModeWrap << IrAddressModeBits) |
                            (IrAddressModeWrap << (2 * IrAddressModeBits));
        const uint64 mixed = IrAddressModeClamp | (IrAddressModeWrap << IrAddressModeBits) |
                             (IrAddressModeMirror << (2 * IrAddressModeBits));
        const IrValue* page = FindOp(out, IrOp::SparseVolumePageTable);
        REQUIRE(page != nullptr);
        CHECK(page->immediate[0] == (overridden ? mixed : wrap));
    }
}

// 주소 모드는 samplerSource가 정한다. 에셋 출처면 축마다 에셋 값이다.
TEST(MaterialSparseVolume_AddressModes) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    struct Case {
        SamplerSourceMode source;
        uint32 modes[3];
    };
    const Case cases[] = {{SamplerSourceMode::FromTextureAsset,
                           {IrAddressModeClamp, IrAddressModeWrap, IrAddressModeMirror}},
                          {SamplerSourceMode::WrapWorldGroupSettings,
                           {IrAddressModeWrap, IrAddressModeWrap, IrAddressModeWrap}},
                          {SamplerSourceMode::ClampWorldGroupSettings,
                           {IrAddressModeClamp, IrAddressModeClamp, IrAddressModeClamp}}};
    for (const Case& item : cases) {
        GraphFixture fixture(env);
        SparseVolumeTextureSampleProperties properties = VolumeSample(MixedId);
        properties.samplerSource = item.source;
        const Guid node = fixture.Add("Material.SparseVolumeTextureSample", env.Save(properties));
        VolumeToAo(fixture, node, "Attributes A");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateVolumes(fixture, out));
        REQUIRE(out.succeeded);
        const uint64 expected = item.modes[0] | (item.modes[1] << IrAddressModeBits) |
                                (item.modes[2] << (2 * IrAddressModeBits));
        const IrValue* page = FindOp(out, IrOp::SparseVolumePageTable);
        REQUIRE(page != nullptr);
        CHECK(page->immediate[0] == expected);
    }
}

// 두 출력은 mip·page table 값을 나눠 쓰고 속성 번호만 다르다.
TEST(MaterialSparseVolume_OutputsShareLookups) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid node =
        fixture.Add("Material.SparseVolumeTextureSample", env.Save(VolumeSample(SmokeId)));
    const Guid sum = fixture.Add("Material.Add");
    fixture.Connect(node, "Attributes A", sum, "A");
    fixture.Connect(node, "Attributes B", sum, "B");
    VolumeToAo(fixture, sum, "Result");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateVolumes(fixture, out));
    REQUIRE(out.succeeded);
    CHECK(CountOps(out, IrOp::SparseVolumeMipLevel) == 1);
    CHECK(CountOps(out, IrOp::SparseVolumePageTable) == 2);
    CHECK(CountOps(out, IrOp::SparseVolumeTileData) == 4);
    CHECK(CountOps(out, IrOp::SparseVolumeCombine) == 2);
    CHECK(out.module.Textures().Size() == 1);
}

// 정점 단계: 화면 미분이 필요한 방식은 V4이고 MipLevel은 된다.
TEST(MaterialSparseVolume_VertexStage) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    for (TextureMipValueMode mode : {TextureMipValueMode::None, TextureMipValueMode::MipLevel}) {
        GraphFixture fixture(env);
        const Guid node = fixture.Add("Material.SparseVolumeTextureSample",
                                      env.Save(VolumeSample(SmokeId, mode)));
        ComponentMaskProperties xyz;
        xyz.r = true;
        xyz.g = true;
        xyz.b = true;
        const Guid mask = fixture.Add("Material.ComponentMask", env.Save(xyz));
        fixture.Connect(node, "Attributes A", mask, "Input");
        fixture.Connect(mask, "Result", OutputNodeId, "WorldPositionOffset");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateVolumes(fixture, out));
        if (mode == TextureMipValueMode::MipLevel) {
            CHECK(out.succeeded);
        } else {
            CHECK(!out.succeeded);
            CHECK(HasError(out, MaterialDiagnosticCode::StageViolation));
        }
    }
}

// 파라미터: 이름 있는 SampleParameter와 같은 id의 ObjectParameter는 slot 하나다. 이름이 없으면
// 보통 표본이다(UE HasAParameterName).
TEST(MaterialSparseVolume_ParameterSlots) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    SparseVolumeTextureSampleParameterProperties sample;
    sample.sparseVolumeTexture.assetId = AssetId{SmokeId};
    sample.parameterName = env.Intern("Smoke");
    sample.parameterId = SmokeParameterId;
    SparseVolumeTextureObjectParameterProperties object;
    object.sparseVolumeTexture.assetId = AssetId{SmokeId};
    object.parameterName = env.Intern("Smoke");
    object.parameterId = SmokeParameterId;
    const Guid first = fixture.Add("Material.SparseVolumeTextureSampleParameter", env.Save(sample));
    const Guid volume =
        fixture.Add("Material.SparseVolumeTextureObjectParameter", env.Save(object));
    const Guid second = fixture.Add("Material.SparseVolumeTextureSample");
    fixture.Connect(volume, "Result", second, "TextureObject");
    const Guid sum = fixture.Add("Material.Add");
    fixture.Connect(first, "Attributes A", sum, "A");
    fixture.Connect(second, "Attributes B", sum, "B");
    VolumeToAo(fixture, sum, "Result");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateVolumes(fixture, out));
    REQUIRE(out.succeeded);
    REQUIRE(out.module.Textures().Size() == 1);
    const IrTexture& slot = out.module.Textures()[0];
    CHECK(slot.kind == IrTextureKind::SparseVolumeTexture);
    CHECK(slot.source == IrTextureSource::Parameter);
    CHECK(slot.id == SmokeParameterId);
    CHECK(slot.defaultAsset == SmokeId);

    GraphFixture unnamed(env);
    sample.parameterName = Name();
    const Guid plain = unnamed.Add("Material.SparseVolumeTextureSampleParameter", env.Save(sample));
    VolumeToAo(unnamed, plain, "Attributes A");
    MaterialTranslation ordinary(env.allocator);
    REQUIRE(TranslateVolumes(unnamed, ordinary));
    REQUIRE(ordinary.succeeded);
    REQUIRE(ordinary.module.Textures().Size() == 1);
    CHECK(ordinary.module.Textures()[0].source == IrTextureSource::Asset);
}

// SVT 값은 보통 텍스처 표본과 Custom 입력이 될 수 없다.
TEST(MaterialSparseVolume_OtherNodesReject) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    SparseVolumeTextureObjectProperties object;
    object.sparseVolumeTexture.assetId = AssetId{SmokeId};
    GraphFixture sampled(env);
    const Guid volume = sampled.Add("Material.SparseVolumeTextureObject", env.Save(object));
    TextureSampleProperties properties(env.allocator);
    const Guid sample = sampled.Add("Material.TextureSample", env.Save(properties));
    sampled.Connect(volume, "Result", sample, "TextureObject");
    sampled.Connect(sample, "R", OutputNodeId, "AmbientOcclusion");
    MaterialTranslation rejected(env.allocator);
    REQUIRE(TranslateVolumes(sampled, rejected));
    CHECK(HasOnlyErrorAt(rejected, MaterialDiagnosticCode::TypeMismatch, sample));

    GraphFixture custom(env);
    const Guid source = custom.Add("Material.SparseVolumeTextureObject", env.Save(object));
    CustomHlslProperties code(env.allocator);
    REQUIRE(code.code.TryAssign("return 0.0;"));
    code.outputType = CustomOutputType::Float1;
    CustomInput input;
    input.inputName = env.Intern("V");
    REQUIRE(code.inputs.TryPushBack(input));
    const Guid node = custom.Add("Material.CustomHlsl", env.Save(code));
    custom.Connect(source, "Result", node, "V");
    custom.Connect(node, "Result", OutputNodeId, "AmbientOcclusion");
    MaterialTranslation refused(env.allocator);
    REQUIRE(TranslateVolumes(custom, refused));
    CHECK(HasOnlyErrorAt(refused, MaterialDiagnosticCode::TypeMismatch, node));
}

// 생성 원문: slot 선언 여덟 줄, include 한 번, 호출 모양이다. SVT가 없으면 include하지 않는다.
TEST(MaterialSparseVolume_GeneratedSource) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid node =
        fixture.Add("Material.SparseVolumeTextureSample", env.Save(VolumeSample(MixedId)));
    VolumeToAo(fixture, node, "Attributes B");
    MaterialTranslation out(env.allocator);
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(GenerateVolumes(fixture, out, source));
    CHECK(HasPart(source,
                  "\n#include "
                  "\"/Engine/Private/SparseVolumeTexture/SparseVolumeTextureCommon.rsh\"\n\n"
                  "Texture3D<uint> MaterialTexture0;\n"
                  "Texture3D<float4> MaterialTexture0TileA;\n"
                  "SamplerState MaterialTexture0TileASampler;\n"
                  "Texture3D<float4> MaterialTexture0TileB;\n"
                  "SamplerState MaterialTexture0TileBSampler;\n"
                  "cbuffer MaterialTexture0Uniforms {\n"
                  "    uint4 MaterialTexture0Packed0;\n"
                  "    uint4 MaterialTexture0Packed1;\n"
                  "};\n"));
    CHECK(HasPart(source, "SparseVolumeTextureCalculateMipLevel(SparseVolumeTextureUnpackUniforms("
                          "MaterialTexture0Packed0, MaterialTexture0Packed1), "));
    // 넷째 인자 묶음은 (bias, SvPosition.xy, frame)이다.
    CHECK(HasPart(source, ".x, "));
    CHECK(HasPart(source, ".yz, uint("));
    CHECK(HasPart(source, ".w))"));
    CHECK(HasPart(source, "SparseVolumeTextureSamplePageTable(MaterialTexture0, "
                          "SparseVolumeTextureUnpackUniforms("));
    CHECK(HasPart(source, "SparseVolumeTextureSamplePageTableSecondMipWrapper("));
    // Clamp 0·Wrap 1·Mirror 2(축 순서)다.
    CHECK(HasPart(source, ", 0u, 1u, 2u, int("));
    CHECK(HasPart(source, "SparseVolumeTextureSamplePhysicalTileData(MaterialTexture0TileA, "
                          "MaterialTexture0TileB, MaterialTexture0TileASampler, "
                          "MaterialTexture0TileBSampler, "));
    CHECK(HasPart(source, "SparseVolumeTextureSamplePhysicalTileDataSecondMipWrapper("));
    CHECK(HasPart(source, "SparseVolumeTextureCombineMipSamples("));
    CHECK(!HasPart(source, "SamplerState MaterialTexture0Sampler;"));

    GraphFixture plain(env);
    plain.Connect(AddVarying(plain, 0.5f), "Result", OutputNodeId, "AmbientOcclusion");
    MaterialTranslation other(env.allocator);
    MaterialGeneratedSource none(env.allocator);
    REQUIRE(GenerateVolumes(plain, other, none));
    CHECK(!HasPart(none, "SparseVolumeTexture"));
}

} // namespace material_sparse_volume_lowering_tests_file
