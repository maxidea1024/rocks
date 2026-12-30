#include <PlumeTestFixtures/PlumeScriptOpTestEnv.h>

#include <Base/InitializerList.h>

#include <stdio.h>
#include <TestSupport/Test.h>

// 연산 낮추기 시험 둘째 묶음이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.5·6.12.6절):
// VM 난수(Rand 셋 범위), seed 난수(C++ 기준 구현 rand3·rand4 값·호출 번호·두 번 번역), 해시(기준
// 구현 값·더한 입력·float 판 접기), 행렬(전치·행·곱·벡터 곱·변환)·Cross, ExecIndex.
namespace rocks::plume_compiler_test {

namespace {

// seed 난수 기준 구현 상수다(UE NiagaraEmitterInstanceShader.usf rand3·rand4).
constexpr uint32 OpRandMultiplier = 1664525u;
constexpr uint32 OpRandIncrement = 1013904223u;
constexpr uint32 OpRandRounds = 2;
constexpr uint32 OpRandSeedShift = 16;
constexpr uint32 OpRandMantissaShift = 8;
constexpr uint32 OpRandMantissaMask = 0x00FFFFFFu;
constexpr float OpRandMantissaScale = 1.0f / 16777216.0f;
constexpr float OpRandMantissaRange = 16777216.0f;
constexpr usize OpRandLanes = 4;

// 해시 기준 구현 상수다(UE hash_single·hash).
constexpr int32 OpHashXor = 61;
constexpr int32 OpHashShiftHigh = 16;
constexpr uint32 OpHashShiftAdd = 3;
constexpr int32 OpHashShiftMix = 4;
constexpr uint32 OpHashMultiplier = 0x27D4EB2Du;
constexpr int32 OpHashShiftFinal = 15;
constexpr uint32 OpHashSecondMultiplier = 31u;

constexpr usize OpMatrixSide = 4;
constexpr usize OpMatrixComponents = 16;
constexpr uint32 OpMatrixInfinityBits = 0x7F800000u;
constexpr uint32 OpMatrixNanBits = 0x7FC00000u;

constexpr int32 OpSeed1 = 7;
constexpr int32 OpSeed2 = -11;
constexpr int32 OpSeed3 = 13;

float OpRandToUnit(uint32 value) noexcept {
    return static_cast<float>((value >> OpRandMantissaShift) & OpRandMantissaMask) *
           OpRandMantissaScale;
}

uint32 OpRandLcg(int32 seed) noexcept {
    return static_cast<uint32>(seed) * OpRandMultiplier + OpRandIncrement;
}

// UE rand3(int3(s1, s2, c | (s3 << 16))) 기준 구현이다(정수 감김).
void OpRandReference3(int32 counter, float (&out)[OpRandLanes]) noexcept {
    uint32 v[3] = {
        OpRandLcg(OpSeed1), OpRandLcg(OpSeed2),
        OpRandLcg(static_cast<int32>(static_cast<uint32>(counter) |
                                     (static_cast<uint32>(OpSeed3) << OpRandSeedShift)))};
    for (uint32 round = 0; round < OpRandRounds; ++round) {
        v[0] += v[1] * v[2];
        v[1] += v[2] * v[0];
        v[2] += v[0] * v[1];
    }

    for (usize lane = 0; lane < 3; ++lane) {
        out[lane] = OpRandToUnit(v[lane]);
    }

    out[3] = 0.0f;
}

// UE rand4(int4(c, s1, s2, s3)) 기준 구현이다.
void OpRandReference4(int32 counter, float (&out)[OpRandLanes]) noexcept {
    uint32 v[OpRandLanes] = {OpRandLcg(counter), OpRandLcg(OpSeed1), OpRandLcg(OpSeed2),
                             OpRandLcg(OpSeed3)};
    for (uint32 round = 0; round < OpRandRounds; ++round) {
        v[0] += v[1] * v[3];
        v[1] += v[2] * v[0];
        v[2] += v[0] * v[1];
        v[3] += v[1] * v[2];
    }

    for (usize lane = 0; lane < OpRandLanes; ++lane) {
        out[lane] = OpRandToUnit(v[lane]);
    }
}

// UE hash_single 기준 구현이다(>>는 산술 — HLSL int).
int32 OpHashSingle(int32 a) noexcept {
    int32 x = (a ^ OpHashXor) ^ (a >> OpHashShiftHigh);
    x = static_cast<int32>(static_cast<uint32>(x) + (static_cast<uint32>(x) << OpHashShiftAdd));
    x ^= x >> OpHashShiftMix;
    x = static_cast<int32>(static_cast<uint32>(x) * OpHashMultiplier);
    return x ^ (x >> OpHashShiftFinal);
}

int32 OpHashPairReference(int32 a, int32 b) noexcept {
    return OpHashSingle(a) ^
           OpHashSingle(static_cast<int32>(static_cast<uint32>(b) * OpHashSecondMultiplier));
}

float OpHashToFloat(int32 hash) noexcept {
    return static_cast<float>(static_cast<uint32>(hash) & OpRandMantissaMask) * OpRandMantissaScale;
}

OpTestArg OpSeedArgs(usize index) noexcept {
    const int32 seeds[] = {OpSeed1, OpSeed2, OpSeed3};
    return OpTestInt(seeds[index]);
}

// X 인자와 seed 셋이다.
struct OpSeededArgs {
    OpTestArg args[4];
};

OpSeededArgs OpSeeded(const OpTestArg& x) noexcept {
    return {{x, OpSeedArgs(0), OpSeedArgs(1), OpSeedArgs(2)}};
}

// 행 번호 값(1부터)으로 채운 4 × 4 행렬이다(성분 번호 행 × 4 + 열).
OpTestArg OpMatrixArg(float base, float step) noexcept {
    OpTestArg arg;
    arg.type = "matrix";
    for (usize index = 0; index < OpMatrixComponents; ++index) {
        arg.bits[index] = FloatBits(base + step * static_cast<float>(index));
    }

    arg.count = OpMatrixComponents;
    return arg;
}

float OpMatrixAt(const OpTestArg& arg, usize row, usize column) noexcept {
    return platform::BitCast<float>(arg.bits[row * OpMatrixSide + column]);
}

// C[i][j] = Σk A[i][k] × B[k][j](k 순서 mul 뒤 mul·add — 7.12절 mad와 같은 값).
void OpMatrixMultiplyReference(const float (&a)[OpMatrixComponents],
                               const float (&b)[OpMatrixComponents],
                               float (&out)[OpMatrixComponents]) noexcept {
    for (usize row = 0; row < OpMatrixSide; ++row) {
        for (usize column = 0; column < OpMatrixSide; ++column) {
            float sum = a[row * OpMatrixSide] * b[column];
            for (usize k = 1; k < OpMatrixSide; ++k) {
                sum = a[row * OpMatrixSide + k] * b[k * OpMatrixSide + column] + sum;
            }

            out[row * OpMatrixSide + column] = sum;
        }
    }
}

void OpMatrixFloats(const OpTestArg& arg, float (&out)[OpMatrixComponents]) noexcept {
    for (usize index = 0; index < OpMatrixComponents; ++index) {
        out[index] = platform::BitCast<float>(arg.bits[index]);
    }
}

bool OpRandReport(bool passed, const char* what) noexcept {
    if (!passed) {
        fprintf(stderr, "Plume op case failed: %s\n", what);
    }

    return passed;
}

} // namespace

TEST(PlumeCompiler_OpRandomRanges) {
    // Rand·Rand Float는 VM random(a) — [0, a), Rand Integer·Int 입력은 randomi — [0, a) 정수.
    ScriptEnv env;
    {
        const OpTestArg args[] = {OpTestFloat(2.0f)};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::Rand", args, "float");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        bool varied = false;
        for (usize row = 0; row < OpTestRows; ++row) {
            CHECK(run.Float(0, row) >= 0.0f && run.Float(0, row) < 2.0f);
            varied = varied || run.Float(0, row) != run.Float(0, 0);
        }

        CHECK(varied);
    }

    {
        const OpTestArg args[] = {OpTestInt(5)};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::Rand Integer", args, "int");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        for (usize row = 0; row < OpTestRows; ++row) {
            CHECK(run.Int(0, row) >= 0 && run.Int(0, row) < 5);
        }
    }

    {
        const OpTestArg args[] = {OpTestFloats("vec3", {1.0f, 10.0f, 100.0f})};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::Rand Float", args, "vec3");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        const float limits[] = {1.0f, 10.0f, 100.0f};
        for (uint32 component = 0; component < 3; ++component) {
            CHECK(run.Float(component) >= 0.0f && run.Float(component) < limits[component]);
        }
    }
}

TEST(PlumeCompiler_OpSeededRandom) {
    // seed 난수는 UE rand3·rand4 기준 구현과 bit가 같다. 호출 번호 c는 번역마다 1부터다.
    ScriptEnv env;
    float lanes[OpRandLanes] = {};
    OpRandReference3(1, lanes);
    {
        const OpSeededArgs seeded = OpSeeded(OpTestFloat(3.0f));
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::SeededRand Float", seeded.args, "float");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, seeded.args);
        CHECK(run.Float() == lanes[0] * 3.0f);
        // 행마다 같은 값이다(seed가 행에 무관).
        CHECK(run.Float(0, OpTestRows - 1) == run.Float());
    }

    {
        const OpSeededArgs seeded = OpSeeded(OpTestFloats("vec3", {1.0f, 2.0f, 4.0f}));
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::SeededRand", seeded.args, "vec3");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, seeded.args);
        CHECK(run.Float(0) == lanes[0] * 1.0f);
        CHECK(run.Float(1) == lanes[1] * 2.0f);
        CHECK(run.Float(2) == lanes[2] * 4.0f);
    }

    {
        // SeededRand(int)은 [0, X](× (X + 1)), SeededRand Integer는 [0, X)(× X). X = 25면 이
        // seed의 r × 25와 r × 26이 정수 경계를 사이에 두어 두 판이 다른 값이다.
        constexpr int32 range = 25;
        const OpSeededArgs seeded = OpSeeded(OpTestInt(range));
        int32 results[2] = {};
        for (const bool integer : {false, true}) {
            ScriptDoc doc(env);
            const StringView op = integer ? StringView("Numeric::SeededRand Integer")
                                          : StringView("Numeric::SeededRand");
            const PlumeCompiledScript compiled = OpTestCompile(env, doc, op, seeded.args, "int");
            REQUIRE(compiled.succeeded);
            OpTestRun run(compiled, seeded.args);
            const float scale = static_cast<float>(integer ? range : range + 1);
            results[integer ? 1 : 0] = run.Int();
            CHECK(run.Int() == static_cast<int32>(lanes[0] * scale));
        }

        CHECK(results[0] != results[1]);
    }

    {
        // 4성분은 rand4다.
        float wide[OpRandLanes] = {};
        OpRandReference4(1, wide);
        const OpSeededArgs seeded = OpSeeded(OpTestFloats("vec4", {1.0f, 1.0f, 1.0f, 1.0f}));
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::SeededRand Float", seeded.args, "vec4");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, seeded.args);
        for (uint32 lane = 0; lane < OpRandLanes; ++lane) {
            CHECK(run.Float(lane) == wide[lane]);
        }
    }

    {
        // 행렬 X는 없다(UE rand(float4x4) 없음).
        const OpSeededArgs seeded = OpSeeded(OpMatrixArg(1.0f, 1.0f));
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::SeededRand Float", seeded.args, "float");
        CHECK(!compiled.succeeded);
        CHECK(CountMessages(compiled, PlumeCompileMessageCode::IncompatibleOperandTypes) == 1);
    }
}

TEST(PlumeCompiler_OpSeededRandomCounter) {
    // 같은 seed의 두 연산은 호출 번호 1·2로 값이 다르다. 같은 문서를 두 번 번역하면 같은 값이다.
    ScriptEnv env;
    float first[OpRandLanes] = {};
    float second[OpRandLanes] = {};
    OpRandReference3(1, first);
    OpRandReference3(2, second);
    ScriptDoc doc(env);
    const Guid ops[] = {doc.Op("Numeric::SeededRand Float"), doc.Op("Numeric::SeededRand Float")};
    const Guid x = doc.Input(OpTestInputNames[0], "float", PlumeInputUsage::Parameter);
    const StringView seedPins[] = {"Seed 1", "Seed 2", "Seed 3"};
    Guid seeds[3];
    for (usize index = 0; index < 3; ++index) {
        seeds[index] = doc.Input(OpTestInputNames[index + 1], "int", PlumeInputUsage::Parameter);
    }

    for (const Guid op : ops) {
        doc.Connect(x, "Output", op, "Max");
        for (usize index = 0; index < 3; ++index) {
            doc.Connect(seeds[index], "Output", op, seedPins[index]);
        }
    }

    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid set = doc.MapSet({{"Particles.R", "float"}, {"Particles.S", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(ops[0], "Result", set, "Particles.R");
    doc.Connect(ops[1], "Result", set, "Particles.S");
    doc.Connect(set, "Dest", output, "Source");
    const OpSeededArgs seeded = OpSeeded(OpTestFloat(1.0f));
    float values[2][2] = {};
    for (usize pass = 0; pass < 2; ++pass) {
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, seeded.args);
        values[pass][0] = run.Float();
        values[pass][1] = run.run.OutFloat("Particles.S", 0, 0);
    }

    CHECK(values[0][0] != values[0][1]);
    CHECK((values[0][0] == first[0] && values[0][1] == second[0]) ||
          (values[0][0] == second[0] && values[0][1] == first[0]));
    CHECK(values[1][0] == values[0][0]);
    CHECK(values[1][1] == values[0][1]);
}

TEST(PlumeCompiler_OpHash) {
    // Hash Integer는 hash(a, b)를 왼쪽부터 접고, Hash Float는 24 bit를 [0, 1)로 바꾸며 셋째부터
    // float 판 hash_float(f, b)로 접는다.
    constexpr int32 a = -123456789;
    constexpr int32 b = 987654;
    constexpr int32 c = 42;
    ScriptEnv env;
    {
        const OpTestArg args[] = {OpTestInt(a), OpTestInt(b)};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::Hash Integer", args, "int", "int");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        CHECK(run.Int() == OpHashPairReference(a, b));
    }

    {
        const OpTestArg args[] = {OpTestInt(a), OpTestInt(b), OpTestInt(c)};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::Hash Integer", args, "int", "int");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        CHECK(run.Int() == OpHashPairReference(OpHashPairReference(a, b), c));
    }

    {
        const OpTestArg args[] = {OpTestInt(a), OpTestInt(b)};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::Hash Float", args, "float", "int");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        CHECK(run.Float() == OpHashToFloat(OpHashPairReference(a, b)));
    }

    {
        const OpTestArg args[] = {OpTestInt(a), OpTestInt(b), OpTestInt(c)};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::Hash Float", args, "float", "int");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        const float firstHash = OpHashToFloat(OpHashPairReference(a, b));
        const int32 scaled = static_cast<int32>(firstHash * OpRandMantissaRange);
        CHECK(run.Float() == OpHashToFloat(OpHashPairReference(scaled, c)));
        CHECK(run.Float() >= 0.0f && run.Float() < 1.0f);
    }
}

TEST(PlumeCompiler_OpMatrix) {
    // 행렬 성분 번호는 행 × 4 + 열(UE FMatrix44f, 행 벡터 규약)이다.
    ScriptEnv env;
    const OpTestArg m = OpMatrixArg(1.0f, 1.0f);
    {
        const OpTestArg args[] = {m};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Matrix::Transpose", args, "matrix");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        for (usize row = 0; row < OpMatrixSide; ++row) {
            for (usize column = 0; column < OpMatrixSide; ++column) {
                CHECK(run.Float(static_cast<uint32>(row * OpMatrixSide + column)) ==
                      OpMatrixAt(m, column, row));
            }
        }
    }

    const StringView rows[] = {"Matrix::Row0", "Matrix::Row1", "Matrix::Row2", "Matrix::Row3"};
    for (usize row = 0; row < OpMatrixSide; ++row) {
        const OpTestArg args[] = {m};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled = OpTestCompile(env, doc, rows[row], args, "vec4");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        for (usize column = 0; column < OpMatrixSide; ++column) {
            CHECK(run.Float(static_cast<uint32>(column)) == OpMatrixAt(m, row, column));
        }
    }

    {
        // 왼쪽부터 (A × B) × C. 값은 반올림이 생겨 A × (B × C)와 bit가 다르다(접는 방향을 가린다).
        const OpTestArg a = OpMatrixArg(0.1f, 0.37f);
        const OpTestArg b = OpMatrixArg(-2.3f, 0.71f);
        const OpTestArg c = OpMatrixArg(1.7f, -0.13f);
        float af[OpMatrixComponents] = {};
        float bf[OpMatrixComponents] = {};
        float cf[OpMatrixComponents] = {};
        OpMatrixFloats(a, af);
        OpMatrixFloats(b, bf);
        OpMatrixFloats(c, cf);
        float product[OpMatrixComponents] = {};
        float expected[OpMatrixComponents] = {};
        OpMatrixMultiplyReference(af, bf, product);
        OpMatrixMultiplyReference(product, cf, expected);
        float right[OpMatrixComponents] = {};
        float rightFold[OpMatrixComponents] = {};
        OpMatrixMultiplyReference(bf, cf, right);
        OpMatrixMultiplyReference(af, right, rightFold);
        bool differs = false;
        for (usize index = 0; index < OpMatrixComponents; ++index) {
            differs = differs || FloatBits(expected[index]) != FloatBits(rightFold[index]);
        }

        CHECK(differs);
        const OpTestArg args[] = {a, b, c};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Matrix::MatrixMultiply", args, "matrix", "matrix");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        for (usize index = 0; index < OpMatrixComponents; ++index) {
            CHECK(run.Float(static_cast<uint32>(index)) == expected[index]);
        }
    }

    {
        // HLSL mul(V, M): R[j] = Σk V[k] × M[k][j].
        const float v[] = {1.0f, 2.0f, 3.0f, 4.0f};
        const OpTestArg args[] = {m, OpTestFloats("vec4", {v[0], v[1], v[2], v[3]})};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Matrix::MatrixVectorMultiply", args, "vec4");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        for (usize column = 0; column < OpMatrixSide; ++column) {
            float sum = v[0] * OpMatrixAt(m, 0, column);
            for (usize k = 1; k < OpMatrixSide; ++k) {
                sum = v[k] * OpMatrixAt(m, k, column) + sum;
            }

            CHECK(run.Float(static_cast<uint32>(column)) == sum);
        }
    }

    {
        // TransformPosition은 4행을 더한다. TransformVector는 w = 0 항을 내지 않아 4행이
        // 무한·NaN이어도 오염되지 않는다.
        OpTestArg poisoned = m;
        poisoned.bits[12] = OpMatrixInfinityBits;
        poisoned.bits[13] = OpMatrixNanBits;
        poisoned.bits[14] = OpMatrixInfinityBits;
        const float v[] = {1.0f, -2.0f, 0.5f};
        for (const bool position : {true, false}) {
            const OpTestArg args[] = {
                position ? m : poisoned,
                OpTestFloats(position ? "position" : "vec3", {v[0], v[1], v[2]})};
            ScriptDoc doc(env);
            const StringView op = position ? StringView("Matrix::TransformPosition")
                                           : StringView("Matrix::TransformVector");
            const PlumeCompiledScript compiled =
                OpTestCompile(env, doc, op, args, position ? "position" : "vec3");
            REQUIRE(compiled.succeeded);
            OpTestRun run(compiled, args);
            for (usize column = 0; column < 3; ++column) {
                float sum = v[0] * OpMatrixAt(m, 0, column);
                for (usize k = 1; k < 3; ++k) {
                    sum = v[k] * OpMatrixAt(m, k, column) + sum;
                }

                if (position) {
                    sum = sum + OpMatrixAt(m, 3, column);
                }

                CHECK(OpRandReport(run.Float(static_cast<uint32>(column)) == sum,
                                   position ? "TransformPosition" : "TransformVector"));
            }
        }
    }

    {
        const OpTestArg args[] = {OpTestFloats("vec3", {1.0f, 2.0f, 3.0f}),
                                  OpTestFloats("vec3", {4.0f, 5.0f, 6.0f})};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Vector3::Cross", args, "vec3");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        CHECK(run.Float(0) == -3.0f);
        CHECK(run.Float(1) == 6.0f);
        CHECK(run.Float(2) == -3.0f);
    }
}

TEST(PlumeCompiler_OpExecIndex) {
    // ExecIndex는 실행 안 행 번호다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const PlumeCompiledScript compiled = OpTestCompile(env, doc, "Util::ExecIndex", {}, "int");
    REQUIRE(compiled.succeeded);
    OpTestRun run(compiled, {});
    for (usize row = 0; row < OpTestRows; ++row) {
        CHECK(run.Int(0, row) == static_cast<int32>(row));
    }
}

} // namespace rocks::plume_compiler_test
