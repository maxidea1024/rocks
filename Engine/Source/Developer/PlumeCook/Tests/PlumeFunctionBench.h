#pragma once

#include "PlumeModuleBench.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Hash/Fnv1a.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Plume/PlumeLibraryEnums.h>
#include <Plume/PlumeScriptRole.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeCustomCodeNodeProperties.generated.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <PlumeSchema/PlumeOpNodeProperties.generated.h>
#include <PlumeSchema/PlumeSelectNodeProperties.generated.h>

#include <stdio.h>

// 라이브러리 함수 golden 시험 틀이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.16-AddVelocity.ko.md PU4f2c2 시험): 함수 호출을 입자 생성 사슬에 넣는 이미터
// (BenchFunctionEmitter), VM 규칙(7.12절) 기준 연산, seed 난수 기준 구현(6.12.5절 rand3·rand4),
// 같은 시스템의 probe가 낸 bit를 쓰는 기대값 테이블(FunctionProbes — PUD104: sin·cos·acos·pow,
// 그리고 제 시험이 bit로 고정한 부품 라이브러리 함수 호출).
//
// 사용 예:
//   ModuleBench scripts;
//   REQUIRE(scripts.ImportAll());
//   FunctionProbes probes;
//   for (usize pass = 0; pass < FunctionProbePasses; ++pass) {
//       probes.Begin();
//       Expected(probes, out);              // 모르는 probe는 0을 돌려주고 적어 둔다
//       probes.Prune();                     // 이 패스가 찾지 않은 probe를 지운다
//       BenchFunctionEmitter bench(scripts);
//       ... 호출을 넣는다 ...
//       probes.Add(bench);                  // 적어 둔 probe를 모두 넣는다
//       BenchFunctionCompile compiled(bench, false);
//       BenchExecution run(compiled.compiled.data);
//       const bool same = probes.Read(run); // 앞서 읽은 probe bit가 그대로인가
//       if (probes.Complete()) { ... same을 단언하고 out과 실행 값을 비교 ... }
//   }
namespace rocks::plume_cook_test {

// ---- VM 규칙 연산(7.12절) ----

// VM 나눗셈·rsq·sqrt의 0 보호 문턱이다(UE VectorVM Epsilon).
inline constexpr float VmGuardEpsilon = 1.0e-8f;
// UE 셰이더 PI·TWO_PI다(번역기 낮추기와 같은 float 계산).
inline constexpr float VmPi = 3.1415926535897932f;
inline constexpr float VmTwoPi = VmPi * 2.0f;
inline constexpr usize VmVector2 = 2;
inline constexpr usize VmVector3 = 3;
inline constexpr usize VmVector4 = 4;
// VM f2i 범위 끝(2³¹)이다: |x| < 이 값이면 0 쪽 자름, 넘으면 포화.
inline constexpr float VmF2iLimit = 2147483648.0f;

struct VmVec3 {
    float v[VmVector3] = {};
};

struct VmQuat {
    float v[VmVector4] = {};
};

struct VmVec2 {
    float v[VmVector2] = {};
};

// vec4·color 값이다.
struct VmVec4 {
    float v[VmVector4] = {};
};

// mad: a × b + c(곱 다음 덧셈 — 반올림 두 번, VM Madd).
inline float VmMadd(float a, float b, float c) noexcept {
    const float product = a * b;
    return product + c;
}

// VM `floor`·`ceil`이다(0 쪽 자른 값에서 ±1 보정 — 시험 값은 |x| < 2⁶³).
inline float VmFloor(float value) noexcept {
    const float truncated = static_cast<float>(static_cast<int64>(value));
    return truncated > value ? truncated - 1.0f : truncated;
}

inline float VmCeil(float value) noexcept {
    const float truncated = static_cast<float>(static_cast<int64>(value));
    return truncated < value ? truncated + 1.0f : truncated;
}

// VM `f2i`다(PlumeVmKernelBody FloatToInt — 0 쪽 자름, NaN → 0, 범위 밖은 int32 끝으로 포화).
inline int32 VmF2i(float value) noexcept {
    if (VmF2iLimit <= value) {
        return NumericLimits<int32>::Max();
    }

    if (value <= -VmF2iLimit) {
        return NumericLimits<int32>::Min();
    }

    const float magnitude = value < 0.0f ? -value : value;
    return magnitude < VmF2iLimit ? static_cast<int32>(value) : 0;
}

// GuardedDiv: |b| > ε이면 a ÷ b, 아니면 0.
inline float VmDiv(float a, float b) noexcept {
    const float magnitude = b < 0.0f ? -b : b;
    return VmGuardEpsilon < magnitude ? a / b : 0.0f;
}

// VM `fmod`다(7.12절: |b| ≤ 1e−8이면 0, 아니면 a − b × trunc(a ÷ b)).
inline float VmFmod(float a, float b) noexcept {
    const float magnitude = b < 0.0f ? -b : b;
    if (!(VmGuardEpsilon < magnitude)) {
        return 0.0f;
    }

    const float quotient = platform::PlatformMath::Trunc(a / b);
    const float product = b * quotient;
    return a - product;
}

// GuardedSqrt: a > ε이면 √a, 아니면 0(7.12절 — Length는 sqrt(dot)).
inline float VmSqrt(float value) noexcept {
    return VmGuardEpsilon < value ? platform::PlatformMath::Sqrt(value) : 0.0f;
}

// GuardedRsq: a > ε이면 1 ÷ √a, 아니면 0.
inline float VmRsq(float value) noexcept {
    return VmGuardEpsilon < value ? 1.0f / platform::PlatformMath::Sqrt(value) : 0.0f;
}

// MinF·MaxF(SSE minps·maxps 규칙 — 비교가 거짓이면 b).
inline float VmMin(float a, float b) noexcept {
    return a < b ? a : b;
}

inline float VmMax(float a, float b) noexcept {
    return b < a ? a : b;
}

// Clamp = MinF(MaxF(a, low), high).
inline float VmClamp(float value, float low, float high) noexcept {
    return VmMin(VmMax(value, low), high);
}

// dot: d = a0 × b0, d = ak × bk + d(mad는 반올림 두 번 — 곱 뒤 더하기).
inline float VmDot(const float* a, const float* b, usize count) noexcept {
    float sum = a[0] * b[0];
    for (usize index = 1; index < count; ++index) {
        const float term = a[index] * b[index];
        sum = term + sum;
    }

    return sum;
}

// cross: (a.y b.z − a.z b.y, a.z b.x − a.x b.z, a.x b.y − a.y b.x).
inline VmVec3 VmCross(const VmVec3& a, const VmVec3& b) noexcept {
    VmVec3 out;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        const usize first = (axis + 1) % VmVector3;
        const usize second = (axis + 2) % VmVector3;
        const float left = a.v[first] * b.v[second];
        const float right = a.v[second] * b.v[first];
        out.v[axis] = left - right;
    }

    return out;
}

// normalize: a × rsq(dot(a, a)).
inline VmVec3 VmNormalize(const VmVec3& value) noexcept {
    const float inverse = VmRsq(VmDot(value.v, value.v, VmVector3));
    VmVec3 out;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        out.v[axis] = value.v[axis] * inverse;
    }

    return out;
}

inline VmVec3 VmScale(float scalar, const VmVec3& value) noexcept {
    VmVec3 out;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        out.v[axis] = scalar * value.v[axis];
    }

    return out;
}

inline VmVec3 VmAdd(const VmVec3& a, const VmVec3& b) noexcept {
    VmVec3 out;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        out.v[axis] = a.v[axis] + b.v[axis];
    }

    return out;
}

// ---- seed 난수 기준 구현(6.12.5절 — UE NiagaraEmitterInstanceShader.usf rand3·rand4) ----

inline constexpr uint32 RandomLcgMultiplier = 1664525u;
inline constexpr uint32 RandomLcgIncrement = 1013904223u;
inline constexpr uint32 RandomRounds = 2;
inline constexpr uint32 RandomSeedShift = 16;
inline constexpr uint32 RandomMantissaShift = 8;
inline constexpr uint32 RandomMantissaMask = 0x00FFFFFFu;
inline constexpr float RandomMantissaScale = 1.0f / 16777216.0f;
inline constexpr usize RandomLanes = 4;
inline constexpr usize RandomRand3Width = 3;

inline float RandomUnit(uint32 value) noexcept {
    return static_cast<float>((value >> RandomMantissaShift) & RandomMantissaMask) *
           RandomMantissaScale;
}

inline uint32 RandomLcg(int32 seed) noexcept {
    return static_cast<uint32>(seed) * RandomLcgMultiplier + RandomLcgIncrement;
}

// seed 난수 기준 구현이다: 폭 3 이하는 rand3(int3(s1, s2, c | (s3 << 16))), 4는
// rand4(int4(c, s1, s2, s3)). 정수 결과는 폭 1이다.
inline void RandomReference(int32 s1, int32 s2, int32 s3, int32 counter, usize width,
                            float (&out)[RandomLanes]) noexcept {
    if (width <= RandomRand3Width) {
        uint32 v[RandomRand3Width] = {
            RandomLcg(s1), RandomLcg(s2),
            RandomLcg(static_cast<int32>(static_cast<uint32>(counter) |
                                         (static_cast<uint32>(s3) << RandomSeedShift)))};
        for (uint32 round = 0; round < RandomRounds; ++round) {
            v[0] += v[1] * v[2];
            v[1] += v[2] * v[0];
            v[2] += v[0] * v[1];
        }

        for (usize lane = 0; lane < RandomRand3Width; ++lane) {
            out[lane] = RandomUnit(v[lane]);
        }

        out[RandomRand3Width] = 0.0f;
        return;
    }

    uint32 v[RandomLanes] = {RandomLcg(counter), RandomLcg(s1), RandomLcg(s2), RandomLcg(s3)};
    for (uint32 round = 0; round < RandomRounds; ++round) {
        v[0] += v[1] * v[3];
        v[1] += v[2] * v[0];
        v[2] += v[0] * v[1];
        v[3] += v[1] * v[2];
    }

    for (usize lane = 0; lane < RandomLanes; ++lane) {
        out[lane] = RandomUnit(v[lane]);
    }
}

// seed 난수 하나다.
struct RandomSeeds {
    int32 s1 = 0;
    int32 s2 = 0;
    int32 s3 = 0;
    // 번역 안 seed 난수 호출 번호(1부터 — UE RandomCounterDeterministic)다.
    int32 counter = 1;
};

// Translator.CallID 기준의 역할 간격이다(06.12.7절 PUD63).
inline constexpr uint32 RandomCallIdRoleStride = 1024u;

// Translator.CallID 절대값이다(기준 = FNV-1a 32(이미터 이름) + 역할 번호 × 1024, 그 단계의 읽기
// 차례 n을 더한다 — uint32 감김).
inline int32 RandomCallId(StringView emitter, PlumeScriptRole role, uint32 n) noexcept {
    return static_cast<int32>(Fnv1a32(emitter) +
                              static_cast<uint32>(role) * RandomCallIdRoleStride + n);
}

// Calculate Random Range Float 기대값이다: Min + r × (Max − Min)(곱 다음 덧셈 — VM 차례).
inline float RandomExpectedFloat(const RandomSeeds& seeds, float min, float max) noexcept {
    float lanes[RandomLanes] = {};
    RandomReference(seeds.s1, seeds.s2, seeds.s3, seeds.counter, 1, lanes);
    const float width = max - min;
    const float product = lanes[0] * width;
    return min + product;
}

// Calculate Random Range Integer 기대값이다: Min + int(r × (Max − Min + 1))(Bool은 (0, 1) > 0).
inline int32 RandomExpectedInteger(const RandomSeeds& seeds, int32 min, int32 max) noexcept {
    float lanes[RandomLanes] = {};
    RandomReference(seeds.s1, seeds.s2, seeds.s3, seeds.counter, 1, lanes);
    const int32 width = max - min + 1;
    const float product = lanes[0] * static_cast<float>(width);
    return min + static_cast<int32>(product);
}

// Unit Vector 함수의 각 범위·z 범위다(UE 호출 핀 저장 값 6.283185, −1·1).
inline constexpr float RandomTwoPi = 6.283185f;
inline constexpr float RandomZMin = -1.0f;
inline constexpr float RandomZWidth = 2.0f;

// Unit Vector 3D의 z 기대값이다: Range vec2 호출의 둘째 성분 −1 + r₁ × 2.
inline float RandomExpectedZ(const RandomSeeds& seeds) noexcept {
    float lanes[RandomLanes] = {};
    RandomReference(seeds.s1, seeds.s2, seeds.s3, seeds.counter, 2, lanes);
    const float product = lanes[1] * RandomZWidth;
    return RandomZMin + product;
}

// Unit Vector 3D의 각 θ다: Range vec2 호출의 첫 성분 0 + r₀ × 2π.
inline float RandomExpectedTheta3(const RandomSeeds& seeds) noexcept {
    float lanes[RandomLanes] = {};
    RandomReference(seeds.s1, seeds.s2, seeds.s3, seeds.counter, 2, lanes);
    return lanes[0] * RandomTwoPi;
}

// ---- 함수 시험 이미터 ----

// 라이브러리 함수 시험 이미터다: 입자 생성 사슬(시험이 호출·probe를 넣는다), 나머지 단계는 통과.
struct BenchFunctionEmitter {
    // 엔진 스크립트를 가져온 scripts를 쓴다(ImportAll 뒤 — probe 패스마다 다시 가져오지 않는다.
    // 가져오기가 패스 시간의 대부분이다). scripts는 이 이미터보다 오래 산다.
    explicit BenchFunctionEmitter(ModuleBench& scripts) noexcept
        : bench(scripts), emitter(bench.env), spawn(emitter.doc, emitter.map),
          update(emitter.doc, emitter.map), emitterUpdate(emitter.doc, emitter.map) {
        plume_compiler_test::Need(bench.ready, "function bench is not ready");
    }

    BenchFunctionEmitter(const BenchFunctionEmitter&) = delete;
    BenchFunctionEmitter& operator=(const BenchFunctionEmitter&) = delete;

    // 함수 호출 노드다(인터페이스 핀은 시험이 고른다 — 저장 값은 Set으로 넣는다. 엔진 모듈의 포트
    // 핀은 BenchAppendPortPins가 더한다).
    Guid Call(StringView name, AssetId function,
              std::initializer_list<plume_compiler_test::ScriptPin> inputs,
              std::initializer_list<plume_compiler_test::ScriptPin> outputs) noexcept {
        const PlumeEngineScriptEntry& entry = BenchEntry(function);
        Array<PlumeGraphPinSpec> pins(emitter.doc.env.allocator);
        plume_compiler_test::Need(
            pins.TryAppend(Span<const PlumeGraphPinSpec>(inputs.begin(), inputs.size())).IsOk(),
            "function call pins failed");
        BenchAppendPortPins(pins, entry.id);
        return plume_compiler_test::ScriptDoc::Made(
            emitter.doc.builder.Call(
                name, entry.id, entry.versionId,
                Span<const PlumeGraphPinSpec>(pins.Data(), pins.Size()),
                Span<const PlumeGraphPinSpec>(outputs.begin(), outputs.size())),
            "function call failed");
    }

    // 연산 노드다(pinTypes는 리터럴 핀 타입 — 6.12.5절).
    Guid Op(StringView op,
            std::initializer_list<plume_compiler_test::ScriptPin> pinTypes) noexcept {
        PlumeOpNodeProperties properties(emitter.doc.env.allocator);
        properties.op = emitter.doc.env.Intern(op);
        for (const plume_compiler_test::ScriptPin& pin : pinTypes) {
            plume_compiler_test::Need(
                properties.pinTypes.TryPushBack(emitter.doc.env.Pin(pin)).IsOk(),
                "function bench op pin failed");
        }

        return emitter.doc.Add(PlumeNodeKind::Op, properties);
    }

    void SetFloats(Guid node, StringView pin, const float* values, usize count) noexcept {
        Array<uint8> bytes(emitter.doc.env.allocator);
        for (usize index = 0; index < count; ++index) {
            const Array<uint8> next = plume_compiler_test::FloatBytes({values[index]});
            plume_compiler_test::Need(bytes.TryAppend(next.View()).IsOk(),
                                      "function bench bytes failed");
        }

        emitter.doc.SetValue(node, pin, bytes);
    }

    void SetFloat(Guid node, StringView pin, float value) noexcept {
        emitter.doc.SetValue(node, pin, plume_compiler_test::FloatBytes({value}));
    }

    void SetInt(Guid node, StringView pin, int32 value) noexcept {
        emitter.doc.SetValue(node, pin, plume_compiler_test::IntBytes({value}));
    }

    void SetBool(Guid node, StringView pin, bool value) noexcept {
        SetInt(node, pin, BenchBool(value));
    }

    // 행 번호 Engine.ExecIndex를 Index 핀에 받는 코드 노드다(출력은 outputs — 코드는 호출 앞
    // 사슬에서 읽는다).
    Guid RowCode(StringView code,
                 std::initializer_list<plume_compiler_test::ScriptPin> outputs) noexcept {
        PlumeCustomCodeNodeProperties properties(emitter.doc.env.allocator);
        plume_compiler_test::Need(properties.code.TryAssign(code).IsOk(),
                                  "function bench row code failed");
        emitter.doc.env.Pins(properties.inputs, {{"Index", "int"}});
        emitter.doc.env.Pins(properties.outputs, outputs);
        const Guid node = emitter.doc.Add(PlumeNodeKind::CustomCode, properties);
        const Guid get = emitter.doc.MapGet({{"Engine.ExecIndex", "int"}});
        emitter.doc.Connect(spawn.node, spawn.pin, get, "Source");
        emitter.doc.Connect(get, "Engine.ExecIndex", node, "Index");
        return node;
    }

    // 사슬을 출력에 잇고 이미터 원소(로컬 공간·결정성 마커)를 만든다.
    ModuleBench& Finish(bool localSpace, bool determinism) noexcept {
        spawn.End(emitter.particleSpawn);
        update.End(emitter.particleUpdate);
        if (emitterSpawnName.IsEmpty()) {
            emitter.Pass(emitter.emitterSpawn);
        } else {
            emitter.WriteFloat(emitter.emitterSpawn, emitterSpawnName, emitterSpawnValue);
        }

        // 이미터 갱신 사슬이 비었으면 map → 출력이다(Pass와 같다).
        emitterUpdate.End(emitter.emitterUpdate);
        entries[0] = emitter.Entry(0, plume_compiler_test::SystemEmitterA);
        entries[0].localSpace = localSpace;
        entries[0].determinism = determinism;
        return bench;
    }

    Span<const PlumeSystemCompileEmitter> Emitters() const noexcept {
        return Span<const PlumeSystemCompileEmitter>(entries);
    }

    ModuleBench& bench;
    plume_compiler_test::SystemEmitterDoc emitter;
    BenchChain spawn;
    BenchChain update;
    // 이미터 갱신 사슬이다(예: Emitter State → Spawn Rate — 런타임 호스트 시험).
    BenchChain emitterUpdate;
    // 이미터 생성 단계가 쓰는 float 이미터 속성이다(이름이 비면 쓰기 없음). 입자 단계가 그 속성을
    // 읽는 시험이 Finish 전에 정한다(예: Initialize Particle의 Emitter.DistanceTraveled binding).
    StringView emitterSpawnName;
    float emitterSpawnValue = 0.0f;
    PlumeSystemCompileEmitter entries[1];
};

// 함수 시험 시스템 컴파일이다(사슬을 끝내고 합성한다).
struct BenchFunctionCompile {
    BenchFunctionCompile(BenchFunctionEmitter& function, bool determinism,
                         bool localSpace = false) noexcept
        : system(function.bench.env),
          compiled(function.Finish(localSpace, determinism), system, function.Emitters()) {
    }

    // 성공했고 메시지가 없는가. 아니면 메시지를 stderr에 찍는다(오류를 기대하는 시험은 이 함수를
    // 부르지 않으므로 로그가 깨끗하다).
    bool Clean() const noexcept {
        const bool clean = compiled.succeeded && compiled.messages.IsEmpty();
        if (!clean) {
            compiled.PrintMessages();
        }

        return clean;
    }

    plume_compiler_test::SystemDoc system;
    BenchCompile compiled;
};

// 입자 생성 사슬에 행마다 다른 값을 쓴다: name(type, 성분 width개) =
// Select(Engine.ExecIndex){행마다 values — BenchRows × width개}.
inline void BenchWriteRows(BenchFunctionEmitter& function, StringView name, StringView type,
                           const float* values, usize width) noexcept {
    plume_compiler_test::ScriptDoc& doc = function.emitter.doc;
    PlumeSelectNodeProperties select(doc.env.allocator);
    select.selectorType = doc.env.Intern("int");
    select.caseCount = static_cast<int32>(BenchRows);
    doc.env.Pins(select.outputs, {{"Value", type}});
    const Guid choose = doc.Add(PlumeNodeKind::Select, select);
    const StringView cases[BenchRows] = {"Value if 0", "Value if 1", "Value if 2"};
    for (usize row = 0; row < BenchRows; ++row) {
        function.SetFloats(choose, cases[row], values + row * width, width);
    }

    const Guid get = doc.MapGet({{"Engine.ExecIndex", "int"}});
    const Guid set = doc.MapSet({{name, type}});
    doc.Connect(function.spawn.node, function.spawn.pin, get, "Source");
    doc.Connect(get, "Engine.ExecIndex", choose, "Selector");
    doc.Connect(choose, "Value", set, name);
    function.spawn.Then(set);
}

// vec3 행 값 판이다.
inline void BenchWriteVectors(BenchFunctionEmitter& function, StringView name, StringView type,
                              const VmVec3 (&values)[BenchRows]) noexcept {
    float flat[BenchRows * VmVector3] = {};
    for (usize row = 0; row < BenchRows; ++row) {
        platform::MemoryCopy(flat + row * VmVector3, values[row].v, sizeof(values[row].v));
    }

    BenchWriteRows(function, name, type, flat, VmVector3);
}

// 입자 생성 결과 name의 행 row가 expected(성분 count개)와 bit까지 같은가.
inline bool BenchFloatsAt(BenchExecution& run, StringView name, usize row, const float* expected,
                          usize count) noexcept {
    for (usize component = 0; component < count; ++component) {
        const float actual = run.particleSpawn.OutFloat(name, static_cast<uint32>(component), row);
        if (plume_compiler_test::FloatBits(actual) !=
            plume_compiler_test::FloatBits(expected[component])) {
            return false;
        }
    }

    return true;
}

// 모든 행이 같은 값인 결과(저장 값 입력)의 비교다.
inline bool BenchFloatsAre(BenchExecution& run, StringView name, const float* expected,
                           usize count) noexcept {
    for (usize row = 0; row < BenchRows; ++row) {
        if (!BenchFloatsAt(run, name, row, expected, count)) {
            return false;
        }
    }

    return true;
}

// ---- probe 테이블(PUD104) ----

// probe 종류다: 연산은 그 연산 노드 하나(같은 op·같은 입력 — 번역기 낮추기 그대로), 함수는 그
// 함수 호출 하나다.
enum class FunctionProbeKind : uint8 {
    // Numeric::Cosine(Radians)·Sine(Radians)·ArcCosine(Radians)(입력 A).
    CosineRadians,
    SineRadians,
    ArcCosineRadians,
    // Numeric::Cosine·Sine(Angle, Period = 1).
    CosinePeriodOne,
    SinePeriodOne,
    // Numeric::Cosine·Sine(Angle, Period)(입력 둘).
    CosinePeriod,
    SinePeriod,
    // Numeric::Pow(A, B).
    Pow,
    // Angle Unit Converter(Angle, Angle Input·Angle Output static) → ConvertedAngle.
    AngleConvert,
    // Direction And Length Safe(Vector, Fallback Vector, Threshold) → Direction·Length·Below.
    SafeDirection,
    // Find Quat Between(From, To) → quat.
    QuatBetween,
    // Multiply Vector With Quaternion(Vector, Quaternion) → vec3.
    RotateVector,
};

inline constexpr usize FunctionProbeInputs = 7;
inline constexpr usize FunctionProbeOutputs = 5;
inline constexpr usize FunctionProbeCapacity = 128;
// 기대값 계산·실행을 되풀이하는 상한이다(probe 입력이 앞 probe 값에 기대는 깊이보다 크다).
inline constexpr usize FunctionProbePasses = 8;
// 여러 프레임 probe 실행의 패스 상한 여유다(프레임 수 + 이 값 — 첫 수집 패스와 마지막 시험 패스).
inline constexpr usize FunctionProbeFrameSlack = 2;
// 번호 붙은 이름 하나의 byte 상한이다(끝 0 포함).
inline constexpr usize BenchNumberedNameBytes = 32;

// 번호 붙은 이름 테이블이다: index번 이름은 prefix + index(10진)다(시험 속성·호출 노드 이름 —
// 호출마다 다른 이름이 필요하다). 테이블이 살아 있는 동안 이름이 유효하다.
//
// 사용 예:
//   const BenchNumberedNames<4> names("Particles.Out");
//   names[2]; // "Particles.Out2"
template <usize Capacity>
struct BenchNumberedNames {
    explicit BenchNumberedNames(StringView prefix) noexcept {
        for (usize index = 0; index < Capacity; ++index) {
            const int written = snprintf(text[index], BenchNumberedNameBytes, "%.*s%u",
                                         static_cast<int>(prefix.ByteCount()), prefix.Data(),
                                         static_cast<uint32>(index));
            plume_compiler_test::Need(written > 0 &&
                                          static_cast<usize>(written) < BenchNumberedNameBytes,
                                      "numbered name is too long");
            bytes[index] = static_cast<usize>(written);
        }
    }

    StringView operator[](usize index) const noexcept {
        return StringView(text[index], bytes[index]);
    }

    char text[Capacity][BenchNumberedNameBytes] = {};
    usize bytes[Capacity] = {};
};

// probe 하나다: 종류·입력 bit(float — 정수 static은 angleIn·angleOut)·결과.
struct FunctionProbe {
    FunctionProbeKind kind = FunctionProbeKind::CosineRadians;
    float inputs[FunctionProbeInputs] = {};
    usize inputCount = 0;
    int32 angleIn = 0;
    int32 angleOut = 0;
    float outputs[FunctionProbeOutputs] = {};
    bool known = false;
    // 이 패스의 기대값 계산이 찾았다(Prune이 남긴다).
    bool found = false;
};

// 기대값 계산이 쓰는 probe 테이블이다. Begin 뒤 기대값을 계산하면 모르는 probe를 적고 0을 돌려준다.
// Add가 적은 probe를 모두 시스템에 넣고, Read가 실행 값을 담는다. 기대값 계산이 모르는 probe를
// 하나도 찾지 않으면(Complete) 그 패스의 기대값은 실행 값과 비교할 수 있다.
struct FunctionProbes {
    void Begin() noexcept {
        missing = false;
        for (usize index = 0; index < count; ++index) {
            probes[index].found = false;
        }
    }

    // 이 패스의 기대값 계산이 찾지 않은 probe를 지운다(앞 패스가 모르는 probe 값 0으로 계산한
    // 입력의 probe — 남기면 테이블을 차지한다). 차례는 그대로다.
    void Prune() noexcept {
        usize kept = 0;
        for (usize index = 0; index < count; ++index) {
            if (probes[index].found) {
                probes[kept++] = probes[index];
            }
        }

        count = kept;
    }

    bool Complete() const noexcept {
        return !missing;
    }

    float CosineRadians(float angle) noexcept {
        return Find(FunctionProbeKind::CosineRadians, &angle, 1)[0];
    }

    float SineRadians(float angle) noexcept {
        return Find(FunctionProbeKind::SineRadians, &angle, 1)[0];
    }

    float ArcCosineRadians(float value) noexcept {
        return Find(FunctionProbeKind::ArcCosineRadians, &value, 1)[0];
    }

    float CosinePeriodOne(float angle) noexcept {
        return Find(FunctionProbeKind::CosinePeriodOne, &angle, 1)[0];
    }

    float SinePeriodOne(float angle) noexcept {
        return Find(FunctionProbeKind::SinePeriodOne, &angle, 1)[0];
    }

    float CosinePeriod(float angle, float period) noexcept {
        const float inputs[] = {angle, period};
        return Find(FunctionProbeKind::CosinePeriod, inputs, 2)[0];
    }

    float SinePeriod(float angle, float period) noexcept {
        const float inputs[] = {angle, period};
        return Find(FunctionProbeKind::SinePeriod, inputs, 2)[0];
    }

    float Pow(float base, float exponent) noexcept {
        const float inputs[] = {base, exponent};
        return Find(FunctionProbeKind::Pow, inputs, 2)[0];
    }

    float AngleConvert(float angle, int32 input, int32 output) noexcept {
        return Find(FunctionProbeKind::AngleConvert, &angle, 1, input, output)[0];
    }

    // Direction And Length Safe다: direction(3)·length·below(참이면 1).
    void SafeDirection(const VmVec3& vector, const VmVec3& fallback, float threshold,
                       VmVec3& direction, float& length, bool& below) noexcept {
        const float inputs[] = {vector.v[0],   vector.v[1],   vector.v[2], fallback.v[0],
                                fallback.v[1], fallback.v[2], threshold};
        const float* outputs = Find(FunctionProbeKind::SafeDirection, inputs, 7);
        for (usize axis = 0; axis < VmVector3; ++axis) {
            direction.v[axis] = outputs[axis];
        }

        length = outputs[VmVector3];
        below = outputs[VmVector3 + 1] != 0.0f;
    }

    VmQuat QuatBetween(const VmVec3& from, const VmVec3& to) noexcept {
        const float inputs[] = {from.v[0], from.v[1], from.v[2], to.v[0], to.v[1], to.v[2]};
        const float* outputs = Find(FunctionProbeKind::QuatBetween, inputs, 6);
        VmQuat out;
        for (usize component = 0; component < VmVector4; ++component) {
            out.v[component] = outputs[component];
        }

        return out;
    }

    VmVec3 RotateVector(const VmVec3& vector, const VmQuat& quaternion) noexcept {
        const float inputs[] = {vector.v[0],     vector.v[1],     vector.v[2],    quaternion.v[0],
                                quaternion.v[1], quaternion.v[2], quaternion.v[3]};
        const float* outputs = Find(FunctionProbeKind::RotateVector, inputs, 7);
        VmVec3 out;
        for (usize axis = 0; axis < VmVector3; ++axis) {
            out.v[axis] = outputs[axis];
        }

        return out;
    }

    // 적은 probe를 모두 입자 생성 사슬에 넣는다(결과는 names 등에 쓴다).
    void Add(BenchFunctionEmitter& function) noexcept {
        for (usize index = 0; index < count; ++index) {
            AddOne(function, index);
        }
    }

    // 실행이 낸 probe 값을 담는다(행 0 — probe 입력은 저장 값이라 모든 행이 같다). 앞 패스에서
    // 이미 읽은 probe의 bit가 이번 실행과 모두 같으면 참이다(기대값은 앞 패스 bit로 계산했으므로
    // 마지막 패스는 이 값으로 시험 호출과 같은 시스템의 bit임을 단언한다 — PUD104).
    bool Read(BenchExecution& run) noexcept {
        return Read(run.particleSpawn);
    }

    // 입자 실행 run(입자 생성 실행, 또는 probe 속성을 그대로 넘긴 입자 갱신 프레임 실행 —
    // BenchFramesWithProbes)의 행 0에서 읽는다. 돌려주는 값은 위와 같다.
    bool Read(plume_compiler_test::VmRun& run) noexcept {
        return ReadWith([&](StringView name,
                            uint32 component) noexcept { return run.OutFloat(name, component, 0); },
                        [&](StringView name) noexcept { return run.OutInt(name, 0, 0); });
    }

    // 실행기와 무관한 읽기다: floatAt(이름, 성분)·intAt(이름)이 한 행(probe 입력은 저장 값이라 모든
    // 행이 같다)의 값을 준다(예: 호스트 실행 — PU8e3b PlumeCurveModuleRig.h). 돌려주는 값은 위와
    // 같다.
    template <class FloatAt, class IntAt>
    bool ReadWith(FloatAt&& floatAt, IntAt&& intAt) noexcept {
        bool same = true;
        for (usize index = 0; index < count; ++index) {
            FunctionProbe& probe = probes[index];
            float outputs[FunctionProbeOutputs] = {};
            const usize width = OutputWidth(probe.kind);
            for (usize component = 0; component < width; ++component) {
                outputs[component] = floatAt(names[index], static_cast<uint32>(component));
            }

            if (probe.kind == FunctionProbeKind::SafeDirection) {
                outputs[VmVector3] = floatAt(lengthNames[index], 0);
                outputs[VmVector3 + 1] = intAt(belowNames[index]) != 0 ? 1.0f : 0.0f;
            }

            for (usize component = 0; component < FunctionProbeOutputs; ++component) {
                same = same &&
                       (!probe.known || plume_compiler_test::FloatBits(probe.outputs[component]) ==
                                            plume_compiler_test::FloatBits(outputs[component]));
                probe.outputs[component] = outputs[component];
            }

            probe.known = true;
        }

        return same;
    }

    FunctionProbe probes[FunctionProbeCapacity];
    usize count = 0;
    bool missing = false;
    // probe 결과 속성·호출 노드·Direction And Length Safe 둘째·셋째 출력 이름이다(probe 번호마다).
    const BenchNumberedNames<FunctionProbeCapacity> names{"Particles.Probe"};
    const BenchNumberedNames<FunctionProbeCapacity> callNames{"Probe"};
    const BenchNumberedNames<FunctionProbeCapacity> lengthNames{"Particles.Length"};
    const BenchNumberedNames<FunctionProbeCapacity> belowNames{"Particles.Below"};

private:
    static usize OutputWidth(FunctionProbeKind kind) noexcept {
        switch (kind) {
        case FunctionProbeKind::SafeDirection:
        case FunctionProbeKind::RotateVector:
            return VmVector3;
        case FunctionProbeKind::QuatBetween:
            return VmVector4;
        default:
            return 1;
        }
    }

    static StringView OutputType(FunctionProbeKind kind) noexcept {
        switch (kind) {
        case FunctionProbeKind::SafeDirection:
        case FunctionProbeKind::RotateVector:
            return "vec3";
        case FunctionProbeKind::QuatBetween:
            return "quat";
        default:
            return "float";
        }
    }

    const float* Find(FunctionProbeKind kind, const float* inputs, usize inputCount,
                      int32 angleIn = 0, int32 angleOut = 0) noexcept {
        for (usize index = 0; index < count; ++index) {
            const FunctionProbe& probe = probes[index];
            bool same = probe.kind == kind && probe.inputCount == inputCount &&
                        probe.angleIn == angleIn && probe.angleOut == angleOut;
            for (usize input = 0; same && input < inputCount; ++input) {
                same = plume_compiler_test::FloatBits(probe.inputs[input]) ==
                       plume_compiler_test::FloatBits(inputs[input]);
            }

            if (same) {
                missing = missing || !probe.known;
                probes[index].found = true;
                return probe.outputs;
            }
        }

        plume_compiler_test::Need(count < FunctionProbeCapacity, "function probe table is full");
        FunctionProbe& probe = probes[count++];
        probe = FunctionProbe{};
        probe.found = true;
        probe.kind = kind;
        probe.inputCount = inputCount;
        probe.angleIn = angleIn;
        probe.angleOut = angleOut;
        for (usize input = 0; input < inputCount; ++input) {
            probe.inputs[input] = inputs[input];
        }

        missing = true;
        return probe.outputs;
    }

    void AddOne(BenchFunctionEmitter& function, usize index) noexcept {
        const FunctionProbe& probe = probes[index];
        Guid node;
        StringView pin = "Result";
        switch (probe.kind) {
        case FunctionProbeKind::CosineRadians:
        case FunctionProbeKind::SineRadians:
        case FunctionProbeKind::ArcCosineRadians: {
            constexpr StringView ops[] = {"Numeric::Cosine(Radians)", "Numeric::Sine(Radians)",
                                          "Numeric::ArcCosine(Radians)"};
            node = function.Op(ops[static_cast<usize>(probe.kind)], {{"A", "float"}});
            function.SetFloat(node, "A", probe.inputs[0]);
            break;
        }
        case FunctionProbeKind::CosinePeriodOne:
        case FunctionProbeKind::SinePeriodOne:
        case FunctionProbeKind::CosinePeriod:
        case FunctionProbeKind::SinePeriod: {
            // Angle·Period는 float 고정 핀이라 pinTypes에 두지 않는다(6.11.3절).
            const bool cosine = probe.kind == FunctionProbeKind::CosinePeriodOne ||
                                probe.kind == FunctionProbeKind::CosinePeriod;
            node = function.Op(cosine ? StringView("Numeric::Cosine") : StringView("Numeric::Sine"),
                               {});
            function.SetFloat(node, "Angle", probe.inputs[0]);
            function.SetFloat(node, "Period", probe.inputCount > 1 ? probe.inputs[1] : 1.0f);
            break;
        }
        case FunctionProbeKind::Pow:
            node = function.Op("Numeric::Pow", {{"A", "float"}, {"B", "float"}});
            function.SetFloat(node, "A", probe.inputs[0]);
            function.SetFloat(node, "B", probe.inputs[1]);
            break;
        case FunctionProbeKind::AngleConvert:
            node = function.Call(callNames[index], PlumeEngineScriptAngleUnitConverterId,
                                 {{"Angle", "float"},
                                  {"Angle Input", PlumeAngleInputTypeName, true},
                                  {"Angle Output", PlumeAngleInputTypeName, true}},
                                 {{"ConvertedAngle", "float"}});
            function.SetFloat(node, "Angle", probe.inputs[0]);
            function.SetInt(node, "Angle Input", probe.angleIn);
            function.SetInt(node, "Angle Output", probe.angleOut);
            pin = "ConvertedAngle";
            break;
        case FunctionProbeKind::SafeDirection:
            node = function.Call(
                callNames[index], PlumeEngineScriptDirectionAndLengthSafeId,
                {{"Vector", "vec3"}, {"Fallback Vector", "vec3"}, {"Threshold", "float"}},
                {{"Direction", "vec3"}, {"Length", "float"}, {"Below Threshold", "bool"}});
            function.SetFloats(node, "Vector", probe.inputs, VmVector3);
            function.SetFloats(node, "Fallback Vector", probe.inputs + VmVector3, VmVector3);
            function.SetFloat(node, "Threshold", probe.inputs[2 * VmVector3]);
            function.spawn.Store(node, "Length", lengthNames[index], "float");
            function.spawn.Store(node, "Below Threshold", belowNames[index], "bool");
            pin = "Direction";
            break;
        case FunctionProbeKind::QuatBetween:
            node = function.Call(callNames[index], PlumeEngineScriptFindQuatBetweenId,
                                 {{"From", "vec3"}, {"To", "vec3"}}, {{"NewOutput", "quat"}});
            function.SetFloats(node, "From", probe.inputs, VmVector3);
            function.SetFloats(node, "To", probe.inputs + VmVector3, VmVector3);
            pin = "NewOutput";
            break;
        case FunctionProbeKind::RotateVector:
            node =
                function.Call(callNames[index], PlumeEngineScriptMultiplyVectorWithQuaternionId,
                              {{"Vector", "vec3"}, {"Quaternion", "quat"}}, {{"Vector", "vec3"}});
            function.SetFloats(node, "Vector", probe.inputs, VmVector3);
            function.SetFloats(node, "Quaternion", probe.inputs + VmVector3, VmVector4);
            // 입력과 같은 이름 출력의 키는 "Vector#Out"이다(PUD100).
            pin = "Vector#Out";
            break;
        }

        function.spawn.Store(node, pin, names[index], OutputType(probe.kind));
    }
};

// 실행 틀이 엔진·User 값을 묻는 함수다(DataRunFill 값 함수).
using BenchValueFunction = uint32 (*)(PlumeUniformSourceKind kind, StringView name,
                                      uint32 component) noexcept;

// 함수 시험 시스템의 이미터 마커와 엔진 값이다.
struct BenchProbeSetup {
    // 이미터 결정성 마커다.
    bool determinism = false;
    // 이미터 로컬 공간 마커다.
    bool localSpace = false;
    BenchValueFunction values = BenchValues;
};

// expect(probes)로 기대값을 계산해, 기대값 계산이 모르는 probe를 찾지 않을 때까지 probe만 넣은
// 시스템의 컴파일·실행을 되풀이한다(probe 값을 모으는 패스에는 시험 호출이 필요 없다 — 모듈 시험의
// 컴파일 시간). 마지막 패스는 build(function)의 시험 호출과 probe를 한 시스템에 넣어 돌리고
// check(run)을 부른다. 기대값은 앞 패스 bit로 계산했으므로, 마지막 패스는 다시 읽은 probe bit가
// 앞 패스와 같다고 단언한다(그래서 비교에 쓴 bit는 시험 호출과 같은 시스템의 값이다 — PUD104).
template <typename Build, typename Expect, typename Check>
void BenchWithProbes(const BenchProbeSetup& setup, Build&& build, Expect&& expect,
                     Check&& check) noexcept {
    // 엔진 스크립트는 한 번 가져와 모든 패스가 함께 쓴다.
    ModuleBench scripts;
    REQUIRE(scripts.ready);
    REQUIRE(scripts.ImportAll());
    FunctionProbes probes;
    for (usize pass = 0; pass < FunctionProbePasses; ++pass) {
        probes.Begin();
        expect(probes);
        probes.Prune();
        const bool complete = probes.Complete();
        BenchFunctionEmitter function(scripts);
        if (complete) {
            build(function);
        }

        probes.Add(function);
        BenchFunctionCompile compiled(function, setup.determinism, setup.localSpace);
        REQUIRE(compiled.Clean());
        BenchExecution run(compiled.compiled.data, setup.values);
        const bool same = probes.Read(run);
        if (complete) {
            CHECK(same);
            check(run);
            return;
        }
    }

    // probe 깊이가 FunctionProbePasses를 넘었다(시험 결함).
    CHECK(false);
}

// 여러 프레임 probe 실행이다(06.12.20-UpdateForceModules.ko.md "여러 프레임 probe" — PUD120):
// expect(probes)로 모든 프레임의 기대값을 계산해, 모르는 probe가 없을 때까지 probe만 넣은 시스템을
// 한 번씩 돌려 bit를 모은다(프레임 f의 probe 입력이 앞 프레임 probe 결과에 기댈 수 있어 패스 상한은
// max(frames + 2, FunctionProbePasses)다 — 한 프레임 안의 probe 사슬은 단일 실행과 같은 상한).
// 마지막 패스는 build(function)의 시험 사슬과 probe를 한 시스템에 넣어 BenchFrames로 frames 프레임
// 돌리고 visit(frame, 실행, 남은 행 수)을 부른다. probe 값은 입자 생성이 쓰고 입자 갱신이 그대로
// 넘기므로, 첫 프레임 실행의 행 0에서 다시 읽어 앞 패스 bit와 같다고 단언한다(비교에 쓴 bit가
// 시험과 같은 시스템의 값이다). 입자 갱신 uniform은 고치지 않는다(prepare 없음).
//
// setup(결정성·공간 마커, 엔진 값)과 spawned(입자 생성 실행, 생성된 행 수 — 첫 프레임 전)를 받는
// 판은 사슬 시험이 쓴다(06.12.20절 "PU4f3e 사슬 golden" bench). probe 모으는 패스는 다른 시스템이라
// VM 난수 생성 값이 마지막 패스와 다르다 — probe 입력은 비결정 생성 값에 기대지 않아야 한다.
// spawned는 probe 테이블도 받는다(생성 값으로 기대값을 다시 계산할 때 이미 모은 bit를 쓴다 — 새
// probe를 찾으면 Complete가 거짓이 되므로 부르는 쪽이 단언한다).
template <typename Build, typename Expect, typename Spawned, typename Visit>
void BenchFramesWithProbes(const BenchProbeSetup& setup, usize frames, Build&& build,
                           Expect&& expect, Spawned&& spawned, Visit&& visit) noexcept {
    // 엔진 스크립트는 한 번 가져와 모든 패스가 함께 쓴다.
    ModuleBench scripts;
    REQUIRE(scripts.ready);
    REQUIRE(scripts.ImportAll());
    FunctionProbes probes;
    const usize framePasses = frames + FunctionProbeFrameSlack;
    const usize passes = FunctionProbePasses < framePasses ? framePasses : FunctionProbePasses;
    for (usize pass = 0; pass < passes; ++pass) {
        probes.Begin();
        expect(probes);
        probes.Prune();
        BenchFunctionEmitter function(scripts);
        if (!probes.Complete()) {
            probes.Add(function);
            BenchFunctionCompile compiled(function, setup.determinism, setup.localSpace);
            REQUIRE(compiled.Clean());
            BenchExecution run(compiled.compiled.data, setup.values);
            probes.Read(run);
            continue;
        }

        build(function);
        probes.Add(function);
        BenchFunctionCompile compiled(function, setup.determinism, setup.localSpace);
        REQUIRE(compiled.Clean());
        bool same = true;
        BenchFrames(
            compiled.compiled.data, setup.values, frames,
            [](usize, plume_compiler_test::VmRun&) noexcept {},
            [&](plume_compiler_test::VmRun& run, usize born) noexcept {
                spawned(probes, run, born);
            },
            [&](usize frame, plume_compiler_test::VmRun& run, usize alive) noexcept {
                if (frame == 0) {
                    // spawned가 새 probe를 찾았으면 시스템에 없는 칸이라 읽지 않는다(실패로
                    // 적는다).
                    same = probes.Complete() && probes.Read(run);
                }

                visit(frame, run, alive);
            });
        CHECK(same);
        return;
    }

    // probe 깊이가 패스 상한을 넘었다(시험 결함).
    CHECK(false);
}

// 비결정·월드 공간·엔진 값 BenchValues, 생성 실행을 읽지 않는 판이다.
template <typename Build, typename Expect, typename Visit>
void BenchFramesWithProbes(usize frames, Build&& build, Expect&& expect, Visit&& visit) noexcept {
    BenchFramesWithProbes(
        BenchProbeSetup{}, frames, build, expect,
        [](FunctionProbes&, plume_compiler_test::VmRun&, usize) noexcept {}, visit);
}

// determinism은 이미터 결정성 마커다(월드 공간, 엔진 값 BenchValues).
template <typename Build, typename Expect, typename Check>
void BenchWithProbes(bool determinism, Build&& build, Expect&& expect, Check&& check) noexcept {
    BenchProbeSetup setup;
    setup.determinism = determinism;
    BenchWithProbes(setup, static_cast<Build&&>(build), static_cast<Expect&&>(expect),
                    static_cast<Check&&>(check));
}

} // namespace rocks::plume_cook_test
