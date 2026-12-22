#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Inspector/Inspector.module.generated.h>
#include <Inspector/InspectorPreferences.h>
#include <Inspector/InspectorUserSettings.generated.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <Platform/PlatformMath.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// Inspector 사용자 설정 시험이다(Docs/Design/RocksStrata 31장 세부 12 — STD137): 붙지 않으면 자기
// 값, 붙으면 config 값을 읽고 사용자 층에 써서 파일로 저장, 바깥 Sync 값을 따름, 놓으면 마지막
// 값을 자기 값으로, 등록 없는 문맥 NotFound, 다른 문맥 거부·참조 수.
namespace inspector_preferences_tests_file {

using namespace rocks;
using editor::InspectorPreferences;
using editor::InspectorUserSettings;

namespace {

// 시험 프로젝트 이름이다(사용자 층 폴더 `<User>/<이름>/Config`).
constexpr StringView PreferencesProjectName = "Game";
// 시험 파일 읽기 상한이다.
constexpr uint64 PreferencesFileBytes = uint64{1} << 20;
// 시험 Registry 식별자다.
constexpr uint32 PreferencesRegistryTag = 0x494E5350;

RegistryOptions PreferencesRegistryOptions(NamePool& pool) noexcept {
    RegistryOptions options;
    options.names = &pool;
    return options;
}

// 시험 문맥이다(현재 폴더 아래 `rocks-inspector-preferences-<tag>-<pid>`에 엔진·프로젝트·사용자
// 폴더를 두고 끝나면 지운다). registerSettings면 InspectorUserSettings를 등록한다. 소멸 순서: 문맥
// → Registry → 등록 → pool → 형식.
struct PreferencesFixture {
    PreferencesFixture(const char* tag, bool registerSettings) noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, {PreferencesRegistryTag, 1}, PreferencesRegistryOptions(names)),
          engine(allocator), project(allocator), user(allocator) {
        const int count = snprintf(root, sizeof(root), "rocks-inspector-preferences-%s-%u", tag,
                                   static_cast<unsigned>(platform::CurrentProcessId()));
        rootBytes = count > 0 ? static_cast<usize>(count) : 0;
        made = rootBytes != 0 && rootBytes < sizeof(root) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes);
        REQUIRE(made);
        REQUIRE(engine.TryAppendFormat("{}/Engine", Root()));
        REQUIRE(project.TryAppendFormat("{}/Game", Root()));
        REQUIRE(user.TryAppendFormat("{}/User", Root()));

        REQUIRE(names.Initialize());
        REQUIRE(generated::Inspector::RegisterModuleTypes(registration));
        config::ConfigContextOptions options;
        options.mode = config::ConfigMode::Standard;
        options.engineDir = engine.View();
        options.projectDir = project.View();
        options.projectName = PreferencesProjectName;
        options.userDataDir = user.View();
        auto context =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        REQUIRE(context);
        config = Move(context.Value());
        REQUIRE(config->Initialize());
        if (registerSettings) {
            REQUIRE(config->RegisterSettings<InspectorUserSettings>());
        }

        REQUIRE(config->Sync());
    }

    ~PreferencesFixture() noexcept {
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
                                  PreferencesProjectName) ||
            !ReadWholeFile(platform::PhysicalFileSystem(), path.View(), PreferencesFileBytes, bytes,
                           existed)) {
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

TEST(InspectorPreferences_DetachedKeepsOwnValue) {
    InspectorPreferences preferences;
    CHECK(!preferences.IsAttached());
    CHECK(!preferences.Values().preserveScaleRatio);
    REQUIRE(preferences.SetPreserveScaleRatio(true));
    CHECK(preferences.Values().preserveScaleRatio);
    REQUIRE(preferences.SetPreserveScaleRatio(false));
    CHECK(!preferences.Values().preserveScaleRatio);
}

// 컴포넌트 트리 높이의 몫(47장 47.4.1절 6): 붙지 않으면 자기 값, 붙으면 사용자 파일, 유한수가
// 아니면 거부다. 다른 설정은 그대로다.
TEST(InspectorPreferences_ComponentTreeRatio) {
    InspectorPreferences preferences;
    CHECK(preferences.Values().componentTreeRatio == InspectorUserSettings{}.componentTreeRatio);
    REQUIRE(preferences.SetComponentTreeRatio(0.5f));
    CHECK(preferences.Values().componentTreeRatio == 0.5f);
    CHECK(preferences.SetComponentTreeRatio(platform::PlatformMath::QuietNaN<float>()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(preferences.Values().componentTreeRatio == 0.5f);

    PreferencesFixture fixture("ratio", true);
    REQUIRE(preferences.Attach(*fixture.config, platform::PhysicalFileSystem()));
    REQUIRE(preferences.SetPreserveScaleRatio(true));
    REQUIRE(preferences.SetComponentTreeRatio(0.25f));
    CHECK(fixture.config->Get<InspectorUserSettings>().componentTreeRatio == 0.25f);
    CHECK(preferences.Values().preserveScaleRatio);
    bool existed = false;
    const String saved = fixture.UserEditorFile(existed);
    CHECK(existed);
    CHECK(saved.View().Contains("\"componentTreeRatio\""));
    CHECK(saved.View().Contains("\"preserveScaleRatio\""));
    preferences.Release();
}

TEST(InspectorPreferences_AttachedWritesUserLayerAndFollowsSync) {
    PreferencesFixture fixture("write", true);
    InspectorPreferences preferences;
    REQUIRE(preferences.Attach(*fixture.config, platform::PhysicalFileSystem()));
    CHECK(preferences.IsAttached());
    CHECK(!preferences.Values().preserveScaleRatio);

    // 쓰기는 config 값을 바꾸고 사용자 파일에 저장한다.
    REQUIRE(preferences.SetPreserveScaleRatio(true));
    CHECK(fixture.config->Get<InspectorUserSettings>().preserveScaleRatio);
    CHECK(preferences.Values().preserveScaleRatio);
    bool existed = false;
    const String saved = fixture.UserEditorFile(existed);
    CHECK(existed);
    CHECK(saved.View().Contains("\"Inspector\""));
    CHECK(saved.View().Contains("\"preserveScaleRatio\": true") ||
          saved.View().Contains("\"preserveScaleRatio\":true"));

    // 바깥 변경(설정 화면·파일 hot reload)은 다음 Sync 뒤 값으로 보인다.
    REQUIRE(fixture.config->AddAssignment(config::ConfigLayer::User, config::UserChangeTag,
                                          "Editor.Inspector.preserveScaleRatio", "false"));
    REQUIRE(fixture.config->Sync());
    CHECK(!preferences.Values().preserveScaleRatio);

    // 놓으면 마지막 config 값을 자기 값으로 둔다.
    REQUIRE(fixture.config->AddAssignment(config::ConfigLayer::User, config::UserChangeTag,
                                          "Editor.Inspector.preserveScaleRatio", "true"));
    REQUIRE(fixture.config->Sync());
    preferences.Release();
    CHECK(!preferences.IsAttached());
    CHECK(preferences.Values().preserveScaleRatio);
}

TEST(InspectorPreferences_AttachNeedsRegisteredSettings) {
    PreferencesFixture fixture("unregistered", false);
    InspectorPreferences preferences;
    auto attached = preferences.Attach(*fixture.config, platform::PhysicalFileSystem());
    REQUIRE(!attached);
    CHECK(attached.Error() == ErrorCode::NotFound);
    CHECK(!preferences.IsAttached());
    REQUIRE(preferences.SetPreserveScaleRatio(true));
    CHECK(preferences.Values().preserveScaleRatio);
}

TEST(InspectorPreferences_CountsAttachesAndRejectsOtherContext) {
    PreferencesFixture first("first", true);
    PreferencesFixture second("second", true);
    InspectorPreferences preferences;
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

} // namespace inspector_preferences_tests_file
