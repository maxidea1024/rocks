#include "PlumeRotationExpected.h"

#include <Base/InitializerList.h>
#include <Core/Text/String.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeLibraryEnums.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeCustomCodeNodeProperties.generated.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <PlumeSchema/PlumeOpNodeProperties.generated.h>
#include <TestSupport/Test.h>

// PU4f2b2 회전 라이브러리 함수 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.15-ParticleSpawnModules.ko.md "PU4f2b2 회전 함수"): Angle Unit Converter 아홉 경우, Axis
// Angle To Quaternion, Find Quat Between(fallback·동점·W 경계·0·같은 방향), Invert·Multiply
// Quaternion·Multiply Vector With Quaternion, Matrix To Quaternion(VM 판 가지·같은 값 대각·tr = 0),
// Make Quaternion From 3 Basis Vectors, XYZ Rotation To Quaternion, Transform Stack Rotation(여섯
// 모드 × 로컬 공간 둘 × 공간 넷 golden, Quaternion 모드 네 조합, 축 경계)과 UE 의미 고정 시험.
// 기대값은 VM 규칙(7.12절 보호된 나눗셈·rsq·sqrt, 곱 뒤 더하기)으로 같은 차례로 계산한 bit다.
// sin·cos는 같은 시스템의 probe 연산이 낸 VM bit를 쓴다(PUD104): 기대값 계산을 한 번 돌려 각을
// 모으고(각은 sin·cos 결과에 기대지 않는다), probe를 넣어 컴파일한 뒤 그 bit로 다시 계산한다.
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

// ---- 시스템 틀 ----

Array<uint8> RotFloatBytes(const float* values, usize count) noexcept {
    Array<uint8> bytes = pct::FloatBytes({values[0]});
    for (usize index = 1; index < count; ++index) {
        const Array<uint8> next = pct::FloatBytes({values[index]});
        pct::Need(bytes.TryAppend(next.View()).IsOk(), "rotation bytes failed");
    }

    return bytes;
}

// 회전 함수 시험 이미터다: 입자 생성 사슬(시험이 호출·probe를 넣는다), 나머지 단계는 통과.
struct RotBench {
    RotBench() noexcept
        : emitter(bench.env), spawn(emitter.doc, emitter.map), update(emitter.doc, emitter.map) {
        pct::Need(bench.ready && bench.ImportAll(), "rotation bench import failed");
    }

    // 함수 호출 노드다(인터페이스 핀은 모두 둔다 — 저장 값은 시험이 넣는다).
    Guid Call(StringView name, AssetId function, std::initializer_list<pct::ScriptPin> inputs,
              std::initializer_list<pct::ScriptPin> outputs) noexcept {
        const PlumeEngineScriptEntry& entry = BenchEntry(function);
        PlumeCallNodeProperties properties(emitter.doc.env.allocator);
        properties.name = emitter.doc.env.Intern(name);
        properties.script = entry.id;
        properties.scriptVersion = entry.versionId;
        emitter.doc.env.Pins(properties.inputs, inputs);
        emitter.doc.env.Pins(properties.outputs, outputs);
        return emitter.doc.Add(PlumeNodeKind::Call, properties);
    }

    void Set(Guid node, StringView pin, const float* values, usize count) noexcept {
        emitter.doc.SetValue(node, pin, RotFloatBytes(values, count));
    }

    void SetInt(Guid node, StringView pin, int32 value) noexcept {
        emitter.doc.SetValue(node, pin, pct::IntBytes({value}));
    }

    // trig가 모은 각마다 Sine·Cosine probe를 둔다(저장 값 각 — float 고정 핀).
    void Probes(const RotTrig& trig) noexcept {
        for (usize index = 0; index < trig.count; ++index) {
            for (const bool sine : {true, false}) {
                PlumeOpNodeProperties properties(emitter.doc.env.allocator);
                properties.op =
                    emitter.doc.env.Intern(sine ? StringView("Numeric::Sine(Radians)")
                                                : StringView("Numeric::Cosine(Radians)"));
                pct::Need(
                    properties.pinTypes.TryPushBack(emitter.doc.env.Pin({"A", "float"})).IsOk(),
                    "rotation probe pin failed");
                const Guid op = emitter.doc.Add(PlumeNodeKind::Op, properties);
                emitter.doc.SetValue(op, "A", pct::FloatBytes({trig.angles[index]}));
                spawn.Store(op, "Result", sine ? RotSineNames[index] : RotCosineNames[index],
                            "float");
            }
        }
    }

    // 사슬을 출력에 잇고 이미터 원소(로컬 공간 표지)를 만든다.
    ModuleBench& Finish(bool localSpace) noexcept {
        spawn.End(emitter.particleSpawn);
        update.End(emitter.particleUpdate);
        emitter.Pass(emitter.emitterSpawn);
        emitter.Pass(emitter.emitterUpdate);
        entries[0] = emitter.Entry(0, pct::SystemEmitterA);
        entries[0].localSpace = localSpace;
        return bench;
    }

    Span<const PlumeSystemCompileEmitter> Emitters() const noexcept {
        return Span<const PlumeSystemCompileEmitter>(entries);
    }

    ModuleBench bench;
    pct::SystemEmitterDoc emitter;
    BenchChain spawn;
    BenchChain update;
    PlumeSystemCompileEmitter entries[1];
};

// 회전 시험 시스템 컴파일이다(사슬을 끝내고 합성한다).
struct RotCompiled {
    RotCompiled(RotBench& rot, bool localSpace) noexcept
        : system(rot.bench.env), compiled(rot.Finish(localSpace), system, rot.Emitters()) {
    }

    bool Clean() const noexcept {
        return compiled.succeeded && compiled.messages.IsEmpty();
    }

    pct::SystemDoc system;
    BenchCompile compiled;
};

// probe가 낸 sin·cos bit를 trig에 담는다(이후 기대값 계산은 이 bit를 쓴다).
void RotReadTrig(BenchExecution& run, RotTrig& trig) noexcept {
    for (usize index = 0; index < trig.count; ++index) {
        trig.sines[index] = run.particleSpawn.OutFloat(RotSineNames[index], 0, 0);
        trig.cosines[index] = run.particleSpawn.OutFloat(RotCosineNames[index], 0, 0);
    }

    trig.collecting = false;
}

// 입자 생성 결과 name의 모든 행이 expected와 bit까지 같은가.
bool RotIs(BenchExecution& run, StringView name, const float* expected, usize count) noexcept {
    for (usize row = 0; row < BenchRows; ++row) {
        for (usize component = 0; component < count; ++component) {
            const float actual =
                run.particleSpawn.OutFloat(name, static_cast<uint32>(component), row);
            if (pct::FloatBits(actual) != pct::FloatBits(expected[component])) {
                return false;
            }
        }
    }

    return true;
}

// 수학 정답과 상대 오차(1보다 작은 값은 절대) 안인가(UE 의미 고정 시험).
bool RotNear(BenchExecution& run, StringView name, const float* expected, usize count) noexcept {
    for (usize component = 0; component < count; ++component) {
        const float actual = run.particleSpawn.OutFloat(name, static_cast<uint32>(component), 0);
        const float magnitude = RotAbs(expected[component]);
        const float allowed = RotMeaningTolerance * (magnitude > 1.0f ? magnitude : 1.0f);
        if (RotAbs(actual - expected[component]) > allowed) {
            return false;
        }
    }

    return true;
}

// ---- 호출 꼴 ----

Guid RotAngleCall(RotBench& rot, StringView name, float angle, int32 input, int32 output) noexcept {
    const Guid call = rot.Call(name, PlumeEngineScriptAngleUnitConverterId,
                               {{"Angle", "float"},
                                {"Angle Input", PlumeAngleInputTypeName, true},
                                {"Angle Output", PlumeAngleInputTypeName, true}},
                               {{"ConvertedAngle", "float"}});
    rot.Set(call, "Angle", &angle, 1);
    rot.SetInt(call, "Angle Input", input);
    rot.SetInt(call, "Angle Output", output);
    return call;
}

Guid RotQuatCall(RotBench& rot, StringView name, AssetId function,
                 std::initializer_list<pct::ScriptPin> inputs, StringView output) noexcept {
    return rot.Call(name, function, inputs, {{output, "quat"}});
}

Guid RotStackCall(RotBench& rot, const RotStackCase& test) noexcept {
    const Guid call = rot.Call("Rotation", PlumeEngineScriptTransformStack_RotationId,
                               {{"Source", "parameterMap"},
                                {"Input Vector", "vec3"},
                                {"Rotation Coordinate Space", PlumeCoordinateSpaceTypeName},
                                {"Yaw / Pitch / Roll", "vec3"},
                                {"Rotation Axis", "vec3"},
                                {"Rotation Angle", "float"},
                                {"Rotation Quaternion", "quat"},
                                {"Invert Rotation Quaternion", "bool"},
                                {"Additional Yaw / Pitch / Roll", "vec3"},
                                {"Rotation Matrix", "matrix"},
                                {"Input Normal", "vec3"},
                                {"Input Tangent", "vec3"},
                                {"Input Bitangent", "vec3"},
                                {"Rotation Mode", PlumeRotationModeTypeName, true},
                                {"Additional Quaternion Rotation", "bool", true}},
                               {{"TransformedVector", "vec3"},
                                {"TransformedNormal", "vec3"},
                                {"TransformedTangent", "vec3"},
                                {"TransformedBitangent", "vec3"}});
    rot.emitter.doc.Connect(rot.spawn.node, rot.spawn.pin, call, "Source");
    for (usize index = 0; index < RotStackVectors; ++index) {
        rot.Set(call, RotStackInputs[index], test.vectors[index].v, RotComponents3);
    }

    rot.SetInt(call, "Rotation Coordinate Space", test.space);
    rot.Set(call, "Yaw / Pitch / Roll", test.yawPitchRoll.v, RotComponents3);
    rot.Set(call, "Rotation Axis", test.axis.v, RotComponents3);
    rot.Set(call, "Rotation Angle", &test.angle, 1);
    rot.Set(call, "Rotation Quaternion", test.quaternion.v, RotComponents4);
    rot.SetInt(call, "Invert Rotation Quaternion", test.invert ? RotTrue : 0);
    rot.Set(call, "Additional Yaw / Pitch / Roll", test.additionalYawPitchRoll.v, RotComponents3);
    rot.Set(call, "Rotation Matrix", RotFormulaMatrix(RotRotationMatrix).m, RotMatrixComponents);
    rot.SetInt(call, "Rotation Mode", test.mode);
    rot.SetInt(call, "Additional Quaternion Rotation", test.additional ? RotTrue : 0);
    for (usize index = 0; index < RotStackVectors; ++index) {
        rot.spawn.Store(call, RotStackOutputs[index], RotStackTargets[index], "vec3");
    }

    return call;
}

// ---- 행마다 다른 입력(Engine.ExecIndex로 고른 코드 노드 값 — 접기를 막아 lane마다 가지가 갈린다)

constexpr usize RotRowCases = BenchRows;
// 행 머리 글(if·else if·else)과 행별 시험 값이 세 행을 가정한다.
static_assert(RotRowCases == 3);
// 값은 1/8 단위 정수다(코드 글과 float가 정확히 같다).
constexpr int32 RotEighthsPerUnit = 8;
constexpr StringView RotEighthFractions[RotEighthsPerUnit] = {"0", "125", "25", "375",
                                                              "5", "625", "75", "875"};

float RotEighth(int32 eighths) noexcept {
    return static_cast<float>(eighths) / static_cast<float>(RotEighthsPerUnit);
}

// eighths/8의 float 글(−1–1 범위)을 붙인다.
bool RotAppendEighth(String& text, int32 eighths) noexcept {
    const int32 magnitude = eighths < 0 ? -eighths : eighths;
    const bool whole = magnitude >= RotEighthsPerUnit;
    return text.TryAppend(eighths < 0 ? StringView("-") : StringView()).IsOk() &&
           text.TryAppend(whole ? StringView("1.") : StringView("0.")).IsOk() &&
           text.TryAppend(RotEighthFractions[magnitude % RotEighthsPerUnit]).IsOk() &&
           text.TryAppend("f").IsOk();
}

// 행 하나의 코드 노드 대입 글이다(pin = 생성자(값…)).
bool RotAppendAssign(String& text, StringView pin, StringView constructor, const int32* values,
                     usize count) noexcept {
    if (!text.TryAppend("    ").IsOk() || !text.TryAppend(pin).IsOk() ||
        !text.TryAppend(" = ").IsOk() || !text.TryAppend(constructor).IsOk() ||
        !text.TryAppend("(").IsOk()) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        if ((index > 0 && !text.TryAppend(", ").IsOk()) || !RotAppendEighth(text, values[index])) {
            return false;
        }
    }

    return text.TryAppend(");\n").IsOk();
}

// 행 번호(Index)로 경우를 고르는 if 사슬의 행 머리 글이다.
bool RotAppendRowHead(String& text, usize row) noexcept {
    constexpr StringView heads[RotRowCases] = {"if (Index == 0)\n{\n", "else if (Index == 1)\n{\n",
                                               "else\n{\n"};
    return text.TryAppend(heads[row]).IsOk();
}

// 행 번호 Engine.ExecIndex를 Index 핀에 받는 코드 노드다(출력은 outputs).
Guid RotRowCode(RotBench& rot, StringView code,
                std::initializer_list<pct::ScriptPin> outputs) noexcept {
    PlumeCustomCodeNodeProperties properties(rot.emitter.doc.env.allocator);
    pct::Need(properties.code.TryAssign(code).IsOk(), "rotation row code failed");
    rot.emitter.doc.env.Pins(properties.inputs, {{"Index", "int"}});
    rot.emitter.doc.env.Pins(properties.outputs, outputs);
    const Guid node = rot.emitter.doc.Add(PlumeNodeKind::CustomCode, properties);
    const Guid get = rot.emitter.doc.MapGet({{"Engine.ExecIndex", "int"}});
    rot.emitter.doc.Connect(rot.spawn.node, rot.spawn.pin, get, "Source");
    rot.emitter.doc.Connect(get, "Engine.ExecIndex", node, "Index");
    return node;
}

// 행마다 3×3 행렬(1/8 단위, 4행·4열은 0)을 Out(matrix)으로 내는 코드 노드다.
Guid RotRowMatrices(RotBench& rot, const int32 (&rows)[RotRowCases][RotComponents3][RotComponents3],
                    RotMatrix (&out)[RotRowCases]) noexcept {
    String code(rot.emitter.doc.env.allocator);
    for (usize row = 0; row < RotRowCases; ++row) {
        int32 values[RotMatrixComponents] = {};
        for (usize r = 0; r < RotComponents3; ++r) {
            for (usize c = 0; c < RotComponents3; ++c) {
                values[r * RotSide + c] = rows[row][r][c];
            }
        }

        for (usize component = 0; component < RotMatrixComponents; ++component) {
            out[row].m[component] = RotEighth(values[component]);
        }

        pct::Need(RotAppendRowHead(code, row) &&
                      RotAppendAssign(code, "Out", "float4x4", values, RotMatrixComponents) &&
                      code.TryAppend("}\n").IsOk(),
                  "rotation row matrix code failed");
    }

    return RotRowCode(rot, code.View(), {{"Out", "matrix"}});
}

// 행 row의 name이 expected와 bit까지 같은가.
bool RotIsRow(BenchExecution& run, StringView name, usize row, const float* expected,
              usize count) noexcept {
    for (usize component = 0; component < count; ++component) {
        const float actual = run.particleSpawn.OutFloat(name, static_cast<uint32>(component), row);
        if (pct::FloatBits(actual) != pct::FloatBits(expected[component])) {
            return false;
        }
    }

    return true;
}

// Transform Stack Rotation 한 경우를 돌려 네 출력이 기대 bit인가.
void RotStackCheck(const RotStackCase& test) noexcept {
    RotTrig trig;
    RotVec expected[RotStackVectors];
    RotStackExpected(test, trig, expected);
    RotBench rot;
    RotStackCall(rot, test);
    rot.Probes(trig);
    RotCompiled result(rot, test.localSpace);
    REQUIRE(result.Clean());
    BenchExecution run(result.compiled.data, RotValues);
    RotReadTrig(run, trig);
    RotStackExpected(test, trig, expected);
    for (usize index = 0; index < RotStackVectors; ++index) {
        CHECK(RotIs(run, RotStackTargets[index], expected[index].v, RotComponents3));
    }
}

} // namespace

TEST(PlumeCook_RotationAngleUnitConverter) {
    // 입력 단위 × 출력 단위 아홉 경우를 한 시스템에서 부른다(같은 단위는 값 그대로).
    constexpr float angles[RotAngleUnits] = {75.5f, 0.3f, 1.25f};
    constexpr StringView targets[RotAngleUnits][RotAngleUnits] = {
        {"Particles.A00", "Particles.A01", "Particles.A02"},
        {"Particles.A10", "Particles.A11", "Particles.A12"},
        {"Particles.A20", "Particles.A21", "Particles.A22"}};
    constexpr StringView names[RotAngleUnits][RotAngleUnits] = {
        {"Convert00", "Convert01", "Convert02"},
        {"Convert10", "Convert11", "Convert12"},
        {"Convert20", "Convert21", "Convert22"}};
    RotBench rot;
    for (int32 input = 0; input < RotAngleUnits; ++input) {
        for (int32 output = 0; output < RotAngleUnits; ++output) {
            const Guid call = RotAngleCall(rot, names[input][output], angles[input], input, output);
            rot.spawn.Store(call, "ConvertedAngle", targets[input][output], "float");
        }
    }

    RotTrig trig;
    RotCompiled result(rot, false);
    REQUIRE(result.Clean());
    BenchExecution run(result.compiled.data, RotValues);
    RotReadTrig(run, trig);
    for (int32 input = 0; input < RotAngleUnits; ++input) {
        for (int32 output = 0; output < RotAngleUnits; ++output) {
            const float expected = RotConvertAngle(angles[input], input, output);
            CHECK(RotIs(run, targets[input][output], &expected, 1));
        }
    }

    // 같은 단위는 저장 값 bit 그대로다.
    CHECK(pct::FloatBits(RotConvertAngle(angles[1], RotNormalized, RotNormalized)) ==
          pct::FloatBits(angles[1]));
}

TEST(PlumeCook_RotationAxisAngleToQuaternion) {
    // Normalize Axis 참·거짓(축 길이 2)과 저장 값 없는 호출(기본값 (0, 0, 0, 1)·참 — 0 축은
    // rsq 보호로 0).
    const RotQuat axisAngle{{1.2f, -1.6f, 0.0f, 1.3f}};
    RotTrig trig;
    RotQuat expected[RotAxisAngleCases] = {
        RotAxisAngle(axisAngle, true, trig), RotAxisAngle(axisAngle, false, trig),
        RotAxisAngle(RotQuat{{0.0f, 0.0f, 0.0f, 1.0f}}, true, trig)};
    RotBench rot;
    constexpr StringView names[RotAxisAngleCases] = {"Normalized", "Raw", "Defaults"};
    constexpr StringView targets[RotAxisAngleCases] = {"Particles.Q0", "Particles.Q1",
                                                       "Particles.Q2"};
    for (usize index = 0; index < RotAxisAngleCases; ++index) {
        const Guid call =
            RotQuatCall(rot, names[index], PlumeEngineScriptAxisAngleToQuaternionId,
                        {{"Axis Angle", "vec4"}, {"Normalize Axis", "bool"}}, "Quaternion");
        if (index < RotAxisAngleStored) {
            rot.Set(call, "Axis Angle", axisAngle.v, RotComponents4);
            rot.SetInt(call, "Normalize Axis", index == 0 ? RotTrue : 0);
        }

        rot.spawn.Store(call, "Quaternion", targets[index], "quat");
    }

    rot.Probes(trig);
    RotCompiled result(rot, false);
    REQUIRE(result.Clean());
    BenchExecution run(result.compiled.data, RotValues);
    RotReadTrig(run, trig);
    expected[0] = RotAxisAngle(axisAngle, true, trig);
    expected[1] = RotAxisAngle(axisAngle, false, trig);
    expected[2] = RotAxisAngle(RotQuat{{0.0f, 0.0f, 0.0f, 1.0f}}, true, trig);
    for (usize index = 0; index < RotAxisAngleCases; ++index) {
        CHECK(RotIs(run, targets[index], expected[index].v, RotComponents4));
    }
}

TEST(PlumeCook_RotationFindQuatBetween) {
    // 보통, 반대(|F.x| > |F.y| → FallbackX, 그 반대 → FallbackY), 동점 반대((0, 0, 1)·(0, 0, −1)
    // → strict >라 FallbackY, W = 0 경계), |F.x| = |F.y| ≠ 0 반대, 0 벡터(항등), 같은 방향.
    constexpr usize count = 7;
    const RotVec froms[count] = {{{1.0f, 2.0f, 3.0f}}, {{2.0f, 1.0f, 0.5f}},  {{0.5f, 2.0f, 1.0f}},
                                 {{0.0f, 0.0f, 1.0f}}, {{1.0f, -1.0f, 0.5f}}, {{0.0f, 0.0f, 0.0f}},
                                 {{1.0f, 2.0f, 2.0f}}};
    const RotVec tos[count] = {{{-2.0f, 0.5f, 1.0f}},   {{-2.0f, -1.0f, -0.5f}},
                               {{-0.5f, -2.0f, -1.0f}}, {{0.0f, 0.0f, -1.0f}},
                               {{-1.0f, 1.0f, -0.5f}},  {{1.0f, 0.0f, 0.0f}},
                               {{2.0f, 4.0f, 4.0f}}};
    constexpr StringView names[count] = {"Between0", "Between1", "Between2", "Between3",
                                         "Between4", "Between5", "Between6"};
    constexpr StringView targets[count] = {"Particles.Q0", "Particles.Q1", "Particles.Q2",
                                           "Particles.Q3", "Particles.Q4", "Particles.Q5",
                                           "Particles.Q6"};
    RotBench rot;
    for (usize index = 0; index < count; ++index) {
        const Guid call = RotQuatCall(rot, names[index], PlumeEngineScriptFindQuatBetweenId,
                                      {{"From", "vec3"}, {"To", "vec3"}}, "NewOutput");
        rot.Set(call, "From", froms[index].v, RotComponents3);
        rot.Set(call, "To", tos[index].v, RotComponents3);
        rot.spawn.Store(call, "NewOutput", targets[index], "quat");
    }

    RotTrig trig;
    RotCompiled result(rot, false);
    REQUIRE(result.Clean());
    BenchExecution run(result.compiled.data, RotValues);
    RotReadTrig(run, trig);
    for (usize index = 0; index < count; ++index) {
        const RotQuat expected = RotBetween(froms[index], tos[index]);
        CHECK(RotIs(run, targets[index], expected.v, RotComponents4));
    }

    // 동점 반대는 정확히 (0, −1, 0, 0), 0 벡터는 항등이다.
    const RotQuat tie{{0.0f, -1.0f, 0.0f, 0.0f}};
    CHECK(RotIs(run, targets[3], tie.v, RotComponents4));
    CHECK(RotIs(run, targets[5], RotIdentity.v, RotComponents4));
}

TEST(PlumeCook_RotationQuaternionProducts) {
    // 단위가 아닌 사원수의 Invert·Multiply(SIGN_MASK 차례)·Multiply Vector With Quaternion.
    const RotQuat a{{0.3f, -0.7f, 1.1f, 0.4f}};
    const RotQuat b{{-1.2f, 0.25f, 0.6f, -0.9f}};
    const RotVec vector{{1.5f, -2.0f, 0.75f}};
    RotBench rot;
    const Guid invert = RotQuatCall(rot, "Invert", PlumeEngineScriptInvertQuaternionId,
                                    {{"Quat A", "quat"}}, "Quaternion");
    rot.Set(invert, "Quat A", a.v, RotComponents4);
    rot.spawn.Store(invert, "Quaternion", "Particles.Q0", "quat");
    const Guid multiply =
        RotQuatCall(rot, "Multiply", PlumeEngineScriptMultiplyQuaternionId,
                    {{"Quaternion A", "quat"}, {"Quaternion B", "quat"}}, "Quaternion");
    rot.Set(multiply, "Quaternion A", a.v, RotComponents4);
    rot.Set(multiply, "Quaternion B", b.v, RotComponents4);
    rot.spawn.Store(multiply, "Quaternion", "Particles.Q1", "quat");
    const Guid rotate =
        rot.Call("Rotate", PlumeEngineScriptMultiplyVectorWithQuaternionId,
                 {{"Vector", "vec3"}, {"Quaternion", "quat"}}, {{"Vector", "vec3"}});
    rot.Set(rotate, "Vector", vector.v, RotComponents3);
    rot.Set(rotate, "Quaternion", b.v, RotComponents4);
    rot.spawn.Store(rotate, "Vector#Out", "Particles.V0", "vec3");
    RotTrig trig;
    RotCompiled result(rot, false);
    REQUIRE(result.Clean());
    BenchExecution run(result.compiled.data, RotValues);
    RotReadTrig(run, trig);
    CHECK(RotIs(run, "Particles.Q0", RotInvert(a).v, RotComponents4));
    CHECK(RotIs(run, "Particles.Q1", RotMultiply(a, b).v, RotComponents4));
    CHECK(RotIs(run, "Particles.V0", RotRotate(vector, b).v, RotComponents3));
}

TEST(PlumeCook_RotationMatrixToQuaternion) {
    // tr > 0, 대각 최대 i = 0·1·2, 같은 값 대각(m00 = m11 > m22 → i = 0, m11 = m22 > m00 → i = 1 —
    // VM 판 규칙), tr = 0(순열 행렬 — strict >라 else 가지 i = 0).
    constexpr usize count = 7;
    constexpr float diagonals[count][RotComponents3] = {
        {0.8f, 0.6f, 0.7f},  {0.5f, -0.8f, -0.9f}, {-0.7f, 0.6f, -0.95f}, {-0.6f, -0.5f, 0.9f},
        {0.2f, 0.2f, -0.9f}, {-0.9f, 0.3f, 0.3f},  {0.0f, 0.0f, 0.0f}};
    constexpr StringView names[count] = {"Matrix0", "Matrix1", "Matrix2", "Matrix3",
                                         "Matrix4", "Matrix5", "Matrix6"};
    constexpr StringView targets[count] = {"Particles.Q0", "Particles.Q1", "Particles.Q2",
                                           "Particles.Q3", "Particles.Q4", "Particles.Q5",
                                           "Particles.Q6"};
    RotMatrix matrices[count];
    for (usize index = 0; index < count; ++index) {
        // 대각 밖은 성분 번호에 기댄 값(행렬마다 다름), 4행·4열은 쓰이지 않는 값이다.
        for (usize component = 0; component < RotMatrixComponents; ++component) {
            matrices[index].m[component] = static_cast<float>(component + index) * 0.125f - 0.6f;
        }

        for (usize axis = 0; axis < RotComponents3; ++axis) {
            matrices[index].m[axis * RotSide + axis] = diagonals[index][axis];
        }
    }

    // 순열 행렬 행 (0, 0, 1)·(1, 0, 0)·(0, 1, 0)이다.
    RotMatrix& permutation = matrices[count - 1];
    for (usize component = 0; component < RotMatrixComponents; ++component) {
        permutation.m[component] = 0.0f;
    }

    permutation.m[0 * RotSide + 2] = 1.0f;
    permutation.m[1 * RotSide + 0] = 1.0f;
    permutation.m[2 * RotSide + 1] = 1.0f;
    RotBench rot;
    for (usize index = 0; index < count; ++index) {
        const Guid call = RotQuatCall(rot, names[index], PlumeEngineScriptMatrixToQuaternionId,
                                      {{"NewInput", "matrix"}}, "Quat");
        rot.Set(call, "NewInput", matrices[index].m, RotMatrixComponents);
        rot.spawn.Store(call, "Quat", targets[index], "quat");
    }

    RotTrig trig;
    RotCompiled result(rot, false);
    REQUIRE(result.Clean());
    BenchExecution run(result.compiled.data, RotValues);
    RotReadTrig(run, trig);
    for (usize index = 0; index < count; ++index) {
        CHECK(RotIs(run, targets[index], RotMatrixQuaternion(matrices[index]).v, RotComponents4));
    }

    // tr = 0 순열 행렬은 else 가지 i = 0: s = 1이라 x = 0.5, w = (m12 − m21) × 0.5 = −0.5.
    const RotQuat permuted{{0.5f, 0.5f, 0.5f, -0.5f}};
    CHECK(RotIs(run, targets[count - 1], permuted.v, RotComponents4));
}

TEST(PlumeCook_RotationBasisVectors) {
    // Make Quaternion From 3 Basis Vectors는 행 (X, 0)·(Y, 0)·(Z, 0)·0 행렬의 Matrix To
    // Quaternion과 같다(직접 호출과 bit 비교).
    RotBench rot;
    const Guid basis =
        RotQuatCall(rot, "Basis", PlumeEngineScriptMakeQuaternionFrom3BasisVectorsId,
                    {{"X Vector", "vec3"}, {"Y Vector", "vec3"}, {"Z Vector", "vec3"}}, "Quat");
    rot.Set(basis, "X Vector", RotSystemAxes[0].v, RotComponents3);
    rot.Set(basis, "Y Vector", RotSystemAxes[1].v, RotComponents3);
    rot.Set(basis, "Z Vector", RotSystemAxes[2].v, RotComponents3);
    rot.spawn.Store(basis, "Quat", "Particles.Q0", "quat");
    const RotMatrix matrix = RotBasisMatrix(RotSystemAxes[0], RotSystemAxes[1], RotSystemAxes[2]);
    const Guid direct = RotQuatCall(rot, "Direct", PlumeEngineScriptMatrixToQuaternionId,
                                    {{"NewInput", "matrix"}}, "Quat");
    rot.Set(direct, "NewInput", matrix.m, RotMatrixComponents);
    rot.spawn.Store(direct, "Quat", "Particles.Q1", "quat");
    RotTrig trig;
    RotCompiled result(rot, false);
    REQUIRE(result.Clean());
    BenchExecution run(result.compiled.data, RotValues);
    RotReadTrig(run, trig);
    const RotQuat expected = RotMatrixQuaternion(matrix);
    CHECK(RotIs(run, "Particles.Q0", expected.v, RotComponents4));
    CHECK(RotIs(run, "Particles.Q1", expected.v, RotComponents4));
}

TEST(PlumeCook_RotationXyzToQuaternion) {
    // 축 하나씩과 셋 모두(정규화 각).
    constexpr usize count = 4;
    constexpr float angles[count][RotComponents3] = {
        {0.15f, 0.0f, 0.0f}, {0.0f, -0.2f, 0.0f}, {0.0f, 0.0f, 0.35f}, {0.1f, -0.3f, 0.45f}};
    constexpr StringView names[count] = {"Xyz0", "Xyz1", "Xyz2", "Xyz3"};
    constexpr StringView targets[count] = {"Particles.Q0", "Particles.Q1", "Particles.Q2",
                                           "Particles.Q3"};
    RotTrig trig;
    for (usize index = 0; index < count; ++index) {
        RotXyz(angles[index][0], angles[index][1], angles[index][2], trig);
    }

    RotBench rot;
    for (usize index = 0; index < count; ++index) {
        const Guid call =
            RotQuatCall(rot, names[index], PlumeEngineScriptXYZRotationToQuaternionId,
                        {{"X", "float"}, {"Y", "float"}, {"Z", "float"}}, "Quaternion");
        rot.Set(call, "X", &angles[index][0], 1);
        rot.Set(call, "Y", &angles[index][1], 1);
        rot.Set(call, "Z", &angles[index][2], 1);
        rot.spawn.Store(call, "Quaternion", targets[index], "quat");
    }

    rot.Probes(trig);
    RotCompiled result(rot, false);
    REQUIRE(result.Clean());
    BenchExecution run(result.compiled.data, RotValues);
    RotReadTrig(run, trig);
    for (usize index = 0; index < count; ++index) {
        const RotQuat expected = RotXyz(angles[index][0], angles[index][1], angles[index][2], trig);
        CHECK(RotIs(run, targets[index], expected.v, RotComponents4));
    }
}

TEST(PlumeCook_RotationTransformStackModes) {
    // 여섯 모드 × 로컬 공간 둘 × 공간 넷(범위 밖 3 — Select 첫 경우, Transform Vector는
    // PU4f2b1 규칙). 네 벡터가 모두 같은 변환이고 None은 입력 그대로다.
    for (int32 mode = 0; mode < RotModeCount; ++mode) {
        for (const bool local : {false, true}) {
            for (int32 space = RotSimulation; space <= RotSpaceOutOfRange; ++space) {
                RotStackCase test;
                test.mode = mode;
                test.localSpace = local;
                test.space = space;
                RotStackCheck(test);
            }
        }
    }
}

TEST(PlumeCook_RotationTransformStackQuaternion) {
    // Quaternion 모드의 실행 값 Invert × static Additional 네 조합(로컬·월드 공간).
    for (const bool local : {false, true}) {
        for (const bool invert : {false, true}) {
            for (const bool additional : {false, true}) {
                RotStackCase test;
                test.mode = RotModeQuaternion;
                test.localSpace = local;
                test.invert = invert;
                test.additional = additional;
                RotStackCheck(test);
            }
        }
    }
}

TEST(PlumeCook_RotationTransformStackAxisEdges) {
    // Axis Angle 축 (0, 0, −1)(Find Quat Between 동점·W 경계 fallback — 로컬·월드 공간)과
    // 0(Direction And Length Safe fallback (0, 0, 1) → Find Quat Between 항등).
    for (const bool local : {false, true}) {
        for (const bool zero : {false, true}) {
            RotStackCase test;
            test.mode = RotModeAxisAngle;
            test.localSpace = local;
            test.axis = zero ? RotVec{{0.0f, 0.0f, 0.0f}} : RotVec{{0.0f, 0.0f, -1.0f}};
            RotStackCheck(test);
        }
    }
}

TEST(PlumeCook_RotationMeaning) {
    // UE 의미 고정(수학 정답 — golden은 구현과 같은 식을 옮겨 쓰므로 판독 실수를 따로 잡는다).
    const float half = platform::PlatformMath::Sqrt(0.5f);
    const RotVec xAxis{{1.0f, 0.0f, 0.0f}};
    const RotVec yAxis{{0.0f, 1.0f, 0.0f}};
    {
        // XYZ Z = 0.25(Yaw 90°) → (0, 0, √½, √½), Yaw 90° 기준 축 행의 Make Quaternion도 같다.
        RotBench rot;
        const Guid xyz =
            RotQuatCall(rot, "Yaw", PlumeEngineScriptXYZRotationToQuaternionId,
                        {{"X", "float"}, {"Y", "float"}, {"Z", "float"}}, "Quaternion");
        const float quarter = 0.25f;
        rot.Set(xyz, "Z", &quarter, 1);
        rot.spawn.Store(xyz, "Quaternion", "Particles.Q0", "quat");
        const Guid basis =
            RotQuatCall(rot, "Basis", PlumeEngineScriptMakeQuaternionFrom3BasisVectorsId,
                        {{"X Vector", "vec3"}, {"Y Vector", "vec3"}, {"Z Vector", "vec3"}}, "Quat");
        const RotVec rows[RotComponents3] = {
            {{0.0f, 1.0f, 0.0f}}, {{-1.0f, 0.0f, 0.0f}}, {{0.0f, 0.0f, 1.0f}}};
        rot.Set(basis, "X Vector", rows[0].v, RotComponents3);
        rot.Set(basis, "Y Vector", rows[1].v, RotComponents3);
        rot.Set(basis, "Z Vector", rows[2].v, RotComponents3);
        rot.spawn.Store(basis, "Quat", "Particles.Q1", "quat");
        RotTrig trig;
        RotCompiled result(rot, false);
        REQUIRE(result.Clean());
        BenchExecution run(result.compiled.data, RotValues);
        RotReadTrig(run, trig);
        const RotQuat yaw{{0.0f, 0.0f, half, half}};
        CHECK(RotNear(run, "Particles.Q0", yaw.v, RotComponents4));
        CHECK(RotNear(run, "Particles.Q1", yaw.v, RotComponents4));
    }

    // Transform Stack Rotation(UE FRotator — 로컬·월드 공간):
    // - Yaw / Pitch / Roll (90, 0, 0)과 Axis Angle (0, 0, 1)·90°는 (1, 0, 0) → (0, 1, 0)(양의 Yaw는
    //   X → Y).
    // - (0, 90, 0)은 (1, 0, 0) → (0, 0, 1)(양의 Pitch는 X → Z), (0, 0, 90)은 (0, 1, 0) →
    //   (0, 0, −1)(Roll) — YPR → XYZ 연결(Pitch ↔ Roll)을 고정한다.
    // - Quaternion 모드 Q = Yaw 90°에 Additional Pitch 90°: Additional이 먼저라 (1, 0, 0) →
    //   (0, 0, 1) → (0, 0, 1)(곱 차례가 반대면 (0, 1, 0)).
    struct Meaning {
        int32 mode;
        RotVec yawPitchRoll;
        RotVec input;
        RotVec expected;
        bool additional;
    };
    const RotVec zAxis{{0.0f, 0.0f, 1.0f}};
    const Meaning meanings[] = {
        {RotModeYawPitchRoll, RotVec{{90.0f, 0.0f, 0.0f}}, xAxis, yAxis, false},
        {RotModeAxisAngle, RotVec{{0.0f, 0.0f, 0.0f}}, xAxis, yAxis, false},
        {RotModeYawPitchRoll, RotVec{{0.0f, 90.0f, 0.0f}}, xAxis, zAxis, false},
        {RotModeYawPitchRoll, RotVec{{0.0f, 0.0f, 90.0f}}, yAxis, RotVec{{0.0f, 0.0f, -1.0f}},
         false},
        {RotModeQuaternion, RotVec{{0.0f, 0.0f, 0.0f}}, xAxis, zAxis, true}};
    for (const bool local : {false, true}) {
        for (const Meaning& meaning : meanings) {
            RotStackCase test;
            test.mode = meaning.mode;
            test.localSpace = local;
            test.vectors[0] = meaning.input;
            test.yawPitchRoll = meaning.yawPitchRoll;
            test.axis = zAxis;
            test.angle = 90.0f;
            test.quaternion = RotQuat{{0.0f, 0.0f, half, half}};
            test.additional = meaning.additional;
            test.additionalYawPitchRoll = RotVec{{0.0f, 90.0f, 0.0f}};
            RotTrig trig;
            RotVec expected[RotStackVectors];
            RotStackExpected(test, trig, expected);
            RotBench rot;
            RotStackCall(rot, test);
            rot.Probes(trig);
            RotCompiled result(rot, local);
            REQUIRE(result.Clean());
            BenchExecution run(result.compiled.data, RotValues);
            RotReadTrig(run, trig);
            CHECK(RotNear(run, RotStackTargets[0], meaning.expected.v, RotComponents3));
        }
    }
}

TEST(PlumeCook_RotationRowMatrixToQuaternion) {
    // 행마다 다른 행렬(실행 값 — 접히지 않는다): A는 tr > 0·i = 0·i = 1, B는 i = 2·같은 값 대각
    // (m11 = m22 > m00 → i = 1)·tr = 0 순열(else 가지 i = 0). 한 실행에서 lane마다 가지가 갈린다.
    constexpr int32 first[RotRowCases][RotComponents3][RotComponents3] = {
        {{6, 1, -2}, {3, 4, 4}, {-5, 6, 2}},
        {{4, 2, 1}, {-4, -6, 5}, {3, -2, -7}},
        {{-6, -1, 4}, {2, 4, -3}, {5, 1, -7}}};
    constexpr int32 second[RotRowCases][RotComponents3][RotComponents3] = {
        {{-4, 3, -1}, {4, -5, 2}, {-3, 5, 6}},
        {{-7, 1, 2}, {-3, 2, 4}, {6, -4, 2}},
        {{0, 0, 8}, {8, 0, 0}, {0, 8, 0}}};
    RotBench rot;
    RotMatrix firstMatrices[RotRowCases];
    RotMatrix secondMatrices[RotRowCases];
    const Guid firstCode = RotRowMatrices(rot, first, firstMatrices);
    const Guid secondCode = RotRowMatrices(rot, second, secondMatrices);
    const Guid firstCall = RotQuatCall(rot, "First", PlumeEngineScriptMatrixToQuaternionId,
                                       {{"NewInput", "matrix"}}, "Quat");
    const Guid secondCall = RotQuatCall(rot, "Second", PlumeEngineScriptMatrixToQuaternionId,
                                        {{"NewInput", "matrix"}}, "Quat");
    rot.emitter.doc.Connect(firstCode, "Out", firstCall, "NewInput");
    rot.emitter.doc.Connect(secondCode, "Out", secondCall, "NewInput");
    rot.spawn.Store(firstCall, "Quat", "Particles.Q0", "quat");
    rot.spawn.Store(secondCall, "Quat", "Particles.Q1", "quat");
    RotCompiled result(rot, false);
    REQUIRE(result.Clean());
    BenchExecution run(result.compiled.data, RotValues);
    for (usize row = 0; row < RotRowCases; ++row) {
        CHECK(RotIsRow(run, "Particles.Q0", row, RotMatrixQuaternion(firstMatrices[row]).v,
                       RotComponents4));
        CHECK(RotIsRow(run, "Particles.Q1", row, RotMatrixQuaternion(secondMatrices[row]).v,
                       RotComponents4));
    }
}

TEST(PlumeCook_RotationRowFindQuatBetween) {
    // 행마다 다른 From·To: 보통 쌍, 반대 방향(|F.x| > |F.y| — fallback), From 0(항등).
    constexpr int32 froms[RotRowCases][RotComponents3] = {{8, 4, -2}, {6, 2, 1}, {0, 0, 0}};
    constexpr int32 tos[RotRowCases][RotComponents3] = {{-2, 6, 3}, {-6, -2, -1}, {1, 2, 3}};
    RotBench rot;
    String code(rot.emitter.doc.env.allocator);
    for (usize row = 0; row < RotRowCases; ++row) {
        pct::Need(RotAppendRowHead(code, row) &&
                      RotAppendAssign(code, "From", "float3", froms[row], RotComponents3) &&
                      RotAppendAssign(code, "To", "float3", tos[row], RotComponents3) &&
                      code.TryAppend("}\n").IsOk(),
                  "rotation row vector code failed");
    }

    const Guid pick = RotRowCode(rot, code.View(), {{"From", "vec3"}, {"To", "vec3"}});
    const Guid call = RotQuatCall(rot, "Between", PlumeEngineScriptFindQuatBetweenId,
                                  {{"From", "vec3"}, {"To", "vec3"}}, "NewOutput");
    rot.emitter.doc.Connect(pick, "From", call, "From");
    rot.emitter.doc.Connect(pick, "To", call, "To");
    rot.spawn.Store(call, "NewOutput", "Particles.Q0", "quat");
    RotCompiled result(rot, false);
    REQUIRE(result.Clean());
    BenchExecution run(result.compiled.data, RotValues);
    for (usize row = 0; row < RotRowCases; ++row) {
        RotVec from;
        RotVec to;
        for (usize axis = 0; axis < RotComponents3; ++axis) {
            from.v[axis] = RotEighth(froms[row][axis]);
            to.v[axis] = RotEighth(tos[row][axis]);
        }

        CHECK(RotIsRow(run, "Particles.Q0", row, RotBetween(from, to).v, RotComponents4));
    }
}

TEST(PlumeCook_RotationRowInvertQuaternion) {
    // Transform Stack Rotation Quaternion 모드의 Invert Rotation Quaternion을 행마다 다른 bool로
    // 준다(행 1만 참 — 실행 Select가 lane마다 갈린다).
    RotStackCase test;
    test.mode = RotModeQuaternion;
    RotBench rot;
    // 코드 노드는 호출 앞 사슬에서 읽는다(호출 출력 쓰기 뒤에서 읽으면 순환이다).
    const Guid pick = RotRowCode(rot, "Out = Index == 1;", {{"Out", "bool"}});
    const Guid call = RotStackCall(rot, test);
    rot.emitter.doc.Connect(pick, "Out", call, "Invert Rotation Quaternion");
    RotCompiled result(rot, false);
    REQUIRE(result.Clean());
    BenchExecution run(result.compiled.data, RotValues);
    for (usize row = 0; row < RotRowCases; ++row) {
        RotStackCase rowCase = test;
        rowCase.invert = row == 1;
        RotTrig trig;
        RotVec expected[RotStackVectors];
        RotStackExpected(rowCase, trig, expected);
        for (usize index = 0; index < RotStackVectors; ++index) {
            CHECK(RotIsRow(run, RotStackTargets[index], row, expected[index].v, RotComponents3));
        }
    }
}

} // namespace rocks::plume_cook_test
