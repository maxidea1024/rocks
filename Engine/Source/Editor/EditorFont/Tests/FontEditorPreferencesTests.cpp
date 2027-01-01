#include "../Private/FontEditorPreferences.h"

#include <Base/Compiler.h>
#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorFont/EditorFont.module.generated.h>
#include <EditorFont/FontEditorSettings.generated.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 글꼴 편집기 사용자 설정이다(Docs/Design/Font 17.3절): 붙지 않으면 자기 값, 붙으면 설정 값을 읽고
// 사용자 층에 써서 저장한다. 바깥 Sync를 따르고, 떼면 마지막 값을 남긴다.
#if ROCKS_WITH_EDITOR_DATA

namespace font_editor_preferences_tests_file {

using namespace rocks;
using editor::FontEditorPreferences;
using editor::FontEditorSettings;
using editor::FontPreviewColor;

namespace {

// 시험 프로젝트 이름이다(사용자 층 폴더 `<User>/<이름>/Config`).
constexpr StringView PreferencesProjectName = "Game";
// 시험 파일 읽기 상한이다.
constexpr uint64 PreferencesFileBytes = uint64{1} << 20;
// 시험 Registry 식별자다.
constexpr uint32 PreferencesRegistryTag = 0x464F4E54;

RegistryOptions PreferencesRegistryOptions(NamePool& pool) noexcept {
    RegistryOptions options;
    options.names = &pool;
    return options;
}

// 시험 문맥이다(현재 폴더 아래 `rocks-font-preferences-<tag>-<pid>`에 엔진·프로젝트·사용자
// 폴더를 두고 끝나면 지운다). registerSettings면 FontEditorSettings를 등록한다. 소멸 순서: 문맥
// → Registry → 등록 → pool → 형식.
struct PreferencesFixture {
    PreferencesFixture(const char* tag, bool registerSettings) noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, {PreferencesRegistryTag, 1}, PreferencesRegistryOptions(names)),
          engine(allocator), project(allocator), user(allocator) {
        const int count = snprintf(root, sizeof(root), "rocks-font-preferences-%s-%u", tag,
                                   static_cast<unsigned>(platform::CurrentProcessId()));
        rootBytes = count > 0 ? static_cast<usize>(count) : 0;
        made = rootBytes != 0 && rootBytes < sizeof(root) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes);
        REQUIRE(made);
        REQUIRE(engine.TryAppendFormat("{}/Engine", Root()));
        REQUIRE(project.TryAppendFormat("{}/Game", Root()));
        REQUIRE(user.TryAppendFormat("{}/User", Root()));

        REQUIRE(names.Initialize());
        REQUIRE(generated::EditorFont::RegisterModuleTypes(registration));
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
            REQUIRE(config->RegisterSettings<FontEditorSettings>());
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

TEST(FontEditorPreferences_Detached) {
    FontEditorPreferences preferences;
    CHECK(preferences.ColorOf(FontPreviewColor::Background) == LinearColor(0, 0, 0, 1) &&
          preferences.ColorOf(FontPreviewColor::Foreground) == LinearColor(1, 1, 1, 1));
    REQUIRE(preferences.SetColor(FontPreviewColor::Foreground,
                                 LinearColor::FromSRGB(Color{10, 20, 30, 40})));
    CHECK((preferences.Values().foregroundColor == Color{10, 20, 30, 40} &&
           preferences.Values().backgroundColor == Color{0, 0, 0, 255}));
}

TEST(FontEditorPreferences_SaveAndFollowSync) {
    PreferencesFixture fixture("save", true);
    FontEditorPreferences preferences;
    REQUIRE(preferences.Attach(*fixture.config, platform::PhysicalFileSystem()));
    // 같은 문맥을 다시 붙여도 된다(창마다 부른다).
    CHECK(preferences.Attach(*fixture.config, platform::PhysicalFileSystem()));

    // 같은 색은 쓰지 않는다.
    bool existed = false;
    REQUIRE(preferences.SetColor(FontPreviewColor::Background, LinearColor(0, 0, 0, 1)));
    (void)fixture.UserEditorFile(existed);
    CHECK(!existed);
    REQUIRE(preferences.SetColor(FontPreviewColor::Background,
                                 LinearColor::FromSRGB(Color{12, 34, 56, 255})));
    CHECK((preferences.Values().backgroundColor == Color{12, 34, 56, 255}));
    const String saved = fixture.UserEditorFile(existed);
    CHECK(existed && saved.View().Contains("\"FontEditor\"") &&
          saved.View().Contains("backgroundColor") && !saved.View().Contains("foregroundColor"));

    // Editor Preferences나 파일이 바꾼 값은 다음 Sync 뒤 보인다.
    REQUIRE(fixture.config->AddAssignment(config::ConfigLayer::User, config::UserChangeTag,
                                          "Editor.FontEditor.foregroundColor.g", "7"));
    REQUIRE(fixture.config->Sync());
    CHECK((preferences.Values().foregroundColor == Color{255, 7, 255, 255}));

    // 떼면 마지막 값이 남는다.
    preferences.Detach();
    CHECK((preferences.Values().foregroundColor == Color{255, 7, 255, 255} &&
           preferences.Values().backgroundColor == Color{12, 34, 56, 255}));
}

TEST(FontEditorPreferences_AttachErrors) {
    PreferencesFixture unregistered("unregistered", false);
    FontEditorPreferences preferences;
    const auto missing = preferences.Attach(*unregistered.config, platform::PhysicalFileSystem());
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    // 붙지 못했으면 메모리 값만 바뀐다.
    REQUIRE(preferences.SetColor(FontPreviewColor::Background, LinearColor(1, 1, 1, 1)));
    CHECK((preferences.Values().backgroundColor == Color{255, 255, 255, 255}));
}

} // namespace font_editor_preferences_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
