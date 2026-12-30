// 스킨 메시 LOD의 정점 읽기 시험이다(Docs/Design/Plume/09-DataPorts/09.21.7-Pu8g4Foundation.ko.md):
// 배치마다 쓴 값(위치·기저·UV·색·영향·index)이 그대로 나오는지와 열기의 오류.
#include "SkinnedLodTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Mesh/SkeletalMesh/SkeletalMeshRenderData.h>
#include <Mesh/SkeletalMesh/SkinnedMeshLodVertices.h>
#include <TestSupport/Test.h>

namespace skinned_mesh_lod_vertices_tests_file {

using namespace skinned_lod_test_support;
using static_mesh_lod_test_support::MaxTestTexCoords;

namespace {

constexpr uint32 VertexTotal = 5;
constexpr uint32 Indices[] = {0, 1, 2, 4, 3, 1};
constexpr usize BoneCount = 300;
constexpr float ByteTolerance = 0.005f;
constexpr float ShortTolerance = 0.00005f;

// 정점마다 다른 값을 가진 LOD 하나다. 영향은 정점마다 칸 둘(마지막 칸과 첫 칸)에 나눈다.
struct SkinnedScene {
    explicit SkinnedScene(const SkinnedLodLayout& layout) noexcept
        : data(allocator), bytes(allocator) {
        const uint32 full = layout.wideWeights ? 65535u : 255u;
        for (uint32 vertex = 0; vertex < VertexTotal; ++vertex) {
            const auto step = static_cast<float>(vertex);
            LodVertex& value = vertices[vertex].base;
            value.position = Vec3(step, -2.0f * step, 0.5f * step + 1.0f);
            value.tangent = Vec3(0.6f, vertex % 2 == 0 ? 0.8f : -0.8f, 0.0f);
            value.normal = vertex % 2 == 0 ? Vec3(0.0f, 0.0f, 1.0f) : Vec3(0.0f, 0.0f, -1.0f);
            value.binormalSign = vertex % 3 == 0 ? -1.0f : 1.0f;
            value.color = Color(static_cast<uint8>(10 + vertex), static_cast<uint8>(20 + vertex),
                                static_cast<uint8>(30 + vertex), static_cast<uint8>(40 + vertex));
            for (uint32 channel = 0; channel < MaxTestTexCoords; ++channel) {
                value.uvs[channel] = Vec2(step + 0.25f * static_cast<float>(channel),
                                          -step - 0.5f * static_cast<float>(channel));
            }

            const uint32 last = layout.influences - 1;
            const auto top = static_cast<uint16>(layout.boneMapSize - 1);
            vertices[vertex].bones[0] = static_cast<uint16>(vertex % layout.boneMapSize);
            vertices[vertex].bones[last] = top;
            vertices[vertex].weights[0] = static_cast<uint16>(full - 10 * vertex - 1);
            vertices[vertex].weights[last] = static_cast<uint16>(10 * vertex + 1);
        }

        auto lod = data.lods.TryEmplaceBack(allocator);
        ready = lod && WriteSkinnedLod(*lod.Value(), bytes, Span<const SkinnedLodVertex>(vertices),
                                       Span<const uint32>(Indices), layout);
        data.box = Box<double>(Vec3d(-10.0, -10.0, -10.0), Vec3d(10.0, 10.0, 10.0));
        data.sphereRadius = 20.0;
    }

    Result<SkinnedMeshLodVertices> Open(uint32 lod = 0) const noexcept {
        return SkinnedMeshLodVertices::Open(data, BoneCount, {}, lod, bytes.View());
    }

    SystemAllocator allocator;
    SkeletalMeshRenderData data;
    Array<uint8> bytes;
    SkinnedLodVertex vertices[VertexTotal];
    bool ready = false;
};

bool Near(const Vec3& value, const Vec3& expected, float tolerance) noexcept {
    return (value - expected).Length() <= tolerance;
}

void CheckLayout(const SkinnedLodLayout& layout) noexcept {
    SkinnedScene scene(layout);
    REQUIRE(scene.ready);
    auto opened = scene.Open();
    REQUIRE(opened);
    const SkinnedMeshLodVertices& lod = opened.Value();
    const LodLayout& base = layout.base;
    CHECK(lod.VertexCount() == VertexTotal && lod.IndexCount() == 6);
    CHECK(lod.TexCoordChannels() == base.texCoordChannels);
    CHECK(lod.HasColors() == base.colors && lod.Sections().Size() == 1);
    CHECK(lod.InfluenceSlots() == layout.influences);
    CHECK(lod.BoneMap().Size() == layout.boneMapSize);
    const float tolerance = base.wideTangents ? ShortTolerance : ByteTolerance;
    const float full = layout.wideWeights ? 65535.0f : 255.0f;
    for (uint32 vertex = 0; vertex < VertexTotal; ++vertex) {
        const SkinnedLodVertex& expected = scene.vertices[vertex];
        CHECK(lod.Position(vertex) == expected.base.position);
        CHECK(Near(lod.Tangent(vertex), expected.base.tangent, tolerance));
        CHECK(Near(lod.Normal(vertex), expected.base.normal, tolerance));
        CHECK(lod.BinormalSign(vertex) == expected.base.binormalSign);
        CHECK(lod.VertexColor(vertex) ==
              (base.colors ? expected.base.color : Color(255, 255, 255, 255)));
        for (uint32 channel = 0; channel < base.texCoordChannels; ++channel) {
            CHECK(lod.TexCoord(channel, vertex) == expected.base.uvs[channel]);
        }

        // 쓴 칸은 그 값, 빈 칸은 (0, 0)이다.
        for (uint32 slot = 0; slot < layout.influences; ++slot) {
            const SkinInfluence influence = lod.Influence(vertex, slot);
            CHECK(influence.boneMapIndex == expected.bones[slot]);
            CHECK(influence.weight == static_cast<float>(expected.weights[slot]) / full);
        }
    }

    for (usize position = 0; position < lod.IndexCount(); ++position) {
        CHECK(lod.Index(position) == Indices[position]);
    }
}

} // namespace

// 배치 조합: UV 0–3채널(half·float), 색(BGRA·RGBA), 16비트 기저, 32비트 index, 영향 8칸, 16비트
// 가중치, bone map 257(16비트 영향 번호 — 경계 256 다음).
TEST(SkinnedMeshLodVertices_DecodeEveryLayout) {
    for (uint32 channels = 0; channels <= 3; ++channels) {
        SkinnedLodLayout layout;
        layout.base.texCoordChannels = channels;
        CheckLayout(layout);
        layout.base.fullTexCoords = true;
        CheckLayout(layout);
    }

    SkinnedLodLayout layout;
    layout.base.colors = true;
    CheckLayout(layout);
    layout.base.blueFirst = false;
    layout.base.wideTangents = true;
    layout.base.wideIndices = true;
    CheckLayout(layout);
    layout.influences = MeshCookedInfluencesHigh;
    CheckLayout(layout);
    layout.wideWeights = true;
    CheckLayout(layout);
    layout.boneMapSize = MeshBoneIndex8Limit;
    CheckLayout(layout);
    layout.boneMapSize = MeshBoneIndex8Limit + 1;
    CheckLayout(layout);
    layout.influences = MeshCookedInfluencesLow;
    layout.wideWeights = false;
    CheckLayout(layout);
}

TEST(SkinnedMeshLodVertices_OpenReportsWhatIsMissing) {
    SystemAllocator allocator;
    // 렌더 데이터가 없는 에디터 패키지다.
    const SkeletalMeshRenderData editorOnly(allocator);
    CHECK(SkinnedMeshLodVertices::Open(editorOnly, BoneCount, {}, 0, {}).Error() ==
          ErrorCode::Unsupported);

    SkinnedScene scene{SkinnedLodLayout{}};
    REQUIRE(scene.ready);
    REQUIRE(scene.Open());
    CHECK(scene.Open(1).Error() == ErrorCode::NotFound);
    // byte가 모자란 데이터다.
    CHECK(SkinnedMeshLodVertices::Open(scene.data, BoneCount, {}, 0, scene.bytes.View().Left(16))
              .Error() == ErrorCode::CorruptData);
    // 뼈 수가 bone map보다 적은 메시다(렌더 데이터 검증).
    CHECK(SkinnedMeshLodVertices::Open(scene.data, 1, {}, 0, scene.bytes.View()).Error() ==
          ErrorCode::CorruptData);
    // index가 범위를 벗어났다.
    const usize indexAt = scene.data.lods[0].indices.offset;
    scene.bytes[indexAt] = VertexTotal;
    CHECK(scene.Open().Error() == ErrorCode::CorruptData);
    scene.bytes[indexAt] = 0;
    // 영향 번호가 bone map 밖이다.
    const usize boneAt = scene.data.lods[0].boneIndices.offset;
    scene.bytes[boneAt] = 2;
    CHECK(scene.Open().Error() == ErrorCode::CorruptData);
    scene.bytes[boneAt] = 0;
    // 가중치 합이 255가 아니다.
    const usize weightAt = scene.data.lods[0].boneWeights.offset;
    scene.bytes[weightAt] = static_cast<uint8>(scene.bytes[weightAt] - 1);
    CHECK(scene.Open().Error() == ErrorCode::CorruptData);
    scene.bytes[weightAt] = static_cast<uint8>(scene.bytes[weightAt] + 1);
    REQUIRE(scene.Open());
    // 영향 칸 수 3은 배치 위반이다.
    scene.data.lods[0].influencesPerVertex = 3;
    CHECK(scene.Open().Error() == ErrorCode::CorruptData);
    scene.data.lods[0].influencesPerVertex = MeshCookedInfluencesLow;
    REQUIRE(scene.Open());
    // 정점 없이 쿠킹한 LOD다(전용 서버 — 검증 앞에서 가른다).
    SkinnedRenderLod stripped(allocator);
    REQUIRE(scene.data.lods.TryPushBack(Move(stripped)));
    CHECK(SkinnedMeshLodVertices::Open(scene.data, BoneCount, {}, 1, {}).Error() ==
          ErrorCode::Unsupported);
}

// byte는 있는데 정점·index가 0인 LOD는 CPU가 읽을 것이 없다(UE bAllowCPUAccess 판정 자리 —
// Unsupported).
TEST(SkinnedMeshLodVertices_EmptyLodIsUnsupported) {
    SkinnedScene scene{SkinnedLodLayout{}};
    REQUIRE(scene.ready);
    SkinnedRenderLod& lod = scene.data.lods[0];
    lod.vertexCount = 0;
    MeshRenderStream* streams[] = {&lod.positions,   &lod.tangentBasis, &lod.boneIndices,
                                   &lod.boneWeights, &lod.indices,      &lod.texCoords[0]};
    for (MeshRenderStream* stream : streams) {
        stream->offset = 0;
        stream->byteSize = 0;
    }

    lod.sections.Clear();
    lod.data.rawBytes = 0;
    CHECK(SkinnedMeshLodVertices::Open(scene.data, BoneCount, {}, 0, {}).Error() ==
          ErrorCode::Unsupported);
}

// 무게 0 칸의 번호는 읽은 그대로다(빈 칸 — 쓰는 쪽이 건너뛴다).
TEST(SkinnedMeshLodVertices_ZeroWeightSlotsReadAsWritten) {
    SkinnedScene scene{SkinnedLodLayout{}};
    REQUIRE(scene.ready);
    auto opened = scene.Open();
    REQUIRE(opened);
    for (uint32 vertex = 0; vertex < VertexTotal; ++vertex) {
        for (uint32 slot = 1; slot + 1 < MeshCookedInfluencesLow; ++slot) {
            const SkinInfluence influence = opened.Value().Influence(vertex, slot);
            CHECK(influence.boneMapIndex == 0 && influence.weight == 0.0f);
        }
    }
}

} // namespace skinned_mesh_lod_vertices_tests_file
