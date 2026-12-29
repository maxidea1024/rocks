#include "../Private/PlumePortRandom.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <PlumeVm/PlumeVmDataSetBinding.h>
#include <PlumeVm/PlumeVmExecution.h>
#include <PlumeVm/PlumeVmExternal.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <PlumeVm/PlumeVmProgramBuilder.h>
#include <TestSupport/Test.h>

// 포트 공용 난수 helper 시험이다(Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md
// 9.20.6절 — UE FNDIRandomHelper): 결정 Rand3 golden(UE 식을 Python으로 계산한 24 bit 값), 부를
// 때마다 행 카운터 하나, 비결정 난수는 Random01(row, k)이고 카운터를 쓰지 않음, 정수·실수 범위와
// 무게중심, 넓은 정수 범위(넘침 없음)와 min > max.
namespace rocks::engine_plume_port_random_test {

namespace {

constexpr float FractionUnit = 1.0f / 16777216.0f; // 2^-24
constexpr uint32 StreamShift = 20;
constexpr int32 ProbeRows = 4;
constexpr uint32 ProbeOutputs = 7;
constexpr uint32 ProbeSeed = 77;

Allocator& ProbeAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

uint32 FloatBits(float value) noexcept {
    uint32 bits = 0;
    platform::MemoryCopy(&bits, &value, sizeof(bits));
    return bits;
}

float Fraction(uint32 bits24) noexcept {
    return static_cast<float>(bits24) * FractionUnit;
}

bool SameVec3(Vec3 value, uint32 x, uint32 y, uint32 z) noexcept {
    return FloatBits(value.x) == FloatBits(Fraction(x)) &&
           FloatBits(value.y) == FloatBits(Fraction(y)) &&
           FloatBits(value.z) == FloatBits(Fraction(z));
}

// 행마다 Rand3 둘을 뽑고 그 뒤 카운터 값을 낸다(결정이면 2, 비결정이면 0).
ErrorCode RandomProbe(const PlumeVmExternalContext& context) noexcept {
    for (int32 row = 0; row < context.RowCount(); ++row) {
        PlumePortRandom random(context, row, PlumePortRandom::ReadInfo(context, 0, row));
        const Vec3 first = random.Rand3();
        const Vec3 second = random.Rand3();
        const float values[ProbeOutputs] = {first.x,
                                            first.y,
                                            first.z,
                                            second.x,
                                            second.y,
                                            second.z,
                                            static_cast<float>(context.NextRandomCounter(row))};
        for (uint32 output = 0; output < ProbeOutputs; ++output) {
            context.SetOutputFloat(output, row, values[output]);
        }
    }

    return ErrorCode::None;
}

// 행마다 RandRange(int)·RandRange(float)·무게중심을 차례로 뽑고 그 뒤 카운터 값을 낸다.
ErrorCode RangeProbe(const PlumeVmExternalContext& context) noexcept {
    constexpr int32 IntMax = 9;
    constexpr float FloatMin = -5.0f;
    constexpr float FloatMax = 5.0f;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        PlumePortRandom random(context, row, PlumePortRandom::ReadInfo(context, 0, row));
        const float index = static_cast<float>(random.RandRange(0, IntMax));
        const float value = random.RandRange(FloatMin, FloatMax);
        const Vec3 bary = random.RandomBarycentricCoord();
        const float values[] = {index,  value,  bary.x,
                                bary.y, bary.z, static_cast<float>(context.NextRandomCounter(row))};
        for (uint32 output = 0; output < 6; ++output) {
            context.SetOutputFloat(output, row, values[output]);
        }
    }

    return ErrorCode::None;
}

struct ProbeRun {
    float outputs[ProbeOutputs][ProbeRows] = {};
    uint32 site = 0;
    bool ran = false;
};

// seeds(행마다 Seed1·Seed2·Seed3)를 입력으로 function을 한 번 부르는 프로그램을 돌린다.
ProbeRun RunProbe(PlumeVmExternalFunction function, uint32 outputCount,
                  const int32 (&seeds)[3][ProbeRows]) noexcept {
    ProbeRun run;
    PlumeVmProgramBuilder builder;
    const uint16 dataSet =
        builder.AddDataSet({{0, 3, 0}, {static_cast<uint16>(outputCount), 0, 0}});
    const uint16 external = builder.AddExternal(0, "Probe", 3, static_cast<uint8>(outputCount),
                                                PlumeVmExternalUsesRandomCounter);
    const uint16 first = builder.AddRegisters(static_cast<uint16>(3 + outputCount));
    uint16 words[1 + 3 + ProbeOutputs] = {external};
    for (uint16 input = 0; input < 3; ++input) {
        builder.Emit(PlumeVmOp::InputDataInt32,
                     {dataSet, input, static_cast<uint16>(first + input)});
        words[1 + input] = static_cast<uint16>(first + input);
    }

    for (uint32 output = 0; output < outputCount; ++output) {
        words[4 + output] = static_cast<uint16>(first + 3 + output);
    }

    run.site = builder.Emit(PlumeVmOp::ExternalFuncCall,
                            Span<const uint16>(words, static_cast<usize>(4 + outputCount)));
    builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(-1)});
    for (uint32 output = 0; output < outputCount; ++output) {
        builder.Emit(PlumeVmOp::OutputDataFloat, {dataSet, static_cast<uint16>(output),
                                                  static_cast<uint16>(first + 3 + output)});
    }

    builder.Emit(PlumeVmOp::Done, {});
    Array<uint8> bytes(ProbeAllocator());
    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    if (!builder.Finish(bytes) || !PlumeVmProgram::Load(bytes.View(), program, rejection)) {
        return run;
    }

    const int32* inputs[] = {seeds[0], seeds[1], seeds[2]};
    float* outputs[ProbeOutputs];
    for (uint32 output = 0; output < ProbeOutputs; ++output) {
        outputs[output] = run.outputs[output];
    }

    PlumeVmDataSetBinding binding;
    binding.inputInt32 = inputs;
    binding.inputRowCount = ProbeRows;
    binding.outputFloat = Span<float* const>(outputs, outputCount);
    binding.outputCapacity = ProbeRows;
    const PlumeVmBoundExternal bound[] = {{function, nullptr}};
    PlumeVmExecuteArgs args;
    args.rowCount = ProbeRows;
    args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
    args.externals = bound;
    args.randomSeed = ProbeSeed;
    auto executed = ExecutePlumeVm(program, args);
    run.ran = static_cast<bool>(executed) && executed.Value().outputCount[0] == ProbeRows;
    return run;
}

} // namespace

TEST(EnginePlume_PortRandomDeterministicGolden) {
    // UE FNDIRandomInfoPolicy::Rand3 식(Python 계산 — 32 bit 감김, 산술 >>)의 24 bit 값이다.
    CHECK(SameVec3(PlumePortDeterministicRand3({1, 2, 3}, 0), 5338489, 16442027, 5554696));
    CHECK(SameVec3(PlumePortDeterministicRand3({1, 2, 3}, 1), 5301402, 15212329, 11558091));
    CHECK(SameVec3(PlumePortDeterministicRand3({1, 2, 3}, 2), 5630792, 13910648, 395851));
    CHECK(
        SameVec3(PlumePortDeterministicRand3({-7, 123456, 32767}, 5), 13454968, 10931616, 917162));
    CHECK(SameVec3(PlumePortDeterministicRand3({0, 0, 0}, 0), 1792167, 1693770, 13535906));
    CHECK(SameVec3(PlumePortDeterministicRand3(
                       {NumericLimits<int32>::Max(), NumericLimits<int32>::Min(), -2}, 65535),
                   8579235, 1216662, 14641813));
}

TEST(EnginePlume_PortRandomCounterAndStreams) {
    // 행 0–2는 결정(카운터 0·1 — 그 뒤 카운터 2), 행 3은 비결정(Random01 차례 0–5, 카운터 0).
    const int32 seeds[3][ProbeRows] = {{1, -7, NumericLimits<int32>::Max(), 5},
                                       {2, 123456, NumericLimits<int32>::Min(), 6},
                                       {3, 32767, -2, -1}};
    const ProbeRun run = RunProbe(&RandomProbe, ProbeOutputs, seeds);
    REQUIRE(run.ran);
    const uint32 golden[3][6] = {
        {5338489, 16442027, 5554696, 5301402, 15212329, 11558091},
        {5404210, 6386307, 4793847, 395937, 8602891, 12787630},
        {10762443, 3602478, 3280769, 14802173, 10410841, 3802039},
    };
    for (int32 row = 0; row < 3; ++row) {
        for (uint32 output = 0; output < 6; ++output) {
            CHECK(FloatBits(run.outputs[output][row]) == FloatBits(Fraction(golden[row][output])));
        }

        CHECK(run.outputs[6][row] == 2.0f);
    }

    constexpr int32 Nondeterministic = 3;
    for (uint32 output = 0; output < 6; ++output) {
        const float expected = PlumeVmRandom01(ProbeSeed, static_cast<uint32>(Nondeterministic),
                                               run.site + (output << StreamShift));
        CHECK(FloatBits(run.outputs[output][Nondeterministic]) == FloatBits(expected));
    }

    CHECK(run.outputs[6][Nondeterministic] == 0.0f);
}

TEST(EnginePlume_PortRandomRanges) {
    // 행 0(Seed 1·2·3): RandRange(0, 9)는 카운터 0의 x, RandRange(−5, 5)는 카운터 1의 x, 무게중심은
    // 카운터 2의 x·y다(그 뒤 카운터 3).
    const int32 seeds[3][ProbeRows] = {{1, 1, 1, 1}, {2, 2, 2, 2}, {3, 3, 3, 3}};
    const ProbeRun run = RunProbe(&RangeProbe, 6, seeds);
    REQUIRE(run.ran);
    for (int32 row = 0; row < ProbeRows; ++row) {
        CHECK(run.outputs[0][row] == 3.0f); // int(0.318… × 10)
        CHECK(FloatBits(run.outputs[1][row]) ==
              FloatBits(-5.0f + Fraction(5301402) * (5.0f - -5.0f)));
        const float s = math::Sqrt(Fraction(5630792));
        const float y = Fraction(13910648);
        CHECK(FloatBits(run.outputs[2][row]) == FloatBits(1.0f - s));
        CHECK(FloatBits(run.outputs[3][row]) == FloatBits(s * (1.0f - y)));
        CHECK(FloatBits(run.outputs[4][row]) == FloatBits(y * s));
        CHECK(run.outputs[5][row] == 3.0f);
    }
}

TEST(EnginePlume_PortRandomRangeEdges) {
    constexpr float Highest = 1.0f - FractionUnit;
    constexpr int32 Low = NumericLimits<int32>::Min();
    constexpr int32 High = NumericLimits<int32>::Max();
    // 양 끝 포함.
    CHECK(PlumePortRandRange(0.0f, 0, 9) == 0);
    CHECK(PlumePortRandRange(Highest, 0, 9) == 9);
    CHECK(PlumePortRandRange(Highest, 4, 4) == 4);
    // int32 전체 폭(2³²)도 넘침 없이 범위 안이다.
    CHECK(PlumePortRandRange(0.0f, Low, High) == Low);
    const int32 top = PlumePortRandRange(Highest, Low, High);
    CHECK(top > 0 && top <= High);
    // min > max는 UE 식 그대로다: 폭 −4, int(0.5 × −4) = −2 → 3.
    CHECK(PlumePortRandRange(0.5f, 5, 0) == 3);
    CHECK(PlumePortRandRange(Highest, 5, 0) == 2);
    CHECK(PlumePortRandRange(Highest, 5, 4) == 5);
    // 무게중심 끝값: r = (0, y)면 (1, 0, 0), r.x가 1에 가까우면 첫 성분이 0에 가깝다.
    const Vec3 corner = PlumePortBarycentric(Vec2(0.0f, 0.5f));
    CHECK(corner.x == 1.0f && corner.y == 0.0f && corner.z == 0.0f);
}

} // namespace rocks::engine_plume_port_random_test
