#include "../Private/TextureEditorPreferences.h"

#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorTexture/EditorTexture.module.generated.h>
#include <EditorTexture/TextureEditorSettings.generated.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 텍스처 편집기 사용자 설정 시험이다(Docs/Design/TextureEditor.ko.md 3장 5): 붙지 않으면 자기 값,
// 붙으면 설정 값을 읽고 사용자 층에 써서 저장, 바깥 Sync를 따름, 떼면 마지막 값을 자기 값으로,
// 등록 없는 문맥 NotFound, 다른 문맥 거부.
namespace texture_editor_preferences_tests_file {

using namespace rocks;
using editor::TextureEditorPreferences;
using editor::TextureEditorSettings;
using editor::TextureViewBackground;
using editor::TextureViewFit;
using editor::TextureViewSampling;

namespace {

// 시험 프로젝트 이름이다(사용자 층 폴더 `<User>/<이름>/Config`).
constexpr StringView PreferencesProjectName = "Game";
// 시험 파일 읽기 상한이다.
constexpr uint64 PreferencesFileBytes = uint64{1} << 20;
// 시험 Registry 식별자다.
constexpr uint32 PreferencesRegistryTag = 0x54455850;

RegistryOptions PreferencesRegistryOptions(NamePool& pool) noexcept {
    RegistryOptions options;
    options.names = &pool;
    return options;
}

// 시험 문맥이다(현재 폴더 아래 `rocks-texture-preferences-<tag>-<pid>`에 엔진·프로젝트·사용자
// 폴더를 두고 끝나면 지운다). registerSettings면 TextureEditorSettings를 등록한다. 소멸 순서: 문맥
// → Registry → 등록 → pool → 형식.
struct PreferencesFixture {
    PreferencesFixture(const char* tag, bool registerSettings) noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, {PreferencesRegistryTag, 1}, PreferencesRegistryOptions(names)),
          engine(allocator), project(allocator), user(allocator) {
        const int count = snprintf(root, sizeof(root), "rocks-texture-preferences-%s-%u", tag,
                                   static_cast<unsigned>(platform::CurrentProcessId()));
        rootBytes = count > 0 ? static_cast<usize>(count) : 0;
        made = rootBytes != 0 && rootBytes < sizeof(root) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes);
        REQUIRE(made);
        REQUIRE(engine.TryAppendFormat("{}/Engine", Root()));
        REQUIRE(project.TryAppendFormat("{}/Game", Root()));
        REQUIRE(user.TryAppendFormat("{}/User", Root()));

        REQUIRE(names.Initialize());
        REQUIRE(generated::EditorTexture::RegisterModuleTypes(registration));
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
            REQUIRE(config->RegisterSettings<TextureEditorSettings>());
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

TEST(TextureEditor_PreferencesDetached) {
    TextureEditorPreferences preferences;
    CHECK(editor::SameTextureEditorSettings(preferences.Values(), TextureEditorSettings{}));
    REQUIRE(preferences.SetFit(TextureViewFit::Custom));
    REQUIRE(preferences.SetSampling(TextureViewSampling::NearestPoint));
    REQUIRE(preferences.SetBackground(TextureViewBackground::SolidColor));
    REQUIRE(preferences.SetDrawBorder(false));
    CHECK(preferences.Values().fit == TextureViewFit::Custom);
    CHECK(preferences.Values().sampling == TextureViewSampling::NearestPoint);
    CHECK(preferences.Values().background == TextureViewBackground::SolidColor);
    CHECK(!preferences.Values().drawBorder);
    CHECK(!editor::SameTextureEditorSettings(preferences.Values(), TextureEditorSettings{}));
}

// 모든 enum 값이 설정 글자를 거쳐 같은 값으로 돌아온다(글자 표가 enum과 어긋나면 여기서 걸린다).
TEST(TextureEditor_PreferencesWriteEveryValue) {
    PreferencesFixture fixture("values", true);
    TextureEditorPreferences preferences;
    REQUIRE(preferences.Attach(*fixture.config, platform::PhysicalFileSystem()));
    const TextureEditorSettings& stored = fixture.config->Get<TextureEditorSettings>();

    const TextureViewFit fits[] = {TextureViewFit::Custom, TextureViewFit::ScaleToFill,
                                   TextureViewFit::ScaleToFit};
    for (TextureViewFit fit : fits) {
        REQUIRE(preferences.SetFit(fit));
        CHECK(stored.fit == fit);
    }

    const TextureViewSampling samplings[] = {TextureViewSampling::NearestPoint,
                                             TextureViewSampling::Default};
    for (TextureViewSampling sampling : samplings) {
        REQUIRE(preferences.SetSampling(sampling));
        CHECK(stored.sampling == sampling);
    }

    const TextureViewBackground backgrounds[] = {TextureViewBackground::SolidColor,
                                                 TextureViewBackground::CheckeredFill,
                                                 TextureViewBackground::Checkered};
    for (TextureViewBackground background : backgrounds) {
        REQUIRE(preferences.SetBackground(background));
        CHECK(stored.background == background);
    }

    REQUIRE(preferences.SetDrawBorder(false));
    CHECK(!stored.drawBorder);
    REQUIRE(preferences.SetDrawBorder(true));
    CHECK(stored.drawBorder);
}

TEST(TextureEditor_PreferencesSaveAndFollowSync) {
    PreferencesFixture fixture("save", true);
    TextureEditorPreferences preferences;
    REQUIRE(preferences.Attach(*fixture.config, platform::PhysicalFileSystem()));
    // 같은 문맥을 다시 붙여도 된다(창마다 부른다).
    CHECK(preferences.Attach(*fixture.config, platform::PhysicalFileSystem()));

    // 바꾼 값만 사용자 파일에 저장한다. 같은 값은 쓰지 않는다.
    bool existed = false;
    REQUIRE(preferences.SetDrawBorder(true));
    (void)fixture.UserEditorFile(existed);
    CHECK(!existed);
    REQUIRE(preferences.SetBackground(TextureViewBackground::CheckeredFill));
    const String saved = fixture.UserEditorFile(existed);
    CHECK(existed);
    CHECK(saved.View().Contains("\"TextureEditor\""));
    CHECK(saved.View().Contains("CheckeredFill"));
    CHECK(!saved.View().Contains("sampling"));

    // Editor Preferences나 파일이 바꾼 값은 다음 Sync 뒤 보인다.
    REQUIRE(fixture.config->AddAssignment(config::ConfigLayer::User, config::UserChangeTag,
                                          "Editor.TextureEditor.sampling", "NearestPoint"));
    REQUIRE(fixture.config->Sync());
    CHECK(preferences.Values().sampling == TextureViewSampling::NearestPoint);

    // 떼면 마지막 값이 남는다.
    preferences.Detach();
    CHECK(preferences.Values().sampling == TextureViewSampling::NearestPoint);
    CHECK(preferences.Values().background == TextureViewBackground::CheckeredFill);
}

TEST(TextureEditor_PreferencesAttachErrors) {
    PreferencesFixture unregistered("unregistered", false);
    TextureEditorPreferences preferences;
    auto missing = preferences.Attach(*unregistered.config, platform::PhysicalFileSystem());
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    // 붙지 못했으면 메모리 값만 바뀐다.
    REQUIRE(preferences.SetDrawBorder(false));
    CHECK(!preferences.Values().drawBorder);

    PreferencesFixture first("first", true);
    PreferencesFixture second("second", true);
    REQUIRE(preferences.Attach(*first.config, platform::PhysicalFileSystem()));
    auto other = preferences.Attach(*second.config, platform::PhysicalFileSystem());
    REQUIRE(!other);
    CHECK(other.Error() == ErrorCode::InvalidArgument);
    CHECK(preferences.Values().drawBorder);
}

} // namespace texture_editor_preferences_tests_file
