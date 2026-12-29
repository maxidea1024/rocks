#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/WeightedAliasTable.h>
#include <Mesh/Common/MeshAliasTableData.h>
#include <TestSupport/Test.h>

#include "EnginePlumePortRandomReference.h"
#include "EnginePlumeSkeletalMeshSurfaceScene.h"

// PU8g4c SkeletalMesh 삼각형·정점 난수 함수 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.12절 "난수·분포" — PUD358, 9.21.6절 "필터 모드"):
// 결정·비결정 RandomInfo로 필터 셋 × 면적 둘의 고르기 차례(무게중심도 RandomInfo 난수 — UE는
// 비결정 stream, PUD368 (k)), 면적 가중 분포(LOD 표 {1, 3, 2, 2} — χ²), 영역 사이 표(넓이 2:6),
// 섹션 균등 분포(UE 분포 — 섹션마다 같은 확률, 삼각형 0 섹션은 −1 — PUD368 (v)), 정점 고르기,
// 정점 창 없음·빈 영역 −1. 기대 차례는 검증된 난수 기반(RefRandom)으로 시험 안에서 다시 센다.
namespace engine_plume_skeletal_mesh_random_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_port_vm_test;
using namespace rocks::engine_plume_skeletal_mesh_test;
namespace names = rocks::skeletal_mesh_port;

constexpr int32 Rows = 64;
constexpr int32 DistributionRows = 10000;
// χ² 문턱값(p = 0.001)이다 — 자유도 3·4.
constexpr double ChiSquare3 = 16.266;
constexpr double ChiSquare4 = 18.467;
// Coord 출력 칸: BaryCoord 0–2, Tri 3.
constexpr uint32 TriangleSlot = 3;

constexpr int32 OnlyA[] = {RegionA};
constexpr int32 OnlyB[] = {RegionB};
constexpr int32 BothRegions[] = {RegionA, RegionB};
constexpr int32 OnlyEmpty[] = {RegionEmpty};
// 섹션 S0·S1·S2의 첫 삼각형과 삼각형 수다(장면 메시).
constexpr int32 SectionFirst[] = {0, 1, 1};
constexpr int32 SectionTriangles[] = {1, 0, 3};

SurfaceOptions WithRegions(Span<const int32> regions, bool areaWeighted = false,
                           bool lodTable = true) noexcept {
    SurfaceOptions options;
    options.regions = regions;
    options.areaWeighted = areaWeighted;
    options.lodTable = lodTable;
    return options;
}

int32 PickSpan(RefRandom& random, Span<const float> probabilities,
               Span<const int32> aliases) noexcept {
    const float r1 = random.Rand();
    const float r0 = random.Rand();
    return math::PickWeightedAlias(probabilities, aliases, r0, r1);
}

// 영역 하나의 삼각형이다(면적 가중이면 영역 표 — 빈 표는 −1·난수 없음, 아니면 균등 — 빈 목록은
// −1·난수 없음).
int32 RefRegionTriangle(RefRandom& random, const SkeletalMeshSurface& surface, int32 region,
                        bool areaWeighted) noexcept {
    const SkeletalMeshRegionSampling& value =
        surface.data.samplingRegions[static_cast<usize>(region)];
    if (areaWeighted) {
        if (value.areaWeighted.probabilities.IsEmpty()) {
            return -1;
        }

        return value.triangles[static_cast<usize>(random.PickTable(value.areaWeighted))];
    }

    const int32 count = static_cast<int32>(value.triangles.Size());
    if (count == 0) {
        return -1;
    }

    return value.triangles[static_cast<usize>(random.RandRange(0, count - 1))];
}

// 필터 모드의 삼각형이다(9.21.6절 "필터 모드" — UE RandomTriIndex<Filter, Area>).
int32 RefFilteredTriangle(RefRandom& random, const SkeletalMeshSurface& surface) noexcept {
    const SkeletalMeshPortInstanceData& state = surface.scene.state;
    const usize regions = state.samplingRegions.Size();
    if (regions == 1) {
        return RefRegionTriangle(random, surface, state.samplingRegions[0], state.areaWeighted);
    }

    if (regions > 1) {
        int32 slot = 0;
        if (state.areaWeighted) {
            slot = PickSpan(random, state.regionTable.Probabilities(), state.regionTable.Aliases());
        } else {
            slot = random.RandRange(0, static_cast<int32>(regions) - 1);
        }

        return RefRegionTriangle(random, surface, state.samplingRegions[static_cast<usize>(slot)],
                                 state.areaWeighted);
    }

    if (state.areaWeighted) {
        return random.PickTable(surface.data.lods[0].areaWeightedSampling);
    }

    const int32 section = random.RandRange(0, 2);
    if (SectionTriangles[section] == 0) {
        return -1;
    }

    return SectionFirst[section] + random.RandRange(0, SectionTriangles[section] - 1);
}

// 필터 모드의 정점이다(UE RandomFilteredVertIndex<Filter>).
int32 RefFilteredVertex(RefRandom& random, const SkeletalMeshSurface& surface) noexcept {
    const SkeletalMeshPortInstanceData& state = surface.scene.state;
    const usize regions = state.samplingRegions.Size();
    if (regions == 0) {
        return random.RandRange(0, static_cast<int32>(SurfaceVertexCount) - 1);
    }

    usize slot = 0;
    if (regions > 1) {
        slot = static_cast<usize>(random.RandRange(0, static_cast<int32>(regions) - 1));
    }

    const SkeletalMeshRegionSampling& value =
        surface.data.samplingRegions[static_cast<usize>(state.samplingRegions[slot])];
    const int32 count = static_cast<int32>(value.vertices.Size());
    if (count == 0) {
        return -1;
    }

    return value.vertices[static_cast<usize>(random.RandRange(0, count - 1))];
}

// 행마다 Coord(Tri·BaryCoord)가 기대와 bit까지 같은지다.
template <typename Expected>
bool CoordRowsMatch(const PortVmResult& result, int32 rows, int32 seed3,
                    Expected expected) noexcept {
    if (!result.ran) {
        return false;
    }

    for (int32 row = 0; row < rows; ++row) {
        RefRandom random(RowInfo(row, seed3), row, result.site);
        const int32 triangle = expected(random);
        const Vec3 bary = random.Bary();
        const Vec3 actual = result.Vec(row, 0);
        if (result.Int(row, TriangleSlot) != triangle || FloatBits(actual.x) != FloatBits(bary.x) ||
            FloatBits(actual.y) != FloatBits(bary.y) || FloatBits(actual.z) != FloatBits(bary.z)) {
            return false;
        }
    }

    return true;
}

struct ModeCase {
    SurfaceOptions options;
};

// 필터 셋 × 면적 둘(영역 없음 면적 = LOD 표 있음)이다.
const ModeCase ModeCases[] = {
    {WithRegions({}, false, false)},
    {WithRegions({}, false, true)},
    {WithRegions(Span<const int32>(OnlyB), false)},
    {WithRegions(Span<const int32>(OnlyB), true)},
    {WithRegions(Span<const int32>(BothRegions), false)},
    {WithRegions(Span<const int32>(BothRegions), true)},
};

// RandomTriCoord·RandomFilteredTriangle: 필터 고르기 다음 무게중심(둘 다 RandomInfo 난수 — 결정
// seed면 실행마다 같은 값).
TEST(EnginePlumeSkeletalMeshRandom_TriCoord) {
    for (const ModeCase& item : ModeCases) {
        SkeletalMeshSurface surface(item.options);
        REQUIRE(surface.ready);
        for (const StringView function : {names::RandomTriCoord, names::RandomFilteredTriangle}) {
            for (const int32 seed3 : Seed3s) {
                const Array<uint32> inputs = InfoInputs(Rows, seed3);
                const PortVmResult result = surface.Run(function, inputs.View(), Rows);
                CHECK(CoordRowsMatch(result, Rows, seed3, [&surface](RefRandom& random) noexcept {
                    return RefFilteredTriangle(random, surface);
                }));
            }
        }

        const Array<uint32> inputs = InfoInputs(Rows, DeterministicSeed3);
        const PortVmResult first = surface.Run(names::RandomTriCoord, inputs.View(), Rows);
        const PortVmResult second = surface.Run(names::RandomTriCoord, inputs.View(), Rows);
        REQUIRE((first.ran && second.ran));
        for (usize index = 0; index < first.bits.Size(); ++index) {
            CHECK(first.bits[index] == second.bits[index]);
        }
    }
}

// RandomTriangle은 필터와 무관하다: LOD 표가 있으면 그 표, 없으면 RandRange(0, 3)(섹션 무시).
TEST(EnginePlumeSkeletalMeshRandom_Triangle) {
    for (const bool lodTable : {false, true}) {
        SkeletalMeshSurface surface(WithRegions(Span<const int32>(OnlyA), false, lodTable));
        REQUIRE(surface.ready);
        const MeshAliasTableData& table = surface.data.lods[0].areaWeightedSampling;
        for (const int32 seed3 : Seed3s) {
            const Array<uint32> inputs = InfoInputs(Rows, seed3);
            CHECK(CoordRowsMatch(surface.Run(names::RandomTriangle, inputs.View(), Rows), Rows,
                                 seed3, [&table, lodTable](RefRandom& random) noexcept {
                                     return lodTable
                                                ? random.PickTable(table)
                                                : random.RandRange(0, SurfaceTriangleCount - 1);
                                 }));
        }
    }
}

// RandomVertex: RandRange(0, 7). RandomFilteredVertex: 영역 없음 균등, 하나 = 영역 정점, 여럿 =
// 영역 균등 다음 정점 균등.
TEST(EnginePlumeSkeletalMeshRandom_Vertex) {
    for (const ModeCase& item : ModeCases) {
        SkeletalMeshSurface surface(item.options);
        REQUIRE(surface.ready);
        for (const int32 seed3 : Seed3s) {
            const Array<uint32> inputs = InfoInputs(Rows, seed3);
            CHECK(IntRowsMatch(surface.Run(names::RandomVertex, inputs.View(), Rows), Rows, seed3,
                               [](int32, RefRandom& random) noexcept {
                                   return random.RandRange(
                                       0, static_cast<int32>(SurfaceVertexCount) - 1);
                               }));
            CHECK(IntRowsMatch(surface.Run(names::RandomFilteredVertex, inputs.View(), Rows), Rows,
                               seed3, [&surface](int32, RefRandom& random) noexcept {
                                   return RefFilteredVertex(random, surface);
                               }));
        }
    }
}

// 정점 창이 없으면 고르기는 −1·무게중심 0이고 난수를 쓰지 않는다. 빈 영역(방어 — 초기화가 막는
// 길)은 −1이고 삼각형 고르기는 무게중심을 첫 난수로 뽑는다.
TEST(EnginePlumeSkeletalMeshRandom_NothingToPick) {
    SurfaceOptions options;
    options.vertices = false;
    SkeletalMeshSurface bare(options);
    REQUIRE(bare.ready);
    const Array<uint32> inputs = InfoInputs(Rows, DeterministicSeed3);
    for (const StringView function :
         {names::RandomTriCoord, names::RandomFilteredTriangle, names::RandomTriangle}) {
        const PortVmResult result = bare.Run(function, inputs.View(), Rows);
        REQUIRE(result.ran);
        for (int32 row = 0; row < Rows; ++row) {
            CHECK(result.Int(row, TriangleSlot) == -1);
            CHECK((result.Float(row, 0) == 0.0f && result.Float(row, 1) == 0.0f &&
                   result.Float(row, 2) == 0.0f));
        }
    }

    for (const StringView function : {names::RandomVertex, names::RandomFilteredVertex}) {
        CHECK(IntRowsMatch(bare.Run(function, inputs.View(), Rows), Rows, DeterministicSeed3,
                           [](int32, RefRandom&) noexcept { return -1; }));
    }

    for (const bool areaWeighted : {false, true}) {
        SkeletalMeshSurface empty(WithRegions(Span<const int32>(OnlyEmpty), areaWeighted));
        REQUIRE(empty.ready);
        CHECK(CoordRowsMatch(empty.Run(names::RandomFilteredTriangle, inputs.View(), Rows), Rows,
                             DeterministicSeed3, [](RefRandom&) noexcept { return -1; }));
        CHECK(IntRowsMatch(empty.Run(names::RandomFilteredVertex, inputs.View(), Rows), Rows,
                           DeterministicSeed3, [](int32, RefRandom&) noexcept { return -1; }));
    }
}

// 행마다 Tri를 세어 χ²로 본다(categories − 1 = −1 칸).
bool DistributionMatches(const PortVmResult& result, const double* weights, uint32 categories,
                         bool countMissing, double limit) noexcept {
    if (!result.ran) {
        return false;
    }

    uint32 counts[8] = {};
    for (int32 row = 0; row < DistributionRows; ++row) {
        const int32 triangle = result.Int(row, TriangleSlot);
        if (triangle == -1 && countMissing) {
            ++counts[categories - 1];
            continue;
        }

        if (triangle < 0 || triangle >= SurfaceTriangleCount) {
            return false;
        }

        ++counts[triangle];
    }

    return ChiSquare(counts, weights, categories, DistributionRows) < limit;
}

// 분포(비결정 난수 10000행, χ² p = 0.001): LOD 표 {1, 3, 2, 2}, 영역 사이 표(A 2 : B 6 — B 안 {1,
// 3, 2}), 섹션 균등(섹션마다 1/3 — 삼각형 0 섹션은 −1, S2 안 균등).
TEST(EnginePlumeSkeletalMeshRandom_Distribution) {
    const Array<uint32> inputs = InfoInputs(DistributionRows, NondeterministicSeed3);
    SkeletalMeshSurface table;
    REQUIRE(table.ready);
    const double tableWeights[] = {1.0, 3.0, 2.0, 2.0};
    CHECK(DistributionMatches(table.Run(names::RandomTriCoord, inputs.View(), DistributionRows),
                              tableWeights, 4, false, ChiSquare3));

    SkeletalMeshSurface regions(WithRegions(Span<const int32>(BothRegions), true));
    REQUIRE(regions.ready);
    const double regionWeights[] = {2.0, 1.0, 3.0, 2.0};
    CHECK(DistributionMatches(regions.Run(names::RandomTriCoord, inputs.View(), DistributionRows),
                              regionWeights, 4, false, ChiSquare3));

    SkeletalMeshSurface sections(WithRegions({}, false, false));
    REQUIRE(sections.ready);
    const double sectionWeights[] = {3.0, 1.0, 1.0, 1.0, 3.0};
    CHECK(DistributionMatches(sections.Run(names::RandomTriCoord, inputs.View(), DistributionRows),
                              sectionWeights, 5, true, ChiSquare4));

    // 삼각형 균등(UE가 아닌 식 — 각 1/4)과는 다르다.
    const double uniform[] = {1.0, 1.0, 1.0, 1.0, 0.0001};
    CHECK(!DistributionMatches(sections.Run(names::RandomTriCoord, inputs.View(), DistributionRows),
                               uniform, 5, true, ChiSquare4));
}

} // namespace engine_plume_skeletal_mesh_random_tests_file
