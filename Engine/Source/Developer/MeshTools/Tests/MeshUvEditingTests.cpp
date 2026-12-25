#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "MeshLodImportTestSupport.h"
#include "MeshToolsTestSupport.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/InitializerList.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshSource/MeshSource.h>
#include <MeshTools/MeshUvEditing.h>
#include <TestSupport/Test.h>

// 정적 메시 원본의 UV 채널 지우기 시험이다(Docs/Design/MeshEditor 16.8절).
using namespace rocks;
namespace mesh_uv_editing_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;

namespace {

using LodScene = mesh_lod_import_test::LodScene<StaticMesh>;

constexpr uint32 Channels = 4;

// 채널과 코너마다 다르고 이진수로 딱 떨어지지 않는 값이다.
Vec2 UvOf(uint32 channel, uint32 corner) noexcept {
    return Vec2(static_cast<float>(channel) + static_cast<float>(corner) / 7.0f,
                -static_cast<float>(corner) / 3.0f);
}

// UV 채널이 channels개인 정육면체다(0이면 UV가 없다).
bool MakeCube(MeshSource& out, uint32 channels) noexcept {
    if (!mesh_tools_test::BuildCubeShape(out, 100.0f)) {
        return false;
    }

    if (channels == 0) {
        return true;
    }

    const auto uv = out.AddAttribute(MeshElement::Corner, MeshAttributeName::TexCoord,
                                     MeshValueType::Vec2, static_cast<uint8>(channels));
    if (!uv) {
        return false;
    }

    for (uint32 channel = 0; channel < channels; ++channel) {
        for (uint32 corner = 0; corner < out.Count(MeshElement::Corner); ++corner) {
            out.SetVec2(uv.Value(), channel, corner, UvOf(channel, corner));
        }
    }

    return true;
}

// bulk는 함께 가리키는 사본이다.
bool CopyRefs(const MeshSourceData& from, MeshSourceData& to) noexcept {
    to.vertexCount = from.vertexCount;
    to.cornerCount = from.cornerCount;
    to.edgeCount = from.edgeCount;
    to.polygonCount = from.polygonCount;
    to.triangleCount = from.triangleCount;
    to.polygonGroupCount = from.polygonGroupCount;
    to.topology = from.topology;
    to.attributes.Clear();
    return to.attributes.TryAppend(from.attributes.View()).IsOk();
}

// data에서 UV 레코드를 찾는다.
MeshAttributeRecord* UvRecord(MeshSourceData& data, const NamePool& names) noexcept {
    const auto name = names.TryFind(MeshAttributeName::TexCoord);
    for (MeshAttributeRecord& record : data.attributes) {
        if (name && record.name == name.Value()) {
            return &record;
        }
    }

    return nullptr;
}

// 원본 LOD 하나를 더한다.
bool AddLod(StaticMesh& mesh, LodScene& scene, const MeshSourceData* source,
            bool baked = false) noexcept {
    StaticMeshSourceLod lod(scene.allocator);
    lod.hasSource = source != nullptr;
    lod.hasBakedSource = baked;
    if (source != nullptr && !CopyRefs(*source, lod.source)) {
        return false;
    }

    return mesh.sourceLods.TryPushBack(Move(lod)).IsOk();
}

const Package* OpenedPackage(EditorPackageSet& set, uint64 id) noexcept {
    const EditorPackageInfo* const info = set.Find(FixedId(id));
    if (info == nullptr) {
        return nullptr;
    }

    auto package = set.Registry().Resolve<Package>(set.Access(), info->package);
    if (!package) {
        return nullptr;
    }

    auto value = package.Value().Get();
    return value ? value.Value() : nullptr;
}

BulkDataRef RefOf(const MeshSourceData& data, uint32 channels) noexcept {
    return {.bulkId = 99, .rawBytes = uint64{8} * data.cornerCount * channels};
}

} // namespace

// 원본 없는 LOD는 앞 LOD를 줄여 만들므로 기준의 원본을 읽고, 생성 LOD의 baked는 따로 표시한다.
TEST(MeshUvEditing_CookedLod) {
    LodScene scene;
    REQUIRE(scene.ready);
    MeshSource cube(scene.allocator);
    MeshSourceData data(scene.allocator);
    REQUIRE(MakeCube(cube, 1) && cube.Store(scene.bulk, scene.names, data));
    CHECK(scene.Edit([&](StaticMesh& mesh, const MeshLodImportContext&) noexcept {
        CHECK(StaticMeshCookedLodCount(mesh) == 0u);
        CHECK(!FindStaticMeshCookedLod(mesh, 0).HasValue());
        CHECK(AddLod(mesh, scene, &data) && AddLod(mesh, scene, nullptr) &&
              AddLod(mesh, scene, nullptr, true) && AddLod(mesh, scene, &data));
        CHECK(StaticMeshCookedLodCount(mesh) == 4u);
        // LOD 1과 4는 앞 LOD를 줄인다. LOD 4의 기준은 baked를 읽는 LOD 2다.
        CHECK(AddLod(mesh, scene, nullptr));
        mesh.sourceLods[4].reduction.baseLod = 2;
        const StaticMeshCookedLod expected[] = {
            {0, 0, false}, {1, 0, false}, {2, 2, true}, {3, 3, false}, {4, 2, true}};
        for (uint32 cooked = 0; cooked < 5; ++cooked) {
            const auto lod = FindStaticMeshCookedLod(mesh, cooked);
            REQUIRE(lod.HasValue());
            CHECK(lod.Value().sourceLod == expected[cooked].sourceLod &&
                  lod.Value().dataLod == expected[cooked].dataLod &&
                  lod.Value().baked == expected[cooked].baked);
            CHECK(lod.Value().ReadsOwnSource() == (cooked == 0 || cooked == 3));
        }

        CHECK(!FindStaticMeshCookedLod(mesh, 5).HasValue());
    }));
}

// 줄일 기준이 없는 LOD는 쿠킹에서 빠져 뒤 LOD의 번호가 당겨진다.
TEST(MeshUvEditing_CookedLodWithoutReductionBase) {
    LodScene scene;
    REQUIRE(scene.ready);
    MeshSource cube(scene.allocator);
    MeshSourceData data(scene.allocator);
    REQUIRE(MakeCube(cube, 1) && cube.Store(scene.bulk, scene.names, data));
    CHECK(scene.Edit([&](StaticMesh& mesh, const MeshLodImportContext&) noexcept {
        CHECK(AddLod(mesh, scene, nullptr) && AddLod(mesh, scene, nullptr) &&
              AddLod(mesh, scene, &data));
        CHECK(StaticMeshCookedLodCount(mesh) == 1u);
        const auto lod = FindStaticMeshCookedLod(mesh, 0);
        REQUIRE(lod.HasValue());
        CHECK(lod.Value().sourceLod == 2u && lod.Value().ReadsOwnSource());
        CHECK(!FindStaticMeshCookedLod(mesh, 1).HasValue());
    }));
}

// 라이트맵 UV를 만드는 설정에서만 소스와 목적지 채널이 쓰인다. 같은 번호면 소스가 먼저다.
TEST(MeshUvEditing_LightmapUse) {
    MeshBuildSettings build;
    build.generateLightmapUVs = true;
    build.srcLightmapIndex = 1;
    build.dstLightmapIndex = 2;
    CHECK(LightmapUseOfUvChannel(build, 0) == LightmapUvUse::None);
    CHECK(LightmapUseOfUvChannel(build, 1) == LightmapUvUse::Source);
    CHECK(LightmapUseOfUvChannel(build, 2) == LightmapUvUse::Destination);
    build.dstLightmapIndex = 1;
    CHECK(LightmapUseOfUvChannel(build, 1) == LightmapUvUse::Source);
    build.srcLightmapIndex = -1;
    CHECK(LightmapUseOfUvChannel(build, 0xFFFFFFFFu) == LightmapUvUse::None);
    build.generateLightmapUVs = false;
    CHECK(LightmapUseOfUvChannel(build, 1) == LightmapUvUse::None);
}

// 쿠킹한 메시의 채널 수다. 라이트맵 UV의 목적지가 원본 채널 수 밖이면 거기까지 늘고, 최대
// 수에서 멈춘다.
TEST(MeshUvEditing_CookedChannels) {
    MeshBuildSettings build;
    build.generateLightmapUVs = true;
    build.dstLightmapIndex = 1;
    CHECK(StaticMeshCookedUvChannels(build, 1) == 2u && StaticMeshCookedUvChannels(build, 3) == 3u);
    build.dstLightmapIndex = 5;
    CHECK(StaticMeshCookedUvChannels(build, 3) == 6u);
    build.dstLightmapIndex = 100;
    CHECK(StaticMeshCookedUvChannels(build, 3) == MeshMaxTexCoords);
    build.generateLightmapUVs = false;
    CHECK(StaticMeshCookedUvChannels(build, 3) == 3u);
}

// 지운 채널보다 큰 번호만 하나씩 준다. 다른 LOD와 다른 속성은 그대로다.
TEST(MeshUvEditing_RemoveShiftsIndices) {
    for (uint32 removed = 0; removed < 3; ++removed) {
        LodScene scene;
        REQUIRE(scene.ready);
        MeshSource cube(scene.allocator);
        MeshSourceData data(scene.allocator);
        REQUIRE(MakeCube(cube, Channels) && cube.Store(scene.bulk, scene.names, data));
        CHECK(MeshSourceUvChannels(data, scene.names) == Channels);
        CHECK(scene.Edit([&](StaticMesh& mesh, const MeshLodImportContext&) noexcept {
            REQUIRE(AddLod(mesh, scene, &data) && AddLod(mesh, scene, &data));
            for (StaticMeshSourceLod& lod : mesh.sourceLods) {
                lod.build.generateLightmapUVs = false;
                lod.build.srcLightmapIndex = 0;
                lod.build.dstLightmapIndex = 2;
            }

            mesh.lightMapCoordinateIndex = 1;
            const BulkDataRef uvs = RefOf(data, Channels - 1);
            REQUIRE(RemoveStaticMeshUvChannel(mesh, scene.names, 1, removed, uvs));
            const StaticMeshSourceLod& lod = mesh.sourceLods[1];
            CHECK(lod.build.srcLightmapIndex == 0);
            CHECK(lod.build.dstLightmapIndex == (removed < 2 ? 1 : 2));
            CHECK(mesh.lightMapCoordinateIndex == (removed == 0 ? 0 : 1));
            CHECK(MeshSourceUvChannels(lod.source, scene.names) == Channels - 1);
            const MeshAttributeRecord* record = UvRecord(mesh.sourceLods[1].source, scene.names);
            REQUIRE(record != nullptr);
            CHECK(record->data == uvs && lod.source.topology == data.topology);
            for (usize index = 0; index < data.attributes.Size(); ++index) {
                const MeshAttributeRecord& kept = lod.source.attributes[index];
                CHECK(&kept == record || kept.data == data.attributes[index].data);
            }

            CHECK(mesh.sourceLods[0].build.dstLightmapIndex == 2 &&
                  MeshSourceUvChannels(mesh.sourceLods[0].source, scene.names) == Channels);
        }));
    }
}

// 거부한 편집은 아무것도 고치지 않는다.
TEST(MeshUvEditing_RemoveRejects) {
    LodScene scene;
    REQUIRE(scene.ready);
    MeshSource cube(scene.allocator);
    MeshSource single(scene.allocator);
    MeshSource bare(scene.allocator);
    MeshSourceData data(scene.allocator);
    MeshSourceData one(scene.allocator);
    MeshSourceData none(scene.allocator);
    REQUIRE(MakeCube(cube, Channels) && cube.Store(scene.bulk, scene.names, data));
    REQUIRE(MakeCube(single, 1) && single.Store(scene.bulk, scene.names, one));
    REQUIRE(MakeCube(bare, 0) && bare.Store(scene.bulk, scene.names, none));
    CHECK(MeshSourceUvChannels(none, scene.names) == 0u);
    CHECK(scene.Edit([&](StaticMesh& mesh, const MeshLodImportContext&) noexcept {
        REQUIRE(AddLod(mesh, scene, &data) && AddLod(mesh, scene, &one) &&
                AddLod(mesh, scene, &none) && AddLod(mesh, scene, nullptr));
        mesh.sourceLods[0].build.generateLightmapUVs = true;
        mesh.sourceLods[0].build.srcLightmapIndex = 1;
        mesh.sourceLods[0].build.dstLightmapIndex = 2;
        mesh.lightMapCoordinateIndex = 3;
        const BulkDataRef uvs = RefOf(data, Channels - 1);
        const auto refused = [&](uint32 lod, uint32 channel, const BulkDataRef& ref) noexcept {
            return RemoveStaticMeshUvChannel(mesh, scene.names, lod, channel, ref).Error() ==
                   ErrorCode::InvalidArgument;
        };
        CHECK(refused(0, 1, uvs) && refused(0, 2, uvs) && refused(0, Channels, uvs));
        CHECK(refused(0, 0, RefOf(data, Channels)) && refused(0, 0, BulkDataRef{}));
        CHECK(refused(1, 0, RefOf(one, 0)) && refused(2, 0, uvs));
        CHECK(refused(3, 0, uvs) && refused(4, 0, uvs));
        CHECK(mesh.sourceLods[0].build.srcLightmapIndex == 1 &&
              mesh.sourceLods[0].build.dstLightmapIndex == 2 && mesh.lightMapCoordinateIndex == 3);
        CHECK(MeshSourceUvChannels(mesh.sourceLods[0].source, scene.names) == Channels);
        CHECK(RemoveStaticMeshUvChannel(mesh, scene.names, 0, 0, uvs));
    }));
}

// 어느 채널을 빼도 남은 값이 같고 원본의 bulk는 그대로다. 둔 bulk는 뗄 수 있다.
TEST(MeshUvEditing_StageKeepsOtherChannels) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SaveScene scene(env, sources);
    REQUIRE(scene.ready);
    EditorPackageSet& set = scene.set;
    MeshSource cube(env.allocator);
    MeshSourceData data(env.allocator);
    REQUIRE(MakeCube(cube, Channels));
    MemoryBulkSource memory(env.allocator);
    REQUIRE(cube.Store(memory, env.names, data));
    CHECK(StageUvsWithoutChannel(set, FixedId(HeroId), env.names, data, 0).Error() ==
          ErrorCode::NotFound);

    REQUIRE(set.Open(FixedId(HeroId)));
    const Package* const hero = OpenedPackage(set, HeroId);
    REQUIRE(hero != nullptr);
    REQUIRE(StageMeshSource(set, FixedId(HeroId), cube, env.names, data));
    CHECK(StageUvsWithoutChannel(set, FixedId(HeroId), env.names, data, Channels).Error() ==
          ErrorCode::InvalidArgument);
    for (uint32 removed = 0; removed < Channels; ++removed) {
        auto uvs = StageUvsWithoutChannel(set, FixedId(HeroId), env.names, data, removed);
        REQUIRE(uvs);
        MeshSourceData next(env.allocator);
        REQUIRE(CopyRefs(data, next));
        MeshAttributeRecord* const record = UvRecord(next, env.names);
        REQUIRE(record != nullptr);
        record->data = uvs.Value();
        --record->channels;
        MeshSource read(env.allocator);
        REQUIRE(read.Load(next, *hero, env.names));
        const uint32 uv = read.FindAttribute(MeshElement::Corner, MeshAttributeName::TexCoord);
        REQUIRE(uv != MeshNoAttribute && read.AttributeInfo(uv).channels == Channels - 1);
        bool same = true;
        for (uint32 channel = 0; channel + 1 < Channels; ++channel) {
            for (uint32 corner = 0; corner < read.Count(MeshElement::Corner); ++corner) {
                same = same && read.GetVec2(uv, channel, corner) ==
                                   UvOf(channel < removed ? channel : channel + 1, corner);
            }
        }

        CHECK(same && MeshSourceUvChannels(data, env.names) == Channels);
        CHECK(set.UnstageBulk(FixedId(HeroId), uvs.Value()));
        CHECK(!hero->BulkBytes(uvs.Value()));
    }

    // 읽을 수 없는 bulk는 아무것도 두지 않는다.
    MeshAttributeRecord* const lost = UvRecord(data, env.names);
    REQUIRE(lost != nullptr);
    const BulkDataRef kept = lost->data;
    const usize count = set.Find(FixedId(HeroId))->store->Count();
    lost->data.bulkId = NumericLimits<uint32>::Max();
    CHECK(!StageUvsWithoutChannel(set, FixedId(HeroId), env.names, data, 0));
    CHECK(set.Find(FixedId(HeroId))->store->Count() == count);
    lost->data = kept;

    // 크기가 코너 수와 맞지 않는 bulk다.
    ++data.cornerCount;
    CHECK(StageUvsWithoutChannel(set, FixedId(HeroId), env.names, data, 0).Error() ==
          ErrorCode::CorruptData);
    CHECK(!set.Find(FixedId(HeroId))->dirty);
}

} // namespace mesh_uv_editing_tests_file
