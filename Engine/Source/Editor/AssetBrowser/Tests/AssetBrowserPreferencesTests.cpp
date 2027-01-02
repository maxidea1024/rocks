#include "../Private/AssetBrowserFavorites.h"
#include "../Private/AssetBrowserPreferences.h"
#include "../Private/Views/AssetBrowserViewMetrics.h"

#include <AssetBrowser/AssetBrowser.module.generated.h>
#include <AssetBrowser/AssetBrowserFavoriteSettings.generated.h>
#include <AssetBrowser/AssetBrowserUserSettings.generated.h>
#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// Asset Browser 사용자 설정과 타일 수치 시험이다(Docs/Design/RocksStrata 52.4절 11): 붙지 않으면
// 자기 값, 붙으면 사용자 층에 써서 저장하고, 떼면 마지막 값을 자기 값으로 갖는다.
namespace asset_browser_preferences_tests_file {

using namespace rocks;
using editor::AssetBrowserFavorites;
using editor::AssetBrowserFavoriteSettings;
using editor::AssetBrowserPreferences;
using editor::AssetBrowserUserSettings;
using editor::AssetBrowserViewMode;
using editor::AssetThumbnailSize;
using editor::AssetTileMetrics;
using editor::AssetTileMetricsOf;
using editor::StepThumbnailSize;

namespace {

// 시험 프로젝트 이름이다(사용자 층 폴더 `<User>/<이름>/Config`).
constexpr StringView PreferencesProjectName = "Game";
// 시험 파일 읽기 상한이다.
constexpr uint64 PreferencesFileBytes = uint64{1} << 20;
// 시험 Registry 식별자다.
constexpr uint32 PreferencesRegistryTag = 0x41425052;

RegistryOptions PreferencesRegistryOptions(NamePool& pool) noexcept {
    RegistryOptions options;
    options.names = &pool;
    return options;
}

// 시험 문맥이다(현재 폴더 아래 `rocks-asset-browser-preferences-<tag>-<pid>`에 엔진·프로젝트·사용자
// 폴더를 두고 끝나면 지운다). 소멸 순서: 문맥 → Registry → 등록 → pool → 형식.
struct PreferencesFixture {
    explicit PreferencesFixture(const char* tag) noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, {PreferencesRegistryTag, 1}, PreferencesRegistryOptions(names)),
          engine(allocator), project(allocator), user(allocator) {
        const int count = snprintf(root, sizeof(root), "rocks-asset-browser-preferences-%s-%u", tag,
                                   static_cast<unsigned>(platform::CurrentProcessId()));
        rootBytes = count > 0 ? static_cast<usize>(count) : 0;
        made = rootBytes != 0 && rootBytes < sizeof(root) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes);
        REQUIRE(made);
        REQUIRE(engine.TryAppendFormat("{}/Engine", Root()));
        REQUIRE(project.TryAppendFormat("{}/Game", Root()));
        REQUIRE(user.TryAppendFormat("{}/User", Root()));

        REQUIRE(names.Initialize());
        REQUIRE(generated::AssetBrowser::RegisterModuleTypes(registration));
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
        REQUIRE(config->RegisterSettings<AssetBrowserUserSettings>());
        REQUIRE(config->RegisterSettings<AssetBrowserFavoriteSettings>());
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

TEST(AssetBrowserPreferences_Detached) {
    AssetBrowserPreferences preferences;
    CHECK(preferences.Values().viewMode == AssetBrowserViewMode::Tiles);
    CHECK(preferences.Values().thumbnailSize == AssetThumbnailSize::Medium);
    CHECK(preferences.Values().showSources && preferences.Values().expandProject);
    CHECK(preferences.Values().sourcesWidth == 230.0f);
    REQUIRE(preferences.SetViewMode(AssetBrowserViewMode::List));
    REQUIRE(preferences.SetThumbnailSize(AssetThumbnailSize::Tiny));
    CHECK(preferences.Values().viewMode == AssetBrowserViewMode::List);
    CHECK(preferences.Values().thumbnailSize == AssetThumbnailSize::Tiny);
}

TEST(AssetBrowserPreferences_SavesToTheUserLayer) {
    PreferencesFixture fixture("save");
    AssetBrowserPreferences preferences;
    REQUIRE(preferences.Attach(*fixture.config, platform::PhysicalFileSystem()));

    // 같은 값은 쓰지 않는다.
    bool existed = false;
    REQUIRE(preferences.SetThumbnailSize(AssetThumbnailSize::Medium));
    (void)fixture.UserEditorFile(existed);
    CHECK(!existed);

    // 모든 단계의 이름을 설정이 읽는다.
    const AssetThumbnailSize sizes[] = {AssetThumbnailSize::Tiny,   AssetThumbnailSize::Small,
                                        AssetThumbnailSize::Medium, AssetThumbnailSize::Large,
                                        AssetThumbnailSize::XLarge, AssetThumbnailSize::Huge};
    for (const AssetThumbnailSize size : sizes) {
        REQUIRE(preferences.SetThumbnailSize(size));
        CHECK(fixture.config->Get<AssetBrowserUserSettings>().thumbnailSize == size);
    }

    REQUIRE(preferences.SetViewMode(AssetBrowserViewMode::List));
    CHECK(fixture.config->Get<AssetBrowserUserSettings>().viewMode == AssetBrowserViewMode::List);
    const String saved = fixture.UserEditorFile(existed);
    CHECK(existed);
    CHECK(saved.View().Contains("\"AssetBrowser\""));
    CHECK(saved.View().Contains("\"Huge\""));
    CHECK(saved.View().Contains("\"List\""));

    // 소스 패널의 보이기, 폭, 펼침이다. 쓸 수 없는 폭은 저장하지 않는다.
    REQUIRE(preferences.SetShowSources(false));
    REQUIRE(preferences.SetSourcesWidth(312.5f));
    REQUIRE(preferences.SetExpandProject(false));
    REQUIRE(preferences.SetShowFavorites(false));
    REQUIRE(preferences.SetExpandFavorites(true));
    CHECK(preferences.SetSourcesWidth(0.0f).Error() == ErrorCode::InvalidArgument);
    const auto& stored = fixture.config->Get<AssetBrowserUserSettings>();
    CHECK(!stored.showSources && stored.sourcesWidth == 312.5f && !stored.expandProject);
    CHECK(!stored.showFavorites && stored.expandFavorites);

    preferences.Detach();
    CHECK(preferences.Values().thumbnailSize == AssetThumbnailSize::Huge);
    CHECK(preferences.Values().sourcesWidth == 312.5f);
}

// 즐겨 찾는 폴더는 더한 차례로 사용자 층에 남고, 문맥을 떼도 목록이 그대로다.
TEST(AssetBrowserFavorites_KeepsFoldersInOrder) {
    PreferencesFixture fixture("favorites");
    AssetBrowserFavorites favorites(fixture.allocator);
    REQUIRE(favorites.Attach(*fixture.config, platform::PhysicalFileSystem()));
    CHECK(favorites.Folders().IsEmpty() && !favorites.Contains("/Game/Maps"));
    REQUIRE(favorites.Set("/Game/Maps", true));
    REQUIRE(favorites.Set("/Game/Characters", true));
    REQUIRE(favorites.Set("/Game/Maps", true));
    REQUIRE(favorites.Folders().Size() == 2);
    CHECK(favorites.Folders()[0].View() == "/Game/Maps");
    CHECK(favorites.Folders()[1].View() == "/Game/Characters");
    CHECK(fixture.config->Get<AssetBrowserFavoriteSettings>().folders.Size() == 2);
    bool existed = false;
    const String saved = fixture.UserEditorFile(existed);
    CHECK(existed && saved.View().Contains("\"/Game/Characters\""));

    REQUIRE(favorites.Set("/Game/Maps", false));
    favorites.Detach();
    REQUIRE(favorites.Folders().Size() == 1);
    CHECK(favorites.Folders()[0].View() == "/Game/Characters");
    REQUIRE(favorites.Set("/Game/Characters", false));
    CHECK(favorites.Folders().IsEmpty());
}

// 단계마다 커지고 양 끝에서 멈춘다. 가장 작은 단계만 이름 자리가 없다.
TEST(AssetBrowserTileMetrics_StepsThroughSizes) {
    AssetThumbnailSize size = AssetThumbnailSize::Tiny;
    CHECK(StepThumbnailSize(size, -1) == AssetThumbnailSize::Tiny);
    CHECK(!AssetTileMetricsOf(size).hasCaption);
    // UE 타일 칸이다: 너비는 썸네일 + 8, 높이는 썸네일 + 9(이름이 있으면 67을 더한다).
    CHECK(AssetTileMetricsOf(size).Width() == 72.0f);
    CHECK(AssetTileMetricsOf(size).Height() == 73.0f);
    while (size != AssetThumbnailSize::Huge) {
        const AssetTileMetrics smaller = AssetTileMetricsOf(size);
        const AssetThumbnailSize next = StepThumbnailSize(size, 1);
        CHECK(static_cast<uint8>(next) == static_cast<uint8>(size) + 1);
        const AssetTileMetrics larger = AssetTileMetricsOf(next);
        CHECK(larger.thumbnail > smaller.thumbnail);
        CHECK(larger.icon > smaller.icon);
        CHECK(larger.hasCaption);
        size = next;
    }

    CHECK(StepThumbnailSize(size, 1) == AssetThumbnailSize::Huge);
    CHECK(AssetTileMetricsOf(size).Width() == 144.0f);
    CHECK(AssetTileMetricsOf(size).Height() == 212.0f);
}

} // namespace asset_browser_preferences_tests_file
