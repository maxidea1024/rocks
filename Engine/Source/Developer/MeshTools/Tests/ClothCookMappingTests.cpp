#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <MeshTools/Clothing/ClothMeshToMeshMapping.h>
#include <TestSupport/Test.h>

// 천 메시 대 메시 매핑 시험이다(Docs/Design/ClothSimulation 8.6·8.8절). 평면 원천(법선이 모두 같아
// w = 점 높이)은 손 계산 값이고, 접힌 원천의 법선 offset 해는 UE 식을 손으로 옮긴 참조 계산의
// golden 이다. 영향 하나·다섯, Kernel 정규화, 5개 미만 칸, 0 가중 고치기, 비율 칸, 퇴화 삼각형,
// tangent 없는 대상, 삼각형 101개 넘는 원천의 후보 규칙, 입력 오류를 본다.
using namespace rocks;
namespace cloth_cook_mapping_tests_file {

namespace {

constexpr float ValueTolerance = 1.0e-5f;
constexpr float KernelRadius = 10.0f;

bool Near(float a, float b) noexcept {
    const float difference = a - b;
    return difference <= ValueTolerance && -difference <= ValueTolerance;
}

bool SameVec4(const Vec4& value, float x, float y, float z, float w) noexcept {
    return Near(value.x, x) && Near(value.y, y) && Near(value.z, z) && Near(value.w, w);
}

bool SameIndices(const ClothRenderMapping& mapping, uint16 a, uint16 b, uint16 c,
                 uint16 ratio) noexcept {
    return mapping.sourceIndices[0] == a && mapping.sourceIndices[1] == b &&
           mapping.sourceIndices[2] == c && mapping.sourceIndices[3] == ratio;
}

// 원천과 대상 메시다.
struct ClothMappingMeshes {
    explicit ClothMappingMeshes(Allocator& allocator) noexcept
        : sourcePositions(allocator), sourceIndices(allocator), targetPositions(allocator),
          targetNormals(allocator), targetTangents(allocator), maxDistances(allocator) {
    }

    void AddSourceTriangle(const Vec3& a, const Vec3& b, const Vec3& c) noexcept {
        const uint32 base = static_cast<uint32>(sourcePositions.Size());
        (void)sourcePositions.TryPushBack(a);
        (void)sourcePositions.TryPushBack(b);
        (void)sourcePositions.TryPushBack(c);
        (void)sourceIndices.TryPushBack(base);
        (void)sourceIndices.TryPushBack(base + 1);
        (void)sourceIndices.TryPushBack(base + 2);
    }

    // 3 × 3 평면 격자(정점 r·3 + c = (c, r, 0)), 칸마다 (v00, v10, v11)·(v00, v11, v01)이다. 평균
    // 법선은 모두 (0, 0, −1)이라 뒤집은 법선 (0, 0, 1) 방향 해 w가 점 높이다.
    void FlatGridSource() noexcept {
        for (uint32 row = 0; row < 3; ++row) {
            for (uint32 column = 0; column < 3; ++column) {
                (void)sourcePositions.TryPushBack(
                    Vec3(static_cast<float>(column), static_cast<float>(row), 0.0f));
            }
        }

        for (uint32 row = 0; row < 2; ++row) {
            for (uint32 column = 0; column < 2; ++column) {
                const uint32 v00 = row * 3 + column;
                for (const uint32 index : {v00, v00 + 1, v00 + 4, v00, v00 + 4, v00 + 3}) {
                    (void)sourceIndices.TryPushBack(index);
                }
            }
        }
    }

    void AddTarget(const Vec3& position, const Vec3& normal) noexcept {
        (void)targetPositions.TryPushBack(position);
        (void)targetNormals.TryPushBack(normal);
    }

    ClothMappingInput Input() const noexcept {
        ClothMappingInput input;
        input.targetPositions = targetPositions.View();
        input.targetNormals = targetNormals.View();
        input.targetTangents = targetTangents.View();
        input.sourcePositions = sourcePositions.View();
        input.sourceIndices = sourceIndices.View();
        input.maxDistances = maxDistances.View();
        input.kernelRadius = KernelRadius;
        return input;
    }

    Array<Vec3> sourcePositions;
    Array<uint32> sourceIndices;
    Array<Vec3> targetPositions;
    Array<Vec3> targetNormals;
    Array<Vec3> targetTangents;
    Array<float> maxDistances;
};

bool Rejected(const Result<ClothMappingOutcome>& result) noexcept {
    return !result && result.Error() == ErrorCode::InvalidArgument;
}

float KernelOf(float distance) noexcept {
    const float ratio = distance / KernelRadius;
    const float oneMinus = 1.0f - ratio * ratio;
    return oneMinus * oneMinus * oneMinus;
}

} // namespace

TEST(ClothCookMapping_SingleInfluenceFlatGrid) {
    SystemAllocator allocator;
    ClothMappingMeshes meshes(allocator);
    meshes.FlatGridSource();
    meshes.AddTarget(Vec3(0.25f, 0.75f, 0.0f), Vec3(0.0f, 0.0f, 1.0f));
    REQUIRE(meshes.targetTangents.TryPushBack(Vec3(1.0f, 0.0f, 0.0f)));

    Array<ClothRenderMapping> mappings(allocator);
    auto outcome = GenerateClothMeshToMeshMappings(meshes.Input(), allocator, mappings);
    REQUIRE(outcome);
    CHECK(!outcome.Value().degenerate);
    REQUIRE(mappings.Size() == 1);
    const ClothRenderMapping& mapping = mappings[0];
    // 삼각형 (0, 4, 3) 안 — 무게중심 (0.25, 0.25, 0.5), 평면 위라 w = 0.
    CHECK(SameIndices(mapping, 0, 4, 3, 0));
    CHECK(SameVec4(mapping.positionBaryCoordsAndDist, 0.25f, 0.25f, 0.5f, 0.0f));
    // 법선 끝점 (0.25, 0.75, 1)은 뒤집은 법선 방향 w = 1이다.
    CHECK(SameVec4(mapping.normalBaryCoordsAndDist, 0.25f, 0.25f, 0.5f, 1.0f));
    // tangent 끝점 (1.25, 0.75, 0)은 삼각형 밖이지만 해 하나가 다시 투영되어 그대로 쓴다.
    CHECK(SameVec4(mapping.tangentBaryCoordsAndDist, 0.25f, 1.25f, -0.5f, 0.0f));
    CHECK(mapping.weight == 1.0f);
}

TEST(ClothCookMapping_FoldedNormalsAndFallback) {
    SystemAllocator allocator;
    ClothMappingMeshes meshes(allocator);
    // 삼각형 0 (A, B, C)은 z = 0, 삼각형 1 (B, D, C)은 위로 접혀 B·C의 평균 법선이 기운다.
    for (const Vec3& point : {Vec3(0.0f, 0.0f, 0.0f), Vec3(2.0f, 0.0f, 0.0f),
                              Vec3(0.0f, 2.0f, 0.0f), Vec3(2.0f, 2.0f, 2.0f)}) {
        REQUIRE(meshes.sourcePositions.TryPushBack(point));
    }

    for (const uint32 index : {0u, 1u, 2u, 1u, 3u, 2u}) {
        REQUIRE(meshes.sourceIndices.TryPushBack(index));
    }

    // 점 (0.5, 0.5, 0)은 평면 위, 법선 끝점 (0.5, 0.5, 1)은 기운 법선의 3차 해(참조 golden),
    // tangent 끝점 (−1, −1, 4)는 해가 멀어 대체 식(평면 투영 무게중심 (2, −0.5, −0.5)과 평면 거리
    // 4)이다.
    meshes.AddTarget(Vec3(0.5f, 0.5f, 0.0f), Vec3(0.0f, 0.0f, 1.0f));
    REQUIRE(meshes.targetTangents.TryPushBack(Vec3(-1.5f, -1.5f, 4.0f)));

    Array<ClothRenderMapping> mappings(allocator);
    auto outcome = GenerateClothMeshToMeshMappings(meshes.Input(), allocator, mappings);
    REQUIRE(outcome);
    REQUIRE(mappings.Size() == 1);
    // 가장 가까운 삼각형은 0(거리 0)이다.
    CHECK(SameIndices(mappings[0], 0, 1, 2, 0));
    CHECK(SameVec4(mappings[0].positionBaryCoordsAndDist, 0.5f, 0.25f, 0.25f, 0.0f));
    CHECK(SameVec4(mappings[0].normalBaryCoordsAndDist, 0.22361132502555847f, 0.38819435238838196f,
                   0.38819435238838196f, 1.0951679944992065f));
    CHECK(SameVec4(mappings[0].tangentBaryCoordsAndDist, 2.0f, -0.5f, -0.5f, 4.0f));
}

TEST(ClothCookMapping_MissingTangentUsesBestAxis) {
    SystemAllocator allocator;
    ClothMappingMeshes meshes(allocator);
    meshes.FlatGridSource();
    // 법선 (0, 0, 1)의 첫 축은 (1, 0, 0), 법선 (1, 0, 0)의 첫 축은 (0, 0, 1)이다.
    meshes.AddTarget(Vec3(0.25f, 0.75f, 0.0f), Vec3(0.0f, 0.0f, 1.0f));
    meshes.AddTarget(Vec3(1.5f, 0.25f, 0.5f), Vec3(1.0f, 0.0f, 0.0f));
    Array<ClothRenderMapping> implicit(allocator);
    REQUIRE(GenerateClothMeshToMeshMappings(meshes.Input(), allocator, implicit));

    REQUIRE(meshes.targetTangents.TryPushBack(Vec3(1.0f, 0.0f, 0.0f)));
    REQUIRE(meshes.targetTangents.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)));
    Array<ClothRenderMapping> explicitTangents(allocator);
    REQUIRE(GenerateClothMeshToMeshMappings(meshes.Input(), allocator, explicitTangents));
    REQUIRE(implicit.Size() == 2);
    REQUIRE(explicitTangents.Size() == 2);
    for (usize vertex = 0; vertex < 2; ++vertex) {
        const Vec4& a = implicit[vertex].tangentBaryCoordsAndDist;
        const Vec4& b = explicitTangents[vertex].tangentBaryCoordsAndDist;
        CHECK(a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w);
    }

    // 둘째 정점은 높이 0.5라 tangent 끝점 높이 1.5가 w다.
    CHECK(Near(implicit[1].tangentBaryCoordsAndDist.w, 1.5f));
}

TEST(ClothCookMapping_RatioSlot) {
    SystemAllocator allocator;
    ClothMappingMeshes meshes(allocator);
    meshes.FlatGridSource();
    meshes.AddTarget(Vec3(0.25f, 0.75f, 0.0f), Vec3(0.0f, 0.0f, 1.0f));
    Array<ClothRenderMapping> mappings(allocator);

    struct RatioCase {
        float fixed0;
        float fixed4;
        float fixed3;
        bool smooth;
        uint16 expected;
    };

    // 삼각형 (0, 4, 3), 무게중심 (0.25, 0.25, 0.5). 0.1은 고정(이하)이다.
    const RatioCase cases[5] = {{0.1f, 0.0f, 0.0f, true, ClothRenderMappingSkinOnly},
                                {1.0f, 1.0f, 1.0f, true, 0},
                                {0.0f, 1.0f, 0.0f, false, 0},
                                // 고정 0·3 → 0.25 + 0.5 = 0.75 → uint16(0.75 × 65535) = 49151.
                                {0.0f, 1.0f, 0.0f, true, 49151},
                                // 고정 4 하나 → 0.25 → uint16(16383.75) = 16383.
                                {1.0f, 0.1f, 1.0f, true, 16383}};
    for (const RatioCase& ratio : cases) {
        meshes.maxDistances.Clear();
        for (uint32 vertex = 0; vertex < 9; ++vertex) {
            float value = 1.0f;
            if (vertex == 0) {
                value = ratio.fixed0;
            } else if (vertex == 4) {
                value = ratio.fixed4;
            } else if (vertex == 3) {
                value = ratio.fixed3;
            }

            REQUIRE(meshes.maxDistances.TryPushBack(value));
        }

        ClothMappingInput input = meshes.Input();
        input.smoothTransition = ratio.smooth;
        REQUIRE(GenerateClothMeshToMeshMappings(input, allocator, mappings));
        REQUIRE(mappings.Size() == 1);
        CHECK(mappings[0].sourceIndices[3] == ratio.expected);
    }
}

TEST(ClothCookMapping_FiveInfluencesFewTriangles) {
    SystemAllocator allocator;
    ClothMappingMeshes meshes(allocator);
    meshes.AddSourceTriangle(Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f),
                             Vec3(0.0f, 1.0f, 0.0f));
    meshes.AddSourceTriangle(Vec3(3.0f, 0.0f, 0.0f), Vec3(4.0f, 0.0f, 0.0f),
                             Vec3(3.0f, 1.0f, 0.0f));
    meshes.AddTarget(Vec3(0.25f, 0.25f, 0.0f), Vec3(0.0f, 0.0f, 1.0f));

    ClothMappingInput input = meshes.Input();
    input.multipleInfluences = true;
    Array<ClothRenderMapping> mappings(allocator);
    REQUIRE(GenerateClothMeshToMeshMappings(input, allocator, mappings));
    REQUIRE(mappings.Size() == ClothMappingMultipleInfluences);
    // 삼각형 둘을 번호 순서로, 나머지 셋은 번호 없음(가중 0, 세 Vec4 (0, 0, 0, 1)) — map이 없어
    // 넷째 칸은 모두 0으로 덮인다.
    CHECK(SameIndices(mappings[0], 0, 1, 2, 0));
    CHECK(SameIndices(mappings[1], 3, 4, 5, 0));
    const float near = KernelOf(0.0f);
    const float far = KernelOf(2.75f);
    CHECK(Near(mappings[0].weight, near / (near + far)));
    CHECK(Near(mappings[1].weight, far / (near + far)));
    for (usize slot = 2; slot < ClothMappingMultipleInfluences; ++slot) {
        CHECK(SameIndices(mappings[slot], 0, 0, 0, 0));
        CHECK(mappings[slot].weight == 0.0f);
        CHECK(SameVec4(mappings[slot].positionBaryCoordsAndDist, 0.0f, 0.0f, 0.0f, 1.0f));
        CHECK(SameVec4(mappings[slot].tangentBaryCoordsAndDist, 0.0f, 0.0f, 0.0f, 1.0f));
    }

    // map이 있으면 가중 0인 칸은 skin만(0xFFFF)이다.
    for (uint32 vertex = 0; vertex < 6; ++vertex) {
        REQUIRE(meshes.maxDistances.TryPushBack(1.0f));
    }

    input = meshes.Input();
    input.multipleInfluences = true;
    REQUIRE(GenerateClothMeshToMeshMappings(input, allocator, mappings));
    CHECK(mappings[0].sourceIndices[3] == 0);
    CHECK(mappings[2].sourceIndices[3] == ClothRenderMappingSkinOnly);
}

TEST(ClothCookMapping_ZeroWeightFallsBackToSingle) {
    SystemAllocator allocator;
    ClothMappingMeshes meshes(allocator);
    meshes.FlatGridSource();
    meshes.AddTarget(Vec3(0.25f, 0.75f, 0.0f), Vec3(0.0f, 0.0f, 1.0f));
    for (uint32 vertex = 0; vertex < 9; ++vertex) {
        REQUIRE(meshes.maxDistances.TryPushBack(1.0f));
    }

    // 반경 0이면 Kernel이 모두 0 → 칸 0을 영향 하나로 다시 채우고 칸 1–4는 skin만·가중 0이다.
    ClothMappingInput input = meshes.Input();
    input.multipleInfluences = true;
    input.kernelRadius = 0.0f;
    Array<ClothRenderMapping> mappings(allocator);
    REQUIRE(GenerateClothMeshToMeshMappings(input, allocator, mappings));
    REQUIRE(mappings.Size() == ClothMappingMultipleInfluences);
    CHECK(SameIndices(mappings[0], 0, 4, 3, 0));
    CHECK(mappings[0].weight == 1.0f);
    CHECK(SameVec4(mappings[0].positionBaryCoordsAndDist, 0.25f, 0.25f, 0.5f, 0.0f));
    for (usize slot = 1; slot < ClothMappingMultipleInfluences; ++slot) {
        CHECK(mappings[slot].sourceIndices[3] == ClothRenderMappingSkinOnly);
        CHECK(mappings[slot].weight == 0.0f);
    }
}

TEST(ClothCookMapping_DegenerateTriangle) {
    SystemAllocator allocator;
    ClothMappingMeshes meshes(allocator);
    // 가장 가까운 삼각형이 두 꼭짓점이 겹친 퇴화 삼각형이다.
    meshes.AddSourceTriangle(Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f),
                             Vec3(1.0f, 0.0f, 0.0f));
    meshes.AddSourceTriangle(Vec3(5.0f, 5.0f, 0.0f), Vec3(6.0f, 5.0f, 0.0f),
                             Vec3(5.0f, 6.0f, 0.0f));
    meshes.AddTarget(Vec3(0.5f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f));

    // 영향 하나: 0 칸과 퇴화 표시.
    Array<ClothRenderMapping> mappings(allocator);
    auto single = GenerateClothMeshToMeshMappings(meshes.Input(), allocator, mappings);
    REQUIRE(single);
    CHECK(single.Value().degenerate);
    REQUIRE(mappings.Size() == 1);
    CHECK(SameIndices(mappings[0], 0, 0, 0, 0));
    CHECK(SameVec4(mappings[0].positionBaryCoordsAndDist, 0.0f, 0.0f, 0.0f, 0.0f));
    CHECK(mappings[0].weight == 0.0f);

    // 영향 다섯: 오류(CXD15).
    ClothMappingInput input = meshes.Input();
    input.multipleInfluences = true;
    auto multiple = GenerateClothMeshToMeshMappings(input, allocator, mappings);
    REQUIRE(!multiple);
    CHECK(multiple.Error() == ErrorCode::InvalidArgument);
}

TEST(ClothCookMapping_CandidateRuleOverHundredTriangles) {
    SystemAllocator allocator;
    ClothMappingMeshes meshes(allocator);
    // 삼각형 0: 점을 담는 삼각형(거리 0).
    meshes.AddSourceTriangle(Vec3(-1.0f, -1.0f, 0.0f), Vec3(1.0f, -1.0f, 0.0f),
                             Vec3(0.0f, 1.0f, 0.0f));
    // 삼각형 1–4: 평면 x + y = −s(s = 10..13)에 선 세로 삼각형 — AABB가 원점을 담지만 거리는
    // s/√2다.
    for (uint32 offset = 10; offset <= 13; ++offset) {
        const float s = static_cast<float>(offset);
        meshes.AddSourceTriangle(Vec3(-(s + 10.0f), 10.0f, 0.0f), Vec3(10.0f, -(s + 10.0f), 0.0f),
                                 Vec3(-s * 0.5f, -s * 0.5f, 1.0f));
    }

    // 삼각형 5: 거리 1이지만 AABB가 원점 상자 밖이다.
    meshes.AddSourceTriangle(Vec3(1.0f, 0.0f, 0.0f), Vec3(2.0f, 0.0f, 0.0f),
                             Vec3(1.0f, 1.0f, 0.0f));
    // 삼각형 6–101: 먼 채움(합 102개 > 100).
    for (uint32 filler = 0; filler < 96; ++filler) {
        const float x = 1000.0f + 2.0f * static_cast<float>(filler);
        meshes.AddSourceTriangle(Vec3(x, 0.0f, 0.0f), Vec3(x + 1.0f, 0.0f, 0.0f),
                                 Vec3(x, 1.0f, 0.0f));
    }

    meshes.AddTarget(Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f));

    // 영향 하나는 전역 최근접(삼각형 0)이다.
    Array<ClothRenderMapping> mappings(allocator);
    REQUIRE(GenerateClothMeshToMeshMappings(meshes.Input(), allocator, mappings));
    REQUIRE(mappings.Size() == 1);
    CHECK(SameIndices(mappings[0], 0, 1, 2, 0));

    // 영향 다섯은 후보 0–4(삼각형 5는 상자 밖)다. 최대 heap 배치: 4, 3, 2, 0, 1.
    ClothMappingInput input = meshes.Input();
    input.multipleInfluences = true;
    REQUIRE(GenerateClothMeshToMeshMappings(input, allocator, mappings));
    REQUIRE(mappings.Size() == ClothMappingMultipleInfluences);
    const uint16 triangles[5] = {4, 3, 2, 0, 1};
    const float distances[5] = {13.0f, 12.0f, 11.0f, 0.0f, 10.0f};
    constexpr float invSqrt2 = 0.70710678118654752f;
    float sum = 0.0f;
    for (usize slot = 0; slot < 5; ++slot) {
        sum += KernelOf(slot == 3 ? 0.0f : distances[slot] * invSqrt2);
    }

    for (usize slot = 0; slot < 5; ++slot) {
        const uint16 base = static_cast<uint16>(triangles[slot] * 3);
        CHECK(SameIndices(mappings[slot], base, static_cast<uint16>(base + 1),
                          static_cast<uint16>(base + 2), 0));
        const float kernel = KernelOf(slot == 3 ? 0.0f : distances[slot] * invSqrt2);
        CHECK(Near(mappings[slot].weight, kernel / sum));
    }
}

TEST(ClothCookMapping_EmptyAndInvalidInputs) {
    SystemAllocator allocator;
    ClothMappingMeshes meshes(allocator);
    meshes.FlatGridSource();
    meshes.AddTarget(Vec3(0.25f, 0.75f, 0.0f), Vec3(0.0f, 0.0f, 1.0f));
    Array<ClothRenderMapping> mappings(allocator);

    // 원천 index가 비면 빈 결과다(이전 결과도 비운다).
    REQUIRE(GenerateClothMeshToMeshMappings(meshes.Input(), allocator, mappings));
    REQUIRE(mappings.Size() == 1);
    ClothMappingInput empty = meshes.Input();
    empty.sourceIndices = Span<const uint32>();
    REQUIRE(GenerateClothMeshToMeshMappings(empty, allocator, mappings));
    CHECK(mappings.IsEmpty());

    // 법선 수가 위치 수와 다르면 InvalidArgument다.
    ClothMappingInput badNormals = meshes.Input();
    badNormals.targetNormals = Span<const Vec3>();
    CHECK(Rejected(GenerateClothMeshToMeshMappings(badNormals, allocator, mappings)));

    // 원천 index가 정점 수 이상이면 InvalidArgument다.
    const uint32 badIndices[3] = {0, 1, 9};
    ClothMappingInput outOfRange = meshes.Input();
    outOfRange.sourceIndices = Span<const uint32>(badIndices, 3);
    CHECK(Rejected(GenerateClothMeshToMeshMappings(outOfRange, allocator, mappings)));

    // MaxDistance 값 수가 원천 정점 수와 다르면 InvalidArgument다.
    REQUIRE(meshes.maxDistances.TryPushBack(1.0f));
    CHECK(Rejected(GenerateClothMeshToMeshMappings(meshes.Input(), allocator, mappings)));
}

} // namespace cloth_cook_mapping_tests_file
