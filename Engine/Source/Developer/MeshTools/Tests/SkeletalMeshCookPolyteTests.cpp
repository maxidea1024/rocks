#include "MeshCookNuggetScene.h"
#include "SkeletalMeshCookScene.h"

#include <AssetNugget/NuggetScc.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Platform/Memory.h>
#include <PolyteData/PolytePageView.h>

// 스킨 메시 쿠킹의 Polyte 단계 시험이다(Docs/Design/Polyte 8.1, 8.4절): 만드는 조건, 로드한
// 데이터의 본과 가중치, 너겟.
using namespace rocks;
namespace skeletal_mesh_cook_polyte_tests_file {

using rocks::test::mesh_cook_nugget_test::NuggetScene;
using namespace rocks::test::skeletal_mesh_cook_test;

namespace {

constexpr uint32 Segments = 64;
constexpr uint32 Rings = 32;
constexpr uint32 SphereTriangles = Segments * (Rings - 1) * 2;
constexpr float SphereRadius = 50.0f;

// Polyte를 켠 구 하나다. 정점은 높이에 따라 두 본에 나뉜다.
bool MakePolyteSphere(CookScene& scene, uint64 id, uint32 lods = 1) noexcept {
    return scene.Make(id, lods) && scene.Edit([&](SkeletalMesh& value) noexcept {
        MeshSource sphere(scene.allocator);
        if (!mesh_tools_test::BuildUvSphere(sphere, SphereRadius, Segments, Rings)) {
            return false;
        }

        const uint32 weights = AddWeights(sphere, MeshAttributeName::SkinWeights);
        for (uint32 vertex = 0; vertex < sphere.Count(MeshElement::Vertex); ++vertex) {
            const float height = sphere.Positions()[vertex].z / SphereRadius * 0.5f + 0.5f;
            const auto upper = static_cast<uint16>(math::Clamp(height, 0.0f, 1.0f) *
                                                   static_cast<float>(BoneWeightTotal));
            const BoneInfluence influences[] = {{0, static_cast<uint16>(BoneWeightTotal - upper)},
                                                {1, upper}};
            const bool bottom = upper == 0;
            const bool top = upper == BoneWeightTotal;
            const Span<const BoneInfluence> used(influences + (top ? 1 : 0), bottom || top ? 1 : 2);
            if (weights == MeshNoAttribute || !SetWeights(sphere, weights, vertex, used)) {
                return false;
            }
        }

        value.virtualGeometry.enabled = true;
        return sphere.Store(scene.sourceBulk, scene.names, value.sourceLods[0].source).IsOk();
    });
}

bool SamePackage(const CookOut& left, const CookOut& right) noexcept {
    const Span<const uint8> a = left.sink.Bytes();
    const Span<const uint8> b = right.sink.Bytes();
    return a.Size() == b.Size() && platform::MemoryEquals(a.Data(), b.Data(), a.Size());
}

bool ReadWords(const Package& package, const BulkDataRef& ref, Array<uint32>& out) noexcept {
    auto bytes = package.BulkBytes(ref);
    if (!bytes || bytes.Value().Size() % sizeof(uint32) != 0 ||
        !out.TryResize(bytes.Value().Size() / sizeof(uint32))) {
        return false;
    }

    platform::MemoryCopy(out.Data(), bytes.Value().Data(), bytes.Value().Size());
    return true;
}

} // namespace

// 프로파일과 메시가 모두 켜고, 장치가 있고, morph target이 없어야 만든다.
TEST(SkeletalMeshCookPolyte_Conditions) {
    CookScene scene;
    REQUIRE(scene.ready && MakePolyteSphere(scene, 71));
    SkeletalMeshCookProcessor processor;
    const auto cooksNone = [&](CookScene& used) noexcept {
        CookOut out(used.allocator);
        Loaded loaded;
        const SkeletalMesh* const mesh = CookAndLoad(used, processor, out, loaded);
        return mesh != nullptr && !mesh->polyte.IsPresent() && processor.PolyteBuilds() == 0 &&
               out.warnings.IsEmpty();
    };
    CHECK(cooksNone(scene));
    scene.profile.polyte = true;
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.virtualGeometry.enabled = false;
        return true;
    }));
    CHECK(cooksNone(scene));
    REQUIRE(scene.Edit([&](SkeletalMesh& value) noexcept {
        MeshSource quad(scene.allocator);
        value.virtualGeometry.enabled = true;
        return BuildRiggedQuad(quad) &&
               quad.Store(scene.sourceBulk, scene.names, value.sourceLods[0].source).IsOk();
    }));
    CHECK(cooksNone(scene));

    CookScene server("");
    REQUIRE(server.ready && MakePolyteSphere(server, 72));
    server.profile.polyte = true;
    CHECK(cooksNone(server));
}

// 쿠킹한 표와 page를 로드한 패키지에서 읽는다. 줄이지 않은 cluster는 정점마다 높이가 정한 두 본의
// 가중치가 나온다. 줄인 cluster의 정점은 합친 정점 하나의 영향을 그대로 받으므로 높이와 어긋날 수
// 있다(본과 합만 본다). 0인 영향은 적지 않는다. LOD는 그대로다.
TEST(SkeletalMeshCookPolyte_LoadsTheCookedData) {
    CookScene scene;
    REQUIRE(scene.ready && MakePolyteSphere(scene, 73));
    SkeletalMeshCookProcessor processor;
    CookOut plain(scene.allocator);
    Loaded plainLoaded;
    const SkeletalMesh* const before = CookAndLoad(scene, processor, plain, plainLoaded);
    REQUIRE(before != nullptr);
    const uint32 vertices = before->renderData.lods[0].vertexCount;

    scene.profile.polyte = true;
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.virtualGeometry.boneWeightPrecision = 12;
        return true;
    }));
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* const mesh = CookAndLoad(scene, processor, out, loaded);
    const Package* const package = scene.LoadedPackage(loaded);
    REQUIRE(mesh != nullptr && package != nullptr);
    CHECK(out.warnings.IsEmpty() && scene.EditorUntouched());
    CHECK(scene.Edit([](SkeletalMesh& value) noexcept { return !value.polyte.IsPresent(); }));
    CHECK(mesh->renderData.lods[0].vertexCount == vertices);

    const MeshPolyte& polyte = mesh->polyte;
    REQUIRE(polyte.IsPresent());
    CHECK(polyte.triangleCount == SphereTriangles && polyte.sectionCount == 1);
    CHECK(polyte.boneCount == 2 && polyte.nodeBoneWordCount != 0);
    Array<uint32> tableWords(scene.allocator);
    REQUIRE(ReadWords(*package, polyte.tables, tableWords));
    REQUIRE(PolyteTablesView::Open(tableWords.View(), polyte.TableCounts()));
    const float tolerance = 1.0f / 4095.0f + 1.0f / 255.0f + 1.0e-3f;
    uint32 leaves = 0;
    uint32 wrong = 0;
    for (usize index = 0; index < polyte.pages.Size(); ++index) {
        Array<uint32> words(scene.allocator);
        REQUIRE(ReadWords(*package, polyte.pages[index], words));
        auto page = PolytePageView::Open(words.View(), polyte.sectionCount, polyte.boneCount);
        REQUIRE(page);
        for (uint32 number = 0; number < page.Value().ClusterCount(); ++number) {
            const PolytePageCluster cluster = page.Value().Cluster(number);
            const bool leaf = cluster.lodError == 0.0f;
            leaves += leaf ? 1 : 0;
            CHECK(cluster.boneCount == cluster.influences && cluster.influences <= 2 &&
                  cluster.influences != 0);
            for (uint32 vertex = 0; vertex < cluster.vertexCount; ++vertex) {
                float upper = 0.0f;
                float total = 0.0f;
                for (uint32 at = 0; at < cluster.influences; ++at) {
                    const PolytePageInfluence influence =
                        page.Value().Influence(cluster, vertex, at);
                    // boneMap은 본 0과 1이다.
                    upper += influence.bone == 1 ? influence.weight : 0.0f;
                    total += influence.weight;
                    wrong += influence.bone > 1 ? 1 : 0;
                }

                const Vec3 position = page.Value().Position(cluster, vertex);
                const float expected = position.z / SphereRadius * 0.5f + 0.5f;
                wrong += leaf && math::Abs(upper - expected) > tolerance ? 1 : 0;
                wrong += math::Abs(total - 1.0f) > tolerance ? 1 : 0;
            }
        }
    }

    CHECK(leaves != 0 && wrong == 0);
}

// Polyte는 LOD와 다른 너겟이다. Polyte 설정만 바꾸면 LOD 너겟은 적중하고, LOD 0을 다시 빌드해도
// 결과가 같다.
TEST(SkeletalMeshCookPolyte_Nuggets) {
    CookScene scene;
    REQUIRE(scene.ready && MakePolyteSphere(scene, 74));
    scene.profile.polyte = true;
    NuggetScene nuggets(scene.allocator, "skeletal-mesh-cook-polyte");
    REQUIRE(nuggets.ready);
    SkeletalMeshCookProcessor processor;
    CookOut first(scene.allocator);
    REQUIRE(scene.Cook(processor, first, nuggets.cache.Get()));
    CHECK(processor.PolyteBuilds() == 1 && processor.Builds() == 1);
    CookOut second(scene.allocator);
    REQUIRE(scene.Cook(processor, second, nuggets.cache.Get()));
    CHECK(processor.PolyteBuilds() == 1 && processor.Builds() == 1);
    CHECK(SamePackage(first, second));
    CookOut verified(scene.allocator);
    REQUIRE(scene.Cook(processor, verified, nuggets.cache.Get(), true));
    CHECK(processor.PolyteBuilds() == 2 && SamePackage(first, verified));

    const auto usePrecision = [&](int32 precision) noexcept {
        return scene.Edit([&](SkeletalMesh& value) noexcept {
            value.virtualGeometry.boneWeightPrecision = precision;
            return true;
        });
    };
    REQUIRE(usePrecision(14));
    const uint64 builds = processor.Builds();
    CookOut changed(scene.allocator);
    REQUIRE(scene.Cook(processor, changed, nuggets.cache.Get()));
    CHECK(processor.PolyteBuilds() == 3 && processor.Builds() == builds);
    CHECK(!SamePackage(first, changed));
    CookOut fresh(scene.allocator);
    REQUIRE(scene.Cook(processor, fresh));
    CHECK(SamePackage(changed, fresh));

    // 화면 크기는 LOD의 값이라 Polyte를 다시 만들지 않는다.
    const uint64 polyteBuilds = processor.PolyteBuilds();
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.sourceLods[0].lodHysteresis = 0.5f;
        return true;
    }));
    CookOut other(scene.allocator);
    REQUIRE(scene.Cook(processor, other, nuggets.cache.Get()));
    CHECK(processor.PolyteBuilds() == polyteBuilds);
}

// Voxelize로 쿠킹한 스킨 메시는 brick마다 본의 영향을 가진다. 틀린 설정은 진단을 남기고
// 실패한다(Docs/Design/Polyte 10.5절).
TEST(SkeletalMeshCookPolyte_Voxels) {
    CookScene scene;
    REQUIRE(scene.ready && MakePolyteSphere(scene, 77));
    scene.profile.polyte = true;
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.virtualGeometry.shapePreservation = VirtualGeometryShapePreservation::Voxelize;
        value.virtualGeometry.voxelLevel = 1;
        value.virtualGeometry.numRays = 16;
        return true;
    }));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* const mesh = CookAndLoad(scene, processor, out, loaded);
    const Package* const package = scene.LoadedPackage(loaded);
    REQUIRE(mesh != nullptr && package != nullptr);
    const MeshPolyte& polyte = mesh->polyte;
    REQUIRE(polyte.IsPresent() && polyte.HasVoxels());
    CHECK(polyte.boneCount == 2);
    uint32 bricks = 0;
    uint32 lower = 0;
    uint32 wrong = 0;
    for (const BulkDataRef& ref : polyte.pages) {
        Array<uint32> words(scene.allocator);
        REQUIRE(ReadWords(*package, ref, words));
        auto page = PolytePageView::Open(words.View(), polyte.sectionCount, polyte.boneCount);
        REQUIRE(page);
        for (uint32 number = 0; number < page.Value().ClusterCount(); ++number) {
            const PolytePageCluster cluster = page.Value().Cluster(number);
            wrong += cluster.brickCount != 0 && cluster.influences == 0 ? 1 : 0;
            for (uint32 index = 0; index < cluster.brickCount; ++index) {
                float total = 0.0f;
                for (uint32 at = 0; at < cluster.influences; ++at) {
                    const PolytePageInfluence influence =
                        page.Value().Influence(cluster, index, at);
                    total += influence.weight;
                    wrong += influence.bone > 1 ? 1 : 0;
                    lower += influence.bone == 0 && influence.weight > 0.5f ? 1 : 0;
                }

                ++bricks;
                wrong += math::Abs(total - 1.0f) > 0.01f ? 1 : 0;
            }
        }
    }

    CHECK(bricks != 0 && bricks == polyte.brickCount && wrong == 0);
    // 두 본이 구를 절반씩 움직이므로 brick도 두 본에 나뉜다.
    CHECK(lower != 0 && lower < bricks);

    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.virtualGeometry.voxelLevel = -1;
        return true;
    }));
    CookOut failed(scene.allocator);
    CHECK(!scene.Cook(processor, failed) &&
          failed.failure.code == AssetDiagnosticCode::InvalidSetting);
}

// LOD 0을 줄이고 본을 빼면 Polyte도 그 결과로 만든다. LOD 너겟이 적중해 LOD 0을 다시 빌드해도
// 같다. 뒤 LOD는 같은 LOD 0을 줄인다.
TEST(SkeletalMeshCookPolyte_FollowsTheReducedLod) {
    CookScene scene;
    REQUIRE(scene.ready && MakePolyteSphere(scene, 75, 2));
    REQUIRE(scene.Edit([&](SkeletalMesh& value) noexcept {
        SkeletalMeshSourceLod& second = value.sourceLods[1];
        second.hasSource = false;
        second.source = MeshSourceData(scene.allocator);
        second.reduction.percentTriangles = 0.5f;
        second.reduction.baseLod = 0;
        return true;
    }));
    scene.profile.polyte = true;
    NuggetScene nuggets(scene.allocator, "skeletal-mesh-cook-polyte-reduced");
    REQUIRE(nuggets.ready);
    SkeletalMeshCookProcessor processor;
    const auto cook = [&](CookOut& out, Loaded& loaded) noexcept -> const SkeletalMesh* {
        const bool cooked = scene.Cook(processor, out, nuggets.cache.Get()).IsOk();
        return cooked && scene.Load(out.sink.Bytes(), loaded) ? scene.LoadedMesh(loaded) : nullptr;
    };
    CookOut plainOut(scene.allocator);
    Loaded plainLoaded;
    const SkeletalMesh* const plain = cook(plainOut, plainLoaded);
    REQUIRE(plain != nullptr && plain->renderData.lods.Size() == 2);
    REQUIRE(plain->polyte.IsPresent());
    CHECK(plain->polyte.triangleCount == SphereTriangles && plain->polyte.boneCount == 2);
    CHECK(plain->renderData.lods[1].sections[0].triangleCount < SphereTriangles);
    CHECK(processor.PolyteBuilds() == 1);

    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        SkeletalMeshSourceLod& first = value.sourceLods[0];
        first.reduction.percentTriangles = 0.5f;
        first.reduction.baseLod = 0;
        return first.bonesToRemove.TryPushBack(value.bones.bones[1].name).IsOk();
    }));
    CookOut reducedOut(scene.allocator);
    Loaded reducedLoaded;
    const SkeletalMesh* const reduced = cook(reducedOut, reducedLoaded);
    REQUIRE(reduced != nullptr && reduced->polyte.IsPresent());
    CHECK(processor.PolyteBuilds() == 2);
    const MeshRenderSection& section = reduced->renderData.lods[0].sections[0];
    CHECK(section.triangleCount < SphereTriangles);
    CHECK(reduced->polyte.triangleCount == section.triangleCount);
    CHECK(reduced->polyte.boneCount == 1 && reduced->renderData.lods[0].boneMap.Size() == 1);

    // Polyte 설정만 바꾸면 LOD는 적중하고 Polyte가 LOD 0을 다시 빌드한다.
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.virtualGeometry.boneWeightPrecision = 14;
        return true;
    }));
    const uint64 builds = processor.Builds();
    CookOut rebuilt(scene.allocator);
    REQUIRE(scene.Cook(processor, rebuilt, nuggets.cache.Get()));
    CHECK(processor.PolyteBuilds() == 3 && processor.Builds() == builds);
    CookOut fresh(scene.allocator);
    REQUIRE(scene.Cook(processor, fresh));
    CHECK(SamePackage(rebuilt, fresh));
}

} // namespace skeletal_mesh_cook_polyte_tests_file
