#include "../Private/MeshCookVersions.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetNugget/NuggetKey.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <MeshTools/CookedShapeFormatKey.h>
#include <MeshTools/SkeletalMeshCook.h>
#include <MeshTools/StaticMeshCollisionBuild.h>
#include <MeshTools/StaticMeshCook.h>
#include <Physics/PhysicsSettings.generated.h>
#include <TestSupport/Test.h>

// 메시 쿠킹의 빌드 규칙 버전이 설정 키에 드는지 시험한다(Docs/Design/MeshAnimationAssets 5.5.2절
// 10): 결과를 바꾸는 버전이 테이블에 있고, 버전 하나만 올려도 키가 바뀌며, 처리기와 충돌 소스의
// 키가 그 테이블을 쓴다.
using namespace rocks;

namespace mesh_cook_versions_tests_file {

namespace {

using mesh_cook::MeshCookVersion;

template <class Write>
ContentHash KeyOf(Write&& write) noexcept {
    NuggetKeyWriter writer;
    write(writer);
    auto key = writer.Finish();
    CHECK(key);
    return key ? key.Value() : ContentHash{};
}

ContentHash VersionsKey(Span<const MeshCookVersion> versions) noexcept {
    return KeyOf([&](NuggetKeyWriter& writer) noexcept {
        mesh_cook::WriteMeshCookVersions(writer, versions);
    });
}

bool Contains(Span<const MeshCookVersion> versions, StringView name) noexcept {
    for (const MeshCookVersion& version : versions) {
        if (version.name == name) {
            return true;
        }
    }

    return false;
}

// 하나씩 올린 키가 모두 원래 키와 다른지다.
void CheckEachChangesKey(Span<const MeshCookVersion> versions) noexcept {
    SystemAllocator allocator;
    Array<MeshCookVersion> changed(allocator);
    REQUIRE(changed.TryAppend(versions));
    const ContentHash base = VersionsKey(versions);
    CHECK(VersionsKey(changed.View()) == base);
    for (MeshCookVersion& version : changed) {
        ++version.value;
        CHECK(VersionsKey(changed.View()) != base);
        --version.value;
    }
}

} // namespace

TEST(MeshCookVersions_EachVersionChangesKey) {
    CheckEachChangesKey(mesh_cook::StaticMeshCookVersions());
    CheckEachChangesKey(mesh_cook::SkeletalMeshCookVersions());
    CheckEachChangesKey(mesh_cook::StaticMeshCollisionVersions());
}

TEST(MeshCookVersions_ListsEveryResultVersion) {
    for (const StringView name :
         {"StaticMeshBuildVersion", "MeshMikkTSpacePatchVersion", "MeshBuildThresholdVersion",
          "MeshLightmapUvLayoutVersion", "StaticMeshReductionVersion",
          "StaticMeshVertexOrderVersion", "PolyteBuildVersion", "PolytePageLayoutVersion",
          "MeshAssemblyVersion", "ReferencedMeshVersion", "MeshDistanceFieldBuildVersion",
          "MeshCardBuildVersion"}) {
        CHECK(Contains(mesh_cook::StaticMeshCookVersions(), name));
    }

    for (const StringView name :
         {"StaticMeshBuildVersion", "SkinnedMeshBuildVersion", "MeshMikkTSpacePatchVersion",
          "MeshBuildThresholdVersion", "SkinnedMeshReductionVersion", "SkinnedMeshBonesVersion",
          "ClothCookVersion", "PolyteBuildVersion", "PolytePageLayoutVersion",
          "MeshAssemblyVersion", "StaticMeshReductionVersion"}) {
        CHECK(Contains(mesh_cook::SkeletalMeshCookVersions(), name));
    }

    for (const StringView name :
         {"StaticMeshBuildVersion", "MeshMikkTSpacePatchVersion", "MeshBuildThresholdVersion",
          "StaticMeshReductionVersion", "StaticMeshVertexOrderVersion", "PolyteBuildVersion",
          "MeshAssemblyVersion", "ReferencedMeshVersion", "MeshLightmapUvLayoutVersion"}) {
        CHECK(Contains(mesh_cook::StaticMeshCollisionVersions(), name));
    }
}

TEST(MeshCookVersions_KeysUseTables) {
    SystemAllocator allocator;
    const AssetIndexEntry entry(allocator);

    const SkeletalMeshCookProcessor skeletal;
    CHECK(KeyOf([&](NuggetKeyWriter& writer) noexcept {
              skeletal.WriteSettingsKey(writer, entry);
          }) == VersionsKey(mesh_cook::SkeletalMeshCookVersions()));

    // 정적 메시는 물리 형식과 충돌 UV 설정이 뒤에 온다.
    const StaticMeshCookProcessor staticMesh;
    const PhysicsSettings physics;
    CHECK(KeyOf([&](NuggetKeyWriter& writer) noexcept {
              staticMesh.WriteSettingsKey(writer, entry);
          }) == KeyOf([&](NuggetKeyWriter& writer) noexcept {
              mesh_cook::WriteMeshCookVersions(writer, mesh_cook::StaticMeshCookVersions());
              WriteCookedShapeFormatKey(writer, physics);
              writer.WriteBool(physics.supportUvFromHitResults);
          }));

    CHECK(KeyOf([](NuggetKeyWriter& writer) noexcept {
              WriteStaticMeshCollisionBuildKey(writer);
          }) == VersionsKey(mesh_cook::StaticMeshCollisionVersions()));
}

} // namespace mesh_cook_versions_tests_file
