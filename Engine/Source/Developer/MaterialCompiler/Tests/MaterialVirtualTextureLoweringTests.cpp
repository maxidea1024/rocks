#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialCompiler/MaterialFunctionParameterOverride.h>
#include <MaterialCompiler/MaterialIrVirtualTexture.h>
#include <MaterialCompiler/MaterialShaderTraitsBuilder.h>
#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/Nodes/VirtualTexture/RuntimeVirtualTextureSampleParameterProperties.generated.h>
#include <MaterialSchema/Nodes/VirtualTexture/RuntimeVirtualTextureSampleParameterProperties.h>
#include <MaterialSchema/Nodes/VirtualTexture/RuntimeVirtualTextureSampleProperties.generated.h>
#include <MaterialSchema/Nodes/VirtualTexture/RuntimeVirtualTextureSampleProperties.h>

#include "MaterialFunctionFixture.h"
#include "MaterialGraphFixture.h"

// 런타임 가상 텍스처를 읽는 노드 둘의 번역 시험이다(Docs/Design/VirtualTexture 7.6절): 비었거나
// 맞지 않는 에셋의 문구, 종류와 속성의 테이블, 좌표와 mip 방식의 IR 모양, 정점 단계, 피드백,
// 가상 텍스처를 쓸 수 없는 대상과 도메인, 파라미터 slot과 함수 override, 생성 원문을 본다.
using namespace rocks;
using namespace rocks::material;
namespace material_virtual_texture_lowering_tests_file {

using namespace material_graph_fixture;
using namespace material_function_fixture;

namespace {

using MipMode = RuntimeVirtualTextureMipValueMode;
using AddressMode = RuntimeVirtualTextureAddressMode;
using Property = IrVirtualTextureProperty;

constexpr uint64 GroundIdHigh = 0x525654ull;
constexpr Guid AdaptiveId{GroundIdHigh, 20};
constexpr Guid UnknownId{GroundIdHigh, 99};
constexpr Guid GroundParameterId{0x525650ull, 1};
constexpr Guid GroundFunctionId{0x525646ull, 1};
constexpr Guid GroundFunctionOutput{0x525646ull, 2};

constexpr VirtualTextureContent Contents[] = {
    VirtualTextureContent::BaseColor,
    VirtualTextureContent::Mask4,
    VirtualTextureContent::BaseColorNormalRoughness,
    VirtualTextureContent::BaseColorNormalSpecular,
    VirtualTextureContent::BaseColorNormalSpecularYCoCg,
    VirtualTextureContent::BaseColorNormalSpecularMaskYCoCg,
    VirtualTextureContent::WorldHeight,
    VirtualTextureContent::Displacement};
constexpr usize ContentCount = sizeof(Contents) / sizeof(Contents[0]);
constexpr StringView Pins[] = {"BaseColor",   "Specular", "Roughness",    "Normal",
                               "WorldHeight", "Mask",     "Displacement", "Mask4"};

// 종류마다 하나씩 있는 시험 에셋이다.
constexpr Guid GroundId(VirtualTextureContent content) noexcept {
    return Guid{GroundIdHigh, static_cast<uint64>(content) + 1};
}

MaterialVirtualTextureFacts GroundFacts(Guid asset, VirtualTextureContent content,
                                        bool isAdaptive = false) noexcept {
    MaterialVirtualTextureFacts facts;
    facts.asset = asset;
    facts.content = content;
    facts.isAdaptive = isAdaptive;
    return facts;
}

const MaterialVirtualTextureFacts TestGrounds[] = {
    GroundFacts(GroundId(Contents[0]), Contents[0]),
    GroundFacts(GroundId(Contents[1]), Contents[1]),
    GroundFacts(GroundId(Contents[2]), Contents[2]),
    GroundFacts(GroundId(Contents[3]), Contents[3]),
    GroundFacts(GroundId(Contents[4]), Contents[4]),
    GroundFacts(GroundId(Contents[5]), Contents[5]),
    GroundFacts(GroundId(Contents[6]), Contents[6]),
    GroundFacts(GroundId(Contents[7]), Contents[7]),
    GroundFacts(AdaptiveId, VirtualTextureContent::BaseColor, true)};
static_assert(sizeof(TestGrounds) / sizeof(TestGrounds[0]) == ContentCount + 1,
              "every virtual texture content needs its test asset");

MaterialTranslationTarget GroundTarget() noexcept {
    MaterialTranslationTarget target;
    target.runtimeVirtualTextures = true;
    return target;
}

bool TranslateGrounds(GraphFixture& fixture, MaterialTranslation& out,
                      const MaterialTraitsDesc& traits = Traits(),
                      const MaterialTranslationTarget& target = GroundTarget(),
                      const MaterialSourceProvider* sources = nullptr) noexcept {
    MaterialTranslationInput input{fixture.document, fixture.env.catalog, fixture.env.names,
                                   traits,           TestAssetId,         target};
    input.virtualTextures = TestGrounds;
    input.sources = sources;
    return fixture.ready && TranslateMaterial(fixture.env.allocator, input, out).IsOk();
}

bool GenerateGrounds(GraphFixture& fixture, MaterialTranslation& out,
                     MaterialGeneratedSource& source) noexcept {
    return TranslateGrounds(fixture, out) && out.succeeded &&
           WriteMaterialSource(fixture.env.allocator, out.module, Traits(), TestAssetId,
                               MainGraphId, source)
               .IsOk() &&
           source.succeeded;
}

RuntimeVirtualTextureSampleProperties GroundSample(VirtualTextureContent content,
                                                   MipMode mode = MipMode::None) noexcept {
    RuntimeVirtualTextureSampleProperties properties;
    properties.virtualTexture.assetId = AssetId{GroundId(content)};
    properties.materialType = content;
    properties.mipValueMode = mode;
    return properties;
}

RuntimeVirtualTextureSampleParameterProperties GroundParameter(TranslatorEnv& env, Guid asset,
                                                               StringView name) noexcept {
    RuntimeVirtualTextureSampleParameterProperties properties;
    properties.virtualTexture.assetId = AssetId{asset};
    properties.parameterName = name.IsEmpty() ? Name() : env.Intern(name);
    properties.parameterId = GroundParameterId;
    return properties;
}

Guid AddSample(GraphFixture& fixture,
               const RuntimeVirtualTextureSampleProperties& properties) noexcept {
    return fixture.Add("Material.RuntimeVirtualTextureSample", fixture.env.Save(properties));
}

Guid AddParameter(GraphFixture& fixture,
                  const RuntimeVirtualTextureSampleParameterProperties& properties) noexcept {
    return fixture.Add("Material.RuntimeVirtualTextureSampleParameter",
                       fixture.env.Save(properties));
}

Guid AddFloat3(GraphFixture& fixture, float value) noexcept {
    Constant3Properties properties;
    properties.constant = LinearColor{value, value, value, 1.0f};
    return fixture.Add("Material.Constant3", fixture.env.Save(properties));
}

// property 출력의 성분 하나를 AO에 잇는다. component는 vector 속성에만 쓴다.
void GroundToAo(GraphFixture& fixture, Guid node, Property property, uint8 component = 0) noexcept {
    const StringView pin = Pins[static_cast<usize>(property)];
    if (VirtualTexturePropertyType(property).components == 1) {
        fixture.Connect(node, pin, OutputNodeId, "AmbientOcclusion");
        return;
    }

    ComponentMaskProperties mask;
    mask.r = component == 0;
    mask.g = component == 1;
    mask.b = component == 2;
    mask.a = component == 3;
    const Guid picked = fixture.Add("Material.ComponentMask", fixture.env.Save(mask));
    fixture.Connect(node, pin, picked, "Input");
    fixture.Connect(picked, "Result", OutputNodeId, "AmbientOcclusion");
}

bool HasPart(StringView text, StringView part) noexcept {
    return text.Contains(part, StringComparison::CaseSensitive);
}

usize CountParts(StringView text, StringView part) noexcept {
    usize count = 0;
    for (usize at = 0; at + part.ByteCount() <= text.ByteCount(); ++at) {
        count += StringView(text.Data() + at, part.ByteCount()) == part ? 1 : 0;
    }

    return count;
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

bool IsZero(const IrValue& value) noexcept {
    if (value.op != IrOp::Constant) {
        return false;
    }

    bool isZero = true;
    for (uint8 component = 0; component < value.type.components; ++component) {
        isZero = isZero && FloatOf(value, component) == 0.0f;
    }

    return isZero;
}

usize CountUnavailable(const MaterialTranslation& out,
                       nodegraph::GraphDiagnosticSeverity severity) noexcept {
    return CountDiagnostics(out, MaterialDiagnosticCode::VirtualTextureUnavailable, severity);
}

// Roughness를 AO에 이은 그래프가 node 위치의 그 문구 오류 하나로 끝나는가다.
bool RejectsRead(GraphFixture& fixture, Guid node, MaterialDiagnosticCode code,
                 StringView message) noexcept {
    fixture.Connect(node, "Roughness", OutputNodeId, "AmbientOcclusion");
    MaterialTranslation out(fixture.env.allocator);
    return TranslateGrounds(fixture, out) && HasOnlyErrorAt(out, code, node) &&
           HasMessage(out, message);
}

// 읽지 않고 속성의 빈 값으로 끝난 번역인가다.
bool IsConstantRead(const MaterialTranslation& out, float expected) noexcept {
    return out.succeeded && CountOps(out, IrOp::VirtualTextureLoad) == 0 &&
           out.module.Textures().IsEmpty() &&
           IsFloatResult(out, "AmbientOcclusion", Span<const float>(&expected, 1));
}

} // namespace

// 종류마다 어느 속성을 어느 layer에서 푸는지와, 없는 속성의 값이다(2.4절, 1.2절 21).
TEST(MaterialVirtualTexture_PropertiesOfEachContent) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    for (VirtualTextureContent content : Contents) {
        for (uint32 index = 0; index < IrVirtualTexturePropertyCount; ++index) {
            const Property property = static_cast<Property>(index);
            const uint8 component = property == Property::Normal ? 2 : 0;
            GraphFixture fixture(env);
            GroundToAo(fixture, AddSample(fixture, GroundSample(content)), property, component);
            MaterialTranslation out(env.allocator);
            REQUIRE(TranslateGrounds(fixture, out));
            REQUIRE(out.succeeded);
            CHECK(out.diagnostics.items.IsEmpty());
            const IrVirtualTextureLayers layers = VirtualTextureLayersOf(content, property);
            if (layers.count == 0) {
                CHECK(IsConstantRead(out, VirtualTextureEmptyValue(property)[component]));
                continue;
            }

            REQUIRE(out.module.Textures().Size() == 1);
            const IrTexture& slot = out.module.Textures()[0];
            CHECK(slot.kind == IrTextureKind::RuntimeVirtualTexture);
            CHECK(slot.source == IrTextureSource::Asset);
            CHECK(slot.id == GroundId(content) && slot.defaultAsset == GroundId(content));
            CHECK(slot.virtualTextureContent == content);
            CHECK(!slot.isAdaptive);

            CHECK(CountOps(out, IrOp::VirtualTextureLoad) == 1);
            CHECK(CountOps(out, IrOp::VirtualTextureSample) == layers.count);
            CHECK(CountOps(out, IrOp::VirtualTextureUnpack) == 1);
            const IrValue* unpack = FindOp(out, IrOp::VirtualTextureUnpack);
            REQUIRE(unpack != nullptr);
            CHECK(unpack->type == VirtualTexturePropertyType(property));
            CHECK(unpack->immediate[0] == index);
            CHECK(unpack->immediate[1] == static_cast<uint64>(content));
            for (usize at = 0; at < 2; ++at) {
                const IrValue& layer = ValueOf(out, unpack->operands[2 + at]);
                if (at >= layers.count) {
                    CHECK(IsZero(layer));
                    continue;
                }

                CHECK(layer.op == IrOp::VirtualTextureSample);
                CHECK(layer.immediate[0] == layers.layers[at]);
                CHECK(layer.operands[1] == unpack->operands[1]);
            }
        }
    }
}

// 출력 여럿은 페이지 읽기와 layer 샘플을 나눠 쓴다.
TEST(MaterialVirtualTexture_OutputsShareTheRead) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid node =
        AddSample(fixture, GroundSample(VirtualTextureContent::BaseColorNormalSpecular));
    fixture.Connect(node, "Roughness", OutputNodeId, "AmbientOcclusion");
    const Guid slab = fixture.Add("Material.SurfaceSlab");
    fixture.Connect(node, "Roughness", slab, "Roughness");
    fixture.Connect(node, "Normal", slab, "Normal");
    fixture.Connect(slab, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateGrounds(fixture, out));
    REQUIRE(out.succeeded);
    CHECK(CountOps(out, IrOp::VirtualTextureLoad) == 1);
    // Roughness는 layer 1, Normal은 layer 0과 1이다.
    CHECK(CountOps(out, IrOp::VirtualTextureSample) == 2);
    CHECK(CountOps(out, IrOp::VirtualTextureUnpack) == 2);
    CHECK(out.module.Textures().Size() == 1);
}

// 가상 텍스처의 내용은 실행 중에 바뀌므로, 그것으로 자르는 물체는 그림자를 다시 그려야 한다
// (Docs/Design/VirtualShadows 9.7절).
TEST(MaterialVirtualTexture_ChangesThePixelShape) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const StringView slots[] = {"OpacityMask", "AmbientOcclusion"};
    for (const StringView slot : slots) {
        GraphFixture fixture(env);
        const Guid node =
            AddSample(fixture, GroundSample(VirtualTextureContent::BaseColorNormalSpecular));
        fixture.Connect(node, "Roughness", OutputNodeId, slot);
        const MaterialTraitsDesc desc = Traits(BlendMode::Masked);
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateGrounds(fixture, out, desc));
        REQUIRE(out.succeeded && CountOps(out, IrOp::VirtualTextureLoad) == 1);
        MaterialShaderTraits traits(env.allocator);
        REQUIRE(MakeMaterialShaderTraits(out, desc, MaterialQualityLevel::None, traits));
        CHECK(traits.usesVirtualTexture);
        CHECK(traits.animatesPixelShape == (slot == slots[0]));
    }
}

// 에셋이 없는 샘플 노드는 상수다. 이름 있는 파라미터는 에셋이 있어야 한다(UE
// MaterialExpressions.cpp:3340–3352, 3704–3712).
TEST(MaterialVirtualTexture_EmptyAsset) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture plain(env);
    const Guid sample = AddSample(plain, RuntimeVirtualTextureSampleProperties{});
    GroundToAo(plain, sample, Property::Roughness);
    MaterialTranslation empty(env.allocator);
    REQUIRE(TranslateGrounds(plain, empty));
    CHECK(empty.diagnostics.items.IsEmpty());
    CHECK(IsConstantRead(empty, 0.5f));

    GraphFixture unnamed(env);
    const Guid ordinary = AddParameter(unnamed, GroundParameter(env, Guid{}, StringView()));
    GroundToAo(unnamed, ordinary, Property::Mask);
    MaterialTranslation constant(env.allocator);
    REQUIRE(TranslateGrounds(unnamed, constant));
    CHECK(IsConstantRead(constant, 1.0f));

    GraphFixture named(env);
    CHECK(RejectsRead(named, AddParameter(named, GroundParameter(env, Guid{}, "Ground")),
                      MaterialDiagnosticCode::MissingInput, "Missing input Virtual Texture"));
}

// 찾지 못한 에셋과, 노드의 속성이 에셋과 다른 때의 문구다(UE ValidateVirtualTextureParameters).
TEST(MaterialVirtualTexture_AssetErrors) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    RuntimeVirtualTextureSampleProperties properties;
    properties.virtualTexture.assetId = AssetId{UnknownId};
    GraphFixture unknown(env);
    CHECK(RejectsRead(unknown, AddSample(unknown, properties),
                      MaterialDiagnosticCode::InvalidProperty,
                      "Requires valid RuntimeVirtualTexture"));

    SystemAllocator scratch;
    StringBuilder<> content(scratch);
    content << "Material type is 'Mask4', should be 'Base Color, Normal, Roughness' to match "
            << AssetId{GroundId(VirtualTextureContent::BaseColorNormalRoughness)};
    REQUIRE(content.Status());
    properties = GroundSample(VirtualTextureContent::BaseColorNormalRoughness);
    properties.materialType = VirtualTextureContent::Mask4;
    GraphFixture other(env);
    CHECK(RejectsRead(other, AddSample(other, properties), MaterialDiagnosticCode::InvalidProperty,
                      content.View()));

    StringBuilder<> adaptive(scratch);
    adaptive << "Adaptive page table is '0', should be '1' to match " << AssetId{AdaptiveId};
    REQUIRE(adaptive.Status());
    properties = GroundSample(VirtualTextureContent::BaseColor);
    properties.virtualTexture.assetId = AssetId{AdaptiveId};
    GraphFixture fixed(env);
    CHECK(RejectsRead(fixed, AddSample(fixed, properties), MaterialDiagnosticCode::InvalidProperty,
                      adaptive.View()));

    // 같게 두면 slot이 adaptive를 옮긴다.
    properties.adaptive = true;
    GraphFixture matched(env);
    GroundToAo(matched, AddSample(matched, properties), Property::BaseColor);
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateGrounds(matched, out));
    REQUIRE(out.succeeded);
    REQUIRE(out.module.Textures().Size() == 1);
    CHECK(out.module.Textures()[0].isAdaptive);

    // 맞지 않으면 가상 텍스처를 쓸 수 없는 대상에서도 오류다(대상마다 결과가 달라지지 않는다).
    properties.adaptive = false;
    GraphFixture disabled(env);
    const Guid node = AddSample(disabled, properties);
    GroundToAo(disabled, node, Property::BaseColor);
    MaterialTranslation refused(env.allocator);
    REQUIRE(TranslateGrounds(disabled, refused, Traits(), MaterialTranslationTarget{}));
    CHECK(HasOnlyErrorAt(refused, MaterialDiagnosticCode::InvalidProperty, node));
}

// 좌표 둘을 함께 이었거나 수가 아니면 오류다(UE MaterialExpressions.cpp:3386–3390).
TEST(MaterialVirtualTexture_CoordinateErrors) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const auto roughness = GroundSample(VirtualTextureContent::BaseColorNormalRoughness);
    GraphFixture both(env);
    const Guid first = AddSample(both, roughness);
    both.Connect(both.Add("Material.Constant2"), "Result", first, "Coordinates");
    both.Connect(AddFloat3(both, 1.0f), "Result", first, "WorldPosition");
    CHECK(RejectsRead(both, first, MaterialDiagnosticCode::InvalidProperty,
                      "Only one of 'Coordinates' and 'WorldPosition' can be used"));

    GraphFixture boolean(env);
    const Guid second = AddSample(boolean, roughness);
    boolean.Connect(boolean.Add("Material.StaticBool"), "Result", second, "Coordinates");
    CHECK(RejectsRead(boolean, second, MaterialDiagnosticCode::TypeMismatch,
                      "Texture coordinates must be numeric"));
}

// 미분과 mip 값의 문구다(UE MaterialExpressions.cpp:3455–3477).
TEST(MaterialVirtualTexture_MipInputErrors) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    constexpr VirtualTextureContent Content = VirtualTextureContent::BaseColorNormalRoughness;
    constexpr StringView Missing = "Derivative MipValueMode requires connected DDX and DDY pins.";
    for (MipMode mode : {MipMode::DerivativeUV, MipMode::DerivativeWorld}) {
        GraphFixture none(env);
        CHECK(RejectsRead(none, AddSample(none, GroundSample(Content, mode)),
                          MaterialDiagnosticCode::MissingInput, Missing));

        GraphFixture half(env);
        const Guid node = AddSample(half, GroundSample(Content, mode));
        half.Connect(AddFloat3(half, 0.1f), "Result", node, "DDX");
        CHECK(RejectsRead(half, node, MaterialDiagnosticCode::MissingInput, Missing));
    }

    GraphFixture boolean(env);
    const Guid derivative = AddSample(boolean, GroundSample(Content, MipMode::DerivativeUV));
    boolean.Connect(AddFloat3(boolean, 0.1f), "Result", derivative, "DDX");
    boolean.Connect(boolean.Add("Material.StaticBool"), "Result", derivative, "DDY");
    CHECK(RejectsRead(boolean, derivative, MaterialDiagnosticCode::TypeMismatch,
                      "Invalid DDY(UVs) parameter"));

    // 세계 미분은 성분 셋이다. 둘을 0으로 채우지 않는다.
    GraphFixture pair(env);
    const Guid world = AddSample(pair, GroundSample(Content, MipMode::DerivativeWorld));
    pair.Connect(pair.Add("Material.Constant2"), "Result", world, "DDX");
    pair.Connect(AddFloat3(pair, 0.1f), "Result", world, "DDY");
    GroundToAo(pair, world, Property::Roughness);
    MaterialTranslation refused(env.allocator);
    REQUIRE(TranslateGrounds(pair, refused));
    CHECK(HasOnlyErrorAt(refused, MaterialDiagnosticCode::TypeMismatch, world));

    for (MipMode mode : {MipMode::MipLevel, MipMode::MipBias}) {
        GraphFixture fixture(env);
        const Guid node = AddSample(fixture, GroundSample(Content, mode));
        fixture.Connect(fixture.Add("Material.StaticBool"), "Result", node, "MipValue");
        CHECK(RejectsRead(fixture, node, MaterialDiagnosticCode::TypeMismatch,
                          "Invalid mip map parameter"));
    }
}

// 좌표: 잇지 않으면 절대 세계 위치, 세계 위치는 원점 방식대로, UV는 앞의 두 성분이다.
TEST(MaterialVirtualTexture_Coordinates) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const auto roughness = GroundSample(VirtualTextureContent::BaseColorNormalRoughness);
    GraphFixture plain(env);
    GroundToAo(plain, AddSample(plain, roughness), Property::Roughness);
    MaterialTranslation byDefault(env.allocator);
    REQUIRE(TranslateGrounds(plain, byDefault));
    REQUIRE(byDefault.succeeded);
    const IrValue* uv = FindOp(byDefault, IrOp::VirtualTextureUv);
    REQUIRE(uv != nullptr);
    CHECK(uv->immediate[0] == 0);
    CHECK(uv->type == IrFloat(2));
    CHECK(ReadsContext(ValueOf(byDefault, uv->operands[1]), "WorldPosition"));

    for (PositionOrigin origin : {PositionOrigin::Absolute, PositionOrigin::CameraRelative}) {
        GraphFixture fixture(env);
        auto properties = roughness;
        properties.worldPositionOriginType = origin;
        const Guid node = AddSample(fixture, properties);
        fixture.Connect(fixture.Add("Material.CameraVector"), "Result", node, "WorldPosition");
        GroundToAo(fixture, node, Property::Roughness);
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateGrounds(fixture, out));
        REQUIRE(out.succeeded);
        const IrValue* read = FindOp(out, IrOp::VirtualTextureUv);
        REQUIRE(read != nullptr);
        CHECK(ValueOf(out, read->operands[1]).type == IrDouble(3));
        bool readsPreView = false;
        for (const IrValue& value : out.module.Values()) {
            readsPreView = readsPreView || ReadsContext(value, "PreViewTranslation");
        }

        CHECK(readsPreView == (origin == PositionOrigin::CameraRelative));
    }

    for (AddressMode mode : {AddressMode::Clamp, AddressMode::Wrap}) {
        for (StringView source :
             {StringView("Material.Constant2"), StringView("Material.Constant3"),
              StringView("Material.WorldPosition")}) {
            GraphFixture fixture(env);
            auto properties = roughness;
            properties.textureAddressMode = mode;
            const Guid node = AddSample(fixture, properties);
            const StringView output = source == "Material.WorldPosition" ? "XYZ" : "Result";
            fixture.Connect(fixture.Add(source), output, node, "Coordinates");
            GroundToAo(fixture, node, Property::Roughness);
            MaterialTranslation out(env.allocator);
            REQUIRE(TranslateGrounds(fixture, out));
            REQUIRE(out.succeeded);
            CHECK(CountOps(out, IrOp::VirtualTextureUv) == 0);
            const IrValue* load = FindOp(out, IrOp::VirtualTextureLoad);
            REQUIRE(load != nullptr);
            CHECK(ValueOf(out, load->operands[1]).type == IrFloat(2));
            CHECK(load->immediate[0] ==
                  (mode == AddressMode::Wrap ? IrVirtualTextureWrap : IrVirtualTextureClamp));
        }
    }
}

// mip 방식 다섯의 IR 모양이다(7.6절의 표).
TEST(MaterialVirtualTexture_MipModes) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    constexpr float MipValue = 3.0f;
    struct Case {
        MipMode mode;
        bool isLevel;
        bool isScreen;
        bool isGiven;
        bool readsMip;
    };
    const Case cases[] = {{MipMode::None, false, true, false, false},
                          {MipMode::MipBias, false, true, false, true},
                          {MipMode::MipLevel, true, false, false, true},
                          {MipMode::DerivativeUV, false, false, true, false},
                          {MipMode::DerivativeWorld, false, false, true, false}};
    // view의 mip bias가 없는 모바일에서 모양을 본다.
    MaterialTranslationTarget target = GroundTarget();
    target.isMobile = true;
    for (const Case& item : cases) {
        GraphFixture fixture(env);
        const Guid node = AddSample(
            fixture, GroundSample(VirtualTextureContent::BaseColorNormalRoughness, item.mode));
        if (item.isGiven) {
            fixture.Connect(AddFloat3(fixture, 0.1f), "Result", node, "DDX");
            fixture.Connect(AddFloat3(fixture, 0.2f), "Result", node, "DDY");
        } else if (item.readsMip) {
            fixture.Connect(AddConstant(fixture, MipValue), "Result", node, "MipValue");
        }

        GroundToAo(fixture, node, Property::Roughness);
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateGrounds(fixture, out, Traits(), target));
        REQUIRE(out.succeeded);
        CHECK(CountOps(out, IrOp::Ddx) == (item.isScreen ? 1u : 0u));
        CHECK(CountOps(out, IrOp::Ddy) == (item.isScreen ? 1u : 0u));
        const IrValue* load = FindOp(out, IrOp::VirtualTextureLoad);
        REQUIRE(load != nullptr);
        CHECK(load->immediate[1] == (item.isLevel ? 1u : 0u));
        CHECK(IsZero(ValueOf(out, load->operands[2])) == item.isLevel);
        CHECK(FloatOf(ValueOf(out, load->operands[3]), 0) == (item.readsMip ? MipValue : 0.0f));
        // 세계 미분은 축에 투영한다. 세계 위치의 UV와 합쳐 셋이다.
        CHECK(CountOps(out, IrOp::VirtualTextureUv) ==
              (item.mode == MipMode::DerivativeWorld ? 3u : 1u));
        if (item.mode == MipMode::DerivativeUV) {
            const IrValue& gradients = ValueOf(out, load->operands[2]);
            CHECK(FloatOf(gradients, 1) == 0.1f && FloatOf(gradients, 2) == 0.2f);
        }
    }

    // 잇지 않은 mip 값은 0이다.
    GraphFixture unconnected(env);
    GroundToAo(unconnected,
               AddSample(unconnected, GroundSample(VirtualTextureContent::BaseColorNormalRoughness,
                                                   MipMode::MipLevel)),
               Property::Roughness);
    MaterialTranslation level(env.allocator);
    REQUIRE(TranslateGrounds(unconnected, level, Traits(), target));
    REQUIRE(level.succeeded);
    const IrValue* zero = FindOp(level, IrOp::VirtualTextureLoad);
    REQUIRE(zero != nullptr);
    CHECK(IsZero(ValueOf(level, zero->operands[3])));
}

// view의 자동 mip bias: level에는 더하고 미분에는 곱한다. 모바일과 표면이 아닌 도메인은 없다.
TEST(MaterialVirtualTexture_ViewMipBias) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    struct Case {
        MaterialDomain domain;
        bool isMobile;
        bool isBiased;
    };
    const Case cases[] = {{MaterialDomain::Surface, false, true},
                          {MaterialDomain::Surface, true, false},
                          {MaterialDomain::LightFunction, false, false}};
    for (const Case& item : cases) {
        for (MipMode mode : {MipMode::None, MipMode::MipLevel}) {
            GraphFixture fixture(env);
            const Guid node = AddSample(
                fixture, GroundSample(VirtualTextureContent::BaseColorNormalRoughness, mode));
            fixture.Connect(node, "Roughness", OutputNodeId,
                            item.domain == MaterialDomain::LightFunction ? "EmissiveColor"
                                                                         : "AmbientOcclusion");
            MaterialTranslationTarget target = GroundTarget();
            target.isMobile = item.isMobile;
            MaterialTranslation out(env.allocator);
            REQUIRE(TranslateGrounds(fixture, out, Traits(BlendMode::Opaque, item.domain), target));
            REQUIRE(out.succeeded);
            const IrValue* load = FindOp(out, IrOp::VirtualTextureLoad);
            REQUIRE(load != nullptr);
            bool readsBias = false;
            bool readsMultiply = false;
            for (const IrValue& value : out.module.Values()) {
                readsBias = readsBias || ReadsContext(value, "MaterialTextureMipBias");
                readsMultiply =
                    readsMultiply || ReadsContext(value, "MaterialTextureDerivativeMultiply");
            }

            const bool isLevel = mode == MipMode::MipLevel;
            CHECK(readsBias == (item.isBiased && isLevel));
            CHECK(readsMultiply == (item.isBiased && !isLevel));
            CHECK((ValueOf(out, load->operands[2]).op == IrOp::Multiply) ==
                  (item.isBiased && !isLevel));
        }
    }
}

// 정점 단계에는 화면 미분이 없다: None과 MipBias도 level을 읽고 view의 mip bias가 없다.
TEST(MaterialVirtualTexture_VertexStage) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    constexpr float MipValue = 2.0f;
    for (MipMode mode :
         {MipMode::None, MipMode::MipBias, MipMode::MipLevel, MipMode::DerivativeUV}) {
        GraphFixture fixture(env);
        const Guid node =
            AddSample(fixture, GroundSample(VirtualTextureContent::WorldHeight, mode));
        const bool readsMip = mode == MipMode::MipBias || mode == MipMode::MipLevel;
        if (readsMip) {
            fixture.Connect(AddConstant(fixture, MipValue), "Result", node, "MipValue");
        } else if (mode == MipMode::DerivativeUV) {
            fixture.Connect(AddFloat3(fixture, 0.1f), "Result", node, "DDX");
            fixture.Connect(AddFloat3(fixture, 0.1f), "Result", node, "DDY");
        }

        fixture.Connect(node, "WorldHeight", OutputNodeId, "WorldPositionOffset");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateGrounds(fixture, out));
        REQUIRE(out.succeeded);
        const IrValue* load = FindOp(out, IrOp::VirtualTextureLoad);
        REQUIRE(load != nullptr);
        CHECK(load->immediate[1] == (mode == MipMode::DerivativeUV ? 0u : 1u));
        const IrValue& mip = ValueOf(out, load->operands[3]);
        REQUIRE(mip.op == IrOp::Constant);
        CHECK(FloatOf(mip, 0) == (readsMip ? MipValue : 0.0f));
        CHECK(CountOps(out, IrOp::Ddx) == 0);
    }
}

// 피드백은 MipLevel 방식에서만 끌 수 있다(UE bForceEnableFeedback).
TEST(MaterialVirtualTexture_Feedback) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    for (MipMode mode : {MipMode::None, MipMode::MipBias, MipMode::MipLevel}) {
        for (bool enabled : {false, true}) {
            GraphFixture fixture(env);
            auto properties = GroundSample(VirtualTextureContent::BaseColorNormalRoughness, mode);
            properties.enableFeedback = enabled;
            GroundToAo(fixture, AddSample(fixture, properties), Property::Roughness);
            MaterialTranslation out(env.allocator);
            REQUIRE(TranslateGrounds(fixture, out));
            REQUIRE(out.succeeded);
            const IrValue* load = FindOp(out, IrOp::VirtualTextureLoad);
            REQUIRE(load != nullptr);
            CHECK(load->immediate[2] == (enabled || mode != MipMode::MipLevel ? 1u : 0u));
        }
    }
}

// 가상 텍스처를 쓸 수 없는 대상은 상수와 Info이고, 장면이 없는 도메인은 상수와 Warning이다.
TEST(MaterialVirtualTexture_Unavailable) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    using Severity = nodegraph::GraphDiagnosticSeverity;
    const auto sample = GroundSample(VirtualTextureContent::BaseColorNormalRoughness);
    constexpr uint32 Consulted = ToMask(MaterialTargetField::RuntimeVirtualTextures);
    GraphFixture disabled(env);
    GroundToAo(disabled, AddSample(disabled, sample), Property::Roughness);
    MaterialTranslation off(env.allocator);
    REQUIRE(TranslateGrounds(disabled, off, Traits(), MaterialTranslationTarget{}));
    CHECK(IsConstantRead(off, 0.5f));
    CHECK(CountUnavailable(off, Severity::Info) == 1);
    CHECK(CountUnavailable(off, Severity::Warning) == 0);
    CHECK((off.consultedTarget & Consulted) != 0);

    MaterialTranslation on(env.allocator);
    REQUIRE(TranslateGrounds(disabled, on));
    REQUIRE(on.succeeded);
    CHECK(CountUnavailable(on, Severity::Info) == 0);
    CHECK(CountOps(on, IrOp::VirtualTextureLoad) == 1);
    CHECK((on.consultedTarget & Consulted) != 0);

    for (MaterialDomain domain : {MaterialDomain::UserInterface, MaterialDomain::PostProcess}) {
        GraphFixture fixture(env);
        fixture.Connect(AddSample(fixture, sample), "Roughness", OutputNodeId, "EmissiveColor");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateGrounds(fixture, out, Traits(BlendMode::Opaque, domain)));
        CHECK(out.succeeded);
        CHECK(CountOps(out, IrOp::VirtualTextureLoad) == 0);
        CHECK(CountUnavailable(out, Severity::Warning) == 1);
        CHECK((out.consultedTarget & Consulted) == 0);
    }
}

// VirtualTextureFeatureSwitch는 런타임 가상 텍스처를 쓸 수 있는 대상에서 Yes다. 텍스처 에셋의
// 스트리밍 가상 텍스처는 보지 않는다.
TEST(MaterialVirtualTexture_FeatureSwitch) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    for (bool available : {false, true}) {
        GraphFixture fixture(env);
        const Guid node = fixture.Add("Material.VirtualTextureFeatureSwitch");
        fixture.Connect(AddConstant(fixture, 0.25f), "Result", node, "No");
        fixture.Connect(AddConstant(fixture, 0.75f), "Result", node, "Yes");
        fixture.Connect(node, "Result", OutputNodeId, "AmbientOcclusion");
        MaterialTranslationTarget target;
        target.runtimeVirtualTextures = available;
        target.virtualTexturing = !available;
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateGrounds(fixture, out, Traits(), target));
        const float expected = available ? 0.75f : 0.25f;
        CHECK(IsFloatResult(out, "AmbientOcclusion", Span<const float>(&expected, 1)));
    }
}

// 같은 id의 파라미터 둘은 slot 하나다. 이름이 없으면 보통 샘플이다(UE HasAParameterName).
TEST(MaterialVirtualTexture_ParameterSlots) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    constexpr VirtualTextureContent Content = VirtualTextureContent::BaseColorNormalSpecular;
    GraphFixture fixture(env);
    auto properties = GroundParameter(env, GroundId(Content), "Ground");
    properties.materialType = Content;
    const Guid first = AddParameter(fixture, properties);
    const Guid second = AddParameter(fixture, properties);
    const Guid sum = fixture.Add("Material.Add");
    fixture.Connect(first, "Roughness", sum, "A");
    fixture.Connect(second, "Specular", sum, "B");
    fixture.Connect(sum, "Result", OutputNodeId, "AmbientOcclusion");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateGrounds(fixture, out));
    REQUIRE(out.succeeded);
    REQUIRE(out.module.Textures().Size() == 1);
    const IrTexture& slot = out.module.Textures()[0];
    CHECK(slot.source == IrTextureSource::Parameter);
    CHECK(slot.id == GroundParameterId);
    CHECK(slot.defaultAsset == GroundId(Content));
    CHECK(slot.virtualTextureContent == Content);
    CHECK(CountOps(out, IrOp::VirtualTextureLoad) == 1);

    properties.parameterName = Name();
    GraphFixture unnamed(env);
    GroundToAo(unnamed, AddParameter(unnamed, properties), Property::Roughness);
    MaterialTranslation ordinary(env.allocator);
    REQUIRE(TranslateGrounds(unnamed, ordinary));
    REQUIRE(ordinary.succeeded);
    REQUIRE(ordinary.module.Textures().Size() == 1);
    CHECK(ordinary.module.Textures()[0].source == IrTextureSource::Asset);
}

// 함수 인스턴스의 override가 파라미터의 기본 에셋을 정한다. 종류가 다르면 노드의 오류다.
TEST(MaterialVirtualTexture_FunctionInstanceOverride) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    constexpr VirtualTextureContent Content = VirtualTextureContent::BaseColorNormalRoughness;
    const Guid outputs[] = {GroundFunctionOutput};
    // 함수가 든 에셋은 종류가 맞지 않는다. 덮은 에셋만 맞는다.
    for (bool overridden : {false, true}) {
        FunctionFixture function(env, GroundFunctionId, "Ground");
        auto properties =
            GroundParameter(env, GroundId(VirtualTextureContent::WorldHeight), "Ground");
        properties.materialType = Content;
        const Guid sample = AddParameter(function.graph, properties);
        const Guid output = AddFunctionOutput(function.graph, GroundFunctionOutput);
        function.graph.Connect(sample, "Roughness", output, "A");
        MaterialFunctionParameterOverride replacement;
        replacement.parameterId = GroundParameterId;
        replacement.type = MaterialParameterType::RuntimeVirtualTexture;
        replacement.texture = GroundId(Content);
        if (overridden) {
            function.snapshot.overrides =
                Span<const MaterialFunctionParameterOverride>(&replacement, 1);
        }

        MemorySources sources(env.allocator);
        REQUIRE(function.graph.ready);
        REQUIRE(sources.AddFunction(function.snapshot));
        GraphFixture main(env);
        const Guid call = AddCall(main, GroundFunctionId, {}, outputs);
        main.Connect(call, PinKey(env, GroundFunctionOutput), OutputNodeId, "AmbientOcclusion");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateGrounds(main, out, Traits(), GroundTarget(), &sources));
        CHECK(out.succeeded == overridden);
        if (!overridden) {
            CHECK(HasError(out, MaterialDiagnosticCode::InvalidProperty));
            continue;
        }

        REQUIRE(out.module.Textures().Size() == 1);
        CHECK(out.module.Textures()[0].source == IrTextureSource::Parameter);
        CHECK(out.module.Textures()[0].defaultAsset == GroundId(Content));
    }
}

// 생성 원문: slot의 선언, include 한 번, 네 연산의 호출이다. 읽지 않으면 include하지 않는다.
TEST(MaterialVirtualTexture_GeneratedSource) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    auto properties =
        GroundSample(VirtualTextureContent::BaseColorNormalSpecularMaskYCoCg, MipMode::MipLevel);
    properties.textureAddressMode = AddressMode::Wrap;
    properties.enableFeedback = false;
    GroundToAo(fixture, AddSample(fixture, properties), Property::Normal);
    MaterialTranslation out(env.allocator);
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(GenerateGrounds(fixture, out, source));
    const StringView text = source.text.View();
    CHECK(CountParts(text, "#define MATERIAL_USES_VIRTUAL_TEXTURE 1\n#include "
                           "\"/Engine/Private/VirtualTexture/VirtualTextureMaterial.rsh\"\n") == 1);
    CHECK(HasPart(text, "\nTexture2D<uint> MaterialTexture0;\n"
                        "Texture2D<float4> MaterialTexture0Layer0;\n"
                        "Texture2D<float4> MaterialTexture0Layer1;\n"
                        "Texture2D<float4> MaterialTexture0Layer2;\n"
                        "cbuffer MaterialTexture0Uniforms {\n"
                        "    float4 MaterialTexture0Constants[7];\n"
                        "};\n"));
    CHECK(HasPart(text, "MaterialVirtualTextureUv("));
    CHECK(HasPart(text, ", MaterialTexture0Constants[3], MaterialTexture0Constants[4], "
                        "MaterialTexture0Constants[5], MaterialTexture0Constants[6])"));
    CHECK(HasPart(text, "LoadMaterialVirtualTexture(MaterialTexture0, "
                        "MaterialTexture0Constants[0], MaterialTexture0Constants[1], "
                        "MaterialTexture0Constants[2], "));
    // Wrap, level, 피드백 없음이다.
    CHECK(HasPart(text, ", 1u, true, false)"));
    CHECK(HasPart(text, "SampleMaterialVirtualTexture(MaterialTexture0Layer1, "));
    CHECK(HasPart(text, "SampleMaterialVirtualTexture(MaterialTexture0Layer2, "));
    CHECK(!HasPart(text, "SampleMaterialVirtualTexture(MaterialTexture0Layer0, "));
    CHECK(HasPart(text, "MaterialVirtualTextureNormal(5u, "));
    CHECK(!HasPart(text, "SamplerState MaterialTexture0Sampler;"));

    // 높이는 볼륨의 범위로 푼다. layer가 하나인 종류는 하나만 선언한다.
    GraphFixture heights(env);
    GroundToAo(heights, AddSample(heights, GroundSample(VirtualTextureContent::WorldHeight)),
               Property::WorldHeight);
    MaterialTranslation height(env.allocator);
    MaterialGeneratedSource heightSource(env.allocator);
    REQUIRE(GenerateGrounds(heights, height, heightSource));
    CHECK(HasPart(heightSource.text.View(), "MaterialVirtualTextureWorldHeight(6u, "));
    CHECK(HasPart(heightSource.text.View(),
                  ", float2(MaterialTexture0Constants[3].w, MaterialTexture0Constants[4].w))"));
    CHECK(!HasPart(heightSource.text.View(), "MaterialTexture0Layer1"));

    GraphFixture plain(env);
    plain.Connect(AddVarying(plain, 0.5f), "Result", OutputNodeId, "AmbientOcclusion");
    MaterialTranslation other(env.allocator);
    MaterialGeneratedSource none(env.allocator);
    REQUIRE(GenerateGrounds(plain, other, none));
    CHECK(!HasPart(none.text.View(), "MATERIAL_USES_VIRTUAL_TEXTURE"));
    CHECK(!HasPart(none.text.View(), "VirtualTextureMaterial.rsh"));
}

// adaptive의 읽기: UV가 두 float로 나뉘고, 좌표를 이으면 낮은 쪽이 0이고, 화면 미분은 두 쪽을 더한
// 것이다. 원문은 adaptive의 함수만 부른다.
TEST(MaterialVirtualTexture_AdaptiveReads) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    // view의 mip bias가 없는 모바일에서 모양을 본다.
    MaterialTranslationTarget target = GroundTarget();
    target.isMobile = true;
    for (bool hasCoordinates : {false, true}) {
        for (MipMode mode : {MipMode::None, MipMode::MipLevel, MipMode::DerivativeWorld}) {
            GraphFixture fixture(env);
            auto properties = GroundSample(VirtualTextureContent::BaseColor, mode);
            properties.virtualTexture.assetId = AssetId{AdaptiveId};
            properties.adaptive = true;
            const Guid node = AddSample(fixture, properties);
            if (hasCoordinates) {
                fixture.Connect(fixture.Add("Material.Constant2"), "Result", node, "Coordinates");
            }

            if (mode == MipMode::DerivativeWorld) {
                fixture.Connect(AddFloat3(fixture, 0.1f), "Result", node, "DDX");
                fixture.Connect(AddFloat3(fixture, 0.2f), "Result", node, "DDY");
            }

            GroundToAo(fixture, node, Property::BaseColor);
            MaterialTranslation out(env.allocator);
            REQUIRE(TranslateGrounds(fixture, out, Traits(), target));
            REQUIRE(out.succeeded);
            const IrValue* load = FindOp(out, IrOp::VirtualTextureLoad);
            REQUIRE(load != nullptr);
            const IrValue& uv = ValueOf(out, load->operands[1]);
            CHECK(uv.type == IrFloat(4));
            CHECK((uv.op == IrOp::VirtualTextureUv) == !hasCoordinates);
            if (hasCoordinates) {
                CHECK(FloatOf(uv, 2) == 0.0f && FloatOf(uv, 3) == 0.0f);
            }

            const IrValue& gradients = ValueOf(out, load->operands[2]);
            CHECK(gradients.type == IrFloat(4));
            // 좌표를 이어도 자동 mip은 그 좌표의 화면 미분을 쓴다. 상수의 미분도 접지 않는다.
            const bool isScreen = mode == MipMode::None;
            CHECK(CountOps(out, IrOp::Ddx) == (isScreen ? 1u : 0u));
            CHECK(CountOps(out, IrOp::Ddy) == (isScreen ? 1u : 0u));
            if (isScreen) {
                // 앞의 둘이 (ddx 높은 쪽 + ddx 낮은 쪽)이다.
                REQUIRE(gradients.op == IrOp::Append);
                const IrValue& sum = ValueOf(out, gradients.operands[0]);
                REQUIRE(sum.op == IrOp::Add);
                CHECK(ValueOf(out, sum.operands[0]).op == IrOp::Swizzle);
                CHECK(ValueOf(out, sum.operands[1]).op == IrOp::Swizzle);
                CHECK(sum.operands[0] != sum.operands[1]);
            }
        }
    }

    GraphFixture written(env);
    auto properties = GroundSample(VirtualTextureContent::BaseColor);
    properties.virtualTexture.assetId = AssetId{AdaptiveId};
    properties.adaptive = true;
    GroundToAo(written, AddSample(written, properties), Property::BaseColor);
    MaterialTranslation out(env.allocator);
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(GenerateGrounds(written, out, source));
    const StringView text = source.text.View();
    CHECK(HasPart(text, "MaterialAdaptiveVirtualTextureUv("));
    CHECK(HasPart(text, "LoadMaterialAdaptiveVirtualTexture(MaterialTexture0, "
                        "MaterialTexture0Constants[0], "));
    CHECK(!HasPart(text, "MaterialVirtualTextureUv("));
    CHECK(!HasPart(text, "LoadMaterialVirtualTexture("));
}

// 기울기를 직접 계산하는 판에서 이웃 자리의 읽기는 피드백을 적지 않는다. 요청은 픽셀 자신의
// 자리에서 한 번이다.
TEST(MaterialVirtualTexture_NeighborsWriteNoFeedback) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    constexpr StringView WithFeedback = ", 0u, false, true)";
    constexpr StringView WithoutFeedback = ", 0u, false, false)";
    GraphFixture fixture(env);
    const auto properties = GroundSample(VirtualTextureContent::BaseColorNormalRoughness);
    const Guid warp = AddSample(fixture, properties);
    const Guid pair = fixture.Add("Material.Append");
    fixture.Connect(warp, "Roughness", pair, "A");
    fixture.Connect(warp, "Roughness", pair, "B");
    const Guid read = AddSample(fixture, properties);
    fixture.Connect(pair, "Result", read, "Coordinates");
    GroundToAo(fixture, read, Property::Roughness);
    MaterialTranslation out(env.allocator);
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(GenerateGrounds(fixture, out, source));
    const StringView text = source.text.View();
    REQUIRE(HasPart(text, "#if MATERIAL_ANALYTIC_DERIVATIVES\n"));
    // 두 판이 읽기 둘씩을 피드백과 함께 부르고, 직접 계산하는 판만 이웃 둘에서 앞의 것을 다시
    // 읽는다.
    CHECK(CountParts(text, WithFeedback) == 4);
    CHECK(CountParts(text, WithoutFeedback) == 2);
}

} // namespace material_virtual_texture_lowering_tests_file
