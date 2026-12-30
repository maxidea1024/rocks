#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.h>
#include <Shared/TextureResidentMip.h>

#include "MaterialGraphFixture.h"
#include "MaterialSampleGraph.h"

// 노드가 정한 mip을 상주한 장치 텍스처의 mip으로 바꾸는
// 시험이다(Docs/Design/TextureStreaming 5.8.1· 5.8.4절): 셰이더와 함께 쓰는 식, 바꾸는 표본과
// 바꾸지 않는 표본, 생성 원문, 표본 배율.
using namespace rocks;
using namespace rocks::material;
namespace material_resident_mip_tests_file {

using namespace material_graph_fixture;

namespace {

constexpr Guid FlatId{0x52455349ull, 1};
constexpr Guid ArrayId{0x52455349ull, 2};
constexpr Guid VolumeId{0x52455349ull, 3};
constexpr Guid CubeId{0x52455349ull, 4};

MaterialTextureFacts Facts(Guid asset, IrTextureKind kind) noexcept {
    MaterialTextureFacts facts;
    facts.asset = asset;
    facts.kind = kind;
    return facts;
}

const MaterialTextureFacts Textures[] = {
    Facts(FlatId, IrTextureKind::Texture2D), Facts(ArrayId, IrTextureKind::Texture2DArray),
    Facts(VolumeId, IrTextureKind::Texture3D), Facts(CubeId, IrTextureKind::TextureCube)};

// 표본 하나의 그래프다.
struct SampleSpec {
    Guid texture = FlatId;
    TextureMipValueMode mode = TextureMipValueMode::MipLevel;
    // MipValue 핀에 파라미터를 잇는다. 아니면 노드의 상수다.
    bool connected = true;
    int32 constant = -1;
    bool automaticBias = false;
    SamplerSourceMode sampler = SamplerSourceMode::FromTextureAsset;
    // 결과를 잇는 출력 핀이다.
    StringView output = "AmbientOcclusion";
    MaterialTraitsDesc traits = Traits();
};

Guid AddSample(GraphFixture& fixture, const SampleSpec& spec) noexcept {
    TranslatorEnv& env = fixture.env;
    TextureSampleProperties properties(env.allocator);
    properties.texture.assetId = AssetId{spec.texture};
    properties.mipValueMode = spec.mode;
    properties.constMipValue = spec.constant;
    properties.automaticViewMipBias = spec.automaticBias;
    properties.samplerSource = spec.sampler;
    const Guid sample = fixture.Add("Material.TextureSample", env.Save(properties));
    fixture.Connect(AddConstant(fixture, 0.25f), "Result", sample, "Coordinates");
    if (spec.connected) {
        ScalarParameterProperties mip;
        mip.parameterName = env.Intern("Mip");
        mip.parameterId = Guid{0x4d495031ull, 1};
        mip.defaultValue = 2.0f;
        const Guid parameter = fixture.Add("Material.ScalarParameter", env.Save(mip));
        fixture.Connect(parameter, "Result", sample, "MipValue");
    }

    return sample;
}

bool Generate(GraphFixture& fixture, const MaterialTraitsDesc& traits, MaterialTranslation& out,
              MaterialGeneratedSource& source) noexcept {
    MaterialTranslationInput input{fixture.document, fixture.env.catalog, fixture.env.names,
                                   traits,           TestAssetId,         {}};
    input.textures = Textures;
    return fixture.ready && TranslateMaterial(fixture.env.allocator, input, out).IsOk() &&
           out.succeeded &&
           WriteMaterialSource(fixture.env.allocator, out.module, traits, TestAssetId, MainGraphId,
                               source)
               .IsOk() &&
           source.succeeded;
}

const IrValue* FindOnly(const IrModule& module, IrOp op) noexcept {
    const IrValue* found = nullptr;
    for (const IrValue& value : module.Values()) {
        if (value.op == op) {
            if (found != nullptr) {
                return nullptr;
            }

            found = &value;
        }
    }

    return found;
}

usize CountOf(const IrModule& module, IrOp op) noexcept {
    usize count = 0;
    for (const IrValue& value : module.Values()) {
        count += value.op == op ? 1 : 0;
    }

    return count;
}

bool HasText(const MaterialGeneratedSource& source, StringView part) noexcept {
    return source.text.View().Contains(part, StringComparison::CaseSensitive);
}

// 표본 하나를 번역해서 나온 결과다.
struct SampleRun {
    SampleRun(TranslatorEnv& env, const SampleSpec& spec) noexcept
        : fixture(env), out(env.allocator), source(env.allocator) {
        fixture.Connect(AddSample(fixture, spec),
                        spec.output == "WorldPositionOffset" ? "RGB" : "R", OutputNodeId,
                        spec.output);
        ready = Generate(fixture, spec.traits, out, source);
        CHECK(ready);
    }

    usize Conversions() const noexcept {
        return CountOf(out.module, IrOp::ResidentTextureMip);
    }

    GraphFixture fixture;
    MaterialTranslation out;
    MaterialGeneratedSource source;
    bool ready = false;
};

// 볼륨 머티리얼의 표본이다.
SampleSpec VolumeSpec() noexcept {
    SampleSpec spec;
    spec.mode = TextureMipValueMode::MipBias;
    spec.output = "SubsurfaceColor";
    spec.traits = Traits(BlendMode::Additive, MaterialDomain::Volume);
    return spec;
}

} // namespace

// 장치가 원본의 어느 mip부터 가졌는가다. mip마다 변을 내림으로 줄인 크기가 그 mip의 번호를 준다.
TEST(MaterialResidentMip_BaseMipIsExactForEverySize) {
    using shader::hlsl::TextureResidentBaseMip;
    constexpr uint32 LargestSize = 16384;
    usize wrong = 0;
    const auto check = [&wrong](uint32 size) noexcept {
        for (uint32 mip = 0; (size >> mip) > 0; ++mip) {
            wrong += TextureResidentBaseMip(static_cast<float>(size), size >> mip) == mip ? 0 : 1;
        }
    };
    constexpr uint32 EverySize = 4100;
    for (uint32 size = 1; size <= EverySize; ++size) {
        check(size);
    }

    for (uint32 power = EverySize; power <= LargestSize; power += 97) {
        check(power);
    }

    for (uint32 size : {8191u, 8192u, 8193u, 12288u, 16383u, 16384u}) {
        check(size);
    }

    CHECK(wrong == 0);

    // 텍스처가 없다(논리 크기나 장치 크기가 0). 장치가 원본보다 크다(대체 텍스처).
    static_assert(TextureResidentBaseMip(0.0f, 0u) == 0);
    static_assert(TextureResidentBaseMip(0.0f, 4u) == 0);
    static_assert(TextureResidentBaseMip(4.0f, 256u) == 0);
    static_assert(TextureResidentBaseMip(256.0f, 0u) == 8);
}

// 원본의 mip에서 없는 단계 수를 뺀다. 상주하지 않은 mip은 장치의 mip 0이고, 소수 mip은 그대로
// 섞인다.
TEST(MaterialResidentMip_MipMovesByTheMissingLevels) {
    using shader::hlsl::TextureResidentMip;
    CHECK(TextureResidentMip(1024.0f, 1024u, 3.5f) == 3.5f);
    CHECK(TextureResidentMip(1024.0f, 256u, 3.5f) == 1.5f);
    CHECK(TextureResidentMip(1024.0f, 256u, 2.0f) == 0.0f);
    CHECK(TextureResidentMip(1024.0f, 256u, 0.0f) == 0.0f);
    CHECK(TextureResidentMip(1024.0f, 1024u, -2.0f) == 0.0f);
    CHECK(TextureResidentMip(3.0f, 1u, 1.0f) == 0.0f);
    CHECK(TextureResidentMip(4.0f, 256u, 1.0f) == 1.0f);
}

// 단계 수는 가장 긴 변이 정한다. 짧은 변이 1 texel이 된 뒤에도, 어느 축이 가장 길어도 맞다. 3D는
// 깊이도 센다.
TEST(MaterialResidentMip_LongestSideDecides) {
    using shader::hlsl::TextureResidentMip2D;
    using shader::hlsl::TextureResidentMip3D;
    constexpr uint32 Sizes[][3] = {{1, 16, 1}, {16, 1, 1},    {1, 1, 16}, {64, 4, 2},   {4, 64, 2},
                                   {2, 4, 64}, {200, 120, 3}, {5, 9, 33}, {32, 32, 32}, {1, 1, 1}};
    const auto side = [](uint32 size, uint32 mip) noexcept { return math::Max(size >> mip, 1u); };
    usize wrong = 0;
    for (const uint32(&size)[3] : Sizes) {
        const float width = static_cast<float>(size[0]);
        const float height = static_cast<float>(size[1]);
        const float depth = static_cast<float>(size[2]);
        const uint32 plane = math::Max(size[0], size[1]);
        for (uint32 mip = 0; (plane >> mip) > 0; ++mip) {
            const float moved =
                TextureResidentMip2D(width, height, side(size[0], mip), side(size[1], mip), 20.5f);
            wrong += moved == 20.5f - static_cast<float>(mip) ? 0 : 1;
        }

        for (uint32 mip = 0; (math::Max(plane, size[2]) >> mip) > 0; ++mip) {
            const float moved = TextureResidentMip3D(width, height, depth, side(size[0], mip),
                                                     side(size[1], mip), side(size[2], mip), 20.5f);
            wrong += moved == 20.5f - static_cast<float>(mip) ? 0 : 1;
        }
    }

    CHECK(wrong == 0);
}

// 노드가 정한 mip은 종류가 2D·2DArray·3D일 때만 바꾼다. cube는 스트리밍하지 않는다.
TEST(MaterialResidentMip_LevelByTextureKind) {
    TranslatorEnv env;
    REQUIRE(env.ready);

    struct Kind {
        Guid texture;
        StringView sample;
        bool converted;
    };

    const Kind kinds[] = {{FlatId, "MaterialSample2DLevel(", true},
                          {ArrayId, "MaterialSample2DArrayLevel(", true},
                          {VolumeId, "MaterialSample3DLevel(", true},
                          {CubeId, "MaterialSampleCubeLevel(", false}};
    for (const Kind& kind : kinds) {
        SampleSpec spec;
        spec.texture = kind.texture;
        SampleRun run(env, spec);
        CHECK(run.Conversions() == (kind.converted ? 1 : 0));
        CHECK(HasText(run.source, kind.sample));
        CHECK(HasText(run.source, "MaterialResidentTextureMip(MaterialTexture0, ") ==
              kind.converted);
        CHECK(!HasText(run.source, "MaterialResidentTextureBias("));
        const IrValue* sample = FindOnly(run.out.module, IrOp::TextureSample);
        REQUIRE(sample != nullptr);
        const IrValue& mip = run.out.module.Values()[sample->operands[2]];
        CHECK((mip.op == IrOp::ResidentTextureMip) == kind.converted);
        if (!kind.converted) {
            continue;
        }

        // 표본과 같은 텍스처 값을 보고, 크기는 상수 블록에서 온다.
        CHECK(mip.operands[0] == sample->operands[0]);
        CHECK(run.out.module.Values()[mip.operands[1]].op == IrOp::TextureSize);
        CHECK(mip.immediate[0] == static_cast<uint64>(IrResidentMip::Level));
    }
}

// 0 이하인 상수는 어느 텍스처에서도 mip 0이라 바꾸지 않는다.
TEST(MaterialResidentMip_ConstantLevel) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    for (const int32 constant : {-1, 0, 1, 3}) {
        SampleSpec spec;
        spec.connected = false;
        spec.constant = constant;
        SampleRun run(env, spec);
        CHECK(run.Conversions() == (constant > 0 ? 1 : 0));
    }
}

// 장치가 mip을 고르는 표본은 바꾸지 않는다. bias는 상주한 mip 안에서 고른 자리에 더하는 값이다.
TEST(MaterialResidentMip_FilteredSamplesStay) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    SampleSpec implicit;
    implicit.mode = TextureMipValueMode::None;
    implicit.connected = false;
    CHECK(SampleRun(env, implicit).Conversions() == 0);

    // bias를 mip으로 읽는 셰이더는 볼륨 머티리얼에만 있다.
    SampleSpec bias;
    bias.mode = TextureMipValueMode::MipBias;
    CHECK(SampleRun(env, bias).Conversions() == 0);
}

// 볼륨 머티리얼의 2D bias 표본만 bias용 함수를 부른다.
TEST(MaterialResidentMip_VolumeBias) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    SampleRun run(env, VolumeSpec());
    REQUIRE(run.Conversions() == 1);
    CHECK(FindOnly(run.out.module, IrOp::ResidentTextureMip)->immediate[0] ==
          static_cast<uint64>(IrResidentMip::Bias));
    CHECK(HasText(run.source, "MaterialResidentTextureBias(MaterialTexture0, "));
    CHECK(!HasText(run.source, "MaterialResidentTextureMip("));

    // mip을 강제하는 셰이더는 2D가 아닌 bias 표본을 mip 0으로 읽는다.
    for (const Guid& texture : {ArrayId, VolumeId}) {
        SampleSpec other = VolumeSpec();
        other.texture = texture;
        CHECK(SampleRun(env, other).Conversions() == 0);
    }

    SampleSpec zero = VolumeSpec();
    zero.connected = false;
    zero.constant = 0;
    CHECK(SampleRun(env, zero).Conversions() == 0);

    SampleSpec level = VolumeSpec();
    level.mode = TextureMipValueMode::MipLevel;
    SampleRun leveled(env, level);
    CHECK(leveled.Conversions() == 1);
    CHECK(HasText(leveled.source, "MaterialResidentTextureMip("));
}

// view의 자동 bias는 바꾼 mip에 더한다.
TEST(MaterialResidentMip_AutomaticBiasIsAddedAfter) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    SampleSpec spec;
    spec.automaticBias = true;
    SampleRun run(env, spec);
    REQUIRE(run.Conversions() == 1);
    const IrValue* sample = FindOnly(run.out.module, IrOp::TextureSample);
    REQUIRE(sample != nullptr);
    const IrValue& sum = run.out.module.Values()[sample->operands[2]];
    REQUIRE(sum.op == IrOp::Add);
    const bool first = run.out.module.Values()[sum.operands[0]].op == IrOp::ResidentTextureMip;
    const bool second = run.out.module.Values()[sum.operands[1]].op == IrOp::ResidentTextureMip;
    CHECK(first != second);

    // 상수 0에는 자동 bias만 더한다.
    spec.connected = false;
    spec.constant = 0;
    CHECK(SampleRun(env, spec).Conversions() == 0);
}

// 정점 단계의 표본은 mip을 정한 표본이다. 노드가 mip을 정하지 않았으면 상수 −1이라 mip 0이다.
TEST(MaterialResidentMip_VertexStage) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    SampleSpec spec;
    spec.output = "WorldPositionOffset";
    CHECK(SampleRun(env, spec).Conversions() == 1);

    spec.mode = TextureMipValueMode::None;
    spec.connected = false;
    CHECK(SampleRun(env, spec).Conversions() == 0);

    spec.constant = 2;
    CHECK(SampleRun(env, spec).Conversions() == 1);
}

// 한 텍스처를 두 샘플러로 읽으면 slot이 둘이다. 각 표본은 제 slot의 크기를 본다.
TEST(MaterialResidentMip_FollowsTheSampledSlot) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    SampleSpec own;
    SampleSpec shared;
    shared.sampler = SamplerSourceMode::WrapWorldGroupSettings;
    const Guid sum = fixture.Add("Material.Add");
    fixture.Connect(AddSample(fixture, own), "R", sum, "A");
    fixture.Connect(AddSample(fixture, shared), "R", sum, "B");
    fixture.Connect(sum, "Result", OutputNodeId, "AmbientOcclusion");
    MaterialTranslation out(env.allocator);
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(Generate(fixture, Traits(), out, source));
    REQUIRE(out.module.Textures().Size() == 2);
    CHECK(CountOf(out.module, IrOp::ResidentTextureMip) == 2);
    CHECK(HasText(source, "MaterialResidentTextureMip(MaterialTexture0, "));
    CHECK(HasText(source, "MaterialResidentTextureMip(MaterialTexture1, "));
    for (const IrValue& value : out.module.Values()) {
        if (value.op == IrOp::TextureSample) {
            CHECK(out.module.Values()[value.operands[2]].operands[0] == value.operands[0]);
        }
    }
}

// 배율은 화면의 밀도를 잰다. mip을 바꾸는 연산은 배율을 바꾸지 않고, 표본으로 세지도 않는다.
TEST(MaterialResidentMip_KeepsTheSampleScale) {
    using namespace material_sample_graph;
    const auto scaleOf = [](IrTextureMipMode mode, bool resident, float mip) noexcept {
        SampleGraph graph;
        const IrValueId uv = graph.Binary(IrOp::Multiply, graph.Uv(), graph.Float({3.0f, 3.0f}));
        const IrValueId texture =
            graph.Take(graph.builder.SampledTexture(graph.Texture(), IrSamplerSource::Own));
        IrValueId value = graph.Float({mip});
        if (resident) {
            value = graph.Take(graph.builder.ResidentTextureMip(
                texture, value,
                mode == IrTextureMipMode::Level ? IrResidentMip::Level : IrResidentMip::Bias));
        }

        IrTextureSampleDesc desc;
        desc.mipMode = mode;
        graph.Output(IrEntry::Surface, "BaseColor", graph.Sample(texture, uv, desc, value));
        return graph.Only();
    };
    for (const IrTextureMipMode mode : {IrTextureMipMode::Level, IrTextureMipMode::Bias}) {
        for (const float mip : {-1.0f, 0.0f, 1.0f, 2.0f}) {
            const double plain = scaleOf(mode, false, mip);
            CHECK(plain != Broken);
            CHECK(scaleOf(mode, true, mip) == plain);
        }
    }

    // bias는 배율에 든다(견줌이 비지 않았는지 본다).
    CHECK(scaleOf(IrTextureMipMode::Bias, true, 1.0f) !=
          scaleOf(IrTextureMipMode::Bias, true, 0.0f));
}

// IR에 만들 수 있는 것과 없는 것이다.
TEST(MaterialResidentMip_BuilderRejectsOtherOperands) {
    using namespace material_sample_graph;
    SampleGraph graph;
    const IrValueId mip = graph.Float({1.0f});
    const IrValueId pair = graph.Float({1.0f, 2.0f});
    const IrValueId flat = graph.Texture(1);
    const IrValueId cube = graph.Texture(2, IrTextureKind::TextureCube);
    const IrValueId sparse = graph.Texture(3, IrTextureKind::SparseVolumeTexture);
    REQUIRE(graph.ready);
    IrBuilder& builder = graph.builder;
    CHECK(builder.ResidentTextureMip(flat, mip, IrResidentMip::Level).IsOk());
    CHECK(builder.ResidentTextureMip(flat, mip, IrResidentMip::Bias).IsOk());
    CHECK(builder.ResidentTextureMip(flat, pair, IrResidentMip::Level).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(builder.ResidentTextureMip(cube, mip, IrResidentMip::Level).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(builder.ResidentTextureMip(sparse, mip, IrResidentMip::Level).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(builder.ResidentTextureMip(mip, mip, IrResidentMip::Level).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(builder.ResidentTextureMip(flat, NoIrValue, IrResidentMip::Level).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(builder.ResidentTextureMip(flat, mip, static_cast<IrResidentMip>(2)).Error() ==
          ErrorCode::InvalidArgument);
}

} // namespace material_resident_mip_tests_file
