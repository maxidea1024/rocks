#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Shell/ShellPackageReclaim.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/Compiler.h>
#include <TestSupport/Test.h>

// 닫은 에셋의 메모리를 돌려주는 셸 일의 시험이다(Docs/Design/AssetSystem 7.1절 30): 기다리는 시간,
// 프레임마다 나누기, 다시 닫은 뒤의 기다림, 닫힌 세션.
#if ROCKS_WITH_EDITOR_DATA

namespace shell_package_reclaim_tests_file {

using namespace rocks;
using namespace rocks::editor_session_test;
using editor::ShellPackageReclaim;

TEST(ShellPackageReclaim_WaitsThenSpreadsOverFrames) {
    constexpr double delay = ShellPackageReclaim::DelaySeconds;
    constexpr GcBudget oneObject{1, 0};
    constexpr usize maxFrames = 100000;

    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SessionScene scene(env, "package-reclaim", "package-reclaim-engine");
    REQUIRE(scene.Prepare(env, &sources));
    ShellPackageReclaim reclaim(scene.session, oneObject);
    reclaim.Tick(0.0);
    CHECK(!reclaim.HasPendingWork());

    REQUIRE(scene.Open(env));
    EditorPackageSet& packages = scene.session.Packages();
    REQUIRE(packages.Open(FixedId(LeafId)));
    double now = 1000.0;
    reclaim.Tick(now);
    CHECK(!reclaim.HasPendingWork());

    // 닫고 나서 기다린다. 시간은 닫은 것을 처음 본 프레임부터 잰다.
    REQUIRE(packages.Close(FixedId(LeafId)));
    now += delay;
    reclaim.Tick(now);
    CHECK(!reclaim.HasPendingWork());
    CHECK(packages.NeedsReclaim() && !packages.IsReclaiming());
    reclaim.Tick(now + delay * 0.5);
    CHECK(!packages.IsReclaiming());

    now += delay;
    reclaim.Tick(now);
    CHECK(reclaim.HasPendingWork());
    CHECK(packages.IsReclaiming());
    usize frames = 1;
    while (reclaim.HasPendingWork() && frames < maxFrames) {
        reclaim.Tick(now);
        ++frames;
    }

    CHECK(frames > 1 && frames < maxFrames);
    CHECK(!packages.NeedsReclaim());

    // 다시 닫으면 다시 기다린다.
    REQUIRE(packages.Open(FixedId(LeafId)));
    REQUIRE(packages.Close(FixedId(LeafId)));
    reclaim.Tick(now);
    CHECK(!reclaim.HasPendingWork());
    CHECK(packages.NeedsReclaim());
}

} // namespace shell_package_reclaim_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
