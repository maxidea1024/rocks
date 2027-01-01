// 식물 그래프의 메시 시험이다(Docs/Design/Foliage 16.8절): 삼각형을 넘겨받기와, 에셋에서 읽기.
#include "../../../../../../Source/Runtime/Ai/Tests/AiCookedSceneSupport.h"
#include "../../../../../../Source/Runtime/Mesh/Tests/StaticMeshLodTestSupport.h"

#include <AssetRuntime/MemoryBulkSource.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Platform/PlatformMath.h>
#include <PlantGraphTools/Meshes/PlantAssetMeshes.h>
#include <TestSupport/Test.h>

namespace rocks::test {

namespace {

using namespace rocks::plant;
using namespace static_mesh_lod_test_support;

constexpr uint64 RockMesh = 0x7f61;
constexpr uint64 EmptyMesh = 0x7f62;
constexpr uint64 MissingMesh = 0x7f6f;

// 삼각형 하나인 메시와 LOD가 없는 메시를 쿠킹한 장면이다. height는 삼각형의 높이다.
struct RockScene {
    RockScene(uint64 contextHigh, float height) noexcept
        : bulk(env.allocator), cooked(env, contextHigh) {
        cooked.refreshable = true;
        isReady = env.Ready() && RegisterMeshTypes(env.modules) && AddRock(height) && AddEmpty() &&
                  cooked.Publish();
    }

    ~RockScene() {
        if (cooked.manager) {
            CHECK(cooked.manager->Shutdown());
            cooked.manager.Reset();
        }
    }

    RockScene(const RockScene&) = delete;
    RockScene& operator=(const RockScene&) = delete;

    template <class Fill>
    bool AddMesh(uint64 id, Fill&& fill) noexcept {
        ObjectRegistry& registry = *env.source;
        auto package = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(id),
                                  PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle mesh = asset_test::Make<StaticMesh>(
            registry, GeneratedType<StaticMesh>::Id(), package.Value().Handle(), "");
        return asset_test::WithBorrow<StaticMesh>(registry, mesh,
                                                  [&](StaticMesh& value) noexcept {
                                                      value.renderData.box =
                                                          Box<double>(Vec3d(-1.0, -1.0, -1.0),
                                                                      Vec3d(100.0, 100.0, 100.0));
                                                      value.renderData.sphereRadius = 200.0;
                                                      return fill(value, mesh);
                                                  }) &&
               cooked.Add(Move(package.Value()), id, &bulk);
    }

    bool AddEmpty() noexcept {
        return AddMesh(EmptyMesh, [](StaticMesh&, ObjectHandle) noexcept { return true; });
    }

    bool AddRock(float height) noexcept {
        return AddMesh(RockMesh, [&](StaticMesh& mesh, ObjectHandle handle) noexcept {
            LodVertex vertices[3];
            vertices[1].position = Vec3(50.0f, 0.0f, 0.0f);
            vertices[2].position = Vec3(0.0f, 50.0f, height);
            constexpr uint32 Triangles[] = {0, 1, 2};
            auto lod = mesh.renderData.lods.TryEmplaceBack(mesh.renderData.lods.GetAllocator());
            Array<uint8> bytes(env.allocator);
            if (!lod || !WriteLod(*lod.Value(), bytes, Span<const LodVertex>(vertices),
                                  Span<const uint32>(Triangles), LodLayout())) {
                return false;
            }

            MeshRenderSection section;
            section.triangleCount = 1;
            section.maxVertex = 2;
            auto stored = bulk.Add(Move(bytes));
            if (!stored || !lod.Value()->sections.TryPushBack(section)) {
                return false;
            }

            lod.Value()->data = stored.Value();
            return env.source->AddElement(env.source->OwnerAccess(), handle, mesh.materialSlots)
                .IsOk();
        });
    }

    SoftObjectRef<StaticMesh> Reference(uint64 id) noexcept {
        SoftObjectRef<StaticMesh> reference(env.allocator);
        CHECK(reference.TryAssign(asset_test::FixedId(id), StringView()));
        return reference;
    }

    asset_test::AssetEnv env;
    MemoryBulkSource bulk;
    ai_cooked::AiCookedScene cooked;
    bool isReady = false;
};

} // namespace

// 삼각형을 넘겨받고, 나무는 처음 열 때 만든다. 지문은 내용만 본다.
TEST(PlantSourceMesh_ChecksAndOpens) {
    SystemAllocator allocator;
    const auto fill = [&](PlantSourceMesh& mesh, const Vec3& last, uint32 lastIndex) noexcept {
        Array<Vec3> positions(allocator);
        Array<uint32> indices(allocator);
        const Vec3 corners[] = {Vec3(), Vec3(1.0f, 0.0f, 0.0f), last};
        const uint32 triangle[] = {0, 1, lastIndex};
        CHECK(positions.TryAppend(Span<const Vec3>(corners)) &&
              indices.TryAppend(Span<const uint32>(triangle)));
        return mesh.Fill(Move(positions), Move(indices)).IsOk();
    };
    const Vec3 up(0.0f, 0.0f, 1.0f);
    PlantSourceMesh mesh(allocator);
    PlantSourceMesh same(allocator);
    PlantSourceMesh other(allocator);
    REQUIRE(fill(mesh, up, 2) && fill(same, up, 2) && fill(other, up * 2.0f, 2));
    CHECK(mesh.Hash() == same.Hash() && !(mesh.Hash() == other.Hash()));
    CHECK(mesh.TriangleCount() == 1);
    auto opened = mesh.Open();
    REQUIRE(opened && opened.Value()->Indices().Size() == 3);
    CHECK(opened.Value()->Max().z == 1.0f);
    auto again = mesh.Open();
    CHECK(again && again.Value() == opened.Value());

    PlantSourceMesh bad(allocator);
    CHECK(!fill(bad, up, 3));
    CHECK(!fill(bad, Vec3(platform::PlatformMath::QuietNaN<float>(), 0.0f, 0.0f), 2));
    // 쓰이지 않는 정점은 보지 않는다.
    CHECK(fill(bad, Vec3(platform::PlatformMath::QuietNaN<float>(), 0.0f, 0.0f), 1));
}

// 처음 찾으면 불러오기를 시작하고, 끝나면 삼각형을 준다. 다시 저장하면 새 내용을 읽는다.
TEST(PlantAssetMeshes_LoadsAndFollowsTheAsset) {
    RockScene changed(0x504c4d455348ull, 80.0f);
    RockScene scene(0x504c4d455349ull, 30.0f);
    REQUIRE(changed.isReady && scene.isReady);
    AssetManager& manager = *scene.cooked.manager;
    {
        PlantAssetMeshes meshes(scene.env.allocator, manager);
        const SoftObjectRef<StaticMesh> rock = scene.Reference(RockMesh);
        CHECK(!meshes.IsLoading());
        auto first = meshes.Find(rock);
        CHECK(!first && first.Error() == ErrorCode::NotReady && meshes.IsLoading());
        REQUIRE(scene.cooked.Settle());
        CHECK(!meshes.IsLoading());
        auto loaded = meshes.Find(rock);
        REQUIRE(loaded && loaded.Value()->TriangleCount() == 1);
        auto opened = loaded.Value()->Open();
        REQUIRE(opened);
        CHECK(opened.Value()->Max().z == 30.0f);
        auto kept = meshes.Find(rock);
        CHECK(kept && kept.Value().Get() == loaded.Value().Get());

        REQUIRE(scene.cooked.Save(changed.cooked, RockMesh) && scene.cooked.Settle());
        auto stale = meshes.Find(rock);
        CHECK(!stale && stale.Error() == ErrorCode::NotReady);
        REQUIRE(scene.cooked.Settle());
        auto fresh = meshes.Find(rock);
        REQUIRE(fresh && fresh.Value()->Open());
        CHECK(fresh.Value()->Open().Value()->Max().z == 80.0f);
        CHECK(!(fresh.Value()->Hash() == loaded.Value()->Hash()));
    }

    CHECK(scene.cooked.Settle());
}

// 불러오는 동안 다시 저장해도 옛 내용으로 굳지 않는다.
TEST(PlantAssetMeshes_NoticesASaveWhileLoading) {
    RockScene changed(0x504c4d45534bull, 80.0f);
    RockScene scene(0x504c4d45534cull, 30.0f);
    REQUIRE(changed.isReady && scene.isReady);
    {
        PlantAssetMeshes meshes(scene.env.allocator, *scene.cooked.manager);
        const SoftObjectRef<StaticMesh> rock = scene.Reference(RockMesh);
        CHECK(!meshes.Find(rock) && meshes.IsLoading());
        REQUIRE(scene.cooked.Save(changed.cooked, RockMesh));
        auto found = meshes.Find(rock);
        for (uint32 round = 0; round < 4 && !found && found.Error() == ErrorCode::NotReady;
             ++round) {
            REQUIRE(scene.cooked.Settle());
            found = meshes.Find(rock);
        }

        REQUIRE(found && found.Value()->Open());
        CHECK(found.Value()->Open().Value()->Max().z == 80.0f);
        CHECK(!meshes.IsLoading());
    }

    CHECK(scene.cooked.Settle());
}

// 읽을 수 없는 메시는 그 까닭을 돌려주고, 기다리는 것으로 세지 않는다.
TEST(PlantAssetMeshes_TellsWhyAMeshCannotBeRead) {
    RockScene scene(0x504c4d45534aull, 30.0f);
    REQUIRE(scene.isReady);
    {
        PlantAssetMeshes meshes(scene.env.allocator, *scene.cooked.manager);
        auto missing = meshes.Find(scene.Reference(MissingMesh));
        for (uint32 round = 0; round < 2 && !missing && missing.Error() == ErrorCode::NotReady;
             ++round) {
            REQUIRE(scene.cooked.Settle());
            missing = meshes.Find(scene.Reference(MissingMesh));
        }

        CHECK(!missing && missing.Error() == ErrorCode::NotFound);
        auto empty = meshes.Find(scene.Reference(EmptyMesh));
        CHECK(!empty && empty.Error() == ErrorCode::NotReady);
        REQUIRE(scene.cooked.Settle());
        empty = meshes.Find(scene.Reference(EmptyMesh));
        CHECK(!empty && empty.Error() != ErrorCode::NotReady);
        CHECK(!meshes.IsLoading());
    }

    CHECK(scene.cooked.Settle());
}

} // namespace rocks::test
