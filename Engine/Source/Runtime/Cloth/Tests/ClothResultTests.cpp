#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothSolver.h>
#include "../Private/ClothSolverInternal.h"

// 천 solver CX3f 시험이다(Docs/Design/ClothSimulation 9.8.6절): solver 공간 변환(축은 월드 축),
// frame 검사·solver 공간 수명, Update 자리의 기준 공간·tether 규칙, 출력 공간 결과(위치·법선
// 뒤집기· mirrored·음수 scale·큰 원점·transform·LOD 번호·leader map·오류·할당 실패).
using namespace rocks;
namespace cloth_result_tests_file {

namespace {

constexpr float ResultTestDelta = 1.0f / 60.0f;
constexpr float ResultTestTolerance = 1.0e-4f;
constexpr double ResultTestToleranceDouble = 1.0e-9;
// 진행해도 움직이지 않는 평면 삼각형이다(중력 0, 시작 pose가 기준 길이라 구속이 0).
const Vec3 ResultTestTriangle[] = {Vec3(1.0f, 2.0f, 3.0f), Vec3(11.0f, 2.0f, 3.0f),
                                   Vec3(1.0f, 12.0f, 3.0f)};
const uint32 ResultTestTriangleIndices[] = {0, 1, 2};

// 천 LOD 하나(삼각형, 천 본 0 하나)를 더한다.
bool ResultTestAddLod(ClothingData& data, Allocator& allocator) noexcept {
    auto lod = data.lods.TryEmplaceBack(allocator);
    if (!lod) {
        return false;
    }

    ClothSimMesh& mesh = lod.Value()->simMesh;
    if (!mesh.positions.TryAppend(Span<const Vec3>(ResultTestTriangle, 3)) ||
        !mesh.indices.TryAppend(Span<const uint32>(ResultTestTriangleIndices, 3))) {
        return false;
    }

    for (usize i = 0; i < 3; ++i) {
        ClothVertexBones bones;
        bones.influenceCount = 1;
        bones.boneIndices[0] = 0;
        bones.boneWeights[0] = 1.0f;
        if (!mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)) ||
            !mesh.boneData.TryPushBack(bones)) {
            return false;
        }
    }

    return true;
}

bool ResultTestCloth(ClothingData& data, Allocator& allocator, uint32 lodCount) noexcept {
    if (!data.usedBoneIndices.TryPushBack(0)) {
        return false;
    }

    for (uint32 lod = 0; lod < lodCount; ++lod) {
        if (!ResultTestAddLod(data, allocator)) {
            return false;
        }
    }

    return true;
}

ClothSolverFrame ResultTestFrame(Span<const Mat4> bones, float delta) noexcept {
    ClothSolverFrame frame;
    // 이 시험 값은 smoothing 없는 delta 기준이다(10.2.2절).
    frame.timeStepSmoothing = false;
    frame.deltaTime = delta;
    frame.boneMatrices = bones;
    frame.gravity = Vec3(0.0f, 0.0f, 0.0f);
    return frame;
}

Transform3f ResultTestTranslation(const Vec3& translation) noexcept {
    return Transform3f(Quat::Identity(), translation, Vec3(1.0f, 1.0f, 1.0f));
}

bool ResultTestNearVec(const Vec3& actual, const Vec3& expected) noexcept {
    const Vec3 difference = actual - expected;
    return math::Abs(difference.x) <= ResultTestTolerance &&
           math::Abs(difference.y) <= ResultTestTolerance &&
           math::Abs(difference.z) <= ResultTestTolerance;
}

bool ResultTestNearVecd(const Vec3d& actual, const Vec3d& expected) noexcept {
    const Vec3d difference = actual - expected;
    return math::Abs(difference.x) <= ResultTestToleranceDouble &&
           math::Abs(difference.y) <= ResultTestToleranceDouble &&
           math::Abs(difference.z) <= ResultTestToleranceDouble;
}

// 시작 pose 위치에서 offset을 뺀 값인가다(기준 공간이 이동만이고 solver 공간이 컴포넌트와 같을 때).
bool ResultTestShifted(const ClothSimResult& result, const Vec3& offset) noexcept {
    if (result.positions.Size() != 3) {
        return false;
    }

    for (usize i = 0; i < 3; ++i) {
        if (!(result.positions[i] == ResultTestTriangle[i] - offset)) {
            return false;
        }
    }

    return true;
}

bool ResultTestEmpty(const ClothSimResult& result) noexcept {
    return result.positions.Size() == 0 && result.normals.Size() == 0 && result.lod == 0 &&
           result.transform.translation == Vec3d(0.0, 0.0, 0.0);
}

} // namespace

// solver 공간(9.8.1절): 회전 90°(+Z)·이동·scale 2인 컴포넌트, 원점 L, 배율 s = 2에서 skin 위치 =
// (월드 − L) / s다. 축은 월드 축이라 컴포넌트 회전이 위치에 들어간다. UE식(회전을 다시 정규화하지
// 않음) 독립 float 계산 golden과 같은 bit이고 손 계산 값과도 맞다. 결과 역변환(R =
// componentToWorld, scale 1)은 s × x + L을 되돌려 컴포넌트 scale 2만 남는다.
TEST(ClothResult_SolverSpace) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ResultTestCloth(data, allocator, 1));
    const Mat4 bones[] = {Mat4::Identity()};
    ClothSolverFrame frame = ResultTestFrame(Span<const Mat4>(bones, 1), ResultTestDelta);
    frame.componentToWorld =
        Transform(Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), math::HalfPi<double>),
                  Vec3d(100.0, 200.0, 300.0), Vec3d(2.0, 2.0, 2.0));
    frame.solverOrigin = Vec3d(90.0, 180.0, 270.0);
    frame.solverScale = 2.0;
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.Step(frame));

    // UE식(회전을 다시 정규화하지 않는 FTransform3f::TransformPosition) 독립 float 계산 golden이다.
    // 정규화하면 (1, 2, 3)의 x가 0x403ffffe로 갈린다(9.8.6절).
    const uint32 golden[3][3] = {{0x40400001u, 0x41300000u, 0x41900000u},
                                 {0x40400000u, 0x41a80000u, 0x41900000u},
                                 {0xc0dffffeu, 0x41300001u, 0x41900000u}};
    const Span<const Vec3> positions = solver.Positions(0);
    REQUIRE(positions.Size() == 3);
    for (usize i = 0; i < 3; ++i) {
        CHECK(platform::BitCast<uint32>(positions[i].x) == golden[i][0]);
        CHECK(platform::BitCast<uint32>(positions[i].y) == golden[i][1]);
        CHECK(platform::BitCast<uint32>(positions[i].z) == golden[i][2]);
    }

    // (1, 2, 3) → 회전 (−2, 1, 3) → × 2 + (100, 200, 300) = (96, 202, 306) → (− L) / 2 = (3, 11,
    // 18).
    CHECK(ResultTestNearVec(positions[0], Vec3(3.0f, 11.0f, 18.0f)));

    // 기준 본이 frame.boneTransforms 밖이라 R = componentToWorld(scale 1)다. R⁻¹(s x + L) = 2 ×
    // 시작 pose다(컴포넌트 scale 2는 R에 없다).
    const Transform3f pose[] = {ResultTestTranslation(Vec3(0.0f, 0.0f, 0.0f))};
    ClothResultInput input;
    input.componentToWorld = frame.componentToWorld;
    input.componentSpaceTransforms = Span<const Transform3f>(pose, 1);
    ClothSimResult result(allocator);
    REQUIRE(solver.GetResult(0, input, result).Value());
    for (usize i = 0; i < 3; ++i) {
        CHECK(ResultTestNearVec(result.positions[i], ResultTestTriangle[i] * 2.0f));
    }
}

// 검사(9.8.2절): 잘못된 solver 공간·컴포넌트 transform·기준 본은 InvalidArgument이고 천을 더하지
// 않는다. 배율 문턱은 (double)1e-8f라 double 1e-8은 받는다. 천이 있으면 다른 원점·배율의 AddCloth는
// InvalidArgument, delta > 0 Step의 다른 배율은 InvalidArgument(위치 그대로), delta 0 Step은 frame
// 원점·배율을 읽지 않는다. 원점 이동은 10.2절 시험(ClothInertiaTests)이 본다.
TEST(ClothResult_Validation) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ResultTestCloth(data, allocator, 1));
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = ResultTestFrame(Span<const Mat4>(bones, 1), ResultTestDelta);
    const double nan = platform::PlatformMath::QuietNaN<double>();
    const double infinity = platform::PlatformMath::Infinity<double>();
    const double badScales[] = {static_cast<double>(1.0e-8f), 0.0, -1.0, nan, infinity};
    ClothSolver solver(allocator);
    for (const double scale : badScales) {
        ClothSolverFrame bad = frame;
        bad.solverScale = scale;
        const auto added = solver.AddCloth(data, bad);
        REQUIRE(!added);
        CHECK(added.Error() == ErrorCode::InvalidArgument);
    }

    const float nanFloat = platform::PlatformMath::QuietNaN<float>();
    const Transform3f nanBone[] = {
        Transform3f(Quat::Identity(), Vec3(0.0f, nanFloat, 0.0f), Vec3(1.0f, 1.0f, 1.0f))};
    {
        ClothSolverFrame bad = frame;
        bad.solverOrigin = Vec3d(nan, 0.0, 0.0);
        CHECK(!solver.AddCloth(data, bad));
        bad = frame;
        bad.componentToWorld.translation = Vec3d(0.0, infinity, 0.0);
        CHECK(!solver.AddCloth(data, bad));
        bad = frame;
        bad.componentToWorld.rotation = Quatd(nan, 0.0, 0.0, 1.0);
        CHECK(!solver.AddCloth(data, bad));
        // 정규화되지 않은 회전(길이 2)이다.
        bad = frame;
        bad.componentToWorld.rotation = Quatd(0.0, 0.0, 0.0, 2.0);
        CHECK(!solver.AddCloth(data, bad));
        bad = frame;
        bad.boneTransforms = Span<const Transform3f>(nanBone, 1);
        CHECK(!solver.AddCloth(data, bad));
    }

    CHECK(solver.ClothCount() == 0);
    {
        ClothSolver tiny(allocator);
        ClothSolverFrame accepted = frame;
        accepted.solverScale = 1.0e-8;
        CHECK(tiny.AddCloth(data, accepted));
    }

    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.Step(frame));
    Vec3 before[3];
    for (usize i = 0; i < 3; ++i) {
        before[i] = solver.Positions(0)[i];
    }

    ClothSolverFrame moved = frame;
    moved.solverOrigin = Vec3d(1.0, 0.0, 0.0);
    const auto mismatched = solver.AddCloth(data, moved);
    REQUIRE(!mismatched);
    CHECK(mismatched.Error() == ErrorCode::InvalidArgument);
    ClothSolverFrame rescaled = frame;
    rescaled.solverScale = 2.0;
    CHECK(!solver.AddCloth(data, rescaled));
    CHECK(solver.ClothCount() == 1);

    const auto constantScale = solver.Step(rescaled);
    REQUIRE(!constantScale);
    CHECK(constantScale.Error() == ErrorCode::InvalidArgument);
    ClothSolverFrame badStep = frame;
    badStep.solverScale = nan;
    const auto invalid = solver.Step(badStep);
    REQUIRE(!invalid);
    CHECK(invalid.Error() == ErrorCode::InvalidArgument);
    badStep = frame;
    badStep.boneTransforms = Span<const Transform3f>(nanBone, 1);
    CHECK(!solver.Step(badStep));
    for (usize i = 0; i < 3; ++i) {
        CHECK(solver.Positions(0)[i] == before[i]);
    }

    // delta 0 Step은 원점·배율을 읽지 않는다(NaN 배율도 받는다). 위치는 그대로다.
    ClothSolverFrame paused = moved;
    paused.deltaTime = 0.0f;
    paused.solverScale = nan;
    REQUIRE(solver.Step(paused));
    for (usize i = 0; i < 3; ++i) {
        CHECK(solver.Positions(0)[i] == before[i]);
    }

    // 그밖의 검사는 delta 0 Step도 한다.
    ClothSolverFrame badWorld = paused;
    badWorld.componentToWorld.scale = Vec3d(nan, 1.0, 1.0);
    CHECK(!solver.Step(badWorld));
    badWorld = paused;
    badWorld.boneTransforms = Span<const Transform3f>(nanBone, 1);
    CHECK(!solver.Step(badWorld));
}

// 기준 공간(9.8.3절): delta > 0 Step이 잡고, LOD가 그대로인 delta 0 Step은 잡지 않으며, 다른 천의
// LOD만 바뀐 delta 0 Step도 모든 천에서 잡는다. 결과 위치 = 시작 pose − 기준 본 이동이다. 범위 밖
// referenceBoneIndex는 componentToWorld(항등)다.
TEST(ClothResult_ReferenceSpace) {
    SystemAllocator allocator;
    ClothingData first(allocator);
    REQUIRE(ResultTestCloth(first, allocator, 1));
    ClothingData second(allocator);
    REQUIRE(ResultTestCloth(second, allocator, 2));
    ClothingData outside(allocator);
    REQUIRE(ResultTestCloth(outside, allocator, 1));
    outside.referenceBoneIndex = 3;
    const Mat4 bones[] = {Mat4::Identity()};
    ClothSolverFrame frame = ResultTestFrame(Span<const Mat4>(bones, 1), ResultTestDelta);
    const Transform3f lowered[] = {ResultTestTranslation(Vec3(0.0f, 0.0f, 50.0f))};
    const Transform3f raised[] = {ResultTestTranslation(Vec3(0.0f, 0.0f, 80.0f))};
    frame.boneTransforms = Span<const Transform3f>(lowered, 1);

    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(first, frame));
    REQUIRE(solver.AddCloth(second, frame));
    REQUIRE(solver.AddCloth(outside, frame));
    for (uint32 cloth = 0; cloth < 3; ++cloth) {
        REQUIRE(solver.SetActiveLod(cloth, 0));
    }

    REQUIRE(solver.Step(frame));
    const Transform3f pose[] = {raised[0], raised[0], raised[0], raised[0]};
    ClothResultInput input;
    input.componentSpaceTransforms = Span<const Transform3f>(pose, 4);
    ClothSimResult result(allocator);
    REQUIRE(solver.GetResult(0, input, result).Value());
    CHECK(ResultTestShifted(result, Vec3(0.0f, 0.0f, 50.0f)));
    // transform은 지금 pose 값이다.
    CHECK(ResultTestNearVecd(result.transform.translation, Vec3d(0.0, 0.0, 80.0)));
    REQUIRE(solver.GetResult(2, input, result).Value());
    CHECK(ResultTestShifted(result, Vec3(0.0f, 0.0f, 0.0f)));

    // LOD가 그대로인 delta 0 Step은 Update 자리가 아니다.
    ClothSolverFrame paused = frame;
    paused.deltaTime = 0.0f;
    paused.boneTransforms = Span<const Transform3f>(raised, 1);
    REQUIRE(solver.Step(paused));
    REQUIRE(solver.GetResult(0, input, result).Value());
    CHECK(ResultTestShifted(result, Vec3(0.0f, 0.0f, 50.0f)));

    // 둘째 천의 LOD만 바뀐 delta 0 Step은 모든 천의 Update 자리다. 첫 천은 기준 본 이동 30 중 관성
    // 비율 0.75 몫(22.5)을 월드에 남기고 나머지 7.5만 따라간다(10.2.4절 — 결과 = 시작 pose − 72.5).
    // LOD가 바뀐 둘째 천은 reset이라 새 기준 본을 그대로 따른다.
    REQUIRE(solver.SetActiveLod(1, 1));
    REQUIRE(solver.Step(paused));
    REQUIRE(solver.GetResult(0, input, result).Value());
    CHECK(ResultTestShifted(result, Vec3(0.0f, 0.0f, 72.5f)));
    REQUIRE(solver.GetResult(1, input, result).Value());
    CHECK(ResultTestShifted(result, Vec3(0.0f, 0.0f, 80.0f)));
}

// tether 규칙(9.6.3절·9.8.3절 개정 28): Update 자리에서 dirty(확정 전 ∨ tetherScale이 확정 값과
// 다름)면 그 frame meshScale을 쓰고, 확정은 delta > 0 Step(advancing)에서만 한다.
TEST(ClothResult_TetherDirtyConfirm) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ResultTestCloth(data, allocator, 1));
    ClothSolverCloth cloth(allocator);
    cloth.data = data;
    // tetherScale은 실행 중 설정 값이다(13.6.1절 — interactor가 바꾼다).
    cloth.config = data.config;
    ClothSolverFrame frame;
    // 이 시험 값은 smoothing 없는 delta 기준이다(10.2.2절).
    frame.timeStepSmoothing = false;
    // 첫 Update 자리가 delta 0(LOD 바뀜)이면 적용만 하고 확정하지 않는다.
    frame.meshScale = 2.0f;
    cloth_solver::UpdateClothScales(cloth, frame, false);
    CHECK(cloth.tetherMeshScale == 2.0f);
    CHECK(!cloth.tetherScaleConfirmed);
    // 다음 delta > 0 Step도 dirty라 그 meshScale을 쓰고 확정한다.
    frame.meshScale = 1.0f;
    cloth_solver::UpdateClothScales(cloth, frame, true);
    CHECK(cloth.tetherMeshScale == 1.0f);
    CHECK(cloth.tetherScaleConfirmed);
    // 확정 뒤 tetherScale이 그대로면 바꾸지 않는다.
    frame.meshScale = 3.0f;
    cloth_solver::UpdateClothScales(cloth, frame, false);
    cloth_solver::UpdateClothScales(cloth, frame, true);
    CHECK(cloth.tetherMeshScale == 1.0f);
    // tetherScale을 바꾸면 delta 0 Update 자리가 적용하고, 확정 전이라 다음 진행도 적용한다.
    cloth.config.tetherScale = ClothWeightedValue{2.0f, 2.0f};
    frame.meshScale = 4.0f;
    cloth_solver::UpdateClothScales(cloth, frame, false);
    CHECK(cloth.tetherMeshScale == 4.0f);
    frame.meshScale = 5.0f;
    cloth_solver::UpdateClothScales(cloth, frame, true);
    CHECK(cloth.tetherMeshScale == 5.0f);
    frame.meshScale = 6.0f;
    cloth_solver::UpdateClothScales(cloth, frame, true);
    CHECK(cloth.tetherMeshScale == 5.0f);
    // A → delta 0 자리에서 B 적용 → A로 되돌림 → 진행: UE dirty가 남아 진행 Step의 meshScale을 다시
    // 적용한다.
    cloth.config.tetherScale = ClothWeightedValue{3.0f, 3.0f};
    frame.meshScale = 7.0f;
    cloth_solver::UpdateClothScales(cloth, frame, false);
    CHECK(cloth.tetherMeshScale == 7.0f);
    CHECK(!cloth.tetherScaleConfirmed);
    cloth.config.tetherScale = ClothWeightedValue{2.0f, 2.0f};
    frame.meshScale = 8.0f;
    cloth_solver::UpdateClothScales(cloth, frame, true);
    CHECK(cloth.tetherMeshScale == 8.0f);
    CHECK(cloth.tetherScaleConfirmed);
}

// 결과(9.8.4절): 진행한 LOD가 없으면 거짓·빈 결과, 활성 LOD를 바꾸고 진행하지 않았으면 NotReady다.
// 회전·이동 컴포넌트와 이동 기준 본에서 위치 = 컴포넌트 위치 − 기준 본 이동, 법선은 solver 법선의
// 반대를 기준 공간으로 돌린 값이다. transform scale 1, componentRelativeTransform =
// RelativeToDiscardShear(컴포넌트 scale 2 → 0.5). 지금 pose 본의 scale 성분 하나가 음수면 법선을
// 다시 뒤집고 둘이면 뒤집지 않는다(위치는 그대로). LOD 번호는 lodMap 첫 일치, 없으면 0이다.
TEST(ClothResult_Output) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ResultTestCloth(data, allocator, 2));
    const int32 lodMap[] = {ClothNoLod, 1, 0, 0};
    REQUIRE(data.lodMap.TryAppend(Span<const int32>(lodMap, 4)));
    const Mat4 bones[] = {Mat4::Identity()};
    ClothSolverFrame frame = ResultTestFrame(Span<const Mat4>(bones, 1), ResultTestDelta);
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), math::HalfPi<double>);
    frame.componentToWorld = Transform(turn, Vec3d(100.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0));
    frame.solverOrigin = Vec3d(100.0, 0.0, 0.0);
    const Transform3f boneSpace[] = {ResultTestTranslation(Vec3(0.0f, 0.0f, 10.0f))};
    frame.boneTransforms = Span<const Transform3f>(boneSpace, 1);

    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    ClothResultInput input;
    input.componentToWorld = frame.componentToWorld;
    input.componentSpaceTransforms = Span<const Transform3f>(boneSpace, 1);
    ClothSimResult result(allocator);
    REQUIRE(result.positions.TryPushBack(Vec3(1.0f, 1.0f, 1.0f)));
    result.lod = 7;
    const auto none = solver.GetResult(0, input, result);
    REQUIRE(none);
    CHECK(!none.Value());
    CHECK(ResultTestEmpty(result));

    // SetActiveLod만 하고 Step하지 않았으면 NotReady·빈 결과다.
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(result.positions.TryPushBack(Vec3(1.0f, 1.0f, 1.0f)));
    const auto pending = solver.GetResult(0, input, result);
    REQUIRE(!pending);
    CHECK(pending.Error() == ErrorCode::NotReady);
    CHECK(ResultTestEmpty(result));
    REQUIRE(solver.Step(frame));
    REQUIRE(solver.GetResult(0, input, result).Value());
    REQUIRE(result.positions.Size() == 3);
    for (usize i = 0; i < 3; ++i) {
        CHECK(ResultTestNearVec(result.positions[i],
                                ResultTestTriangle[i] - Vec3(0.0f, 0.0f, 10.0f)));
    }

    // solver 법선은 감김 반대(−z)이고 출력은 다시 뒤집어 +z다.
    const Vec3 up(0.0f, 0.0f, 1.0f);
    for (usize i = 0; i < 3; ++i) {
        CHECK(ResultTestNearVec(result.normals[i], up));
    }

    CHECK(result.transform.scale == Vec3d(1.0, 1.0, 1.0));
    CHECK(ResultTestNearVecd(result.transform.translation, Vec3d(100.0, 0.0, 10.0)));
    CHECK(result.lod == 2);
    const Vec3 straightNormal = result.normals[0];
    const Vec3 firstPosition = result.positions[0];

    // 컴포넌트 scale 2면 상대 transform scale은 0.5다(RelativeToDiscardShear).
    ClothResultInput scaled = input;
    scaled.componentToWorld.scale = Vec3d(2.0, 2.0, 2.0);
    REQUIRE(solver.GetResult(0, scaled, result).Value());
    Transform3d current = Transform3d::MultiplyDiscardShear(
        boneSpace[0].ToTransform3d(), scaled.componentToWorld.ToTransform3d());
    current.scale = Vec3d(1.0, 1.0, 1.0);
    const Transform3d relative =
        current.RelativeToDiscardShear(scaled.componentToWorld.ToTransform3d());
    CHECK(result.componentRelativeTransform.scale == relative.scale);
    CHECK(result.componentRelativeTransform.translation == relative.translation);
    CHECK(ResultTestNearVecd(result.componentRelativeTransform.scale, Vec3d(0.5, 0.5, 0.5)));
    CHECK(result.transform.translation == current.translation);

    // mirrored: 지금 pose 본 scale 성분 하나가 음수면 법선이 반대, 둘이면 그대로다.
    const Transform3f mirroredBone[] = {
        Transform3f(Quat::Identity(), Vec3(0.0f, 0.0f, 10.0f), Vec3(-1.0f, 1.0f, 1.0f))};
    ClothResultInput mirrored = input;
    mirrored.componentSpaceTransforms = Span<const Transform3f>(mirroredBone, 1);
    REQUIRE(solver.GetResult(0, mirrored, result).Value());
    CHECK(result.normals[0] == -straightNormal);
    CHECK(result.positions[0] == firstPosition);
    const Transform3f doubleMirroredBone[] = {
        Transform3f(Quat::Identity(), Vec3(0.0f, 0.0f, 10.0f), Vec3(-1.0f, -1.0f, 1.0f))};
    mirrored.componentSpaceTransforms = Span<const Transform3f>(doubleMirroredBone, 1);
    REQUIRE(solver.GetResult(0, mirrored, result).Value());
    CHECK(result.normals[0] == straightNormal);

    // LOD 1은 lodMap의 첫 일치 1, lodMap이 없으면 0이다.
    REQUIRE(solver.SetActiveLod(0, 1));
    REQUIRE(solver.Step(frame));
    REQUIRE(solver.GetResult(0, input, result).Value());
    CHECK(result.lod == 1);
    {
        // 원본은 더한 뒤 바꾸지 않는다(solver가 view를 든다 — 9.2절). lodMap 없는 천은 따로 더한다.
        ClothingData unmapped(allocator);
        REQUIRE(ResultTestCloth(unmapped, allocator, 2));
        ClothSolver other(allocator);
        REQUIRE(other.AddCloth(unmapped, frame));
        REQUIRE(other.SetActiveLod(0, 1));
        REQUIRE(other.Step(frame));
        REQUIRE(other.GetResult(0, input, result).Value());
        CHECK(result.lod == 0);
    }

    // 활성 LOD를 없앴는데 진행하지 않았으면 NotReady, 진행하면 거짓이다.
    REQUIRE(solver.SetActiveLod(0, ClothNoLod));
    CHECK(solver.GetResult(0, input, result).Error() == ErrorCode::NotReady);
    REQUIRE(solver.Step(frame));
    const auto removed = solver.GetResult(0, input, result);
    REQUIRE(removed);
    CHECK(!removed.Value());
}

// 음수 scale(9.8.3절·9.8.4절): 컴포넌트 scale (−1, 1, 1)이면 B가 행렬 경로로 합성되어 mirrored(법선
// 다시 뒤집힘)이고 componentRelativeTransform은 음수 경로 값이다. 음수 scale·회전 기준 본으로 잡은
// 기준 공간은 행렬 경로 회전(scale 1)이라 위치 = Rz(90°)⁻¹(x − 이동)이다.
TEST(ClothResult_NegativeScale) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ResultTestCloth(data, allocator, 1));
    const Mat4 bones[] = {Mat4::Identity()};
    ClothSolverFrame frame = ResultTestFrame(Span<const Mat4>(bones, 1), ResultTestDelta);
    const Transform3f flippedBone[] = {
        Transform3f(Quat::FromUnitAxisAngle(Vec3::UnitZ(), math::HalfPi<float>),
                    Vec3(0.0f, 0.0f, 50.0f), Vec3(-1.0f, 1.0f, 1.0f))};
    frame.boneTransforms = Span<const Transform3f>(flippedBone, 1);
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.Step(frame));

    const Transform3f pose[] = {ResultTestTranslation(Vec3(0.0f, 0.0f, 10.0f))};
    ClothResultInput input;
    input.componentSpaceTransforms = Span<const Transform3f>(pose, 1);
    ClothSimResult result(allocator);
    REQUIRE(solver.GetResult(0, input, result).Value());
    // 같은 Core 연산의 기대값과 같은 bit이고, (1, 2, 3) − (0, 0, 50) = (1, 2, −47) → Rz(−90°) =
    // (2, −1, −47)이다.
    Transform3d reference =
        Transform3d::MultiplyDiscardShear(flippedBone[0].ToTransform3d(), Transform3d::Identity());
    reference.scale = Vec3d(1.0, 1.0, 1.0);
    for (usize i = 0; i < 3; ++i) {
        const Vec3d world(ResultTestTriangle[i]);
        CHECK(result.positions[i] ==
              Vec3(reference.rotation.UnrotateVector(world - reference.translation)));
    }

    CHECK(ResultTestNearVec(result.positions[0], Vec3(2.0f, -1.0f, -47.0f)));
    const Vec3 straightNormal = result.normals[0];

    ClothResultInput flipped = input;
    flipped.componentToWorld.scale = Vec3d(-1.0, 1.0, 1.0);
    REQUIRE(solver.GetResult(0, flipped, result).Value());
    CHECK(result.normals[0] == -straightNormal);
    Transform3d current = Transform3d::MultiplyDiscardShear(
        pose[0].ToTransform3d(), flipped.componentToWorld.ToTransform3d());
    current.scale = Vec3d(1.0, 1.0, 1.0);
    const Transform3d relative =
        current.RelativeToDiscardShear(flipped.componentToWorld.ToTransform3d());
    CHECK(result.componentRelativeTransform.scale == relative.scale);
    CHECK(result.componentRelativeTransform.translation == relative.translation);
    CHECK(ResultTestNearVecd(result.componentRelativeTransform.scale, Vec3d(-1.0, 1.0, 1.0)));
    CHECK(ResultTestNearVecd(result.componentRelativeTransform.translation, Vec3d(0.0, 0.0, 10.0)));
}

// 큰 원점(9.8.4절 4): L = (1e7, −2e7, 5e6)이고 기준 본도 L 근처면 결과는 작은 값이다. s × x + L과
// 역변환을 double로 하므로 float 경로(1e7의 ulp 1)와 달리 시작 pose − 기준 본 이동이 맞다.
TEST(ClothResult_LargeOrigin) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ResultTestCloth(data, allocator, 1));
    const Mat4 bones[] = {Mat4::Identity()};
    ClothSolverFrame frame = ResultTestFrame(Span<const Mat4>(bones, 1), ResultTestDelta);
    const Vec3d origin(1.0e7, -2.0e7, 5.0e6);
    frame.componentToWorld = Transform(Quatd::Identity(), origin, Vec3d(1.0, 1.0, 1.0));
    frame.solverOrigin = origin;
    const Transform3f pose[] = {ResultTestTranslation(Vec3(0.0f, 0.0f, 10.0f))};
    frame.boneTransforms = Span<const Transform3f>(pose, 1);
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.Step(frame));

    ClothResultInput input;
    input.componentToWorld = frame.componentToWorld;
    input.componentSpaceTransforms = Span<const Transform3f>(pose, 1);
    ClothSimResult result(allocator);
    REQUIRE(solver.GetResult(0, input, result).Value());
    CHECK(ResultTestShifted(result, Vec3(0.0f, 0.0f, 10.0f)));
    CHECK(result.transform.translation == origin + Vec3d(0.0, 0.0, 10.0));
}

// leader map·오류(9.8.4절, CXD25): leader map이 기준 본 번호를 바꾼다. 기준 본이 map 밖이거나 바꾼
// 번호가 pose 밖이면 InvalidArgument, IsValid가 아닌 입력 transform도 InvalidArgument, 범위 밖 천
// 번호도 InvalidArgument다. 할당 실패는 오류·빈 결과다.
TEST(ClothResult_LeaderAndErrors) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ResultTestCloth(data, allocator, 1));
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = ResultTestFrame(Span<const Mat4>(bones, 1), ResultTestDelta);
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.Step(frame));

    const Transform3f pose[] = {ResultTestTranslation(Vec3(0.0f, 0.0f, 0.0f)),
                                ResultTestTranslation(Vec3(0.0f, 0.0f, 0.0f)),
                                ResultTestTranslation(Vec3(0.0f, 0.0f, 25.0f))};
    const int32 leaderMap[] = {2};
    ClothResultInput input;
    input.componentSpaceTransforms = Span<const Transform3f>(pose, 3);
    input.leaderBoneMap = Span<const int32>(leaderMap, 1);
    ClothSimResult result(allocator);
    REQUIRE(solver.GetResult(0, input, result).Value());
    CHECK(ResultTestNearVecd(result.transform.translation, Vec3d(0.0, 0.0, 25.0)));

    const int32 outsideMap[] = {5};
    ClothResultInput bad = input;
    bad.leaderBoneMap = Span<const int32>(outsideMap, 1);
    const auto outsidePose = solver.GetResult(0, bad, result);
    REQUIRE(!outsidePose);
    CHECK(outsidePose.Error() == ErrorCode::InvalidArgument);
    CHECK(ResultTestEmpty(result));

    {
        // 기준 본 1은 길이 1 leader map 밖이다(원본은 더한 뒤 바꾸지 않는다 — 9.2절).
        ClothingData outsideBone(allocator);
        REQUIRE(ResultTestCloth(outsideBone, allocator, 1));
        outsideBone.referenceBoneIndex = 1;
        ClothSolver other(allocator);
        REQUIRE(other.AddCloth(outsideBone, frame));
        REQUIRE(other.SetActiveLod(0, 0));
        REQUIRE(other.Step(frame));
        const auto outsideLeader = other.GetResult(0, input, result);
        REQUIRE(!outsideLeader);
        CHECK(outsideLeader.Error() == ErrorCode::InvalidArgument);
    }
    bad = input;
    bad.leaderBoneMap = Span<const int32>();
    bad.componentSpaceTransforms = Span<const Transform3f>();
    CHECK(!solver.GetResult(0, bad, result));
    CHECK(solver.GetResult(1, input, result).Error() == ErrorCode::InvalidArgument);

    // IsValid가 아닌 입력: 컴포넌트 이동 NaN, 정규화되지 않은 기준 본 회전이다.
    const double nan = platform::PlatformMath::QuietNaN<double>();
    bad = input;
    bad.componentToWorld.translation = Vec3d(nan, 0.0, 0.0);
    CHECK(solver.GetResult(0, bad, result).Error() == ErrorCode::InvalidArgument);
    CHECK(ResultTestEmpty(result));
    const Transform3f unnormalized[] = {
        pose[0], pose[1],
        Transform3f(Quat(0.0f, 0.0f, 0.0f, 2.0f), Vec3(0.0f, 0.0f, 25.0f), Vec3(1.0f, 1.0f, 1.0f))};
    bad = input;
    bad.componentSpaceTransforms = Span<const Transform3f>(unnormalized, 3);
    CHECK(solver.GetResult(0, bad, result).Error() == ErrorCode::InvalidArgument);

    test::NFailAllocator failing(allocator);
    ClothSimResult failed(failing);
    failing.FailFromAttempt(1);
    const auto allocation = solver.GetResult(0, input, failed);
    failing.DisableFailure();
    REQUIRE(!allocation);
    CHECK(failed.positions.Size() == 0);
    CHECK(failed.normals.Size() == 0);
}

} // namespace cloth_result_tests_file
