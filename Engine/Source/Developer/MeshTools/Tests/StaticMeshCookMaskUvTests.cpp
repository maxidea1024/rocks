// 물리 재질 마스크를 쓰는 정적 메시의 쿠킹 시험이다(Docs/Design/PhysicsModule 14.10절 메시): 충돌
// 삼각형의 모서리 UV가 쿠킹한 LOD의 UV와 같고, 끈 메시에는 없으며, 너겟과 복잡 충돌 메시와 서버
// 프로파일이 같은 값을 준다.
#include "MeshCookNuggetScene.h"
#include "StaticMeshCookScene.h"

#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetKey.h>
#include <Base/InitializerList.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <Mesh/StaticMesh/StaticMeshLightmapRestrictions.h>
#include <MeshTools/StaticMeshCook.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

namespace static_mesh_cook_mask_uv_tests_file {

using namespace rocks;

namespace {

using rocks::test::mesh_cook_nugget_test::NuggetScene;
using rocks::test::static_mesh_cook_test::CookAndLoad;
using rocks::test::static_mesh_cook_test::CookOut;
using rocks::test::static_mesh_cook_test::CookScene;
using rocks::test::static_mesh_cook_test::Loaded;
using rocks::test::static_mesh_cook_test::SceneDependencies;

constexpr uint32 UvChannels = 2;
constexpr uint32 QuadCorners = 4;
constexpr usize QuadTriangles = 2;

// 소스 LOD index에 모서리마다 다른 UV 두 채널을 둔다. half로도 정확한 값이다. 라이트맵 UV를 더
// 만들지 않는다.
bool StoreQuadUvs(CookScene& scene, MemoryBulkSource& bulk, StaticMesh& mesh,
                  usize index) noexcept {
    MeshSource quad(scene.allocator);
    if (!mesh_source_test::BuildQuad(quad)) {
        return false;
    }

    auto uv = quad.AddAttribute(MeshElement::Corner, MeshAttributeName::TexCoord,
                                MeshValueType::Vec2, UvChannels);
    if (!uv) {
        return false;
    }

    for (uint32 corner = 0; corner < QuadCorners; ++corner) {
        const auto step = static_cast<float>(corner);
        quad.SetVec2(uv.Value(), 0, corner, Vec2(0.25f * step, 1.0f - 0.125f * step));
        quad.SetVec2(uv.Value(), 1, corner, Vec2(step, -step));
    }

    mesh.sourceLods[index].build.generateLightmapUVs = false;
    return quad.Store(bulk, scene.names, mesh.sourceLods[index].source).IsOk();
}

bool UseQuadUvs(CookScene& scene) noexcept {
    return scene.Edit([&](StaticMesh& value) noexcept {
        value.supportPhysicalMaterialMasks = true;
        return StoreQuadUvs(scene, scene.sourceBulk, value, 0);
    });
}

struct CookedUvs {
    explicit CookedUvs(Allocator& allocator) noexcept : bytes(allocator) {
    }

    Array<uint8> bytes;
    uint32 channels = 0;
    bool loaded = false;
    bool hasTriangles = false;
    bool fromOtherMesh = false;
};

// 쿠킹한 패키지의 충돌 UV다.
CookedUvs ReadCookedUvs(CookScene& scene, Span<const uint8> package) noexcept {
    CookedUvs uvs(scene.allocator);
    Loaded loaded;
    if (!scene.Load(package, loaded)) {
        return uvs;
    }

    const StaticMesh* mesh = scene.LoadedMesh(loaded);
    const Package* owner = scene.LoadedPackage(loaded);
    if (mesh == nullptr || owner == nullptr) {
        return uvs;
    }

    uvs.loaded = true;
    uvs.channels = mesh->cookedCollision.triangleUvChannels;
    uvs.hasTriangles = !mesh->cookedCollision.triangles.IsEmpty();
    uvs.fromOtherMesh = mesh->cookedCollision.trianglesFromOtherMesh;
    if (!mesh->cookedCollision.triangleUvs.IsEmpty()) {
        auto bytes = owner->BulkBytes(mesh->cookedCollision.triangleUvs);
        uvs.loaded = bytes && uvs.bytes.TryAppend(bytes.Value());
    }

    return uvs;
}

bool SameUvs(const CookedUvs& left, const CookedUvs& right) noexcept {
    return left.loaded && right.loaded && left.channels == right.channels &&
           left.bytes.Size() == right.bytes.Size() &&
           platform::MemoryEquals(left.bytes.Data(), right.bytes.Data(), left.bytes.Size());
}

bool SamePackage(const CookOut& left, const CookOut& right) noexcept {
    const Span<const uint8> a = left.sink.Bytes();
    const Span<const uint8> b = right.sink.Bytes();
    return a.Size() == b.Size() && platform::MemoryEquals(a.Data(), b.Data(), a.Size());
}

} // namespace

// 켠 메시는 쿠킹한 LOD에서 꺼낸 것과 같은 UV를 싣는다. 끄면 없고 나머지 충돌은 그대로다.
TEST(StaticMeshCookMaskUv_MatchesCookedLod) {
    CookScene scene;
    REQUIRE(scene.ready);
    StaticMeshCookProcessor processor;
    REQUIRE(scene.Make(31) && UseQuadUvs(scene));
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    const Package* package = scene.LoadedPackage(loaded);
    REQUIRE(package != nullptr);
    const StaticMeshRenderLod& lod = mesh->renderData.lods[0];
    REQUIRE(StaticMeshRenderLodTexCoordCount(lod) == UvChannels);
    CHECK(mesh->supportPhysicalMaterialMasks);
    CHECK(mesh->cookedCollision.triangleUvChannels == UvChannels);

    auto lodBytes = package->BulkBytes(lod.data);
    REQUIRE(lodBytes);
    Array<Vec3d> vertices(scene.allocator);
    Array<uint32> indices(scene.allocator);
    Array<Vec2> expected(scene.allocator);
    REQUIRE(ExtractStaticMeshCollisionTriangles(lod, lodBytes.Value(), vertices, indices, nullptr,
                                                &expected));
    REQUIRE(expected.Size() == QuadTriangles * 3 * UvChannels);
    REQUIRE(!mesh->cookedCollision.triangleUvs.IsEmpty());
    auto uvBytes = package->BulkBytes(mesh->cookedCollision.triangleUvs);
    REQUIRE(uvBytes);
    Array<Vec2> read(scene.allocator);
    REQUIRE(DecodeTriangleUvs(uvBytes.Value(), UvChannels, read));
    REQUIRE(read.Size() == expected.Size());
    bool varied = false;
    for (usize index = 0; index < read.Size(); ++index) {
        CHECK(read[index] == expected[index]);
        varied = varied || !(read[index] == read[0]);
    }

    // 값이 모두 같으면 위의 비교는 차례를 보지 못한다.
    CHECK(varied);

    const ContentHash triangles = mesh->cookedCollision.triangles.hash;
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.supportPhysicalMaterialMasks = false;
        return true;
    }));
    CookOut plain(scene.allocator);
    Loaded plainLoaded;
    const StaticMesh* without = CookAndLoad(scene, processor, plain, plainLoaded);
    REQUIRE(without != nullptr);
    CHECK(without->cookedCollision.triangleUvs.IsEmpty());
    CHECK(without->cookedCollision.triangleUvChannels == 0);
    CHECK(without->cookedCollision.triangles.hash == triangles);
}

// 너겟 적중과 verify는 새로 쿠킹한 것과 같다. 켜고 끄면 키가 바뀌고, UV 부분이 없거나 길이가 다른
// 적중은 받지 않는다.
TEST(StaticMeshCookMaskUv_Nuggets) {
    CookScene scene;
    REQUIRE(scene.ready);
    StaticMeshCookProcessor processor;
    REQUIRE(scene.Make(32) && UseQuadUvs(scene));
    NuggetScene nuggets(scene.allocator, "static-mesh-cook-mask-uv");
    REQUIRE(nuggets.ready);
    CookOut miss(scene.allocator);
    REQUIRE(scene.Cook(processor, miss, nuggets.cache.Get()));
    CHECK(!ReadCookedUvs(scene, miss.sink.Bytes()).bytes.IsEmpty());
    const uint64 builds = processor.Builds();
    const ContentHash key = processor.LastNuggetKey();
    CookOut hit(scene.allocator);
    REQUIRE(scene.Cook(processor, hit, nuggets.cache.Get()));
    CHECK(processor.Builds() == builds);
    CHECK(SamePackage(miss, hit));
    CookOut verified(scene.allocator);
    REQUIRE(scene.Cook(processor, verified, nuggets.cache.Get(), true));

    // UV는 마지막 부분이다. 한 byte를 빼거나 부분을 통째로 뺀다.
    for (const bool dropPart : {false, true}) {
        NuggetCacheGetResult stored =
            nuggets.cache->GetSccMember(NuggetBucketMesh, key, scene.asset);
        REQUIRE(stored.status == NuggetStatus::Hit && stored.values.Size() >= 4);
        Array<NuggetValue> broken(scene.allocator);
        const usize kept = stored.values.Size() - (dropPart ? 1 : 0);
        for (usize index = 0; index < kept; ++index) {
            NuggetValue copy(scene.allocator);
            copy.id = stored.values[index].id;
            REQUIRE(copy.bytes.TryAppend(stored.values[index].bytes.View()));
            REQUIRE(broken.TryPushBack(Move(copy)));
        }

        if (!dropPart) {
            REQUIRE(broken[broken.Size() - 1].bytes.TryPopBack());
        }

        REQUIRE(nuggets.Replace(key, scene.asset, broken));
        const uint64 before = processor.Builds();
        CookOut rebuilt(scene.allocator);
        REQUIRE(scene.Cook(processor, rebuilt, nuggets.cache.Get()));
        CHECK(processor.Builds() == before + 1);
        CHECK(SamePackage(miss, rebuilt));
    }

    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.supportPhysicalMaterialMasks = false;
        return true;
    }));
    CookOut plain(scene.allocator);
    REQUIRE(scene.Cook(processor, plain, nuggets.cache.Get()));
    CHECK(processor.LastNuggetKey() != key);
    CHECK(ReadCookedUvs(scene, plain.sink.Bytes()).bytes.IsEmpty());
}

// 복잡 충돌 메시가 있으면 그 메시의 UV다. 싣는지는 이 메시의 설정이 정한다.
TEST(StaticMeshCookMaskUv_ComplexCollisionMesh) {
    CookScene scene;
    REQUIRE(scene.ready);
    StaticMeshCookProcessor processor;
    REQUIRE(scene.Make(33) && UseQuadUvs(scene));
    CookOut own(scene.allocator);
    REQUIRE(scene.Cook(processor, own));
    const CookedUvs expected = ReadCookedUvs(scene, own.sink.Bytes());
    REQUIRE(expected.loaded && !expected.bytes.IsEmpty());

    // 이 메시는 UV가 없는 사각형이고 대상이 UV를 가진다.
    const double scale = 2.0;
    REQUIRE(scene.MakeOther(35, Span<const double>(&scale, 1)));
    REQUIRE(scene.EditOther([&](StaticMesh& value) noexcept {
        return StoreQuadUvs(scene, scene.otherBulk, value, 0);
    }));
    REQUIRE(scene.Make(34) && scene.SetComplex(scene.otherMesh));
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.supportPhysicalMaterialMasks = true;
        return true;
    }));
    SceneDependencies dependencies(scene);
    CookOut complex(scene.allocator);
    REQUIRE(scene.Cook(processor, complex, nullptr, false, &dependencies));
    const CookedUvs target = ReadCookedUvs(scene, complex.sink.Bytes());
    CHECK(SameUvs(target, expected));
    CHECK(target.fromOtherMesh && !expected.fromOtherMesh);

    REQUIRE(scene.EditOther([](StaticMesh& value) noexcept {
        value.supportPhysicalMaterialMasks = true;
        return true;
    }));
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.supportPhysicalMaterialMasks = false;
        return true;
    }));
    CookOut off(scene.allocator);
    REQUIRE(scene.Cook(processor, off, nullptr, false, &dependencies));
    const CookedUvs none = ReadCookedUvs(scene, off.sink.Bytes());
    CHECK(none.loaded && none.hasTriangles && none.bytes.IsEmpty() && none.channels == 0);
}

// 물리 설정을 켜면 모든 메시가 UV를 싣는다. 메시의 표지로 켠 것과 같은 값이고, 설정이 바뀌면 다시
// 쿠킹한다.
TEST(StaticMeshCookMaskUv_ProjectSetting) {
    CookScene scene;
    REQUIRE(scene.ready);
    StaticMeshCookProcessor processor;
    REQUIRE(scene.Make(37) && UseQuadUvs(scene));
    CookOut flagged(scene.allocator);
    REQUIRE(scene.Cook(processor, flagged));
    const CookedUvs expected = ReadCookedUvs(scene, flagged.sink.Bytes());
    REQUIRE(expected.loaded && !expected.bytes.IsEmpty());
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.supportPhysicalMaterialMasks = false;
        return true;
    }));
    NuggetScene nuggets(scene.allocator, "static-mesh-cook-setting-uv");
    REQUIRE(nuggets.ready);
    CookOut off(scene.allocator);
    REQUIRE(scene.Cook(processor, off, nuggets.cache.Get()));
    CHECK(ReadCookedUvs(scene, off.sink.Bytes()).bytes.IsEmpty());
    const ContentHash offKey = processor.LastNuggetKey();

    PhysicsSettings settings;
    settings.supportUvFromHitResults = true;
    StaticMeshCookProcessor project;
    REQUIRE(project.SetPhysicsSettings(settings));
    CookOut on(scene.allocator);
    REQUIRE(scene.Cook(project, on, nuggets.cache.Get()));
    CHECK(project.LastNuggetKey() != offKey);
    CHECK(SameUvs(ReadCookedUvs(scene, on.sink.Bytes()), expected));
    const AssetIndexEntry entry(scene.allocator);
    const auto settingsKey = [&](const CookProcessor& value) noexcept {
        NuggetKeyWriter writer;
        value.WriteSettingsKey(writer, entry);
        auto finished = writer.Finish();
        CHECK(finished);
        return finished ? finished.Value() : ContentHash{};
    };
    CHECK(settingsKey(project) != settingsKey(processor));
}

// 장치 없는 프로파일은 정점을 버리지만 충돌 UV는 남긴다.
TEST(StaticMeshCookMaskUv_ServerProfile) {
    CookScene client;
    CookScene server("");
    REQUIRE(client.ready && server.ready);
    StaticMeshCookProcessor processor;
    REQUIRE(client.Make(36) && UseQuadUvs(client));
    REQUIRE(server.Make(36) && UseQuadUvs(server));
    CookOut clientOut(client.allocator);
    REQUIRE(client.Cook(processor, clientOut));
    CookOut serverOut(server.allocator);
    Loaded loaded;
    const StaticMesh* mesh = CookAndLoad(server, processor, serverOut, loaded);
    REQUIRE(mesh != nullptr);
    CHECK(mesh->renderData.lods[0].texCoords.IsEmpty());
    const CookedUvs uvs = ReadCookedUvs(server, serverOut.sink.Bytes());
    CHECK(!uvs.bytes.IsEmpty() && uvs.channels == UvChannels);
    CHECK(SameUvs(uvs, ReadCookedUvs(client, clientOut.sink.Bytes())));
}

} // namespace static_mesh_cook_mask_uv_tests_file
