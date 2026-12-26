// component를 더할 수 있는 칸 시험이다(Docs/Design/Terrain 7.9.8절 — 에디터 데이터 빌드): 칸 목록과
// 행 우선 순서, 이웃 높이에서 얻은 모서리, 가장 가까운 칸을 고르는 ray, 빗나감, 없는 지형.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <TerrainTools/World/TerrainAddCandidates.h>
#include <TerrainTools/World/TerrainComponentKeys.h>
#include <TerrainTools/World/TerrainComponentOps.h>
#include <TestSupport/Test.h>

#include "TerrainComponentOpsTestSupport.h"

namespace rocks::test::terrain_component_ops::add_candidates_tests_file {

namespace {

constexpr int32 CandidateSide = 3;
// 3 × 3 지형을 둘러싼 칸 수와, 가운데가 빈 때의 칸 수다.
constexpr usize CandidateRing = 16;
constexpr usize CandidateRingAndHole = 17;
constexpr IntVec2 CandidateCenter{1, 1};
constexpr usize CandidateQuads = static_cast<usize>(PartsQuads);

// x로만 오르내리는 높이다: 칸 경계마다 로컬 높이 0과 70을 오간다(quad마다 10 = 1280 / 128).
constexpr usize CandidateWavePeriod = CandidateQuads * 2;
constexpr usize CandidateWaveStep = 1280;
// 물결 가운데 높이와, 위쪽 첫 줄 칸들의 가운데다.
constexpr double CandidateRayHeight = 35.0;
constexpr double CandidateRayY = -3.5;
constexpr double CandidateRayStartX = -10.0;
constexpr double CandidateRayEndX = 30.0;
constexpr double CandidateFirstHitX = 3.5;
constexpr double CandidateSecondHitX = 10.5;
constexpr double CandidateLastHitX = 17.5;
constexpr double CandidateAbove = 1000.0;
constexpr double CandidateTolerance = 1.0e-6;
// 길이가 1이 아닌 방향의 배율이다.
constexpr double CandidateLongDirection = 4.0;
constexpr Guid CandidateMissingTerrain{0x6d697373696e6721ull, 1};

struct CandidateScene {
    TerrainTestLogs logs;
    TerrainTestWorld fixture{WorldKind::Editor, true, true};
    bool ready = fixture.Ready();

    World& GetWorld() noexcept {
        return *fixture.world;
    }
};

double CandidateLocal(uint16 height) noexcept {
    return static_cast<double>(TerrainHeightCodec::ToLocalHeight(height));
}

// 칸의 모서리 자리와 높이가 기대와 같은지다.
bool CandidateIs(const TerrainAddCandidate* cell, IntVec2 key,
                 const uint16 (&heights)[4]) noexcept {
    if (cell == nullptr || !(cell->key == key)) {
        return false;
    }

    for (usize corner = 0; corner < TerrainAddCandidate::CornerCount; ++corner) {
        const int32 x = (key.x + (corner % 2 == 1 ? 1 : 0)) * PartsQuads;
        const int32 y = (key.y + (corner >= 2 ? 1 : 0)) * PartsQuads;
        const Vec3d& place = cell->corners[corner];
        if (place.x != static_cast<double>(x) || place.y != static_cast<double>(y) ||
            place.z != CandidateLocal(heights[corner])) {
            return false;
        }
    }

    return true;
}

// 물결 높이의 3 × 3 지형이다.
Guid CandidateCreateWave(World& world) noexcept {
    const TerrainCreateParams params = PartsParams(CandidateSide, CandidateSide);
    const usize width = static_cast<usize>(params.sizing.VertexCountX());
    Array<uint16> heights(TerrainAllocator());
    if (!heights.TryResize(width * static_cast<usize>(params.sizing.VertexCountY()))) {
        return Guid{};
    }

    for (usize index = 0; index < heights.Size(); ++index) {
        const usize phase = (index % width) % CandidateWavePeriod;
        const usize steps = phase <= CandidateQuads ? phase : CandidateWavePeriod - phase;
        heights[index] =
            static_cast<uint16>(TerrainHeightCodec::DefaultHeight + steps * CandidateWaveStep);
    }

    return PartsCreate(world, params, heights.View());
}

void CandidateHits(const TerrainAddCandidates& candidates, const Vec3d& origin,
                   const Vec3d& direction, IntVec2 key, double distance) noexcept {
    const Optional<TerrainAddCandidateHit> hit = candidates.RayCast(origin, direction);
    REQUIRE(hit.HasValue());
    CHECK(candidates.At(hit->index).key == key);
    CHECK(math::Abs(hit->distance - distance) < CandidateTolerance);
    const Vec3d expected = origin + direction * distance;
    CHECK(math::Abs(hit->position.x - expected.x) < CandidateTolerance);
    CHECK(math::Abs(hit->position.y - expected.y) < CandidateTolerance);
    CHECK(math::Abs(hit->position.z - expected.z) < CandidateTolerance);
}

} // namespace

TEST(TerrainAddCandidates_CellsAndCorners) {
    CandidateScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid guid = PartsCreatePattern(world, CandidateSide, CandidateSide);
    REQUIRE(guid != Guid{});

    TerrainAddCandidates candidates;
    REQUIRE(candidates.Rebuild(world, guid));
    REQUIRE(candidates.Count() == CandidateRing);
    for (usize index = 0; index < candidates.Count(); ++index) {
        const IntVec2 key = candidates.At(index).key;
        CHECK(key.x == -1 || key.y == -1 || key.x == CandidateSide || key.y == CandidateSide);
        CHECK(candidates.Find(key) == &candidates.At(index));
        CHECK(index == 0 || TerrainComponentKeys::Less(candidates.At(index - 1).key, key));
    }

    // 있는 component와 이어지지 않는 칸은 없다.
    CHECK(candidates.Find(CandidateCenter) == nullptr);
    CHECK(candidates.Find(IntVec2{-2, 0}) == nullptr);

    // 대각선 이웃 하나뿐인 칸은 그 모서리 높이로 평평하다.
    const uint16 first = PartsHeight(0, 0);
    CHECK(CandidateIs(candidates.Find(IntVec2{-1, -1}), IntVec2{-1, -1},
                      {first, first, first, first}));
    // 왼쪽 칸은 오른쪽 모서리 둘을 알고 왼쪽 둘은 같은 줄의 값을 잇는다.
    const uint16 below = PartsHeight(0, CandidateQuads);
    CHECK(
        CandidateIs(candidates.Find(IntVec2{-1, 0}), IntVec2{-1, 0}, {first, first, below, below}));

    // 가운데를 지우면 그 칸도 더할 수 있고 네 모서리를 모두 안다.
    const ObjectHandle center[] = {PartsComponent(world, guid, CandidateCenter)};
    TerrainDiscardChangeSink sink;
    REQUIRE(RemoveTerrainComponents(world, guid, center, sink));
    REQUIRE(candidates.Rebuild(world, guid));
    CHECK(candidates.Count() == CandidateRingAndHole);
    CHECK(CandidateIs(candidates.Find(CandidateCenter), CandidateCenter,
                      {PartsHeight(CandidateQuads, CandidateQuads),
                       PartsHeight(CandidateQuads * 2, CandidateQuads),
                       PartsHeight(CandidateQuads, CandidateQuads * 2),
                       PartsHeight(CandidateQuads * 2, CandidateQuads * 2)}));

    candidates.Clear();
    CHECK(candidates.Count() == 0);
    CHECK(candidates.Find(CandidateCenter) == nullptr);
}

TEST(TerrainAddCandidates_NearestHit) {
    CandidateScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid guid = CandidateCreateWave(world);
    REQUIRE(guid != Guid{});
    TerrainAddCandidates candidates;
    REQUIRE(candidates.Rebuild(world, guid));

    // 물결을 옆으로 꿰뚫는 ray는 앞에서 맞은 칸을 고른다(목록 순서와 상관없다).
    CandidateHits(candidates, Vec3d(CandidateRayStartX, CandidateRayY, CandidateRayHeight),
                  Vec3d(1.0, 0.0, 0.0), IntVec2{0, -1}, CandidateFirstHitX - CandidateRayStartX);
    CandidateHits(candidates, Vec3d(CandidateRayEndX, CandidateRayY, CandidateRayHeight),
                  Vec3d(-1.0, 0.0, 0.0), IntVec2{2, -1}, CandidateRayEndX - CandidateLastHitX);

    // 거리는 방향 길이의 배수다. 위에서도 아래에서도 맞는다.
    const double toSurface = CandidateAbove - CandidateRayHeight;
    CandidateHits(candidates, Vec3d(CandidateSecondHitX, CandidateRayY, CandidateAbove),
                  Vec3d(0.0, 0.0, -CandidateLongDirection), IntVec2{1, -1},
                  toSurface / CandidateLongDirection);
    CandidateHits(candidates,
                  Vec3d(CandidateSecondHitX, CandidateRayY, CandidateRayHeight - CandidateAbove),
                  Vec3d(0.0, 0.0, 1.0), IntVec2{1, -1}, CandidateAbove);
}

TEST(TerrainAddCandidates_Misses) {
    CandidateScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid guid = CandidateCreateWave(world);
    REQUIRE(guid != Guid{});
    TerrainAddCandidates candidates;
    const Vec3d down(0.0, 0.0, -1.0);
    const Vec3d aboveCell(CandidateFirstHitX, CandidateRayY, CandidateAbove);
    CHECK(!candidates.RayCast(aboveCell, down).HasValue());
    REQUIRE(candidates.Rebuild(world, guid));
    CHECK(candidates.RayCast(aboveCell, down).HasValue());

    // 있는 component 위, 고리 바깥, 반대 방향, 길이 0인 방향이다.
    CHECK(!candidates.RayCast(Vec3d(CandidateFirstHitX, CandidateFirstHitX, CandidateAbove), down)
               .HasValue());
    CHECK(!candidates.RayCast(Vec3d(-CandidateAbove, CandidateRayY, CandidateAbove), down)
               .HasValue());
    CHECK(!candidates.RayCast(aboveCell, Vec3d(0.0, 0.0, 1.0)).HasValue());
    CHECK(!candidates.RayCast(aboveCell, Vec3d(0.0, 0.0, 0.0)).HasValue());

    // 없는 지형은 NotFound이고 목록이 빈다.
    const auto missing = candidates.Rebuild(world, CandidateMissingTerrain);
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    CHECK(candidates.Count() == 0);
}

} // namespace rocks::test::terrain_component_ops::add_candidates_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
