#include "SkinnedMeshTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Math/RandomStream.h>
#include <MeshTools/Clothing/ClothSectionExtract.h>
#include <Platform/Memory.h>

// 천 섹션 추출 시험이다(Docs/Design/MeshEditor 5.4절): 용접(UE O(n²) 첫 일치와 같은 결과 — 무작위
// 점 구름 포함), 영향(가중치 0 칸은 빈 칸·이름을 더하지 않음, 가중치 / weightTotal, 이름 이어
// 붙이기), maxBoneWeights, 넓이 0 삼각형·정점 수·빈 섹션 거부(out 그대로).
using namespace rocks;
namespace cloth_section_extract_tests_file {

using namespace rocks::skinned_mesh_test;

namespace {

// 시험 본 수다(사슬 ba → bb → bc → bd).
constexpr uint32 ExtractBones = 4;

// 손으로 채우는 스킨 빌드 결과다(boneMap = 메시 본 0..3, 고정밀 영향).
struct ExtractScene {
    ExtractScene() noexcept : bones(fixture.allocator), built(fixture.allocator) {
        ready = fixture.ready && ChainBones(fixture.names, ExtractBones, bones);
        built.influencesPerVertex = MeshCookedInfluencesHigh;
        built.weightTotal = BoneWeightTotal;
        for (uint16 bone = 0; ready && bone < ExtractBones; ++bone) {
            ready = built.boneMap.TryPushBack(bone).IsOk();
        }
    }

    // 렌더 정점 하나를 더한다(영향은 앞 칸부터, 남은 칸은 (0, 0)).
    bool Vertex(const Vec3& position, Span<const BoneInfluence> influences = {}) noexcept {
        StaticMeshBuildResult& mesh = built.mesh;
        if (!mesh.positions.TryPushBack(position) ||
            !mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f))) {
            return false;
        }

        for (uint32 slot = 0; slot < built.influencesPerVertex; ++slot) {
            const BoneInfluence value =
                slot < influences.Size()
                    ? influences[slot]
                    : (slot == 0 ? BoneInfluence{0, BoneWeightTotal} : BoneInfluence{0, 0});
            if (!built.influences.TryPushBack(value)) {
                return false;
            }
        }

        return true;
    }

    bool Triangle(uint32 a, uint32 b, uint32 c) noexcept {
        return built.mesh.indices.TryPushBack(a).IsOk() &&
               built.mesh.indices.TryPushBack(b).IsOk() && built.mesh.indices.TryPushBack(c).IsOk();
    }

    // 지금까지 index·정점 [minVertex, 끝]으로 섹션을 닫는다.
    bool Section(uint32 firstIndex, uint32 minVertex) noexcept {
        MeshBuildSection section;
        section.firstIndex = firstIndex;
        section.triangleCount = static_cast<uint32>((built.mesh.indices.Size() - firstIndex) / 3);
        section.minVertex = minVertex;
        section.maxVertex = static_cast<uint32>(built.mesh.positions.Size() - 1);
        return built.mesh.sections.TryPushBack(section).IsOk();
    }

    Result<void> Extract(uint32 section, Array<Name>& names, ClothSimMesh& out,
                         MeshDiagnostic* failure = nullptr) noexcept {
        return ExtractClothSection(built, section, bones, names, out, failure);
    }

    Name Bone(uint32 index) const noexcept {
        return bones.bones[index].name;
    }

    SkinFixture fixture;
    BoneHierarchy bones;
    SkinnedMeshBuildResult built;
    bool ready = false;
};

// UE ImportToLodInternal의 O(n²) 용접이다(앞 대표 가운데 거리² <= 문턱인 첫 것).
void ReferenceWeld(Span<const Vec3> positions, Array<uint32>& remap,
                   Array<uint32>& representatives) noexcept {
    for (uint32 vertex = 0; vertex < positions.Size(); ++vertex) {
        uint32 found = static_cast<uint32>(representatives.Size());
        for (uint32 index = 0; index < representatives.Size(); ++index) {
            const Vec3& a = positions[vertex];
            const Vec3& b = positions[representatives[index]];
            const double dx = static_cast<double>(a.x) - b.x;
            const double dy = static_cast<double>(a.y) - b.y;
            const double dz = static_cast<double>(a.z) - b.z;
            if (dx * dx + dy * dy + dz * dz <= ClothExtractWeldDistanceSquared) {
                found = index;
                break;
            }
        }

        if (found == representatives.Size()) {
            (void)representatives.TryPushBack(vertex);
        }

        (void)remap.TryPushBack(found);
    }
}

bool SameBits(float a, float b) noexcept {
    return platform::BitCast<uint32>(a) == platform::BitCast<uint32>(b);
}

// 사각형(정점 0..3, 삼각형 둘)을 쓴다.
bool Quad(ExtractScene& scene, float offset, Span<const BoneInfluence> influences = {}) noexcept {
    const uint32 base = static_cast<uint32>(scene.built.mesh.positions.Size());
    return scene.Vertex(Vec3(offset, 0.0f, 0.0f), influences) &&
           scene.Vertex(Vec3(offset + 10.0f, 0.0f, 0.0f), influences) &&
           scene.Vertex(Vec3(offset + 10.0f, 10.0f, 0.0f), influences) &&
           scene.Vertex(Vec3(offset, 10.0f, 0.0f), influences) &&
           scene.Triangle(base, base + 1, base + 2) && scene.Triangle(base, base + 2, base + 3);
}

} // namespace

// 평면 섹션: 같은 위치 둘(UV 이음매)과 문턱 안 정점은 앞 대표에 붙고, index는 섹션 안 번호를 대표
// 번호로 바꾼 것이다. 위치·법선은 대표 렌더 정점 값이다.
TEST(ClothSectionExtract_WeldsSeam) {
    ExtractScene scene;
    REQUIRE(scene.ready);
    // 섹션 0(다른 섹션 — 범위 시작이 0이 아님을 본다).
    REQUIRE(Quad(scene, -100.0f) && scene.Section(0, 0));
    const uint32 firstIndex = static_cast<uint32>(scene.built.mesh.indices.Size());
    const uint32 first = static_cast<uint32>(scene.built.mesh.positions.Size());
    // 정점 4는 정점 1과 같은 위치, 정점 5는 정점 2에서 문턱 안(1e-9).
    REQUIRE(scene.Vertex(Vec3(0, 0, 0)) && scene.Vertex(Vec3(10, 0, 0)) &&
            scene.Vertex(Vec3(10, 10, 0)) && scene.Vertex(Vec3(0, 10, 0)) &&
            scene.Vertex(Vec3(10, 0, 0)) && scene.Vertex(Vec3(10.0f, 10.0f, 1.0e-9f)) &&
            scene.Vertex(Vec3(20, 0, 0)));
    REQUIRE(scene.Triangle(first, first + 1, first + 2) &&
            scene.Triangle(first, first + 2, first + 3) &&
            scene.Triangle(first + 4, first + 6, first + 5) && scene.Section(firstIndex, first));
    Array<Name> names(scene.fixture.allocator);
    ClothSimMesh out(scene.fixture.allocator);
    REQUIRE(scene.Extract(1, names, out));
    CHECK(out.positions.Size() == 5 && out.normals.Size() == 5 && out.boneData.Size() == 5);
    CHECK(out.positions[4] == Vec3(20, 0, 0) && out.positions[1] == Vec3(10, 0, 0));
    const uint32 expected[] = {0, 1, 2, 0, 2, 3, 1, 4, 2};
    REQUIRE(out.indices.Size() == 9);
    for (usize index = 0; index < 9; ++index) {
        CHECK(out.indices[index] == expected[index]);
    }

    CHECK(out.maxBoneWeights == 1 && out.fixedVertexCount == 0 && out.weightMaps.IsEmpty());
    CHECK(names.Size() == 1 && names[0] == scene.Bone(0));
}

// 무작위 점 구름(정확히 겹침·문턱 안·문턱 밖·칸 경계 근처)에서 격자 용접이 O(n²) 첫 일치와 같다.
TEST(ClothSectionExtract_WeldMatchesReference) {
    for (uint64 seed = 1; seed <= 24; ++seed) {
        ExtractScene scene;
        REQUIRE(scene.ready);
        RandomStream random(seed);
        const uint32 count = 30 + random.NextUInt32Below(200);
        for (uint32 vertex = 0; vertex < count; ++vertex) {
            Vec3 position(static_cast<float>(random.NextUInt32Below(8)) * 1.0e-6f,
                          static_cast<float>(random.NextUInt32Below(8)) * 1.0e-6f,
                          static_cast<float>(random.NextUInt32Below(4)) * 1.0e-6f);
            const uint32 kind = random.NextUInt32Below(4);
            if (kind == 1 && vertex > 0) {
                position = scene.built.mesh.positions[random.NextUInt32Below(vertex)];
            } else if (kind == 2 && vertex > 0) {
                const Vec3& near = scene.built.mesh.positions[random.NextUInt32Below(vertex)];
                position = Vec3(near.x + 5.0e-9f, near.y, near.z - 5.0e-9f);
            } else if (kind == 3) {
                // 칸 크기(1e-6) 경계 바로 옆.
                position.x += 9.99e-7f;
            }

            REQUIRE(scene.Vertex(position));
        }

        // 용접과 무관한 큰 삼각형 하나(정점 count..count+2)로 섹션을 만든다.
        REQUIRE(scene.Vertex(Vec3(1000, 0, 0)) && scene.Vertex(Vec3(0, 1000, 0)) &&
                scene.Vertex(Vec3(0, 0, 1000)));
        REQUIRE(scene.Triangle(count, count + 1, count + 2) && scene.Section(0, 0));
        Array<uint32> remap(scene.fixture.allocator);
        Array<uint32> representatives(scene.fixture.allocator);
        ReferenceWeld(scene.built.mesh.positions.View(), remap, representatives);
        Array<Name> names(scene.fixture.allocator);
        ClothSimMesh out(scene.fixture.allocator);
        REQUIRE(scene.Extract(0, names, out));
        REQUIRE(out.positions.Size() == representatives.Size());
        for (usize index = 0; index < representatives.Size(); ++index) {
            const Vec3& expected = scene.built.mesh.positions[representatives[index]];
            CHECK(SameBits(out.positions[index].x, expected.x) &&
                  SameBits(out.positions[index].y, expected.y) &&
                  SameBits(out.positions[index].z, expected.z));
        }

        CHECK(out.indices[0] == remap[count] && out.indices[1] == remap[count + 1] &&
              out.indices[2] == remap[count + 2]);
    }
}

// 정점 색: 원본에 색이 없으면 흰색이고, 있으면 대표 렌더 정점의 색을 sRGB byte로 바꾼 값이다.
TEST(ClothSectionExtract_Colors) {
    ExtractScene scene;
    REQUIRE(scene.ready);
    REQUIRE(Quad(scene, 0.0f) && scene.Vertex(Vec3(10, 0, 0)) && scene.Vertex(Vec3(20, 0, 0)) &&
            scene.Triangle(4, 5, 2) && scene.Section(0, 0));
    Array<Name> names(scene.fixture.allocator);
    ClothSimMesh out(scene.fixture.allocator);
    REQUIRE(scene.Extract(0, names, out));
    REQUIRE(out.colors.Size() == 5);
    for (const Color& color : out.colors) {
        CHECK(color == Color::White());
    }

    // 렌더 정점 4는 정점 1에 붙어 그 색이 빠진다. 범위 밖 값은 0과 255로 자른다.
    const Vec4 colors[] = {
        Vec4(1.0f, 0.0f, 0.0f, 1.0f),  Vec4(0.5f, 0.0f, 1.0f, 0.0f),  Vec4(0.0f, 0.5f, 0.0f, 1.0f),
        Vec4(2.0f, -1.0f, 0.5f, 1.0f), Vec4(0.25f, 0.5f, 0.0f, 1.0f), Vec4(0.0f, 0.0f, 0.0f, 0.0f),
    };
    REQUIRE(scene.built.mesh.colors.TryAppend(Span<const Vec4>(colors)));
    REQUIRE(scene.Extract(0, names, out));
    REQUIRE(out.colors.Size() == 5);
    CHECK(out.colors[0] == Color(255, 0, 0, 255));
    CHECK(out.colors[1] == Color(188, 0, 255, 0));
    CHECK(out.colors[2] == Color(0, 188, 0, 255));
    CHECK(out.colors[3] == Color(255, 0, 188, 255));
    CHECK(out.colors[4] == Color(0, 0, 0, 0));
}

// 영향: 가중치 0 칸에서 멈추고(남은 칸 (ClothUnusedBoneSlot, 0) — 이름을 더하지 않음), 가중치 /
// weightTotal, 이름은 기존 목록에 이어 붙이고 이미 있으면 그 번호다. maxBoneWeights는 섹션 렌더
// 정점의 최댓값(용접으로 빠진 정점 포함)이다.
TEST(ClothSectionExtract_Influences) {
    ExtractScene scene;
    REQUIRE(scene.ready);
    const BoneInfluence two[] = {{2, 40000}, {1, 25535}};
    const BoneInfluence one[] = {{3, BoneWeightTotal}};
    // 렌더 정점 4는 정점 0과 같은 위치라 빠지지만 영향 셋이 maxBoneWeights에 든다.
    const BoneInfluence three[] = {{0, 30000}, {1, 20000}, {2, 15535}};
    REQUIRE(scene.Vertex(Vec3(0, 0, 0), two) && scene.Vertex(Vec3(10, 0, 0), one) &&
            scene.Vertex(Vec3(0, 10, 0), two) && scene.Vertex(Vec3(10, 10, 0), one) &&
            scene.Vertex(Vec3(0, 0, 0), three));
    REQUIRE(scene.Triangle(0, 1, 2) && scene.Triangle(1, 3, 2) && scene.Triangle(4, 1, 3) &&
            scene.Section(0, 0));
    Array<Name> names(scene.fixture.allocator);
    REQUIRE(names.TryPushBack(scene.Bone(1)));
    ClothSimMesh out(scene.fixture.allocator);
    REQUIRE(scene.Extract(0, names, out));
    REQUIRE(names.Size() == 3 && out.boneData.Size() == 4);
    CHECK(names[0] == scene.Bone(1) && names[1] == scene.Bone(2) && names[2] == scene.Bone(3));
    const ClothVertexBones& first = out.boneData[0];
    CHECK(first.influenceCount == 2 && first.boneIndices[0] == 1 && first.boneIndices[1] == 0);
    CHECK(SameBits(first.boneWeights[0], 40000.0f / 65535.0f) &&
          SameBits(first.boneWeights[1], 25535.0f / 65535.0f));
    for (uint32 slot = 2; slot < ClothMaxBoneInfluences; ++slot) {
        CHECK(first.boneIndices[slot] == ClothUnusedBoneSlot && first.boneWeights[slot] == 0.0f);
    }

    CHECK(out.boneData[1].influenceCount == 1 && out.boneData[1].boneIndices[0] == 2 &&
          out.boneData[1].boneWeights[0] == 1.0f);
    CHECK(out.maxBoneWeights == 3);
}

// 넓이 0 삼각형(용접으로 두 꼭짓점이 겹침 포함)·정점 수 밖·빈 섹션·번호 밖은 실패이고 out·이름은
// 그대로다.
TEST(ClothSectionExtract_Rejects) {
    ExtractScene scene;
    REQUIRE(scene.ready);
    // 섹션 0: 정상 사각형, 섹션 1: 겹친 정점으로 퇴화(삼각형 1), 섹션 2: 직선 위 세 점(삼각형 0),
    // 섹션 3: 빈 섹션.
    REQUIRE(Quad(scene, 0.0f) && scene.Section(0, 0));
    uint32 index = static_cast<uint32>(scene.built.mesh.indices.Size());
    uint32 vertex = static_cast<uint32>(scene.built.mesh.positions.Size());
    REQUIRE(scene.Vertex(Vec3(0, 0, 0)) && scene.Vertex(Vec3(10, 0, 0)) &&
            scene.Vertex(Vec3(0, 10, 0)) && scene.Vertex(Vec3(10.0f, 0.0f, 1.0e-9f)));
    REQUIRE(scene.Triangle(vertex, vertex + 1, vertex + 2) &&
            scene.Triangle(vertex + 2, vertex + 1, vertex + 3) && scene.Section(index, vertex));
    index = static_cast<uint32>(scene.built.mesh.indices.Size());
    vertex = static_cast<uint32>(scene.built.mesh.positions.Size());
    REQUIRE(scene.Vertex(Vec3(0, 0, 0)) && scene.Vertex(Vec3(5, 0, 0)) &&
            scene.Vertex(Vec3(10, 0, 0)) && scene.Triangle(vertex, vertex + 1, vertex + 2) &&
            scene.Section(index, vertex));
    REQUIRE(scene.Section(static_cast<uint32>(scene.built.mesh.indices.Size()), 0));
    Array<Name> names(scene.fixture.allocator);
    REQUIRE(names.TryPushBack(scene.Bone(3)));
    ClothSimMesh out(scene.fixture.allocator);
    REQUIRE(out.positions.TryPushBack(Vec3(7, 7, 7)));
    REQUIRE(out.colors.TryPushBack(Color(1, 2, 3, 4)));
    struct Case {
        uint32 section;
        MeshIssue issue;
        uint32 index;
    };

    const Case cases[] = {{1, MeshIssue::ClothEditDegenerate, 1},
                          {2, MeshIssue::ClothEditDegenerate, 0},
                          {3, MeshIssue::ClothEditSection, 3},
                          {4, MeshIssue::ClothEditSection, 4}};
    for (const Case& value : cases) {
        MeshDiagnostic failure;
        auto extracted = scene.Extract(value.section, names, out, &failure);
        CHECK(!extracted && extracted.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.code == AssetDiagnosticCode::InvalidSetting &&
              failure.error == ErrorCode::InvalidArgument && failure.issue == value.issue &&
              failure.index == value.index);
        CHECK(out.positions.Size() == 1 && names.Size() == 1 && names[0] == scene.Bone(3));
        CHECK(out.colors.Size() == 1 && out.colors[0] == Color(1, 2, 3, 4));
    }

    // 정상 섹션은 성공한다.
    CHECK(scene.Extract(0, names, out));
    CHECK(out.positions.Size() == 4 && names.Size() == 2);
}

// 용접 뒤 정점 수가 ClothMaxSimVertices를 넘으면 ClothEditVertexCount(index = 정점 수)다. 하한(3)은
// 넓이 있는 삼각형이 하나라도 있으면 닿지 않는다(퇴화 검사가 먼저다).
TEST(ClothSectionExtract_VertexCountLimit) {
    ExtractScene scene;
    REQUIRE(scene.ready);
    // 65537개 정점: 격자 위 서로 다른 점, 삼각형은 앞 세 점 하나.
    const uint32 count = ClothMaxSimVertices + 1;
    for (uint32 vertex = 0; vertex < count; ++vertex) {
        REQUIRE(scene.Vertex(
            Vec3(static_cast<float>(vertex % 512), static_cast<float>(vertex / 512), 0.0f)));
    }

    REQUIRE(scene.Triangle(0, 1, 512) && scene.Section(0, 0));
    Array<Name> names(scene.fixture.allocator);
    ClothSimMesh out(scene.fixture.allocator);
    MeshDiagnostic failure;
    CHECK(!scene.Extract(0, names, out, &failure));
    CHECK(failure.issue == MeshIssue::ClothEditVertexCount && failure.index == count &&
          out.positions.IsEmpty());
}

} // namespace cloth_section_extract_tests_file
