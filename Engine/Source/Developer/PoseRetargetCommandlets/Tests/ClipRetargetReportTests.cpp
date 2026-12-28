// 실행이 도중에 멈춘 계획과 다시 열어 보지 못한 컴포지션을 적는 시험이다(Docs/Design/PoseRetarget
// 6.5절). 명령으로는 그렇게 만들기 어려워 계획을 손으로 만든다.
#include "../../AssetCommandlets/Tests/AssetCommandletTestSupport.h"
#include "../Private/ClipRetargetReport.h"
#include "../Private/ClipRetargetSources.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <PoseRetargetTools/ClipRetargetPlan.h>
#include <TestSupport/Test.h>

namespace rocks::clip_retarget_report_tests_file {

namespace {

using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;

struct ReportScene {
    ReportScene() noexcept : plan(allocator), captured(allocator) {
    }

    ClipRetargetItem& Add(StringView source, StringView target, ClipRetargetKind kind,
                          ClipRetargetState state) noexcept {
        ClipRetargetItem item(allocator);
        CHECK((item.sourcePath.TryAssign(source) && item.targetPath.TryAssign(target)));
        item.kind = kind;
        item.state = state;
        CHECK(plan.items.TryPushBack(Move(item)));
        return plan.items[plan.items.Size() - 1];
    }

    // 종료 코드다. 쓰지 못했으면 -1이다.
    int32 Write() noexcept {
        captured.out.Clear();
        ClipRetargetSources sources(allocator);
        CommandletOutput output = captured.Output();
        ClipRetargetReport report(output, allocator, names, sources, false);
        CHECK(report.WriteItems(plan));
        auto code = report.WriteTotals();
        return code ? code.Value() : -1;
    }

    SystemAllocator allocator;
    NamePool names{allocator};
    ClipRetargetPlan plan;
    Captured captured;
};

} // namespace

TEST(ClipRetargetReport_ShowsWhatAStoppedRunLeft) {
    ReportScene scene;
    (void)scene.Add("/Game/A", "/Game/A_B", ClipRetargetKind::Clip, ClipRetargetState::Removed);
    (void)scene.Add("/Game/C", "/Game/C_B", ClipRetargetKind::Clip, ClipRetargetState::Planned);
    ClipRetargetItem& kept =
        scene.Add("/Game/D", "/Game/D_B", ClipRetargetKind::Clip, ClipRetargetState::Written);
    kept.overwrites = true;
    CHECK(scene.Write() == 1);
    CHECK(StringView(scene.captured.out.View()) == "/Game/A -> /Game/A_B: removed\n"
                                                   "/Game/C -> /Game/C_B: not made\n"
                                                   "/Game/D -> /Game/D_B: overwritten\n"
                                                   "1 written, 0 used as they are, 0 skipped, 2 "
                                                   "failed\n");
}

// 만든 것은 맞지만 재생할 수 있는지 모르므로 성공이라고 하지 않는다.
TEST(ClipRetargetReport_ShowsWhatCouldNotBeChecked) {
    ReportScene scene;
    ClipRetargetItem& made = scene.Add("/Game/A", "/Game/A_B", ClipRetargetKind::Composition,
                                       ClipRetargetState::Written);
    CHECK(scene.Write() == 0);
    made.diagnostic.error = ErrorCode::OutOfMemory;
    CHECK(scene.Write() == 1);
    CHECK(StringView(scene.captured.out.View()) ==
          "/Game/A -> /Game/A_B: written, but it cannot be checked (OutOfMemory)\n"
          "1 written, 0 used as they are, 0 skipped, 0 failed\n");
}

} // namespace rocks::clip_retarget_report_tests_file
