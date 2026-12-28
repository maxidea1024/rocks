#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialSchema/Nodes/Surface/SurfaceSlabProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceSlabProperties.h>
#include <RenderData/MaterialEnums.h>

#include "MaterialGraphFixture.h"

// 표면을 closure 여럿으로 내보내기의 시험이다(Docs/Design/LayeredSurface 8.9절): 언제 내는가,
// closure와 연산의 순서, 예산으로 접힌 트리, 공유 기저, 기능 끄기, 생성 원문.
using namespace rocks;
using namespace rocks::material;
namespace material_layered_surface_tests_file {

using namespace material_graph_fixture;

namespace {

// 문맥 값 표에서 name의 번호다(없으면 표 크기).
uint64 ContextIndex(StringView name) noexcept {
    const Span<const MaterialContextValue> table = MaterialContextValues();
    for (usize index = 0; index < table.Size(); ++index) {
        if (table[index].name == name) {
            return index;
        }
    }

    return table.Size();
}

// UE 최대 예산이다.
constexpr uint32 LargeBytes = 256;
constexpr uint32 LargeClosures = 8;

MaterialTranslationTarget LayeredTarget(uint32 bytes = LargeBytes,
                                        uint32 closures = LargeClosures) noexcept {
    MaterialTranslationTarget target;
    target.surfaceStorage = MaterialSurfaceStorage::Adaptive;
    target.surfaceBytesPerPixel = bytes;
    target.surfaceClosuresPerPixel = closures;
    return target;
}

constexpr Guid SpecularProfileAsset{0x53504543ull, 9};

// 거칠기가 roughness이고 specular profile이 profile(null이면 없음)인 slab이다.
Guid AddSlab(GraphFixture& fixture, float roughness, Guid profile = Guid{}) noexcept {
    SurfaceSlabProperties properties;
    properties.specularProfile.assetId = AssetId{profile};
    const Guid slab = fixture.Add("Material.SurfaceSlab", fixture.env.Save(properties));
    fixture.Connect(AddConstant(fixture, roughness), "Result", slab, "Roughness");
    return slab;
}

Guid Mix(GraphFixture& fixture, Guid background, Guid foreground, float mix) noexcept {
    const Guid node = fixture.Add("Material.SurfaceHorizontalMix");
    fixture.Connect(background, "Result", node, "Background");
    fixture.Connect(foreground, "Result", node, "Foreground");
    fixture.Connect(AddConstant(fixture, mix), "Result", node, "Mix");
    return node;
}

Guid Layer(GraphFixture& fixture, Guid top, Guid base) noexcept {
    const Guid node = fixture.Add("Material.SurfaceVerticalLayer");
    fixture.Connect(top, "Result", node, "Top");
    fixture.Connect(base, "Result", node, "Base");
    return node;
}

void ConnectSurface(GraphFixture& fixture, Guid node) noexcept {
    fixture.Connect(node, "Result", OutputNodeId, "Surface");
}

bool IsRoughness(const MaterialTranslation& out, StringView slot, float expected) noexcept {
    return IsFloatResult(out, slot, Span<const float>(&expected, 1));
}

bool IsFalse(const MaterialTranslation& out, StringView slot) noexcept {
    const IrResult* result = FindResult(out, slot);
    return result != nullptr && ValueOf(out, result->value).op == IrOp::Constant &&
           ValueOf(out, result->value).immediate[0] == 0;
}

// 원문에 text가 있는가다.
bool Contains(StringView source, StringView text) noexcept {
    for (usize at = 0; at + text.ByteCount() <= source.ByteCount(); ++at) {
        if (StringView(source.Data() + at, text.ByteCount()) == text) {
            return true;
        }
    }

    return false;
}

// 문맥 값 name을 읽는 값이 있는가다.
bool ReadsContext(const MaterialTranslation& out, StringView name) noexcept {
    for (const IrValue& value : out.module.Values()) {
        if (value.op == IrOp::Extern && value.immediate[0] == ContextIndex(name)) {
            return true;
        }
    }

    return false;
}

} // namespace

// slab만 있는 표면만 낸다. 불투명은 Adaptive 저장일 때, 반투명은 저장과 상관없이 낸다(10.1절).
TEST(MaterialLayeredSurface_ExportedSlabs) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const struct {
        StringView node;
        BlendMode blend;
        bool adaptive;
        bool exported;
        bool thinSurface = false;
    } cases[] = {
        {"Material.SurfaceSlab", BlendMode::Opaque, true, true},
        {"Material.SurfaceSlab", BlendMode::Masked, true, true},
        {"Material.SurfaceSimpleClearCoat", BlendMode::Opaque, true, true},
        {"Material.SurfaceSlab", BlendMode::Opaque, false, false},
        {"Material.SurfaceSlab", BlendMode::Translucent, true, true},
        {"Material.SurfaceSlab", BlendMode::Translucent, false, true},
        {"Material.SurfaceSlab", BlendMode::TranslucentColoredTransmittance, false, true},
        {"Material.SurfaceSlab", BlendMode::Additive, false, true},
        {"Material.SurfaceSlab", BlendMode::Modulate, false, true},
        {"Material.SurfaceSlab", BlendMode::AlphaComposite, false, true},
        {"Material.SurfaceSlab", BlendMode::Translucent, true, false, true},
        {"Material.SurfaceHair", BlendMode::Opaque, true, false},
        {"Material.SurfaceUnlit", BlendMode::Opaque, true, false},
        {"Material.SurfaceUnlit", BlendMode::Translucent, true, false},
        {"Material.SurfaceFromShadingModel", BlendMode::Opaque, true, false},
        {"Material.SurfaceFromShadingModel", BlendMode::Translucent, true, false},
    };
    for (const auto& item : cases) {
        GraphFixture fixture(env);
        ConnectSurface(fixture, fixture.Add(item.node));
        MaterialTranslation out(env.allocator);
        MaterialTraitsDesc traits = Traits(item.blend);
        traits.thinSurface = item.thinSurface;
        REQUIRE(Translate(fixture, traits, out,
                          item.adaptive ? LayeredTarget() : MaterialTranslationTarget{}));
        REQUIRE(out.succeeded);
        const IrLayeredSurface& layered = out.module.LayeredSurface();
        CHECK((layered.closureCount != 0) == item.exported);
        CHECK((out.surfaceLayout.layeredShadingModels != 0) == item.exported);
        CHECK((FindResult(out, "items[0].roughness") != nullptr) == item.exported);
        if (item.exported) {
            // closure 하나다. 불투명은 무게가 늘 1이라 복합 배치가 필요 없고, 반투명은 coverage를
            // 쓴다.
            const bool translucent =
                item.blend != BlendMode::Opaque && item.blend != BlendMode::Masked;
            CHECK(layered.closureCount == 1);
            CHECK(layered.complex == translucent);
            CHECK(out.composesTransmittance == translucent);
            CHECK(layered.shadingModels == out.surfaceLayout.layeredShadingModels);
            CHECK(layered.operatorCount == 0);
            CHECK(layered.basisCount == 1);
            CHECK(layered.topClosures == 1);
            CHECK(layered.bottomClosures == 1);
            CHECK(layered.words == out.surfaceLayout.uintPerPixel);
        }
    }
}

// 가로로 섞은 (위 0, 아래 1)과 2다. 연산은 자식이 먼저 나온다.
TEST(MaterialLayeredSurface_ClosuresAndOperators) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid layers = Layer(fixture, AddSlab(fixture, 0.125f), AddSlab(fixture, 0.25f));
    ConnectSurface(fixture, Mix(fixture, layers, AddSlab(fixture, 0.5f), 0.75f));
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out, LayeredTarget()));
    REQUIRE(out.succeeded);
    const IrLayeredSurface& layered = out.module.LayeredSurface();
    CHECK(layered.closureCount == 3);
    CHECK(layered.closureCount == out.surfaceLayout.closureCount);
    CHECK(layered.words == out.surfaceLayout.uintPerPixel);
    CHECK(layered.complex);
    CHECK(layered.topClosures == 0b101);
    CHECK(layered.bottomClosures == 0b110);
    // 셋 다 정점 법선이라 기저 하나를 나눠 쓴다.
    CHECK(layered.basisCount == 1);
    CHECK(layered.basisTangents == 0);
    CHECK(IsRoughness(out, "items[0].roughness", 0.125f));
    CHECK(IsRoughness(out, "items[1].roughness", 0.25f));
    CHECK(IsRoughness(out, "items[2].roughness", 0.5f));
    REQUIRE(layered.operatorCount == 2);
    CHECK(layered.operators[0].op == IrLayeredOp::VerticalLayer);
    CHECK(layered.operators[0].left == 0);
    CHECK(layered.operators[0].right == 1);
    CHECK(layered.operators[0].leftClosures == 0b01);
    CHECK(layered.operators[0].rightClosures == 0b10);
    CHECK(layered.operators[1].op == IrLayeredOp::HorizontalMix);
    CHECK(layered.operators[1].left == IrLayeredFirstOperator);
    CHECK(layered.operators[1].right == 2);
    CHECK(layered.operators[1].leftClosures == 0b011);
    CHECK(layered.operators[1].rightClosures == 0b100);
    // 세로 층에는 연산 값이 없다.
    CHECK(FindResult(out, "operands[0]") == nullptr);
    CHECK(IsRoughness(out, "operands[1]", 0.75f));
    CHECK((out.surfaceLayout.layeredShadingModels &
           (1u << static_cast<uint32>(rocks::ShadingModel::DefaultLit))) != 0);
}

// MFP로 산란하는 slab은 맨 아래이고 표면이 불투명할 때만 화면 공간 산란을 켠다.
TEST(MaterialLayeredSurface_DiffusionScattersOnScreen) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const struct {
        BlendMode blend;
        bool meanFreePath;
        bool below;
        bool scatters;
    } cases[] = {
        {BlendMode::Opaque, true, false, true},       {BlendMode::Masked, true, false, true},
        {BlendMode::Translucent, true, false, false}, {BlendMode::Opaque, false, false, false},
        {BlendMode::Opaque, true, true, false},
    };
    for (const auto& item : cases) {
        GraphFixture fixture(env);
        Guid slab = AddSlab(fixture, 0.5f);
        if (item.meanFreePath) {
            fixture.Connect(AddConstant(fixture, 1.0f), "Result", slab, "SSSMFP");
        }

        // 다른 slab 위에 얹은 slab의 MFP는 얇은 부피다.
        if (item.below) {
            slab = Layer(fixture, slab, AddSlab(fixture, 0.25f));
        }

        ConnectSurface(fixture, slab);
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, Traits(item.blend), out, LayeredTarget()));
        REQUIRE(out.succeeded);
        const uint32 profile = 1u << static_cast<uint32>(rocks::ShadingModel::SubsurfaceProfile);
        CHECK(((out.surfaceLayout.layeredShadingModels & profile) != 0) == item.scatters);
    }
}

// subsurface profile만 있고 MFP를 잇지 않은 slab도 맨 아래이고 불투명하면 Profile로 산란한다. 섞은
// slab과 예산으로 접은 slab도 그렇다. 위에 얹거나 반투명이면 화면 공간 산란을 쓰지 않는다.
TEST(MaterialLayeredSurface_ProfileScattersOnScreen) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    // UE SSS_TYPE_PROFILE이다(LayeredSurfaceLayout.h LayeredScatterProfile).
    constexpr uint64 ScatterProfile = 4;
    enum class Placement : uint8 {
        Alone,
        Mixed,
        Above
    };
    const struct {
        BlendMode blend;
        Placement placement;
        uint32 closures;
        bool scatters;
    } cases[] = {
        {BlendMode::Opaque, Placement::Alone, LargeClosures, true},
        {BlendMode::Masked, Placement::Alone, LargeClosures, true},
        {BlendMode::Translucent, Placement::Alone, LargeClosures, false},
        {BlendMode::Opaque, Placement::Mixed, LargeClosures, true},
        {BlendMode::Opaque, Placement::Mixed, 1, true},
        {BlendMode::Opaque, Placement::Above, LargeClosures, false},
    };
    for (const auto& item : cases) {
        GraphFixture fixture(env);
        SurfaceSlabProperties properties;
        properties.subsurfaceProfile.assetId = AssetId{Guid{0x50524f46ull, 2}};
        Guid slab = fixture.Add("Material.SurfaceSlab", env.Save(properties));
        if (item.placement == Placement::Mixed) {
            slab = Mix(fixture, slab, AddSlab(fixture, 0.25f), 0.25f);
        } else if (item.placement == Placement::Above) {
            slab = Layer(fixture, slab, AddSlab(fixture, 0.25f));
        }

        ConnectSurface(fixture, slab);
        MaterialTranslation out(env.allocator);
        REQUIRE(
            Translate(fixture, Traits(item.blend), out, LayeredTarget(LargeBytes, item.closures)));
        REQUIRE(out.succeeded);
        const uint32 model = 1u << static_cast<uint32>(rocks::ShadingModel::SubsurfaceProfile);
        CHECK(((out.surfaceLayout.layeredShadingModels & model) != 0) == item.scatters);
        const uint16 features = static_cast<uint16>(
            SurfaceFeatureBit(SurfaceFeature::Sss) |
            SurfaceFeatureBit(SurfaceFeature::SecondRoughnessOrSimpleClearCoat));
        CHECK((out.surfaceLayout.features & features) == features);
        const IrResult* scatter = FindResult(out, "items[0].scatter");
        REQUIRE(scatter != nullptr);
        const IrValue& kind = ValueOf(out, scatter->value);
        CHECK((kind.op == IrOp::Constant && kind.immediate[0] == ScatterProfile) == item.scatters);
        const IrResult* id = FindResult(out, "items[0].scatterProfile");
        REQUIRE(id != nullptr);
        CHECK((ValueOf(out, id->value).op == IrOp::SubsurfaceProfile) == item.scatters);
    }
}

// closure 예산 2면 가장 깊은 세로 층이 하나로 접히고, 1이면 전체가 하나로 접힌다.
TEST(MaterialLayeredSurface_BudgetFoldsDeepest) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const struct {
        uint32 budget;
        uint32 closures;
        uint32 operators;
    } cases[] = {{2, 2, 1}, {1, 1, 0}};
    for (const auto& item : cases) {
        GraphFixture fixture(env);
        const Guid layers = Layer(fixture, AddSlab(fixture, 0.125f), AddSlab(fixture, 0.25f));
        ConnectSurface(fixture, Mix(fixture, layers, AddSlab(fixture, 0.5f), 0.75f));
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, Traits(), out, LayeredTarget(LargeBytes, item.budget)));
        REQUIRE(out.succeeded);
        const IrLayeredSurface& layered = out.module.LayeredSurface();
        CHECK(layered.closureCount == item.closures);
        CHECK(layered.operatorCount == item.operators);
        CHECK(out.surfaceLayout.simplified);
        if (item.closures == 2) {
            CHECK(layered.operators[0].op == IrLayeredOp::HorizontalMix);
            CHECK(layered.operators[0].left == 0);
            CHECK(layered.operators[0].right == 1);
            CHECK(IsRoughness(out, "items[1].roughness", 0.5f));
        }
    }
}

// Weight는 자식 하나에 무게를 준다. 무게가 1이 아닐 수 있어 closure 하나여도 복합이다.
TEST(MaterialLayeredSurface_WeightNeedsComplex) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid weight = fixture.Add("Material.SurfaceWeight");
    fixture.Connect(AddSlab(fixture, 0.25f), "Result", weight, "A");
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", weight, "Weight");
    ConnectSurface(fixture, weight);
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out, LayeredTarget()));
    REQUIRE(out.succeeded);
    const IrLayeredSurface& layered = out.module.LayeredSurface();
    CHECK(layered.closureCount == 1);
    CHECK(layered.complex);
    REQUIRE(layered.operatorCount == 1);
    CHECK(layered.operators[0].op == IrLayeredOp::Weight);
    CHECK(layered.operators[0].left == 0);
    CHECK(layered.operators[0].leftClosures == 1);
    CHECK(IsRoughness(out, "operands[0]", 0.5f));
}

// 법선 값이 다르면 기저도 다르다. 넷까지 되고 다섯이면 오류다.
TEST(MaterialLayeredSurface_SharedBases) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    for (uint32 normals = 1; normals <= 5; ++normals) {
        GraphFixture fixture(env);
        Guid root{};
        for (uint32 index = 0; index < normals; ++index) {
            const Guid slab = AddSlab(fixture, 0.5f);
            fixture.Connect(AddVarying(fixture, 0.25f + static_cast<float>(index)), "Result", slab,
                            "Normal");
            root = index == 0 ? slab : Mix(fixture, root, slab, 0.5f);
        }

        ConnectSurface(fixture, root);
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, Traits(), out, LayeredTarget()));
        CHECK(out.succeeded == (normals <= 4));
        if (normals <= 4) {
            CHECK(out.module.LayeredSurface().basisCount == normals);
            CHECK(out.module.LayeredSurface().basisOf[normals - 1] == normals - 1);
        } else {
            CHECK(HasError(out, MaterialDiagnosticCode::BudgetExceeded));
        }
    }
}

// 이방성 closure는 접선까지 갖는다. 같은 법선의 등방 closure는 그 기저를 나눠 쓴다.
TEST(MaterialLayeredSurface_AnisotropicBasis) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid brushed = AddSlab(fixture, 0.25f);
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", brushed, "Anisotropy");
    ConnectSurface(fixture, Mix(fixture, AddSlab(fixture, 0.5f), brushed, 0.5f));
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out, LayeredTarget()));
    REQUIRE(out.succeeded);
    const IrLayeredSurface& layered = out.module.LayeredSurface();
    CHECK(layered.basisCount == 1);
    CHECK(layered.basisTangents == 1);
    CHECK(FindResult(out, "tangents[0]") != nullptr);
}

// 하나로 접어도 넘으면 기능을 끈다. 꺼진 기능의 표지는 거짓이라 셰이더가 센 단어 수를 넘지 않는다.
TEST(MaterialLayeredSurface_DisabledFeatures) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const struct {
        uint32 bytes;
        bool kept;
    } cases[] = {{LargeBytes, true}, {20, false}};
    for (const auto& item : cases) {
        GraphFixture fixture(env);
        const Guid slabs[] = {AddSlab(fixture, 0.25f), AddSlab(fixture, 0.5f)};
        const StringView keys[] = {"F90", "FuzzAmount", "SSSMFP"};
        for (Guid slab : slabs) {
            for (StringView key : keys) {
                fixture.Connect(AddConstant(fixture, 0.5f), "Result", slab, key);
            }
        }

        ConnectSurface(fixture, Mix(fixture, slabs[0], slabs[1], 0.5f));
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, Traits(), out, LayeredTarget(item.bytes)));
        REQUIRE(out.succeeded);
        CHECK((out.surfaceLayout.features != 0) == item.kept);
        CHECK(IsFalse(out, "items[0].hasF90") != item.kept);
        CHECK(IsFalse(out, "items[0].hasFuzz") != item.kept);
        CHECK(IsFalse(out, "items[0].scatter") != item.kept);
    }
}

// 글린트는 비율과 UV, 그 화면 미분을 closure에 그대로 넘긴다. 비율이 1인 상수이거나 연결이 없으면
// 값을 내지 않는다.
TEST(MaterialLayeredSurface_Glint) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const struct {
        BlendMode blend;
        float density;
        bool connected;
        bool kept;
    } cases[] = {{BlendMode::Opaque, 0.5f, true, true},
                 {BlendMode::Translucent, 0.5f, true, true},
                 {BlendMode::Opaque, 2.0f, true, false},
                 {BlendMode::Opaque, 0.0f, false, false}};
    for (const auto& item : cases) {
        GraphFixture fixture(env);
        const Guid slab = AddSlab(fixture, 0.25f);
        fixture.Connect(AddConstant(fixture, 0.5f), "Result", slab, "F0");
        if (item.connected) {
            fixture.Connect(AddConstant(fixture, item.density), "Result", slab, "GlintValue");
            fixture.Connect(AddVarying(fixture, 3.0f), "Result", slab, "GlintUV");
        }

        ConnectSurface(fixture, Mix(fixture, AddSlab(fixture, 0.5f), slab, 0.5f));
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, Traits(item.blend), out, LayeredTarget()));
        REQUIRE(out.succeeded);
        CHECK(out.module.LayeredSurface().glintClosures == (item.kept ? 0b10 : 0));
        CHECK(FindResult(out, "items[0].glintDensity") == nullptr);
        const IrResult* density = FindResult(out, "items[1].glintDensity");
        const IrResult* uv = FindResult(out, "items[1].glintUv");
        const IrResult* dx = FindResult(out, "items[1].glintUvDx");
        const IrResult* dy = FindResult(out, "items[1].glintUvDy");
        CHECK((density != nullptr) == item.kept);
        // F0에는 굽지 않는다.
        const float f0[] = {0.5f, 0.5f, 0.5f};
        CHECK(IsFloatResult(out, "items[1].f0", Span<const float>(f0, 3)));
        if (item.kept) {
            REQUIRE(uv != nullptr);
            REQUIRE(dx != nullptr);
            REQUIRE(dy != nullptr);
            CHECK(IsRoughness(out, "items[1].glintDensity", item.density));
            CHECK(ValueOf(out, uv->value).type.components == 2);
            CHECK(ValueOf(out, dx->value).op == IrOp::Ddx);
            CHECK(ValueOf(out, dy->value).op == IrOp::Ddy);
            CHECK(ValueOf(out, dx->value).operands[0] == uv->value);
        }
    }
}

// slab 하나로 접거나 예산이 글린트를 끄면 F0에 굽는다.
TEST(MaterialLayeredSurface_GlintBakes) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const struct {
        uint32 bytes;
        uint32 closures;
        bool mixed;
    } cases[] = {{LargeBytes, 1, true}, {20, LargeClosures, false}};
    for (const auto& item : cases) {
        GraphFixture fixture(env);
        Guid slabs[2];
        for (Guid& slab : slabs) {
            slab = AddSlab(fixture, 0.25f);
            fixture.Connect(AddConstant(fixture, 0.5f), "Result", slab, "F0");
            fixture.Connect(AddConstant(fixture, 0.5f), "Result", slab, "GlintValue");
        }

        ConnectSurface(fixture, item.mixed ? Mix(fixture, slabs[0], slabs[1], 0.5f) : slabs[0]);
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, Traits(), out, LayeredTarget(item.bytes, item.closures)));
        REQUIRE(out.succeeded);
        const IrLayeredSurface& layered = out.module.LayeredSurface();
        CHECK(layered.closureCount == 1);
        CHECK(layered.glintClosures == 0);
        const float f0[] = {0.25f, 0.25f, 0.25f};
        CHECK(IsFloatResult(out, "items[0].f0", Span<const float>(f0, 3)));
    }
}

// specular profile은 행 값을 closure에 그대로 넘기고 F0에 굽지 않는다(LayeredSurface 12.3절).
// profile이 없으면 값을 내지 않는다.
TEST(MaterialLayeredSurface_SpecularProfile) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const BlendMode blends[] = {BlendMode::Opaque, BlendMode::Translucent};
    for (const BlendMode blend : blends) {
        GraphFixture fixture(env);
        const Guid slab = AddSlab(fixture, 0.25f, SpecularProfileAsset);
        fixture.Connect(AddConstant(fixture, 0.5f), "Result", slab, "F0");
        ConnectSurface(fixture, Mix(fixture, AddSlab(fixture, 0.5f), slab, 0.5f));
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, Traits(blend), out, LayeredTarget()));
        REQUIRE(out.succeeded);
        CHECK(out.module.LayeredSurface().specularProfileClosures == 0b10);
        CHECK(FindResult(out, "items[0].specularProfile") == nullptr);
        const IrResult* profile = FindResult(out, "items[1].specularProfile");
        REQUIRE(profile != nullptr);
        const IrValue& value = ValueOf(out, profile->value);
        CHECK(value.op == IrOp::SpecularProfile);
        CHECK((Guid{value.immediate[0], value.immediate[1]} == SpecularProfileAsset));
        const float f0[] = {0.5f, 0.5f, 0.5f};
        CHECK(IsFloatResult(out, "items[1].f0", Span<const float>(f0, 3)));
    }
}

// slab 하나로 접거나 예산이 profile을 끄면 문맥 값 SpecularProfileReflectance로 F0에 굽는다.
TEST(MaterialLayeredSurface_SpecularProfileBakes) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const struct {
        uint32 bytes;
        uint32 closures;
        bool mixed;
    } cases[] = {{LargeBytes, 1, true}, {20, LargeClosures, false}};
    for (const auto& item : cases) {
        GraphFixture fixture(env);
        const Guid slabs[] = {AddSlab(fixture, 0.25f, SpecularProfileAsset),
                              AddSlab(fixture, 0.5f, SpecularProfileAsset)};
        // 단어를 넘기는 다른 기능이다.
        const StringView keys[] = {"F90", "FuzzAmount", "SSSMFP"};
        for (StringView key : keys) {
            fixture.Connect(AddConstant(fixture, 0.5f), "Result", slabs[0], key);
        }

        ConnectSurface(fixture, item.mixed ? Mix(fixture, slabs[0], slabs[1], 0.5f) : slabs[0]);
        MaterialTranslation out(env.allocator);
        REQUIRE(Translate(fixture, Traits(), out, LayeredTarget(item.bytes, item.closures)));
        REQUIRE(out.succeeded);
        const IrLayeredSurface& layered = out.module.LayeredSurface();
        CHECK(layered.closureCount == 1);
        CHECK(layered.specularProfileClosures == 0);
        CHECK(FindResult(out, "items[0].specularProfile") == nullptr);
        CHECK(ReadsContext(out, "SpecularProfileReflectance"));
    }
}

// 내보내기는 다른 진입점 값을 바꾸지 않고 IR hash는 바꾼다. 원문에는 정의와 함수 둘이 있다.
TEST(MaterialLayeredSurface_GeneratedSource) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid layers = Layer(fixture, AddSlab(fixture, 0.125f), AddSlab(fixture, 0.25f));
    ConnectSurface(fixture, Mix(fixture, layers, AddSlab(fixture, 0.5f), 0.75f));
    MaterialTranslation layered(env.allocator);
    MaterialTranslation plain(env.allocator);
    REQUIRE(Translate(fixture, Traits(), layered, LayeredTarget()));
    REQUIRE(Translate(fixture, Traits(), plain));
    REQUIRE(layered.succeeded);
    REQUIRE(plain.succeeded);
    CHECK(!(layered.module.Hash() == plain.module.Hash()));
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(WriteMaterialSource(env.allocator, layered.module, Traits(), TestAssetId, MainGraphId,
                                source));
    REQUIRE(source.succeeded);
    const StringView text = source.text.View();
    const StringView expected[] = {
        "#define MATERIAL_LAYERED_CLOSURES 3\n",
        "#define MATERIAL_LAYERED_COMPLEX 1\n",
        "#define MATERIAL_LAYERED_TOP_MASK 5u\n",
        "#define MATERIAL_LAYERED_BOTTOM_MASK 6u\n",
        "#define MATERIAL_LAYERED_GLINT 0u\n",
        "#define MATERIAL_LAYERED_SPECULAR_PROFILE 0u\n",
        "#define MATERIAL_LAYERED_SHADING_MODELS 2\n",
        "void EvaluateMaterialLayeredClosures(in MaterialInputs c",
        "LayeredNode CombineMaterialLayeredClosures(LayeredMaterialClosures closures,\n",
        "closures.items[2].roughness = ",
        "const LayeredNode node0 = VerticalNode(leaves[0], leaves[1]);\n",
        "PlaceBelow(placements[1], leaves[0], true);\n",
        "const LayeredNode node1 = HorizontalNode(node0, leaves[2], closures.operands[1]);\n",
        "PlaceWeight(placements[1], 1.0 - saturate(closures.operands[1]));\n",
        "PlaceWeight(placements[2], closures.operands[1]);\n",
        "    return node1;\n",
    };
    for (StringView item : expected) {
        CHECK(Contains(text, item));
    }

    MaterialGeneratedSource plainSource(env.allocator);
    REQUIRE(WriteMaterialSource(env.allocator, plain.module, Traits(), TestAssetId, MainGraphId,
                                plainSource));
    CHECK(!Contains(plainSource.text.View(), "MATERIAL_LAYERED_"));
}

} // namespace material_layered_surface_tests_file
