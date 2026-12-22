#include "PlumeShapeLocationTransformExpected.h"

#include <Base/InitializerList.h>
#include <Plume/PlumeLibraryEnums.h>
#include <TestSupport/Test.h>

// PU4f2f4 Shape Location 공통 변환 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.19-ShapeLocationModule.ko.md "PU4f2f4 공통 변환"): 모양 값(f2·f3 raw 함수) 다음의 Scale·
// Offset·Rotation·Transform Order·Custom Matrix(f4a)와 Apply·Output·MaskSpawnGroup·무작위 static·
// Shape Origin 기본값(생성·갱신 — f4b)을 행마다 bit로 비교한다.
namespace rocks::plume_cook_test {

namespace {

// 경우마다 쓰는 모양이다. 무작위가 없는 Direct 넷(Sphere·Cylinder·Ring/Disc·Torus — 성분이 모두
// 0이 아닌 점), Plane(Random Range 한 호출 — Fixed 거짓), 무작위 static 시험의 Torus Random이다.
struct SlShapePick {
    int32 shape = SlShapeSphere;
    SlSphereCase sphere;
    SlBoxCase box;
    SlCylinderCase cylinder;
    SlRingCase ring;
    SlTorusCase torus;
};

SlShapePick SlPickSphere() noexcept {
    SlShapePick pick;
    pick.sphere.distribution = SlSphereDirect;
    pick.sphere.uPosition = 0.15f;
    pick.sphere.vPosition = 0.3f;
    return pick;
}

SlShapePick SlPickPlane() noexcept {
    SlShapePick pick;
    pick.shape = SlShapeBoxPlane;
    pick.box.mode = SlPlaneMode;
    return pick;
}

SlShapePick SlPickCylinder() noexcept {
    SlShapePick pick;
    pick.shape = SlShapeCylinder;
    pick.cylinder.distribution = SlCylinderDirect;
    pick.cylinder.uPosition = 0.2f;
    pick.cylinder.vPosition = 0.7f;
    return pick;
}

SlShapePick SlPickRing() noexcept {
    SlShapePick pick;
    pick.shape = SlShapeRingDisc;
    pick.ring.distribution = SlRingDirect;
    pick.ring.uPosition = 0.35f;
    pick.ring.radiusPosition = 0.8f;
    return pick;
}

SlShapePick SlPickTorus(int32 distribution) noexcept {
    SlShapePick pick;
    pick.shape = SlShapeTorus;
    pick.torus.distribution = distribution;
    pick.torus.uPosition = 0.2f;
    return pick;
}

// 모양 static과 모양 입력 쓰기다(별칭 이름 ShapeLocation.<입력> — 기본값과 다를 때만).
void SlPickInputs(BenchFunctionEmitter& function, BenchChain& chain, Guid call,
                  const SlShapePick& pick) noexcept {
    function.SetInt(call, "Shape Primitive", pick.shape);
    function.SetBool(call, "Surface Only", false);
    const float zero = 0.0f;
    if (pick.shape == SlShapeSphere) {
        const SlSphereCase base;
        function.SetInt(call, "Sphere Distribution", pick.sphere.distribution);
        SlWrite(chain, "ShapeLocation.U Position", "float", &pick.sphere.uPosition, &base.uPosition,
                1);
        SlWrite(chain, "ShapeLocation.V Position", "float", &pick.sphere.vPosition, &base.vPosition,
                1);
    } else if (pick.shape == SlShapeBoxPlane) {
        function.SetInt(call, "Box / Plane Mode", pick.box.mode);
    } else if (pick.shape == SlShapeCylinder) {
        const SlCylinderCase base;
        function.SetInt(call, "Cylinder Distribution", pick.cylinder.distribution);
        SlWrite(chain, "ShapeLocation.U Position", "float", &pick.cylinder.uPosition, &zero, 1);
        SlWrite(chain, "ShapeLocation.V Position", "float", &pick.cylinder.vPosition,
                &base.vPosition, 1);
    } else if (pick.shape == SlShapeRingDisc) {
        const SlRingCase base;
        function.SetInt(call, "Ring / Disc Mode", pick.ring.mode);
        function.SetInt(call, "Ring / Disc Distribution Mode", pick.ring.distribution);
        SlWrite(chain, "ShapeLocation.U Position", "float", &pick.ring.uPosition, &zero, 1);
        SlWrite(chain, "ShapeLocation.Radius Position", "float", &pick.ring.radiusPosition,
                &base.radiusPosition, 1);
    } else {
        function.SetInt(call, "Torus Mode", pick.torus.mode);
        function.SetInt(call, "Torus Distribution Mode", pick.torus.distribution);
        SlWrite(chain, "ShapeLocation.U Position", "float", &pick.torus.uPosition, &zero, 1);
    }
}

// 모양 값이다(f2·f3 raw 함수 — Torus Random은 변환 경우의 무작위 static을 따른다).
SlRaw SlPickRawOf(const SlShapePick& pick, const SlTransformCase& test, usize row,
                  FunctionProbes& probes) noexcept {
    switch (pick.shape) {
    case SlShapeSphere:
        return SlSphereRawOf(pick.sphere, row, probes);
    case SlShapeBoxPlane:
        return SlBoxRawOf(pick.box, row);
    case SlShapeCylinder:
        return SlCylinderRawOf(pick.cylinder, row, probes);
    case SlShapeRingDisc:
        return SlRingRawOf(pick.ring, row, probes);
    default:
        break;
    }

    SlTorusCase torus = pick.torus;
    torus.fixedSeed = test.fixedSeed;
    torus.overrideSeed = test.overrideSeed;
    torus.randomSeed = SlTransformSeed;
    return SlTorusRawOf(torus, row, probes);
}

void SlWriteVector(BenchChain& chain, StringView name, const VmVec3& value,
                   const VmVec3& base) noexcept {
    SlWrite(chain, name, "vec3", value.v, base.v, VmVector3);
}

// 변환 모듈 입력과 앞 모듈 쓰기(Particles.SpawnGroup)다.
void SlTransformInputs(BenchChain& chain, const SlTransformCase& test) noexcept {
    const SlTransformCase base;
    SlWriteVector(chain, "ShapeLocation.Non Uniform Scale", test.nonUniformScale,
                  base.nonUniformScale);
    SlWriteVector(chain, "ShapeLocation.Offset", test.offset, base.offset);
    BenchWriteIntIfChanged(chain, "ShapeLocation.Offset Coordinate Space",
                           PlumeCoordinateSpaceTypeName, test.offsetSpace, base.offsetSpace);
    BenchWriteIntIfChanged(chain, "ShapeLocation.Rotation Coordinate Space",
                           PlumeCoordinateSpaceTypeName, test.rotationSpace, base.rotationSpace);
    SlWriteVector(chain, "ShapeLocation.Yaw / Pitch / Roll", test.yawPitchRoll, base.yawPitchRoll);
    SlWriteVector(chain, "ShapeLocation.Rotation Axis", test.rotationAxis, base.rotationAxis);
    SlWrite(chain, "ShapeLocation.Rotation Angle", "float", &test.rotationAngle,
            &base.rotationAngle, 1);
    BenchWriteBoolIfChanged(chain, "ShapeLocation.Invert Rotation Quaternion",
                            test.invertQuaternion, false);
    SlWriteVector(chain, "ShapeLocation.Additional Yaw / Pitch / Roll", test.additionalYawPitchRoll,
                  base.additionalYawPitchRoll);
    BenchWriteIntIfChanged(chain, "ShapeLocation.Spawn Group Mask", "int", test.spawnGroupMask,
                           base.spawnGroupMask);
    if (test.overrideSpawnGroup) {
        chain.Write("ShapeLocation.Spawn Group", "int",
                    plume_compiler_test::IntBytes({test.spawnGroup}));
    }

    if (test.writeParticleGroup) {
        chain.Write("Particles.SpawnGroup", "int",
                    plume_compiler_test::IntBytes({test.particleGroup}));
    }

    if (test.overrideShapeOrigin) {
        chain.Write("ShapeLocation.Shape Origin", "position",
                    plume_compiler_test::FloatBytes(
                        {test.shapeOrigin.v[0], test.shapeOrigin.v[1], test.shapeOrigin.v[2]}));
    }

    BenchWriteIntIfChanged(chain, "ShapeLocation.Random Seed", "int",
                           test.overrideSeed ? SlTransformSeed : 0, 0);
}

// 앞 쓰기(생성 사슬의 Particles.Position) → 모듈 입력 → Shape Location 호출(static은 호출 핀 —
// 갱신 경우는 입력 쓰기와 호출이 갱신 사슬)이다.
void SlTransformBuild(BenchFunctionEmitter& function, const SlShapePick& pick,
                      const SlTransformCase& test) noexcept {
    SlWriteOrigin(function.spawn, test.origin);
    BenchChain& chain = test.update ? function.update : function.spawn;
    SlTransformInputs(chain, test);
    const Guid call = SlModuleCall(function);
    function.SetInt(call, "Scale Mode", test.scaleMode);
    function.SetBool(call, "UseOwnerScale", test.useOwnerScale);
    function.SetInt(call, "Offset Mode", test.offsetMode);
    function.SetInt(call, "Rotation Mode", test.rotationMode);
    function.SetBool(call, "Additional Quaternion Rotation", test.additionalQuaternion);
    function.SetInt(call, "Transform Order", test.order);
    function.SetInt(call, "Transform Method", test.method);
    function.SetInt(call, "Apply To Particle Position", test.apply);
    function.SetBool(call, "MaskSpawnGroup", test.maskSpawnGroup);
    function.SetBool(call, "Fixed Random Seed", test.fixedSeed);
    function.SetBool(call, "Override Seed", test.overrideSeed);
    function.SetInt(call, "Randomness Mode", test.randomnessMode);
    SlPickInputs(function, chain, call, pick);
    SlFinishCallIn(chain, call);
}

// |a| ≈ b(상대 오차 SlRadiusSlack)인가.
bool SlLengthNear(float length, float expected) noexcept {
    return length <= expected * SlRadiusSlack && length >= expected / SlRadiusSlack;
}

// 성질이다(기대값 식과 따로): 길이를 보존하는 회전(None·YPR·Axis Angle — 사원수 binding은 단위가
// 아니다)이고 크기가 법선을 정규화하는 경우와 Custom Matrix는 법선이 단위 길이, 크기·Offset이 없는
// 그런 회전은 모양 벡터 길이를 보존한다. Custom Matrix가 모양 벡터를 바꾸지 않는 것은 고정 변환
// 실행과의 비교가 본다(CustomMatrix 시험).
void SlTransformProperties(const SlShapePick& pick, const SlTransformCase& test, const SlRaw& raw,
                           const VmVec3& vector, const VmVec3& normal) noexcept {
    const bool rigid = test.rotationMode == RotModeNone ||
                       test.rotationMode == RotModeYawPitchRoll ||
                       test.rotationMode == RotModeAxisAngle;
    if (test.method == SlMethodCustomMatrix) {
        CHECK(SlLengthNear(SlLength(normal), 1.0f));
        return;
    }

    if (rigid && (test.scaleMode == SlScaleNone || SlScaleNormalizes(pick.shape))) {
        CHECK(SlLengthNear(SlLength(normal), 1.0f));
    }

    if (rigid && test.scaleMode == SlScaleNone && test.offsetMode == SlOffsetNone) {
        CHECK(SlLengthNear(SlLength(vector), SlLength(raw.vector)));
    }
}

// 행마다 기대값을 계산해 비교한다. vectors가 있으면 행마다 실행 모양 벡터를 담는다.
void SlTransformCheck(const SlShapePick& pick, const SlTransformCase& test,
                      VmVec3* vectors = nullptr) noexcept {
    SlRaw raws[BenchRows];
    SlRunSetup setup;
    setup.determinism = test.determinism;
    setup.localSpace = test.localSpace;
    setup.update = test.update;
    SlCheckWith(
        setup, [&](BenchFunctionEmitter& function) { SlTransformBuild(function, pick, test); },
        [&](usize row, FunctionProbes& probes) {
            raws[row] = SlPickRawOf(pick, test, row, probes);
            return SlTransformedOf(pick.shape, raws[row], test, probes);
        },
        [&](BenchExecution&, usize row, const VmVec3& vector, const VmVec3& normal, const VmVec3&) {
            SlTransformProperties(pick, test, raws[row], vector, normal);
        },
        vectors);
}

// Scale Default의 비균일 크기다(음수 성분 — 역 크기는 절댓값).
constexpr VmVec3 SlTestScale{{2.0f, 0.5f, -1.25f}};

SlTransformCase SlScaleCase() noexcept {
    SlTransformCase test;
    test.scaleMode = SlScaleDefault;
    test.nonUniformScale = SlTestScale;
    return test;
}

// 회전 입력이 모두 기본값과 다른 경우다(모드마다 쓰는 입력이 다르다 — 회전 시험 값).
SlTransformCase SlRotationCase(int32 mode, bool localSpace, int32 space) noexcept {
    SlTransformCase test;
    test.rotationMode = mode;
    test.localSpace = localSpace;
    test.rotationSpace = space;
    test.yawPitchRoll = VmVec3{{30.0f, -45.0f, 60.0f}};
    test.rotationAxis = VmVec3{{0.3f, -0.4f, 0.8f}};
    test.rotationAngle = 75.0f;
    test.additionalYawPitchRoll = VmVec3{{10.0f, 20.0f, -35.0f}};
    return test;
}

SlTransformCase SlOffsetCase(int32 space, bool localSpace) noexcept {
    SlTransformCase test;
    test.offsetMode = SlOffsetDefault;
    test.offset = VmVec3{{5.0f, -3.0f, 2.0f}};
    test.offsetSpace = space;
    test.localSpace = localSpace;
    return test;
}

// 행이 모두 같은 벡터인가.
bool SlRowsSame(const VmVec3* vectors) noexcept {
    for (usize row = 1; row < BenchRows; ++row) {
        if (!SlSameVector(vectors[0], vectors[row])) {
            return false;
        }
    }

    return true;
}

} // namespace

// ---- f4a 변환 ----

// Scale Default: UseOwnerScale 둘 × 로컬·월드 공간(소유자 배율 W — 로컬 거짓은 rcp(소유자 크기)),
// Sphere는 역 크기로 법선·접선을 고치고 정규화한다(MapSet_24).
TEST(PlumeCook_ShapeLocationTransformScale) {
    for (const bool localSpace : {false, true}) {
        for (const bool owner : {false, true}) {
            SlTransformCase test = SlScaleCase();
            test.localSpace = localSpace;
            test.useOwnerScale = owner;
            SlTransformCheck(SlPickSphere(), test);
        }
    }
}

// 모양 묶음별 법선 식과 마지막 MapSet 넷: Torus(역 크기·정규화 _42 → _46), Plane(크기를 곱함 _30 →
// _54), Ring/Disc(_30 → _39), Cylinder(_30 → _50).
TEST(PlumeCook_ShapeLocationTransformScaleShapes) {
    for (const SlShapePick& pick :
         {SlPickTorus(SlTorusDirect), SlPickPlane(), SlPickRing(), SlPickCylinder()}) {
        SlTransformCheck(pick, SlScaleCase());
    }
}

// 0 성분 크기(역 크기 하한 0.0001)·음수 성분: Sphere(정규화 묶음)와 Plane(곱 묶음).
TEST(PlumeCook_ShapeLocationTransformScaleZero) {
    SlTransformCase test = SlScaleCase();
    test.nonUniformScale = VmVec3{{0.0f, 1.5f, -3.0f}};
    SlTransformCheck(SlPickSphere(), test);
    SlTransformCheck(SlPickPlane(), test);
}

// Offset Default: 공간 셋 × 로컬·월드(TransformVector 크기 없이 — Simulation과 같은 공간은 그대로).
TEST(PlumeCook_ShapeLocationTransformOffset) {
    for (const bool localSpace : {false, true}) {
        for (const int32 space : {RotSimulation, RotWorld, RotLocal}) {
            SlTransformCheck(SlPickSphere(), SlOffsetCase(space, localSpace));
        }
    }
}

// Rotation 여섯: Default·YPR은 공간 셋 × 로컬·월드, Axis Angle·Quaternion(Invert 둘)·Matrix·None.
TEST(PlumeCook_ShapeLocationTransformRotation) {
    for (const bool localSpace : {false, true}) {
        for (const int32 space : {RotSimulation, RotWorld, RotLocal}) {
            SlTransformCheck(SlPickSphere(), SlRotationCase(RotModeDefault, localSpace, space));
            SlTransformCheck(SlPickSphere(),
                             SlRotationCase(RotModeYawPitchRoll, localSpace, space));
        }
    }

    SlTransformCheck(SlPickSphere(), SlRotationCase(RotModeAxisAngle, false, RotWorld));
    SlTransformCheck(SlPickSphere(), SlRotationCase(RotModeMatrix, false, RotLocal));
    SlTransformCheck(SlPickSphere(), SlRotationCase(RotModeNone, false, RotLocal));
    for (const bool invert : {false, true}) {
        SlTransformCase test = SlRotationCase(RotModeQuaternion, false, RotLocal);
        test.invertQuaternion = invert;
        SlTransformCheck(SlPickSphere(), test);
    }
}

// Quaternion + Additional Quaternion Rotation(같은 이름 static 전파)이다. Invert 둘, Plane도 본다.
TEST(PlumeCook_ShapeLocationTransformQuaternionAdditional) {
    for (const bool invert : {false, true}) {
        SlTransformCase test = SlRotationCase(RotModeQuaternion, false, RotLocal);
        test.invertQuaternion = invert;
        test.additionalQuaternion = true;
        SlTransformCheck(SlPickSphere(), test);
    }

    SlTransformCase plane = SlRotationCase(RotModeQuaternion, false, RotLocal);
    plane.additionalQuaternion = true;
    SlTransformCheck(SlPickPlane(), plane);
}

// Transform Order 둘: 회전과 Offset이 모두 있으면 값이 다르다(Scale/Rotate/Offset은 회전 뒤
// 더하기).
TEST(PlumeCook_ShapeLocationTransformOrder) {
    VmVec3 rotateFirst[BenchRows];
    VmVec3 offsetFirst[BenchRows];
    for (const int32 order : {SlScaleRotateOffset, SlScaleOffsetRotate}) {
        SlTransformCase test = SlRotationCase(RotModeYawPitchRoll, false, RotLocal);
        test.scaleMode = SlScaleDefault;
        test.nonUniformScale = SlTestScale;
        test.offsetMode = SlOffsetDefault;
        test.offset = VmVec3{{5.0f, -3.0f, 2.0f}};
        test.order = order;
        SlTransformCheck(SlPickSphere(), test,
                         order == SlScaleRotateOffset ? rotateFirst : offsetFirst);
    }

    CHECK(SlRunsDiffer(rotateFirst, offsetFirst));
}

// Custom Matrix: Scale·Offset·Rotation·Transform Order static을 바꿔도 값이 같다(ShapeVector
// 그대로, ShapePosition = TransformPosition(M, V), 법선·접선은 TransformVector 뒤 정규화).
// Sphere·Plane·Torus. ShapeVector는 f2 고정 변환(None — 0 성분이 없어 +0이 bit를 바꾸지 않는
// 점) 실행과 같다.
TEST(PlumeCook_ShapeLocationTransformCustomMatrix) {
    VmVec3 fixedVectors[BenchRows];
    SlTransformCheck(SlPickSphere(), SlTransformCase{}, fixedVectors);
    SlTransformCase plain;
    plain.method = SlMethodCustomMatrix;
    SlTransformCase busy = SlRotationCase(RotModeYawPitchRoll, false, RotLocal);
    busy.method = SlMethodCustomMatrix;
    busy.scaleMode = SlScaleDefault;
    busy.nonUniformScale = SlTestScale;
    busy.offsetMode = SlOffsetDefault;
    busy.offset = VmVec3{{5.0f, -3.0f, 2.0f}};
    busy.order = SlScaleOffsetRotate;
    VmVec3 plainVectors[BenchRows];
    VmVec3 busyVectors[BenchRows];
    SlTransformCheck(SlPickSphere(), plain, plainVectors);
    SlTransformCheck(SlPickSphere(), busy, busyVectors);
    CHECK(SlRunsSame(plainVectors, busyVectors));
    CHECK(SlRunsSame(fixedVectors, plainVectors));
    SlTransformCheck(SlPickPlane(), busy);
    SlTransformCheck(SlPickTorus(SlTorusDirect), busy);
}

// 모듈 기본 변환이다: Scale Default(UseOwnerScale 참)·Rotation Default(Local → Simulation)·Offset
// None·Scale/Rotate/Offset·Default·Apply. 월드 공간은 소유자 크기와 회전(LocalToWorld)을 받고, 로컬
// 공간은 둘 다 그대로다.
TEST(PlumeCook_ShapeLocationTransformModuleDefaults) {
    for (const bool localSpace : {false, true}) {
        SlTransformCase test;
        test.localSpace = localSpace;
        test.scaleMode = SlScaleDefault;
        test.rotationMode = RotModeDefault;
        SlTransformCheck(SlPickSphere(), test);
    }
}

// ---- f4b 적용·static·단계 ----

// Output: ShapeVector·ShapePosition만 쓰고 Particles.Position은 앞 값이다(Default·Custom Matrix).
TEST(PlumeCook_ShapeLocationTransformOutput) {
    SlTransformCase test = SlRotationCase(RotModeYawPitchRoll, false, RotLocal);
    test.scaleMode = SlScaleDefault;
    test.nonUniformScale = SlTestScale;
    test.apply = SlOutput;
    SlTransformCheck(SlPickSphere(), test);
    test.method = SlMethodCustomMatrix;
    SlTransformCheck(SlPickSphere(), test);
}

// MaskSpawnGroup: 같은 그룹(Emitter.SpawnGroup 3 — 적용), 다른 그룹(앞 값), 끔(적용), Spawn Group
// 덮음, 앞 모듈의 Particles.SpawnGroup(Emitter.SpawnGroup보다 먼저), 덮음과 앞 쓰기를 함께(덮은
// 값이 이긴다).
TEST(PlumeCook_ShapeLocationTransformMaskSpawnGroup) {
    struct Mask {
        bool mask;
        int32 groupMask;
        bool overrideGroup;
        int32 group;
        bool writeParticle;
        int32 particle;
    };

    for (const Mask entry :
         {Mask{true, SlSpawnGroup, false, 0, false, 0}, Mask{true, 2, false, 0, false, 0},
          Mask{false, 2, false, 0, false, 0}, Mask{true, 2, true, 2, false, 0},
          Mask{true, 5, false, 0, true, 5}, Mask{true, SlSpawnGroup, false, 0, true, 5},
          Mask{true, 2, true, 2, true, 5}}) {
        SlTransformCase test;
        test.maskSpawnGroup = entry.mask;
        test.spawnGroupMask = entry.groupMask;
        test.overrideSpawnGroup = entry.overrideGroup;
        test.spawnGroup = entry.group;
        test.writeParticleGroup = entry.writeParticle;
        test.particleGroup = entry.particle;
        SlTransformCheck(SlPickSphere(), test);
    }
}

// 무작위 static: Fixed Random Seed 참이면 seed 셋이 행과 무관해 모든 행이 같다(Override 둘),
// 거짓이면 행마다 다르다. Randomness Mode Deterministic이면 이미터 결정성이 꺼져도 같은
// 값이다(Torus Random — 호출 셋이 모두 같은 이름 static을 받는다).
TEST(PlumeCook_ShapeLocationTransformRandomStatics) {
    // Fixed 참: Override가 s1을 바꾼다(G와 Random Seed — 두 실행이 행마다 다르다).
    VmVec3 fixed[2][BenchRows];
    for (const bool overrideSeed : {false, true}) {
        SlTransformCase test;
        test.fixedSeed = true;
        test.overrideSeed = overrideSeed;
        VmVec3* vectors = fixed[overrideSeed ? 1 : 0];
        SlTransformCheck(SlPickTorus(SlTorusRandom), test, vectors);
        CHECK(SlRowsSame(vectors));
    }

    CHECK(SlRunsDiffer(fixed[0], fixed[1]));

    VmVec3 emitter[BenchRows];
    VmVec3 deterministic[BenchRows];
    SlTransformCheck(SlPickTorus(SlTorusRandom), SlTransformCase{}, emitter);
    CHECK(SlRowsDistinct(emitter));
    SlTransformCase test;
    test.determinism = false;
    test.randomnessMode = SlDeterministic;
    SlTransformCheck(SlPickTorus(SlTorusRandom), test, deterministic);
    CHECK(SlRunsSame(emitter, deterministic));
}

// Shape Origin: 생성 단계 덮음, 갱신 단계 기본값 Engine.Emitter.SimulationPosition(번역 상수 —
// 월드 공간 소유자 위치·로컬 공간 0, Apply·Output — Output은 생성 단계 값이 남는다)과 덮음.
TEST(PlumeCook_ShapeLocationTransformShapeOrigin) {
    SlTransformCase spawn;
    spawn.overrideShapeOrigin = true;
    spawn.shapeOrigin = VmVec3{{-20.0f, 4.0f, 11.0f}};
    SlTransformCheck(SlPickSphere(), spawn);
    // 갱신 단계 기본값 그래프는 StackContext.Position(Binding)도 읽는다: 갱신 단계 속성 읽기는
    // 모드를 보지 않고 데이터셋 입력이다(06.12.20절 PUD116 규칙 1). 고른 값은 Update 경우다.
    for (const bool localSpace : {false, true}) {
        for (const int32 apply : {SlApply, SlOutput}) {
            SlTransformCase defaults;
            defaults.update = true;
            defaults.localSpace = localSpace;
            defaults.apply = apply;
            SlTransformCheck(SlPickSphere(), defaults);
        }
    }

    SlTransformCase update = spawn;
    update.update = true;
    SlTransformCheck(SlPickSphere(), update);
}

} // namespace rocks::plume_cook_test
