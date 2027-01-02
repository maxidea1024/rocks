#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletalMeshModelingTestSupport.h"

#include <Animation/BoneHierarchy.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <SkeletonView/SkeletonSelection.h>

// 편집 사본과 에셋의 시험이다(Docs/Design/MeshModeling 3.5절, 4.4절): LOD의 원본 읽기와 쓰기,
// 적용과 되돌리기, 사본 밖의 변경, LOD 고르기, 저장과 닫기.
namespace skeletal_mesh_editing_tests_file {

using namespace skeletal_mesh_modeling_test;

// 창은 LOD의 수와 고칠 수 있는 LOD를 답하고, 고른 LOD를 바꾼다.
TEST(SkeletalMeshEditing_HostLods) {
    ModelingBench bench;
    REQUIRE(bench.ready);
    MeshEditorHost& host = bench.Host();
    CHECK(host.LodCount() == 3u && host.CanEditLod(0) && host.CanEditLod(1) &&
          !host.CanEditLod(2) && !host.CanEditLod(3));
    CHECK(host.Lod() == 0u);
    host.SetLod(1);
    CHECK(host.Lod() == 1u);

    MeshSource source(bench.Memory());
    REQUIRE(host.ReadLodSource(1, source));
    CHECK(source.Positions().Size() == 4u);
    CHECK(host.ReadLodSource(2, source).Error() == ErrorCode::NotFound);
    // 쓰기는 열린 Transaction 안에서만 된다.
    REQUIRE(host.ReadLodSource(0, source));
    CHECK(!host.WriteLodSource(0, source));
}

// 에셋까지 적용하는 수락은 되돌리기 하나이고, 되돌리면 에셋과 사본이 함께 돌아온다.
TEST(SkeletalMeshEditing_AcceptApplies) {
    ModelingBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.modeling->Editing().IsReady());
    CHECK(bench.AssetX() == 0.0 && bench.CopyX() == 0.0);
    const usize undos = bench.History().UndoCount();
    bench.modeling->StartTool("Move");
    REQUIRE(bench.Session().IsActive());
    bench.modeling->AcceptTool(true);
    CHECK(!bench.Session().IsActive() && bench.move.alive == 0u);
    CHECK(bench.AssetX() == 10.0 && bench.CopyX() == 10.0 &&
          bench.modeling->Editing().UnappliedCount() == 0u);
    CHECK(bench.History().UndoCount() == undos + 1u);

    REQUIRE(bench.History().Undo());
    bench.Frame();
    CHECK(bench.AssetX() == 0.0 && bench.CopyX() == 0.0);
    REQUIRE(bench.History().Redo());
    bench.Frame();
    CHECK(bench.AssetX() == 10.0 && bench.CopyX() == 10.0);
}

// 도구만 끝내면 사본에 남고 에셋은 그대로다. 나중에 적용하거나 버린다.
TEST(SkeletalMeshEditing_ApplyLater) {
    ModelingBench bench;
    REQUIRE(bench.ready);
    CHECK(!bench.modeling->CanApply() && !bench.modeling->HasUnapplied());
    bench.modeling->StartTool("Move");
    CHECK(bench.modeling->HasUnapplied() && !bench.modeling->CanApply());
    bench.modeling->AcceptTool(false);
    CHECK(bench.AssetX() == 0.0 && bench.CopyX() == 10.0 && bench.modeling->CanApply() &&
          bench.modeling->HasUnapplied());

    bench.modeling->DiscardChanges();
    CHECK(bench.CopyX() == 0.0 && !bench.modeling->CanApply());
    REQUIRE(bench.History().Undo());
    CHECK(bench.CopyX() == 10.0 && bench.modeling->CanApply());

    bench.modeling->ApplyChanges();
    CHECK(bench.AssetX() == 10.0 && !bench.modeling->CanApply() && !bench.modeling->HasUnapplied());
}

// 사본 밖에서 원본이 바뀌면 사본을 새로 읽는다.
TEST(SkeletalMeshEditing_OutsideChange) {
    ModelingBench bench;
    REQUIRE(bench.ready);
    MeshSource source(bench.Memory());
    REQUIRE(bench.Host().ReadLodSource(0, source));
    source.Positions()[0].x = 25.0f;
    auto token = bench.History().BeginToken("Outside Edit");
    REQUIRE(token);
    REQUIRE(bench.Host().WriteLodSource(0, source));
    REQUIRE(token.Value().End());
    bench.Frame();
    CHECK(bench.AssetX() == 25.0 && bench.CopyX() == 25.0 &&
          bench.modeling->Editing().UnappliedCount() == 0u);
}

// LOD를 바꾸면 남은 변경을 앞의 LOD에 적용하고 새 LOD의 사본을 만든다. 원본이 없는 LOD에서는 도구를
// 켤 수 없다.
TEST(SkeletalMeshEditing_ChangingLod) {
    ModelingBench bench;
    REQUIRE(bench.ready);
    bench.modeling->StartTool("Move");
    bench.Host().SetLod(1);
    CHECK(bench.Host().Lod() == 0u);
    bench.modeling->AcceptTool(false);
    bench.Host().SetLod(1);
    bench.Frame();
    CHECK(bench.modeling->Editing().Lod() == 1u && bench.AssetX(0) == 10.0 &&
          bench.AssetX(1) == 0.0 && bench.CopyX() == 0.0);

    bench.Host().SetLod(2);
    bench.Frame();
    CHECK(!bench.modeling->Editing().IsReady() && !bench.modeling->CanStartTool("Move") &&
          !bench.modeling->CanToggleTools());
    bench.Host().SetLod(0);
    bench.Frame();
    CHECK(bench.modeling->CanStartTool("Move") && bench.CopyX() == 10.0);
}

// 저장 앞에서 도구를 수락해 적용하고, 저장 뒤 같은 도구를 다시 켠다. 메시를 고치는 명령과 닫기도
// 먼저 적용한다.
TEST(SkeletalMeshEditing_SaveAndEdits) {
    ModelingBench bench;
    REQUIRE(bench.ready);
    bench.modeling->StartTool("Move");
    REQUIRE(bench.modeling->BeforeSave());
    CHECK(!bench.Session().IsActive() && bench.AssetX() == 10.0);
    bench.modeling->AfterSave();
    CHECK(bench.Session().ActiveId() == "Move" && bench.move.starts == 2u);

    // 수락할 수 없는 도구는 취소한다.
    bench.move.canAccept = false;
    bench.move.x = 20.0;
    CHECK(!bench.modeling->HasUnapplied());
    REQUIRE(bench.modeling->BeforeMeshEdit());
    CHECK(!bench.Session().IsActive() && bench.AssetX() == 10.0);

    bench.move.canAccept = true;
    bench.modeling->StartTool("Move");
    REQUIRE(bench.modeling->ApplyBeforeClose());
    CHECK(bench.AssetX() == 20.0 && !bench.modeling->HasUnapplied());
    // 켜 둔 도구가 없었으면 저장 뒤에도 켜지 않는다.
    REQUIRE(bench.modeling->BeforeSave());
    bench.modeling->AfterSave();
    CHECK(!bench.Session().IsActive());
}

// 본의 자리만 바뀌어도 사본을 새로 읽는다.
TEST(SkeletalMeshEditing_ReferencePoseChange) {
    ModelingBench bench;
    REQUIRE(bench.ready);
    const editor::SkeletalMeshEditing& editing = bench.modeling->Editing();
    REQUIRE(editing.Bones() != nullptr);
    CHECK(editing.Bones()->bones.Size() == 3u);
    const auto handX = [&editing]() noexcept {
        return editing.Bones()->referencePose[2].translation.x;
    };
    CHECK(handX() == 0.0);
    bench.modeling->StartTool("Paint");
    REQUIRE(bench.Session().IsActive());
    REQUIRE(
        bench.assets.Edit<SkeletalMesh>(bench.assets.scene.body, [](SkeletalMesh& mesh) noexcept {
            mesh.bones.referencePose[2].translation.x = 7.0;
            return true;
        }));
    bench.Frame();
    CHECK(handX() == 7.0 && !bench.Session().IsActive());
    REQUIRE(bench.assets.Undo());
    bench.Frame();
    CHECK(handX() == 0.0);
}

// 마지막으로 고른 것이 메시의 본일 때만 지금 본이 있다.
TEST(SkeletalMeshEditing_CurrentBone) {
    ModelingBench bench;
    REQUIRE(bench.ready);
    const editor::SkeletalMeshEditing& editing = bench.modeling->Editing();
    editor::SkeletonSelection& selection = bench.Host().BoneSelection();
    const auto pick = [&bench, &selection](SkeletonItemKind kind, StringView name) noexcept {
        return selection.SelectOne(bench.assets.Ref(kind, name)).IsOk();
    };
    selection.Clear();
    CHECK(!editing.CurrentBone().HasValue());
    REQUIRE(pick(SkeletonItemKind::Bone, "hand"));
    CHECK(editing.CurrentBone() == Optional<uint32>(2u));
    REQUIRE(selection.Toggle(bench.assets.Ref(SkeletonItemKind::Bone, "spine")));
    CHECK(editing.CurrentBone() == Optional<uint32>(1u));
    // 스켈레톤에만 있는 본, 가상 본, 소켓은 가중치가 없다.
    REQUIRE(pick(SkeletonItemKind::Bone, "tail"));
    CHECK(!editing.CurrentBone().HasValue());
    REQUIRE(pick(SkeletonItemKind::VirtualBone, "VB hand"));
    CHECK(!editing.CurrentBone().HasValue());
    REQUIRE(pick(SkeletonItemKind::MeshSocket, "Grip"));
    CHECK(!editing.CurrentBone().HasValue());
}

// 색의 길이는 보이는 메시의 것이어야 하고, 도구가 끝나면 지워진다.
TEST(SkeletalMeshEditing_VertexColors) {
    ModelingBench bench;
    REQUIRE(bench.ready);
    editor::SkeletalMeshEditing& editing = bench.modeling->Editing();
    bench.modeling->StartTool("Move");
    Array<LinearColor> colors(bench.Memory());
    REQUIRE(colors.TryResize(editing.ShownMesh().VertexIdLimit() + 1));
    const uint64 revision = editing.ColorRevision();
    CHECK(editing.ShowVertexColors(colors.View()).Error() == ErrorCode::InvalidArgument);
    CHECK(editing.VertexColors().IsEmpty() && editing.ColorRevision() == revision);
    REQUIRE(colors.TryResize(editing.ShownMesh().VertexIdLimit()));
    REQUIRE(editing.ShowVertexColors(colors.View()));
    CHECK(editing.VertexColors().Size() == colors.Size() && editing.ColorRevision() != revision);
    bench.modeling->CancelTool();
    CHECK(editing.VertexColors().IsEmpty());
}

// 가중치와 색의 일부만 바뀐 알림은 보이는 메시와 색을 새로 만들지 않는다.
TEST(SkeletalMeshEditing_PartialChanges) {
    ModelingBench bench;
    REQUIRE(bench.ready);
    editor::SkeletalMeshEditing& editing = bench.modeling->Editing();
    bench.modeling->StartTool("Move");
    const uint32 vertices[] = {0};
    const LinearColor red[] = {LinearColor(1.0f, 0.0f, 0.0f)};
    CHECK(editing.UpdateVertexColors(vertices, red).Error() == ErrorCode::NotReady);
    Array<LinearColor> colors(bench.Memory());
    REQUIRE(colors.TryResize(editing.ShownMesh().VertexIdLimit()));
    REQUIRE(editing.ShowVertexColors(colors.View()));

    const uint64 colorRevision = editing.ColorRevision();
    const uint64 shownRevision = editing.ShownRevision();
    REQUIRE(editing.UpdateVertexColors(vertices, red));
    REQUIRE(editing.NoteShownWeights(vertices));
    CHECK(editing.ColorRevision() == colorRevision && editing.ShownRevision() == shownRevision);
    CHECK(editing.VertexColors()[0].r == 1.0f && editing.Shown().Colors().Size() == 1u &&
          editing.Shown().Weights().Size() == 1u);

    const uint32 outside[] = {editing.ShownMesh().VertexIdLimit()};
    CHECK(editing.UpdateVertexColors(outside, red).Error() == ErrorCode::InvalidArgument);
    CHECK(editing.UpdateVertexColors(vertices, {}).Error() == ErrorCode::InvalidArgument);
}

} // namespace skeletal_mesh_editing_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
