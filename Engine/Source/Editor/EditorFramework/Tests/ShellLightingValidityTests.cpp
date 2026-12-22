#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Shell/ShellLightingValidity.h"

#include <Base/Compiler.h>
#include <Ignis/IgnisValidityProvider.h>
#include <StaticLightingWorld/LightingValidityProvider.h>
#include <TestSupport/Test.h>

// 셸의 구운 조명 유효성 hook 시험이다(Docs/Design/Ignis 14.9.10절 IG4b3): 열린 세션이면 걸리고,
// 닫힌 세션이면 걸리지 않으며, 부서질 때 이전 hook으로 돌아간다. 판정은 IgnisValidity 시험이, 셸
// 배선은 self-test가 본다.
#if ROCKS_WITH_EDITOR_DATA

namespace shell_lighting_validity_tests_file {

using namespace rocks;
using namespace rocks::editor_session_test;
using editor::ShellLightingValidity;

TEST(ShellLightingValidity_InstallsAndRestores) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "shell-lighting-validity", "shell-lighting-validity-engine");
    REQUIRE(scene.Prepare(env, nullptr) && scene.Open(env));

    // 셸보다 먼저 걸린 hook이 있어도 되돌린다.
    IgnisValidityProvider outer(scene.session.Packages());
    LightingValidityProvider* before = SetLightingValidityProvider(&outer);
    {
        ShellLightingValidity validity(env.allocator);
        CHECK(!validity.IsStarted());
        CHECK(GetLightingValidityProvider() == &outer);

        validity.Start(scene.session);
        CHECK(validity.IsStarted());
        LightingValidityProvider* installed = GetLightingValidityProvider();
        CHECK(installed != nullptr);
        CHECK(installed != &outer);
        CHECK(!validity.HasPendingWork());

        // 두 번째 Start는 hook을 바꾸지 않는다.
        validity.Start(scene.session);
        CHECK(GetLightingValidityProvider() == installed);

        // 처음 묻는 에셋은 읽을 일이 되고, 다음 Tick이 읽는다(없는 에셋도 한 번만).
        REQUIRE(installed != nullptr);
        CHECK(installed->FindTable(FixedId(0x4C56)) == nullptr);
        CHECK(validity.HasPendingWork());
        validity.Tick();
        CHECK(!validity.HasPendingWork());
    }

    CHECK(GetLightingValidityProvider() == &outer);
    (void)SetLightingValidityProvider(before);
}

TEST(ShellLightingValidity_OffWithoutSession) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "shell-lighting-validity-closed",
                       "shell-lighting-validity-closed-engine");
    LightingValidityProvider* before = GetLightingValidityProvider();
    {
        ShellLightingValidity validity(env.allocator);
        validity.Start(scene.session);
        CHECK(!validity.IsStarted());
        CHECK(!validity.HasPendingWork());
        validity.Tick();
        CHECK(GetLightingValidityProvider() == before);
    }

    CHECK(GetLightingValidityProvider() == before);
}

} // namespace shell_lighting_validity_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
