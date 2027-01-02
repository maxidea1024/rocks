// 다시 뿌리는 일의 알림과 팔레트의 수의 시험이다(Docs/Design/Foliage 13.9절, 13.11절 FL5d).
#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../Private/Volumes/FoliageSpawnNotifier.h"
#include "../Private/Volumes/FoliageSpawnReport.h"
#include "../Private/Volumes/FoliageSpawnText.h"
#include "FoliageForestTestSupport.h"

#include <UiFramework/Controls/Button.h>

namespace rocks::test::foliage_spawn_notifier_tests_file {

namespace {

using namespace rocks::test::foliage_forest_support;
using State = ui::NotificationCompletionState;

// 단추를 누른 수를 센다.
struct NotifierRig {
    explicit NotifierRig(ForestScene& scene) noexcept
        : notifier(
              {.shell = Delegate<const editor::PanelServices*()>::CreateLambda(
                   [this, &scene]() noexcept { return hasShell ? &scene.services : nullptr; }),
               .cancelled = Delegate<void()>::CreateLambda([this]() noexcept { ++cancels; }),
               .continued = Delegate<void()>::CreateLambda([this]() noexcept { ++proceeds; })}) {
    }

    bool hasShell = true;
    uint32 cancels = 0;
    uint32 proceeds = 0;
    FoliageSpawnNotifier notifier;
};

bool HasButton(const ui::NotificationItem& item, usize index) noexcept {
    return item.ButtonAt(index)->GetVisibility() == ui::Visibility::Visible;
}

} // namespace

// 도는 동안 Cancel만 있고, 물으면 Continue도 있다. 끝나면 같은 알림에 결과가 남고 단추가 없어진다.
TEST(FoliageEditor_SpawnNoticeAsksAndEnds) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ForestScene scene(env);
    REQUIRE(scene.Start());
    NotifierRig rig(scene);
    FoliageSpawnProgress progress;
    progress.stage = FoliageSpawnStage::Simulating;
    progress.total = 9;
    rig.notifier.OnSpawnProgress(progress);
    progress.done = 4;
    rig.notifier.OnSpawnProgress(progress);
    REQUIRE(scene.notices->Count() == 1);
    ui::NotificationItem* const item = scene.Notice();
    REQUIRE(item != nullptr && item->GetCompletionState() == State::Pending);
    CHECK(!HasButton(*item, FoliageSpawnNotifier::ContinueButton) &&
          HasButton(*item, FoliageSpawnNotifier::CancelButton));
    PressKey(*item->ButtonAt(FoliageSpawnNotifier::CancelButton));
    CHECK(rig.cancels == 1 && rig.proceeds == 0);

    rig.notifier.OnSpawnQuestion(5'000'000);
    CHECK(HasButton(*item, FoliageSpawnNotifier::ContinueButton) &&
          HasButton(*item, FoliageSpawnNotifier::CancelButton));
    PressKey(*item->ButtonAt(FoliageSpawnNotifier::ContinueButton));
    CHECK(rig.proceeds == 1);
    // 심기를 다시 시작하면 물음이 없어진다.
    progress.stage = FoliageSpawnStage::Placing;
    rig.notifier.OnSpawnProgress(progress);
    CHECK(!HasButton(*item, FoliageSpawnNotifier::ContinueButton));

    FoliageSpawnReport report;
    report.added = 12;
    rig.notifier.OnSpawnEnded(report);
    CHECK(scene.notices->Count() == 1 && item->GetCompletionState() == State::Success);
    CHECK(!HasButton(*item, FoliageSpawnNotifier::CancelButton));

    // 다음 일은 새 알림이다.
    rig.notifier.OnSpawnProgress(progress);
    CHECK(scene.notices->Count() == 2);
    report = {};
    report.error = ErrorCode::Cancelled;
    rig.notifier.OnSpawnEnded(report);
}

// 끝난 까닭마다 상태가 다르다. 지우기는 시작하자마자 끝난다.
TEST(FoliageEditor_SpawnNoticeTellsTheResult) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ForestScene scene(env);
    REQUIRE(scene.Start());
    struct Expected {
        FoliageSpawnReport report;
        StringView text;
    };
    FoliageSpawnReport planted;
    planted.added = 3;
    planted.removed = 2;
    planted.kept = 1;
    FoliageSpawnReport cleared;
    cleared.isClear = true;
    cleared.removed = 1;
    FoliageSpawnReport same;
    same.kept = 7;
    // 옛 숲을 지웠지만 새로 심은 것이 없다.
    FoliageSpawnReport bare;
    bare.removed = 5;
    FoliageSpawnReport skipped;
    skipped.twins = 2;
    FoliageSpawnReport broken;
    broken.error = ErrorCode::CorruptData;
    broken.problem = scene.forest;
    FoliageSpawnReport large;
    large.error = ErrorCode::CapacityExceeded;
    const Expected expected[] = {
        {planted, "Planted 3, removed 2 and kept 1 foliage instances"},
        {cleared, "Removed 1 foliage instance"},
        {same, "The procedural foliage is already up to date with 7 foliage instances"},
        {{}, "Unable to spawn instances. Ensure a large enough surface exists within the volume."},
        {bare,
         "Unable to spawn instances. Ensure a large enough surface exists within the volume."},
        {skipped, "Planted 0, removed 0 and kept 0 foliage instances"},
        {broken,
         "No foliage was planted because Forest cannot be used. The output log has the details."},
        {large, "The forest has too many plants. Reduce the density of the foliage types or the "
                "size of the volume."}};
    for (const Expected& each : expected) {
        const StringView asset =
            each.report.problem == scene.forest ? StringView("Forest") : StringView();
        CHECK(SaysText(FoliageSpawnEndText(each.report, asset), each.text));
    }

    CHECK(SaysText(FoliageSpawnEndDetail(bare), "Removed 5 foliage instances"));
    FoliageSpawnReport detail;
    detail.added = 1;
    CHECK(FoliageSpawnEndDetail(detail).IsEmpty());
    detail.twins = 2;
    CHECK(SaysText(FoliageSpawnEndDetail(detail),
                   "2 plants were skipped because another volume already has them"));
    detail.refused = 1;
    CHECK(SaysText(FoliageSpawnEndDetail(detail),
                   "2 plants were skipped because another volume already has them. 1 foliage "
                   "instance is in a read-only level and was not changed."));
    const ObjectHandle volume = scene.AddVolume(0.0, 200.0);
    REQUIRE(scene.Grow(volume) && scene.notices->Count() == 1);
    REQUIRE(scene.Notice()->GetCompletionState() == State::Success);
    scene.Forest().Clear(Span<const ObjectHandle>(&volume, 1));
    CHECK(scene.notices->Count() == 2);
}

// 한 그루도 서 있지 않으면 옛것을 지웠어도 실패로 보인다. 셸이 먼저 사라져도 결과를 적는다.
TEST(FoliageEditor_SpawnNoticeShowsFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ForestScene scene(env);
    REQUIRE(scene.Start());
    NotifierRig rig(scene);
    rig.notifier.OnSpawnProgress({});
    ui::NotificationItem* const bare = scene.Notice();
    REQUIRE(bare != nullptr);
    FoliageSpawnReport report;
    report.removed = 5;
    rig.notifier.OnSpawnEnded(report);
    CHECK(bare->GetCompletionState() == State::Fail);

    report.error = ErrorCode::CorruptData;
    report.problem = scene.forest;
    for (const bool hasShell : {true, false}) {
        scene.services.notifications = &scene.notifications;
        rig.notifier.OnSpawnProgress({});
        scene.services.notifications = nullptr;
        rig.hasShell = hasShell;
        rig.notifier.OnSpawnEnded(report);
    }

    CHECK(scene.notices->Count() == 3);
}

// 셸이 없거나 알림이 없어도 일은 된다.
TEST(FoliageEditor_SpawnWorksWithoutNotices) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ForestScene scene(env);
    REQUIRE(scene.Start());
    scene.services.notifications = nullptr;
    const ObjectHandle volume = scene.AddVolume(0.0, 200.0);
    CHECK(scene.Grow(volume) && scene.CountGrown(volume) > 0 && scene.notices->Count() == 0);
}

// 팔레트는 손으로 놓은 수를 보이고 툴팁에 볼륨의 수를 따로 적는다. 타입을 뺄 때의 물음은 볼륨이
// 심은 것도 센다.
TEST(FoliageEditor_PaletteSplitsVolumePlants) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ForestScene scene(env);
    REQUIRE(scene.Start());
    const AssetId bush = FixedId(BushAsset);
    const ObjectHandle volume = scene.AddVolume(0.0, 200.0);
    REQUIRE(scene.Grow(volume) && scene.Update());
    const usize grown = scene.CountGrown(volume);
    const auto item = [&]() noexcept { return scene.Views().Items().Find(bush); };
    REQUIRE(item() != nullptr && grown > 0);
    CHECK(item()->placed == 0 && item()->grown == grown);
    CHECK(scene.Views().Items().PlacedCount() == 0);
    CHECK(scene.Mode()->Session().Types().Find(bush)->placed == grown);

    REQUIRE(scene.Press(scene.At(0.0, 0.0)));
    scene.Release(scene.At(0.0, 0.0));
    REQUIRE(scene.Update());
    const usize painted = scene.CountBushes() - scene.CountGrown(volume);
    CHECK(painted > 0 && item()->placed == painted && item()->grown == scene.CountGrown(volume));
    scene.Forest().Clear(Span<const ObjectHandle>(&volume, 1));
    REQUIRE(scene.Update());
    CHECK(item()->placed == painted && item()->grown == 0);

    REQUIRE(scene.Undo() && scene.Undo() && scene.Update() && item()->placed == 0);
    REQUIRE(item()->grown == grown && scene.ChooseType(bush));
    scene.Answer(false);
    scene.Commands().Remove();
    CHECK(scene.Update() && scene.questions == 1 && scene.CountBushes() == grown);
}

} // namespace rocks::test::foliage_spawn_notifier_tests_file
#endif
