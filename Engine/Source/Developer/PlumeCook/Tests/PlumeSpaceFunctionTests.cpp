#include "PlumeModuleBench.h"

#include <Base/InitializerList.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeLibraryEnums.h>
#include <Plume/PlumeScriptRole.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <TestSupport/Test.h>

// PU4f2b1 공간 라이브러리 함수 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.15-ParticleSpawnModules.ko.md "PU4f2b1 공간 함수"): Transform Base 전수(범위 밖 enum·실행
// 값 공간 포함), Transform Vector·Position의 (원본, 대상) 아홉 × 로컬 공간 둘 × Apply Scale 둘
// golden, Emitter.LocalSpace가 컴파일 상수로 접힘(uniform 없음 — 입자 단계와 시스템 스크립트의
// 이미터 단계), Simulation Position, Direction And Length Safe, Gravity Force Coordinate Space.
// 기대값은 6.12.5절 행렬 연산 차례(성분 k 순서 곱 뒤 더하기)와 7.12절 rsq·rcp·sqrt 규칙으로 계산한
// bit다.
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

constexpr int32 SpaceSimulation = 0;
constexpr int32 SpaceWorld = 1;
constexpr int32 SpaceLocal = 2;
// ENiagaraCoordinateSpace 밖 값이다(어느 비교에도 맞지 않는다).
constexpr int32 SpaceOutOfRange = 3;
constexpr int32 SpaceKnownCount = 3;
constexpr int32 SpaceTrue = -1;
constexpr usize SpaceSide = 4;
constexpr usize SpaceMatrixComponents = SpaceSide * SpaceSide;
constexpr usize SpaceVectorComponents = 3;
// 엔진 행렬 넷의 번호다(SpaceMatrixNames 차례).
constexpr usize SpaceLocalToWorld = 0;
constexpr usize SpaceWorldToLocal = 1;
constexpr usize SpaceLocalToWorldNoScale = 2;
constexpr usize SpaceWorldToLocalNoScale = 3;
constexpr usize SpaceMatrixCount = 4;
// Transform Base에 넘기는 두 행렬(엔진 행렬과 다른 값)의 번호다.
constexpr usize SpaceBaseFirst = SpaceMatrixCount;
constexpr usize SpaceBaseSecond = SpaceMatrixCount + 1;
constexpr StringView SpaceMatrixNames[SpaceMatrixCount] = {
    "Engine.Owner.SystemLocalToWorld", "Engine.Owner.SystemWorldToLocal",
    "Engine.Owner.SystemLocalToWorldNoScale", "Engine.Owner.SystemWorldToLocalNoScale"};
// 행렬 성분 값 = (성분 번호 + 1) × 배율 + 치우침이다(행렬마다 회전·크기·이동이 다른 값).
constexpr float SpaceMatrixScale[] = {0.5f, -0.25f, 0.75f, 1.25f, -0.625f, 0.375f};
constexpr float SpaceMatrixOffset[] = {0.1f, 2.0f, -1.5f, 0.3f, 0.7f, -2.25f};
constexpr float SpaceOwnerPosition[SpaceVectorComponents] = {100.0f, -200.0f, 300.0f};
constexpr float SpaceVector[SpaceVectorComponents] = {1.5f, -2.25f, 3.0f};
constexpr float SpacePosition[SpaceVectorComponents] = {0.75f, 4.5f, -1.25f};
// Gravity Force 기본 Gravity다(질량은 쓰지 않아 핀 기본값 1).
constexpr float SpaceGravity[SpaceVectorComponents] = {0.0f, 0.0f, -980.0f};
// Gravity Force Coordinate Space 핀에 값을 저장하지 않으면 피호출 Input 기본값이다(UE
// StaticSwitchDefaultValue 1 — World, 06.12.15절 static 기본값 규칙).
constexpr int32 SpaceGravityDefault = SpaceWorld;
// VM rsq·rcp·sqrt의 0 보호 문턱이다(7.12절).
constexpr float SpaceSafeEpsilon = 1.0e-8f;

float SpaceMatrixAt(usize matrix, usize component) noexcept {
    return static_cast<float>(component + 1) * SpaceMatrixScale[matrix] + SpaceMatrixOffset[matrix];
}

// 엔진 값 함수다: 엔진 행렬 넷·소유자 위치, 나머지는 BenchValues.
uint32 SpaceValues(PlumeUniformSourceKind kind, StringView name, uint32 component) noexcept {
    if (kind == PlumeUniformSourceKind::Engine) {
        for (usize matrix = 0; matrix < SpaceMatrixCount; ++matrix) {
            if (name == SpaceMatrixNames[matrix] && component < SpaceMatrixComponents) {
                return pct::FloatBits(SpaceMatrixAt(matrix, component));
            }
        }

        if (name == "Engine.Owner.Position" && component < SpaceVectorComponents) {
            return pct::FloatBits(SpaceOwnerPosition[component]);
        }
    }

    return BenchValues(kind, name, component);
}

// UE TransformBase 식이다(같은 공간 비교는 enum 값마다 — 범위 밖 값은 맞지 않는다).
bool SpaceUseOriginal(int32 source, int32 destination, bool local) noexcept {
    const bool same = (source == SpaceSimulation && destination == SpaceSimulation) ||
                      (source == SpaceWorld && destination == SpaceWorld) ||
                      (source == SpaceLocal && destination == SpaceLocal);
    const bool simulationLocal = (source == SpaceSimulation && destination == SpaceLocal) ||
                                 (source == SpaceLocal && destination == SpaceSimulation);
    const bool simulationWorld = (source == SpaceSimulation && destination == SpaceWorld) ||
                                 (source == SpaceWorld && destination == SpaceSimulation);
    return same || (local && simulationLocal) || (!local && simulationWorld);
}

bool SpaceToWorld(int32 source, int32 destination, bool local) noexcept {
    return (local && source == SpaceSimulation && destination == SpaceWorld) ||
           (source == SpaceLocal && destination == SpaceWorld) ||
           (!local && source == SpaceLocal && destination == SpaceSimulation);
}

// Matrix::TransformVector·TransformPosition 기준이다: R[j] = Σ(k < 3) V[k] × M[k][j] (+ M[3][j]).
void SpaceTransform(usize matrix, const float* value, bool position, float* out) noexcept {
    for (usize column = 0; column < SpaceVectorComponents; ++column) {
        float sum = value[0] * SpaceMatrixAt(matrix, column);
        for (usize row = 1; row < SpaceVectorComponents; ++row) {
            const float term = value[row] * SpaceMatrixAt(matrix, row * SpaceSide + column);
            sum = sum + term;
        }

        if (position) {
            sum = sum + SpaceMatrixAt(matrix, (SpaceSide - 1) * SpaceSide + column);
        }

        out[column] = sum;
    }
}

// Transform Vector·Position 기대값이다(Apply Scale이면 크기 있는 행렬).
void SpaceExpected(int32 source, int32 destination, bool local, bool scale, const float* value,
                   bool position, float* out) noexcept {
    if (SpaceUseOriginal(source, destination, local)) {
        for (usize component = 0; component < SpaceVectorComponents; ++component) {
            out[component] = value[component];
        }

        return;
    }

    const bool toWorld = SpaceToWorld(source, destination, local);
    const usize matrix = scale ? (toWorld ? SpaceLocalToWorld : SpaceWorldToLocal)
                               : (toWorld ? SpaceLocalToWorldNoScale : SpaceWorldToLocalNoScale);
    SpaceTransform(matrix, value, position, out);
}

// run의 name(성분 count개) 행 row가 expected와 bit까지 같은가.
bool SpaceFloatsAre(pct::DataRun& run, StringView name, usize row, const float* expected,
                    usize count) noexcept {
    for (usize component = 0; component < count; ++component) {
        if (pct::FloatBits(run.OutFloat(name, static_cast<uint32>(component), row)) !=
            pct::FloatBits(expected[component])) {
            return false;
        }
    }

    return true;
}

Array<uint8> SpaceFloatBytes(const float* values, usize count) noexcept {
    Array<uint8> bytes = pct::FloatBytes({values[0]});
    for (usize index = 1; index < count; ++index) {
        const Array<uint8> next = pct::FloatBytes({values[index]});
        pct::Need(bytes.TryAppend(next.View()).IsOk(), "space bytes failed");
    }

    return bytes;
}

Array<uint8> SpaceMatrixBytes(usize matrix) noexcept {
    float values[SpaceMatrixComponents] = {};
    for (usize component = 0; component < SpaceMatrixComponents; ++component) {
        values[component] = SpaceMatrixAt(matrix, component);
    }

    return SpaceFloatBytes(values, SpaceMatrixComponents);
}

// 엔진 함수 호출 노드다.
Guid SpaceCall(pct::ScriptDoc& doc, StringView name, AssetId function,
               std::initializer_list<pct::ScriptPin> inputs,
               std::initializer_list<pct::ScriptPin> outputs) noexcept {
    const PlumeEngineScriptEntry& entry = BenchEntry(function);
    PlumeCallNodeProperties properties(doc.env.allocator);
    properties.name = doc.env.Intern(name);
    properties.script = entry.id;
    properties.scriptVersion = entry.versionId;
    doc.env.Pins(properties.inputs, inputs);
    doc.env.Pins(properties.outputs, outputs);
    return doc.Add(PlumeNodeKind::Call, properties);
}

// Transform Vector(position이면 Transform Position) 호출이다: 값·공간·Apply Scale은 저장 값.
Guid SpaceTransformCall(pct::ScriptDoc& doc, StringView name, bool position, int32 source,
                        int32 destination, bool scale) noexcept {
    const StringView valuePin = position ? StringView("Position") : StringView("InVector");
    const StringView valueType = position ? StringView("position") : StringView("vec3");
    const Guid call = SpaceCall(
        doc, name,
        position ? PlumeEngineScriptTransformPositionId : PlumeEngineScriptTransformVectorId,
        {{valuePin, valueType},
         {"Source Space", PlumeCoordinateSpaceTypeName},
         {"Destination Space", PlumeCoordinateSpaceTypeName},
         {"Apply Scale", "bool"}},
        {{position ? StringView("Position") : StringView("OutVector"), valueType}});
    doc.SetValue(call, valuePin,
                 SpaceFloatBytes(position ? SpacePosition : SpaceVector, SpaceVectorComponents));
    doc.SetValue(call, "Source Space", pct::IntBytes({source}));
    doc.SetValue(call, "Destination Space", pct::IntBytes({destination}));
    doc.SetValue(call, "Apply Scale", pct::IntBytes({scale ? SpaceTrue : 0}));
    return call;
}

// 공간 함수 시험 이미터다: 입자 생성·갱신 사슬(시험이 호출을 넣는다), 이미터 단계는 통과.
struct SpaceBench {
    SpaceBench() noexcept
        : emitter(bench.env), spawn(emitter.doc, emitter.map), update(emitter.doc, emitter.map) {
        // 가져오기는 PlumeCook_EngineScriptSources가 시험한다 — 여기서는 준비다.
        pct::Need(bench.ready && bench.ImportAll(), "space bench import failed");
    }

    // 사슬을 출력에 잇고 이미터 원소(로컬 공간 표지)를 만든다.
    void Finish(bool localSpace) noexcept {
        spawn.End(emitter.particleSpawn);
        update.End(emitter.particleUpdate);
        emitter.Pass(emitter.emitterSpawn);
        emitter.Pass(emitter.emitterUpdate);
        entries[0] = emitter.Entry(0, pct::SystemEmitterA);
        entries[0].localSpace = localSpace;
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

// 스크립트 uniform 가운데 이름이 LocalSpace로 끝나는 것이 없는가(대소문자 무시).
bool SpaceNoLocalSpaceUniform(const PlumeCompiledScriptData& script) noexcept {
    for (const PlumeCompiledUniformData& uniform : script.uniforms) {
        if (uniform.name.View().EndsWith("LocalSpace")) {
            return false;
        }
    }

    return true;
}

// 시스템 결과 전체(시스템 두 단계·이미터마다 입자 두 단계)에 LocalSpace uniform이 없는가.
bool SpaceLocalSpaceFolded(const PlumeCompiledSystemData& data) noexcept {
    bool folded =
        SpaceNoLocalSpaceUniform(data.systemSpawn) && SpaceNoLocalSpaceUniform(data.systemUpdate);
    for (const PlumeCompiledEmitterData& emitter : data.emitters) {
        folded = folded && SpaceNoLocalSpaceUniform(emitter.particleSpawn) &&
                 SpaceNoLocalSpaceUniform(emitter.particleUpdate);
    }

    return folded;
}

// Transform Base 한 경우다: 공간 둘·로컬 공간을 저장 값으로 넘기고 두 출력을 본다.
void SpaceBaseCase(int32 source, int32 destination, bool local) noexcept {
    SpaceBench space;
    pct::ScriptDoc& doc = space.emitter.doc;
    const Guid call = SpaceCall(doc, "Base", PlumeEngineScriptTransformBaseId,
                                {{"Source Space", PlumeCoordinateSpaceTypeName},
                                 {"Destination Space", PlumeCoordinateSpaceTypeName},
                                 {"LocalToWorldTransform", "matrix"},
                                 {"WorldToLocalTransform", "matrix"},
                                 {"bLocalSpace", "bool"}},
                                {{"bUseOriginal", "bool"}, {"OutTransform", "matrix"}});
    doc.SetValue(call, "Source Space", pct::IntBytes({source}));
    doc.SetValue(call, "Destination Space", pct::IntBytes({destination}));
    doc.SetValue(call, "LocalToWorldTransform", SpaceMatrixBytes(SpaceBaseFirst));
    doc.SetValue(call, "WorldToLocalTransform", SpaceMatrixBytes(SpaceBaseSecond));
    doc.SetValue(call, "bLocalSpace", pct::IntBytes({local ? SpaceTrue : 0}));
    space.spawn.Store(call, "bUseOriginal", "Particles.U", "bool");
    space.spawn.Store(call, "OutTransform", "Particles.M", "matrix");
    space.Finish(false);
    pct::SystemDoc system(space.bench.env);
    BenchCompile compiled(space.bench, system, space.Emitters());
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    BenchExecution run(compiled.data, SpaceValues);
    const bool original = SpaceUseOriginal(source, destination, local);
    const usize matrix =
        SpaceToWorld(source, destination, local) ? SpaceBaseFirst : SpaceBaseSecond;
    float expected[SpaceMatrixComponents] = {};
    for (usize component = 0; component < SpaceMatrixComponents; ++component) {
        expected[component] = SpaceMatrixAt(matrix, component);
    }

    for (usize row = 0; row < BenchRows; ++row) {
        CHECK(run.particleSpawn.OutInt("Particles.U", 0, row) == (original ? SpaceTrue : 0));
        CHECK(
            SpaceFloatsAre(run.particleSpawn, "Particles.M", row, expected, SpaceMatrixComponents));
    }
}

// Transform Vector·Position 한 경우다(두 호출을 입자 생성에 넣는다).
void SpaceTransformCase(int32 source, int32 destination, bool local, bool scale) noexcept {
    SpaceBench space;
    pct::ScriptDoc& doc = space.emitter.doc;
    space.spawn.Store(SpaceTransformCall(doc, "Vector", false, source, destination, scale),
                      "OutVector", "Particles.V", "vec3");
    space.spawn.Store(SpaceTransformCall(doc, "Position", true, source, destination, scale),
                      "Position#Out", "Particles.P", "position");
    space.Finish(local);
    pct::SystemDoc system(space.bench.env);
    BenchCompile compiled(space.bench, system, space.Emitters());
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    // Emitter.LocalSpace는 함수 안에서도 컴파일 상수다(6.12.11절 — 실행 uniform이 아니다).
    CHECK(SpaceLocalSpaceFolded(compiled.data));
    BenchExecution run(compiled.data, SpaceValues);
    float vector[SpaceVectorComponents] = {};
    float position[SpaceVectorComponents] = {};
    SpaceExpected(source, destination, local, scale, SpaceVector, false, vector);
    SpaceExpected(source, destination, local, scale, SpacePosition, true, position);
    for (usize row = 0; row < BenchRows; ++row) {
        CHECK(SpaceFloatsAre(run.particleSpawn, "Particles.V", row, vector, SpaceVectorComponents));
        CHECK(
            SpaceFloatsAre(run.particleSpawn, "Particles.P", row, position, SpaceVectorComponents));
    }
}

// VM 규칙의 dot·rsq·rcp·sqrt다(7.12절 — 성분 k 순서 곱 뒤 더하기, 0 보호).
float SpaceDot(const float* left, const float* right) noexcept {
    float sum = left[0] * right[0];
    for (usize component = 1; component < SpaceVectorComponents; ++component) {
        const float term = left[component] * right[component];
        sum = sum + term;
    }

    return sum;
}

float SpaceRsq(float value) noexcept {
    return value > SpaceSafeEpsilon ? 1.0f / platform::PlatformMath::Sqrt(value) : 0.0f;
}

float SpaceRcp(float value) noexcept {
    const float magnitude = value < 0.0f ? -value : value;
    return magnitude > SpaceSafeEpsilon ? 1.0f / value : 0.0f;
}

float SpaceSqrt(float value) noexcept {
    return value > SpaceSafeEpsilon ? platform::PlatformMath::Sqrt(value) : 0.0f;
}

// Direction And Length Safe 한 경우다: stored면 Vector를 저장 값으로 넘기고(아니면 함수 기본값 0
// 벡터), storeRest면 Fallback·Threshold도 넘긴다(아니면 함수 기본값 (0, 0, 1)·1e−5 — 기대값 계산은
// fallback·threshold에 그 값을 둔다).
struct SpaceSafeCase {
    bool stored = true;
    bool storeRest = true;
    float vector[SpaceVectorComponents] = {};
    float fallback[SpaceVectorComponents] = {};
    float threshold = 0.0f;
    bool below = false;
};

void SpaceSafeCheck(const SpaceSafeCase& test) noexcept {
    SpaceBench space;
    pct::ScriptDoc& doc = space.emitter.doc;
    const Guid call =
        SpaceCall(doc, "Safe", PlumeEngineScriptDirectionAndLengthSafeId,
                  {{"Vector", "vec3"}, {"Fallback Vector", "vec3"}, {"Threshold", "float"}},
                  {{"Direction", "vec3"}, {"Length", "float"}, {"Below Threshold", "bool"}});
    if (test.stored) {
        doc.SetValue(call, "Vector", SpaceFloatBytes(test.vector, SpaceVectorComponents));
    }

    if (test.stored && test.storeRest) {
        doc.SetValue(call, "Fallback Vector",
                     SpaceFloatBytes(test.fallback, SpaceVectorComponents));
        doc.SetValue(call, "Threshold", pct::FloatBytes({test.threshold}));
    }

    space.spawn.Store(call, "Direction", "Particles.Direction", "vec3");
    space.spawn.Store(call, "Length", "Particles.Length", "float");
    space.spawn.Store(call, "Below Threshold", "Particles.Below", "bool");
    space.Finish(false);
    pct::SystemDoc system(space.bench.env);
    BenchCompile compiled(space.bench, system, space.Emitters());
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    BenchExecution run(compiled.data, SpaceValues);

    const float squared = SpaceDot(test.vector, test.vector);
    const float limit = test.threshold * test.threshold;
    const bool below = squared < limit;
    CHECK(below == test.below);
    const float inverse = SpaceRsq(squared);
    float direction[SpaceVectorComponents] = {};
    for (usize component = 0; component < SpaceVectorComponents; ++component) {
        direction[component] = below ? test.fallback[component] : test.vector[component] * inverse;
    }

    const float length =
        below ? SpaceSqrt(SpaceDot(test.fallback, test.fallback)) : SpaceRcp(inverse);
    for (usize row = 0; row < BenchRows; ++row) {
        CHECK(SpaceFloatsAre(run.particleSpawn, "Particles.Direction", row, direction,
                             SpaceVectorComponents));
        CHECK(pct::FloatBits(run.particleSpawn.OutFloat("Particles.Length", 0, row)) ==
              pct::FloatBits(length));
        CHECK(run.particleSpawn.OutInt("Particles.Below", 0, row) == (below ? SpaceTrue : 0));
    }
}

// Gravity Force를 Coordinate Space(static) 값으로 입자 갱신에 부르고 더한 힘을 본다. stored가
// 거짓이면 핀 값을 저장하지 않고(피호출 기본값) coordinate는 그 기대 공간이다.
void SpaceGravityCheck(int32 coordinate, bool local, bool stored) noexcept {
    SpaceBench space;
    pct::ScriptDoc& doc = space.emitter.doc;
    const PlumeEngineScriptEntry& entry = BenchEntry(PlumeEngineScriptGravityForceId);
    PlumeCallNodeProperties properties(doc.env.allocator);
    properties.name = doc.env.Intern("GravityForce");
    properties.script = entry.id;
    properties.scriptVersion = entry.versionId;
    doc.env.Pins(properties.inputs, {{"Source", "parameterMap"},
                                     {"Coordinate Space", PlumeCoordinateSpaceTypeName, true}});
    doc.env.Pins(properties.outputs, {{"Dest", "parameterMap"}});
    const Guid call = doc.Add(PlumeNodeKind::Call, properties);
    if (stored) {
        doc.SetValue(call, "Coordinate Space", pct::IntBytes({coordinate}));
    }

    space.update.Then(call);
    space.update.Copy("Transient.PhysicsForce", "Particles.Probe", "vec3");
    space.Finish(local);
    pct::SystemDoc system(space.bench.env);
    BenchCompile compiled(space.bench, system, space.Emitters());
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(SpaceLocalSpaceFolded(compiled.data));
    BenchExecution run(compiled.data, SpaceValues);
    // 질량을 쓰지 않아 1이다: F = Gravity × 1. World·Local은 시뮬레이션 공간으로 바꾼다(크기 없는
    // 행렬 — Apply Scale 거짓).
    float force[SpaceVectorComponents] = {};
    for (usize component = 0; component < SpaceVectorComponents; ++component) {
        force[component] = SpaceGravity[component] * 1.0f;
    }

    float expected[SpaceVectorComponents] = {};
    SpaceExpected(coordinate, SpaceSimulation, local, false, force, false, expected);
    float sum[SpaceVectorComponents] = {};
    for (usize component = 0; component < SpaceVectorComponents; ++component) {
        sum[component] = 0.0f + expected[component];
    }

    for (usize row = 0; row < BenchRows; ++row) {
        CHECK(
            SpaceFloatsAre(run.particleUpdate, "Particles.Probe", row, sum, SpaceVectorComponents));
    }
}

} // namespace

// (원본, 대상) 열여섯(범위 밖 3 포함) × 로컬 공간 둘의 bUseOriginal·OutTransform 전수다.
TEST(PlumeCook_SpaceTransformBase) {
    for (int32 source = 0; source <= SpaceOutOfRange; ++source) {
        for (int32 destination = 0; destination <= SpaceOutOfRange; ++destination) {
            for (const bool local : {false, true}) {
                SpaceBaseCase(source, destination, local);
            }
        }
    }
}

// 공간이 실행 값(입자 속성)이어도 같은 식이다: World → Simulation, 로컬 공간이면 변환하고
// WorldToLocalTransform을 고른다.
TEST(PlumeCook_SpaceTransformBaseRuntimeSpace) {
    SpaceBench space;
    pct::ScriptDoc& doc = space.emitter.doc;
    space.spawn.Write("Particles.Space", PlumeCoordinateSpaceTypeName, pct::IntBytes({SpaceWorld}));
    const Guid get = doc.MapGet({{"Particles.Space", PlumeCoordinateSpaceTypeName}});
    doc.Connect(space.update.node, space.update.pin, get, "Source");
    const Guid call = SpaceCall(doc, "Base", PlumeEngineScriptTransformBaseId,
                                {{"Source Space", PlumeCoordinateSpaceTypeName},
                                 {"Destination Space", PlumeCoordinateSpaceTypeName},
                                 {"LocalToWorldTransform", "matrix"},
                                 {"WorldToLocalTransform", "matrix"},
                                 {"bLocalSpace", "bool"}},
                                {{"bUseOriginal", "bool"}, {"OutTransform", "matrix"}});
    doc.Connect(get, "Particles.Space", call, "Source Space");
    doc.SetValue(call, "Destination Space", pct::IntBytes({SpaceSimulation}));
    doc.SetValue(call, "LocalToWorldTransform", SpaceMatrixBytes(SpaceBaseFirst));
    doc.SetValue(call, "WorldToLocalTransform", SpaceMatrixBytes(SpaceBaseSecond));
    doc.SetValue(call, "bLocalSpace", pct::IntBytes({SpaceTrue}));
    space.update.Store(call, "bUseOriginal", "Particles.U", "bool");
    space.update.Store(call, "OutTransform", "Particles.M", "matrix");
    space.Finish(false);
    pct::SystemDoc system(space.bench.env);
    BenchCompile compiled(space.bench, system, space.Emitters());
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    BenchExecution run(compiled.data, SpaceValues);
    float expected[SpaceMatrixComponents] = {};
    for (usize component = 0; component < SpaceMatrixComponents; ++component) {
        expected[component] = SpaceMatrixAt(SpaceBaseSecond, component);
    }

    for (usize row = 0; row < BenchRows; ++row) {
        CHECK(run.particleUpdate.OutInt("Particles.U", 0, row) == 0);
        CHECK(SpaceFloatsAre(run.particleUpdate, "Particles.M", row, expected,
                             SpaceMatrixComponents));
    }
}

// (원본, 대상) 아홉 × 로컬 공간 둘 × Apply Scale 둘의 Transform Vector·Position golden이다.
// 원값을 쓰는 조합은 입력과 bit가 같고, Position에만 이동(4행)이 붙는다.
TEST(PlumeCook_SpaceTransformVectorPosition) {
    for (int32 source = 0; source < SpaceKnownCount; ++source) {
        for (int32 destination = 0; destination < SpaceKnownCount; ++destination) {
            for (const bool local : {false, true}) {
                for (const bool scale : {false, true}) {
                    SpaceTransformCase(source, destination, local, scale);
                }
            }
        }
    }
}

// 시스템 스크립트의 이미터 단계에서 부르면 Emitter.LocalSpace가 이미터마다 컴파일 상수로 접힌다:
// 로컬 공간 이미터 A는 World → Simulation을 WorldToLocal(크기 없음)로 바꾸고, 월드 공간 이미터 B는
// 원값이다. Simulation Position은 A가 0, B가 소유자 위치다. uniform에 LocalSpace가 없다.
TEST(PlumeCook_SpaceEmitterStage) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    pct::SystemEmitterDoc first(bench.env);
    pct::SystemEmitterDoc second(bench.env);
    PlumeSystemCompileEmitter emitters[2];
    pct::SystemEmitterDoc* docs[] = {&first, &second};
    const StringView names[] = {pct::SystemEmitterA, pct::SystemEmitterB};
    for (usize index = 0; index < 2; ++index) {
        pct::SystemEmitterDoc& emitter = *docs[index];
        BenchChain spawn(emitter.doc, emitter.map);
        spawn.Write("Emitter.ExecutionState", PlumeExecutionStateTypeName, pct::IntBytes({0}));
        spawn.Store(
            SpaceTransformCall(emitter.doc, "Vector", false, SpaceWorld, SpaceSimulation, false),
            "OutVector", "Emitter.V", "vec3");
        spawn.Store(SpaceCall(emitter.doc, "Origin", PlumeEngineScriptSimulationPositionId, {},
                              {{"SimulationPosition", "position"}}),
                    "SimulationPosition", "Emitter.S", "position");
        spawn.End(emitter.emitterSpawn);
        emitter.Pass(emitter.emitterUpdate);
        emitter.Pass(emitter.particleSpawn);
        emitter.Pass(emitter.particleUpdate);
        emitters[index] = emitter.Entry(index, names[index]);
        emitters[index].localSpace = index == 0;
    }

    BenchStageSystemDoc system(bench.env);
    BenchCompile compiled(bench, system.Request(bench, emitters));
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(SpaceLocalSpaceFolded(compiled.data));
    BenchSystemRun run(compiled.data, SpaceValues);
    float local[SpaceVectorComponents] = {};
    float world[SpaceVectorComponents] = {};
    SpaceExpected(SpaceWorld, SpaceSimulation, true, false, SpaceVector, false, local);
    SpaceExpected(SpaceWorld, SpaceSimulation, false, false, SpaceVector, false, world);
    const float zero[SpaceVectorComponents] = {};
    CHECK(SpaceFloatsAre(run.spawn, "A.V", 0, local, SpaceVectorComponents));
    CHECK(SpaceFloatsAre(run.spawn, "B.V", 0, world, SpaceVectorComponents));
    CHECK(SpaceFloatsAre(run.spawn, "A.S", 0, zero, SpaceVectorComponents));
    CHECK(SpaceFloatsAre(run.spawn, "B.S", 0, SpaceOwnerPosition, SpaceVectorComponents));
}

// Simulation Position은 로컬 공간이면 0, 아니면 Engine.Owner.Position이다(입자 생성·갱신).
TEST(PlumeCook_SpaceSimulationPosition) {
    for (const bool local : {false, true}) {
        SpaceBench space;
        pct::ScriptDoc& doc = space.emitter.doc;
        space.spawn.Store(SpaceCall(doc, "Origin", PlumeEngineScriptSimulationPositionId, {},
                                    {{"SimulationPosition", "position"}}),
                          "SimulationPosition", "Particles.S", "position");
        space.update.Store(SpaceCall(doc, "UpdateOrigin", PlumeEngineScriptSimulationPositionId, {},
                                     {{"SimulationPosition", "position"}}),
                           "SimulationPosition", "Particles.T", "position");
        space.Finish(local);
        pct::SystemDoc system(space.bench.env);
        BenchCompile compiled(space.bench, system, space.Emitters());
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(SpaceLocalSpaceFolded(compiled.data));
        BenchExecution run(compiled.data, SpaceValues);
        const float zero[SpaceVectorComponents] = {};
        const float* expected = local ? zero : SpaceOwnerPosition;
        for (usize row = 0; row < BenchRows; ++row) {
            CHECK(SpaceFloatsAre(run.particleUpdate, "Particles.S", row, expected,
                                 SpaceVectorComponents));
            CHECK(SpaceFloatsAre(run.particleUpdate, "Particles.T", row, expected,
                                 SpaceVectorComponents));
        }
    }
}

// float 하나 아래 값이다(양수 — bit 하나 뺌).
float SpaceFloatBelow(float value) noexcept {
    return platform::BitCast<float>(pct::FloatBits(value) - 1u);
}

// Direction And Length Safe: 0 벡터(대체 벡터·그 길이·참), 제곱 길이가 문턱² 바로 아래(참)와
// 같음(거짓 — `<`), 보통 벡터(방향·길이 bit), 저장 값 없는 핀(기본값만), 기본 문턱 1e−5의 경계
// 둘(Vector만 저장 — 문턱 기본값 bit가 틀리면 결과가 바뀐다).
TEST(PlumeCook_SpaceDirectionAndLengthSafe) {
    SpaceSafeCase zero;
    zero.fallback[0] = 2.0f;
    zero.threshold = 0.5f;
    zero.below = true;
    SpaceSafeCheck(zero);

    // dot = x² 가 0.25 바로 아래가 되도록 0.5 바로 아래 x를 쓴다.
    SpaceSafeCase justBelow;
    justBelow.vector[0] = SpaceFloatBelow(0.5f);
    justBelow.fallback[1] = 1.0f;
    justBelow.threshold = 0.5f;
    justBelow.below = true;
    SpaceSafeCheck(justBelow);

    SpaceSafeCase equal;
    equal.vector[0] = 0.5f;
    equal.fallback[2] = 1.0f;
    equal.threshold = 0.5f;
    equal.below = false;
    SpaceSafeCheck(equal);

    SpaceSafeCase normal;
    normal.vector[0] = 3.0f;
    normal.vector[1] = -4.0f;
    normal.vector[2] = 1.5f;
    normal.fallback[2] = 1.0f;
    normal.threshold = 0.5f;
    normal.below = false;
    SpaceSafeCheck(normal);

    SpaceSafeCase defaults;
    defaults.stored = false;
    defaults.fallback[2] = 1.0f;
    defaults.threshold = 1.0e-5f;
    defaults.below = true;
    SpaceSafeCheck(defaults);

    // 기본 문턱(1e−5)과 같은 길이는 거짓, 바로 아래 길이는 참이다.
    SpaceSafeCase atDefault;
    atDefault.storeRest = false;
    atDefault.vector[0] = 1.0e-5f;
    atDefault.fallback[2] = 1.0f;
    atDefault.threshold = 1.0e-5f;
    atDefault.below = false;
    SpaceSafeCheck(atDefault);

    SpaceSafeCase belowDefault;
    belowDefault.storeRest = false;
    belowDefault.vector[0] = SpaceFloatBelow(1.0e-5f);
    belowDefault.fallback[2] = 1.0f;
    belowDefault.threshold = 1.0e-5f;
    belowDefault.below = true;
    SpaceSafeCheck(belowDefault);
}

// Gravity Force Coordinate Space 셋 × 로컬 공간 둘(06.12.15절 표): Simulation은 그대로, World는
// 로컬 공간이면 WorldToLocal(크기 없음)로 바꾸고, Local은 월드 공간이면 LocalToWorld(크기 없음)로
// 바꾼다. 값을 저장하지 않은 핀은 UE 기본값 World다(월드 공간이면 그대로라 지금 Gravity golden과
// 같고, 로컬 공간이면 WorldToLocal — 기본값이 Simulation이면 다르다).
TEST(PlumeCook_SpaceGravityCoordinateSpace) {
    for (int32 coordinate = 0; coordinate < SpaceKnownCount; ++coordinate) {
        for (const bool local : {false, true}) {
            SpaceGravityCheck(coordinate, local, true);
        }
    }

    for (const bool local : {false, true}) {
        SpaceGravityCheck(SpaceGravityDefault, local, false);
    }
}

} // namespace rocks::plume_cook_test
