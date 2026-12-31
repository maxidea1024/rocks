#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphMachineTestBench.h"
#include "AnimationPreviewMeshTestSupport.h"

#include <EditorFramework/Shell/AssetEditorSampleArgs.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>

// 셸 self-test가 쓰는 그래프 창의 검사와 그 에셋의 시험이다(Docs/Design/AnimationGraph 24.9절).
// 재생은 장면이 있는 셸 self-test가 본다.
namespace animation_graph_self_check_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;

namespace {

namespace mesh_support = rocks::editor::animation_preview_mesh_test_support;

constexpr StringView SamplePath = "/Game/Sample";
constexpr uint64 LostMeshId = 0x9299;

struct SelfCheckBench : MachineWindowBench {
    Result<AssetId> MakeSample(uint64 mesh) noexcept {
        return extensions.MakeAssetEditorSample(
            ObjectTypeIdOf<AnimationGraph>(), {.path = SamplePath, .skeletalMesh = FixedId(mesh)});
    }

    // 검사가 만드는 클립은 마지막 본을 숙이므로 스켈레톤에 본이 있어야 한다.
    bool AddBones() noexcept {
        return assets.Change<Skeleton>(assets.Asset(SkeletonId), [this](Skeleton& value) noexcept {
            return mesh_support::AddPreviewBones(assets, value.bones);
        }) && assets.Save(SkeletonId);
    }

    bool SelfCheck(bool isNew) noexcept {
        return extensions.RunAssetEditorSelfCheck(
            ObjectTypeIdOf<AnimationGraph>(), *content.element,
            {.scratchProject = isNew,
             .capture =
                 PanelSelfCheckCapture::CreateLambda([](StringView) noexcept { return true; }),
             .drawFrames =
                 PanelSelfCheckDrawFrames::CreateLambda([this]() noexcept { return Settle(); })});
    }
};

} // namespace

// 만든 그래프는 메시의 스켈레톤을 쓰고, 그 메시로 미리 본다.
TEST(EditorAnimation_GraphSampleUsesTheMesh) {
    SelfCheckBench bench;
    REQUIRE(bench.ready && mesh_support::MakePreviewMeshes(bench.assets) && bench.Register());
    const auto made = bench.MakeSample(mesh_support::HorseId);
    REQUIRE(made);
    bench.graphAsset = made.Value();
    ObjectHandle skeleton;
    AssetId mesh;
    usize graphs = 0;
    REQUIRE(bench.ReadGraph([&](const AnimationGraph& graph) noexcept {
        skeleton = graph.skeleton.Handle();
        mesh = graph.previewMesh.asset;
        graphs = graph.document.graphs.Size();
    }));
    CHECK(skeleton == bench.assets.Asset(OtherSkeletonId) &&
          mesh == FixedId(mesh_support::HorseId) && graphs == 1);
    CHECK(!bench.assets.Packages().Find(bench.graphAsset)->dirty);

    CHECK(bench.MakeSample(LostMeshId).Error() == ErrorCode::NotFound);
    bench.extensions.AttachAssetSession(nullptr);
    CHECK(bench.MakeSample(mesh_support::HorseId).Error() == ErrorCode::NotReady);
}

// 장면이 없는 셸에서도 그래프는 끝까지 채운다. 재생을 볼 수 없으므로 검사는 실패로 끝난다.
TEST(EditorAnimation_GraphSelfCheckFillsTheGraph) {
    SelfCheckBench bench;
    REQUIRE(bench.ready && bench.AddBones() && bench.OpenMembers());
    // 빈 그래프는 저장해 둔 그래프가 아니다.
    CHECK(!bench.SelfCheck(/*isNew*/ false));
    CHECK(!bench.SelfCheck(/*isNew*/ true));

    CHECK(bench.Checker().ErrorCount() == 0);
    CHECK(bench.HasParameters("Moving"));
    CHECK(bench.KeyOf(AnimationGraphMemberKind::Graph, "Idle") != NoAnimationGraphMemberKey &&
          bench.KeyOf(AnimationGraphMemberKind::Graph, "Walk") != NoAnimationGraphMemberKey);
    // 마지막에 상태 기계의 그래프를 보인다: 시작, 상태 둘, 전이다.
    usize nodes = 0;
    CHECK(bench.ReadShown(
        [&nodes](const nodegraph::Graph& graph) noexcept { nodes = graph.nodes.Size(); }));
    CHECK(nodes == 4);

    REQUIRE(bench.Save() && bench.Settle());
    CHECK(bench.SelfCheck(/*isNew*/ false));
}

} // namespace animation_graph_self_check_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
