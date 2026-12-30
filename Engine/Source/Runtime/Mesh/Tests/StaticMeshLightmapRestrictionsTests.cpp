#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Mesh/StaticMesh/StaticMeshLightmapRestrictions.h>
#include <MeshSource/MeshSourceTypes.h>
#include <TestSupport/Test.h>

// 정적 메시 라이트맵 설정 제약 시험이다(Docs/Design/Ignis 14.7.3·14.7.5절 IG2b, UE
// UStaticMesh::EnforceLightmapRestrictions): 해상도 하한, render 경로(정점 0 LOD 건너뜀·채널 0은
// 1·LOD 없음), 원본 경로(생성 LOD 건너뜀·원본 없는 LOD·baseLod 범위 밖·코너 없는 원본·UV 속성
// 없음·생성 켬의 dst + 1), 쿠킹 LOD UV 채널 수.
using namespace rocks;
namespace static_mesh_lightmap_restrictions_tests_file {

StaticMeshLightmapSettings Render(const StaticMesh& mesh,
                                  Span<const StaticMeshLodUvInfo> lods) noexcept {
    return EnforceStaticMeshLightmapRestrictions(mesh, lods);
}

// 해상도 0 → 4, 4 이상은 그대로. 좌표 번호는 채널 수 − 1까지 자른다.
TEST(StaticMeshLightmapRestrictions_RenderPath) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    mesh.lightMapResolution = 0;
    mesh.lightMapCoordinateIndex = 3;
    const StaticMeshLodUvInfo two[] = {{24, 2}};
    StaticMeshLightmapSettings applied = Render(mesh, two);
    CHECK(applied.lightMapResolution == 4);
    CHECK(applied.lightMapCoordinateIndex == 1);
    CHECK(applied.changed);

    // 정점 0인 LOD는 건너뛰고, 채널 0은 1로 센다.
    const StaticMeshLodUvInfo stripped[] = {{0, 1}, {24, 3}, {12, 0}};
    mesh.lightMapResolution = 64;
    applied = Render(mesh, stripped);
    CHECK(applied.lightMapResolution == 64);
    CHECK(applied.lightMapCoordinateIndex == 0);

    // 가장 적은 LOD를 따른다(상한 4).
    const StaticMeshLodUvInfo many[] = {{24, 8}, {12, 3}};
    applied = Render(mesh, many);
    CHECK(applied.lightMapCoordinateIndex == 2);

    // 모든 LOD 정점 0이면 상한 4 그대로(UE와 같다), 빌드한 LOD가 없으면 1.
    const StaticMeshLodUvInfo empty[] = {{0, 2}};
    mesh.lightMapCoordinateIndex = 7;
    CHECK(Render(mesh, empty).lightMapCoordinateIndex == 3);
    CHECK(Render(mesh, {}).lightMapCoordinateIndex == 0);

    // 바뀌지 않으면 changed는 거짓이다.
    mesh.lightMapCoordinateIndex = 1;
    applied = Render(mesh, two);
    CHECK(!applied.changed);
    CHECK(applied.lightMapResolution == 64 && applied.lightMapCoordinateIndex == 1);
}

// 쿠킹 LOD의 UV stream이 담는 채널 수(쌍 stream 둘, 마지막이 2성분이면 하나).
TEST(StaticMeshLightmapRestrictions_RenderLodTexCoordCount) {
    SystemAllocator allocator;
    StaticMeshRenderLod lod(allocator);
    CHECK(StaticMeshRenderLodTexCoordCount(lod) == 0);
    MeshRenderStream pair;
    pair.vertexFormat = static_cast<uint32>(graphics::VertexFormat::Half4);
    MeshRenderStream single;
    single.vertexFormat = static_cast<uint32>(graphics::VertexFormat::Float2);
    REQUIRE(lod.texCoords.TryPushBack(pair));
    CHECK(StaticMeshRenderLodTexCoordCount(lod) == 2);
    REQUIRE(lod.texCoords.TryPushBack(single));
    CHECK(StaticMeshRenderLodTexCoordCount(lod) == 3);
}

#if ROCKS_WITH_EDITOR_DATA
// 원본 LOD 하나(원본 있음, 코너 corners, TexCoord 채널 channels — 0이면 속성 없음)를 더한다.
bool AddSourceLod(StaticMesh& mesh, NamePool& names, uint32 corners, uint8 channels,
                  bool generate) noexcept {
    StaticMeshSourceLod lod(mesh.sourceLods.GetAllocator());
    lod.hasSource = true;
    lod.source.cornerCount = corners;
    lod.build.generateLightmapUVs = generate;
    if (channels != 0) {
        auto name = names.TryIntern(MeshAttributeName::TexCoord);
        if (!name) {
            return false;
        }

        MeshAttributeRecord record;
        record.name = name.Value();
        record.element = MeshElement::Corner;
        record.type = MeshValueType::Vec2;
        record.channels = channels;
        if (!lod.source.attributes.TryPushBack(record)) {
            return false;
        }
    }

    return static_cast<bool>(mesh.sourceLods.TryPushBack(Move(lod)));
}

TEST(StaticMeshLightmapRestrictions_SourcePath) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());

    // LOD가 없으면 1채널.
    StaticMesh none(allocator);
    none.lightMapCoordinateIndex = 2;
    CHECK(EnforceStaticMeshLightmapRestrictionsFromSource(none, names).lightMapCoordinateIndex ==
          0);

    // 생성 끔: 원본 채널 수(2) → 좌표 번호 1까지. 생성 켬(dst 1)도 max(2, 2).
    StaticMesh mesh(allocator);
    mesh.lightMapCoordinateIndex = 3;
    REQUIRE(AddSourceLod(mesh, names, 24, 2, false));
    CHECK(EnforceStaticMeshLightmapRestrictionsFromSource(mesh, names).lightMapCoordinateIndex ==
          1);

    // 생성 켬, dst 3 → 채널 4.
    mesh.sourceLods[0].build.generateLightmapUVs = true;
    mesh.sourceLods[0].build.dstLightmapIndex = 3;
    CHECK(EnforceStaticMeshLightmapRestrictionsFromSource(mesh, names).lightMapCoordinateIndex ==
          3);

    // UV 속성이 없는 LOD는 1채널로 센다(생성 끔).
    REQUIRE(AddSourceLod(mesh, names, 24, 0, false));
    CHECK(EnforceStaticMeshLightmapRestrictionsFromSource(mesh, names).lightMapCoordinateIndex ==
          0);

    // 코너가 없는 원본은 건너뛴다.
    mesh.sourceLods[1].source.cornerCount = 0;
    CHECK(EnforceStaticMeshLightmapRestrictionsFromSource(mesh, names).lightMapCoordinateIndex ==
          3);
}

TEST(StaticMeshLightmapRestrictions_SourcePathGeneratedLods) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    StaticMesh mesh(allocator);
    mesh.lightMapCoordinateIndex = 3;
    REQUIRE(AddSourceLod(mesh, names, 24, 4, false));

    // 원본 없는 생성 LOD(base 0)는 base가 따로 세므로 건너뛴다.
    StaticMeshSourceLod generated(allocator);
    generated.reduction.baseLod = 0;
    REQUIRE(mesh.sourceLods.TryPushBack(Move(generated)));
    CHECK(EnforceStaticMeshLightmapRestrictionsFromSource(mesh, names).lightMapCoordinateIndex ==
          3);

    // 생성 LOD의 base가 자기면 그 원본을 본다 — 원본이 없으므로 1채널로 끝낸다.
    mesh.sourceLods[1].reduction.baseLod = 1;
    CHECK(EnforceStaticMeshLightmapRestrictionsFromSource(mesh, names).lightMapCoordinateIndex ==
          0);

    // base가 LOD 수 밖이어도 건너뛴다(자기가 아니므로).
    mesh.sourceLods[1].reduction.baseLod = 9;
    CHECK(EnforceStaticMeshLightmapRestrictionsFromSource(mesh, names).lightMapCoordinateIndex ==
          3);
}
#endif

} // namespace static_mesh_lightmap_restrictions_tests_file
