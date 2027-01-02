#include "MeshToolsTestSupport.h"
#include "StaticMeshCookScene.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <MeshTools/StaticMeshScreenSizesBuild.h>

// 쿠킹하지 않고 구한 LOD 화면 크기는 쿠킹한 것과 bit까지 같다(BuildStaticMeshScreenSizes).
using namespace rocks;
namespace static_mesh_screen_sizes_build_tests_file {

using namespace rocks::test::static_mesh_cook_test;

namespace {

constexpr float Radius = 50.0f;
constexpr uint32 Segments = 32;
constexpr uint32 Rings = 16;
constexpr uint32 HeightSize = 8;

bool AddSphereLod(CookScene& scene, StaticMesh& mesh, bool first) noexcept {
    StaticMeshSourceLod lod(scene.allocator);
    MeshSource sphere(scene.allocator);
    lod.hasSource = true;
    if (!mesh_tools_test::BuildUvSphere(sphere, Radius, Segments, Rings) ||
        !sphere.Store(scene.sourceBulk, scene.names, lod.source)) {
        return false;
    }

    if (first) {
        mesh.sourceLods[0] = Move(lod);
        return true;
    }

    return mesh.sourceLods.TryPushBack(Move(lod)).IsOk();
}

bool AddReducedLod(CookScene& scene, StaticMesh& mesh, int32 baseLod) noexcept {
    StaticMeshSourceLod lod(scene.allocator);
    lod.reduction.percentTriangles = 0.4f;
    lod.reduction.baseLod = baseLod;
    lod.reduction.pixelError = 4.0f;
    return mesh.sourceLods.TryPushBack(Move(lod)).IsOk();
}

Result<void> BuildSizes(CookScene& scene, CookDependencyOpener& opener, Array<float>& out,
                        AssetDiagnostic* failure = nullptr) noexcept {
    CookContext context;
    context.allocator = &scene.allocator;
    context.registry = scene.editor.Get();
    context.access = scene.EditorAccess();
    context.profile = &scene.profile;
    context.failure = failure;
    context.dependencies = &opener;
    return BuildStaticMeshScreenSizes(context, scene.asset, out);
}

// 쿠킹한 값과 견준다. 쿠킹한 LOD의 수를 돌려주고, 다르면 0이다.
usize CompareWithCook(CookScene& scene) noexcept {
    SceneDependencies others(scene);
    SceneMeshDependencies opener(scene, others);
    Array<float> sizes(scene.allocator);
    if (!BuildSizes(scene, opener, sizes) || !scene.EditorUntouched()) {
        return 0;
    }

    StaticMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    if (!scene.Cook(processor, out, nullptr, false, &opener) ||
        !scene.Load(out.sink.Bytes(), loaded)) {
        return 0;
    }

    const StaticMesh* mesh = scene.LoadedMesh(loaded);
    if (mesh == nullptr || mesh->renderData.lods.Size() != sizes.Size()) {
        return 0;
    }

    for (usize lod = 0; lod < sizes.Size(); ++lod) {
        if (sizes[lod] != mesh->renderData.lods[lod].screenSize) {
            return 0;
        }
    }

    return sizes.Size();
}

} // namespace

TEST(StaticMeshScreenSizesBuild_MatchesTheCook) {
    CookScene scene;
    REQUIRE(scene.ready && scene.Make(300, 3));
    // 줄이는 LOD가 없는 자동 값이다.
    CHECK(CompareWithCook(scene) == 3);
    // 줄인 LOD, 그것을 또 줄인 LOD, 제 원본을 쓰는 LOD다.
    REQUIRE(scene.Make(301) && scene.Edit([&](StaticMesh& mesh) noexcept {
        return AddSphereLod(scene, mesh, true) && AddReducedLod(scene, mesh, 0) &&
               AddReducedLod(scene, mesh, 1) && AddSphereLod(scene, mesh, false);
    }));
    CHECK(CompareWithCook(scene) == 4);
    // 손으로 정한 값은 플랫폼의 것을 고른다.
    REQUIRE(scene.Edit([&](StaticMesh& mesh) noexcept {
        mesh.autoComputeLodScreenSize = false;
        for (usize lod = 0; lod < mesh.sourceLods.Size(); ++lod) {
            mesh.sourceLods[lod].screenSize.defaultValue = 1.0f / static_cast<float>(lod + 1);
        }

        auto platform = scene.names.TryIntern(scene.profile.id.View());
        return platform &&
               mesh.sourceLods[1].screenSize.perPlatform.Insert(platform.Value(), 0.75f).IsOk();
    }));
    CHECK(CompareWithCook(scene) == 4);
}

// 높이 그림으로 민 LOD 0을 줄이는 메시는 민 모양의 오차와 크기를 쓴다.
TEST(StaticMeshScreenSizesBuild_MatchesTheDisplacedCook) {
    CookScene scene;
    Array<float> heights(scene.allocator);
    for (uint32 texel = 0; texel < HeightSize * HeightSize; ++texel) {
        REQUIRE(heights.TryPushBack((texel & 2) != 0 ? 1.0f : 0.0f));
    }

    scene.profile.polyte = true;
    REQUIRE(scene.ready && scene.Make(302) &&
            scene.MakeHeightTexture(303, HeightSize, HeightSize, heights.View()) &&
            scene.Edit([&](StaticMesh& mesh) noexcept {
                mesh.virtualGeometry.enabled = true;
                mesh.virtualGeometry.trimRelativeError = 0.02f;
                return AddSphereLod(scene, mesh, true) && AddReducedLod(scene, mesh, 0);
            }) &&
            scene.SetDisplacement(0, scene.otherTexture, 4.0f, 0.5f));
    CHECK(CompareWithCook(scene) == 2);
}

TEST(StaticMeshScreenSizesBuild_Failures) {
    CookScene scene;
    REQUIRE(scene.ready && scene.Make(304));
    SceneDependencies others(scene);
    SceneMeshDependencies opener(scene, others);
    Array<float> sizes(scene.allocator);
    REQUIRE(sizes.TryPushBack(7.0f));

    // 메시를 열 수 없으면 그대로 실패하고 out을 고치지 않는다.
    AssetDiagnostic failure;
    auto missing = BuildSizes(scene, others, sizes, &failure);
    CHECK(!missing && failure.code == AssetDiagnosticCode::MissingDependency);
    CHECK(failure.related == scene.asset);
    CHECK(sizes.Size() == 1 && sizes[0] == 7.0f);

    // 원본 LOD가 있는데 쓸 것이 없으면 쿠킹처럼 실패한다.
    REQUIRE(scene.Edit([&](StaticMesh& mesh) noexcept {
        mesh.sourceLods[0] = StaticMeshSourceLod(scene.allocator);
        return true;
    }));
    failure = {};
    CHECK(!BuildSizes(scene, opener, sizes, &failure));
    CHECK(failure.code == AssetDiagnosticCode::InvalidSource);

    // 빈 메시는 LOD가 없다.
    REQUIRE(scene.Edit([](StaticMesh& mesh) noexcept {
        mesh.sourceLods.Clear();
        return true;
    }));
    REQUIRE(BuildSizes(scene, opener, sizes));
    CHECK(sizes.IsEmpty());
}

} // namespace static_mesh_screen_sizes_build_tests_file
