// 스킨 정점 CPU skinning 시험이다(Docs/Design/Plume/09-DataPorts/09.21.7-Pu8g4Foundation.ko.md):
// 손으로 셈한 값(위치 Σ w·(p·M), 기저 X·Y·Z), 무게 0 칸은 더하지 않음(NaN 행렬도 닿지 않는다),
// 영향 8칸·16비트 가중치.
#include <AnimationRuntime/SkinVertexCpu.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/SkinnedMeshLodVertices.h>
#include <Mesh/Tests/SkinnedLodTestSupport.h>
#include <TestSupport/Test.h>

namespace skin_vertex_cpu_tests_file {

using namespace skinned_lod_test_support;

namespace {

constexpr usize BoneCount = 3;
constexpr uint32 Indices[] = {0, 1, 2};
constexpr float Tolerance = 1e-5f;

// 행 벡터 행렬이다(성분 i = dot((p, 1), columns[i])). 회전 없는 이동이다.
SkinningMatrix Translation(const Vec3& offset) noexcept {
    SkinningMatrix matrix;
    const float axes[3][3] = {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}};
    const float values[3] = {offset.x, offset.y, offset.z};
    for (int column = 0; column < SkinningMatrixColumns; ++column) {
        for (int at = 0; at < 3; ++at) {
            matrix.columns[column][at] = axes[column][at];
        }

        matrix.columns[column][3] = values[column];
    }

    return matrix;
}

// Z축 90도 회전((x, y, z) → (−y, x, z)) 뒤 offset 이동이다.
SkinningMatrix QuarterTurn(const Vec3& offset) noexcept {
    SkinningMatrix matrix = Translation(offset);
    matrix.columns[0][0] = 0.0f;
    matrix.columns[0][1] = -1.0f;
    matrix.columns[1][0] = 1.0f;
    matrix.columns[1][1] = 0.0f;
    return matrix;
}

SkinningMatrix NotANumber() noexcept {
    SkinningMatrix matrix;
    for (auto& column : matrix.columns) {
        for (float& value : column) {
            value = platform::PlatformMath::QuietNaN<float>();
        }
    }

    return matrix;
}

bool Near(const Vec3& value, const Vec3& expected) noexcept {
    return (value - expected).Length() <= Tolerance;
}

// 정점 셋(삼각형 하나)의 LOD다. 정점 0: 뼈 0(w0)·뼈 1(w1)·뼈 2(무게 0). 정점 1: 뼈 1만. 정점 2:
// 뼈 0만. bone map은 뼈 셋(0, 1, 2)이다 — 무게 0 칸의 뼈 2도 bone map 안이어야 열린다
// (ValidateInfluenceValues), 행렬 수도 bone map 크기와 같다.
struct CpuScene {
    CpuScene(SkinnedLodLayout layout, uint16 heavy, uint16 light) noexcept
        : data(allocator), bytes(allocator) {
        layout.boneMapSize = BoneCount;
        const uint16 full = static_cast<uint16>(heavy + light);
        SkinnedLodVertex vertices[3];
        vertices[0].base.position = Vec3(1.0f, 2.0f, 3.0f);
        vertices[0].base.tangent = Vec3(1.0f, 0.0f, 0.0f);
        vertices[0].base.normal = Vec3(0.0f, 0.0f, 1.0f);
        vertices[0].base.binormalSign = -1.0f;
        const uint32 last = layout.influences - 1;
        vertices[0].bones[0] = 0;
        vertices[0].weights[0] = heavy;
        vertices[0].bones[last] = 1;
        vertices[0].weights[last] = light;
        vertices[0].bones[1] = 2;
        vertices[1].base.position = Vec3(-4.0f, 0.5f, 0.0f);
        vertices[1].bones[0] = 1;
        vertices[1].weights[0] = full;
        vertices[2].base.position = Vec3(0.0f, 0.0f, 7.0f);
        vertices[2].weights[0] = full;
        auto lod = data.lods.TryEmplaceBack(allocator);
        ready = lod && WriteSkinnedLod(*lod.Value(), bytes, Span<const SkinnedLodVertex>(vertices),
                                       Span<const uint32>(Indices), layout);
        data.box = Box<double>(Vec3d(-10.0, -10.0, -10.0), Vec3d(10.0, 10.0, 10.0));
        data.sphereRadius = 20.0;
    }

    SystemAllocator allocator;
    SkeletalMeshRenderData data;
    Array<uint8> bytes;
    bool ready = false;
};

void CheckSkinning(const SkinnedLodLayout& layout, uint16 heavy, uint16 light) noexcept {
    CpuScene scene(layout, heavy, light);
    REQUIRE(scene.ready);
    auto opened = SkinnedMeshLodVertices::Open(scene.data, BoneCount, {}, 0, scene.bytes.View());
    REQUIRE(opened);
    const SkinnedMeshLodVertices& lod = opened.Value();
    const SkinningMatrix matrices[BoneCount] = {Translation(Vec3(10.0f, 0.0f, 0.0f)),
                                                QuarterTurn(Vec3(0.0f, 0.0f, 5.0f)), NotANumber()};
    const Span<const SkinningMatrix> view(matrices);
    const float full = static_cast<float>(heavy + light);
    const float w0 = static_cast<float>(heavy) / full;
    const float w1 = static_cast<float>(light) / full;
    // p = (1, 2, 3): 뼈 0 → (11, 2, 3), 뼈 1 → (−2, 1, 8).
    CHECK(Near(SkinVertexPositionCpu(lod, 0, view),
               Vec3(11.0f, 2.0f, 3.0f) * w0 + Vec3(-2.0f, 1.0f, 8.0f) * w1));
    CHECK(Near(SkinVertexPositionCpu(lod, 1, view), Vec3(-0.5f, -4.0f, 5.0f)));
    CHECK(Near(SkinVertexPositionCpu(lod, 2, view), Vec3(10.0f, 0.0f, 7.0f)));

    // X = (1, 0, 0), Z = (0, 0, 1), Y = Cross(Z, X) × (−1) = (0, −1, 0). 방향은 이동하지 않는다.
    Vec3 x;
    Vec3 y;
    Vec3 z;
    SkinVertexBasisCpu(lod, 0, view, x, y, z);
    CHECK(Near(x, Vec3(1.0f, 0.0f, 0.0f) * w0 + Vec3(0.0f, 1.0f, 0.0f) * w1));
    CHECK(Near(y, Vec3(0.0f, -1.0f, 0.0f) * w0 + Vec3(1.0f, 0.0f, 0.0f) * w1));
    CHECK(Near(z, Vec3(0.0f, 0.0f, 1.0f) * (w0 + w1)));
    // 정점 1은 기본 기저(X = (1, 0, 0), Z = (0, 0, 1), 부호 +1)를 뼈 1로만 돌린다.
    SkinVertexBasisCpu(lod, 1, view, x, y, z);
    CHECK(Near(x, Vec3(0.0f, 1.0f, 0.0f)));
    CHECK(Near(y, Vec3(-1.0f, 0.0f, 0.0f)));
    CHECK(Near(z, Vec3(0.0f, 0.0f, 1.0f)));
}

} // namespace

// 단위 행렬이면 bind 위치·기저 그대로다(무게 합 1).
TEST(SkinVertexCpu_IdentityKeepsBindPose) {
    CpuScene scene(SkinnedLodLayout{}, 200, 55);
    REQUIRE(scene.ready);
    auto opened = SkinnedMeshLodVertices::Open(scene.data, BoneCount, {}, 0, scene.bytes.View());
    REQUIRE(opened);
    const SkinnedMeshLodVertices& lod = opened.Value();
    const SkinningMatrix identity = Translation(Vec3(0.0f, 0.0f, 0.0f));
    const SkinningMatrix matrices[BoneCount] = {identity, identity, NotANumber()};
    const Span<const SkinningMatrix> view(matrices);
    for (uint32 vertex = 0; vertex < 3; ++vertex) {
        CHECK(Near(SkinVertexPositionCpu(lod, vertex, view), lod.Position(vertex)));
        Vec3 x;
        Vec3 y;
        Vec3 z;
        SkinVertexBasisCpu(lod, vertex, view, x, y, z);
        CHECK(Near(x, lod.Tangent(vertex)) && Near(z, lod.Normal(vertex)));
        CHECK(Near(y, Cross(lod.Normal(vertex), lod.Tangent(vertex)) * lod.BinormalSign(vertex)));
    }
}

TEST(SkinVertexCpu_HandComputed) {
    CheckSkinning(SkinnedLodLayout{}, 200, 55);
}

// 영향 8칸(가벼운 칸이 둘째 원소)과 16비트 가중치다.
TEST(SkinVertexCpu_WideLayouts) {
    SkinnedLodLayout layout;
    layout.influences = MeshCookedInfluencesHigh;
    CheckSkinning(layout, 200, 55);
    layout.wideWeights = true;
    CheckSkinning(layout, 60000, 5535);
}

} // namespace skin_vertex_cpu_tests_file
