#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialSchema/Nodes/Constants/TimeProperties.generated.h>
#include <MaterialSchema/Nodes/Constants/TimeProperties.h>
#include <MaterialSchema/Nodes/Custom/CustomHlslProperties.generated.h>
#include <MaterialSchema/Nodes/Custom/CustomHlslProperties.h>
#include <MaterialSchema/Nodes/Texture/TextureObjectProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureObjectProperties.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.h>

#include "../Private/Translation/UsesTextureMips.h"
#include "MaterialGraphFixture.h"

// 모든 mip이 상주해야 하는 텍스처를 찾는 시험이다(Docs/Design/TextureStreaming 5.8.1·5.8.4절):
// Custom HLSL이 텍스처를 쓰는 모양, gather, include와 정의, slot의 표시와 편집기 안내.
using namespace rocks;
using namespace rocks::material;
namespace material_whole_resident_tests_file {

using namespace material_graph_fixture;

namespace {

constexpr Guid FirstId{0x57484f4cull, 1};
constexpr Guid SecondId{0x57484f4cull, 2};
constexpr Guid CubeId{0x57484f4cull, 3};

MaterialTextureFacts Facts(Guid asset, IrTextureKind kind) noexcept {
    MaterialTextureFacts facts;
    facts.asset = asset;
    facts.kind = kind;
    return facts;
}

const MaterialTextureFacts Textures[] = {Facts(FirstId, IrTextureKind::Texture2D),
                                         Facts(SecondId, IrTextureKind::Texture2D),
                                         Facts(CubeId, IrTextureKind::TextureCube)};

bool TranslateTextures(GraphFixture& fixture, MaterialTranslation& out) noexcept {
    const MaterialTraitsDesc traits = Traits();
    MaterialTranslationInput input{fixture.document, fixture.env.catalog, fixture.env.names,
                                   traits,           TestAssetId,         {}};
    input.textures = Textures;
    return fixture.ready && TranslateMaterial(fixture.env.allocator, input, out).IsOk();
}

Guid AddTexture(GraphFixture& fixture, Guid asset) noexcept {
    TextureObjectProperties properties;
    properties.texture.assetId = AssetId{asset};
    return fixture.Add("Material.TextureObject", fixture.env.Save(properties));
}

// coordinates가 비면 상수 좌표를 읽는다.
Guid AddGather(GraphFixture& fixture, Guid asset, Guid coordinates = Guid{}) noexcept {
    TextureSampleProperties properties(fixture.env.allocator);
    properties.texture.assetId = AssetId{asset};
    properties.gatherMode = TextureGatherMode::Red;
    const Guid sample = fixture.Add("Material.TextureSample", fixture.env.Save(properties));
    fixture.Connect(coordinates == Guid{} ? AddConstant(fixture, 0.25f) : coordinates, "Result",
                    sample, "Coordinates");
    return sample;
}

struct CustomSpec {
    StringView code;
    // 입력 "T"와 "U"에 잇는 텍스처다. 비면 입력이 없다.
    Guid first = FirstId;
    Guid second;
    StringView define;
    StringView include;
};

Guid AddCustom(GraphFixture& fixture, const CustomSpec& spec) noexcept {
    TranslatorEnv& env = fixture.env;
    CustomHlslProperties properties(env.allocator);
    bool ready = properties.code.TryAssign(spec.code).IsOk() &&
                 properties.description.TryAssign("Custom").IsOk();
    properties.outputType = CustomOutputType::Float1;
    const Guid textures[] = {spec.first, spec.second};
    constexpr StringView Names[] = {"T", "U"};
    for (usize index = 0; index < 2; ++index) {
        if (textures[index] != Guid{}) {
            CustomInput input;
            input.inputName = env.Intern(Names[index]);
            ready = ready && properties.inputs.TryPushBack(input).IsOk();
        }
    }

    if (!spec.define.IsEmpty()) {
        CustomDefine define(env.allocator);
        ready = ready && define.defineName.TryAssign(spec.define).IsOk() &&
                define.defineValue.TryAssign("1").IsOk() &&
                properties.additionalDefines.TryPushBack(Move(define)).IsOk();
    }

    if (!spec.include.IsEmpty()) {
        String path(env.allocator);
        ready = ready && path.TryAssign(spec.include).IsOk() &&
                properties.includeFilePaths.TryPushBack(Move(path)).IsOk();
    }

    const Guid custom = fixture.Add("Material.CustomHlsl", env.Save(properties));
    for (usize index = 0; index < 2; ++index) {
        if (textures[index] != Guid{}) {
            fixture.Connect(AddTexture(fixture, textures[index]), "Result", custom, Names[index]);
        }
    }

    fixture.ready = fixture.ready && ready;
    return custom;
}

bool IsWhole(const MaterialTranslation& out, Guid asset) noexcept {
    bool whole = false;
    for (const IrTexture& texture : out.module.Textures()) {
        whole = whole || (texture.id == asset && texture.wholeResident);
    }

    return whole;
}

// 전체 상주 안내의 수다. node가 있으면 그 노드의 것만 센다.
usize Notices(const MaterialTranslation& out, Guid node = Guid{}) noexcept {
    usize count = 0;
    for (const nodegraph::GraphDiagnostic& diagnostic : out.diagnostics.items) {
        if (diagnostic.code == ToDiagnosticCode(MaterialDiagnosticCode::WholeResidentTexture)) {
            CHECK(diagnostic.severity == nodegraph::GraphDiagnosticSeverity::Info);
            count += node == Guid{} || diagnostic.node == node ? 1 : 0;
        }
    }

    return count;
}

} // namespace

// 장치가 상주한 mip 안에서 고르는 표본 셋만 괜찮다.
TEST(MaterialWholeResident_AllowedUses) {
    using material::detail::UsesTextureMips;
    constexpr StringView Allowed[] = {
        "return T.Sample(TSampler, uv);",
        "return T.SampleBias(TSampler, uv, 1.0);",
        "return T.SampleGrad(TSampler, uv, ddx(uv), ddy(uv));",
        "return T . Sample ( TSampler , uv ) + T.Sample(TSampler, uv * 2.0);",
        "return T.Sample(TSampler, float2(uv.x, uv.y));",
        "return T.Sample(TSampler, uvs[Pick(a, b)]);",
        "return T /* T.Load(p) */ .Sample(TSampler, uv); // T.Load(p)",
        "return T.Sample(TSampler, T.Sample(TSampler, uv).xy);",
        "Print(\"T.Load(p)\"); return 0.0;",
        "Print(\"a\\\"T.Load(p)\"); return 0.0;",
        "return 'T' + '\\'' + T.Sample(TSampler, uv);",
        "return Tint.Load(p) + MyT.Load(p) + T1.Load(p);",
        "return 0.0;",
        ""};
    for (const StringView code : Allowed) {
        CHECK(!UsesTextureMips(code, "T"));
    }
}

TEST(MaterialWholeResident_OtherUses) {
    using material::detail::UsesTextureMips;
    constexpr StringView Whole[] = {
        "return T.SampleLevel(TSampler, uv, 2.0);", "return T.Load(int3(p, 0));", "return T[p];",
        "return T.mips[0][p];", "T.GetDimensions(w, h); return w;",
        "return T.CalculateLevelOfDetail(TSampler, uv);", "return T.Gather(TSampler, uv);",
        "return T.GatherRed(TSampler, uv);", "return T.SampleCmp(TSampler, uv, 0.5);",
        // 인자가 더 있으면 offset이나 가장 작은 mip을 정한다.
        "return T.Sample(TSampler, uv, int2(1, 0));",
        "return T.SampleBias(TSampler, uv, 1.0, int2(1, 0));",
        "return T.SampleGrad(TSampler, uv, dx, dy, int2(1, 0));", "return T.Sample(TSampler);",
        // 다른 함수나 변수로 넘기면 그 뒤를 알 수 없다.
        "return Blur(T, TSampler, uv);", "Texture2D other = T; return other.Sample(TSampler, uv);",
        "#define READ T.Load\nreturn READ(p);",
        // 이름 뒤에 점이 없거나 메서드 뒤에 괄호가 없으면 표본이 아니다.
        "return Pick(T, Sample(TSampler, uv));", "return Pick(T.Sample, TSampler, uv);",
        // 괜찮은 표본의 인자 안에서 잘못 쓴다.
        "return T.Sample(TSampler, T.Load(p).xy);",
        // 주석과 문자 리터럴이 뒤의 쓰임을 가리지 않는다.
        "uv *= 2.0; // scaled\nreturn T.Load(p);", "uv *= 2.0; // scaled\rreturn T.Load(p);",
        "uint a = '\"'; float4 v = T.Load(p); uint b = '\"'; return v;",
        // 하나라도 그러면 전체 상주다.
        "return T.Sample(TSampler, uv) + T.Load(p);", "return T.Sample(TSampler, uv",
        "return T.Sample", "return T.", "return T"};
    for (const StringView code : Whole) {
        CHECK(UsesTextureMips(code, "T"));
    }
}

// 표시는 그렇게 쓴 입력의 텍스처에만 붙고, 안내는 노드와 입력을 가리킨다.
TEST(MaterialWholeResident_CustomInput) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    CustomSpec spec;
    spec.code = "return T.Sample(TSampler, 0.5).r + U.Load(int3(0, 0, 0)).r;";
    spec.second = SecondId;
    const Guid custom = AddCustom(fixture, spec);
    fixture.Connect(custom, "Result", OutputNodeId, "AmbientOcclusion");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateTextures(fixture, out));
    REQUIRE(out.succeeded);
    CHECK(!IsWhole(out, FirstId));
    CHECK(IsWhole(out, SecondId));
    REQUIRE(Notices(out) == 1);
    CHECK(Notices(out, custom) == 1);
    for (const nodegraph::GraphDiagnostic& diagnostic : out.diagnostics.items) {
        if (diagnostic.code == ToDiagnosticCode(MaterialDiagnosticCode::WholeResidentTexture)) {
            CHECK(diagnostic.pin == env.Intern("U"));
        }
    }

    // cube는 스트리밍하지 않으므로 표시도 안내도 없다. 스트리밍하는 텍스처와 함께 써도 같다.
    GraphFixture cube(env);
    CustomSpec sky;
    sky.code = "return T.SampleLevel(TSampler, float3(0, 0, 1), 0.0).r + "
               "U.Sample(USampler, 0.5).r;";
    sky.first = CubeId;
    sky.second = SecondId;
    cube.Connect(AddCustom(cube, sky), "Result", OutputNodeId, "AmbientOcclusion");
    MaterialTranslation still(env.allocator);
    REQUIRE(TranslateTextures(cube, still));
    REQUIRE(still.succeeded);
    CHECK(!IsWhole(still, CubeId) && !IsWhole(still, SecondId));
    CHECK(Notices(still) == 0);
}

// 입력이 많으면 인자가 사슬로 이어진다. 이름과 텍스처의 짝이 어긋나지 않는다.
TEST(MaterialWholeResident_ArgumentChain) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    constexpr StringView Names[] = {"A", "First", "B", "C", "D", "Second", "E"};
    constexpr usize FirstInput = 1;
    constexpr usize SecondInput = 5;
    for (const bool second : {false, true}) {
        GraphFixture fixture(env);
        CustomHlslProperties properties(env.allocator);
        properties.outputType = CustomOutputType::Float1;
        REQUIRE(
            properties.code.TryAssign(second ? "return A + B + C + D + E + Second[uint2(0, 0)].r;"
                                             : "return A + B + C + D + E + First[uint2(0, 0)].r;"));
        for (const StringView name : Names) {
            CustomInput input;
            input.inputName = env.Intern(name);
            REQUIRE(properties.inputs.TryPushBack(input));
        }

        const Guid custom = fixture.Add("Material.CustomHlsl", env.Save(properties));
        for (usize index = 0; index < sizeof(Names) / sizeof(Names[0]); ++index) {
            const Guid source = index == FirstInput ? AddTexture(fixture, FirstId)
                                : index == SecondInput
                                    ? AddTexture(fixture, SecondId)
                                    : AddConstant(fixture, static_cast<float>(index));
            fixture.Connect(source, "Result", custom, Names[index]);
        }

        fixture.Connect(custom, "Result", OutputNodeId, "AmbientOcclusion");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateTextures(fixture, out));
        REQUIRE(out.succeeded);
        CHECK(IsWhole(out, FirstId) == !second);
        CHECK(IsWhole(out, SecondId) == second);
    }
}

// 안내는 노드의 입력마다 하나다. 텍스처 하나를 두 입력에 이으면 둘이고, 한 노드를 정점과 픽셀에서
// 함께 계산해도 늘지 않는다.
TEST(MaterialWholeResident_OneNoticePerInput) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    for (const bool vertex : {false, true}) {
        GraphFixture fixture(env);
        CustomSpec spec;
        spec.code = "return T.Load(int3(0, 0, 0)).r + U.Load(int3(1, 0, 0)).r;";
        spec.second = FirstId;
        const Guid custom = AddCustom(fixture, spec);
        fixture.Connect(custom, "Result", OutputNodeId, "AmbientOcclusion");
        if (vertex) {
            fixture.Connect(custom, "Result", OutputNodeId, "WorldPositionOffset");
        }

        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateTextures(fixture, out));
        REQUIRE(out.succeeded);
        CHECK(IsWhole(out, FirstId));
        CHECK(Notices(out) == 2);
        CHECK(Notices(out, custom) == 2);
    }
}

// 한 노드가 현재와 이전 프레임의 정점에서 따로 번역되어도 안내는 하나다.
TEST(MaterialWholeResident_OneNoticeForBothFrames) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid time = fixture.Add("Material.Time", env.Save(TimeProperties{}));
    const Guid gather = AddGather(fixture, FirstId, time);
    fixture.Connect(gather, "R", OutputNodeId, "WorldPositionOffset");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateTextures(fixture, out));
    REQUIRE(out.succeeded);
    usize samples = 0;
    for (const IrValue& value : out.module.Values()) {
        samples += value.op == IrOp::TextureSample ? 1 : 0;
    }

    CHECK(samples == 2);
    CHECK(IsWhole(out, FirstId));
    CHECK(Notices(out, gather) == 1);
}

// gather는 그 텍스처만, include와 정의는 모든 slot이다.
TEST(MaterialWholeResident_GatherAndMacros) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid gather = AddGather(fixture, FirstId);
    CustomSpec plain;
    plain.code = "return T.Sample(TSampler, 0.5).r;";
    plain.first = SecondId;
    const Guid sum = fixture.Add("Material.Add");
    fixture.Connect(gather, "R", sum, "A");
    fixture.Connect(AddCustom(fixture, plain), "Result", sum, "B");
    fixture.Connect(sum, "Result", OutputNodeId, "AmbientOcclusion");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateTextures(fixture, out));
    REQUIRE(out.succeeded);
    CHECK(IsWhole(out, FirstId));
    CHECK(!IsWhole(out, SecondId));
    CHECK(Notices(out) == 1);
    CHECK(Notices(out, gather) == 1);

    for (const bool include : {false, true}) {
        GraphFixture macro(env);
        CustomSpec spec;
        spec.code = "return T.Sample(TSampler, 0.5).r;";
        spec.second = SecondId;
        if (include) {
            spec.include = "/Engine/Custom/Helpers.rsh";
        } else {
            spec.define = "MY_SCALE";
        }

        const Guid custom = AddCustom(macro, spec);
        macro.Connect(custom, "Result", OutputNodeId, "AmbientOcclusion");
        MaterialTranslation changed(env.allocator);
        REQUIRE(TranslateTextures(macro, changed));
        REQUIRE(changed.succeeded);
        CHECK(IsWhole(changed, FirstId));
        CHECK(IsWhole(changed, SecondId));
        CHECK(Notices(changed) == 1);
        CHECK(Notices(changed, custom) == 1);
    }

    // 텍스처가 없는 머티리얼은 안내하지 않는다.
    GraphFixture bare(env);
    CustomSpec none;
    none.code = "return MY_SCALE;";
    none.first = Guid{};
    none.define = "MY_SCALE";
    bare.Connect(AddCustom(bare, none), "Result", OutputNodeId, "AmbientOcclusion");
    MaterialTranslation silent(env.allocator);
    REQUIRE(TranslateTextures(bare, silent));
    REQUIRE(silent.succeeded);
    CHECK(Notices(silent) == 0);
}

// 한 노드가 두 텍스처를 저마다 그렇게 읽으면 둘 다 표시한다. 모든 slot을 표시할 때도 스트리밍하지
// 않는 종류에는 표시하지 않고, 그런 텍스처가 앞이나 뒤에 섞여 있어도 안내한다.
TEST(MaterialWholeResident_SlotsTogether) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture both(env);
    CustomSpec loads;
    loads.code = "return T.Load(int3(0, 0, 0)).r + U.Load(int3(0, 0, 0)).r;";
    loads.second = SecondId;
    both.Connect(AddCustom(both, loads), "Result", OutputNodeId, "AmbientOcclusion");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateTextures(both, out));
    REQUIRE(out.succeeded);
    CHECK(IsWhole(out, FirstId) && IsWhole(out, SecondId));
    CHECK(Notices(out) == 2);

    for (const bool isCubeFirst : {false, true}) {
        GraphFixture mixed(env);
        CustomSpec every;
        every.code =
            isCubeFirst
                ? "return T.Sample(TSampler, float3(0, 0, 1)).r + U.Sample(USampler, 0.5).r;"
                : "return T.Sample(TSampler, 0.5).r + U.Sample(USampler, float3(0, 0, 1)).r;";
        every.first = isCubeFirst ? CubeId : SecondId;
        every.second = isCubeFirst ? SecondId : CubeId;
        every.define = "MY_SCALE";
        mixed.Connect(AddCustom(mixed, every), "Result", OutputNodeId, "AmbientOcclusion");
        MaterialTranslation marked(env.allocator);
        REQUIRE(TranslateTextures(mixed, marked));
        REQUIRE(marked.succeeded);
        CHECK(IsWhole(marked, SecondId) && !IsWhole(marked, CubeId));
        CHECK(Notices(marked) == 1);
    }
}

// 입력으로 받지 않은 생성 이름은 어느 slot을 어떻게 읽는지 알 수 없어 오류다.
TEST(MaterialWholeResident_GeneratedNamesAreRejected) {
    TranslatorEnv env;
    REQUIRE(env.ready);

    struct Case {
        StringView code;
        StringView name;
    };

    const Case cases[] = {
        {"return MaterialTexture0.Sample(TSampler, 0.5).r;", "MaterialTexture0"},
        {"return T.Sample(MaterialTexture12Sampler, 0.5).r;", "MaterialTexture12Sampler"},
        {"return MaterialTexture3.Sample(MaterialTexture1Sampler, 0.5).r;", "MaterialTexture3"},
        {"return MaterialTexture;", StringView()},
        {"return MaterialTextureScale0;", StringView()},
        {"return MyMaterialTexture0;", StringView()},
        {"return 0.0; // MaterialTexture0", StringView()}};
    for (const Case& item : cases) {
        GraphFixture fixture(env);
        CustomSpec spec;
        spec.code = item.code;
        const Guid custom = AddCustom(fixture, spec);
        fixture.Connect(custom, "Result", OutputNodeId, "AmbientOcclusion");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateTextures(fixture, out));
        CHECK(out.succeeded == item.name.IsEmpty());
        if (item.name.IsEmpty()) {
            continue;
        }

        StringBuilder<> expected(env.allocator);
        expected << "Custom HLSL code must not use the generated texture name '" << item.name
                 << "'. Connect the texture to an input of the node";
        REQUIRE(expected.Status());
        bool found = false;
        for (const nodegraph::GraphDiagnostic& diagnostic : out.diagnostics.items) {
            found = found ||
                    (diagnostic.severity == nodegraph::GraphDiagnosticSeverity::Error &&
                     diagnostic.node == custom && diagnostic.message.View() == expected.View());
        }

        CHECK(found);
    }
}

} // namespace material_whole_resident_tests_file
