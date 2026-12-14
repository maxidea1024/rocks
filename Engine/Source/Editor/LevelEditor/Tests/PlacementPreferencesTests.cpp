#include "../Private/Placement/PlacementPreferences.h"

#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <LevelEditor/LevelEditor.module.generated.h>
#include <LevelEditor/PlacementUserSettings.generated.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 배치 사용자 설정 시험이다(Docs/Design/RocksStrata/36-PlacementAndMenus.ko.md 36.3절 15 PA2b):
// 붙지 않으면 자기 값, 붙으면 사용자 층에 써서 Editor 파일로 저장, 저장 파일을 새 문맥이 읽어
// 되살림, 여러 번 쓰면 마지막 값, 바깥 Sync 값을 따름, 놓으면 마지막 값을 자기 값으로, 사용자 층
// 없으면 메모리 값, 등록 없는 문맥 NotFound, 다른 문맥 거부·참조 수.
namespace placement_preferences_tests_file {

using namespace rocks;
using editor::PlacementPreferences;
using editor::PlacementUserSettings;

namespace {

// 시험 프로젝트 이름이다(사용자 층 폴더 `<User>/<이름>/Config`).
constexpr StringView PlacementPrefsProjectName = "Game";
// 시험 파일 읽기 상한이다.
constexpr uint64 PlacementPrefsFileBytes = uint64{1} << 20;
// 시험 Registry 식별자다.
constexpr uint32 PlacementPrefsRegistryTag = 0x504C4143;

RegistryOptions PlacementPrefsRegistryOptions(NamePool& pool) noexcept {
    RegistryOptions options;
    options.names = &pool;
    return options;
}

// 값의 최근 목록이 expected와 같은지다.
bool RecentIs(const PlacementUserSettings& values, Span<const StringView> expected) noexcept {
    if (values.recentlyPlaced.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (values.recentlyPlaced[index].View() != expected[index]) {
            return false;
        }
    }

    return true;
}

// 시험 문맥이다(현재 폴더 아래 `rocks-placement-preferences-<tag>-<pid>`에 엔진·프로젝트·사용자
// 폴더를 두고 끝나면 지운다). registerSettings면 PlacementUserSettings를 등록한다. 소멸 순서: 문맥
// → Registry → 등록 → pool → 형식.
struct PlacementPrefsFixture {
    // withUser가 거짓이면 사용자 층 폴더가 없다(봉인·프로젝트 없음과 같은 Unsupported).
    PlacementPrefsFixture(const char* tag, bool registerSettings, bool withUser = true) noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, {PlacementPrefsRegistryTag, 1},
                  PlacementPrefsRegistryOptions(names)),
          engine(allocator), project(allocator), user(allocator) {
        const int count = snprintf(root, sizeof(root), "rocks-placement-preferences-%s-%u", tag,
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
        options.projectName = PlacementPrefsProjectName;
        options.userDataDir = withUser ? user.View() : StringView();
        auto context =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        REQUIRE(context);
        config = Move(context.Value());
        REQUIRE(config->Initialize());
        if (registerSettings) {
            REQUIRE(config->RegisterSettings<PlacementUserSettings>());
        }

        REQUIRE(config->Sync());
    }

    ~PlacementPrefsFixture() noexcept {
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
                                  PlacementPrefsProjectName) ||
            !ReadWholeFile(platform::PhysicalFileSystem(), path.View(), PlacementPrefsFileBytes,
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

} // namespace

TEST(PlacementPreferences_DetachedKeepsOwnValue) {
    SystemAllocator allocator;
    PlacementPreferences preferences(allocator);
    CHECK(!preferences.IsAttached());
    CHECK(preferences.Values().recentlyPlaced.Size() == 0);
    const StringView names[] = {"PointLight", "Actor"};
    REQUIRE(preferences.SetRecent(names));
    CHECK(RecentIs(preferences.Values(), names));
    REQUIRE(preferences.SetRecent({}));
    CHECK(preferences.Values().recentlyPlaced.Size() == 0);
}

TEST(PlacementPreferences_AttachedWritesUserLayerAndFollowsSync) {
    PlacementPrefsFixture fixture("write", true);
    PlacementPreferences preferences(fixture.allocator);
    REQUIRE(preferences.Attach(*fixture.config, platform::PhysicalFileSystem()));
    CHECK(preferences.IsAttached());
    CHECK(preferences.Values().recentlyPlaced.Size() == 0);

    // 쓰기는 config 값을 바꾸고 사용자 파일에 저장한다.
    const StringView names[] = {"SpotLight", "PointLight"};
    REQUIRE(preferences.SetRecent(names));
    CHECK(RecentIs(fixture.config->Get<PlacementUserSettings>(), names));
    CHECK(RecentIs(preferences.Values(), names));
    bool existed = false;
    const String saved = fixture.UserEditorFile(existed);
    CHECK(existed);
    CHECK(saved.View().Contains("\"Placement\""));
    CHECK(saved.View().Contains("\"recentlyPlaced\""));
    CHECK(saved.View().Contains("\"SpotLight\""));

    // 저장한 파일을 새 문맥이 읽으면 값이 되살아난다(설정 왕복).
    {
        PlacementPrefsFixture reload("reload", true);
        REQUIRE(config::AddUserFileText(*reload.config, config::UserChangeTag, "Editor", "<saved>",
                                        saved.View()));
        REQUIRE(reload.config->Sync());
        CHECK(RecentIs(reload.config->Get<PlacementUserSettings>(), names));
    }

    // 다시 쓰면 앞 목록을 덮는다(층 입력은 배열 전체다 — 여러 번 써도 마지막 값이다).
    const StringView one[] = {"Actor"};
    REQUIRE(preferences.SetRecent(one));
    CHECK(RecentIs(preferences.Values(), one));
    const StringView again[] = {"SkyLight", "Actor"};
    REQUIRE(preferences.SetRecent(again));
    REQUIRE(preferences.SetRecent(one));
    CHECK(RecentIs(fixture.config->Get<PlacementUserSettings>(), one));
    const String resaved = fixture.UserEditorFile(existed);
    CHECK(existed);
    CHECK(!resaved.View().Contains("\"SkyLight\""));

    // 바깥 변경(설정 화면·파일 hot reload)은 다음 Sync 뒤 값으로 보인다.
    REQUIRE(fixture.config->AddAssignment(config::ConfigLayer::User, config::UserChangeTag,
                                          "Editor.Placement.recentlyPlaced",
                                          "DirectionalLight,Actor"));
    REQUIRE(fixture.config->Sync());
    const StringView outside[] = {"DirectionalLight", "Actor"};
    CHECK(RecentIs(preferences.Values(), outside));

    // 놓으면 마지막 config 값을 자기 값으로 둔다.
    preferences.Release();
    CHECK(!preferences.IsAttached());
    CHECK(RecentIs(preferences.Values(), outside));
}

TEST(PlacementPreferences_NoUserFolderKeepsMemoryValue) {
    PlacementPrefsFixture fixture("nouser", true, false);
    PlacementPreferences preferences(fixture.allocator);
    REQUIRE(preferences.Attach(*fixture.config, platform::PhysicalFileSystem()));
    // 저장할 곳이 없으면 메모리 값만 두고 성공이다(Info 한 번).
    const StringView names[] = {"PointLight"};
    REQUIRE(preferences.SetRecent(names));
    CHECK(RecentIs(preferences.Values(), names));
    const StringView second[] = {"Actor", "PointLight"};
    REQUIRE(preferences.SetRecent(second));
    CHECK(RecentIs(preferences.Values(), second));
    preferences.Release();
}

TEST(PlacementPreferences_AttachNeedsRegisteredSettings) {
    PlacementPrefsFixture fixture("unregistered", false);
    PlacementPreferences preferences(fixture.allocator);
    auto attached = preferences.Attach(*fixture.config, platform::PhysicalFileSystem());
    REQUIRE(!attached);
    CHECK(attached.Error() == ErrorCode::NotFound);
    CHECK(!preferences.IsAttached());
    const StringView names[] = {"Actor"};
    REQUIRE(preferences.SetRecent(names));
    CHECK(RecentIs(preferences.Values(), names));
}

TEST(PlacementPreferences_CountsAttachesAndRejectsOtherContext) {
    PlacementPrefsFixture first("first", true);
    PlacementPrefsFixture second("second", true);
    PlacementPreferences preferences(first.allocator);
    REQUIRE(preferences.Attach(*first.config, platform::PhysicalFileSystem()));
    REQUIRE(preferences.Attach(*first.config, platform::PhysicalFileSystem()));
    auto other = preferences.Attach(*second.config, platform::PhysicalFileSystem());
    REQUIRE(!other);
    CHECK(other.Error() == ErrorCode::InvalidArgument);

    preferences.Release();
    CHECK(preferences.IsAttached());
    preferences.Release();
    CHECK(!preferences.IsAttached());
}

} // namespace placement_preferences_tests_file
