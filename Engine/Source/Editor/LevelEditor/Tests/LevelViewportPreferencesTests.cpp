#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Viewport/LevelNavigationDisplay.h"
#include "../Private/Viewport/LevelViewportPreferences.h"

#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <LevelEditor/LevelEditor.module.generated.h>
#include <LevelEditor/LevelViewportControlSettings.generated.h>
#include <LevelEditor/LevelViewportUserSettings.generated.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 레벨 viewport 사용자 설정 시험이다(Docs/Design/RocksStrata 37.12절 7 — STD203, Placement 시험
// 꼴): 붙지 않으면 자기 값(viewport마다·빈 key 거부), 붙으면 사용자 층에 써서 Editor 파일로 저장,
// 저장 파일을 새 문맥이 읽어 되살림, 다른 viewport를 써도 앞 viewport 값이 남음, 놓으면 마지막
// 값을 자기 값으로, 사용자 층 없으면 메모리 값, 등록 없는 문맥 NotFound, 조작 설정(37.15절 2),
// navmesh 표시 전환(37.19절).
namespace level_viewport_preferences_tests_file {

using namespace rocks;
using editor::LevelViewportDefaultKey;
using editor::LevelViewportInstanceSettings;
using editor::LevelViewportPreferences;
using editor::LevelViewportUserSettings;

namespace {

// 시험 프로젝트 이름이다(사용자 층 폴더 `<User>/<이름>/Config`).
constexpr StringView ViewportPrefsProjectName = "Game";
// 둘째 viewport 키다(배치 분할 — 앞 viewport 값을 덮지 않는지 본다).
constexpr StringView ViewportPrefsSecondKey = "LevelViewport1";
// 시험 파일 읽기 상한이다.
constexpr uint64 ViewportPrefsFileBytes = uint64{1} << 20;
// 시험 Registry 식별자다.
constexpr uint32 ViewportPrefsRegistryTag = 0x4C565054;

RegistryOptions ViewportPrefsRegistryOptions(NamePool& pool) noexcept {
    RegistryOptions options;
    options.names = &pool;
    return options;
}

// 시험 문맥이다(현재 폴더 아래 `rocks-viewport-preferences-<tag>-<pid>`에 엔진·프로젝트·사용자
// 폴더를 두고 끝나면 지운다). registerSettings면 LevelViewportUserSettings를 등록한다. 소멸 순서:
// 문맥 → Registry → 등록 → pool → 형식.
struct ViewportPrefsFixture {
    // withUser가 거짓이면 사용자 층 폴더가 없다(봉인·프로젝트 없음과 같은 Unsupported).
    ViewportPrefsFixture(const char* tag, bool registerSettings, bool withUser = true) noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, {ViewportPrefsRegistryTag, 1},
                  ViewportPrefsRegistryOptions(names)),
          engine(allocator), project(allocator), user(allocator) {
        const int count = snprintf(root, sizeof(root), "rocks-viewport-preferences-%s-%u", tag,
                                   static_cast<unsigned>(platform::CurrentProcessId()));
        rootBytes = count > 0 ? static_cast<usize>(count) : 0;
        made = rootBytes != 0 && rootBytes < sizeof(root) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes);
        REQUIRE(made);
        REQUIRE(engine.TryAppendFormat("{}/Engine", Root()));
        REQUIRE(project.TryAppendFormat("{}/Game", Root()));
        REQUIRE(user.TryAppendFormat("{}/User", Root()));

        REQUIRE(names.Initialize());
        REQUIRE(generated::LevelEditor::RegisterModuleTypes(registration));
        config::ConfigContextOptions options;
        options.mode = config::ConfigMode::Standard;
        options.engineDir = engine.View();
        options.projectDir = project.View();
        options.projectName = ViewportPrefsProjectName;
        options.userDataDir = withUser ? user.View() : StringView();
        auto context =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        REQUIRE(context);
        config = Move(context.Value());
        REQUIRE(config->Initialize());
        if (registerSettings) {
            REQUIRE(config->RegisterSettings<LevelViewportUserSettings>());
        }

        REQUIRE(config->Sync());
    }

    ~ViewportPrefsFixture() noexcept {
        config = nullptr;
        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
        if (made) {
            CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes));
        }
    }

    StringView Root() const noexcept {
        return StringView(root, rootBytes);
    }

    // 사용자 층 Editor 파일 글자다(없으면 빈 글자, existed는 거짓).
    String UserEditorFile(bool& existed) noexcept {
        StringBuilder<> path(allocator);
        String text(allocator);
        Array<uint8> bytes(allocator);
        existed = false;
        if (!path.TryAppendFormat("{}/{}/Config/Editor.json", user.View(),
                                  ViewportPrefsProjectName) ||
            !ReadWholeFile(platform::PhysicalFileSystem(), path.View(), ViewportPrefsFileBytes,
                           bytes, existed)) {
            return text;
        }

        CHECK(
            text.TryAssign(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size())));
        return text;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    ObjectRegistry objects;
    char root[96] = {};
    usize rootBytes = 0;
    bool made = false;
    StringBuilder<> engine;
    StringBuilder<> project;
    StringBuilder<> user;
    UniquePtr<config::ConfigContext> config;
};

// key viewport의 저장된 Realtime이 expected인지다(값이 없으면 거짓).
bool RealtimeIs(const LevelViewportPreferences& preferences, StringView key,
                bool expected) noexcept {
    const Optional<LevelViewportInstanceSettings> value = preferences.Viewport(key);
    return value.HasValue() && value.Value().realtime == expected;
}

// key viewport의 Realtime만 바꾼다(다른 값은 저장값, 없으면 기본값).
Result<void> SetRealtime(LevelViewportPreferences& preferences, StringView key,
                         bool realtime) noexcept {
    LevelViewportInstanceSettings value =
        preferences.Viewport(key).ValueOr(LevelViewportInstanceSettings());
    value.realtime = realtime;
    return preferences.SetViewport(key, value);
}

} // namespace

TEST(LevelViewportPreferences_DetachedKeepsOwnValue) {
    SystemAllocator allocator;
    LevelViewportPreferences preferences(allocator);
    CHECK(!preferences.IsAttached());
    // 저장값이 없으면 비어 있다(패널이 원근·원격 세션으로 정한다).
    CHECK(!preferences.Viewport(LevelViewportDefaultKey).HasValue());
    REQUIRE(SetRealtime(preferences, LevelViewportDefaultKey, false));
    CHECK(RealtimeIs(preferences, LevelViewportDefaultKey, false));
    REQUIRE(SetRealtime(preferences, ViewportPrefsSecondKey, true));
    CHECK(RealtimeIs(preferences, ViewportPrefsSecondKey, true));
    CHECK(RealtimeIs(preferences, LevelViewportDefaultKey, false));
    REQUIRE(SetRealtime(preferences, LevelViewportDefaultKey, true));
    CHECK(RealtimeIs(preferences, LevelViewportDefaultKey, true));
    CHECK(preferences.Values().viewports.Count() == 2);

    auto empty = SetRealtime(preferences, {}, true);
    REQUIRE(!empty);
    CHECK(empty.Error() == ErrorCode::InvalidArgument);
}

TEST(LevelViewportPreferences_AttachedWritesUserLayerAndReloads) {
    ViewportPrefsFixture fixture("write", true);
    LevelViewportPreferences preferences(fixture.allocator);
    REQUIRE(preferences.Attach(*fixture.config, platform::PhysicalFileSystem()));
    CHECK(preferences.IsAttached());
    CHECK(!preferences.Viewport(LevelViewportDefaultKey).HasValue());

    // 쓰기는 config 값을 바꾸고 사용자 파일에 저장한다.
    REQUIRE(SetRealtime(preferences, LevelViewportDefaultKey, false));
    const editor::LevelViewportInstanceSettings* written =
        fixture.config->Get<LevelViewportUserSettings>().viewports.Find(LevelViewportDefaultKey);
    REQUIRE(written != nullptr);
    CHECK(!written->realtime);
    bool existed = false;
    const String saved = fixture.UserEditorFile(existed);
    CHECK(existed);
    CHECK(saved.View().Contains("\"LevelViewport\""));
    CHECK(saved.View().Contains("\"viewports\""));
    CHECK(saved.View().Contains("\"LevelViewport0\""));
    CHECK(saved.View().Contains("\"realtime\""));
    CHECK(saved.View().Contains("\"fixedExposure\""));
    CHECK(saved.View().Contains("\"fixedEv100\""));

    // 다른 viewport를 써도 앞 viewport 값이 남는다(입력은 지금 viewport 값 전부다).
    REQUIRE(SetRealtime(preferences, ViewportPrefsSecondKey, true));
    CHECK(RealtimeIs(preferences, LevelViewportDefaultKey, false));
    CHECK(RealtimeIs(preferences, ViewportPrefsSecondKey, true));
    const String both = fixture.UserEditorFile(existed);
    CHECK(existed);
    CHECK(both.View().Contains("\"LevelViewport0\""));
    CHECK(both.View().Contains("\"LevelViewport1\""));

    // 저장한 파일을 새 문맥이 읽으면 값이 되살아난다(설정 왕복).
    {
        ViewportPrefsFixture reload("reload", true);
        REQUIRE(config::AddUserFileText(*reload.config, config::UserChangeTag, "Editor", "<saved>",
                                        both.View()));
        REQUIRE(reload.config->Sync());
        LevelViewportPreferences reloaded(reload.allocator);
        REQUIRE(reloaded.Attach(*reload.config, platform::PhysicalFileSystem()));
        CHECK(RealtimeIs(reloaded, LevelViewportDefaultKey, false));
        CHECK(RealtimeIs(reloaded, ViewportPrefsSecondKey, true));
        reloaded.Release();
    }

    // 놓으면 마지막 config 값을 자기 값으로 둔다.
    preferences.Release();
    CHECK(!preferences.IsAttached());
    CHECK(RealtimeIs(preferences, LevelViewportDefaultKey, false));
    CHECK(RealtimeIs(preferences, ViewportPrefsSecondKey, true));
}

// 노출 덮어쓰기(렌더러 51.4.6절 PP1f5)와 볼륨 표본 표시(Ignis 14.19.7절)는 Realtime과 같은 항목에
// 저장되고 되살아난다.
TEST(LevelViewportPreferences_ExposureRoundTrips) {
    ViewportPrefsFixture fixture("exposure", true);
    LevelViewportPreferences preferences(fixture.allocator);
    REQUIRE(preferences.Attach(*fixture.config, platform::PhysicalFileSystem()));
    LevelViewportInstanceSettings value;
    value.realtime = false;
    value.fixedExposure = true;
    value.fixedEv100 = -2.5f;
    value.volumeLightmapSamples = true;
    value.virtualTexturePrimitives = true;
    REQUIRE(preferences.SetViewport(LevelViewportDefaultKey, value));
    // Realtime을 바꿔도 노출이 남는다.
    REQUIRE(SetRealtime(preferences, LevelViewportDefaultKey, true));
    bool existed = false;
    const String saved = fixture.UserEditorFile(existed);
    REQUIRE(existed);

    {
        ViewportPrefsFixture reload("exposure-reload", true);
        REQUIRE(config::AddUserFileText(*reload.config, config::UserChangeTag, "Editor", "<saved>",
                                        saved.View()));
        REQUIRE(reload.config->Sync());
        LevelViewportPreferences reloaded(reload.allocator);
        REQUIRE(reloaded.Attach(*reload.config, platform::PhysicalFileSystem()));
        const Optional<LevelViewportInstanceSettings> read =
            reloaded.Viewport(LevelViewportDefaultKey);
        REQUIRE(read.HasValue());
        CHECK(read.Value().realtime);
        CHECK(read.Value().fixedExposure);
        CHECK(read.Value().fixedEv100 == -2.5f);
        CHECK(read.Value().volumeLightmapSamples);
        CHECK(read.Value().virtualTexturePrimitives);
        reloaded.Release();
    }

    // 놓은 뒤에도 자기 값으로 남는다.
    preferences.Release();
    const Optional<LevelViewportInstanceSettings> kept =
        preferences.Viewport(LevelViewportDefaultKey);
    REQUIRE(kept.HasValue());
    CHECK(kept.Value().fixedExposure);
    CHECK(kept.Value().fixedEv100 == -2.5f);
}

TEST(LevelViewportPreferences_NoUserFolderKeepsMemoryValue) {
    ViewportPrefsFixture fixture("nouser", true, false);
    LevelViewportPreferences preferences(fixture.allocator);
    REQUIRE(preferences.Attach(*fixture.config, platform::PhysicalFileSystem()));
    // 저장할 곳이 없으면 메모리 값만 두고 성공이다(Info 한 번).
    REQUIRE(SetRealtime(preferences, LevelViewportDefaultKey, false));
    CHECK(RealtimeIs(preferences, LevelViewportDefaultKey, false));
    REQUIRE(SetRealtime(preferences, LevelViewportDefaultKey, true));
    CHECK(RealtimeIs(preferences, LevelViewportDefaultKey, true));
    preferences.Release();
}

TEST(LevelViewportPreferences_AttachNeedsRegisteredSettings) {
    ViewportPrefsFixture fixture("unregistered", false);
    LevelViewportPreferences preferences(fixture.allocator);
    auto attached = preferences.Attach(*fixture.config, platform::PhysicalFileSystem());
    REQUIRE(!attached);
    CHECK(attached.Error() == ErrorCode::NotFound);
    CHECK(!preferences.IsAttached());
    REQUIRE(SetRealtime(preferences, LevelViewportDefaultKey, false));
    CHECK(RealtimeIs(preferences, LevelViewportDefaultKey, false));
}

// 조작 설정은 Editor branch LevelViewportControls 절이다(37.15절 2 — STD233): 기본 꺼짐, 사용자 층
// 값(설정 화면이 쓰는 길)이 다음 Sync에 보이고 Sync 알림이 온다(패널이 이 알림으로 다시 읽는다).
TEST(LevelViewportPreferences_ControlSettingsFollowUserLayer) {
    ViewportPrefsFixture fixture("controls", false);
    REQUIRE(fixture.config->RegisterSettings<editor::LevelViewportControlSettings>());
    REQUIRE(fixture.config->Sync());
    const auto& controls = fixture.config->Get<editor::LevelViewportControlSettings>();
    CHECK(!controls.invertMiddleMousePan);

    usize synced = 0;
    auto handle = fixture.config->OnSynced().TryAddLambda(
        [&synced](const config::SyncChanges&) noexcept { ++synced; });
    REQUIRE(handle);
    REQUIRE(fixture.config->AddAssignment(config::ConfigLayer::User, config::UserChangeTag,
                                          "Editor.LevelViewportControls.invertMiddleMousePan",
                                          "true"));
    REQUIRE(fixture.config->Sync());
    CHECK(synced == 1);
    CHECK(fixture.config->Get<editor::LevelViewportControlSettings>().invertMiddleMousePan);
    CHECK(fixture.config->OnSynced().Remove(handle.Value()));
}

// Show > Navigation은 navigation.draw를 뒤집는다(37.19절 STD378): 변수가 없으면 쓸 수 없고, 바꾼
// 값은 다음 Sync에 들며, 다른 쪽이 바꾼 값도 바뀐 것으로 안다.
TEST(LevelNavigationDisplay_TogglesTheVariable) {
    ViewportPrefsFixture fixture("navigation-display", false);
    editor::LevelNavigationDisplay display(fixture.allocator);
    CHECK(!display.IsAvailable());
    CHECK(!display.IsShown());
    display.Toggle();
    display.Attach(fixture.config.Get());
    CHECK(!display.IsAvailable());

    REQUIRE(fixture.config->RegisterConsoleRegion("navigation"));
    config::DynamicVarDefinition draw;
    draw.name = editor::LevelNavigationDrawVariable;
    draw.help = "Draws the navigation mesh.";
    REQUIRE(fixture.config->RegisterDynamic(draw));
    CHECK(display.IsAvailable());
    CHECK(!display.IsShown());
    CHECK(!display.HasChanged());

    display.Toggle();
    CHECK(!display.IsShown());
    REQUIRE(fixture.config->Sync());
    CHECK(display.IsShown());
    CHECK(display.HasChanged());
    CHECK(!display.HasChanged());

    display.Toggle();
    REQUIRE(fixture.config->Sync());
    CHECK(!display.IsShown());
    CHECK(display.HasChanged());

    // Sync 전에 두 번 누르면 그대로다.
    display.Toggle();
    display.Toggle();
    REQUIRE(fixture.config->Sync());
    CHECK(!display.IsShown());
    CHECK(!display.HasChanged());

    // 끄기는 Sync 전에 누른 켜기도 거둔다. 이미 꺼져 있으면 그대로다.
    display.SetShown(false);
    display.Toggle();
    display.SetShown(false);
    REQUIRE(fixture.config->Sync());
    CHECK(!display.IsShown());

    // 다른 viewport가 바꿔도 안다.
    editor::LevelNavigationDisplay other(fixture.allocator);
    other.Attach(fixture.config.Get());
    other.Toggle();
    REQUIRE(fixture.config->Sync());
    CHECK(display.IsShown());
    CHECK(display.HasChanged());
}

} // namespace level_viewport_preferences_tests_file

#endif
