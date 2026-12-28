// 상수 블록 시험이다(Docs/Design/Ignis 14.9.3절 "시험(IG4a3c)", 결정 IGD56): 파라미터 식은 런타임
// 상수 프로그램 값을 읽고(셰이더 규칙과 갈리는 식), 배치(묶인 멤버·Double 칸), 정점·픽셀 단계와
// 대표 노멀이 읽는 멤버, 컬렉션·Pow와 섞인 식, 텍스처 크기 요구, profile 행, NaN bit, 입력 위반과
// 손상.
#include "../Private/Material/BakeMaterialScan.h"
#include "BakeMaterialEvalFixture.h"

#include <Platform/PlatformMath.h>
#include <DeterministicMath/DeterministicMath.h>
#include <MaterialCompiler/MaterialConstants.h>
#include <MaterialCompiler/MaterialIrParameter.h>
#include <MaterialCompiler/MaterialIrTexture.h>
#include <MaterialSchema/MaterialDoubleSplit.h>
#include <MaterialSchema/MaterialTraitsDesc.h>

using namespace rocks;
namespace bake_material_constant_tests_file {

using namespace rocks::bake_material;
using namespace rocks::bake_material_test;
using namespace rocks::material;

namespace {

constexpr float Infinity = platform::PlatformMath::Infinity<float>();
constexpr float QuietNaN = platform::PlatformMath::QuietNaN<float>();
// 상수 프로그램의 안전 제수 경계다(UE_DELTA).
constexpr float SafeDelta = 0.00001f;
// 상수 블록 NaN의 고정 bit다.
constexpr uint32 CanonicalNan = 0x7FC00000u;
constexpr uint32 MaxProfileRow = 255;
constexpr uint32 ColorWidth = 4;
constexpr uint64 ParameterHigh = 3;
constexpr uint64 TextureHigh = 1;

IrValueId Scalar(EvalFixture& f, uint64 id, double value) noexcept {
    IrParameter parameter;
    parameter.id = Guid{ParameterHigh, id};
    parameter.defaults[0] = value;
    return f.Take(f.builder.Parameter(parameter));
}

IrValueId Vector(EvalFixture& f, uint64 id, const double (&values)[4],
                 IrParameterKind kind = IrParameterKind::Vector) noexcept {
    IrParameter parameter;
    parameter.id = Guid{ParameterHigh, id};
    parameter.kind = kind;
    parameter.type = kind == IrParameterKind::Vector ? IrFloat(4) : IrDouble(4);
    for (uint32 component = 0; component < 4; ++component) {
        parameter.defaults[component] = values[component];
    }

    return f.Take(f.builder.Parameter(parameter));
}

IrValueId TextureSizeOf(EvalFixture& f, uint64 id, bool texel) noexcept {
    IrTexture texture;
    texture.id = Guid{TextureHigh, id};
    texture.defaultAsset = texture.id;
    return f.Take(f.builder.TextureSize(f.Take(f.builder.Texture(texture, 0)), texel));
}

IrValueId FirstOf(const IrModule& module, IrOp op) noexcept {
    const Span<const IrValue> values = module.Values();
    for (usize index = 0; index < values.Size(); ++index) {
        if (values[index].op == op) {
            return static_cast<IrValueId>(index);
        }
    }

    return NoIrValue;
}

// 시험이 모듈을 손상시킬 때만 쓴다(모듈은 바꾸는 길을 내지 않는다 — 저장소는 const 객체가 아니다).
IrValue& Damage(const IrModule& module, IrValueId id) noexcept {
    return const_cast<IrValue&>(module.Values()[id]);
}

} // namespace

// 셰이더 규칙과 갈리는 식은 상수 프로그램 규칙이다: 0 제수는 안전 제수, Round는 floor(x + 0.5),
// ASin은 입력을 자른다, Double 나누기는 double로 계산해 tile·offset으로 나눈다. 같은 연산이 픽셀
// 값에 쓰이면 셰이더 규칙 그대로다. 멤버의 피연산자는 평가하지 않는다.
TEST(BakeMaterialConstants_ProgramRules) {
    EvalFixture f;
    const IrValueId three = Scalar(f, 1, 3.0);
    const IrValueId zero = Scalar(f, 2, 0.0);
    const IrValueId half = Scalar(f, 3, 2.5);
    const IrValueId two = Scalar(f, 4, 2.0);
    const double wideValues[] = {1.0e7 + 0.5, 3.0, 0.0, 0.0};
    const IrValueId wide = Vector(f, 5, wideValues, IrParameterKind::DoubleVector);
    const uint8 dividend[] = {0, 0};
    const uint8 divisor[] = {1, 2};

    const uint32 color[] = {Bits(3.0f), Bits(0.0f), Bits(2.5f), Bits(2.0f)};
    f.inputs.Set("VertexColor", color, ColorWidth, 1);
    const IrValueId pixel = f.Input("VertexColor", IrFloat(4), IrFrequency::Pixel);
    const uint8 components[][1] = {{0}, {1}, {2}, {3}};
    const IrValueId pixelThree = f.Swizzle(pixel, components[0]);
    const IrValueId pixelZero = f.Swizzle(pixel, components[1]);
    const IrValueId outputs[] = {
        f.Binary(IrOp::Divide, three, zero),
        f.Unary(IrOp::Reciprocal, zero),
        f.Binary(IrOp::Modulo, three, zero),
        f.Unary(IrOp::Round, half),
        f.Unary(IrOp::ASin, two),
        f.Binary(IrOp::Divide, f.Swizzle(wide, dividend), f.Swizzle(wide, divisor)),
        f.Binary(IrOp::Divide, pixelThree, pixelZero),
        f.Unary(IrOp::Reciprocal, pixelZero),
        f.Binary(IrOp::Modulo, pixelThree, pixelZero),
        f.Unary(IrOp::Round, f.Swizzle(pixel, components[2])),
        f.Unary(IrOp::ASin, f.Swizzle(pixel, components[3]))};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(BakeMaterialLanes).IsOk());

    CHECK(Same(f.Value(0, 0), 3.0f / SafeDelta));
    CHECK(Same(f.Value(1, 0), 1.0f / SafeDelta));
    CHECK(Same(f.Value(2, 0), static_cast<float>(deterministic::Fmod(3.0, SafeDelta))));
    CHECK(Same(f.Value(3, 0), 3.0f));
    CHECK(Same(f.Value(4, 0), static_cast<float>(deterministic::Asin(1.0))));
    const double quotients[] = {wideValues[0] / wideValues[1],
                                wideValues[0] / static_cast<double>(SafeDelta)};
    for (uint32 component = 0; component < 2; ++component) {
        const MaterialDoubleParts parts = SplitMaterialDouble(quotients[component]);
        CHECK(Same(f.Value(5, 0, component * 2), parts.tile));
        CHECK(Same(f.Value(5, 0, component * 2 + 1), parts.offset));
    }

    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        CHECK(Same(f.Value(6, lane), Infinity));
        CHECK(Same(f.Value(7, lane), Infinity));
        CHECK(Same(f.Value(8, lane), QuietNaN));
        CHECK(Same(f.Value(9, lane), 2.0f));
        CHECK(Same(f.Value(10, lane), QuietNaN));
    }

    const Span<const IrValue> values = f.module.Values();
    for (usize index = 0; index < values.Size(); ++index) {
        if (values[index].op == IrOp::Parameter) {
            CHECK(f.evaluator.Slot(static_cast<IrValueId>(index)).words == nullptr);
        }
    }
}

// 멤버 값의 칸: 파라미터(Scalar·Vector·DoubleVector — Double은 성분마다 tile·offset), profile 행
// (float(행) / 255 — null 아닌 profile도 준 행이다). 컬렉션은 공급 호출이다. 모두 한 칸이다.
TEST(BakeMaterialConstants_MemberValues) {
    EvalFixture f;
    constexpr uint32 ProfileRow = 51;
    const double vectorValues[] = {1.0, 2.0, 3.0, 4.0};
    const double positionValues[] = {1.0e7 + 0.5, -3.0, 4194304.25, 0.0};
    const IrValueId outputs[] = {Scalar(f, 1, 0.75),
                                 Vector(f, 2, vectorValues),
                                 Vector(f, 3, positionValues, IrParameterKind::DoubleVector),
                                 f.Take(f.builder.CollectionValue(Guid{4, 1}, 2, 5)),
                                 f.Take(f.builder.SubsurfaceProfile(Guid{5, 1})),
                                 f.Take(f.builder.SubsurfaceProfile(Guid{})),
                                 f.Take(f.builder.ToonProfile(Guid{5, 2})),
                                 f.Take(f.builder.SpecularProfile(Guid{5, 3}))};
    f.constantOptions.profileRow = ProfileRow;
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(BakeMaterialLanes).IsOk());

    CHECK(Same(f.Value(0, 0), 0.75f));
    for (uint32 component = 0; component < 4; ++component) {
        CHECK(Same(f.Value(1, 0, component), static_cast<float>(vectorValues[component])));
        const MaterialDoubleParts parts = SplitMaterialDouble(positionValues[component]);
        CHECK(Same(f.Value(2, 0, component * 2), parts.tile));
        CHECK(Same(f.Value(2, 0, component * 2 + 1), parts.offset));
    }

    const float collection[] = {2.0f, 5.0f, 0.0f, 1.0f};
    for (uint32 component = 0; component < 4; ++component) {
        CHECK(Same(f.Value(3, 0, component), collection[component]));
    }

    CHECK(Same(f.Value(4, 0), static_cast<float>(ProfileRow) / 255.0f));
    CHECK(Same(f.Value(5, 0), static_cast<float>(ProfileRow) / 255.0f));
    // toon profile은 늘 기본 행 0이다.
    CHECK(Same(f.Value(6, 0), 0.0f));
    CHECK(!f.Out(0).wide && !f.Out(2).wide && !f.Out(3).wide && !f.Out(4).wide);
    CHECK(f.inputs.collectionCalls == 1u);
}

// 배치: 성분 셋인 멤버(Float3, Double3의 tile·offset) 뒤 빈 칸에 성분 하나인 멤버(Float1, Double1의
// tile·offset)가 묶인다(firstComponent 3). 값은 칸 위치와 관계없이 맞다.
TEST(BakeMaterialConstants_PackedLayout) {
    EvalFixture f;
    const double vectorValues[] = {1.0, 2.0, 3.0, 4.0};
    const double positionValues[] = {5000000.5, -7.25, 2.0e6, 9000000.125};
    const IrValueId position = Vector(f, 3, positionValues, IrParameterKind::DoubleVector);
    const uint8 reversed[] = {2, 1, 0};
    const uint8 xyz[] = {0, 1, 2};
    const uint8 w[] = {3};
    const IrValueId outputs[] = {f.Swizzle(Vector(f, 2, vectorValues), reversed),
                                 f.Swizzle(position, xyz), f.Swizzle(position, w),
                                 Scalar(f, 1, 0.75)};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(BakeMaterialLanes).IsOk());

    MaterialConstants layout(f.allocator);
    REQUIRE(BuildMaterialConstants(f.module, layout).IsOk());
    uint32 packed = 0;
    for (const MaterialConstantMember& member : layout.members) {
        packed += member.firstComponent == 3 ? 1u : 0u;
    }

    CHECK(layout.floatVectors == 3u);
    CHECK(packed == 3u);

    for (uint32 component = 0; component < 3; ++component) {
        CHECK(Same(f.Value(0, 0, component), static_cast<float>(vectorValues[2 - component])));
        const MaterialDoubleParts parts = SplitMaterialDouble(positionValues[component]);
        CHECK(Same(f.Value(1, 0, component * 2), parts.tile));
        CHECK(Same(f.Value(1, 0, component * 2 + 1), parts.offset));
    }

    const MaterialDoubleParts last = SplitMaterialDouble(positionValues[3]);
    CHECK(Same(f.Value(2, 0, 0), last.tile));
    CHECK(Same(f.Value(2, 0, 1), last.offset));
    CHECK(Same(f.Value(3, 0), 0.75f));
}

// 정점 단계와 픽셀 단계가 같은 멤버를 읽는다. 대표 노멀 결과가 멤버여도 PixelNormal이 그 값이다.
TEST(BakeMaterialConstants_Stages) {
    EvalFixture f;
    constexpr float B1 = 0.25f;
    constexpr float B2 = 0.5f;
    constexpr float Scale = 2.0f;
    const float corners[CornerSlots] = {10.0f, 20.0f, 30.0f, 100.0f};
    uint32 colors[CornerSlots * ColorWidth] = {};
    for (uint32 corner = 0; corner < CornerSlots; ++corner) {
        colors[corner * ColorWidth] = Bits(corners[corner]);
    }

    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        f.barycentrics[lane * 2] = B1;
        f.barycentrics[lane * 2 + 1] = B2;
    }

    f.inputs.Set("VertexColor", colors, ColorWidth, 1, true);
    const uint8 x[] = {0};
    const uint8 xyz[] = {0, 1, 2};
    const double normalValues[] = {0.25, -0.5, 0.75, 0.0};
    const IrValueId scale = Scalar(f, 1, Scale);
    const IrValueId red = f.Swizzle(f.Input("VertexColor", IrFloat(4), IrFrequency::Vertex), x);
    f.Extra(IrEntry::Normal, "Normal", f.Swizzle(Vector(f, 2, normalValues), xyz));
    const IrValueId outputs[] = {
        f.Binary(IrOp::Add, f.Take(f.builder.Interpolate(f.Binary(IrOp::Multiply, red, scale))),
                 scale),
        f.Input("PixelNormal", IrFloat(3), IrFrequency::Pixel)};
    f.options.signedNormal = false;
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(BakeMaterialLanes).IsOk());

    const float v0 = corners[0] * Scale;
    const float partial = v0 + B1 * (corners[1] * Scale - v0);
    const float interpolated = partial + B2 * (corners[2] * Scale - v0);
    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        CHECK(Same(f.Value(0, lane), interpolated + Scale));
        for (uint32 component = 0; component < 3; ++component) {
            CHECK(Same(f.Value(1, lane, component), static_cast<float>(normalValues[component])));
        }
    }
}

// 프로그램 밖 식: 컬렉션(빈도 Instance)과 섞인 곱은 파라미터만 멤버이고, Pow는 파라미터만으로도
// 셰이더 규칙이다(음수 밑은 전개식의 NaN — 지수가 리터럴이 아니다).
TEST(BakeMaterialConstants_MixedExpressions) {
    EvalFixture f;
    const uint8 x[] = {0};
    const IrValueId scale = Scalar(f, 1, 0.75);
    const IrValueId collection = f.Swizzle(f.Take(f.builder.CollectionValue(Guid{4, 1}, 2, 5)), x);
    const IrValueId outputs[] = {f.Binary(IrOp::Multiply, scale, collection),
                                 f.Binary(IrOp::Pow, Scalar(f, 2, -3.0), Scalar(f, 3, 2.0))};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(BakeMaterialLanes).IsOk());
    CHECK(Same(f.Value(0, 0), 1.5f));
    CHECK(Same(f.Value(1, 0), QuietNaN));
    CHECK(f.inputs.collectionCalls == 1u);

    MaterialConstants layout(f.allocator);
    REQUIRE(BuildMaterialConstants(f.module, layout).IsOk());
    REQUIRE(layout.members.Size() == 3);
    for (const MaterialConstantMember& member : layout.members) {
        CHECK(f.module.Values()[member.value].op == IrOp::Parameter);
    }
}

// 텍스처 크기: 닿은 TextureSize의 slot만 크기가 있어야 한다. 닿지 않은 slot은 크기를 몰라도 되고
// (값 0 — 아무도 읽지 않는다), 훑기가 낸 slot 목록이 그 구분이다.
TEST(BakeMaterialConstants_TextureSizes) {
    EvalFixture f;
    const IrValueId known = TextureSizeOf(f, 1, false);
    const IrValueId knownTexel = TextureSizeOf(f, 1, true);
    const IrValueId unknown = TextureSizeOf(f, 2, false);
    f.Extra(IrEntry::Surface, "BaseColor",
            f.Binary(IrOp::Add, f.Unary(IrOp::Negate, known), knownTexel));
    const IrValueId outputs[] = {f.Unary(IrOp::Negate, known), knownTexel, unknown};
    const MaterialTextureExtent extents[] = {{16, 8, 1}, {0, 0, 0}};
    const uint32 sized[] = {0};
    f.constantOptions.textures = extents;
    f.constantOptions.sizedTextures = sized;
    REQUIRE(f.Build(outputs));
    REQUIRE(f.module.Textures().Size() == 2);
    CHECK((f.module.Textures()[0].id == Guid{TextureHigh, 1}));
    REQUIRE(f.Run(BakeMaterialLanes).IsOk());
    CHECK(Same(f.Value(0, 0, 0), -16.0f) && Same(f.Value(0, 0, 1), -8.0f));
    CHECK(Same(f.Value(1, 0, 0), 0.0625f) && Same(f.Value(1, 0, 1), 0.125f));
    CHECK(Same(f.Value(2, 0, 0), 0.0f));

    // 훑기: BaseColor가 멤버를 거쳐 읽는 slot 하나다(한 slot을 두 번 읽어도 한 번).
    BakeMaterialScan scan(f.allocator);
    REQUIRE(ScanBakeMaterial(f.module, MaterialTraitsDesc{}, f.table, scan).IsOk());
    REQUIRE(scan.sizedTextures.Size() == 1);
    CHECK(scan.sizedTextures[0] == 0u);

    // 필요한 크기가 0이거나 slot 번호가 범위 밖이거나 크기 수가 slot 수와 다르면 거부한다.
    const uint32 both[] = {0, 1};
    const uint32 outside[] = {2};
    Array<float> floats(f.allocator);
    TestConstantOptions options;
    options.textures = extents;
    options.sizedTextures = both;
    CHECK(EvaluateTestConstants(f.allocator, f.module, options, floats).Error() ==
          ErrorCode::InvalidArgument);
    options.sizedTextures = outside;
    CHECK(EvaluateTestConstants(f.allocator, f.module, options, floats).Error() ==
          ErrorCode::InvalidArgument);
    options.sizedTextures = {};
    options.textures = Span<const MaterialTextureExtent>(extents, 1);
    CHECK(EvaluateTestConstants(f.allocator, f.module, options, floats).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(floats.Size() == 0);
}

// NaN은 계산 방법과 관계없이 고정 bit다(CPU마다 기본 NaN의 부호가 다르다).
TEST(BakeMaterialConstants_CanonicalNan) {
    EvalFixture f;
    const IrValueId infinite = f.Binary(IrOp::Multiply, Scalar(f, 1, 1.0e38), Scalar(f, 2, 10.0));
    const IrValueId outputs[] = {f.Binary(IrOp::Subtract, infinite, infinite),
                                 f.Unary(IrOp::Sqrt, Scalar(f, 3, -1.0)), infinite};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(BakeMaterialLanes).IsOk());
    CHECK(f.Word(0, 0) == CanonicalNan);
    CHECK(f.Word(1, 0) == CanonicalNan);
    CHECK(Same(f.Value(2, 0), Infinity));
}

// 입력 위반: profile 행 255까지, 파라미터 표가 모자라면 CorruptData, 닿은 멤버가 있는데 float 수가
// 다르면 평가가 InvalidArgument(그 값 번호)이고 닿은 멤버가 없으면 보지 않는다.
TEST(BakeMaterialConstants_InputContracts) {
    EvalFixture f;
    const uint32 sign[] = {Bits(1.0f)};
    f.inputs.Set("TwoSidedSign", sign, 1, 1);
    const IrValueId outputs[] = {f.Unary(IrOp::Negate, Scalar(f, 1, 0.5)),
                                 f.Input("TwoSidedSign", IrFloat(1), IrFrequency::Pixel),
                                 f.Take(f.builder.SubsurfaceProfile(Guid{5, 1}))};
    REQUIRE(f.Build(outputs));

    Array<float> floats(f.allocator);
    TestConstantOptions options;
    options.profileRow = MaxProfileRow;
    CHECK(EvaluateTestConstants(f.allocator, f.module, options, floats).IsOk());
    options.profileRow = MaxProfileRow + 1;
    CHECK(EvaluateTestConstants(f.allocator, f.module, options, floats).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(floats.Size() == 0);

    MaterialArtifact program(f.allocator);
    Array<MaterialParameterInfo> parameters(f.allocator);
    REQUIRE(MakeTestConstants(f.allocator, f.module, program, parameters).IsOk());
    BakeMaterialConstantInputs inputs;
    CHECK(EvaluateBakeMaterialConstants(f.allocator, inputs, floats).Error() ==
          ErrorCode::InvalidArgument);
    inputs.program = &program;
    CHECK(EvaluateBakeMaterialConstants(f.allocator, inputs, floats).Error() ==
          ErrorCode::CorruptData);
    CHECK(floats.Size() == 0);

    const Span<const float> all = f.inputs.constants;
    f.inputs.constants = Span<const float>(all.Data(), all.Size() - 1);
    CHECK(f.Run(BakeMaterialLanes).Error() == ErrorCode::InvalidArgument);
    CHECK(f.evaluator.FailedValue() == f.outputs[0]);
    const IrValueId roots[] = {f.outputs[1]};
    REQUIRE(f.evaluator.Prepare(f.module, roots, f.table, f.options).IsOk());
    f.inputs.constants = {};
    CHECK(f.Run(BakeMaterialLanes).IsOk());
}

// 손상 모듈: 값보다 뒤 번호인 피연산자, 피연산자 수 초과, 범위 밖 결과를 거부한다(범위 밖을 읽지
// 않는다).
TEST(BakeMaterialConstants_DamagedModule) {
    constexpr uint32 Scenarios = 3;
    for (uint32 scenario = 0; scenario < Scenarios; ++scenario) {
        EvalFixture f;
        const IrValueId outputs[] = {f.Unary(IrOp::Negate, Scalar(f, 1, 0.5))};
        REQUIRE(f.BuildModule(outputs));
        const IrValueId negate = FirstOf(f.module, IrOp::Negate);
        REQUIRE(negate != NoIrValue);
        if (scenario == 0) {
            Damage(f.module, negate).operands[0] = negate;
        } else if (scenario == 1) {
            Damage(f.module, negate).operandCount = static_cast<uint8>(MaxIrOperands + 1);
        } else {
            const_cast<IrResult&>(f.module.Results()[0]).value =
                static_cast<IrValueId>(f.module.Values().Size());
        }

        MaterialConstants layout(f.allocator);
        CHECK(BuildMaterialConstants(f.module, layout).Error() == ErrorCode::InvalidArgument);
        MaterialArtifact program(f.allocator);
        Array<MaterialParameterInfo> parameters(f.allocator);
        CHECK(MakeTestConstants(f.allocator, f.module, program, parameters).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(f.Prepare().Error() == ErrorCode::InvalidArgument);
        CHECK(f.evaluator.FailedValue() == (scenario == 2 ? NoIrValue : negate));
    }
}

} // namespace bake_material_constant_tests_file
