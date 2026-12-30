#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ShellLightingTestSupport.h"

#include <ShaderCore/ShaderFormatFacts.h>

// 셸이 읽는 쿠킹 설정의 시험이다(Docs/Design/MaterialEditor — 머티리얼 번역 대상).
namespace shell_host_profile_tests_file {

using namespace rocks;
using namespace rocks::shell_lighting_test;

// 쿠킹 규칙의 경로는 프로젝트의 마운트로 읽는다. 배치를 넘기지 않으면 설정 전체를 읽지 못한다.
TEST(ShellHostProfile_ReadsRenderPaths) {
    LightingScene scene("shell-host-profile", "shell-host-profile-engine");
    REQUIRE(scene.ready);
    uint32 renderPaths = 0;
    REQUIRE(scene.hostProfile->ReadRenderPaths(renderPaths));
    CHECK(renderPaths == shader::ShaderRenderPathForwardPlus);

    REQUIRE(scene.base.MakeDirectory(scene.base.project.Root(), "/Config"));
    REQUIRE(scene.base.WriteText(scene.base.project.Root(), "Config/CookSettings.json5",
                                 "{\"renderPaths\": [\"Deferred\"], "
                                 "\"neverCook\": [\"/Game/Dev/\"]}"));
    REQUIRE(scene.hostProfile->ReadRenderPaths(renderPaths));
    CHECK(renderPaths == shader::ShaderRenderPathDeferred);
}

} // namespace shell_host_profile_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
