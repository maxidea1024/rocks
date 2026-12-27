#include "CompositionDataTestSupport.h"

#include <Animation/Tests/EventSettingsTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 재생 자료가 갖는 이벤트 설정의 시험이다(Docs/Design/AnimationComposition 8.8절, ACM12c).
namespace rocks::test {
namespace event_settings_data_tests_file {

using namespace composition_data_fixture;
using namespace rocks::event_settings_test;

// 컴포지션의 둘째 이벤트와 swing 클립의 이벤트에 설정을 싣는다.
bool AddSettings(DataFixture& fixture) noexcept {
    if (!fixture.ready || !RegisterSettings(fixture.env.modules)) {
        return false;
    }

    TypeRegistry& types = fixture.env.types;
    Allocator& allocator = fixture.env.source->ObjectAllocator();
    ClipEvent event;
    event.name = fixture.scene.N("Reach");
    event.time = 0.25f;
    return AddAim(types, allocator, fixture.scene.Value()->events[1], fixture.scene.N("Door")) &&
           AddAim(types, allocator, event, fixture.scene.N("Wall")) &&
           fixture.scene.Clip(fixture.scene.swing)->events.TryPushBack(Move(event)).IsOk();
}

TEST(EventSettingsData_None) {
    DataFixture fixture;
    REQUIRE(fixture.ready && fixture.Load());
    AnimationCompositionData data(fixture.env.allocator);
    REQUIRE(fixture.Read(data));
    CHECK(data.events.Size() == 2 && !data.hasEventSettings);
    CHECK(!data.clips[Swing].data->hasEventSettings);
}

// 재생 자료는 자기 사본을 갖는다. 컴포지션의 값은 자체 이벤트만, 클립의 값은 그 클립만 센다.
TEST(EventSettingsData_CopiesSettings) {
    DataFixture fixture;
    REQUIRE(AddSettings(fixture) && fixture.Load());
    AnimationCompositionData data(fixture.env.allocator);
    REQUIRE(fixture.Read(data) && data.events.Size() == 2);
    CHECK(data.hasEventSettings && data.events[0].settings.IsEmpty() &&
          HasAim(data.events[1].settings, fixture.scene.N("Door")));
    CHECK(data.events[1].settings.Data() != fixture.loaded->events[1].settings.Data());
    const AnimationClipData& swing = *data.clips[Swing].data;
    REQUIRE(swing.events.Size() == 1);
    CHECK(swing.hasEventSettings && HasAim(swing.events[0].settings, fixture.scene.N("Wall")));
    CHECK(!data.clips[Recover].data->hasEventSettings);
}

// 설정이 클립에만 있으면 컴포지션의 값은 거짓이다.
TEST(EventSettingsData_ClipOnly) {
    DataFixture fixture;
    REQUIRE(AddSettings(fixture));
    fixture.scene.Value()->events[1].settings.Reset();
    REQUIRE(fixture.Load());
    AnimationCompositionData data(fixture.env.allocator);
    REQUIRE(fixture.Read(data));
    CHECK(!data.hasEventSettings && data.clips[Swing].data->hasEventSettings);
}

TEST(EventSettingsData_AllocationFailures) {
    constexpr uint32 MaxAttempts = 1000;
    DataFixture fixture;
    REQUIRE(AddSettings(fixture) && fixture.Load());
    NFailAllocator failing(fixture.env.allocator);
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        AnimationCompositionData data(failing);
        failing.FailOnAttempt(attempt);
        const auto read = fixture.Read(data);
        failing.DisableFailure();
        if (read) {
            CHECK(data.hasEventSettings &&
                  HasAim(data.events[1].settings, fixture.scene.N("Door")));
            break;
        }

        CHECK(read.Error() == ErrorCode::OutOfMemory && data.clips.IsEmpty() &&
              data.events.IsEmpty());
        ++failures;
    }

    CHECK(failures > 0 && failures < MaxAttempts);
}

} // namespace event_settings_data_tests_file
} // namespace rocks::test
