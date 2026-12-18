#include "PlumeShapeLocationExpected.h"

#include <Base/InitializerList.h>
#include <Plume/PlumeLibraryEnums.h>
#include <Plume/PlumeScriptRole.h>
#include <TestSupport/Test.h>

// PU4f2f2a Shape Location Sphere 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.19-ShapeLocationModule.ko.md "PU4f2f2 나눔과 host 모델" f2a): 엔진 모듈을 입자 생성 사슬에
// 부르고(앞 모듈이 Particles.Position을 쓴다) Particles.Position과 모듈 출력 다섯
// (Particles.ShapeLocation.ShapeVector·ShapePosition·ShapeNormal·ShapeTangent·ShapeBitangent)을
// 행마다 bit로 비교한다. 분포 셋(Random·Direct·Uniform) × 입력 경우, 변환은 None 고정이다.
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

constexpr StringView SlPositionName = "Particles.Position";
constexpr StringView SlVectorName = "Particles.ShapeLocation.ShapeVector";
constexpr StringView SlShapePositionName = "Particles.ShapeLocation.ShapePosition";
constexpr StringView SlNormalName = "Particles.ShapeLocation.ShapeNormal";
constexpr StringView SlTangentName = "Particles.ShapeLocation.ShapeTangent";
constexpr StringView SlBitangentName = "Particles.ShapeLocation.ShapeBitangent";
constexpr usize SlHemisphereComponents = 2;
// 반지름 허용 범위다(무작위 점은 반지름 안 — 분포 성질).
constexpr float SlRadiusSlack = 1.0001f;

// 엔진 값이다: Uniform Count binding(Engine.ExecutionCount)과 Override 거짓 seed G.
uint32 SlValues(PlumeUniformSourceKind kind, StringView name, uint32 component) noexcept {
    if (kind == PlumeUniformSourceKind::Engine && component == 0) {
        if (name == "Engine.ExecutionCount") {
            return static_cast<uint32>(SlExecutionCount);
        }

        if (name == "Emitter.RandomSeed") {
            return static_cast<uint32>(SlEmitterSeed);
        }
    }

    return BenchValues(kind, name, component);
}

bool SlSameBits(const float* left, const float* right, usize count) noexcept {
    for (usize index = 0; index < count; ++index) {
        if (pct::FloatBits(left[index]) != pct::FloatBits(right[index])) {
            return false;
        }
    }

    return true;
}

// 기본값과 bit가 다르면 name(타입 type)에 value를 쓴다.
void SlWrite(BenchChain& chain, StringView name, StringView type, const float* value,
             const float* base, usize count) noexcept {
    if (SlSameBits(value, base, count)) {
        return;
    }

    Array<uint8> bytes = pct::FloatBytes({value[0]});
    for (usize index = 1; index < count; ++index) {
        const Array<uint8> next = pct::FloatBytes({value[index]});
        pct::Need(bytes.TryAppend(next.View()).IsOk(), "shape location bytes failed");
    }

    chain.Write(name, type, bytes);
}

void SlWriteInt(BenchChain& chain, StringView name, int32 value, int32 base) noexcept {
    if (value != base) {
        chain.Write(name, "int", pct::IntBytes({value}));
    }
}

// 앞 모듈 쓰기(Particles.Position)와 모듈 입력 override(별칭 이름 ShapeLocation.<입력>)다.
void SlSphereInputs(BenchChain& chain, const SlSphereCase& test) noexcept {
    const SlSphereCase base;
    chain.Write(SlPositionName, "position",
                pct::FloatBytes({test.origin.v[0], test.origin.v[1], test.origin.v[2]}));
    SlWriteInt(chain, "ShapeLocation.Random Seed", test.randomSeed, base.randomSeed);
    SlWrite(chain, "ShapeLocation.Sphere Radius", "float", &test.sphereRadius, &base.sphereRadius,
            1);
    if (test.overrideCount) {
        chain.Write("ShapeLocation.Uniform Count", "int", pct::IntBytes({test.uniformCount}));
    }

    SlWrite(chain, "ShapeLocation.Uniform Distribution", "float", &test.uniformDistribution,
            &base.uniformDistribution, 1);
    SlWrite(chain, "ShapeLocation.Uniform Endpoint Offset", "float", &test.endpointOffset,
            &base.endpointOffset, 1);
    SlWrite(chain, "ShapeLocation.Uniform Spiral Amount", "float", &test.spiralAmount,
            &base.spiralAmount, 1);
    if (test.overrideIndex) {
        chain.Write("ShapeLocation.Uniform Particle Index", "int",
                    pct::IntBytes({test.particleIndex}));
    }

    SlWrite(chain, "ShapeLocation.U Position", "float", &test.uPosition, &base.uPosition, 1);
    SlWrite(chain, "ShapeLocation.V Position", "float", &test.vPosition, &base.vPosition, 1);
    SlWrite(chain, "ShapeLocation.Sphere Radius Position", "float", &test.radiusPosition,
            &base.radiusPosition, 1);
    SlWrite(chain, "ShapeLocation.Hemisphere Distribution", "vec2", test.hemisphere,
            base.hemisphere, SlHemisphereComponents);
    SlWrite(chain, "ShapeLocation.Sphere Surface Distribution", "float", &test.surfaceDistribution,
            &base.surfaceDistribution, 1);
}

// 앞 쓰기 → Shape Location 호출(static은 호출 핀)이다.
void SlSphereBuild(BenchFunctionEmitter& function, const SlSphereCase& test) noexcept {
    SlSphereInputs(function.spawn, test);
    const Guid call = SlModuleCall(function);
    SlFixedTransform(function, call);
    function.SetInt(call, "Shape Primitive", SlShapeSphere);
    function.SetInt(call, "Sphere Distribution", test.distribution);
    function.SetInt(call, "Hemisphere Angle Type", test.hemisphereAngleType);
    function.SetBool(call, "Surface Only", false);
    function.SetBool(call, "Fixed Random Seed", false);
    function.SetBool(call, "Override Seed", test.overrideSeed);
    function.SetInt(call, "Randomness Mode", 0);
    function.spawn.Then(call);
}

// 행 row의 name 성분 셋이 value와 bit로 같은가.
bool SlRowIs(BenchExecution& run, StringView name, usize row, const VmVec3& value) noexcept {
    for (uint32 component = 0; component < VmVector3; ++component) {
        if (pct::FloatBits(run.particleSpawn.OutFloat(name, component, row)) !=
            pct::FloatBits(value.v[component])) {
            return false;
        }
    }

    return true;
}

VmVec3 SlRow(BenchExecution& run, StringView name, usize row) noexcept {
    VmVec3 out;
    for (uint32 component = 0; component < VmVector3; ++component) {
        out.v[component] = run.particleSpawn.OutFloat(name, component, row);
    }

    return out;
}

float SlLength(const VmVec3& value) noexcept {
    return platform::PlatformMath::Sqrt(VmDot(value.v, value.v, VmVector3));
}

bool SlIsZero(const VmVec3& value) noexcept {
    return value.v[0] == 0.0f && value.v[1] == 0.0f && value.v[2] == 0.0f;
}

bool SlSameVector(const VmVec3& left, const VmVec3& right) noexcept {
    return SlSameBits(left.v, right.v, VmVector3);
}

// 분포 성질이다(기대값 식과 따로 — golden이 틀린 식을 같이 굳히지 않게): 점은 반지름 안, Uniform·
// Direct·표면 분포 1인 Random은 표면, 법선은 단위 길이다. |V|² ≤ ε면 VM Rsq 보호로 법선·접선이
// 0이다(UE VectorVM rsq와 같다).
void SlSphereProperties(const SlSphereCase& test, const VmVec3& vector, const VmVec3& normal,
                        const VmVec3& tangent) noexcept {
    float radius = VmMax(ShapeAbs(test.sphereRadius), SlRadiusFloor);
    if (test.distribution == SlSphereDirect) {
        radius *= ShapeAbs(test.radiusPosition);
    }

    const float length = SlLength(vector);
    CHECK(length <= radius * SlRadiusSlack);
    if (test.distribution != SlSphereRandom || test.surfaceDistribution >= 1.0f) {
        CHECK(length >= radius / SlRadiusSlack);
    }

    if (!(VmGuardEpsilon < VmDot(vector.v, vector.v, VmVector3))) {
        CHECK(SlIsZero(normal));
        CHECK(SlIsZero(tangent));
        return;
    }

    const float unit = SlLength(normal);
    CHECK(unit <= SlRadiusSlack);
    CHECK(unit >= 1.0f / SlRadiusSlack);
}

// 행마다 기대값을 계산해 비교한다(입자 seed와 Engine.ExecIndex는 행마다 다르다). vectors가 있으면
// 행마다 실행 모양 벡터를 담는다(경우 사이 비교).
void SlSphereCheck(const SlSphereCase& test, VmVec3* vectors = nullptr) noexcept {
    SlExpected expected[BenchRows];
    BenchProbeSetup setup;
    setup.determinism = true;
    setup.values = SlValues;
    BenchWithProbes(
        setup, [&](BenchFunctionEmitter& function) { SlSphereBuild(function, test); },
        [&](FunctionProbes& probes) {
            for (usize row = 0; row < BenchRows; ++row) {
                expected[row] = SlSphereOf(test, row, probes);
            }
        },
        [&](BenchExecution& run) {
            for (usize row = 0; row < BenchRows; ++row) {
                const SlExpected& wanted = expected[row];
                CHECK(SlRowIs(run, SlVectorName, row, wanted.vector));
                CHECK(SlRowIs(run, SlShapePositionName, row, wanted.position));
                CHECK(SlRowIs(run, SlPositionName, row, wanted.position));
                CHECK(SlRowIs(run, SlNormalName, row, wanted.normal));
                CHECK(SlRowIs(run, SlTangentName, row, wanted.tangent));
                CHECK(SlRowIs(run, SlBitangentName, row, wanted.bitangent));
                const VmVec3 vector = SlRow(run, SlVectorName, row);
                SlSphereProperties(test, vector, SlRow(run, SlNormalName, row),
                                   SlRow(run, SlTangentName, row));
                if (vectors != nullptr) {
                    vectors[row] = vector;
                }
            }
        });
}

// 행 셋의 벡터가 서로 다른가.
bool SlRowsDistinct(const VmVec3* vectors) noexcept {
    for (usize row = 0; row < BenchRows; ++row) {
        for (usize other = row + 1; other < BenchRows; ++other) {
            if (SlSameVector(vectors[row], vectors[other])) {
                return false;
            }
        }
    }

    return true;
}

// 두 경우의 행 벡터가 모두 bit로 같은가.
bool SlRunsSame(const VmVec3* left, const VmVec3* right) noexcept {
    for (usize row = 0; row < BenchRows; ++row) {
        if (!SlSameVector(left[row], right[row])) {
            return false;
        }
    }

    return true;
}

// 두 경우의 행 벡터가 모든 행에서 다른가.
bool SlRunsDiffer(const VmVec3* left, const VmVec3* right) noexcept {
    for (usize row = 0; row < BenchRows; ++row) {
        if (SlSameVector(left[row], right[row])) {
            return false;
        }
    }

    return true;
}

} // namespace

// Uniform 기본값: Uniform Count = Engine.ExecutionCount binding(행 수 셋), Particle Index =
// Engine.ExecIndex(행마다 다른 황금비 나선 점 — 북극·적도·남극), 반지름 100.
TEST(PlumeCook_ShapeLocationSphereUniform) {
    SlSphereCase test;
    test.distribution = SlSphereUniform;
    VmVec3 vectors[BenchRows];
    SlSphereCheck(test, vectors);
    CHECK(SlRowsDistinct(vectors));
}

// Uniform 분모 0: Count 1 − (2 × Endpoint Offset + 1) = 0이면 VmDiv 보호로 0 → 모든 행이 북극이다.
TEST(PlumeCook_ShapeLocationSphereUniformZeroDenominator) {
    SlSphereCase test;
    test.distribution = SlSphereUniform;
    test.overrideCount = true;
    test.uniformCount = 1;
    SlSphereCheck(test);
}

// Uniform 입력: 음수 반지름(절댓값), Distribution 0.7, Endpoint Offset 0.25, Spiral 2.5, Count
// override 9, Particle Index override(모든 행이 같은 점).
TEST(PlumeCook_ShapeLocationSphereUniformInputs) {
    SlSphereCase test;
    test.distribution = SlSphereUniform;
    test.sphereRadius = -50.0f;
    test.uniformDistribution = 0.7f;
    test.endpointOffset = 0.25f;
    test.spiralAmount = 2.5f;
    test.overrideCount = true;
    test.uniformCount = 9;
    SlSphereCheck(test);
    test.overrideIndex = true;
    test.particleIndex = 4;
    SlSphereCheck(test);
}

// Uniform Distribution은 [0, 1]로 자른다(1.5 → 1, −0.5 → 0 — 0이면 모든 점이 극점이고 접선 축이
// X로 바뀐다).
TEST(PlumeCook_ShapeLocationSphereUniformClamp) {
    SlSphereCase test;
    test.distribution = SlSphereUniform;
    test.uniformDistribution = 1.5f;
    SlSphereCheck(test);
    test.uniformDistribution = -0.5f;
    SlSphereCheck(test);
}

// Direct 기본값(V 0.5 — 적도)과 U·V·Radius Position 입력.
TEST(PlumeCook_ShapeLocationSphereDirect) {
    SlSphereCase test;
    test.distribution = SlSphereDirect;
    SlSphereCheck(test);
    test.uPosition = 0.3f;
    test.vPosition = 0.8f;
    test.radiusPosition = 0.6f;
    test.sphereRadius = 25.0f;
    SlSphereCheck(test);
}

// Direct V 경계: |V| ≥ 1이고 정수면 1(극점 — sqrt(0) = 0), 아니면 fmod(|V|, 1)(−1.25 → 0.25).
TEST(PlumeCook_ShapeLocationSphereDirectWrap) {
    SlSphereCase test;
    test.distribution = SlSphereDirect;
    test.vPosition = 3.0f;
    test.uPosition = 0.3f;
    SlSphereCheck(test);
    test.vPosition = -1.25f;
    SlSphereCheck(test);
    test.vPosition = 0.0f;
    SlSphereCheck(test);
}

// Direct U는 주기 1 cos·sin이라 [0, 1] 밖과 음수도 그대로 쓴다(1.75·−0.3).
TEST(PlumeCook_ShapeLocationSphereDirectU) {
    SlSphereCase test;
    test.distribution = SlSphereDirect;
    test.vPosition = 0.3f;
    test.uPosition = 1.75f;
    SlSphereCheck(test);
    test.uPosition = -0.3f;
    SlSphereCheck(test);
}

// Random 기본값(Override 거짓 — seed G, 행마다 입자 seed): Cone Sphere 교차 002, 반구 (1, 1)
// Normalized.
TEST(PlumeCook_ShapeLocationSphereRandom) {
    SlSphereCase test;
    test.distribution = SlSphereRandom;
    VmVec3 vectors[BenchRows];
    SlSphereCheck(test, vectors);
    CHECK(SlRowsDistinct(vectors));
}

// seed: Override 거짓이면 Random Seed 값은 쓰지 않고(G와 같다), Override 참이면 그 seed로 바뀐다.
TEST(PlumeCook_ShapeLocationSphereRandomSeeds) {
    SlSphereCase test;
    test.distribution = SlSphereRandom;
    VmVec3 emitter[BenchRows];
    SlSphereCheck(test, emitter);
    test.randomSeed = 77;
    VmVec3 ignored[BenchRows];
    SlSphereCheck(test, ignored);
    CHECK(SlRunsSame(emitter, ignored));
    test.overrideSeed = true;
    VmVec3 overridden[BenchRows];
    SlSphereCheck(test, overridden);
    CHECK(SlRunsDiffer(emitter, overridden));
    CHECK(SlRowsDistinct(overridden));
}

// Random 입력: Override Seed(seed 77), 반구 (0.5, 0.25), 표면 분포 0.6, 반지름 40.
TEST(PlumeCook_ShapeLocationSphereRandomInputs) {
    SlSphereCase test;
    test.distribution = SlSphereRandom;
    test.overrideSeed = true;
    test.randomSeed = 77;
    test.hemisphere[0] = 0.5f;
    test.hemisphere[1] = 0.25f;
    test.surfaceDistribution = 0.6f;
    test.sphereRadius = 40.0f;
    SlSphereCheck(test);
}

// Hemisphere Angle Type은 Cone Sphere 교차의 Angle Input이다(Degrees (180, 90)·Radians).
TEST(PlumeCook_ShapeLocationSphereRandomAngleType) {
    SlSphereCase test;
    test.distribution = SlSphereRandom;
    test.hemisphereAngleType = ConeDegrees;
    test.hemisphere[0] = 180.0f;
    test.hemisphere[1] = 90.0f;
    SlSphereCheck(test);
    test.hemisphereAngleType = ConeRadians;
    test.hemisphere[0] = 3.0f;
    test.hemisphere[1] = 1.5f;
    SlSphereCheck(test);
}

// 반지름 0은 하한 1e−5로 바뀐다(세 분포 모두 — 점은 반지름 1e−5 안이고, |V|² ≤ ε라 VM Rsq 보호로
// 법선·접선이 0이다).
TEST(PlumeCook_ShapeLocationSphereRadiusFloor) {
    for (const int32 distribution : {SlSphereRandom, SlSphereDirect, SlSphereUniform}) {
        SlSphereCase test;
        test.distribution = distribution;
        test.sphereRadius = 0.0f;
        SlSphereCheck(test);
    }
}

// 표면 분포 1이면 Random 점도 표면이다(|v| = r — 성질 단언이 길이 하한도 본다).
TEST(PlumeCook_ShapeLocationSphereRandomSurface) {
    SlSphereCase test;
    test.distribution = SlSphereRandom;
    test.surfaceDistribution = 1.0f;
    test.sphereRadius = 30.0f;
    SlSphereCheck(test);
}

} // namespace rocks::plume_cook_test
