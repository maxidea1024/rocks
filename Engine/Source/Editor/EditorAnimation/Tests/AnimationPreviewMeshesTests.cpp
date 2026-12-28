#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Preview/AnimationPreviewMeshes.h"
#include "AnimationPreviewMeshTestSupport.h"

#include <EditorBackend/AssetEditing/AssetOperationReport.h>

// 미리 보기에 쓸 메시를 고르는 순서다(Docs/Design/AnimationGraph 23.4절).
namespace animation_preview_meshes_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_preview_mesh_test_support;

namespace {

using Issue = AnimationPreviewMeshIssue;

struct MeshesBench : EditsBench {
    MeshesBench() noexcept {
        ready = ready && MakePreviewMeshes(*this);
    }

    bool SetSkeleton(uint64 mesh, uint64 skeleton) noexcept {
        return SetMeshSkeleton(*this, mesh, skeleton);
    }

    AnimationPreviewMeshPick Find(uint64 own, uint64 skeleton = SkeletonId) noexcept {
        const auto found =
            AnimationPreviewMeshes::Find(Packages(), skeleton == 0 ? AssetId{} : FixedId(skeleton),
                                         own == 0 ? AssetId{} : FixedId(own), env.allocator);
        CHECK(found);
        return found ? found.Value() : AnimationPreviewMeshPick{};
    }

    bool Picks(uint64 own, uint64 expected, Issue issue = Issue::None) noexcept {
        const AnimationPreviewMeshPick pick = Find(own);
        return pick.mesh == FixedId(expected) && pick.issue == issue;
    }
};

} // namespace

TEST(EditorAnimation_PreviewMeshPick) {
    MeshesBench bench;
    REQUIRE(bench.ready);
    // 대소문자를 가리면 bear가 뒤고, 만든 순서면 bear가 앞이다.
    CHECK(bench.Picks(0, AntId) && bench.Picks(BearId, BearId));
    CHECK(bench.Picks(HorseId, AntId, Issue::OtherSkeleton));
    CHECK(bench.Picks(MissingMeshId, AntId, Issue::Missing));
    CHECK(bench.Picks(WalkId, AntId, Issue::NotSkeletalMesh));

    // 스켈레톤이 없으면 적어 둔 메시도 쓰지 않는다.
    const AnimationPreviewMeshPick none = bench.Find(BearId, 0);
    CHECK(none.mesh.IsNull() && none.issue == Issue::None);
}

TEST(EditorAnimation_PreviewMeshCollect) {
    MeshesBench bench;
    REQUIRE(bench.ready);
    Array<AssetId> meshes(bench.env.allocator);
    REQUIRE(meshes.TryPushBack(FixedId(WalkId)));
    REQUIRE(AnimationPreviewMeshes::Collect(bench.Packages(), FixedId(SkeletonId), meshes));
    REQUIRE(meshes.Size() == 3);
    CHECK(meshes[0] == FixedId(WalkId) && meshes[1] == FixedId(AntId) &&
          meshes[2] == FixedId(BearId));

    // 맞는 스켈레톤이 없거나 스켈레톤이 비었다.
    REQUIRE(AnimationPreviewMeshes::Collect(bench.Packages(), FixedId(MissingMeshId), meshes) &&
            AnimationPreviewMeshes::Collect(bench.Packages(), AssetId{}, meshes));
    CHECK(meshes.Size() == 3 && bench.Find(0, MissingMeshId).mesh.IsNull());
}

// 열린 메시는 저장하지 않은 스켈레톤을 본다.
TEST(EditorAnimation_PreviewMeshUnsavedSkeleton) {
    MeshesBench bench;
    REQUIRE(bench.ready && bench.SetSkeleton(AntId, OtherSkeletonId));
    CHECK(bench.Picks(0, BearId) && bench.Picks(AntId, BearId, Issue::OtherSkeleton));
    REQUIRE(bench.SetSkeleton(HorseId, SkeletonId));
    CHECK(bench.Picks(0, HorseId));
}

TEST(EditorAnimation_PreviewMeshDeleted) {
    MeshesBench bench;
    REQUIRE(bench.ready);
    AssetOperationReport report(bench.env.allocator);
    REQUIRE(bench.assets.session.Delete("/Game/Ant", AssetDeleteMode::Normal, report));
    CHECK(bench.Picks(AntId, BearId, Issue::Missing));
    REQUIRE(bench.assets.session.Delete("/Game/bear", AssetDeleteMode::Normal, report));
    const AnimationPreviewMeshPick none = bench.Find(BearId);
    CHECK(none.mesh.IsNull() && none.issue == Issue::Missing);
}

} // namespace animation_preview_meshes_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
