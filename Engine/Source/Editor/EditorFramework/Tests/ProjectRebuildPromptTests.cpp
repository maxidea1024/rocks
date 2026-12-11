#include "../Private/Shell/ProjectRebuildPrompt.h"

#include <TestSupport/Test.h>

// 다시 빌드 창 보기 계산 시험이다(Docs/Design/RocksStrata 30.4절 7 ST7d3): 모듈 목록 규칙(20개까지
// 모두, 넘으면 15개와 "and N more" — UE FModuleManager)과 단계·도구 유무별 단추 상태.
namespace project_rebuild_prompt_tests_file {

using namespace rocks;
using namespace rocks::editor;

TEST(ProjectRebuildPrompt_ListsUpToTwentyModulesThenFifteenAndACount) {
    CHECK(ProjectRebuildPrompt::ShownModuleCount(0) == 0);
    CHECK(ProjectRebuildPrompt::MoreModuleCount(0) == 0);
    CHECK(ProjectRebuildPrompt::ShownModuleCount(1) == 1);
    CHECK(ProjectRebuildPrompt::ShownModuleCount(20) == 20);
    CHECK(ProjectRebuildPrompt::MoreModuleCount(20) == 0);
    CHECK(ProjectRebuildPrompt::ShownModuleCount(21) == 15);
    CHECK(ProjectRebuildPrompt::MoreModuleCount(21) == 6);
    CHECK(ProjectRebuildPrompt::ShownModuleCount(100) == 15);
    CHECK(ProjectRebuildPrompt::MoreModuleCount(100) == 85);
}

TEST(ProjectRebuildPrompt_PromptOffersRebuildOnlyWithTheTool) {
    const ProjectRebuildButtons withTool =
        ProjectRebuildPrompt::Buttons(ProjectRebuildPhase::Prompt, true);
    CHECK(withTool.rebuild.visible && withTool.rebuild.enabled);
    CHECK(withTool.openWithout.visible && withTool.openWithout.enabled);
    CHECK(withTool.quit.visible && withTool.quit.enabled);
    CHECK(!withTool.cancel.visible && !withTool.cancel.enabled);

    const ProjectRebuildButtons withoutTool =
        ProjectRebuildPrompt::Buttons(ProjectRebuildPhase::Prompt, false);
    CHECK(withoutTool.rebuild.visible && !withoutTool.rebuild.enabled);
    CHECK(withoutTool.openWithout.enabled && withoutTool.quit.enabled);
    CHECK(!withoutTool.cancel.visible);
}

TEST(ProjectRebuildPrompt_BuildingShowsOnlyCancel) {
    const ProjectRebuildButtons building =
        ProjectRebuildPrompt::Buttons(ProjectRebuildPhase::Building, true);
    CHECK(!building.rebuild.visible && !building.openWithout.visible && !building.quit.visible);
    CHECK(building.cancel.visible && building.cancel.enabled);
}

TEST(ProjectRebuildPrompt_RelaunchStatesLeaveQuitOrNothing) {
    const ProjectRebuildButtons relaunching =
        ProjectRebuildPrompt::Buttons(ProjectRebuildPhase::Relaunching, true);
    CHECK(!relaunching.rebuild.enabled && !relaunching.openWithout.enabled &&
          !relaunching.quit.enabled && !relaunching.cancel.visible);

    const ProjectRebuildButtons failed =
        ProjectRebuildPrompt::Buttons(ProjectRebuildPhase::RelaunchFailed, true);
    CHECK(!failed.rebuild.enabled && !failed.openWithout.enabled);
    CHECK(failed.quit.visible && failed.quit.enabled);
    CHECK(!failed.cancel.visible);
}

} // namespace project_rebuild_prompt_tests_file
