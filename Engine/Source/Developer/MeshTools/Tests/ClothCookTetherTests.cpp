#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothConfig.h>
#include <Mesh/SkeletalMesh/Clothing/ClothTethers.h>
#include <MeshTools/Clothing/ClothSelfCollisionCook.h>
#include <MeshTools/Clothing/ClothTetherCook.h>
#include <TestSupport/Test.h>
#include "../Private/Clothing/ClothUeAlgo.h"

// 천 쿠킹의 tether·자기 충돌·UE 정렬 옮김 시험이다(Docs/Design/ClothSimulation 8.4·8.5·8.8절).
// 거리는 손 계산 값이고, 정렬·heap 순서는 UE 규칙(선택 정렬 뒤집힘·quicksort·깊이 한도 heap sort,
// 줄어든 거리를 heap에 다시 맞추지 않는 geodesic 큐)을 그대로 따른 golden이다.
using namespace rocks;
namespace cloth_cook_tether_tests_file {

namespace {

constexpr float LengthTolerance = 1.0e-5f;

struct KeyTag {
    int32 key = 0;
    int32 tag = 0;
};

bool KeyLess(const KeyTag& a, const KeyTag& b) noexcept {
    return a.key < b.key;
}

bool Near(float a, float b) noexcept {
    const float difference = a - b;
    return difference <= LengthTolerance && -difference <= LengthTolerance;
}

template <usize Count>
bool AddWeights(Array<ClothTargetWeights>& maps, ClothWeightTarget target,
                const float (&values)[Count]) noexcept {
    ClothTargetWeights map(maps.GetAllocator());
    map.target = target;
    for (const float value : values) {
        if (!map.values.TryPushBack(value)) {
            return false;
        }
    }

    return maps.TryPushBack(Move(map)).IsOk();
}

// 3 × 3 격자(정점 r·3 + c = (c, r, 0)), 칸마다 삼각형 (v00, v10, v11)·(v00, v11, v01)이다.
struct ClothTetherGrid {
    explicit ClothTetherGrid(Allocator& allocator) noexcept
        : positions(allocator), indices(allocator) {
        for (uint32 row = 0; row < 3; ++row) {
            for (uint32 column = 0; column < 3; ++column) {
                (void)positions.TryPushBack(
                    Vec3(static_cast<float>(column), static_cast<float>(row), 0.0f));
            }
        }

        for (uint32 row = 0; row < 2; ++row) {
            for (uint32 column = 0; column < 2; ++column) {
                const uint32 v00 = row * 3 + column;
                for (const uint32 index : {v00, v00 + 1, v00 + 4, v00, v00 + 4, v00 + 3}) {
                    (void)indices.TryPushBack(index);
                }
            }
        }
    }

    Array<Vec3> positions;
    Array<uint32> indices;
};

// dynamic 노드의 tether를 묶음 순서로 모은다.
Array<ClothTether> TethersOf(const ClothTethers& tethers, int32 dynamic,
                             Allocator& allocator) noexcept {
    Array<ClothTether> found(allocator);
    for (const ClothTether& tether : tethers.tethers) {
        if (tether.dynamicIndex == dynamic) {
            (void)found.TryPushBack(tether);
        }
    }

    return found;
}

bool SameTether(const ClothTether& tether, int32 kinematic, int32 dynamic, float length) noexcept {
    return tether.kinematicIndex == kinematic && tether.dynamicIndex == dynamic &&
           Near(tether.referenceLength, length);
}

ClothConfig TetherConfig(bool geodesic) noexcept {
    ClothConfig config;
    config.tetherStiffness = ClothWeightedValue{1.0f, 1.0f};
    config.useGeodesicDistance = geodesic;
    return config;
}

// 중심 동적 노드 0과 고정 잎 k_i(번호 2i)·동적 d_i(번호 2i − 1)의 부채꼴이다. 삼각형 (0, d_i,
// k_i)를 i = 1, 2, 4, 3, 5 차례로 둬 섬 순서가 k1, k2, k4, k3, k5다. 0에서 k_i까지 거리는 2, 1, 2,
// 2, 5다.
struct ClothTetherFan {
    explicit ClothTetherFan(Allocator& allocator) noexcept
        : positions(allocator), indices(allocator), maps(allocator) {
        const Vec3 leaves[5] = {Vec3(2.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f),
                                Vec3(-2.0f, 0.0f, 0.0f), Vec3(0.0f, -2.0f, 0.0f),
                                Vec3(0.0f, 0.0f, 5.0f)};
        (void)positions.TryPushBack(Vec3(0.0f, 0.0f, 0.0f));
        for (const Vec3& leaf : leaves) {
            (void)positions.TryPushBack(Vec3(leaf.x, leaf.y, leaf.z + 1.0f));
            (void)positions.TryPushBack(leaf);
        }

        for (const uint32 leaf : {1u, 2u, 4u, 3u, 5u}) {
            for (const uint32 index : {0u, 2 * leaf - 1, 2 * leaf}) {
                (void)indices.TryPushBack(index);
            }
        }

        (void)AddWeights(maps, ClothWeightTarget::MaxDistance,
                         {1.0f, 1.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f});
    }

    Array<Vec3> positions;
    Array<uint32> indices;
    Array<ClothTargetWeights> maps;
};

} // namespace

TEST(ClothCookTether_UeSortSelectionReversesEqualKeys) {
    KeyTag values[3] = {{1, 0}, {1, 1}, {0, 2}};
    cloth_ue_algo::IntroSort(Span<KeyTag>(values, 3), KeyLess);
    CHECK(values[0].tag == 2);
    CHECK(values[1].tag == 1);
    CHECK(values[2].tag == 0);
}

TEST(ClothCookTether_UeSortQuicksortPath) {
    KeyTag values[9] = {{5, 0}, {3, 1}, {5, 2}, {1, 3}, {3, 4}, {9, 5}, {1, 6}, {5, 7}, {0, 8}};
    cloth_ue_algo::IntroSort(Span<KeyTag>(values, 9), KeyLess);
    const int32 expected[9] = {8, 3, 6, 1, 4, 0, 7, 2, 5};
    for (usize index = 0; index < 9; ++index) {
        CHECK(values[index].tag == expected[index]);
    }
}

TEST(ClothCookTether_UeSortDepthLimitHeapSort) {
    // 깊이 한도 5(⌊ln 20 × 2⌋)를 다 쓰고 남은 구간이 heap sort로 넘어가는 키 20개다(tag = 원래
    // 위치). 기대 순서는 UE IntroSort를 옮긴 참조 계산(heap 분기 한 번)과 같다.
    const int32 keys[20] = {1, 0, 2, 0, 3, 3, 3, 3, 1, 0, 3, 0, 3, 3, 0, 3, 2, 1, 0, 2};
    KeyTag values[20];
    for (int32 index = 0; index < 20; ++index) {
        values[index] = KeyTag{keys[index], index};
    }

    cloth_ue_algo::IntroSort(Span<KeyTag>(values, 20), KeyLess);
    const int32 expected[20] = {9,  1,  3, 18, 14, 11, 0,  8,  17, 2,
                                19, 16, 5, 15, 6,  7,  12, 13, 4,  10};
    for (usize index = 0; index < 20; ++index) {
        CHECK(values[index].tag == expected[index]);
    }
}

TEST(ClothCookTether_IslandReuseSwapAndGeodesicSort) {
    SystemAllocator allocator;
    // 동적 0과 고정 1–8이다. 삼각형 (k, 0, 0)이 고정 1–5를 따로 들이고(섬 0–4), 6이 1·2를 합쳐 섬
    // 1을 비우고, 7이 3·4를 합쳐 섬 3을 비우고(빈 번호 [1, 3]), 8은 마지막 빈 번호 3을 다시 쓴다.
    // 끝에 빈 섬 1을 끝 섬(5)과 바꿔 지우므로 섬 순서는 {1, 2, 6}, {5}, {3, 4, 7}, {8}이다(그냥
    // 지우거나 번호를 다시 쓰지 않으면 {5}와 {8}의 자리가 바뀐다).
    // 퇴화 삼각형 (k, 0, 0)은 정점 0을 자기 이웃으로 만든다(UE FindOrAdd도 같다). UE 개발 빌드는
    // geodesic 큐의 check(NeighborNode != ParentNode)에서 이 입력으로 멈춘다 — Rocks는 거리 +0이
    // 엄격히 작지 않아 그 이웃을 건너뛰고, 출시 빌드 UE와 같은 값을 낸다.
    Array<Vec3> positions(allocator);
    for (const Vec3& point :
         {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 3.0f, 0.0f),
          Vec3(2.0f, 0.0f, 0.0f), Vec3(0.0f, 5.0f, 0.0f), Vec3(3.0f, 0.0f, 0.0f),
          Vec3(0.0f, 0.0f, 4.0f), Vec3(0.0f, 0.0f, 6.0f), Vec3(0.0f, -4.0f, 0.0f)}) {
        REQUIRE(positions.TryPushBack(point));
    }

    Array<uint32> indices(allocator);
    for (const uint32 index : {1u, 0u, 0u, 2u, 0u, 0u, 3u, 0u, 0u, 4u, 0u, 0u, 5u, 0u, 0u,
                               6u, 1u, 0u, 6u, 2u, 0u, 7u, 3u, 0u, 7u, 4u, 0u, 8u, 0u, 0u}) {
        REQUIRE(indices.TryPushBack(index));
    }

    Array<ClothTargetWeights> maps(allocator);
    REQUIRE(AddWeights(maps, ClothWeightTarget::MaxDistance,
                       {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}));
    ClothTethers euclidean(allocator);
    ClothTethers geodesic(allocator);
    // Euclidean은 섬이 4개 이하라 정렬하지 않는다 — 섬 순서 그대로(섬마다 가장 가까운 고정 노드).
    REQUIRE(BuildClothTethers(positions.View(), indices.View(), maps.View(), TetherConfig(false),
                              allocator, euclidean, geodesic));
    const Array<ClothTether> byIsland = TethersOf(euclidean, 0, allocator);
    REQUIRE(byIsland.Size() == 4);
    CHECK(SameTether(byIsland[0], 1, 0, 1.0f));
    CHECK(SameTether(byIsland[1], 5, 0, 3.0f));
    CHECK(SameTether(byIsland[2], 3, 0, 2.0f));
    CHECK(SameTether(byIsland[3], 8, 0, 4.0f));

    // geodesic은 섬 수와 상관없이 거리로 정렬한다(고정 노드가 모두 0과 곧바로 이어져 거리가
    // 직선 거리와 같다).
    REQUIRE(BuildClothTethers(positions.View(), indices.View(), maps.View(), TetherConfig(true),
                              allocator, euclidean, geodesic));
    const Array<ClothTether> byDistance = TethersOf(geodesic, 0, allocator);
    REQUIRE(byDistance.Size() == 4);
    CHECK(SameTether(byDistance[0], 1, 0, 1.0f));
    CHECK(SameTether(byDistance[1], 3, 0, 2.0f));
    CHECK(SameTether(byDistance[2], 5, 0, 3.0f));
    CHECK(SameTether(byDistance[3], 8, 0, 4.0f));
}

TEST(ClothCookTether_RejectsNonFinitePositions) {
    SystemAllocator allocator;
    ClothTetherGrid grid(allocator);
    Array<ClothTargetWeights> maps(allocator);
    REQUIRE(AddWeights(maps, ClothWeightTarget::MaxDistance,
                       {0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f}));
    ClothTethers euclidean(allocator);
    ClothTethers geodesic(allocator);
    grid.positions[4].y = platform::PlatformMath::Infinity<float>();
    CHECK(BuildClothTethers(grid.positions.View(), grid.indices.View(), maps.View(),
                            TetherConfig(false), allocator, euclidean, geodesic)
              .Error() == ErrorCode::InvalidArgument);
    grid.positions[4].y = platform::PlatformMath::QuietNaN<float>();
    CHECK(BuildClothTethers(grid.positions.View(), grid.indices.View(), maps.View(),
                            TetherConfig(true), allocator, euclidean, geodesic)
              .Error() == ErrorCode::InvalidArgument);
}

TEST(ClothCookTether_GridEuclideanAndGeodesic) {
    SystemAllocator allocator;
    ClothTetherGrid grid(allocator);
    Array<ClothTargetWeights> maps(allocator);
    REQUIRE(AddWeights(maps, ClothWeightTarget::MaxDistance,
                       {0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f}));

    // 노드 순서 0, 1, 4, 3, 2, 5, 7, 6, 8 → 동적 4, 3, 5, 7, 6, 8. 두 방식 모두 같은 끝을 고른다.
    const ClothTether expected[6] = {{1, 4, 1.0f}, {0, 3, 1.0f}, {2, 5, 1.0f},
                                     {1, 7, 2.0f}, {0, 6, 2.0f}, {2, 8, 2.0f}};
    for (const bool geodesic : {false, true}) {
        ClothTethers euclidean(allocator);
        ClothTethers geodesicOut(allocator);
        REQUIRE(BuildClothTethers(grid.positions.View(), grid.indices.View(), maps.View(),
                                  TetherConfig(geodesic), allocator, euclidean, geodesicOut));
        const ClothTethers& built = geodesic ? geodesicOut : euclidean;
        const ClothTethers& other = geodesic ? euclidean : geodesicOut;
        CHECK(other.tethers.IsEmpty());
        REQUIRE(built.batchStarts.Size() == 1);
        CHECK(built.batchStarts[0] == 0);
        REQUIRE(built.tethers.Size() == 6);
        for (usize index = 0; index < 6; ++index) {
            CHECK(SameTether(built.tethers[index], expected[index].kinematicIndex,
                             expected[index].dynamicIndex, expected[index].referenceLength));
        }
    }
}

TEST(ClothCookTether_TwoIslandsBatches) {
    SystemAllocator allocator;
    ClothTetherGrid grid(allocator);
    Array<ClothTargetWeights> maps(allocator);
    REQUIRE(AddWeights(maps, ClothWeightTarget::MaxDistance,
                       {0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f}));
    ClothTethers euclidean(allocator);
    ClothTethers geodesic(allocator);
    REQUIRE(BuildClothTethers(grid.positions.View(), grid.indices.View(), maps.View(),
                              TetherConfig(false), allocator, euclidean, geodesic));
    // 섬 [0, 1, 2]·[7, 6, 8](고정 노드 순서), 동적 4, 3, 5 — 칸 0은 첫 섬, 칸 1은 둘째 섬이다.
    REQUIRE(euclidean.batchStarts.Size() == 2);
    CHECK(euclidean.batchStarts[0] == 0);
    CHECK(euclidean.batchStarts[1] == 3);
    REQUIRE(euclidean.tethers.Size() == 6);
    CHECK(SameTether(euclidean.tethers[0], 1, 4, 1.0f));
    CHECK(SameTether(euclidean.tethers[1], 0, 3, 1.0f));
    CHECK(SameTether(euclidean.tethers[2], 2, 5, 1.0f));
    CHECK(SameTether(euclidean.tethers[3], 7, 4, 1.0f));
    CHECK(SameTether(euclidean.tethers[4], 6, 3, 1.0f));
    CHECK(SameTether(euclidean.tethers[5], 8, 5, 1.0f));
}

TEST(ClothCookTether_IslandMergeOrder) {
    SystemAllocator allocator;
    // 고정 0, 2가 먼저 섬 둘을 만들고 1이 합친다 → 섬 [0, 2, 1]. 동적 5에서 2와 1이 같은 거리 1이라
    // 섬 순서가 앞인 2를 고른다.
    Array<Vec3> positions(allocator);
    for (const Vec3& point :
         {Vec3(0.0f, 0.0f, 0.0f), Vec3(2.0f, 2.0f, 0.0f), Vec3(2.0f, 0.0f, 0.0f),
          Vec3(0.0f, 1.0f, 0.0f), Vec3(1.0f, 1.0f, 0.0f), Vec3(2.0f, 1.0f, 0.0f)}) {
        REQUIRE(positions.TryPushBack(point));
    }

    Array<uint32> indices(allocator);
    for (const uint32 index : {0u, 3u, 4u, 2u, 4u, 5u, 0u, 4u, 1u, 1u, 4u, 2u}) {
        REQUIRE(indices.TryPushBack(index));
    }

    Array<ClothTargetWeights> maps(allocator);
    REQUIRE(AddWeights(maps, ClothWeightTarget::MaxDistance, {0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f}));
    ClothTethers euclidean(allocator);
    ClothTethers geodesic(allocator);
    REQUIRE(BuildClothTethers(positions.View(), indices.View(), maps.View(), TetherConfig(false),
                              allocator, euclidean, geodesic));
    REQUIRE(euclidean.batchStarts.Size() == 1);
    const Array<ClothTether> five = TethersOf(euclidean, 5, allocator);
    REQUIRE(five.Size() == 1);
    CHECK(SameTether(five[0], 2, 5, 1.0f));
}

TEST(ClothCookTether_FiveIslandsSortAndKeepFour) {
    SystemAllocator allocator;
    ClothTetherFan fan(allocator);

    // Euclidean: (거리, 노드) 사전순 → (1, 4), (2, 2), (2, 6), (2, 8). 5는 빠진다.
    ClothTethers euclidean(allocator);
    ClothTethers geodesic(allocator);
    REQUIRE(BuildClothTethers(fan.positions.View(), fan.indices.View(), fan.maps.View(),
                              TetherConfig(false), allocator, euclidean, geodesic));
    REQUIRE(euclidean.batchStarts.Size() == ClothMaxTetherAttachments);
    const Array<ClothTether> byNode = TethersOf(euclidean, 0, allocator);
    REQUIRE(byNode.Size() == 4);
    CHECK(SameTether(byNode[0], 4, 0, 1.0f));
    CHECK(SameTether(byNode[1], 2, 0, 2.0f));
    CHECK(SameTether(byNode[2], 6, 0, 2.0f));
    CHECK(SameTether(byNode[3], 8, 0, 2.0f));

    // geodesic: 거리만 비교하는 선택 정렬이 같은 거리 셋(섬 순서 2, 8, 6)을 8, 6, 2로 둔다.
    REQUIRE(BuildClothTethers(fan.positions.View(), fan.indices.View(), fan.maps.View(),
                              TetherConfig(true), allocator, euclidean, geodesic));
    CHECK(euclidean.tethers.IsEmpty());
    const Array<ClothTether> bySeed = TethersOf(geodesic, 0, allocator);
    REQUIRE(bySeed.Size() == 4);
    CHECK(SameTether(bySeed[0], 4, 0, 1.0f));
    CHECK(SameTether(bySeed[1], 8, 0, 2.0f));
    CHECK(SameTether(bySeed[2], 6, 0, 2.0f));
    CHECK(SameTether(bySeed[3], 2, 0, 2.0f));
}

TEST(ClothCookTether_EndsMaskWinsOverMaxDistance) {
    SystemAllocator allocator;
    ClothTetherGrid grid(allocator);
    Array<ClothTargetWeights> maps(allocator);
    REQUIRE(AddWeights(maps, ClothWeightTarget::MaxDistance,
                       {0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f}));
    REQUIRE(AddWeights(maps, ClothWeightTarget::TetherEndsMask,
                       {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f}));
    ClothTethers euclidean(allocator);
    ClothTethers geodesic(allocator);
    REQUIRE(BuildClothTethers(grid.positions.View(), grid.indices.View(), maps.View(),
                              TetherConfig(false), allocator, euclidean, geodesic));
    // 고정은 2행이다 — 정점 1(1, 0)은 7(1, 2)에 붙는다.
    const Array<ClothTether> one = TethersOf(euclidean, 1, allocator);
    REQUIRE(one.Size() == 1);
    CHECK(SameTether(one[0], 7, 1, 2.0f));
    CHECK(TethersOf(euclidean, 7, allocator).IsEmpty());
}

TEST(ClothCookTether_NoTethersCases) {
    SystemAllocator allocator;
    ClothTetherGrid grid(allocator);
    Array<ClothTargetWeights> maps(allocator);
    REQUIRE(AddWeights(maps, ClothWeightTarget::MaxDistance,
                       {0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f}));
    ClothTethers euclidean(allocator);
    ClothTethers geodesic(allocator);

    // 강성 0이면 없다.
    ClothConfig stiffnessZero = TetherConfig(false);
    stiffnessZero.tetherStiffness = ClothWeightedValue{0.0f, 0.0f};
    REQUIRE(BuildClothTethers(grid.positions.View(), grid.indices.View(), maps.View(),
                              stiffnessZero, allocator, euclidean, geodesic));
    CHECK(euclidean.tethers.IsEmpty());
    CHECK(euclidean.batchStarts.IsEmpty());

    // map 길이가 정점 수와 다르면 없다(UE 그대로).
    Array<ClothTargetWeights> shortMaps(allocator);
    REQUIRE(AddWeights(shortMaps, ClothWeightTarget::MaxDistance, {0.0f, 0.0f}));
    REQUIRE(BuildClothTethers(grid.positions.View(), grid.indices.View(), shortMaps.View(),
                              TetherConfig(false), allocator, euclidean, geodesic));
    CHECK(euclidean.tethers.IsEmpty());

    // map이 없으면 없다.
    Array<ClothTargetWeights> noMaps(allocator);
    REQUIRE(BuildClothTethers(grid.positions.View(), grid.indices.View(), noMaps.View(),
                              TetherConfig(true), allocator, euclidean, geodesic));
    CHECK(geodesic.tethers.IsEmpty());

    // index 오류는 InvalidArgument다.
    const uint32 badIndices[3] = {0, 1, 9};
    const Result<void> rejected =
        BuildClothTethers(grid.positions.View(), Span<const uint32>(badIndices, 3), maps.View(),
                          TetherConfig(false), allocator, euclidean, geodesic);
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::InvalidArgument);
}

TEST(ClothCookTether_UnindexedAndUnreachedNodes) {
    SystemAllocator allocator;
    ClothTetherGrid grid(allocator);
    // 정점 9·10·11은 고정과 이어지지 않은 동적 삼각형, 정점 12는 index에 없다.
    for (const Vec3& point : {Vec3(5.0f, 0.0f, 0.0f), Vec3(6.0f, 0.0f, 0.0f),
                              Vec3(5.0f, 1.0f, 0.0f), Vec3(0.0f, 0.5f, 0.0f)}) {
        REQUIRE(grid.positions.TryPushBack(point));
    }

    for (const uint32 index : {9u, 10u, 11u}) {
        REQUIRE(grid.indices.TryPushBack(index));
    }

    Array<ClothTargetWeights> maps(allocator);
    REQUIRE(
        AddWeights(maps, ClothWeightTarget::MaxDistance,
                   {0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f}));
    ClothTethers euclidean(allocator);
    ClothTethers geodesic(allocator);
    REQUIRE(BuildClothTethers(grid.positions.View(), grid.indices.View(), maps.View(),
                              TetherConfig(false), allocator, euclidean, geodesic));
    // Euclidean은 닿지 않는 삼각형에도 붙지만 index에 없는 정점은 노드가 아니다.
    const Array<ClothTether> nine = TethersOf(euclidean, 9, allocator);
    REQUIRE(nine.Size() == 1);
    CHECK(SameTether(nine[0], 2, 9, 3.0f));
    CHECK(TethersOf(euclidean, 12, allocator).IsEmpty());

    REQUIRE(BuildClothTethers(grid.positions.View(), grid.indices.View(), maps.View(),
                              TetherConfig(true), allocator, euclidean, geodesic));
    // geodesic은 닿지 못한 노드에 tether가 없다.
    CHECK(TethersOf(geodesic, 9, allocator).IsEmpty());
    CHECK(TethersOf(geodesic, 10, allocator).IsEmpty());
    CHECK(TethersOf(geodesic, 12, allocator).IsEmpty());
    CHECK(TethersOf(geodesic, 4, allocator).Size() == 1);
}

TEST(ClothCookTether_GeodesicHeapOrderDiffersFromDijkstra) {
    SystemAllocator allocator;
    // 줄어든 거리를 heap에 다시 맞추지 않아 노드 3이 최단 거리(14.882141)보다 긴 16.245041을
    // 받는다. 다른 노드는 최단 거리와 같다.
    Array<Vec3> positions(allocator);
    for (const Vec3& point :
         {Vec3(6.0f, 2.0f, 0.0f), Vec3(4.0f, 7.0f, 0.0f), Vec3(3.0f, 8.0f, 0.0f),
          Vec3(4.0f, 2.0f, 0.0f), Vec3(3.0f, 1.0f, 0.0f), Vec3(5.0f, 8.0f, 0.0f),
          Vec3(9.0f, 1.0f, 0.0f)}) {
        REQUIRE(positions.TryPushBack(point));
    }

    Array<uint32> indices(allocator);
    for (const uint32 index : {2u, 4u, 5u, 2u, 6u, 3u, 1u, 5u, 4u, 5u, 6u, 2u, 0u, 4u, 1u}) {
        REQUIRE(indices.TryPushBack(index));
    }

    Array<ClothTargetWeights> maps(allocator);
    REQUIRE(AddWeights(maps, ClothWeightTarget::MaxDistance,
                       {0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f}));
    ClothTethers euclidean(allocator);
    ClothTethers geodesic(allocator);
    REQUIRE(BuildClothTethers(positions.View(), indices.View(), maps.View(), TetherConfig(true),
                              allocator, euclidean, geodesic));
    const float expected[7] = {0.0f,
                               5.385164737701416f,
                               8.799378395080566f,
                               16.245040893554688f,
                               3.1622776985168457f,
                               6.799378395080566f,
                               14.8616361618042f};
    for (int32 node = 1; node < 7; ++node) {
        const Array<ClothTether> found = TethersOf(geodesic, node, allocator);
        REQUIRE(found.Size() == 1);
        CHECK(SameTether(found[0], 0, node, expected[node]));
    }
}

TEST(ClothCookSelfCollision_RadiusAndMaxDistanceBoundaries) {
    SystemAllocator allocator;
    ClothConfig config;
    config.useSelfCollisionSpheres = true;
    config.selfCollisionSphereRadius = 0.5f;
    config.selfCollisionSphereRadiusCullMultiplier = 1.0f;
    CHECK(ClothNeedsSelfCollisionVertices(config));

    // 4r² = 1: 0.999(거리² < 1)은 지우고 1.0(같음)은 남긴다.
    Array<Vec3> positions(allocator);
    for (const float x : {0.0f, 0.999f, 1.0f, 2.0f, 2.5f}) {
        REQUIRE(positions.TryPushBack(Vec3(x, 0.0f, 0.0f)));
    }

    Array<ClothTargetWeights> noMaps(allocator);
    Array<int32> selected(allocator);
    REQUIRE(BuildClothSelfCollisionVertices(positions.View(), noMaps.View(), config, selected));
    REQUIRE(selected.Size() == 3);
    CHECK(selected[0] == 0);
    CHECK(selected[1] == 2);
    CHECK(selected[2] == 3);

    // MaxDistance ≤ 0.1은 후보가 아니다 — 정점 0이 빠지면 0.999가 남는다.
    Array<ClothTargetWeights> maps(allocator);
    REQUIRE(AddWeights(maps, ClothWeightTarget::MaxDistance, {0.1f, 0.10001f, 1.0f, 1.0f, 0.0f}));
    REQUIRE(BuildClothSelfCollisionVertices(positions.View(), maps.View(), config, selected));
    REQUIRE(selected.Size() == 2);
    CHECK(selected[0] == 1);
    CHECK(selected[1] == 3);

    // 값 수가 다르면 InvalidArgument다.
    Array<ClothTargetWeights> shortMaps(allocator);
    REQUIRE(AddWeights(shortMaps, ClothWeightTarget::MaxDistance, {1.0f}));
    const Result<void> rejected =
        BuildClothSelfCollisionVertices(positions.View(), shortMaps.View(), config, selected);
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::InvalidArgument);
}

TEST(ClothCookSelfCollision_DisabledOrZeroRadius) {
    SystemAllocator allocator;
    Array<Vec3> positions(allocator);
    REQUIRE(positions.TryPushBack(Vec3(0.0f, 0.0f, 0.0f)));
    Array<ClothTargetWeights> maps(allocator);
    Array<int32> selected(allocator);

    ClothConfig off;
    off.useSelfCollisionSpheres = false;
    CHECK(!ClothNeedsSelfCollisionVertices(off));
    REQUIRE(BuildClothSelfCollisionVertices(positions.View(), maps.View(), off, selected));
    CHECK(selected.IsEmpty());

    ClothConfig zero;
    zero.useSelfCollisionSpheres = true;
    zero.selfCollisionSphereRadiusCullMultiplier = 0.0f;
    CHECK(!ClothNeedsSelfCollisionVertices(zero));
    REQUIRE(BuildClothSelfCollisionVertices(positions.View(), maps.View(), zero, selected));
    CHECK(selected.IsEmpty());
}

} // namespace cloth_cook_tether_tests_file
