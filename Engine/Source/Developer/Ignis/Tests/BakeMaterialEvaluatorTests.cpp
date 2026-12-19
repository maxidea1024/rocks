// 머티리얼 해석기 시험이다(Docs/Design/Ignis 14.9.7절 "해석기" 가운데 CPU 단독 — IG4a2a): 구조
// 연산과 칸 넓히기, Branch 한쪽 계산, 단항 특수값, 초월 함수(DeterministicMath 연결·pow·atan2
// 특수값 테이블· *Fast 근사), 정수·변환의 고정값, 이항·삼항·행렬, Double(MaterialDouble.rsh 식), 형
// 계약·계약 위반· 공급 오류, 결정성. 값은 시험 공급(표본점마다 정한 값)이 Extern으로 넣는다.
#include "../Private/Material/BakeMaterialEvalFunctions.h"
#include "../Private/Material/BakeMaterialEvaluator.h"
#include "../Private/Material/BakeMaterialOperations.h"

#include <Core/Memory/SystemAllocator.h>
#include <DeterministicMath/DeterministicMath.h>
#include <MaterialCompiler/MaterialIrBuilder.h>
#include <MaterialCompiler/MaterialIrModule.h>
#include <MaterialCompiler/MaterialIrTextureSample.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/MaterialDoubleSplit.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace bake_material_evaluator_tests_file {

using namespace rocks::bake_material;
using namespace rocks::material;

namespace {

constexpr float Infinity = __builtin_inff();
constexpr float QuietNaN = __builtin_nanf("");
constexpr float TestPi = 3.14159265358979323846f;
constexpr float TestHalfPi = 1.57079632679489661923f;
constexpr float TileSize = 2097152.0f;
constexpr uint32 MaxTestInputs = 8;
constexpr uint32 MaxTestOutputs = 24;

uint32 Bits(float value) noexcept {
    uint32 bits = 0;
    platform::MemoryCopy(&bits, &value, sizeof(bits));
    return bits;
}

float FloatOf(uint32 bits) noexcept {
    float value = 0.0f;
    platform::MemoryCopy(&value, &bits, sizeof(value));
    return value;
}

// 같은 bit이거나 둘 다 NaN이다.
bool Same(float actual, float expected) noexcept {
    return Bits(actual) == Bits(expected) || (actual != actual && expected != expected);
}

uint32 ContextIndex(StringView name) noexcept {
    const Span<const MaterialContextValue> values = MaterialContextValues();
    for (usize index = 0; index < values.Size(); ++index) {
        if (values[index].name == name) {
            return static_cast<uint32>(index);
        }
    }

    return NumericLimits<uint32>::Max();
}

// 시험 공급이다. 문맥 값 번호마다 칸 값(칸 순서, 칸마다 width word)을 둔다. lanes가 1이면 모든 칸이
// 그 한 칸이다.
class TestInputs final : public BakeMaterialInputs {
public:
    void Set(StringView name, const uint32* words, uint32 width, uint32 lanes) noexcept {
        entries_[count_++] = Entry{ContextIndex(name), words, width, lanes, 0};
    }

    uint32 Calls(StringView name) const noexcept {
        const uint32 context = ContextIndex(name);
        for (uint32 index = 0; index < count_; ++index) {
            if (entries_[index].context == context) {
                return entries_[index].calls;
            }
        }

        return 0;
    }

    void ResetCalls() noexcept {
        for (uint32 index = 0; index < count_; ++index) {
            entries_[index].calls = 0;
        }
    }

    // 인자 있는 마지막 Extern 호출의 인자 수와 첫 인자 칸 0의 첫 word다.
    uint32 lastArgumentCount = 0;
    uint32 lastArgumentWord = 0;

    Result<void> Extern(const IrValue& value, Span<const BakeMaterialSlot> arguments,
                        const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept override {
        if (arguments.Size() > 0) {
            lastArgumentCount = static_cast<uint32>(arguments.Size());
            lastArgumentWord = arguments[0].Lane(0)[0];
        }

        for (uint32 index = 0; index < count_; ++index) {
            Entry& entry = entries_[index];
            if (entry.context != static_cast<uint32>(value.immediate[0])) {
                continue;
            }

            ++entry.calls;
            const uint32 lanes = out.wide ? batch.laneCount : 1;
            for (uint32 lane = 0; lane < lanes; ++lane) {
                const uint32 source = entry.lanes == 1 ? 0 : lane;
                for (uint32 word = 0; word < out.width; ++word) {
                    out.Lane(lane)[word] = entry.words[source * entry.width + word];
                }
            }

            return Result<void>::Success();
        }

        return Result<void>::Failure(ErrorCode::NotFound);
    }

private:
    struct Entry {
        uint32 context = 0;
        const uint32* words = nullptr;
        uint32 width = 0;
        uint32 lanes = 0;
        uint32 calls = 0;
    };

    Entry entries_[MaxTestInputs];
    uint32 count_ = 0;
};

constexpr StringView OutputSlots[MaxTestOutputs] = {
    "R0",  "R1",  "R2",  "R3",  "R4",  "R5",  "R6",  "R7",  "R8",  "R9",  "R10", "R11",
    "R12", "R13", "R14", "R15", "R16", "R17", "R18", "R19", "R20", "R21", "R22", "R23"};

// 빌더 → 모듈 → 평가기 준비를 묶은 시험 틀이다. 출력 i는 모듈에서 다시 매긴 번호로 찾는다.
struct EvalFixture {
    SystemAllocator allocator;
    IrBuilder builder{allocator};
    IrModule module{allocator};
    TestInputs inputs;
    BakeMaterialEvaluator evaluator{allocator};
    IrValueId outputs[MaxTestOutputs] = {};
    uint32 outputCount = 0;

    IrValueId Take(Result<IrValueId> result) noexcept {
        CHECK(result.IsOk());
        return result ? result.Value() : NoIrValue;
    }

    IrValueId Input(StringView name, IrType type, IrFrequency frequency) noexcept {
        return Take(builder.Extern(ContextIndex(name), IrExternVariant::Current, type, frequency,
                                   Span<const IrValueId>()));
    }

    IrValueId Float(float value) noexcept {
        const float components[] = {value};
        return Take(builder.FloatConstant(components));
    }

    IrValueId Unary(IrOp op, IrValueId x) noexcept {
        return Take(builder.Unary(op, x));
    }

    IrValueId Binary(IrOp op, IrValueId x, IrValueId y) noexcept {
        return Take(builder.Binary(op, x, y));
    }

    IrValueId Swizzle(IrValueId x, Span<const uint8> components) noexcept {
        return Take(builder.Swizzle(x, components));
    }

    // values를 결과로 모듈을 만들고 평가기를 준비한다.
    bool Build(Span<const IrValueId> values) noexcept {
        IrResult results[MaxTestOutputs];
        outputCount = static_cast<uint32>(values.Size());
        for (uint32 index = 0; index < outputCount; ++index) {
            results[index] = IrResult{IrEntry::Surface, OutputSlots[index], values[index]};
        }

        if (!BuildIrModule(builder, Span<const IrResult>(results, outputCount), module)) {
            return false;
        }

        for (uint32 index = 0; index < outputCount; ++index) {
            outputs[index] = NoIrValue;
            for (const IrResult& result : module.Results()) {
                if (result.slot == OutputSlots[index]) {
                    outputs[index] = result.value;
                }
            }
        }

        return evaluator.Prepare(module, Span<const IrValueId>(outputs, outputCount)).IsOk();
    }

    Result<void> Run(uint32 lanes,
                     BakeMaterialBatchKind kind = BakeMaterialBatchKind::Grid) noexcept {
        BakeMaterialBatch batch;
        batch.kind = kind;
        batch.laneCount = lanes;
        return evaluator.Evaluate(batch, inputs);
    }

    BakeMaterialSlot Out(uint32 index) const noexcept {
        return evaluator.Slot(outputs[index]);
    }

    uint32 Word(uint32 index, uint32 lane, uint32 word = 0) const noexcept {
        return Out(index).Lane(lane)[word];
    }

    float Value(uint32 index, uint32 lane, uint32 component = 0) const noexcept {
        return FloatOf(Word(index, lane, component));
    }
};

// 칸마다 float 하나인 입력 칸이다.
void FillFloats(uint32* words, Span<const float> values) noexcept {
    for (usize index = 0; index < values.Size(); ++index) {
        words[index] = Bits(values[index]);
    }
}

} // namespace

// 구조 연산과 칸 넓히기: Pixel 입력에서 나온 값은 64칸, Uniform·상수만 쓰는 값은 한 칸이다.
TEST(BakeMaterialEvaluator_StructureAndWidth) {
    EvalFixture f;
    uint32 sign[BakeMaterialLanes] = {};
    uint32 color[BakeMaterialLanes * 4] = {};
    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        sign[lane] = Bits(static_cast<float>(lane));
        color[lane * 4 + 0] = Bits(static_cast<float>(lane));
        color[lane * 4 + 1] = Bits(static_cast<float>(lane) + 0.5f);
        color[lane * 4 + 2] = Bits(-static_cast<float>(lane));
        color[lane * 4 + 3] = Bits(2.0f);
    }

    const uint32 time[] = {Bits(7.5f)};
    f.inputs.Set("TwoSidedSign", sign, 1, BakeMaterialLanes);
    f.inputs.Set("VertexColor", color, 4, BakeMaterialLanes);
    f.inputs.Set("Time", time, 1, 1);
    const IrValueId x = f.Input("TwoSidedSign", IrFloat(1), IrFrequency::Pixel);
    const IrValueId c = f.Input("VertexColor", IrFloat(4), IrFrequency::Pixel);
    const IrValueId t = f.Input("Time", IrFloat(1), IrFrequency::Uniform);
    const uint8 wx[] = {3, 0};
    const IrValueId swizzled = f.Swizzle(c, wx);
    const IrValueId splat = f.Take(f.builder.Splat(x, 3));
    const IrValueId appended = f.Take(f.builder.Append(swizzled, x));
    const IrValueId integer = f.Take(f.builder.Convert(x, IrScalar::Int));
    const IrValueId boolean = f.Take(f.builder.Convert(x, IrScalar::Bool));
    const IrValueId chosen = f.Take(f.builder.Select(f.Binary(IrOp::LessThan, x, t), x, t));
    const IrValueId narrow = f.Binary(IrOp::Add, t, f.Float(0.25f));
    const IrValueId back = f.Take(f.builder.Convert(integer, IrScalar::Float));
    const IrValueId outputs[] = {swizzled, splat, appended, integer, boolean, chosen, narrow, back};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(BakeMaterialLanes).IsOk());

    CHECK(f.Out(0).wide);
    CHECK(!f.Out(6).wide);
    CHECK(f.Out(6).width == 1);
    CHECK(f.Value(6, 0) == 7.75f);
    const uint32 probes[] = {0u, 1u, 9u, 63u};
    for (const uint32 lane : probes) {
        const float value = static_cast<float>(lane);
        CHECK(f.Value(0, lane, 0) == 2.0f);
        CHECK(f.Value(0, lane, 1) == value);
        CHECK(f.Value(1, lane, 2) == value);
        CHECK(f.Value(2, lane, 0) == 2.0f);
        CHECK(f.Value(2, lane, 2) == value);
        CHECK(f.Word(3, lane) == lane);
        CHECK(f.Word(4, lane) == (lane != 0 ? 1u : 0u));
        CHECK(f.Value(5, lane) == (value < 7.5f ? value : 7.5f));
        CHECK(f.Value(7, lane) == value);
    }
}

// Branch: 조건이 묶음 전체에서 같으면 그 쪽만 계산한다(공급 호출 수로 확인). 갈리면 둘 다다.
TEST(BakeMaterialEvaluator_BranchComputesChosenSide) {
    const uint32 scenarios[] = {0u, 1u, 2u};
    for (const uint32 scenario : scenarios) {
        EvalFixture f;
        uint32 normal[BakeMaterialLanes * 3] = {};
        uint32 color[BakeMaterialLanes * 4] = {};
        uint32 sign[BakeMaterialLanes] = {};
        for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
            // 0: 모두 양수(참), 1: 모두 음수(거짓), 2: 칸마다 갈린다.
            const float test =
                scenario == 0 ? 1.0f : (scenario == 1 ? -1.0f : (lane % 2 == 0 ? 1.0f : -1.0f));
            normal[lane * 3] = Bits(test);
            color[lane * 4] = Bits(10.0f + static_cast<float>(lane));
            sign[lane] = Bits(-static_cast<float>(lane));
        }

        f.inputs.Set("PixelNormal", normal, 3, BakeMaterialLanes);
        f.inputs.Set("VertexColor", color, 4, BakeMaterialLanes);
        f.inputs.Set("TwoSidedSign", sign, 1, BakeMaterialLanes);
        const IrValueId n = f.Input("PixelNormal", IrFloat(3), IrFrequency::Pixel);
        const uint8 first[] = {0};
        const IrValueId condition = f.Binary(IrOp::GreaterThan, f.Swizzle(n, first), f.Float(0.0f));
        const IrValueId whenTrue =
            f.Swizzle(f.Input("VertexColor", IrFloat(4), IrFrequency::Pixel), first);
        const IrValueId whenFalse = f.Input("TwoSidedSign", IrFloat(1), IrFrequency::Pixel);
        const IrValueId outputs[] = {f.Take(f.builder.Branch(condition, whenTrue, whenFalse))};
        REQUIRE(f.Build(outputs));
        REQUIRE(f.Run(BakeMaterialLanes).IsOk());

        CHECK(f.inputs.Calls("VertexColor") == (scenario == 1 ? 0u : 1u));
        CHECK(f.inputs.Calls("TwoSidedSign") == (scenario == 0 ? 0u : 1u));
        const uint32 probes[] = {0u, 1u, 62u, 63u};
        for (const uint32 lane : probes) {
            const bool taken = scenario == 0 || (scenario == 2 && lane % 2 == 0);
            CHECK(f.Value(0, lane) ==
                  (taken ? 10.0f + static_cast<float>(lane) : -static_cast<float>(lane)));
        }
    }
}

// 단항 특수값(14.9.2절 "값의 뜻" — D3D 규칙): saturate(NaN) = 0, abs는 부호 bit만, sign(NaN) = 0,
// round는 짝수, frac(−0.25) = 0.75, rsqrt(−0) = −Inf, 1/±0 = ±Inf, IsNan·IsInf·IsFinite는 bit 검사.
TEST(BakeMaterialEvaluator_UnarySpecialValues) {
    EvalFixture f;
    const float lanes[] = {QuietNaN, -0.0f,    2.5f,      -0.25f, 0.0f,
                           -1.0f,    Infinity, -Infinity, 3.5f,   -2.5f};
    uint32 words[BakeMaterialLanes] = {};
    FillFloats(words, lanes);
    f.inputs.Set("TwoSidedSign", words, 1, BakeMaterialLanes);
    const IrValueId x = f.Input("TwoSidedSign", IrFloat(1), IrFrequency::Pixel);
    const IrOp ops[] = {IrOp::Saturate, IrOp::Abs,      IrOp::Sign,       IrOp::Round,
                        IrOp::Frac,     IrOp::IsNan,    IrOp::Reciprocal, IrOp::Rsqrt,
                        IrOp::Sqrt,     IrOp::Floor,    IrOp::Ceil,       IrOp::Truncate,
                        IrOp::IsInf,    IrOp::IsFinite, IrOp::Negate};
    IrValueId outputs[sizeof(ops) / sizeof(ops[0])] = {};
    for (usize index = 0; index < sizeof(ops) / sizeof(ops[0]); ++index) {
        outputs[index] = f.Unary(ops[index], x);
    }

    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(10, BakeMaterialBatchKind::Vertex).IsOk());

    const float saturate[] = {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f};
    const float sign[] = {0.0f, 0.0f, 1.0f, -1.0f, 0.0f, -1.0f, 1.0f, -1.0f, 1.0f, -1.0f};
    const float round[] = {QuietNaN, -0.0f,    2.0f,      -0.0f, 0.0f,
                           -1.0f,    Infinity, -Infinity, 4.0f,  -2.0f};
    const float frac[] = {QuietNaN, 0.0f, 0.5f, 0.75f, 0.0f, 0.0f, QuietNaN, QuietNaN, 0.5f, 0.5f};
    const float reciprocal[] = {QuietNaN, -Infinity, 0.4f,  -4.0f,       Infinity,
                                -1.0f,    0.0f,      -0.0f, 1.0f / 3.5f, -0.4f};
    const float floor[] = {QuietNaN, -0.0f,    2.0f,      -1.0f, 0.0f,
                           -1.0f,    Infinity, -Infinity, 3.0f,  -3.0f};
    const float ceil[] = {QuietNaN, -0.0f,    3.0f,      -0.0f, 0.0f,
                          -1.0f,    Infinity, -Infinity, 4.0f,  -2.0f};
    const float truncate[] = {QuietNaN, -0.0f,    2.0f,      -0.0f, 0.0f,
                              -1.0f,    Infinity, -Infinity, 3.0f,  -2.0f};
    for (uint32 lane = 0; lane < 10; ++lane) {
        CHECK(Same(f.Value(0, lane), saturate[lane]));
        CHECK(Same(f.Value(2, lane), sign[lane]));
        CHECK(Same(f.Value(3, lane), round[lane]));
        CHECK(Same(f.Value(4, lane), frac[lane]));
        CHECK(f.Word(5, lane) == (lane == 0 ? 1u : 0u));
        CHECK(Same(f.Value(6, lane), reciprocal[lane]));
        CHECK(Same(f.Value(9, lane), floor[lane]));
        CHECK(Same(f.Value(10, lane), ceil[lane]));
        CHECK(Same(f.Value(11, lane), truncate[lane]));
        CHECK(f.Word(12, lane) == (lane == 6 || lane == 7 ? 1u : 0u));
        CHECK(f.Word(13, lane) == (lane == 0 || lane == 6 || lane == 7 ? 0u : 1u));
    }

    // abs는 부호 bit만 지운다(NaN은 NaN, −0은 +0).
    CHECK(Bits(f.Value(1, 1)) == 0u);
    CHECK(f.Value(1, 1) == 0.0f && f.Value(1, 3) == 0.25f && f.Value(1, 7) == Infinity);
    CHECK(f.Value(1, 0) != f.Value(1, 0));
    // rsqrt: ±0 → ±Inf, 음수 → NaN, +Inf → +0. sqrt(−0) = −0.
    CHECK(Same(f.Value(7, 1), -Infinity));
    CHECK(Same(f.Value(7, 4), Infinity));
    CHECK(Same(f.Value(7, 5), QuietNaN));
    CHECK(Same(f.Value(7, 6), 0.0f));
    CHECK(Same(f.Value(8, 1), -0.0f));
    CHECK(Same(f.Value(8, 5), QuietNaN));
    CHECK(Same(f.Value(8, 2), platform::PlatformMath::Sqrt(2.5f)));
    CHECK(Same(f.Value(14, 4), -0.0f));
}

// 초월 함수 연결: binary64 DeterministicMath를 float로 한 번 반올림한 값과 bit가 같다(IGD48).
TEST(BakeMaterialEvaluator_TranscendentalMatchesDeterministicMath) {
    EvalFixture f;
    const float lanes[] = {0.5f, -0.3f, 2.0f, 1.0e-3f, -7.25f, 0.0f};
    uint32 words[BakeMaterialLanes] = {};
    FillFloats(words, lanes);
    f.inputs.Set("TwoSidedSign", words, 1, BakeMaterialLanes);
    const IrValueId x = f.Input("TwoSidedSign", IrFloat(1), IrFrequency::Pixel);
    struct Pair {
        IrOp op;
        double (*reference)(double) noexcept;
    };

    const Pair pairs[] = {
        {IrOp::Sin, deterministic::Sin},           {IrOp::Cos, deterministic::Cos},
        {IrOp::Tan, deterministic::Tan},           {IrOp::ASin, deterministic::Asin},
        {IrOp::ACos, deterministic::Acos},         {IrOp::ATan, deterministic::Atan},
        {IrOp::Exponential, deterministic::Exp},   {IrOp::Exponential2, deterministic::Exp2},
        {IrOp::Logarithm, deterministic::Log},     {IrOp::Logarithm2, deterministic::Log2},
        {IrOp::Logarithm10, deterministic::Log10}, {IrOp::Sinh, deterministic::Sinh},
        {IrOp::Cosh, deterministic::Cosh},         {IrOp::Tanh, deterministic::Tanh}};
    constexpr usize PairCount = sizeof(pairs) / sizeof(pairs[0]);
    IrValueId outputs[PairCount] = {};
    for (usize index = 0; index < PairCount; ++index) {
        outputs[index] = f.Unary(pairs[index].op, x);
    }

    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(6, BakeMaterialBatchKind::Vertex).IsOk());
    for (usize index = 0; index < PairCount; ++index) {
        for (uint32 lane = 0; lane < 6; ++lane) {
            const float expected = static_cast<float>(pairs[index].reference(lanes[lane]));
            CHECK(Same(f.Value(static_cast<uint32>(index), lane), expected));
        }
    }
}

// atan2·pow 특수값 테이블(14.9.2절 — DXC 전개식의 IEEE 결과)과 pow 지수 리터럴 2(x × x).
TEST(BakeMaterialEvaluator_Atan2AndPowSpecialValues) {
    EvalFixture f;
    // atan2(y, x) 칸: y는 TwoSidedSign, x는 VertexColor.x.
    const float ys[] = {0.0f, -0.0f, -1.0f, Infinity, -0.0f, 0.0f, 1.0f, QuietNaN, -1.0f, 3.0f};
    const float xs[] = {0.0f, -0.0f, 0.0f, -Infinity, -1.0f, -1.0f, 1.0f, 1.0f, -Infinity, -2.0f};
    // pow(x, y) 칸: x는 PixelNormal.x, y는 PixelNormal.y.
    const float bases[] = {-2.0f, 0.0f, 0.0f, 0.0f,     1.0f, 1.0f, Infinity,
                           2.0f,  0.5f, 2.0f, QuietNaN, 2.0f, -3.0f};
    const float exponents[] = {0.5f,     0.0f,     2.0f,      -1.0f, Infinity, 3.0f, 0.0f,
                               Infinity, Infinity, -Infinity, 0.0f,  3.0f,     2.0f};
    constexpr uint32 Lanes = 13;
    uint32 sign[BakeMaterialLanes] = {};
    uint32 color[BakeMaterialLanes * 4] = {};
    uint32 normal[BakeMaterialLanes * 3] = {};
    for (uint32 lane = 0; lane < Lanes; ++lane) {
        sign[lane] = Bits(lane < 10 ? ys[lane] : 0.0f);
        color[lane * 4] = Bits(lane < 10 ? xs[lane] : 1.0f);
        normal[lane * 3] = Bits(bases[lane]);
        normal[lane * 3 + 1] = Bits(exponents[lane]);
    }

    f.inputs.Set("TwoSidedSign", sign, 1, BakeMaterialLanes);
    f.inputs.Set("VertexColor", color, 4, BakeMaterialLanes);
    f.inputs.Set("PixelNormal", normal, 3, BakeMaterialLanes);
    const uint8 first[] = {0};
    const uint8 second[] = {1};
    const IrValueId y = f.Input("TwoSidedSign", IrFloat(1), IrFrequency::Pixel);
    const IrValueId x = f.Swizzle(f.Input("VertexColor", IrFloat(4), IrFrequency::Pixel), first);
    const IrValueId n = f.Input("PixelNormal", IrFloat(3), IrFrequency::Pixel);
    const IrValueId base = f.Swizzle(n, first);
    const IrValueId exponent = f.Swizzle(n, second);
    const IrValueId outputs[] = {f.Binary(IrOp::ATan2, y, x), f.Binary(IrOp::Pow, base, exponent),
                                 f.Binary(IrOp::Pow, base, f.Float(2.0f))};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(Lanes, BakeMaterialBatchKind::Vertex).IsOk());

    const float atan2[] = {TestHalfPi,
                           TestHalfPi,
                           -TestHalfPi,
                           QuietNaN,
                           TestPi,
                           TestPi,
                           static_cast<float>(deterministic::Atan2(1.0, 1.0)),
                           QuietNaN,
                           static_cast<float>(deterministic::Atan2(-1.0, -Infinity)),
                           static_cast<float>(deterministic::Atan2(3.0, -2.0))};
    for (uint32 lane = 0; lane < 10; ++lane) {
        CHECK(Same(f.Value(0, lane), atan2[lane]));
    }

    const float pow[] = {QuietNaN, QuietNaN, 0.0f,
                         Infinity, QuietNaN, 1.0f,
                         QuietNaN, Infinity, 0.0f,
                         0.0f,     QuietNaN, static_cast<float>(deterministic::Pow(2.0, 3.0)),
                         QuietNaN};
    for (uint32 lane = 0; lane < Lanes; ++lane) {
        CHECK(Same(f.Value(1, lane), pow[lane]));
    }

    // 지수가 리터럴 2.0이면 DXC가 x × x로 바꾼다: 음수 밑도 값이 있다(pow(−3, 2) = 9).
    CHECK(Same(f.Value(2, 12), 9.0f));
    CHECK(Same(f.Value(2, 0), 4.0f));
    CHECK(Same(f.Value(2, 6), Infinity));
}

// *Fast·역쌍곡 함수는 원문 식(MaterialCommon.rsh)이다: 끝점 값과 UE가 적은 최대 오차 안.
TEST(BakeMaterialEvaluator_FastAndInverseHyperbolic) {
    EvalFixture f;
    constexpr uint32 Lanes = 41;
    uint32 words[BakeMaterialLanes] = {};
    for (uint32 lane = 0; lane < Lanes; ++lane) {
        words[lane] = Bits(-1.0f + 0.05f * static_cast<float>(lane));
    }

    f.inputs.Set("TwoSidedSign", words, 1, BakeMaterialLanes);
    const IrValueId x = f.Input("TwoSidedSign", IrFloat(1), IrFrequency::Pixel);
    const IrValueId outputs[] = {f.Unary(IrOp::ACosFast, x),
                                 f.Unary(IrOp::ASinFast, x),
                                 f.Unary(IrOp::ATanFast, x),
                                 f.Unary(IrOp::ACosh, x),
                                 f.Unary(IrOp::ASinh, x),
                                 f.Unary(IrOp::ATanh, x),
                                 f.Binary(IrOp::ATan2Fast, x, f.Unary(IrOp::Negate, x))};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(Lanes, BakeMaterialBatchKind::Vertex).IsOk());

    // 끝점: acosFast(1) = 0, acosFast(−1) = π(Pi − 0), asinFast(0) = 0, acosh(1) = 0, atanh(0) = 0,
    // atanh(±1) = ±Inf.
    CHECK(Same(f.Value(0, 40), 0.0f));
    CHECK(Same(f.Value(0, 0), TestPi));
    CHECK(Same(f.Value(1, 20), 0.0f));
    CHECK(Same(f.Value(3, 40), 0.0f));
    CHECK(Same(f.Value(5, 20), 0.0f));
    CHECK(Same(f.Value(5, 40), Infinity));
    CHECK(Same(f.Value(5, 0), -Infinity));
    CHECK(Same(f.Value(3, 0), QuietNaN));
    // UE가 적은 최대 절대 오차(acosFast 9.0e-3, atanFast 1.3e-3)에 float 반올림 여유를 더한
    // 상한이다.
    constexpr double AcosFastError = 1.0e-2;
    constexpr double AtanFastError = 1.5e-3;
    constexpr double LogFormError = 1.0e-6;
    const auto near = [](double actual, double expected, double bound) noexcept {
        return actual - expected <= bound && actual - expected >= -bound;
    };
    for (uint32 lane = 0; lane < Lanes; ++lane) {
        const double value = FloatOf(words[lane]);
        CHECK(near(f.Value(0, lane), deterministic::Acos(value), AcosFastError));
        CHECK(near(f.Value(2, lane), deterministic::Atan(value), AtanFastError));
        // asinh 원문 식 sign(x) × log(|x| + sqrt(x² + 1))의 binary64 값과 float 오차 안이다.
        const double magnitude = value < 0.0 ? -value : value;
        const double sign = value < 0.0 ? -1.0 : (value > 0.0 ? 1.0 : 0.0);
        const double asinh =
            sign * deterministic::Log(magnitude +
                                      platform::PlatformMath::Sqrt(magnitude * magnitude + 1.0));
        CHECK(near(f.Value(4, lane), asinh, LogFormError));
        // atan2Fast(x, −x): x > 0이면 3π/4 근처다.
        if (value > 0.0) {
            CHECK(near(f.Value(6, lane), 3.0 * TestPi / 4.0, AtanFastError));
        }
    }
}

// 정수 이항·변환의 고정값(14.9.2절 "정의되지 않은 경우의 고정값")과 시프트 폭 하위 5 bit.
TEST(BakeMaterialEvaluator_IntegerFixedValues) {
    EvalFixture f;
    const float as[] = {7.0f, -2147483648.0f, -7.0f, 7.0f, 1.0f, -8.0f};
    const float bs[] = {0.0f, -1.0f, 2.0f, -2.0f, 33.0f, 1.0f};
    const float converts[] = {QuietNaN, 3.0e9f, -3.0e9f, -1.5f, 5.0e9f, -1.0f};
    uint32 sign[BakeMaterialLanes] = {};
    uint32 color[BakeMaterialLanes * 4] = {};
    uint32 normal[BakeMaterialLanes * 3] = {};
    for (uint32 lane = 0; lane < 6; ++lane) {
        sign[lane] = Bits(as[lane]);
        color[lane * 4] = Bits(bs[lane]);
        normal[lane * 3] = Bits(converts[lane]);
    }

    f.inputs.Set("TwoSidedSign", sign, 1, BakeMaterialLanes);
    f.inputs.Set("VertexColor", color, 4, BakeMaterialLanes);
    f.inputs.Set("PixelNormal", normal, 3, BakeMaterialLanes);
    const uint8 first[] = {0};
    const IrValueId a = f.Take(
        f.builder.Convert(f.Input("TwoSidedSign", IrFloat(1), IrFrequency::Pixel), IrScalar::Int));
    const IrValueId b = f.Take(f.builder.Convert(
        f.Swizzle(f.Input("VertexColor", IrFloat(4), IrFrequency::Pixel), first), IrScalar::Int));
    const IrValueId ua = f.Take(f.builder.Convert(a, IrScalar::UInt));
    const IrValueId ub = f.Take(f.builder.Convert(b, IrScalar::UInt));
    const IrValueId c = f.Swizzle(f.Input("PixelNormal", IrFloat(3), IrFrequency::Pixel), first);
    const IrValueId outputs[] = {f.Binary(IrOp::Divide, a, b),
                                 f.Binary(IrOp::Modulo, a, b),
                                 f.Binary(IrOp::Divide, ua, ub),
                                 f.Binary(IrOp::Modulo, ua, ub),
                                 f.Binary(IrOp::BitShiftLeft, a, b),
                                 f.Binary(IrOp::BitShiftRight, a, b),
                                 f.Binary(IrOp::BitShiftRight, ua, ub),
                                 f.Take(f.builder.Convert(c, IrScalar::Int)),
                                 f.Take(f.builder.Convert(c, IrScalar::UInt)),
                                 f.Unary(IrOp::Abs, a),
                                 f.Unary(IrOp::Negate, a),
                                 f.Unary(IrOp::Sign, a)};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(6, BakeMaterialBatchKind::Vertex).IsOk());

    constexpr uint32 AllBits = 0xFFFFFFFFu;
    constexpr uint32 IntMin = 0x80000000u;
    constexpr uint32 IntMax = 0x7FFFFFFFu;
    const uint32 divide[] = {AllBits, IntMin, static_cast<uint32>(-3), static_cast<uint32>(-3)};
    const uint32 modulo[] = {AllBits, 0u, static_cast<uint32>(-1), 1u};
    for (uint32 lane = 0; lane < 4; ++lane) {
        CHECK(f.Word(0, lane) == divide[lane]);
        CHECK(f.Word(1, lane) == modulo[lane]);
    }

    CHECK(f.Word(2, 0) == AllBits);
    CHECK(f.Word(3, 0) == AllBits);
    CHECK(f.Word(2, 2) == static_cast<uint32>(-7) / 2u);
    CHECK(f.Word(4, 4) == 2u);
    CHECK(f.Word(5, 5) == static_cast<uint32>(-4));
    CHECK(f.Word(6, 5) == 0x7FFFFFFCu);
    const uint32 toInt[] = {
        0u, IntMax, IntMin, static_cast<uint32>(-1), IntMax, static_cast<uint32>(-1)};
    const uint32 toUInt[] = {0u, 3000000000u, 0u, 0u, AllBits, 0u};
    for (uint32 lane = 0; lane < 6; ++lane) {
        CHECK(f.Word(7, lane) == toInt[lane]);
        CHECK(f.Word(8, lane) == toUInt[lane]);
    }

    // abs(INT_MIN)·−INT_MIN은 INT_MIN(wrap), sign은 int.
    CHECK(f.Word(9, 1) == IntMin);
    CHECK(f.Word(10, 1) == IntMin);
    CHECK(f.Word(9, 2) == 7u);
    CHECK(f.Word(11, 2) == static_cast<uint32>(-1));
}

// float 이항·삼항: fmod는 DXC 전개식, %는 정확한 나머지, min·max·clamp의 NaN은 다른 쪽, step(e,
// NaN) = 1, !=는 NaN이면 참, lerp·smoothstep 전개식.
TEST(BakeMaterialEvaluator_FloatBinaryAndTernary) {
    EvalFixture f;
    const float as[] = {-5.5f, 5.5f, QuietNaN, 3.0f, 1.0f, 0.0f};
    const float bs[] = {2.0f, -2.0f, 3.0f, QuietNaN, 3.0f, 2.0f};
    const float cs[] = {0.25f, 0.5f, 1.0f, 1.0f, 0.25f, 1.0f};
    uint32 sign[BakeMaterialLanes] = {};
    uint32 color[BakeMaterialLanes * 4] = {};
    uint32 normal[BakeMaterialLanes * 3] = {};
    for (uint32 lane = 0; lane < 6; ++lane) {
        sign[lane] = Bits(as[lane]);
        color[lane * 4] = Bits(bs[lane]);
        normal[lane * 3] = Bits(cs[lane]);
    }

    f.inputs.Set("TwoSidedSign", sign, 1, BakeMaterialLanes);
    f.inputs.Set("VertexColor", color, 4, BakeMaterialLanes);
    f.inputs.Set("PixelNormal", normal, 3, BakeMaterialLanes);
    const uint8 first[] = {0};
    const IrValueId a = f.Input("TwoSidedSign", IrFloat(1), IrFrequency::Pixel);
    const IrValueId b = f.Swizzle(f.Input("VertexColor", IrFloat(4), IrFrequency::Pixel), first);
    const IrValueId c = f.Swizzle(f.Input("PixelNormal", IrFloat(3), IrFrequency::Pixel), first);
    const IrValueId outputs[] = {
        f.Binary(IrOp::Fmod, a, b),
        f.Binary(IrOp::Modulo, a, b),
        f.Binary(IrOp::Max, a, b),
        f.Binary(IrOp::Min, a, b),
        f.Binary(IrOp::Step, b, a),
        f.Binary(IrOp::NotEquals, a, a),
        f.Take(f.builder.Ternary(IrOp::Clamp, a, f.Float(0.0f), f.Float(1.0f))),
        f.Take(f.builder.Ternary(IrOp::Lerp, a, b, c)),
        f.Take(f.builder.Ternary(IrOp::Smoothstep, a, b, c)),
        f.Binary(IrOp::Equals, a, a)};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(6, BakeMaterialBatchKind::Vertex).IsOk());

    CHECK(Same(f.Value(0, 0), -1.5f));
    CHECK(Same(f.Value(0, 1), 1.5f));
    CHECK(Same(f.Value(1, 0), -1.5f));
    CHECK(Same(f.Value(1, 1), 1.5f));
    CHECK(Same(f.Value(2, 2), 3.0f));
    CHECK(Same(f.Value(2, 3), 3.0f));
    CHECK(Same(f.Value(3, 2), 3.0f));
    CHECK(Same(f.Value(3, 3), 3.0f));
    // step(edge = b, x = a): a < b면 0, NaN 비교는 거짓이라 1.
    CHECK(Same(f.Value(4, 2), 1.0f));
    CHECK(Same(f.Value(4, 3), 1.0f));
    CHECK(Same(f.Value(4, 4), 0.0f));
    CHECK(f.Word(5, 2) == 1u);
    CHECK(f.Word(5, 0) == 0u);
    CHECK(f.Word(9, 2) == 0u);
    CHECK(Same(f.Value(6, 2), 0.0f));
    CHECK(Same(f.Value(6, 1), 1.0f));
    // lerp(1, 3, 0.25) = 1 + 0.25 × 2, smoothstep(0, 2, 1) = 0.5.
    CHECK(Same(f.Value(7, 4), 1.5f));
    CHECK(Same(f.Value(8, 5), 0.5f));
}

// 벡터·행렬: dot·length·distance·normalize·cross 전개식, mul(v, M)·mul(M, M)·transpose(행 우선).
TEST(BakeMaterialEvaluator_VectorAndMatrix) {
    EvalFixture f;
    uint32 color[] = {Bits(1.0f), Bits(2.0f), Bits(3.0f), Bits(4.0f)};
    uint32 normal[] = {Bits(3.0f), Bits(4.0f), Bits(0.0f)};
    uint32 matrix[9] = {};
    for (uint32 index = 0; index < 9; ++index) {
        matrix[index] = Bits(static_cast<float>(index + 1));
    }

    f.inputs.Set("VertexColor", color, 4, 1);
    f.inputs.Set("PixelNormal", normal, 3, 1);
    f.inputs.Set("TangentToWorld", matrix, 9, 1);
    const IrValueId c = f.Input("VertexColor", IrFloat(4), IrFrequency::Pixel);
    const IrValueId n = f.Input("PixelNormal", IrFloat(3), IrFrequency::Pixel);
    const IrValueId m = f.Input("TangentToWorld", IrFloatMatrix(3, 3), IrFrequency::Pixel);
    const uint8 xyz[] = {0, 1, 2};
    const IrValueId v = f.Swizzle(c, xyz);
    const IrValueId outputs[] = {f.Binary(IrOp::Dot, c, c),
                                 f.Unary(IrOp::Length, n),
                                 f.Binary(IrOp::Distance, v, n),
                                 f.Unary(IrOp::Normalize, n),
                                 f.Binary(IrOp::Cross, v, n),
                                 f.Binary(IrOp::MatrixMultiply, v, m),
                                 f.Binary(IrOp::MatrixMultiply, m, m),
                                 f.Unary(IrOp::Transpose, m)};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(BakeMaterialLanes).IsOk());

    CHECK(f.Value(0, 5) == 30.0f);
    CHECK(f.Value(1, 5) == 5.0f);
    // distance((1,2,3), (3,4,0)) = sqrt(4 + 4 + 9).
    CHECK(Same(f.Value(2, 5), platform::PlatformMath::Sqrt(17.0f)));
    const float scale = static_cast<float>(1.0 / 5.0);
    CHECK(Same(f.Value(3, 5, 0), 3.0f * scale));
    CHECK(Same(f.Value(3, 5, 1), 4.0f * scale));
    // (2·0 − 3·4, 3·3 − 1·0, 1·4 − 2·3).
    CHECK(f.Value(4, 5, 0) == -12.0f && f.Value(4, 5, 1) == 9.0f && f.Value(4, 5, 2) == -2.0f);
    // (1,2,3) × [[1,2,3],[4,5,6],[7,8,9]] = (30, 36, 42).
    CHECK(f.Value(5, 5, 0) == 30.0f && f.Value(5, 5, 1) == 36.0f && f.Value(5, 5, 2) == 42.0f);
    CHECK(f.Value(6, 5, 0) == 30.0f && f.Value(6, 5, 8) == 150.0f);
    CHECK(f.Value(7, 5, 1) == 4.0f && f.Value(7, 5, 3) == 2.0f && f.Value(7, 5, 8) == 9.0f);
}

// Double: 입력·상수는 SplitMaterialDouble 쌍, 연산은 MaterialDouble.rsh 식(tile + offset float 쌍),
// AddressDemote Wrap은 frac(tile × T) + offset이다.
TEST(BakeMaterialEvaluator_DoubleOperations) {
    EvalFixture f;
    const double positions[2][3] = {{1.0e7 + 0.75, -3.25e6, 0.5},
                                    {3.0 * 2097152.0 + 0.25, 1.0, -2.0}};
    uint32 words[2 * 6] = {};
    for (uint32 lane = 0; lane < 2; ++lane) {
        for (uint32 component = 0; component < 3; ++component) {
            const MaterialDoubleParts parts = SplitMaterialDouble(positions[lane][component]);
            words[lane * 6 + component * 2] = Bits(parts.tile);
            words[lane * 6 + component * 2 + 1] = Bits(parts.offset);
        }
    }

    f.inputs.Set("WorldPosition", words, 6, 2);
    const IrValueId w = f.Input("WorldPosition", IrDouble(3), IrFrequency::Pixel);
    const double offsets[] = {1.5, 1.5, 1.5};
    const IrValueId constant = f.Take(f.builder.DoubleConstant(offsets));
    const uint8 xy[] = {0, 1};
    const uint32 modes = IrAddressModeWrap | (IrAddressModeClamp << IrAddressModeBits);
    const IrValueId outputs[] = {f.Take(f.builder.Convert(w, IrScalar::Float)),
                                 f.Binary(IrOp::Add, w, constant),
                                 f.Binary(IrOp::LessThan, w, constant),
                                 f.Unary(IrOp::Floor, w),
                                 f.Unary(IrOp::Abs, w),
                                 f.Take(f.builder.AddressDemote(f.Swizzle(w, xy), modes)),
                                 f.Take(f.builder.Convert(constant, IrScalar::Float)),
                                 f.Binary(IrOp::Multiply, w, constant)};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(2, BakeMaterialBatchKind::Vertex).IsOk());

    for (uint32 lane = 0; lane < 2; ++lane) {
        for (uint32 component = 0; component < 3; ++component) {
            const MaterialDoubleParts parts = SplitMaterialDouble(positions[lane][component]);
            // Convert → Float는 MaterialDoubleDemote(tile × T + offset)다.
            CHECK(Same(f.Value(0, lane, component), parts.tile * TileSize + parts.offset));
            // Add는 부분마다 더한다(상수 1.5는 tile 0).
            CHECK(Same(f.Value(1, lane, component * 2), parts.tile));
            CHECK(Same(f.Value(1, lane, component * 2 + 1), parts.offset + 1.5f));
            CHECK(f.Word(2, lane, component) == (positions[lane][component] < 1.5 ? 1u : 0u));
            // Multiply: tile' = tile × (0 × T + 1.5) + 0 × offset, offset' = offset × 1.5.
            CHECK(Same(f.Value(7, lane, component * 2), parts.tile * 1.5f + 0.0f * parts.offset));
            CHECK(Same(f.Value(7, lane, component * 2 + 1), parts.offset * 1.5f));
        }
    }

    // Floor(1e7 + 0.75): tile 5, offset floor(−485759.25) = −485760.
    CHECK(Same(f.Value(3, 0, 0), 5.0f));
    CHECK(Same(f.Value(3, 0, 1), -485760.0f));
    // Abs(−3.25e6): Less(v, 0)이면 두 부분의 부호를 바꾼다.
    const MaterialDoubleParts negative = SplitMaterialDouble(-3.25e6);
    CHECK(Same(f.Value(4, 0, 2), -negative.tile));
    CHECK(Same(f.Value(4, 0, 3), -negative.offset));
    // Wrap: frac(5 × T) + offset = offset, Clamp: Demote.
    const MaterialDoubleParts x = SplitMaterialDouble(positions[0][0]);
    const MaterialDoubleParts y = SplitMaterialDouble(positions[0][1]);
    CHECK(Same(f.Value(5, 0, 0), 0.0f + x.offset));
    CHECK(Same(f.Value(5, 0, 1), y.tile * TileSize + y.offset));
    CHECK(Same(f.Value(6, 0), 1.5f));
}

// 형 계약(Extern 형이 문맥 값 테이블과 다름 — TypeMismatch), 계약 위반 연산(InvalidArgument),
// 평가 함수가 아직 없는 연산(Unsupported — IG4a2b 몫), 공급 오류(그대로), 준비 전·칸 수 범위 밖.
TEST(BakeMaterialEvaluator_FailuresNameTheValue) {
    {
        EvalFixture f;
        uint32 words[2] = {};
        f.inputs.Set("TwoSidedSign", words, 2, 1);
        const IrValueId wrong = f.Input("TwoSidedSign", IrFloat(2), IrFrequency::Pixel);
        const IrValueId outputs[] = {wrong};
        REQUIRE(f.Build(outputs));
        CHECK(f.Run(BakeMaterialLanes).Error() == ErrorCode::TypeMismatch);
        CHECK(f.evaluator.FailedValue() == f.outputs[0]);
        CHECK(f.inputs.Calls("TwoSidedSign") == 0u);
    }

    {
        EvalFixture f;
        uint32 words[1] = {Bits(1.0f)};
        f.inputs.Set("TwoSidedSign", words, 1, 1);
        const IrValueId x = f.Input("TwoSidedSign", IrFloat(1), IrFrequency::Pixel);
        const IrValueId outputs[] = {f.Unary(IrOp::Ddx, x)};
        REQUIRE(f.Build(outputs));
        CHECK(f.Run(BakeMaterialLanes).Error() == ErrorCode::Unsupported);
        CHECK(f.evaluator.FailedValue() == f.outputs[0]);
    }

    {
        EvalFixture f;
        const IrValueId w = f.Input("WorldPosition", IrDouble(3), IrFrequency::Pixel);
        const IrValueId outputs[] = {f.Unary(IrOp::WorldPositionTile, w)};
        REQUIRE(f.Build(outputs));
        // 공급에 WorldPosition이 없다: 피연산자 공급 오류가 먼저다(그 값 번호).
        CHECK(f.Run(BakeMaterialLanes).Error() == ErrorCode::NotFound);
        CHECK(f.evaluator.FailedValue() != f.outputs[0]);
        uint32 words[6] = {};
        f.inputs.Set("WorldPosition", words, 6, 1);
        CHECK(f.Run(BakeMaterialLanes).Error() == ErrorCode::InvalidArgument);
        CHECK(f.evaluator.FailedValue() == f.outputs[0]);
        CHECK(f.Run(0).Error() == ErrorCode::InvalidArgument);
        CHECK(f.Run(BakeMaterialLanes + 1).Error() == ErrorCode::InvalidArgument);
    }

    {
        SystemAllocator allocator;
        BakeMaterialEvaluator evaluator(allocator);
        TestInputs inputs;
        CHECK(evaluator.Evaluate(BakeMaterialBatch{}, inputs).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(evaluator.Slot(0).words == nullptr);
    }
}

// 결정성: 같은 입력은 두 번 평가해도 같은 bit이고, 칸 수보다 뒤 칸은 쓰지 않는다.
TEST(BakeMaterialEvaluator_Deterministic) {
    EvalFixture f;
    uint32 sign[BakeMaterialLanes] = {};
    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        sign[lane] = Bits(0.37f * static_cast<float>(lane) - 9.0f);
    }

    f.inputs.Set("TwoSidedSign", sign, 1, BakeMaterialLanes);
    const IrValueId x = f.Input("TwoSidedSign", IrFloat(1), IrFrequency::Pixel);
    const IrValueId chain = f.Binary(IrOp::Add, f.Unary(IrOp::Sin, f.Unary(IrOp::Exponential, x)),
                                     f.Binary(IrOp::Pow, f.Unary(IrOp::Abs, x), x));
    const IrValueId outputs[] = {chain};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(5, BakeMaterialBatchKind::Vertex).IsOk());
    CHECK(f.Word(0, 5) == 0u);
    uint32 first[5] = {};
    for (uint32 lane = 0; lane < 5; ++lane) {
        first[lane] = f.Word(0, lane);
    }

    REQUIRE(f.Run(BakeMaterialLanes).IsOk());
    for (uint32 lane = 0; lane < 5; ++lane) {
        CHECK(f.Word(0, lane) == first[lane]);
    }
}

// 초월 함수 특수값 행(14.9.2절 특수값 테이블 — (b) 전개식의 IEEE 결과, (c)는 C99 극한).
TEST(BakeMaterialEvaluator_TranscendentalSpecialRows) {
    EvalFixture f;
    const float lanes[] = {Infinity, -Infinity, 0.0f, -1.0f, 2.0f, QuietNaN};
    uint32 words[BakeMaterialLanes] = {};
    FillFloats(words, lanes);
    f.inputs.Set("TwoSidedSign", words, 1, BakeMaterialLanes);
    const IrValueId x = f.Input("TwoSidedSign", IrFloat(1), IrFrequency::Pixel);
    const IrOp ops[] = {IrOp::Exponential,  IrOp::Logarithm, IrOp::Logarithm10, IrOp::Logarithm2,
                        IrOp::Exponential2, IrOp::ASin,      IrOp::ACos,        IrOp::Tanh,
                        IrOp::Sinh,         IrOp::Cosh,      IrOp::ATan};
    constexpr usize OpCount = sizeof(ops) / sizeof(ops[0]);
    IrValueId outputs[OpCount] = {};
    for (usize index = 0; index < OpCount; ++index) {
        outputs[index] = f.Unary(ops[index], x);
    }

    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(6, BakeMaterialBatchKind::Vertex).IsOk());
    // 행: exp, log, log10, log2, exp2, asin, acos, tanh, sinh, cosh, atan. 칸: +Inf, −Inf, 0, −1,
    // 2, NaN.
    const float expected[OpCount][6] = {
        {Infinity, 0.0f, 1.0f, static_cast<float>(deterministic::Exp(-1.0)),
         static_cast<float>(deterministic::Exp(2.0)), QuietNaN},
        {Infinity, QuietNaN, -Infinity, QuietNaN, static_cast<float>(deterministic::Log(2.0)),
         QuietNaN},
        {Infinity, QuietNaN, -Infinity, QuietNaN, static_cast<float>(deterministic::Log10(2.0)),
         QuietNaN},
        {Infinity, QuietNaN, -Infinity, QuietNaN, 1.0f, QuietNaN},
        {Infinity, 0.0f, 1.0f, 0.5f, 4.0f, QuietNaN},
        {QuietNaN, QuietNaN, 0.0f, -TestHalfPi, QuietNaN, QuietNaN},
        {QuietNaN, QuietNaN, TestHalfPi, TestPi, QuietNaN, QuietNaN},
        {1.0f, -1.0f, 0.0f, static_cast<float>(deterministic::Tanh(-1.0)),
         static_cast<float>(deterministic::Tanh(2.0)), QuietNaN},
        {Infinity, -Infinity, 0.0f, static_cast<float>(deterministic::Sinh(-1.0)),
         static_cast<float>(deterministic::Sinh(2.0)), QuietNaN},
        {Infinity, Infinity, 1.0f, static_cast<float>(deterministic::Cosh(-1.0)),
         static_cast<float>(deterministic::Cosh(2.0)), QuietNaN},
        {TestHalfPi, -TestHalfPi, 0.0f, static_cast<float>(deterministic::Atan(-1.0)),
         static_cast<float>(deterministic::Atan(2.0)), QuietNaN}};
    for (usize index = 0; index < OpCount; ++index) {
        for (uint32 lane = 0; lane < 6; ++lane) {
            CHECK(Same(f.Value(static_cast<uint32>(index), lane), expected[index][lane]));
        }
    }
}

// Double 나머지 연산(MaterialDouble.rsh): Divide(역수 식), Min·Max, IntegerTile 뒤
// Ceil·Round·Truncate, Negate, Equals·NotEquals, 벡터 조건 Select(성분마다 두 word), Splat·Append,
// Double ↔ 정수 변환.
TEST(BakeMaterialEvaluator_DoubleRemainingOperations) {
    EvalFixture f;
    const double positions[2][3] = {{1.0e7 + 0.75, -3.25e6, 0.5},
                                    {3.0 * 2097152.0 + 0.25, 1.0, -2.0}};
    uint32 words[2 * 6] = {};
    for (uint32 lane = 0; lane < 2; ++lane) {
        for (uint32 component = 0; component < 3; ++component) {
            const MaterialDoubleParts parts = SplitMaterialDouble(positions[lane][component]);
            words[lane * 6 + component * 2] = Bits(parts.tile);
            words[lane * 6 + component * 2 + 1] = Bits(parts.offset);
        }
    }

    f.inputs.Set("WorldPosition", words, 6, 2);
    const IrValueId w = f.Input("WorldPosition", IrDouble(3), IrFrequency::Pixel);
    const double constants[] = {2.0, -0.5, 3.0};
    const IrValueId c = f.Take(f.builder.DoubleConstant(constants));
    const uint8 first[] = {0};
    const uint8 rest[] = {1, 2};
    const IrValueId x = f.Swizzle(w, first);
    const IrValueId integer = f.Take(f.builder.Convert(w, IrScalar::Int));
    const IrValueId outputs[] = {f.Binary(IrOp::Divide, w, c),
                                 f.Binary(IrOp::Min, w, c),
                                 f.Binary(IrOp::Max, w, c),
                                 f.Unary(IrOp::Ceil, w),
                                 f.Unary(IrOp::Round, w),
                                 f.Unary(IrOp::Truncate, w),
                                 f.Unary(IrOp::Negate, w),
                                 f.Binary(IrOp::Equals, w, w),
                                 f.Binary(IrOp::NotEquals, w, c),
                                 f.Take(f.builder.Select(f.Binary(IrOp::LessThan, w, c), w, c)),
                                 f.Take(f.builder.Splat(x, 3)),
                                 f.Take(f.builder.Append(x, f.Swizzle(w, rest))),
                                 integer,
                                 f.Take(f.builder.Convert(w, IrScalar::UInt)),
                                 f.Take(f.builder.Convert(integer, IrScalar::Double))};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(2, BakeMaterialBatchKind::Vertex).IsOk());

    for (uint32 lane = 0; lane < 2; ++lane) {
        for (uint32 component = 0; component < 3; ++component) {
            const MaterialDoubleParts v = SplitMaterialDouble(positions[lane][component]);
            const MaterialDoubleParts k = SplitMaterialDouble(constants[component]);
            const float inverse =
                (1.0f / (k.offset * (1.0f / TileSize) + k.tile)) * (1.0f / TileSize);
            const uint32 tileWord = component * 2;
            const uint32 offsetWord = component * 2 + 1;
            CHECK(Same(f.Value(0, lane, tileWord), v.tile * inverse));
            CHECK(Same(f.Value(0, lane, offsetWord), v.offset * inverse));
            const bool less = positions[lane][component] < constants[component];
            const MaterialDoubleParts low = less ? v : k;
            const MaterialDoubleParts high = less ? k : v;
            CHECK(Same(f.Value(1, lane, tileWord), low.tile) &&
                  Same(f.Value(1, lane, offsetWord), low.offset));
            CHECK(Same(f.Value(2, lane, tileWord), high.tile) &&
                  Same(f.Value(2, lane, offsetWord), high.offset));
            CHECK(Same(f.Value(6, lane, tileWord), -v.tile) &&
                  Same(f.Value(6, lane, offsetWord), -v.offset));
            CHECK(f.Word(7, lane, component) == 1u);
            CHECK(f.Word(8, lane, component) == 1u);
            CHECK(Same(f.Value(9, lane, tileWord), low.tile) &&
                  Same(f.Value(9, lane, offsetWord), low.offset));
            const MaterialDoubleParts first0 = SplitMaterialDouble(positions[lane][0]);
            CHECK(Same(f.Value(10, lane, tileWord), first0.tile) &&
                  Same(f.Value(10, lane, offsetWord), first0.offset));
            CHECK(Same(f.Value(11, lane, tileWord), v.tile) &&
                  Same(f.Value(11, lane, offsetWord), v.offset));
            // Convert → 정수는 (int)MaterialDoubleDemote(x)다(이 값들은 범위 안 — 0 쪽으로 자른다).
            const float demoted = v.tile * TileSize + v.offset;
            CHECK(f.Word(12, lane, component) == static_cast<uint32>(static_cast<int32>(demoted)));
            CHECK(f.Word(13, lane, component) ==
                  (demoted < 0.0f ? 0u : static_cast<uint32>(demoted)));
            // 정수 → Double은 MaterialDoublePromote((float)x)다(tile 0).
            CHECK(Same(f.Value(14, lane, tileWord), 0.0f));
            CHECK(Same(f.Value(14, lane, offsetWord),
                       static_cast<float>(static_cast<int32>(demoted))));
        }
    }

    // 1e7 + 0.75: tile 5, offset −485759.25 → ceil −485759, round −485759, trunc −485759.
    CHECK(Same(f.Value(3, 0, 0), 5.0f) && Same(f.Value(3, 0, 1), -485759.0f));
    CHECK(Same(f.Value(4, 0, 1), -485759.0f));
    CHECK(Same(f.Value(5, 0, 1), -485759.0f));
    // 3 × T + 0.25: tile 3, offset 0.25 → ceil 1, round 0, trunc 0.
    CHECK(Same(f.Value(3, 1, 1), 1.0f));
    CHECK(Same(f.Value(4, 1, 1), 0.0f));
    CHECK(Same(f.Value(5, 1, 1), 0.0f));
}

// Bool 논리, 인자 있는 Extern(인자 칸이 공급에 간다), 벡터 상수 지수 pow, 좁은 조건 Branch.
TEST(BakeMaterialEvaluator_LogicArgumentsAndNarrowBranch) {
    EvalFixture f;
    const float signs[] = {-1.0f, 2.0f, 0.5f, -3.0f};
    uint32 sign[BakeMaterialLanes] = {};
    FillFloats(sign, signs);
    uint32 coordinates[BakeMaterialLanes * 2] = {};
    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        coordinates[lane * 2] = Bits(0.25f * static_cast<float>(lane));
        coordinates[lane * 2 + 1] = Bits(-1.0f);
    }

    const uint32 time[] = {Bits(-1.0f)};
    uint32 normal[BakeMaterialLanes * 3] = {};
    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        normal[lane * 3] = Bits(-3.0f);
        normal[lane * 3 + 1] = Bits(-2.0f);
        normal[lane * 3 + 2] = Bits(4.0f);
    }

    f.inputs.Set("TwoSidedSign", sign, 1, BakeMaterialLanes);
    f.inputs.Set("TexCoord", coordinates, 2, BakeMaterialLanes);
    f.inputs.Set("Time", time, 1, 1);
    f.inputs.Set("PixelNormal", normal, 3, BakeMaterialLanes);
    f.inputs.Set("VertexColor", normal, 4, 1);
    const IrValueId x = f.Input("TwoSidedSign", IrFloat(1), IrFrequency::Pixel);
    const IrValueId positive = f.Binary(IrOp::GreaterThan, x, f.Float(0.0f));
    const IrValueId small = f.Binary(IrOp::LessThan, x, f.Float(1.0f));
    const uint32 channels[] = {3u};
    const IrValueId channel = f.Take(f.builder.UIntConstant(channels));
    const IrValueId channelArgument[] = {channel};
    const IrValueId uv = f.Take(f.builder.Extern(ContextIndex("TexCoord"), IrExternVariant::Current,
                                                 IrFloat(2), IrFrequency::Pixel, channelArgument));
    const IrValueId n = f.Input("PixelNormal", IrFloat(3), IrFrequency::Pixel);
    const float squares[] = {2.0f, 2.0f, 2.0f};
    const float mixed[] = {2.0f, 2.0f, 3.0f};
    const IrValueId t = f.Input("Time", IrFloat(1), IrFrequency::Uniform);
    const IrValueId color = f.Input("VertexColor", IrFloat(4), IrFrequency::Pixel);
    const uint8 first[] = {0};
    const IrValueId outputs[] = {
        f.Unary(IrOp::Not, positive),
        f.Binary(IrOp::And, positive, small),
        f.Binary(IrOp::Or, positive, small),
        uv,
        f.Binary(IrOp::Pow, n, f.Take(f.builder.FloatConstant(squares))),
        f.Binary(IrOp::Pow, n, f.Take(f.builder.FloatConstant(mixed))),
        f.Take(f.builder.Branch(f.Binary(IrOp::GreaterThan, t, f.Float(0.0f)),
                                f.Swizzle(color, first), x))};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(4, BakeMaterialBatchKind::Vertex).IsOk());

    const uint32 notPositive[] = {1u, 0u, 0u, 1u};
    const uint32 both[] = {0u, 0u, 1u, 0u};
    const uint32 either[] = {1u, 1u, 1u, 1u};
    for (uint32 lane = 0; lane < 4; ++lane) {
        CHECK(f.Word(0, lane) == notPositive[lane]);
        CHECK(f.Word(1, lane) == both[lane]);
        CHECK(f.Word(2, lane) == either[lane]);
        CHECK(f.Value(3, lane, 0) == 0.25f * static_cast<float>(lane));
        // 지수가 모든 성분 2.0인 리터럴이면 x × x(음수 밑도 값), 성분이 다르면 전개식(음수 밑 NaN).
        CHECK(Same(f.Value(4, lane, 0), 9.0f) && Same(f.Value(4, lane, 1), 4.0f) &&
              Same(f.Value(4, lane, 2), 16.0f));
        CHECK(Same(f.Value(5, lane, 0), QuietNaN) && Same(f.Value(5, lane, 1), QuietNaN) &&
              Same(f.Value(5, lane, 2), static_cast<float>(deterministic::Pow(4.0, 3.0))));
        // Time이 음수라 좁은 조건은 거짓 — x 쪽.
        CHECK(Same(f.Value(6, lane), signs[lane]));
    }

    // TexCoord 인자(채널 3)는 평가기가 먼저 계산해 공급에 넘긴다. Branch는 좁은 조건이 거짓이라
    // 참 쪽(VertexColor)을 계산하지 않는다.
    CHECK(f.inputs.Calls("TexCoord") == 1u);
    CHECK(f.inputs.lastArgumentCount == 1u && f.inputs.lastArgumentWord == 3u);
    CHECK(f.Out(6).wide);
    CHECK(f.inputs.Calls("VertexColor") == 0u);
}

// 연산 테이블의 평가 함수 칸: IG4a2a는 85칸을 채운다(빈 칸은 IG4a2b의 11칸과 Custom 셋).
TEST(BakeMaterialEvaluator_OperationFunctions) {
    usize empty = 0;
    for (uint32 index = 0; index < IrOpCount; ++index) {
        empty += OperationEvalFunction(static_cast<IrOp>(index)) == nullptr ? 1 : 0;
    }

    CHECK(empty == 14);
    CHECK(OperationEvalFunction(IrOp::CustomCall) == nullptr);
    CHECK(OperationEvalFunction(IrOp::Ddx) == nullptr);
    CHECK(OperationEvalFunction(IrOp::WorldPositionTile) == &OpContract);
    CHECK(OperationEvalFunction(IrOp::Branch) == &OpSelect);
    CHECK(OperationEvalFunction(static_cast<IrOp>(IrOpCount)) == nullptr);
}

} // namespace bake_material_evaluator_tests_file
