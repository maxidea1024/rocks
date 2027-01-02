#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Rig/IkRigEdits.h"
#include "../Private/Rig/IkRigWindow.h"
#include "IkRigMeshTestSupport.h"
#include "IkRigShellTestBench.h"

#include <EditorFramework/Shell/AssetEditorSampleArgs.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <IkRig/SetTransformIkSolverDefinition.generated.h>
#include <IkRig/SetTransformIkSolverDefinition.h>
#include <ToolElements/Docking/DockManager.h>

// 셸 self-test가 쓰는 IK Rig 창의 검사와 그 에셋의 시험이다(Docs/Design/IkRig 6.15절). 메시를
// 그리고 푸는 것은 장면이 있는 셸 self-test가 본다.
namespace ik_rig_self_check_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::ik_rig_edits_test_support;
using namespace rocks::editor::ik_rig_shell_test_support;

namespace {

constexpr StringView SamplePath = "/Game/RigSample";

struct CheckShell : RigShell {
    ~CheckShell() noexcept {
        if (content.release.IsBound()) {
            content.release.Execute();
        }

        // 화면 나무보다 먼저 창을 놓는다.
        if (content.docks) {
            (void)root->RemoveChild(*content.docks);
        }

        content = {};
    }

    bool Open() noexcept {
        auto made = extensions.MakeAssetEditor(ObjectTypeIdOf<IkRig>(), Args());
        if (!made) {
            return false;
        }

        content = Move(made.Value());
        window = registration.FindWindow(content.docks.Get());
        return window && root->TryAddChild(content.element) && screen.Paint();
    }

    bool SelfCheck(bool isNew) noexcept {
        return extensions.RunAssetEditorSelfCheck(
            ObjectTypeIdOf<IkRig>(), *content.element,
            {.scratchProject = isNew,
             .capture = PanelSelfCheckCapture::CreateLambda([this](StringView) noexcept {
                 ++captures;
                 return true;
             }),
             .drawFrames = PanelSelfCheckDrawFrames::CreateLambda(
                 [this]() noexcept { return screen.Paint(); })});
    }

    AssetEditorContent content{};
    SharedPtr<IkRigWindow> window;
    int32 captures = 0;
};

} // namespace

TEST(EditorAnimation_IkRigSelfCheck_SampleShowsTheMesh) {
    CheckShell bench;
    REQUIRE(bench.ready && UseRigMesh(bench.assets, MannequinBones));
    const TypeId type = ObjectTypeIdOf<IkRig>();
    const auto made = bench.extensions.MakeAssetEditorSample(
        type, {.path = SamplePath, .skeletalMesh = FixedId(RigMeshId)});
    REQUIRE(made);
    AssetId mesh;
    EditorPackageSet& packages = bench.assets.Packages();
    const auto rig = packages.Registry().FindChild(
        packages.Access(), packages.Open(made.Value()).Value(), StringView());
    REQUIRE(rig);
    REQUIRE(ReadObject<IkRig>(packages.Registry(), packages.Access(), rig.Value(),
                              [&mesh](const IkRig& value) noexcept {
                                  mesh = value.previewMesh.asset;
                                  return Result<void>::Success();
                              }));
    CHECK(mesh == FixedId(RigMeshId) && !packages.Find(made.Value())->dirty);
    CHECK(bench.extensions.MakeAssetEditorSample(type, {.path = SamplePath}).Error() ==
          ErrorCode::InvalidArgument);
}

// 메시가 없는 rig는 화면만 찍고 고치지 않는다.
TEST(EditorAnimation_IkRigSelfCheck_EmptyRigAsksForAMesh) {
    CheckShell bench;
    REQUIRE(bench.ready && bench.Open());
    CHECK(bench.SelfCheck(/*isNew*/ true));
    CHECK(bench.captures == 1);
    CHECK(bench.SelfCheck(/*isNew*/ false));
    CHECK(bench.captures == 1);
    CHECK(bench.window->State().Snapshot().goals.IsEmpty());
}

// 장면이 없는 셸에서도 rig는 끝까지 채운다. 푼 자세를 볼 수 없으므로 검사는 실패로 끝난다.
TEST(EditorAnimation_IkRigSelfCheck_FillsTheRig) {
    CheckShell bench;
    REQUIRE(bench.ready && UseRigMesh(bench.assets, MannequinBones) && bench.Open());
    // 비어 있으면 저장해 둔 것이 아니다. 고치지도 않는다.
    CHECK(!bench.SelfCheck(/*isNew*/ false));
    bench.window->Update();
    CHECK(bench.window->State().Snapshot().goals.IsEmpty());

    CHECK(!bench.SelfCheck(/*isNew*/ true));
    const IkRigState& state = bench.window->State();
    const IkRigSnapshot& rig = state.Snapshot();
    CHECK(state.Issues().IsEmpty() && state.BindIssues().IsEmpty());
    REQUIRE(rig.solvers.Size() == 1 && rig.goals.Size() == 1 && rig.chains.Size() == 1);
    CHECK(rig.solvers[0].type == ObjectTypeIdOf<SetTransformIkSolverDefinition>());
    REQUIRE(rig.solvers[0].goals.Size() == 1);
    CHECK(rig.solvers[0].goals[0] == rig.goals[0] && rig.chainGoals[0] == rig.goals[0]);
}

} // namespace ik_rig_self_check_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
