#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/WeightedAliasTable.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <PlumeVm/PlumeVmExecution.h>
#include <TestSupport/Test.h>

#include "../Private/PlumePortRandInfo.h"
#include "../Private/PlumePortRandom.h"
#include "EnginePlumeStaticMeshScene.h"

// PU8g3b StaticMesh 난수 함수 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.20.10-Pu8g3EditorTestsDecisions.ko.md "함수 golden" — PUD358, 9.20.6절 난수·9.20.7절 고르기).
// 기대값은 검증된 난수 기반(PlumePortDeterministicRand3·PlumeVmRandom01·PlumePortRandRange·
// PlumePortBarycentric·PickWeightedAlias)과 9.20.7절 고르기 차례로 시험 안에서 다시 세며, 결정
// 난수는 행 카운터(실행마다 0부터, 부를 때마다 하나), 비결정 난수는 Random01(행, 호출 site + stream
// × 2²⁰) 이다. 면적 가중 분포는 χ²(p = 0.001)로 본다. 무리 섹션은 한 번만 찾는다(UE 두 번 —
// PUD349).
namespace engine_plume_static_mesh_random_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_static_mesh_test;
namespace names = rocks::static_mesh_port;

constexpr int32 Rows = 64;
constexpr int32 DistributionRows = 10000;
constexpr int32 DeterministicSeed3 = 3;
constexpr int32 NondeterministicSeed3 = -1;
// 외부 함수 Random01의 stream이 site 위 bit를 차지한다(PlumeVmExternalContext::Random01).
constexpr uint32 StreamShift = 20;
// χ² 문턱값(p = 0.001)이다 — 자유도 1·2·5·17.
constexpr double ChiSquare1 = 10.828;
constexpr double ChiSquare2 = 13.816;
constexpr double ChiSquare5 = 20.515;
constexpr double ChiSquare17 = 40.790;

constexpr int32 FilterSlot0[] = {0};
// 슬롯 필터 [0]의 무리다(섹션 차례 — 삼각형 0 섹션 S2는 빠진다).
constexpr int32 FilteredSections[] = {0, 4};
constexpr int32 UnfilteredSections[] = {1, 3};
constexpr int32 AllSections[] = {0, 1, 3, 4};
// RandomSectionTriangle·옛 RandomTriCoordOnSection의 섹션 입력이다(행마다 차례로 — 범위 밖 clamp).
constexpr int32 SectionInputs[] = {-1, 0, 1, 2, 3, 4, 9};
constexpr int32 DeprecatedSectionInputs[] = {0, 3, 2, 8, -4};
// 소켓 필터 "grip"의 나머지 무리다.
constexpr int32 UnfilteredSockets[] = {0, 2};

// 행마다 다른 RandomInfo다(결정 난수가 행마다 다른 값을 내게).
PlumePortRandInfo RowInfo(int32 row, int32 seed3) noexcept {
    return PlumePortRandInfo{row * 31 + 5, 7 - row * 3, seed3};
}

int32 ClampTo(int32 value, int32 count) noexcept {
    return value < 0 ? 0 : value >= count ? count - 1 : value;
}

// 한 행의 난수 차례 기준이다(PlumePortRandom과 같은 차례 — 9.20.6절).
struct RefRandom {
    RefRandom(const PlumePortRandInfo& value, int32 rowIndex, uint32 callSite) noexcept
        : info(value), row(static_cast<uint32>(rowIndex)), site(callSite) {
    }

    bool Deterministic() const noexcept {
        return info.seed3 != NondeterministicSeed3;
    }

    float Next() noexcept {
        // 시험 장면의 실행 seed는 0이다.
        const float value = PlumeVmRandom01(0, row, site + (stream << StreamShift));
        ++stream;
        return value;
    }

    Vec3 Rand3() noexcept {
        if (Deterministic()) {
            return PlumePortDeterministicRand3(info, counter++);
        }

        const float x = Next();
        const float y = Next();
        return Vec3(x, y, Next());
    }

    Vec2 Rand2() noexcept {
        if (Deterministic()) {
            const Vec3 value = Rand3();
            return Vec2(value.x, value.y);
        }

        const float x = Next();
        return Vec2(x, Next());
    }

    float Rand() noexcept {
        return Deterministic() ? Rand3().x : Next();
    }

    int32 RandRange(int32 min, int32 max) noexcept {
        return PlumePortRandRange(Rand(), min, max);
    }

    Vec3 Bary() noexcept {
        return PlumePortBarycentric(Rand2());
    }

    // 비교 난수 r1을 먼저, 칸 난수 r0를 다음에 뽑는다(PUD356).
    int32 PickTable(const MeshAliasTableData& table) noexcept {
        const float r1 = Rand();
        const float r0 = Rand();
        return math::PickWeightedAlias(table.probabilities.View(), table.aliases.View(), r0, r1);
    }

    PlumePortRandInfo info;
    uint32 row = 0;
    uint32 site = 0;
    int32 counter = 0;
    uint32 stream = 0;
};

struct RefSample {
    int32 triangle = 0;
    Vec3 bary;
};

// 시험 메시와 인스턴스 칸이다.
struct RandomScene {
    explicit RandomScene(bool areaWeighted, Span<const int32> slots = {},
                         Span<const String> filters = {}, bool withLod = true) noexcept
        : mesh(areaWeighted), state(mesh, slots, filters, withLod) {
    }

    bool Ready() const noexcept {
        return mesh.ready && state.ready;
    }

    const StaticMeshRenderLod& Lod() const noexcept {
        return mesh.mesh.renderData.lods[0];
    }

    SceneVmResult Run(StringView function, const Array<uint32>& inputs, int32 rows) noexcept {
        return RunSceneFunction(state, function, inputs.View(), rows);
    }

    StaticMeshScene mesh;
    StaticMeshSceneState state;
};

// rows 행의 RandomInfo 입력이다. extra가 있으면 행마다 int 하나(extra[row % 수])를 뒤에 붙인다.
Array<uint32> InfoInputs(int32 rows, int32 seed3, Span<const int32> extra = {}) noexcept {
    Array<uint32> inputs(SceneAllocator());
    for (int32 row = 0; row < rows; ++row) {
        const PlumePortRandInfo info = RowInfo(row, seed3);
        bool pushed = inputs.TryPushBack(static_cast<uint32>(info.seed1)) &&
                      inputs.TryPushBack(static_cast<uint32>(info.seed2)) &&
                      inputs.TryPushBack(static_cast<uint32>(info.seed3));
        if (!extra.IsEmpty()) {
            pushed = pushed && inputs.TryPushBack(static_cast<uint32>(
                                   extra[static_cast<usize>(row) % extra.Size()]));
        }

        plume_hand_test::Need(pushed, "random test inputs ran out of memory");
    }

    return inputs;
}

// 입력 없는 rows 행이다(옛 함수).
Array<uint32> NoInputs() noexcept {
    return Array<uint32>(SceneAllocator());
}

// 행마다 출력 0이 expected(row, random)인지다.
template <typename Expected>
bool IntRowsMatch(const SceneVmResult& result, int32 rows, int32 seed3,
                  Expected expected) noexcept {
    if (!result.ran) {
        return false;
    }

    for (int32 row = 0; row < rows; ++row) {
        RefRandom random(RowInfo(row, seed3), row, result.site);
        if (result.Int(row, 0) != expected(row, random)) {
            return false;
        }
    }

    return true;
}

// 행마다 삼각형(int 칸 triangleSlot)·무게중심(float 칸 baryFirst부터)이 기대와 bit까지 같은지다.
template <typename Expected>
bool SampleRowsMatch(const SceneVmResult& result, int32 rows, const PlumePortRandInfo* fixedInfo,
                     int32 seed3, uint32 triangleSlot, uint32 baryFirst,
                     Expected expected) noexcept {
    if (!result.ran) {
        return false;
    }

    for (int32 row = 0; row < rows; ++row) {
        RefRandom random(fixedInfo != nullptr ? *fixedInfo : RowInfo(row, seed3), row, result.site);
        const RefSample sample = expected(row, random);
        const Vec3 bary = result.Vec(row, baryFirst);
        if (result.Int(row, triangleSlot) != sample.triangle ||
            FloatBits(bary.x) != FloatBits(sample.bary.x) ||
            FloatBits(bary.y) != FloatBits(sample.bary.y) ||
            FloatBits(bary.z) != FloatBits(sample.bary.z)) {
            return false;
        }
    }

    return true;
}

int32 FirstTriangle(const StaticMeshRenderLod& lod, int32 section) noexcept {
    return static_cast<int32>(lod.sections[static_cast<usize>(section)].firstIndex / 3);
}

int32 SectionTriangles(const StaticMeshRenderLod& lod, int32 section) noexcept {
    return static_cast<int32>(lod.sections[static_cast<usize>(section)].triangleCount);
}

// 면적 표로 섹션 안 삼각형이다(표가 비면 0, 난수를 쓰지 않음).
int32 RefAreaSectionTriangle(RefRandom& random, const StaticMeshRenderLod& lod,
                             int32 section) noexcept {
    const MeshAliasTableData& table =
        lod.areaWeightedSampling.sectionTriangles[static_cast<usize>(section)];
    if (table.probabilities.IsEmpty()) {
        return 0;
    }

    return FirstTriangle(lod, section) + random.PickTable(table);
}

// 무리 섹션 alias 표다(섹션 넓이 합 — 9.20.8절 포트의 섹션 정보).
struct RefGroup {
    RefGroup(const StaticMeshRenderLod& lod, Span<const int32> list) noexcept
        : sections(list), table(SceneAllocator()) {
        Array<float> weights(SceneAllocator());
        for (const int32 section : list) {
            plume_hand_test::Need(
                weights
                    .TryPushBack(
                        lod.areaWeightedSampling.sectionTriangles.IsEmpty()
                            ? 1.0f
                            : lod.areaWeightedSampling.sectionTriangles[static_cast<usize>(section)]
                                  .totalWeight)
                    .IsOk(),
                "random test group weights ran out of memory");
        }

        plume_hand_test::Need(table.Build(weights.View()).IsOk(),
                              "random test group table failed to build");
    }

    int32 Count() const noexcept {
        return static_cast<int32>(sections.Size());
    }

    // 면적 가중 고르기: 칸 하나(Rand × 수) → 확률 비교(Rand) → 그 차례의 섹션(한 번 찾음).
    int32 AreaPick(RefRandom& random) const noexcept {
        const int32 picked =
            ClampTo(static_cast<int32>(random.Rand() * static_cast<float>(Count())), Count());
        const int32 index = random.Rand() < table.Probabilities()[static_cast<usize>(picked)]
                                ? picked
                                : table.Aliases()[static_cast<usize>(picked)];
        return sections[static_cast<usize>(ClampTo(index, Count()))];
    }

    Span<const int32> sections;
    math::WeightedAliasTable table;
};

// 무리에서 삼각형이다(무리가 비면 0, 난수를 쓰지 않음).
int32 RefGroupTriangle(RefRandom& random, const StaticMeshRenderLod& lod, const RefGroup& group,
                       bool areaWeighted) noexcept {
    if (group.Count() == 0) {
        return 0;
    }

    if (areaWeighted) {
        return RefAreaSectionTriangle(random, lod, group.AreaPick(random));
    }

    const int32 picked = ClampTo(
        static_cast<int32>(random.Rand() * static_cast<float>(group.Count())), group.Count());
    const int32 section = group.sections[static_cast<usize>(picked)];
    return FirstTriangle(lod, section) +
           static_cast<int32>(random.Rand() * static_cast<float>(SectionTriangles(lod, section)));
}

// 무리에서 섹션이다(무리가 비면 0).
int32 RefGroupSection(RefRandom& random, const RefGroup& group, bool areaWeighted) noexcept {
    if (group.Count() == 0) {
        return 0;
    }

    if (areaWeighted) {
        return group.AreaPick(random);
    }

    return group.sections[static_cast<usize>(random.RandRange(0, group.Count() - 1))];
}

// 메시 전체에서 삼각형이다(면적 가중이면 섹션 표 → 섹션 안 표).
int32 RefMeshTriangle(RefRandom& random, const StaticMeshRenderLod& lod, bool areaWeighted,
                      int32 triangles) noexcept {
    if (areaWeighted) {
        const MeshAliasTableData& sections = lod.areaWeightedSampling.sections;
        const int32 section = sections.probabilities.IsEmpty() ? 0 : random.PickTable(sections);
        return RefAreaSectionTriangle(random, lod, section);
    }

    return random.RandRange(0, triangles - 1 > 0 ? triangles - 1 : 0);
}

// 섹션 하나 안 삼각형이다(섹션은 clamp, 섹션이 없으면 0).
int32 RefSectionTriangle(RefRandom& random, const StaticMeshRenderLod& lod, bool areaWeighted,
                         int32 input, int32 sectionCount) noexcept {
    if (sectionCount <= 0) {
        return 0;
    }

    const int32 section = ClampTo(input, sectionCount);
    if (areaWeighted) {
        return RefAreaSectionTriangle(random, lod, section);
    }

    return FirstTriangle(lod, section) +
           static_cast<int32>(random.Rand() * static_cast<float>(SectionTriangles(lod, section)));
}

// χ² 값이다(counts: 칸마다 센 수, weights: 칸마다 기대 비율 — 합으로 나눈다).
double ChiSquare(const uint32* counts, const double* weights, uint32 categories,
                 int32 total) noexcept {
    double weightSum = 0.0;
    for (uint32 index = 0; index < categories; ++index) {
        weightSum += weights[index];
    }

    double value = 0.0;
    for (uint32 index = 0; index < categories; ++index) {
        const double expected = static_cast<double>(total) * weights[index] / weightSum;
        const double difference = static_cast<double>(counts[index]) - expected;
        value += difference * difference / expected;
    }

    return value;
}

constexpr int32 Seed3s[] = {DeterministicSeed3, NondeterministicSeed3};

// 정점: RandRange(0, 정점 수 − 1). 정점이 없으면 0(난수 하나는 쓴다).
TEST(EnginePlumeStaticMeshRandom_Vertex) {
    RandomScene scene(false);
    REQUIRE(scene.Ready());
    for (const int32 seed3 : Seed3s) {
        const Array<uint32> inputs = InfoInputs(Rows, seed3);
        CHECK(IntRowsMatch(scene.Run(names::RandomVertex, inputs, Rows), Rows, seed3,
                           [](int32, RefRandom& random) noexcept {
                               return random.RandRange(0, SceneVertexCount - 1);
                           }));
    }

    RandomScene empty(false, {}, {}, false);
    REQUIRE(empty.Ready());
    const Array<uint32> inputs = InfoInputs(Rows, DeterministicSeed3);
    const SceneVmResult result = empty.Run(names::RandomVertex, inputs, Rows);
    REQUIRE(result.ran);
    for (int32 row = 0; row < Rows; ++row) {
        CHECK(result.Int(row, 0) == 0);
    }
}

// 메시 전체 삼각형: 균등은 RandRange(0, 5), 면적 가중은 섹션 표 → 섹션 안 표, 그 뒤 무게중심.
TEST(EnginePlumeStaticMeshRandom_Triangle) {
    for (const bool areaWeighted : {false, true}) {
        RandomScene scene(areaWeighted);
        REQUIRE(scene.Ready());
        const StaticMeshRenderLod& lod = scene.Lod();
        for (const int32 seed3 : Seed3s) {
            const Array<uint32> inputs = InfoInputs(Rows, seed3);
            CHECK(SampleRowsMatch(scene.Run(names::RandomTriangle, inputs, Rows), Rows, nullptr,
                                  seed3, 0, 1,
                                  [&lod, areaWeighted](int32, RefRandom& random) noexcept {
                                      RefSample sample;
                                      sample.triangle = RefMeshTriangle(random, lod, areaWeighted,
                                                                        SceneTriangleCount);
                                      sample.bary = random.Bary();
                                      return sample;
                                  }));
        }
    }

    // 정점 창이 없으면 균등 삼각형 수가 0이다: 삼각형 0, 무게중심은 둘째 카운터.
    RandomScene empty(false, {}, {}, false);
    REQUIRE(empty.Ready());
    const Array<uint32> inputs = InfoInputs(Rows, DeterministicSeed3);
    CHECK(SampleRowsMatch(empty.Run(names::RandomTriangle, inputs, Rows), Rows, nullptr,
                          DeterministicSeed3, 0, 1, [](int32, RefRandom& random) noexcept {
                              RefSample sample;
                              sample.triangle = random.RandRange(0, 0);
                              sample.bary = random.Bary();
                              return sample;
                          }));
}

// 걸러진·나머지 무리 삼각형(슬롯 필터 [0] — 무리 [S0, S4]·[S1, S3]). 빈 무리는 삼각형 0이고 난수를
// 쓰지 않는다(무게중심이 첫 카운터).
TEST(EnginePlumeStaticMeshRandom_TriangleGroups) {
    for (const bool areaWeighted : {false, true}) {
        RandomScene scene(areaWeighted, Span<const int32>(FilterSlot0));
        REQUIRE(scene.Ready());
        const StaticMeshRenderLod& lod = scene.Lod();
        const RefGroup filtered(lod, Span<const int32>(FilteredSections));
        const RefGroup unfiltered(lod, Span<const int32>(UnfilteredSections));
        const struct {
            StringView function;
            const RefGroup* group;
        } cases[] = {{names::RandomFilteredTriangle, &filtered},
                     {names::RandomUnfilteredTriangle, &unfiltered}};
        for (const auto& item : cases) {
            for (const int32 seed3 : Seed3s) {
                const Array<uint32> inputs = InfoInputs(Rows, seed3);
                const RefGroup& group = *item.group;
                CHECK(SampleRowsMatch(
                    scene.Run(item.function, inputs, Rows), Rows, nullptr, seed3, 0, 1,
                    [&lod, &group, areaWeighted](int32, RefRandom& random) noexcept {
                        RefSample sample;
                        sample.triangle = RefGroupTriangle(random, lod, group, areaWeighted);
                        sample.bary = random.Bary();
                        return sample;
                    }));
            }
        }

        constexpr int32 NoSlot[] = {7};
        RandomScene empty(areaWeighted, Span<const int32>(NoSlot));
        REQUIRE(empty.Ready());
        const Array<uint32> inputs = InfoInputs(Rows, DeterministicSeed3);
        CHECK(SampleRowsMatch(empty.Run(names::RandomFilteredTriangle, inputs, Rows), Rows, nullptr,
                              DeterministicSeed3, 0, 1, [](int32, RefRandom& random) noexcept {
                                  RefSample sample;
                                  sample.bary = random.Bary();
                                  return sample;
                              }));
    }
}

// 섹션 하나 안 삼각형: 섹션은 clamp, 삼각형 0 섹션(S2)은 균등이면 첫 삼각형(난수 하나), 면적
// 가중이면 0(난수 없음). LOD가 없으면 0과 무게중심(첫 카운터)이다(UE null 읽기 — PUD350).
TEST(EnginePlumeStaticMeshRandom_SectionTriangle) {
    for (const bool areaWeighted : {false, true}) {
        RandomScene scene(areaWeighted);
        REQUIRE(scene.Ready());
        const StaticMeshRenderLod& lod = scene.Lod();
        for (const int32 seed3 : Seed3s) {
            const Array<uint32> inputs = InfoInputs(Rows, seed3, Span<const int32>(SectionInputs));
            CHECK(SampleRowsMatch(
                scene.Run(names::RandomSectionTriangle, inputs, Rows), Rows, nullptr, seed3, 0, 1,
                [&lod, areaWeighted](int32 row, RefRandom& random) noexcept {
                    RefSample sample;
                    const int32 input =
                        SectionInputs[static_cast<usize>(row) %
                                      (sizeof(SectionInputs) / sizeof(SectionInputs[0]))];
                    sample.triangle =
                        RefSectionTriangle(random, lod, areaWeighted, input, SceneSectionCount);
                    sample.bary = random.Bary();
                    return sample;
                }));
        }

        RandomScene noLod(areaWeighted);
        REQUIRE(noLod.Ready());
        noLod.state.state.renderLod = nullptr;
        const Array<uint32> inputs =
            InfoInputs(Rows, DeterministicSeed3, Span<const int32>(SectionInputs));
        CHECK(SampleRowsMatch(noLod.Run(names::RandomSectionTriangle, inputs, Rows), Rows, nullptr,
                              DeterministicSeed3, 0, 1, [](int32, RefRandom& random) noexcept {
                                  RefSample sample;
                                  sample.bary = random.Bary();
                                  return sample;
                              }));
    }
}

// 섹션: 전체(균등 RandRange(0, 4) — 삼각형 0 섹션 포함, 면적 가중은 섹션 표)·무리(균등 RandRange,
// 면적 가중은 무리 표 — 차례의 섹션을 한 번만 찾는다).
TEST(EnginePlumeStaticMeshRandom_Sections) {
    for (const bool areaWeighted : {false, true}) {
        RandomScene scene(areaWeighted, Span<const int32>(FilterSlot0));
        REQUIRE(scene.Ready());
        const StaticMeshRenderLod& lod = scene.Lod();
        const RefGroup filtered(lod, Span<const int32>(FilteredSections));
        const RefGroup unfiltered(lod, Span<const int32>(UnfilteredSections));
        for (const int32 seed3 : Seed3s) {
            const Array<uint32> inputs = InfoInputs(Rows, seed3);
            CHECK(IntRowsMatch(scene.Run(names::RandomSection, inputs, Rows), Rows, seed3,
                               [&lod, areaWeighted](int32, RefRandom& random) noexcept {
                                   return areaWeighted
                                              ? random.PickTable(lod.areaWeightedSampling.sections)
                                              : random.RandRange(0, SceneSectionCount - 1);
                               }));
            CHECK(IntRowsMatch(scene.Run(names::RandomFilteredSection, inputs, Rows), Rows, seed3,
                               [&filtered, areaWeighted](int32, RefRandom& random) noexcept {
                                   return RefGroupSection(random, filtered, areaWeighted);
                               }));
            CHECK(IntRowsMatch(scene.Run(names::RandomUnfilteredSection, inputs, Rows), Rows, seed3,
                               [&unfiltered, areaWeighted](int32, RefRandom& random) noexcept {
                                   return RefGroupSection(random, unfiltered, areaWeighted);
                               }));
        }
    }

    // 필터가 없으면 나머지 무리가 비어 0이다.
    RandomScene all(true);
    REQUIRE(all.Ready());
    const Array<uint32> inputs = InfoInputs(Rows, DeterministicSeed3);
    const SceneVmResult result = all.Run(names::RandomUnfilteredSection, inputs, Rows);
    REQUIRE(result.ran);
    for (int32 row = 0; row < Rows; ++row) {
        CHECK(result.Int(row, 0) == 0);
    }

    const RefGroup every(all.Lod(), Span<const int32>(AllSections));
    CHECK(IntRowsMatch(all.Run(names::RandomFilteredSection, inputs, Rows), Rows,
                       DeterministicSeed3, [&every](int32, RefRandom& random) noexcept {
                           return RefGroupSection(random, every, true);
                       }));
}

// 소켓: RandRange(0, 수 − 1)로 고른 차례의 소켓(필터 "grip" — 걸러진 [1], 나머지 [0, 2]). 무리가
// 비면 −1이다.
TEST(EnginePlumeStaticMeshRandom_Sockets) {
    Array<String> filters(SceneAllocator());
    String grip(SceneAllocator());
    REQUIRE((grip.TryAssign("grip") && filters.TryPushBack(Move(grip))));
    RandomScene scene(false, {}, filters.View());
    REQUIRE(scene.Ready());
    for (const int32 seed3 : Seed3s) {
        const Array<uint32> inputs = InfoInputs(Rows, seed3);
        CHECK(IntRowsMatch(scene.Run(names::RandomSocket, inputs, Rows), Rows, seed3,
                           [](int32, RefRandom& random) noexcept {
                               return random.RandRange(0, SceneSocketCount - 1);
                           }));
        CHECK(IntRowsMatch(scene.Run(names::RandomFilteredSocket, inputs, Rows), Rows, seed3,
                           [](int32, RefRandom& random) noexcept {
                               return random.RandRange(0, 0) == 0 ? 1 : -2;
                           }));
        CHECK(IntRowsMatch(scene.Run(names::RandomUnfilteredSocket, inputs, Rows), Rows, seed3,
                           [](int32, RefRandom& random) noexcept {
                               return UnfilteredSockets[random.RandRange(0, 1)];
                           }));
    }

    RandomScene unfilteredOnly(false);
    REQUIRE(unfilteredOnly.Ready());
    const Array<uint32> inputs = InfoInputs(Rows, DeterministicSeed3);
    const SceneVmResult filtered = unfilteredOnly.Run(names::RandomFilteredSocket, inputs, Rows);
    REQUIRE(filtered.ran);
    for (int32 row = 0; row < Rows; ++row) {
        CHECK(filtered.Int(row, 0) == -1);
    }
}

// 옛 난수 함수는 새 함수를 RandomInfo {0, 0, −1}(행 난수)로 부른 것과 같다.
TEST(EnginePlumeStaticMeshRandom_Deprecated) {
    const PlumePortRandInfo rowRandom{0, 0, NondeterministicSeed3};
    for (const bool areaWeighted : {false, true}) {
        RandomScene scene(areaWeighted, Span<const int32>(FilterSlot0));
        REQUIRE(scene.Ready());
        const StaticMeshRenderLod& lod = scene.Lod();
        const Array<uint32> none = NoInputs();
        CHECK(SampleRowsMatch(
            scene.Run(names::DeprecatedRandomTriCoord, none, Rows), Rows, &rowRandom, 0, 3, 0,
            [&lod, areaWeighted](int32, RefRandom& random) noexcept {
                RefSample sample;
                sample.triangle = RefMeshTriangle(random, lod, areaWeighted, SceneTriangleCount);
                sample.bary = random.Bary();
                return sample;
            }));

        Array<uint32> sections(SceneAllocator());
        for (int32 row = 0; row < Rows; ++row) {
            REQUIRE(sections.TryPushBack(static_cast<uint32>(
                DeprecatedSectionInputs[static_cast<usize>(row) %
                                        (sizeof(DeprecatedSectionInputs) /
                                         sizeof(DeprecatedSectionInputs[0]))])));
        }

        CHECK(SampleRowsMatch(
            scene.Run(names::DeprecatedRandomTriCoordOnSection, sections, Rows), Rows, &rowRandom,
            0, 3, 0, [&lod, areaWeighted](int32 row, RefRandom& random) noexcept {
                RefSample sample;
                const int32 input = DeprecatedSectionInputs[static_cast<usize>(row) %
                                                            (sizeof(DeprecatedSectionInputs) /
                                                             sizeof(DeprecatedSectionInputs[0]))];
                sample.triangle =
                    RefSectionTriangle(random, lod, areaWeighted, input, SceneSectionCount);
                sample.bary = random.Bary();
                return sample;
            }));

        const RefGroup filtered(lod, Span<const int32>(FilteredSections));
        const SceneVmResult section = scene.Run(names::DeprecatedRandomSection, none, Rows);
        REQUIRE(section.ran);
        for (int32 row = 0; row < Rows; ++row) {
            RefRandom random(rowRandom, row, section.site);
            CHECK(section.Int(row, 0) == RefGroupSection(random, filtered, areaWeighted));
        }
    }
}

// 행마다 출력 0(int 칸 slot)을 categories 칸으로 센다(목록 밖 값이 있으면 거짓).
bool CountOutputs(const SceneVmResult& result, int32 rows, uint32 slot, const int32* values,
                  uint32 categories, uint32* counts) noexcept {
    if (!result.ran) {
        return false;
    }

    for (int32 row = 0; row < rows; ++row) {
        const int32 value = result.Int(row, slot);
        bool found = false;
        for (uint32 index = 0; index < categories && !found; ++index) {
            if (values[index] == value) {
                ++counts[index];
                found = true;
            }
        }

        if (!found) {
            return false;
        }
    }

    return true;
}

// 분포(비결정 난수 10000행, χ² p = 0.001): 정점 균등, 섹션 0 안 넓이 1:3, 메시 전체 넓이, 걸러진
// 무리 넓이, 나머지 무리 섹션 넓이(차례 0은 섹션 1 — UE 두 번 찾기면 3, PUD349).
TEST(EnginePlumeStaticMeshRandom_AreaDistribution) {
    RandomScene uniform(false);
    REQUIRE(uniform.Ready());
    {
        const Array<uint32> inputs = InfoInputs(DistributionRows, NondeterministicSeed3);
        int32 values[SceneVertexCount] = {};
        double weights[SceneVertexCount] = {};
        uint32 counts[SceneVertexCount] = {};
        for (uint32 index = 0; index < SceneVertexCount; ++index) {
            values[index] = static_cast<int32>(index);
            weights[index] = 1.0;
        }

        REQUIRE(CountOutputs(uniform.Run(names::RandomVertex, inputs, DistributionRows),
                             DistributionRows, 0, values, SceneVertexCount, counts));
        CHECK(ChiSquare(counts, weights, SceneVertexCount, DistributionRows) < ChiSquare17);
    }

    RandomScene area(true, Span<const int32>(FilterSlot0));
    REQUIRE(area.Ready());
    {
        constexpr int32 Section0[] = {0};
        const Array<uint32> inputs =
            InfoInputs(DistributionRows, NondeterministicSeed3, Span<const int32>(Section0));
        const int32 values[] = {0, 1};
        const double weights[] = {1.0, 3.0};
        uint32 counts[2] = {};
        REQUIRE(CountOutputs(area.Run(names::RandomSectionTriangle, inputs, DistributionRows),
                             DistributionRows, 0, values, 2, counts));
        CHECK(ChiSquare(counts, weights, 2, DistributionRows) < ChiSquare1);
    }

    const Array<uint32> inputs = InfoInputs(DistributionRows, NondeterministicSeed3);
    {
        const int32 values[] = {0, 1, 2, 3, 4, 5};
        const double weights[] = {1.0, 3.0, 0.5, 1.0, 3.0, 0.5};
        uint32 counts[6] = {};
        REQUIRE(CountOutputs(area.Run(names::RandomTriangle, inputs, DistributionRows),
                             DistributionRows, 0, values, 6, counts));
        CHECK(ChiSquare(counts, weights, 6, DistributionRows) < ChiSquare5);
    }

    {
        const int32 values[] = {0, 1, 5};
        const double weights[] = {1.0, 3.0, 0.5};
        uint32 counts[3] = {};
        REQUIRE(CountOutputs(area.Run(names::RandomFilteredTriangle, inputs, DistributionRows),
                             DistributionRows, 0, values, 3, counts));
        CHECK(ChiSquare(counts, weights, 3, DistributionRows) < ChiSquare2);
    }

    {
        const int32 values[] = {1, 3};
        const double weights[] = {0.5, 4.0};
        uint32 counts[2] = {};
        REQUIRE(CountOutputs(area.Run(names::RandomUnfilteredSection, inputs, DistributionRows),
                             DistributionRows, 0, values, 2, counts));
        CHECK((counts[0] > 0 && counts[1] > 0));
        CHECK(ChiSquare(counts, weights, 2, DistributionRows) < ChiSquare1);
    }
}

} // namespace engine_plume_static_mesh_random_tests_file
