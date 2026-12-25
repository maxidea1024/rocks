#include "PreviewTestConfig.h"
#include "PreviewTestHost.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorViewport/EditorPreviewMesh.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

// 미리보기 메시 시험이다(Docs/Design/RocksStrata 48.4절 6): 같은 종류는 컴포넌트를 다시 씀, 종류를
// 바꾸면 앞 액터가 바로 사라짐, 빈 메시, 로드한 스킨 메시의 LOD·자세·상태, 메시를 놓기 전과 잊은
// 뒤.
namespace editor_preview_mesh_tests_file {

using namespace rocks;
using editor::EditorPreviewMesh;
using editor::EditorPreviewMeshKind;
using editor::EditorPreviewMeshState;
using editor_viewport_test::PreviewConfig;
using editor_viewport_test::PreviewHost;

namespace {

constexpr AssetId StaticAsset{Guid{0x50524d45, 1}};
constexpr AssetId OtherStaticAsset{Guid{0x50524d45, 2}};
constexpr AssetId SkinnedAssetId{Guid{0x50524d45, 3}};
constexpr usize LoadedSlots = 3;
constexpr uint32 LoadedLods = 2;

struct MeshBench {
    MeshBench() noexcept : config(host.allocator, host.types), mesh(host.allocator) {
        auto made = host.MakeWorld("Preview");
        if (host.registered && config.ready && made) {
            world = Move(made.Value());
        }
    }

    ~MeshBench() noexcept {
        mesh.Forget();
    }

    usize Actors() noexcept {
        usize count = 0;
        world->ForEachActor([&count](ObjectHandle) noexcept { ++count; });
        return count;
    }

    AssetId Shown() noexcept {
        if (mesh.Kind() == EditorPreviewMeshKind::Skeletal) {
            auto read = world->With<SkeletalMeshComponent>(
                mesh.Component(), [](SkeletalMeshComponent& value) noexcept {
                    return value.GetSkinnedAsset().asset;
                });
            return read ? read.Value() : AssetId{};
        }

        auto read = world->With<StaticMeshComponent>(
            mesh.Component(),
            [](StaticMeshComponent& value) noexcept { return value.GetStaticMesh().asset; });
        return read ? read.Value() : AssetId{};
    }

    // 스킨 메시에 LOD와 슬롯이 있는 로드 사본을 넣는다.
    bool GiveSkinned() noexcept {
        auto made = SharedPtr<SkinnedMeshShared>::TryMake(host.allocator, host.allocator);
        if (!made) {
            return false;
        }

        made.Value()->generation = 1;
        made.Value()->materialSlotCount = LoadedSlots;
        for (uint32 lod = 0; lod < LoadedLods; ++lod) {
            SkinnedMeshLodInfo info(host.allocator);
            info.hasData = true;
            if (!made.Value()->lods.TryPushBack(Move(info))) {
                return false;
            }
        }

        const SharedPtr<const SkinnedMeshShared> shared(Move(made.Value()));
        return world
            ->With<SkeletalMeshComponent>(mesh.Component(),
                                          [&](SkeletalMeshComponent& value) noexcept {
                                              return value.ApplyLoadedSkinnedMesh(
                                                  value.GetSkinnedAsset().asset, shared);
                                          })
            .IsOk();
    }

    PreviewHost host;
    PreviewConfig config;
    UniquePtr<World> world;
    EditorPreviewMesh mesh;
};

} // namespace

TEST(EditorPreviewMesh_SwitchesKind) {
    MeshBench bench;
    REQUIRE(bench.world);
    CHECK(bench.mesh.Component().IsNull());
    const usize before = bench.Actors();
    REQUIRE(bench.mesh.Show(*bench.world, EditorPreviewMeshKind::Static, StaticAsset));
    const ObjectHandle first = bench.mesh.Component();
    CHECK(!first.IsNull() && bench.Shown() == StaticAsset);
    CHECK(bench.Actors() == before + 1);

    // 같은 종류는 메시만 바꾼다.
    REQUIRE(bench.mesh.Show(*bench.world, EditorPreviewMeshKind::Static, OtherStaticAsset));
    CHECK(bench.mesh.Component() == first && bench.Shown() == OtherStaticAsset);
    CHECK(bench.Actors() == before + 1);

    // 다른 종류는 새 액터이고, World가 Tick하지 않아도 앞 액터는 바로 사라진다.
    REQUIRE(bench.mesh.Show(*bench.world, EditorPreviewMeshKind::Skeletal, SkinnedAssetId));
    CHECK(bench.mesh.Kind() == EditorPreviewMeshKind::Skeletal);
    CHECK(!(bench.mesh.Component() == first) && bench.Shown() == SkinnedAssetId);
    CHECK(bench.Actors() == before + 1);
    CHECK(!bench.world->With<StaticMeshComponent>(
        first, [](StaticMeshComponent& value) noexcept { return value.IsVisible(); }));

    REQUIRE(bench.mesh.Show(*bench.world, EditorPreviewMeshKind::Static, {}));
    CHECK(bench.Shown().IsNull() && bench.Actors() == before + 1);
}

// 메시를 놓기 전과 잊은 뒤에는 상태가 비고 갱신할 수 없다. 로드가 없는 메시도 슬롯이 없다.
TEST(EditorPreviewMesh_EmptyState) {
    MeshBench bench;
    REQUIRE(bench.world);
    CHECK(bench.mesh.Update(0).Error() == ErrorCode::NotReady);
    REQUIRE(bench.mesh.Show(*bench.world, EditorPreviewMeshKind::Skeletal, SkinnedAssetId));
    REQUIRE(bench.mesh.Update(0));
    const EditorPreviewMeshState state = bench.mesh.Read();
    CHECK(!state.isPending && !state.isLoaded && state.slots == 0);
    CHECK(bench.mesh.Update(-1).Error() == ErrorCode::InvalidArgument);
    bench.mesh.Forget();
    CHECK(bench.mesh.Component().IsNull() && !bench.mesh.Read().isLoaded);
    CHECK(bench.mesh.Update(0).Error() == ErrorCode::NotReady);
}

// 로드한 스킨 메시는 슬롯 수와 고른 LOD를 답하고, 갱신하면 Tick 없이 자세가 있다.
TEST(EditorPreviewMesh_ReadsLoadedSkinnedMesh) {
    MeshBench bench;
    REQUIRE(bench.world);
    REQUIRE(bench.mesh.Show(*bench.world, EditorPreviewMeshKind::Skeletal, SkinnedAssetId));
    REQUIRE(bench.GiveSkinned());
    REQUIRE(bench.mesh.Update(0));
    EditorPreviewMeshState state = bench.mesh.Read();
    CHECK(state.isLoaded && !state.isPending);
    CHECK(state.slots == LoadedSlots && state.lod == 0);
    auto posed = bench.world->With<SkeletalMeshComponent>(
        bench.mesh.Component(),
        [](SkeletalMeshComponent& value) noexcept { return value.HasSkinningFrame(); });
    CHECK(posed && posed.Value());

    REQUIRE(bench.mesh.Update(2));
    state = bench.mesh.Read();
    CHECK(state.lod == 1);
}

} // namespace editor_preview_mesh_tests_file
