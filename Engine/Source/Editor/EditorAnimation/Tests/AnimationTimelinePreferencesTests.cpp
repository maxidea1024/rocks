#include "../Private/Timeline/AnimationTimelinePreferences.h"

#include <Config/ConfigContext.h>
#include <Config/ConfigLoader.h>
#include <Config/UserConfig.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorAnimation/AnimationTimelineUserSettings.generated.h>
#include <EditorAnimation/EditorAnimation.module.generated.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>

// 타임라인의 사용자 설정 시험이다(Docs/Design/AnimationComposition 13.14.5절): 붙지 않으면 자기 값,
// 붙으면 사용자 층에 써서 저장하고, 떼면 마지막 값을 갖는다.
namespace animation_timeline_preferences_tests_file {

using namespace rocks;
using editor::AnimationTimelineOptions;
using editor::AnimationTimelinePreferences;
using editor::AnimationTimelineTimeFormat;
using editor::AnimationTimelineUserSettings;

namespace {

constexpr uint32 TimelineRegistryTag = 0x41544C50;
constexpr StringView TimelineProjectName = "Game";

RegistryOptions TimelineRegistryOptions(NamePool& pool) noexcept {
    RegistryOptions options;
    options.names = &pool;
    return options;
}

// EditorAnimation의 설정을 등록한 문맥이다. 사용자 폴더는 현재 폴더 아래고 끝나면 지운다.
struct TimelineConfig {
    TimelineConfig() noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, {TimelineRegistryTag, 1}, TimelineRegistryOptions(names)),
          root(allocator) {
        made = root.TryAppendFormat("rocks-animation-timeline-preferences-{}",
                                    static_cast<uint64>(platform::CurrentProcessId())) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root.View().Data(),
                                           root.View().ByteCount());
        REQUIRE(made && names.Initialize());
        REQUIRE(generated::EditorAnimation::RegisterModuleTypes(registration));
        Reopen();
    }

    ~TimelineConfig() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
        if (made) {
            CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root.View().Data(),
                                                root.View().ByteCount()));
        }
    }

    // 문맥을 새로 만들어 저장한 사용자 파일을 다시 읽는다.
    void Reopen() noexcept {
        config = nullptr;
        config::ConfigContextOptions options;
        options.mode = config::ConfigMode::Standard;
        options.projectName = TimelineProjectName;
        options.userDataDir = root.View();
        auto context =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        REQUIRE(context);
        config = Move(context.Value());
        REQUIRE(config->Initialize());
        REQUIRE(config->RegisterSettings<AnimationTimelineUserSettings>());
        REQUIRE(config::LoadConfigFiles(*config, platform::PhysicalFileSystem()));
        REQUIRE(config->Sync());
    }

    // 사용자 파일이 있는지다.
    bool HasFile() noexcept {
        StringBuilder<> path(allocator);
        Array<uint8> bytes(allocator);
        bool existed = false;
        return path.TryAppendFormat("{}/{}/Config/Editor.json", root.View(), TimelineProjectName) &&
               ReadWholeFile(platform::PhysicalFileSystem(), path.View(), uint64{1} << 20, bytes,
                             existed) &&
               existed;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    ObjectRegistry objects;
    StringBuilder<> root;
    UniquePtr<config::ConfigContext> config;
    bool made = false;
};

} // namespace

TEST(EditorAnimation_TimelinePreferencesKeepTheirOwnValues) {
    AnimationTimelinePreferences preferences;
    CHECK(preferences.Options() == AnimationTimelineOptions{});
    REQUIRE(preferences.SetDisplay(ui::TimeDisplay::Seconds));
    REQUIRE(preferences.SetSnapsToFrames(true));
    REQUIRE(preferences.SetSnapsToSections(false));
    REQUIRE(preferences.SetSnapsToSegments(false));
    REQUIRE(preferences.SetSnapsToEvents(true));
    REQUIRE(preferences.SetShowsCurveKeys(true));
    REQUIRE(preferences.SetShowsTimingSections(false));
    REQUIRE(preferences.SetShowsTimingEvents(false));
    REQUIRE(preferences.SetShowsTimingEventEnds(false));
    REQUIRE(preferences.SetShowsTimingImmediateEvents(false));
    REQUIRE(preferences.SetShowsTimingInTracks(true));
    CHECK(
        (preferences.Options() == AnimationTimelineOptions{.display = ui::TimeDisplay::Seconds,
                                                           .snapsToFrames = true,
                                                           .snapsToSections = false,
                                                           .snapsToSegments = false,
                                                           .snapsToEvents = true,
                                                           .showsCurveKeys = true,
                                                           .timing = {.showsSections = false,
                                                                      .showsEvents = false,
                                                                      .showsEventEnds = false,
                                                                      .showsImmediateEvents = false,
                                                                      .showsInTracks = true}}));
    // 이 화면이 고를 수 없는 표시다.
    CHECK(preferences.SetDisplay(ui::TimeDisplay::Timecode).Error() == ErrorCode::InvalidArgument);
    CHECK(preferences.Options().display == ui::TimeDisplay::Seconds);
}

TEST(EditorAnimation_TimelinePreferencesSaveToTheUserLayer) {
    TimelineConfig fixture;
    AnimationTimelinePreferences preferences;
    REQUIRE(preferences.Attach(*fixture.config, platform::PhysicalFileSystem()));
    CHECK(preferences.Options() == AnimationTimelineOptions{});
    // 같은 값은 쓰지 않는다.
    REQUIRE(preferences.SetSnapsToSections(true));
    CHECK(!fixture.HasFile());

    REQUIRE(preferences.SetDisplay(ui::TimeDisplay::Seconds));
    REQUIRE(preferences.SetSnapsToFrames(true));
    REQUIRE(preferences.SetSnapsToSections(false));
    REQUIRE(preferences.SetSnapsToSegments(false));
    REQUIRE(preferences.SetSnapsToEvents(true));
    REQUIRE(preferences.SetShowsCurveKeys(true));
    REQUIRE(preferences.SetShowsTimingSections(false));
    REQUIRE(preferences.SetShowsTimingEvents(false));
    REQUIRE(preferences.SetShowsTimingEventEnds(false));
    REQUIRE(preferences.SetShowsTimingImmediateEvents(false));
    REQUIRE(preferences.SetShowsTimingInTracks(true));
    CHECK(fixture.HasFile());
    const AnimationTimelineOptions chosen{.display = ui::TimeDisplay::Seconds,
                                          .snapsToFrames = true,
                                          .snapsToSections = false,
                                          .snapsToSegments = false,
                                          .snapsToEvents = true,
                                          .showsCurveKeys = true,
                                          .timing = {.showsSections = false,
                                                     .showsEvents = false,
                                                     .showsEventEnds = false,
                                                     .showsImmediateEvents = false,
                                                     .showsInTracks = true}};
    CHECK(preferences.Options() == chosen);

    // 바깥에서 바꾼 값(설정 화면)도 보인다.
    REQUIRE(
        config::SetUserValue(*fixture.config, "Editor.AnimationTimeline.snapToFrames", "false"));
    REQUIRE(fixture.config->Sync());
    CHECK(!preferences.Options().snapsToFrames);
    REQUIRE(preferences.SetSnapsToFrames(true));

    // 떼면 마지막 값이 남고, 저장한 것은 새 문맥이 읽는다.
    preferences.Detach();
    CHECK(preferences.Options() == chosen);
    fixture.Reopen();
    AnimationTimelinePreferences next;
    REQUIRE(next.Attach(*fixture.config, platform::PhysicalFileSystem()));
    CHECK(next.Options() == chosen);
    REQUIRE(next.SetDisplay(ui::TimeDisplay::Frames));
    CHECK(fixture.config->Get<AnimationTimelineUserSettings>().timeFormat ==
          AnimationTimelineTimeFormat::Frames);
    next.Detach();
}

} // namespace animation_timeline_preferences_tests_file
