#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Shell/ShellLightingValidity.h"
#include "ShellLightingTestSupport.h"

#include <Base/Compiler.h>
#include <HostConfig/HostSettings.h>
#include <Ignis/IgnisValidityProvider.h>
#include <StaticLightingWorld/LightingValidityProvider.h>
#include <TargetProfiles/TargetProfile.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 셸의 구운 조명 유효성 hook 시험이다(Docs/Design/Ignis 14.9.10절 IG4b3): 열린 세션이면 걸리고,
// 닫힌 세션이면 걸리지 않으며, 부서질 때 이전 hook으로 돌아간다. 판정이 쓰는 호스트 프로필은 한 번
// 읽고, 잠깐의 실패만 다시 읽는다. 판정은 IgnisValidity 시험이, 셸 배선은 self-test가 본다.
#if ROCKS_WITH_EDITOR_DATA

namespace shell_lighting_validity_tests_file {

using namespace rocks;
using namespace rocks::editor_session_test;
using editor::ShellLightingValidity;
using shell_lighting_test::LightingScene;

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

        validity.Start(scene.session, nullptr);
        CHECK(validity.IsStarted());
        LightingValidityProvider* installed = GetLightingValidityProvider();
        CHECK(installed != nullptr);
        CHECK(installed != &outer);
        CHECK(!validity.HasPendingWork());

        // 두 번째 Start는 hook을 바꾸지 않는다.
        validity.Start(scene.session, nullptr);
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
        validity.Start(scene.session, nullptr);
        CHECK(!validity.IsStarted());
        CHECK(!validity.HasPendingWork());
        validity.Tick();
        CHECK(GetLightingValidityProvider() == before);
    }

    CHECK(GetLightingValidityProvider() == before);
}

// 읽은 프로필은 설정 파일을 고쳐도 그대로다. 설정이 잘못되어 읽지 못한 오류도 굳는다.
TEST(ShellLightingValidity_HostProfile) {
    LightingScene scene("shell-lighting-validity-profile",
                        "shell-lighting-validity-profile-engine");
    REQUIRE(scene.ready);
    const auto write = [&](StringView text) noexcept {
        StringBuilder<128> path(scene.env.allocator);
        return path.TryAppendFormat("Config/TargetProfiles/{}.json5", HostPlatformName()).IsOk() &&
               scene.base.WriteText(scene.base.project.Root(), path.View(), text);
    };
    REQUIRE(scene.base.MakeDirectory(scene.base.project.Root(), "/Config/TargetProfiles"));
    REQUIRE(write("{\"meshLodGroups\": {\"Tiny\": {\"lodCount\": 2}}}"));

    ShellLightingValidity unset(scene.env.allocator);
    CHECK(unset.HostProfile().Error() == ErrorCode::NotReady);

    ShellLightingValidity validity(scene.env.allocator);
    validity.Start(scene.base.session, scene.hostProfile.Get());
    REQUIRE(validity.IsStarted());
    auto first = validity.HostProfile();
    REQUIRE(first);
    REQUIRE(first.Value() != nullptr);
    CHECK(first.Value()->meshLodGroups.Find(StringView("Tiny")) != nullptr);

    REQUIRE(write("{\"meshLodGroups\": {\"Tiny\": {\"lodCount\": 99}}}"));
    auto again = validity.HostProfile();
    CHECK(again && again.Value() == first.Value());

    // 뒤에 만든 판정은 잘못된 설정을 읽는다. 고친 파일은 다시 시작해야 읽는다.
    ShellLightingValidity broken(scene.env.allocator);
    broken.Start(scene.base.session, scene.hostProfile.Get());
    auto failed = broken.HostProfile();
    REQUIRE(!failed);
    CHECK(!IgnisValidityProvider::IsPassingFailure(failed.Error()));
    REQUIRE(write("{}"));
    for (uint32 tick = 0; tick < ShellLightingValidity::ProfileRetryTicks; ++tick) {
        broken.Tick();
    }

    CHECK(broken.HostProfile().Error() == failed.Error());
}

// 잠깐의 실패는 정한 Tick 뒤에 다시 읽고, 정한 번수를 넘기면 굳는다.
TEST(ShellLightingValidity_HostProfileRetry) {
    LightingScene scene("shell-lighting-validity-retry", "shell-lighting-validity-retry-engine");
    REQUIRE(scene.ready);
    const auto wait = [](ShellLightingValidity& validity) noexcept {
        for (uint32 tick = 0; tick < ShellLightingValidity::ProfileRetryTicks; ++tick) {
            validity.Tick();
        }
    };
    test::NFailAllocator allocator(scene.env.allocator);
    {
        ShellLightingValidity validity(allocator);
        validity.Start(scene.base.session, scene.hostProfile.Get());
        REQUIRE(validity.IsStarted());
        allocator.FailFromAttempt(1);
        CHECK(validity.HostProfile().Error() == ErrorCode::OutOfMemory);
        allocator.DisableFailure();
        CHECK(validity.HostProfile().Error() == ErrorCode::OutOfMemory);
        wait(validity);
        CHECK(validity.HostProfile().IsOk());
    }

    ShellLightingValidity validity(allocator);
    validity.Start(scene.base.session, scene.hostProfile.Get());
    REQUIRE(validity.IsStarted());
    allocator.FailFromAttempt(1);
    for (uint32 read = 1; read < ShellLightingValidity::MaxProfileReads; ++read) {
        CHECK(validity.HostProfile().Error() == ErrorCode::OutOfMemory);
        wait(validity);
    }

    CHECK(validity.HostProfile().Error() == ErrorCode::NotReady);
    allocator.DisableFailure();
    wait(validity);
    CHECK(validity.HostProfile().Error() == ErrorCode::NotReady);
}

} // namespace shell_lighting_validity_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
