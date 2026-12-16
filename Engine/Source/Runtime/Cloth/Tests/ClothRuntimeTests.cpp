#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothRuntimeSettings.h>
#include <Cloth/ClothSolver.h>
#include <Cloth/ClothSolverIterations.h>
#include "../Private/ClothSolverTestAccess.h"

// 천 실행 중 설정 CX7e1 시험이다(Docs/Design/ClothSimulation 13.6.9절): 처음 값, 쓰기 검사, Step이
// 실행 중 값을 읽음, backstop 켜기, 반복 설정, 천 reset·teleport, 다시 더하기, LOD별 입자 수.
using namespace rocks;
namespace cloth_runtime_tests_file {

namespace {

constexpr float RuntimeTestDelta = 1.0f / 60.0f;
// 동적 입자의 MaxDistance 값이다(고정 문턱 이상 — 최대 거리 구속이 닿지 않게 크다).
constexpr float RuntimeTestFree = 1000.0f;
constexpr float RuntimeTestBackstopRadius = 10.0f;
constexpr uint32 RuntimeTestFrames = 4;

// 한 변 10 cm 정사각형 두 삼각형(감김 +z)이다.
const Vec3 RuntimeTestSquare[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f),
                                  Vec3(0.0f, 10.0f, 0.0f), Vec3(10.0f, 10.0f, 0.0f)};
const uint32 RuntimeTestSquareIndices[] = {0, 1, 2, 2, 1, 3};
constexpr usize RuntimeTestSquareCount = 4;
constexpr usize RuntimeTestSquareIndexCount = 6;
// 첫 삼각형의 정점·인덱스 수다.
constexpr usize RuntimeTestTriangleCount = 3;

bool RuntimeTestAddMap(ClothSimMesh& mesh, Allocator& allocator, ClothWeightTarget target,
                       float value) noexcept {
    auto weights = mesh.weightMaps.TryEmplaceBack(allocator);
    if (!weights) {
        return false;
    }

    weights.Value()->target = target;
    for (usize i = 0; i < mesh.positions.Size(); ++i) {
        if (!weights.Value()->values.TryPushBack(value)) {
            return false;
        }
    }

    return true;
}

// 동적 입자 넷의 천 LOD 하나를 더한다(법선 +z, 천 본 0 하나). backstop이면 backstop 반지름·거리
// map을 둔다.
bool RuntimeTestAddLod(ClothingData& data, Allocator& allocator, bool backstop) noexcept {
    auto lod = data.lods.TryEmplaceBack(allocator);
    if (!lod) {
        return false;
    }

    ClothSimMesh& mesh = lod.Value()->simMesh;
    if (!mesh.positions.TryAppend(Span<const Vec3>(RuntimeTestSquare, RuntimeTestSquareCount)) ||
        !mesh.indices.TryAppend(
            Span<const uint32>(RuntimeTestSquareIndices, RuntimeTestSquareIndexCount))) {
        return false;
    }

    for (usize i = 0; i < RuntimeTestSquareCount; ++i) {
        ClothVertexBones bones;
        bones.influenceCount = 1;
        bones.boneIndices[0] = 0;
        bones.boneWeights[0] = 1.0f;
        if (!mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)) ||
            !mesh.boneData.TryPushBack(bones)) {
            return false;
        }
    }

    if (!RuntimeTestAddMap(mesh, allocator, ClothWeightTarget::MaxDistance, RuntimeTestFree)) {
        return false;
    }

    if (backstop) {
        return RuntimeTestAddMap(mesh, allocator, ClothWeightTarget::BackstopRadius,
                                 RuntimeTestBackstopRadius) &&
               RuntimeTestAddMap(mesh, allocator, ClothWeightTarget::BackstopDistance, 0.0f);
    }

    return true;
}

// 천 본 0 = 메시 본 0, 감쇠 0, 공기 힘 0인 천 데이터다(가장자리 구속은 켠 채 둔다).
bool RuntimeTestPrepare(ClothingData& data, Allocator& allocator, bool backstop) noexcept {
    data.config.dampingCoefficient = 0.0f;
    data.config.drag = ClothWeightedValue{0.0f, 0.0f};
    data.config.lift = ClothWeightedValue{0.0f, 0.0f};
    return static_cast<bool>(data.usedBoneIndices.TryPushBack(0)) &&
           RuntimeTestAddLod(data, allocator, backstop);
}

ClothSolverFrame RuntimeTestFrame(const Mat4& bone, float delta) noexcept {
    ClothSolverFrame frame;
    // 이 시험 값은 smoothing 없는 delta·시간 무관 반복 수 기준이다.
    frame.timeStepSmoothing = false;
    frame.timeDependentIterations = false;
    frame.deltaTime = delta;
    frame.boneMatrices = Span<const Mat4>(&bone, 1);
    return frame;
}

// 천 하나를 더하고 LOD 0을 켠다.
bool RuntimeTestStart(ClothSolver& solver, const ClothingData& data,
                      const ClothSolverFrame& frame) noexcept {
    auto cloth = solver.AddCloth(data, frame);
    return cloth && cloth.Value() == 0 && solver.SetActiveLod(0, 0);
}

bool RuntimeTestRun(ClothSolver& solver, const ClothSolverFrame& frame, uint32 frames) noexcept {
    for (uint32 i = 0; i < frames; ++i) {
        if (!solver.Step(frame)) {
            return false;
        }
    }

    return true;
}

bool RuntimeTestSamePositions(Span<const Vec3> a, Span<const Vec3> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize i = 0; i < a.Size(); ++i) {
        if (!(a[i] == b[i])) {
            return false;
        }
    }

    return true;
}

// 다시 더하기가 잇는 solver 단위 칸이다(ClothSolverRuntime.cpp RebuildCloths 복사 목록).
struct RuntimeTestSolverFields {
    Vec3d solverOrigin;
    double solverScale = 0.0;
    Vec3d oldSolverOrigin;
    Quatd componentRotation;
    float deltaTime = 0.0f;
    double velocityScale = 0.0;
    Vec3 windVelocity;
    float windAdaptation = 0.0f;
    bool pointBasedWindDisablesAerodynamics = false;
    float triangleIntersectionMaxDelta = 0.0f;
    float evolutionTime = 0.0f;
    float time = 0.0f;
    bool simulated = false;

    void Take(const ClothSolverState& state) noexcept {
        solverOrigin = state.solverOrigin;
        solverScale = state.solverScale;
        oldSolverOrigin = state.oldSolverOrigin;
        componentRotation = state.componentRotation;
        deltaTime = state.deltaTime;
        velocityScale = state.velocityScale;
        windVelocity = state.windVelocity;
        windAdaptation = state.windAdaptation;
        pointBasedWindDisablesAerodynamics = state.pointBasedWindDisablesAerodynamics;
        triangleIntersectionMaxDelta = state.triangleIntersectionMaxDelta;
        evolutionTime = state.evolutionTime;
        time = state.time;
        simulated = state.simulated;
    }

    bool Same(const RuntimeTestSolverFields& other) const noexcept {
        return solverOrigin == other.solverOrigin && solverScale == other.solverScale &&
               oldSolverOrigin == other.oldSolverOrigin &&
               componentRotation.x == other.componentRotation.x &&
               componentRotation.y == other.componentRotation.y &&
               componentRotation.z == other.componentRotation.z &&
               componentRotation.w == other.componentRotation.w && deltaTime == other.deltaTime &&
               velocityScale == other.velocityScale && windVelocity == other.windVelocity &&
               windAdaptation == other.windAdaptation &&
               pointBasedWindDisablesAerodynamics == other.pointBasedWindDisablesAerodynamics &&
               triangleIntersectionMaxDelta == other.triangleIntersectionMaxDelta &&
               evolutionTime == other.evolutionTime && time == other.time &&
               simulated == other.simulated;
    }
};

bool RuntimeTestSame(const ClothWeightedValue& a, const ClothWeightedValue& b) noexcept {
    return a.low == b.low && a.high == b.high;
}

bool RuntimeTestSameSettings(const ClothRuntimeSettings& a,
                             const ClothRuntimeSettings& b) noexcept {
    return RuntimeTestSame(a.edgeStiffness, b.edgeStiffness) &&
           RuntimeTestSame(a.bendingStiffness, b.bendingStiffness) &&
           RuntimeTestSame(a.areaStiffness, b.areaStiffness) &&
           a.bucklingRatio == b.bucklingRatio &&
           RuntimeTestSame(a.bucklingStiffness, b.bucklingStiffness) &&
           RuntimeTestSame(a.tetherStiffness, b.tetherStiffness) &&
           RuntimeTestSame(a.tetherScale, b.tetherScale) &&
           RuntimeTestSame(a.animDriveStiffness, b.animDriveStiffness) &&
           RuntimeTestSame(a.animDriveDamping, b.animDriveDamping) &&
           a.collisionThickness == b.collisionThickness &&
           a.frictionCoefficient == b.frictionCoefficient && a.useCcd == b.useCcd &&
           a.selfCollisionThickness == b.selfCollisionThickness &&
           a.backstopEnabled == b.backstopEnabled && a.dampingCoefficient == b.dampingCoefficient &&
           a.localDampingCoefficient == b.localDampingCoefficient &&
           RuntimeTestSame(a.drag, b.drag) && RuntimeTestSame(a.lift, b.lift) &&
           RuntimeTestSame(a.outerDrag, b.outerDrag) && RuntimeTestSame(a.outerLift, b.outerLift) &&
           a.fluidDensity == b.fluidDensity && a.windVelocity == b.windVelocity &&
           RuntimeTestSame(a.pressure, b.pressure) && a.gravityScale == b.gravityScale &&
           a.useGravityOverride == b.useGravityOverride && a.gravity == b.gravity &&
           a.linearVelocityScale == b.linearVelocityScale &&
           a.angularVelocityScale == b.angularVelocityScale &&
           a.fictitiousAngularScale == b.fictitiousAngularScale &&
           a.maxLinearVelocity == b.maxLinearVelocity &&
           a.maxLinearAcceleration == b.maxLinearAcceleration &&
           a.maxAngularVelocity == b.maxAngularVelocity &&
           a.maxAngularAcceleration == b.maxAngularAcceleration;
}

} // namespace

// 처음 값은 데이터 설정이다(꺼진 제한은 float 최댓값, 공기 밀도 1.225, 천 바람 0, backstop 켬).
TEST(ClothRuntime_InitialSettings) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(RuntimeTestPrepare(data, allocator, false));
    data.config.enableLinearVelocityClamping = true;
    data.config.maxLinearVelocity = Vec3(5.0f, 6.0f, 7.0f);
    data.config.maxAngularVelocity = 9.0f;
    data.config.gravityScale = 0.5f;
    data.config.pressure = ClothWeightedValue{0.25f, 0.75f};
    const ClothRuntimeSettings made = MakeClothRuntimeSettings(data.config);
    CHECK(made.maxLinearVelocity == Vec3(5.0f, 6.0f, 7.0f));
    CHECK(made.maxLinearAcceleration.x == NumericLimits<float>::Max());
    CHECK(made.maxAngularVelocity == NumericLimits<float>::Max());
    CHECK(made.maxAngularAcceleration == NumericLimits<float>::Max());
    CHECK(made.fluidDensity == ClothDefaultFluidDensity);
    CHECK(made.windVelocity == Vec3(0.0f, 0.0f, 0.0f));
    CHECK(made.backstopEnabled);
    CHECK(made.gravityScale == 0.5f);
    CHECK(RuntimeTestSame(made.pressure, ClothWeightedValue{0.25f, 0.75f}));
    CHECK(RuntimeTestSame(made.drag, ClothWeightedValue{0.0f, 0.0f}));

    const Mat4 bone = Mat4::Identity();
    const ClothSolverFrame frame = RuntimeTestFrame(bone, RuntimeTestDelta);
    ClothSolver solver(allocator);
    CHECK(solver.RuntimeSettings(0).Error() == ErrorCode::InvalidArgument);
    REQUIRE(RuntimeTestStart(solver, data, frame));
    auto settings = solver.RuntimeSettings(0);
    REQUIRE(settings);
    CHECK(RuntimeTestSameSettings(settings.Value(), made));
    CHECK(solver.RuntimeSettings(1).Error() == ErrorCode::InvalidArgument);
}

// 쓰기는 통째로 바뀌고 다시 읽으면 같다. 비유한 값·범위 밖 천은 InvalidArgument이고 그대로다.
TEST(ClothRuntime_SetValidation) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(RuntimeTestPrepare(data, allocator, false));
    const Mat4 bone = Mat4::Identity();
    const ClothSolverFrame frame = RuntimeTestFrame(bone, RuntimeTestDelta);
    ClothSolver solver(allocator);
    REQUIRE(RuntimeTestStart(solver, data, frame));
    const ClothRuntimeSettings original = solver.RuntimeSettings(0).Value();

    ClothRuntimeSettings changed = original;
    changed.edgeStiffness = ClothWeightedValue{0.5f, 0.25f};
    changed.windVelocity = Vec3(1.0f, 2.0f, 3.0f);
    changed.fluidDensity = 2.0f;
    changed.backstopEnabled = false;
    changed.maxAngularAcceleration = 50.0f;
    changed.useCcd = true;
    REQUIRE(solver.SetRuntimeSettings(0, changed));
    CHECK(RuntimeTestSameSettings(solver.RuntimeSettings(0).Value(), changed));

    ClothRuntimeSettings bad = original;
    bad.gravityScale = platform::PlatformMath::QuietNaN<float>();
    CHECK(solver.SetRuntimeSettings(0, bad).Error() == ErrorCode::InvalidArgument);
    bad = original;
    bad.windVelocity.y = platform::PlatformMath::Infinity<float>();
    CHECK(solver.SetRuntimeSettings(0, bad).Error() == ErrorCode::InvalidArgument);
    bad = original;
    bad.tetherScale.high = platform::PlatformMath::QuietNaN<float>();
    CHECK(solver.SetRuntimeSettings(0, bad).Error() == ErrorCode::InvalidArgument);
    CHECK(solver.SetRuntimeSettings(1, original).Error() == ErrorCode::InvalidArgument);
    CHECK(RuntimeTestSameSettings(solver.RuntimeSettings(0).Value(), changed));
}

// Step은 실행 중 값을 읽는다: 중력 배율 0이면 입자가 그대로이고, 감쇠·바람을 바꾸면 대조와 다르다.
// 바꾼 뒤 진행 전에 되돌리면 대조와 같다.
TEST(ClothRuntime_StepReadsRuntime) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(RuntimeTestPrepare(data, allocator, false));
    data.config.drag = ClothWeightedValue{0.5f, 0.5f};
    const Mat4 bone = Mat4::Identity();
    const ClothSolverFrame frame = RuntimeTestFrame(bone, RuntimeTestDelta);

    ClothSolver control(allocator);
    REQUIRE(RuntimeTestStart(control, data, frame));
    REQUIRE(RuntimeTestRun(control, frame, RuntimeTestFrames));
    CHECK(!RuntimeTestSamePositions(control.Positions(0),
                                    Span<const Vec3>(RuntimeTestSquare, RuntimeTestSquareCount)));

    ClothSolver weightless(allocator);
    REQUIRE(RuntimeTestStart(weightless, data, frame));
    ClothRuntimeSettings settings = weightless.RuntimeSettings(0).Value();
    settings.gravityScale = 0.0f;
    REQUIRE(weightless.SetRuntimeSettings(0, settings));
    REQUIRE(RuntimeTestRun(weightless, frame, RuntimeTestFrames));
    CHECK(RuntimeTestSamePositions(weightless.Positions(0),
                                   Span<const Vec3>(RuntimeTestSquare, RuntimeTestSquareCount)));

    ClothSolver damped(allocator);
    REQUIRE(RuntimeTestStart(damped, data, frame));
    settings = damped.RuntimeSettings(0).Value();
    settings.dampingCoefficient = 0.5f;
    REQUIRE(damped.SetRuntimeSettings(0, settings));
    REQUIRE(RuntimeTestRun(damped, frame, RuntimeTestFrames));
    CHECK(!RuntimeTestSamePositions(damped.Positions(0), control.Positions(0)));

    ClothSolver windy(allocator);
    REQUIRE(RuntimeTestStart(windy, data, frame));
    settings = windy.RuntimeSettings(0).Value();
    settings.windVelocity = Vec3(0.0f, 0.0f, 30.0f);
    REQUIRE(windy.SetRuntimeSettings(0, settings));
    REQUIRE(RuntimeTestRun(windy, frame, RuntimeTestFrames));
    CHECK(!RuntimeTestSamePositions(windy.Positions(0), control.Positions(0)));

    ClothSolver restored(allocator);
    REQUIRE(RuntimeTestStart(restored, data, frame));
    const ClothRuntimeSettings original = restored.RuntimeSettings(0).Value();
    settings = original;
    settings.gravityScale = 0.0f;
    settings.dampingCoefficient = 0.5f;
    REQUIRE(restored.SetRuntimeSettings(0, settings));
    REQUIRE(restored.SetRuntimeSettings(0, original));
    REQUIRE(RuntimeTestRun(restored, frame, RuntimeTestFrames));
    CHECK(RuntimeTestSamePositions(restored.Positions(0), control.Positions(0)));
}

// backstop map이 있는 천에서 실행 중 backstop을 끄면 결과가 다르고, 다시 더하면 켜진다(UE backstop
// 생성자).
TEST(ClothRuntime_BackstopEnabled) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(RuntimeTestPrepare(data, allocator, true));
    const Mat4 bone = Mat4::Identity();
    const ClothSolverFrame frame = RuntimeTestFrame(bone, RuntimeTestDelta);

    ClothSolver backed(allocator);
    REQUIRE(RuntimeTestStart(backed, data, frame));
    REQUIRE(RuntimeTestRun(backed, frame, RuntimeTestFrames));

    ClothSolver unbacked(allocator);
    REQUIRE(RuntimeTestStart(unbacked, data, frame));
    ClothRuntimeSettings settings = unbacked.RuntimeSettings(0).Value();
    settings.backstopEnabled = false;
    REQUIRE(unbacked.SetRuntimeSettings(0, settings));
    REQUIRE(RuntimeTestRun(unbacked, frame, RuntimeTestFrames));
    CHECK(!RuntimeTestSamePositions(unbacked.Positions(0), backed.Positions(0)));
    // 떨어지는 쪽(−z)은 backstop 구 안이라 막힌다.
    const float fallen = unbacked.Positions(0)[0].z;
    CHECK(fallen < backed.Positions(0)[0].z);

    // 다시 더하면 backstop이 다시 걸린다: 시작 pose에서 같은 frame 수를 진행해도 덜 떨어진다.
    const ClothCollisionData* const collisions[] = {nullptr};
    REQUIRE(unbacked.RebuildCloths(frame, Span<const ClothCollisionData* const>(collisions, 1)));
    CHECK(unbacked.RuntimeSettings(0).Value().backstopEnabled);
    REQUIRE(unbacked.SetActiveLod(0, 0));
    REQUIRE(RuntimeTestRun(unbacked, frame, RuntimeTestFrames));
    CHECK(unbacked.Positions(0)[0].z > fallen);
}

// 반복 설정: 천이 없으면 기본값이고 쓰기는 무시한다. 첫 AddCloth가 공유 설정으로 정하고, 쓰면 다음
// 진행 Step이 따른다.
TEST(ClothRuntime_Iterations) {
    SystemAllocator allocator;
    ClothSolver solver(allocator);
    ClothSolverIterations iterations = solver.Iterations();
    CHECK(iterations.iterationCount == 1 && iterations.maxIterationCount == 10 &&
          iterations.subdivisionCount == 1);
    solver.SetIterations(ClothSolverIterations{5, 10, 5});
    CHECK(solver.Iterations().iterationCount == 1);

    ClothingData data(allocator);
    REQUIRE(RuntimeTestPrepare(data, allocator, false));
    data.sharedConfig.iterationCount = 3;
    data.sharedConfig.subdivisionCount = 2;
    const Mat4 bone = Mat4::Identity();
    const ClothSolverFrame frame = RuntimeTestFrame(bone, RuntimeTestDelta);
    REQUIRE(RuntimeTestStart(solver, data, frame));
    iterations = solver.Iterations();
    CHECK(iterations.iterationCount == 3 && iterations.maxIterationCount == 10 &&
          iterations.subdivisionCount == 2);
    REQUIRE(solver.Step(frame));
    CHECK(solver.LastIterationCount() == 3 && solver.LastSubstepCount() == 2);

    solver.SetIterations(ClothSolverIterations{4, 10, 3});
    REQUIRE(solver.Step(frame));
    CHECK(solver.LastIterationCount() == 4 && solver.LastSubstepCount() == 3);
    // 자르기는 쓸 때다(반복은 [1, 최대], substep은 ≥ 1).
    solver.SetIterations(ClothSolverIterations{20, 6, -2});
    CHECK(solver.Iterations().iterationCount == 20);
    REQUIRE(solver.Step(frame));
    CHECK(solver.LastIterationCount() == 6 && solver.LastSubstepCount() == 1);
}

// 천 reset은 다음 Step을 시작 pose에서 진행한다(새 solver의 첫 Step과 같다). teleport는 표지만
// 세운다. 범위 밖 천은 InvalidArgument다.
TEST(ClothRuntime_ResetTeleport) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(RuntimeTestPrepare(data, allocator, false));
    const Mat4 bone = Mat4::Identity();
    const ClothSolverFrame frame = RuntimeTestFrame(bone, RuntimeTestDelta);

    ClothSolver fresh(allocator);
    REQUIRE(RuntimeTestStart(fresh, data, frame));
    REQUIRE(fresh.Step(frame));

    ClothSolver solver(allocator);
    CHECK(solver.ResetCloth(0).Error() == ErrorCode::InvalidArgument);
    CHECK(solver.TeleportCloth(0).Error() == ErrorCode::InvalidArgument);
    REQUIRE(RuntimeTestStart(solver, data, frame));
    REQUIRE(RuntimeTestRun(solver, frame, RuntimeTestFrames));
    CHECK(!RuntimeTestSamePositions(solver.Positions(0), fresh.Positions(0)));
    REQUIRE(solver.ResetCloth(0));
    REQUIRE(solver.Step(frame));
    CHECK(RuntimeTestSamePositions(solver.Positions(0), fresh.Positions(0)));
    CHECK(solver.ResetCloth(1).Error() == ErrorCode::InvalidArgument);
    CHECK(solver.TeleportCloth(1).Error() == ErrorCode::InvalidArgument);
    REQUIRE(solver.TeleportCloth(0));
    REQUIRE(solver.Step(frame));
}

// 다시 더하기: 실행 중 설정·반복 설정·solver 단위 칸(delta·시간·진행 표지 등)·마지막 반복 수를
// 잇고, 활성 LOD는 없다. 구속 있음과 수는 데이터 설정이고 자기 충돌 두께는 실행 중 값이다. 길이가
// 다르면 InvalidArgument이고 그대로다.
TEST(ClothRuntime_Rebuild) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(RuntimeTestPrepare(data, allocator, false));
    data.config.useSelfCollisions = true;
    constexpr float RebuiltThickness = 3.0f;
    const Mat4 bone = Mat4::Identity();
    ClothSolverFrame frame = RuntimeTestFrame(bone, RuntimeTestDelta);
    frame.timeStepSmoothing = true;
    ClothSolver solver(allocator);
    REQUIRE(RuntimeTestStart(solver, data, frame));
    ClothRuntimeSettings settings = solver.RuntimeSettings(0).Value();
    settings.gravityScale = 0.5f;
    settings.selfCollisionThickness = RebuiltThickness;
    settings.edgeStiffness = ClothWeightedValue{0.0f, 0.0f};
    REQUIRE(solver.SetRuntimeSettings(0, settings));
    // 자기 충돌 두께는 만들기 자리 값이라 다시 더할 때까지 그대로다.
    CHECK(ClothSolverTestAccess::State(solver).cloths[0].lods[0].collisionSprings.thickness ==
          data.config.selfCollisionThickness);
    solver.SetIterations(ClothSolverIterations{2, 10, 2});
    REQUIRE(RuntimeTestRun(solver, frame, RuntimeTestFrames));
    const uint32 lastIterations = solver.LastIterationCount();
    const ClothSpringConstraints& edges =
        ClothSolverTestAccess::State(solver).cloths[0].lods[0].edgeSprings;
    CHECK(edges.enabled);
    const usize edgeCount = edges.restLengths.Size();
    CHECK(edgeCount > 0);
    RuntimeTestSolverFields carried;
    carried.Take(ClothSolverTestAccess::State(solver));
    CHECK(carried.simulated && carried.time > 0.0f);

    Array<Vec3> before(allocator);
    REQUIRE(before.TryAppend(solver.Positions(0)));
    const ClothCollisionData* const collisions[] = {nullptr, nullptr};
    CHECK(
        solver.RebuildCloths(frame, Span<const ClothCollisionData* const>(collisions, 2)).Error() ==
        ErrorCode::InvalidArgument);
    CHECK(solver.RebuildCloths(frame, {}).Error() == ErrorCode::InvalidArgument);
    CHECK(RuntimeTestSamePositions(solver.Positions(0), before.View()));

    REQUIRE(solver.RebuildCloths(frame, Span<const ClothCollisionData* const>(collisions, 1)));
    CHECK(solver.ClothCount() == 1);
    CHECK(RuntimeTestSameSettings(solver.RuntimeSettings(0).Value(), settings));
    CHECK(solver.Iterations().iterationCount == 2 && solver.Iterations().subdivisionCount == 2);
    CHECK(solver.LastIterationCount() == lastIterations);
    RuntimeTestSolverFields rebuilt;
    rebuilt.Take(ClothSolverTestAccess::State(solver));
    CHECK(rebuilt.Same(carried));
    CHECK(solver.ActiveLod(0) == ClothNoLod);
    CHECK(solver.Positions(0).IsEmpty());
    // 실행 중 가장자리 강성이 0이어도 구속은 데이터 설정대로 있다(UE 속성 Enabled).
    const ClothSolverLod& lod = ClothSolverTestAccess::State(solver).cloths[0].lods[0];
    CHECK(lod.edgeSprings.enabled && lod.edgeSprings.restLengths.Size() == edgeCount);
    CHECK(lod.collisionSprings.thickness == RebuiltThickness);
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.Step(frame));
    CHECK(solver.LastSubstepCount() == 2);
}

// 다시 더하기의 n번째 할당이 실패하면 OutOfMemory이고 solver는 그대로다(천 수·활성 LOD·위치·실행
// 중 설정 — CXD48). 실패 번호를 늘려 가며 성공할 때까지 모든 할당 자리(새 상태·두 천)를 본다.
TEST(ClothRuntime_RebuildRollback) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    ClothingData data(allocator);
    REQUIRE(RuntimeTestPrepare(data, allocator, false));
    const Mat4 bone = Mat4::Identity();
    const ClothSolverFrame frame = RuntimeTestFrame(bone, RuntimeTestDelta);
    ClothSolver solver(failing);
    failing.DisableFailure();
    REQUIRE(RuntimeTestStart(solver, data, frame));
    auto second = solver.AddCloth(data, frame);
    REQUIRE(second);
    REQUIRE(solver.SetActiveLod(second.Value(), 0));
    ClothRuntimeSettings settings = solver.RuntimeSettings(1).Value();
    settings.gravityScale = 0.25f;
    REQUIRE(solver.SetRuntimeSettings(1, settings));
    REQUIRE(RuntimeTestRun(solver, frame, RuntimeTestFrames));
    Array<Vec3> before(allocator);
    REQUIRE(before.TryAppend(solver.Positions(1)));

    const ClothCollisionData* const collisions[] = {nullptr, nullptr};
    const Span<const ClothCollisionData* const> rebuildCollisions(collisions, 2);
    constexpr uint64 AttemptLimit = 10000;
    bool succeeded = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= AttemptLimit && !succeeded; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto result = solver.RebuildCloths(frame, rebuildCollisions);
        failing.DisableFailure();
        if (result) {
            succeeded = true;
            break;
        }

        ++failures;
        CHECK(result.Error() == ErrorCode::OutOfMemory);
        CHECK(solver.ClothCount() == 2);
        CHECK(solver.ActiveLod(1) == 0);
        CHECK(RuntimeTestSamePositions(solver.Positions(1), before.View()));
        CHECK(RuntimeTestSameSettings(solver.RuntimeSettings(1).Value(), settings));
    }

    CHECK(succeeded);
    CHECK(failures > 0);
    CHECK(solver.ActiveLod(1) == ClothNoLod);
    CHECK(RuntimeTestSameSettings(solver.RuntimeSettings(1).Value(), settings));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.SetActiveLod(1, 0));
    REQUIRE(solver.Step(frame));
}

// 선형 강성 변환: 1e-3 → 0, 1 → 1, 0.1 → 2/3 근처, 0 → 0(−∞), 음수·NaN → 1(UE Clamp), 큰 값 → 1.
TEST(ClothRuntime_StiffnessFromLinear) {
    CHECK(ClothStiffnessFromLinear(1.0f) == 1.0f);
    CHECK(ClothStiffnessFromLinear(0.0f) == 0.0f);
    CHECK(ClothStiffnessFromLinear(0.0001f) == 0.0f);
    CHECK(ClothStiffnessFromLinear(-1.0f) == 1.0f);
    CHECK(ClothStiffnessFromLinear(platform::PlatformMath::QuietNaN<float>()) == 1.0f);
    CHECK(ClothStiffnessFromLinear(5.0f) == 1.0f);
    const float tenth = ClothStiffnessFromLinear(0.1f);
    CHECK(tenth > 0.6666f && tenth < 0.6667f);
    const float milli = ClothStiffnessFromLinear(0.001f);
    CHECK(milli >= 0.0f && milli < 1.0e-6f);
}

// LOD별 입자 수는 활성 LOD와 상관없다. 범위 밖·ClothNoLod는 0이다.
TEST(ClothRuntime_LodParticleCounts) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(RuntimeTestPrepare(data, allocator, false));
    // LOD 1은 MaxDistance map이 없어 모두 고정이다.
    auto lod = data.lods.TryEmplaceBack(allocator);
    REQUIRE(lod);
    ClothSimMesh& mesh = lod.Value()->simMesh;
    REQUIRE(
        mesh.positions.TryAppend(Span<const Vec3>(RuntimeTestSquare, RuntimeTestTriangleCount)));
    REQUIRE(mesh.indices.TryAppend(
        Span<const uint32>(RuntimeTestSquareIndices, RuntimeTestTriangleCount)));
    for (usize i = 0; i < RuntimeTestTriangleCount; ++i) {
        ClothVertexBones bones;
        bones.influenceCount = 1;
        bones.boneIndices[0] = 0;
        bones.boneWeights[0] = 1.0f;
        REQUIRE(mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)));
        REQUIRE(mesh.boneData.TryPushBack(bones));
    }

    const Mat4 bone = Mat4::Identity();
    const ClothSolverFrame frame = RuntimeTestFrame(bone, RuntimeTestDelta);
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    CHECK(solver.ActiveLod(0) == ClothNoLod);
    CHECK(solver.KinematicParticleCount(0, 0) == 0);
    CHECK(solver.DynamicParticleCount(0, 0) == 4);
    CHECK(solver.KinematicParticleCount(0, 1) == 3);
    CHECK(solver.DynamicParticleCount(0, 1) == 0);
    CHECK(solver.KinematicParticleCount(0, 2) == 0);
    CHECK(solver.KinematicParticleCount(0, ClothNoLod) == 0);
    CHECK(solver.DynamicParticleCount(1, 0) == 0);
}

} // namespace cloth_runtime_tests_file
