#include <LevelMeshBatching/Tests/MeshBatchTestScene.h>

#include <AssetDatabase/AssetIndex.h>
#include <Base/InitializerList.h>
#include <HlodBuild/HlodAssetHashes.h>

// 에셋 내용 해시의 범위 시험이다(Docs/Design/Hlod 3.5절 "내용 해시"). 파일 없이 내용 해시와 의존만
// 있는 색인 항목(파생 에셋)을 쓴다.
namespace rocks::mesh_batch_test::hlod_asset_hashes_file {

namespace {

constexpr uint64 RockMesh = 5921;
constexpr uint64 Heights = 5922;
constexpr uint64 HeightSource = 5923;
constexpr uint64 RockMaterial = 5924;
constexpr uint64 BaseMaterial = 5925;
constexpr uint64 NoiseFunction = 5926;
constexpr uint64 LinkedMaterial = 5927;

struct Edge {
    uint64 asset = 0;
    PackageDependencyKind kind = PackageDependencyKind::Hard;
};

struct HashScene : MeshBatchScene {
    explicit HashScene(const char* name) noexcept : MeshBatchScene(name) {
        // 메시는 높이 그림을 Build로, 슬롯의 머티리얼을 Hard로 쓴다. 머티리얼은 부모를 Hard로,
        // 부모는 함수를 Build로 쓴다.
        ready = ready &&
                Put(RockMesh, 1,
                    {{Heights, PackageDependencyKind::Build},
                     {RockMaterial, PackageDependencyKind::Hard}}) &&
                Put(Heights, 1, {{HeightSource, PackageDependencyKind::Build}}) &&
                Put(HeightSource, 1, {}) &&
                Put(RockMaterial, 1,
                    {{BaseMaterial, PackageDependencyKind::Hard},
                     {LinkedMaterial, PackageDependencyKind::Soft}}) &&
                Put(BaseMaterial, 1, {{NoiseFunction, PackageDependencyKind::Build}}) &&
                Put(NoiseFunction, 1, {}) && Put(LinkedMaterial, 1, {});
    }

    AssetIndex& Index() noexcept {
        return scene.project.index;
    }

    // id의 항목을 새로 쓴다. content가 내용을 대신한다.
    bool Put(uint64 id, uint8 content, std::initializer_list<Edge> edges) noexcept {
        AssetIndex& index = Index();
        index.RemoveUnsavedDerivedAsset(FixedId(id));
        AssetIndexEntry entry(index.GetAllocator());
        entry.id = FixedId(id);
        entry.derived = true;
        entry.hasContentHash = true;
        entry.contentHash.bytes[0] = content;
        for (const Edge& edge : edges) {
            PackageDependencyEntry dependency;
            dependency.asset = FixedId(edge.asset);
            dependency.kind = edge.kind;
            if (!entry.dependencies.TryPushBack(dependency)) {
                return false;
            }
        }

        return index.InsertDerivedAsset(Move(entry), DerivedAssetRecipe(index.GetAllocator()))
            .IsOk();
    }

    ContentHash Mesh() noexcept {
        HlodAssetHashes hashes(scene.env.allocator, scene.set->Files(), Index());
        auto hash = hashes.Mesh(FixedId(RockMesh));
        CHECK(hash);
        return hash ? hash.Value() : ContentHash{};
    }

    ContentHash Material() noexcept {
        HlodAssetHashes hashes(scene.env.allocator, scene.set->Files(), Index());
        auto hash = hashes.Material(FixedId(RockMaterial));
        CHECK(hash);
        return hash ? hash.Value() : ContentHash{};
    }
};

} // namespace

TEST(HlodAssetHashes_MeshesFollowBuildDependencies) {
    HashScene scene("hlod-hash-mesh");
    REQUIRE(scene.ready);
    const ContentHash before = scene.Mesh();
    CHECK(scene.Mesh() == before);
    // 슬롯의 머티리얼은 모양을 바꾸지 않는다.
    REQUIRE(scene.Put(RockMaterial, 2, {}));
    CHECK(scene.Mesh() == before);
    // 높이 그림이 기대는 것까지 모양에 든다.
    REQUIRE(scene.Put(HeightSource, 2, {}));
    CHECK(!(scene.Mesh() == before));
}

TEST(HlodAssetHashes_MaterialsFollowHardAndBuildDependencies) {
    HashScene scene("hlod-hash-material");
    REQUIRE(scene.ready);
    const ContentHash before = scene.Material();
    REQUIRE(scene.Put(LinkedMaterial, 2, {}));
    CHECK(scene.Material() == before);
    REQUIRE(scene.Put(NoiseFunction, 2, {}));
    CHECK(!(scene.Material() == before));
}

TEST(HlodAssetHashes_CyclesAndOrderDoNotMatter) {
    HashScene scene("hlod-hash-cycle");
    REQUIRE(scene.ready);
    REQUIRE(scene.Put(RockMaterial, 1,
                      {{BaseMaterial, PackageDependencyKind::Hard},
                       {NoiseFunction, PackageDependencyKind::Build}}) &&
            scene.Put(NoiseFunction, 1, {{RockMaterial, PackageDependencyKind::Build}}));
    const ContentHash first = scene.Material();
    REQUIRE(scene.Put(RockMaterial, 1,
                      {{NoiseFunction, PackageDependencyKind::Build},
                       {BaseMaterial, PackageDependencyKind::Hard}}));
    CHECK(scene.Material() == first);
}

TEST(HlodAssetHashes_MissingAssetsFail) {
    HashScene scene("hlod-hash-missing");
    REQUIRE(scene.ready);
    scene.Index().RemoveUnsavedDerivedAsset(FixedId(HeightSource));
    HlodAssetHashes hashes(scene.scene.env.allocator, scene.scene.set->Files(), scene.Index());
    auto hash = hashes.Mesh(FixedId(RockMesh));
    CHECK((!hash && hash.Error() == ErrorCode::NotFound));
}

} // namespace rocks::mesh_batch_test::hlod_asset_hashes_file
