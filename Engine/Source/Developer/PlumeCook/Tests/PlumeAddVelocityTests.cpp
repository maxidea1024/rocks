#include "PlumeConeExpected.h"
#include "PlumeDistanceExpected.h"
#include "PlumeRotationExpected.h"

#include <Base/InitializerList.h>
#include <Localization/Text.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeLibraryEnums.h>
#include <Plume/PlumeLibraryVisibility.h>
#include <Plume/PlumeModuleDependency.h>
#include <Plume/PlumeModuleDependencyUsage.h>
#include <Plume/PlumeScriptRole.h>
#include <Plume/PlumeScriptVariable.h>
#include <Plume/PlumeScriptVersion.h>
#include <TestSupport/Test.h>

// PU4f2c3 Add Velocity 1.2 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.16-AddVelocity.ko.md "PU4f2c3 Add Velocity 1.2" 시험): 엔진 모듈을 입자 생성 사슬에 부르고
// Particles.Velocity와 Output.Module 두 값을 행마다 bit로 비교한다. 모듈 입력은 호출 앞 맵 쓰기
// (AddVelocity.<입력> — 별칭 이름의 앞선 쓰기)로 바꾸고 static은 호출 핀 저장 값이다. 기대값은 부품
// 함수 기대값(회전·거리·원뿔 — 제 시험이 bit로 고정)을 UE 그래프 차례로 엮고, sin·cos·pow와
// Direction And Length Safe는 같은 시스템 probe bit(PUD104), seed 난수는 기준 구현(6.12.5절)이다.
// 무작위 단위 벡터(같은 점 fallback)의 x·y만 허용 오차다(PU4f2a 시험과 같다).
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

// PlumeVelocityMode 값이다.
constexpr int32 AvLinear = 0;
constexpr int32 AvFromPoint = 1;
constexpr int32 AvInCone = 2;
// PlumeRandomnessMode Deterministic 값이다.
constexpr int32 AvDeterministic = 1;
constexpr StringView AvCallName = "AddVelocity";
// 소유자 위치다(월드 공간 이미터의 Engine.Emitter.SimulationPosition).
constexpr VmVec3 AvOwnerPosition{{100.0f, -200.0f, 300.0f}};
// 이미터 묶음 seed G(Emitter.RandomSeed)다.
constexpr int32 AvEmitterSeed = 24680;
// Radius Falloff Exponent 하한 1e−5의 bit다(그래프 리터럴).
constexpr uint32 AvExponentFloorBits = 0x3727C5ACu;
// In Cone의 Calculate Random Range Float 호출: Seed 핀 저장 값 −1, 호출 번호 1(원뿔 각 입력이라
// 원뿔 함수 안 호출 셋보다 먼저 낮춘다). 원뿔 함수 안 호출은 그다음 번호다.
constexpr int32 AvRandomRangeSeed = -1;
constexpr int32 AvRandomRangeCounter = 1;
constexpr int32 AvConeCounterBase = 1;
// From Point의 Calculate Random Unit Vector 호출 번호다(그 단계의 유일한 seed 난수).
constexpr int32 AvUnitCounter = 1;
// 무작위 단위 벡터 x·y의 허용 오차(속력 배율 앞)다.
constexpr float AvUnitTolerance = 1.0e-5f;
constexpr usize AvMatrixComponents = 16;
constexpr usize AvNearFarComponents = 2;
constexpr usize AvQuaternionComponents = 4;
constexpr StringView AvVelocityName = "Particles.Velocity";
constexpr StringView AvFalloffName = "Particles.AvFalloff";
constexpr StringView AvConeAxisName = "Particles.AvConeAxis";

// 한 경우의 static·모듈 입력이다. 기본값은 모듈 핀 기본값(06.12.16절 표)이고, 기본값과 다른
// 입력만 호출 앞에서 쓴다.
struct AvCase {
    int32 mode = AvLinear;
    int32 rotationMode = RotModeDefault;
    bool additional = false;
    int32 coneAngleMode = ConeDegrees;
    // Fixed Random Seed·Override Seed static이다(결정성 seed 셋 — AvSeeds).
    bool fixedSeed = false;
    bool overrideSeed = false;
    int32 randomnessMode = 0;
    // 이미터 결정성·로컬 공간 표지다.
    bool determinism = false;
    bool localSpace = false;

    VmVec3 velocity{{0.0f, 0.0f, 50.0f}};
    float speedScale = 1.0f;
    float speed = 25.0f;
    bool useFalloff = false;
    float constrain = 0.0f;
    bool invert = true;
    float nearFar[AvNearFarComponents] = {1.0f, 0.0f};
    float exponent = 1.0f;
    VmVec3 originOffset;
    int32 originSpace = RotLocal;
    // Velocity Origin·Default Position은 binding이다: override가 없으면 binding 값.
    bool overrideOrigin = false;
    VmVec3 origin;
    bool overrideDefaultPosition = false;
    VmVec3 defaultPosition;
    // 앞 모듈이 Particles.Position을 쓴다(Default Position binding이 읽는다).
    bool writePosition = false;
    VmVec3 position;

    VmVec3 coneAxis{{1.0f, 0.0f, 0.0f}};
    float coneAngle = 45.0f;
    float innerCone = 0.0f;
    bool useVelDistribution = false;
    float distribution = 0.5f;
    bool useConeFalloff = false;
    float speedFalloff = 0.7f;
    int32 seed = 0;

    int32 rotationSpace = RotLocal;
    VmVec3 yawPitchRoll;
    VmVec3 rotationAxis{{1.0f, 0.0f, 0.0f}};
    float rotationAngle = 0.0f;
    float quaternion[AvQuaternionComponents] = {0.0f, 0.0f, 0.0f, 1.0f};
    bool invertQuaternion = false;
    VmVec3 additionalYawPitchRoll;

    // 앞 모듈이 Particles.Velocity를 쓴다(Add Velocity는 그 값에 더한다).
    bool writePrior = false;
    VmVec3 prior;
};

struct AvExpected {
    VmVec3 velocity;
    float falloff = 0.0f;
    VmVec3 coneAxis;
    // From Point 두 위치가 같다(방향이 무작위 단위 벡터 fallback — 속력 speed).
    bool samePoint = false;
    float speed = 0.0f;
};

// 엔진 값이다: 회전 시험 값(System 축·크기 없는 두 행렬)에 Rotation Matrix binding이 읽는
// Engine.Owner.SystemLocalToWorld(회전 시험의 Rotation Matrix 입력 값), 소유자 위치, 묶음 seed를
// 더한다.
uint32 AvValues(PlumeUniformSourceKind kind, StringView name, uint32 component) noexcept {
    if (kind == PlumeUniformSourceKind::Engine) {
        if (name == "Emitter.RandomSeed" && component == 0) {
            return static_cast<uint32>(AvEmitterSeed);
        }

        if (name == "Engine.Owner.SystemLocalToWorld" && component < AvMatrixComponents) {
            return pct::FloatBits(RotFormulaMatrix(RotRotationMatrix).m[component]);
        }

        if (name == "Engine.Owner.Position" && component < VmVector3) {
            return pct::FloatBits(AvOwnerPosition.v[component]);
        }
    }

    return RotValues(kind, name, component);
}

// 입자 생성 단계 결정성 seed 셋이다(06.12.15절 r(X)): Fixed 참이면 s1 = (Override ? Seed : G),
// s2 = s3 = 0. 거짓이면 s1 = UniqueID(시험 묶음은 첫 생성이라 행 번호), s2 = Translator.CallID(읽기
// 차례 n = 호출 번호 − 1 — 모듈의 seed 난수 호출은 모두 Fixed가 같다), s3 = (Override ? Seed : G).
// seedPin은 그 호출의 Seed 입력 값이다.
RandomSeeds AvSeeds(const AvCase& test, int32 seedPin, usize row, int32 counter) noexcept {
    RandomSeeds seeds;
    seeds.counter = counter;
    const int32 chosen = test.overrideSeed ? seedPin : AvEmitterSeed;
    if (test.fixedSeed) {
        seeds.s1 = chosen;
        return seeds;
    }

    seeds.s1 = static_cast<int32>(row);
    seeds.s2 = RandomCallId(pct::SystemEmitterA, PlumeScriptRole::ParticleSpawn,
                            static_cast<uint32>(counter - 1));
    seeds.s3 = chosen;
    return seeds;
}

// VM lerp다: b × c + a × (1 − c).
float AvLerp(float a, float b, float c) noexcept {
    const float right = b * c;
    const float left = a * (1.0f - c);
    return right + left;
}

bool AvSameBits(const float* left, const float* right, usize count) noexcept {
    for (usize index = 0; index < count; ++index) {
        if (pct::FloatBits(left[index]) != pct::FloatBits(right[index])) {
            return false;
        }
    }

    return true;
}

RotVec AvRotVec(const VmVec3& value) noexcept {
    return RotVec{{value.v[0], value.v[1], value.v[2]}};
}

// Transform Stack Rotation의 TransformedVector다(법선·접선·종접선 0 — 회전 시험 기대값, sin·cos는
// probe bit).
VmVec3 AvRotate(const AvCase& test, const VmVec3& vector, FunctionProbes& probes) noexcept {
    RotStackCase stack;
    stack.mode = test.rotationMode;
    stack.localSpace = test.localSpace;
    stack.space = test.rotationSpace;
    stack.invert = test.invertQuaternion;
    stack.additional = test.additional;
    stack.vectors[0] = AvRotVec(vector);
    for (usize index = 1; index < RotStackVectors; ++index) {
        stack.vectors[index] = RotVec{};
    }

    stack.yawPitchRoll = AvRotVec(test.yawPitchRoll);
    stack.axis = AvRotVec(test.rotationAxis);
    stack.angle = test.rotationAngle;
    for (usize component = 0; component < AvQuaternionComponents; ++component) {
        stack.quaternion.v[component] = test.quaternion[component];
    }

    stack.additionalYawPitchRoll = AvRotVec(test.additionalYawPitchRoll);
    // 한 번 계산해 각을 모으고 probe bit를 담아 다시 계산한다(각은 sin·cos 결과에 기대지 않는다).
    RotTrig trig;
    RotVec out[RotStackVectors];
    RotStackExpected(stack, trig, out);
    for (usize index = 0; index < trig.count; ++index) {
        trig.sines[index] = probes.SineRadians(trig.angles[index]);
        trig.cosines[index] = probes.CosineRadians(trig.angles[index]);
    }

    trig.collecting = false;
    RotStackExpected(stack, trig, out);
    return VmVec3{{out[0].v[0], out[0].v[1], out[0].v[2]}};
}

// From Point의 T와 Output.Module.NormalizedFalloff다.
VmVec3 AvFromPointOf(const AvCase& test, FunctionProbes& probes, AvExpected& out) noexcept {
    // E = Transform Vector(Origin Offset → Simulation, 크기 없이) + Velocity Origin.
    const RotVec offset =
        RotToSimulation(AvRotVec(test.originOffset), test.originSpace, test.localSpace);
    VmVec3 origin;
    if (test.overrideOrigin) {
        origin = test.origin;
    } else if (!test.localSpace) {
        origin = AvOwnerPosition;
    }

    DistanceRangeCase range;
    if (test.overrideDefaultPosition) {
        range.start = test.defaultPosition;
    } else if (test.writePosition) {
        range.start = test.position;
    }

    for (usize axis = 0; axis < VmVector3; ++axis) {
        range.end.v[axis] = offset.v[axis] + origin.v[axis];
    }

    range.distance = test.constrain;
    // fallback(무작위 단위 벡터)은 두 위치가 같을 때만 쓰인다 — 그 경우는 samePoint로 따로 본다.
    range.fallback = VmVec3{};
    out.samePoint = AvSameBits(range.start.v, range.end.v, VmVector3);
    const DistanceRangeExpected distance = DistanceRangeOf(range, probes);
    out.falloff = distance.range;

    // S = Use Falloff Distance ? (Within ? Lerp(Y, X, pow(d, max(e, 1e−5))) : 0) : Velocity Speed.
    float speed = test.speed;
    if (test.useFalloff) {
        const float nearSpeed = test.speed * test.nearFar[0];
        const float farSpeed = test.speed * test.nearFar[1];
        const float exponent = VmMax(test.exponent, platform::BitCast<float>(AvExponentFloorBits));
        const float curve = probes.Pow(distance.range, exponent);
        speed = distance.within ? AvLerp(farSpeed, nearSpeed, curve) : 0.0f;
    }

    out.speed = speed;
    VmVec3 transformed;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        transformed.v[axis] = speed * distance.vector.v[axis];
    }

    return transformed;
}

// In Cone의 T(회전 앞)와 Output.Module.ConeAxis다(행 row의 seed).
VmVec3 AvInConeOf(const AvCase& test, FunctionProbes& probes, AvExpected& out, usize row) noexcept {
    // A = Direction And Length Safe(Cone Axis, (1, 0, 0), 1e−5).
    float length = 0.0f;
    bool below = false;
    probes.SafeDirection(test.coneAxis, ConeUnitX, platform::BitCast<float>(ConeThresholdBits),
                         out.coneAxis, length, below);

    // α = UseVelDistribution ? Cone Angle × Saturate(RandomRange(Lerp(1, −0.5, Saturate(m)), 1))
    // : Cone Angle. 무작위 호출은 Select의 두 입력을 모두 낮추므로 늘 번호 하나를 쓴다.
    const float distribution = VmClamp(test.distribution, 0.0f, 1.0f);
    const RandomSeeds seeds = AvSeeds(test, AvRandomRangeSeed, row, AvRandomRangeCounter);
    const float random = RandomExpectedFloat(seeds, AvLerp(1.0f, -0.5f, distribution), 1.0f);
    const float scaled = test.coneAngle * VmClamp(random, 0.0f, 1.0f);

    ConeCase cone;
    cone.angle = test.useVelDistribution ? scaled : test.coneAngle;
    cone.scale = test.speed;
    cone.distribution = 1.0f;
    cone.radial = 360.0f;
    cone.seed = test.seed;
    cone.axis = out.coneAxis;
    cone.inner = test.innerCone;
    cone.angleInput = test.coneAngleMode;
    cone.rotation = true;
    cone.endcaps = false;
    cone.random = true;
    cone.fixedSeed = true;
    // 원뿔 함수의 seed 셋은 모듈 seed 셋과 같다(Fixed·Override·Seed = Random Seed 전파).
    const RandomSeeds coneSeeds = AvSeeds(test, test.seed, row, AvConeCounterBase + 1);
    cone.seed = coneSeeds.s1;
    cone.perParticle = !test.fixedSeed;
    cone.particle = static_cast<int32>(row);
    cone.callIdBase = RandomCallId(pct::SystemEmitterA, PlumeScriptRole::ParticleSpawn, 0);
    cone.group = coneSeeds.s3;
    const ConeExpected point = ConeExpectedOf(cone, AvConeCounterBase, probes);
    if (!test.useConeFalloff) {
        return point.vector;
    }

    // T = V × Lerp(1, pow(Saturate(N · A), k × 10), k), k = Saturate(Speed Falloff From Cone Axis).
    const float amount = VmClamp(test.speedFalloff, 0.0f, 1.0f);
    const float along = VmClamp(VmDot(point.normal.v, out.coneAxis.v, VmVector3), 0.0f, 1.0f);
    const float power = probes.Pow(along, amount * 10.0f);
    const float scale = AvLerp(1.0f, power, amount);
    VmVec3 transformed;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        transformed.v[axis] = point.vector.v[axis] * scale;
    }

    return transformed;
}

AvExpected AvExpectedOf(const AvCase& test, FunctionProbes& probes, usize row) noexcept {
    AvExpected out;
    VmVec3 transformed;
    if (test.mode == AvFromPoint) {
        // From Point는 회전하지 않는다(최종 맵 switch가 From Point 쓰기 맵을 고른다).
        transformed = AvFromPointOf(test, probes, out);
    } else {
        if (test.mode == AvLinear) {
            for (usize axis = 0; axis < VmVector3; ++axis) {
                transformed.v[axis] = test.velocity.v[axis] * test.speedScale;
            }
        } else {
            transformed = AvInConeOf(test, probes, out, row);
        }

        transformed = AvRotate(test, transformed, probes);
    }

    // Particles.Velocity = T + Particles.Velocity(앞 모듈이 쓰지 않으면 0).
    for (usize axis = 0; axis < VmVector3; ++axis) {
        out.velocity.v[axis] = transformed.v[axis] + test.prior.v[axis];
    }

    return out;
}

// 기본값과 bit가 다르면 name(타입 type)에 value를 쓴다.
void AvWrite(BenchChain& chain, StringView name, StringView type, const float* value,
             const float* base, usize count) noexcept {
    if (AvSameBits(value, base, count)) {
        return;
    }

    Array<uint8> bytes = pct::FloatBytes({value[0]});
    for (usize index = 1; index < count; ++index) {
        const Array<uint8> next = pct::FloatBytes({value[index]});
        pct::Need(bytes.TryAppend(next.View()).IsOk(), "add velocity bytes failed");
    }

    chain.Write(name, type, bytes);
}

void AvWriteInt(BenchChain& chain, StringView name, StringView type, int32 value,
                int32 base) noexcept {
    if (value != base) {
        chain.Write(name, type, pct::IntBytes({value}));
    }
}

void AvWriteBool(BenchChain& chain, StringView name, bool value, bool base) noexcept {
    AvWriteInt(chain, name, "bool", value ? VmTrue : 0, base ? VmTrue : 0);
}

// 앞 모듈 쓰기와 모듈 입력 override(별칭 이름 AddVelocity.<입력>)다.
void AvInputs(BenchChain& chain, const AvCase& test) noexcept {
    const AvCase base;
    if (test.writePosition) {
        chain.Write("Particles.Position", "position",
                    pct::FloatBytes({test.position.v[0], test.position.v[1], test.position.v[2]}));
    }

    if (test.writePrior) {
        chain.Write(AvVelocityName, "vec3",
                    pct::FloatBytes({test.prior.v[0], test.prior.v[1], test.prior.v[2]}));
    }

    AvWrite(chain, "AddVelocity.Velocity", "vec3", test.velocity.v, base.velocity.v, VmVector3);
    AvWrite(chain, "AddVelocity.Velocity Speed Scale", "float", &test.speedScale, &base.speedScale,
            1);
    AvWrite(chain, "AddVelocity.Velocity Speed", "float", &test.speed, &base.speed, 1);
    AvWriteBool(chain, "AddVelocity.Use Falloff Distance", test.useFalloff, base.useFalloff);
    AvWrite(chain, "AddVelocity.Constrain To Radius", "float", &test.constrain, &base.constrain, 1);
    AvWriteBool(chain, "AddVelocity.Invert Velocity Falloff", test.invert, base.invert);
    AvWrite(chain, "AddVelocity.Radius Falloff Near / Far", "vec2", test.nearFar, base.nearFar,
            AvNearFarComponents);
    AvWrite(chain, "AddVelocity.Radius Falloff Exponent", "float", &test.exponent, &base.exponent,
            1);
    AvWrite(chain, "AddVelocity.Origin Offset", "vec3", test.originOffset.v, base.originOffset.v,
            VmVector3);
    AvWriteInt(chain, "AddVelocity.Origin Offset Coordinate Space", PlumeCoordinateSpaceTypeName,
               test.originSpace, base.originSpace);
    if (test.overrideOrigin) {
        chain.Write("AddVelocity.Velocity Origin", "position",
                    pct::FloatBytes({test.origin.v[0], test.origin.v[1], test.origin.v[2]}));
    }

    if (test.overrideDefaultPosition) {
        chain.Write("AddVelocity.Default Position", "position",
                    pct::FloatBytes({test.defaultPosition.v[0], test.defaultPosition.v[1],
                                     test.defaultPosition.v[2]}));
    }

    AvWrite(chain, "AddVelocity.Cone Axis", "vec3", test.coneAxis.v, base.coneAxis.v, VmVector3);
    AvWrite(chain, "AddVelocity.Cone Angle", "float", &test.coneAngle, &base.coneAngle, 1);
    AvWrite(chain, "AddVelocity.Inner Cone Angle", "float", &test.innerCone, &base.innerCone, 1);
    AvWriteBool(chain, "AddVelocity.UseVelDistribution", test.useVelDistribution,
                base.useVelDistribution);
    AvWrite(chain, "AddVelocity.Distribution Along Cone Axis", "float", &test.distribution,
            &base.distribution, 1);
    AvWriteBool(chain, "AddVelocity.UseConeFalloff", test.useConeFalloff, base.useConeFalloff);
    AvWrite(chain, "AddVelocity.Speed Falloff From Cone Axis", "float", &test.speedFalloff,
            &base.speedFalloff, 1);
    AvWriteInt(chain, "AddVelocity.Random Seed", "int", test.seed, base.seed);
    AvWriteInt(chain, "AddVelocity.Rotation Coordinate Space", PlumeCoordinateSpaceTypeName,
               test.rotationSpace, base.rotationSpace);
    AvWrite(chain, "AddVelocity.Yaw / Pitch / Roll", "vec3", test.yawPitchRoll.v,
            base.yawPitchRoll.v, VmVector3);
    AvWrite(chain, "AddVelocity.Rotation Axis", "vec3", test.rotationAxis.v, base.rotationAxis.v,
            VmVector3);
    AvWrite(chain, "AddVelocity.Rotation Angle", "float", &test.rotationAngle, &base.rotationAngle,
            1);
    AvWrite(chain, "AddVelocity.Rotation Quaternion", "quat", test.quaternion, base.quaternion,
            AvQuaternionComponents);
    AvWriteBool(chain, "AddVelocity.Invert Rotation Quaternion", test.invertQuaternion,
                base.invertQuaternion);
    AvWrite(chain, "AddVelocity.Additional Yaw / Pitch / Roll", "vec3",
            test.additionalYawPitchRoll.v, base.additionalYawPitchRoll.v, VmVector3);
}

// 앞 쓰기 → Add Velocity 호출(static은 호출 핀) → 출력 두 값 옮기기다.
void AvBuild(BenchFunctionEmitter& function, const AvCase& test) noexcept {
    AvInputs(function.spawn, test);
    const Guid call = function.Call(AvCallName, PlumeEngineScriptAddVelocityId,
                                    {{"Source", "parameterMap"},
                                     {"Velocity Mode", PlumeVelocityModeTypeName, true},
                                     {"Rotation Mode", PlumeRotationModeTypeName, true},
                                     {"Additional Quaternion Rotation", "bool", true},
                                     {"Cone Angle Mode", PlumeAngleInputTypeName, true},
                                     {"Fixed Random Seed", "bool", true},
                                     {"Override Seed", "bool", true},
                                     {"Randomness Mode", PlumeRandomnessModeTypeName, true}},
                                    {{"Dest", "parameterMap"}});
    function.SetInt(call, "Velocity Mode", test.mode);
    function.SetInt(call, "Rotation Mode", test.rotationMode);
    function.SetBool(call, "Additional Quaternion Rotation", test.additional);
    function.SetInt(call, "Cone Angle Mode", test.coneAngleMode);
    function.SetBool(call, "Fixed Random Seed", test.fixedSeed);
    function.SetBool(call, "Override Seed", test.overrideSeed);
    function.SetInt(call, "Randomness Mode", test.randomnessMode);
    function.spawn.Then(call);
    if (test.mode == AvFromPoint) {
        function.spawn.Copy("Output.AddVelocity.NormalizedFalloff", AvFalloffName, "float");
    } else if (test.mode == AvInCone) {
        function.spawn.Copy("Output.AddVelocity.ConeAxis", AvConeAxisName, "vec3");
    }
}

// 같은 점 경우(행 row): z는 bit, x·y는 S × (cos θ, sin θ)·√(1 − z²)와 오차 안(PU4f2a 단위 벡터
// 시험).
bool AvSamePointIs(BenchExecution& run, const AvCase& test, const AvExpected& expected,
                   usize row) noexcept {
    // Calculate Random Unit Vector는 Override Seed가 거짓이면 Fixed Random Seed를 전파하지 않는다
    // (실제 Fixed = Override ∧ Fixed — 06.12.15절). 그래서 Fixed 참·Override 거짓은 Fixed 거짓
    // 셋이다.
    AvCase unitCase = test;
    unitCase.fixedSeed = test.fixedSeed && test.overrideSeed;
    const RandomSeeds seeds = AvSeeds(unitCase, test.seed, row, AvUnitCounter);
    const float z = RandomExpectedZ(seeds);
    const float theta = RandomExpectedTheta3(seeds);
    const float radius = platform::PlatformMath::Sqrt(1.0f - z * z);
    const float unit[VmVector3] = {platform::PlatformMath::Cos(theta) * radius,
                                   platform::PlatformMath::Sin(theta) * radius, z};
    const float magnitude = expected.speed < 0.0f ? -expected.speed : expected.speed;
    const float allowed = AvUnitTolerance * (magnitude > 1.0f ? magnitude : 1.0f);
    const float lastProduct = expected.speed * z;
    const float last = lastProduct + test.prior.v[2];
    if (pct::FloatBits(run.particleSpawn.OutFloat(AvVelocityName, 2, row)) !=
        pct::FloatBits(last)) {
        return false;
    }

    for (uint32 axis = 0; axis < 2; ++axis) {
        const float wanted = expected.speed * unit[axis] + test.prior.v[axis];
        const float difference = run.particleSpawn.OutFloat(AvVelocityName, axis, row) - wanted;
        if ((difference < 0.0f ? -difference : difference) > allowed) {
            return false;
        }
    }

    return true;
}

// 행 row의 name 성분 count개가 values와 bit로 같은가.
bool AvRowIs(BenchExecution& run, StringView name, usize row, const float* values,
             usize count) noexcept {
    for (usize component = 0; component < count; ++component) {
        if (pct::FloatBits(run.particleSpawn.OutFloat(name, static_cast<uint32>(component), row)) !=
            pct::FloatBits(values[component])) {
            return false;
        }
    }

    return true;
}

// 행마다 기대값을 계산해 비교한다(Fixed 거짓 결정성은 행마다 seed가 다르다).
void AvCheck(const AvCase& test) noexcept {
    AvExpected expected[BenchRows];
    BenchProbeSetup setup;
    setup.determinism = test.determinism;
    setup.localSpace = test.localSpace;
    setup.values = AvValues;
    BenchWithProbes(
        setup, [&](BenchFunctionEmitter& function) { AvBuild(function, test); },
        [&](FunctionProbes& probes) {
            for (usize row = 0; row < BenchRows; ++row) {
                expected[row] = AvExpectedOf(test, probes, row);
            }
        },
        [&](BenchExecution& run) {
            for (usize row = 0; row < BenchRows; ++row) {
                const AvExpected& wanted = expected[row];
                if (wanted.samePoint) {
                    CHECK(AvSamePointIs(run, test, wanted, row));
                } else {
                    CHECK(AvRowIs(run, AvVelocityName, row, wanted.velocity.v, VmVector3));
                }

                if (test.mode == AvFromPoint) {
                    CHECK(AvRowIs(run, AvFalloffName, row, &wanted.falloff, 1));
                } else if (test.mode == AvInCone) {
                    CHECK(AvRowIs(run, AvConeAxisName, row, wanted.coneAxis.v, VmVector3));
                }
            }
        });
}

// 회전 입력이 모두 기본값과 다른 Linear 경우다(모드마다 쓰는 입력이 다르다).
AvCase AvRotationCase(int32 rotationMode, bool localSpace, int32 space) noexcept {
    AvCase test;
    test.velocity = VmVec3{{12.0f, -7.5f, 31.0f}};
    test.rotationMode = rotationMode;
    test.localSpace = localSpace;
    test.rotationSpace = space;
    test.yawPitchRoll = VmVec3{{30.0f, -45.0f, 60.0f}};
    test.rotationAxis = VmVec3{{0.3f, -0.4f, 0.8f}};
    test.rotationAngle = 75.0f;
    test.quaternion[0] = 0.2f;
    test.quaternion[1] = -0.3f;
    test.quaternion[2] = 0.4f;
    test.quaternion[3] = 0.8f;
    test.additionalYawPitchRoll = VmVec3{{10.0f, 20.0f, -35.0f}};
    return test;
}

// From Point 기본 시험 위치: 앞 모듈이 쓴 Particles.Position과 월드 이미터 원점(소유자 위치).
AvCase AvPointCase() noexcept {
    AvCase test;
    test.mode = AvFromPoint;
    test.writePosition = true;
    test.position = VmVec3{{130.0f, -160.0f, 300.0f}};
    return test;
}

// In Cone 결정성 경우다(Fixed·Override 참, 이미터 결정성).
AvCase AvConeCase() noexcept {
    AvCase test;
    test.mode = AvInCone;
    test.fixedSeed = true;
    test.overrideSeed = true;
    test.determinism = true;
    test.seed = 7;
    test.coneAxis = VmVec3{{0.0f, 3.0f, 4.0f}};
    return test;
}

// 텍스트 원문이 source인가.
bool AvTextIs(const Text& text, StringView source) noexcept {
    TextPersistentView view;
    return text.TryGetPersistentForm(view) && view.source == source;
}

// 표의 id 줄 번호다(ModuleBench는 표 차례로 가져온다).
usize AvIndex(AssetId id) noexcept {
    usize index = 0;
    while (index < sizeof(PlumeEngineScripts) / sizeof(PlumeEngineScripts[0]) &&
           !(PlumeEngineScripts[index].id == id)) {
        ++index;
    }

    pct::Need(index < sizeof(PlumeEngineScripts) / sizeof(PlumeEngineScripts[0]),
              "engine script id missing");
    return index;
}

// 모듈 의존 하나가 SolveForcesAndVelocity PostDependency(constraint, 모든 사용 단계, 버전 제약
// 없음)이고 설명 원문이 description인가.
bool AvSolveDependencyIs(ModuleBench& bench, const PlumeModuleDependency& dependency,
                         PlumeModuleDependencyConstraint constraint,
                         StringView description) noexcept {
    const bool text = description.IsEmpty() ? dependency.description.IsEmpty()
                                            : AvTextIs(dependency.description, description);
    return dependency.id == bench.env.Intern("SolveForcesAndVelocity") &&
           dependency.type == PlumeModuleDependencyType::PostDependency &&
           dependency.scriptConstraint == constraint && dependency.requiredVersion.IsEmpty() &&
           dependency.evaluateUsageMask == PlumeModuleDependencyAllUsages && text;
}

} // namespace

// Linear: 기본값(월드·로컬 이미터 — Default 회전이 Local 공간을 시뮬레이션 공간으로), Velocity
// Speed Scale과 Velocity.
TEST(PlumeCook_AddVelocityLinear) {
    for (const bool localSpace : {false, true}) {
        AvCase test;
        test.localSpace = localSpace;
        AvCheck(test);
    }

    AvCase scaled;
    scaled.velocity = VmVec3{{3.0f, -4.5f, 12.0f}};
    scaled.speedScale = 2.5f;
    AvCheck(scaled);
}

// Linear 회전 모드 여섯: Default·Yaw / Pitch / Roll은 공간 둘 × 로컬·월드 이미터, Axis Angle은
// World 공간 × 이미터 둘, Quaternion은 뒤집기·추가 회전, Matrix(Rotation Matrix binding =
// Engine.Owner. SystemLocalToWorld uniform), None.
TEST(PlumeCook_AddVelocityLinearRotation) {
    for (const bool localSpace : {false, true}) {
        for (const int32 space : {RotLocal, RotWorld}) {
            AvCheck(AvRotationCase(RotModeDefault, localSpace, space));
            AvCheck(AvRotationCase(RotModeYawPitchRoll, localSpace, space));
        }

        AvCheck(AvRotationCase(RotModeAxisAngle, localSpace, RotWorld));
        AvCheck(AvRotationCase(RotModeMatrix, localSpace, RotLocal));
        AvCheck(AvRotationCase(RotModeNone, localSpace, RotLocal));
    }

    for (const bool extra : {false, true}) {
        AvCase quaternion = AvRotationCase(RotModeQuaternion, false, RotLocal);
        quaternion.invertQuaternion = extra;
        quaternion.additional = extra;
        AvCheck(quaternion);
    }
}

// From Point: Use Falloff Distance 거짓(속력 그대로)·참 × 범위 안·밖, Constrain To Radius 0(분모
// 1e−4 — 범위 밖), Invert Velocity Falloff 거짓(Normalized Distance만 쓰여 같은 값), Radius Falloff
// Exponent 0(→ 1e−5), Near / Far.
TEST(PlumeCook_AddVelocityFromPoint) {
    AvCheck(AvPointCase());

    for (const float constrain : {100.0f, 30.0f, 0.0f}) {
        AvCase falloff = AvPointCase();
        falloff.useFalloff = true;
        falloff.constrain = constrain;
        falloff.nearFar[0] = 0.75f;
        falloff.nearFar[1] = 0.25f;
        falloff.exponent = 2.0f;
        AvCheck(falloff);
    }

    AvCase invert = AvPointCase();
    invert.useFalloff = true;
    invert.constrain = 100.0f;
    invert.invert = false;
    AvCheck(invert);

    AvCase exponent = invert;
    exponent.exponent = 0.0f;
    AvCheck(exponent);
}

// Origin Offset 공간 셋(월드 이미터)과 로컬 이미터의 Local 공간.
TEST(PlumeCook_AddVelocityFromPointSpaces) {
    for (const int32 space : {RotSimulation, RotWorld, RotLocal}) {
        AvCase test = AvPointCase();
        test.originOffset = VmVec3{{5.0f, -2.0f, 7.5f}};
        test.originSpace = space;
        AvCheck(test);
    }

    AvCase local = AvPointCase();
    local.localSpace = true;
    local.originOffset = VmVec3{{5.0f, -2.0f, 7.5f}};
    AvCheck(local);
}

// binding: Default Position(앞 모듈이 쓴 Particles.Position, 아무도 쓰지 않음 → 0, override),
// Velocity Origin(로컬 이미터 0, 월드 이미터 소유자 위치, override).
TEST(PlumeCook_AddVelocityFromPointBindings) {
    AvCase unwritten = AvPointCase();
    unwritten.writePosition = false;
    AvCheck(unwritten);

    AvCase defaultPosition = AvPointCase();
    defaultPosition.overrideDefaultPosition = true;
    defaultPosition.defaultPosition = VmVec3{{90.0f, -180.0f, 320.0f}};
    AvCheck(defaultPosition);

    AvCase local = AvPointCase();
    local.localSpace = true;
    AvCheck(local);

    AvCase origin = AvPointCase();
    origin.overrideOrigin = true;
    origin.origin = VmVec3{{140.0f, -170.0f, 290.0f}};
    AvCheck(origin);
}

// 두 위치가 같으면 방향은 무작위 단위 벡터(Distance Based Falloff fallback — 결정성 seed)다.
TEST(PlumeCook_AddVelocityFromPointSamePoint) {
    AvCase test;
    test.mode = AvFromPoint;
    test.localSpace = true;
    test.fixedSeed = true;
    test.overrideSeed = true;
    test.determinism = true;
    test.seed = 7;
    AvCheck(test);
}

// 같은 점의 seed 셋 세 가지(이미터 결정성): Fixed 참·Override 거짓(단위 벡터는 Override가 거짓이면
// Fixed를 받지 않아 s1 = UniqueID, s3 = G), Fixed 거짓·Override 참(s1 = UniqueID, s3 = Seed), 둘 다
// 거짓(s3 = G). Fixed·Override 전파가 서로 바뀌면 첫째·둘째가 틀린다(s3가 G ↔ Seed).
TEST(PlumeCook_AddVelocityFromPointSeedModes) {
    struct Mode {
        bool fixed;
        bool overrideSeed;
    };

    for (const Mode mode : {Mode{true, false}, Mode{false, true}, Mode{false, false}}) {
        AvCase test;
        test.mode = AvFromPoint;
        test.localSpace = true;
        test.fixedSeed = mode.fixed;
        test.overrideSeed = mode.overrideSeed;
        test.determinism = true;
        test.seed = 7;
        AvCheck(test);
    }
}

// 기본이 아닌 Rotation Mode여도 From Point는 회전하지 않는다(최종 맵 switch).
TEST(PlumeCook_AddVelocityFromPointIgnoresRotation) {
    for (const int32 mode : {RotModeQuaternion, RotModeMatrix}) {
        AvCase test = AvPointCase();
        test.rotationMode = mode;
        test.quaternion[0] = 0.2f;
        test.quaternion[1] = -0.3f;
        test.quaternion[2] = 0.4f;
        test.quaternion[3] = 0.8f;
        AvCheck(test);
    }
}

// In Cone(결정성): 기본, UseVelDistribution, UseConeFalloff, Inner Cone Angle, 회전 모드(원뿔
// 뒤 회전).
TEST(PlumeCook_AddVelocityInCone) {
    AvCheck(AvConeCase());

    AvCase distribution = AvConeCase();
    distribution.useVelDistribution = true;
    distribution.distribution = 0.25f;
    AvCheck(distribution);

    AvCase falloff = AvConeCase();
    falloff.useConeFalloff = true;
    falloff.speedFalloff = 0.4f;
    AvCheck(falloff);

    AvCase inner = AvConeCase();
    inner.innerCone = 20.0f;
    AvCheck(inner);

    AvCase rotated = AvConeCase();
    rotated.rotationMode = RotModeAxisAngle;
    rotated.rotationAxis = VmVec3{{0.3f, -0.4f, 0.8f}};
    rotated.rotationAngle = 75.0f;
    AvCheck(rotated);
}

// Cone Angle Mode 셋(같은 뜻의 각), 0 축(fallback (1, 0, 0)), Distribution Along Cone Axis·Speed
// Falloff From Cone Axis가 [0, 1] 밖(Saturate).
TEST(PlumeCook_AddVelocityInConeInputs) {
    constexpr float angles[ConeAngleUnits] = {45.0f, 0.125f, 0.785398f};
    for (int32 unit = 0; unit < ConeAngleUnits; ++unit) {
        AvCase test = AvConeCase();
        test.coneAngleMode = unit;
        test.coneAngle = angles[unit];
        AvCheck(test);
    }

    AvCase axis = AvConeCase();
    axis.coneAxis = VmVec3{};
    AvCheck(axis);

    for (const float outside : {-0.5f, 1.5f}) {
        AvCase test = AvConeCase();
        test.useVelDistribution = true;
        test.useConeFalloff = true;
        test.distribution = outside;
        test.speedFalloff = outside;
        AvCheck(test);
    }
}

// 결정성 무작위 두 가지: Randomness Mode Simulation Defaults + 이미터 결정성, Randomness Mode
// Deterministic + 이미터 비결정(값이 같다 — Fixed·Override면 s1 = Seed).
TEST(PlumeCook_AddVelocityInConeRandomness) {
    AvCase emitter = AvConeCase();
    AvCheck(emitter);

    AvCase deterministic = AvConeCase();
    deterministic.determinism = false;
    deterministic.randomnessMode = AvDeterministic;
    AvCheck(deterministic);
}

// seed 셋 세 가지(이미터 결정성, UseVelDistribution — 무작위 호출 넷이 모두 seed 셋을 쓴다):
// Fixed 참·Override 거짓(s1 = G), Fixed 거짓·Override 참(s1 = UniqueID, s2 = CallID, s3 = Seed —
// Calculate Random Range Float는 제 Seed −1), 둘 다 거짓(s3 = G).
TEST(PlumeCook_AddVelocityInConeSeedModes) {
    struct Mode {
        bool fixed;
        bool overrideSeed;
    };

    for (const Mode mode : {Mode{true, false}, Mode{false, true}, Mode{false, false}}) {
        AvCase test = AvConeCase();
        test.useVelDistribution = true;
        test.distribution = 0.25f;
        test.fixedSeed = mode.fixed;
        test.overrideSeed = mode.overrideSeed;
        AvCheck(test);
    }
}

// 앞 모듈이 쓴 Particles.Velocity에 더한다(Linear·From Point·In Cone).
TEST(PlumeCook_AddVelocityAccumulates) {
    for (const int32 mode : {AvLinear, AvFromPoint, AvInCone}) {
        AvCase test = mode == AvInCone ? AvConeCase() : AvPointCase();
        test.mode = mode;
        test.writePrior = true;
        test.prior = VmVec3{{-3.0f, 8.0f, 0.5f}};
        AvCheck(test);
    }
}

// 자산: Add Velocity 라이브러리 메타데이터·모듈 의존(AllScripts)·variables 일곱 줄, Gravity Force
// 모듈 의존(SameScript — PUD106).
TEST(PlumeCook_AddVelocityAsset) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    const PlumeScriptVersion& add = bench.Version(AvIndex(PlumeEngineScriptAddVelocityId));
    CHECK(add.version.major == 1);
    CHECK(add.version.minor == 2);
    CHECK(add.libraryVisibility == PlumeLibraryVisibility::Library);
    CHECK(AvTextIs(add.category, "Velocity"));
    CHECK(AvTextIs(add.keywords, "Point Cone Linear"));
    CHECK(add.moduleUsageMask == 472);
    CHECK(add.numericOutputTypeSelection == PlumeNumericOutputTypeSelection::Largest);
    CHECK(add.providedDependencies.IsEmpty());
    REQUIRE(add.moduleDependencies.Size() == 1);
    CHECK(AvSolveDependencyIs(bench, add.moduleDependencies[0],
                              PlumeModuleDependencyConstraint::AllScripts, StringView()));

    struct Variable {
        StringView name;
        StringView type;
        PlumeDefaultMode mode;
        StringView binding;
    };

    const Variable variables[] = {
        {"Module.Constrain To Radius", "float", PlumeDefaultMode::FailIfPreviouslyNotSet, ""},
        {"Module.Velocity Origin", "position", PlumeDefaultMode::Binding,
         "Engine.Emitter.SimulationPosition"},
        {"Module.Default Position", "position", PlumeDefaultMode::Binding, "Particles.Position"},
        {"Module.Yaw / Pitch / Roll", "vec3", PlumeDefaultMode::FailIfPreviouslyNotSet, ""},
        {"Module.Rotation Quaternion", "quat", PlumeDefaultMode::FailIfPreviouslyNotSet, ""},
        {"Module.Additional Yaw / Pitch / Roll", "vec3", PlumeDefaultMode::FailIfPreviouslyNotSet,
         ""},
        {"Module.Rotation Matrix", "matrix", PlumeDefaultMode::Binding,
         "Engine.Owner.SystemLocalToWorld"},
    };
    REQUIRE(add.variables.Size() == sizeof(variables) / sizeof(variables[0]));
    for (usize index = 0; index < add.variables.Size(); ++index) {
        const PlumeScriptVariable& variable = add.variables[index];
        const Variable& wanted = variables[index];
        CHECK(variable.name == bench.env.Intern(wanted.name));
        CHECK(variable.type == bench.env.Intern(wanted.type));
        CHECK(variable.defaultMode == wanted.mode);
        CHECK(wanted.binding.IsEmpty()
                  ? variable.defaultBinding == Name()
                  : variable.defaultBinding == bench.env.Intern(wanted.binding));
    }

    const PlumeScriptVersion& gravity = bench.Version(AvIndex(PlumeEngineScriptGravityForceId));
    REQUIRE(gravity.moduleDependencies.Size() == 1);
    CHECK(AvSolveDependencyIs(
        bench, gravity.moduleDependencies[0], PlumeModuleDependencyConstraint::SameScript,
        "In particle update, add a Solve Forces and Velocity module after this one. In particle "
        "spawn, add an Apply Initial Forces module at the end of the stack."));
}

} // namespace rocks::plume_cook_test
