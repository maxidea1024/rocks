// 전역 원근 near clip 시험이다(Docs/Design/EngineRuntime 37.14절).
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Text/StringView.h>
#include <TestSupport/Test.h>
#include <World/Camera/CameraComponent.h>
#include <World/Camera/NearClipPlane.h>

namespace rocks::test::near_clip_plane_tests_file {

namespace {

constexpr double DefaultNearClip = 10.0;

struct NearClipSettings {
    NearClipSettings() noexcept
        : settings(rocks::test::config::DevelopmentRules()),
          ready(RegisterCameraSettings(settings.Context()).IsOk()) {
    }

    bool Run(StringView line) noexcept {
        rocks::config::ConfigContext& context = settings.Context();
        return context.ExecuteConsoleLine(line, nullptr) && context.Sync();
    }

    rocks::test::config::ConfigFixture settings;
    bool ready;
};

} // namespace

// 설정 문맥이 없으면 기본값이다. 카메라가 정한 값은 0보다 클 때만 쓴다.
TEST(NearClipPlane_WithoutSettings) {
    CHECK(GlobalPerspectiveNearClipPlane() == DefaultNearClip);
    CHECK(ResolvePerspectiveNearClipPlane(CameraViewInfo::DefaultPerspectiveNearClipPlane) ==
          DefaultNearClip);
    CHECK(ResolvePerspectiveNearClipPlane(0.0) == DefaultNearClip);
    CHECK(ResolvePerspectiveNearClipPlane(0.5) == 0.5);
}

// 콘솔로 바꾼 값을 자기 값이 없는 카메라만 따른다. 범위 밖의 값은 끝으로 보정한다.
TEST(NearClipPlane_FollowsTheSetting) {
    NearClipSettings fixture;
    REQUIRE(fixture.ready);
    CHECK(GlobalPerspectiveNearClipPlane() == DefaultNearClip);

    REQUIRE(fixture.Run("world.camera.near_clip_plane 2.5"));
    CHECK(GlobalPerspectiveNearClipPlane() == 2.5);
    CHECK(ResolvePerspectiveNearClipPlane(-1.0) == 2.5);
    CHECK(ResolvePerspectiveNearClipPlane(4.0) == 4.0);

    REQUIRE(fixture.Run("world.camera.near_clip_plane 0.25"));
    CHECK(GlobalPerspectiveNearClipPlane() == 1.0);
}

} // namespace rocks::test::near_clip_plane_tests_file
