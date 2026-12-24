#include <Base/InitializerList.h>
#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <MaterialSchema/Nodes/Surface/SurfaceToonProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceToonProperties.h>

#include "MaterialGraphFixture.h"

// Surface Toon 노드의 번역 시험이다(Docs/Design/ToonShading 4절): 입력 기본값과 연결, 패턴 UV,
// profile 값, Weight·Select 허용과 나머지 연산의 거부, 저장 예산, 생성 원문을 본다.
using namespace rocks;
using namespace rocks::material;
namespace material_surface_toon_tests_file {

using namespace material_graph_fixture;

namespace {

constexpr uint32 ToonModelBit = 1u << static_cast<uint32>(rocks::ShadingModel::Toon);
constexpr Guid ToonProfileId{0x544f4f4eull, 7};

Guid AddToon(GraphFixture& fixture, Guid profile = {}) noexcept {
    SurfaceToonProperties properties;
    properties.toonProfile.assetId = AssetId{profile};
    return fixture.Add("Material.SurfaceToon", fixture.env.Save(properties));
}

// 결과 slot이 상수면 첫 성분, 아니면 -1이다.
float ToonConstant(const MaterialTranslation& out, StringView slot) noexcept {
    const IrResult* result = FindResult(out, slot);
    if (result == nullptr || ValueOf(out, result->value).op != IrOp::Constant) {
        return -1.0f;
    }

    return FloatOf(ValueOf(out, result->value), 0);
}

bool ToonNear(float value, float expected) noexcept {
    const float difference = value - expected;
    return difference < 1e-5f && difference > -1e-5f;
}

// SubsurfaceProfile 칸이 profile의 IR ToonProfile 값(Float 스칼라, Uniform)인가.
bool IsToonProfileResult(const MaterialTranslation& out, Guid profile) noexcept {
    const IrResult* result = FindResult(out, "SubsurfaceProfile");
    if (result == nullptr) {
        return false;
    }

    const IrValue& value = ValueOf(out, result->value);
    return value.op == IrOp::ToonProfile && value.type == IrFloat(1) &&
           value.frequency == IrFrequency::Uniform && value.immediate[0] == profile.high &&
           value.immediate[1] == profile.low;
}

bool ToonText(StringView text, StringView part) noexcept {
    for (usize at = 0; at + part.ByteCount() <= text.ByteCount(); ++at) {
        if (StringView(text.Data() + at, part.ByteCount()) == part) {
            return true;
        }
    }

    return false;
}

bool UsesOp(const MaterialTranslation& out, IrOp op) noexcept {
    for (const IrValue& value : out.module.Values()) {
        if (value.op == op) {
            return true;
        }
    }

    return false;
}

} // namespace

// 아무것도 잇지 않으면 UE 기본값(MES:2474–2606)이다. 패턴은 UV0 × 10의 소수 부분이고 profile은
// 기본(null)이다.
TEST(MaterialSurfaceToon_Defaults) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    fixture.Connect(AddToon(fixture), "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out));
    REQUIRE(out.succeeded);
    CHECK(out.shadingModels == ToonModelBit);
    CHECK(ToonNear(ToonConstant(out, "BaseColor"), 0.18f));
    CHECK(ToonNear(ToonConstant(out, "Metallic"), 0.0f));
    CHECK(ToonNear(ToonConstant(out, "Specular"), 0.5f));
    CHECK(ToonNear(ToonConstant(out, "Roughness"), 0.5f));
    CHECK(IsToonProfileResult(out, Guid{}));
    // 패턴 UV는 상수가 아니고 frac을 거친다.
    CHECK(FindResult(out, "CustomData0") != nullptr);
    CHECK(FindResult(out, "CustomData1") != nullptr);
    CHECK(ToonConstant(out, "CustomData0") == -1.0f);
    CHECK(UsesOp(out, IrOp::Frac));
    CHECK(!UsesOp(out, IrOp::SubsurfaceProfile));
}

// 이은 값은 그 칸으로 가고, 이은 패턴 UV에는 × 10이 없다(소수 부분만 남는다).
TEST(MaterialSurfaceToon_ConnectedInputs) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid toon = AddToon(fixture, ToonProfileId);
    const struct {
        StringView pin;
        StringView slot;
        float value;
        float expected;
    } inputs[] = {
        {"BaseColor", "BaseColor", 0.6f, 0.6f},    {"Metallic", "Metallic", 0.25f, 0.25f},
        {"Specular", "Specular", 0.75f, 0.75f},    {"Roughness", "Roughness", 0.3f, 0.3f},
        {"EmissiveColor", "Emissive", 2.0f, 2.0f}, {"PatternUVs", "CustomData0", 3.25f, 0.25f},
    };
    for (const auto& input : inputs) {
        fixture.Connect(AddConstant(fixture, input.value), "Result", toon, input.pin);
    }

    fixture.Connect(toon, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out));
    REQUIRE(out.succeeded);
    CHECK(out.shadingModels == ToonModelBit);
    for (const auto& input : inputs) {
        CHECK(ToonNear(ToonConstant(out, input.slot), input.expected));
    }

    CHECK(ToonNear(ToonConstant(out, "CustomData1"), 0.25f));
    CHECK(IsToonProfileResult(out, ToonProfileId));
}

// Weight는 Unlit처럼 emissive와 coverage에 곱하고 모델은 Toon 그대로다.
TEST(MaterialSurfaceToon_Weight) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid toon = AddToon(fixture, ToonProfileId);
    fixture.Connect(AddConstant(fixture, 0.8f), "Result", toon, "EmissiveColor");
    const Guid weight = fixture.Add("Material.SurfaceWeight");
    fixture.Connect(toon, "Result", weight, "A");
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", weight, "Weight");
    fixture.Connect(weight, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out));
    REQUIRE(out.succeeded);
    CHECK(out.shadingModels == ToonModelBit);
    CHECK(ToonNear(ToonConstant(out, "Emissive"), 0.4f));
    CHECK(ToonNear(ToonConstant(out, "BaseColor"), 0.18f));
    CHECK(IsToonProfileResult(out, ToonProfileId));
}

// 값으로 고르는 Select는 Toon과 slab의 칸을 화소마다 고른다.
TEST(MaterialSurfaceToon_Select) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid select = fixture.Add("Material.SurfaceSelect");
    fixture.Connect(AddToon(fixture, ToonProfileId), "Result", select, "A");
    fixture.Connect(fixture.Add("Material.SurfaceSlab"), "Result", select, "B");
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", select, "SelectValue");
    fixture.Connect(select, "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out));
    REQUIRE(out.succeeded);
    CHECK(out.shadingModels ==
          (ToonModelBit | (1u << static_cast<uint32>(rocks::ShadingModel::DefaultLit))));
    const IrResult* model = FindResult(out, "ShadingModel");
    REQUIRE(model != nullptr);
    CHECK(ValueOf(out, model->value).op == IrOp::Select);
    CHECK(UsesOp(out, IrOp::ToonProfile));
}

// Horizontal·Vertical·Add에는 넣을 수 없다(UE 허용 표).
TEST(MaterialSurfaceToon_RejectedOperators) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const struct {
        StringView node;
        StringView first;
        StringView second;
    } operators[] = {
        {"Material.SurfaceHorizontalMix", "Background", "Foreground"},
        {"Material.SurfaceVerticalLayer", "Top", "Base"},
        {"Material.SurfaceAdd", "A", "B"},
    };
    for (const auto& item : operators) {
        GraphFixture fixture(env);
        const Guid join = fixture.Add(item.node);
        fixture.Connect(AddToon(fixture), "Result", join, item.first);
        fixture.Connect(fixture.Add("Material.SurfaceSlab"), "Result", join, item.second);
        fixture.Connect(join, "Result", OutputNodeId, "Surface");
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, Traits(), out));
        CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::UnsupportedCapability, join));
    }
}

// 저장은 Hair처럼 전용 부호화 셋(머리 포함 12 byte)이고 closure를 내보내지 않는다(ToonShading
// 6.4절, TOD6). 이방성을 이으면 기능 비트가 더해진다.
TEST(MaterialSurfaceToon_Budget) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    MaterialTranslationTarget target;
    target.surfaceStorage = MaterialSurfaceStorage::Adaptive;
    target.surfaceBytesPerPixel = 80;
    target.surfaceClosuresPerPixel = 4;
    for (const bool anisotropic : {false, true}) {
        GraphFixture fixture(env);
        const Guid toon = AddToon(fixture);
        if (anisotropic) {
            fixture.Connect(AddConstant(fixture, 0.5f), "Result", toon, "Anisotropy");
        }

        fixture.Connect(toon, "Result", OutputNodeId, "Surface");
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, Traits(), out, target));
        REQUIRE(out.succeeded);
        CHECK(out.surfaceLayout.uintPerPixel == 3);
        const uint32 expected =
            SurfaceFeatureBit(SurfaceFeature::Toon) |
            (anisotropic ? static_cast<uint32>(SurfaceFeatureBit(SurfaceFeature::Anisotropy)) : 0u);
        CHECK(out.surfaceLayout.features == expected);
        CHECK(out.surfaceLayout.layeredShadingModels == 0);
        CHECK(out.module.LayeredSurface().closureCount == 0);
    }
}

// 생성 원문은 profile 칸과 패턴 칸을 SurfaceAttributes에 쓴다.
TEST(MaterialSurfaceToon_GeneratedSource) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    fixture.Connect(AddToon(fixture, ToonProfileId), "Result", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out));
    REQUIRE(out.succeeded);
    REQUIRE(
        WriteMaterialSource(env.allocator, out.module, Traits(), TestAssetId, MainGraphId, source));
    REQUIRE(source.succeeded);
    const StringView text = source.text.View();
    CHECK(ToonText(text, "s.subsurfaceProfile = "));
    CHECK(ToonText(text, "s.customData0 = "));
    CHECK(ToonText(text, "s.customData1 = "));
    CHECK(ToonText(text, "#define MATERIAL_SHADING_MODELS 8192u\n"));
}

} // namespace material_surface_toon_tests_file
