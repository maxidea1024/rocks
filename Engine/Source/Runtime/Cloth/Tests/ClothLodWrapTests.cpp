#include <Platform/Memory.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothRenderMapping.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothMath.h>
#include <Cloth/ClothSolver.h>
#include "../Private/ClothSolverInternal.h"
#include "../Private/ClothSolverTestAccess.h"

// 천 solver CX4d 시험이다(Docs/Design/ClothSimulation 10.5.7절): 위·아래 얹기 golden(입자·지난
// skin), 얹기 조건, solver 흐름(delta 0 전환, reset 갈래, 그룹 변환), 결정성.
using namespace rocks;
namespace cloth_lod_wrap_tests_file {

namespace {

constexpr float WrapTestDelta = 1.0f / 60.0f;
const Vec3 WrapTestTriangle[] = {Vec3(1.0f, 2.0f, 3.0f), Vec3(11.0f, 2.0f, 3.0f),
                                 Vec3(1.0f, 12.0f, 3.0f)};
const uint32 WrapTestTriangleIndices[] = {0, 1, 2};
// 동적 입자의 MaxDistance 값이다(map이 없으면 모두 고정 입자다).
const float WrapTestFree[] = {10000.0f, 10000.0f, 10000.0f};
const Mat4 WrapTestBones[] = {Mat4::Identity()};
// solver 흐름 전환 자료: 새 정점 j는 원천 정점 WrapTestSource[j] 하나에 X = 1, W = 0.5로 얹는다.
const uint16 WrapTestSource[] = {2, 0, 1};
constexpr float WrapTestDistance = 0.5f;

ClothRenderMapping WrapTestMapping(uint16 a, uint16 b, uint16 c, const Vec4& weights) noexcept {
    ClothRenderMapping mapping;
    mapping.positionBaryCoordsAndDist = weights;
    mapping.sourceIndices[0] = a;
    mapping.sourceIndices[1] = b;
    mapping.sourceIndices[2] = c;
    mapping.sourceIndices[3] = 0;
    return mapping;
}

bool WrapTestAddLod(ClothingData& data, Allocator& allocator) noexcept {
    auto lod = data.lods.TryEmplaceBack(allocator);
    if (!lod) {
        return false;
    }

    ClothSimMesh& mesh = lod.Value()->simMesh;
    if (!mesh.positions.TryAppend(Span<const Vec3>(WrapTestTriangle, 3)) ||
        !mesh.indices.TryAppend(Span<const uint32>(WrapTestTriangleIndices, 3))) {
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

    auto weights = mesh.weightMaps.TryEmplaceBack(allocator);
    if (!weights) {
        return false;
    }

    weights.Value()->target = ClothWeightTarget::MaxDistance;
    return static_cast<bool>(weights.Value()->values.TryAppend(Span<const float>(WrapTestFree, 3)));
}

bool WrapTestFillTransition(Array<ClothRenderMapping>& skin) noexcept {
    for (usize j = 0; j < 3; ++j) {
        const uint16 source = WrapTestSource[j];
        if (!skin.TryPushBack(WrapTestMapping(source, source, source,
                                              Vec4(1.0f, 0.0f, 0.0f, WrapTestDistance)))) {
            return false;
        }
    }

    return true;
}

// 삼각형 LOD lodCount개를 가진 천이다. withTransitions면 이웃 LOD 사이 위·아래 전환 자료를 둔다.
bool WrapTestCloth(ClothingData& data, Allocator& allocator, uint32 lodCount,
                   bool withTransitions) noexcept {
    if (!data.usedBoneIndices.TryPushBack(0)) {
        return false;
    }

    for (uint32 lod = 0; lod < lodCount; ++lod) {
        if (!WrapTestAddLod(data, allocator)) {
            return false;
        }
    }

    if (!withTransitions) {
        return true;
    }

    for (uint32 lod = 0; lod < lodCount; ++lod) {
        if (lod > 0 && !WrapTestFillTransition(data.lods[lod].transitionUpSkinData)) {
            return false;
        }

        if (lod + 1 < lodCount && !WrapTestFillTransition(data.lods[lod].transitionDownSkinData)) {
            return false;
        }
    }

    return true;
}

// 중력 −980, smoothing 끔이다(입자가 떨어져 x·v·법선이 시작 pose와 달라진다).
ClothSolverFrame WrapTestFrame() noexcept {
    ClothSolverFrame frame;
    frame.timeStepSmoothing = false;
    frame.deltaTime = WrapTestDelta;
    frame.boneMatrices = Span<const Mat4>(WrapTestBones, 1);
    return frame;
}

// 처음 LOD first로 시작해 세 번 진행한 뒤 위치·법선을 담는다.
bool WrapTestFall(ClothSolver& solver, const ClothingData& data, const ClothSolverFrame& frame,
                  int32 first, Vec3 (&positions)[3], Vec3 (&normals)[3]) noexcept {
    if (!solver.AddCloth(data, frame) || !solver.SetActiveLod(0, first) || !solver.Step(frame)) {
        return false;
    }

    for (int32 step = 0; step < 3; ++step) {
        if (!solver.Step(frame)) {
            return false;
        }
    }

    for (usize i = 0; i < 3; ++i) {
        positions[i] = solver.Positions(0)[i];
        normals[i] = solver.Normals(0)[i];
    }

    return true;
}

// 10.5.2절 식으로 얹은 위치다(원천 하나, X = 1, Y = Z = 0, W = 0.5).
Vec3 WrapTestExpected(const Vec3& position, const Vec3& normal) noexcept {
    return position * 1.0f + normal * WrapTestDistance + position * 0.0f +
           normal * WrapTestDistance + position * 0.0f + normal * WrapTestDistance;
}

bool WrapTestIsStartPose(const ClothSolver& solver) noexcept {
    for (usize i = 0; i < 3; ++i) {
        if (!(solver.Positions(0)[i] == WrapTestTriangle[i])) {
            return false;
        }
    }

    return true;
}

Vec3 WrapTestBits(uint32 x, uint32 y, uint32 z) noexcept {
    return Vec3(platform::BitCast<float>(x), platform::BitCast<float>(y),
                platform::BitCast<float>(z));
}

bool WrapTestSameBits(const Vec3& a, const Vec3& b) noexcept {
    return platform::BitCast<uint32>(a.x) == platform::BitCast<uint32>(b.x) &&
           platform::BitCast<uint32>(a.y) == platform::BitCast<uint32>(b.y) &&
           platform::BitCast<uint32>(a.z) == platform::BitCast<uint32>(b.z);
}

// 축마다 차이가 tolerance 안인지다(같은 진행을 다른 기준 공간에서 한 두 결과 비교용).
bool WrapTestNear(const Vec3& a, const Vec3& b, float tolerance) noexcept {
    const Vec3 d = a - b;
    return (d.x < 0.0f ? -d.x : d.x) <= tolerance && (d.y < 0.0f ? -d.y : d.y) <= tolerance &&
           (d.z < 0.0f ? -d.z : d.z) <= tolerance;
}

// 직접 얹기 상태다: 원천 LOD source(3 정점)와 새 LOD target(2 정점)이다.
struct WrapTestDirect {
    explicit WrapTestDirect(Allocator& allocator) noexcept
        : data(allocator), state(allocator), cloth(allocator) {
    }

    ClothingData data;
    ClothSolverState state;
    ClothSolverCloth cloth;
};

bool WrapTestDirectSetup(WrapTestDirect& direct, Allocator& allocator, uint32 sourceLod,
                         uint32 targetLod) noexcept {
    for (uint32 lod = 0; lod < 2; ++lod) {
        if (!direct.data.lods.TryEmplaceBack(allocator) ||
            !direct.cloth.lods.TryEmplaceBack(allocator)) {
            return false;
        }
    }

    direct.cloth.data = &direct.data;
    direct.cloth.lods[sourceLod].offset = 0;
    direct.cloth.lods[sourceLod].count = 3;
    direct.cloth.lods[targetLod].offset = 3;
    direct.cloth.lods[targetLod].count = 2;
    ClothingLod& target = direct.data.lods[targetLod];
    Array<ClothRenderMapping>& skin =
        sourceLod < targetLod ? target.transitionUpSkinData : target.transitionDownSkinData;
    if (!skin.TryPushBack(WrapTestMapping(0, 1, 2, Vec4(0.2f, 0.3f, 0.5f, 0.7f))) ||
        !skin.TryPushBack(WrapTestMapping(2, 0, 1, Vec4(0.6f, 0.1f, 0.3f, -0.25f)))) {
        return false;
    }

    ClothSolverState& state = direct.state;
    if (!state.x.TryResize(5) || !state.p.TryResize(5) || !state.v.TryResize(5) ||
        !state.normals.TryResize(5) || !state.oldAnimPositions.TryResize(5) ||
        !state.oldAnimNormals.TryResize(5)) {
        return false;
    }

    const Vec3 positions[] = {Vec3(1.5f, 2.25f, -0.75f), Vec3(10.1f, 2.3f, 3.7f),
                              Vec3(0.9f, 12.4f, 2.6f)};
    const Vec3 normals[] = {Vec3(0.1f, 0.2f, 0.97f), Vec3(-0.3f, 0.05f, 0.95f),
                            Vec3(0.0f, -0.6f, 0.8f)};
    const Vec3 velocities[] = {Vec3(0.3f, -1.7f, 2.2f), Vec3(4.1f, 0.2f, -0.9f),
                               Vec3(-2.5f, 3.3f, 0.7f)};
    const Vec3 oldPositions[] = {Vec3(1.1f, 2.1f, 3.1f), Vec3(11.2f, 1.9f, 3.3f),
                                 Vec3(0.7f, 12.1f, 2.9f)};
    const Vec3 oldNormals[] = {Vec3(0.0f, 0.6f, 0.8f), Vec3(0.6f, 0.0f, 0.8f),
                               Vec3(0.0f, 0.0f, 1.0f)};
    for (usize i = 0; i < 3; ++i) {
        state.p[i] = positions[i];
        state.x[i] = Vec3(99.0f, 99.0f, 99.0f);
        state.normals[i] = normals[i];
        state.v[i] = velocities[i];
        state.oldAnimPositions[i] = oldPositions[i];
        state.oldAnimNormals[i] = oldNormals[i];
    }

    return true;
}

} // namespace

// 위·아래 얹기 golden(10.5.2절·10.5.3절): 따로 계산한 bit 값이다. x·p는 원천 p와 solver 법선(W를
// 꼭짓점마다 곱함), v는 원천 v, old skin은 원천 old 위치·법선이다. 아래 자료는 다음 LOD에서 얹는다.
TEST(ClothLodWrap_Golden) {
    SystemAllocator allocator;
    const uint32 sources[] = {0, 1};
    const uint32 targets[] = {1, 0};
    for (usize index = 0; index < 2; ++index) {
        WrapTestDirect direct(allocator);
        REQUIRE(WrapTestDirectSetup(direct, allocator, sources[index], targets[index]));
        ClothSolverState& state = direct.state;
        REQUIRE(cloth_solver::WrapClothLod(state, direct.cloth, static_cast<int32>(sources[index]),
                                           static_cast<int32>(targets[index])));
        const Vec3 x0 = WrapTestBits(0x4068F5C3u, 0x40E30A3Du, 0x40853F7Du);
        const Vec3 x1 = WrapTestBits(0x407147AFu, 0x4107147Bu, 0x3FF51EBAu);
        CHECK(WrapTestSameBits(state.x[3], x0));
        CHECK(WrapTestSameBits(state.p[3], x0));
        CHECK(WrapTestSameBits(state.x[4], x1));
        CHECK(WrapTestSameBits(state.p[4], x1));
        CHECK(WrapTestSameBits(state.v[3], WrapTestBits(0x3D23D700u, 0x3FAF5C29u, 0x3F051EB8u)));
        CHECK(WrapTestSameBits(state.v[4], WrapTestBits(0xBE75C290u, 0x3FEF5C2Au, 0x3EBD70A5u)));
        CHECK(WrapTestSameBits(state.oldAnimPositions[3],
                               WrapTestBits(0x408B3333u, 0x40EEB852u, 0x409C28F6u)));
        CHECK(WrapTestSameBits(state.oldAnimPositions[4],
                               WrapTestBits(0x406F5C29u, 0x40FC7AE3u, 0x4018F5C3u)));
        // 법선은 보간 합(golden)의 GetSafeNormal이다.
        CHECK(WrapTestSameBits(
            state.oldAnimNormals[3],
            cloth_math::GetSafeNormal(WrapTestBits(0x3E3851ECu, 0x3DF5C290u, 0x3F666667u))));
        CHECK(WrapTestSameBits(
            state.oldAnimNormals[4],
            cloth_math::GetSafeNormal(WrapTestBits(0x3E3851ECu, 0x3D75C290u, 0x3F6B851Fu))));
    }
}

// 얹기 조건(10.5.1절): 없음 LOD, 같은 LOD, 전환 자료가 없는 방향은 거짓이고 상태를 바꾸지 않는다.
TEST(ClothLodWrap_Conditions) {
    SystemAllocator allocator;
    WrapTestDirect direct(allocator);
    REQUIRE(WrapTestDirectSetup(direct, allocator, 0, 1));
    ClothSolverState& state = direct.state;
    CHECK(!cloth_solver::WrapClothLod(state, direct.cloth, ClothNoLod, 1));
    CHECK(!cloth_solver::WrapClothLod(state, direct.cloth, 0, ClothNoLod));
    CHECK(!cloth_solver::WrapClothLod(state, direct.cloth, 1, 1));
    // 1 → 0은 LOD 0의 아래 자료가 필요한데 비어 있다.
    CHECK(!cloth_solver::WrapClothLod(state, direct.cloth, 1, 0));
    // 길이가 새 LOD 정점 수와 다르면 거짓이다.
    REQUIRE(direct.data.lods[1].transitionUpSkinData.TryPopBack());
    CHECK(!cloth_solver::WrapClothLod(state, direct.cloth, 0, 1));
    CHECK(state.x[3] == Vec3(0.0f, 0.0f, 0.0f));
    CHECK(state.oldAnimPositions[4] == Vec3(0.0f, 0.0f, 0.0f));
}

// solver 흐름(10.5.4절): 떨어진 LOD 0에서 1로 바꾸는 delta 0 Step은 reset 없이 얹은 값을 보여 준다.
// 아래 방향(1 → 0)도 같다. 기준 본이 D = 40 옮기면 얹은 값에 남는 몫 10이 더해진다.
TEST(ClothLodWrap_SolverSwitch) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(WrapTestCloth(data, allocator, 2, true));
    const int32 firsts[] = {0, 1};
    const double moves[] = {0.0, 40.0};
    for (const int32 first : firsts) {
        for (const double move : moves) {
            ClothSolver solver(allocator);
            ClothSolverFrame frame = WrapTestFrame();
            Vec3 positions[3];
            Vec3 normals[3];
            REQUIRE(WrapTestFall(solver, data, frame, first, positions, normals));
            CHECK(!(positions[0] == WrapTestTriangle[0]));
            REQUIRE(solver.SetActiveLod(0, 1 - first));
            ClothSolverFrame paused = frame;
            paused.deltaTime = 0.0f;
            paused.componentToWorld.translation = Vec3d(move, 0.0, 0.0);
            REQUIRE(solver.Step(paused));
            const Vec3 shift(static_cast<float>(move * 0.25), 0.0f, 0.0f);
            for (usize j = 0; j < 3; ++j) {
                const usize source = WrapTestSource[j];
                const Vec3 expected = WrapTestExpected(positions[source], normals[source]) + shift;
                CHECK(solver.Positions(0)[j] == expected);
            }
        }
    }
}

// reset 갈래(10.5.1절): 두 단계 건너뛰기, 전환 자료 없음은 reset이라 x = skin(시작 pose)이다. 얹을
// 수 있어도 TeleportAndReset 문맥이면 reset이다(중력 0 진행이라 시작 pose 그대로).
TEST(ClothLodWrap_ResetBranches) {
    SystemAllocator allocator;
    ClothingData three(allocator);
    REQUIRE(WrapTestCloth(three, allocator, 3, true));
    ClothingData bare(allocator);
    REQUIRE(WrapTestCloth(bare, allocator, 2, false));
    Vec3 positions[3];
    Vec3 normals[3];

    ClothSolver skip(allocator);
    ClothSolverFrame frame = WrapTestFrame();
    REQUIRE(WrapTestFall(skip, three, frame, 0, positions, normals));
    REQUIRE(skip.SetActiveLod(0, 2));
    ClothSolverFrame paused = frame;
    paused.deltaTime = 0.0f;
    REQUIRE(skip.Step(paused));
    CHECK(WrapTestIsStartPose(skip));

    ClothSolver empty(allocator);
    REQUIRE(WrapTestFall(empty, bare, frame, 0, positions, normals));
    REQUIRE(empty.SetActiveLod(0, 1));
    REQUIRE(empty.Step(paused));
    CHECK(WrapTestIsStartPose(empty));

    ClothSolver context(allocator);
    REQUIRE(WrapTestFall(context, three, frame, 0, positions, normals));
    REQUIRE(context.SetActiveLod(0, 1));
    ClothSolverFrame reset = frame;
    reset.gravity = Vec3(0.0f, 0.0f, 0.0f);
    reset.teleportMode = ClothTeleportMode::TeleportAndReset;
    REQUIRE(context.Step(reset));
    CHECK(WrapTestIsStartPose(context));
}

// 다음 진행(10.5.7절): delta > 0 Step에서 바꾸면 M의 지난 skin은 맞바꾸기 뒤 L의 지난 skin을 얹은
// 값이고 animVelocities = (skin − 얹은 old) / dt다(얹기가 맞바꾸기 앞이면 old가 덮인다).
TEST(ClothLodWrap_NextStepOldSkin) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(WrapTestCloth(data, allocator, 2, true));
    ClothSolver solver(allocator);
    const ClothSolverFrame frame = WrapTestFrame();
    Vec3 positions[3];
    Vec3 normals[3];
    REQUIRE(WrapTestFall(solver, data, frame, 0, positions, normals));
    REQUIRE(solver.SetActiveLod(0, 1));
    REQUIRE(solver.Step(frame));
    const ClothSolverState& state = ClothSolverTestAccess::State(solver);
    const uint32 from = state.cloths[0].lods[0].offset;
    const uint32 to = state.cloths[0].lods[1].offset;
    for (usize j = 0; j < 3; ++j) {
        const usize source = from + WrapTestSource[j];
        CHECK(state.oldAnimPositions[source] == WrapTestTriangle[WrapTestSource[j]]);
        const Vec3 expected =
            WrapTestExpected(state.oldAnimPositions[source], state.oldAnimNormals[source]);
        CHECK(WrapTestSameBits(state.oldAnimPositions[to + j], expected));
        const Vec3 velocity =
            (state.animPositions[to + j] - state.oldAnimPositions[to + j]) / WrapTestDelta;
        CHECK(WrapTestSameBits(state.animVelocities[to + j], velocity));
        CHECK(!(state.animVelocities[to + j] == Vec3(0.0f, 0.0f, 0.0f)));
    }
}

// teleport(reset 아님)와 LOD 전환이 같은 Step(10.5.7절): 얹은 뒤 teleport 갈래가 입자를 기준 공간과
// 함께 모두 옮긴다(관성 비율이 남기는 몫 10이 아니라 40). teleport 표지는 진행 Step만 세우므로
// (10.2.2절) delta > 0이고, 같은 진행을 옮기지 않은 대조 solver와 비교한다.
TEST(ClothLodWrap_TeleportSwitch) {
    constexpr float tolerance = 1.0e-3f;
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(WrapTestCloth(data, allocator, 2, true));
    const ClothSolverFrame frame = WrapTestFrame();
    Vec3 positions[3];
    Vec3 normals[3];
    ClothSolver moved(allocator);
    ClothSolver still(allocator);
    REQUIRE(WrapTestFall(moved, data, frame, 0, positions, normals));
    REQUIRE(WrapTestFall(still, data, frame, 0, positions, normals));
    REQUIRE(moved.SetActiveLod(0, 1));
    REQUIRE(still.SetActiveLod(0, 1));
    ClothSolverFrame teleport = frame;
    teleport.componentToWorld.translation = Vec3d(40.0, 0.0, 0.0);
    teleport.teleportMode = ClothTeleportMode::Teleport;
    REQUIRE(moved.Step(teleport));
    REQUIRE(still.Step(frame));
    for (usize j = 0; j < 3; ++j) {
        CHECK(WrapTestNear(moved.Positions(0)[j], still.Positions(0)[j] + Vec3(40.0f, 0.0f, 0.0f),
                           tolerance));
    }
}

// 첫 활성화(10.5.7절): 없음 LOD를 진행한 뒤 M을 켜면 얹지 않고 reset이다(x = skin).
TEST(ClothLodWrap_FirstActivation) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(WrapTestCloth(data, allocator, 2, true));
    ClothSolver solver(allocator);
    const ClothSolverFrame frame = WrapTestFrame();
    Vec3 positions[3];
    Vec3 normals[3];
    REQUIRE(WrapTestFall(solver, data, frame, 0, positions, normals));
    REQUIRE(solver.SetActiveLod(0, ClothNoLod));
    REQUIRE(solver.Step(frame));
    REQUIRE(solver.SetActiveLod(0, 1));
    ClothSolverFrame paused = frame;
    paused.deltaTime = 0.0f;
    REQUIRE(solver.Step(paused));
    CHECK(WrapTestIsStartPose(solver));
}

// 결정성: 얹기를 낀 같은 진행 두 번이 같은 bit다.
TEST(ClothLodWrap_Deterministic) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(WrapTestCloth(data, allocator, 2, true));
    Vec3 results[2][3];
    for (usize run = 0; run < 2; ++run) {
        ClothSolver solver(allocator);
        ClothSolverFrame frame = WrapTestFrame();
        Vec3 positions[3];
        Vec3 normals[3];
        REQUIRE(WrapTestFall(solver, data, frame, 0, positions, normals));
        REQUIRE(solver.SetActiveLod(0, 1));
        REQUIRE(solver.Step(frame));
        REQUIRE(solver.Step(frame));
        for (usize i = 0; i < 3; ++i) {
            results[run][i] = solver.Positions(0)[i];
        }
    }

    for (usize i = 0; i < 3; ++i) {
        CHECK(results[0][i] == results[1][i]);
    }
}

} // namespace cloth_lod_wrap_tests_file
