// 머티리얼 해석기 단계 시험이다(Docs/Design/Ignis 14.9.2절 IG4a2b 시험 — CPU 단독): 정점·픽셀 단계
// 분리와 꼭짓점 공급, 보간 식, 픽셀 TexCoord(CustomizedUv 보간·없음·채널 8 이상·하네스 Supply),
// PixelNormal(Normal 결과·signedNormal), quad 미분, Pending 칸 mask, 라이브러리 서명·즉시값, 공급
// 호출 셋.
#include "../Private/Material/BakeMaterialEvalFunctions.h"
#include "../Private/Material/BakeMaterialNoise.h"
#include "../Private/Material/BakeMaterialStageReach.h"
#include "BakeMaterialEvalFixture.h"

#include <MaterialCompiler/MaterialIrLibrary.h>
#include <MaterialCompiler/MaterialIrParameter.h>
#include <MaterialSchema/MaterialDoubleSplit.h>

using namespace rocks;
namespace bake_material_evaluator_stage_tests_file {

using namespace rocks::bake_material;
using namespace rocks::bake_material_test;
using namespace rocks::material;

namespace {

constexpr uint32 Side = BakeMaterialGridSide;
// 꼭짓점 0·1·2와 꼭짓점 없음의 TexCoord 공급 값이다(칸 하나 — 블록마다 float2).
constexpr float CornerUvs[CornerSlots * 2] = {1.0f, 1.0f, 2.0f, 3.0f, 3.0f, 5.0f, 9.0f, 9.0f};
// 꼭짓점 0·1·2와 꼭짓점 없음의 VertexColor x 값이다(w는 늘 7 — 같은 꼭짓점 값).
constexpr float CornerColors[CornerSlots] = {10.0f, 20.0f, 30.0f, 100.0f};
constexpr float SameCornerValue = 7.0f;
constexpr uint32 ColorWidth = 4;

float B1(uint32 lane) noexcept {
    return static_cast<float>(lane % Side) / 8.0f;
}

float B2(uint32 lane) noexcept {
    return static_cast<float>(lane / Side) / 16.0f;
}

// 평가기 보간 식이다(v0 + b1 · (v1 − v0) + b2 · (v2 − v0), 이 순서).
float Interpolated(float v0, float v1, float v2, uint32 lane) noexcept {
    const float partial = v0 + B1(lane) * (v1 - v0);
    return partial + B2(lane) * (v2 - v0);
}

void FillBarycentrics(EvalFixture& f) noexcept {
    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        f.barycentrics[lane * 2] = B1(lane);
        f.barycentrics[lane * 2 + 1] = B2(lane);
    }
}

// 꼭짓점별 TexCoord·VertexColor 공급을 둔다.
struct CornerSupply {
    uint32 uvs[CornerSlots * 2] = {};
    uint32 colors[CornerSlots * ColorWidth] = {};

    void Install(TestInputs& inputs) noexcept {
        for (uint32 slot = 0; slot < CornerSlots; ++slot) {
            uvs[slot * 2] = Bits(CornerUvs[slot * 2]);
            uvs[slot * 2 + 1] = Bits(CornerUvs[slot * 2 + 1]);
            colors[slot * ColorWidth] = Bits(CornerColors[slot]);
            colors[slot * ColorWidth + 3] = Bits(SameCornerValue);
        }

        inputs.Set("TexCoord", uvs, 2, 1, true);
        inputs.Set("VertexColor", colors, ColorWidth, 1, true);
    }
};

// 칸마다 float 하나인 Pixel 입력(TwoSidedSign)을 둔다.
struct LaneFloats {
    uint32 words[BakeMaterialLanes] = {};

    template <typename Function>
    void Install(TestInputs& inputs, Function function) noexcept {
        for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
            words[lane] = Bits(function(lane));
        }

        inputs.Set("TwoSidedSign", words, 1, BakeMaterialLanes);
    }
};

// module에서 형이 type인 Pending 값 번호다.
IrValueId FindPending(const IrModule& module, IrType type) noexcept {
    const Span<const IrValue> values = module.Values();
    for (usize index = 0; index < values.Size(); ++index) {
        if (values[index].op == IrOp::Pending && values[index].type == type) {
            return static_cast<IrValueId>(index);
        }
    }

    return NoIrValue;
}

uint64 Lane(uint32 lane) noexcept {
    return uint64{1} << lane;
}

} // namespace

// 단계: 같은 TexCoord(0)를 비선형 CustomizedUv0(정점)과 R0(픽셀)이 함께 쓴다. 정점 값은 꼭짓점 공급
// 값이고(corner 0–2), 픽셀 값은 보간이다. VertexColor는 두 단계에서 따로 공급을 부른다.
TEST(BakeMaterialEvaluatorStage_VertexAndPixelStages) {
    EvalFixture f;
    CornerSupply supply;
    supply.Install(f.inputs);
    FillBarycentrics(f);
    const IrValueId uv = f.TexCoord(f.UInt(0));
    f.Extra(IrEntry::Vertex, "CustomizedUv0", f.Binary(IrOp::Multiply, uv, uv));
    const IrValueId color = f.Input("VertexColor", IrFloat(4), IrFrequency::Vertex);
    const uint8 x[] = {0};
    const uint8 w[] = {3};
    const IrValueId red = f.Swizzle(color, x);
    const IrValueId outputs[] = {uv, f.Binary(IrOp::Add, f.Take(f.builder.Interpolate(red)), red),
                                 f.Take(f.builder.Interpolate(uv)),
                                 f.Take(f.builder.Interpolate(f.Swizzle(color, w)))};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(BakeMaterialLanes).IsOk());

    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        for (uint32 component = 0; component < 2; ++component) {
            const float v0 = CornerUvs[component];
            const float v1 = CornerUvs[2 + component];
            const float v2 = CornerUvs[4 + component];
            CHECK(Same(f.Value(0, lane, component), Interpolated(v0 * v0, v1 * v1, v2 * v2, lane)));
            CHECK(Same(f.Value(2, lane, component), Interpolated(v0, v1, v2, lane)));
        }

        const float color0 = CornerColors[0];
        CHECK(Same(f.Value(1, lane), Interpolated(color0, CornerColors[1], CornerColors[2], lane) +
                                         CornerColors[NoCornerSlot]));
        // 세 꼭짓점 값이 같으면 결과도 그 값이다.
        CHECK(Same(f.Value(3, lane), SameCornerValue));
    }

    // 정점 단계는 꼭짓점마다 한 번, 픽셀 TexCoord는 공급을 부르지 않는다.
    for (uint32 corner = 0; corner < BakeMaterialCorners; ++corner) {
        CHECK(f.inputs.Calls("TexCoord", corner) == 1u);
        CHECK(f.inputs.Calls("VertexColor", corner) == 1u);
    }

    CHECK(f.inputs.Calls("TexCoord", NoCornerSlot) == 0u);
    CHECK(f.inputs.Calls("VertexColor", NoCornerSlot) == 1u);

    // 정점 묶음: 정점 단계 한 번(꼭짓점 없음), 보간은 그 정점 값이다.
    f.inputs.ResetCalls();
    REQUIRE(f.Run(3, BakeMaterialBatchKind::Vertex).IsOk());
    const float none = CornerUvs[NoCornerSlot * 2];
    for (uint32 lane = 0; lane < 3; ++lane) {
        CHECK(Same(f.Value(0, lane, 0), none * none));
        CHECK(Same(f.Value(1, lane), CornerColors[NoCornerSlot] * 2.0f));
        CHECK(Same(f.Value(2, lane, 1), none));
    }

    CHECK(f.inputs.Calls("TexCoord") == 1u);
    CHECK(f.inputs.Calls("TexCoord", NoCornerSlot) == 1u);

    // 정점 단계가 닿는 격자 묶음은 무게중심이 있어야 한다.
    CHECK(f.Run(BakeMaterialLanes, BakeMaterialBatchKind::Grid, false).Error() ==
          ErrorCode::InvalidArgument);
}

// 정점 단계 Branch가 꼭짓점마다 다른 쪽을 고른다.
TEST(BakeMaterialEvaluatorStage_VertexBranchPerCorner) {
    EvalFixture f;
    CornerSupply supply;
    supply.Install(f.inputs);
    FillBarycentrics(f);
    const IrValueId uv = f.TexCoord(f.UInt(0));
    const uint8 x[] = {0};
    const IrValueId condition = f.Binary(IrOp::GreaterThan, f.Swizzle(uv, x), f.Float(1.5f));
    const IrValueId doubled =
        f.Binary(IrOp::Multiply, uv, f.Take(f.builder.Splat(f.Float(2.0f), 2)));
    f.Extra(IrEntry::Vertex, "CustomizedUv0", f.Take(f.builder.Branch(condition, uv, doubled)));
    const IrValueId outputs[] = {uv};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(BakeMaterialLanes).IsOk());

    // 꼭짓점 0 (1, 1)은 거짓 쪽 (2, 2), 꼭짓점 1·2는 참 쪽 그대로다.
    const float corners[3][2] = {{2.0f, 2.0f}, {2.0f, 3.0f}, {3.0f, 5.0f}};
    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        for (uint32 component = 0; component < 2; ++component) {
            CHECK(Same(f.Value(0, lane, component),
                       Interpolated(corners[0][component], corners[1][component],
                                    corners[2][component], lane)));
        }
    }
}

// 정점 닿음의 빈도 Pixel 값(미분·PixelNormal)과 CustomizedUv 번호 불연속은 계약 위반이다.
TEST(BakeMaterialEvaluatorStage_StageContracts) {
    {
        EvalFixture f;
        const IrValueId uv = f.TexCoord(f.UInt(0));
        const IrValueId derivative = f.Unary(IrOp::Ddx, uv);
        f.Extra(IrEntry::Vertex, "CustomizedUv0", derivative);
        const IrValueId outputs[] = {uv};
        REQUIRE(f.BuildModule(outputs));
        CHECK(f.Prepare().Error() == ErrorCode::InvalidArgument);
        REQUIRE(f.evaluator.FailedValue() != NoIrValue);
        CHECK(f.module.Values()[f.evaluator.FailedValue()].op == IrOp::Ddx);
    }

    {
        EvalFixture f;
        const IrValueId normal = f.Input("PixelNormal", IrFloat(3), IrFrequency::Pixel);
        const uint8 xy[] = {0, 1};
        f.Extra(IrEntry::Vertex, "CustomizedUv0", f.Swizzle(normal, xy));
        const IrValueId outputs[] = {f.TexCoord(f.UInt(0))};
        REQUIRE(f.BuildModule(outputs));
        CHECK(f.Prepare().Error() == ErrorCode::InvalidArgument);
        REQUIRE(f.evaluator.FailedValue() != NoIrValue);
        CHECK(f.module.Values()[f.evaluator.FailedValue()].frequency == IrFrequency::Pixel);
    }

    {
        EvalFixture f;
        const IrValueId uv = f.TexCoord(f.UInt(0));
        f.Extra(IrEntry::Vertex, "CustomizedUv0", uv);
        f.Extra(IrEntry::Vertex, "CustomizedUv2", uv);
        const IrValueId outputs[] = {uv};
        REQUIRE(f.BuildModule(outputs));
        CHECK(f.Prepare().Error() == ErrorCode::InvalidArgument);
        CHECK(f.evaluator.FailedValue() == NoIrValue);
    }

    // 픽셀 닿음은 Interpolate에서 멈춰도 피연산자 수·번호는 검사한다(표시만 하지 않는다).
    IrValue values[2];
    values[1].op = IrOp::Interpolate;
    values[1].type = IrFloat(1);
    values[1].operandCount = 1;
    values[1].operands[0] = 0;
    uint8 marks[2] = {0, 1};
    CHECK(PropagateBakeMaterialReach(Span<const IrValue>(values, 2), Span<uint8>(marks, 2), true) ==
          NoIrValue);
    CHECK(marks[0] == 0);
    CHECK(PropagateBakeMaterialReach(Span<const IrValue>(values, 2), Span<uint8>(marks, 2),
                                     false) == NoIrValue);
    CHECK(marks[0] == 1);
    values[1].operands[0] = 1;
    marks[0] = 0;
    CHECK(PropagateBakeMaterialReach(Span<const IrValue>(values, 2), Span<uint8>(marks, 2), true) ==
          1u);
    values[1].operandCount = 0;
    CHECK(PropagateBakeMaterialReach(Span<const IrValue>(values, 2), Span<uint8>(marks, 2), true) ==
          1u);
}

// 픽셀 TexCoord: 칸마다 다른 채널(상수가 아님 — CustomizedUv 결과를 모두 정점 루트로), 결과가 있는
// 채널은 보간 값, 없는 채널·8 이상은 (0, 0)이다. 하네스 선택 Supply면 공급 값이고 CustomizedUv
// 결과는 정점 루트가 아니다(정점 단계 없음 — barycentrics 없이도 평가한다).
TEST(BakeMaterialEvaluatorStage_PixelTexCoordChannels) {
    const BakeMaterialTexCoordSource sources[] = {BakeMaterialTexCoordSource::Interpolated,
                                                  BakeMaterialTexCoordSource::Supply};
    for (const BakeMaterialTexCoordSource source : sources) {
        EvalFixture f;
        f.options.pixelTexCoordSource = source;
        CornerSupply supply;
        supply.Install(f.inputs);
        FillBarycentrics(f);
        const float channels[] = {0.0f, 1.0f, 2.0f, 9.0f};
        LaneFloats lanes;
        lanes.Install(f.inputs, [&](uint32 lane) noexcept { return channels[lane % 4]; });
        const IrValueId uv = f.TexCoord(f.UInt(0));
        const float constant[] = {5.0f, 6.0f};
        f.Extra(IrEntry::Vertex, "CustomizedUv0", uv);
        f.Extra(IrEntry::Vertex, "CustomizedUv1", f.Take(f.builder.FloatConstant(constant)));
        const IrValueId channel = f.Take(f.builder.Convert(
            f.Input("TwoSidedSign", IrFloat(1), IrFrequency::Pixel), IrScalar::UInt));
        const IrValueId outputs[] = {f.TexCoord(channel)};
        REQUIRE(f.Build(outputs));
        const bool supplied = source == BakeMaterialTexCoordSource::Supply;
        REQUIRE(f.Run(BakeMaterialLanes, BakeMaterialBatchKind::Grid, !supplied).IsOk());

        for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
            for (uint32 component = 0; component < 2; ++component) {
                float expected = 0.0f;
                if (source == BakeMaterialTexCoordSource::Supply) {
                    expected = CornerUvs[NoCornerSlot * 2 + component];
                } else if (lane % 4 == 0) {
                    expected = Interpolated(CornerUvs[component], CornerUvs[2 + component],
                                            CornerUvs[4 + component], lane);
                } else if (lane % 4 == 1) {
                    expected = constant[component];
                }

                CHECK(Same(f.Value(0, lane, component), expected));
            }
        }

        // Interpolated면 정점 단계 TexCoord(0)를 꼭짓점마다 공급하고, Supply면 정점 단계가 없어
        // 픽셀 TexCoord만 공급한다.
        CHECK(f.inputs.Calls("TexCoord", 0) == (supplied ? 0u : 1u));
        CHECK(f.inputs.Calls("TexCoord", NoCornerSlot) == (supplied ? 1u : 0u));
    }
}

// PixelNormal: Normal 결과가 있으면 그 값(× TwoSidedSign — signedNormal), 없으면 (0, 0, 1)이다.
// 공급을 부르지 않는다. PixelNormal이 닿지 않으면 Normal 결과를 평가하지 않는다.
TEST(BakeMaterialEvaluatorStage_PixelNormal) {
    const bool signs[] = {false, true};
    for (const bool hasNormal : signs) {
        for (const bool signedNormal : signs) {
            EvalFixture f;
            f.options.signedNormal = signedNormal;
            LaneFloats sign;
            sign.Install(f.inputs,
                         [](uint32 lane) noexcept { return lane % 2 == 0 ? -1.0f : 1.0f; });
            uint32 position[BakeMaterialLanes * 3] = {};
            for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
                position[lane * 3] = Bits(static_cast<float>(lane));
                position[lane * 3 + 1] = Bits(-static_cast<float>(lane));
                position[lane * 3 + 2] = Bits(2.0f);
            }

            f.inputs.Set("LocalPosition", position, 3, BakeMaterialLanes);
            // 공급 PixelNormal은 다른 값이다(평가기가 공급을 부르면 값과 호출 수가 어긋난다).
            uint32 supplied[3] = {Bits(7.0f), Bits(7.0f), Bits(7.0f)};
            f.inputs.Set("PixelNormal", supplied, 3, 1);
            const IrValueId local = f.Input("LocalPosition", IrFloat(3), IrFrequency::Pixel);
            if (hasNormal) {
                f.Extra(IrEntry::Normal, "Normal", local);
            }

            const IrValueId outputs[] = {f.Input("PixelNormal", IrFloat(3), IrFrequency::Pixel)};
            REQUIRE(f.Build(outputs));
            REQUIRE(f.Run(BakeMaterialLanes).IsOk());

            for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
                const float base[] = {hasNormal ? static_cast<float>(lane) : 0.0f,
                                      hasNormal ? -static_cast<float>(lane) : 0.0f,
                                      hasNormal ? 2.0f : 1.0f};
                const float factor = signedNormal ? (lane % 2 == 0 ? -1.0f : 1.0f) : 1.0f;
                for (uint32 component = 0; component < 3; ++component) {
                    const float expected =
                        signedNormal ? base[component] * factor : base[component];
                    CHECK(Same(f.Value(0, lane, component), expected));
                }
            }

            CHECK(f.inputs.Calls("PixelNormal") == 0u);
            CHECK(f.inputs.Calls("LocalPosition") == (hasNormal ? 1u : 0u));
            CHECK(f.inputs.Calls("TwoSidedSign") == (signedNormal ? 1u : 0u));
        }
    }

    // PixelNormal이 닿지 않으면 Normal 결과는 평가하지 않는다(공급이 있어도 부르지 않는다).
    EvalFixture f;
    LaneFloats sign;
    sign.Install(f.inputs, [](uint32) noexcept { return 1.0f; });
    uint32 local[3] = {Bits(1.0f), Bits(2.0f), Bits(3.0f)};
    f.inputs.Set("LocalPosition", local, 3, 1);
    f.Extra(IrEntry::Normal, "Normal", f.Input("LocalPosition", IrFloat(3), IrFrequency::Pixel));
    const IrValueId outputs[] = {f.Input("TwoSidedSign", IrFloat(1), IrFrequency::Pixel)};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(BakeMaterialLanes).IsOk());
    CHECK(f.inputs.Calls("LocalPosition") == 0u);
}

// 미분: 격자 묶음 quad의 fine 차분(선형·비선형, quad 경계), 좁은 유한 값 0·좁은 inf NaN, 정점 묶음
// 0.
TEST(BakeMaterialEvaluatorStage_Derivatives) {
    EvalFixture f;
    const auto value = [](uint32 lane) noexcept {
        const float x = static_cast<float>(lane % Side);
        const float y = static_cast<float>(lane / Side);
        return 0.5f * x + y * y * x;
    };
    LaneFloats lanes;
    lanes.Install(f.inputs, value);
    const uint32 time[] = {Bits(7.5f)};
    f.inputs.Set("Time", time, 1, 1);
    const IrValueId v = f.Input("TwoSidedSign", IrFloat(1), IrFrequency::Pixel);
    const IrValueId t = f.Input("Time", IrFloat(1), IrFrequency::Uniform);
    const IrValueId infinite = f.Binary(IrOp::Divide, t, f.Float(0.0f));
    const IrValueId outputs[] = {f.Unary(IrOp::Ddx, v), f.Unary(IrOp::Ddy, v),
                                 f.Unary(IrOp::Ddx, t), f.Unary(IrOp::Ddy, infinite)};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(BakeMaterialLanes).IsOk());

    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        const uint32 x = lane % Side;
        const uint32 y = lane / Side;
        const float ddx = value(y * Side + (x | 1u)) - value(y * Side + (x & ~1u));
        const float ddy = value((y | 1u) * Side + x) - value((y & ~1u) * Side + x);
        CHECK(Same(f.Value(0, lane), ddx));
        CHECK(Same(f.Value(1, lane), ddy));
        // 좁은 피연산자도 같은 식이다: 유한 값은 0, inf는 inf − inf = NaN.
        CHECK(Same(f.Value(2, lane), 0.0f));
        CHECK(f.Value(3, lane) != f.Value(3, lane));
    }

    // x로 선형인 행은 Ddx가 행 안에서 같고(0.5 + y²), Ddy는 quad 행 쌍마다 다르다(fine 차분 — 행
    // 0·1은 같은 quad, 행 2·3은 다음 quad).
    CHECK(Same(f.Value(0, 3 * Side + 1), 9.5f) && Same(f.Value(0, 3 * Side + 6), 9.5f));
    CHECK(Same(f.Value(1, 0 * Side + 1), f.Value(1, 1 * Side + 1)));
    CHECK(Same(f.Value(1, 1 * Side + 1), 1.0f) && Same(f.Value(1, 2 * Side + 1), 5.0f));

    REQUIRE(f.Run(8, BakeMaterialBatchKind::Vertex).IsOk());
    for (uint32 lane = 0; lane < 8; ++lane) {
        CHECK(Same(f.Value(0, lane), 0.0f));
        CHECK(Same(f.Value(1, lane), 0.0f));
    }

    CHECK(Same(f.Value(2, 0), 0.0f));
    CHECK(Same(f.Value(3, 0), 0.0f));
}

// Pending: 담는 칸이 고르면 계약 위반(FailedValue는 그 Pending), 고르지 않거나 담지 않는 칸만
// 고르면 진단 없이 형별 0이다. 벡터 조건은 한 성분이라도 고르면 넣는다.
TEST(BakeMaterialEvaluatorStage_PendingChosenLanes) {
    const auto positive = [](uint32 lane) noexcept { return lane < 32 ? 1.0f : -1.0f; };
    {
        EvalFixture f;
        LaneFloats lanes;
        lanes.Install(f.inputs, positive);
        const IrValueId x = f.Input("TwoSidedSign", IrFloat(1), IrFrequency::Pixel);
        const IrValueId pending =
            f.Take(f.builder.Pending(IrFloat(1), IrPendingKind::UnknownNode, 0, Guid{7, 1}));
        const IrValueId condition = f.Binary(IrOp::GreaterThan, x, f.Float(0.0f));
        const IrValueId outputs[] = {f.Take(f.builder.Select(condition, pending, x))};
        REQUIRE(f.Build(outputs));
        CHECK(f.Run(BakeMaterialLanes).Error() == ErrorCode::InvalidArgument);
        CHECK(f.evaluator.FailedValue() == FindPending(f.module, IrFloat(1)));

        // 고른 칸(0–31)을 담지 않으면 진단 없이 형별 0이다.
        f.resultLanes = ~uint64{0} << 32;
        REQUIRE(f.Run(BakeMaterialLanes).IsOk());
        CHECK(Same(f.Value(0, 0), 0.0f));
        CHECK(Same(f.Value(0, 40), -1.0f));
    }

    {
        // 벡터 조건: 칸 5의 성분 1만 Pending 쪽이다.
        EvalFixture f;
        uint32 position[BakeMaterialLanes * 3] = {};
        for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
            position[lane * 3] = Bits(1.0f);
            position[lane * 3 + 1] = Bits(lane == 5 ? -1.0f : 1.0f);
            position[lane * 3 + 2] = Bits(1.0f);
        }

        f.inputs.Set("LocalPosition", position, 3, BakeMaterialLanes);
        const IrValueId local = f.Input("LocalPosition", IrFloat(3), IrFrequency::Pixel);
        const IrValueId pending =
            f.Take(f.builder.Pending(IrFloat(3), IrPendingKind::UnknownNode, 0, Guid{7, 2}));
        const IrValueId zero = f.Take(f.builder.Splat(f.Float(0.0f), 3));
        const IrValueId condition = f.Binary(IrOp::LessThan, local, zero);
        const IrValueId outputs[] = {f.Take(f.builder.Select(condition, pending, local))};
        REQUIRE(f.Build(outputs));
        f.resultLanes = Lane(5);
        CHECK(f.Run(BakeMaterialLanes).Error() == ErrorCode::InvalidArgument);
        CHECK(f.evaluator.FailedValue() == FindPending(f.module, IrFloat(3)));
        f.resultLanes = ~Lane(5);
        CHECK(f.Run(BakeMaterialLanes).IsOk());
    }

    {
        // 두 Pending: 담는 칸에 닿는 쪽, 둘 다면 번호가 작은 쪽이다.
        EvalFixture f;
        LaneFloats lanes;
        lanes.Install(f.inputs, positive);
        const IrValueId x = f.Input("TwoSidedSign", IrFloat(1), IrFrequency::Pixel);
        const IrValueId first =
            f.Take(f.builder.Pending(IrFloat(1), IrPendingKind::UnknownNode, 0, Guid{7, 3}));
        const IrValueId wide =
            f.Take(f.builder.Pending(IrFloat(2), IrPendingKind::UnknownNode, 0, Guid{7, 4}));
        const uint8 component[] = {0};
        const IrValueId second = f.Swizzle(wide, component);
        const IrValueId condition = f.Binary(IrOp::GreaterThan, x, f.Float(0.0f));
        const IrValueId outputs[] = {f.Take(f.builder.Select(condition, first, x)),
                                     f.Take(f.builder.Select(condition, x, second))};
        REQUIRE(f.Build(outputs));
        const IrValueId firstId = FindPending(f.module, IrFloat(1));
        const IrValueId secondId = FindPending(f.module, IrFloat(2));
        f.resultLanes = Lane(40);
        CHECK(f.Run(BakeMaterialLanes).Error() == ErrorCode::InvalidArgument);
        CHECK(f.evaluator.FailedValue() == secondId);
        f.resultLanes = Lane(3) | Lane(40);
        CHECK(f.Run(BakeMaterialLanes).Error() == ErrorCode::InvalidArgument);
        CHECK(f.evaluator.FailedValue() == (firstId < secondId ? firstId : secondId));
    }
}

// Pending mask가 PixelNormal(Normal 결과)·TexCoord 채널·미분(quad 네 칸)을 거친다.
TEST(BakeMaterialEvaluatorStage_PendingMaskPaths) {
    const auto onlyLaneOne = [](uint32 lane) noexcept { return lane == 1 ? 1.0f : -1.0f; };
    {
        EvalFixture f;
        LaneFloats lanes;
        lanes.Install(f.inputs, onlyLaneOne);
        uint32 position[BakeMaterialLanes * 3] = {};
        f.inputs.Set("LocalPosition", position, 3, BakeMaterialLanes);
        const IrValueId x = f.Input("TwoSidedSign", IrFloat(1), IrFrequency::Pixel);
        const IrValueId pending =
            f.Take(f.builder.Pending(IrFloat(3), IrPendingKind::UnknownNode, 0, Guid{8, 1}));
        const IrValueId condition = f.Binary(IrOp::GreaterThan, x, f.Float(0.0f));
        f.Extra(IrEntry::Normal, "Normal",
                f.Take(f.builder.Select(condition, pending,
                                        f.Input("LocalPosition", IrFloat(3), IrFrequency::Pixel))));
        const IrValueId outputs[] = {f.Input("PixelNormal", IrFloat(3), IrFrequency::Pixel)};
        REQUIRE(f.Build(outputs));
        CHECK(f.Run(BakeMaterialLanes).Error() == ErrorCode::InvalidArgument);
        CHECK(f.evaluator.FailedValue() == FindPending(f.module, IrFloat(3)));
        f.resultLanes = ~Lane(1);
        CHECK(f.Run(BakeMaterialLanes).IsOk());
    }

    {
        EvalFixture f;
        CornerSupply supply;
        supply.Install(f.inputs);
        FillBarycentrics(f);
        LaneFloats lanes;
        lanes.Install(f.inputs, onlyLaneOne);
        const IrValueId x = f.Input("TwoSidedSign", IrFloat(1), IrFrequency::Pixel);
        const IrValueId pending =
            f.Take(f.builder.Pending(IrUInt(1), IrPendingKind::UnknownNode, 0, Guid{8, 2}));
        const IrValueId condition = f.Binary(IrOp::GreaterThan, x, f.Float(0.0f));
        const IrValueId channel = f.Take(f.builder.Select(condition, pending, f.UInt(0)));
        f.Extra(IrEntry::Vertex, "CustomizedUv0", f.TexCoord(f.UInt(0)));
        const IrValueId outputs[] = {f.TexCoord(channel)};
        REQUIRE(f.Build(outputs));
        f.resultLanes = Lane(1);
        CHECK(f.Run(BakeMaterialLanes).Error() == ErrorCode::InvalidArgument);
        f.resultLanes = ~Lane(1);
        CHECK(f.Run(BakeMaterialLanes).IsOk());
    }

    const bool derivatives[] = {false, true};
    for (const bool derivative : derivatives) {
        EvalFixture f;
        LaneFloats lanes;
        lanes.Install(f.inputs, onlyLaneOne);
        const IrValueId x = f.Input("TwoSidedSign", IrFloat(1), IrFrequency::Pixel);
        const IrValueId pending =
            f.Take(f.builder.Pending(IrFloat(1), IrPendingKind::UnknownNode, 0, Guid{8, 3}));
        const IrValueId condition = f.Binary(IrOp::GreaterThan, x, f.Float(0.0f));
        const IrValueId chosen = f.Take(f.builder.Select(condition, pending, x));
        const IrValueId outputs[] = {derivative ? f.Unary(IrOp::Ddx, chosen) : chosen};
        REQUIRE(f.Build(outputs));
        // 칸 0만 담는다: 미분은 quad 이웃(칸 1)의 Pending을 읽는다.
        f.resultLanes = Lane(0);
        const Result<void> run = f.Run(BakeMaterialLanes);
        CHECK(run.IsOk() == !derivative);
    }
}

// 라이브러리 서명 대조(Prepare가 부른다)와 즉시값 해석(원문 LibraryCall 배치), 기본 분기.
TEST(BakeMaterialEvaluatorStage_Library) {
    IrValue values[5];
    values[0].type = IrFloat(3);
    values[1].type = IrFloat(1);
    values[2].type = IrDouble(3);
    values[3].type = IrFloat(2);
    IrValue& call = values[4];
    call.op = IrOp::Library;
    call.immediate[0] = static_cast<uint64>(IrLibraryFunction::Noise);
    call.type = IrFloat(1);
    call.operandCount = 2;
    call.operands[0] = 0;
    call.operands[1] = 1;
    const Span<const IrValue> table(values, 5);
    CHECK(LibrarySignatureMatches(table, call));
    call.operands[0] = 2;
    CHECK(LibrarySignatureMatches(table, call));
    call.operands[0] = 3;
    CHECK(!LibrarySignatureMatches(table, call));
    call.operands[0] = 0;
    call.type = IrFloat(4);
    CHECK(!LibrarySignatureMatches(table, call));
    call.immediate[0] = static_cast<uint64>(IrLibraryFunction::VectorNoise);
    call.operandCount = 1;
    CHECK(LibrarySignatureMatches(table, call));
    call.operands[0] = 2;
    CHECK(!LibrarySignatureMatches(table, call));
    call.immediate[0] = IrLibraryFunctionCount;
    CHECK(!LibrarySignatureMatches(table, call));

    EvalFixture f;
    uint32 position[BakeMaterialLanes * 3] = {};
    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        position[lane * 3] = Bits(0.37f * static_cast<float>(lane) - 3.0f);
        position[lane * 3 + 1] = Bits(1.25f);
        position[lane * 3 + 2] = Bits(-0.5f * static_cast<float>(lane % 5));
    }

    f.inputs.Set("LocalPosition", position, 3, BakeMaterialLanes);
    const IrValueId p = f.Input("LocalPosition", IrFloat(3), IrFrequency::Pixel);
    const IrValueId filter = f.Float(0.25f);
    const auto word = [](float x) noexcept { return static_cast<uint64>(Bits(x)); };
    const uint64 noise[] = {
        1u | (uint64{2} << IrLibraryQualityShift) | (uint64{1} << IrLibraryNoiseTurbulenceShift) |
            (uint64{1} << IrLibraryNoiseTilingShift) | (uint64{3} << IrLibraryNoiseLevelsShift) |
            (uint64{64} << IrLibraryHighWordShift),
        word(2.0f) | (word(2.5f) << IrLibraryHighWordShift),
        word(-1.0f) | (word(3.0f) << IrLibraryHighWordShift)};
    // 함수 번호 9는 원문 switch의 기본 분기다(turbulence 거짓 — lerp(min, max, 0.5)).
    const uint64 fallback[] = {9u | (uint64{1} << IrLibraryNoiseLevelsShift), word(1.0f),
                               word(-1.0f) | (word(3.0f) << IrLibraryHighWordShift)};
    const uint64 vector[] = {2u | (uint64{1} << IrLibraryQualityShift) |
                             (uint64{1} << IrLibraryVectorNoiseTilingShift) |
                             (uint64{32} << IrLibraryHighWordShift)};
    const IrValueId arguments[] = {p, filter};
    const IrValueId vectorArguments[] = {p};
    const IrValueId outputs[] = {
        f.Take(f.builder.Library(static_cast<uint32>(IrLibraryFunction::Noise), noise, IrFloat(1),
                                 arguments)),
        f.Take(f.builder.Library(static_cast<uint32>(IrLibraryFunction::Noise), fallback,
                                 IrFloat(1), arguments)),
        f.Take(f.builder.Library(static_cast<uint32>(IrLibraryFunction::VectorNoise), vector,
                                 IrFloat(4), vectorArguments))};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(BakeMaterialLanes).IsOk());

    bake_material_noise::BakeMaterialNoiseSettings settings;
    settings.function = 1;
    settings.quality = 2;
    settings.turbulence = true;
    settings.tiling = true;
    settings.levels = 3;
    settings.repeatSize = 64.0f;
    settings.scale = 2.0f;
    settings.levelScale = 2.5f;
    settings.outputMin = -1.0f;
    settings.outputMax = 3.0f;
    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        const bake_material_noise::NoiseFloat3 at{FloatOf(position[lane * 3]),
                                                  FloatOf(position[lane * 3 + 1]),
                                                  FloatOf(position[lane * 3 + 2])};
        CHECK(Same(f.Value(0, lane), bake_material_noise::BakeMaterialNoise(at, 0.25f, settings)));
        CHECK(Same(f.Value(1, lane), 1.0f));
        const bake_material_noise::NoiseFloat4 expected =
            bake_material_noise::BakeMaterialVectorNoise(at, 1, 2, true, 32.0f);
        CHECK(Same(f.Value(2, lane, 0), expected.x) && Same(f.Value(2, lane, 1), expected.y) &&
              Same(f.Value(2, lane, 2), expected.z) && Same(f.Value(2, lane, 3), expected.w));
    }

    // Double3 위치(LWC — 칸마다 tile·offset 두 word)는 tile 안 오프셋으로 낮춘 판과 같다. 홀수 칸은
    // tile 1 + 큰 음수 offset이라 정규화한다.
    EvalFixture d;
    constexpr uint32 DoubleWords = 6;
    constexpr float FarOffset = -2097150.0f;
    uint32 world[BakeMaterialLanes * DoubleWords] = {};
    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        const float tile = static_cast<float>(lane % 2);
        const float base = 0.37f * static_cast<float>(lane) - 3.0f;
        const float offsets[] = {lane % 2 == 1 ? FarOffset + base : base, 1.25f,
                                 -0.5f * static_cast<float>(lane % 5)};
        for (uint32 component = 0; component < 3; ++component) {
            world[lane * DoubleWords + component * 2] = Bits(component == 0 ? tile : 0.0f);
            world[lane * DoubleWords + component * 2 + 1] = Bits(offsets[component]);
        }
    }

    d.inputs.Set("WorldPosition", world, DoubleWords, BakeMaterialLanes);
    const IrValueId doubleArguments[] = {d.Input("WorldPosition", IrDouble(3), IrFrequency::Pixel),
                                         d.Float(0.25f)};
    const IrValueId doubleOutputs[] = {d.Take(d.builder.Library(
        static_cast<uint32>(IrLibraryFunction::Noise), noise, IrFloat(1), doubleArguments))};
    REQUIRE(d.Build(doubleOutputs));
    REQUIRE(d.Run(BakeMaterialLanes).IsOk());
    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        material::MaterialDoubleParts parts[3];
        for (uint32 component = 0; component < 3; ++component) {
            parts[component].tile = FloatOf(world[lane * DoubleWords + component * 2]);
            parts[component].offset = FloatOf(world[lane * DoubleWords + component * 2 + 1]);
        }

        CHECK(Same(d.Value(0, lane),
                   bake_material_noise::BakeMaterialNoiseDouble(parts, 0.25f, settings)));
    }
}

// 공급 호출 셋: 파라미터(Scalar·Vector·DoubleVector — Double은 공급이 tile·offset으로 나눈다),
// 컬렉션, profile 행(float(row) / 255).
TEST(BakeMaterialEvaluatorStage_SupplyCalls) {
    EvalFixture f;
    IrParameter scalar;
    scalar.id = Guid{3, 1};
    scalar.defaults[0] = 0.75;
    IrParameter vector;
    vector.id = Guid{3, 2};
    vector.kind = IrParameterKind::Vector;
    vector.type = IrFloat(4);
    const double vectorDefaults[] = {1.0, 2.0, 3.0, 4.0};
    IrParameter position;
    position.id = Guid{3, 3};
    position.kind = IrParameterKind::DoubleVector;
    position.type = IrDouble(4);
    const double positionDefaults[] = {1.0e7 + 0.5, -3.0, 4194304.25, 0.0};
    for (uint32 component = 0; component < 4; ++component) {
        vector.defaults[component] = vectorDefaults[component];
        position.defaults[component] = positionDefaults[component];
    }

    constexpr uint32 ProfileRow = 51;
    const IrValueId outputs[] = {
        f.Take(f.builder.Parameter(scalar)), f.Take(f.builder.Parameter(vector)),
        f.Take(f.builder.Parameter(position)), f.Take(f.builder.CollectionValue(Guid{4, 1}, 2, 5)),
        f.Take(f.builder.SubsurfaceProfile(Guid{5, ProfileRow}))};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(BakeMaterialLanes).IsOk());

    CHECK(Same(f.Value(0, 0), 0.75f));
    for (uint32 component = 0; component < 4; ++component) {
        CHECK(Same(f.Value(1, 0, component), static_cast<float>(vectorDefaults[component])));
        const MaterialDoubleParts parts = SplitMaterialDouble(positionDefaults[component]);
        CHECK(Same(f.Value(2, 0, component * 2), parts.tile));
        CHECK(Same(f.Value(2, 0, component * 2 + 1), parts.offset));
    }

    const float collection[] = {2.0f, 5.0f, 0.0f, 1.0f};
    for (uint32 component = 0; component < 4; ++component) {
        CHECK(Same(f.Value(3, 0, component), collection[component]));
    }

    CHECK(Same(f.Value(4, 0), static_cast<float>(ProfileRow) / 255.0f));
    CHECK(!f.Out(0).wide && !f.Out(3).wide && !f.Out(4).wide);
    CHECK(f.inputs.parameterCalls == 3u);
    CHECK(f.inputs.collectionCalls == 1u);
    CHECK(f.inputs.profileCalls == 1u);

    // 255 넘는 profile 행은 공급 계약 위반이다(GBuffer 8 bit 칸 — 1을 넘기지 않는다).
    EvalFixture wide;
    wide.inputs.unmaskedProfileRow = true;
    constexpr uint32 WideRow = 256;
    const IrValueId profiles[] = {wide.Take(wide.builder.SubsurfaceProfile(Guid{5, WideRow}))};
    REQUIRE(wide.Build(profiles));
    CHECK(wide.Run(BakeMaterialLanes).Error() == ErrorCode::InvalidArgument);
}

} // namespace bake_material_evaluator_stage_tests_file
